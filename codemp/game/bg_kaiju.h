#pragma once

// xenjk: Giant Kaiju ("Heisei Gojira") entity — street-blocking tail, roar/atomic dorsal glow,
// full MGR Blade Mode multi-slicing & severable tail, and Saber-Spear impale/pin pose support.
// Shared between game (g_kaiju.c) and cgame (cg_kaiju.c).

#include "qcommon/q_shared.h"

// Markers stored in entityState_t.weapon on ET_GENERAL Kaiju entities.
#define KAIJU_ENTITY_WEAPON_TAG		197
#define KAIJU_TAIL_BLOCK_TAG		196

// Model / shader paths (packed into zz_kaiju_heisei.pk3 and zz_kaiju_kiryu.pk3)
#define KAIJU_MODEL_PATH			"models/players/gojira/model.glm"
#define KAIJU_SKIN_PATH				"models/players/gojira/model_default.skin"
#define KAIJU_SHADER_FINS_ATOMIC	"models/players/gojira/gojira_fins_atomic"

#define KAIJU_KIRYU_MODEL_PATH		"models/players/kiryu/model.glm"
#define KAIJU_KIRYU_SKIN_PATH		"models/players/kiryu/model_default.skin"

// Canon scale defaults (37 JKA units = 1 m; base height 64 u)
#define KAIJU_GOJIRA_CANON_SCALE	58.0f	// 100 m Heisei Godzilla (3,712 u)
#define KAIJU_KIRYU_CANON_SCALE		35.0f	// 60 m Millennium Mechagodzilla / Kiryu (2,240 u)

// Species index synced in entityState_t.modelindex2
typedef enum kaijuSpecies_e {
	KAIJU_SPECIES_GOJIRA = 0,
	KAIJU_SPECIES_KIRYU = 1,
	KAIJU_SPECIES_COUNT
} kaijuSpecies_t;

// Base height of model.glm at scale 1.0 (JKA units)
#define KAIJU_BASE_HEIGHT			64.0f

// Scale encoding in 10-bit entityState_t.iModelScale (0..1023 -> 0.0..102.3x, supports true 58x canon Heisei Gojira!)
#define KAIJU_SCALE_ENCODE( s )		( (int)Com_Clamp( 10.0f, 1020.0f, (s) * 10.0f + 0.5f ) )
#define KAIJU_SCALE_DECODE( i )		( ( (i) > 0 ) ? ( (float)(i) * 0.1f ) : 8.0f )

// Bitflags synced in entityState_t.generic1
#define KAIJU_FLAG_BLOCKING			( 1 << 0 )	// Curled street-blocking tail stance
#define KAIJU_FLAG_ROARING			( 1 << 1 )	// Atomic blue dorsal glow + skyward roar + rumble
#define KAIJU_FLAG_TAIL_SEVERED		( 1 << 2 )	// Tail sliced off (clip stump + spurting blood)
#define KAIJU_FLAG_IMPALED			( 1 << 3 )	// Hanging limp pinned by giant Saber-Spear
#define KAIJU_FLAG_DEAD				( 1 << 4 )	// Slain / collapsed
#define KAIJU_FLAG_EXTERNAL_SPEAR	( 1 << 5 )	// Live EVA_SPEAR_WEAPON_TAG entity renders the impaling spear
#define KAIJU_FLAG_BREATH			( 1 << 6 )	// Firing: Gojira's atomic breath / Kiryu's Absolute Zero beam toward entityState_t.origin2
#define KAIJU_FLAG_TAIL_ONLY		( 1 << 7 )	// Render only the colossal curled tail jutting across the street (tease without showing Gojira's body)

// Procedural Ghoul2 animation clips built by tools/kaiju/build_kaiju_pack.py
typedef enum kaijuClip_e {
	KAIJU_CLIP_REST = 0,
	KAIJU_CLIP_IDLE = 1,
	KAIJU_CLIP_TAIL_BLOCK = 2,
	KAIJU_CLIP_ROAR = 3,
	KAIJU_CLIP_TAIL_WHIP = 4,
	KAIJU_CLIP_STAGGER = 5,
	KAIJU_CLIP_IMPALED = 6,
	KAIJU_CLIP_DEAD = 7,
	KAIJU_CLIP_WALK = 8,		// appended: the frame ranges above are unchanged
	KAIJU_CLIP_BREATH = 9,
	KAIJU_CLIP_COUNT
} kaijuClip_t;

typedef struct kaijuClipRange_s {
	int			startFrame;
	int			numFrames;
	qboolean	loop;
	float		fps;
} kaijuClipRange_t;

static const kaijuClipRange_t kaijuClipTable[KAIJU_CLIP_COUNT] = {
	{   0,  1, qfalse, 30.0f },	// KAIJU_CLIP_REST
	{   1, 60, qtrue,  24.0f },	// KAIJU_CLIP_IDLE       (heavy breathing + curled S-wave tail)
	{  61, 60, qtrue,  24.0f },	// KAIJU_CLIP_TAIL_BLOCK (massive street-blocking curled tail!)
	{ 121, 60, qfalse, 28.0f },	// KAIJU_CLIP_ROAR       (skyward roar + 42 deg open jaw + flared arms)
	{ 181, 40, qfalse, 30.0f },	// KAIJU_CLIP_TAIL_WHIP  (horizontal tail sweep)
	{ 221, 36, qfalse, 30.0f },	// KAIJU_CLIP_STAGGER    (heavy hit recoil)
	{ 257, 40, qtrue,  20.0f },	// KAIJU_CLIP_IMPALED    (limp twitching pinned-to-hull pose)
	{ 297, 30, qfalse, 24.0f },	// KAIJU_CLIP_DEAD       (collapse fall)
	{ 327, 48, qtrue,  12.0f },	// KAIJU_CLIP_WALK       (heavy 4 s stride cycle; left foot plants at 1/4, right at 3/4)
	{ 375, 60, qfalse, 24.0f },	// KAIJU_CLIP_BREATH     (charge, lean in and fire, recover: 2.5 s)
};

// Fight loop (g_kaiju.c). Walk speed in units a second per unit of scale: the stride the walk clip plants
// (about 34 model units a 4 s cycle), so the feet roughly hold the ground
#define KAIJU_WALK_SPEED_PER_SCALE	8.5f
#define KAIJU_WALK_CYCLE_MS			4000
#define KAIJU_BREATH_MS				2500
#define KAIJU_BREATH_FIRE_START_MS	650
#define KAIJU_BREATH_FIRE_END_MS	2150
#define KAIJU_WHIP_MS				1450
#define KAIJU_STAGGER_MS			1200
#define KAIJU_ROAR_MS				2250
