/*
===========================================================================
bg_blademode.h -- MGR-style Blade Mode (arbitrary-plane slicing), shared
between game and cgame.

Both game (hit detection) and cgame (3D cut-plane guide and HUD) compute
the world-space cut plane from the player's view angles and roll angle
using BG_BladeMode_PlaneAxes(), guaranteeing visual and gameplay parity.
===========================================================================
*/
#pragma once

#include "qcommon/q_shared.h"

#define BLADEMODE_DEFAULT_RANGE		160.0f
#define BLADEMODE_DEFAULT_SCALE		0.15f
#define BLADEMODE_SEAR_WIDTH		2.4f
#define BLADEMODE_SEAR_COOL_MS		4500
#define BLADEMODE_HOLD_MS			180
#define BLADEMODE_HALF_LIFE_MS		16000
#define BLADEMODE_MAX_HALVES		64

static QINLINE void BG_BladeMode_PlaneAxes( const vec3_t viewAngles, float rollDeg,
	vec3_t forward, vec3_t planeNormal, vec3_t slashTangent )
{
	vec3_t right, up;
	float rad, c, s;

	AngleVectors( viewAngles, forward, right, up );
	rad = DEG2RAD( rollDeg );
	c = cosf( rad );
	s = sinf( rad );

	// At rollDeg == 0: horizontal slash left-to-right, planeNormal points up (splits top vs bottom).
	// At rollDeg == 90: vertical slash bottom-to-top, planeNormal points left (splits left vs right).
	slashTangent[0] = right[0] * c + up[0] * s;
	slashTangent[1] = right[1] * c + up[1] * s;
	slashTangent[2] = right[2] * c + up[2] * s;
	VectorNormalize( slashTangent );

	planeNormal[0] = up[0] * c - right[0] * s;
	planeNormal[1] = up[1] * c - right[1] * s;
	planeNormal[2] = up[2] * c - right[2] * s;
	VectorNormalize( planeNormal );
}
