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
Your own rocket drawn the moment you fire (netcode design, Layer F, part 1)

Without this, your rocket appears only when the server's missile reaches you: a round trip after the click. With the
server crediting the lost flight (g_netMissileCredit, g_netmissile.c), it would then appear well ahead of the muzzle.

When prediction fires the rocket launcher's primary, this draws a stand-in rocket on the path the server will give
the real one: the same muzzle point (CalcMuzzlePoint's, from the predicted state after the firing command), the same
direction and speed, starting at the firing command's time. A crediting server starts the real rocket at that same
time and tags it with its owner (genericenemyindex = owner + MAX_GENTITIES), so when it arrives the stand-in is
dropped and the real one is drawn in the same place. The stand-in never decides a hit. If it reaches a wall first it
stops being drawn there, and the server's explosion follows. A rocket the server finds hitting something on its first
move (a player close by, found in the catch-up) is never sent as a missile, only as its explosion: the explosion event
ends the stand-in it lies on the path of.

  cg_netMissileDraw 1   draw the stand-in when the server credits missiles (its serverinfo g_netMissileCredit)
  cg_netMissileCore 0    a drawn hit on a player shallower than this (u, how far inside their box the missile's line
                        runs at its closest to their middle) waits for the server's: grazes, where the two disagree
  cg_netMissileImpact 2 walls on the click, but every hit on a player waits for the server's, as a hit on a saber
                        holder does (1: player hits drawn on the click too; 0: it stops at walls and waits for the
                        server's). 2 is the default since 2026-12-09: a drawn hit gains a median 16 ms and was wrong
                        in up to 8 of 21 shots at 600 u (grazes, and rockets that stop their target), and a hit
                        effect cannot be taken back. A missile waiting at a player is let go, and the server's drawn
                        as itself, as soon as a snapshot shows the server's past the far side of that player
  cg_netMissileLab 1    (lab) a line per handover: how long after the click, and how far apart the stand-in and the
                        real rocket were (u)
  cg_netMissileCapture N  (lab) a JPEG screenshot every N ms of game time, named nm_<cg.time>, for the two-view recording
                        (a demo replays the shooter's own shots a ping late, so the shooter's view is captured live)
  cg_netMissileScript 1 (lab, the two-view scene) the shooter: fires the rocket when the other player, as drawn here,
                        will cross the aim line as the rocket gets there (a lead, as a good player does), less
                        cg_netMissileLeadMs (45); cg_netMissileFireDir 1 or -1: only when it runs to this player's
                        right or left (the scene's cover side)
  cg_netMissileScriptAlt 1 (lab) the shooter fires the alt (the bowcaster's single bolt)
  cg_netMissileScriptHold N (lab) the shooter holds the fire N ms before letting go (a charged fire: the bowcaster's
                        fan of bolts, the thermal's throw), and leads by that much more
  cg_netMissileScript 2 (lab) the target: strafes right and left, turning cg_netMissileStrafeU either side of where
                        it was when the script started (the scene puts it there)
  With cg_netMissileLab 1 each rocket impact on the target is printed by both: on the target's own screen, how long
  the rocket had been in view before it hit (0: never), and whether the shooter could see the target there.
  Commands go through the command buffer, so the scripts run only once a cfg has no wait pending.

Its impact (cg_netMissileImpact 1, default) is drawn here too, where the drawn missile meets what this player sees:
a player (their mesh, or their box when a thin bolt ends a move inside it, as the server counts it) or a wall. The
server's own impact event then arrives a round trip later; when it agrees (same kind, within 48 u) it is not shown
again. When it doesn't, it is shown as well. When the server's impact comes before the drawn missile has got there,
it is held and shown when the drawn missile reaches it. Once the server's missile arrives, the drawn one takes over
its path and the server's is not drawn: the impact is always drawn on the drawn one.

Every fire that makes one straight-flying missile: the pistol (both fires), the E-11 (both), the repeater's primary,
the DEMP2's primary, the concussion rifle's primary, the rocket launcher's primary and the bowcaster's alt; and the
repeater's alt blob, which falls (TR_GRAVITY, the server's path exactly: a fixed speed and lift); and the thermal
detonator, whose speed is the charge, worked out from the predicted state as the server does when it measures the
charge on the command clock (its g_fixWeaponChargeTime, in serverinfo).

A fire's random parts (the E-11 alt's and the repeater's spread, the flechette's other four shards, its alt bombs, the
bowcaster primary's bolts, their speeds and the charge's count of them) are drawn exactly when the server seeds them
(g_netSpreadSeed, in serverinfo; bg_netspread.h): every missile of the fire gets its own stand-in. Without it, a fire
with spread (the E-11's alt, the repeater) is drawn on the aim line and handed over to the real bolt a few units off
it, the flechette's first shard alone is drawn, and the bowcaster primary and flechette alt are not drawn.

Bounces: what bounces by half (FL_BOUNCE_HALF: the thermal's primary, the flechette's alt bombs) is bounced here as
G_BounceMissile does it, and handed over by where it is once the server's arrives. Shards and the bowcaster's alt
bolt (FL_BOUNCE_SHRAPNEL, FL_BOUNCE) are let go at the first wall, and the server's is drawn as itself from there.

A handover needs the real missile to start where and when the stand-in did, the same way (within the fire's spread):
a reflected or deflected bolt keeps its owner's tag but starts again somewhere else, and must not take a later shot's
stand-in.

A drawn hit on a player holding a lit saber is not shown: the server may block it (saber blocks are judged on the
server, on state the client doesn't have). The drawn missile stops there and the server's impact, or its block, is
shown when it comes. The flechette's first shard does the same on any player: about half its drawn hits were not
the server's (2026-12-08), and its other four shards' hits come from the server anyway. The mark a hit leaves on a
player is placed when the server agrees, where the drawn hit was.

When the server credits less than the flight lost (its g_netMissileCap, or g_netMissileFloor: only the ping above
it), it starts the rocket later than the click: at the time it got the command, less the credit. The stand-in then
leaves the muzzle that much after the click: estimated from the snapshot's ping (the flight lost is the ping plus
about 28 ms, measured 2026-12-08, less the credit) until a handover shows it, then from the last handovers.

Other players' missiles drawn in the present (cg_netMissileAhead, default 0; a client option, no rule change)

Everything another player owns is drawn about one update behind, so it can be blended between two updates. A missile
flying straight needs no blending: its path is known. With this on, such a missile is drawn where it is at the newest
update's time (the current drawing time plus the gap between the two updates held), stopping at walls:
- a missile new in the newest update is drawn at once, not an update later;
- its impact in the newest update is shown at once, so the drawn missile never waits at the wall or the target for
  the explosion (the update's own event is then skipped as already seen);
- the newest update's path is used, so a deflected or pushed missile turns an update sooner.
Straight means TR_LINEAR, or the repeater's alt blob, which falls but never bounces: not homing rockets (rocket alt
fire), not bouncing ones (they stay as before), not your own when the server tags missiles (the stand-in above draws
those).
=========================================================================
*/

#include "cg_local.h"
#include "cg_netmissile.h"
#include "game/bg_netspread.h"

#define NM_DRAWN		32			// a flechette fire makes five, a bowcaster fire up to five
#define NM_SHOTS		5			// the most missiles one fire makes
#define NM_DRAW_MAX_MS	1000		// a stand-in nobody claims by then is dropped
#define NM_ROCKET_SPEED	900			// ROCKET_VELOCITY in g_weapon.c

#define NM_IMPACT_WAIT	1000		// a drawn impact the server's never matched is forgotten after this
#define NM_MATCH_MS		50			// once the delay is known, a real missile starts within this of its stand-in

void CG_G2MarkEvent( entityState_t *es );	// cg_event.c

typedef struct {
	qboolean		active, stopped;
	int				fireTime;
	int				weapon, alt, speed;
	trajectory_t	pos;
	vec3_t			last;
	int				lastTime;				// when it was at last
	int				entity, entityTrTime;	// the server's missile it took over (number + 1), and that missile's start
	int				impact, impactTime;		// drawn impact: 1 a player, 2 a wall (0 none), and when
	vec3_t			impactPos;
	int				impactVictim, stopTime;	// the player a drawn hit was on; when it stopped without one
	vec3_t			impactRel, impactDir;	// where on them (from their origin) and the flight's direction, for the mark
	entityState_t	waitState;				// the held impact's event, for its mark
	int				wait, waitEnt, waitParm, waitTime;	// the server's impact event, held until the drawn one gets there
	int				waitAt;					// when the drawn one gets there
	vec3_t			waitPos;
	qboolean		bounced;				// bounced here (pos starts at the bounce): handed over by where it is
	int				stopVictim;				// the player it stopped at to wait for the server's hit (number + 1)
	qboolean		released;				// the server's missile went past that player: drawn as itself now
} nmDrawn_t;

static vmCvar_t		cg_netMissileCore, cg_netMissileScriptHold;
static int			nmAnnounced = -1, nmAnnouncedTime, nmDelayTime;	// the server's figure for our delay (nmd), when
static vmCvar_t		cg_netMissileScriptAlt, cg_netMissileDraw, cg_netMissileLab, cg_netMissileCapture, cg_netMissileScript, cg_netMissileStrafeU, cg_netMissileLeadMs, cg_netMissileFireDir, cg_netMissileAhead, cg_netMissileImpact;
static int			nmCaptureNext, nmAttackUp, nmNextFire, nmStrafePhase = -1;
static vec3_t		nmStrafeCentre, nmStrafeRight;
static int			nmAheadFired[MAX_GENTITIES];	// the newest update's time whose impact in that slot was shown early
static int			nmSeenFirst[MAX_GENTITIES], nmSeenLast[MAX_GENTITIES];
static int			nmSeenNewest[MAX_GENTITIES];	// (lab) the newest update's server time when it was first drawn	// when a missile in that slot was first and last drawn
static nmDrawn_t	nmDrawn[NM_DRAWN];
static int			nmClaimed[MAX_GENTITIES];	// the trTime of the real missile already matched in that slot, + 1
static vmCvar_t		cg_netMissileNextStep;	// lab: NextStepMeets below
static int			nmServerCredit, nmServerCap, nmServerFloor = -1, nmServerCreditTime = -1, nmServerFrame = 25;
static int			nmSeeded, nmChargeKnown;	// the server's g_netSpreadSeed and g_fixWeaponChargeTime
static float		nmDelay = -1;	// how long after the click the server starts our rocket, learned from handovers (-1: not yet)
static int			nmRecent[16], nmRecentNext;	// firing command times already given a stand-in
static int			nmRecentSeq[16];			// and the fire event's sequence number, + 1

void CG_NetMissileInit( void ) {
	// in userinfo: the server sends a client that draws stand-ins its delay (nmd)
	trap->Cvar_Register( &cg_netMissileDraw, "cg_netMissileDraw", "1", CVAR_ARCHIVE | CVAR_USERINFO );
	trap->Cvar_Register( &cg_netMissileCore, "cg_netMissileCore", "0", CVAR_ARCHIVE );
	nmAnnounced = -1;
	nmAnnouncedTime = nmDelayTime = 0;
	trap->Cvar_Register( &cg_netMissileLab, "cg_netMissileLab", "0", CVAR_NONE );
	trap->Cvar_Register( &cg_netMissileCapture, "cg_netMissileCapture", "0", CVAR_NONE );
	trap->Cvar_Register( &cg_netMissileScript, "cg_netMissileScript", "0", CVAR_NONE );
	trap->Cvar_Register( &cg_netMissileScriptAlt, "cg_netMissileScriptAlt", "0", CVAR_NONE );
	trap->Cvar_Register( &cg_netMissileScriptHold, "cg_netMissileScriptHold", "0", CVAR_NONE );
	trap->Cvar_Register( &cg_netMissileStrafeU, "cg_netMissileStrafeU", "122", CVAR_NONE );
	trap->Cvar_Register( &cg_netMissileNextStep, "cg_netMissileNextStep", "0", CVAR_NONE );
	trap->Cvar_Register( &cg_netMissileLeadMs, "cg_netMissileLeadMs", "45", CVAR_NONE );
	trap->Cvar_Register( &cg_netMissileFireDir, "cg_netMissileFireDir", "0", CVAR_NONE );
	trap->Cvar_Register( &cg_netMissileAhead, "cg_netMissileAhead", "0", CVAR_ARCHIVE );
	trap->Cvar_Register( &cg_netMissileImpact, "cg_netMissileImpact", "2", CVAR_ARCHIVE );
	memset( nmAheadFired, 0, sizeof( nmAheadFired ) );
	nmCaptureNext = nmAttackUp = nmNextFire = 0;
	nmStrafePhase = -1;
	memset( nmSeenFirst, 0, sizeof( nmSeenFirst ) );
	memset( nmSeenLast, 0, sizeof( nmSeenLast ) );
	memset( nmDrawn, 0, sizeof( nmDrawn ) );
	memset( nmClaimed, 0, sizeof( nmClaimed ) );
	memset( nmRecent, 0, sizeof( nmRecent ) );
	memset( nmRecentSeq, 0, sizeof( nmRecentSeq ) );
	nmServerCreditTime = -1;
	nmDelay = -1;
}

static qboolean On( void ) {
	if ( cg.time != nmServerCreditTime ) {
		nmServerCreditTime = cg.time;
		const char *info = CG_ConfigString( CS_SERVERINFO ), *cap = Info_ValueForKey( info, "g_netMissileCap" );

		nmServerCredit = atoi( Info_ValueForKey( info, "g_netMissileCredit" ) );
		const char *floor = Info_ValueForKey( info, "g_netMissileFloor" );

		nmServerCap = cap[0] ? Q_max( 0, atoi( cap ) ) : 100000;
		nmServerFloor = floor[0] ? atoi( floor ) : -1;
		nmServerFrame = 1000 / Com_Clampi( 1, 1000, atoi( Info_ValueForKey( info, "sv_fps" ) ) ? atoi( Info_ValueForKey( info, "sv_fps" ) ) : 40 );
		nmSeeded = atoi( Info_ValueForKey( info, "g_netSpreadSeed" ) );
		nmChargeKnown = atoi( Info_ValueForKey( info, "g_fixWeaponChargeTime" ) );
		trap->Cvar_Update( &cg_netMissileDraw );
		trap->Cvar_Update( &cg_netMissileLab );
		trap->Cvar_Update( &cg_netMissileAhead );
		trap->Cvar_Update( &cg_netMissileImpact );
		trap->Cvar_Update( &cg_netMissileCore );
	}
	return cg_netMissileDraw.integer && nmServerCredit && !cg.demoPlayback;
}

// the speed of the one straight missile a fire makes (g_weapon.c), or 0: no stand-in for it
static int StandInSpeed( int weapon, qboolean alt ) {
	switch ( weapon ) {
	case WP_BRYAR_PISTOL:		return 1600;				// BRYAR_PISTOL_VEL, both fires
	case WP_BLASTER:			return 2300;				// BLASTER_VELOCITY, both fires
	case WP_REPEATER:			return alt ? 1100 : 1600;	// REPEATER_ALT_VELOCITY (it falls), REPEATER_VELOCITY
	case WP_DEMP2:				return alt ? 0 : 1800;		// DEMP2_VELOCITY
	case WP_CONCUSSION:			return alt ? 0 : 3000;		// CONC_VELOCITY; the alt is a beam
	case WP_ROCKET_LAUNCHER:	return alt ? 0 : NM_ROCKET_SPEED;	// the alt homes
	case WP_FLECHETTE:			return alt ? 0 : 3500;		// FLECHETTE_VEL: the first shard, on the aim; the alt falls
	case WP_BOWCASTER:			return alt ? 1300 : 0;		// BOWCASTER_VELOCITY: the alt's one bolt (the primary's
															// bolts each get a random speed)
	default:					return 0;
	}
}

// a fire's missile carries EF_ALT_FIRING when made by the alt fire, except the bowcaster's, the other way about (its
// primary's bolts are made with the alt flag, its alt's bolt without: g_weapon.c). Maps either way.
static int FlagAlt( int weapon, int alt ) {
	return weapon == WP_BOWCASTER ? !alt : alt;
}

// does this fire get stand-ins here (with the server's settings as they are)?
static qboolean Drawn( int weapon, int alt ) {
	switch ( weapon ) {
	case WP_FLECHETTE:	return !alt || nmSeeded;
	case WP_BOWCASTER:	return alt || ( nmSeeded && nmChargeKnown );
	case WP_THERMAL:	return nmChargeKnown != 0;
	default:			return StandInSpeed( weapon, alt ) != 0;
	}
}

// the same fire: the weapon, and its alt or primary (the thermal's missile carries no alt flag either way)
static qboolean SameFire( const nmDrawn_t *d, int weapon, int alt ) {
	return d->weapon == weapon && ( weapon == WP_THERMAL || d->alt == alt ) ? qtrue : qfalse;
}

// a drawn hit on a player that waits for the server's (cg_netMissileImpact 2; the flechette's shards and bombs, and the
// thermal, always)
static qboolean HitWaits( int weapon ) {
	return cg_netMissileImpact.integer == 2 || weapon == WP_FLECHETTE || weapon == WP_THERMAL ? qtrue : qfalse;
}

// bounces off walls on the server (FL_BOUNCE, FL_BOUNCE_SHRAPNEL): the stand-in is let go at a wall
static qboolean Bounces( int weapon, int alt ) {
	return ( weapon == WP_FLECHETTE && !alt ) || ( weapon == WP_BOWCASTER && alt ) ? qtrue : qfalse;
}

// bounces by half (FL_BOUNCE_HALF: the thermal's primary, the flechette's alt bombs): bounced here as on the server
static qboolean BouncesHalf( int weapon, int alt ) {
	return ( weapon == WP_THERMAL && !alt ) || ( weapon == WP_FLECHETTE && alt ) ? qtrue : qfalse;
}

// how closely the real missile's direction must match the stand-in's: exactly when the server seeds the spread (and
// always for the flechette's first shard: the other shards fly up to 4 degrees off it); else a fire with spread (the
// E-11's alt, the repeater: under 2.3 degrees) within 8
static float AimDot( int weapon, int alt ) {
	return nmSeeded || weapon == WP_FLECHETTE ? 0.99999f : 0.99f;
}

// is this the stand-in's missile: started from the same muzzle, the same way, at about the same time? A bolt a saber
// sent back, or one that bounced, starts again somewhere else.
static qboolean Matches( const nmDrawn_t *d, const entityState_t *s ) {
	vec3_t a, b;

	if ( abs( d->pos.trTime - s->pos.trTime ) > ( nmDelay >= 0 ? NM_MATCH_MS : NM_DRAW_MAX_MS ) ||
			Distance( d->pos.trBase, s->pos.trBase ) > 32 ) {
		return qfalse;
	}
	VectorNormalize2( d->pos.trDelta, a );
	VectorNormalize2( s->pos.trDelta, b );
	return DotProduct( a, b ) >= AimDot( d->weapon, d->alt ) ? qtrue : qfalse;
}

// how closely they point the same way (1: exactly)
static float Dir( const nmDrawn_t *d, const entityState_t *s ) {
	vec3_t a, b;

	VectorNormalize2( d->pos.trDelta, a );
	VectorNormalize2( s->pos.trDelta, b );
	return DotProduct( a, b );
}

// could a lit saber block this missile on the server (G_MissileImpact)? Rockets, the DEMP2, the concussion rifle and
// the repeater alt blob are never blocked; everything else may be, when the player holds a lit saber, by state the
// client doesn't have
static qboolean MayBlock( int victim, int weapon, int alt ) {
	const entityState_t	*es;
	const clientInfo_t	*ci;

	if ( victim < 0 || victim >= MAX_CLIENTS || weapon == WP_ROCKET_LAUNCHER || weapon == WP_DEMP2 || weapon == WP_CONCUSSION ||
			( weapon == WP_REPEATER && alt ) ) {
		return qfalse;
	}
	es = &cg_entities[victim].currentState;
	ci = &cgs.clientinfo[victim];
	if ( es->weapon != WP_SABER || es->saberInFlight ) {
		return qfalse;
	}
	// saberHolstered: 0 all lit, 1 one off (two sabers or blades), 2 all off
	return !es->saberHolstered || ( es->saberHolstered == 1 && ( ci->saber[1].model[0] || ci->saber[0].numBlades > 1 ) ) ?
		qtrue : qfalse;
}

// the primary's speed, for the scripted shooter's lead (the flechette and bowcaster too)
static int PrimarySpeed( int weapon ) {
	switch ( weapon ) {
	case WP_FLECHETTE:	return 3500;	// FLECHETTE_VEL
	case WP_BOWCASTER:	return 1300;	// BOWCASTER_VELOCITY, give or take 30%
	case WP_THERMAL:	return 900;		// TD_VELOCITY at full charge (the script taps: it is thrown short)
	default:			return StandInSpeed( weapon, qfalse );
	}
}

// CalcMuzzlePoint (g_weapon.c) from the predicted state, as FireWeapon calls it after the firing command
static void MuzzlePoint( const playerState_t *ps, vec3_t forward, vec3_t muzzle ) {
	vec3_t right, up;

	AngleVectors( ps->viewangles, forward, right, up );
	VectorCopy( ps->origin, muzzle );
	VectorMA( muzzle, WP_MuzzlePoint[ps->weapon][0], forward, muzzle );
	VectorMA( muzzle, WP_MuzzlePoint[ps->weapon][1], right, muzzle );
	muzzle[2] += ps->viewheight + WP_MuzzlePoint[ps->weapon][2];
	SnapVector( muzzle );
}

// how long after the click the server will start our missile. The server starts a credited shot a fixed delay after
// the click (G_NetCreditStart, g_netmissile.c), so the last handover shows it exactly. Until one has, an estimate from
// the snapshot's ping, worked out as the server does (NM_LOST_EXTRA 28); that ping is measured here and runs a little
// higher than the server's figure, which is not sent.
// before the server's own figure (nmd) arrives: an estimate from the stock ping. The server credits by its true ping
// (g_netping.c), which read 12 ms over the stock ping at 33 and 97 ms round trips (2026-12-09), and a missile loses its
// true ping plus half a server frame
#define NM_TRUE_OVER_STOCK	12

int CG_NetMissileDelay( void ) {
	const int	ping = ( cg.snap ? cg.snap->ping : 0 ) + NM_TRUE_OVER_STOCK;
	const int	lost = ping + nmServerFrame / 2;
	int			credit = Q_min( nmServerCap, lost );

	if ( nmAnnounced >= 0 && ( nmDelay < 0 || nmAnnouncedTime >= nmDelayTime ) ) {
		return nmAnnounced;		// the server's own figure, sent when it changes
	}
	if ( nmDelay >= 0 ) {
		return (int)nmDelay;
	}
	if ( nmServerFloor >= 0 ) {
		credit = Com_Clampi( 0, nmServerCap, ping - nmServerFloor );
	}
	return Q_max( 0, lost - credit );
}

// the server's figure for how long after the click it starts our missiles (nmd, sent when it changes)
void CG_NetMissileDelay_f( void ) {
	nmAnnounced = Q_max( 0, atoi( CG_Argv( 1 ) ) );
	nmAnnouncedTime = cg.time;
}

// how far inside a player's box (as drawn) the missile's line runs at its closest to their middle: the box's half width
// less the line's distance from their vertical axis, or the height left above or below there, whichever is less
static float HitDepth( int number, const vec3_t at, const vec3_t delta ) {
	const centity_t		*c = &cg_entities[number];
	const entityState_t	*es = &c->currentState;
	const int			x = es->solid & 255, zd = ( es->solid >> 8 ) & 255, zu = ( ( es->solid >> 16 ) & 255 ) - 32;
	const float			l = sqrtf( delta[0] * delta[0] + delta[1] * delta[1] );
	const float			rx = at[0] - c->lerpOrigin[0], ry = at[1] - c->lerpOrigin[1];
	float				side, along, z;

	if ( !es->solid || es->solid == SOLID_BMODEL ) {
		return 999;
	}
	if ( l < 0.001f ) {
		side = sqrtf( rx * rx + ry * ry );
		along = 0;
	} else {
		side = fabsf( rx * delta[1] - ry * delta[0] ) / l;
		along = -( rx * delta[0] + ry * delta[1] ) / l;
	}
	z = at[2] - c->lerpOrigin[2] + ( l < 0.001f ? 0 : delta[2] / l * along );
	return Q_min( x - side, Q_min( z + zd, zu - z ) );
}

// the half size of the missile a fire makes (g_weapon.c), for the drawn missile's traces
static float MissileSize( int weapon, int alt ) {
	switch ( weapon ) {
	case WP_ROCKET_LAUNCHER:
	case WP_CONCUSSION:		return 3;	// ROCKET_SIZE
	case WP_DEMP2:			return 2;	// DEMP2_SIZE
	case WP_BOWCASTER:		return 2;	// BOWCASTER_SIZE
	case WP_FLECHETTE:		return alt ? 3 : 1;	// the bombs' 3, FLECHETTE_SIZE
	case WP_THERMAL:		return 3;
	case WP_REPEATER:		return alt ? 3 : 0;	// REPEATER_ALT_SIZE
	case WP_BRYAR_PISTOL:	return alt ? 1 : 0;	// BRYAR_ALT_SIZE
	default:				return 0;
	}
}

// a point inside a player's box as this player draws it
static qboolean InPlayerBox( int number, const vec3_t p ) {
	const centity_t		*c = &cg_entities[number];
	const entityState_t	*es = &c->currentState;
	const int			x = es->solid & 255, zd = ( es->solid >> 8 ) & 255, zu = ( ( es->solid >> 16 ) & 255 ) - 32;

	if ( !c->currentValid || es->eType != ET_PLAYER || !es->solid || es->solid == SOLID_BMODEL ) {
		return qfalse;
	}
	return fabs( p[0] - c->lerpOrigin[0] ) <= x && fabs( p[1] - c->lerpOrigin[1] ) <= x &&
		p[2] >= c->lerpOrigin[2] - zd && p[2] <= c->lerpOrigin[2] + zu ? qtrue : qfalse;
}

// p inside the player's box as it is at time (drawn now, moved along its sent velocity for the difference)
static qboolean InPlayerBoxAt( int number, const vec3_t p, int time ) {
	const centity_t	*c = &cg_entities[number];
	vec3_t			q;

	VectorMA( p, -( time - cg.time ) * 0.001f, c->currentState.pos.trDelta, q );
	return InPlayerBox( number, q );
}

// the impact effects CG_EntityEvent shows for a missile event (hit a player, or a wall: metal or not)
static void ImpactEffect( int weapon, int alt, int kind, vec3_t pos, vec3_t dir, int victim, qboolean metal, int charge ) {
	alt = FlagAlt( weapon, alt );	// drawn as the missile's flag draws it
	if ( kind == 1 ) {
		CG_MissileHitPlayer( weapon, pos, dir, victim, alt ? qtrue : qfalse );
		CG_Gore_MissileHit( victim, weapon, pos, dir );
	} else {
		CG_MissileHitWall( weapon, 0, pos, dir, metal ? IMPACTSOUND_METAL : IMPACTSOUND_DEFAULT, alt ? qtrue : qfalse,
			alt ? charge : 0 );
	}
}

// g_weapon.c's values for the fires worked out below
#define NM_BLASTER_SPREAD		1.6f
#define NM_REPEATER_SPREAD		1.4f
#define NM_FLECHETTE_SHOTS		5
#define NM_FLECHETTE_SPREAD		4.0f
#define NM_BOWCASTER_SPREAD		5.0f	// BOWCASTER_ALT_SPREAD, used by the primary's fan
#define NM_BOWCASTER_VEL_RANGE	0.3f
#define NM_BOWCASTER_UNIT		200.0f	// BOWCASTER_CHARGE_UNIT
#define NM_TD_VELOCITY			900
#define NM_TD_MIN_CHARGE		0.15f

// a missile's velocity as CreateMissile makes it: the aim turned by pitch and yaw (degrees), at speed, snapped
static void Aimed( const vec3_t forward, float pitch, float yaw, float speed, vec3_t delta ) {
	vec3_t angs, dir;

	vectoangles( forward, angs );
	angs[PITCH] += pitch;
	angs[YAW] += yaw;
	AngleVectors( angs, dir, NULL, NULL );
	VectorScale( dir, speed, delta );
	SnapVector( delta );
}

// the missiles this fire makes, as the server makes them (g_weapon.c, its random draws in the same order when it seeds
// them): their trajectory type and velocity. 0: none drawn.
static int FireShots( const playerState_t *ps, int alt, const vec3_t forward, trajectory_t *out ) {
	int		seed = BG_NetSpreadSeed( ps->commandTime, ps->clientNum );
	int		i, n = 0;
	float	pitch, yaw, speed;

	if ( !Drawn( ps->weapon, alt ) ) {
		return 0;
	}
	switch ( ps->weapon ) {
	case WP_BLASTER:
	case WP_REPEATER:
		if ( ps->weapon == WP_REPEATER && alt ) {
			out[0].trType = TR_GRAVITY;			// WP_RepeaterAltFire: falls, with a lift after the snap
			VectorScale( forward, StandInSpeed( ps->weapon, alt ), out[0].trDelta );
			SnapVector( out[0].trDelta );
			out[0].trDelta[2] += 40.0f;
			return 1;
		}
		pitch = yaw = 0;
		if ( nmSeeded && ( ps->weapon == WP_REPEATER || alt ) ) {
			const float spread = ps->weapon == WP_REPEATER ? NM_REPEATER_SPREAD : NM_BLASTER_SPREAD;

			pitch = BG_NetSpread( &seed, -1.0f, 1.0f ) * spread;
			yaw = BG_NetSpread( &seed, -1.0f, 1.0f ) * spread;
		}
		out[0].trType = TR_LINEAR;
		Aimed( forward, pitch, yaw, StandInSpeed( ps->weapon, alt ), out[0].trDelta );
		return 1;

	case WP_FLECHETTE:
		if ( alt ) {
			for ( i = 0; i < 2; i++ ) {		// WP_FlechetteAltFire, WP_CreateFlechetteBouncyThing
				pitch = -( BG_NetSpread( &seed, 0.0f, 1.0f ) * 4 + 8 );
				yaw = BG_NetSpread( &seed, -1.0f, 1.0f ) * 2;
				speed = 700 + BG_NetSpread( &seed, 0.0f, 1.0f ) * 700;
				BG_NetSpread( &seed, 0.0f, 1.0f );	// its fuse
				out[n].trType = TR_GRAVITY;
				Aimed( forward, pitch, yaw, speed, out[n].trDelta );
				n++;
			}
			return n;
		}
		for ( i = 0; i < ( nmSeeded ? NM_FLECHETTE_SHOTS : 1 ); i++ ) {	// WP_FlechetteMainFire
			pitch = yaw = 0;
			if ( i ) {
				pitch = BG_NetSpread( &seed, -1.0f, 1.0f ) * NM_FLECHETTE_SPREAD;
				yaw = BG_NetSpread( &seed, -1.0f, 1.0f ) * NM_FLECHETTE_SPREAD;
			}
			out[n].trType = TR_LINEAR;
			Aimed( forward, pitch, yaw, StandInSpeed( ps->weapon, qfalse ), out[n].trDelta );
			n++;
		}
		return n;

	case WP_BOWCASTER:
		if ( alt ) {
			out[0].trType = TR_LINEAR;
			VectorScale( forward, StandInSpeed( ps->weapon, alt ), out[0].trDelta );
			SnapVector( out[0].trDelta );
			return 1;
		}
		{	// WP_BowcasterMainFire: a fan of bolts, one more for each 200 ms of charge, odd, 1 to 5
			int count = (int)( ( ps->commandTime - ps->weaponChargeTime ) / NM_BOWCASTER_UNIT );

			count = Com_Clampi( 1, 5, count );
			if ( !( count & 1 ) ) {
				count--;
			}
			for ( i = 0; i < count; i++ ) {
				speed = 1300 * ( BG_NetSpread( &seed, -1.0f, 1.0f ) * NM_BOWCASTER_VEL_RANGE + 1.0f );
				pitch = BG_NetSpread( &seed, -1.0f, 1.0f ) * NM_BOWCASTER_SPREAD * 0.2f;
				yaw = ( i + 0.5f ) * NM_BOWCASTER_SPREAD - count * 0.5f * NM_BOWCASTER_SPREAD;
				out[n].trType = TR_LINEAR;
				Aimed( forward, pitch, yaw, speed, out[n].trDelta );
				n++;
			}
		}
		return n;

	case WP_THERMAL:
		{	// WP_FireThermalDetonator: the speed is the charge, on the command clock (g_fixWeaponChargeTime)
			float charge = (float)( ps->commandTime - ps->weaponChargeTime );

			charge = charge / (float)NM_TD_VELOCITY;
			charge = charge > 1.0f ? 1.0f : charge < NM_TD_MIN_CHARGE ? NM_TD_MIN_CHARGE : charge;
			out[0].trType = TR_GRAVITY;
			VectorScale( forward, NM_TD_VELOCITY * charge, out[0].trDelta );
			if ( ps->stats[STAT_HEALTH] >= 0 ) {
				out[0].trDelta[2] += 120;
			}
			SnapVector( out[0].trDelta );
		}
		return 1;

	default:
		out[0].trType = TR_LINEAR;
		VectorScale( forward, StandInSpeed( ps->weapon, alt ), out[0].trDelta );
		SnapVector( out[0].trDelta );
		return 1;
	}
}

void CG_NetMissileFired( const playerState_t *ps, int oldEventSequence ) {
	nmDrawn_t		*d = NULL;
	vec3_t			forward, muzzle;
	trajectory_t	shots[NM_SHOTS];
	int				i, k, n, fired = 0, alt = 0, fireSeq = 0, slot = -1;

	if ( ps->eventSequence == oldEventSequence || !On() ) {
		return;
	}
	for ( i = oldEventSequence; i < ps->eventSequence; i++ ) {
		const int ev = ps->events[i & ( MAX_PS_EVENTS - 1 )] & ~EV_EVENT_BITS;

		if ( ev == EV_FIRE_WEAPON || ev == EV_ALT_FIRE ) {
			fired = 1;
			alt = ev == EV_ALT_FIRE;
			fireSeq = i + 1;
		}
	}
	if ( !fired ) {
		return;
	}
	// prediction replays the command every frame: one set of stand-ins per firing command
	for ( i = 0; i < 16; i++ ) {
		if ( nmRecent[i] == ps->commandTime ) {
			return;
		}
	}
	// the input clock (cl_cmdRate) shows prediction the command being built, then the finished one: the same shot
	// (the same event) from a later command time. Its stand-ins are made again from the finished command, the one
	// the server gets, so the start and the seeded spread are the server's
	for ( i = 0; i < 16 && slot < 0; i++ ) {
		if ( nmRecentSeq[i] == fireSeq && nmRecent[i] < ps->commandTime && nmRecent[i] > ps->commandTime - 100 ) {
			slot = i;
			for ( k = 0; k < NM_DRAWN; k++ ) {
				if ( nmDrawn[k].active && nmDrawn[k].fireTime == nmRecent[i] ) {
					nmDrawn[k].active = qfalse;
				}
			}
		}
	}
	MuzzlePoint( ps, forward, muzzle );
	n = FireShots( ps, alt, forward, shots );
	if ( !n ) {
		return;
	}
	if ( slot < 0 ) {
		slot = nmRecentNext++ & 15;
	}
	nmRecent[slot] = ps->commandTime;
	nmRecentSeq[slot] = fireSeq;
	for ( k = 0; k < n; k++ ) {
		for ( d = NULL, i = 0; i < NM_DRAWN && !d; i++ ) {
			if ( !nmDrawn[i].active ) {
				d = &nmDrawn[i];
			}
		}
		if ( !d ) {
			return;
		}
		memset( d, 0, sizeof( *d ) );
		d->active = qtrue;
		d->fireTime = ps->commandTime;
		d->weapon = ps->weapon;
		d->alt = alt;
		d->pos.trType = shots[k].trType;
		VectorCopy( shots[k].trDelta, d->pos.trDelta );
		d->speed = Q_max( 1, (int)VectorLength( d->pos.trDelta ) );
		// the server starts it at most its cap back from when it gets the command
		d->pos.trTime = ps->commandTime + CG_NetMissileDelay();
		VectorCopy( muzzle, d->pos.trBase );
		VectorCopy( muzzle, d->last );
		d->lastTime = d->pos.trTime;
		d->stopTime = d->fireTime;
		if ( cg_netMissileLab.integer ) {
			trap->Print( "netmissile stand-in path: weapon %i start %i base %.0f %.0f %.0f delta %.0f %.0f %.0f\n", d->weapon,
				d->pos.trTime, muzzle[0], muzzle[1], muzzle[2], d->pos.trDelta[0], d->pos.trDelta[1], d->pos.trDelta[2] );
		}
	}
}

// a mesh trace as the server makes it for a missile (g_missile.c): at its g_g2TraceLod (sent in its serverinfo; stock 3)
// and G2TRFLAG_THICK, at least 1 u across. The player's own drawing uses cg_g2TraceLod and the missile's size.
static void ServerMeshTrace( trace_t *tr, const vec3_t a, const vec3_t b, float r ) {
	const char	*lod = Info_ValueForKey( CG_ConfigString( CS_SERVERINFO ), "g_g2TraceLod" );
	const int	keep = cg_g2TraceLod.integer;
	vec3_t		mins, maxs;

	r = Q_max( 1.0f, r );
	VectorSet( mins, -r, -r, -r );
	VectorSet( maxs, r, r, r );
	cg_g2TraceLod.integer = lod[0] ? atoi( lod ) : 3;
	CG_G2Trace( tr, a, mins, maxs, b, cg.clientNum, MASK_SHOT );
	cg_g2TraceLod.integer = keep;
}

// where a point lies on a drawn missile's path: the time the missile is closest to it, and how far off the path it
// is (u). A straight path by projection; an arc by stepping along it 2 ms at a time (an event's worth, rarely).
static int PathTime( const nmDrawn_t *d, const vec3_t p, float *off ) {
	vec3_t	dir, rel, o;
	float	along;

	if ( d->pos.trType == TR_GRAVITY ) {
		int		t, best = d->pos.trTime;
		float	nearest = 1e9f;

		for ( t = d->pos.trTime; t <= d->pos.trTime + NM_DRAW_MAX_MS; t += 2 ) {
			BG_EvaluateTrajectory( &d->pos, t, o );
			if ( Distance( o, p ) < nearest ) {
				nearest = Distance( o, p );
				best = t;
			}
		}
		*off = nearest;
		return best;
	}
	VectorNormalize2( d->pos.trDelta, dir );
	VectorSubtract( p, d->pos.trBase, rel );
	along = DotProduct( rel, dir );
	VectorMA( rel, -along, dir, o );
	*off = VectorLength( o );
	return d->pos.trTime + (int)( along * 1000.0f / Q_max( 1, d->speed ) );
}

// whether the server's missile (c, the one this stand-in took over), at the newest snapshot, is past the far side of
// the player the stand-in stopped at or drew a hit on: then the server did not hit them, and the missile is drawn as
// itself from now, instead of after the ping + 150 ms fallback. Both are taken at the newest snapshot's time; past
// means beyond the box's corner along the flight (15 u * sqrt 2) and the missile's own size.
static qboolean PastTarget( const nmDrawn_t *d, const centity_t *c ) {
	const int				victim = d->impact == 1 ? d->impactVictim : d->stopVictim - 1;
	const centity_t			*v;
	const entityState_t		*ms, *vs;
	int						t;
	vec3_t					m, vo, dir, rel;

	if ( victim < 0 || victim >= MAX_CLIENTS || !cg.snap ) {
		return qfalse;
	}
	v = &cg_entities[victim];
	ms = c->interpolate && cg.nextSnap ? &c->nextState : &c->currentState;
	vs = v->interpolate && cg.nextSnap ? &v->nextState : &v->currentState;
	t = c->interpolate && cg.nextSnap ? cg.nextSnap->serverTime : cg.snap->serverTime;
	BG_EvaluateTrajectory( &ms->pos, t, m );
	BG_EvaluateTrajectoryDelta( &ms->pos, t, dir );
	if ( VectorNormalize( dir ) < 1 ) {
		return qfalse;
	}
	BG_EvaluateTrajectory( &vs->pos, t, vo );
	VectorSubtract( m, vo, rel );
	return DotProduct( rel, dir ) > 21.3f + MissileSize( d->weapon, d->alt );
}

// cg_netMissileNextStep 1 (lab, 2026-12-09): a server step that ends inside a player's box counts only if the next
// step, from p at tb to the path at tb + a frame, meets the player's mesh as they will be then (moved on by their
// velocity, as InPlayerBoxAt does); the server's missile flies on when it does not

static qboolean NextStepMeets( const nmDrawn_t *d, int number, const vec3_t p, int tb, const vec3_t mins,
	const vec3_t maxs ) {
	const centity_t	*c = &cg_entities[number];
	const float		dt = ( tb + nmServerFrame - cg.time ) * 0.001f;
	vec3_t			a, b;
	trace_t			tr;

	if ( !cg_netMissileNextStep.integer ) {
		return qtrue;
	}
	BG_EvaluateTrajectory( &d->pos, tb + nmServerFrame, b );
	VectorMA( p, -dt, c->currentState.pos.trDelta, a );
	VectorMA( b, -dt, c->currentState.pos.trDelta, b );
	CG_G2Trace( &tr, a, mins, maxs, b, cg.clientNum, MASK_SHOT );
	return ( tr.fraction < 1 || tr.startsolid ) && tr.entityNum == number;
}

// moves a drawn missile on to now, and draws its impact where it meets what this player sees: a player's mesh, a wall,
// or a player's box it ends a move inside. qtrue: still flying, at now.
static qboolean Advance( nmDrawn_t *d, vec3_t now, qboolean playersOnly ) {
	trace_t	tr;

	if ( !d->active || d->impact || d->stopped || d->wait || cg.time < d->pos.trTime ) {
		return qfalse;
	}
	BG_EvaluateTrajectory( &d->pos, cg.time, now );
	if ( cg.time <= d->lastTime ) {
		return qtrue;	// already moved this frame
	}
	if ( cg_netMissileImpact.integer ) {
		const float	r = MissileSize( d->weapon, d->alt );
		vec3_t		mins, maxs, fwd;
		int			kind = 0;
		float		depth;
		const char	*path = "mesh";

		VectorSet( mins, -r, -r, -r );
		VectorSet( maxs, r, r, r );
		CG_G2Trace( &tr, d->last, mins, maxs, now, cg.clientNum, MASK_SHOT );
		if ( cg_netMissileLab.integer ) {
			// (lab) the same move traced as the server traces it: does it come out the same?
			trace_t	st;

			ServerMeshTrace( &st, d->last, now, r );
			if ( ( tr.fraction < 1 || tr.startsolid ) != ( st.fraction < 1 || st.startsolid ) ||
					( ( tr.fraction < 1 || tr.startsolid ) && tr.entityNum != st.entityNum ) ) {
				trap->Print( "netmissile mesh check: as drawn %s, as the server traces %s\n",
					tr.fraction < 1 || tr.startsolid ? ( tr.entityNum < MAX_CLIENTS ? "a player" : "a wall" ) : "nothing",
					st.fraction < 1 || st.startsolid ? ( st.entityNum < MAX_CLIENTS ? "a player" : "a wall" ) : "nothing" );
			}
		}
		if ( tr.fraction < 1 || tr.startsolid ) {
			kind = tr.entityNum < MAX_CLIENTS ? 1 : 2;
		} else {
			CG_Trace( &tr, d->last, mins, maxs, now, cg.clientNum, MASK_SHOT );
			if ( tr.entityNum < MAX_CLIENTS ) {
				// the server ends its steps a frame apart, from the shot's start in its catch-up and on its own
				// frames after. A step that ends inside a player's box without meeting the mesh hits on the next
				// step, which starts inside the box (G_RunMissile: start solid) as the player is a frame later, moved
				// on: so a step's end counts if it lies in the box as it will be one server frame on (2026-12-09;
				// testing the box as drawn at the step's end made 19 of 27 drawn repeater hits that the server
				// missed). A step ending in the box but beside the body (a corner, by the waist)
				// flies on when the next step does not touch the mesh: testing that here as well took
				// a rocket to 23 of 23 but the repeater from 28 of 28 to 25, the drawn pose being near but not the
				// server's, so the box alone stays (2026-12-09)
				const int	bases[2] = { d->pos.trTime, cg.snap ? cg.snap->serverTime : 0 };
				int			k, tb;

				for ( k = 0; k < 2 && !kind; k++ ) {
					tb = d->lastTime + nmServerFrame - ( ( ( d->lastTime - bases[k] ) % nmServerFrame ) + nmServerFrame ) % nmServerFrame;
					for ( ; tb <= cg.time && !kind; tb += nmServerFrame ) {
						vec3_t p;

						BG_EvaluateTrajectory( &d->pos, tb, p );
						if ( tb > d->lastTime && InPlayerBoxAt( tr.entityNum, p, tb + nmServerFrame ) &&
								NextStepMeets( d, tr.entityNum, p, tb, mins, maxs ) ) {
							kind = 1;
							path = "box at a server step's end";
							VectorCopy( p, tr.endpos );
						}
					}
				}
			}
		}
		if ( kind == 2 && playersOnly ) {
			return qfalse;	// the server's hit a player this missile has passed: no wall drawn as well
		}
		if ( kind == 2 && BouncesHalf( d->weapon, d->alt ) ) {
			// it bounces on the server (G_BounceMissile, FL_BOUNCE_HALF): the velocity at the wall reflected, at 65%,
			// from just off the wall; it comes to rest on a floor when slow
			const int	hitTime = d->lastTime + (int)( ( cg.time - d->lastTime ) * tr.fraction );
			vec3_t		v;
			float		dot;

			BG_EvaluateTrajectoryDelta( &d->pos, hitTime, v );
			dot = DotProduct( v, tr.plane.normal );
			VectorMA( v, -2 * dot, tr.plane.normal, d->pos.trDelta );
			VectorScale( d->pos.trDelta, 0.65f, d->pos.trDelta );
			if ( tr.plane.normal[2] > 0.2f && VectorLength( d->pos.trDelta ) < 40 ) {
				d->pos.trType = TR_STATIONARY;
				VectorCopy( tr.endpos, d->pos.trBase );
			} else {
				VectorAdd( tr.endpos, tr.plane.normal, d->pos.trBase );
			}
			d->pos.trTime = hitTime;
			d->bounced = qtrue;
			if ( cg_netMissileLab.integer ) {
				trap->Print( "netmissile stand-in bounced at %i\n", hitTime );
			}
			VectorCopy( d->pos.trBase, d->last );
			d->lastTime = hitTime;
			BG_EvaluateTrajectory( &d->pos, cg.time, now );
			return qtrue;
		}
		if ( kind == 2 && Bounces( d->weapon, d->alt ) ) {
			// it bounces on the server: no impact here, and the server's missile is drawn as itself from now
			if ( cg_netMissileLab.integer ) {
				trap->Print( "netmissile stand-in let go at a wall (it bounces)\n" );
			}
			d->active = qfalse;
			return qfalse;
		}
		depth = kind == 1 ? HitDepth( tr.entityNum, tr.endpos, d->pos.trDelta ) : 0;
		if ( kind == 1 && ( MayBlock( tr.entityNum, d->weapon, d->alt ) || HitWaits( d->weapon ) ||
				depth < cg_netMissileCore.value ) ) {
			// the server may block it, the hit waits for the server's, or it grazes: wait for its impact or block
			if ( cg_netMissileLab.integer ) {
				trap->Print( "netmissile impact: not drawn, %s (the server's is waited for), depth %.0f u, at %i\n",
					MayBlock( tr.entityNum, d->weapon, d->alt ) ? "a lit saber's holder" : HitWaits( d->weapon ) ?
					"a player hit that waits" : "a graze", depth, cg.time );
			}
			d->stopped = qtrue;
			d->stopTime = cg.time;
			d->stopVictim = tr.entityNum + 1;
			return qfalse;
		}
		if ( kind ) {
			VectorNormalize2( d->pos.trDelta, fwd );
			if ( tr.startsolid || VectorLengthSquared( tr.plane.normal ) < 0.5f ) {
				VectorScale( fwd, -1, tr.plane.normal );
			}
			ImpactEffect( d->weapon, d->alt, kind, tr.endpos, tr.plane.normal, tr.entityNum,
				( tr.surfaceFlags & SURF_METALSTEPS ) != 0, 0 );
			d->impact = kind;
			d->impactTime = cg.time;
			VectorCopy( tr.endpos, d->impactPos );
			if ( kind == 1 ) {
				d->impactVictim = tr.entityNum;
				VectorSubtract( tr.endpos, cg_entities[tr.entityNum].lerpOrigin, d->impactRel );
				VectorCopy( fwd, d->impactDir );
			}
			if ( cg_netMissileLab.integer ) {
				trap->Print( "netmissile impact drawn: %s at %i, %i ms after the click, depth %.0f u, by the %s\n",
					kind == 1 ? "a player" : "a wall", cg.time, cg.time - d->fireTime, depth, kind == 1 ? path : "world" );
			}
			return qfalse;
		}
	} else {
		CG_Trace( &tr, d->last, NULL, NULL, now, cg.clientNum, MASK_SOLID );
		if ( tr.fraction < 1 || tr.startsolid ) {
			d->stopped = qtrue;		// at a wall: the server's explosion follows
			d->stopTime = cg.time;
			return qfalse;
		}
	}
	VectorCopy( now, d->last );
	d->lastTime = cg.time;
	return qtrue;
}

// at the top of CG_Missile: a real missile of ours takes over the path of the stand-in fired at the same time, and is
// not drawn itself (qtrue): the stand-in goes on being drawn on the server's path, so its impact is drawn where it meets
// what this player sees
qboolean CG_NetMissileSeen( centity_t *cent ) {
	const entityState_t	*s = &cent->currentState;
	nmDrawn_t			*best = NULL;
	int					i, n = s->number;
	const int			alt = FlagAlt( s->weapon, ( s->eFlags & EF_ALT_FIRING ) != 0 );

	if ( !nmSeenLast[n] || cg.time - nmSeenLast[n] > 200 ) {
		nmSeenFirst[n] = cg.time;		// a new missile in this slot
		nmSeenNewest[n] = cg.nextSnap ? cg.nextSnap->serverTime : cg.snap ? cg.snap->serverTime : 0;
	}
	nmSeenLast[n] = cg.time;

	if ( !Drawn( s->weapon, alt ) || s->genericenemyindex - MAX_GENTITIES != cg.clientNum ) {
		return qfalse;
	}
	for ( i = 0; i < NM_DRAWN; i++ ) {
		if ( nmDrawn[i].active && nmDrawn[i].entity == n + 1 && nmDrawn[i].entityTrTime == s->pos.trTime ) {
			return !nmDrawn[i].released;	// taken over: the stand-in is drawn (let go: the server's is, from now)
		}
	}
	if ( nmClaimed[n] == s->pos.trTime + 1 ) {
		return qfalse;		// its stand-in is gone: drawn as itself
	}
	nmClaimed[n] = s->pos.trTime + 1;
	for ( i = 0; i < NM_DRAWN; i++ ) {
		nmDrawn_t *d = &nmDrawn[i];

		// the closest start, then the closest direction (a fire's several missiles start together)
		if ( d->active && !d->entity && !d->bounced && SameFire( d, s->weapon, alt ) && Matches( d, s ) &&
				( !best || abs( d->pos.trTime - s->pos.trTime ) - Dir( d, s ) <
				abs( best->pos.trTime - s->pos.trTime ) - Dir( best, s ) ) ) {
			best = d;
		}
	}
	if ( !best ) {
		// one bounced here before the server's arrived: the one where the server's is, now
		vec3_t	sp, dp;
		float	nearest = 48;

		BG_EvaluateTrajectory( &s->pos, cg.time, sp );
		for ( i = 0; i < NM_DRAWN; i++ ) {
			nmDrawn_t *d = &nmDrawn[i];

			if ( d->active && !d->entity && d->bounced && SameFire( d, s->weapon, alt ) ) {
				BG_EvaluateTrajectory( &d->pos, cg.time, dp );
				if ( Distance( sp, dp ) < nearest ) {
					nearest = Distance( sp, dp );
					best = d;
				}
			}
		}
	} else if ( abs( best->pos.trTime - s->pos.trTime ) > NM_DRAW_MAX_MS ) {
		return qfalse;
	} else {	// the real start shows the delay
		const float delay = Q_max( 0, s->pos.trTime - best->fireTime );

		nmDelay = delay;	// exact: the server's start is a fixed delay after the click
		nmDelayTime = cg.time;
	}
	if ( !best ) {
		return qfalse;
	}
	if ( cg_netMissileLab.integer ) {
		vec3_t drawn;

		BG_EvaluateTrajectory( &best->pos, cg.time, drawn );
		trap->Print( "netmissile handover: %i ms after the click, start times %+i ms apart, %.1f u apart, weapon %i%s%s\n",
			cg.time - best->fireTime, s->pos.trTime - best->pos.trTime, Distance( drawn, cent->lerpOrigin ), s->weapon,
			best->bounced ? " (bounced here first)" : "",
			best->impact ? " (its impact already drawn)" : best->stopped ? " (stand-in had stopped at a wall)" : "" );
	}
	best->entity = n + 1;
	best->entityTrTime = s->pos.trTime;
	if ( !best->impact && !best->stopped ) {
		best->pos = s->pos;		// the server's path from here (a fire with spread jumps once)
		BG_EvaluateTrajectory( &best->pos, cg.time, best->last );
		best->lastTime = cg.time;
	}
	return qtrue;
}

// the two-view scene's players (cg_netMissileScript), driven on game time
static void CG_NetMissileScript( void ) {
	const playerState_t *ps = &cg.predictedPlayerState;

	if ( cg_netMissileScript.integer == 1 ) {
		vec3_t	fwd, right, rel;
		int		i;

		// the alt's speed (the flechette's bombs and the thermal: about their middle)
		const int	speed = !cg_netMissileScriptAlt.integer ? PrimarySpeed( ps->weapon ) : ps->weapon == WP_FLECHETTE ? 1050 :
			ps->weapon == WP_THERMAL ? 900 : StandInSpeed( ps->weapon, qtrue );

		trap->Cvar_Update( &cg_netMissileScriptHold );
		if ( nmAttackUp ) {
			if ( cg.time - nmAttackUp >= cg_netMissileScriptHold.integer ) {
				trap->SendConsoleCommand( cg_netMissileScriptAlt.integer ? "-altattack\n" : "-attack\n" );
				nmAttackUp = 0;
			}
			return;
		}
		if ( cg.time < nmNextFire || !speed || ps->stats[STAT_HEALTH] <= 0 ) {
			return;
		}
		AngleVectors( ps->viewangles, fwd, right, NULL );
		for ( i = 0; i < MAX_CLIENTS; i++ ) {
			const centity_t	*c = &cg_entities[i];
			float			along, side, vside, cross, flight;

			if ( i == cg.clientNum || !c->currentValid || c->currentState.eType != ET_PLAYER ) {
				continue;
			}
			VectorSubtract( c->lerpOrigin, ps->origin, rel );
			along = DotProduct( rel, fwd );
			side = DotProduct( rel, right ) - WP_MuzzlePoint[ps->weapon][1];
			vside = DotProduct( c->currentState.pos.trDelta, right );
			if ( along < 64 || fabs( vside ) < 50 || side * vside > 0 ||
					( cg_netMissileFireDir.integer && vside * cg_netMissileFireDir.integer < 0 ) ) {
				continue;		// not ahead, not moving across, moving away from the line, or not the way asked
			}
			{	// only at what this player could see
				vec3_t	eye, at;
				trace_t	tr;

				VectorCopy( ps->origin, eye );
				eye[2] += ps->viewheight;
				VectorCopy( c->lerpOrigin, at );
				at[2] += DEFAULT_VIEWHEIGHT;
				CG_Trace( &tr, eye, NULL, NULL, at, cg.clientNum, MASK_SOLID );
				if ( tr.fraction < 1 ) {
					continue;
				}
			}
			cross = -side / vside * 1000.0f;
			// the rocket's flight to the line, and a trim measured in the scene (the server's closest-approach lines
			// showed rockets about 50 ms early: the muzzle is ahead of the eye, and the body is hit at its edge)
			flight = along / speed * 1000.0f - cg_netMissileLeadMs.value;
			// and the delay before the server starts the rocket, as a player learns their own lag
			flight += On() ? CG_NetMissileDelay() : ( cg.snap ? cg.snap->ping : 0 ) + 28;
			flight += cg_netMissileScriptHold.integer;	// a charged fire goes when it is let go
			if ( cross <= flight + cg.frametime * 0.5f && cross > flight - 60 ) {
				trap->SendConsoleCommand( cg_netMissileScriptAlt.integer ? "+altattack\n" : "+attack\n" );
				nmAttackUp = Q_max( 1, cg.time );
				nmNextFire = cg.time + 1000 + cg_netMissileScriptHold.integer;
				if ( cg_netMissileLab.integer ) {
					trap->Print( "netmissile shooter fire: at %i, target %.0f u ahead, %.0f u off the line, crossing at %.0f u/s\n",
						cg.time, along, side, vside );
				}
			}
			break;
		}
	} else if ( cg_netMissileScript.integer == 2 ) {
		vec3_t	rel;
		float	off;

		if ( nmStrafePhase < 0 ) {
			vec3_t angles;

			VectorCopy( ps->origin, nmStrafeCentre );
			VectorSet( angles, 0, ps->viewangles[YAW], 0 );
			AngleVectors( angles, NULL, nmStrafeRight, NULL );
			nmStrafePhase = 0;
			trap->SendConsoleCommand( "+moveright\n" );
			return;
		}
		VectorSubtract( ps->origin, nmStrafeCentre, rel );
		off = DotProduct( rel, nmStrafeRight );
		if ( nmStrafePhase == 0 && off > cg_netMissileStrafeU.value ) {
			trap->SendConsoleCommand( "-moveright; +moveleft\n" );
			nmStrafePhase = 1;
		} else if ( nmStrafePhase == 1 && off < -cg_netMissileStrafeU.value ) {
			trap->SendConsoleCommand( "-moveleft; +moveright\n" );
			nmStrafePhase = 0;
		}
	}
}

// a missile impact event. If it is our missile's, it belongs to the stand-in that took over that missile, or else the
// one whose path it lies on. The impact entity keeps its weapon, flags and owner tag; its trajectory is now the impact
// point. qtrue: not shown, as the stand-in's own impact already was (or will be, when it gets there).
qboolean CG_NetMissileExploded( const entityState_t *es, const vec3_t position ) {
	nmDrawn_t	*best = NULL;
	float		bestOff = es->weapon == WP_FLECHETTE ? 6 : 24;	// the most a hit point lies off the path (rocket size,
															// snapping; the flechette's other shards fly close by)
	int			i;
	const int	owner = es->genericenemyindex - MAX_GENTITIES;
	const int	alt = FlagAlt( es->weapon, ( es->eFlags & EF_ALT_FIRING ) != 0 );
	const int	ev = es->event & ~EV_EVENT_BITS;
	float		along, ahead, o;
	int			at;

	if ( cg_netMissileLab.integer && owner >= 0 && owner < MAX_CLIENTS ) {
		const int	n = es->number;
		const int	seen = nmSeenLast[n] && cg.time - nmSeenLast[n] <= 200 ? cg.time - nmSeenFirst[n] : 0;	// first drawn to the hit

		if ( owner != cg.clientNum && es->otherEntityNum == cg.clientNum && ( es->event & ~EV_EVENT_BITS ) == EV_MISSILE_HIT ) {
			// on the target's own screen: was the rocket in view, and could the shooter see me here
			vec3_t	from, to;
			trace_t	tr;

			VectorCopy( cg_entities[owner].lerpOrigin, from );
			from[2] += DEFAULT_VIEWHEIGHT;
			VectorCopy( cg.predictedPlayerState.origin, to );
			to[2] += cg.predictedPlayerState.viewheight;
			// the warning, on the server's clock: from the newest update held when the rocket was first drawn to the
			// update carrying the hit (the newest one when its impact is shown early, cg_netMissileAhead)
			const int	hitAt = cg.nextSnap && nmAheadFired[n] == cg.nextSnap->serverTime ? cg.nextSnap->serverTime :
				cg.snap->serverTime;
			const int	warned = seen ? hitAt - nmSeenNewest[n] : 0;

			CG_Trace( &tr, from, NULL, NULL, to, cg.clientNum, MASK_SOLID );
			trap->Print( "netmissile target view: hit by client %i's rocket at %i, in view %i ms before%s, warned %i ms "
				"before the server's hit, %s\n", owner, cg.time, seen, seen ? "" : " (never seen)", warned,
				tr.fraction < 1 ? "behind cover from the shooter" : "in the open" );
		} else if ( owner == cg.clientNum && es->otherEntityNum != cg.clientNum ) {
			trap->Print( "netmissile shooter view: missile %s at %i (entity %i)\n",
				( es->event & ~EV_EVENT_BITS ) == EV_MISSILE_HIT ? "hit" : "missed", cg.time, es->otherEntityNum );
		}
	}

	if ( !Drawn( es->weapon, alt ) || owner != cg.clientNum ) {
		return qfalse;
	}
	for ( i = 0; i < NM_DRAWN && !best; i++ ) {
		if ( nmDrawn[i].active && nmDrawn[i].entity == es->number + 1 ) {
			best = &nmDrawn[i];
		}
	}
	if ( !best ) {
		const float limit = bestOff;

		for ( i = 0; i < NM_DRAWN; i++ ) {
			nmDrawn_t	*d = &nmDrawn[i];

			if ( !d->active || d->entity || !SameFire( d, es->weapon, alt ) ) {
				continue;
			}
			along = ( PathTime( d, position, &o ) - d->pos.trTime ) * d->speed * 0.001f;
			if ( o >= limit || along <= -limit ) {
				continue;
			}
			// the oldest shot on this path (a later one down it has not got there), then the nearest of one fire's
			if ( !best || d->fireTime < best->fireTime || ( d->fireTime == best->fireTime && o < bestOff ) ) {
				bestOff = o;
				best = d;
			}
		}
	}
	if ( !best ) {
		return qfalse;
	}
	if ( best->released ) {
		// let go as past the player: its impact is the server's, shown as it comes
		if ( cg_netMissileLab.integer ) {
			trap->Print( "netmissile impact: after the let-go, the server's %s%s\n", ev == EV_MISSILE_HIT ? "hit" : "miss",
				ev == EV_MISSILE_HIT && es->otherEntityNum == ( best->impact == 1 ? best->impactVictim : best->stopVictim - 1 ) ?
				" on the player it was let go past (too early)" : "" );
		}
		best->active = qfalse;
		return qfalse;
	}
	{	// events come before this frame's drawing: bring the drawn missile up to now first
		vec3_t now;

		Advance( best, now, ev == EV_MISSILE_HIT );
		if ( !best->active ) {
			return qfalse;	// let go at a wall (it bounces): the server's is shown as itself
		}
	}
	// how far along its path the drawn missile has still to go to the server's impact (u; less than 0: passed it)
	at = PathTime( best, position, &o );
	ahead = ( at - Q_max( cg.time, best->pos.trTime ) ) * best->speed * 0.001f;
	if ( best->impact ) {
		// drawn already: the server's agrees when it is the same kind, close by. The server tests a missile once a frame,
		// so its impact can be up to a frame's flight from the drawn one: 57 u for an E-11 bolt at sv_fps 40
		const float		near = Q_max( 48.0f, best->speed * nmServerFrame * 0.001f + 8.0f );
		const qboolean	same = ( best->impact == 1 ) == ( ev == EV_MISSILE_HIT );
		const qboolean	agree = same && Distance( position, best->impactPos ) < near;

		if ( cg_netMissileLab.integer ) {
			trap->Print( "netmissile impact: drawn %i ms before the server's, %.1f u apart, %s\n", cg.time - best->impactTime,
				Distance( position, best->impactPos ), agree ? "agrees" : same ? ( best->impact == 1 ? "both hits, apart" :
				"both misses, apart" ) : best->impact == 1 ? "drawn a hit, the server's a miss" : "drawn a miss, the server's a hit" );
		}
		if ( agree && best->impact == 1 && ev == EV_MISSILE_HIT && cg_ghoul2Marks.integer && es->trickedentindex ) {
			// the mark the server's event would leave, where the drawn hit was on the player as they are now
			entityState_t	m = *es;
			vec3_t			at;

			VectorAdd( cg_entities[best->impactVictim].lerpOrigin, best->impactRel, at );
			VectorMA( at, -16, best->impactDir, m.origin );
			VectorMA( at, 16, best->impactDir, m.origin2 );
			m.eventParm = 1;	// find the surface between the two
			m.otherEntityNum = best->impactVictim;
			CG_G2MarkEvent( &m );
		}
		best->active = qfalse;
		return agree;
	}
	if ( cg_netMissileImpact.integer && !best->stopped && ahead > 8 ) {
		// the server's impact comes before the drawn missile is there: shown when it gets there
		best->wait = ev;
		best->waitAt = at;
		best->waitEnt = es->otherEntityNum;
		best->waitParm = es->eventParm;
		best->waitTime = cg.time;
		best->waitState = *es;
		VectorCopy( position, best->waitPos );
		if ( cg_netMissileLab.integer ) {
			trap->Print( "netmissile impact: the server's came %.0f u ahead of the drawn missile, held\n", ahead );
		}
		return qtrue;
	}
	if ( cg_netMissileLab.integer ) {
		trap->Print( "netmissile impact: not drawn, the server's %s %.0f u behind the drawn missile%s\n",
			ev == EV_MISSILE_HIT ? "hit" : "miss", -ahead,
			best->stopped ? " (it had stopped: a lit saber's holder, a hit that waits, or a wall)" : "" );
	}
	best->active = qfalse;
	return qfalse;
}

// (lab, the scene's shooter) the target as drawn here each frame: origin, head and right forearm, posed as the mesh test
// here poses them (CG_G2Trace: the drawn origin, the view yaw, cg.time), against the server's "nmpose sv"
static void PoseLab( void ) {
	int i;

	if ( !cg_netMissileLab.integer || cg_netMissileScript.integer != 1 ) {
		return;
	}
	for ( i = 0; i < MAX_CLIENTS; i++ ) {
		centity_t	*c = &cg_entities[i];
		vec3_t		angles, head, arm;
		mdxaBone_t	m;
		int			hb, ab;

		if ( i == cg.clientNum || !c->currentValid || c->currentState.eType != ET_PLAYER || !c->ghoul2 ||
				!strstr( cgs.clientinfo[i].name, "nmTarget" ) ) {
			continue;
		}
		VectorSet( angles, 0, c->lerpAngles[YAW], 0 );
		hb = trap->G2API_AddBolt( c->ghoul2, 0, "cranium" );
		ab = trap->G2API_AddBolt( c->ghoul2, 0, "rradius" );
		if ( hb < 0 || ab < 0 || !trap->G2API_GetBoltMatrix( c->ghoul2, 0, hb, &m, angles, c->lerpOrigin, cg.time, cgs.gameModels,
				c->modelScale ) ) {
			continue;
		}
		BG_GiveMeVectorFromMatrix( &m, ORIGIN, head );
		if ( !trap->G2API_GetBoltMatrix( c->ghoul2, 0, ab, &m, angles, c->lerpOrigin, cg.time, cgs.gameModels, c->modelScale ) ) {
			continue;
		}
		BG_GiveMeVectorFromMatrix( &m, ORIGIN, arm );
		trap->Print( "nmpose cl %i org %.1f %.1f %.1f head %.1f %.1f %.1f arm %.1f %.1f %.1f\n", cg.time, c->lerpOrigin[0],
			c->lerpOrigin[1], c->lerpOrigin[2], head[0], head[1], head[2], arm[0], arm[1], arm[2] );
	}
}

void CG_NetMissileDraw( void ) {
	int					i;

	PoseLab();

	trap->Cvar_Update( &cg_netMissileCapture );
	trap->Cvar_Update( &cg_netMissileScript );
	trap->Cvar_Update( &cg_netMissileScriptAlt );
	trap->Cvar_Update( &cg_netMissileStrafeU );
	trap->Cvar_Update( &cg_netMissileLeadMs );
	trap->Cvar_Update( &cg_netMissileFireDir );
	if ( !cg.demoPlayback && cg.snap ) {
		CG_NetMissileScript();
	}
	if ( cg_netMissileCapture.integer > 0 && !cg.demoPlayback && cg.time >= nmCaptureNext ) {
		// the screenshot is of the next rendered frame; the name is this frame's game time
		trap->SendConsoleCommand( va( "screenshot nm_%09i\n", cg.time ) );
		nmCaptureNext = cg.time - cg.time % cg_netMissileCapture.integer + cg_netMissileCapture.integer;
	}

	for ( i = 0; i < NM_DRAWN; i++ ) {
		nmDrawn_t			*d = &nmDrawn[i];
		const weaponInfo_t	*weapon = &cg_weapons[d->weapon];
		centity_t			fake;
		refEntity_t			ent;
		vec3_t				now, velocity;
		trace_t				tr;
		void				( *trail )( centity_t *, const struct weaponInfo_s * );
		qhandle_t			model;
		sfxHandle_t			sound;
		float				dlight;
		const float			*dlightColor;
		int					flagAlt;

		if ( !d->active ) {
			continue;
		}
		if ( !d->entity && ( cg.time - d->fireTime > NM_DRAW_MAX_MS || cg.time < d->fireTime - NM_DRAW_MAX_MS ) ) {
			if ( cg_netMissileLab.integer && !d->impact ) {
				trap->Print( "netmissile stand-in dropped: nothing claimed it in %i ms\n", NM_DRAW_MAX_MS );
			}
			d->active = qfalse;
			continue;
		}
		if ( d->entity ) {
			const centity_t	*c = &cg_entities[d->entity - 1];
			const qboolean	flying = c->currentValid && c->currentState.eType == ET_MISSILE &&
				c->currentState.pos.trTime == d->entityTrTime;

			if ( !flying && !d->wait ) {
				d->active = qfalse;		// gone with no impact event of its own: nothing more to draw
				continue;
			}
			if ( flying && !d->released && ( d->impact == 1 || ( d->stopped && d->stopVictim ) ) && PastTarget( d, c ) ) {
				if ( cg_netMissileLab.integer ) {
					trap->Print( "netmissile impact: let go %i ms after it %s, the server's missile past the player\n",
						cg.time - ( d->impact ? d->impactTime : d->stopTime ), d->impact ? "drew a hit" : "stopped to wait" );
				}
				d->released = qtrue;	// the server's missile is drawn as itself from now; its own impact shows as it comes
			}
			if ( d->released ) {
				continue;
			}
			if ( flying && ( d->impact || d->stopped ) &&
					cg.time - ( d->impact ? d->impactTime : d->stopTime ) > ( cg.snap ? cg.snap->ping : 0 ) + 150 ) {
				if ( cg_netMissileLab.integer ) {
					trap->Print( "netmissile impact: drawn, but the server's missile flew on\n" );
				}
				d->active = qfalse;		// the server's missile is drawn as itself from now
				continue;
			}
		}
		if ( d->impact || d->stopped ) {
			if ( cg.time - ( d->impact ? d->impactTime : d->stopTime ) > NM_IMPACT_WAIT ) {
				if ( cg_netMissileLab.integer && d->impact ) {
					trap->Print( "netmissile impact: drawn, never matched by the server's\n" );
				}
				d->active = qfalse;
			}
			continue;
		}
		if ( cg.time < d->pos.trTime ) {
			continue;	// capped: not out of the muzzle yet
		}
		if ( d->wait ) {
			BG_EvaluateTrajectory( &d->pos, cg.time, now );
			// the server's impact, held until the drawn missile gets there
			vec3_t	wdir;

			if ( cg.time >= d->waitAt || cg.time - d->waitTime > NM_IMPACT_WAIT ) {
				ByteToDir( d->waitParm, wdir );
				ImpactEffect( d->weapon, d->alt, d->wait == EV_MISSILE_HIT ? 1 : 2, d->waitPos, wdir, d->waitEnt,
					d->wait == EV_MISSILE_MISS_METAL, 0 );
				if ( d->wait == EV_MISSILE_HIT && cg_ghoul2Marks.integer && d->waitState.trickedentindex ) {
					CG_G2MarkEvent( &d->waitState );
				}
				if ( cg_netMissileLab.integer ) {
					trap->Print( "netmissile impact: the server's shown %i ms after it came, as the drawn missile got there\n",
						cg.time - d->waitTime );
				}
				d->active = qfalse;
				continue;
			}
			VectorCopy( now, d->last );
			d->lastTime = cg.time;
		} else if ( !Advance( d, now, qfalse ) ) {
			continue;
		}

		// as CG_Missile draws the weapon's missile, primary or alt
		flagAlt = FlagAlt( d->weapon, d->alt );	// drawn as the server's missile is, by its flag
		trail = flagAlt ? weapon->altMissileTrailFunc : weapon->missileTrailFunc;
		model = flagAlt ? weapon->altMissileModel : weapon->missileModel;
		sound = flagAlt ? weapon->altMissileSound : weapon->missileSound;
		dlight = flagAlt ? weapon->altMissileDlight : weapon->missileDlight;
		dlightColor = flagAlt ? weapon->altMissileDlightColor : weapon->missileDlightColor;
		memset( &fake, 0, sizeof( fake ) );
		fake.currentState.number = ENTITYNUM_MAX_NORMAL - 1 - i;	// a slot for the trail's and loop sound's owner
		fake.currentState.eType = ET_MISSILE;
		fake.currentState.weapon = d->weapon;
		fake.currentState.eFlags = flagAlt ? EF_ALT_FIRING : 0;
		fake.currentState.pos = d->pos;
		VectorCopy( now, fake.lerpOrigin );
		if ( trail ) {
			trail( &fake, weapon );
		}
		if ( dlight ) {
			trap->R_AddLightToScene( now, dlight, dlightColor[0], dlightColor[1], dlightColor[2] );
		}
		if ( sound ) {
			BG_EvaluateTrajectoryDelta( &d->pos, cg.time, velocity );
			trap->S_AddLoopingSound( fake.currentState.number, now, velocity, sound );
		}
		if ( model == NULL_HANDLE ) {
			continue;
		}
		memset( &ent, 0, sizeof( ent ) );
		VectorCopy( now, ent.origin );
		VectorCopy( now, ent.oldorigin );
		ent.hModel = model;
		ent.renderfx = RF_NOSHADOW;
		if ( VectorNormalize2( d->pos.trDelta, ent.axis[0] ) == 0 ) {
			ent.axis[0][2] = 1;
		}
		RotateAroundDirection( ent.axis, cg.time * 0.25f );
		trap->R_AddRefEntityToScene( &ent );
	}
}

// ---- other players' straight missiles drawn in the present (cg_netMissileAhead) ----

static qboolean AheadOn( void ) {
	On();	// updates the cvars once a frame
	return cg_netMissileAhead.integer && cg.snap ? qtrue : qfalse;
}

static qboolean Ours( const entityState_t *s ) {
	return s->genericenemyindex - MAX_GENTITIES == cg.clientNum ? qtrue : qfalse;
}

static qboolean Straight( const entityState_t *s ) {
	return s->eType == ET_MISSILE && s->weapon != G2_MODEL_PART && ( s->pos.trType == TR_LINEAR ||
		( s->pos.trType == TR_GRAVITY && s->weapon == WP_REPEATER && ( s->eFlags & EF_ALT_FIRING ) ) ) &&
		!( s->weapon == WP_ROCKET_LAUNCHER && ( s->eFlags & EF_ALT_FIRING ) ) && !Ours( s ) ? qtrue : qfalse;
}

// the newest update's time, moving on with the drawing time: the drawing time plus the gap between the two updates held
static int AheadTime( void ) {
	static int gap = 25;

	if ( cg.nextSnap && cg.snap ) {
		gap = Com_Clampi( 0, 100, cg.nextSnap->serverTime - cg.snap->serverTime );
	}
	return cg.time + gap;
}

// where a straight missile is at the newest update's time, from 'from' along its path, stopping at walls
static void AheadPlace( const trajectory_t *pos, int number, const vec3_t from, vec3_t out ) {
	vec3_t	to;
	trace_t	tr;

	BG_EvaluateTrajectory( pos, AheadTime(), to );
	CG_Trace( &tr, from, NULL, NULL, to, number, MASK_SOLID );
	VectorCopy( tr.startsolid ? from : tr.endpos, out );
}

// after CG_CalcEntityLerpPositions for a missile: qtrue to skip drawing it, its impact already shown
qboolean CG_NetMissileAhead( centity_t *cent ) {
	const entityState_t	*s = &cent->currentState;
	const trajectory_t	*pos = &s->pos;

	if ( !AheadOn() || !Straight( s ) ) {
		return qfalse;
	}
	if ( cg.nextSnap && nmAheadFired[s->number] == cg.nextSnap->serverTime ) {
		return qtrue;
	}
	if ( cg.nextSnap && cent->interpolate && cent->nextState.eType == ET_MISSILE ) {
		pos = &cent->nextState.pos;		// the newest path: a deflected missile turns an update sooner
	}
	AheadPlace( pos, s->number, cent->lerpOrigin, cent->lerpOrigin );
	return qfalse;
}

// before the entities are added: an impact in the newest update of a missile drawn ahead (or never drawn) is shown
// now; the update's own event is then skipped as already seen
void CG_NetMissileAheadEvents( void ) {
	static centity_t	tmp;
	int					i;

	if ( !AheadOn() || !cg.nextSnap ) {
		return;
	}
	for ( i = 0; i < cg.nextSnap->numEntities; i++ ) {
		const entityState_t	*ns = &cg.nextSnap->entities[i];
		centity_t			*cent = &cg_entities[ns->number];
		const int			ev = ns->event & ~EV_EVENT_BITS;
		vec3_t				pos;

		if ( ns->eType != ET_GENERAL || ( ev != EV_MISSILE_HIT && ev != EV_MISSILE_MISS && ev != EV_MISSILE_MISS_METAL ) ) {
			continue;
		}
		if ( ns->event == cent->previousEvent || nmAheadFired[ns->number] == cg.nextSnap->serverTime || Ours( ns ) ) {
			continue;
		}
		if ( cent->currentValid && !Straight( &cent->currentState ) ) {
			continue;	// drawn behind as before: its impact comes with its update
		}
		tmp = *cent;
		tmp.currentState = *ns;
		BG_EvaluateTrajectory( &ns->pos, cg.nextSnap->serverTime, pos );
		VectorCopy( pos, tmp.lerpOrigin );
		trap->S_UpdateEntityPosition( ns->number, pos );
		nmAheadFired[ns->number] = cg.nextSnap->serverTime;	// before the event: its impact line reads it
		CG_EntityEvent( &tmp, pos );
		cent->previousEvent = ns->event;
		cent->snapShotTime = cg.time;	// an entity new to the update keeps previousEvent through its transition
	}
}

// after the entities are added: a straight missile new in the newest update is drawn now, not an update later
void CG_NetMissileAheadNew( void ) {
	static centity_t	tmp;
	int					i;

	if ( !AheadOn() || !cg.nextSnap ) {
		return;
	}
	for ( i = 0; i < cg.nextSnap->numEntities; i++ ) {
		const entityState_t	*ns = &cg.nextSnap->entities[i];
		centity_t			*cent = &cg_entities[ns->number];
		vec3_t				from;

		if ( cent->currentValid || !Straight( ns ) || cent->ghoul2 ) {
			continue;	// in the update drawn now: drawn as usual
		}
		tmp = *cent;
		tmp.currentState = *ns;
		tmp.nextState = *ns;
		tmp.interpolate = qfalse;
		tmp.currentValid = qtrue;
		BG_EvaluateTrajectory( &ns->pos, cg.nextSnap->serverTime, from );
		AheadPlace( &ns->pos, ns->number, from, tmp.lerpOrigin );
		BG_EvaluateTrajectory( &ns->apos, AheadTime(), tmp.lerpAngles );
		CG_AddMissileCopy( &tmp );
	}
}
