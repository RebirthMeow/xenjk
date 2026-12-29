/*
===========================================================================
bg_chute.c -- skydiving, the ram-air parachute and the drop airship (see bg_chute.h)

Arcade handling, tuned for feel rather than real canopy aerodynamics:
- skydive: gravity against a quadratic drag that settles on a terminal speed (belly or dive), and a horizontal
  "track" that eases toward the stick in view space;
- canopy: the velocity eases toward a target (heading * forward speed, slip, - sink) with one time constant;
  the heading turns toward the view yaw at a capped rate, so the mouse flies it;
- web swing (Insomniac's Spider-Man as the reference feel; the constraint is Jamie Fristrom's from Spider-Man 2):
  hold Use in the air and a web fires at the best anchor ahead and above (rays fanned round the view); the rope is
  rigid and only ever shortens (it reels in to keep the arc's bottom off the ground); falling speed turns onto the
  arc when it catches. Keep holding Use to chain: past the top of an arc the web lets go and the next fires once
  you are falling. Let go of Use to drop with your momentum, or Jump to launch up with a flip. It needs cheats
  (bg_chuteCheats).
Everything is integrated with exponentials of the frame time, so the result does not depend on the frame rate.
===========================================================================
*/
#define BG_CHUTE_PMOVE
#include "bg_chute.h"
#include "bg_public.h"
#include "bg_local.h"

chuteParams_t	bg_chute;
int				bg_chuteCheats;
bgAirship_t		bg_airship;

void PM_AddEventWithParm( int newEvent, int parm );

static const chuteParams_t chuteDefaults = {
	0,			// enabled: ordinary falls stay ordinary unless a map/server opts in (bots and benches keep native motion)
	900.0f,		// enterSpeed
	900.0f,		// enterClear
	1400.0f,	// autoDeploy (~37 m: time for the canopy to bite and fly a moment)
	1500.0f,	// bellyTerminal (~40 m/s)
	2600.0f,	// diveTerminal (~70 m/s)
	650.0f,		// trackSpeed
	1.4f,		// trackRate
	480.0f, 230.0f,	// glide
	720.0f, 430.0f,	// fast (W)
	250.0f, 120.0f,	// slow (S)
	170.0f,		// slipSpeed
	85.0f,		// turnRate
	0.45f,		// openTime
	0.30f,		// flyTau
	600.0f,		// cutawayClear
	1,			// swing
	2400.0f,	// swingRange
	900.0f,		// swingLength
	1.6f,		// swingGravity
	600.0f,		// swingPump
	650.0f,		// swingMinSpeed
	2400.0f,	// swingTug
	1700.0f,	// swingMaxSpeed
	90.0f,		// swingTurn
	500.0f,		// swingStrafe
	110.0f,		// swingClear
	450.0f,		// swingReel
	160.0f,		// swingRelease
	480.0f,		// swingLaunch
};

typedef struct { const char *name; size_t ofs; int isInt; } chuteField_t;
#define CF(x) #x, offsetof( chuteParams_t, x )
static const chuteField_t chuteFields[] = {
	{ CF(enabled), 1 }, { CF(enterSpeed), 0 }, { CF(enterClear), 0 }, { CF(autoDeploy), 0 },
	{ CF(bellyTerminal), 0 }, { CF(diveTerminal), 0 }, { CF(trackSpeed), 0 }, { CF(trackRate), 0 },
	{ CF(glideSpeed), 0 }, { CF(glideSink), 0 }, { CF(fastSpeed), 0 }, { CF(fastSink), 0 },
	{ CF(slowSpeed), 0 }, { CF(slowSink), 0 }, { CF(slipSpeed), 0 }, { CF(turnRate), 0 },
	{ CF(openTime), 0 }, { CF(flyTau), 0 }, { CF(cutawayClear), 0 },
	{ CF(swing), 1 }, { CF(swingRange), 0 }, { CF(swingLength), 0 }, { CF(swingGravity), 0 }, { CF(swingPump), 0 },
	{ CF(swingMinSpeed), 0 }, { CF(swingTug), 0 }, { CF(swingMaxSpeed), 0 }, { CF(swingTurn), 0 }, { CF(swingStrafe), 0 },
	{ CF(swingClear), 0 }, { CF(swingReel), 0 }, { CF(swingRelease), 0 }, { CF(swingLaunch), 0 },
};
#undef CF

void BG_ChuteConfig( const char *params )
{
	char	key[64];
	const char *p = params;

	bg_chute = chuteDefaults;
	if ( !p )
		return;
	while ( 1 )
	{
		const char *tok = COM_ParseExt( &p, qfalse );
		size_t i;

		if ( !tok[0] )
			break;
		Q_strncpyz( key, tok, sizeof( key ) );
		tok = COM_ParseExt( &p, qfalse );
		if ( !tok[0] )
			break;
		for ( i = 0; i < ARRAY_LEN( chuteFields ); i++ )
		{
			if ( !Q_stricmp( key, chuteFields[i].name ) )
			{
				byte *f = (byte *)&bg_chute + chuteFields[i].ofs;
				if ( chuteFields[i].isInt )
					*(int *)f = atoi( tok );
				else
					*(float *)f = atof( tok );
				break;
			}
		}
	}
	if ( bg_chute.openTime < 0.05f ) bg_chute.openTime = 0.05f;
	if ( bg_chute.flyTau < 0.05f ) bg_chute.flyTau = 0.05f;
	if ( bg_chute.bellyTerminal < 100.0f ) bg_chute.bellyTerminal = 100.0f;
	if ( bg_chute.diveTerminal < bg_chute.bellyTerminal ) bg_chute.diveTerminal = bg_chute.bellyTerminal;
}

void BG_AirshipConfig( const char *path )
{
	float v[5] = { 0, 0, 0, 0, 0 };
	int n = 0;

	memset( &bg_airship, 0, sizeof( bg_airship ) );
	if ( path && path[0] )
		n = sscanf( path, "%f %f %f %f %f", &v[0], &v[1], &v[2], &v[3], &v[4] );
	if ( n == 5 && v[3] > 0.0f && v[4] > 1.0f )
	{
		bg_airship.active = 1;
		VectorSet( bg_airship.center, v[0], v[1], v[2] );
		bg_airship.radius = v[3];
		bg_airship.periodMs = v[4] * 1000.0f;
	}
}

qboolean BG_AirshipPose( int timeMs, vec3_t origin, vec3_t velocity, float *yaw )
{
	int		period;
	float	ang, speed;

	if ( !bg_airship.active )
		return qfalse;
	period = (int)bg_airship.periodMs;
	ang = (float)( (unsigned)timeMs % (unsigned)period ) / (float)period * 2.0f * M_PI;	// counter-clockwise
	origin[0] = bg_airship.center[0] + bg_airship.radius * cosf( ang );
	origin[1] = bg_airship.center[1] + bg_airship.radius * sinf( ang );
	origin[2] = bg_airship.center[2];
	speed = 2.0f * M_PI * bg_airship.radius / ( bg_airship.periodMs * 0.001f );
	velocity[0] = -sinf( ang ) * speed;
	velocity[1] = cosf( ang ) * speed;
	velocity[2] = 0.0f;
	if ( yaw )
		*yaw = RAD2DEG( ang ) + 90.0f;
	return qtrue;
}

qboolean BG_AirshipDeck( int timeMs, int clientNum, vec3_t origin, vec3_t velocity, float *yaw )
{
	vec3_t	ship, fwd, right;
	float	y, side;

	if ( !BG_AirshipPose( timeMs, ship, velocity, &y ) )
		return qfalse;
	fwd[0] = cosf( DEG2RAD( y ) ); fwd[1] = sinf( DEG2RAD( y ) ); fwd[2] = 0.0f;
	right[0] = fwd[1]; right[1] = -fwd[0]; right[2] = 0.0f;
	side = (float)( ( clientNum % 6 ) - 2.5f ) * 44.0f;	// riders side by side on the ramp lip
	VectorMA( ship, AIRSHIP_DECK_X, fwd, origin );
	VectorMA( origin, side, right, origin );
	origin[2] += AIRSHIP_DECK_Z;
	if ( yaw )
		*yaw = y;	// facing up the ramp into the ship: the camera stays outside, behind the rider
	return qtrue;
}

// ---------------------------------------------------------------------------------------------- pmove

#define CHUTE_FLAGS	( EF_SKYDIVE | EF_CHUTE | EF_AIRSHIP )
#define SWING_FLAGS	( EF_SWING | EF_SWUNG )

static float PM_ChuteClearance( float maxDist )
{
	trace_t	tr;
	vec3_t	end;

	VectorCopy( pm->ps->origin, end );
	end[2] -= maxDist;
	pm->trace( &tr, pm->ps->origin, pm->mins, pm->maxs, end, pm->ps->clientNum, pm->tracemask );
	if ( tr.allsolid || tr.startsolid )
		return 0.0f;
	return tr.fraction * maxDist;
}

static qboolean PM_ChuteAllowed( void )
{
	if ( pm->ps->pm_type != PM_NORMAL && pm->ps->pm_type != PM_JETPACK )
		return qfalse;
	if ( pm->ps->m_iVehicleNum || pm->ps->clientNum >= MAX_CLIENTS )
		return qfalse;
	if ( pm->waterlevel > 1 )
		return qfalse;
	return qtrue;
}

static void PM_ChuteHolster( void )
{
	if ( pm->ps->weapon == WP_SABER && !pm->ps->saberHolstered )
		pm->ps->saberHolstered = 2;
}

static void PM_ChuteBeginSkydive( void )
{
	pm->ps->eFlags &= ~( EF_CHUTE | EF_AIRSHIP | SWING_FLAGS );
	pm->ps->eFlags |= EF_SKYDIVE;
	pm->ps->fd.forceJumpZStart = 0;
	pm->ps->groundEntityNum = ENTITYNUM_NONE;
	PM_ChuteHolster();
}

static void PM_ChuteBeginCanopy( void )
{
	pm->ps->eFlags &= ~( EF_SKYDIVE | EF_AIRSHIP );
	pm->ps->eFlags |= EF_CHUTE;
	pm->ps->fd.forceJumpZStart = 0;
	PM_ChuteHolster();
}

static void PM_DestroyerDrop( void );

static void PM_ChuteClear( void )
{
	pm->ps->eFlags &= ~CHUTE_FLAGS;
	pm->ps->userInt3 = 0;
}

// Jump pressed this frame (edge), consuming it.
static qboolean PM_ChuteJumpPressed( void )
{
	if ( pm->cmd.upmove <= 0 )
	{
		pm->ps->pm_flags &= ~PMF_JUMP_HELD;
		return qfalse;
	}
	if ( pm->ps->pm_flags & PMF_JUMP_HELD )
		return qfalse;
	pm->ps->pm_flags |= PMF_JUMP_HELD;
	return qtrue;
}

static void PM_ChuteHoldAnim( int anim )
{
	PM_SetAnim( SETANIM_BOTH, anim, SETANIM_FLAG_OVERRIDE | SETANIM_FLAG_HOLD );
	if ( pm->ps->legsTimer < 150 ) pm->ps->legsTimer = 150;
	if ( pm->ps->torsoTimer < 150 ) pm->ps->torsoTimer = 150;
}

// ---------------------------------------------------------------------------------------------- web swing

// The best anchor for a new web: rays fanned ahead (round the view's yaw) and upward; the hit nearest the preferred
// rope length, nearest straight ahead and nearest 60 degrees up wins. Sky, anything barely above us and walls facing
// us are skipped: the arc would carry us into them (webs go to the buildings beside the street, as Spider-Man's do).
static qboolean PM_SwingFindAnchor( vec3_t anchor )
{
	static const float yawOfs[] = { 0.0f, -20.0f, 20.0f, -40.0f, 40.0f, -60.0f, 60.0f };
	static const float elev[] = { 60.0f, 45.0f, 72.0f, 32.0f, 82.0f };
	vec3_t	start, end, fwd;
	float	best = -1e9f, yaw0 = pm->ps->viewangles[YAW];
	int		i, j;

	VectorCopy( pm->ps->origin, start );
	start[2] += pm->ps->viewheight * 0.5f;

	// 1. True aimed grapple first: trace straight down the player's camera crosshair so wherever you point in-frame
	//    on a building/tower/ledge becomes the exact visible pivot point!
	AngleVectors( pm->ps->viewangles, fwd, NULL, NULL );
	VectorMA( start, bg_chute.swingRange, fwd, end );
	{
		trace_t tr;
		pm->trace( &tr, start, vec3_origin, vec3_origin, end, pm->ps->clientNum, pm->tracemask );
		if ( !tr.startsolid && !tr.allsolid && tr.fraction < 1.0f && !( tr.surfaceFlags & SURF_SKY )
			&& tr.fraction * bg_chute.swingRange >= 150.0f && tr.endpos[2] - start[2] >= 60.0f )
		{
			VectorMA( tr.endpos, 18.0f, tr.plane.normal, anchor );
			return qtrue;
		}
	}

	for ( i = 0; i < (int)ARRAY_LEN( elev ); i++ )
	{
		for ( j = 0; j < (int)ARRAY_LEN( yawOfs ); j++ )
		{
			trace_t	tr;
			float	y = DEG2RAD( yaw0 + yawOfs[j] ), e = DEG2RAD( elev[i] ), len, score;

			end[0] = start[0] + cosf( e ) * cosf( y ) * bg_chute.swingRange;
			end[1] = start[1] + cosf( e ) * sinf( y ) * bg_chute.swingRange;
			end[2] = start[2] + sinf( e ) * bg_chute.swingRange;
			pm->trace( &tr, start, vec3_origin, vec3_origin, end, pm->ps->clientNum, pm->tracemask );
			if ( tr.startsolid || tr.allsolid || tr.fraction >= 1.0f || ( tr.surfaceFlags & SURF_SKY ) )
				continue;
			if ( tr.endpos[2] - start[2] < 150.0f )
				continue;
			if ( tr.plane.normal[0] * cosf( y ) + tr.plane.normal[1] * sinf( y ) < -0.5f )
				continue;
			len = tr.fraction * bg_chute.swingRange;
			{	// room under it for an arc (a balcony or roof just below would stop the swing at once)
				trace_t	down;
				vec3_t	p, q;
				float	room;

				VectorMA( tr.endpos, 2.0f, tr.plane.normal, p );	// just off the surface: traces to it end in air
				VectorCopy( p, q );
				q[2] -= len + bg_chute.swingClear;
				pm->trace( &down, p, vec3_origin, vec3_origin, q, pm->ps->clientNum, pm->tracemask );
				room = down.startsolid ? 0.0f : down.fraction * ( len + bg_chute.swingClear ) - bg_chute.swingClear;
				if ( room < 300.0f )
					continue;
				score = -fabsf( Q_min( len, room ) - bg_chute.swingLength ) - fabsf( yawOfs[j] ) * 3.0f
					- fabsf( elev[i] - 60.0f ) * 4.0f;
				if ( score > best )
				{
					best = score;
					VectorCopy( p, anchor );
				}
			}
		}
	}
	return best > -1e8f ? qtrue : qfalse;
}

static qboolean PM_SwingAttach( void )
{
	vec3_t	anchor, r, dir;
	float	speed, out;

	if ( !PM_SwingFindAnchor( anchor ) )
		return qfalse;
	VectorCopy( anchor, pm->ps->lastHitLoc );
	pm->ps->eFlags = ( pm->ps->eFlags & ~EF_SWUNG ) | EF_SWING;
	pm->ps->fd.forceJumpZStart = 0;
	PM_ChuteHolster();

	// keep the speed, turned onto the arc: the part carrying us away from the anchor goes along it (a dive pays off)
	VectorSubtract( pm->ps->origin, anchor, r );
	VectorNormalize( r );
	speed = VectorLength( pm->ps->velocity );
	out = DotProduct( pm->ps->velocity, r );
	VectorCopy( pm->ps->velocity, dir );
	if ( out > 0.0f )
		VectorMA( dir, -out, r, dir );
	if ( VectorLength( dir ) < 50.0f )
	{	// hardly moving across the rope: swing off along the view
		dir[0] = cosf( DEG2RAD( pm->ps->viewangles[YAW] ) );
		dir[1] = sinf( DEG2RAD( pm->ps->viewangles[YAW] ) );
		dir[2] = 0.0f;
		VectorMA( dir, -DotProduct( dir, r ), r, dir );
	}
	VectorNormalize( dir );
	speed = Q_min( speed, bg_chute.swingMaxSpeed );
	VectorScale( dir, speed, pm->ps->velocity );
	// a slow catch is not snapped up to speed: the web tugs over the next moments (PM_SwingMove; userInt3 is the
	// predicted "still tugging" bit, one bit on the wire)
	pm->ps->userInt3 = speed < bg_chute.swingMinSpeed ? 1 : 0;
	return qtrue;
}

static void PM_SwingRelease( float up, qboolean flip, const char *why )
{
	if ( bg_chute.swing > 1 )	// "swing 2": log why each web lets go
		Com_Printf( "swing release: %s at %.0f %.0f %.0f vel %.0f %.0f %.0f\n", why, pm->ps->origin[0],
			pm->ps->origin[1], pm->ps->origin[2], pm->ps->velocity[0], pm->ps->velocity[1], pm->ps->velocity[2] );
	pm->ps->eFlags = ( pm->ps->eFlags & ~EF_SWING ) | EF_SWUNG;
	pm->ps->userInt3 = 0;
	if ( flip )
	{
		if ( pm->ps->velocity[2] < 0.0f )
			pm->ps->velocity[2] = 0.0f;
		pm->ps->velocity[0] *= 1.08f;
		pm->ps->velocity[1] *= 1.08f;
		pm->ps->legsTimer = pm->ps->torsoTimer = 0;
		PM_SetAnim( SETANIM_BOTH, BOTH_FLIP_F, SETANIM_FLAG_OVERRIDE | SETANIM_FLAG_HOLD );
	}
	pm->ps->velocity[2] += up;
}

// Swing transitions, before the move (airborne, not skydiving or under a canopy).
static void PM_SwingUpdate( void )
{
	if ( !bg_chute.swing || !bg_chuteCheats || ( pm->ps->eFlags & ( EF_SKYDIVE | EF_CHUTE ) ) )
	{
		pm->ps->eFlags &= ~EF_SWING;
		return;
	}
	if ( pm->ps->eFlags & EF_SWING )
	{
		if ( !( pm->cmd.buttons & BUTTON_USE ) )
			PM_SwingRelease( bg_chute.swingRelease, qfalse, "let go" );
	}
	else if ( ( pm->cmd.buttons & BUTTON_USE ) && pm->ps->velocity[2] < 100.0f
		&& pm->cmd.serverTime / 50 != ( pm->cmd.serverTime - pml.msec ) / 50 )
	{	// held: the next web fires once the last launch has topped out. The search (dozens of long traces) runs on
		// 50 ms boundaries of command time, not every pmove: prediction replays each unacknowledged command a frame
		PM_SwingAttach();
	}
}

static void PM_SwingMove( void )
{
	float	dt = pml.frametime, fmove = pm->cmd.forwardmove / 127.0f, smove = pm->cmd.rightmove / 127.0f;
	float	dist, len, speed;
	vec3_t	a, r, p;
	trace_t	tr;

	if ( dt <= 0.0f )
		return;
	if ( PM_ChuteJumpPressed() )
	{
		PM_SwingRelease( bg_chute.swingLaunch, qtrue, "launch" );
		PM_StepSlideMove( qtrue );
		return;
	}
	VectorCopy( pm->ps->lastHitLoc, a );
	VectorSubtract( pm->ps->origin, a, r );
	dist = VectorLength( r );

	// the rope only shortens (slack is taken in); it reels in so the bottom of the arc clears the ground.
	// Probe ground clearance beneath the open swing midpoint (not straight down inside the building wall at `a`!)
	len = dist;
	{
		vec3_t probeStart;
		VectorAdd( a, pm->ps->origin, probeStart );
		VectorScale( probeStart, 0.5f, probeStart );
		probeStart[2] = Q_max( a[2] - 24.0f, pm->ps->origin[2] + 64.0f );
		VectorCopy( probeStart, p );
		p[2] -= dist + bg_chute.swingClear + 128.0f;
		pm->trace( &tr, probeStart, vec3_origin, vec3_origin, p, pm->ps->clientNum, pm->tracemask );
		if ( !tr.startsolid && tr.fraction < 1.0f )
		{
			float maxLen = a[2] - tr.endpos[2] - bg_chute.swingClear;
			if ( maxLen < 96.0f )
				maxLen = 96.0f;
			if ( len > maxLen )
				len = Q_max( maxLen, len - ( bg_chute.swingReel * 1.8f ) * dt );
		}
	}

	pm->ps->velocity[2] -= pm->ps->gravity * bg_chute.swingGravity * dt;

	{	// steer: the forward-going swing turns toward the view; A/D push sideways
		float hs = sqrtf( pm->ps->velocity[0] * pm->ps->velocity[0] + pm->ps->velocity[1] * pm->ps->velocity[1] );
		float view = pm->ps->viewangles[YAW];
		if ( hs > 50.0f )
		{
			float heading = RAD2DEG( atan2f( pm->ps->velocity[1], pm->ps->velocity[0] ) );
			float diff = AngleNormalize180( view - heading ), maxTurn = bg_chute.swingTurn * dt;
			if ( fabsf( diff ) < 100.0f )
			{	// not on the back-swing
				heading = DEG2RAD( heading + Com_Clamp( -maxTurn, maxTurn, diff ) );
				pm->ps->velocity[0] = cosf( heading ) * hs;
				pm->ps->velocity[1] = sinf( heading ) * hs;
			}
		}
		pm->ps->velocity[0] += sinf( DEG2RAD( view ) ) * smove * bg_chute.swingStrafe * dt;
		pm->ps->velocity[1] -= cosf( DEG2RAD( view ) ) * smove * bg_chute.swingStrafe * dt;
	}

	if ( pm->ps->userInt3 && dist > 1.0f )
	{	// the catch's tug (Insomniac's feel): along the arc the way we are going, until the swing has its speed
		vec3_t t, rn;
		VectorScale( r, 1.0f / dist, rn );
		VectorMA( pm->ps->velocity, -DotProduct( pm->ps->velocity, rn ), rn, t );
		if ( VectorNormalize( t ) < 1.0f )
		{	// hanging still: off along the view
			VectorSet( t, cosf( DEG2RAD( pm->ps->viewangles[YAW] ) ), sinf( DEG2RAD( pm->ps->viewangles[YAW] ) ), 0.0f );
			VectorMA( t, -DotProduct( t, rn ), rn, t );
			VectorNormalize( t );
		}
		VectorMA( pm->ps->velocity, bg_chute.swingTug * dt, t, pm->ps->velocity );
		if ( VectorLength( pm->ps->velocity ) >= bg_chute.swingMinSpeed )
			pm->ps->userInt3 = 0;
	}

	if ( fmove > 0.0f && dist > 1.0f )
	{	// W pumps along the arc
		vec3_t t, rn;
		VectorScale( r, 1.0f / dist, rn );
		VectorMA( pm->ps->velocity, -DotProduct( pm->ps->velocity, rn ), rn, t );
		if ( VectorNormalize( t ) > 1.0f )
			VectorMA( pm->ps->velocity, bg_chute.swingPump * fmove * dt, t, pm->ps->velocity );
	}

	// the rope (Fristrom): where the step would end, pulled back onto the rope's sphere; velocity from the result
	VectorMA( pm->ps->origin, dt, pm->ps->velocity, p );
	VectorSubtract( p, a, r );
	dist = VectorLength( r );
	if ( dist > len && dist > 1.0f )
	{
		VectorMA( a, len / dist, r, p );
		VectorSubtract( p, pm->ps->origin, pm->ps->velocity );
		VectorScale( pm->ps->velocity, 1.0f / dt, pm->ps->velocity );
	}
	speed = VectorLength( pm->ps->velocity );
	if ( speed > bg_chute.swingMaxSpeed )
		VectorScale( pm->ps->velocity, bg_chute.swingMaxSpeed / speed, pm->ps->velocity );

	PM_ChuteHoldAnim( BOTH_INAIR1 );
	pm->ps->fd.forceJumpZStart = 0;
	{
		vec3_t before;
		float speed0 = VectorLength( pm->ps->velocity ), want = speed0 * dt;

		VectorCopy( pm->ps->origin, before );
		PM_StepSlideMove( qfalse );
		if ( speed0 > 300.0f && Distance( before, pm->ps->origin ) < want * 0.25f )
		{	// the arc ran into a wall: kick off it (back the way we came, and up) rather than grind against it
			VectorScale( pm->ps->velocity, -0.35f, pm->ps->velocity );
			PM_SwingRelease( bg_chute.swingRelease + 150.0f, qfalse, "wall" );
			return;
		}
	}

	// past the top of the arc the web lets go (holding Use fires the next one once falling)
	// (the rope passes through whatever comes between us and the anchor: cutting it on trees and corners only breaks
	// the flow, Fristrom's "far away passes through" band)
	if ( pm->ps->origin[2] > a[2] - 48.0f )
		PM_SwingRelease( bg_chute.swingRelease, qfalse, "top" );
}

qboolean PM_ChuteUpdate( void )
{
	int flags = pm->ps->eFlags & CHUTE_FLAGS;

	if ( !PM_ChuteAllowed() )
	{
		if ( flags )
			PM_ChuteClear();
		pm->ps->eFlags &= ~SWING_FLAGS;
		return qfalse;
	}

	if ( flags & EF_AIRSHIP )
	{
		vec3_t	org, vel;
		float	yaw;

		if ( !BG_AirshipDeck( pm->cmd.serverTime, pm->ps->clientNum, org, vel, &yaw ) )
		{
			PM_ChuteClear();
			return qfalse;
		}
		pm->cmd.buttons &= ~( BUTTON_ATTACK | BUTTON_ALT_ATTACK | BUTTON_FORCEPOWER | BUTTON_FORCEGRIP |
			BUTTON_FORCE_LIGHTNING | BUTTON_FORCE_DRAIN | BUTTON_USE );
		if ( PM_ChuteJumpPressed() )
		{	// off the back of the ramp: the ship's velocity plus a push out behind it
			vec3_t fwd;

			fwd[0] = -cosf( DEG2RAD( yaw ) ); fwd[1] = -sinf( DEG2RAD( yaw ) ); fwd[2] = 0.0f;
			VectorCopy( org, pm->ps->origin );
			VectorMA( vel, 260.0f, fwd, pm->ps->velocity );
			pm->ps->velocity[2] = 120.0f;
			PM_ChuteBeginSkydive();
			return qfalse;
		}
		VectorCopy( org, pm->ps->origin );
		VectorCopy( vel, pm->ps->velocity );
		pm->ps->groundEntityNum = ENTITYNUM_NONE;
		pm->ps->fd.forceJumpZStart = 0;
		PM_ChuteHolster();
		PM_ChuteHoldAnim( BOTH_STAND1 );
		pm->cmd.forwardmove = pm->cmd.rightmove = pm->cmd.upmove = 0;
		return qtrue;
	}

	if ( pm->ps->groundEntityNum != ENTITYNUM_NONE )
	{	// on the ground: a canopy is stowed by PM_ChuteLand; anything else just ends
		if ( flags )
			PM_ChuteClear();
		pm->ps->eFlags &= ~SWING_FLAGS;
		return qfalse;
	}

	PM_SwingUpdate();
	PM_DestroyerDrop();

	if ( !flags && !( pm->ps->eFlags & EF_SWING ) && bg_chute.enabled && pm->ps->velocity[2] < -bg_chute.enterSpeed )
	{
		if ( PM_ChuteClearance( bg_chute.enterClear ) >= bg_chute.enterClear - 1.0f )
			PM_ChuteBeginSkydive();
	}

	if ( pm->ps->eFlags & ( EF_SKYDIVE | EF_CHUTE ) )
		pm->cmd.buttons &= ~( BUTTON_ATTACK | BUTTON_ALT_ATTACK );
	return qfalse;
}

qboolean PM_ChuteFlying( void )
{
	return ( pm->ps->eFlags & ( EF_SKYDIVE | EF_CHUTE | EF_SWING ) ) ? qtrue : qfalse;
}

static float PM_ChuteEase( float tau )
{
	return 1.0f - expf( -pml.frametime / tau );
}

static void PM_SkydiveMove( void )
{
	vec3_t	fwd, right, wish;
	float	fmove = pm->cmd.forwardmove / 127.0f, smove = pm->cmd.rightmove / 127.0f;
	float	pitch = AngleNormalize180( pm->ps->viewangles[PITCH] );	// + looks down
	float	vt, g = (float)pm->ps->gravity, k, dive;
	int		i;

	if ( PM_ChuteJumpPressed() )
	{
		PM_ChuteBeginCanopy();
		return;
	}
	if ( bg_chute.autoDeploy > 0.0f && pm->ps->velocity[2] < 0.0f
		&& PM_ChuteClearance( bg_chute.autoDeploy ) < bg_chute.autoDeploy - 1.0f )
	{
		PM_ChuteBeginCanopy();
		return;
	}

	// head-down dive: W held while looking down
	dive = 0.0f;
	if ( fmove > 0.0f && pitch > 20.0f )
		dive = Com_Clamp( 0.0f, 1.0f, ( pitch - 20.0f ) / 50.0f ) * fmove;
	vt = bg_chute.bellyTerminal + ( bg_chute.diveTerminal - bg_chute.bellyTerminal ) * dive;

	// vertical: gravity against quadratic drag, dv/dt = -g (1 - (v/vt)^2); exact for a constant vt
	{
		float v = -pm->ps->velocity[2];	// down speed
		float t = pml.frametime;
		if ( v <= vt )
		{	// v(t) = vt tanh(g t / vt + atanh(v / vt)) (v may be negative: still rising out of the ramp)
			float a = Com_Clamp( -0.999f, 0.999f, v / vt );
			v = vt * tanhf( g * t / vt + 0.5f * logf( ( 1.0f + a ) / ( 1.0f - a ) ) );
		}
		else
		{	// above terminal (out of a dive): v(t) = vt coth(g t / vt + acoth(v / vt))
			float a = vt / v;
			float x = g * t / vt + 0.5f * logf( ( 1.0f + a ) / ( 1.0f - a ) );
			v = vt / tanhf( x );
		}
		pm->ps->velocity[2] = -v;
	}

	// horizontal track toward the stick in view space; diving leans the track forward
	AngleVectors( pm->ps->viewangles, fwd, right, NULL );
	fwd[2] = right[2] = 0.0f;
	VectorNormalize( fwd );
	VectorNormalize( right );
	for ( i = 0; i < 2; i++ )
		wish[i] = ( fwd[i] * fmove + right[i] * smove ) * bg_chute.trackSpeed;
	k = 1.0f - expf( -pml.frametime * bg_chute.trackRate );
	for ( i = 0; i < 2; i++ )
		pm->ps->velocity[i] += ( wish[i] - pm->ps->velocity[i] ) * k;

	PM_ChuteHoldAnim( BOTH_FORCEINAIR1 );
	PM_StepSlideMove( qfalse );
}

static void PM_CanopyMove( void )
{
	float	fmove = pm->cmd.forwardmove / 127.0f, smove = pm->cmd.rightmove / 127.0f;
	float	speed, sink, heading, hspeed, view, diff, maxTurn, k;
	vec3_t	target;

	if ( PM_ChuteJumpPressed() && PM_ChuteClearance( bg_chute.cutawayClear ) >= bg_chute.cutawayClear - 1.0f )
	{
		PM_ChuteBeginSkydive();
		return;
	}

	if ( fmove > 0.0f )
	{
		speed = bg_chute.glideSpeed + ( bg_chute.fastSpeed - bg_chute.glideSpeed ) * fmove;
		sink = bg_chute.glideSink + ( bg_chute.fastSink - bg_chute.glideSink ) * fmove;
	}
	else
	{
		speed = bg_chute.glideSpeed + ( bg_chute.glideSpeed - bg_chute.slowSpeed ) * fmove;
		sink = bg_chute.glideSink + ( bg_chute.glideSink - bg_chute.slowSink ) * fmove;
	}

	// heading: the flight direction, turning toward the view
	view = pm->ps->viewangles[YAW];
	hspeed = sqrtf( pm->ps->velocity[0] * pm->ps->velocity[0] + pm->ps->velocity[1] * pm->ps->velocity[1] );
	heading = ( hspeed > 60.0f ) ? RAD2DEG( atan2f( pm->ps->velocity[1], pm->ps->velocity[0] ) ) : view;
	diff = AngleNormalize180( view - heading );
	maxTurn = bg_chute.turnRate * pml.frametime;
	heading += Com_Clamp( -maxTurn, maxTurn, diff );

	target[0] = cosf( DEG2RAD( heading ) ) * speed + sinf( DEG2RAD( heading ) ) * smove * bg_chute.slipSpeed;
	target[1] = sinf( DEG2RAD( heading ) ) * speed - cosf( DEG2RAD( heading ) ) * smove * bg_chute.slipSpeed;
	target[2] = -sink;

	// the canopy bites over openTime (a hard snap from freefall speed), then flies on flyTau
	k = PM_ChuteEase( pm->ps->velocity[2] < -( sink + 200.0f ) ? bg_chute.openTime : bg_chute.flyTau );
	if ( hspeed > 60.0f && fabsf( diff ) > 1.0f )
	{	// carry the current speed round the turn so turning does not bleed it
		float h = DEG2RAD( heading );
		pm->ps->velocity[0] = cosf( h ) * hspeed;
		pm->ps->velocity[1] = sinf( h ) * hspeed;
	}
	pm->ps->velocity[0] += ( target[0] - pm->ps->velocity[0] ) * k;
	pm->ps->velocity[1] += ( target[1] - pm->ps->velocity[1] ) * k;
	pm->ps->velocity[2] += ( target[2] - pm->ps->velocity[2] ) * k;

	PM_ChuteHoldAnim( BOTH_INAIR1 );	// upright, legs hanging (BOTH_HANG_IDLE is hanging upside down by the feet)
	PM_StepSlideMove( qfalse );
}

void PM_ChuteMove( void )
{
	if ( pm->ps->eFlags & EF_SWING )
		PM_SwingMove();
	else if ( pm->ps->eFlags & EF_SKYDIVE )
		PM_SkydiveMove();
	else
		PM_CanopyMove();
}

qboolean PM_ChuteLand( void )
{
	if ( pm->ps->eFlags & SWING_FLAGS )
	{	// out of a swing: no fall damage, the run carries on (horizontal speed kept)
		float down = -pm->ps->velocity[2];
		pm->ps->eFlags &= ~SWING_FLAGS;
		PM_ChuteClear();
		pm->ps->velocity[2] = 0.0f;
		if ( down > 500.0f )
		{
			pm->ps->legsTimer = pm->ps->torsoTimer = 0;
			PM_SetAnim( SETANIM_BOTH, BOTH_LAND1, SETANIM_FLAG_OVERRIDE | SETANIM_FLAG_HOLD );
			PM_AddEventWithParm( EV_FALL, 12 );
		}
		pm->ps->inAirAnim = qfalse;
		return qtrue;
	}
	if ( !( pm->ps->eFlags & EF_CHUTE ) )
	{
		PM_ChuteClear();
		return qfalse;
	}
	PM_ChuteClear();
	pm->ps->velocity[2] = 0.0f;
	pm->ps->legsTimer = pm->ps->torsoTimer = 0;
	PM_SetAnim( SETANIM_BOTH, BOTH_LAND1, SETANIM_FLAG_OVERRIDE | SETANIM_FLAG_HOLD );
	PM_AddEventWithParm( EV_FALL, 12 );	// the thud of a landing; under the damage threshold
	pm->ps->inAirAnim = qfalse;
	return qtrue;
}

// ---------------------------------------------------------------------------------------------- destroyer

#include "bg_destroyer_deck.h"	// deckTop[][]: the dorsal hull from mid-ship to the bow tip (make_destroyer.py)

bgDestroyer_t	bg_destroyer;

#define DECK_THICK	400.0f		// each deck triangle is a prism this deep under its lowest corner (no tunnelling)
#define DECK_NONE	-1e9f

void BG_DestroyerConfig( const char *path )
{
	float v[4] = { 0, 0, 0, 0 };
	int n = 0;

	memset( &bg_destroyer, 0, sizeof( bg_destroyer ) );
	if ( path && path[0] )
		n = sscanf( path, "%f %f %f %f", &v[0], &v[1], &v[2], &v[3] );
	if ( n >= 3 )
	{
		bg_destroyer.active = 1;
		VectorSet( bg_destroyer.origin, v[0], v[1], v[2] );
		bg_destroyer.quarter = ( (int)floorf( v[3] / 90.0f + 0.5f ) % 4 + 4 ) % 4;	// deck cells stay axis-aligned
	}
}

float BG_DestroyerYaw( void )
{
	return bg_destroyer.quarter * 90.0f;
}

// Ship frame -> world (a quarter-turn rotation about z, then the origin).
void BG_DestroyerToWorld( const vec3_t local, vec3_t out )
{
	float x = local[0], y = local[1];
	switch ( bg_destroyer.quarter )
	{
	default:	out[0] = x;  out[1] = y;  break;
	case 1:		out[0] = -y; out[1] = x;  break;
	case 2:		out[0] = -x; out[1] = -y; break;
	case 3:		out[0] = y;  out[1] = -x; break;
	}
	out[2] = local[2];
	VectorAdd( out, bg_destroyer.origin, out );
}

static void BG_DestroyerToShip( const vec3_t world, vec3_t out )
{
	float x = world[0] - bg_destroyer.origin[0], y = world[1] - bg_destroyer.origin[1];
	switch ( bg_destroyer.quarter )
	{
	default:	out[0] = x;  out[1] = y;  break;
	case 1:		out[0] = y;  out[1] = -x; break;
	case 2:		out[0] = -x; out[1] = -y; break;
	case 3:		out[0] = -y; out[1] = x;  break;
	}
	out[2] = world[2] - bg_destroyer.origin[2];
}

// Cell (i, j) has a deck when all four corners sampled the hull.
static qboolean BG_DeckCell( int i, int j, float h[4] )
{
	if ( i < 0 || j < 0 || i >= DECK_NI || j >= DECK_NJ || deckH[i][j] == -32768 || deckH[i + 1][j] == -32768
		|| deckH[i][j + 1] == -32768 || deckH[i + 1][j + 1] == -32768 )
		return qfalse;
	h[0] = deckH[i][j];			// (x0, y0)
	h[1] = deckH[i + 1][j];		// (x1, y0)
	h[2] = deckH[i + 1][j + 1];	// (x1, y1)
	h[3] = deckH[i][j + 1];		// (x0, y1)
	return qtrue;
}

// The deck surface: each cell is two triangles split along its (x0, y0)-(x1, y1) diagonal.
float BG_DestroyerDeckTop( float x, float y )
{
	float u = ( x - DECK_X0 ) / DECK_D, v = ( y - DECK_Y0 ) / DECK_D, h[4];
	int i = (int)floorf( u ), j = (int)floorf( v );

	if ( !BG_DeckCell( i, j, h ) )
		return DECK_NONE;
	u -= i;
	v -= j;
	if ( u >= v )	// triangle (x0,y0) (x1,y0) (x1,y1)
		return h[0] + u * ( h[1] - h[0] ) + v * ( h[2] - h[1] );
	return h[0] + v * ( h[3] - h[0] ) + u * ( h[2] - h[3] );	// (x0,y0) (x1,y1) (x0,y1)
}

qboolean BG_DestroyerStart( vec3_t origin, float *yaw )
{
	vec3_t spot;

	if ( !bg_destroyer.active )
		return qfalse;
	VectorSet( spot, DESTROYER_SPAWN_X, 0.0f, BG_DestroyerDeckTop( DESTROYER_SPAWN_X, 0.0f ) + 25.0f );
	BG_DestroyerToWorld( spot, origin );
	*yaw = BG_DestroyerYaw();	// facing the bow: the tip, and the drop, ahead
	return qtrue;
}

typedef struct { vec3_t normal; float dist; } deckPlane_t;

// A box (mins/maxs about the moving point) swept along start->end against one convex brush given by its outward
// planes, merged into results: CM_TraceThroughBrush's method, the planes pushed out by the box's support point.
// Everything here is in the ship frame; the caller rotates the plane back.
static qboolean BG_ClipToBrush( trace_t *tr, const vec3_t start, const vec3_t mins, const vec3_t maxs,
	const vec3_t end, const deckPlane_t *planes, int numPlanes, vec3_t hitNormal )
{
	float	enterFrac = -1.0f, leaveFrac = 1.0f;
	int		k, i, clip = -1;
	qboolean startout = qfalse, getout = qfalse;

	for ( k = 0; k < numPlanes; k++ )
	{
		const deckPlane_t *pl = &planes[k];
		float dist = pl->dist, d1, d2, f;

		for ( i = 0; i < 3; i++ )
			dist -= pl->normal[i] * ( pl->normal[i] < 0.0f ? maxs[i] : mins[i] );
		d1 = DotProduct( start, pl->normal ) - dist;
		d2 = DotProduct( end, pl->normal ) - dist;
		if ( d2 > 0.0f )
			getout = qtrue;
		if ( d1 > 0.0f )
			startout = qtrue;
		if ( d1 > 0.0f && ( d2 >= 0.125f || d2 >= d1 ) )
			return qfalse;		// wholly in front of this plane: misses the brush
		if ( d1 <= 0.0f && d2 <= 0.0f )
			continue;
		if ( d1 > d2 )
		{	// entering
			f = ( d1 - 0.125f ) / ( d1 - d2 );
			if ( f < 0.0f )
				f = 0.0f;
			if ( f > enterFrac )
			{
				enterFrac = f;
				clip = k;
			}
		}
		else
		{	// leaving
			f = ( d1 + 0.125f ) / ( d1 - d2 );
			if ( f > 1.0f )
				f = 1.0f;
			if ( f < leaveFrac )
				leaveFrac = f;
		}
	}
	if ( !startout )
	{	// stuck in it: let the move out happen, as the world's brushes do
		tr->startsolid = qtrue;
		if ( !getout )
		{
			tr->allsolid = qtrue;
			tr->fraction = 0.0f;
		}
		return qfalse;
	}
	if ( clip < 0 || enterFrac >= leaveFrac || enterFrac >= tr->fraction )
		return qfalse;
	tr->fraction = Q_max( enterFrac, 0.0f );
	VectorCopy( planes[clip].normal, hitNormal );
	return qtrue;
}

static void ( *destroyerWorldTrace )( trace_t *, const vec3_t, const vec3_t, const vec3_t, const vec3_t, int, int );

// The world, then the deck cells the swept box can touch.
static void BG_DestroyerTrace( trace_t *results, const vec3_t start, const vec3_t mins, const vec3_t maxs,
	const vec3_t end, int passEntityNum, int contentMask )
{
	vec3_t	wlo, whi, a, b, s, e, bmin, bmax, hitNormal, d;
	int		k, i, j, i0, i1, j0, j1;
	qboolean hit = qfalse, wasStartSolid;

	destroyerWorldTrace( results, start, mins, maxs, end, passEntityNum, contentMask );
	if ( !( contentMask & CONTENTS_SOLID ) || results->allsolid )
		return;
	wasStartSolid = results->startsolid;
	for ( k = 0; k < 3; k++ )
	{
		wlo[k] = Q_min( start[k], end[k] ) + ( mins ? mins[k] : 0.0f ) - 1.0f;
		whi[k] = Q_max( start[k], end[k] ) + ( maxs ? maxs[k] : 0.0f ) + 1.0f;
	}
	BG_DestroyerToShip( wlo, a );
	BG_DestroyerToShip( whi, b );
	i0 = (int)floorf( ( Q_min( a[0], b[0] ) - DECK_X0 ) / DECK_D );
	i1 = (int)floorf( ( Q_max( a[0], b[0] ) - DECK_X0 ) / DECK_D );
	j0 = (int)floorf( ( Q_min( a[1], b[1] ) - DECK_Y0 ) / DECK_D );
	j1 = (int)floorf( ( Q_max( a[1], b[1] ) - DECK_Y0 ) / DECK_D );
	if ( i1 < 0 || j1 < 0 || i0 >= DECK_NI || j0 >= DECK_NJ )
		return;
	i0 = Q_max( i0, 0 ); j0 = Q_max( j0, 0 );
	i1 = Q_min( i1, DECK_NI - 1 ); j1 = Q_min( j1, DECK_NJ - 1 );

	// the sweep in the ship frame: the points rotate, and a quarter turn swaps the box's x and y extents
	BG_DestroyerToShip( start, s );
	BG_DestroyerToShip( end, e );
	{
		vec3_t m0, m1, lo = { 0, 0, 0 }, hi = { 0, 0, 0 };
		if ( mins ) VectorCopy( mins, lo );
		if ( maxs ) VectorCopy( maxs, hi );
		VectorAdd( bg_destroyer.origin, lo, m0 );
		VectorAdd( bg_destroyer.origin, hi, m1 );
		BG_DestroyerToShip( m0, m0 );
		BG_DestroyerToShip( m1, m1 );
		for ( k = 0; k < 3; k++ )
		{
			bmin[k] = Q_min( m0[k], m1[k] );
			bmax[k] = Q_max( m0[k], m1[k] );
		}
	}
	for ( i = i0; i <= i1; i++ )
	{
		for ( j = j0; j <= j1; j++ )
		{
			float h[4], x0 = DECK_X0 + i * DECK_D, y0 = DECK_Y0 + j * DECK_D, x1 = x0 + DECK_D, y1 = y0 + DECK_D;
			float hmin, hmax;
			int tri;

			if ( !BG_DeckCell( i, j, h ) )
				continue;
			hmin = Q_min( Q_min( h[0], h[1] ), Q_min( h[2], h[3] ) );
			hmax = Q_max( Q_max( h[0], h[1] ), Q_max( h[2], h[3] ) );
			if ( hmax < Q_min( a[2], b[2] ) - 1.0f || hmin - DECK_THICK > Q_max( a[2], b[2] ) )
				continue;
			for ( tri = 0; tri < 2; tri++ )
			{	// a prism: the sloped top, a flat bottom, two cell sides and the diagonal
				deckPlane_t pl[5];
				vec3_t p0, p1, p2, e1, e2;
				const float r = 0.70710678f;

				VectorSet( p0, x0, y0, h[0] );
				if ( tri == 0 )
				{	// (x0,y0) (x1,y0) (x1,y1): u >= v
					VectorSet( p1, x1, y0, h[1] );
					VectorSet( p2, x1, y1, h[2] );
					VectorSet( pl[2].normal, 0, -1, 0 );	pl[2].dist = -y0;
					VectorSet( pl[3].normal, 1, 0, 0 );		pl[3].dist = x1;
					VectorSet( pl[4].normal, -r, r, 0 );	pl[4].dist = r * ( y0 - x0 );
				}
				else
				{	// (x0,y0) (x1,y1) (x0,y1): v >= u
					VectorSet( p1, x1, y1, h[2] );
					VectorSet( p2, x0, y1, h[3] );
					VectorSet( pl[2].normal, -1, 0, 0 );	pl[2].dist = -x0;
					VectorSet( pl[3].normal, 0, 1, 0 );		pl[3].dist = y1;
					VectorSet( pl[4].normal, r, -r, 0 );	pl[4].dist = r * ( x0 - y0 );
				}
				VectorSubtract( p1, p0, e1 );
				VectorSubtract( p2, p0, e2 );
				CrossProduct( e1, e2, pl[0].normal );	// counter-clockwise from above: points up
				VectorNormalize( pl[0].normal );
				pl[0].dist = DotProduct( pl[0].normal, p0 );
				VectorSet( pl[1].normal, 0, 0, -1 );
				pl[1].dist = -( Q_min( Q_min( p0[2], p1[2] ), p2[2] ) - DECK_THICK );
				if ( BG_ClipToBrush( results, s, bmin, bmax, e, pl, 5, hitNormal ) )
					hit = qtrue;
			}
		}
	}
	if ( results->startsolid && !wasStartSolid && results->allsolid )
		VectorCopy( start, results->endpos );
	if ( !hit )
		return;
	// the nearest hit, back in the world frame (plane normals rotate like directions)
	VectorSubtract( end, start, d );
	VectorMA( start, results->fraction, d, results->endpos );
	{
		vec3_t w;
		BG_DestroyerToWorld( hitNormal, w );
		VectorSubtract( w, bg_destroyer.origin, results->plane.normal );
	}
	results->plane.dist = DotProduct( results->endpos, results->plane.normal );
	results->plane.type = PlaneTypeForNormal( results->plane.normal );
	SetPlaneSignbits( &results->plane );
	results->entityNum = ENTITYNUM_WORLD;
	results->surfaceFlags = 0;
	results->contents = CONTENTS_SOLID;
}

void BG_DestroyerPmoveBegin( pmove_t *pmove )
{
	if ( !bg_destroyer.active || !pmove->trace || pmove->trace == BG_DestroyerTrace )
		return;
	destroyerWorldTrace = pmove->trace;
	pmove->trace = BG_DestroyerTrace;
}

void BG_DestroyerPmoveEnd( pmove_t *pmove )
{
	if ( pmove->trace == BG_DestroyerTrace )
		pmove->trace = destroyerWorldTrace;
}

// Off the hull (falling 400-2000 u under the deck where /destroyer starts you): a skydive, whatever g_chute enabled
// says. The band stops well above the ground: deeper, a swing dipping under the hull's footprint became a skydive.
static void PM_DestroyerDrop( void )
{
	vec3_t local;
	float spawnTop;

	if ( !bg_destroyer.active || pm->ps->velocity[2] > -200.0f || ( pm->ps->eFlags & ( EF_SKYDIVE | EF_CHUTE ) ) )
		return;
	BG_DestroyerToShip( pm->ps->origin, local );
	spawnTop = BG_DestroyerDeckTop( DESTROYER_SPAWN_X, 0.0f );
	if ( local[0] > DECK_X0 - 4000.0f && local[0] < DECK_X0 + DECK_NI * DECK_D + 4000.0f
		&& fabsf( local[1] ) < -DECK_Y0 + 4000.0f && local[2] < spawnTop - 400.0f && local[2] > spawnTop - 2000.0f )
		PM_ChuteBeginSkydive();
}
