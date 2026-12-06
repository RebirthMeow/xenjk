#pragma once

// xenjk: Playable EVA Unit-01 + anime-faithful +use boarding/activation sequence
// Shared between game (g_eva.c) and cgame (cg_eva.c).

#include "qcommon/q_shared.h"

// Markers stored in entityState_t.weapon on ET_GENERAL EVA entities.
#define EVA_ENTITY_WEAPON_TAG		199
#define EVA_SCAFFOLD_WEAPON_TAG		198
#define EVA_SPEAR_WEAPON_TAG		195

// Giant thrown Saber-Spear phases (synced in entityState_t.generic1 on EVA_SPEAR_WEAPON_TAG)
typedef enum evaSpearPhase_e {
	EVA_SPEAR_FLY = 0,		// Blazing emerald lance streaking from EVA's hand toward Kaiju
	EVA_SPEAR_CARRY = 1,	// Skewered Kaiju rocketing skyward on the spear toward the Star Destroyer hull!
	EVA_SPEAR_PINNED = 2	// Slammed & pinned flush into the Star Destroyer ventral armor (shockwave + glowing spear!)
} evaSpearPhase_t;

// Model / asset paths (packed into zz_eva_unit01.pk3 by tools/eva/build_eva_pack.py)
#define EVA_MODEL_PATH				"models/players/eva01/model.glm"
#define EVA_COCKPIT_MODEL_PATH		"models/xenjk/eva/cockpit.md3"
#define EVA_ENTRYPLUG_MODEL_PATH	"models/xenjk/eva/entryplug.md3"
#define EVA_SCAFFOLD_MODEL_PATH		"models/xenjk/eva/scaffolding.md3"
#define EVA_SHADER_ACTIVE			"models/players/eva01/eva01"
#define EVA_SHADER_INACTIVE			"models/players/eva01/eva01_off"

// Base height of model.glm at scale 1.0 (JKA units)
#define EVA_BASE_HEIGHT				64.0f

// Scale encoding in 10-bit entityState_t.iModelScale (0..1023 -> 0.0..102.3x, supports true 46x canon EVA!)
#define EVA_SCALE_ENCODE( s )		( (int)Com_Clamp( 10.0f, 1020.0f, (s) * 10.0f + 0.5f ) )
#define EVA_SCALE_DECODE( i )		( ( (i) > 0 ) ? ( (float)(i) * 0.1f ) : 8.0f )

// Boarding / piloting state machine (synced in entityState_t.generic1)
typedef enum evaPhase_e {
	EVA_PHASE_PARKED = 0,			// Dormant upright-hunched EVA in NERV gantry with Entry Plug ALREADY open & ready!
	EVA_PHASE_BOARD_LEAP = 1,		// Beat A: Pilot grapples up into open Entry Plug -> hatch seals -> plug slides down into spine!
	EVA_PHASE_BOARD_COCKPIT = 2,	// Beat B: NERV Entry Plug cockpit cut-in with rising orange LCL flood + neural sync HUD
	EVA_PHASE_BOARD_ACTIVATE = 3,	// Beat C: Eyes/stripes flare, head snaps up & EVA rises upright, giant lightsaber ignites!
	EVA_PHASE_PILOT = 4,			// Full playable EVA Unit-01 control + giant saber + Blade Mode
	EVA_PHASE_EXITING = 5			// Powers down to upright hunched stance & ejects pilot
} evaPhase_t;

// Phase durations (ms)
#define EVA_BEAT_A_MS				2200
#define EVA_BEAT_B_MS				2100
#define EVA_BEAT_C_MS				2200
#define EVA_EXIT_MS					1400

// Beat C saber ignition trigger offset (ms into Beat C)
#define EVA_SABER_IGNITE_MS			1250
#define EVA_SABER_EXTEND_MS			500

// EVA animation clip IDs (synced in entityState_t.frame)
typedef enum evaClip_e {
	EVA_CLIP_REST = 0,
	EVA_CLIP_INACTIVE = 1,
	EVA_CLIP_ACTIVATE = 2,
	EVA_CLIP_SHUTDOWN = 3,
	EVA_CLIP_IDLE = 4,
	EVA_CLIP_RUN = 5,
	EVA_CLIP_SPRINT = 6,
	EVA_CLIP_ATTACK1 = 7,
	EVA_CLIP_ATTACK2 = 8,
	EVA_CLIP_ATTACK_HEAVY = 9,
	EVA_CLIP_CHARGE = 10,
	EVA_CLIP_KNEEL_LP = 11,
	EVA_CLIP_KNEEL_RISE = 12,
	EVA_CLIP_KNEEL_DOWN = 13,
	EVA_CLIP_TIRE_IDLE = 14,
	EVA_CLIP_WAKE_RISE = 15,
	EVA_CLIP_WAKE_DOWN = 16,
	EVA_CLIP_ATTACK_DIAG_DOWN = 17,
	EVA_CLIP_ATTACK_DIAG_UP = 18,
	EVA_CLIP_ATTACK_VERT = 19,
	EVA_CLIP_COUNT
} evaClip_t;

typedef struct evaClipRange_s {
	int			startFrame;
	int			numFrames;
	qboolean	loop;
	float		fps;
} evaClipRange_t;

// Exact frame table produced by tools/eva/build_eva_pack.py
static const evaClipRange_t evaClipTable[EVA_CLIP_COUNT] = {
	{   0,  1, qfalse, 30.0f },	// EVA_CLIP_REST
	{   1, 11, qtrue,  20.0f },	// EVA_CLIP_INACTIVE
	{  12, 71, qfalse, 30.0f },	// EVA_CLIP_ACTIVATE
	{  83, 61, qfalse, 36.0f },	// EVA_CLIP_SHUTDOWN
	{ 144, 61, qtrue,  30.0f },	// EVA_CLIP_IDLE
	{ 205, 19, qtrue,  30.0f },	// EVA_CLIP_RUN
	{ 224, 19, qtrue,  34.0f },	// EVA_CLIP_SPRINT
	{ 243, 36, qfalse, 36.0f },	// EVA_CLIP_ATTACK1
	{ 279, 36, qfalse, 36.0f },	// EVA_CLIP_ATTACK2
	{ 315, 69, qfalse, 36.0f },	// EVA_CLIP_ATTACK_HEAVY
	{ 384, 21, qtrue,  24.0f },	// EVA_CLIP_CHARGE
	{ 405, 27, qtrue,  22.0f },	// EVA_CLIP_KNEEL_LP
	{ 432, 40, qfalse, 22.0f },	// EVA_CLIP_KNEEL_RISE
	{ 472, 40, qfalse, 26.0f },	// EVA_CLIP_KNEEL_DOWN
	{ 512, 31, qtrue,  20.0f },	// EVA_CLIP_TIRE_IDLE  (official upright powered-down launch cage stance!)
	{ 543, 61, qfalse, 28.0f },	// EVA_CLIP_WAKE_RISE  (official 61f head-lift & upright activation rise!)
	{ 604, 56, qfalse, 38.0f },	// EVA_CLIP_WAKE_DOWN  (official 56f power-down slump!)
	{ 660, 41, qfalse, 38.0f },	// EVA_CLIP_ATTACK_DIAG_DOWN (LAN attack3: diagonal top-left -> bottom-right \)
	{ 701, 36, qfalse, 38.0f },	// EVA_CLIP_ATTACK_DIAG_UP   (RPS attack1: diagonal sweep /)
	{ 737, 36, qfalse, 38.0f },	// EVA_CLIP_ATTACK_VERT      (KNF attack3: true overhead straight-down chop |)
};

// Compute exact circular dorsal Entry Plug port center in world space (anm_ig_inactivity_v1 f=55..85)
// Exact skinned centroid of the 100 dark port-hole vertices in local JKA space: (-0.96, -1.24, 41.69) -> right = -Y = +1.24
static QINLINE void BG_EvaParkedNapePos( const vec3_t evaOrigin, float evaYaw, float evaScale, vec3_t outPos ) {
	vec3_t fwd, right, ang;
	VectorSet( ang, 0.0f, evaYaw, 0.0f );
	AngleVectors( ang, fwd, right, NULL );
	VectorCopy( evaOrigin, outPos );
	VectorMA( outPos, -0.96f * evaScale, fwd, outPos );
	VectorMA( outPos,  1.24f * evaScale, right, outPos );
	outPos[2] += 41.69f * evaScale;
}

// Compute the ALREADY-OPEN Entry Plug hatch target position (where Tifa grapples into!)
// Extended plug sits nearly vertical along EVA's spine axis (-0.12*fwd + 0.993*up); open amber hatch is at +5.2 along plug axis.
static QINLINE void BG_EvaOpenHatchPos( const vec3_t evaOrigin, float evaYaw, float evaScale, vec3_t outPos ) {
	vec3_t fwd, ang, nape;
	BG_EvaParkedNapePos( evaOrigin, evaYaw, evaScale, nape );
	VectorSet( ang, 0.0f, evaYaw, 0.0f );
	AngleVectors( ang, fwd, NULL, NULL );
	VectorCopy( nape, outPos );
	VectorMA( outPos, -0.62f * evaScale, fwd, outPos );
	outPos[2] += 5.16f * evaScale;
}

// Entry Plug slide fraction during Beat A:
//   Parked / 0..1220ms : 1.0 (ALREADY extended & open in the NERV loader rail, waiting for Tifa!)
//   1220..2100ms       : 1.0 -> 0.0 (pulls straight down along the spine axis & locks flush inside EVA!)
static QINLINE float BG_EvaPlugSlideFrac( int elapsedMs ) {
	if ( elapsedMs < 1220 ) {
		return 1.0f;
	}
	if ( elapsedMs < 2100 ) {
		float t = (float)( elapsedMs - 1220 ) / 880.0f;
		// Heavy hydraulic insertion curve (smoothstart -> solid lock)
		float s = t * t * ( 3.0f - 2.0f * t );
		return 1.0f - s;
	}
	return 0.0f;
}

// Compute pilot grapple-zip position into the ALREADY-OPEN Entry Plug during Beat A:
//   0..180ms    : Grapple cable shoots straight up from Tifa's wrist to the open Entry Plug hatch
//   180..1080ms : Tifa zips smoothly up the taut grapple cable right into the open Entry Plug hatch!
//   1080ms+     : Tifa is inside -> hatch closes -> Entry Plug slides down into EVA's spine!
static QINLINE qboolean BG_EvaPilotGrapplePos( const vec3_t startPos, const vec3_t hatchPos,
	int elapsedMs, float evaScale, vec3_t outPos, float *outCableFrac ) {
	if ( outCableFrac ) *outCableFrac = 0.0f;

	if ( elapsedMs < 0 ) {
		VectorCopy( startPos, outPos );
		return qtrue;
	}
	if ( elapsedMs < 180 ) {
		VectorCopy( startPos, outPos );
		if ( outCableFrac ) {
			*outCableFrac = (float)elapsedMs / 180.0f;
		}
		return qtrue;
	}
	if ( elapsedMs >= 1080 ) {
		VectorCopy( hatchPos, outPos );
		return qfalse; // pilot is inside the Entry Plug
	}
	{
		float t = (float)( elapsedMs - 180 ) / 900.0f;
		float s = t * t * ( 3.0f - 2.0f * t );
		float swing = 4.0f * t * ( 1.0f - t );
		float lift = 18.0f + 5.0f * evaScale;
		outPos[0] = startPos[0] + ( hatchPos[0] - startPos[0] ) * s;
		outPos[1] = startPos[1] + ( hatchPos[1] - startPos[1] ) * s;
		outPos[2] = startPos[2] + ( hatchPos[2] - startPos[2] ) * s + swing * lift;
		if ( outCableFrac ) {
			*outCableFrac = ( t < 0.92f ) ? 1.0f : 0.0f;
		}
	}
	return qtrue;
}
