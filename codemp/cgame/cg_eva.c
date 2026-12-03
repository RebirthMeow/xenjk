// xenjk: Playable EVA Unit-01 + choreographed +use boarding/activation sequence (client)

#include "cg_local.h"
#include "ui/menudef.h"
#include "ghoul2/G2.h"
#include "game/bg_eva.h"
#include "game/bg_blademode.h"

#define CG_EVA_MAX_SLOTS	4

typedef struct cgEvaSlot_s {
	qboolean	inUse;
	int			entNum;
	void		*ghoul2;
	int			boltHandR;
	int			boltEntryPlug;
	int			boltHeadEyes;
	int			lastClip;
	int			lastAttackTime;
	int			lastDrawnAttackTime;
	int			lastPhase;
	int			lastPhaseStart;
	int			lastHitCount;
	int			lastStepTime;
	int			stepToggle;
	qboolean	plugLockPlayed;
	qboolean	cockpitAlertPlayed;
	qboolean	chargePlayed;
	qboolean	wasAirborne;
	int			airStartTime;
	int			lastLandTime;
	int			lastSeenTime;
	// Cached latest world state for camera / HUD / cockpit cut-in
	vec3_t		origin;
	vec3_t		angles;
	vec3_t		pilotStartPos;
	float		scale;
	evaPhase_t	phase;
	int			phaseStartTime;
	int			pilotNum;
	float		saberFrac;
	float		horizSpeed;
	float		lastRunSpeedMult;
	float		plugClipPlane[4];	// Local-space RF_SLICE_PLANE clipping plug cleanly at dorsal socket!
	vec3_t		trailBase[6];		// Recent giant lightsaber emitter positions for luminous swing trail arc
	vec3_t		trailTip[6];
	int			trailCount;
	int			trailLastMs;
} cgEvaSlot_t;

typedef struct cgEvaState_s {
	qboolean	inited;
	cgEvaSlot_t	slots[CG_EVA_MAX_SLOTS];

	qhandle_t	cockpitModel;
	qhandle_t	entryPlugModel;
	qhandle_t	scaffoldModel;
	qhandle_t	saberHiltModel;
	qhandle_t	evaSkin;
	qhandle_t	shaderActive;
	qhandle_t	shaderInactive;
	qhandle_t	saberFlareShader;
	qhandle_t	lclSurfaceShader;
	qhandle_t	lclCausticShader;
	qhandle_t	lclBubbleShader;

	sfxHandle_t	sfxHatch;
	sfxHandle_t	sfxPlugLock;
	sfxHandle_t	sfxCockpitCpu;
	sfxHandle_t	sfxCockpitAlert;
	sfxHandle_t	sfxActivate;
	sfxHandle_t	sfxCharge;
	sfxHandle_t	sfxStep1;
	sfxHandle_t	sfxStep2;
	sfxHandle_t	sfxLand;
	sfxHandle_t	sfxSwing;
	sfxHandle_t	sfxShutdown;

	// Local player tracking
	int			localSlot;			// -1 if local player is not boarding/piloting an EVA
	int			nearbyParkedSlot;	// -1 if no parked EVA within +use range

	// Beat B cockpit cut-in pilot Ghoul2 duplicate (kept isolated from world player G2)
	void		*cockpitPilotG2;
	int			cockpitPilotNum;
	int			cockpitUpperAnim;

	// Screen shake impulse & crimson beam-hit damage flash
	float		shakeIntensity;
	int			shakeEndTime;
	int			damageFlashStart;
	int			damageFlashDuration;

	// Active Giant Saber-Spear throw / sky-carry / Star Destroyer hull pin tracking
	qboolean	spearActive;
	int			spearEntNum;
	int			spearPhase;
	int			spearLastPhase;
	int			spearPhaseStart;
	int			spearLastPhaseStart;
	int			spearPilotNum;
	float		spearScale;
	vec3_t		spearOrg;
	vec3_t		spearAng;
	vec3_t		spearHullHit;
	vec3_t		spearLaunchOrg;
	int			spearLastSeen;
} cgEvaState_t;

static cgEvaState_t cg_eva;

static void CG_Eva_TriggerShake( float intensity, int durationMs ) {
	if ( intensity > cg_eva.shakeIntensity || cg.time >= cg_eva.shakeEndTime ) {
		cg_eva.shakeIntensity = intensity;
	}
	if ( cg.time + durationMs > cg_eva.shakeEndTime ) {
		cg_eva.shakeEndTime = cg.time + durationMs;
	}
}

static void CG_Eva_EnsureAssets( void ) {
	if ( cg_eva.inited ) {
		return;
	}
	cg_eva.inited = qtrue;
	cg_eva.localSlot = -1;
	cg_eva.nearbyParkedSlot = -1;
	cg_eva.cockpitPilotNum = -1;
	cg_eva.spearLastPhase = -1;
	cg_eva.spearPilotNum = -1;

	cg_eva.cockpitModel = trap->R_RegisterModel( EVA_COCKPIT_MODEL_PATH );
	cg_eva.entryPlugModel = trap->R_RegisterModel( EVA_ENTRYPLUG_MODEL_PATH );
	cg_eva.scaffoldModel = trap->R_RegisterModel( EVA_SCAFFOLD_MODEL_PATH );
	cg_eva.saberHiltModel = trap->R_RegisterModel( "models/weapons2/saber/saber_w.md3" );
	cg_eva.evaSkin = trap->R_RegisterSkin( "models/players/eva01/model_default.skin" );
	cg_eva.shaderActive = trap->R_RegisterShader( EVA_SHADER_ACTIVE );
	cg_eva.shaderInactive = trap->R_RegisterShader( EVA_SHADER_INACTIVE );
	cg_eva.saberFlareShader = trap->R_RegisterShader( "gfx/effects/saberFlare" );
	cg_eva.lclSurfaceShader = trap->R_RegisterShader( "textures/eva/lcl_surface" );
	cg_eva.lclCausticShader = trap->R_RegisterShader( "textures/eva/lcl_caustic" );
	cg_eva.lclBubbleShader = trap->R_RegisterShader( "textures/eva/lcl_bubble" );

	cg_eva.sfxHatch = trap->S_RegisterSound( "sound/eva/hatch.wav" );
	cg_eva.sfxPlugLock = trap->S_RegisterSound( "sound/eva/plug_lock.wav" );
	cg_eva.sfxCockpitCpu = trap->S_RegisterSound( "sound/eva/cockpit_cpu.wav" );
	cg_eva.sfxCockpitAlert = trap->S_RegisterSound( "sound/eva/cockpit_alert.wav" );
	cg_eva.sfxActivate = trap->S_RegisterSound( "sound/eva/activate.wav" );
	cg_eva.sfxCharge = trap->S_RegisterSound( "sound/eva/charge.wav" );
	cg_eva.sfxStep1 = trap->S_RegisterSound( "sound/eva/step1.wav" );
	cg_eva.sfxStep2 = trap->S_RegisterSound( "sound/eva/step2.wav" );
	cg_eva.sfxLand = trap->S_RegisterSound( "sound/eva/land.wav" );
	cg_eva.sfxSwing = trap->S_RegisterSound( "sound/eva/swing.wav" );
	cg_eva.sfxShutdown = trap->S_RegisterSound( "sound/eva/shutdown.wav" );
}

void CG_Eva_Init( void ) {
	memset( &cg_eva, 0, sizeof( cg_eva ) );
	cg_eva.localSlot = -1;
	cg_eva.nearbyParkedSlot = -1;
	cg_eva.cockpitPilotNum = -1;
	cg_eva.spearLastPhase = -1;
	cg_eva.spearPilotNum = -1;
}

void CG_Eva_Shutdown( void ) {
	int i;
	for ( i = 0; i < CG_EVA_MAX_SLOTS; i++ ) {
		if ( cg_eva.slots[i].ghoul2 ) {
			trap->G2API_CleanGhoul2Models( &cg_eva.slots[i].ghoul2 );
		}
	}
	if ( cg_eva.cockpitPilotG2 ) {
		trap->G2API_CleanGhoul2Models( &cg_eva.cockpitPilotG2 );
	}
	memset( &cg_eva, 0, sizeof( cg_eva ) );
	cg_eva.localSlot = -1;
	cg_eva.nearbyParkedSlot = -1;
	cg_eva.cockpitPilotNum = -1;
	cg_eva.spearLastPhase = -1;
	cg_eva.spearPilotNum = -1;
}

static cgEvaSlot_t *CG_Eva_GetSlot( int entNum ) {
	int i, freeIdx = -1;
	for ( i = 0; i < CG_EVA_MAX_SLOTS; i++ ) {
		if ( cg_eva.slots[i].inUse && cg_eva.slots[i].entNum == entNum ) {
			return &cg_eva.slots[i];
		}
		if ( !cg_eva.slots[i].inUse && freeIdx < 0 ) {
			freeIdx = i;
		}
	}
	if ( freeIdx < 0 ) {
		// Evict oldest unseen slot
		int oldestTime = 0x7fffffff;
		freeIdx = 0;
		for ( i = 0; i < CG_EVA_MAX_SLOTS; i++ ) {
			if ( cg_eva.slots[i].lastSeenTime < oldestTime ) {
				oldestTime = cg_eva.slots[i].lastSeenTime;
				freeIdx = i;
			}
		}
		if ( cg_eva.slots[freeIdx].ghoul2 ) {
			trap->G2API_CleanGhoul2Models( &cg_eva.slots[freeIdx].ghoul2 );
		}
	}
	memset( &cg_eva.slots[freeIdx], 0, sizeof( cgEvaSlot_t ) );
	cg_eva.slots[freeIdx].inUse = qtrue;
	cg_eva.slots[freeIdx].entNum = entNum;
	cg_eva.slots[freeIdx].boltHandR = -1;
	cg_eva.slots[freeIdx].boltEntryPlug = -1;
	cg_eva.slots[freeIdx].boltHeadEyes = -1;
	cg_eva.slots[freeIdx].lastClip = -1;
	cg_eva.slots[freeIdx].lastPhase = -1;
	cg_eva.slots[freeIdx].lastHitCount = -1;
	return &cg_eva.slots[freeIdx];
}

static void CG_Eva_EnsureGhoul2( cgEvaSlot_t *slot ) {
	if ( slot->ghoul2 && trap->G2_HaveWeGhoul2Models( slot->ghoul2 ) ) {
		return;
	}
	if ( slot->ghoul2 ) {
		trap->G2API_CleanGhoul2Models( &slot->ghoul2 );
	}
	if ( trap->G2API_InitGhoul2Model( &slot->ghoul2, EVA_MODEL_PATH, 0, cg_eva.evaSkin, 0, 0, 0 ) >= 0 ) {
		if ( cg_eva.evaSkin ) {
			trap->G2API_SetSkin( slot->ghoul2, 0, cg_eva.evaSkin, cg_eva.evaSkin );
		}
		slot->boltHandR = trap->G2API_AddBolt( slot->ghoul2, 0, "*r_hand" );
		slot->boltEntryPlug = trap->G2API_AddBolt( slot->ghoul2, 0, "*entry_plug" );
		slot->boltHeadEyes = trap->G2API_AddBolt( slot->ghoul2, 0, "*head_eyes" );
		slot->lastClip = -1;
	}
}

static qboolean CG_Eva_IsAttackClip( int clipIdx ) {
	return ( clipIdx == EVA_CLIP_ATTACK1 || clipIdx == EVA_CLIP_ATTACK2 || clipIdx == EVA_CLIP_ATTACK_HEAVY ||
	         clipIdx == EVA_CLIP_ATTACK_DIAG_DOWN || clipIdx == EVA_CLIP_ATTACK_DIAG_UP || clipIdx == EVA_CLIP_ATTACK_VERT )
		? qtrue : qfalse;
}

static void CG_Eva_SetClip( cgEvaSlot_t *slot, int clipIdx, int blendMs, float speedMult ) {
	const evaClipRange_t *r;
	int flags;
	float speed;

	if ( !slot->ghoul2 || clipIdx < 0 || clipIdx >= EVA_CLIP_COUNT ) {
		return;
	}
	r = &evaClipTable[clipIdx];
	flags = r->loop ? BONE_ANIM_OVERRIDE_LOOP : BONE_ANIM_OVERRIDE_FREEZE;
	if ( blendMs > 0 ) {
		flags |= BONE_ANIM_BLEND;
	}
	speed = ( r->fps / 20.0f ) * speedMult; // Ghoul2 base tick is 20 fps
	trap->G2API_SetBoneAnim( slot->ghoul2, 0, "model_root",
		r->startFrame, r->startFrame + r->numFrames,
		flags, speed, cg.time, (float)r->startFrame, blendMs );
	slot->lastClip = clipIdx;
}

static void CG_Eva_AddBladeQuad( const vec3_t start, const vec3_t end, float radius,
	qhandle_t shader, byte r, byte g, byte b, byte a ) {
	vec3_t mid, toCam, bladeDir, side;
	polyVert_t verts[4];
	int i;

	VectorAdd( start, end, mid );
	VectorScale( mid, 0.5f, mid );
	VectorSubtract( cg.refdef.vieworg, mid, toCam );
	VectorSubtract( end, start, bladeDir );
	if ( VectorNormalize( bladeDir ) < 0.001f ) {
		return;
	}
	CrossProduct( toCam, bladeDir, side );
	if ( VectorNormalize( side ) < 0.001f ) {
		VectorSet( side, 0.0f, 0.0f, 1.0f );
	}

	VectorMA( start, -radius, side, verts[0].xyz );
	verts[0].st[0] = 0.0f; verts[0].st[1] = 0.0f;
	VectorMA( start,  radius, side, verts[1].xyz );
	verts[1].st[0] = 1.0f; verts[1].st[1] = 0.0f;
	VectorMA( end,    radius, side, verts[2].xyz );
	verts[2].st[0] = 1.0f; verts[2].st[1] = 1.0f;
	VectorMA( end,   -radius, side, verts[3].xyz );
	verts[3].st[0] = 0.0f; verts[3].st[1] = 1.0f;

	for ( i = 0; i < 4; i++ ) {
		verts[i].modulate[0] = r;
		verts[i].modulate[1] = g;
		verts[i].modulate[2] = b;
		verts[i].modulate[3] = a;
	}
	trap->R_AddPolysToScene( shader, 4, verts, 1 );
}

static void CG_Eva_GetSaberPalette( qhandle_t *glowShader, qhandle_t *coreShader, float *lr, float *lg, float *lb ) {
	// Pick saber glow/core shader from cg_evaSaberColor (default 1 = EVA Unit-01 neon green!)
	switch ( cg_evaSaberColor.integer ) {
	case 0: // Blue
		*glowShader = cgs.media.blueSaberGlowShader;
		*coreShader = cgs.media.blueSaberCoreShader;
		*lr = 0.25f; *lg = 0.55f; *lb = 1.0f;
		break;
	case 2: // Red
		*glowShader = cgs.media.redSaberGlowShader;
		*coreShader = cgs.media.redSaberCoreShader;
		*lr = 1.0f; *lg = 0.2f; *lb = 0.2f;
		break;
	case 3: // Purple (Unit-01 armor match!)
		*glowShader = cgs.media.purpleSaberGlowShader;
		*coreShader = cgs.media.purpleSaberCoreShader;
		*lr = 0.78f; *lg = 0.28f; *lb = 1.0f;
		break;
	case 4: // Orange
		*glowShader = cgs.media.orangeSaberGlowShader;
		*coreShader = cgs.media.orangeSaberCoreShader;
		*lr = 1.0f; *lg = 0.55f; *lb = 0.15f;
		break;
	case 5: // Yellow
		*glowShader = cgs.media.yellowSaberGlowShader;
		*coreShader = cgs.media.yellowSaberCoreShader;
		*lr = 1.0f; *lg = 0.92f; *lb = 0.25f;
		break;
	default: // 1: Neon EVA Green!
		*glowShader = cgs.media.greenSaberGlowShader;
		*coreShader = cgs.media.greenSaberCoreShader;
		*lr = 0.25f; *lg = 1.0f; *lb = 0.35f;
		break;
	}
}

static void CG_Eva_DrawShockwaveRing( const vec3_t center, const vec3_t axisDir,
	float radius, float thickness, qhandle_t shader, byte r, byte g, byte b, byte a ) {
	const int segs = 24;
	vec3_t ax, refV, u, v;
	float rIn, rOut;
	int i;

	if ( radius <= 1.0f || thickness <= 0.1f || a == 0 ) {
		return;
	}
	VectorCopy( axisDir, ax );
	if ( VectorNormalize( ax ) < 0.001f ) {
		VectorSet( ax, 0.0f, 0.0f, 1.0f );
	}
	if ( fabsf( ax[2] ) < 0.92f ) {
		VectorSet( refV, 0.0f, 0.0f, 1.0f );
	} else {
		VectorSet( refV, 1.0f, 0.0f, 0.0f );
	}
	CrossProduct( ax, refV, u );
	VectorNormalize( u );
	CrossProduct( ax, u, v );
	VectorNormalize( v );

	rIn = Q_max( 0.5f, radius - thickness * 0.5f );
	rOut = radius + thickness * 0.5f;

	for ( i = 0; i < segs; i++ ) {
		float a0 = ( (float)i / (float)segs ) * ( 2.0f * (float)M_PI );
		float a1 = ( (float)( i + 1 ) / (float)segs ) * ( 2.0f * (float)M_PI );
		float c0 = cosf( a0 ), s0 = sinf( a0 );
		float c1 = cosf( a1 ), s1 = sinf( a1 );
		vec3_t d0, d1;
		polyVert_t q[4], qr[4];
		int k;

		VectorScale( u, c0, d0 );
		VectorMA( d0, s0, v, d0 );
		VectorScale( u, c1, d1 );
		VectorMA( d1, s1, v, d1 );

		VectorMA( center, rIn,  d0, q[0].xyz ); q[0].st[0] = 0.0f; q[0].st[1] = 0.0f;
		VectorMA( center, rOut, d0, q[1].xyz ); q[1].st[0] = 1.0f; q[1].st[1] = 0.0f;
		VectorMA( center, rOut, d1, q[2].xyz ); q[2].st[0] = 1.0f; q[2].st[1] = 1.0f;
		VectorMA( center, rIn,  d1, q[3].xyz ); q[3].st[0] = 0.0f; q[3].st[1] = 1.0f;

		for ( k = 0; k < 4; k++ ) {
			q[k].modulate[0] = r;
			q[k].modulate[1] = g;
			q[k].modulate[2] = b;
			q[k].modulate[3] = a;
		}
		trap->R_AddPolysToScene( shader, 4, q, 1 );
		qr[0] = q[3]; qr[1] = q[2]; qr[2] = q[1]; qr[3] = q[0];
		trap->R_AddPolysToScene( shader, 4, qr, 1 );
	}
}

// Render authentic JKA 3D lightsaber hilt (models/weapons2/saber/saber_w.md3) scaled up to giant EVA size.
// Local MD3 axis: pommel at z=-9.23, hand grip (tag_parent) at z=0, blade emitter (tag_blade1) at z=+4.35 along +Z.
static void CG_Eva_DrawSaberHiltModel( const vec3_t hiltOrg, const vec3_t bladeDir, const vec3_t rollHint, float hiltScale ) {
	refEntity_t ent;
	vec3_t dir, axisX, axisY, refUp;

	if ( !cg_eva.saberHiltModel ) {
		return;
	}
	VectorCopy( bladeDir, dir );
	if ( VectorNormalize( dir ) < 0.001f ) {
		VectorSet( dir, 0.0f, 0.0f, 1.0f );
	}

	if ( rollHint ) {
		float d = DotProduct( rollHint, dir );
		VectorMA( rollHint, -d, dir, axisX );
		if ( VectorNormalize( axisX ) < 0.001f ) {
			rollHint = NULL;
		}
	}
	if ( !rollHint ) {
		if ( fabsf( dir[2] ) > 0.92f ) {
			VectorSet( refUp, 1.0f, 0.0f, 0.0f );
		} else {
			VectorSet( refUp, 0.0f, 0.0f, 1.0f );
		}
		CrossProduct( refUp, dir, axisX );
		VectorNormalize( axisX );
	}
	// Right-handed basis: axisX x axisY = dir (+Z)
	CrossProduct( dir, axisX, axisY );
	VectorNormalize( axisY );

	memset( &ent, 0, sizeof( ent ) );
	ent.reType = RT_MODEL;
	ent.hModel = cg_eva.saberHiltModel;
	VectorCopy( hiltOrg, ent.origin );
	VectorCopy( hiltOrg, ent.oldorigin );
	VectorScale( axisX, hiltScale, ent.axis[0] );
	VectorScale( axisY, hiltScale, ent.axis[1] );
	VectorScale( dir,   hiltScale, ent.axis[2] );
	ent.nonNormalizedAxes = qtrue;
	ent.shaderRGBA[0] = ent.shaderRGBA[1] = ent.shaderRGBA[2] = ent.shaderRGBA[3] = 255;
	trap->R_AddRefEntityToScene( &ent );
}

static void CG_Eva_DrawGiantSpear( centity_t *cent ) {
	entityState_t *es = &cent->currentState;
	evaSpearPhase_t phase = (evaSpearPhase_t)es->generic1;
	float scale = EVA_SCALE_DECODE( es->iModelScale );
	int elapsed = cg.time - es->time;
	vec3_t dir, hiltOrg, hiltBack, emitterPos, bladeTip, wakeTail;
	qhandle_t glowShader, coreShader;
	float lr, lg, lb, hiltScale;
	refEntity_t flare;

	if ( elapsed < 0 ) elapsed = 0;
	CG_Eva_GetSaberPalette( &glowShader, &coreShader, &lr, &lg, &lb );
	AngleVectors( cent->lerpAngles, dir, NULL, NULL );
	if ( VectorNormalize( dir ) < 0.001f ) {
		VectorSet( dir, 1.0f, 0.0f, 0.0f );
	}

	// Giant thrown EVA lightsaber-spear with real 3D JKA lightsaber hilt (saber_w.md3)
	hiltScale = 1.35f * scale;
	if ( phase == EVA_SPEAR_PINNED ) {
		VectorMA( cent->lerpOrigin, -24.0f * scale, dir, emitterPos );
		VectorMA( cent->lerpOrigin,  52.0f * scale, dir, bladeTip );
	} else {
		VectorMA( cent->lerpOrigin, -20.0f * scale, dir, emitterPos );
		VectorMA( cent->lerpOrigin,  50.0f * scale, dir, bladeTip );
	}
	VectorMA( emitterPos, -4.35f * hiltScale, dir, hiltOrg );
	VectorMA( hiltOrg, -9.23f * hiltScale, dir, hiltBack );

	// Real 3D metallic JKA saber hilt + sleek blazing neon-green lightsaber spear shaft
	if ( cg_eva.saberHiltModel ) {
		CG_Eva_DrawSaberHiltModel( hiltOrg, dir, NULL, hiltScale );
	} else {
		CG_Eva_AddBladeQuad( hiltBack, emitterPos, 2.5f * scale, cgs.media.whiteShader, 56, 62, 74, 255 );
	}
	CG_Eva_AddBladeQuad( emitterPos, bladeTip, 4.8f * scale, glowShader, 255, 255, 255, 210 );
	CG_Eva_AddBladeQuad( emitterPos, bladeTip, 2.7f * scale, glowShader, 255, 255, 255, 255 );
	CG_Eva_AddBladeQuad( emitterPos, bladeTip, 1.35f * scale, coreShader, 255, 255, 255, 255 );

	// Emitter & tip plasma flares (keep emitter flare crisp when pinned so 3D metallic hilt stays readable!)
	if ( cg_eva.saberFlareShader ) {
		memset( &flare, 0, sizeof( flare ) );
		flare.reType = RT_SPRITE;
		VectorCopy( emitterPos, flare.origin );
		flare.radius = ( ( phase == EVA_SPEAR_PINNED ? 2.4f : 4.2f ) + 0.7f * sinf( (float)cg.time * 0.04f ) ) * scale;
		flare.customShader = cg_eva.saberFlareShader;
		flare.shaderRGBA[0] = (byte)( lr * 255.0f );
		flare.shaderRGBA[1] = (byte)( lg * 255.0f );
		flare.shaderRGBA[2] = (byte)( lb * 255.0f );
		flare.shaderRGBA[3] = 255;
		trap->R_AddRefEntityToScene( &flare );

		VectorCopy( bladeTip, flare.origin );
		flare.radius = ( 5.5f + 1.4f * cosf( (float)cg.time * 0.045f ) ) * scale;
		trap->R_AddRefEntityToScene( &flare );
	}

	if ( phase == EVA_SPEAR_FLY || phase == EVA_SPEAR_CARRY ) {
		// High-velocity emerald plasma wake trail & supersonic Mach shockwave cones!
		float wakeLen = ( phase == EVA_SPEAR_CARRY ) ? ( 175.0f * scale ) : ( 125.0f * scale );
		int rIdx;

		VectorMA( hiltBack, -wakeLen, dir, wakeTail );
		CG_Eva_AddBladeQuad( wakeTail, hiltBack, 7.5f * scale, glowShader,
			(byte)( lr * 255.0f ), (byte)( lg * 255.0f ), (byte)( lb * 255.0f ), 155 );
		CG_Eva_AddBladeQuad( wakeTail, hiltBack, 2.6f * scale, coreShader, 225, 255, 235, 210 );

		for ( rIdx = 0; rIdx < 3; rIdx++ ) {
			vec3_t ringPos;
			float phaseOff = fmodf( (float)cg.time * 0.0045f + (float)rIdx * 0.333f, 1.0f );
			float along = ( 30.0f - phaseOff * 95.0f ) * scale;
			float rad = ( ( phase == EVA_SPEAR_CARRY ) ? 18.0f : 10.0f ) * scale * ( 0.45f + 0.95f * phaseOff );
			float thick = ( 3.2f + 2.8f * phaseOff ) * scale;
			byte alpha = (byte)( 215.0f * ( 1.0f - phaseOff ) );
			VectorMA( cent->lerpOrigin, along, dir, ringPos );
			CG_Eva_DrawShockwaveRing( ringPos, dir, rad, thick, glowShader,
				(byte)( lr * 255.0f ), (byte)( lg * 255.0f ), (byte)( lb * 255.0f ), alpha );
		}

		trap->R_AddLightToScene( cent->lerpOrigin, 28.0f * scale, lr * 0.85f, lg * 0.85f, lb * 0.85f );
	} else if ( phase == EVA_SPEAR_PINNED ) {
		// Colossal Star Destroyer ventral hull impact shockwave rings + molten hull entry scar!
		vec3_t hullHit, hullNormal;
		VectorCopy( es->origin2, hullHit );
		VectorSet( hullNormal, 0.0f, 0.0f, -1.0f );

		if ( elapsed < 2200 ) {
			float t = (float)elapsed / 2200.0f;
			float ease = 1.0f - ( 1.0f - t ) * ( 1.0f - t );
			float r1 = ( 20.0f + 145.0f * ease ) * scale;
			float th1 = ( 16.0f * ( 1.0f - 0.50f * t ) ) * scale;
			byte a1 = (byte)( 250.0f * ( 1.0f - t ) );
			CG_Eva_DrawShockwaveRing( hullHit, hullNormal, r1, th1, glowShader,
				(byte)( lr * 255.0f ), (byte)( lg * 255.0f ), (byte)( lb * 255.0f ), a1 );
			CG_Eva_DrawShockwaveRing( hullHit, hullNormal, r1 * 0.92f, th1 * 0.45f, coreShader,
				235, 255, 240, a1 );

			if ( elapsed > 120 && elapsed < 1650 ) {
				float t2 = (float)( elapsed - 120 ) / 1530.0f;
				float e2 = 1.0f - ( 1.0f - t2 ) * ( 1.0f - t2 );
				float r2 = ( 14.0f + 96.0f * e2 ) * scale;
				float th2 = ( 11.0f * ( 1.0f - 0.5f * t2 ) ) * scale;
				byte a2 = (byte)( 230.0f * ( 1.0f - t2 ) );
				CG_Eva_DrawShockwaveRing( hullHit, dir, r2, th2, glowShader,
					(byte)( lr * 255.0f ), (byte)( lg * 255.0f ), (byte)( lb * 255.0f ), a2 );
			}
		}

		// Initial blinding emerald-white hull impact flash + persistent molten entry point glow
		if ( cg_eva.saberFlareShader ) {
			memset( &flare, 0, sizeof( flare ) );
			flare.reType = RT_SPRITE;
			VectorCopy( hullHit, flare.origin );
			flare.customShader = cg_eva.saberFlareShader;
			if ( elapsed < 520 ) {
				float ft = 1.0f - (float)elapsed / 520.0f;
				flare.radius = ( 18.0f + 46.0f * ft ) * scale;
				flare.shaderRGBA[0] = 210;
				flare.shaderRGBA[1] = 255;
				flare.shaderRGBA[2] = 225;
				flare.shaderRGBA[3] = 255;
			} else {
				flare.radius = ( 10.0f + 2.2f * sinf( (float)cg.time * 0.03f ) ) * scale;
				flare.shaderRGBA[0] = (byte)( lr * 255.0f );
				flare.shaderRGBA[1] = (byte)( lg * 255.0f );
				flare.shaderRGBA[2] = (byte)( lb * 255.0f );
				flare.shaderRGBA[3] = 230;
			}
			trap->R_AddRefEntityToScene( &flare );
		}

		// Tight emerald burn light at Star Destroyer hull penetration (radius kept crisp so Gojira & hull keep detail)
		trap->R_AddLightToScene( hullHit, ( elapsed < 500 ? 28.0f : 12.0f ) * scale,
			lr * 0.72f, lg * 0.72f, lb * 0.72f );
	}
}

static void CG_Eva_DrawGiantLightsaber( cgEvaSlot_t *slot, const vec3_t handOrg, const vec3_t bladeDir,
	const vec3_t rollHint, float scale, float extendFrac ) {
	vec3_t hiltStart, emitterPos, bladeEnd, midPt;
	qhandle_t glowShader, coreShader;
	float lr, lg, lb, hiltScale;
	float bladeLen;
	refEntity_t flare;

	if ( extendFrac <= 0.01f ) {
		return;
	}

	CG_Eva_GetSaberPalette( &glowShader, &coreShader, &lr, &lg, &lb );

	// Real 3D JKA lightsaber hilt (models/weapons2/saber/saber_w.md3) centered naturally in EVA's right palm
	// (shift +2.4 local units forward so EVA grips the center of the ribbed handle rather than right under the emitter)
	hiltScale = 0.94f * scale;
	{
		vec3_t hiltOrg;
		VectorMA( handOrg, 2.4f * hiltScale, bladeDir, hiltOrg );
		VectorMA( hiltOrg, 4.35f * hiltScale, bladeDir, emitterPos );
		if ( cg_eva.saberHiltModel ) {
			CG_Eva_DrawSaberHiltModel( hiltOrg, bladeDir, rollHint, hiltScale );
		} else {
			VectorMA( handOrg, -4.5f * scale, bladeDir, hiltStart );
			CG_Eva_AddBladeQuad( hiltStart, emitterPos, 1.35f * scale, cgs.media.whiteShader, 58, 62, 72, 255 );
		}
	}

	// Giant glowing lightsaber blade emerging directly from the 3D emitter shroud!
	bladeLen = 48.0f * scale * extendFrac;
	VectorMA( emitterPos, bladeLen, bladeDir, bladeEnd );

	// Outer aura glow + mid glow + blazing white core (matched to emitter throat so 3D hilt stays crisp)
	CG_Eva_AddBladeQuad( emitterPos, bladeEnd, 3.1f * scale, glowShader, 255, 255, 255, 190 );
	CG_Eva_AddBladeQuad( emitterPos, bladeEnd, 1.85f * scale, glowShader, 255, 255, 255, 255 );
	CG_Eva_AddBladeQuad( emitterPos, bladeEnd, 0.95f * scale, coreShader, 255, 255, 255, 255 );

	// Luminous giant lightsaber sweep trail ribbon (makes every directional slash arc unmistakable!)
	if ( slot && extendFrac > 0.85f ) {
		int i;
		qboolean inBM = ( cg.predictedPlayerState.eFlags & EF_BLADEMODE ) ? qtrue : qfalse;
		if ( slot->trailCount == 0 || cg.time < slot->trailLastMs || cg.time - slot->trailLastMs >= 16 ) {
			if ( cg.time < slot->trailLastMs || cg.time - slot->trailLastMs > 300 ) {
				slot->trailCount = 0;
			}
			for ( i = 5; i > 0; i-- ) {
				VectorCopy( slot->trailBase[i - 1], slot->trailBase[i] );
				VectorCopy( slot->trailTip[i - 1], slot->trailTip[i] );
			}
			VectorCopy( emitterPos, slot->trailBase[0] );
			VectorCopy( bladeEnd, slot->trailTip[0] );
			if ( slot->trailCount < 6 ) {
				slot->trailCount++;
			}
			slot->trailLastMs = cg.time;
		}
		for ( i = 0; i < slot->trailCount - 1; i++ ) {
			float tipMove = Distance( slot->trailTip[i], slot->trailTip[i + 1] );
			if ( tipMove > 2.5f * scale ) {
				polyVert_t q[4], qr[4];
				float fade = 1.0f - (float)i / (float)slot->trailCount;
				byte a = (byte)( ( inBM ? 110.0f : 145.0f ) * fade * fade );
				int k;
				VectorCopy( slot->trailBase[i],     q[0].xyz ); q[0].st[0] = 0.0f; q[0].st[1] = 0.0f;
				VectorCopy( slot->trailTip[i],      q[1].xyz ); q[1].st[0] = 1.0f; q[1].st[1] = 0.0f;
				VectorCopy( slot->trailTip[i + 1],  q[2].xyz ); q[2].st[0] = 1.0f; q[2].st[1] = 1.0f;
				VectorCopy( slot->trailBase[i + 1], q[3].xyz ); q[3].st[0] = 0.0f; q[3].st[1] = 1.0f;
				for ( k = 0; k < 4; k++ ) {
					q[k].modulate[0] = (byte)( lr * 255.0f );
					q[k].modulate[1] = (byte)( lg * 255.0f );
					q[k].modulate[2] = (byte)( lb * 255.0f );
					q[k].modulate[3] = ( k == 0 || k == 3 ) ? (byte)( a / 3 ) : a;
				}
				trap->R_AddPolysToScene( glowShader, 4, q, 1 );
				qr[0] = q[3]; qr[1] = q[2]; qr[2] = q[1]; qr[3] = q[0];
				trap->R_AddPolysToScene( glowShader, 4, qr, 1 );
			}
		}
	}

	// Emitter ignition flare sprite
	if ( cg_eva.saberFlareShader ) {
		memset( &flare, 0, sizeof( flare ) );
		flare.reType = RT_SPRITE;
		VectorCopy( emitterPos, flare.origin );
		flare.radius = ( 2.6f + 0.8f * sinf( (float)cg.time * 0.03f ) ) * scale;
		flare.customShader = cg_eva.saberFlareShader;
		flare.shaderRGBA[0] = (byte)( lr * 255.0f );
		flare.shaderRGBA[1] = (byte)( lg * 255.0f );
		flare.shaderRGBA[2] = (byte)( lb * 255.0f );
		flare.shaderRGBA[3] = 255;
		trap->R_AddRefEntityToScene( &flare );
	}

	// Balanced dynamic light illuminating EVA & surroundings without blowing out armor
	VectorAdd( emitterPos, bladeEnd, midPt );
	VectorScale( midPt, 0.5f, midPt );
	trap->R_AddLightToScene( midPt, 22.0f * scale, lr * 0.75f, lg * 0.75f, lb * 0.75f );
	(void)slot;
}

static void CG_Eva_DrawEntryPlug( cgEvaSlot_t *slot, const vec3_t evaOrg, const vec3_t evaAng,
	float scale, evaPhase_t phase, int elapsedMs ) {
	mdxaBone_t boltMat;
	vec3_t scaleVec, boltOrg, boltFwd, boltLeft, boltUp, plugOrg;
	refEntity_t plug;
	float slideFrac;

	if ( !cg_eva.entryPlugModel || !slot->ghoul2 ) {
		return;
	}
	// When parked, Entry Plug is ALREADY extended & open (1.0) in the NERV loader rail!
	slideFrac = ( phase == EVA_PHASE_PARKED ) ? 1.0f : BG_EvaPlugSlideFrac( elapsedMs );
	if ( slideFrac <= 0.01f ) {
		return;
	}

	// Use live Ghoul2 dorsal port origin (tracks EVA's chest breathing) + exact vertical spine-aligned rail axis
	// (-0.12*fwd + 0.993*up) matching the olive-green "1" loader sleeve in scaffolding.md3 100% coaxially (| into |)!
	VectorSet( scaleVec, scale, scale, scale );
	if ( slot->boltEntryPlug >= 0 &&
		trap->G2API_GetBoltMatrix( slot->ghoul2, 0, slot->boltEntryPlug, &boltMat,
			evaAng, evaOrg, cg.time, cgs.gameModels, scaleVec ) ) {
		BG_GiveMeVectorFromMatrix( &boltMat, ORIGIN, boltOrg );
	} else {
		BG_EvaParkedNapePos( evaOrg, evaAng[YAW], scale, boltOrg );
	}
	{
		vec3_t fwd, worldUp;
		AngleVectors( evaAng, fwd, NULL, NULL );
		VectorScale( fwd, -0.12f, boltFwd );
		boltFwd[2] = 0.993f;
		VectorNormalize( boltFwd );
		CrossProduct( fwd, boltFwd, boltLeft );
		VectorNormalize( boltLeft );
		CrossProduct( boltFwd, boltLeft, boltUp );
		VectorNormalize( boltUp );
	}

	// Anime slim Entry Plug is 11.5 base units long (x=0 tip entering spine -> x=11.5 tail inside green "1" sleeve).
	// slideFrac=1.0 -> slideOff=-1.5 (tip seated cleanly inside circular dorsal port, 10u white cigar up into green sleeve!)
	// slideFrac=0.0 -> slideOff=-11.5 (100% retracted inside spine).
	// Hardware RF_SLICE_PLANE clips cleanly right at the circular port mouth (-slideOff - 0.15f) so the plug enters
	// purely inside the dark circular opening and NEVER overlaps the spine armor plates below the port!
	{
		float slideOff = -11.5f + 10.0f * slideFrac;
		uintptr_t planePtr;
		VectorMA( boltOrg, slideOff * scale, boltFwd, plugOrg );

		slot->plugClipPlane[0] = 1.0f;
		slot->plugClipPlane[1] = 0.0f;
		slot->plugClipPlane[2] = 0.0f;
		slot->plugClipPlane[3] = -slideOff - 0.15f;

		memset( &plug, 0, sizeof( plug ) );
		plug.reType = RT_MODEL;
		plug.hModel = cg_eva.entryPlugModel;
		VectorCopy( plugOrg, plug.origin );
		VectorCopy( plugOrg, plug.oldorigin );
		VectorCopy( boltFwd, plug.axis[0] );
		VectorCopy( boltLeft, plug.axis[1] );
		VectorCopy( boltUp, plug.axis[2] );
		VectorScale( plug.axis[0], scale, plug.axis[0] );
		VectorScale( plug.axis[1], scale, plug.axis[1] );
		VectorScale( plug.axis[2], scale, plug.axis[2] );
		plug.nonNormalizedAxes = qtrue;
		plug.renderfx = RF_SLICE_PLANE;
		planePtr = (uintptr_t)slot->plugClipPlane;
		plug.data.slice.planesLo = (unsigned int)( planePtr & 0xffffffffu );
		plug.data.slice.planesHi = (unsigned int)( ( planePtr >> 32 ) & 0xffffffffu );
		plug.data.slice.planeCount = 1;
		plug.data.slice.searWidth = 0.0f;
		plug.data.slice.searHeat = 0.0f;
		plug.shaderRGBA[0] = plug.shaderRGBA[1] = plug.shaderRGBA[2] = plug.shaderRGBA[3] = 255;
		trap->R_AddRefEntityToScene( &plug );
	}

	// Warm amber hatch glow while plug is open waiting for pilot entry
	if ( phase == EVA_PHASE_PARKED || ( phase == EVA_PHASE_BOARD_LEAP && elapsedMs < 1180 ) ) {
		vec3_t lightPos;
		VectorMA( plugOrg, 5.5f * scale, boltFwd, lightPos );
		trap->R_AddLightToScene( lightPos, 16.0f * scale, 1.0f, 0.55f, 0.14f );
	}

	// Beat A: Render Tifa's taut wrist grapple cable shooting up to the open Entry Plug hatch!
	if ( phase == EVA_PHASE_BOARD_LEAP ) {
		vec3_t hatchAnchor, pilotPos, wristPos, cableEnd;
		float cableFrac = 0.0f;

		VectorMA( plugOrg, 6.2f * scale, boltFwd, hatchAnchor );
		BG_EvaPilotGrapplePos( slot->pilotStartPos, hatchAnchor, elapsedMs, scale, pilotPos, &cableFrac );
		if ( cableFrac > 0.01f ) {
			VectorCopy( pilotPos, wristPos );
			wristPos[2] += 26.0f;
			VectorSubtract( hatchAnchor, wristPos, cableEnd );
			VectorMA( wristPos, cableFrac, cableEnd, cableEnd );

			CG_Eva_AddBladeQuad( wristPos, cableEnd, Q_max( 2.2f, 0.28f * scale ), cgs.media.blueSaberGlowShader, 160, 235, 255, 195 );
			CG_Eva_AddBladeQuad( wristPos, cableEnd, Q_max( 0.95f, 0.12f * scale ), cgs.media.whiteShader, 240, 248, 255, 255 );

			if ( cableFrac >= 0.98f && cg_eva.saberFlareShader ) {
				refEntity_t spk;
				memset( &spk, 0, sizeof( spk ) );
				spk.reType = RT_SPRITE;
				VectorCopy( hatchAnchor, spk.origin );
				spk.radius = 8.0f + 2.5f * sinf( (float)cg.time * 0.05f );
				spk.customShader = cg_eva.saberFlareShader;
				spk.shaderRGBA[0] = 180;
				spk.shaderRGBA[1] = 240;
				spk.shaderRGBA[2] = 255;
				spk.shaderRGBA[3] = 255;
				trap->R_AddRefEntityToScene( &spk );
			}
		}
	}
}

void CG_Eva_Frame( void ) {
	int i;
	int localClient;
	float bestParkedDist = 999999.0f;
	qboolean spearFound = qfalse;

	CG_Eva_EnsureAssets();
	cg_eva.localSlot = -1;
	cg_eva.nearbyParkedSlot = -1;

	if ( !cg.snap ) {
		return;
	}
	localClient = cg.snap->ps.clientNum;

	for ( i = 0; i < cg.snap->numEntities; i++ ) {
		entityState_t *es = &cg.snap->entities[i];
		centity_t *cent;
		cgEvaSlot_t *slot;
		evaPhase_t phase;
		int elapsed;
		qboolean isLocal;

		if ( es->eType != ET_GENERAL ) {
			continue;
		}
		if ( es->weapon == EVA_SPEAR_WEAPON_TAG ) {
			evaSpearPhase_t sPhase = (evaSpearPhase_t)es->generic1;
			vec3_t livePos;
			BG_EvaluateTrajectory( &es->pos, cg.time, livePos );
			spearFound = qtrue;
			cg_eva.spearActive = qtrue;
			cg_eva.spearEntNum = es->number;
			cg_eva.spearPhase = (int)sPhase;
			cg_eva.spearPhaseStart = es->time;
			cg_eva.spearPilotNum = ( es->otherEntityNum < MAX_CLIENTS ) ? es->otherEntityNum : -1;
			cg_eva.spearScale = EVA_SCALE_DECODE( es->iModelScale );
			VectorCopy( livePos, cg_eva.spearOrg );
			VectorCopy( es->angles, cg_eva.spearAng );
			VectorCopy( es->origin2, cg_eva.spearHullHit );
			cg_eva.spearLastSeen = cg.time;

			if ( cg_eva.spearLastPhase != (int)sPhase || cg_eva.spearLastPhaseStart != es->time ) {
				cg_eva.spearLastPhase = (int)sPhase;
				cg_eva.spearLastPhaseStart = es->time;
				if ( sPhase == EVA_SPEAR_FLY ) {
					VectorCopy( livePos, cg_eva.spearLaunchOrg );
					if ( cg_eva.sfxSwing ) {
						trap->S_StartLocalSound( cg_eva.sfxSwing, CHAN_WEAPON );
					}
					if ( cg_eva.sfxCharge ) {
						trap->S_StartLocalSound( cg_eva.sfxCharge, CHAN_AUTO );
					}
					CG_Eva_TriggerShake( 5.5f, 380 );
				} else if ( sPhase == EVA_SPEAR_CARRY ) {
					if ( cg_eva.sfxLand ) {
						trap->S_StartLocalSound( cg_eva.sfxLand, CHAN_AUTO );
					}
					if ( cg_eva.sfxActivate ) {
						trap->S_StartLocalSound( cg_eva.sfxActivate, CHAN_AUTO );
					}
					CG_Eva_TriggerShake( 11.0f, 650 );
				} else if ( sPhase == EVA_SPEAR_PINNED ) {
					if ( cg_eva.sfxLand ) {
						trap->S_StartLocalSound( cg_eva.sfxLand, CHAN_AUTO );
					}
					if ( cg_eva.sfxActivate ) {
						trap->S_StartLocalSound( cg_eva.sfxActivate, CHAN_AUTO );
					}
					CG_Eva_TriggerShake( 22.0f, 1000 );
				}
			}
			continue;
		}
		if ( es->weapon != EVA_ENTITY_WEAPON_TAG ) {
			continue;
		}
		cent = &cg_entities[es->number];
		slot = CG_Eva_GetSlot( es->number );
		slot->lastSeenTime = cg.time;

		phase = (evaPhase_t)es->generic1;
		elapsed = cg.time - es->time;
		if ( elapsed < 0 ) elapsed = 0;

		VectorCopy( cent->lerpOrigin, slot->origin );
		VectorCopy( cent->lerpAngles, slot->angles );
		VectorCopy( es->origin2, slot->pilotStartPos );
		slot->scale = EVA_SCALE_DECODE( es->iModelScale );
		slot->phase = phase;
		slot->phaseStartTime = es->time;
		slot->pilotNum = es->otherEntityNum;
		slot->saberFrac = es->angles2[0];
		slot->horizSpeed = es->angles2[1];

		isLocal = ( slot->pilotNum == localClient ) ? qtrue : qfalse;
		if ( isLocal && phase != EVA_PHASE_PARKED ) {
			cg_eva.localSlot = (int)( slot - cg_eva.slots );
		}

		// Detect Kaiju Atomic Breath impact pulses (es->eventParm counter) -> red screen flash + heavy camera jolt!
		if ( isLocal && phase == EVA_PHASE_PILOT ) {
			if ( slot->lastHitCount >= 0 && es->eventParm != slot->lastHitCount ) {
				cg_eva.damageFlashStart = cg.time;
				cg_eva.damageFlashDuration = 920;
				CG_Eva_TriggerShake( 13.0f, 440 );
				if ( cg_eva.sfxLand ) {
					trap->S_StartLocalSound( cg_eva.sfxLand, CHAN_AUTO );
				}
			}
			slot->lastHitCount = es->eventParm;
		}

		// Track nearest parked EVA for subtle +use prompt
		if ( phase == EVA_PHASE_PARKED ) {
			vec3_t nape;
			float d1, d2, dmin, maxR;
			BG_EvaParkedNapePos( slot->origin, slot->angles[YAW], slot->scale, nape );
			d1 = Distance( cg.predictedPlayerState.origin, slot->origin );
			d2 = Distance( cg.predictedPlayerState.origin, nape );
			dmin = ( d2 < d1 ) ? d2 : d1;
			maxR = 180.0f + 36.0f * slot->scale;
			if ( dmin <= maxR && dmin < bestParkedDist ) {
				bestParkedDist = dmin;
				cg_eva.nearbyParkedSlot = (int)( slot - cg_eva.slots );
			}
		}

		// Phase transition one-shot audio & shake triggers
		if ( slot->lastPhase != (int)phase || slot->lastPhaseStart != es->time ) {
			slot->lastPhase = (int)phase;
			slot->lastPhaseStart = es->time;
			slot->plugLockPlayed = qfalse;
			slot->cockpitAlertPlayed = qfalse;
			slot->chargePlayed = qfalse;

			if ( phase == EVA_PHASE_BOARD_LEAP ) {
				if ( cg_eva.sfxHatch ) {
					trap->S_StartLocalSound( cg_eva.sfxHatch, CHAN_AUTO );
				}
				CG_Eva_TriggerShake( 2.2f, 450 );
			} else if ( phase == EVA_PHASE_BOARD_COCKPIT ) {
				if ( cg_eva.sfxCockpitCpu ) {
					trap->S_StartLocalSound( cg_eva.sfxCockpitCpu, CHAN_AUTO );
				}
			} else if ( phase == EVA_PHASE_BOARD_ACTIVATE ) {
				if ( cg_eva.sfxActivate ) {
					trap->S_StartLocalSound( cg_eva.sfxActivate, CHAN_AUTO );
				}
				CG_Eva_TriggerShake( 5.0f, 900 );
			} else if ( phase == EVA_PHASE_EXITING ) {
				if ( cg_eva.sfxShutdown ) {
					trap->S_StartLocalSound( cg_eva.sfxShutdown, CHAN_AUTO );
				}
			}
		}

		// Mid-phase timed audio cues
		if ( phase == EVA_PHASE_BOARD_LEAP && !slot->plugLockPlayed && elapsed >= 1220 ) {
			slot->plugLockPlayed = qtrue;
			if ( cg_eva.sfxPlugLock ) {
				trap->S_StartLocalSound( cg_eva.sfxPlugLock, CHAN_AUTO );
			}
			CG_Eva_TriggerShake( 3.2f, 420 );
		}
		if ( phase == EVA_PHASE_BOARD_COCKPIT && !slot->cockpitAlertPlayed && elapsed >= 980 ) {
			slot->cockpitAlertPlayed = qtrue;
			if ( cg_eva.sfxCockpitAlert ) {
				trap->S_StartLocalSound( cg_eva.sfxCockpitAlert, CHAN_AUTO );
			}
		}
		if ( phase == EVA_PHASE_BOARD_ACTIVATE && !slot->chargePlayed && elapsed >= EVA_SABER_IGNITE_MS ) {
			slot->chargePlayed = qtrue;
			if ( cg_eva.sfxCharge ) {
				trap->S_StartLocalSound( cg_eva.sfxCharge, CHAN_AUTO );
			}
			CG_Eva_TriggerShake( 4.0f, 500 );
		}

		// Piloting footsteps, landing thud, and giant saber swing audio
		if ( phase == EVA_PHASE_PILOT ) {
			if ( es->time2 != slot->lastAttackTime && es->time2 > 0 ) {
				slot->lastAttackTime = es->time2;
				if ( cg_eva.sfxSwing ) {
					trap->S_StartLocalSound( cg_eva.sfxSwing, CHAN_WEAPON );
				}
				if ( isLocal ) {
					CG_Eva_TriggerShake( 2.8f, 260 );
				}
			}
			if ( isLocal ) {
				qboolean onGround = ( cg.predictedPlayerState.groundEntityNum != ENTITYNUM_NONE ) ? qtrue : qfalse;
				if ( !onGround ) {
					if ( !slot->wasAirborne ) {
						slot->airStartTime = cg.time;
					}
				} else if ( slot->wasAirborne && cg.time - slot->airStartTime >= 260 && cg.time >= slot->lastLandTime + 650 ) {
					slot->lastLandTime = cg.time;
					if ( cg_eva.sfxLand ) {
						trap->S_StartLocalSound( cg_eva.sfxLand, CHAN_AUTO );
					}
					CG_Eva_TriggerShake( 6.5f, 420 );
				}
				slot->wasAirborne = !onGround;

				if ( onGround && slot->horizSpeed > 80.0f ) {
					float strideDist = 56.0f * Q_max( 1.0f, slot->scale );
					float cps = Q_max( 0.25f, slot->horizSpeed / strideDist );
					int stepInterval = (int)Com_Clamp( 320.0f, 1100.0f, 500.0f / cps );
					if ( cg.time >= slot->lastStepTime + stepInterval ) {
						sfxHandle_t s = ( slot->stepToggle & 1 ) ? cg_eva.sfxStep2 : cg_eva.sfxStep1;
						slot->stepToggle++;
						slot->lastStepTime = cg.time;
						if ( s ) {
							trap->S_StartLocalSound( s, CHAN_AUTO );
						}
						CG_Eva_TriggerShake( 2.2f, 180 );
					}
				}
			}
		}
	}

	if ( !spearFound ) {
		cg_eva.spearActive = qfalse;
		cg_eva.spearLastPhase = -1;
		cg_eva.spearLastPhaseStart = 0;
	}

	// Release cockpit pilot G2 duplicate once Beat B ends
	if ( cg_eva.cockpitPilotG2 ) {
		if ( cg_eva.localSlot < 0 || cg_eva.slots[cg_eva.localSlot].phase != EVA_PHASE_BOARD_COCKPIT ) {
			trap->G2API_CleanGhoul2Models( &cg_eva.cockpitPilotG2 );
			cg_eva.cockpitPilotNum = -1;
		}
	}
}

qboolean CG_Eva_DrawEntity( centity_t *cent ) {
	entityState_t *es;
	cgEvaSlot_t *slot;
	refEntity_t ent;
	vec3_t drawOrg, drawAng, scaleVec;
	evaPhase_t phase;
	int clipIdx, elapsed;
	float scale;

	if ( !cent ) {
		return qfalse;
	}
	es = &cent->currentState;
	if ( es->eType != ET_GENERAL ) {
		return qfalse;
	}

	// Render NERV maintenance scaffolding gantry (remains anchored after EVA rises & strides out!)
	if ( es->weapon == EVA_SCAFFOLD_WEAPON_TAG ) {
		CG_Eva_EnsureAssets();
		if ( !cg_eva.scaffoldModel ) {
			return qtrue;
		}
		scale = EVA_SCALE_DECODE( es->iModelScale );
		memset( &ent, 0, sizeof( ent ) );
		ent.reType = RT_MODEL;
		ent.hModel = cg_eva.scaffoldModel;
		VectorCopy( cent->lerpOrigin, ent.origin );
		VectorCopy( cent->lerpOrigin, ent.oldorigin );
		VectorCopy( cent->lerpAngles, ent.angles );
		AnglesToAxis( cent->lerpAngles, ent.axis );
		VectorScale( ent.axis[0], scale, ent.axis[0] );
		VectorScale( ent.axis[1], scale, ent.axis[1] );
		VectorScale( ent.axis[2], scale, ent.axis[2] );
		ent.nonNormalizedAxes = qtrue;
		ent.shaderRGBA[0] = ent.shaderRGBA[1] = ent.shaderRGBA[2] = ent.shaderRGBA[3] = 255;
		trap->R_AddRefEntityToScene( &ent );
		return qtrue;
	}

	// Render hurled Giant EVA Saber-Spear (FLY -> CARRY -> Star Destroyer hull PINNED + shockwave rings!)
	if ( es->weapon == EVA_SPEAR_WEAPON_TAG ) {
		CG_Eva_EnsureAssets();
		CG_Eva_DrawGiantSpear( cent );
		return qtrue;
	}

	if ( es->weapon != EVA_ENTITY_WEAPON_TAG ) {
		return qfalse;
	}

	CG_Eva_EnsureAssets();
	slot = CG_Eva_GetSlot( es->number );
	CG_Eva_EnsureGhoul2( slot );
	if ( !slot->ghoul2 ) {
		return qtrue;
	}

	phase = (evaPhase_t)es->generic1;
	scale = EVA_SCALE_DECODE( es->iModelScale );
	elapsed = cg.time - es->time;
	if ( elapsed < 0 ) elapsed = 0;

	// Use live predicted origin/yaw for local player while piloting so there's zero snapshot jitter!
	if ( phase == EVA_PHASE_PILOT && cg.snap && es->otherEntityNum == cg.snap->ps.clientNum ) {
		VectorCopy( cg.predictedPlayerState.origin, drawOrg );
		drawOrg[2] += DEFAULT_MINS_2; // feet on ground
		VectorSet( drawAng, 0.0f, cg.predictedPlayerState.viewangles[YAW], 0.0f );
		VectorCopy( drawOrg, slot->origin );
		VectorCopy( drawAng, slot->angles );
	} else {
		VectorCopy( cent->lerpOrigin, drawOrg );
		VectorCopy( cent->lerpAngles, drawAng );
	}

	// Drive EVA skeleton clip (track lastDrawnAttackTime separately from CG_Eva_Frame audio trigger so
	// rapid consecutive Blade Mode directional slashes ALWAYS restart cleanly from frame 0!)
	clipIdx = es->frame;
	if ( clipIdx < 0 || clipIdx >= EVA_CLIP_COUNT ) {
		clipIdx = EVA_CLIP_INACTIVE;
	}
	{
		qboolean isAtk = CG_Eva_IsAttackClip( clipIdx );
		qboolean isRun = ( clipIdx == EVA_CLIP_RUN || clipIdx == EVA_CLIP_SPRINT ) ? qtrue : qfalse;
		qboolean newAtk = ( isAtk && es->time2 > 0 && es->time2 != slot->lastDrawnAttackTime ) ? qtrue : qfalse;
		float speedMult = ( isAtk && ( cg.predictedPlayerState.eFlags & EF_BLADEMODE ) ) ? 1.85f : 1.0f;
		if ( isRun ) {
			// Match giant leg animation cycle rate directly to real horizontal ground travel (zero treadmill churn!)
			const evaClipRange_t *r = &evaClipTable[clipIdx];
			float strideDist = 56.0f * Q_max( 1.0f, scale );
			float rawCps = r->fps / (float)r->numFrames;
			float wantCps = Q_max( 0.26f, slot->horizSpeed / strideDist );
			speedMult = Com_Clamp( 0.26f, 1.15f, wantCps / rawCps );
		}
		if ( clipIdx != slot->lastClip || newAtk ) {
			int blend = newAtk ? 55 : ( ( phase == EVA_PHASE_BOARD_ACTIVATE && slot->lastClip == EVA_CLIP_INACTIVE ) ? 80 : 120 );
			CG_Eva_SetClip( slot, clipIdx, blend, speedMult );
			slot->lastRunSpeedMult = speedMult;
			if ( isAtk ) {
				slot->lastDrawnAttackTime = es->time2;
			}
		} else if ( isRun && fabsf( speedMult - slot->lastRunSpeedMult ) > 0.10f ) {
			const evaClipRange_t *r = &evaClipTable[clipIdx];
			float curFrame = (float)r->startFrame, oldSpd = 0.0f;
			int sf = 0, ef = 0, fl = 0;
			if ( trap->G2API_GetBoneAnim( slot->ghoul2, "model_root", cg.time, &curFrame, &sf, &ef, &fl, &oldSpd, cgs.gameModels, 0 ) ) {
				float newSpeed = ( r->fps / 20.0f ) * speedMult;
				trap->G2API_SetBoneAnim( slot->ghoul2, 0, "model_root",
					r->startFrame, r->startFrame + r->numFrames,
					BONE_ANIM_OVERRIDE_LOOP, newSpeed, cg.time, curFrame, -1 );
			}
			slot->lastRunSpeedMult = speedMult;
		}
	}

	// Render EVA Unit-01 Ghoul2 body
	memset( &ent, 0, sizeof( ent ) );
	ent.reType = RT_MODEL;
	ent.ghoul2 = slot->ghoul2;
	ent.customSkin = cg_eva.evaSkin;
	ent.radius = 96.0f; // R_GCullModel multiplies radius by modelScale automatically
	ent.shaderRGBA[0] = ent.shaderRGBA[1] = ent.shaderRGBA[2] = ent.shaderRGBA[3] = 255;
	VectorCopy( drawOrg, ent.origin );
	VectorCopy( drawOrg, ent.oldorigin );
	VectorCopy( drawAng, ent.angles );
	AnglesToAxis( drawAng, ent.axis );
	VectorSet( scaleVec, scale, scale, scale );
	VectorCopy( scaleVec, ent.modelScale );
	if ( scale != 1.0f ) {
		VectorScale( ent.axis[0], scale, ent.axis[0] );
		VectorScale( ent.axis[1], scale, ent.axis[1] );
		VectorScale( ent.axis[2], scale, ent.axis[2] );
		ent.nonNormalizedAxes = qtrue;
	}
	ent.renderfx = RF_LIGHTING_ORIGIN;
	VectorCopy( drawOrg, ent.lightingOrigin );
	ent.lightingOrigin[2] += 36.0f * scale;

	// Dormant dark shader while kneeling parked / Beat A (standing showcase stays lit even after throwing spear!);
	// glowing eyes & neon green stripes once active!
	{
		qboolean isDormantParked = ( phase == EVA_PHASE_PARKED && clipIdx == EVA_CLIP_TIRE_IDLE ) ? qtrue : qfalse;
		if ( isDormantParked || phase == EVA_PHASE_BOARD_LEAP || phase == EVA_PHASE_BOARD_COCKPIT ) {
			ent.customShader = cg_eva.shaderInactive;
		} else {
			ent.customShader = 0; // model default shader models/players/eva01/eva01 with glowing eyes/stripes
		}
		trap->R_AddRefEntityToScene( &ent );

		// Parked & Beat A: render slim white EVA-01 Entry Plug (ALREADY open when parked, sliding straight down into spine in Beat A!)
		if ( isDormantParked || phase == EVA_PHASE_BOARD_LEAP ) {
			CG_Eva_DrawEntryPlug( slot, drawOrg, drawAng, scale, phase, elapsed );
		}
	}

	// Beat C: neon green/cyan activation power surge around head & chest (balanced so armor stays crisp)
	if ( phase == EVA_PHASE_BOARD_ACTIVATE && elapsed < 1400 ) {
		float pulse = 1.0f - (float)elapsed / 1400.0f;
		vec3_t glowPos;
		VectorCopy( drawOrg, glowPos );
		glowPos[2] += ( 16.0f + 32.0f * ( 1.0f - pulse ) ) * scale;
		trap->R_AddLightToScene( glowPos, ( 18.0f + 16.0f * pulse ) * scale, 0.22f, 0.72f, 0.30f );
	}

	// Giant lightsaber attached to *r_hand bolt (ignites during Beat C and stays lit while piloting or standing!)
	if ( ( phase == EVA_PHASE_BOARD_ACTIVATE || phase == EVA_PHASE_PILOT || phase == EVA_PHASE_PARKED ) && es->angles2[0] > 0.01f ) {
		mdxaBone_t handMat;
		vec3_t handOrg, bladeDir, rollHint;
		qboolean hasRoll = qfalse;

		if ( slot->boltHandR >= 0 &&
			trap->G2API_GetBoltMatrix( slot->ghoul2, 0, slot->boltHandR, &handMat,
				drawAng, drawOrg, cg.time, cgs.gameModels, scaleVec ) ) {
			// Standard JKA MP bolt convention (G2_API.cpp:2089 swaps col0/col1 by +90 deg):
			// NEGATIVE_Y is the saber blade axis matching cg_players.c / cg_director.c!
			BG_GiveMeVectorFromMatrix( &handMat, ORIGIN, handOrg );
			BG_GiveMeVectorFromMatrix( &handMat, NEGATIVE_Y, bladeDir );
			BG_GiveMeVectorFromMatrix( &handMat, POSITIVE_X, rollHint );
			VectorNormalize( bladeDir );
			hasRoll = qtrue;
		} else {
			vec3_t fwd, right;
			AngleVectors( drawAng, fwd, right, NULL );
			VectorCopy( drawOrg, handOrg );
			VectorMA( handOrg, 14.0f * scale, fwd, handOrg );
			VectorMA( handOrg, 12.0f * scale, right, handOrg );
			handOrg[2] += 32.0f * scale;
			VectorCopy( fwd, bladeDir );
		}
		CG_Eva_DrawGiantLightsaber( slot, handOrg, bladeDir, hasRoll ? rollHint : NULL, scale, es->angles2[0] );
	}

	return qtrue;
}

qboolean CG_Eva_ForceThirdPerson( void ) {
	return ( cg_eva.localSlot >= 0 ) ? qtrue : qfalse;
}

qboolean CG_Eva_IsPiloting( void ) {
	if ( cg_eva.localSlot < 0 ) {
		return qfalse;
	}
	return ( cg_eva.slots[cg_eva.localSlot].phase == EVA_PHASE_PILOT ) ? qtrue : qfalse;
}

qboolean CG_Eva_InCockpit( void ) {
	if ( cg_eva.localSlot < 0 ) {
		return qfalse;
	}
	return ( cg_eva.slots[cg_eva.localSlot].phase == EVA_PHASE_BOARD_COCKPIT ) ? qtrue : qfalse;
}

float CG_Eva_GetScale( void ) {
	if ( cg_eva.localSlot < 0 ) {
		return 1.0f;
	}
	return cg_eva.slots[cg_eva.localSlot].scale;
}

float CG_Eva_CamRange( float baseRange ) {
	if ( cg_eva.localSlot < 0 ) {
		return baseRange;
	}
	{
		cgEvaSlot_t *slot = &cg_eva.slots[cg_eva.localSlot];
		float s = slot->scale / 8.0f;
		if ( slot->phase == EVA_PHASE_PILOT ) {
			if ( cg.predictedPlayerState.eFlags & EF_BLADEMODE ) {
				// Clean mid-back / over-the-shoulder EVA Blade Mode framing (matching eva_vs_gojira!)
				return 385.0f * s;
			}
			return cg_evaCamRange.value * s;
		}
	}
	return baseRange;
}

float CG_Eva_CamLift( void ) {
	if ( cg_eva.localSlot < 0 ) {
		return 0.0f;
	}
	{
		cgEvaSlot_t *slot = &cg_eva.slots[cg_eva.localSlot];
		float s = slot->scale / 8.0f;
		if ( slot->phase == EVA_PHASE_PILOT ) {
			if ( cg.predictedPlayerState.eFlags & EF_BLADEMODE ) {
				// High mid-back / shoulder-level EVA Blade Mode framing looking cleanly over EVA's back at target!
				return ( cg_evaCamLift.value + 78.0f ) * s;
			}
			// Elevated mid-back framing while running/fighting (never low behind knees!)
			return ( cg_evaCamLift.value + 36.0f ) * s;
		}
	}
	return 0.0f;
}

static void CG_Eva_ClipCam( const vec3_t lookTarget, vec3_t camOrg ) {
	static vec3_t mins = { -8.0f, -8.0f, -8.0f };
	static vec3_t maxs = {  8.0f,  8.0f,  8.0f };
	trace_t tr;
	CG_Trace( &tr, lookTarget, mins, maxs, camOrg, -1, MASK_SOLID );
	if ( tr.fraction < 1.0f && !tr.allsolid ) {
		VectorCopy( tr.endpos, camOrg );
	}
}

void CG_Eva_Camera( void ) {
	cgEvaSlot_t *slot;
	vec3_t fwd, right, camOrg, lookTarget, dir, camAng;
	int elapsed;
	float scale;

	if ( cg_eva.localSlot < 0 ) {
		return;
	}
	slot = &cg_eva.slots[cg_eva.localSlot];
	scale = slot->scale;
	elapsed = cg.time - slot->phaseStartTime;
	if ( elapsed < 0 ) elapsed = 0;

	// Beat A: 100% unobstructed anime rear-right-3/4 view staying clear inside the NERV gantry towers!
	// 0..1150ms: Rear-3/4 hero shot framing upright EVA's back + steel NERV gantry + open white EVA-01 Entry Plug
	//            in the coaxial olive-green "1" loader sleeve as Tifa grapples straight up into the amber hatch!
	// 1150..2200ms: Smooth push-in over EVA's right purple shoulder pylon (matching anime reference GIF #2!) watching
	//               the slim white EVA-01 plug (gold band + orange collar) slide cleanly down into EVA's dorsal socket!
	if ( slot->phase == EVA_PHASE_BOARD_LEAP ) {
		float t = Com_Clamp( 0.0f, 1.0f, (float)elapsed / (float)EVA_BEAT_A_MS );
		float s = t * t * ( 3.0f - 2.0f * t );
		AngleVectors( slot->angles, fwd, right, NULL );

		VectorCopy( slot->origin, camOrg );
		VectorMA( camOrg, ( -12.5f + 1.5f * s ) * scale, fwd, camOrg );
		VectorMA( camOrg, ( 18.0f - 6.0f * s ) * scale, right, camOrg );
		camOrg[2] += ( 52.0f + 7.0f * s ) * scale;

		VectorCopy( slot->origin, lookTarget );
		VectorMA( lookTarget, ( -1.2f ) * scale, fwd, lookTarget );
		VectorMA( lookTarget, ( 1.2f ) * scale, right, lookTarget );
		lookTarget[2] += ( 42.0f + 2.5f * s ) * scale;

		CG_Eva_ClipCam( lookTarget, camOrg );
		VectorSubtract( lookTarget, camOrg, dir );
		vectoangles( dir, camAng );
		VectorCopy( camOrg, cg.refdef.vieworg );
		AnglesToAxis( camAng, cg.refdef.viewaxis );
	}
	// Beat C: Dramatic low-angle hero shot looking up as EVA's eyes flare, head snaps up & rises upright (61f) + ignites giant saber!
	else if ( slot->phase == EVA_PHASE_BOARD_ACTIVATE ) {
		float t = Com_Clamp( 0.0f, 1.0f, (float)elapsed / (float)EVA_BEAT_C_MS );
		float ease = 1.0f - ( 1.0f - t ) * ( 1.0f - t );
		AngleVectors( slot->angles, fwd, right, NULL );

		VectorCopy( slot->origin, camOrg );
		VectorMA( camOrg, ( 36.0f + 34.0f * ease ) * scale, fwd, camOrg );
		VectorMA( camOrg, ( 22.0f + 10.0f * ease ) * scale, right, camOrg );
		camOrg[2] += ( 18.0f + 22.0f * ease ) * scale;

		VectorCopy( slot->origin, lookTarget );
		VectorMA( lookTarget, ( 4.0f * ( 1.0f - ease ) ) * scale, fwd, lookTarget );
		lookTarget[2] += ( 34.0f + 12.0f * ease ) * scale;

		CG_Eva_ClipCam( lookTarget, camOrg );
		VectorSubtract( lookTarget, camOrg, dir );
		vectoangles( dir, camAng );
		VectorCopy( camOrg, cg.refdef.vieworg );
		AnglesToAxis( camAng, cg.refdef.viewaxis );
	}
	// Exiting: pull back slightly to watch EVA crouch down
	else if ( slot->phase == EVA_PHASE_EXITING ) {
		float t = Com_Clamp( 0.0f, 1.0f, (float)elapsed / (float)EVA_EXIT_MS );
		AngleVectors( slot->angles, fwd, right, NULL );
		VectorCopy( slot->origin, camOrg );
		VectorMA( camOrg, 65.0f * scale, fwd, camOrg );
		VectorMA( camOrg, 38.0f * scale, right, camOrg );
		camOrg[2] += ( 36.0f - 14.0f * t ) * scale;

		VectorCopy( slot->origin, lookTarget );
		lookTarget[2] += ( 34.0f - 18.0f * t ) * scale;

		CG_Eva_ClipCam( lookTarget, camOrg );
		VectorSubtract( lookTarget, camOrg, dir );
		vectoangles( dir, camAng );
		VectorCopy( camOrg, cg.refdef.vieworg );
		AnglesToAxis( camAng, cg.refdef.viewaxis );
	}

	// Giant Saber-Spear Throw Cinematic Follow-Cam (tracks throw -> sky-rocket 100m Gojira -> Star Destroyer hull pin!)
	else if ( slot->phase == EVA_PHASE_PILOT && cg_evaSpearCam.integer && cg_thirdPerson.integer >= 0 &&
		cg_eva.spearActive && cg.snap && cg_eva.spearPilotNum == cg.snap->ps.clientNum ) {
		int sElapsed = cg.time - cg_eva.spearPhaseStart;
		if ( sElapsed < 0 ) sElapsed = 0;

		if ( cg_eva.spearPhase == EVA_SPEAR_FLY ||
		     cg_eva.spearPhase == EVA_SPEAR_CARRY ||
		     ( cg_eva.spearPhase == EVA_SPEAR_PINNED && sElapsed < 6500 ) ) {
			vec3_t sDir, sRight, worldUp;
			float sScale = Q_max( cg_eva.spearScale, scale );

			AngleVectors( cg_eva.spearAng, sDir, NULL, NULL );
			if ( VectorNormalize( sDir ) < 0.001f ) {
				VectorSet( sDir, 1.0f, 0.0f, 0.0f );
			}
			VectorSet( worldUp, 0.0f, 0.0f, 1.0f );
			CrossProduct( sDir, worldUp, sRight );
			if ( VectorNormalize( sRight ) < 0.001f ) {
				VectorSet( sRight, 0.0f, 1.0f, 0.0f );
			}
			// Prefer open west/Beauclair side of bay so tracking camera never clips eastern skybox wall
			if ( sRight[0] > 0.0f ) {
				VectorNegate( sRight, sRight );
			}

			if ( cg_eva.spearPhase == EVA_SPEAR_FLY ) {
				// Same SW bay broadside corridor as EVA_SPEAR_CARRY & EVA_SPEAR_PINNED so the viewer sees
				// ONE unbroken straight-line shot from EVA's hand -> through Gojira -> straight into the Star Destroyer!
				vec3_t bayDir;
				VectorSet( bayDir, -0.78f, -0.62f, 0.0f );
				VectorNormalize( bayDir );

				VectorCopy( cg_eva.spearOrg, camOrg );
				VectorMA( camOrg, 118.0f * sScale, bayDir, camOrg );
				camOrg[2] = cg_eva.spearOrg[2] + 4.0f * sScale;
				if ( camOrg[2] < slot->origin[2] + 1500.0f ) {
					camOrg[2] = slot->origin[2] + 1500.0f;
				}

				VectorCopy( cg_eva.spearOrg, lookTarget );
				VectorMA( lookTarget, 24.0f * sScale, sDir, lookTarget );
			} else if ( cg_eva.spearPhase == EVA_SPEAR_CARRY ) {
				// Dramatic wide-open bay tracking shot sweeping smoothly alongside 100m Gojira rocketing up toward the Star Destroyer
				// (uses the same unobstructed SW bay corridor as EVA_SPEAR_PINNED so it never dips into Beauclair hillsides!)
				float t = Com_Clamp( 0.0f, 1.0f, (float)sElapsed / 1500.0f );
				float ease = t * t * ( 3.0f - 2.0f * t );
				vec3_t bayDir;

				VectorSet( bayDir, -0.78f, -0.62f, 0.0f );
				VectorNormalize( bayDir );

				VectorCopy( cg_eva.spearOrg, camOrg );
				VectorMA( camOrg, ( 125.0f + 25.0f * ease ) * sScale, bayDir, camOrg );
				camOrg[2] = cg_eva.spearOrg[2] - ( 8.0f + 16.0f * ease ) * sScale;
				if ( camOrg[2] < slot->origin[2] + 1500.0f ) {
					camOrg[2] = slot->origin[2] + 1500.0f;
				}

				{
					float lf = 0.22f + 0.28f * ease;
					lookTarget[0] = cg_eva.spearOrg[0] + ( cg_eva.spearHullHit[0] - cg_eva.spearOrg[0] ) * lf;
					lookTarget[1] = cg_eva.spearOrg[1] + ( cg_eva.spearHullHit[1] - cg_eva.spearOrg[1] ) * lf;
					lookTarget[2] = cg_eva.spearOrg[2] + ( cg_eva.spearHullHit[2] - cg_eva.spearOrg[2] ) * lf;
				}
			} else {
				// EVA_SPEAR_PINNED: Sweeping wide-angle IMAX pull-back over the open west/SW bay sky
				// framing the entire 1.07 km Star Destroyer wedge, 100 m Gojira pinned dead-flush with shockwave rings,
				// heavy dark-crimson blood pouring & dripping all the way down, and 80 m EVA standing below on the shoreline!
				float t = Com_Clamp( 0.0f, 1.0f, (float)sElapsed / 3800.0f );
				float ease = 1.0f - ( 1.0f - t ) * ( 1.0f - t );
				vec3_t pullDir;

				VectorSet( pullDir, -0.78f, -0.62f, 0.0f );
				VectorNormalize( pullDir );

				VectorCopy( cg_eva.spearOrg, camOrg );
				VectorMA( camOrg, ( 145.0f + 135.0f * ease ) * sScale, pullDir, camOrg );
				camOrg[2] -= ( 28.0f + 22.0f * ease ) * sScale;

				VectorCopy( cg_eva.spearOrg, lookTarget );
				lookTarget[2] -= ( 16.0f + 14.0f * ease ) * sScale;
			}

			// Stay safely above shoreline water & trees
			if ( camOrg[2] < slot->origin[2] + 650.0f ) {
				camOrg[2] = slot->origin[2] + 650.0f;
			}

			// Guard against world terrain clipping only during low-altitude FLY; skip during high-altitude CARRY/PINNED
			// over the open SW bay sky (where pin target crosses eastern skybox clip wall at X=16322!)
			if ( cg_eva.spearPhase == EVA_SPEAR_FLY ) {
				trace_t tr;
				CG_Trace( &tr, lookTarget, NULL, NULL, camOrg, -1, MASK_SOLID );
				if ( tr.fraction < 1.0f && tr.entityNum == ENTITYNUM_WORLD && !( tr.surfaceFlags & SURF_SKY )
					&& !tr.allsolid && !tr.startsolid ) {
					VectorCopy( tr.endpos, camOrg );
				}
			}

			VectorSubtract( lookTarget, camOrg, dir );
			vectoangles( dir, camAng );
			VectorCopy( camOrg, cg.refdef.vieworg );
			AnglesToAxis( camAng, cg.refdef.viewaxis );
		}
	}

	// Apply EVA rumble / stomp / activation camera shake
	if ( cg.time < cg_eva.shakeEndTime && cg_eva.shakeIntensity > 0.05f ) {
		float rem = (float)( cg_eva.shakeEndTime - cg.time ) / 400.0f;
		float amp = cg_eva.shakeIntensity * Com_Clamp( 0.0f, 1.0f, rem );
		float s1 = sinf( (float)cg.time * 0.095f );
		float s2 = cosf( (float)cg.time * 0.137f );
		cg.refdef.vieworg[2] += s1 * amp * 1.4f;
		VectorMA( cg.refdef.vieworg, s2 * amp * 0.8f, cg.refdef.viewaxis[1], cg.refdef.vieworg );
	}
}

static void CG_Eva_AddCockpit3DLCL( float liquidZ, float timeSec ) {
	// True 3D undulating volumetric LCL liquid surface + additive caustic shimmer + 3D rising oxygen bubbles!
	// Depth-tested against Tifa, the Entry Plug chair, and control levers so liquid physically wraps around her!
	const int nx = 14, ny = 12;
	const float xMin = -6.0f, xMax = 66.0f;
	const float yMin = -28.0f, yMax = 28.0f;
	int ix, iy, b;
	float dx = ( xMax - xMin ) / (float)nx;
	float dy = ( yMax - yMin ) / (float)ny;
	qhandle_t surfShader = cg_eva.lclSurfaceShader ? cg_eva.lclSurfaceShader : cgs.media.whiteShader;
	qhandle_t causShader = cg_eva.lclCausticShader ? cg_eva.lclCausticShader : cgs.media.whiteShader;
	qhandle_t bubShader = cg_eva.lclBubbleShader ? cg_eva.lclBubbleShader : cg_eva.saberFlareShader;

	// 1. Undulating 3D translucent golden-amber LCL surface mesh + glistening Fresnel crest pass
	for ( ix = 0; ix < nx; ix++ ) {
		float x0 = xMin + ix * dx;
		float x1 = x0 + dx;
		for ( iy = 0; iy < ny; iy++ ) {
			float y0 = yMin + iy * dy;
			float y1 = y0 + dy;
			float xs[4] = { x0, x1, x1, x0 };
			float ys[4] = { y0, y0, y1, y1 };
			polyVert_t vBody[4], vCrest[4];
			int k;

			for ( k = 0; k < 4; k++ ) {
				float px = xs[k];
				float py = ys[k];
				float wave = 0.85f * sinf( px * 0.16f + timeSec * 5.2f )
					+ 0.65f * cosf( py * 0.21f - timeSec * 6.4f )
					+ 0.35f * sinf( ( px + py ) * 0.26f + timeSec * 7.8f );
				float pz = liquidZ + wave;
				float su = ( px - xMin ) * 0.045f + timeSec * 0.14f;
				float sv = ( py - yMin ) * 0.045f - timeSec * 0.10f;

				vBody[k].xyz[0] = px; vBody[k].xyz[1] = py; vBody[k].xyz[2] = pz;
				vBody[k].st[0] = su;  vBody[k].st[1] = sv;
				vBody[k].modulate[0] = 245;
				vBody[k].modulate[1] = 132;
				vBody[k].modulate[2] = 26;
				vBody[k].modulate[3] = 175;

				vCrest[k].xyz[0] = px; vCrest[k].xyz[1] = py; vCrest[k].xyz[2] = pz + 0.28f;
				vCrest[k].st[0] = su * 1.4f - timeSec * 0.22f;
				vCrest[k].st[1] = sv * 1.4f + timeSec * 0.18f;
				vCrest[k].modulate[0] = 255;
				vCrest[k].modulate[1] = 195;
				vCrest[k].modulate[2] = 85;
				vCrest[k].modulate[3] = 115;
			}
			trap->R_AddPolysToScene( surfShader, 4, vBody, 1 );
			trap->R_AddPolysToScene( causShader, 4, vCrest, 1 );
		}
	}

	// 2. Subtle 3D submerged depth-haze curtains beneath liquidZ so submerged body & seat sit in warm amber fluid
	if ( liquidZ > -6.0f ) {
		int layer;
		for ( layer = 0; layer < 4; layer++ ) {
			float lx = 34.0f + layer * 6.5f;
			polyVert_t cur[4];
			int k;
			cur[0].xyz[0] = lx; cur[0].xyz[1] = -26.0f; cur[0].xyz[2] = -14.0f;
			cur[1].xyz[0] = lx; cur[1].xyz[1] =  26.0f; cur[1].xyz[2] = -14.0f;
			cur[2].xyz[0] = lx; cur[2].xyz[1] =  26.0f; cur[2].xyz[2] = liquidZ - 0.3f;
			cur[3].xyz[0] = lx; cur[3].xyz[1] = -26.0f; cur[3].xyz[2] = liquidZ - 0.3f;
			cur[0].st[0] = 0.0f; cur[0].st[1] = 0.0f;
			cur[1].st[0] = 1.0f; cur[1].st[1] = 0.0f;
			cur[2].st[0] = 1.0f; cur[2].st[1] = 1.0f;
			cur[3].st[0] = 0.0f; cur[3].st[1] = 1.0f;
			for ( k = 0; k < 4; k++ ) {
				cur[k].modulate[0] = 225;
				cur[k].modulate[1] = 98;
				cur[k].modulate[2] = 14;
				cur[k].modulate[3] = 34;
			}
			trap->R_AddPolysToScene( surfShader, 4, cur, 1 );
		}
	}

	// 3. 36 true 3D spherical glowing LCL oxygen bubbles rising in helical paths inside the flooded cylinder!
	if ( bubShader && liquidZ > -4.0f ) {
		float colH = liquidZ - ( -10.0f );
		for ( b = 0; b < 36; b++ ) {
			refEntity_t sp;
			float seed = (float)b * 1.6180339f;
			float phase = fmodf( timeSec * ( 0.42f + 0.08f * ( b % 4 ) ) + fmodf( seed * 3.7f, 1.0f ), 1.0f );
			float bz = -10.0f + phase * colH;
			float swirl = timeSec * 2.2f + seed * 5.1f;
			float bx = 18.0f + fmodf( seed * 31.3f, 34.0f ) + 1.2f * cosf( swirl );
			float by = -20.0f + fmodf( seed * 47.9f, 40.0f ) + 1.4f * sinf( swirl );
			float rad = 0.55f + 0.32f * (float)( b % 4 );

			if ( bz > liquidZ - 0.8f ) {
				continue;
			}
			memset( &sp, 0, sizeof( sp ) );
			sp.reType = RT_SPRITE;
			sp.origin[0] = bx;
			sp.origin[1] = by;
			sp.origin[2] = bz;
			sp.radius = rad;
			sp.customShader = bubShader;
			sp.shaderRGBA[0] = 255;
			sp.shaderRGBA[1] = 210;
			sp.shaderRGBA[2] = 125;
			sp.shaderRGBA[3] = (byte)( 145 + ( b % 3 ) * 30 );
			trap->R_AddRefEntityToScene( &sp );
		}
	}
}

qboolean CG_Eva_RenderCockpitCutin( void ) {
	cgEvaSlot_t *slot;
	refdef_t rd;
	refEntity_t cockpit, pilotEnt;
	vec3_t camOrg, lookAt, dir, camAng, lightPos;
	float t, fillFrac, liquidZ, timeSec;
	int elapsed;
	vec4_t bgAmber = { 0.09f, 0.03f, 0.01f, 1.0f };

	if ( !cg_evaCockpitCutin.integer || cg_eva.localSlot < 0 ) {
		return qfalse;
	}
	slot = &cg_eva.slots[cg_eva.localSlot];
	if ( slot->phase != EVA_PHASE_BOARD_COCKPIT || !cg_eva.cockpitModel ) {
		return qfalse;
	}

	elapsed = cg.time - slot->phaseStartTime;
	if ( elapsed < 0 ) elapsed = 0;
	t = Com_Clamp( 0.0f, 1.0f, (float)elapsed / (float)EVA_BEAT_B_MS );
	timeSec = (float)cg.time * 0.001f;

	// Smooth 3D LCL fill height inside the Entry Plug cylinder (Z = -8 below lap -> +35 above camera lens over 0..1300ms)
	fillFrac = Com_Clamp( 0.0f, 1.0f, (float)elapsed / 1300.0f );
	fillFrac = fillFrac * fillFrac * ( 3.0f - 2.0f * fillFrac );
	liquidZ = -8.0f + 43.0f * fillFrac;

	// 1. Dark warm Entry Plug backdrop so no world artifact ever peeks through
	CG_FillRect( 0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, bgAmber );

	// 2. Build isolated RDF_NOWORLDMODEL 3D cockpit scene
	trap->R_ClearScene();

	// Render Entry Plug cockpit interior + dual control levers centered at (0, 0, 0) facing +X
	memset( &cockpit, 0, sizeof( cockpit ) );
	cockpit.hModel = cg_eva.cockpitModel;
	VectorClear( cockpit.origin );
	VectorClear( cockpit.oldorigin );
	AxisClear( cockpit.axis );
	cockpit.renderfx = RF_NOSHADOW;
	trap->R_AddRefEntityToScene( &cockpit );

	// Duplicate local pilot's real Ghoul2 character (e.g., Tifa!) with REAL base-JKA pilot/console animations!
	// Lower body: BOTH_SIT1 (upright cockpit chair sit)
	// Upper body: BOTH_CONSOLE1 (hands actively working controls during LCL fill) -> BOTH_VS_TURBO (gripping throttles on sync!)
	if ( slot->pilotNum >= 0 && slot->pilotNum < MAX_CLIENTS ) {
		clientInfo_t *ci = &cgs.clientinfo[slot->pilotNum];
		centity_t *pcent = &cg_entities[slot->pilotNum];
		void *srcG2 = ( ci->ghoul2Model && trap->G2_HaveWeGhoul2Models( ci->ghoul2Model ) )
			? ci->ghoul2Model : pcent->ghoul2;
		int animIdx = pcent->localAnimIndex;
		int wantUpper = ( elapsed < 1050 ) ? BOTH_CONSOLE1 : BOTH_VS_TURBO;
		if ( animIdx < 0 || animIdx >= MAX_ANIM_FILES ) {
			animIdx = 0;
		}

		if ( !cg_eva.cockpitPilotG2 && srcG2 && trap->G2_HaveWeGhoul2Models( srcG2 ) ) {
			trap->G2API_DuplicateGhoul2Instance( srcG2, &cg_eva.cockpitPilotG2 );
			cg_eva.cockpitPilotNum = slot->pilotNum;
			cg_eva.cockpitUpperAnim = -1;
			if ( cg_eva.cockpitPilotG2 ) {
				animation_t *sitAnim = &bgAllAnims[animIdx].anims[BOTH_SIT1];
				int sitEnd = sitAnim->firstFrame + ( sitAnim->numFrames > 1 ? sitAnim->numFrames : 2 );
				trap->G2API_SetBoneAnim( cg_eva.cockpitPilotG2, 0, "model_root",
					sitAnim->firstFrame, sitEnd,
					BONE_ANIM_OVERRIDE_LOOP, 0.7f, cg.time, (float)sitAnim->firstFrame, 0 );
				trap->G2API_SetBoneAngles( cg_eva.cockpitPilotG2, 0, "upper_lumbar",
					vec3_origin, BONE_ANGLES_POSTMULT, POSITIVE_X, NEGATIVE_Y, NEGATIVE_Z, NULL, 0, cg.time );
			}
		}
		if ( cg_eva.cockpitPilotG2 && cg_eva.cockpitUpperAnim != wantUpper ) {
			animation_t *upAnim = &bgAllAnims[animIdx].anims[wantUpper];
			int upEnd = upAnim->firstFrame + ( upAnim->numFrames > 1 ? upAnim->numFrames : 2 );
			int blendMs = ( cg_eva.cockpitUpperAnim >= 0 ) ? 220 : 0;
			int flags = BONE_ANIM_OVERRIDE_LOOP | ( blendMs > 0 ? BONE_ANIM_BLEND : 0 );
			trap->G2API_SetBoneAnim( cg_eva.cockpitPilotG2, 0, "upper_lumbar",
				upAnim->firstFrame, upEnd,
				flags, 0.95f, cg.time, (float)upAnim->firstFrame, blendMs );
			cg_eva.cockpitUpperAnim = wantUpper;
		}
		if ( cg_eva.cockpitPilotG2 ) {
			vec3_t pAng;
			memset( &pilotEnt, 0, sizeof( pilotEnt ) );
			pilotEnt.reType = RT_MODEL;
			pilotEnt.ghoul2 = cg_eva.cockpitPilotG2;
			pilotEnt.radius = 64.0f;
			pilotEnt.shaderRGBA[0] = pilotEnt.shaderRGBA[1] = pilotEnt.shaderRGBA[2] = pilotEnt.shaderRGBA[3] = 255;
			// Seated cleanly IN FRONT of the Entry Plug seat bolsters (zero arm clipping!) reaching the dual control levers!
			VectorSet( pilotEnt.origin, 25.0f, 0.0f, 1.0f );
			VectorCopy( pilotEnt.origin, pilotEnt.oldorigin );
			VectorSet( pAng, 0.0f, 0.0f, 0.0f );
			VectorCopy( pAng, pilotEnt.angles );
			AnglesToAxis( pAng, pilotEnt.axis );
			VectorSet( pilotEnt.modelScale, 1.0f, 1.0f, 1.0f );
			pilotEnt.renderfx = RF_NOSHADOW;
			trap->R_AddRefEntityToScene( &pilotEnt );
		}
	}

	// 3. Render true 3D volumetric rising LCL liquid surface + 3D rising oxygen bubbles!
	CG_Eva_AddCockpit3DLCL( liquidZ, timeSec );

	// 4. Rich Evangelion cockpit lighting: balanced key on face/hands (zero highlight blowout), glowing
	//    crimson/amber interior ribs, and a rising 3D golden LCL caustic light beneath the liquid surface!
	VectorSet( lightPos, 58.0f, -10.0f, 34.0f );
	trap->R_AddLightToScene( lightPos, 82.0f, 0.34f, 0.26f, 0.20f );
	VectorSet( lightPos, -18.0f, 0.0f, 30.0f );
	trap->R_AddLightToScene( lightPos, 110.0f, 0.55f, 0.20f, 0.07f );
	VectorSet( lightPos, 42.0f, 8.0f, liquidZ - 4.0f );
	trap->R_AddLightToScene( lightPos, 74.0f, 0.58f, 0.26f, 0.06f );

	// 5. Sweeping anime close-up inside Entry Plug cylinder framing Tifa's face, hands on controls, & rising 3D LCL!
	VectorSet( camOrg, 62.0f + 4.0f * t, -14.0f + 28.0f * t, 26.0f + 4.0f * t );
	VectorSet( lookAt, 25.0f, 0.0f, 16.5f + 2.5f * t );
	VectorSubtract( lookAt, camOrg, dir );
	vectoangles( dir, camAng );

	memset( &rd, 0, sizeof( rd ) );
	rd.x = cg.refdef.x;
	rd.y = cg.refdef.y;
	rd.width = cg.refdef.width;
	rd.height = cg.refdef.height;
	rd.fov_x = 68.0f;
	rd.fov_y = 68.0f * ( (float)rd.height / (float)( rd.width > 0 ? rd.width : 1 ) );
	VectorCopy( camOrg, rd.vieworg );
	AnglesToAxis( camAng, rd.viewaxis );
	rd.time = cg.time;
	rd.rdflags = RDF_NOWORLDMODEL;

	trap->R_RenderScene( &rd );
	return qtrue;
}

void CG_Eva_DrawDamageFlash( void ) {
	int elapsed, ring;
	float t, frac, washAlpha;
	vec4_t washCol, edgeCol;

	if ( cg_eva.damageFlashDuration <= 0 ) {
		return;
	}
	elapsed = cg.time - cg_eva.damageFlashStart;
	if ( elapsed < 0 || elapsed >= cg_eva.damageFlashDuration ) {
		return;
	}
	t = (float)elapsed / (float)cg_eva.damageFlashDuration;
	frac = powf( 1.0f - t, 1.35f ); // unmistakable crimson impact flash decaying smoothly

	// Warm crimson full-screen damage wash
	washAlpha = 0.34f * frac;
	washCol[0] = 0.88f; washCol[1] = 0.03f; washCol[2] = 0.03f; washCol[3] = washAlpha;
	CG_FillRect( 0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, washCol );

	// Soft 6-layer feathered peripheral blood/damage vignette (no blocky hard frame!)
	for ( ring = 0; ring < 6; ring++ ) {
		float thickY = 14.0f + (float)ring * 13.0f;
		float thickX = 16.0f + (float)ring * 15.0f;
		float a = ( 0.14f - (float)ring * 0.018f ) * frac;
		if ( a <= 0.005f ) {
			continue;
		}
		edgeCol[0] = 0.78f; edgeCol[1] = 0.0f; edgeCol[2] = 0.02f; edgeCol[3] = a;
		CG_FillRect( 0, 0, SCREEN_WIDTH, thickY, edgeCol );
		CG_FillRect( 0, SCREEN_HEIGHT - thickY, SCREEN_WIDTH, thickY, edgeCol );
		CG_FillRect( 0, thickY, thickX, SCREEN_HEIGHT - 2.0f * thickY, edgeCol );
		CG_FillRect( SCREEN_WIDTH - thickX, thickY, thickX, SCREEN_HEIGHT - 2.0f * thickY, edgeCol );
	}
}

void CG_Eva_DrawHUD( void ) {
	if ( !cg.snap ) {
		return;
	}

	// Prompt when standing next to a parked EVA Unit-01
	if ( cg_eva.localSlot < 0 && cg_eva.nearbyParkedSlot >= 0 ) {
		vec4_t bg = { 0.05f, 0.04f, 0.10f, 0.72f };
		vec4_t border = { 0.45f, 1.0f, 0.45f, 0.9f };
		vec4_t txt = { 0.85f, 1.0f, 0.85f, 1.0f };
		CG_FillRect( 205, 392, 230, 24, bg );
		CG_DrawRect( 205, 392, 230, 24, 1.0f, border );
		CG_Text_Paint( 224, 398, 0.55f, txt, "[USE] BOARD EVA UNIT-01", 0, 0, ITEM_TEXTSTYLE_SHADOWED, FONT_SMALL );
		return;
	}

	if ( cg_eva.localSlot < 0 ) {
		return;
	}

	{
		cgEvaSlot_t *slot = &cg_eva.slots[cg_eva.localSlot];
		int elapsed = cg.time - slot->phaseStartTime;
		if ( elapsed < 0 ) elapsed = 0;

		if ( slot->phase == EVA_PHASE_BOARD_LEAP ) {
			// Subtle cinematic letterbox bars during Beat A leap-in
			vec4_t bar = { 0.0f, 0.0f, 0.0f, 0.82f };
			vec4_t col = { 1.0f, 0.65f, 0.15f, 0.95f };
			CG_FillRect( 0, 0, SCREEN_WIDTH, 34, bar );
			CG_FillRect( 0, SCREEN_HEIGHT - 34, SCREEN_WIDTH, 34, bar );
			CG_Text_Paint( 24, 12, 0.52f, col, "NERV // ENTRY PLUG INSERTION", 0, 0, ITEM_TEXTSTYLE_SHADOWED, FONT_SMALL );
		} else if ( slot->phase == EVA_PHASE_BOARD_COCKPIT ) {
			// Beat B HUD: all rising liquid LCL & oxygen bubbles are rendered in true 3D inside CG_Eva_RenderCockpitCutin!
			// Only fade in a smooth translucent amber lens warmth once the 3D liquid surface crosses the camera lens.
			float t = Com_Clamp( 0.0f, 1.0f, (float)elapsed / (float)EVA_BEAT_B_MS );
			float lclFrac = Com_Clamp( 0.0f, 1.0f, (float)elapsed / 1300.0f );
			float syncFrac = Com_Clamp( 0.0f, 1.0f, (float)( elapsed - 1050 ) / (float)( EVA_BEAT_B_MS - 1050 ) );
			float syncVal = syncFrac * 400.0f;
			float submerge = Com_Clamp( 0.0f, 1.0f, ( lclFrac - 0.72f ) / 0.28f );
			vec4_t bar = { 0.03f, 0.01f, 0.0f, 0.94f };
			vec4_t amber = { 1.0f, 0.72f, 0.18f, 0.95f };
			vec4_t green = { 0.42f, 1.0f, 0.48f, 0.98f };
			vec4_t red = { 1.0f, 0.25f, 0.18f, 0.95f };

			if ( submerge > 0.01f ) {
				vec4_t lensTint = { 0.94f, 0.42f, 0.06f, 0.18f * submerge };
				CG_FillRect( 0, 42, SCREEN_WIDTH, SCREEN_HEIGHT - 98, lensTint );
			}

			CG_FillRect( 0, 0, SCREEN_WIDTH, 42, bar );
			CG_FillRect( 0, SCREEN_HEIGHT - 56, SCREEN_WIDTH, 56, bar );

			// Crisp corner L-brackets (minimalist NERV viewfinder frame)
			CG_FillRect( 18, 50, 26, 2, amber );
			CG_FillRect( 18, 50, 2, 22, amber );
			CG_FillRect( SCREEN_WIDTH - 44, 50, 26, 2, amber );
			CG_FillRect( SCREEN_WIDTH - 20, 50, 2, 22, amber );
			CG_FillRect( 18, SCREEN_HEIGHT - 66, 26, 2, amber );
			CG_FillRect( 18, SCREEN_HEIGHT - 86, 2, 22, amber );
			CG_FillRect( SCREEN_WIDTH - 44, SCREEN_HEIGHT - 66, 26, 2, amber );
			CG_FillRect( SCREEN_WIDTH - 20, SCREEN_HEIGHT - 86, 2, 22, amber );

			CG_Text_Paint( 28, 14, 0.60f, amber, "NERV // EVA UNIT-01 ENTRY PLUG", 0, 0, ITEM_TEXTSTYLE_SHADOWED, FONT_SMALL );
			CG_Text_Paint( 442, 14, 0.55f, ( lclFrac >= 0.99f ) ? red : amber,
				va( "LCL PRESSURE: %.1f%%", lclFrac * 100.0f ), 0, 0, ITEM_TEXTSTYLE_SHADOWED, FONT_SMALL );

			CG_Text_Paint( 118, SCREEN_HEIGHT - 36, 0.55f, ( syncFrac > 0.2f ) ? green : amber,
				va( "SYNCHRONIZATION RATIO: %.1f%%", syncVal ), 0, 0, ITEM_TEXTSTYLE_SHADOWED, FONT_SMALL );
			if ( lclFrac < 0.98f ) {
				CG_Text_Paint( 410, SCREEN_HEIGHT - 36, 0.58f, amber,
					"FILLING LCL...", 0, 0, ITEM_TEXTSTYLE_SHADOWED, FONT_SMALL );
			} else if ( t > 0.72f ) {
				CG_Text_Paint( 410, SCREEN_HEIGHT - 36, 0.58f, green,
					"NEURAL LINK: ACTIVE", 0, 0, ITEM_TEXTSTYLE_SHADOWED, FONT_SMALL );
			} else {
				CG_Text_Paint( 410, SCREEN_HEIGHT - 36, 0.58f, amber,
					"A10 NERVE CONNECTING...", 0, 0, ITEM_TEXTSTYLE_SHADOWED, FONT_SMALL );
			}
		} else if ( slot->phase == EVA_PHASE_BOARD_ACTIVATE ) {
			// Beat C: brief activation flash + letterbox bars fading out
			float t = Com_Clamp( 0.0f, 1.0f, (float)elapsed / (float)EVA_BEAT_C_MS );
			if ( elapsed < 380 ) {
				float a = 0.65f * ( 1.0f - (float)elapsed / 380.0f );
				vec4_t flash = { 0.65f, 1.0f, 0.72f, a };
				CG_FillRect( 0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, flash );
			}
			{
				float barH = 34.0f * ( 1.0f - t );
				vec4_t bar = { 0.0f, 0.0f, 0.0f, 0.82f };
				vec4_t green = { 0.45f, 1.0f, 0.50f, 1.0f - 0.5f * t };
				if ( barH > 1.0f ) {
					CG_FillRect( 0, 0, SCREEN_WIDTH, barH, bar );
					CG_FillRect( 0, SCREEN_HEIGHT - barH, SCREEN_WIDTH, barH, bar );
				}
				CG_Text_Paint( 24, 10, 0.56f, green,
					( elapsed >= EVA_SABER_IGNITE_MS ) ? "EVA UNIT-01 // WEAPON ONLINE" : "EVA UNIT-01 // ACTIVATION",
					0, 0, ITEM_TEXTSTYLE_SHADOWED, FONT_SMALL );
			}
		} else if ( slot->phase == EVA_PHASE_PILOT ) {
			// Clean EVA-01 pilot HUD strip (top-left)
			vec4_t bg = { 0.06f, 0.04f, 0.12f, 0.62f };
			vec4_t border = { 0.42f, 1.0f, 0.46f, 0.85f };
			vec4_t titleCol = { 0.45f, 1.0f, 0.50f, 0.95f };
			vec4_t subCol = { 0.85f, 0.72f, 1.0f, 0.90f };
			CG_FillRect( 16, 14, 248, 34, bg );
			CG_DrawRect( 16, 14, 248, 34, 1.0f, border );
			CG_Text_Paint( 24, 17, 0.50f, titleCol,
				va( "EVA UNIT-01  [%.0fX]", slot->scale ), 0, 0, ITEM_TEXTSTYLE_SHADOWED, FONT_SMALL );
			CG_Text_Paint( 24, 31, 0.42f, subCol,
				"ATK: SABER | ALT: SPEAR | USE: EJECT", 0, 0, ITEM_TEXTSTYLE_SHADOWED, FONT_SMALL );
		}
	}
}
