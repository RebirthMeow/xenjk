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
Position and pose history (netcode design Layer E)

g_netHistory 1 (default: the rewinds read it) keeps, for every player, the last NH_FRAMES server frames of what a hit test reads: the trace's origin
and box, the yaw it poses the model with, the model scale, contents and dead flag, and what poses each bone of the
skeleton (the engine's G2API_BoneState). Keyed on level.time, so accelerated and replayed worlds keep it. Recording
only: nothing here changes a hit, a movement or a snapshot. A rewind will read it.

Each entry also carries:
  - the spawn count and teleport bit, so a rewind never crosses a respawn or a teleport;
  - NHF_GUESS: a human whose command time did not move since the last frame. The position is where the server left
    the player, not where their own commands put them, so a rewind to it is a guess.

g_netHistory 2 also prints the records a second and the time they took.

g_netRewindDrawn 1 (default 0, in serverinfo) places a rewound player where the shooter's client drew them. With
g_smoothClients 1 (the stock server default) each player is sent as of their last command with their velocity
(TR_LINEAR_STOP, up to 50 ms), and a client with cg_smoothClients 1 (the stock client default) draws them pushed
forward along it: measured, about 16 u ahead of the server's place at run speed. The entry keeps the sent
trajectory, and the rewind evaluates the two frames around the shot's time each at its own frame's time and lerps
between them, as CG_InterpolateEntityPosition does for a TR_LINEAR_STOP player (each snapshot's push is fixed at that
snapshot's time); past the newest frame, the newest evaluated at the shot's time, as the client does without a next
snapshot. This assumes the client gets a snapshot every server frame (snaps at sv_fps). A client that does not push forward (cg_smoothClients 0
in its userinfo; xenjk's cgame sends it) and bots keep the lerped place. Applies to the hitscan rewind and the
missile catch-up alike.

g_netHistoryCheck N (lab, needs g_netHistory 1; -N is the control, which skips putting the old bones back) checks the pose round trip each frame: it keeps three bolt positions
(head, right hand, left foot) measured live when each frame was recorded; N frames later it puts that frame's bones
back, measures the bolts again at that frame's time and compares; then it puts the present back and checks that the
present bolts are unchanged. It also checks that recording leaves every bone as it was. One console line a second:

  nethistory check: 320 poses, error max 0.000 u, present max 0.000 u, head bolt reach 40.0 u, record changed 0,
  size fails 0, 16 ms

Portable: nothing here depends on Bot2 or other xenjk systems; three one-line hooks (G_InitGame, G_RunFrame,
ClientDisconnect) and the engine's G2API_BoneState (ghoul2/G2_bonestate.cpp, announced by sv_g2BoneStateImport).
=========================================================================
*/

#include "g_local.h"
#include "bot2_present.h"
#include "g_nethistory.h"
#include "g_nettable.h"

#define NH_FRAMES		32			// 800 ms at sv_fps 40; the design asks for 400
#define NH_POSE_BYTES	6144		// a player's bone states are about 2 KB

#define NHF_USED		1
#define NHF_GUESS		2
#define NHF_DEAD		4
#define NHF_NOPOSE		8			// the bones did not fit, or no engine support

typedef struct {
	int		time;					// level.time at the end of the frame
	int		flags;
	int		spawnCount;
	int		teleportBit;
	int		commandTime;
	vec3_t	origin, mins, maxs;		// r.currentOrigin, r.mins, r.maxs
	trajectory_t	pos;			// s.pos as the frame's snapshot sends it
	float	yaw;					// s.apos.trBase[YAW]: the trace poses a client with yaw only
	vec3_t	scale;					// modelScale
	int		contents;
	vec3_t	bolts[3];				// lab: head, right hand, left foot, measured live
	int		poseBytes;
	byte	pose[NH_POSE_BYTES];
} nhEntry_t;

static nhEntry_t	nh[MAX_CLIENTS][NH_FRAMES];
static int			nhHead[MAX_CLIENTS];		// next slot to write

static vmCvar_t		g_netHistory, g_netHistoryCheck, g_netRewindDrawn;
static qboolean		nhImport, nhClockImport;

static struct {
	int		windowStart, poses, records, recordChanged, sizeFails, msec;
	float	errMax, presentMax, reach;
} nhStat;

static byte nhTmpA[NH_POSE_BYTES], nhTmpB[NH_POSE_BYTES];

void G_NetHistoryInit( void ) {
	trap->Cvar_Register( &g_netHistory, "g_netHistory", "1", CVAR_ARCHIVE );
	trap->Cvar_Register( &g_netHistoryCheck, "g_netHistoryCheck", "0", CVAR_NONE );
	trap->Cvar_Register( &g_netRewindDrawn, "g_netRewindDrawn", "0", CVAR_ARCHIVE | CVAR_SERVERINFO );
	nhImport = trap->Cvar_VariableIntegerValue( "sv_g2BoneStateImport" ) == 1;
	nhClockImport = trap->Cvar_VariableIntegerValue( "sv_g2ClockImport" ) == 1;
	memset( nh, 0, sizeof( nh ) );
	memset( nhHead, 0, sizeof( nhHead ) );
	memset( &nhStat, 0, sizeof( nhStat ) );
}

void G_NetHistoryClear( int clientNum ) {
	if ( clientNum >= 0 && clientNum < MAX_CLIENTS ) {
		memset( nh[clientNum], 0, sizeof( nh[clientNum] ) );
		nhHead[clientNum] = 0;
	}
}

qboolean G_NetHistoryOn( void ) {
	return g_netHistory.integer != 0;	// without the engine's bone call it holds boxes only (NHF_NOPOSE)
}

// whether viewer's client draws other players pushed forward along their sent velocity (see g_netRewindDrawn); read
// from the userinfo once a frame per viewer, since a missile's catch-up asks for every player at every step
static qboolean DrawsAhead( int viewer ) {
	static int		readAt[MAX_CLIENTS];
	static qboolean	ahead[MAX_CLIENTS];
	char			info[MAX_INFO_STRING];
	const char		*v;

	if ( !g_netRewindDrawn.integer || viewer < 0 || viewer >= MAX_CLIENTS || !g_entities[viewer].client ||
			( g_entities[viewer].r.svFlags & SVF_BOT ) ) {
		return qfalse;
	}
	if ( readAt[viewer] != level.time ) {
		trap->GetUserinfo( viewer, info, sizeof( info ) );
		v = Info_ValueForKey( info, "cg_smoothClients" );
		ahead[viewer] = !v[0] || atoi( v ) != 0;		// not sent: the stock client's default, 1
		readAt[viewer] = level.time;
	}
	return ahead[viewer];
}

qboolean G_NetHistoryAt( int clientNum, int time, int viewer, nhAt_t *out ) {
	gentity_t	*ent = &g_entities[clientNum];
	qboolean	drawn = DrawsAhead( viewer );
	nhEntry_t	*newer = NULL, *e;
	int			k;
	float		f;

	if ( clientNum < 0 || clientNum >= MAX_CLIENTS || !ent->client ) {
		return qfalse;
	}
	// walk back from the newest frame, staying in the present life and past no teleport
	for ( k = 1; k <= NH_FRAMES; k++ ) {
		e = &nh[clientNum][( nhHead[clientNum] + NH_FRAMES - k ) % NH_FRAMES];
		if ( !( e->flags & NHF_USED ) ||
				e->spawnCount != ent->client->ps.persistant[PERS_SPAWN_COUNT] ||
				e->teleportBit != ( ent->client->ps.eFlags & EF_TELEPORT_BIT ) ) {
			break;
		}
		if ( e->time <= time ) {
			break;
		}
		newer = e;
	}
	if ( k > NH_FRAMES || !( e->flags & NHF_USED ) ||
			e->spawnCount != ent->client->ps.persistant[PERS_SPAWN_COUNT] ||
			e->teleportBit != ( ent->client->ps.eFlags & EF_TELEPORT_BIT ) || e->time > time ) {
		// nothing at or before time in this life: the oldest frame kept
		if ( !newer ) {
			return qfalse;
		}
		e = newer;
		newer = NULL;
		time = e->time;
	}
	out->time = time;
	out->pose = ( e->flags & NHF_NOPOSE ) ? NULL : e->pose;		// a frame without a pose still has its box
	out->poseBytes = ( e->flags & NHF_NOPOSE ) ? 0 : e->poseBytes;
	out->flags = e->flags;
	VectorCopy( e->mins, out->mins );
	VectorCopy( e->maxs, out->maxs );
	if ( drawn && newer && newer->time > e->time ) {
		// each snapshot's sent trajectory at its own time, lerped (CG_InterpolateEntityPosition)
		vec3_t a, b;

		f = (float)( time - e->time ) / (float)( newer->time - e->time );
		BG_EvaluateTrajectory( &e->pos, e->time, a );
		BG_EvaluateTrajectory( &newer->pos, newer->time, b );
		out->origin[0] = a[0] + f * ( b[0] - a[0] );
		out->origin[1] = a[1] + f * ( b[1] - a[1] );
		out->origin[2] = a[2] + f * ( b[2] - a[2] );
		out->yaw = LerpAngle( e->yaw, newer->yaw, f );
		out->flags |= newer->flags & NHF_GUESS;
	} else if ( drawn ) {
		// past the newest frame: the client has no next snapshot and evaluates the newest at its time
		BG_EvaluateTrajectory( &e->pos, time, out->origin );
		out->yaw = e->yaw;
	} else if ( newer && newer->time > e->time ) {
		f = (float)( time - e->time ) / (float)( newer->time - e->time );
		out->origin[0] = e->origin[0] + f * ( newer->origin[0] - e->origin[0] );
		out->origin[1] = e->origin[1] + f * ( newer->origin[1] - e->origin[1] );
		out->origin[2] = e->origin[2] + f * ( newer->origin[2] - e->origin[2] );
		out->yaw = LerpAngle( e->yaw, newer->yaw, f );
		out->flags |= newer->flags & NHF_GUESS;
	} else {
		VectorCopy( e->origin, out->origin );
		out->yaw = e->yaw;
	}
	return qtrue;
}

static int SavePose( gentity_t *ent, byte *buf ) {
	if ( !nhImport || !ent->ghoul2 ) {
		return 0;
	}
	return trap->G2API_BoneState( ent->ghoul2, buf, NH_POSE_BYTES, 0 );
}

static void BoltsAt( gentity_t *ent, int time, const vec3_t origin, float yaw, const vec3_t scale, vec3_t out[3] ) {
	const int	bolts[3] = { ent->client->renderInfo.headBolt, ent->client->renderInfo.handRBolt,
							 ent->client->renderInfo.footLBolt };
	vec3_t		angles;
	mdxaBone_t	m;
	int			i;

	VectorSet( angles, 0, yaw, 0 );
	if ( nhClockImport ) {
		trap->G2API_SetTime( time, 0 );		// GetBoltMatrix poses at the Ghoul2 clock, not at the time it is given
	}
	for ( i = 0; i < 3; i++ ) {
		VectorClear( out[i] );
		if ( bolts[i] >= 0 && trap->G2API_GetBoltMatrix( ent->ghoul2, 0, bolts[i], &m, angles, origin, time, NULL,
				(float *)scale ) ) {
			BG_GiveMeVectorFromMatrix( &m, ORIGIN, out[i] );
		}
	}
}

static float BoltsError( vec3_t a[3], vec3_t b[3] ) {
	float	e = 0;
	int		i;

	for ( i = 0; i < 3; i++ ) {
		e = Q_max( e, Distance( a[i], b[i] ) );
	}
	return e;
}

static void Record( gentity_t *ent, qboolean check ) {
	int			c = ent->s.number;
	nhEntry_t	*prev = &nh[c][( nhHead[c] + NH_FRAMES - 1 ) % NH_FRAMES];
	nhEntry_t	*e = &nh[c][nhHead[c]];
	int			n;

	e->time = level.time;
	e->flags = NHF_USED;
	e->spawnCount = ent->client->ps.persistant[PERS_SPAWN_COUNT];
	e->teleportBit = ent->client->ps.eFlags & EF_TELEPORT_BIT;
	e->commandTime = ent->client->ps.commandTime;
	if ( !( ent->r.svFlags & SVF_BOT ) && ( prev->flags & NHF_USED ) && prev->spawnCount == e->spawnCount &&
			prev->commandTime == e->commandTime ) {
		e->flags |= NHF_GUESS;
	}
	if ( ent->s.eFlags & EF_DEAD ) {
		e->flags |= NHF_DEAD;
	}
	VectorCopy( ent->r.currentOrigin, e->origin );
	e->pos = ent->s.pos;
	e->yaw = ent->s.apos.trBase[YAW];
	if ( Bot2_PresentAt( c, e->origin, &e->yaw ) && e->pos.trType == TR_INTERPOLATE ) {	// bot_smoothShow: where the snapshot shows it
		VectorCopy( e->origin, e->pos.trBase );
	}
	VectorCopy( ent->r.mins, e->mins );
	VectorCopy( ent->r.maxs, e->maxs );
	VectorCopy( ent->modelScale, e->scale );
	e->contents = ent->r.contents;

	n = SavePose( ent, e->pose );
	if ( n > 0 ) {
		e->poseBytes = n;
	} else {
		e->poseBytes = 0;
		e->flags |= NHF_NOPOSE;
		if ( n < 0 ) {
			nhStat.sizeFails++;
		}
	}
	if ( check && n > 0 ) {
		BoltsAt( ent, e->time, e->origin, e->yaw, e->scale, e->bolts );
		// recording must leave every bone as it was
		if ( SavePose( ent, nhTmpA ) != n || memcmp( nhTmpA, e->pose, n ) ) {
			nhStat.recordChanged++;
		}
	}
	nhHead[c] = ( nhHead[c] + 1 ) % NH_FRAMES;
	nhStat.records++;
}

static void Check( gentity_t *ent, int back, qboolean control ) {
	int			c = ent->s.number;
	nhEntry_t	*e = &nh[c][( nhHead[c] + NH_FRAMES - 1 - back ) % NH_FRAMES];
	vec3_t		then[3], before[3], after[3];
	int			n;

	if ( !( e->flags & NHF_USED ) || ( e->flags & NHF_NOPOSE ) || e->time >= level.time ||
			e->spawnCount != ent->client->ps.persistant[PERS_SPAWN_COUNT] ) {
		return;
	}
	n = SavePose( ent, nhTmpB );
	if ( n <= 0 ) {
		return;
	}
	BoltsAt( ent, level.time, ent->r.currentOrigin, ent->s.apos.trBase[YAW], ent->modelScale, before );
	// control: leave the present bones in place, so the error shows what putting the old ones back is worth
	if ( control || trap->G2API_BoneState( ent->ghoul2, e->pose, e->poseBytes, 1 ) ) {
		BoltsAt( ent, e->time, e->origin, e->yaw, e->scale, then );
		nhStat.errMax = Q_max( nhStat.errMax, BoltsError( then, e->bolts ) );
		nhStat.reach = Q_max( nhStat.reach, Distance( e->bolts[0], e->origin ) );
		nhStat.poses++;
	}
	trap->G2API_BoneState( ent->ghoul2, nhTmpB, n, 1 );
	BoltsAt( ent, level.time, ent->r.currentOrigin, ent->s.apos.trBase[YAW], ent->modelScale, after );
	nhStat.presentMax = Q_max( nhStat.presentMax, BoltsError( before, after ) );
}

void G_NetHistoryFrame( void ) {
	gentity_t	*ent;
	int			i, start, back;
	qboolean	check;

	trap->Cvar_Update( &g_netHistory );
	trap->Cvar_Update( &g_netHistoryCheck );
	trap->Cvar_Update( &g_netRewindDrawn );
	G_NetTableSetInt( "hist", g_netHistory.integer ? 1 : 0 );
	G_NetTableSetInt( "rwd", g_netRewindDrawn.integer ? 1 : 0 );
	if ( !g_netHistory.integer ) {
		return;
	}
	start = trap->Milliseconds();
	back = Q_min( abs( g_netHistoryCheck.integer ), NH_FRAMES - 1 );
	check = back > 0;

	for ( i = 0, ent = g_entities; i < level.maxclients; i++, ent++ ) {
		if ( !ent->inuse || !ent->client || ent->client->pers.connected != CON_CONNECTED ||
				ent->client->sess.sessionTeam == TEAM_SPECTATOR || !ent->r.linked ) {
			continue;
		}
		if ( check ) {
			Check( ent, back - 1, g_netHistoryCheck.integer < 0 );		// the frame recorded back frames ago, before this one is written
		}
		Record( ent, check );
	}
	if ( check ) {
		trap->G2API_SetTime( level.previousTime, 0 );	// the clock as the engine left it for this frame
	}
	nhStat.msec += trap->Milliseconds() - start;

	if ( ( check || g_netHistory.integer >= 2 ) && level.time - nhStat.windowStart >= 1000 ) {
		if ( nhStat.windowStart && !check ) {
			trap->Print( "nethistory: %i records, size fails %i, %i ms\n", nhStat.records, nhStat.sizeFails, nhStat.msec );
		} else if ( nhStat.windowStart ) {
			trap->Print( "nethistory check%s: %i poses, error max %.3f u, present max %.3f u, head bolt reach %.1f u, "
				"record changed %i, size fails %i, %i ms\n", g_netHistoryCheck.integer < 0 ? " (control, no restore)" : "",
				nhStat.poses, nhStat.errMax, nhStat.presentMax, nhStat.reach, nhStat.recordChanged, nhStat.sizeFails,
				nhStat.msec );
		}
		memset( &nhStat, 0, sizeof( nhStat ) );
		nhStat.windowStart = level.time;
	}
}
