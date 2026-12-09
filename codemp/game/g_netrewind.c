/*
===========================================================================
Copyright (C) 2026, xenjk contributors

This file is part of xenjk, an OpenJK derivative.

This program is free software; you can redistribute it and/or modify it
under the terms of the GNU General Public License version 2 as
published by the Free Software Foundation.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, see <http://www.gnu.org/licenses/>.
===========================================================================
*/

/*
=========================================================================
Lag compensation with the exact pose (NET-132, netcode design Layer E)

A hitscan shot is judged against the world as the shooter saw it: every other player the shot could reach is put
back where the history (g_nethistory.c) had them at the shooter's command time, with their skeleton posed as it was
then, the trace runs, and everyone is put back before any damage is applied. Other JKA mods with a rewind move the
box and a few animation fields; the mesh test then runs on the present pose at a past place. Here the bones
themselves go back, and the engine poses them at that past time (G2API_BoneState, G2TraceTime).

  g_netRewind 0      off (default): traces as stock
              1      shadow: traces as stock, and also rewound; counts the shots whose result would change
              2      on: the rewound trace decides the hit
  g_netRewindMs 125  the most a shot is rewound, ms; a shooter whose command is older leads the rest. Up to it, a shot
                     is judged where the shooter saw the target ("aim where you see", Unlagged's rule; owner,
                     2026-12-09). 125 covers a command 125 ms old on arrival: a 97 ms ping, as the drawing delay
                     and the wait for a server frame add about 28 ms. -1: the rule missiles use (g_netMissileFloor and
                     g_netMissileCap), so a player leads instant-hit and projectile weapons alike (2026-12-08; with
                     other players drawn as they were, that is an 18-33 u lead on a strafing target at 97 ms,
                     measured 2026-12-09)
  g_netRewindBox 1   (lab) rewind the box and yaw only, as other mods do, to compare

The rewind time is the shooter's command time, not that less an interpolation delay: the client stamps each command
with the time it draws other players at (netcode design, Layer E). Bots are never rewound for: they have no latency.

g_netRewindLab <ms> (lab, with g_netHistory 1) replays real shots <ms> later; see LabFireLive below. A line a second:
  netrewind lab 100 ms, bone -1: 300 shots (120 hit live)  stock agree ..  box agree ..  pose agree .. missed ..
  falsehit .. err ..   (err: mean distance from the live hit point, u)
g_netRewindLabBots <ms> (lab) lets bots shoot as humans at that ping would and hands them the disruptor, so real
disruptor shots take the rewind; with it set, every rewind also checks that each player is put back exactly:
  netrewind putback: 40 players checked, 0 not exactly back
=========================================================================
*/

#include "g_local.h"
#include "g_nethistory.h"
#include "g_netping.h"
#include "g_netrewind.h"
#include "g_netmissile.h"

static vmCvar_t	g_netRewind, g_netRewindMs, g_netRewindBox, g_netRewindLab, g_netRewindLabBolt, g_netRewindLabBots;
static qboolean	nrTimeImport, nrClockImport, nrPoseImport;

#define NR_POSE_BYTES	6144

typedef struct {
	qboolean	moved;
	vec3_t		origin, mins, maxs;
	float		yaw;
	int			poseBytes;
	byte		pose[NR_POSE_BYTES];
	int			saber;			// the held saber's box entity moved with them (number + 1), 0 none
	vec3_t		saberOrigin;
} nrSaved_t;

static nrSaved_t	nrSaved[MAX_CLIENTS];
static int			nrDepth;

static struct {
	int		windowStart, shots, changed, rewound, rewoundMs, rewoundMax;
	int		labShots, labLiveHits, labAgree[3], labMissed[3], labFalseHit[3], labErrN[3], labBlocked[3], checked, notBack;
	float	labErr[3];
} nrStat;

void G_NetRewindInit( void ) {
	trap->Cvar_Register( &g_netRewind, "g_netRewind", "0", CVAR_ARCHIVE | CVAR_SERVERINFO );
	trap->Cvar_Register( &g_netRewindMs, "g_netRewindMs", "125", CVAR_ARCHIVE );
	trap->Cvar_Register( &g_netRewindBox, "g_netRewindBox", "0", CVAR_NONE );
	trap->Cvar_Register( &g_netRewindLab, "g_netRewindLab", "0", CVAR_NONE );
	trap->Cvar_Register( &g_netRewindLabBolt, "g_netRewindLabBolt", "0", CVAR_NONE );
	trap->Cvar_Register( &g_netRewindLabBots, "g_netRewindLabBots", "0", CVAR_NONE );
	nrPoseImport = trap->Cvar_VariableIntegerValue( "sv_g2BoneStateImport" ) == 1;
	nrTimeImport = trap->Cvar_VariableIntegerValue( "sv_g2TraceTimeImport" ) == 1;
	nrClockImport = trap->Cvar_VariableIntegerValue( "sv_g2ClockImport" ) == 1;
	memset( nrSaved, 0, sizeof( nrSaved ) );
	memset( &nrStat, 0, sizeof( nrStat ) );
	nrDepth = 0;
}

static qboolean Rewindable( gentity_t *ent ) {
	return ent->inuse && ent->client && ent->client->pers.connected == CON_CONNECTED &&
		ent->client->sess.sessionTeam != TEAM_SPECTATOR && ent->r.linked && ent->ghoul2;
}

// does the segment, swept by a box of halfwidth r, meet the box at origin?
static qboolean SegmentMeetsBox( const vec3_t start, const vec3_t end, float r, const vec3_t origin, const vec3_t mins,
	const vec3_t maxs );

// a held saber's box (moved with its holder in Move) can reach past the holder's own: the segment meets it now, or
// where it goes with the holder at the past place (the turn left out, so with 16 u to spare)
static qboolean SaberMeets( gentity_t *ent, const nhAt_t *at, const vec3_t start, const vec3_t end, float r ) {
	gentity_t	*saber;
	vec3_t		then;

	if ( !ent->client || ent->client->ps.saberEntityNum <= 0 || ent->client->ps.saberEntityNum >= ENTITYNUM_WORLD ||
			ent->client->ps.saberInFlight ) {
		return qfalse;
	}
	saber = &g_entities[ent->client->ps.saberEntityNum];
	if ( !saber->inuse || saber->r.ownerNum != ent->s.number || !( saber->r.contents & CONTENTS_LIGHTSABER ) ) {
		return qfalse;
	}
	if ( SegmentMeetsBox( start, end, r, saber->r.currentOrigin, saber->r.mins, saber->r.maxs ) ) {
		return qtrue;
	}
	VectorSubtract( saber->r.currentOrigin, ent->r.currentOrigin, then );
	VectorAdd( then, at->origin, then );
	return SegmentMeetsBox( start, end, r + 16, then, saber->r.mins, saber->r.maxs );
}

static qboolean SegmentMeetsBox( const vec3_t start, const vec3_t end, float r, const vec3_t origin, const vec3_t mins,
	const vec3_t maxs ) {
	float	t0 = 0, t1 = 1;
	int		i;

	for ( i = 0; i < 3; i++ ) {
		float lo = origin[i] + mins[i] - r - 8, hi = origin[i] + maxs[i] + r + 8;	// 8: a limb past the box
		float d = end[i] - start[i];
		if ( fabs( d ) < 0.0001f ) {
			if ( start[i] < lo || start[i] > hi ) {
				return qfalse;
			}
		} else {
			float a = ( lo - start[i] ) / d, b = ( hi - start[i] ) / d;
			if ( a > b ) { float t = a; a = b; b = t; }
			if ( a > t0 ) t0 = a;
			if ( b < t1 ) t1 = b;
			if ( t0 > t1 ) {
				return qfalse;
			}
		}
	}
	return qtrue;
}

static void Move( gentity_t *ent, const nhAt_t *at, qboolean pose ) {
	nrSaved_t *s = &nrSaved[ent->s.number];

	s->moved = qtrue;
	VectorCopy( ent->r.currentOrigin, s->origin );
	VectorCopy( ent->r.mins, s->mins );
	VectorCopy( ent->r.maxs, s->maxs );
	s->yaw = ent->s.apos.trBase[YAW];
	s->poseBytes = 0;
	if ( pose && nrPoseImport && at->poseBytes > 0 ) {
		s->poseBytes = trap->G2API_BoneState( ent->ghoul2, s->pose, NR_POSE_BYTES, 0 );
		if ( s->poseBytes > 0 ) {
			trap->G2API_BoneState( ent->ghoul2, (void *)at->pose, at->poseBytes, 1 );
		} else {
			s->poseBytes = 0;
		}
	}
	// the held saber's box (w_saber.c: a box around the blades, solid to blaster bolts as CONTENTS_LIGHTSABER) goes
	// with its owner: turned about them by the yaw they turned, and moved as they moved. The blades keep their
	// present angle within it.
	s->saber = 0;
	if ( ent->client && ent->client->ps.saberEntityNum > 0 && ent->client->ps.saberEntityNum < ENTITYNUM_WORLD &&
			!ent->client->ps.saberInFlight ) {
		gentity_t *saber = &g_entities[ent->client->ps.saberEntityNum];

		if ( saber->inuse && saber->r.ownerNum == ent->s.number && ( saber->r.contents & CONTENTS_LIGHTSABER ) ) {
			const float	turn = DEG2RAD( AngleSubtract( at->yaw, ent->s.apos.trBase[YAW] ) );
			const float	c = cosf( turn ), sn = sinf( turn );
			vec3_t		rel;

			s->saber = saber->s.number + 1;
			VectorCopy( saber->r.currentOrigin, s->saberOrigin );
			VectorSubtract( saber->r.currentOrigin, ent->r.currentOrigin, rel );
			saber->r.currentOrigin[0] = at->origin[0] + rel[0] * c - rel[1] * sn;
			saber->r.currentOrigin[1] = at->origin[1] + rel[0] * sn + rel[1] * c;
			saber->r.currentOrigin[2] = at->origin[2] + rel[2];
			trap->LinkEntity( (sharedEntity_t *)saber );
		}
	}
	VectorCopy( at->origin, ent->r.currentOrigin );
	VectorCopy( at->mins, ent->r.mins );
	VectorCopy( at->maxs, ent->r.maxs );
	ent->s.apos.trBase[YAW] = at->yaw;
	trap->LinkEntity( (sharedEntity_t *)ent );
}

static void PutBack( void ) {
	int i;

	for ( i = 0; i < MAX_CLIENTS; i++ ) {
		nrSaved_t	*s = &nrSaved[i];
		gentity_t	*ent = &g_entities[i];

		if ( !s->moved ) {
			continue;
		}
		if ( s->poseBytes > 0 ) {
			trap->G2API_BoneState( ent->ghoul2, s->pose, s->poseBytes, 1 );
		}
		VectorCopy( s->origin, ent->r.currentOrigin );
		VectorCopy( s->mins, ent->r.mins );
		VectorCopy( s->maxs, ent->r.maxs );
		ent->s.apos.trBase[YAW] = s->yaw;
		trap->LinkEntity( (sharedEntity_t *)ent );
		if ( s->saber ) {
			gentity_t *saber = &g_entities[s->saber - 1];

			VectorCopy( s->saberOrigin, saber->r.currentOrigin );
			trap->LinkEntity( (sharedEntity_t *)saber );
			s->saber = 0;
		}
		s->moved = qfalse;
	}
	if ( nrTimeImport ) {
		trap->G2TraceTime( 0 );
	}
}

// Lab check that putting back is exact: every player's box, yaw and bones before a rewind against after it.
typedef struct {
	vec3_t	origin, mins, maxs, absmin, absmax;
	float	yaw;
	int		poseBytes;
	byte	pose[NR_POSE_BYTES];
} nrSnap_t;

static nrSnap_t	nrSnapBefore[MAX_CLIENTS], nrSnapAfter;

static void Snap( gentity_t *ent, nrSnap_t *n ) {
	VectorCopy( ent->r.currentOrigin, n->origin );
	VectorCopy( ent->r.mins, n->mins );
	VectorCopy( ent->r.maxs, n->maxs );
	VectorCopy( ent->r.absmin, n->absmin );
	VectorCopy( ent->r.absmax, n->absmax );
	n->yaw = ent->s.apos.trBase[YAW];
	n->poseBytes = nrPoseImport ? trap->G2API_BoneState( ent->ghoul2, n->pose, NR_POSE_BYTES, 0 ) : 0;
}

static void SnapAll( void ) {
	int i;
	for ( i = 0; i < level.maxclients; i++ ) {
		if ( Rewindable( &g_entities[i] ) ) {
			Snap( &g_entities[i], &nrSnapBefore[i] );
		}
	}
}

static void SnapCompare( void ) {
	int i;
	for ( i = 0; i < level.maxclients; i++ ) {
		nrSnap_t *b = &nrSnapBefore[i], *a = &nrSnapAfter;
		if ( !Rewindable( &g_entities[i] ) ) {
			continue;
		}
		Snap( &g_entities[i], a );
		nrStat.checked++;
		if ( !VectorCompare( a->origin, b->origin ) || !VectorCompare( a->mins, b->mins ) ||
				!VectorCompare( a->maxs, b->maxs ) || !VectorCompare( a->absmin, b->absmin ) ||
				!VectorCompare( a->absmax, b->absmax ) || a->yaw != b->yaw || a->poseBytes != b->poseBytes ||
				memcmp( a->pose, b->pose, Q_max( 0, a->poseBytes ) ) ) {
			nrStat.notBack++;
		}
	}
}

// Move every player but the shooter whose present or past box the shot can meet. Returns the time used, 0 if none.
static int Rewind( int shooter, int time, const vec3_t start, const vec3_t end, float r, qboolean pose, int only ) {
	gentity_t	*ent;
	nhAt_t		at;
	int			i, used = 0;

	for ( i = 0, ent = g_entities; i < level.maxclients; i++, ent++ ) {
		if ( i == shooter || ( only >= 0 && i != only ) || !Rewindable( ent ) || !G_NetHistoryAt( i, time, shooter, &at ) ) {
			continue;
		}
		if ( !SegmentMeetsBox( start, end, r, ent->r.currentOrigin, ent->r.mins, ent->r.maxs ) &&
				!SegmentMeetsBox( start, end, r, at.origin, at.mins, at.maxs ) && !SaberMeets( ent, &at, start, end, r ) ) {
			continue;
		}
		Move( ent, &at, pose );
		used = at.time;
	}
	if ( used && pose && nrTimeImport ) {
		trap->G2TraceTime( time );
	}
	return used;
}

// For other modules (g_netmissile.c): move every player but skip whose present or past box the segment can reach,
// within r, to time; with pose, their bones too (unless g_netRewindBox). Returns the time used, 0 if none moved. Always follow with
// G_NetRewindPutBack before anything else touches the players.
int G_NetRewindSegment( int skip, int time, const vec3_t start, const vec3_t end, float r, qboolean pose ) {
	trap->Cvar_Update( &g_netRewindBox );
	return Rewind( skip, time, start, end, r, pose && !g_netRewindBox.integer, -1 );
}

void G_NetRewindPutBack( void ) {
	PutBack();
}

static int RewindTime( gentity_t *shooter ) {
	int t, ping;

	if ( !shooter || !shooter->client ) {
		return 0;
	}
	if ( shooter->r.svFlags & SVF_BOT ) {
		if ( g_netRewindLabBots.integer <= 0 ) {
			return 0;	// bots see the present
		}
		t = level.time - g_netRewindLabBots.integer;	// lab: a bot shoots as a human at that ping would
		ping = g_netRewindLabBots.integer;
	} else {
		t = shooter->client->pers.cmd.serverTime;
		ping = G_NetPing( shooter->client );	// the true ping (g_netping.c)
	}
	if ( g_netRewindMs.integer >= 0 || ( shooter->r.svFlags & SVF_BOT ) ) {
		t = Q_max( t, level.time - ( g_netRewindMs.integer >= 0 ? g_netRewindMs.integer : G_NetCreditMost( ping ) ) );
	} else {
		t = G_NetCreditStart( t, ping );	// as a credited missile starts: the same lead for every weapon
	}
	return t < level.time ? t : 0;
}

void G_RewindTrace( gentity_t *shooter, trace_t *results, const vec3_t start, const vec3_t mins, const vec3_t maxs,
	const vec3_t end, int passEntityNum, int contentmask, int g2TraceFlags, int useLod ) {
	trace_t	rewound;
	int		time;
	float	r = 0;

	trap->Trace( results, start, mins, maxs, end, passEntityNum, contentmask, qfalse, g2TraceFlags, useLod );
	if ( !g_netRewind.integer || !G_NetHistoryOn() || nrDepth || !( time = RewindTime( shooter ) ) ) {
		return;
	}
	if ( mins && maxs ) {
		r = Q_max( Q_max( fabs( mins[0] ), fabs( maxs[0] ) ), Q_max( fabs( mins[2] ), fabs( maxs[2] ) ) );
	}
	nrDepth++;
	if ( g_netRewindLabBots.integer > 0 ) {
		SnapAll();
	}
	if ( Rewind( shooter->s.number, time, start, end, r, !g_netRewindBox.integer, -1 ) ) {
		trap->Trace( &rewound, start, mins, maxs, end, passEntityNum, contentmask, qfalse, g2TraceFlags, useLod );
		PutBack();
		if ( g_netRewindLabBots.integer > 0 ) {
			SnapCompare();
		}
		nrStat.rewound++;
		nrStat.rewoundMs += level.time - time;
		nrStat.rewoundMax = Q_max( nrStat.rewoundMax, level.time - time );
		if ( rewound.entityNum != results->entityNum ) {
			nrStat.changed++;
		}
		if ( g_netRewind.integer >= 2 ) {
			*results = rewound;
		}
	}
	nrDepth--;
	nrStat.shots++;
}

// The lab replays real shots. Each frame, for every bot, it fires a ray live: from 300 u in front of the bot at one
// of its bones (head, right forearm, left shin, chest; g_netRewindLabBolt -1 cycles), moved by up to 12 u so edges and
// near misses are tested too. It keeps what that ray hit and where. <ms> later it fires the same ray three ways: as
// stock, with the bot's box and yaw rewound, and with the box, yaw and pose rewound. A way agrees when it hits what the
// live ray hit, within 1 u of the same point (or misses the bot, as the live ray did).
#define NR_LAB_KEEP	40

typedef struct {
	int		time;
	vec3_t	start, end, hitPos;
	int		hit;				// 1: the live ray hit this bot
} nrLabShot_t;

static nrLabShot_t	nrLab[MAX_CLIENTS][NR_LAB_KEEP];

static qboolean BonePos( gentity_t *ent, const char *bone, vec3_t out ) {
	vec3_t		angles;
	mdxaBone_t	m;
	int			b = trap->G2API_AddBolt( ent->ghoul2, 0, bone );	// adding a bolt changes no pose and no hit

	VectorSet( angles, 0, ent->s.apos.trBase[YAW], 0 );
	if ( nrClockImport ) {
		trap->G2API_SetTime( level.time, 0 );
	}
	if ( b < 0 || !trap->G2API_GetBoltMatrix( ent->ghoul2, 0, b, &m, angles, ent->r.currentOrigin, level.time, NULL,
			ent->modelScale ) ) {
		return qfalse;
	}
	BG_GiveMeVectorFromMatrix( &m, ORIGIN, out );
	return qtrue;
}

static void LabTrace( trace_t *tr, const nrLabShot_t *s ) {
	const int flags = G2TRFLAG_DOGHOULTRACE | G2TRFLAG_GETSURFINDEX | G2TRFLAG_THICK | G2TRFLAG_HITCORPSES;
	trap->Trace( tr, s->start, NULL, NULL, s->end, ENTITYNUM_NONE, MASK_SHOT, qfalse, flags, g_g2TraceLod.integer );
}

static void LabFireLive( gentity_t *ent ) {
	static const char	*bones[4] = { "cranium", "rradius", "ltibia", "thoracic" };
	static int			turn;
	nrLabShot_t			*s = &nrLab[ent->s.number][( level.time / 25 ) % NR_LAB_KEEP];
	int					pick = g_netRewindLabBolt.integer < 0 ? ( turn++ & 3 ) : Com_Clampi( 0, 3, g_netRewindLabBolt.integer );
	vec3_t				aim, fwd, dir;
	trace_t				tr;
	int					i;

	s->time = 0;
	if ( !BonePos( ent, bones[pick], aim ) ) {
		return;
	}
	for ( i = 0; i < 3; i++ ) {
		aim[i] += Q_flrand( -12, 12 );
	}
	AngleVectors( tv( 0, ent->s.apos.trBase[YAW] + Q_flrand( -60, 60 ), 0 ), fwd, NULL, NULL );
	VectorMA( aim, 300, fwd, s->start );
	VectorSubtract( aim, s->start, dir );
	VectorNormalize( dir );
	VectorMA( aim, 64, dir, s->end );
	trap->Trace( &tr, s->start, NULL, NULL, s->end, ENTITYNUM_NONE, MASK_SOLID, qfalse, 0, 0 );
	if ( tr.fraction < 1 || tr.startsolid ) {
		return;	// a wall in the way
	}
	LabTrace( &tr, s );
	if ( tr.entityNum != ENTITYNUM_NONE && tr.entityNum != ent->s.number ) {
		return;	// something else in the way: not a shot at this bot
	}
	s->hit = tr.entityNum == ent->s.number;
	VectorCopy( tr.endpos, s->hitPos );
	s->time = level.time;
}

static void LabReplay( gentity_t *ent, int ms ) {
	int			c = ent->s.number, way;
	nrLabShot_t	*s = &nrLab[c][( ( level.time - ms ) / 25 ) % NR_LAB_KEEP];
	nhAt_t		at;
	trace_t		tr;

	if ( s->time != level.time - ms || !G_NetHistoryAt( c, s->time, -1, &at ) || at.time != s->time ) {
		return;
	}
	nrStat.labShots++;
	nrStat.labLiveHits += s->hit;
	for ( way = 0; way < 3; way++ ) {
		if ( way ) {
			SnapAll();
			Rewind( -1, s->time, s->start, s->end, 0, way == 2, c );
		}
		LabTrace( &tr, s );
		if ( way ) {
			PutBack();
			SnapCompare();
		}
		if ( tr.entityNum == c ) {
			float d = Distance( tr.endpos, s->hitPos );
			if ( s->hit && d <= 1 ) {
				nrStat.labAgree[way]++;
			}
			if ( s->hit ) {
				nrStat.labErr[way] += d;
				nrStat.labErrN[way]++;
			} else {
				nrStat.labFalseHit[way]++;
			}
		} else if ( !s->hit ) {
			nrStat.labAgree[way]++;
		} else {
			nrStat.labMissed[way]++;
			nrStat.labBlocked[way] += tr.entityNum != ENTITYNUM_NONE && tr.entityNum != ENTITYNUM_WORLD;
		}
	}
	s->time = 0;
}

void G_NetRewindFrame( void ) {
	gentity_t	*ent;
	int			i;

	trap->Cvar_Update( &g_netRewind );
	trap->Cvar_Update( &g_netRewindMs );
	trap->Cvar_Update( &g_netRewindBox );
	trap->Cvar_Update( &g_netRewindLab );
	trap->Cvar_Update( &g_netRewindLabBolt );
	trap->Cvar_Update( &g_netRewindLabBots );

	if ( g_netRewindLabBots.integer > 0 ) {
		// lab: bots carry the disruptor with ammo, so real disruptor shots go through G_RewindTrace
		for ( i = 0, ent = g_entities; i < level.maxclients; i++, ent++ ) {
			if ( ent->inuse && ent->client && ( ent->r.svFlags & SVF_BOT ) && ent->health > 0 ) {
				ent->client->ps.stats[STAT_WEAPONS] |= 1 << WP_DISRUPTOR;
				ent->client->ps.ammo[AMMO_POWERCELL] = Q_max( ent->client->ps.ammo[AMMO_POWERCELL], 100 );
			}
		}
	}
	if ( g_netRewindLab.integer > 0 && g_netRewindLab.integer < NR_LAB_KEEP * 25 && G_NetHistoryOn() ) {
		for ( i = 0, ent = g_entities; i < level.maxclients; i++, ent++ ) {
			if ( Rewindable( ent ) && ( ent->r.svFlags & SVF_BOT ) && !( ent->s.eFlags & EF_DEAD ) ) {
				LabReplay( ent, g_netRewindLab.integer );
				LabFireLive( ent );
			}
		}
		if ( nrClockImport ) {
			trap->G2API_SetTime( level.previousTime, 0 );
		}
	}
	if ( level.time - nrStat.windowStart >= 1000 ) {
		if ( nrStat.windowStart && nrStat.labShots ) {
			const char *names[3] = { "stock", "box", "pose" };
			int w;
			trap->Print( "netrewind lab %i ms, bone %i: %i shots (%i hit live)", g_netRewindLab.integer,
				g_netRewindLabBolt.integer, nrStat.labShots, nrStat.labLiveHits );
			for ( w = 0; w < 3; w++ ) {
				trap->Print( "  %s agree %i missed %i (blocked %i) falsehit %i err %.1f", names[w], nrStat.labAgree[w],
					nrStat.labMissed[w], nrStat.labBlocked[w], nrStat.labFalseHit[w],
					nrStat.labErrN[w] ? nrStat.labErr[w] / nrStat.labErrN[w] : 0.0f );
			}
			trap->Print( "\n" );
		}
		if ( nrStat.windowStart && nrStat.shots && g_netRewind.integer == 1 ) {
			trap->Print( "netrewind shadow: %i shots, %i rewound (mean %i ms, most %i ms), %i would change\n", nrStat.shots,
				nrStat.rewound, nrStat.rewound ? nrStat.rewoundMs / nrStat.rewound : 0, nrStat.rewoundMax, nrStat.changed );
		}
		if ( nrStat.windowStart && nrStat.checked ) {
			trap->Print( "netrewind putback: %i players checked, %i not exactly back\n", nrStat.checked, nrStat.notBack );
		}
		memset( &nrStat, 0, sizeof( nrStat ) );
		nrStat.windowStart = level.time;
	}
}
