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
Missile flight credited to the shooter (netcode design, Layer F)

A human's missile starts at level.time, the last server frame, when the fire command reaches the server. The shooter
fired it at their command time: what they saw. The difference, measured, is about the shooter's ping plus
25 to 30 ms; it is flight the shooter loses.

With g_netMissileCredit the missile's trajectory starts at the command time instead (no more than g_netMissileCap ms
back). On its first move the missed flight is replayed one server frame at a time, each step traced with the other
players put back where they were at that moment (g_nethistory.c, g_netrewind.c), skeletons included when the engine
has the bone call. It cannot start past a wall or skip through a player: the steps run from the muzzle. Only where
it hits is found in the past: the players are put back first, and the stock impact code (damage, splash, effects)
runs in the present, on the present world.

  g_netMissileCredit 0   off
                     1   stepped catch-up against the history, with poses (default)
                     2   flat head start: the trajectory starts at the command time and the whole skipped flight is
                         traced at once against the present (jaPRO's kind), for comparison
                     3   stepped catch-up with boxes only (the present pose at each past place), for comparison
  g_netMissileCap 64     the most flight credited, ms. With the floor at 45, players up to a 97 ms round trip (true ping
                         106-109) play like 33 ms ones and those above lead by the rest (Ratmod's default is 500)
  (with g_netRewindMs -1 they also bound the hitscan rewind, g_netrewind.c. By default they don't: instant hits are
  judged where the shooter saw the target, while missiles keep this partial credit, so the target still sees a missile
  coming from near the shooter and has time to react)
  g_netMissileFloor 45   -1: credit all the flight lost, up to the cap. 0 or more: credit only the shooter's true ping
                         (g_netping.c) above this, so a shooter plays like one at this ping. The true ping reads about
                         15 ms over the round trip (a command waits for the client's next packet, and the client draws
                         a little behind the newest update). At sv_fps 125 and cl_maxpackets 125 it measured 43-45 at a
                         33 ms round trip at the default 125 fps, 41-44 at 250 fps, and 105-108 at 97 (47-48
                         and 111-113 at sv_fps 40 and 60 fps). So 45 is a 33 ms round trip at any frame rate: players there or below get nothing and play exactly
                         stock (the target never loses a stock player's flight), and a 97 ms one gets 61 to 64 ms
  g_netMissileWeapons 1  1: all the kinds below, so a player leads every weapon the same way (crediting one weapon and not another makes the lead differ by weapon); blaster
                         bolts included, their saber blocks judged with the blocker as they are now. 0: the rocket
                         launcher's primary only

Credited missiles: humans' only (bots have no latency), the weapons' own missiles that fly straight (TR_LINEAR, no
homing or other think) or fall (TR_GRAVITY: the repeater's alt blob, the thermal detonator, the flechette's alt
bombs), their trajectory not changed by the weapon after it was made.
The catch-up steps follow the arc as they follow a line. A fuse runs from the credited start too: the flechette alt's
(its think) and the thermal's (genericValue5) are shortened by the credit, so each goes off where one fired then would.
A bounce found in the catch-up reflects the velocity it had at that moment and goes on from there at that moment, so
the rest of the credited flight is kept after it (G_NetMissileBounceTime). Not credited: homing rockets, trip mines,
det packs, a thermal dropped at death. Needs g_netHistory 1.

  g_netMissileLab 1      one line per human missile: command time, start time, flight lost. Keeps the rocket launcher
                         and rockets on every human, so it changes the game while set.
  g_netMissileLab 2      the replay lab (LabFire below): a line a second of how each way agrees with a live shot
  g_netMissileLab 3      as 1, and a solid body (not sent to clients) 96 u in front of each human: a rocket hits it on
                         its first move, so it is only ever sent as its explosion (the shooter's stand-in must end then)
  g_netMissileLab 4      as 1, and the two-view scene (SceneFind below): a shooter's spot and, 200 to 400 u away, a
                         point at the edge of cover; the human named nmShooter is held at the spot facing the point,
                         the one named nmTarget is put at the point facing the shooter (their cgames do the rest,
                         cg_netMissileScript)
  g_netMissileLabMs 150  how long after the live shot the lab fires its replays

Spread the shooter's client can repeat (g_netSpreadSeed, default 0, in serverinfo)

The random parts of a human's fire (the E-11 alt's and the repeater's spread, the bowcaster primary's bolt speeds and
pitch, the flechette's other four shards, its alt bombs' direction, speed and fuse) come from Q_flrand, a sequence the
client cannot know. With g_netSpreadSeed 1 they come from Q_random seeded with the firing command's time and the
player's number (BG_NetSpreadSeed, bg_netspread.h), drawn in the same order, so the shooter's client draws every
missile where the server makes it (cg_netmissile.c). The draws are as uniform as before; only where the randomness
comes from changes (Ratmod seeds its nailgun the same way). Bots keep Q_flrand.
=========================================================================
*/

#include "g_local.h"
#include "g_nethistory.h"
#include "g_netping.h"
#include "g_netrewind.h"
#include "g_netmissile.h"
#include "bg_netspread.h"
#include "g_nettable.h"

enum { NM_OFF, NM_STEPPED, NM_FLAT, NM_STEPPED_BOX };

typedef struct {
	int		pending;		// 1: launched, credit to decide on the first move; 2: catch-up due on this move
	int		from;			// the time the trajectory starts at once credited
	int		spawnTrTime;	// the start time CreateMissile gave it, to see whether the weapon changed it
	int		mode;
	int		labSample, labArm;	// lab missiles: sample index + 1, and which way
	int		hitTime;		// when the catch-up found the hit (a past step time), else 0
	int		hitFrame;		// the server frame it found it in
	int		hitAt;			// when in the flight the catch-up's hit was (ms, the past or the present segment), else 0
	int		stuck;			// the hit was a step starting inside what it hit, after the muzzle (lab count)
	int		created;		// a human's missile: when the server made it (lab prints)
} nmMissile_t;

static vmCvar_t		g_netMissileCredit, g_netMissileCap, g_netMissileFloor, g_netMissileWeapons, g_netMissileLab, g_netMissileLabMs;
static vmCvar_t		g_netLeadLab;
static vmCvar_t		g_netMissileLabDist, g_netMissileLabOpen;	// the scene's distance and open side (lab 4)
static vmCvar_t		g_netMissileLabCover;	// 0: the scene needs no cover, only open floor both ways (lab 4)
static vmCvar_t		g_netMissileLabArc;		// >0: the shooter aims a lob of this speed (TR_GRAVITY, +40 up) to arrive at the chest
static vmCvar_t		g_netSpreadSeed;
static int			nsSeed;			// the fire's seeded sequence (g_netSpreadSeed)
static qboolean		nsOn;
static nmMissile_t	nm[MAX_GENTITIES];
static qboolean		nmClockImport;

static void LabReset( void );
static void SceneStep( int n, const vec3_t a, const vec3_t b, int time );

static qboolean LabPrints( void ) {
	return g_netMissileLab.integer == 1 || g_netMissileLab.integer == 3 || g_netMissileLab.integer == 4;
}

static int nmdSent[MAX_CLIENTS], nmdSentAt[MAX_CLIENTS];	// AnnounceDelays: the delay sent (+ 1; 0 none) and when

void G_NetMissileInit( void ) {
	trap->Cvar_Register( &g_netMissileCredit, "g_netMissileCredit", "1", CVAR_ARCHIVE | CVAR_SERVERINFO );
	trap->Cvar_Register( &g_netMissileCap, "g_netMissileCap", "64", CVAR_ARCHIVE | CVAR_SERVERINFO );	// the client's drawn rocket needs it
	trap->Cvar_Register( &g_netMissileFloor, "g_netMissileFloor", "45", CVAR_ARCHIVE | CVAR_SERVERINFO );	// and this
	trap->Cvar_Register( &g_netMissileWeapons, "g_netMissileWeapons", "1", CVAR_ARCHIVE );
	trap->Cvar_Register( &g_netMissileLab, "g_netMissileLab", "0", CVAR_NONE );
	trap->Cvar_Register( &g_netMissileLabMs, "g_netMissileLabMs", "150", CVAR_NONE );
	trap->Cvar_Register( &g_netLeadLab, "g_netLeadLab", "0", CVAR_NONE );
	trap->Cvar_Register( &g_netMissileLabDist, "g_netMissileLabDist", "300", CVAR_NONE );
	trap->Cvar_Register( &g_netMissileLabOpen, "g_netMissileLabOpen", "180", CVAR_NONE );
	trap->Cvar_Register( &g_netMissileLabCover, "g_netMissileLabCover", "1", CVAR_NONE );
	trap->Cvar_Register( &g_netMissileLabArc, "g_netMissileLabArc", "0", CVAR_NONE );
	trap->Cvar_Register( NULL, "g_g2TraceLod", "3", CVAR_SERVERINFO );	// the client traces its drawn missile as the server does
	trap->Cvar_Register( &g_netSpreadSeed, "g_netSpreadSeed", "0", CVAR_ARCHIVE | CVAR_SERVERINFO );
	// the client works out a charged fire's strength (bowcaster bolts, thermal speed) only on the command clock
	trap->Cvar_Register( NULL, "g_fixWeaponChargeTime", "1", CVAR_SERVERINFO );
	nmClockImport = trap->Cvar_VariableIntegerValue( "sv_g2ClockImport" ) == 1;
	memset( nm, 0, sizeof( nm ) );
	memset( nmdSent, 0, sizeof( nmdSent ) );
	memset( nmdSentAt, 0, sizeof( nmdSentAt ) );
	LabReset();
}

// FireWeapon, once the muzzle is set: this fire's random draws (G_NetSpread) come from the seeded sequence when
// g_netSpreadSeed is on and a human fires
void G_NetSpreadStart( gentity_t *ent ) {
	trap->Cvar_Update( &g_netSpreadSeed );
	nsOn = g_netSpreadSeed.integer && ent->client && ent->s.number < MAX_CLIENTS && !( ent->r.svFlags & SVF_BOT ) ?
		qtrue : qfalse;
	if ( nsOn ) {
		nsSeed = BG_NetSpreadSeed( ent->client->pers.cmd.serverTime, ent->s.number );
	}
}

// in place of Q_flrand( lo, hi ) in the weapons' fire code
float G_NetSpread( float lo, float hi ) {
	return nsOn ? BG_NetSpread( &nsSeed, lo, hi ) : Q_flrand( lo, hi );
}

// the most a shooter at this ping is credited, ms: the cap, and with a floor only the ping above it. Missiles and the
// hitscan rewind both use it.
int G_NetCreditMost( int ping ) {
	int most;

	trap->Cvar_Update( &g_netMissileCap );
	trap->Cvar_Update( &g_netMissileFloor );
	most = Q_max( 0, g_netMissileCap.integer );
	if ( g_netMissileFloor.integer >= 0 ) {
		most = Com_Clampi( 0, most, ping - g_netMissileFloor.integer );
	}
	return most;
}

// When a credited shot starts: the command time plus a delay sent to the shooter's client ("nmd"), so its drawn shot
// starts with the server's. ping is the true ping (G_NetPing, g_netping.c): how old a command is on
// arrival less one server frame. A missile is made in the frame after its command arrives, so the flight it lost is
// the true ping plus one frame less how far into that frame it came, half a frame on average (LostExtra). The delay
// is that less the credit, so every player the floor credits under the cap plays like a player at the floor. The real
// flight lost varies by up to a server frame, so the credit may run that much over the cap (one
// frame), and no further. level.time when nothing is credited. Missiles and the hitscan rewind both use it.
static int FrameMs( void ) {
	return 1000 / Com_Clampi( 1, 1000, trap->Cvar_VariableIntegerValue( "sv_fps" ) );
}

static int LostExtra( void ) {
	return FrameMs() / 2;
}

int G_NetCreditStart( int cmdTime, int ping ) {
	const int	most = G_NetCreditMost( ping );
	const int	frame = FrameMs();

	if ( most <= 0 ) {
		return level.time;
	}
	return Com_Clampi( level.time - most - frame, level.time, cmdTime + Q_max( 0, ping + frame / 2 - most ) );
}

void G_NetMissileLaunch( gentity_t *missile, gentity_t *owner ) {
	nmMissile_t	*m = &nm[missile->s.number];
	gclient_t	*cl = owner ? owner->client : NULL;

	memset( m, 0, sizeof( *m ) );
	if ( !cl || owner->s.number >= MAX_CLIENTS || ( owner->r.svFlags & SVF_BOT ) ) {
		return;
	}
	if ( LabPrints() ) {
		trap->Print( "netmissile fire: client %i weapon %i cmd %i start %i lost %i ping %i true ping %i\n", owner->s.number,
			owner->s.weapon, cl->pers.cmd.serverTime, missile->s.pos.trTime, missile->s.pos.trTime - cl->pers.cmd.serverTime,
			cl->ps.ping, G_NetPing( cl ) );
	}
	trap->Cvar_Update( &g_netMissileCredit );
	trap->Cvar_Update( &g_netMissileCap );
	trap->Cvar_Update( &g_netMissileFloor );
	trap->Cvar_Update( &g_netMissileWeapons );
	m->created = level.time;
	if ( g_netMissileLab.integer == 4 ) {
		// the scene's clients read their hits from the owner tag, the credit on or off
		missile->s.genericenemyindex = owner->s.number + MAX_GENTITIES;
	}
	if ( !g_netMissileCredit.integer || !G_NetHistoryOn() ) {
		return;
	}
	m->mode = Com_Clampi( NM_STEPPED, NM_STEPPED_BOX, g_netMissileCredit.integer );
	m->from = G_NetCreditStart( cl->pers.cmd.serverTime, G_NetPing( cl ) );
	m->spawnTrTime = missile->s.pos.trTime;
	m->pending = m->from < level.time ? 1 : 0;
	// the owner tag a client uses to hand its stand-in over to this missile (cg_netmissile.c), and to skip its own
	// missile in prediction, as trip mines and det packs are tagged
	missile->s.genericenemyindex = owner->s.number + MAX_GENTITIES;
}

void thermalThinkStandard( gentity_t *ent );	// g_weapon.c
void WP_flechette_alt_blow( gentity_t *ent );

// the weapons' own missiles whose whole path is their trajectory: straight ones that only expire (their think frees
// them), and the falling ones named, each with its own think (a fuse, or the thermal's object physics)
static qboolean Creditable( const gentity_t *ent ) {
	const qboolean alt = ( ent->s.eFlags & EF_ALT_FIRING ) != 0;

	if ( ent->s.pos.trType == TR_LINEAR ) {
		return ent->think == G_FreeEntity;
	}
	if ( ent->s.pos.trType != TR_GRAVITY ) {
		return qfalse;
	}
	switch ( ent->s.weapon ) {
	case WP_REPEATER:	return alt && ent->think == G_FreeEntity;
	case WP_FLECHETTE:	return alt && ent->think == WP_flechette_alt_blow;
	case WP_THERMAL:	return ent->think == thermalThinkStandard;
	default:			return qfalse;	// a vehicle's falling missile (also WP_THERMAL) frees itself
	}
}

// at the top of G_RunMissile, before the trajectory is read
void G_NetMissileFirstMove( gentity_t *ent ) {
	nmMissile_t *m = &nm[ent->s.number];

	if ( m->pending != 1 ) {
		m->pending = 0;
		return;
	}
	// only what flies on its trajectory from where it was made: homing and other thinks would need their own replay
	if ( !Creditable( ent ) || ent->s.pos.trTime != m->spawnTrTime || ent->neverFree ||
			( !g_netMissileWeapons.integer && ( ent->s.weapon != WP_ROCKET_LAUNCHER || ( ent->s.eFlags & EF_ALT_FIRING ) ) ) ) {
		m->pending = 0;
		return;
	}
	ent->s.pos.trTime = m->from;
	if ( ent->think == thermalThinkStandard ) {
		ent->genericValue5 -= m->spawnTrTime - m->from;	// its fuse; it thinks every frame
	} else {
		ent->nextthink -= m->spawnTrTime - m->from;	// the same total flight (or fuse) as a missile fired then
	}
	if ( LabPrints() ) {
		trap->Print( "netmissile credited: %i ms, mode %i, weapon %i%s, %s %i ms from its start\n", m->spawnTrTime - m->from,
			m->mode, ent->s.weapon, ent->s.pos.trType == TR_GRAVITY ? " (falls)" : "",
			ent->think == thermalThinkStandard ? "fuse ends" : "think", ( ent->think == thermalThinkStandard ?
			ent->genericValue5 : ent->nextthink ) - m->from );
		trap->Print( "netmissile path: owner %i weapon %i start %i base %.0f %.0f %.0f delta %.0f %.0f %.0f\n",
			ent->r.ownerNum, ent->s.weapon, m->from, ent->s.pos.trBase[0], ent->s.pos.trBase[1], ent->s.pos.trBase[2],
			ent->s.pos.trDelta[0], ent->s.pos.trDelta[1], ent->s.pos.trDelta[2] );
	}
	m->pending = 2;
}

// A step that starts inside something. G_RunMissile handles a stuck trace by tracing again at ent->r.currentOrigin,
// which for a catch-up step is still the muzzle, in the present: the missile would go off in the shooter's face. So it
// is settled here as G_RunMissile settles a missile that was at that point the frame before, while the players are
// still where they were for the step: what the start is inside is found with a point trace there, and the missile
// goes off at the start. (With the mesh test, a step starting inside a player's box comes back stuck only when the
// mesh was hit.) The trace is then a plain hit (fraction 0, not stuck), and G_RunMissile moves the missile there.
// The mesh trace's surface (the body part hit) is kept when the point trace finds the same entity.
static void Unstick( gentity_t *ent, trace_t *tr, const vec3_t start, int passent ) {
	const int	meshEnt = tr->entityNum, meshSurface = tr->surfaceFlags;

	trap->Trace( tr, start, ent->r.mins, ent->r.maxs, start, passent, ent->clipmask, qfalse, 0, 0 );
	if ( tr->entityNum == meshEnt && meshEnt < ENTITYNUM_WORLD && g_entities[meshEnt].ghoul2 ) {
		tr->surfaceFlags = meshSurface;
	}
	tr->fraction = 0;
	tr->startsolid = tr->allsolid = qfalse;
	VectorCopy( start, tr->endpos );
}

// (lab) at G_MissileImpact's saber block test, for a credited missile that hit a saber holder in its catch-up: the
// test judges facing with the blocker as they are now, at the hit point found in the past. Prints whether the
// blocker would face it the same way placed as they were at the hit's moment, and how far they moved and turned.
void G_NetMissileBlockLab( gentity_t *ent, gentity_t *other ) {
	const nmMissile_t	*m = &nm[ent->s.number];
	nhAt_t				at;
	vec3_t				rel, then, angles;
	float				turn, c, sn;
	int					f;
	qboolean			now, past;

	if ( !LabPrints() || !other || !other->client || other->client->ps.weapon != WP_SABER || !m->hitTime ||
			m->hitFrame != level.time || !G_NetHistoryAt( other->s.number, m->hitTime, ent->r.ownerNum, &at ) ) {
		return;
	}
	f = other->client->ps.fd.forcePowerLevel[FP_SABER_DEFENSE];
	f = f >= FORCE_LEVEL_3 ? 30 : f == FORCE_LEVEL_2 ? 60 : 90;	// WP_SaberCanBlock's factor, x100
	// the hit point where it was on the blocker then, carried to the blocker now
	turn = DEG2RAD( AngleSubtract( other->client->ps.viewangles[YAW], at.yaw ) );
	c = cosf( turn );
	sn = sinf( turn );
	VectorSubtract( ent->r.currentOrigin, at.origin, rel );
	then[0] = other->client->ps.origin[0] + rel[0] * c - rel[1] * sn;
	then[1] = other->client->ps.origin[1] + rel[0] * sn + rel[1] * c;
	then[2] = other->client->ps.origin[2] + rel[2];
	VectorCopy( other->client->ps.viewangles, angles );
	now = InFront( ent->r.currentOrigin, other->client->ps.origin, angles, f * 0.01f );
	past = InFront( then, other->client->ps.origin, angles, f * 0.01f );
	trap->Print( "netmissile block check: client %i faces the hit now %s, as at the hit's moment %s; moved %.0f u, "
		"turned %.0f deg since\n", other->s.number, now ? "yes" : "no", past ? "yes" : "no",
		Distance( at.origin, other->client->ps.origin ), RAD2DEG( turn ) );
}

// in place of G_RunMissile's trace on a credited missile's first move (false: run the stock trace). For a stepped
// catch-up, traces the skipped flight a server frame at a time against the players as they were, then the rest
// against the present, and puts the first hit in tr. The flat head start is the stock trace.
qboolean G_NetMissileCatchUp( gentity_t *ent, trace_t *tr, const vec3_t origin, int passent, int g2Flags, int lod ) {
	nmMissile_t	*m = &nm[ent->s.number];
	vec3_t		start, end;
	float		r;
	int			t, dt, last, stop, frame;
	qboolean	traced = qfalse;

	if ( m->pending != 2 ) {
		return qfalse;
	}
	m->pending = 0;
	if ( m->mode == NM_FLAT ) {
		return qfalse;
	}
	r = Q_max( Q_max( fabs( ent->r.mins[0] ), fabs( ent->r.maxs[0] ) ), Q_max( fabs( ent->r.mins[2] ), fabs( ent->r.maxs[2] ) ) );
	// one step per server frame; after a server stall, still no longer than a normal frame (the history holds a
	// frame per server frame and blends between them)
	frame = 1000 / Com_Clampi( 1, 1000, trap->Cvar_VariableIntegerValue( "sv_fps" ) );
	dt = Com_Clampi( 1, Q_max( 1, frame ), level.time - level.previousTime );
	// no further than its shortened lifetime: a missile whose credit used up its life is freed after this move
	stop = Q_max( m->from, Q_min( level.time, ent->nextthink ) );
	last = Q_min( level.previousTime, stop );		// the newest frame the history holds
	VectorCopy( ent->r.currentOrigin, start );
	for ( t = m->from; t < last; ) {
		const int ts = t;

		t = Q_min( t + dt, last );
		BG_EvaluateTrajectory( &ent->s.pos, t, end );
		G_NetRewindSegment( ent->r.ownerNum, t, start, end, r, m->mode == NM_STEPPED );
		if ( g_netMissileLab.integer == 4 ) {
			SceneStep( ent->s.number, start, end, t );
		}
		trap->Trace( tr, start, ent->r.mins, ent->r.maxs, end, passent, ent->clipmask, qfalse, g2Flags, lod );
		traced = qtrue;
		if ( tr->startsolid || tr->allsolid ) {
			m->stuck = !VectorCompare( start, ent->r.currentOrigin );
			Unstick( ent, tr, start, passent );
		}
		G_NetRewindPutBack();
		if ( tr->fraction < 1 ) {
			m->hitTime = t;
			m->hitFrame = level.time;
			m->hitAt = ts + (int)( ( t - ts ) * tr->fraction );
			if ( LabPrints() ) {
				const gentity_t	*hit = &g_entities[tr->entityNum];
				const gentity_t	*holder = tr->entityNum < ENTITYNUM_WORLD && ( hit->r.contents & CONTENTS_LIGHTSABER ) &&
					hit->r.ownerNum < MAX_CLIENTS ? &g_entities[hit->r.ownerNum] : NULL;

				trap->Print( "netmissile catch-up hit: entity %i at %i ms back%s%s\n", tr->entityNum, level.time - t,
					m->stuck ? ", from a step starting inside it" : "",
					holder ? va( ", client %i's saber box", holder->s.number ) : "" );
			}
			return qtrue;
		}
		VectorCopy( end, start );
	}
	// the rest of the flight, against the present
	if ( stop > last || !traced ) {
		const int te = Q_min( stop, level.time );

		if ( stop >= level.time ) {
			VectorCopy( origin, end );
		} else {
			BG_EvaluateTrajectory( &ent->s.pos, stop, end );
		}
		trap->Trace( tr, start, ent->r.mins, ent->r.maxs, end, passent, ent->clipmask, qfalse, g2Flags, lod );
		if ( tr->startsolid || tr->allsolid ) {
			m->stuck = !VectorCompare( start, ent->r.currentOrigin );
			Unstick( ent, tr, start, passent );
		}
		if ( tr->fraction < 1 ) {
			m->hitFrame = level.time;
			m->hitAt = t + (int)( ( te - t ) * tr->fraction );
		}
	}
	return qtrue;
}

// G_BounceMissile: the moment a credited missile's first move hit, for the velocity it bounces with and the time its new
// arc starts (the rest of the credited flight is kept), else -1 (the stock bounce, timed in the last server frame)
int G_NetMissileBounceTime( gentity_t *ent ) {
	const nmMissile_t *m = &nm[ent->s.number];

	return m->hitFrame == level.time && m->hitAt > 0 ? m->hitAt : -1;
}

/*
=========================================================================
The replay lab (g_netMissileLab 2)

Every 250 ms, for every bot, a live test missile is fired from 120 to 400 u in front of the bot at one of its bones (head,
chest, left shin, right forearm in turn), moved up to 12 u, at rocket speed. It flies with no lost flight: the truth.
g_netMissileLabMs later the same shot is fired again four ways: stock (starting then), flat head start, stepped with
boxes, stepped with poses, the last three credited back to the live shot's time. Test missiles are not solid, do no
damage and are removed where they hit, which is recorded (what, where, when). A way agrees when it hits the same
thing as the truth within 1 u, at the same time, or both miss.
=========================================================================
*/

#define NM_LAB_SAMPLES	256
#define NM_LAB_ARMS		5			// 0 truth, then stock, flat, box, pose
#define NM_LAB_SPEED	900
#define NM_LAB_LIFE		2000

static const char	*nmArmName[NM_LAB_ARMS] = { "truth", "stock", "flat", "box", "pose" };
static const int	nmArmMode[NM_LAB_ARMS] = { NM_OFF, NM_OFF, NM_FLAT, NM_STEPPED_BOX, NM_STEPPED };

typedef struct {
	int		fired;				// time of the live shot; 0 free
	int		target;
	vec3_t	start, dir;
	qboolean replayed;
	qboolean done[NM_LAB_ARMS];
	int		hitEnt[NM_LAB_ARMS], hitTime[NM_LAB_ARMS], stuck[NM_LAB_ARMS];
	vec3_t	hitPos[NM_LAB_ARMS];
} nmSample_t;

static nmSample_t	nmLab[NM_LAB_SAMPLES];
static gentity_t	*nmLabOwner;
static int			nmLabTurn, nmLabNext;
static struct {
	int		windowStart, samples, truthHits, botAgree[NM_LAB_ARMS], agree[NM_LAB_ARMS], missed[NM_LAB_ARMS], falseHit[NM_LAB_ARMS],
			other[NM_LAB_ARMS], early[NM_LAB_ARMS], late[NM_LAB_ARMS], errN[NM_LAB_ARMS];
	float	err[NM_LAB_ARMS];
	// the target's side, for the pose way's hits on the bot: hit before the missile was ever sent to anyone (found in
	// the catch-up), behind a wall from the shot's start by then, and how far the bot had moved since
	int		tHits, tUnseen, tCover, tStuck;
	float	tMoved;
} nmStat;

static void LabReset( void ) {
	memset( nmLab, 0, sizeof( nmLab ) );
	memset( &nmStat, 0, sizeof( nmStat ) );
	nmLabOwner = NULL;
	nmLabNext = 0;
}

static qboolean BonePos( gentity_t *ent, const char *bone, vec3_t out ) {
	vec3_t		angles;
	mdxaBone_t	mat;
	int			b;

	if ( !ent->ghoul2 ) {
		return qfalse;
	}
	b = trap->G2API_AddBolt( ent->ghoul2, 0, bone );	// adding a bolt changes no pose and no hit
	VectorSet( angles, 0, ent->s.apos.trBase[YAW], 0 );
	if ( nmClockImport ) {
		trap->G2API_SetTime( level.time, 0 );
	}
	if ( b < 0 || !trap->G2API_GetBoltMatrix( ent->ghoul2, 0, b, &mat, angles, ent->r.currentOrigin, level.time, NULL,
			ent->modelScale ) ) {
		return qfalse;
	}
	BG_GiveMeVectorFromMatrix( &mat, ORIGIN, out );
	return qtrue;
}

static void LabShot( nmSample_t *s, int arm ) {
	gentity_t	*mis = CreateMissile( s->start, s->dir, NM_LAB_SPEED, NM_LAB_LIFE, nmLabOwner, qfalse );
	nmMissile_t	*m = &nm[mis->s.number];

	mis->classname = "netmissile_lab";
	mis->s.weapon = WP_ROCKET_LAUNCHER;
	mis->damage = mis->splashDamage = 0;
	mis->splashRadius = 0;
	mis->methodOfDeath = MOD_UNKNOWN;
	mis->clipmask = MASK_SHOT;
	mis->r.contents = 0;
	VectorSet( mis->r.mins, -3, -3, -3 );
	VectorSet( mis->r.maxs, 3, 3, 3 );
	mis->r.svFlags |= SVF_NOCLIENT;		// not sent: the lab is for the server's numbers
	m->labSample = ( s - nmLab ) + 1;
	m->labArm = arm;
	m->mode = nmArmMode[arm];
	if ( m->mode != NM_OFF ) {
		m->from = s->fired;
		m->spawnTrTime = mis->s.pos.trTime;
		m->pending = 1;
	}
}

// after the catch-up in G_RunMissile: a test missile that hit something is recorded and removed, before any impact
// lab 4: each step of a human's missile as the server traced it (stage 0) and, when it started inside something, the
// stock retrace that names what it is inside (stage 1)
void G_NetMissileStepLab( gentity_t *ent, const trace_t *tr, int stage ) {
	if ( g_netMissileLab.integer != 4 || !nm[ent->s.number].created ) {
		return;
	}
	trap->Print( "nmstep %i st %i ss %i as %i frac %.3f ent %i at %.1f %.1f %.1f end %.1f %.1f %.1f\n", level.time, stage,
		tr->startsolid, tr->allsolid, tr->fraction, tr->entityNum, ent->r.currentOrigin[0], ent->r.currentOrigin[1],
		ent->r.currentOrigin[2], tr->endpos[0], tr->endpos[1], tr->endpos[2] );
}

qboolean G_NetMissileLabHit( gentity_t *ent, trace_t *tr ) {
	nmMissile_t	*m = &nm[ent->s.number];
	nmSample_t	*s;

	G_NetMissileStepLab( ent, tr, 0 );

	if ( g_netMissileLab.integer == 4 && m->created && ( tr->fraction < 1 || tr->startsolid || tr->allsolid ) ) {
		// the scene: a human's missile hit a player; the target saw it at most from creation to the hit, less its lag.
		// A thin bolt can pass through a player's box without touching the mesh and start the next move inside it:
		// G_RunMissile then counts it a hit on what it is inside, so that is found the same way here.
		trace_t	in;
		int		hit = tr->entityNum;

		if ( tr->startsolid || tr->allsolid ) {
			trap->Trace( &in, ent->r.currentOrigin, ent->r.mins, ent->r.maxs, ent->r.currentOrigin, ent->r.ownerNum,
				ent->clipmask, qfalse, 0, 0 );
			hit = in.entityNum;
		}
		if ( hit < MAX_CLIENTS && g_entities[hit].client ) {
			const int at = m->hitTime ? m->hitTime : level.time;

			trap->Print( "netmissile scene hit: client %i hit at %i, made at %i, on the server %i ms before the hit\n",
				hit, at, m->created, level.time - m->created );
		}
	}
	if ( !m->labSample ) {
		return qfalse;
	}
	if ( tr->fraction == 1 && !tr->startsolid && !tr->allsolid ) {
		return qfalse;
	}
	if ( tr->startsolid || tr->allsolid ) {
		// as G_RunMissile goes on to do: it goes off where it was, at what that is inside
		trap->Trace( tr, ent->r.currentOrigin, ent->r.mins, ent->r.maxs, ent->r.currentOrigin, ent->r.ownerNum,
			ent->clipmask, qfalse, 0, 0 );
		VectorCopy( ent->r.currentOrigin, tr->endpos );
	}
	s = &nmLab[m->labSample - 1];
	if ( s->fired && !s->done[m->labArm] ) {
		s->done[m->labArm] = qtrue;
		s->hitEnt[m->labArm] = tr->entityNum;
		s->hitTime[m->labArm] = m->hitTime ? m->hitTime : level.time;
		s->stuck[m->labArm] = m->stuck;
		VectorCopy( tr->endpos, s->hitPos[m->labArm] );
		if ( m->labArm == NM_LAB_ARMS - 1 && tr->entityNum == s->target && g_entities[s->target].client ) {
			gentity_t	*t = &g_entities[s->target];
			trace_t		wall;

			trap->Trace( &wall, s->start, NULL, NULL, t->r.currentOrigin, ENTITYNUM_NONE, MASK_SOLID, qfalse, 0, 0 );
			nmStat.tHits++;
			nmStat.tUnseen += m->hitTime != 0;
			nmStat.tStuck += m->stuck;
			nmStat.tCover += wall.fraction < 1;
			nmStat.tMoved += Distance( tr->endpos, t->r.currentOrigin );
		}
	}
	memset( m, 0, sizeof( *m ) );
	G_FreeEntity( ent );
	return qtrue;
}

static void LabJudge( nmSample_t *s ) {
	int a;

	nmStat.samples++;
	nmStat.truthHits += s->done[0] && s->hitEnt[0] == s->target;
	for ( a = 1; a < NM_LAB_ARMS; a++ ) {
		const qboolean truthHit = s->done[0], armHit = s->done[a];

		if ( !truthHit && !armHit ) {
			nmStat.agree[a]++;
		} else if ( truthHit && armHit && s->hitEnt[a] == s->hitEnt[0] ) {
			float d = Distance( s->hitPos[a], s->hitPos[0] );
			if ( d <= 1 && s->hitTime[a] == s->hitTime[0] ) {
				nmStat.agree[a]++;
				nmStat.botAgree[a] += s->hitEnt[0] == s->target;
			}
			nmStat.err[a] += d;
			nmStat.errN[a]++;
			nmStat.early[a] += s->hitTime[a] < s->hitTime[0];
			nmStat.late[a] += s->hitTime[a] > s->hitTime[0];
		} else if ( truthHit && !armHit ) {
			nmStat.missed[a]++;
		} else if ( !truthHit && armHit ) {
			nmStat.falseHit[a]++;
		} else {
			nmStat.other[a]++;	// both hit, different things
			if ( a == NM_LAB_ARMS - 1 ) {
				trap->Print( "netmissile lab other: truth %i (%s) at %+i ms, pose %i (%s) at %+i ms%s, %.1f u apart\n",
					s->hitEnt[0], g_entities[s->hitEnt[0]].classname, s->hitTime[0] - s->fired, s->hitEnt[a],
					g_entities[s->hitEnt[a]].classname, s->hitTime[a] - s->fired, s->stuck[a] ? " stuck" : "",
					Distance( s->hitPos[0], s->hitPos[a] ) );
			}
		}
	}
}

static void LabFire( void ) {
	static const char	*bones[4] = { "cranium", "thoracic", "ltibia", "rradius" };
	gentity_t			*ent;
	int					i, k, a;
	const int			ms = Com_Clampi( 25, 1000, g_netMissileLabMs.integer );

	if ( !nmLabOwner || !nmLabOwner->inuse ) {
		nmLabOwner = G_Spawn();
		nmLabOwner->classname = "netmissile_lab_owner";
		nmLabOwner->r.contents = 0;
	}
	// replays due, and samples to judge
	for ( k = 0; k < NM_LAB_SAMPLES; k++ ) {
		nmSample_t *s = &nmLab[k];

		if ( !s->fired ) {
			continue;
		}
		if ( !s->replayed && level.time - s->fired >= ms ) {
			for ( a = 1; a < NM_LAB_ARMS; a++ ) {
				LabShot( s, a );
			}
			s->replayed = qtrue;
		}
		if ( s->replayed && level.time - s->fired >= ms + NM_LAB_LIFE + 500 ) {
			LabJudge( s );
			s->fired = 0;
		}
	}
	// new live shots every 250 ms
	if ( level.time < nmLabNext ) {
		return;
	}
	nmLabNext = level.time + 250;
	for ( i = 0, ent = g_entities; i < level.maxclients; i++, ent++ ) {
		nmSample_t	*s = NULL;
		vec3_t		aim, fwd, angles;
		trace_t		tr;

		if ( !ent->inuse || !ent->client || !( ent->r.svFlags & SVF_BOT ) || ent->health <= 0 ) {
			continue;
		}
		for ( k = 0; k < NM_LAB_SAMPLES && !s; k++ ) {
			if ( !nmLab[k].fired ) {
				s = &nmLab[k];
			}
		}
		if ( !s || !BonePos( ent, bones[nmLabTurn++ & 3], aim ) ) {
			continue;
		}
		for ( k = 0; k < 3; k++ ) {
			aim[k] += Q_flrand( -12, 12 );
		}
		VectorSet( angles, 0, ent->s.apos.trBase[YAW] + Q_flrand( -60, 60 ), 0 );
		AngleVectors( angles, fwd, NULL, NULL );
		memset( s, 0, sizeof( *s ) );
		VectorMA( aim, Q_flrand( 120, 400 ), fwd, s->start );
		trap->Trace( &tr, s->start, NULL, NULL, aim, ENTITYNUM_NONE, MASK_SOLID, qfalse, 0, 0 );
		if ( tr.fraction < 1 || tr.startsolid ) {
			continue;	// a wall in the way
		}
		VectorSubtract( aim, s->start, s->dir );
		VectorNormalize( s->dir );
		s->fired = level.time;
		s->target = i;
		LabShot( s, 0 );
	}
}

/*
The two-view scene (g_netMissileLab 4). From each deathmatch spawn, in every direction, the first point 200 to 400 u
away where a player stands on the floor in plain view of the spawn, with open floor 96 and 180 u to one side, also in
view, and 128 u to the other side floor the player can walk to that a wall hides from the spawn: the edge of cover.
Distances nearest 300 u win. The shooter fires along the line to the point. The target strafes from the open side
into cover and back, about the middle of the two (SCENE_CENTRE), so that it crosses the line far enough out for the
shooter's lead.
*/
static struct {
	int		state;			// 0 not looked for, 1 found, -1 none
	vec3_t	shooter, point, centre;
	float	yaw;
	int		coverSide;		// +1: cover is to the shooter's right of the point, -1 to its left
	qboolean placed[MAX_CLIENTS];
	int		target;					// the nmTarget client, or -1
	// per missile slot, the shooter's rockets: how close each passed the target (to its origin, across the line of
	// flight), and when, for the lab line when it goes
	qboolean	tracked[MAX_GENTITIES];
	float		closest[MAX_GENTITIES], closestZ[MAX_GENTITIES], closestLate[MAX_GENTITIES];
	int			closestTime[MAX_GENTITIES], closestRewound[MAX_GENTITIES];
} nmScene;

static void SceneClosest( int n, const vec3_t a, const vec3_t b, const vec3_t p, int time, qboolean rewound );

// a catch-up step, while the players are put back
static void SceneStep( int n, const vec3_t a, const vec3_t b, int time ) {
	if ( nmScene.state == 1 && nmScene.target >= 0 ) {
		SceneClosest( n, a, b, g_entities[nmScene.target].r.currentOrigin, time, qtrue );
	}
}

// the distance across a missile's line of flight from a segment's sweep to a point, in the horizontal, and the height
static void SceneClosest( int n, const vec3_t a, const vec3_t b, const vec3_t p, int time, qboolean rewound ) {
	vec3_t	ab, ap, q;
	float	len2, f, d;

	VectorSubtract( b, a, ab );
	VectorSubtract( p, a, ap );
	ab[2] = ap[2] = 0;
	len2 = DotProduct( ab, ab );
	f = len2 > 0 ? Com_Clamp( 0, 1, DotProduct( ap, ab ) / len2 ) : 0;
	VectorMA( a, f, ab, q );
	d = sqrt( ( p[0] - q[0] ) * ( p[0] - q[0] ) + ( p[1] - q[1] ) * ( p[1] - q[1] ) );
	if ( !nmScene.tracked[n] || d < nmScene.closest[n] ) {
		nmScene.tracked[n] = qtrue;
		nmScene.closest[n] = d;
		nmScene.closestZ[n] = a[2] + f * ( b[2] - a[2] ) - p[2];
		// + the target was already past the rocket's line along its run (the rocket late), - not there yet (early)
		nmScene.closestLate[n] = nmScene.target >= 0 && g_entities[nmScene.target].client ?
			( p[0] - q[0] ) * g_entities[nmScene.target].client->ps.velocity[0] +
			( p[1] - q[1] ) * g_entities[nmScene.target].client->ps.velocity[1] : 0;
		nmScene.closestTime[n] = time;
		nmScene.closestRewound[n] = rewound;
	}
}

// g_netMissileLabDist (300) and g_netMissileLabOpen (180) set the distance (the scene is looked for within 100 u of it)
// and how far the open side reaches: a longer shot needs a longer run toward the line (900 u, open 300)
#define SCENE_OPEN		( g_netMissileLabOpen.integer )
#define SCENE_COVER		128		// how far into cover the target runs
#define SCENE_CENTRE	( ( SCENE_COVER - SCENE_OPEN ) / 2 )	// where the target is put: between the two (-26 by default)

static qboolean SceneStand( const vec3_t at, vec3_t out ) {
	const vec3_t	mins = { -15, -15, DEFAULT_MINS_2 }, maxs = { 15, 15, DEFAULT_MAXS_2 };
	vec3_t			down;
	trace_t			tr;

	VectorCopy( at, down );
	down[2] -= 64;
	trap->Trace( &tr, at, mins, maxs, down, ENTITYNUM_NONE, MASK_PLAYERSOLID, qfalse, 0, 0 );
	if ( tr.startsolid || tr.allsolid || tr.fraction == 1 || tr.plane.normal[2] < 0.9f ) {
		return qfalse;
	}
	VectorCopy( tr.endpos, out );
	out[2] += 1;
	return qtrue;
}

static qboolean SceneSees( const vec3_t from, const vec3_t at ) {
	vec3_t	a, b;
	trace_t	tr;

	VectorCopy( from, a );
	a[2] += DEFAULT_VIEWHEIGHT;
	VectorCopy( at, b );
	b[2] += DEFAULT_VIEWHEIGHT;
	trap->Trace( &tr, a, NULL, NULL, b, ENTITYNUM_NONE, MASK_SOLID, qfalse, 0, 0 );
	return tr.fraction == 1 && !tr.startsolid;
}

static qboolean SceneWalks( const vec3_t from, const vec3_t to ) {
	const vec3_t	mins = { -15, -15, DEFAULT_MINS_2 + STEPSIZE }, maxs = { 15, 15, DEFAULT_MAXS_2 };
	trace_t			tr;

	trap->Trace( &tr, from, mins, maxs, to, ENTITYNUM_NONE, MASK_PLAYERSOLID, qfalse, 0, 0 );
	return tr.fraction == 1 && !tr.startsolid;
}

// the rocket's own path, from the muzzle (to the right of and below the eye) to the chest of a player at the point,
// with room around it: the eye line alone can be clear while the rocket clips the cover near the shooter
static qboolean SceneShot( const vec3_t from, const vec3_t right, const vec3_t at ) {
	const vec3_t	mins = { -6, -6, -6 }, maxs = { 6, 6, 6 };
	vec3_t			a, b;
	trace_t			tr;

	VectorMA( from, WP_MuzzlePoint[WP_ROCKET_LAUNCHER][1], right, a );
	a[2] += DEFAULT_VIEWHEIGHT + WP_MuzzlePoint[WP_ROCKET_LAUNCHER][2];
	VectorCopy( at, b );
	b[2] += 8;
	trap->Trace( &tr, a, mins, maxs, b, ENTITYNUM_NONE, MASK_SHOT, qfalse, 0, 0 );
	return tr.fraction == 1 && !tr.startsolid;
}

static void SceneFind( void ) {
	gentity_t	*spot = NULL;
	float		best = 1e9f;

	static const char *const spots[] = { "info_player_deathmatch", "team_CTF_redspawn", "team_CTF_bluespawn",
		"team_CTF_redplayer", "team_CTF_blueplayer" };	// a CTF map's team spawns too (mp/ctf_kejim)
	int			kind, looked = 0;

	nmScene.state = -1;
	for ( kind = 0; kind < (int)ARRAY_LEN( spots ); kind++ )
	while ( ( spot = G_Find( spot, FOFS( classname ), spots[kind] ) ) != NULL ) {
		vec3_t	s;
		int		yaw, dist, side;

		looked++;

		if ( !SceneStand( spot->s.origin, s ) ) {
			continue;
		}
		for ( yaw = 0; yaw < 360; yaw += 5 ) {
			vec3_t	angles, fwd, right;

			VectorSet( angles, 0, yaw, 0 );
			AngleVectors( angles, fwd, right, NULL );
			for ( dist = g_netMissileLabDist.integer - 100; dist <= g_netMissileLabDist.integer + 100; dist += 25 ) {
				vec3_t	e, at;

				VectorMA( s, dist, fwd, at );
				if ( fabs( dist - g_netMissileLabDist.integer ) >= best || !SceneStand( at, e ) || fabs( e[2] - s[2] ) > 24 || !SceneSees( s, e ) ||
						!SceneShot( s, right, e ) ) {
					continue;
				}
				for ( side = -1; side <= 1; side += 2 ) {
					vec3_t	c, o, m, h, cs, os, ms, hs;

					VectorMA( e, 64 * side, right, h );		// hidden already 64 u in: the edge is near the point
					if ( !SceneStand( h, hs ) || ( g_netMissileLabCover.integer && SceneSees( s, hs ) ) ) {
						continue;
					}
					VectorMA( e, SCENE_COVER * side, right, c );
					VectorMA( e, -96 * side, right, m );
					VectorMA( e, -SCENE_OPEN * side, right, o );
					if ( !SceneStand( c, cs ) || !SceneStand( o, os ) || !SceneStand( m, ms ) || !SceneWalks( e, cs ) ||
							!SceneWalks( e, os ) || SceneSees( s, cs ) != !g_netMissileLabCover.integer || !SceneSees( s, os ) ||
							!SceneSees( s, ms ) ) {
						continue;
					}
					best = fabs( dist - g_netMissileLabDist.integer );
					nmScene.state = 1;
					VectorCopy( s, nmScene.shooter );
					VectorCopy( e, nmScene.point );
					nmScene.yaw = yaw;
					nmScene.coverSide = side;
					break;
				}
			}
		}
	}
	if ( nmScene.state == 1 ) {
		vec3_t angles, right;

		VectorSet( angles, 0, nmScene.yaw, 0 );
		AngleVectors( angles, NULL, right, NULL );
		VectorMA( nmScene.point, SCENE_CENTRE * nmScene.coverSide, right, nmScene.centre );
		trap->Print( "netmissile scene: shooter %.0f %.0f %.0f yaw %.0f, point %.0f %.0f %.0f (%.0f u), cover to the shooter's %s\n",
			nmScene.shooter[0], nmScene.shooter[1], nmScene.shooter[2], nmScene.yaw, nmScene.point[0], nmScene.point[1],
			nmScene.point[2], Distance( nmScene.shooter, nmScene.point ), nmScene.coverSide > 0 ? "right" : "left" );
	} else {
		trap->Print( "netmissile scene: none found (%i spawns looked from)\n", looked );
	}
}

// puts a player at a spot facing yaw, standing still, without TeleportPlayer's push
static void ScenePlace( gentity_t *ent, const vec3_t at, float yaw, float pitch ) {
	vec3_t angles;

	VectorCopy( at, ent->client->ps.origin );
	VectorClear( ent->client->ps.velocity );
	VectorCopy( at, ent->r.currentOrigin );
	VectorSet( angles, pitch, yaw, 0 );
	SetClientViewAngle( ent, angles );
	ent->client->ps.eFlags ^= EF_TELEPORT_BIT;
	trap->LinkEntity( (sharedEntity_t *)ent );
}

static void SceneFrame( void ) {
	gentity_t	*ent;
	int			i;

	if ( !nmScene.state ) {
		SceneFind();
	}
	if ( nmScene.state != 1 ) {
		return;
	}
	for ( i = MAX_CLIENTS, ent = g_entities + MAX_CLIENTS; i < level.num_entities; i++, ent++ ) {
		const qboolean rocket = ent->inuse && ent->s.eType == ET_MISSILE &&
			ent->r.ownerNum < MAX_CLIENTS && g_entities[ent->r.ownerNum].client &&
			strstr( g_entities[ent->r.ownerNum].client->pers.netname, "nmShooter" );

		if ( rocket && nmScene.target >= 0 ) {
			vec3_t back;

			BG_EvaluateTrajectory( &ent->s.pos, level.previousTime, back );
			SceneClosest( i, back, ent->r.currentOrigin, g_entities[nmScene.target].r.currentOrigin, level.time, qfalse );
		} else if ( !rocket && nmScene.tracked[i] ) {
			trap->Print( "netmissile scene rocket: passed %.1f u from the target's middle (%s, %+.0f u high) at %i%s\n",
				nmScene.closest[i], nmScene.closestLate[i] > 0 ? "late" : "early", nmScene.closestZ[i], nmScene.closestTime[i],
				nmScene.closestRewound[i] ? ", in the catch-up" : "" );
			nmScene.tracked[i] = qfalse;
		}
	}
	nmScene.target = -1;
	for ( i = 0, ent = g_entities; i < level.maxclients; i++, ent++ ) {
		if ( ent->inuse && ent->client && strstr( ent->client->pers.netname, "nmTarget" ) && ent->health > 0 ) {
			nmScene.target = i;
		}
	}
	for ( i = 0, ent = g_entities; i < level.maxclients; i++, ent++ ) {
		const qboolean shooter = ent->inuse && ent->client && strstr( ent->client->pers.netname, "nmShooter" ) != NULL;
		const qboolean target = ent->inuse && ent->client && strstr( ent->client->pers.netname, "nmTarget" ) != NULL;

		if ( ( !shooter && !target ) || ent->health <= 0 || ent->client->sess.sessionTeam == TEAM_SPECTATOR ) {
			nmScene.placed[i] = qfalse;
			continue;
		}
		if ( shooter && ( !nmScene.placed[i] || Distance( ent->client->ps.origin, nmScene.shooter ) > 8 ) ) {
			// held, aimed at the chest of a player standing at the point (the muzzle is at eye height less 4); a lob
			// (g_netMissileLabArc; the repeater alt at 600 u) aimed up so its arc comes down there
			const float	d = Distance( nmScene.shooter, nmScene.point ), drop = -( DEFAULT_VIEWHEIGHT - 4 - 8 );
			float		pitch = RAD2DEG( atan2( DEFAULT_VIEWHEIGHT - 4 - 8, d ) );

			if ( g_netMissileLabArc.integer > 0 ) {
				float a, bestErr = 1e9f;

				for ( a = -45.0f; a <= 10.0f; a += 0.05f ) {	// Q3 pitch: less than 0 looks up
					const float vx = g_netMissileLabArc.integer * cos( DEG2RAD( a ) );
					const float vz = -g_netMissileLabArc.integer * sin( DEG2RAD( a ) ) + 40.0f;
					const float t = d / vx, z = vz * t - 0.5f * DEFAULT_GRAVITY * t * t;

					if ( fabs( z - drop ) < bestErr ) {
						bestErr = fabs( z - drop );
						pitch = a;
					}
				}
			}
			ScenePlace( ent, nmScene.shooter, nmScene.yaw, pitch );
			if ( !nmScene.placed[i] ) {
				trap->Print( "netmissile scene: shooter placed\n" );
			}
			nmScene.placed[i] = qtrue;
		}
		if ( target && ( !nmScene.placed[i] || Distance( ent->client->ps.origin, nmScene.centre ) > ( SCENE_OPEN + SCENE_COVER ) / 2 + 46 ) ) {
			ScenePlace( ent, nmScene.centre, nmScene.yaw + 180, 0 );	// back to the middle if it wandered off
			trap->Print( "netmissile scene: target %s\n", nmScene.placed[i] ? "put back in the middle" : "placed" );
			nmScene.placed[i] = qtrue;
		}
	}
}

// each human whose client draws stand-ins (cg_netMissileDraw in their userinfo) is told the delay after the click at
// which a credited shot of theirs starts (G_NetCreditStart), when it changes by 2 ms or more, at most 4 times a second,
// so their first shot is drawn from the right start too (their client otherwise learns it from a handover)
static void AnnounceDelays( void ) {
	gentity_t	*ent;
	int			i;

	if ( !g_netMissileCredit.integer || !G_NetHistoryOn() ) {
		memset( nmdSent, 0, sizeof( nmdSent ) );
		return;
	}
	for ( i = 0, ent = g_entities; i < level.maxclients; i++, ent++ ) {
		char	info[MAX_INFO_STRING];
		int		delay, ping;

		if ( !ent->inuse || !ent->client || ( ent->r.svFlags & SVF_BOT ) || ent->client->pers.connected != CON_CONNECTED ) {
			nmdSent[i] = nmdSentAt[i] = 0;
			continue;
		}
		// the flight not credited; under the floor nothing is credited and it is all of it. + 1: 0 is unsent
		ping = G_NetPing( ent->client );
		delay = Q_max( 0, ping + LostExtra() - Q_max( 0, G_NetCreditMost( ping ) ) ) + 1;
		if ( nmdSentAt[i] > level.time ) {
			nmdSentAt[i] = 0;	// a level restarted under it
		}
		if ( abs( delay - nmdSent[i] ) < 2 || ( nmdSent[i] && level.time - nmdSentAt[i] < 250 ) ) {
			continue;
		}
		trap->GetUserinfo( i, info, sizeof( info ) );
		if ( atoi( Info_ValueForKey( info, "cg_netMissileDraw" ) ) ) {
			trap->SendServerCommand( i, va( "nmd %i", delay - 1 ) );
		}
		nmdSent[i] = delay;
		nmdSentAt[i] = level.time;
	}
}

// (lab, g_netLeadLab 1, in the two-view scene) each frame, for shooters whose commands are 58, 125 and 178 ms old when
// they reach the server (true pings of about 30, 97 and 150 plus LostExtra): a hitscan shot from the shooter's eye at the
// chest of the target as that shooter saw it (the history at the command's time; with the push off that is where it
// was drawn), judged three ways: stock (the present), today's rule (G_NetCreditStart: floor and cap) and "aim where
// you see" up to 125 ms back. Prints whether the mesh test hits the target and how far the tested body is from the
// one seen (horizontal, and height).
static void LeadLab( gentity_t *target, gentity_t *shooter ) {
	static const int	ages[3] = { 58, 125, 178 };
	const int			lod = trap->Cvar_VariableIntegerValue( "g_g2TraceLod" );
	int					a, rule;
	vec3_t				eye, aim, dir, end, tested;
	nhAt_t				seen, then;
	trace_t				tr;

	VectorCopy( shooter->client->ps.origin, eye );
	eye[2] += shooter->client->ps.viewheight;
	for ( a = 0; a < 3; a++ ) {
		const int age = ages[a], cmd = level.time - age;

		if ( !G_NetHistoryAt( target->s.number, cmd, shooter->s.number, &seen ) || seen.time != cmd ) {
			continue;
		}
		VectorCopy( seen.origin, aim );
		aim[2] += 18;	// the chest
		VectorSubtract( aim, eye, dir );
		VectorNormalize( dir );
		VectorMA( eye, 8192, dir, end );
		trap->Trace( &tr, eye, NULL, NULL, aim, shooter->s.number, MASK_SOLID, qfalse, 0, 0 );
		if ( tr.fraction < 1 || tr.startsolid ) {
			continue;	// the map is in the way of the body as seen: not a shot anyone would take
		}
		for ( rule = 0; rule < 3; rule++ ) {
			int t = level.time;

			if ( rule == 1 ) {
				t = G_NetCreditStart( cmd, age - LostExtra() );
			} else if ( rule == 2 ) {
				t = Q_max( cmd, level.time - 125 );
			}
			if ( t < level.time ) {
				if ( !G_NetHistoryAt( target->s.number, t, shooter->s.number, &then ) ) {
					continue;
				}
				VectorCopy( then.origin, tested );
				G_NetRewindSegment( shooter->s.number, t, eye, end, 0, qtrue );
			} else {
				VectorCopy( target->r.currentOrigin, tested );
			}
			trap->Trace( &tr, eye, NULL, NULL, end, shooter->s.number, MASK_SHOT, qfalse,
				G2TRFLAG_DOGHOULTRACE | G2TRFLAG_GETSURFINDEX | G2TRFLAG_THICK | G2TRFLAG_HITCORPSES, lod );
			if ( t < level.time ) {
				G_NetRewindPutBack();
			}
			trap->Print( "nmlead %i age %i rule %i hit %i lead %.1f dz %.1f speed %.0f vz %.0f got %i %.2f\n", level.time, age, rule,
				tr.entityNum == target->s.number, sqrtf( ( tested[0] - seen.origin[0] ) * ( tested[0] - seen.origin[0] ) +
				( tested[1] - seen.origin[1] ) * ( tested[1] - seen.origin[1] ) ), tested[2] - seen.origin[2],
				sqrtf( target->client->ps.velocity[0] * target->client->ps.velocity[0] + target->client->ps.velocity[1] *
				target->client->ps.velocity[1] ), target->client->ps.velocity[2], tr.entityNum, tr.fraction );
		}
	}
}

void G_NetMissileFrame( void ) {
	gentity_t	*ent;
	int			i, a;

	trap->Cvar_Update( &g_netMissileLab );
	trap->Cvar_Update( &g_netMissileLabMs );
	trap->Cvar_Update( &g_netMissileCredit );
	trap->Cvar_Update( &g_netLeadLab );
	trap->Cvar_Update( &g_netMissileCap );
	trap->Cvar_Update( &g_netMissileFloor );
	trap->Cvar_Update( &g_netMissileWeapons );
	trap->Cvar_Update( &g_netSpreadSeed );
	// this feature's rows of the net announcement table (bg_nettable.h)
	G_NetTableSetInt( "mc", g_netMissileCredit.integer );
	G_NetTableSetInt( "mcf", g_netMissileFloor.integer );
	G_NetTableSetInt( "mcc", g_netMissileCap.integer );
	G_NetTableSetInt( "mcw", g_netMissileWeapons.integer );
	G_NetTableSetInt( "sps", g_netSpreadSeed.integer ? 1 : 0 );
	AnnounceDelays();
	if ( g_netMissileLab.integer == 4 ) {
		// (lab) the scene's target each frame: origin, head and right forearm as the server poses them for its hit tests,
		// against the same printed by the shooter's client for the body it draws (cg_netmissile.c, "nmpose cl")
		// with the sent trajectory, and where a rewind for the shooter places it 12 ms back ("dr", g_netRewindDrawn)
		int viewer = -1;

		for ( i = 0, ent = g_entities; i < level.maxclients; i++, ent++ ) {
			if ( ent->inuse && ent->client && !( ent->r.svFlags & SVF_BOT ) && !strstr( ent->client->pers.netname, "nmTarget" ) ) {
				viewer = i;
			}
		}
		for ( i = 0, ent = g_entities; i < level.maxclients; i++, ent++ ) {
			vec3_t	head, arm;
			nhAt_t	at;

			if ( ent->inuse && ent->client && strstr( ent->client->pers.netname, "nmTarget" ) && ent->health > 0 &&
					BonePos( ent, "cranium", head ) && BonePos( ent, "rradius", arm ) ) {
				const trajectory_t *p = &ent->s.pos;

				trap->Print( "nmpose sv %i org %.1f %.1f %.1f head %.1f %.1f %.1f arm %.1f %.1f %.1f pos %i %i %i "
					"%.2f %.2f %.2f %.2f %.2f %.2f\n", level.time, ent->r.currentOrigin[0], ent->r.currentOrigin[1],
					ent->r.currentOrigin[2], head[0], head[1], head[2], arm[0], arm[1], arm[2], p->trType, p->trTime,
					p->trDuration, p->trBase[0], p->trBase[1], p->trBase[2], p->trDelta[0], p->trDelta[1], p->trDelta[2] );
				if ( G_NetHistoryAt( i, level.time - 12, viewer, &at ) ) {
					trap->Print( "nmpose dr %i org %.1f %.1f %.1f\n", at.time, at.origin[0], at.origin[1], at.origin[2] );
				}
				if ( g_netLeadLab.integer && viewer >= 0 ) {
					LeadLab( ent, &g_entities[viewer] );
				}
			}
		}
	}
	if ( LabPrints() ) {
		static gentity_t	*body[MAX_CLIENTS];

		for ( i = 0, ent = g_entities; i < level.maxclients; i++, ent++ ) {
			if ( ent->inuse && ent->client && !( ent->r.svFlags & SVF_BOT ) && ent->health > 0 ) {
				ent->client->ps.stats[STAT_WEAPONS] |= ( 1 << WP_ROCKET_LAUNCHER ) | ( 1 << WP_BRYAR_PISTOL ) |
					( 1 << WP_BLASTER ) | ( 1 << WP_REPEATER ) | ( 1 << WP_DEMP2 ) | ( 1 << WP_FLECHETTE ) |
					( 1 << WP_BOWCASTER ) | ( 1 << WP_CONCUSSION ) | ( 1 << WP_SABER ) | ( 1 << WP_THERMAL );
				// a saber that blocks (the scene's saber target): a box needs offense, blocking needs defense
				ent->client->ps.fd.forcePowersKnown |= ( 1 << FP_SABER_OFFENSE ) | ( 1 << FP_SABER_DEFENSE );
				ent->client->ps.fd.forcePowerLevel[FP_SABER_OFFENSE] = Q_max( ent->client->ps.fd.forcePowerLevel[FP_SABER_OFFENSE], FORCE_LEVEL_1 );
				ent->client->ps.fd.forcePowerLevel[FP_SABER_DEFENSE] = Q_max( ent->client->ps.fd.forcePowerLevel[FP_SABER_DEFENSE], FORCE_LEVEL_3 );
				ent->client->ps.ammo[AMMO_ROCKETS] = Q_max( ent->client->ps.ammo[AMMO_ROCKETS], 10 );
				ent->client->ps.ammo[AMMO_BLASTER] = Q_max( ent->client->ps.ammo[AMMO_BLASTER], 100 );
				ent->client->ps.ammo[AMMO_POWERCELL] = Q_max( ent->client->ps.ammo[AMMO_POWERCELL], 100 );
				ent->client->ps.ammo[AMMO_METAL_BOLTS] = Q_max( ent->client->ps.ammo[AMMO_METAL_BOLTS], 100 );
				ent->client->ps.ammo[AMMO_THERMAL] = Q_max( ent->client->ps.ammo[AMMO_THERMAL], 10 );
				if ( g_netMissileLab.integer == 3 ) {
					vec3_t fwd, angles;

					if ( !body[i] || !body[i]->inuse || Q_stricmp( body[i]->classname, "netmissile_lab_body" ) ) {
						body[i] = G_Spawn();
						body[i]->classname = "netmissile_lab_body";
						body[i]->r.contents = CONTENTS_BODY;
						body[i]->r.svFlags |= SVF_NOCLIENT;
						VectorSet( body[i]->r.mins, -15, -15, -24 );
						VectorSet( body[i]->r.maxs, 15, 15, 40 );
					}
					VectorSet( angles, 0, ent->client->ps.viewangles[YAW], 0 );
					AngleVectors( angles, fwd, NULL, NULL );
					VectorMA( ent->client->ps.origin, 96, fwd, fwd );
					G_SetOrigin( body[i], fwd );
					trap->LinkEntity( (sharedEntity_t *)body[i] );
				}
			}
		}
	}
	if ( g_netMissileLab.integer == 4 ) {
		SceneFrame();
	}
	if ( g_netMissileLab.integer == 2 && G_NetHistoryOn() ) {
		LabFire();
		if ( nmClockImport ) {
			trap->G2API_SetTime( level.previousTime, 0 );
		}
	}
	if ( level.time - nmStat.windowStart >= 1000 ) {
		if ( nmStat.windowStart && nmStat.samples ) {
			trap->Print( "netmissile lab %i ms: %i shots (%i hit the bot live)", g_netMissileLabMs.integer, nmStat.samples,
				nmStat.truthHits );
			for ( a = 1; a < NM_LAB_ARMS; a++ ) {
				trap->Print( "  %s agree %i (bot %i) missed %i falsehit %i other %i early %i late %i err %.1f", nmArmName[a],
					nmStat.agree[a], nmStat.botAgree[a], nmStat.missed[a], nmStat.falseHit[a], nmStat.other[a], nmStat.early[a], nmStat.late[a],
					nmStat.errN[a] ? nmStat.err[a] / nmStat.errN[a] : 0.0f );
			}
			trap->Print( "\n" );
		}
		if ( nmStat.windowStart && nmStat.tHits ) {
			trap->Print( "netmissile target %i ms: %i pose hits, %i found in the catch-up, %i behind a wall from the shot's "
				"start now, bot moved %.1f u since on average, %i from a step starting inside the bot\n",
				g_netMissileLabMs.integer, nmStat.tHits, nmStat.tUnseen, nmStat.tCover, nmStat.tMoved / nmStat.tHits,
				nmStat.tStuck );
		}
		memset( &nmStat, 0, sizeof( nmStat ) );
		nmStat.windowStart = level.time;
	}
}
