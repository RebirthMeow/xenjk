/*
===========================================================================
cg_chute.c -- drawing the skydive, the parachute and the drop airship (movement: game/bg_chute.c)

- the rider's pose: belly-down in a skydive (head-down when diving), hanging and banking under the canopy, facing
  the flight direction;
- the canopy (models/xenjk/chute/canopy.md3) hung from the shoulders, opening over ~0.7 s and collapsing in front
  of the rider on landing; the rig pack (pack.md3) on the back for the whole drop;
- the airship (models/xenjk/airship/airship.md3 + prop.md3) on its g_airshipPath circle;
- wind and canopy sounds, and a wider third-person camera while airborne (cg_chuteCamRange);
- the web swing: the body hangs along the rope, the web line from the right hand to the anchor (shot out over
  WEB_SHOOT_MS), and a thwip.
===========================================================================
*/
#include "cg_local.h"
#include "game/bg_chute.h"

#define CHUTE_ANY		( EF_SKYDIVE | EF_CHUTE | EF_AIRSHIP )
#define CHUTE_OPEN_MS	700
#define CHUTE_STOW_MS	1700
#define SWING_ANY		( EF_SWING | EF_SWUNG )
#define WEB_SHOOT_MS	90

static void CG_ChuteScaleAxis( vec3_t axis[3], float sx, float sy, float sz );

static struct {
	qhandle_t	canopy, pack, ship, prop, web, destroyer[DESTROYER_PARTS];
	sfxHandle_t	open, stow, wind, flap, engines, thwip;
} chuteMedia;

void CG_ChuteRegister( void )
{
	chuteMedia.canopy = trap->R_RegisterModel( "models/xenjk/chute/canopy.md3" );
	chuteMedia.pack = trap->R_RegisterModel( "models/xenjk/chute/pack.md3" );
	chuteMedia.ship = trap->R_RegisterModel( "models/xenjk/airship/airship.md3" );
	chuteMedia.prop = trap->R_RegisterModel( "models/xenjk/airship/prop.md3" );
	chuteMedia.open = trap->S_RegisterSound( "sound/xenjk/chute/open.wav" );
	chuteMedia.stow = trap->S_RegisterSound( "sound/xenjk/chute/stow.wav" );
	chuteMedia.wind = trap->S_RegisterSound( "sound/xenjk/chute/wind.wav" );
	chuteMedia.flap = trap->S_RegisterSound( "sound/xenjk/chute/flap.wav" );
	chuteMedia.engines = trap->S_RegisterSound( "sound/xenjk/airship/engines.wav" );
	chuteMedia.web = trap->R_RegisterShader( "gfx/misc/whiteline2" );
	chuteMedia.thwip = trap->S_RegisterSound( "sound/eva/plug_lock.wav" );
	if ( !chuteMedia.thwip )
		chuteMedia.thwip = trap->S_RegisterSound( "sound/xenjk/swing/thwip.wav" );
	{	// only in the (local) destroyer pack: drawn when the server places one
		int i;
		for ( i = 0; i < DESTROYER_PARTS; i++ )
			chuteMedia.destroyer[i] = trap->R_RegisterModel( va( "models/xenjk/destroyer/part%d.md3", i ) );
	}
	// the systeminfo values can arrive before the cgame, and demo playback never sets them as cvars at all: take them
	// from the systeminfo configstring when the cvar is empty
	{
		const char *info = CG_ConfigString( CS_SYSTEMINFO );
		qboolean live = !cg.demoPlayback;	// a demo's own systeminfo, never the cvars an earlier game left
		CG_ChuteCheatsChanged();
		BG_ChuteConfig( live && g_chute.string[0] ? g_chute.string : Info_ValueForKey( info, "g_chute" ) );
		BG_AirshipConfig( live && g_airshipPath.string[0] ? g_airshipPath.string
			: Info_ValueForKey( info, "g_airshipPath" ) );
		BG_DestroyerConfig( live && g_destroyerPath.string[0] ? g_destroyerPath.string
			: Info_ValueForKey( info, "g_destroyerPath" ) );
	}
}

void CG_DestroyerPathChanged( void )
{
	BG_DestroyerConfig( g_destroyerPath.string );
}

// The destroyer, every frame: the parts at x DESTROYER_MODEL_SCALE, lit as the ground under the hangar.
static void CG_AddDestroyer( void )
{
	static int nextTrace;
	static vec3_t lightAt;
	refEntity_t re;
	vec3_t ang;
	int i;

	if ( !bg_destroyer.active || !chuteMedia.destroyer[0] )
		return;
	if ( cg.time >= nextTrace || nextTrace - cg.time > 1000 )
	{
		trace_t tr;
		vec3_t start, end;
		VectorCopy( bg_destroyer.origin, start );
		start[2] -= 900.0f;
		VectorCopy( start, end );
		end[2] -= 40000.0f;
		CG_Trace( &tr, start, NULL, NULL, end, ENTITYNUM_NONE, MASK_SOLID );
		VectorCopy( tr.endpos, lightAt );
		lightAt[2] += 300.0f;
		nextTrace = cg.time + 1000;
	}
	VectorSet( ang, 0.0f, BG_DestroyerYaw(), 0.0f );
	for ( i = 0; i < DESTROYER_PARTS; i++ )
	{
		if ( !chuteMedia.destroyer[i] )
			continue;
		memset( &re, 0, sizeof( re ) );
		re.hModel = chuteMedia.destroyer[i];
		VectorCopy( bg_destroyer.origin, re.origin );
		AnglesToAxis( ang, re.axis );
		CG_ChuteScaleAxis( re.axis, DESTROYER_MODEL_SCALE, DESTROYER_MODEL_SCALE, DESTROYER_MODEL_SCALE );
		re.nonNormalizedAxes = qtrue;
		VectorCopy( lightAt, re.lightingOrigin );
		re.renderfx = RF_NOSHADOW | RF_LIGHTING_ORIGIN;
		trap->R_AddRefEntityToScene( &re );
	}
	trap->S_AddLoopingSound( ENTITYNUM_WORLD, bg_destroyer.origin, vec3_origin, chuteMedia.engines );
}

// Where this player's web is anchored: the predicted state for us, the entity state (lastHitLoc) for others.
static void CG_SwingAnchor( centity_t *cent, vec3_t out )
{
	if ( cent->currentState.number == cg.predictedPlayerState.clientNum )
		VectorCopy( cg.predictedPlayerState.lastHitLoc, out );
	else
		VectorCopy( cent->currentState.origin2, out );
}

void CG_ChuteCheatsChanged( void )
{
	bg_chuteCheats = atoi( Info_ValueForKey( CG_ConfigString( CS_SYSTEMINFO ), "sv_cheats" ) );
}

void CG_ChuteConfigChanged( void )
{
	BG_ChuteConfig( g_chute.string );
}

void CG_AirshipPathChanged( void )
{
	BG_AirshipConfig( g_airshipPath.string );
}

static float CG_ChuteApproach( float cur, float target, float tau )
{
	float dt = cg.frametime * 0.001f;
	if ( dt <= 0.0f )
		return cur;
	return cur + ( target - cur ) * ( 1.0f - expf( -dt / tau ) );
}

static float CG_ChuteApproachAngle( float cur, float target, float tau )
{
	return AngleNormalize360( cur + CG_ChuteApproach( 0.0f, AngleNormalize180( target - cur ), tau ) );
}

static void CG_ChuteVelocity( centity_t *cent, vec3_t vel )
{
	if ( cent->currentState.number == cg.predictedPlayerState.clientNum )
		VectorCopy( cg.predictedPlayerState.velocity, vel );
	else
		VectorCopy( cent->currentState.pos.trDelta, vel );
}

// Flag transitions (sounds, opening and stow clocks) and the smoothed heading/bank, once a frame per player.
static void CG_ChuteTrack( centity_t *cent )
{
	cgChute_t	*c = &cent->chute;
	int			flags = cent->currentState.eFlags & CHUTE_ANY;
	vec3_t		vel;
	float		hspeed, heading, yawRate;

	if ( c->lastFrame == cg.clientFrame )
		return;
	c->lastFrame = cg.clientFrame;

	CG_ChuteVelocity( cent, vel );
	hspeed = sqrtf( vel[0] * vel[0] + vel[1] * vel[1] );

	if ( ( flags & EF_CHUTE ) && !( c->lastFlags & EF_CHUTE ) )
	{
		c->openTime = cg.time;
		c->stowTime = 0;
		trap->S_StartSound( NULL, cent->currentState.number, CHAN_BODY, chuteMedia.open );
		c->yaw = hspeed > 60.0f ? RAD2DEG( atan2f( vel[1], vel[0] ) ) : cent->lerpAngles[YAW];
		c->bank = 0.0f;
	}
	else if ( !( flags & EF_CHUTE ) && ( c->lastFlags & EF_CHUTE ) )
	{	// landed or cut away: the canopy stays where it is and collapses
		c->stowTime = cg.time;
		VectorCopy( c->canopyOrigin, c->stowOrigin );
		VectorCopy( c->canopyAngles, c->stowAngles );
		VectorSet( c->stowVel, vel[0] * 0.6f, vel[1] * 0.6f, 0.0f );
		if ( !( flags & EF_SKYDIVE ) )
			trap->S_StartSound( NULL, cent->currentState.number, CHAN_AUTO, chuteMedia.stow );
	}
	if ( ( flags & EF_SKYDIVE ) && !( c->lastFlags & EF_SKYDIVE ) )
		c->bodyPitch = 20.0f;
	if ( cent->currentState.eFlags & EF_SWING )
	{	// a new web: the flag came on, or the anchor moved (chained without a gap)
		vec3_t a;
		CG_SwingAnchor( cent, a );
		if ( !( c->lastFlags & EF_SWING ) || DistanceSquared( a, c->webAnchor ) > 16.0f * 16.0f )
		{
			c->webTime = cg.time;
			VectorCopy( a, c->webAnchor );
			trap->S_StartSound( NULL, cent->currentState.number, CHAN_AUTO, chuteMedia.thwip );
		}
	}
	c->lastFlags = flags | ( cent->currentState.eFlags & EF_SWING );

	if ( flags & EF_CHUTE )
	{
		heading = hspeed > 60.0f ? RAD2DEG( atan2f( vel[1], vel[0] ) ) : c->yaw;
		yawRate = AngleNormalize180( heading - c->yaw ) / Q_max( 0.001f, cg.frametime * 0.001f );
		c->yaw = CG_ChuteApproachAngle( c->yaw, heading, 0.12f );
		c->bank = CG_ChuteApproach( c->bank, Com_Clamp( -40.0f, 40.0f, -yawRate * 0.45f ), 0.35f );
		// nose down when fast (W), up in the brakes (S)
		c->pitch = CG_ChuteApproach( c->pitch, Com_Clamp( -14.0f, 10.0f,
			( hspeed - ( bg_chute.glideSpeed ) ) * 0.04f ), 0.4f );
	}

	if ( flags & CHUTE_ANY )
	{
		if ( flags & EF_SKYDIVE )
			trap->S_AddLoopingSound( cent->currentState.number, cent->lerpOrigin, vec3_origin, chuteMedia.wind );
		else if ( flags & EF_CHUTE )
			trap->S_AddLoopingSound( cent->currentState.number, cent->lerpOrigin, vec3_origin, chuteMedia.flap );
	}
}

// The rider's body angles while dropping (called after BG_G2PlayerAngles). qtrue when legsAngles changed.
qboolean CG_ChutePose( centity_t *cent, vec3_t legsAngles )
{
	cgChute_t	*c = &cent->chute;
	int			flags = cent->currentState.eFlags & CHUTE_ANY;
	vec3_t		vel;

	CG_ChuteTrack( cent );
	if ( cent->currentState.eFlags & EF_SWING )
	{	// hanging along the rope (the body's up toward the anchor), facing the swing
		vec3_t a, u, fwd, right;
		float yaw, hs;

		CG_SwingAnchor( cent, a );
		CG_ChuteVelocity( cent, vel );
		VectorSubtract( a, cent->lerpOrigin, u );
		VectorNormalize( u );
		hs = sqrtf( vel[0] * vel[0] + vel[1] * vel[1] );
		yaw = hs > 80.0f ? RAD2DEG( atan2f( vel[1], vel[0] ) ) : cent->lerpAngles[YAW];
		VectorSet( fwd, cosf( DEG2RAD( yaw ) ), sinf( DEG2RAD( yaw ) ), 0.0f );
		VectorSet( right, fwd[1], -fwd[0], 0.0f );
		c->bodyPitch = CG_ChuteApproach( c->bodyPitch, RAD2DEG( atan2f( DotProduct( u, fwd ), Q_max( 0.05f, u[2] ) ) ), 0.08f );
		c->bodyRoll = CG_ChuteApproach( c->bodyRoll, RAD2DEG( atan2f( DotProduct( u, right ), Q_max( 0.05f, u[2] ) ) ), 0.08f );
		c->yaw = CG_ChuteApproachAngle( c->yaw, yaw, 0.1f );
		VectorSet( legsAngles, Com_Clamp( -70.0f, 70.0f, c->bodyPitch ), c->yaw, Com_Clamp( -60.0f, 60.0f, c->bodyRoll ) );
		return qtrue;
	}
	if ( !( flags & ( EF_SKYDIVE | EF_CHUTE ) ) )
	{
		c->bodyPitch = c->bodyRoll = 0.0f;
		c->yaw = cent->lerpAngles[YAW];
		return qfalse;
	}
	CG_ChuteVelocity( cent, vel );

	if ( flags & EF_SKYDIVE )
	{	// belly-down (pitch 80); head-down as the fall speeds up past belly terminal (a dive)
		float down = -vel[2];
		float dive = Com_Clamp( 0.0f, 1.0f, ( down - bg_chute.bellyTerminal ) /
			Q_max( 1.0f, bg_chute.diveTerminal - bg_chute.bellyTerminal ) );
		float target = down < 300.0f ? 35.0f : 80.0f + 70.0f * dive;	// still tipping over out of the ramp
		vec3_t right;
		float side;

		AngleVectors( cent->lerpAngles, NULL, right, NULL );
		side = ( vel[0] * right[0] + vel[1] * right[1] ) / Q_max( 1.0f, bg_chute.trackSpeed );
		c->bodyPitch = CG_ChuteApproach( c->bodyPitch, target, 0.35f );
		c->bodyRoll = CG_ChuteApproach( c->bodyRoll, Com_Clamp( -30.0f, 30.0f, side * 30.0f ), 0.3f );
		VectorSet( legsAngles, c->bodyPitch, cent->lerpAngles[YAW], c->bodyRoll );
	}
	else
	{	// hanging: face the flight direction, swing out a little in turns
		float sinceOpen = (float)( cg.time - c->openTime );
		float swing = 0.0f;

		if ( sinceOpen < 1500.0f )	// the opening shock swings the legs forward and back
			swing = 25.0f * expf( -sinceOpen / 450.0f ) * cosf( sinceOpen * 0.008f );
		c->bodyPitch = CG_ChuteApproach( c->bodyPitch, c->pitch * 0.6f + swing, 0.08f );
		c->bodyRoll = c->bank * 0.6f;
		VectorSet( legsAngles, c->bodyPitch, c->yaw, c->bodyRoll );
	}
	return qtrue;
}

static void CG_ChuteScaleAxis( vec3_t axis[3], float sx, float sy, float sz )
{
	VectorScale( axis[0], sx, axis[0] );
	VectorScale( axis[1], sy, axis[1] );
	VectorScale( axis[2], sz, axis[2] );
}

static float CG_ChuteEaseOutBack( float t )
{
	const float c1 = 1.9f, c3 = c1 + 1.0f;
	t -= 1.0f;
	return 1.0f + c3 * t * t * t + c1 * t * t;
}

// A skeleton bone's world position this frame (every humanoid model shares _humanoid's bone names).
static qboolean CG_ChuteBone( centity_t *cent, const char *bone, vec3_t out )
{
	mdxaBone_t	m;
	int			bolt;

	if ( !cent->ghoul2 || !trap->G2_HaveWeGhoul2Models( cent->ghoul2 ) )
		return qfalse;
	bolt = trap->G2API_AddBolt( cent->ghoul2, 0, bone );	// an existing bolt comes back as is
	if ( bolt < 0 )
		return qfalse;
	if ( !trap->G2API_GetBoltMatrix( cent->ghoul2, 0, bolt, &m, cent->turAngles, cent->lerpOrigin, cg.time,
		cgs.gameModels, cent->modelScale ) )
		return qfalse;
	BG_GiveMeVectorFromMatrix( &m, ORIGIN, out );
	return qtrue;
}

// The canopy and pack for one player. legsAxis is the body's final axis (with CG_ChutePose's angles).
void CG_ChuteAddPlayer( centity_t *cent, vec3_t legsAxis[3], int renderfx )
{
	cgChute_t	*c = &cent->chute;
	int			flags = cent->currentState.eFlags & CHUTE_ANY;
	refEntity_t	re;
	vec3_t		riser;
	qboolean	local = ( cent->currentState.number == cg.snap->ps.clientNum );

	CG_ChuteTrack( cent );

	if ( cent->currentState.eFlags & EF_SWING )
	{	// tactical braided steel grapple cable + anchor claw: right hand to the building anchor, fired over WEB_SHOOT_MS
		vec3_t hand, a, tip, cableDir, right, up;
		float t = Com_Clamp( 0.0f, 1.0f, (float)( cg.time - c->webTime ) / WEB_SHOOT_MS );
		qhandle_t cableSh = cgs.media.whiteShader ? cgs.media.whiteShader : chuteMedia.web;

		CG_SwingAnchor( cent, a );
		if ( !CG_ChuteBone( cent, "rhand", hand ) )
		{
			VectorCopy( cent->lerpOrigin, hand );
			hand[2] += 30.0f;
		}
		VectorSubtract( a, hand, cableDir );
		VectorMA( hand, t, cableDir, tip );

		// Bold dark gunmetal braided steel outer cable (clearly readable at 720p throughout full swing arc!)
		memset( &re, 0, sizeof( re ) );
		re.reType = RT_LINE;
		VectorCopy( hand, re.origin );
		VectorCopy( tip, re.oldorigin );
		re.radius = 2.15f;
		re.customShader = cableSh;
		re.shaderRGBA[0] = 28; re.shaderRGBA[1] = 32; re.shaderRGBA[2] = 40; re.shaderRGBA[3] = 255;
		re.renderfx = renderfx & ~RF_THIRD_PERSON;
		trap->R_AddRefEntityToScene( &re );

		// Bright brushed-steel glint highlight core along braided cable
		re.radius = 0.72f;
		re.shaderRGBA[0] = 185; re.shaderRGBA[1] = 198; re.shaderRGBA[2] = 215; re.shaderRGBA[3] = 255;
		trap->R_AddRefEntityToScene( &re );

		// Metallic 3-prong grapple claw head at anchor tip + steel-spark bite flash on latch!
		if ( VectorNormalize( cableDir ) > 0.001f )
		{
			int prong;
			int latchAge = cg.time - ( c->webTime + WEB_SHOOT_MS );
			PerpendicularVector( right, cableDir );
			CrossProduct( cableDir, right, up );
			for ( prong = 0; prong < 3; prong++ )
			{
				float ang = prong * ( 2.0f * M_PI / 3.0f );
				vec3_t prongEnd;
				VectorMA( tip, -14.5f, cableDir, prongEnd );
				VectorMA( prongEnd, cosf( ang ) * 10.5f, right, prongEnd );
				VectorMA( prongEnd, sinf( ang ) * 10.5f, up, prongEnd );
				memset( &re, 0, sizeof( re ) );
				re.reType = RT_LINE;
				VectorCopy( tip, re.origin );
				VectorCopy( prongEnd, re.oldorigin );
				re.radius = 2.25f;
				re.customShader = cableSh;
				re.shaderRGBA[0] = 96; re.shaderRGBA[1] = 104; re.shaderRGBA[2] = 118; re.shaderRGBA[3] = 255;
				re.renderfx = renderfx & ~RF_THIRD_PERSON;
				trap->R_AddRefEntityToScene( &re );
			}
			// Crisp steel impact spark burst at visible building anchor for 320ms on latch!
			if ( latchAge >= 0 && latchAge < 320 )
			{
				float sf = 1.0f - (float)latchAge / 320.0f;
				int sp;
				for ( sp = 0; sp < 6; sp++ )
				{
					float ang = sp * ( 2.0f * M_PI / 6.0f ) + 0.4f;
					vec3_t sparkEnd;
					float len = ( 14.0f + 28.0f * ( 1.0f - sf ) );
					VectorMA( tip, -len * 0.5f, cableDir, sparkEnd );
					VectorMA( sparkEnd, cosf( ang ) * len, right, sparkEnd );
					VectorMA( sparkEnd, sinf( ang ) * len, up, sparkEnd );
					memset( &re, 0, sizeof( re ) );
					re.reType = RT_LINE;
					VectorCopy( tip, re.origin );
					VectorCopy( sparkEnd, re.oldorigin );
					re.radius = 1.45f * sf;
					re.customShader = cableSh;
					re.shaderRGBA[0] = 255; re.shaderRGBA[1] = 222; re.shaderRGBA[2] = 135;
					re.shaderRGBA[3] = (byte)( 250.0f * sf );
					re.renderfx = renderfx & ~RF_THIRD_PERSON;
					trap->R_AddRefEntityToScene( &re );
				}
			}
		}
	}

	// rig pack on the back for the whole drop
	if ( chuteMedia.pack && ( flags & CHUTE_ANY ) )
	{
		vec3_t spine, neck, hips;

		memset( &re, 0, sizeof( re ) );
		re.hModel = chuteMedia.pack;
		if ( CG_ChuteBone( cent, "thoracic", spine ) && CG_ChuteBone( cent, "cervical", neck )
			&& CG_ChuteBone( cent, "lower_lumbar", hips ) )
		{	// on the upper back, upright along the spine as the pose bends it
			float s = cent->modelScale[2] > 0.0f ? cent->modelScale[2] : 1.0f;
			vec3_t up, fwd, left;

			VectorSubtract( neck, hips, up );
			VectorNormalize( up );
			VectorMA( legsAxis[0], -DotProduct( legsAxis[0], up ), up, fwd );
			VectorNormalize( fwd );
			CrossProduct( up, fwd, left );
			VectorCopy( fwd, re.axis[0] );
			VectorCopy( left, re.axis[1] );
			VectorCopy( up, re.axis[2] );
			VectorMA( spine, -7.0f * s, fwd, re.origin );	// behind the spine: the back, plus half the (slim) pack
			VectorMA( re.origin, 1.5f * s, up, re.origin );	// shoulder blades to mid back
			if ( s != 1.0f )
			{
				CG_ChuteScaleAxis( re.axis, s, s, s );
				re.nonNormalizedAxes = qtrue;
			}
		}
		else
		{	// no humanoid spine: a fixed spot on the body
			VectorCopy( cent->lerpOrigin, re.origin );
			VectorMA( re.origin, -8.0f * cent->modelScale[0], legsAxis[0], re.origin );
			VectorMA( re.origin, 22.0f * cent->modelScale[2], legsAxis[2], re.origin );
			AxisCopy( legsAxis, re.axis );
		}
		VectorCopy( re.origin, re.lightingOrigin );
		re.renderfx = renderfx;
		trap->R_AddRefEntityToScene( &re );
	}

	if ( !chuteMedia.canopy )
		return;

	if ( flags & EF_CHUTE )
	{
		float t = (float)( cg.time - c->openTime ) / CHUTE_OPEN_MS;
		float span, height, chord;

		// riser confluence: between the shoulders
		if ( CG_ChuteBone( cent, "cervical", riser ) )
		{	// the base of the neck: shoulder height, whatever the character's size
			VectorMA( riser, -3.0f, legsAxis[0], riser );
		}
		else
		{
			VectorCopy( cent->lerpOrigin, riser );
			VectorMA( riser, -3.0f, legsAxis[0], riser );
			VectorMA( riser, 31.0f, legsAxis[2], riser );
		}
		VectorSet( c->canopyAngles, c->pitch, c->yaw, c->bank * 0.75f );
		VectorCopy( riser, c->canopyOrigin );

		if ( t < 1.0f )
		{	// lines stretch out first, then the cells fill and the wing spreads (with a little overshoot)
			float lines = Com_Clamp( 0.0f, 1.0f, t / 0.3f );
			float fill = Com_Clamp( 0.0f, 1.0f, ( t - 0.15f ) / 0.85f );
			height = 0.25f + 0.75f * lines;
			span = 0.06f + 0.94f * CG_ChuteEaseOutBack( fill );
			chord = 0.4f + 0.6f * Com_Clamp( 0.0f, 1.0f, fill * 1.5f );
		}
		else
		{	// breathing: the cells flex a little in the airflow
			float b = sinf( cg.time * 0.0047f + cent->currentState.number ) * 0.012f;
			span = 1.0f + b;
			height = 1.0f - b * 0.5f;
			chord = 1.0f;
		}

		memset( &re, 0, sizeof( re ) );
		re.hModel = chuteMedia.canopy;
		VectorCopy( riser, re.origin );
		AnglesToAxis( c->canopyAngles, re.axis );
		CG_ChuteScaleAxis( re.axis, chord, span, height );
		re.nonNormalizedAxes = qtrue;
		VectorCopy( riser, re.lightingOrigin );
		re.lightingOrigin[2] += 180.0f;
		re.renderfx = renderfx & ~RF_THIRD_PERSON;	// seen overhead in first person too
		trap->R_AddRefEntityToScene( &re );
		return;
	}

	if ( c->stowTime && cg.time - c->stowTime < CHUTE_STOW_MS )
	{	// collapsing: overflies the rider a little, folds forward and settles
		float p = (float)( cg.time - c->stowTime ) / CHUTE_STOW_MS;
		float glide = ( 1.0f - expf( -p * 3.0f ) ) / 3.0f * ( CHUTE_STOW_MS * 0.001f );
		vec3_t ang, org;

		VectorMA( c->stowOrigin, glide, c->stowVel, org );
		org[2] -= 170.0f * p * p;	// the wing drops as it empties
		VectorCopy( c->stowAngles, ang );
		ang[PITCH] += 95.0f * ( 1.0f - ( 1.0f - p ) * ( 1.0f - p ) );
		ang[ROLL] *= ( 1.0f - p );

		memset( &re, 0, sizeof( re ) );
		re.hModel = chuteMedia.canopy;
		VectorCopy( org, re.origin );
		AnglesToAxis( ang, re.axis );
		CG_ChuteScaleAxis( re.axis, 1.0f - 0.3f * p, 1.0f - 0.25f * p, Q_max( 0.08f, 1.0f - 0.9f * p ) );
		re.nonNormalizedAxes = qtrue;
		VectorCopy( org, re.lightingOrigin );
		re.lightingOrigin[2] += 60.0f;
		re.renderfx = renderfx & ~RF_THIRD_PERSON;
		trap->R_AddRefEntityToScene( &re );
	}
	else
	{
		c->stowTime = 0;
	}
	(void)local;
}

// The airship, every frame. At the predicted player's command time when they ride it (no slip against the deck).
void CG_AddAirship( void )
{
	refEntity_t	re;
	vec3_t		org, vel, ang, fwd, right, up, groundLight;
	float		yaw;
	int			t = cg.time, i;
	static const float props[4][3] = {
		{ 260.0f, 470.0f, -40.0f }, { 260.0f, -470.0f, -40.0f },
		{ -420.0f, 470.0f, -40.0f }, { -420.0f, -470.0f, -40.0f },
	};

	if ( cg_chuteDebug.integer > 0 )
	{	// evidence for scripted drops: the local player's drop state
		static int next;
		const playerState_t *ps = &cg.predictedPlayerState;
		if ( cg.time >= next || next - cg.time > cg_chuteDebug.integer )
		{
			next = cg.time + cg_chuteDebug.integer;
			Com_Printf( "chute t %d flags %s%s%s%s org %.0f %.0f %.0f vel %.0f %.0f %.0f ground %d legs %d web %.0f %.0f %.0f\n",
				cg.time, ( ps->eFlags & EF_SKYDIVE ) ? "S" : "-", ( ps->eFlags & EF_CHUTE ) ? "C" : "-",
				( ps->eFlags & EF_AIRSHIP ) ? "A" : "-",
				( ps->eFlags & EF_SWING ) ? "W" : ( ps->eFlags & EF_SWUNG ) ? "w" : "-", ps->origin[0], ps->origin[1],
				ps->origin[2], ps->velocity[0], ps->velocity[1], ps->velocity[2], ps->groundEntityNum != ENTITYNUM_NONE,
				ps->legsAnim, ps->lastHitLoc[0], ps->lastHitLoc[1], ps->lastHitLoc[2] );
		}
	}
	CG_AddDestroyer();
	if ( !bg_airship.active || !chuteMedia.ship )
		return;
	if ( cg.predictedPlayerState.eFlags & EF_AIRSHIP )
		t = cg.predictedPlayerState.commandTime;
	if ( !BG_AirshipPose( t, org, vel, &yaw ) )
		return;

	{	// light the ship as the ground under it is lit (high up it is above the light grid: a flat blue ambient)
		static int nextTrace;
		static vec3_t lightAt;
		if ( cg.time >= nextTrace || nextTrace - cg.time > 1000 )
		{
			trace_t tr;
			vec3_t end;
			VectorCopy( org, end );
			end[2] -= 40000.0f;
			CG_Trace( &tr, org, NULL, NULL, end, ENTITYNUM_NONE, MASK_SOLID );
			VectorCopy( tr.endpos, lightAt );
			lightAt[2] += 300.0f;
			nextTrace = cg.time + 1000;
		}
		VectorCopy( lightAt, groundLight );
	}

	// a slow bank into the circle and a little sway
	VectorSet( ang, sinf( t * 0.00031f ) * 1.2f, yaw, -6.0f + sinf( t * 0.00047f ) * 1.5f );

	memset( &re, 0, sizeof( re ) );
	re.hModel = chuteMedia.ship;
	VectorCopy( org, re.origin );
	AnglesToAxis( ang, re.axis );
	CG_ChuteScaleAxis( re.axis, 4.0f, 4.0f, 4.0f );	// stored at 1/4 scale (MD3's +-512 u range)
	re.nonNormalizedAxes = qtrue;
	VectorCopy( groundLight, re.lightingOrigin );
	re.renderfx = RF_NOSHADOW | RF_LIGHTING_ORIGIN;
	trap->R_AddRefEntityToScene( &re );

	AngleVectors( ang, fwd, right, up );
	if ( chuteMedia.prop )
	{
		for ( i = 0; i < 4; i++ )
		{
			vec3_t pang;

			memset( &re, 0, sizeof( re ) );
			re.hModel = chuteMedia.prop;
			VectorMA( org, props[i][0], fwd, re.origin );
			VectorMA( re.origin, -props[i][1], right, re.origin );
			VectorMA( re.origin, props[i][2], up, re.origin );
			VectorCopy( ang, pang );
			pang[ROLL] += (float)( ( t * ( i & 1 ? 1 : -1 ) ) % 3600 ) * 0.9f;	// ~4.5 turns a second
			AnglesToAxis( pang, re.axis );
			VectorCopy( groundLight, re.lightingOrigin );
			re.renderfx = RF_NOSHADOW | RF_LIGHTING_ORIGIN;
			trap->R_AddRefEntityToScene( &re );
		}
	}
	trap->S_AddLoopingSound( ENTITYNUM_WORLD, org, vel, chuteMedia.engines );
}

// The third-person range while dropping; eases back afterwards.
float CG_ChuteCamRange( float range )
{
	static float blend;
	float target = ( cg.predictedPlayerState.eFlags & ( CHUTE_ANY | SWING_ANY ) ) ? 1.0f : 0.0f;
	float want = cg_chuteCamRange.value;

	if ( !( cg.predictedPlayerState.eFlags & CHUTE_ANY ) )
		want *= 1.15f;	// swinging: wide enough to keep both player and visible building anchor in camera view!
	else if ( cg.predictedPlayerState.eFlags & EF_AIRSHIP )
		want *= 1.6f;
	else if ( cg.predictedPlayerState.eFlags & EF_CHUTE )
		want *= 1.4f;	// rider and wing in frame
	blend = CG_ChuteApproach( blend, target, target > blend ? 0.4f : 0.8f );
	if ( want < range )
		return range;
	return range + ( want - range ) * blend;
}

// Raise the third-person target under the canopy or grapple anchor so both rider and pivot stay in frame.
float CG_ChuteCamLift( void )
{
	static float lift;
	float target = ( cg.predictedPlayerState.eFlags & EF_CHUTE ) ? 60.0f
		: ( cg.predictedPlayerState.eFlags & EF_SWING ) ? 26.0f : 0.0f;

	lift = CG_ChuteApproach( lift, target, 0.5f );
	return lift;
}

qboolean CG_ChuteForceThirdPerson( void )
{
	return ( cg_chuteThirdPerson.integer && ( cg.predictedPlayerState.eFlags & ( CHUTE_ANY | SWING_ANY ) ) ) ? qtrue : qfalse;
}
