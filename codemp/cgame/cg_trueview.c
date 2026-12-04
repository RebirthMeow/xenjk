/*
===========================================================================
cg_trueview.c -- true first person (cg_trueView)

In first person (cg_thirdPerson 0) the player's own Ghoul2 body is drawn, so looking down shows the body, legs and the
weapon in hand, and the camera sits at the model's eyes:

- the body is added with RF_TRUE_VIEW instead of RF_THIRD_PERSON. The renderer draws it whole in shadow, mirror and
  portal views; in the eye's own view the head (the skeleton's "cranium" bone and every bone under it) and the hair
  chains collapse to the top of the neck, and surfaces skinned only to them are left out (rd-vulkan tr_ghoul2.cpp);
- the camera: the midpoint of the "leye" and "reye" bones (else the "cranium" bone raised by EYE_ABOVE_CRANIUM),
  taken as an offset from the body's origin in the body's own yaw, eased by cg_trueViewSmooth ms so the animation's
  bob does not shake the view, placed on this frame's predicted origin with the stock step smoothing and kick, then
  cg_trueViewForward units along the view and, looking down, up to cg_trueViewLean units out over the chest; a box trace from the stock eye keeps it out of walls;
- cg_trueView 1 shows the weapon in the body's hand and no view model; 2 keeps the view model for guns (the bolt-on
  weapon is left out of the eye's view), the saber and melee stay in hand;
- rd-vulkan only (cl_renderer): no other renderer collapses the head, so under them the stock first person stays;
- cg_trueViewDebug 1 prints each frame's raw and eased eye offset (TVEYE lines);
- looking down, the own body keeps only cg_trueViewSpine of the stock spine bend (cg_players.c, bg_spinePitchDownScale):
  stock bows from the hips and carries the eyes out past the chest, so the chest would never be in view;
- a tumbling body (flip, roll, cartwheel, knockdown: the line from its pelvis to its eyes more than cg_trueViewTumble
  degrees from upright) is not drawn in the eye's view, the camera at the stock eye point; it eases back after;
- the saber and melee no longer force the third-person camera while cg_trueView is on (cg_view.c); vehicles, emplaced
  guns, knockdowns, grapples, zoom, spectating, following and death still leave it to the stock views. A camera that
  replaces the view after CG_CalcViewValues (director, kill cam, bench, EVA) turns it off for that frame.

The angles stay the player's view angles: only the position follows the body.
===========================================================================
*/
#include "cg_local.h"

#define EYE_ABOVE_CRANIUM	5.0f	// skeletons without eye bones: the cranium joint is the top of the neck
#define TRUEVIEW_SNAP_DIST	48.0f	// an eye offset this far from the eased one (a teleport, a new model) is taken at once
#define TRUEVIEW_CAM_SIZE	3.0f	// the camera's box against walls (below r_znear's 4)
#define TRUEVIEW_TUMBLE_HYST	10.0f	// degrees below cg_trueViewTumble the body must come back to before it shows again
#define TRUEVIEW_TUMBLE_EASE_MS	200.0f	// the camera's way back from the stock eye point to the eyes after a tumble

static struct {
	vec3_t		localEye;		// eased eye offset from the body's origin, in the body's yaw (forward, left, up)
	int			lastTime;		// cg.time of the last eased frame, 0 when the next one starts over
	qboolean	valid;
	vec3_t		vieworg;		// where CG_TrueView_Camera put the camera
	int			placedFrame;	// cg.clientFrame it did so
	qboolean	tumbling;		// the body is flipping, rolling or down (its pelvis-to-eye line far from upright)
	float		toStock;		// 0..1: how far the camera has eased from the eyes to the stock eye point
} tv;

/*
CG_TrueView_On: the cvar asks for it and the stock decision is first person. The view-forcing rules in
CG_DrawActiveFrame read it before they decide, so it only looks at the cvars.
*/
qboolean CG_TrueView_On( void )
{
	static int checkedFrame = -1;
	static qboolean vulkan;
	if ( checkedFrame != cg.clientFrame )
	{ // only rd-vulkan hides the head in the eye's view (RF_TRUE_VIEW); another renderer would draw it around the camera
		char renderer[MAX_CVAR_VALUE_STRING];
		trap->Cvar_VariableStringBuffer( "cl_renderer", renderer, sizeof( renderer ) );
		vulkan = Q_stristr( renderer, "vulkan" ) ? qtrue : qfalse;
		checkedFrame = cg.clientFrame;
	}
	return ( cg_trueView.integer > 0 && cg_thirdPerson.integer == 0 && vulkan ) ? qtrue : qfalse;
}

/*
CG_TrueView_Off: this frame cannot look from the body's eyes. The saber and melee were left in first person for it
(cg_view.c); without it they take the stock third-person camera again, which the stock first person cannot replace
(it would draw the body around the camera)
*/
static void CG_TrueView_Off( void )
{
	const playerState_t *ps = &cg.predictedPlayerState;
	tv.valid = qfalse;
	cg.trueView = qfalse;
	cg.trueViewWorldWeapon = qfalse;
	if ( ( ps->weapon == WP_SABER || ps->weapon == WP_MELEE ) && cg.snap && cg.snap->ps.stats[STAT_HEALTH] > 0
		&& !ps->zoomMode && ps->pm_type != PM_SPECTATOR && cg.snap->ps.persistant[PERS_TEAM] != TEAM_SPECTATOR
		&& cg_thirdPerson.integer >= 0 )
		cg.renderingThirdPerson = qtrue;
}

/*
CG_TrueView_Decide: after the first/third-person decision, before CG_CalcViewValues. Sets cg.trueView and
cg.trueViewWorldWeapon for this frame.
*/
void CG_TrueView_Decide( void )
{
	const playerState_t *ps = &cg.predictedPlayerState;
	const centity_t *cent;

	cg.trueView = qfalse;
	cg.trueViewWorldWeapon = qfalse;

	if ( !CG_TrueView_On() || cg.renderingThirdPerson || !cg.snap || cg.hyperspace )
	{
		tv.valid = qfalse;
		return;
	}
	if ( cg.snap->ps.stats[STAT_HEALTH] <= 0 )
	{
		tv.valid = qfalse;
		return;
	}
	if ( ps->pm_type == PM_SPECTATOR || ps->pm_type == PM_INTERMISSION
		|| ps->pm_type == PM_DEAD || cg.snap->ps.persistant[PERS_TEAM] == TEAM_SPECTATOR
		|| ( cg.snap->ps.pm_flags & PMF_FOLLOW ) || ps->zoomMode || ps->m_iVehicleNum
		|| ( ps->weapon == WP_EMPLACED_GUN && ps->emplacedIndex ) )
	{
		CG_TrueView_Off();
		return;
	}
	cent = &cg_entities[ps->clientNum];
	if ( !cent->ghoul2 || !trap->G2_HaveWeGhoul2Models( cent->ghoul2 )
		|| ( ( trap->G2API_AddBolt( cent->ghoul2, 0, "leye" ) < 0 || trap->G2API_AddBolt( cent->ghoul2, 0, "reye" ) < 0 )
			&& trap->G2API_AddBolt( cent->ghoul2, 0, "cranium" ) < 0 ) )
	{
		CG_TrueView_Off();
		return;
	}

	cg.trueView = qtrue;
	cg.trueViewWorldWeapon = ( cg_trueView.integer != 2 || ps->weapon == WP_SABER || ps->weapon == WP_MELEE
		|| ps->weapon == WP_NONE ) ? qtrue : qfalse;
}

// the body's eye point this frame, as an offset from its origin in its own yaw, and how far (degrees) the line from
// its pelvis to the eyes leans from upright; qfalse when the model has no eye
static qboolean CG_TrueView_LocalEye( centity_t *cent, vec3_t local, float *tilt )
{
	mdxaBone_t	m;
	vec3_t		eye, p, delta, fwd, right;
	int			boltL, boltR, boltC;
	vec3_t		yawOnly;

	boltL = trap->G2API_AddBolt( cent->ghoul2, 0, "leye" );
	boltR = trap->G2API_AddBolt( cent->ghoul2, 0, "reye" );
	if ( boltL >= 0 && boltR >= 0 )
	{
		trap->G2API_GetBoltMatrix( cent->ghoul2, 0, boltL, &m, cent->turAngles, cent->lerpOrigin, cg.time, cgs.gameModels, cent->modelScale );
		BG_GiveMeVectorFromMatrix( &m, ORIGIN, eye );
		trap->G2API_GetBoltMatrix( cent->ghoul2, 0, boltR, &m, cent->turAngles, cent->lerpOrigin, cg.time, cgs.gameModels, cent->modelScale );
		BG_GiveMeVectorFromMatrix( &m, ORIGIN, p );
		VectorAdd( eye, p, eye );
		VectorScale( eye, 0.5f, eye );
	}
	else
	{
		boltC = trap->G2API_AddBolt( cent->ghoul2, 0, "cranium" );
		if ( boltC < 0 )
			return qfalse;
		trap->G2API_GetBoltMatrix( cent->ghoul2, 0, boltC, &m, cent->turAngles, cent->lerpOrigin, cg.time, cgs.gameModels, cent->modelScale );
		BG_GiveMeVectorFromMatrix( &m, ORIGIN, eye );
		eye[2] += EYE_ABOVE_CRANIUM * ( cent->modelScale[2] > 0.0f ? cent->modelScale[2] : 1.0f );
	}

	*tilt = 0.0f;
	boltC = trap->G2API_AddBolt( cent->ghoul2, 0, "pelvis" );
	if ( boltC >= 0 )
	{
		trap->G2API_GetBoltMatrix( cent->ghoul2, 0, boltC, &m, cent->turAngles, cent->lerpOrigin, cg.time, cgs.gameModels, cent->modelScale );
		BG_GiveMeVectorFromMatrix( &m, ORIGIN, p );
		VectorSubtract( eye, p, delta );
		if ( VectorNormalize( delta ) > 0.001f )
			*tilt = RAD2DEG( acosf( Com_Clamp( -1.0f, 1.0f, delta[2] ) ) );
	}

	VectorSubtract( eye, cent->lerpOrigin, delta );
	VectorSet( yawOnly, 0.0f, cent->turAngles[YAW], 0.0f );
	AngleVectors( yawOnly, fwd, right, NULL );
	local[0] = DotProduct( delta, fwd );
	local[1] = -DotProduct( delta, right );
	local[2] = delta[2];
	return qtrue;
}

/*
CG_TrueView_Camera: in CG_CalcViewValues after CG_OffsetFirstPersonView, which has set the angles (kicks, damage,
bob) and the stock eye. Moves cg.refdef.vieworg to the body's eyes.
*/
void CG_TrueView_Camera( void )
{
	const playerState_t *ps = &cg.predictedPlayerState;
	centity_t	*cent = &cg_entities[ps->clientNum];
	vec3_t		local, yawOnly, fwd, right, viewFwd, eye, stock, stockEye;
	float		tilt;
	trace_t		tr;
	vec3_t		mins = { -TRUEVIEW_CAM_SIZE, -TRUEVIEW_CAM_SIZE, -TRUEVIEW_CAM_SIZE };
	vec3_t		maxs = { TRUEVIEW_CAM_SIZE, TRUEVIEW_CAM_SIZE, TRUEVIEW_CAM_SIZE };
	int			timeDelta;

	cg.trueViewHideBody = qfalse;
	VectorCopy( cg.refdef.vieworg, stockEye );	// the stock first-person eye CG_OffsetFirstPersonView placed
	if ( !cg.trueView || !CG_TrueView_LocalEye( cent, local, &tilt ) )
	{
		cg.trueView = qfalse;
		cg.trueViewWorldWeapon = qfalse;
		tv.valid = qfalse;
		return;
	}

	// ease the offset in the body's frame: the walk's bob and the blend between animations, not the movement
	if ( !tv.valid || Distance( local, tv.localEye ) > TRUEVIEW_SNAP_DIST || cg.time < tv.lastTime || cg_trueViewSmooth.value <= 0.0f )
	{
		VectorCopy( local, tv.localEye );
	}
	else
	{
		const float dt = (float)( cg.time - tv.lastTime );
		const float k = 1.0f - expf( -dt / cg_trueViewSmooth.value );
		tv.localEye[0] += ( local[0] - tv.localEye[0] ) * k;
		tv.localEye[1] += ( local[1] - tv.localEye[1] ) * k;
		tv.localEye[2] += ( local[2] - tv.localEye[2] ) * k;
	}
	// flips, rolls, cartwheels and knockdowns turn the body around an upright camera, which then passes through it:
	// while the body tumbles it is not drawn in the eye's view and the camera eases to the stock eye point and back
	{
		const float dt = tv.valid && cg.time > tv.lastTime ? (float)( cg.time - tv.lastTime ) : 0.0f;
		if ( !tv.valid )
		{
			tv.tumbling = qfalse;
			tv.toStock = 0.0f;
		}
		if ( cg_trueViewTumble.value <= 0.0f )
			tv.tumbling = qfalse;
		else if ( tilt > cg_trueViewTumble.value )
			tv.tumbling = qtrue;
		else if ( tilt < cg_trueViewTumble.value - TRUEVIEW_TUMBLE_HYST )
			tv.tumbling = qfalse;
		if ( tv.tumbling )
			tv.toStock = 1.0f;	// at once: the body is already hidden this frame
		else if ( tv.toStock > 0.0f )
			tv.toStock = Com_Clamp( 0.0f, 1.0f, tv.toStock - dt / TRUEVIEW_TUMBLE_EASE_MS );
		cg.trueViewHideBody = tv.toStock > 0.0f ? qtrue : qfalse;
	}
	tv.valid = qtrue;
	tv.lastTime = cg.time;
	if ( cg_trueViewDebug.integer )
		trap->Print( "TVEYE %d raw %.2f %.2f %.2f eased %.2f %.2f %.2f tilt %.1f stock %.2f\n", cg.time, local[0], local[1],
			local[2], tv.localEye[0], tv.localEye[1], tv.localEye[2], tilt, tv.toStock );

	// back into the world on this frame's predicted origin, in the yaw the body was drawn with
	VectorSet( yawOnly, 0.0f, cent->turAngles[YAW], 0.0f );
	AngleVectors( yawOnly, fwd, right, NULL );
	VectorCopy( ps->origin, eye );
	VectorMA( eye, tv.localEye[0], fwd, eye );
	VectorMA( eye, -tv.localEye[1], right, eye );
	eye[2] += tv.localEye[2];

	// stair smoothing and weapon kick as the stock first-person view has them (its bob and duck come from the body)
	timeDelta = cg.time - cg.stepTime;
	if ( timeDelta < STEP_TIME )
		eye[2] -= cg.stepChange * ( STEP_TIME - timeDelta ) / STEP_TIME;
	VectorAdd( eye, cg.kick_origin, eye );

	// a little ahead along the view: the neck's collapsed head sits just behind the eyes; looking down, further out
	// over the chest as a head bends forward, so the shoulders stay out of the near plane
	AngleVectors( cg.refdef.viewangles, viewFwd, NULL, NULL );
	VectorMA( eye, cg_trueViewForward.value, viewFwd, eye );
	{
		const float down = sinf( DEG2RAD( AngleNormalize180( cg.refdef.viewangles[PITCH] ) ) );
		vec3_t flatAngles, flat;
		VectorSet( flatAngles, 0.0f, cg.refdef.viewangles[YAW], 0.0f );
		AngleVectors( flatAngles, flat, NULL, NULL );
		if ( down > 0.0f )
			VectorMA( eye, cg_trueViewLean.value * down, flat, eye );
	}

	// back from a tumble: from the stock eye point to the eyes, while the body stays hidden
	if ( tv.toStock > 0.0f )
	{
		const float f = tv.toStock * tv.toStock * ( 3.0f - 2.0f * tv.toStock );
		eye[0] += ( stockEye[0] - eye[0] ) * f;
		eye[1] += ( stockEye[1] - eye[1] ) * f;
		eye[2] += ( stockEye[2] - eye[2] ) * f;
	}

	// never through a wall: from the stock eye, which the player's box keeps clear
	VectorCopy( ps->origin, stock );
	stock[2] += ps->viewheight;
	CG_Trace( &tr, stock, mins, maxs, eye, ps->clientNum, MASK_SOLID );
	if ( tr.startsolid || tr.allsolid )
		VectorCopy( stock, eye );
	else
		VectorCopy( tr.endpos, eye );

	VectorCopy( eye, cg.refdef.vieworg );
	VectorCopy( eye, tv.vieworg );
	tv.placedFrame = cg.clientFrame;
}

/*
CG_TrueView_AfterCameras: after the cameras that may replace the view (EVA, bench, director, kill cam). When one of
them moved it, this frame is not the body's eyes: the body is drawn as stock first person leaves it.
*/
void CG_TrueView_AfterCameras( void )
{
	if ( cg.trueView && ( tv.placedFrame != cg.clientFrame || !VectorCompare( cg.refdef.vieworg, tv.vieworg ) ) )
	{
		cg.trueView = qfalse;
		cg.trueViewWorldWeapon = qfalse;
		tv.valid = qfalse;
	}
}
