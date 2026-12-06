// xenjk: Giant Kaiju ("Heisei Gojira") client Ghoul2 renderer, atomic dorsal glow & Blade Mode caching

#include "cg_local.h"
#include "ghoul2/G2.h"
#include "game/bg_kaiju.h"

#define CG_KAIJU_MAX_SLOTS	4
#define CG_KAIJU_MAX_BLOOD	400

typedef struct cgKaijuBlood_s {
	qboolean	active;
	qboolean	isWater;
	vec3_t		pos;
	vec3_t		vel;
	float		radius;
	float		gravity;
	int			bornTime;
	int			lifeMs;
	byte		r, g, b, a;
} cgKaijuBlood_t;

typedef struct cgKaijuSlot_s {
	qboolean		inUse;
	int				entNum;
	kaijuSpecies_t	species;
	void			*ghoul2;
	int				boltMouth;
	int				boltChest;
	int				boltTailMid;
	int				lastClip;
	int				lastActionTime;
	int				lastRoarSoundTime;
	int				lastSeenTime;
	float			tailClipPlane[8];
	int				clipStartTime;	// cg.time the current clip started (the walk's foot plants)
	float			lastWalkPhase;
	int				nextBreathFx;
	int				lastBloodHitTime;
	int				woundBleedUntil;
	int				nextDripTime;
	qboolean		wasImpaled;
	qboolean		wasSubmerged;
	int				waterBreachStartMs;
	int				nextWaterFxMs;
	vec3_t			prevOrigin;
} cgKaijuSlot_t;

typedef struct cgKaijuState_s {
	qboolean		inited;
	cgKaijuSlot_t	slots[CG_KAIJU_MAX_SLOTS];
	cgKaijuBlood_t	blood[CG_KAIJU_MAX_BLOOD];
	int				bloodCursor;
	int				lastBloodUpdateMs;
	qhandle_t		skins[KAIJU_SPECIES_COUNT];
	qhandle_t		atomicFinsShader;
	qhandle_t		bloodShader;
	qhandle_t		bloodSplatShader;
	sfxHandle_t		sfxRoar;
	sfxHandle_t		sfxStep;
	sfxHandle_t		sfxBreath;
	sfxHandle_t		sfxWaterBreach;
	fxHandle_t		fxDust;
	fxHandle_t		fxBreathHit;
} cgKaijuState_t;

static cgKaijuState_t cg_kaiju;

static const char *CG_Kaiju_ModelPath( kaijuSpecies_t species ) {
	return ( species == KAIJU_SPECIES_KIRYU ) ? KAIJU_KIRYU_MODEL_PATH : KAIJU_MODEL_PATH;
}

static void CG_Kaiju_EnsureAssets( void ) {
	if ( cg_kaiju.inited ) {
		return;
	}
	cg_kaiju.inited = qtrue;
	cg_kaiju.skins[KAIJU_SPECIES_GOJIRA] = trap->R_RegisterSkin( KAIJU_SKIN_PATH );
	cg_kaiju.skins[KAIJU_SPECIES_KIRYU] = trap->R_RegisterSkin( KAIJU_KIRYU_SKIN_PATH );
	cg_kaiju.atomicFinsShader = trap->R_RegisterShader( KAIJU_SHADER_FINS_ATOMIC );
	// Unlit entity-tinted blood drop shader (gfx/xen_gore/drop uses rgbGen/alphaGen entity + RT_LINE so rd-vulkan
	// skips world-poly sun-specular whiteout and keeps blood deep wet dark-crimson in bright Beauclair sunlight!)
	cg_kaiju.bloodShader = trap->R_RegisterShader( "gfx/xen_gore/drop" );
	if ( !cg_kaiju.bloodShader ) {
		cg_kaiju.bloodShader = trap->R_RegisterShader( "gfx/xen_gore/splat1" );
	}
	if ( !cg_kaiju.bloodShader ) {
		cg_kaiju.bloodShader = cgs.media.whiteShader;
	}
	cg_kaiju.bloodSplatShader = cg_kaiju.bloodShader;
	// Heavy monster roar SFX (reuse rancor roar if custom kaiju wav isn't installed)
	cg_kaiju.sfxRoar = trap->S_RegisterSound( "sound/chars/rancor/misc/anger1.mp3" );
	cg_kaiju.sfxStep = trap->S_RegisterSound( "sound/eva/land.wav" );	// the EVA pack's heavy landing
	if ( !cg_kaiju.sfxStep ) {
		cg_kaiju.sfxStep = trap->S_RegisterSound( "sound/weapons/explosions/explode1.wav" );
	}
	cg_kaiju.sfxBreath = trap->S_RegisterSound( "sound/weapons/force/lightning.wav" );
	cg_kaiju.sfxWaterBreach = trap->S_RegisterSound( "sound/xenjk/chute/water_breach.wav" );
	cg_kaiju.fxDust = trap->FX_RegisterEffect( "materials/dirt_large" );
	cg_kaiju.fxBreathHit = trap->FX_RegisterEffect( "concussion/explosion" );
}

void CG_Kaiju_Init( void ) {
	memset( &cg_kaiju, 0, sizeof( cg_kaiju ) );
}

void CG_Kaiju_Shutdown( void ) {
	int i;
	for ( i = 0; i < CG_KAIJU_MAX_SLOTS; i++ ) {
		if ( cg_kaiju.slots[i].ghoul2 ) {
			trap->G2API_CleanGhoul2Models( &cg_kaiju.slots[i].ghoul2 );
		}
	}
	memset( &cg_kaiju, 0, sizeof( cg_kaiju ) );
}

static cgKaijuSlot_t *CG_Kaiju_GetSlot( int entNum ) {
	int i, freeIdx = -1;
	for ( i = 0; i < CG_KAIJU_MAX_SLOTS; i++ ) {
		if ( cg_kaiju.slots[i].inUse && cg_kaiju.slots[i].entNum == entNum ) {
			return &cg_kaiju.slots[i];
		}
		if ( !cg_kaiju.slots[i].inUse && freeIdx < 0 ) {
			freeIdx = i;
		}
	}
	if ( freeIdx < 0 ) {
		int oldest = 0x7fffffff;
		freeIdx = 0;
		for ( i = 0; i < CG_KAIJU_MAX_SLOTS; i++ ) {
			if ( cg_kaiju.slots[i].lastSeenTime < oldest ) {
				oldest = cg_kaiju.slots[i].lastSeenTime;
				freeIdx = i;
			}
		}
		if ( cg_kaiju.slots[freeIdx].ghoul2 ) {
			trap->G2API_CleanGhoul2Models( &cg_kaiju.slots[freeIdx].ghoul2 );
		}
	}
	memset( &cg_kaiju.slots[freeIdx], 0, sizeof( cgKaijuSlot_t ) );
	cg_kaiju.slots[freeIdx].inUse = qtrue;
	cg_kaiju.slots[freeIdx].entNum = entNum;
	cg_kaiju.slots[freeIdx].boltMouth = -1;
	cg_kaiju.slots[freeIdx].boltChest = -1;
	cg_kaiju.slots[freeIdx].boltTailMid = -1;
	cg_kaiju.slots[freeIdx].lastClip = -1;
	return &cg_kaiju.slots[freeIdx];
}

static void CG_Kaiju_EnsureGhoul2( cgKaijuSlot_t *slot, kaijuSpecies_t species ) {
	qhandle_t skin;
	if ( slot->ghoul2 && slot->species == species && trap->G2_HaveWeGhoul2Models( slot->ghoul2 ) ) {
		return;
	}
	if ( slot->ghoul2 ) {
		trap->G2API_CleanGhoul2Models( &slot->ghoul2 );
	}
	slot->species = species;
	skin = cg_kaiju.skins[species];
	if ( trap->G2API_InitGhoul2Model( &slot->ghoul2, CG_Kaiju_ModelPath( species ), 0, skin, 0, 0, 0 ) >= 0 ) {
		if ( skin ) {
			trap->G2API_SetSkin( slot->ghoul2, 0, skin, skin );
		}
		slot->boltMouth = trap->G2API_AddBolt( slot->ghoul2, 0, "*mouth" );
		slot->boltChest = trap->G2API_AddBolt( slot->ghoul2, 0, "*chest" );
		slot->boltTailMid = trap->G2API_AddBolt( slot->ghoul2, 0, "*tail_mid" );
		slot->lastClip = -1;
	}
}

static void CG_Kaiju_SetClip( cgKaijuSlot_t *slot, int clipIdx, int blendMs, qboolean freezePose ) {
	const kaijuClipRange_t *r;
	int flags;
	float speed;

	if ( !slot->ghoul2 || clipIdx < 0 || clipIdx >= KAIJU_CLIP_COUNT ) {
		return;
	}
	r = &kaijuClipTable[clipIdx];
	flags = ( r->loop && !freezePose ) ? BONE_ANIM_OVERRIDE_LOOP : BONE_ANIM_OVERRIDE_FREEZE;
	if ( blendMs > 0 && !freezePose ) {
		flags |= BONE_ANIM_BLEND;
	}
	speed = freezePose ? 0.0f : ( r->fps / 20.0f ); // Ghoul2 base tick is 20 fps; static tail freezes solidly!
	trap->G2API_SetBoneAnim( slot->ghoul2, 0, "model_root",
		r->startFrame, r->startFrame + r->numFrames,
		flags, speed, cg.time, (float)r->startFrame, blendMs );
	slot->lastClip = clipIdx;
	slot->clipStartTime = cg.time;
	slot->lastWalkPhase = 0.0f;
}

// A giant's cry carries across the city: positional sound falls silent within about a thousand units, a fraction of a
// body thousands tall, so past that it plays at the listener instead of fading to nothing.
static void CG_Kaiju_Cry( centity_t *cent, int channel, sfxHandle_t sfx, float scale ) {
	if ( Distance( cg.refdef.vieworg, cent->lerpOrigin ) > 800.0f + 8.0f * scale ) {
		trap->S_StartLocalSound( sfx, CHAN_LOCAL );
	} else {
		trap->S_StartSound( cent->lerpOrigin, cent->currentState.number, channel, sfx );
	}
}

// a walking Kaiju's foot plants: a thud, ground dust and a shake that reaches far (left plants at 1/4, right at 3/4)
static void CG_Kaiju_Footfalls( cgKaijuSlot_t *slot, centity_t *cent, float scale ) {
	float phase = (float)( ( cg.time - slot->clipStartTime ) % KAIJU_WALK_CYCLE_MS ) / (float)KAIJU_WALK_CYCLE_MS;
	float prev = slot->lastWalkPhase;
	int side;
	slot->lastWalkPhase = phase;
	for ( side = 0; side < 2; side++ ) {
		float plant = side ? 0.75f : 0.25f;
		qboolean crossed = ( prev <= phase ) ? ( prev < plant && phase >= plant ) : ( prev < plant || phase >= plant );
		if ( crossed && cg.time - slot->clipStartTime > 200 ) {
			vec3_t fwd, right, foot, up = { 0.0f, 0.0f, 1.0f };
			int k;
			AngleVectors( cent->lerpAngles, fwd, right, NULL );
			VectorMA( cent->lerpOrigin, ( side ? 9.5f : -9.5f ) * scale, right, foot );
			VectorMA( foot, 6.0f * scale, fwd, foot );
			foot[2] += 8.0f;
			if ( cg_kaiju.sfxStep ) {
				trap->S_StartSound( foot, ENTITYNUM_WORLD, CHAN_AUTO, cg_kaiju.sfxStep );
			}
			CG_DoCameraShake( foot, 9.0f, (int)( 200.0f * scale ), 450 );
			if ( cg_kaiju.fxDust ) {
				for ( k = 0; k < 6; k++ ) {
					vec3_t p;
					float a = (float)k * ( M_PI * 2.0f / 6.0f );
					VectorCopy( foot, p );
					p[0] += cosf( a ) * 5.0f * scale;
					p[1] += sinf( a ) * 5.0f * scale;
					trap->FX_PlayEffectID( cg_kaiju.fxDust, p, up, -1, -1, qfalse );
				}
			}
		}
	}
}

// the breath: a three-layer beam from the mouth (Gojira) or chest cannon (Kiryu) to the server's hit point
static void CG_Kaiju_DrawBreath( cgKaijuSlot_t *slot, centity_t *cent, float scale, const vec3_t scaleVec ) {
	vec3_t muzzle, end, fwd, bdir, toCam, side, mid;
	mdxaBone_t m;
	polyVert_t verts[4];
	float radii[3];
	qhandle_t shs[3];
	int k, bolt = ( slot->species == KAIJU_SPECIES_KIRYU ) ? slot->boltChest : slot->boltMouth;
	qboolean kiryu = ( slot->species == KAIJU_SPECIES_KIRYU ) ? qtrue : qfalse;

	AngleVectors( cent->lerpAngles, fwd, NULL, NULL );
	VectorCopy( cent->lerpOrigin, muzzle );
	VectorMA( muzzle, ( kiryu ? 10.0f : 16.0f ) * scale, fwd, muzzle );
	muzzle[2] += ( kiryu ? 38.0f : 54.0f ) * scale;
	if ( bolt >= 0 && trap->G2API_GetBoltMatrix( slot->ghoul2, 0, bolt, &m, cent->lerpAngles, cent->lerpOrigin,
			cg.time, cgs.gameModels, (float *)scaleVec ) ) {
		BG_GiveMeVectorFromMatrix( &m, ORIGIN, muzzle );
	}
	VectorCopy( cent->currentState.origin2, end );
	if ( VectorCompare( end, vec3_origin ) ) {
		return;	// no hit point yet (the first tick is on its way)
	}
	VectorSubtract( end, muzzle, bdir );
	if ( VectorNormalize( bdir ) < 1.0f ) {
		return;
	}
	VectorAdd( muzzle, end, mid );
	VectorScale( mid, 0.5f, mid );
	VectorSubtract( cg.refdef.vieworg, mid, toCam );
	CrossProduct( toCam, bdir, side );
	if ( VectorNormalize( side ) < 0.001f ) {
		VectorSet( side, 0.0f, 0.0f, 1.0f );
	}
	radii[0] = 5.5f * scale; radii[1] = 2.8f * scale; radii[2] = 1.1f * scale;
	shs[0] = cgs.media.blueSaberGlowShader; shs[1] = cgs.media.blueSaberGlowShader; shs[2] = cgs.media.blueSaberCoreShader;
	for ( k = 0; k < 3; k++ ) {
		int v;
		float flick = 1.0f + 0.12f * sinf( (float)cg.time * 0.05f + (float)k );
		VectorMA( muzzle, -radii[k] * flick, side, verts[0].xyz ); verts[0].st[0] = 0.0f; verts[0].st[1] = 0.0f;
		VectorMA( muzzle,  radii[k] * flick, side, verts[1].xyz ); verts[1].st[0] = 1.0f; verts[1].st[1] = 0.0f;
		VectorMA( end,     radii[k] * flick, side, verts[2].xyz ); verts[2].st[0] = 1.0f; verts[2].st[1] = 1.0f;
		VectorMA( end,    -radii[k] * flick, side, verts[3].xyz ); verts[3].st[0] = 0.0f; verts[3].st[1] = 1.0f;
		for ( v = 0; v < 4; v++ ) {
			verts[v].modulate[0] = verts[v].modulate[1] = verts[v].modulate[2] = verts[v].modulate[3] = 255;
		}
		trap->R_AddPolysToScene( shs[k], 4, verts, 1 );
	}
	if ( kiryu ) {
		trap->R_AddLightToScene( muzzle, 11.0f * scale, 0.12f, 0.42f, 0.68f );
		trap->R_AddLightToScene( end, 24.0f * scale, 0.22f, 0.58f, 0.85f );
	} else {
		trap->R_AddLightToScene( muzzle, 22.0f * scale, 0.22f, 0.62f, 0.92f );
		trap->R_AddLightToScene( end, 34.0f * scale, 0.28f, 0.70f, 0.95f );
	}
	if ( cg.time >= slot->nextBreathFx ) {
		vec3_t up = { 0.0f, 0.0f, 1.0f };
		slot->nextBreathFx = cg.time + 600;	// the impact effect carries its own blast sound: every 90 ms was a roar of static
		if ( cg_kaiju.fxBreathHit ) {
			trap->FX_PlayEffectID( cg_kaiju.fxBreathHit, end, up, -1, -1, qfalse );
		}
		CG_DoCameraShake( end, 5.0f, (int)( 120.0f * scale ), 200 );
	}
}

// Giant Kaiju arterial blood & Star Destroyer hull-pin dripping VFX (uses RT_LINE + gfx/xen_gore/drop so rd-vulkan
// renders pure unlit dark arterial crimson with zero sun-specular salmon-pink blowout!)
static void CG_Kaiju_AddBloodQuad( const vec3_t a, const vec3_t b, float radA, float radB,
	byte r, byte g, byte bl, byte alpha ) {
	refEntity_t re;
	vec3_t delta;

	if ( !cg_kaiju.bloodShader || alpha == 0 ) {
		return;
	}
	VectorSubtract( b, a, delta );
	if ( VectorLengthSquared( delta ) < 0.01f ) {
		return;
	}
	memset( &re, 0, sizeof( re ) );
	re.reType = RT_LINE;
	re.customShader = cg_kaiju.bloodShader;
	VectorCopy( b, re.origin );
	VectorCopy( a, re.oldorigin );
	re.radius = 0.5f * ( radA + radB );
	re.shaderRGBA[0] = r;
	re.shaderRGBA[1] = g;
	re.shaderRGBA[2] = bl;
	re.shaderRGBA[3] = alpha;
	trap->R_AddRefEntityToScene( &re );
}

static void CG_Kaiju_SpawnBloodDrop( const vec3_t org, const vec3_t vel, float radius, float gravity, int lifeMs ) {
	cgKaijuBlood_t *p = &cg_kaiju.blood[cg_kaiju.bloodCursor];
	cg_kaiju.bloodCursor = ( cg_kaiju.bloodCursor + 1 ) % CG_KAIJU_MAX_BLOOD;

	p->active = qtrue;
	p->isWater = qfalse;
	VectorCopy( org, p->pos );
	VectorCopy( vel, p->vel );
	p->radius = radius;
	p->gravity = gravity;
	p->bornTime = cg.time;
	p->lifeMs = lifeMs;
	// Rich deep wet arterial crimson (pure unlit red channel, near-zero G/B so it NEVER washes out pink!)
	p->r = (byte)( 82 + ( rand() % 54 ) );
	p->g = (byte)( 1 + ( rand() % 3 ) );
	p->b = (byte)( 2 + ( rand() % 4 ) );
	p->a = (byte)( 218 + ( rand() % 34 ) );
}

static void CG_Kaiju_SpawnWaterDrop( const vec3_t org, const vec3_t vel, float radius, float gravity, int lifeMs ) {
	cgKaijuBlood_t *p = &cg_kaiju.blood[cg_kaiju.bloodCursor];
	cg_kaiju.bloodCursor = ( cg_kaiju.bloodCursor + 1 ) % CG_KAIJU_MAX_BLOOD;

	p->active = qtrue;
	p->isWater = qtrue;
	VectorCopy( org, p->pos );
	VectorCopy( vel, p->vel );
	p->radius = radius;
	p->gravity = gravity;
	p->bornTime = cg.time;
	p->lifeMs = lifeMs;
	// Bright frothy ocean white / pale seafoam aqua (stays crisp over Beauclair's deep blue bay!)
	p->r = (byte)( 218 + ( rand() % 37 ) );
	p->g = (byte)( 238 + ( rand() % 18 ) );
	p->b = 255;
	p->a = (byte)( 175 + ( rand() % 65 ) );
}

static void CG_Kaiju_DrawWaterRing( const vec3_t center, float radius, float thickness, byte alpha ) {
	const int segs = 32;
	float rIn = Q_max( 10.0f, radius - thickness * 0.5f );
	float rOut = radius + thickness * 0.5f;
	int i;

	if ( alpha < 4 ) {
		return;
	}
	for ( i = 0; i < segs; i++ ) {
		float a0 = ( (float)i / (float)segs ) * ( M_PI * 2.0f );
		float a1 = ( (float)( i + 1 ) / (float)segs ) * ( M_PI * 2.0f );
		float c0 = cosf( a0 ), s0 = sinf( a0 );
		float c1 = cosf( a1 ), s1 = sinf( a1 );
		polyVert_t v[4];
		int k;

		VectorSet( v[0].xyz, center[0] + c0 * rIn,  center[1] + s0 * rIn,  center[2] );
		VectorSet( v[1].xyz, center[0] + c0 * rOut, center[1] + s0 * rOut, center[2] );
		VectorSet( v[2].xyz, center[0] + c1 * rOut, center[1] + s1 * rOut, center[2] );
		VectorSet( v[3].xyz, center[0] + c1 * rIn,  center[1] + s1 * rIn,  center[2] );
		v[0].st[0] = 0.0f; v[0].st[1] = 0.0f;
		v[1].st[0] = 1.0f; v[1].st[1] = 0.0f;
		v[2].st[0] = 1.0f; v[2].st[1] = 1.0f;
		v[3].st[0] = 0.0f; v[3].st[1] = 1.0f;
		for ( k = 0; k < 4; k++ ) {
			v[k].modulate[0] = 228;
			v[k].modulate[1] = 246;
			v[k].modulate[2] = 255;
			v[k].modulate[3] = alpha;
		}
		trap->R_AddPolysToScene( cg_kaiju.bloodShader, 4, v, 1 );
	}
}

static void CG_Kaiju_SpawnBloodBurst( const vec3_t origin, const vec3_t dir, float scale, int count, float power ) {
	vec3_t baseDir, right, up;
	int i;

	VectorCopy( dir, baseDir );
	if ( VectorNormalize( baseDir ) < 0.001f ) {
		VectorSet( baseDir, 1.0f, 0.0f, 0.35f );
		VectorNormalize( baseDir );
	}
	PerpendicularVector( right, baseDir );
	CrossProduct( baseDir, right, up );

	for ( i = 0; i < count; i++ ) {
		vec3_t pos, vel, vdir;
		float spreadR = flrand( -0.95f, 0.95f );
		float spreadU = flrand( -0.70f, 0.60f );
		float spd = flrand( 18.0f, 58.0f ) * scale * power;
		float rad = flrand( 0.45f, 1.45f ) * scale;
		int life = 2400 + ( rand() % 2400 );

		VectorCopy( origin, pos );
		pos[0] += flrand( -10.0f, 10.0f ) * scale;
		pos[1] += flrand( -10.0f, 10.0f ) * scale;
		pos[2] += flrand( -8.0f, 10.0f ) * scale;

		VectorScale( baseDir, flrand( 0.55f, 1.25f ), vdir );
		VectorMA( vdir, spreadR, right, vdir );
		VectorMA( vdir, spreadU, up, vdir );
		VectorNormalize( vdir );
		VectorScale( vdir, spd, vel );
		vel[2] += flrand( -4.0f, 20.0f ) * scale;

		CG_Kaiju_SpawnBloodDrop( pos, vel, rad, 1750.0f + flrand( 0.0f, 750.0f ), life );
	}
}

static void CG_Kaiju_UpdateAndDrawBlood( void ) {
	float dt = 0.0f;
	int i;

	if ( cg_kaiju.lastBloodUpdateMs > 0 && cg.time > cg_kaiju.lastBloodUpdateMs ) {
		dt = (float)( cg.time - cg_kaiju.lastBloodUpdateMs ) * 0.001f;
		if ( dt > 0.05f ) {
			dt = 0.05f;
		}
	}
	cg_kaiju.lastBloodUpdateMs = cg.time;

	for ( i = 0; i < CG_KAIJU_MAX_BLOOD; i++ ) {
		cgKaijuBlood_t *p = &cg_kaiju.blood[i];
		vec3_t vdir, tail;
		float ageFrac, spd, streakLen;
		byte alpha;

		if ( !p->active ) {
			continue;
		}
		if ( cg.time < p->bornTime || cg.time >= p->bornTime + p->lifeMs ) {
			p->active = qfalse;
			continue;
		}

		if ( dt > 0.0f ) {
			p->vel[2] -= p->gravity * dt;
			VectorMA( p->pos, dt, p->vel, p->pos );
			if ( p->pos[2] < ( p->isWater ? -25.0f : 272.0f ) ) {
				p->active = qfalse;
				continue;
			}
		}

		ageFrac = (float)( cg.time - p->bornTime ) / (float)p->lifeMs;
		alpha = (byte)( (float)p->a * ( ageFrac > 0.72f ? ( 1.0f - ( ageFrac - 0.72f ) / 0.28f ) : 1.0f ) );

		VectorCopy( p->vel, vdir );
		spd = VectorNormalize( vdir );
		if ( spd < 1.0f ) {
			VectorSet( vdir, 0.0f, 0.0f, -1.0f );
		}
		streakLen = Com_Clamp( p->radius * 2.6f, p->radius * 7.8f, spd * 0.062f );
		VectorMA( p->pos, -streakLen, vdir, tail );
		CG_Kaiju_AddBloodQuad( tail, p->pos, p->radius * 0.75f, p->radius * 1.15f, p->r, p->g, p->b, alpha );
	}
}

static void CG_Kaiju_DrawPinnedBloodCurtains( const vec3_t origin, const vec3_t angles, float scale ) {
	// 14 sleek organic multi-segment wind-drifting arterial streams pouring from impaled Gojira beneath the Star Destroyer hull!
	// Tapered and translucent enough that Gojira's body & blazing green Saber-Spear stay razor-readable!
	static const float offFwd[14]   = {  11.0f,   6.0f, -11.0f,  15.0f,  -5.0f,   2.0f, -18.0f,   8.0f,
										 -2.0f,  13.0f, -14.0f,  -8.0f,  10.0f, -22.0f };
	static const float offRight[14] = {   0.0f, -10.5f,   9.5f,   6.0f,  -8.0f,  13.0f,  -4.0f, -13.0f,
										  4.5f,  -5.5f,  11.0f, -11.0f,   8.5f,   5.0f };
	static const float offUp[14]    = {  36.0f,  42.0f,  52.0f,  50.0f,  26.0f,  34.0f,  30.0f,  22.0f,
										 46.0f,  38.0f,  48.0f,  32.0f,  18.0f,  28.0f };
	static const float dropLen[14]  = {  98.0f,  76.0f, 108.0f,  84.0f,  64.0f,  86.0f,  62.0f,  58.0f,
										 92.0f,  74.0f,  96.0f,  68.0f,  56.0f,  64.0f };
	vec3_t fwd, right;
	float tSec = (float)cg.time * 0.001f;
	int s, seg;

	AngleVectors( angles, fwd, right, NULL );
	for ( s = 0; s < 14; s++ ) {
		vec3_t pts[5];
		float len = dropLen[s] * scale * ( 0.86f + 0.18f * sinf( tSec * ( 2.6f + 0.35f * s ) + s * 1.4f ) );
		float pulse = 0.85f + 0.22f * sinf( tSec * ( 6.2f + 0.6f * s ) + s * 2.1f );
		float rad0 = ( 0.52f + 0.38f * ( ( s % 3 ) == 0 ? 1.0f : 0.45f ) ) * scale * pulse;

		VectorCopy( origin, pts[0] );
		VectorMA( pts[0], offFwd[s] * scale, fwd, pts[0] );
		VectorMA( pts[0], offRight[s] * scale, right, pts[0] );
		pts[0][2] += offUp[s] * scale;

		for ( seg = 1; seg <= 4; seg++ ) {
			float f = (float)seg * 0.25f;
			float waveR = sinf( tSec * ( 4.8f + 0.5f * s ) - f * 4.2f + s * 1.7f ) * ( 4.2f * f * f ) * scale;
			float waveF = cosf( tSec * ( 3.7f + 0.4f * s ) - f * 3.5f + s * 2.3f ) * ( 3.2f * f * f ) * scale;
			float driftR = ( ( s & 1 ) ? 1.0f : -1.0f ) * ( 4.8f * f * f ) * scale;
			VectorCopy( pts[0], pts[seg] );
			VectorMA( pts[seg], waveR + driftR, right, pts[seg] );
			VectorMA( pts[seg], waveF, fwd, pts[seg] );
			pts[seg][2] -= len * f;
			if ( pts[seg][2] < 320.0f ) {
				pts[seg][2] = 320.0f;
			}
		}
		for ( seg = 0; seg < 4; seg++ ) {
			float fA = (float)seg * 0.25f;
			float fB = (float)( seg + 1 ) * 0.25f;
			float rA = rad0 * ( 1.0f - 0.62f * fA );
			float rB = rad0 * ( 1.0f - 0.62f * fB );
			byte alpha = (byte)( 215.0f * ( 1.0f - 0.42f * fA ) );
			byte red = (byte)( 118 - seg * 12 );
			CG_Kaiju_AddBloodQuad( pts[seg], pts[seg + 1], rA, rB, red, 2, 3, alpha );
		}
	}
}

qboolean CG_Kaiju_DrawEntity( centity_t *cent ) {
	entityState_t *es;
	cgKaijuSlot_t *slot;
	refEntity_t ent;
	vec3_t scaleVec;
	float scale;
	int clipIdx, flags;

	if ( !cent ) {
		return qfalse;
	}
	es = &cent->currentState;
	if ( es->eType != ET_GENERAL ) {
		return qfalse;
	}
	if ( es->weapon == KAIJU_TAIL_BLOCK_TAG ) {
		return qtrue; // Invisible collision volume along Gojira's curled street-blocking tail
	}
	if ( es->weapon != KAIJU_ENTITY_WEAPON_TAG ) {
		return qfalse;
	}
	if ( ( es->eFlags & EF_NODRAW ) || CG_BladeMode_HidesBody( cent ) ) {
		return qtrue;
	}

	CG_Kaiju_EnsureAssets();
	slot = CG_Kaiju_GetSlot( es->number );
	slot->lastSeenTime = cg.time;
	{
		kaijuSpecies_t species = ( es->modelindex2 == KAIJU_SPECIES_KIRYU ) ? KAIJU_SPECIES_KIRYU : KAIJU_SPECIES_GOJIRA;
		CG_Kaiju_EnsureGhoul2( slot, species );
	}
	if ( !slot->ghoul2 ) {
		return qtrue;
	}

	scale = KAIJU_SCALE_DECODE( es->iModelScale );
	flags = es->generic1;
	clipIdx = es->frame;
	if ( clipIdx < 0 || clipIdx >= KAIJU_CLIP_COUNT ) {
		clipIdx = KAIJU_CLIP_IDLE;
	}
	{
		qboolean newAction = ( es->time2 > 0 && es->time2 != slot->lastActionTime ) ? qtrue : qfalse;
		qboolean freezeTail = ( ( flags & KAIJU_FLAG_TAIL_ONLY ) && clipIdx == KAIJU_CLIP_TAIL_BLOCK ) ? qtrue : qfalse;
		if ( clipIdx != slot->lastClip || newAction ) {
			CG_Kaiju_SetClip( slot, clipIdx, freezeTail ? 0 : 180, freezeTail );
			if ( newAction ) {
				slot->lastActionTime = es->time2;
			}
		}
	}

	if ( slot->lastClip == KAIJU_CLIP_WALK && !( flags & KAIJU_FLAG_DEAD ) && !CG_Eva_InCockpit() ) {
		CG_Kaiju_Footfalls( slot, cent, scale );
	}
	if ( ( flags & KAIJU_FLAG_BREATH ) && es->time2 > 0 && es->time2 != slot->lastRoarSoundTime ) {
		slot->lastRoarSoundTime = es->time2;	// one cry per breath
		if ( !CG_Eva_InCockpit() ) {
			if ( cg_kaiju.sfxRoar ) {
				CG_Kaiju_Cry( cent, CHAN_VOICE, cg_kaiju.sfxRoar, scale );
			}
			if ( cg_kaiju.sfxBreath ) {
				trap->S_StartSound( cent->lerpOrigin, es->number, CHAN_BODY, cg_kaiju.sfxBreath );
			}
		}
	}

	// Trigger roar audio once per roar event (silenced during sealed EVA Entry Plug cockpit cut-in!)
	if ( ( flags & KAIJU_FLAG_ROARING ) && es->time2 > 0 && es->time2 != slot->lastRoarSoundTime ) {
		slot->lastRoarSoundTime = es->time2;
		if ( !CG_Eva_InCockpit() && cg_kaiju.sfxRoar ) {
			CG_Kaiju_Cry( cent, CHAN_VOICE, cg_kaiju.sfxRoar, scale );
		}
	}

	memset( &ent, 0, sizeof( ent ) );
	ent.reType = RT_MODEL;
	ent.ghoul2 = slot->ghoul2;
	ent.customSkin = cg_kaiju.skins[slot->species];
	ent.radius = 128.0f * scale; // Generous scaled cull radius so giant curled tail & dorsal plates never frustum-cull
	ent.shaderRGBA[0] = ent.shaderRGBA[1] = ent.shaderRGBA[2] = ent.shaderRGBA[3] = 255;
	VectorCopy( cent->lerpOrigin, ent.origin );
	VectorCopy( cent->lerpOrigin, ent.oldorigin );
	VectorCopy( cent->lerpAngles, ent.angles );
	AnglesToAxis( cent->lerpAngles, ent.axis );
	VectorSet( scaleVec, scale, scale, scale );
	VectorCopy( scaleVec, ent.modelScale );
	if ( scale != 1.0f ) {
		VectorScale( ent.axis[0], scale, ent.axis[0] );
		VectorScale( ent.axis[1], scale, ent.axis[1] );
		VectorScale( ent.axis[2], scale, ent.axis[2] );
		ent.nonNormalizedAxes = qtrue;
	}
	ent.renderfx = RF_LIGHTING_ORIGIN;
	VectorCopy( cent->lerpOrigin, ent.lightingOrigin );
	ent.lightingOrigin[2] += 36.0f * scale;

	// If Gojira's tail was severed while still alive, hardware-clip the rear tail stump cleanly!
	// Conversely, KAIJU_FLAG_TAIL_ONLY renders ONLY the colossal curled tail jutting across the street (teasing Gojira without revealing his body!).
	if ( flags & KAIJU_FLAG_TAIL_ONLY ) {
		uintptr_t ptr;
		// Ghoul2 RootMatrix maps forward to +X, rear tail to -X, up to +Z:
		// Plane 0: keep pos.x <= -18 (rear tail only, discard torso/legs/head)
		// Plane 1: keep pos.z <= +20 (low curled tail only, discard upper dorsal back)
		slot->tailClipPlane[0] = -1.0f;
		slot->tailClipPlane[1] = 0.0f;
		slot->tailClipPlane[2] = 0.0f;
		slot->tailClipPlane[3] = 18.0f;
		slot->tailClipPlane[4] = 0.0f;
		slot->tailClipPlane[5] = 0.0f;
		slot->tailClipPlane[6] = -1.0f;
		slot->tailClipPlane[7] = -20.0f;
		ent.renderfx |= RF_SLICE_PLANE;
		ptr = (uintptr_t)slot->tailClipPlane;
		ent.data.slice.planesLo = (unsigned int)( ptr & 0xffffffffu );
		ent.data.slice.planesHi = (unsigned int)( ( ptr >> 32 ) & 0xffffffffu );
		ent.data.slice.planeCount = 2;
		ent.data.slice.searWidth = 0.0f;
		ent.data.slice.searHeat = 0.0f;
	} else if ( flags & KAIJU_FLAG_TAIL_SEVERED ) {
		uintptr_t ptr;
		slot->tailClipPlane[0] = 0.0f;
		slot->tailClipPlane[1] = -1.0f; // keep model -Y (forward torso), discard tail past +Y=24
		slot->tailClipPlane[2] = 0.0f;
		slot->tailClipPlane[3] = -24.0f;
		ent.renderfx |= RF_SLICE_PLANE;
		ptr = (uintptr_t)slot->tailClipPlane;
		ent.data.slice.planesLo = (unsigned int)( ptr & 0xffffffffu );
		ent.data.slice.planesHi = (unsigned int)( ( ptr >> 32 ) & 0xffffffffu );
		ent.data.slice.planeCount = 1;
		ent.data.slice.searWidth = 2.8f;
		ent.data.slice.searHeat = 0.7f;
	}

	trap->R_AddRefEntityToScene( &ent );

	// Cache exact rendered refEntity_t so MGR Blade Mode can clone & multi-slice Gojira's posed Ghoul2 body!
	CG_BladeMode_CachePlayerRef( es->number, &ent );

	if ( ( flags & KAIJU_FLAG_BREATH ) && !( flags & ( KAIJU_FLAG_IMPALED | KAIJU_FLAG_DEAD ) ) ) {
		CG_Kaiju_DrawBreath( slot, cent, scale, scaleVec );
	}

	// Roar glow: Heisei Gojira atomic-blue dorsal spine & mouth charge; Kiryu Absolute Zero chest cannon + gold eyes!
	// (the breath charges the same glow)
	if ( !( flags & ( KAIJU_FLAG_IMPALED | KAIJU_FLAG_DEAD ) ) &&
		( ( flags & ( KAIJU_FLAG_ROARING | KAIJU_FLAG_BREATH ) ) || slot->lastClip == KAIJU_CLIP_BREATH ) ) {
		mdxaBone_t m;
		vec3_t mouthPos, backPos, chestPos, fwd;
		AngleVectors( cent->lerpAngles, fwd, NULL, NULL );

		if ( slot->species == KAIJU_SPECIES_KIRYU ) {
			VectorCopy( cent->lerpOrigin, chestPos );
			VectorMA( chestPos, 10.0f * scale, fwd, chestPos );
			chestPos[2] += 38.0f * scale;
			if ( slot->boltChest >= 0 &&
				trap->G2API_GetBoltMatrix( slot->ghoul2, 0, slot->boltChest, &m,
					cent->lerpAngles, cent->lerpOrigin, cg.time, cgs.gameModels, scaleVec ) ) {
				BG_GiveMeVectorFromMatrix( &m, ORIGIN, chestPos );
			}
			// Crisp icy-cyan Absolute Zero chest core light inside the opened chest armor doors!
			trap->R_AddLightToScene( chestPos, 14.0f * scale, 0.14f, 0.68f, 1.0f );
			if ( slot->boltMouth >= 0 &&
				trap->G2API_GetBoltMatrix( slot->ghoul2, 0, slot->boltMouth, &m,
					cent->lerpAngles, cent->lerpOrigin, cg.time, cgs.gameModels, scaleVec ) ) {
				BG_GiveMeVectorFromMatrix( &m, ORIGIN, mouthPos );
				trap->R_AddLightToScene( mouthPos, 9.0f * scale, 0.72f, 0.45f, 0.08f );
			}
		} else {
			VectorCopy( cent->lerpOrigin, backPos );
			VectorMA( backPos, -12.0f * scale, fwd, backPos );
			backPos[2] += 34.0f * scale;
			trap->R_AddLightToScene( backPos, 42.0f * scale, 0.18f, 0.65f, 1.0f );

			if ( slot->boltMouth >= 0 &&
				trap->G2API_GetBoltMatrix( slot->ghoul2, 0, slot->boltMouth, &m,
					cent->lerpAngles, cent->lerpOrigin, cg.time, cgs.gameModels, scaleVec ) ) {
				BG_GiveMeVectorFromMatrix( &m, ORIGIN, mouthPos );
				trap->R_AddLightToScene( mouthPos, 28.0f * scale, 0.30f, 0.80f, 1.0f );
			}
		}
	}

	// If Gojira is pinned/impaled via static command (no live EVA_SPEAR_WEAPON_TAG entity), render static spear
	if ( ( flags & KAIJU_FLAG_IMPALED ) && !( flags & KAIJU_FLAG_EXTERNAL_SPEAR ) ) {
		vec3_t chestPos, fwd, hiltStart, spearBack, spearTip, mid, toCam, bdir, side;
		polyVert_t verts[4];
		int k;
		AngleVectors( cent->lerpAngles, fwd, NULL, NULL );
		VectorCopy( cent->lerpOrigin, chestPos );
		VectorMA( chestPos, 6.0f * scale, fwd, chestPos );
		chestPos[2] += 36.0f * scale;
		// Thrown upward from the city below: hilt sticks out front-down, blade plunges up through chest & dorsal hull!
		VectorMA( chestPos, 30.0f * scale, fwd, spearBack );
		spearBack[2] -= 18.0f * scale;
		VectorMA( chestPos, -26.0f * scale, fwd, spearTip );
		spearTip[2] += 32.0f * scale;

		VectorAdd( spearBack, spearTip, mid );
		VectorScale( mid, 0.5f, mid );
		VectorSubtract( cg.refdef.vieworg, mid, toCam );
		VectorSubtract( spearTip, spearBack, bdir );
		if ( VectorNormalize( bdir ) > 0.001f ) {
			float radii[3] = { 4.4f * scale, 2.3f * scale, 1.15f * scale };
			qhandle_t shs[3] = { cgs.media.greenSaberGlowShader, cgs.media.greenSaberGlowShader, cgs.media.greenSaberCoreShader };
			CrossProduct( toCam, bdir, side );
			if ( VectorNormalize( side ) < 0.001f ) {
				VectorSet( side, 0.0f, 0.0f, 1.0f );
			}
			// Giant metallic EVA saber hilt tail jutting out from Gojira's chest
			VectorMA( spearBack, -9.0f * scale, bdir, hiltStart );
			VectorMA( hiltStart, -1.6f * scale, side, verts[0].xyz ); verts[0].st[0] = 0.0f; verts[0].st[1] = 0.0f;
			VectorMA( hiltStart,  1.6f * scale, side, verts[1].xyz ); verts[1].st[0] = 1.0f; verts[1].st[1] = 0.0f;
			VectorMA( spearBack,  1.6f * scale, side, verts[2].xyz ); verts[2].st[0] = 1.0f; verts[2].st[1] = 1.0f;
			VectorMA( spearBack, -1.6f * scale, side, verts[3].xyz ); verts[3].st[0] = 0.0f; verts[3].st[1] = 1.0f;
			for ( k = 0; k < 4; k++ ) {
				verts[k].modulate[0] = 58; verts[k].modulate[1] = 64; verts[k].modulate[2] = 74; verts[k].modulate[3] = 255;
			}
			trap->R_AddPolysToScene( cgs.media.whiteShader, 4, verts, 1 );

			// 3-layer blazing neon-green lightsaber blade transfixing Gojira into the Star Destroyer belly
			for ( k = 0; k < 3; k++ ) {
				int v;
				VectorMA( spearBack, -radii[k], side, verts[0].xyz ); verts[0].st[0] = 0.0f; verts[0].st[1] = 0.0f;
				VectorMA( spearBack,  radii[k], side, verts[1].xyz ); verts[1].st[0] = 1.0f; verts[1].st[1] = 0.0f;
				VectorMA( spearTip,   radii[k], side, verts[2].xyz ); verts[2].st[0] = 1.0f; verts[2].st[1] = 1.0f;
				VectorMA( spearTip,  -radii[k], side, verts[3].xyz ); verts[3].st[0] = 0.0f; verts[3].st[1] = 1.0f;
				for ( v = 0; v < 4; v++ ) {
					verts[v].modulate[0] = verts[v].modulate[1] = verts[v].modulate[2] = verts[v].modulate[3] = 255;
				}
				trap->R_AddPolysToScene( shs[k], 4, verts, 1 );
			}
		}
		trap->R_AddLightToScene( chestPos, 11.0f * scale, 0.18f, 0.85f, 0.25f );
	}

	// Giant Kaiju arterial blood: heavy combat slash splatters, impale eruption, sky-carry trail & Star Destroyer pin pouring everywhere!
	if ( slot->species == KAIJU_SPECIES_GOJIRA ) {
		vec3_t fwd, right, chestPos, moveDelta;
		float moveDist;
		int bloodHitMs = (int)es->angles2[0];
		qboolean isImpaled = ( flags & KAIJU_FLAG_IMPALED ) ? qtrue : qfalse;

		AngleVectors( cent->lerpAngles, fwd, right, NULL );
		VectorCopy( cent->lerpOrigin, chestPos );
		VectorMA( chestPos, 6.0f * scale, fwd, chestPos );
		chestPos[2] += 36.0f * scale;

		VectorSubtract( cent->lerpOrigin, slot->prevOrigin, moveDelta );
		moveDist = VectorLength( moveDelta );
		VectorCopy( cent->lerpOrigin, slot->prevOrigin );

		// 0. Bay Water-Breach FX when 100m Heisei Gojira erupts out of Beauclair bay!
		if ( !( flags & KAIJU_FLAG_IMPALED ) ) {
			if ( cent->lerpOrigin[2] < -1200.0f ) {
				slot->wasSubmerged = qtrue;
			}
			if ( slot->wasSubmerged && cent->lerpOrigin[2] > -2800.0f && slot->waterBreachStartMs == 0 ) {
				slot->waterBreachStartMs = cg.time;
				if ( !CG_Eva_InCockpit() ) {
					if ( cg_kaiju.sfxWaterBreach ) {
						trap->S_StartLocalSound( cg_kaiju.sfxWaterBreach, CHAN_AUTO );
					}
					CG_DoCameraShake( cent->lerpOrigin, 7.5f, (int)( 260.0f * scale ), 950 );
				}
			}
			if ( slot->waterBreachStartMs > 0 ) {
				int bElapsed = cg.time - slot->waterBreachStartMs;
				vec3_t surfCenter;
				VectorSet( surfCenter, cent->lerpOrigin[0], cent->lerpOrigin[1], 18.0f );

				// Expanding frothy concentric ocean foam rings at the water surface (Z = 18)
				if ( bElapsed >= 0 && bElapsed < 3100 ) {
					int rIdx;
					for ( rIdx = 0; rIdx < 3; rIdx++ ) {
						int rEl = bElapsed - rIdx * 340;
						if ( rEl > 0 && rEl < 2100 ) {
							float rt = (float)rEl / 2100.0f;
							float ease = 1.0f - ( 1.0f - rt ) * ( 1.0f - rt );
							float rad = ( 14.0f + 72.0f * ease ) * scale;
							float thick = ( 7.5f - 3.5f * rt ) * scale;
							byte alpha = (byte)( 170.0f * ( 1.0f - rt ) );
							CG_Kaiju_DrawWaterRing( surfCenter, rad, thick, alpha );
						}
					}
				}

				// Towering erupting sea-spray plumes & cascading ocean sheets while rising and settling!
				if ( bElapsed >= 0 && bElapsed < 1750 && cg.time >= slot->nextWaterFxMs ) {
					int w;
					float intensity = ( bElapsed < 1050 ) ? 1.0f : ( 1.0f - (float)( bElapsed - 1050 ) / 700.0f );
					int count = (int)( 20.0f * intensity ) + 6;
					slot->nextWaterFxMs = cg.time + 26;
					for ( w = 0; w < count; w++ ) {
						vec3_t wPos, wVel;
						float ang = flrand( 0.0f, M_PI * 2.0f );
						float ringR = flrand( 9.0f, 20.0f ) * scale;
						float outSpd = flrand( 9.0f, 23.0f ) * scale * ( 0.6f + 0.45f * intensity );
						float upSpd = flrand( 20.0f, 48.0f ) * scale * intensity;
						VectorSet( wPos,
							cent->lerpOrigin[0] + cosf( ang ) * ringR,
							cent->lerpOrigin[1] + sinf( ang ) * ringR,
							flrand( 12.0f, 150.0f ) );
						VectorSet( wVel,
							cosf( ang ) * outSpd + flrand( -4.0f, 4.0f ) * scale,
							sinf( ang ) * outSpd + flrand( -4.0f, 4.0f ) * scale,
							upSpd );
						CG_Kaiju_SpawnWaterDrop( wPos, wVel,
							flrand( 0.52f, 1.32f ) * scale,
							2600.0f,
							1100 + ( rand() % 750 ) );
					}
				}
			}

			// Subtle persistent shin-level seafoam ring while Gojira stands shin-deep in Beauclair bay!
			if ( cent->lerpOrigin[2] < -160.0f && cent->lerpOrigin[2] > -600.0f ) {
				vec3_t surfCenter;
				float pulse = fmodf( (float)cg.time * 0.00075f, 1.0f );
				VectorSet( surfCenter, cent->lerpOrigin[0], cent->lerpOrigin[1], 14.0f );
				CG_Kaiju_DrawWaterRing( surfCenter, ( 15.0f + 16.0f * pulse ) * scale, 3.8f * scale,
					(byte)( 92.0f * ( 1.0f - pulse ) ) );
			}
		}

		// 1. Combat lightsaber slash hit -> explosive dark-crimson arterial blood fountain!
		if ( bloodHitMs > 0 && bloodHitMs != slot->lastBloodHitTime ) {
			vec3_t slashAng, slashDir, frontDir;
			slot->lastBloodHitTime = bloodHitMs;
			slot->woundBleedUntil = cg.time + 14000;
			VectorSet( slashAng, -18.0f, es->angles2[2], 0.0f );
			AngleVectors( slashAng, slashDir, NULL, NULL );
			CG_Kaiju_SpawnBloodBurst( chestPos, slashDir, scale, 96, 2.5f );
			VectorScale( fwd, 0.85f, frontDir );
			frontDir[2] = 0.45f;
			CG_Kaiju_SpawnBloodBurst( chestPos, frontDir, scale, 40, 2.1f );
		}

		// 2. First moment of Giant Saber-Spear chest impale -> colossal arterial eruption!
		if ( isImpaled && !slot->wasImpaled ) {
			vec3_t burstDir;
			slot->wasImpaled = qtrue;
			slot->woundBleedUntil = cg.time + 30000;
			VectorScale( fwd, 0.65f, burstDir );
			burstDir[2] = 0.75f;
			CG_Kaiju_SpawnBloodBurst( chestPos, burstDir, scale, 110, 2.7f );
			VectorScale( fwd, -0.75f, burstDir );
			burstDir[2] = 0.55f;
			CG_Kaiju_SpawnBloodBurst( chestPos, burstDir, scale, 56, 2.1f );
		} else if ( !isImpaled ) {
			slot->wasImpaled = qfalse;
		}

		// 3. Continuous dripping & pouring everywhere when impaled/pinned OR wounded in fight!
		if ( isImpaled ) {
			qboolean inFlight = ( moveDist > 12.0f ) ? qtrue : qfalse;
			if ( !inFlight ) {
				CG_Kaiju_DrawPinnedBloodCurtains( cent->lerpOrigin, cent->lerpAngles, scale );
			}
			if ( cg.time >= slot->nextDripTime ) {
				int d, count = inFlight ? 12 : 20;
				slot->nextDripTime = cg.time + 22;
				for ( d = 0; d < count; d++ ) {
					vec3_t wPos, wVel;
					int site = d % 7;
					VectorCopy( cent->lerpOrigin, wPos );
					switch ( site ) {
					case 0: // Chest spear entry wound (heavy gush!)
						VectorMA( wPos, 10.0f * scale, fwd, wPos );
						wPos[2] += 36.0f * scale;
						break;
					case 1: // Dorsal Star Destroyer hull exit scar!
						VectorMA( wPos, -10.0f * scale, fwd, wPos );
						wPos[2] += 54.0f * scale;
						break;
					case 2: // Jaw / roaring mouth blood pour
						VectorMA( wPos, 14.0f * scale, fwd, wPos );
						wPos[2] += 50.0f * scale;
						break;
					case 3: // Left flank / claw
						VectorMA( wPos, -12.0f * scale, right, wPos );
						wPos[2] += 30.0f * scale;
						break;
					case 4: // Right flank / claw
						VectorMA( wPos, 12.0f * scale, right, wPos );
						wPos[2] += 32.0f * scale;
						break;
					case 5: // Hanging legs / belly
						VectorMA( wPos, flrand( -8.0f, 8.0f ) * scale, right, wPos );
						wPos[2] += 14.0f * scale;
						break;
					default: // Curled tail dripping
						VectorMA( wPos, -24.0f * scale, fwd, wPos );
						VectorMA( wPos, flrand( -10.0f, 10.0f ) * scale, right, wPos );
						wPos[2] += 26.0f * scale;
						break;
					}
					wPos[0] += flrand( -6.5f, 6.5f ) * scale;
					wPos[1] += flrand( -6.5f, 6.5f ) * scale;
					wPos[2] += flrand( -5.0f, 5.0f ) * scale;

					VectorSet( wVel,
						flrand( -28.0f, 28.0f ) * scale,
						flrand( -28.0f, 28.0f ) * scale,
						inFlight ? flrand( -24.0f, 10.0f ) * scale : flrand( -48.0f, -6.0f ) * scale );
					CG_Kaiju_SpawnBloodDrop( wPos, wVel,
						flrand( 0.42f, 1.32f ) * scale,
						inFlight ? 1300.0f : 1680.0f,
						inFlight ? 2800 : 5200 );
				}
			}
		} else if ( cg.time < slot->woundBleedUntil && cg.time >= slot->nextDripTime ) {
			int d;
			slot->nextDripTime = cg.time + 45;
			for ( d = 0; d < 6; d++ ) {
				vec3_t wPos, wVel;
				VectorCopy( chestPos, wPos );
				wPos[0] += flrand( -12.0f, 12.0f ) * scale;
				wPos[1] += flrand( -12.0f, 12.0f ) * scale;
				wPos[2] += flrand( -10.0f, 10.0f ) * scale;
				VectorSet( wVel, flrand( -14.0f, 14.0f ) * scale, flrand( -14.0f, 14.0f ) * scale, flrand( -15.0f, 8.0f ) * scale );
				CG_Kaiju_SpawnBloodDrop( wPos, wVel, flrand( 0.75f, 1.85f ) * scale, 1500.0f, 2400 );
			}
		}
	}

	CG_Kaiju_UpdateAndDrawBlood();

	return qtrue;
}
