/*
===========================================================================
cg_blademode.c -- MGR-style Blade Mode (client side)

Controls:
  +blademode / -blademode    hold to enter slow-mo Blade Mode & aim cut plane
  blademode                  toggle Blade Mode on/off
  blademode_angle <deg>      set exact cut plane roll angle (-180..180)
  blademode_roll <delta>     nudge cut plane roll angle
  blademode_cut [deg]        execute a cut immediately along current/given plane

While in Blade Mode:
  - Mouse aims the 3D cut plane through targets
  - A / D (strafe) smoothly rotates the cut plane roll angle
  - Alt-Attack cycles quick angle presets (0, +35, 90, -35 deg)
  - Attack slices along the exact aimed 3D plane

Visuals & Physics:
  - Smooth over-the-shoulder tactical camera & cool cyan-blue HUD tint + reticle
  - Translucent 3D glowing world-space blade plane guide
  - On EV_BLADEMODE_SLICE: duplicates victim's Ghoul2 skeleton frozen at the
    exact cut pose into two real rigid-body halves with complementary
    RF_SLICE_PLANE clip planes, incandescent seared edges that cool over time,
    MGR dramatic slide pause, 3D gravity/tumble/floor bounce, slash flash, and
    heavy blood spray.
===========================================================================
*/
#include "cg_local.h"
#include "ghoul2/G2.h"
#include "game/bg_blademode.h"
#include "game/bg_kaiju.h"

#define BM_MAX_FLASHES	8

typedef struct bmCachedRef_s {
	refEntity_t		ref;
	int				cgTime;
	qboolean		valid;
} bmCachedRef_t;

typedef struct bmHalf_s {
	qboolean		active;
	qboolean		isUpper;
	qboolean		isVerticalSplit;
	qboolean		suspended;		// hovering/drifting in mid-air while Blade Mode is held for multi-slicing
	qboolean		onGround;
	qboolean		pooled;
	qboolean		isMecha;
	int				victimNum;
	int				sliceGen;		// event counter so a single cut never re-slices its own freshly spawned children
	int				spawnRealMs;
	int				lastRealMs;
	void			*ghoul2;
	refEntity_t		baseRef;		// exact cached refEntity_t at slice time
	vec3_t			origin;
	vec3_t			vel;
	matrix3_t		rot;			// rigid rotation applied on top of baseRef.axis
	vec3_t			spinAxis;		// world-space tumble axis
	float			spinSpeed;		// rad/s
	float			totalSpin;		// accumulated rotation angle (rad)
	vec3_t			cutNormal;		// latest world cut normal
	vec3_t			cutTangent;		// latest world swipe direction
	vec3_t			woundOffset;	// latest wound offset from initial origin (rotated by h->rot)
	vec3_t			centroidOffset;	// approximate remaining-chunk center offset from origin (rotated by h->rot)
	float			chunkRadius;	// approximate remaining-chunk radius (shrinks per multi-slice)
	int				nextBleedRealMs;
	float			planes[MAX_SLICE_PLANES * 4]; // up to 6 posed model-space clip planes (nx,ny,nz,dist)
	int				planeCount;
	float			searWidth;
	float			scaleMult;
	float			floorZ;			// world floor height beneath victim at slice time
} bmHalf_t;

typedef struct bmFlash_s {
	qboolean		active;
	int				spawnRealMs;
	int				durationMs;
	vec3_t			origin;
	vec3_t			normal;
	vec3_t			tangent;
	vec3_t			forward;
	float			scale;
} bmFlash_t;

typedef struct bmClient_s {
	qboolean		active;
	float			blend;			// 0..1 smooth camera/HUD blend
	float			rollDeg;		// cut plane roll angle in degrees
	float			sentRollDeg;	// last roll angle synced to server for demo playback
	int				lastRealMs;
	int				lastCutRealMs;
	int				enterCgTime;	// when bm_enter was sent: a server that refused it (out of the EVA) clears it
	int				demoSlowUntilMs;
	qboolean		demoDrivingScale;
	float			demoCurrentScale;
	qboolean		prevAttack;
	qboolean		prevAltAttack;
	int				presetIdx;
	int				sliceGenCounter;
	qboolean		targetInRange;

	int				hiddenUntilCgTime[MAX_GENTITIES];
	bmCachedRef_t	cached[MAX_GENTITIES];
	bmHalf_t		halves[BLADEMODE_MAX_HALVES];
	bmFlash_t		flashes[BM_MAX_FLASHES];

	qhandle_t		guideShader;
	qhandle_t		flashShader;
	sfxHandle_t		enterSfx;
	sfxHandle_t		exitSfx;
	sfxHandle_t		slashSfx;
} bmClient_t;

static bmClient_t bm;

static const float bmPresets[4] = { 0.0f, 35.0f, 90.0f, -35.0f };

static int BM_NowMs( void ) {
	// During demo playback / video export, drive all animations & physics from the deterministic game clock
	return cg.demoPlayback ? cg.time : trap->Milliseconds();
}

static void BM_SyncRollToServer( qboolean force ) {
	if ( cg.demoPlayback ) {
		return;
	}
	if ( force || fabsf( AngleSubtract( bm.rollDeg, bm.sentRollDeg ) ) >= 0.8f ) {
		bm.sentRollDeg = bm.rollDeg;
		trap->SendClientCommand( va( "bm_angle %.1f", bm.rollDeg ) );
	}
}

static void BM_AxisRotateAroundUnit( const vec3_t axis, float angleRad, matrix3_t out ) {
	float c = cosf( angleRad );
	float s = sinf( angleRad );
	float t = 1.0f - c;
	float x = axis[0], y = axis[1], z = axis[2];

	out[0][0] = t * x * x + c;     out[0][1] = t * x * y + s * z; out[0][2] = t * x * z - s * y;
	out[1][0] = t * x * y - s * z; out[1][1] = t * y * y + c;     out[1][2] = t * y * z + s * x;
	out[2][0] = t * x * z + s * y; out[2][1] = t * y * z - s * x; out[2][2] = t * z * z + c;
}

static void BM_Mat3Mul( const matrix3_t a, const matrix3_t b, matrix3_t out ) {
	// out[col][row] style matches OpenJK MatrixMultiply(b, a, out) where rows are basis vectors
	int i, j;
	matrix3_t tmp;
	for ( i = 0; i < 3; i++ ) {
		for ( j = 0; j < 3; j++ ) {
			tmp[i][j] = b[i][0] * a[0][j] + b[i][1] * a[1][j] + b[i][2] * a[2][j];
		}
	}
	AxisCopy( tmp, out );
}

static void BM_FreezeGhoul2( void *ghoul2 ) {
	static const char *const bones[] = { "model_root", "lower_lumbar", "upper_lumbar", "Motion", NULL };
	int i;

	if ( !ghoul2 ) {
		return;
	}
	for ( i = 0; bones[i]; i++ ) {
		float curFrame = 0.0f, animSpeed = 0.0f;
		int startFrame = 0, endFrame = 0, flags = 0;
		if ( trap->G2API_GetBoneAnim( ghoul2, bones[i], cg.time, &curFrame, &startFrame, &endFrame, &flags, &animSpeed, cgs.gameModels, 0 ) ) {
			int f = (int)( curFrame + 0.5f );
			trap->G2API_SetBoneAnim( ghoul2, 0, bones[i], f, f, BONE_ANIM_OVERRIDE_FREEZE, 0.0f, cg.time, (float)f, -1 );
		}
	}
}

static void BM_FreeHalf( bmHalf_t *h ) {
	if ( h->ghoul2 ) {
		trap->G2API_CleanGhoul2Models( &h->ghoul2 );
		h->ghoul2 = NULL;
	}
	h->active = qfalse;
}

void CG_BladeMode_Init( void ) {
	memset( &bm, 0, sizeof( bm ) );
	bm.rollDeg = 25.0f;
	bm.guideShader = trap->R_RegisterShader( "gfx/effects/sabers/blue_glow" );
	if ( !bm.guideShader ) {
		bm.guideShader = cgs.media.whiteShader;
	}
	bm.flashShader = trap->R_RegisterShader( "gfx/effects/sabers/blue_line" );
	if ( !bm.flashShader ) {
		bm.flashShader = cgs.media.whiteShader;
	}
	bm.enterSfx = trap->S_RegisterSound( "sound/xenjk/chute/bm_enter.wav" );
	if ( !bm.enterSfx ) {
		bm.enterSfx = trap->S_RegisterSound( "sound/weapons/force/speed.wav" );
	}
	bm.exitSfx = trap->S_RegisterSound( "sound/xenjk/chute/bm_exit.wav" );
	bm.slashSfx = trap->S_RegisterSound( "sound/weapons/saber/saberhit1.wav" );
}

void CG_BladeMode_Shutdown( void ) {
	int i;
	for ( i = 0; i < BLADEMODE_MAX_HALVES; i++ ) {
		BM_FreeHalf( &bm.halves[i] );
	}
	if ( bm.active ) {
		bm.active = qfalse;
		if ( !cg.demoPlayback ) {
			trap->SendClientCommand( "bm_exit" );
		}
	}
	if ( bm.demoDrivingScale ) {
		trap->Cvar_Set( "timescale", "1" );
		bm.demoDrivingScale = qfalse;
	}
}

void CG_BladeMode_CachePlayerRef( int entityNum, const refEntity_t *re ) {
	if ( entityNum < 0 || entityNum >= MAX_GENTITIES || !re ) {
		return;
	}
	bm.cached[entityNum].ref = *re;
	bm.cached[entityNum].cgTime = cg.time;
	bm.cached[entityNum].valid = qtrue;
}

qboolean CG_BladeMode_HidesBody( const centity_t *cent ) {
	int num;
	if ( !cent ) {
		return qfalse;
	}
	num = cent->currentState.number;
	if ( num < 0 || num >= MAX_GENTITIES ) {
		return qfalse;
	}
	if ( bm.hiddenUntilCgTime[num] <= cg.time ) {
		return qfalse;
	}
	// If this client respawned alive, stop hiding immediately
	if ( cent->currentState.eType == ET_PLAYER && !( cent->currentState.eFlags & EF_DEAD ) && cent->currentState.health > 0 ) {
		bm.hiddenUntilCgTime[num] = 0;
		return qfalse;
	}
	return qtrue;
}

static void BM_ComputeAimPlane( vec3_t cutOrigin, vec3_t forward, vec3_t cutNormal, vec3_t cutTangent ) {
	vec3_t viewAng;
	VectorCopy( cg.refdef.viewangles, viewAng );
	if ( VectorLengthSquared( viewAng ) < 0.001f ) {
		VectorCopy( cg.predictedPlayerState.viewangles, viewAng );
	}
	BG_BladeMode_PlaneAxes( viewAng, bm.rollDeg, forward, cutNormal, cutTangent );

	if ( CG_Eva_IsPiloting() ) {
		// Anchor EVA's giant Blade Mode cut plane directly onto the 3D crosshair ray at EVA's torso depth
		// so the 2D rotating reticle line, 3D glowing plane ribbon, and actual server cut line up pixel-perfectly!
		vec3_t evaTorso;
		float evaScale = CG_Eva_GetScale();
		float camToEva;
		VectorCopy( cg.predictedPlayerState.origin, evaTorso );
		evaTorso[2] += DEFAULT_MINS_2 + 20.0f * evaScale;
		camToEva = Distance( cg.refdef.vieworg, evaTorso );
		if ( camToEva < 32.0f ) {
			VectorCopy( evaTorso, cutOrigin );
		} else {
			VectorMA( cg.refdef.vieworg, camToEva, forward, cutOrigin );
		}
	} else {
		VectorCopy( cg.predictedPlayerState.origin, cutOrigin );
		cutOrigin[2] += (float)cg.predictedPlayerState.viewheight - 16.0f;
	}
}

static void BM_SendCut( void ) {
	vec3_t cutOrigin, fwd, cutNormal, cutTangent;
	int nowRealMs = BM_NowMs();

	if ( nowRealMs - bm.lastCutRealMs < 110 ) {
		return;
	}
	bm.lastCutRealMs = nowRealMs;

	BM_ComputeAimPlane( cutOrigin, fwd, cutNormal, cutTangent );
	trap->SendClientCommand( va( "bm_cut %.2f %.2f %.2f %.4f %.4f %.4f %.4f %.4f %.4f",
		cutOrigin[0], cutOrigin[1], cutOrigin[2],
		cutNormal[0], cutNormal[1], cutNormal[2],
		cutTangent[0], cutTangent[1], cutTangent[2] ) );
}

static void BM_SetActive( qboolean on ) {
	if ( on == bm.active ) {
		return;
	}
	if ( on && !cg.demoPlayback && !atoi( Info_ValueForKey( CG_ConfigString( CS_SYSTEMINFO ), "sv_cheats" ) ) ) {
		trap->Print( "Blade Mode needs cheats (devmap)\n" );
		return;
	}
	bm.active = on;
	if ( on ) {
		BM_SyncRollToServer( qtrue );
		bm.enterCgTime = cg.time;
		trap->SendClientCommand( "bm_enter" );
		if ( bm.enterSfx ) {
			trap->S_StartLocalSound( bm.enterSfx, CHAN_LOCAL_SOUND );
		}
	} else {
		trap->SendClientCommand( "bm_exit" );
		if ( bm.exitSfx ) {
			trap->S_StartLocalSound( bm.exitSfx, CHAN_LOCAL_SOUND );
		}
	}
}

void CG_BladeMode_Down_f( void ) {
	BM_SetActive( qtrue );
}

void CG_BladeMode_Up_f( void ) {
	BM_SetActive( qfalse );
}

void CG_BladeMode_Toggle_f( void ) {
	BM_SetActive( bm.active ? qfalse : qtrue );
}

void CG_BladeMode_Angle_f( void ) {
	if ( trap->Cmd_Argc() >= 2 ) {
		bm.rollDeg = AngleNormalize180( (float)atof( CG_Argv( 1 ) ) );
		BM_SyncRollToServer( qtrue );
	} else {
		trap->Print( "blademode_angle: %.1f deg\n", bm.rollDeg );
	}
}

void CG_BladeMode_Roll_f( void ) {
	if ( trap->Cmd_Argc() >= 2 ) {
		bm.rollDeg = AngleNormalize180( bm.rollDeg + (float)atof( CG_Argv( 1 ) ) );
		BM_SyncRollToServer( qfalse );
	}
}

void CG_BladeMode_Cut_f( void ) {
	if ( trap->Cmd_Argc() >= 2 ) {
		bm.rollDeg = AngleNormalize180( (float)atof( CG_Argv( 1 ) ) );
	}
	BM_SendCut();
}

qboolean CG_BladeModeActive( void ) {
	return ( bm.active || bm.blend > 0.01f ) ? qtrue : qfalse;
}

qboolean CG_BladeModeForceThirdPerson( void ) {
	return bm.active;
}

float CG_BladeModeCamRange( float defaultRange ) {
	if ( bm.blend <= 0.001f ) {
		return defaultRange;
	}
	return defaultRange + ( cg_bladeModeCamRange.value - defaultRange ) * bm.blend;
}

void CG_BladeModeCamOffset( vec3_t target, const vec3_t right ) {
	// Keep EVA's Blade Mode camera cleanly behind EVA's back (subtle right offset so EVA faces straight into target!)
	float scale = CG_Eva_IsPiloting() ? ( CG_Eva_GetScale() * 0.24f ) : 1.0f;
	if ( bm.blend <= 0.001f ) {
		return;
	}
	VectorMA( target, cg_bladeModeCamSide.value * scale * bm.blend, right, target );
	target[2] += 4.0f * scale * bm.blend;
}

static bmHalf_t *BM_AllocHalf( void ) {
	int i, oldest = 0, oldestMs = 0x7fffffff;
	for ( i = 0; i < BLADEMODE_MAX_HALVES; i++ ) {
		if ( !bm.halves[i].active ) {
			return &bm.halves[i];
		}
		if ( bm.halves[i].spawnRealMs < oldestMs ) {
			oldestMs = bm.halves[i].spawnRealMs;
			oldest = i;
		}
	}
	BM_FreeHalf( &bm.halves[oldest] );
	return &bm.halves[oldest];
}

static void BM_SpawnFlash( const vec3_t origin, const vec3_t normal, const vec3_t tangent, float scale ) {
	int i, slot = 0, oldest = 0x7fffffff;
	bmFlash_t *f;

	for ( i = 0; i < BM_MAX_FLASHES; i++ ) {
		if ( !bm.flashes[i].active ) {
			slot = i;
			break;
		}
		if ( bm.flashes[i].spawnRealMs < oldest ) {
			oldest = bm.flashes[i].spawnRealMs;
			slot = i;
		}
	}
	f = &bm.flashes[slot];
	f->active = qtrue;
	f->spawnRealMs = BM_NowMs();
	f->durationMs = 120;
	VectorCopy( origin, f->origin );
	VectorCopy( normal, f->normal );
	VectorCopy( tangent, f->tangent );
	CrossProduct( normal, tangent, f->forward );
	if ( VectorNormalize( f->forward ) < 0.001f ) {
		VectorSet( f->forward, 1.0f, 0.0f, 0.0f );
	}
	f->scale = Q_max( scale, 1.0f );
}

static void BM_WorldFromRotOffset( const bmHalf_t *h, const vec3_t offset, vec3_t out ) {
	int k;
	for ( k = 0; k < 3; k++ ) {
		out[k] = h->origin[k]
			+ offset[0] * h->rot[0][k]
			+ offset[1] * h->rot[1][k]
			+ offset[2] * h->rot[2][k];
	}
}

static void BM_InvRotVec( const matrix3_t rot, const vec3_t worldVec, vec3_t out ) {
	int k;
	for ( k = 0; k < 3; k++ ) {
		out[k] = DotProduct( worldVec, rot[k] );
	}
}

static int BM_ResliceActivePieces( const vec3_t cutPoint, const vec3_t cutNormal,
	const vec3_t cutTangent, float scaleMult, int nowRealMs, int gen )
{
	int i, splitCount = 0;
	int maxReach = (int)( ( BLADEMODE_DEFAULT_RANGE + 36.0f ) * scaleMult );

	for ( i = 0; i < BLADEMODE_MAX_HALVES; i++ ) {
		bmHalf_t *h = &bm.halves[i];
		vec3_t pieceCenter, relToCut, hitPt, relOrigin, newN;
		matrix3_t curAxis;
		float planeDist, distToCut, newD;
		bmHalf_t *h2;
		int k;

		if ( !h->active || !h->ghoul2 ) {
			continue;
		}
		if ( h->sliceGen == gen ) {
			continue; // just spawned by this exact event
		}
		if ( h->planeCount >= MAX_SLICE_PLANES ) {
			continue;
		}
		if ( h->onGround && ( nowRealMs - h->spawnRealMs ) > 3500 ) {
			continue;
		}

		BM_WorldFromRotOffset( h, h->centroidOffset, pieceCenter );
		VectorSubtract( pieceCenter, cutPoint, relToCut );
		distToCut = VectorLength( relToCut );
		if ( distToCut > (float)maxReach ) {
			continue;
		}

		planeDist = DotProduct( relToCut, cutNormal );
		if ( fabsf( planeDist ) > h->chunkRadius ) {
			continue;
		}

		// Compute exact model-space clip plane for this piece's current world pose (h->origin, h->rot * baseRef.axis)
		BM_Mat3Mul( h->rot, h->baseRef.axis, curAxis );
		VectorSubtract( cutPoint, h->origin, relOrigin );
		for ( k = 0; k < 3; k++ ) {
			newN[k] = DotProduct( curAxis[k], cutNormal );
		}
		newD = DotProduct( relOrigin, cutNormal );

		h2 = BM_AllocHalf();
		if ( h2 == h ) {
			continue;
		}

		// Clone piece state & Ghoul2 skeleton
		*h2 = *h;
		h2->ghoul2 = NULL;
		trap->G2API_DuplicateGhoul2Instance( h->ghoul2, &h2->ghoul2 );
		if ( !h2->ghoul2 ) {
			h2->active = qfalse;
			continue;
		}
		BM_FreezeGhoul2( h2->ghoul2 );

		// Append complementary clip planes (+newN/+newD to h, -newN/-newD to h2)
		{
			float *dstA = h->planes + h->planeCount * 4;
			float *dstB = h2->planes + h2->planeCount * 4;
			dstA[0] = newN[0];  dstA[1] = newN[1];  dstA[2] = newN[2];  dstA[3] = newD;
			dstB[0] = -newN[0]; dstB[1] = -newN[1]; dstB[2] = -newN[2]; dstB[3] = -newD;
			h->planeCount++;
			h2->planeCount++;
		}

		// Update piece metadata: both become airborne/multi-sliced chunks!
		h->sliceGen = gen;
		h2->sliceGen = gen;
		h->isUpper = qtrue;
		h2->isUpper = qtrue;
		h->isVerticalSplit = qfalse;
		h2->isVerticalSplit = qfalse;
		h->onGround = qfalse;
		h2->onGround = qfalse;
		h->pooled = qfalse;
		h2->pooled = qfalse;
		h->suspended = bm.active;
		h2->suspended = bm.active;
		h->spawnRealMs = nowRealMs;
		h2->spawnRealMs = nowRealMs;
		h->lastRealMs = nowRealMs;
		h2->lastRealMs = nowRealMs;
		h->nextBleedRealMs = nowRealMs + 45;
		h2->nextBleedRealMs = nowRealMs + 45;

		VectorCopy( cutNormal, h->cutNormal );
		VectorCopy( cutTangent, h->cutTangent );
		VectorScale( cutNormal, -1.0f, h2->cutNormal );
		VectorCopy( cutTangent, h2->cutTangent );

		// Project piece center onto the new cut plane for wound & centroid updates
		VectorMA( pieceCenter, -planeDist, cutNormal, hitPt );
		{
			vec3_t wRel, localShift, shiftWorld;
			VectorSubtract( hitPt, h->origin, wRel );
			BM_InvRotVec( h->rot, wRel, h->woundOffset );
			VectorCopy( h->woundOffset, h2->woundOffset );

			VectorScale( cutNormal, h->chunkRadius * 0.36f, shiftWorld );
			BM_InvRotVec( h->rot, shiftWorld, localShift );
			VectorAdd( h->centroidOffset, localShift, h->centroidOffset );
			VectorSubtract( h2->centroidOffset, localShift, h2->centroidOffset );
		}

		h->chunkRadius = Q_max( 8.0f * h->scaleMult, h->chunkRadius * 0.78f );
		h2->chunkRadius = h->chunkRadius;

		// Give the two fresh sub-chunks crisp separation & spin
		CrossProduct( cutNormal, cutTangent, h->spinAxis );
		if ( VectorNormalize( h->spinAxis ) < 0.001f ) {
			VectorSet( h->spinAxis, 0.0f, 1.0f, 0.0f );
		}
		VectorCopy( h->spinAxis, h2->spinAxis );
		h->spinSpeed = 2.8f;
		h2->spinSpeed = -2.4f;

		VectorMA( h->vel, 48.0f * h->scaleMult, cutNormal, h->vel );
		VectorMA( h->vel, 62.0f * h->scaleMult, cutTangent, h->vel );
		h->vel[2] += 28.0f * h->scaleMult;

		VectorMA( h2->vel, -48.0f * h2->scaleMult, cutNormal, h2->vel );
		VectorMA( h2->vel, -35.0f * h2->scaleMult, cutTangent, h2->vel );
		h2->vel[2] += 14.0f * h2->scaleMult;

		// Arterial spray right out of the new cut seam (organic targets only — titanium Kiryu stays clean molten metal!)
		if ( !h->isMecha ) {
			vec3_t spDir;
			VectorScale( cutTangent, 0.7f, spDir );
			VectorMA( spDir, 0.7f, cutNormal, spDir );
			VectorNormalize( spDir );
			CG_Gore_LimbCut( h->victimNum, hitPt, spDir );
		}

		splitCount++;
	}

	if ( splitCount > 0 && cg_bladeModeDebug.integer ) {
		trap->Print( "CG_BladeMode: multi-sliced %d existing pieces (gen %d)\n", splitCount, gen );
	}
	return splitCount;
}

void CG_BladeMode_OnSlice( const entityState_t *es ) {
	int victimNum, attackerNum;
	vec3_t cutPoint, cutNormal, cutTangent;
	float scaleMult;
	centity_t *victim;
	refEntity_t srcRef;
	void *srcG2 = NULL;
	int side, nowRealMs, gen;

	if ( !es ) {
		return;
	}

	victimNum = es->otherEntityNum;
	attackerNum = es->otherEntityNum2;
	VectorCopy( es->origin, cutPoint );
	VectorCopy( es->origin2, cutNormal );
	if ( VectorNormalize( cutNormal ) < 0.001f ) {
		VectorSet( cutNormal, 0.0f, 0.0f, 1.0f );
	}
	VectorCopy( es->angles2, cutTangent );
	if ( VectorNormalize( cutTangent ) < 0.001f ) {
		PerpendicularVector( cutTangent, cutNormal );
	}
	scaleMult = ( es->eventParm > 0 ) ? ( (float)es->eventParm / 100.0f ) : 1.0f;
	if ( scaleMult < 0.5f ) scaleMult = 1.0f;

	nowRealMs = BM_NowMs();
	gen = ++bm.sliceGenCounter;
	if ( cg.demoPlayback ) {
		bm.demoSlowUntilMs = nowRealMs + 140;
	}
	{
		float evaScale = CG_Eva_IsPiloting() ? CG_Eva_GetScale() : 1.0f;
		float slashScale = Q_max( scaleMult, evaScale );
		BM_SpawnFlash( cutPoint, cutNormal, cutTangent, slashScale );

		if ( bm.slashSfx ) {
			trap->S_StartSound( cutPoint, ENTITYNUM_WORLD, CHAN_AUTO, bm.slashSfx );
		}

		// Always check if this slash also re-slices any suspended/active pieces already in front of the player!
		BM_ResliceActivePieces( cutPoint, cutNormal, cutTangent, slashScale, nowRealMs, gen );
	}

	if ( victimNum < 0 || victimNum >= MAX_GENTITIES || victimNum == ENTITYNUM_NONE ) {
		return;
	}

	victim = &cg_entities[victimNum];
	bm.hiddenUntilCgTime[victimNum] = cg.time + BLADEMODE_HALF_LIFE_MS;

	{
		qboolean victimIsMecha = ( victim->currentState.weapon == KAIJU_ENTITY_WEAPON_TAG &&
			victim->currentState.modelindex2 == KAIJU_SPECIES_KIRYU ) ? qtrue : qfalse;

		// Heavy arterial blood fountain along the cut plane (organic targets only — Kiryu is titanium mecha!)
		if ( !victimIsMecha ) {
			vec3_t sprayDir;
			VectorScale( cutTangent, 0.75f, sprayDir );
			VectorMA( sprayDir, 0.65f, cutNormal, sprayDir );
			VectorNormalize( sprayDir );
			CG_Gore_LimbCut( victimNum, cutPoint, sprayDir );

			VectorScale( cutTangent, -0.65f, sprayDir );
			VectorMA( sprayDir, 0.55f, cutNormal, sprayDir );
			VectorNormalize( sprayDir );
			CG_Gore_LimbCut( victimNum, cutPoint, sprayDir );

			// Upward arterial gush from the severed torso/stump
			VectorCopy( cutNormal, sprayDir );
			sprayDir[2] += 0.6f;
			VectorNormalize( sprayDir );
			CG_Gore_LimbCut( victimNum, cutPoint, sprayDir );
		}
	}

	// Grab exact cached render refEntity_t from the last CG_Player draw
	memset( &srcRef, 0, sizeof( srcRef ) );
	if ( bm.cached[victimNum].valid && ( cg.time - bm.cached[victimNum].cgTime ) < 500 ) {
		srcRef = bm.cached[victimNum].ref;
		srcG2 = victim->ghoul2 ? victim->ghoul2 : srcRef.ghoul2;
	} else if ( victim->ghoul2 ) {
		srcRef.reType = RT_MODEL;
		VectorCopy( victim->lerpOrigin, srcRef.origin );
		AnglesToAxis( victim->lerpAngles, srcRef.axis );
		if ( VectorLengthSquared( victim->modelScale ) > 0.001f ) {
			VectorCopy( victim->modelScale, srcRef.modelScale );
		} else {
			VectorSet( srcRef.modelScale, scaleMult, scaleMult, scaleMult );
		}
		ScaleModelAxis( &srcRef );
		srcRef.shaderRGBA[0] = srcRef.shaderRGBA[1] = srcRef.shaderRGBA[2] = srcRef.shaderRGBA[3] = 255;
		srcG2 = victim->ghoul2;
	}

	if ( !srcG2 ) {
		if ( cg_bladeModeDebug.integer ) {
			trap->Print( "CG_BladeMode_OnSlice: victim %d has no ghoul2\n", victimNum );
		}
		return;
	}
	// Preserve true giant Kaiju scale (e.g. 8.0x Gojira) for chunk radius, sear width & recursive multi-slicing!
	if ( srcRef.modelScale[0] > scaleMult ) {
		scaleMult = srcRef.modelScale[0];
	}

	// Transform world cut plane (cutPoint, cutNormal) into posed model space:
	//   worldPos - origin = sum_i pos[i] * axis[i]
	//   dot(worldPos - cutPoint, cutNormal) = sum_i pos[i] * dot(axis[i], cutNormal) - dot(cutPoint - origin, cutNormal)
	{
		vec3_t rel, localNormal;
		float localDist;
		int k;

		VectorSubtract( cutPoint, srcRef.origin, rel );
		for ( k = 0; k < 3; k++ ) {
			localNormal[k] = DotProduct( srcRef.axis[k], cutNormal );
		}
		localDist = DotProduct( rel, cutNormal );

		for ( side = 0; side < 2; side++ ) {
			bmHalf_t *h = BM_AllocHalf();
			float sign = ( side == 0 ) ? 1.0f : -1.0f;
			qboolean verticalSplit = ( fabsf( cutNormal[2] ) < 0.45f ) ? qtrue : qfalse;

			memset( h, 0, sizeof( *h ) );
			h->active = qtrue;
			h->isUpper = ( side == 0 ) ? qtrue : qfalse;
			h->isVerticalSplit = verticalSplit;
			h->suspended = bm.active;
			h->isMecha = ( victim->currentState.weapon == KAIJU_ENTITY_WEAPON_TAG &&
				victim->currentState.modelindex2 == KAIJU_SPECIES_KIRYU ) ? qtrue : qfalse;
			h->victimNum = victimNum;
			h->sliceGen = gen;
			h->spawnRealMs = nowRealMs;
			h->lastRealMs = nowRealMs;
			h->baseRef = srcRef;
			h->baseRef.ghoul2 = NULL;
			h->baseRef.renderfx &= ~( RF_FIRST_PERSON | RF_THIRD_PERSON | RF_DEPTHHACK | RF_FORCE_ENT_ALPHA );

			trap->G2API_DuplicateGhoul2Instance( srcG2, &h->ghoul2 );
			if ( !h->ghoul2 ) {
				h->active = qfalse;
				continue;
			}
			BM_FreezeGhoul2( h->ghoul2 );

			VectorCopy( srcRef.origin, h->origin );
			AxisClear( h->rot );
			VectorCopy( cutNormal, h->cutNormal );
			VectorCopy( cutTangent, h->cutTangent );
			VectorSubtract( cutPoint, srcRef.origin, h->woundOffset );
			// Approximate remaining-chunk centroid on this side of the cut plane
			VectorMA( h->woundOffset, sign * 12.0f * scaleMult, cutNormal, h->centroidOffset );
			h->chunkRadius = 26.0f * scaleMult;
			h->nextBleedRealMs = nowRealMs + 45;
			h->planes[0] = localNormal[0] * sign;
			h->planes[1] = localNormal[1] * sign;
			h->planes[2] = localNormal[2] * sign;
			h->planes[3] = localDist * sign;
			h->planeCount = 1;
			h->searWidth = cg_bladeModeSearWidth.value * scaleMult;
			h->scaleMult = scaleMult;

			// Find ground height beneath victim so halves settle cleanly on top of the floor
			{
				trace_t floorTr;
				vec3_t floorEnd;
				VectorCopy( srcRef.origin, floorEnd );
				floorEnd[2] -= 128.0f * scaleMult;
				CG_Trace( &floorTr, srcRef.origin, NULL, NULL, floorEnd, victimNum, MASK_SOLID );
				h->floorZ = ( floorTr.fraction < 1.0f ) ? floorTr.endpos[2] : ( srcRef.origin[2] - 24.0f * scaleMult );
			}

			if ( verticalSplit ) {
				// Vertical cleave: spin axis is horizontal forward (cross(up, cutNormal)) so left & right halves fall outward!
				vec3_t worldUp = { 0.0f, 0.0f, 1.0f };
				CrossProduct( worldUp, cutNormal, h->spinAxis );
				if ( VectorNormalize( h->spinAxis ) < 0.001f ) {
					VectorSet( h->spinAxis, 1.0f, 0.0f, 0.0f );
				}
				h->spinSpeed = ( side == 0 ) ? -2.0f : 2.0f;
				VectorScale( cutNormal, sign * 28.0f * scaleMult, h->vel );
				h->vel[2] = 0.0f;
			} else {
				// Horizontal / diagonal cut: spin axis = cross(cutNormal, cutTangent), upper half launches & tumbles
				CrossProduct( cutNormal, cutTangent, h->spinAxis );
				if ( VectorNormalize( h->spinAxis ) < 0.001f ) {
					VectorSet( h->spinAxis, 0.0f, 1.0f, 0.0f );
				}
				h->spinSpeed = ( side == 0 ) ? 2.2f : -1.8f;

				if ( side == 0 ) {
					VectorScale( cutTangent, 85.0f * scaleMult, h->vel );
					VectorMA( h->vel, 50.0f * scaleMult, cutNormal, h->vel );
					h->vel[2] += 35.0f * scaleMult;
				} else {
					// Lower half stays planted during the dramatic slide, then topples over cleanly
					VectorScale( cutTangent, -18.0f * scaleMult, h->vel );
					VectorMA( h->vel, -10.0f * scaleMult, cutNormal, h->vel );
					h->vel[2] = 0.0f;
				}
			}
		}

		if ( cg_bladeModeDebug.integer ) {
			trap->Print( "CG_BladeMode_OnSlice: spawned 2 halves for victim %d (attacker %d) localN(%.2f %.2f %.2f) d=%.2f\n",
				victimNum, attackerNum, localNormal[0], localNormal[1], localNormal[2], localDist );
		}
	}
}

static void BM_UpdateInputsAndTargets( float dtReal ) {
	int cmdNum = trap->GetCurrentCmdNumber();
	usercmd_t cmd;

	if ( cg.demoPlayback && cg.snap ) {
		qboolean wasActive = bm.active;
		bm.active = ( cg.snap->ps.eFlags & EF_BLADEMODE ) ? qtrue : qfalse;
		if ( bm.active && !wasActive && bm.enterSfx ) {
			trap->S_StartLocalSound( bm.enterSfx, CHAN_LOCAL_SOUND );
		} else if ( !bm.active && wasActive && bm.exitSfx ) {
			trap->S_StartLocalSound( bm.exitSfx, CHAN_LOCAL_SOUND );
		}
		if ( bm.active ) {
			bm.rollDeg = AngleNormalize180( ( (float)( cg.snap->ps.generic1 & 255 ) / 255.0f ) * 360.0f );
		}
	} else if ( bm.active && cg.snap && ( cg.snap->ps.pm_type == PM_DEAD || cg.snap->ps.stats[STAT_HEALTH] <= 0 ) ) {
		BM_SetActive( qfalse );
	} else if ( bm.active && cg.snap && !( cg.snap->ps.eFlags & EF_BLADEMODE ) && cg.time - bm.enterCgTime > 500 ) {
		// the server refused or ended it (g_bladeMode 1: only in the EVA)
		BM_SetActive( qfalse );
	}

	if ( !bm.active ) {
		bm.prevAttack = qfalse;
		bm.prevAltAttack = qfalse;
		bm.targetInRange = qfalse;
		return;
	}

	if ( !cg.demoPlayback && trap->GetUserCmd( cmdNum, &cmd ) ) {
		qboolean atk = ( cmd.buttons & BUTTON_ATTACK ) ? qtrue : qfalse;
		qboolean alt = ( cmd.buttons & BUTTON_ALT_ATTACK ) ? qtrue : qfalse;

		// A/D smoothly rotates the cut plane roll angle in real time
		if ( cmd.rightmove != 0 ) {
			float dir = ( cmd.rightmove > 0 ) ? -1.0f : 1.0f;
			bm.rollDeg = AngleNormalize180( bm.rollDeg + dir * 165.0f * dtReal );
			BM_SyncRollToServer( qfalse );
		}

		// Alt-Attack cycles clean angle presets
		if ( alt && !bm.prevAltAttack ) {
			bm.presetIdx = ( bm.presetIdx + 1 ) & 3;
			bm.rollDeg = bmPresets[bm.presetIdx];
			BM_SyncRollToServer( qtrue );
		}

		// Primary Attack fires the slice along the exact aimed plane
		if ( atk && !bm.prevAttack ) {
			BM_SendCut();
		}

		bm.prevAttack = atk;
		bm.prevAltAttack = alt;
	}

	// Check if any live player/NPC is currently inside our slice reach for HUD highlight
	{
		vec3_t cutOrigin, fwd, cutNormal, cutTangent;
		float evaScale = CG_Eva_IsPiloting() ? CG_Eva_GetScale() : 1.0f;
		float maxTargetDist = ( BLADEMODE_DEFAULT_RANGE + 24.0f ) * evaScale;
		int i;
		bm.targetInRange = qfalse;
		BM_ComputeAimPlane( cutOrigin, fwd, cutNormal, cutTangent );

		for ( i = 0; i < cg.snap->numEntities; i++ ) {
			const entityState_t *es = &cg.snap->entities[i];
			centity_t *cent;
			vec3_t toEnt;
			float dist;

			if ( es->number == cg.snap->ps.clientNum ) {
				continue;
			}
			if ( es->eType != ET_PLAYER && es->eType != ET_NPC &&
				!( es->eType == ET_GENERAL && es->weapon == KAIJU_ENTITY_WEAPON_TAG ) ) {
				continue;
			}
			if ( es->eFlags & ( EF_DEAD | EF_NODRAW ) ) {
				continue;
			}
			cent = &cg_entities[es->number];
			VectorSubtract( cent->lerpOrigin, cutOrigin, toEnt );
			dist = VectorLength( toEnt );
			if ( dist < maxTargetDist && DotProduct( toEnt, fwd ) > 0.0f ) {
				bm.targetInRange = qtrue;
				break;
			}
		}

		if ( !bm.targetInRange ) {
			for ( i = 0; i < BLADEMODE_MAX_HALVES; i++ ) {
				bmHalf_t *h = &bm.halves[i];
				vec3_t pieceCenter, toPiece;
				if ( !h->active || !h->ghoul2 || h->planeCount >= MAX_SLICE_PLANES || h->onGround ) {
					continue;
				}
				BM_WorldFromRotOffset( h, h->centroidOffset, pieceCenter );
				VectorSubtract( pieceCenter, cutOrigin, toPiece );
				if ( VectorLength( toPiece ) < maxTargetDist && DotProduct( toPiece, fwd ) > 0.0f ) {
					bm.targetInRange = qtrue;
					break;
				}
			}
		}
	}
}

static void BM_AddGuidePoly( void ) {
	vec3_t cutOrigin, fwd, cutNormal, cutTangent;
	polyVert_t verts[4];
	vec3_t p0, p1, p2, p3;
	float evaScale = CG_Eva_IsPiloting() ? CG_Eva_GetScale() : 1.0f;
	float halfW = 54.0f * evaScale;
	float nearD = 18.0f * evaScale;
	float farD = 135.0f * evaScale;
	byte r, g, b, a;
	int k;

	if ( bm.blend <= 0.05f || !cg_bladeModeGuide.integer ) {
		return;
	}

	BM_ComputeAimPlane( cutOrigin, fwd, cutNormal, cutTangent );

	// Subtle amber-orange shift when a sliceable target is in range, electric cyan otherwise
	if ( bm.targetInRange ) {
		r = 255; g = 155; b = 40; a = (byte)( 200.0f * bm.blend );
	} else {
		r = 65; g = 235; b = 255; a = (byte)( 155.0f * bm.blend );
	}

	// Build a crisp glowing plane ribbon extending forward from the player
	VectorMA( cutOrigin, nearD, fwd, p0 ); VectorMA( p0, -halfW, cutTangent, p0 );
	VectorMA( cutOrigin, nearD, fwd, p1 ); VectorMA( p1,  halfW, cutTangent, p1 );
	VectorMA( cutOrigin, farD,  fwd, p2 ); VectorMA( p2,  halfW, cutTangent, p2 );
	VectorMA( cutOrigin, farD,  fwd, p3 ); VectorMA( p3, -halfW, cutTangent, p3 );

	VectorCopy( p0, verts[0].xyz ); verts[0].st[0] = 0.0f; verts[0].st[1] = 0.0f;
	VectorCopy( p1, verts[1].xyz ); verts[1].st[0] = 1.0f; verts[1].st[1] = 0.0f;
	VectorCopy( p2, verts[2].xyz ); verts[2].st[0] = 1.0f; verts[2].st[1] = 1.0f;
	VectorCopy( p3, verts[3].xyz ); verts[3].st[0] = 0.0f; verts[3].st[1] = 1.0f;

	for ( k = 0; k < 4; k++ ) {
		verts[k].modulate[0] = r;
		verts[k].modulate[1] = g;
		verts[k].modulate[2] = b;
		verts[k].modulate[3] = ( k >= 2 ) ? (byte)( a / 3 ) : a;
	}
	trap->R_AddPolysToScene( bm.guideShader, 4, verts, 1 );

	// Reverse winding so the plane ribbon is visible from both above and below
	{
		polyVert_t rev[4];
		rev[0] = verts[3]; rev[1] = verts[2]; rev[2] = verts[1]; rev[3] = verts[0];
		trap->R_AddPolysToScene( bm.guideShader, 4, rev, 1 );
	}
}

static void BM_UpdateAndDrawFlashes( int nowRealMs ) {
	int i, k;
	for ( i = 0; i < BM_MAX_FLASHES; i++ ) {
		bmFlash_t *f = &bm.flashes[i];
		float frac, halfW, halfD;
		polyVert_t verts[4], rev[4];
		vec3_t p0, p1, p2, p3;
		byte alpha;

		if ( !f->active ) {
			continue;
		}
		frac = (float)( nowRealMs - f->spawnRealMs ) / (float)f->durationMs;
		if ( frac >= 1.0f ) {
			f->active = qfalse;
			continue;
		}

		halfW = ( 36.0f + 78.0f * frac ) * f->scale;
		halfD = ( 6.0f + 12.0f * frac ) * f->scale;
		alpha = (byte)( ( 1.0f - frac ) * ( 1.0f - frac ) * 220.0f );

		VectorMA( f->origin, -halfD, f->forward, p0 ); VectorMA( p0, -halfW, f->tangent, p0 );
		VectorMA( f->origin, -halfD, f->forward, p1 ); VectorMA( p1,  halfW, f->tangent, p1 );
		VectorMA( f->origin,  halfD, f->forward, p2 ); VectorMA( p2,  halfW, f->tangent, p2 );
		VectorMA( f->origin,  halfD, f->forward, p3 ); VectorMA( p3, -halfW, f->tangent, p3 );

		VectorCopy( p0, verts[0].xyz ); verts[0].st[0] = 0.0f; verts[0].st[1] = 0.0f;
		VectorCopy( p1, verts[1].xyz ); verts[1].st[0] = 1.0f; verts[1].st[1] = 0.0f;
		VectorCopy( p2, verts[2].xyz ); verts[2].st[0] = 1.0f; verts[2].st[1] = 1.0f;
		VectorCopy( p3, verts[3].xyz ); verts[3].st[0] = 0.0f; verts[3].st[1] = 1.0f;
		for ( k = 0; k < 4; k++ ) {
			verts[k].modulate[0] = 225;
			verts[k].modulate[1] = 245;
			verts[k].modulate[2] = 255;
			verts[k].modulate[3] = alpha;
		}
		trap->R_AddPolysToScene( bm.flashShader, 4, verts, 1 );
		rev[0] = verts[3]; rev[1] = verts[2]; rev[2] = verts[1]; rev[3] = verts[0];
		trap->R_AddPolysToScene( bm.flashShader, 4, rev, 1 );

		// Balanced cyan slash light (keeps metallic targets like Kiryu crisp instead of blowing out to pure white!)
		trap->R_AddLightToScene( f->origin, ( 24.0f * ( 1.0f - frac ) ) * f->scale, 0.28f, 0.46f, 0.56f );
	}
}

static void BM_UpdateAndDrawHalves( int nowRealMs ) {
	int i;
	float simScale = cg.demoPlayback ? 1.0f : Q_max( timescale.value, 0.28f );

	for ( i = 0; i < BLADEMODE_MAX_HALVES; i++ ) {
		bmHalf_t *h = &bm.halves[i];
		int ageMs;
		float dt, dtSim, heat;
		refEntity_t re;

		if ( !h->active || !h->ghoul2 ) {
			continue;
		}

		ageMs = nowRealMs - h->spawnRealMs;
		if ( ageMs > BLADEMODE_HALF_LIFE_MS ) {
			BM_FreeHalf( h );
			continue;
		}

		dt = (float)( nowRealMs - h->lastRealMs ) * 0.001f;
		if ( dt < 0.0f ) dt = 0.0f;
		if ( dt > 0.05f ) dt = 0.05f;
		h->lastRealMs = nowRealMs;
		dtSim = dt * simScale;

		if ( !h->onGround ) {
			if ( h->suspended && !bm.active ) {
				// Player released Blade Mode: unleash full gravity & tumble on all diced chunks!
				h->suspended = qfalse;
			}

			if ( h->suspended && ageMs < 4000 ) {
				// True MGR Free Blade Mode suspension: pieces drift cleanly apart in slow-mo so you can keep dicing them!
				float driftDt = cg.demoPlayback ? ( dt * 0.72f ) : ( dt * 0.35f );
				if ( h->isVerticalSplit ) {
					float partSign = h->isUpper ? 1.0f : -1.0f;
					VectorMA( h->origin, partSign * 22.0f * driftDt * h->scaleMult, h->cutNormal, h->origin );
				} else if ( h->planeCount > 1 || h->isUpper ) {
					VectorMA( h->origin, 28.0f * driftDt * h->scaleMult, h->cutTangent, h->origin );
					VectorMA( h->origin, 16.0f * driftDt * h->scaleMult, h->cutNormal, h->origin );
					if ( fabsf( h->spinSpeed ) > 0.01f ) {
						matrix3_t dRot;
						BM_AxisRotateAroundUnit( h->spinAxis, h->spinSpeed * 0.25f * driftDt, dRot );
						BM_Mat3Mul( dRot, h->rot, h->rot );
					}
				}
			} else if ( ageMs < BLADEMODE_HOLD_MS ) {
				if ( h->isVerticalSplit ) {
					// Samurai vertical cleave: left and right halves part cleanly down the centerline
					float partSign = h->isUpper ? 1.0f : -1.0f;
					VectorMA( h->origin, partSign * 26.0f * dt * h->scaleMult, h->cutNormal, h->origin );
				} else if ( h->isUpper ) {
					// Iconic MGR dramatic slide along the exact cut plane before gravity takes over
					VectorMA( h->origin, 32.0f * dt, h->cutTangent, h->origin );
					VectorMA( h->origin, 8.0f * dt, h->cutNormal, h->origin );
				}
			} else if ( h->isVerticalSplit || !h->isUpper ) {
				// Vertical-cleaved halves (both sides) or horizontal lower half: topple smoothly ~86 deg onto the floor
				float maxTilt = DEG2RAD( 86.0f );
				float step = fabsf( h->spinSpeed ) * dtSim;
				float tiltFrac;
				vec3_t tipDir;
				int delayMs = h->isVerticalSplit ? BLADEMODE_HOLD_MS : ( BLADEMODE_HOLD_MS + 120 );

				if ( ageMs > delayMs ) {
					if ( h->totalSpin + step >= maxTilt ) {
						step = maxTilt - h->totalSpin;
						h->totalSpin = maxTilt;
						h->onGround = qtrue;
						if ( !h->pooled ) {
							h->pooled = qtrue;
							if ( !h->isMecha ) {
								CG_Gore_FloorBlood( h->origin, 32.0f * h->scaleMult );
							}
						}
					} else {
						h->totalSpin += step;
					}

					if ( step > 0.0001f ) {
						matrix3_t dRot;
						BM_AxisRotateAroundUnit( h->spinAxis, ( h->spinSpeed >= 0.0f ? step : -step ), dRot );
						BM_Mat3Mul( dRot, h->rot, h->rot );
					}

					// Lower pelvis smoothly from standing height (+24) down to lying height (+7) as it topples
					tiltFrac = sinf( h->totalSpin );
					h->origin[2] = h->floorZ + ( 24.0f - 17.0f * tiltFrac ) * h->scaleMult;
					if ( h->isVerticalSplit ) {
						float partSign = h->isUpper ? 1.0f : -1.0f;
						VectorScale( h->cutNormal, partSign * 24.0f * dtSim * h->scaleMult, tipDir );
					} else {
						VectorScale( h->cutTangent, -14.0f * dtSim * h->scaleMult, tipDir );
					}
					h->origin[0] += tipDir[0];
					h->origin[1] += tipDir[1];
				}
			} else {
				// Upper half: full 3D ballistic tumble with floor & wall collision
				vec3_t nextOrg;
				trace_t tr;
				float boxHalf = 10.0f * h->scaleMult;
				vec3_t mins, maxs;
				VectorSet( mins, -boxHalf, -boxHalf, -boxHalf );
				VectorSet( maxs,  boxHalf,  boxHalf,  boxHalf );

				h->vel[2] -= 760.0f * dtSim;
				VectorMA( h->origin, dtSim, h->vel, nextOrg );

				CG_Trace( &tr, h->origin, mins, maxs, nextOrg, h->victimNum, MASK_SOLID );
				if ( tr.fraction < 1.0f ) {
					VectorCopy( tr.endpos, h->origin );
					if ( tr.plane.normal[2] > 0.65f ) {
						float bounce = -DotProduct( h->vel, tr.plane.normal );
						if ( bounce > 80.0f ) {
							VectorMA( h->vel, 1.3f * bounce, tr.plane.normal, h->vel );
							VectorScale( h->vel, 0.42f, h->vel );
							h->spinSpeed *= 0.45f;
						} else {
							VectorClear( h->vel );
							h->spinSpeed = 0.0f;
							h->onGround = qtrue;
							if ( !h->pooled ) {
								h->pooled = qtrue;
								if ( !h->isMecha ) {
									CG_Gore_FloorBlood( h->origin, 26.0f * h->scaleMult );
								}
							}
						}
					} else {
						float dot = DotProduct( h->vel, tr.plane.normal );
						VectorMA( h->vel, -1.35f * dot, tr.plane.normal, h->vel );
						VectorScale( h->vel, 0.55f, h->vel );
					}
				} else {
					VectorCopy( nextOrg, h->origin );
				}

				if ( fabsf( h->spinSpeed ) > 0.01f ) {
					matrix3_t dRot;
					float step = h->spinSpeed * dtSim;
					BM_AxisRotateAroundUnit( h->spinAxis, step, dRot );
					BM_Mat3Mul( dRot, h->rot, h->rot );
					h->totalSpin += fabsf( step );
				}
			}
		}

		// Continuous arterial bleeding from both cut faces while fresh (organic targets only)
		if ( !h->isMecha && ageMs < 1700 && nowRealMs >= h->nextBleedRealMs ) {
			vec3_t woundPos, bleedDir;
			float dirSign = h->isUpper ? -1.0f : 1.0f;
			int k;

			h->nextBleedRealMs = nowRealMs + ( ageMs < 600 ? 55 : 110 );
			for ( k = 0; k < 3; k++ ) {
				woundPos[k] = h->origin[k]
					+ h->woundOffset[0] * h->rot[0][k]
					+ h->woundOffset[1] * h->rot[1][k]
					+ h->woundOffset[2] * h->rot[2][k];
				bleedDir[k] = dirSign * (
					h->cutNormal[0] * h->rot[0][k]
					+ h->cutNormal[1] * h->rot[1][k]
					+ h->cutNormal[2] * h->rot[2][k] );
			}
			if ( !h->isUpper && ageMs < 700 ) {
				// Arterial fountain out of the severed lower stump while standing/toppling
				CG_Gore_LimbCut( h->victimNum, woundPos, bleedDir );
			} else {
				CG_Gore_LimbTrail( h->victimNum, woundPos, bleedDir );
			}
		}

		// Wetness of the fresh crimson blood rim settles smoothly over time (1.0 glossy -> 0.35 coagulated)
		if ( ageMs < BLADEMODE_SEAR_COOL_MS ) {
			float fresh = 1.0f - ( (float)ageMs / (float)BLADEMODE_SEAR_COOL_MS );
			heat = 0.35f + 0.65f * fresh;
		} else {
			heat = 0.35f;
		}

		re = h->baseRef;
		re.ghoul2 = h->ghoul2;
		VectorCopy( h->origin, re.origin );
		VectorCopy( h->origin, re.lightingOrigin );
		BM_Mat3Mul( h->rot, h->baseRef.axis, re.axis );

		re.renderfx |= RF_SLICE_PLANE | RF_LIGHTING_ORIGIN;
		{
			uintptr_t ptr = (uintptr_t)h->planes;
			re.data.slice.planesLo = (unsigned int)( ptr & 0xffffffffu );
			re.data.slice.planesHi = (unsigned int)( ( ptr >> 32 ) & 0xffffffffu );
		}
		re.data.slice.planeCount = h->planeCount;
		re.data.slice.searWidth = h->searWidth;
		re.data.slice.searHeat = heat;

		// Gentle fade in the final 1.5 seconds before cleanup
		if ( ageMs > BLADEMODE_HALF_LIFE_MS - 1500 ) {
			float fade = (float)( BLADEMODE_HALF_LIFE_MS - ageMs ) / 1500.0f;
			re.renderfx |= RF_FORCE_ENT_ALPHA;
			re.shaderRGBA[3] = (byte)Com_Clamp( 0.0f, 255.0f, fade * 255.0f );
		}

		trap->R_AddRefEntityToScene( &re );
	}
}

void CG_BladeMode_AddWorld( void ) {
	int nowRealMs = BM_NowMs();
	float dtReal;

	if ( bm.lastRealMs <= 0 || nowRealMs < bm.lastRealMs ) {
		bm.lastRealMs = nowRealMs;
	}
	dtReal = (float)( nowRealMs - bm.lastRealMs ) * 0.001f;
	if ( dtReal < 0.0f ) dtReal = 0.0f;
	if ( dtReal > 0.05f ) dtReal = 0.05f;
	bm.lastRealMs = nowRealMs;

	// Smooth blend in/out for camera and HUD (keep crisp responsiveness regardless of timescale)
	{
		float blendDt = cg.demoPlayback ? 0.016f : dtReal;
		if ( blendDt > 0.05f ) blendDt = 0.05f;
		if ( bm.active ) {
			bm.blend += blendDt * 8.0f;
			if ( bm.blend > 1.0f ) bm.blend = 1.0f;
		} else if ( bm.blend > 0.0f ) {
			bm.blend -= blendDt * 6.0f;
			if ( bm.blend < 0.0f ) bm.blend = 0.0f;
		}
	}

	BM_UpdateInputsAndTargets( dtReal );

	// During demo playback / video export, drive slow-motion timescale whenever Blade Mode is active
	// (Note: CL_VideoRecording uses fps = cl_aviFrameRate * com_timescale, so video export passes cg_bladeModeDemoScale ~4.5)
	if ( cg.demoPlayback ) {
		qboolean wantSlow = ( bm.active || nowRealMs < bm.demoSlowUntilMs ) ? qtrue : qfalse;
		if ( wantSlow || bm.demoDrivingScale ) {
			float target = wantSlow ? Com_Clamp( 0.05f, 10.0f, cg_bladeModeDemoScale.value ) : 1.0f;
			if ( !bm.demoDrivingScale ) {
				bm.demoDrivingScale = qtrue;
				bm.demoCurrentScale = 1.0f;
			}
			bm.demoCurrentScale += ( target - bm.demoCurrentScale ) * 0.25f;
			if ( !wantSlow && fabsf( bm.demoCurrentScale - 1.0f ) < 0.02f ) {
				bm.demoCurrentScale = 1.0f;
				bm.demoDrivingScale = qfalse;
				trap->Cvar_Set( "timescale", "1" );
			} else {
				trap->Cvar_Set( "timescale", va( "%.3f", bm.demoCurrentScale ) );
			}
		}
	}

	BM_AddGuidePoly();
	BM_UpdateAndDrawFlashes( nowRealMs );
	BM_UpdateAndDrawHalves( nowRealMs );
}

void CG_BladeMode_Draw2D( void ) {
	vec4_t col;
	float cx = 320.0f, cy = 240.0f;
	float rad, dx, dy;
	int i;

	if ( bm.blend <= 0.01f ) {
		return;
	}

	// Iconic MGR Blade Mode screen darkening + deep teal-blue hyper-focus wash & cinematic bars
	if ( cg_bladeModeTint.integer ) {
		// Deep midnight-teal full-screen darken so bright daylight visibly drops into MGR Blade Mode focus
		col[0] = 0.01f; col[1] = 0.045f; col[2] = 0.09f; col[3] = 0.46f * bm.blend;
		CG_FillRect( 0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, col );

		// Soft upper/lower focus vignette darkening
		col[0] = 0.0f; col[1] = 0.02f; col[2] = 0.05f; col[3] = 0.24f * bm.blend;
		CG_FillRect( 0, 22.0f * bm.blend, SCREEN_WIDTH, 56.0f * bm.blend, col );
		CG_FillRect( 0, SCREEN_HEIGHT - 78.0f * bm.blend, SCREEN_WIDTH, 56.0f * bm.blend, col );

		// Crisp cinematic letterbox edge bars
		col[0] = 0.0f; col[1] = 0.015f; col[2] = 0.035f; col[3] = 0.88f * bm.blend;
		CG_FillRect( 0, 0, SCREEN_WIDTH, 22.0f * bm.blend, col );
		CG_FillRect( 0, SCREEN_HEIGHT - 22.0f * bm.blend, SCREEN_WIDTH, 22.0f * bm.blend, col );
	}

	// Rotating MGR cut-plane reticle line across screen center
	rad = DEG2RAD( bm.rollDeg );
	dx = cosf( rad );
	dy = -sinf( rad ); // screen Y grows downward

	if ( bm.targetInRange ) {
		col[0] = 1.0f; col[1] = 0.55f; col[2] = 0.12f; col[3] = 0.92f * bm.blend;
	} else {
		col[0] = 0.25f; col[1] = 0.92f; col[2] = 1.0f; col[3] = 0.85f * bm.blend;
	}

	// Draw crisp dotted/continuous slash axis line using stepped 2D dots
	for ( i = -48; i <= 48; i++ ) {
		float dist = (float)i * 2.8f;
		float px = cx + dx * dist;
		float py = cy + dy * dist;
		float sz = ( abs( i ) < 4 ) ? 3.0f : ( ( abs( i ) % 6 ) == 0 ? 2.5f : 1.6f );
		CG_FillRect( px - sz * 0.5f, py - sz * 0.5f, sz, sz, col );
	}

	// End-cap arrows / tick marks perpendicular to cut plane
	{
		float nx = -dy, ny = dx;
		float endX = cx + dx * 138.0f, endY = cy + dy * 138.0f;
		float begX = cx - dx * 138.0f, begY = cy - dy * 138.0f;
		for ( i = -4; i <= 4; i++ ) {
			CG_FillRect( endX + nx * i * 1.5f - 1.0f, endY + ny * i * 1.5f - 1.0f, 2.0f, 2.0f, col );
			CG_FillRect( begX + nx * i * 1.5f - 1.0f, begY + ny * i * 1.5f - 1.0f, 2.0f, 2.0f, col );
		}
	}

	// Compact Blade Mode readout (always shown while in Blade Mode, matching EVA Blade Mode overlay!)
	{
		const char *label = va( "BLADE MODE  %+.0f DEG%s", bm.rollDeg, bm.targetInRange ? "  [SLICE]" : "" );
		CG_DrawSmallStringColor( (int)( cx - 88.0f ), (int)( SCREEN_HEIGHT - 40.0f ), label, col );
	}
}
