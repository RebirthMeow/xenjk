// xenjk: Playable EVA Unit-01 + choreographed +use boarding/activation sequence (server)

#include "g_local.h"
#include "bg_eva.h"
#include "bg_blademode.h"
#include "bg_chute.h"
#include "bg_kaiju.h"

extern gentity_t *G_Kaiju_FindTargetInArc( const vec3_t origin, const vec3_t fwd, float maxDist );
extern qboolean G_Kaiju_IsKaijuEnt( const gentity_t *ent );
extern float G_Kaiju_GetScale( const gentity_t *ent );
extern void G_Kaiju_GetChestPos( const gentity_t *k, vec3_t outChest );
extern void G_Kaiju_StartImpaleCarry( gentity_t *k, const vec3_t chestPos, const vec3_t vel, float faceYaw );
extern void G_Kaiju_UpdateImpaleCarry( gentity_t *k, const vec3_t chestPos, const vec3_t vel, float faceYaw );
extern void G_Kaiju_FinishImpalePin( gentity_t *k, const vec3_t chestPos, float faceYaw );
extern void G_Kaiju_OnBloodHit( gentity_t *k, const vec3_t dir );

#define EVA_MAX_UNITS	4

typedef struct evaSpearState_s {
	qboolean		active;
	qboolean		windupPending;
	int				ownerSlot;
	int				pilotNum;
	int				spearEntNum;
	int				victimEntNum;
	evaSpearPhase_t	phase;
	int				windupReleaseTime;
	int				phaseStartTime;
	int				phaseDurationMs;
	float			scale;
	float			victimScale;
	float			faceYaw;
	vec3_t			startPos;
	vec3_t			targetPos;
	vec3_t			hullHitPos;
	vec3_t			dir;
} evaSpearState_t;

static evaSpearState_t g_evaSpear;

typedef struct evaUnitState_s {
	qboolean	inUse;
	int			entNum;
	int			scaffoldEntNum;
	int			pilotNum;
	evaPhase_t	phase;
	int			phaseStartTime;
	float		scale;
	vec3_t		pilotStartPos;
	int			attackStartTime;
	int			attackDuration;
	int			attackCombo;
	int			attackClip;
	qboolean	attackHitDone;
	qboolean	wasOnGround;
	int			hitReactUntil;
	int			hitReactCount;
} evaUnitState_t;

static evaUnitState_t g_evaUnits[EVA_MAX_UNITS];

static evaUnitState_t *G_EvaFindByPilot( int clientNum ) {
	int i;
	if ( clientNum < 0 || clientNum >= MAX_CLIENTS ) {
		return NULL;
	}
	for ( i = 0; i < EVA_MAX_UNITS; i++ ) {
		if ( g_evaUnits[i].inUse && g_evaUnits[i].pilotNum == clientNum ) {
			return &g_evaUnits[i];
		}
	}
	return NULL;
}

static gentity_t *G_EvaGetEnt( const evaUnitState_t *u ) {
	gentity_t *e;
	if ( !u || !u->inUse || u->entNum < MAX_CLIENTS || u->entNum >= MAX_GENTITIES ) {
		return NULL;
	}
	e = &g_entities[u->entNum];
	if ( !e->inuse || e->s.weapon != EVA_ENTITY_WEAPON_TAG ) {
		return NULL;
	}
	return e;
}

static void G_EvaSyncState( evaUnitState_t *u ) {
	gentity_t *e = G_EvaGetEnt( u );
	if ( !e ) {
		return;
	}
	e->s.generic1 = (int)u->phase;
	e->s.time = u->phaseStartTime;
	e->s.time2 = u->attackStartTime;
	e->s.otherEntityNum = ( u->pilotNum >= 0 && u->pilotNum < MAX_CLIENTS ) ? u->pilotNum : ENTITYNUM_NONE;
	e->s.iModelScale = EVA_SCALE_ENCODE( u->scale );
	VectorCopy( u->pilotStartPos, e->s.origin2 );
	e->s.angles2[2] = (float)u->attackCombo;
	e->s.eventParm = u->hitReactCount & 255;
}

static void G_EvaClearSpear( void ) {
	if ( g_evaSpear.active && g_evaSpear.spearEntNum >= MAX_CLIENTS && g_evaSpear.spearEntNum < MAX_GENTITIES ) {
		gentity_t *sp = &g_entities[g_evaSpear.spearEntNum];
		if ( sp->inuse && sp->s.weapon == EVA_SPEAR_WEAPON_TAG ) {
			G_FreeEntity( sp );
		}
	}
	memset( &g_evaSpear, 0, sizeof( g_evaSpear ) );
	g_evaSpear.spearEntNum = ENTITYNUM_NONE;
	g_evaSpear.victimEntNum = ENTITYNUM_NONE;
	g_evaSpear.ownerSlot = -1;
	g_evaSpear.pilotNum = -1;
}

static void G_EvaComputePinTarget( const vec3_t evaOrg, const vec3_t victimChest, float victimScale,
	const vec3_t throwDir, vec3_t outPinChest, vec3_t outHullHit, float *outFaceYaw ) {
	vec3_t toEva;

	// Default face yaw: impaled Kaiju faces back toward EVA/city so its chest & spear stay front-lit!
	VectorSubtract( evaOrg, victimChest, toEva );
	toEva[2] = 0.0f;
	if ( VectorNormalize( toEva ) > 0.001f ) {
		vec3_t a;
		vectoangles( toEva, a );
		*outFaceYaw = a[YAW];
	} else {
		*outFaceYaw = 180.0f;
	}

	if ( bg_destroyer.active ) {
		// Transform victim chest, EVA, and throwDir into Star Destroyer ship-local frame (+X bow, +Y left, +Z up)
		vec3_t relV, relE, shipV, shipE, shipDir, localHull, localPin;
		float sx, sy, bellyZ;
		qboolean collinearHit = qfalse;

		VectorSubtract( victimChest, bg_destroyer.origin, relV );
		VectorSubtract( evaOrg, bg_destroyer.origin, relE );
		switch ( bg_destroyer.quarter ) {
		default:
			shipV[0] = relV[0];  shipV[1] = relV[1];
			shipE[0] = relE[0];  shipE[1] = relE[1];
			shipDir[0] = throwDir[0];  shipDir[1] = throwDir[1];
			break;
		case 1:
			shipV[0] = relV[1];  shipV[1] = -relV[0];
			shipE[0] = relE[1];  shipE[1] = -relE[0];
			shipDir[0] = throwDir[1];  shipDir[1] = -throwDir[0];
			break;
		case 2:
			shipV[0] = -relV[0]; shipV[1] = -relV[1];
			shipE[0] = -relE[0]; shipE[1] = -relE[1];
			shipDir[0] = -throwDir[0]; shipDir[1] = -throwDir[1];
			break;
		case 3:
			shipV[0] = -relV[1]; shipV[1] = relV[0];
			shipE[0] = -relE[1]; shipE[1] = relE[0];
			shipDir[0] = -throwDir[1]; shipDir[1] = throwDir[0];
			break;
		}
		shipV[2] = relV[2];
		shipE[2] = relE[2];
		shipDir[2] = throwDir[2];

		// Solve exact collinear ray-hull intersection along (shipV + s * shipDir) so EVA hand -> Kaiju chest -> Star Destroyer
		// hull form ONE unbroken straight line (zero mid-air bend or bounce!)
		if ( shipDir[2] >= 0.16f ) {
			float s = ( -1000.0f - shipV[2] ) / shipDir[2];
			int iter;
			for ( iter = 0; iter < 5; iter++ ) {
				sx = shipV[0] + s * shipDir[0];
				sy = shipV[1] + s * shipDir[1];
				bellyZ = -1120.0f + ( sx - 8000.0f ) * 0.055f + fabsf( sy ) * 0.14f;
				s = ( bellyZ - shipV[2] ) / shipDir[2];
			}
			sx = shipV[0] + s * shipDir[0];
			sy = shipV[1] + s * shipDir[1];
			bellyZ = -1120.0f + ( sx - 8000.0f ) * 0.055f + fabsf( sy ) * 0.14f;
			if ( s > 800.0f && s < 28000.0f && sx >= -3000.0f && sx <= 15400.0f && fabsf( sy ) <= 5400.0f ) {
				VectorSet( localHull, sx, sy, bellyZ );
				BG_DestroyerToWorld( localHull, outHullHit );
				// Pin Kaiju chest flush along the exact same straight throwDir ray!
				VectorMA( outHullHit, -18.0f * victimScale, throwDir, outPinChest );
				collinearHit = qtrue;
				Com_Printf( "Spear straight-line pin: local(%.0f %.0f %.0f) carryDist=%.0f pitch=%.1f\n",
					sx, sy, bellyZ, s, RAD2DEG( asinf( Com_Clamp( -1.0f, 1.0f, throwDir[2] ) ) ) );
			}
		}

		if ( !collinearHit ) {
			// Fallback if throw angle didn't intersect hull directly: clamp onto readable forward ventral wedge
			Com_Printf( "Spear pin fallback: shipV=(%.0f %.0f %.0f) shipDir=(%.2f %.2f %.2f)\n",
				shipV[0], shipV[1], shipV[2], shipDir[0], shipDir[1], shipDir[2] );
			sx = Com_Clamp( 5500.0f, 13200.0f, shipV[0] * 0.65f + 8500.0f * 0.35f );
			sy = Com_Clamp( -2400.0f, 2400.0f, ( shipE[1] >= 0.0f ) ? 1800.0f : -1800.0f );
			bellyZ = -1120.0f + ( sx - 8000.0f ) * 0.055f + fabsf( sy ) * 0.14f;
			VectorSet( localHull, sx, sy, bellyZ );
			BG_DestroyerToWorld( localHull, outHullHit );
			VectorSet( localPin, sx, sy, bellyZ - 21.0f * victimScale );
			BG_DestroyerToWorld( localPin, outPinChest );
		}

		// Face back toward EVA's broadside from the pin point
		VectorSubtract( evaOrg, outPinChest, toEva );
		toEva[2] = 0.0f;
		if ( VectorNormalize( toEva ) > 0.001f ) {
			vec3_t a;
			vectoangles( toEva, a );
			*outFaceYaw = a[YAW];
		}
		return;
	}

	// Fallback if no Star Destroyer on map: launch diagonally skyward/forward into nearest solid cliff/wall
	{
		vec3_t aim, endPt;
		trace_t tr;
		VectorCopy( throwDir, aim );
		aim[2] = Q_max( aim[2], 0.32f );
		VectorNormalize( aim );
		VectorMA( victimChest, 10000.0f, aim, endPt );
		trap->Trace( &tr, victimChest, NULL, NULL, endPt, ENTITYNUM_NONE, MASK_SOLID, qfalse, 0, 0 );
		if ( tr.fraction < 1.0f && !tr.startsolid ) {
			VectorCopy( tr.endpos, outHullHit );
			VectorMA( tr.endpos, -16.0f * victimScale, aim, outPinChest );
		} else {
			VectorMA( victimChest, 4800.0f, aim, outHullHit );
			VectorMA( outHullHit, -12.0f * victimScale, aim, outPinChest );
		}
	}
}

static void G_EvaStartSpearThrow( evaUnitState_t *u, gentity_t *actor ) {
	gentity_t *e = G_EvaGetEnt( u );
	gentity_t *target;
	vec3_t fwd, right, handPos, aimDir, ang;

	if ( !e ) {
		return;
	}
	// If a spear is already pinned and > 2s old, recall it & re-ignite EVA's hand lightsaber!
	if ( g_evaSpear.active ) {
		if ( g_evaSpear.phase == EVA_SPEAR_PINNED && level.time >= g_evaSpear.phaseStartTime + 1800 ) {
			G_EvaClearSpear();
			if ( actor && actor->client ) {
				trap->SendServerCommand( actor->s.number, "print \"Recalled EVA Giant Saber-Spear.\n\"" );
			}
		}
		return;
	}

	// Wind up with heavy throw swing!
	u->attackClip = EVA_CLIP_ATTACK_HEAVY;
	u->attackStartTime = level.time;
	u->attackDuration = 950;
	u->attackHitDone = qtrue; // spear throw handles impact, not melee sweep
	e->s.frame = EVA_CLIP_ATTACK_HEAVY;
	G_EvaSyncState( u );

	// Aim along pilot view (or EVA facing if parked/standing showcase!)
	if ( actor && actor->client && u->phase == EVA_PHASE_PILOT ) {
		AngleVectors( actor->client->ps.viewangles, fwd, right, NULL );
	} else {
		AngleVectors( e->r.currentAngles, fwd, right, NULL );
	}

	VectorCopy( e->r.currentOrigin, handPos );
	VectorMA( handPos, 16.0f * u->scale, fwd, handPos );
	VectorMA( handPos, 11.0f * u->scale, right, handPos );
	handPos[2] += 24.0f * u->scale;

	target = G_Kaiju_FindTargetInArc( handPos, fwd, 26000.0f );
	if ( target ) {
		G_Kaiju_GetChestPos( target, g_evaSpear.targetPos );
		VectorSubtract( g_evaSpear.targetPos, handPos, aimDir );
		if ( VectorNormalize( aimDir ) < 0.001f ) {
			VectorCopy( fwd, aimDir );
		}
		g_evaSpear.victimEntNum = target->s.number;
		g_evaSpear.victimScale = G_Kaiju_GetScale( target );
	} else {
		VectorCopy( fwd, aimDir );
		aimDir[2] = Q_max( aimDir[2], 0.15f );
		VectorNormalize( aimDir );
		VectorMA( handPos, 18000.0f, aimDir, g_evaSpear.targetPos );
		g_evaSpear.victimEntNum = ENTITYNUM_NONE;
		g_evaSpear.victimScale = u->scale;
	}

	// Face EVA cleanly toward target if throwing in showcase mode
	if ( target && u->phase != EVA_PHASE_PILOT ) {
		vec3_t flatDir;
		VectorSubtract( g_evaSpear.targetPos, e->r.currentOrigin, flatDir );
		flatDir[2] = 0.0f;
		if ( VectorNormalize( flatDir ) > 0.001f ) {
			vectoangles( flatDir, ang );
			VectorSet( e->r.currentAngles, 0.0f, ang[YAW], 0.0f );
			VectorCopy( e->r.currentAngles, e->s.angles );
			VectorCopy( e->r.currentAngles, e->s.apos.trBase );
		}
	}

	g_evaSpear.active = qtrue;
	g_evaSpear.windupPending = qtrue;
	g_evaSpear.ownerSlot = (int)( u - g_evaUnits );
	g_evaSpear.pilotNum = ( actor && actor->client ) ? actor->s.number : u->pilotNum;
	g_evaSpear.spearEntNum = ENTITYNUM_NONE;
	g_evaSpear.phase = EVA_SPEAR_FLY;
	g_evaSpear.windupReleaseTime = level.time + 380;
	g_evaSpear.scale = u->scale;
	VectorCopy( handPos, g_evaSpear.startPos );
	VectorCopy( aimDir, g_evaSpear.dir );

	if ( actor && actor->client ) {
		trap->SendServerCommand( actor->s.number,
			va( "print \"EVA Unit-01 hurled Giant Saber-Spear%s!\n\"",
				target ? " (locked onto Kaiju!)" : "" ) );
	}
}

static void EvaVecLerp( const vec3_t a, const vec3_t b, float t, vec3_t out ) {
	out[0] = a[0] + ( b[0] - a[0] ) * t;
	out[1] = a[1] + ( b[1] - a[1] ) * t;
	out[2] = a[2] + ( b[2] - a[2] ) * t;
}

static void G_EvaRunSpear( void ) {
	gentity_t *sp;
	vec3_t ang, pos, vel;

	if ( !g_evaSpear.active ) {
		return;
	}

	// 1. Release thrown spear from EVA's right hand at end of wind-up
	if ( g_evaSpear.windupPending ) {
		if ( level.time < g_evaSpear.windupReleaseTime ) {
			return;
		}
		g_evaSpear.windupPending = qfalse;
		sp = G_Spawn();
		if ( !sp ) {
			G_EvaClearSpear();
			return;
		}
		{
			float dist = Distance( g_evaSpear.startPos, g_evaSpear.targetPos );
			float speed = Q_max( 6200.0f, dist / 0.48f );
			int durMs = (int)Com_Clamp( 340.0f, 620.0f, ( dist / speed ) * 1000.0f );

			VectorSubtract( g_evaSpear.targetPos, g_evaSpear.startPos, g_evaSpear.dir );
			if ( VectorNormalize( g_evaSpear.dir ) < 0.001f ) {
				VectorSet( g_evaSpear.dir, 1.0f, 0.0f, 0.0f );
			}
			vectoangles( g_evaSpear.dir, ang );
			VectorScale( g_evaSpear.dir, dist / ( (float)durMs * 0.001f ), vel );

			sp->classname = "xenjk_eva_spear";
			sp->s.eType = ET_GENERAL;
			sp->s.weapon = EVA_SPEAR_WEAPON_TAG;
			sp->s.generic1 = (int)EVA_SPEAR_FLY;
			sp->s.iModelScale = EVA_SCALE_ENCODE( g_evaSpear.scale );
			sp->s.time = level.time;
			sp->s.otherEntityNum = ( g_evaSpear.pilotNum >= 0 && g_evaSpear.pilotNum < MAX_CLIENTS )
				? g_evaSpear.pilotNum : ENTITYNUM_NONE;
			sp->s.otherEntityNum2 = g_evaSpear.victimEntNum;
			sp->r.svFlags = SVF_BROADCAST;
			sp->r.contents = 0;

			VectorCopy( g_evaSpear.startPos, sp->r.currentOrigin );
			VectorCopy( g_evaSpear.startPos, sp->s.origin );
			VectorCopy( g_evaSpear.startPos, sp->s.origin2 );
			VectorCopy( g_evaSpear.startPos, sp->s.pos.trBase );
			sp->s.pos.trType = TR_LINEAR;
			sp->s.pos.trTime = level.time;
			VectorCopy( vel, sp->s.pos.trDelta );

			VectorCopy( ang, sp->r.currentAngles );
			VectorCopy( ang, sp->s.angles );
			VectorCopy( ang, sp->s.apos.trBase );
			trap->LinkEntity( (sharedEntity_t *)sp );

			g_evaSpear.spearEntNum = sp->s.number;
			g_evaSpear.phase = EVA_SPEAR_FLY;
			g_evaSpear.phaseStartTime = level.time;
			g_evaSpear.phaseDurationMs = durMs;
		}
		return;
	}

	if ( g_evaSpear.spearEntNum < MAX_CLIENTS || g_evaSpear.spearEntNum >= MAX_GENTITIES ) {
		G_EvaClearSpear();
		return;
	}
	sp = &g_entities[g_evaSpear.spearEntNum];
	if ( !sp->inuse || sp->s.weapon != EVA_SPEAR_WEAPON_TAG ) {
		G_EvaClearSpear();
		return;
	}

	// 2. EVA_SPEAR_FLY -> impact Kaiju chest -> transition into EVA_SPEAR_CARRY sky-launch!
	if ( g_evaSpear.phase == EVA_SPEAR_FLY ) {
		float t = ( g_evaSpear.phaseDurationMs > 0 )
			? (float)( level.time - g_evaSpear.phaseStartTime ) / (float)g_evaSpear.phaseDurationMs : 1.0f;
		if ( t >= 1.0f ) {
			gentity_t *victim = ( g_evaSpear.victimEntNum >= 0 && g_evaSpear.victimEntNum < MAX_GENTITIES )
				? &g_entities[g_evaSpear.victimEntNum] : NULL;
			gentity_t *evaEnt = ( g_evaSpear.ownerSlot >= 0 && g_evaSpear.ownerSlot < EVA_MAX_UNITS )
				? G_EvaGetEnt( &g_evaUnits[g_evaSpear.ownerSlot] ) : NULL;
			vec3_t evaOrg;

			if ( evaEnt ) {
				VectorCopy( evaEnt->r.currentOrigin, evaOrg );
			} else {
				VectorCopy( g_evaSpear.startPos, evaOrg );
			}

			if ( victim && G_Kaiju_IsKaijuEnt( victim ) ) {
				vec3_t pinChest, hullHit;
				float carryDist;
				int carryMs;

				G_Kaiju_GetChestPos( victim, g_evaSpear.startPos );
				G_EvaComputePinTarget( evaOrg, g_evaSpear.startPos, g_evaSpear.victimScale,
					g_evaSpear.dir, pinChest, hullHit, &g_evaSpear.faceYaw );

				VectorCopy( pinChest, g_evaSpear.targetPos );
				VectorCopy( hullHit, g_evaSpear.hullHitPos );
				VectorSubtract( pinChest, g_evaSpear.startPos, g_evaSpear.dir );
				carryDist = VectorNormalize( g_evaSpear.dir );
				if ( carryDist < 1.0f ) {
					VectorSet( g_evaSpear.dir, 0.0f, 0.0f, 1.0f );
					carryDist = 100.0f;
				}
				// Cinematic sky-rocket carry duration (~1.55s..2.15s so you clearly watch 100m Gojira rocket up into the Star Destroyer!)
				carryMs = (int)Com_Clamp( 1550.0f, 2150.0f, ( carryDist / 12000.0f ) * 1000.0f );
				vectoangles( g_evaSpear.dir, ang );
				VectorScale( g_evaSpear.dir, carryDist / ( (float)carryMs * 0.001f ), vel );

				g_evaSpear.phase = EVA_SPEAR_CARRY;
				g_evaSpear.phaseStartTime = level.time;
				g_evaSpear.phaseDurationMs = carryMs;

				G_Kaiju_StartImpaleCarry( victim, g_evaSpear.startPos, vel, g_evaSpear.faceYaw );

				sp->s.generic1 = (int)EVA_SPEAR_CARRY;
				sp->s.time = level.time;
				VectorCopy( g_evaSpear.startPos, sp->r.currentOrigin );
				VectorCopy( g_evaSpear.startPos, sp->s.origin );
				VectorCopy( g_evaSpear.startPos, sp->s.pos.trBase );
				sp->s.pos.trType = TR_LINEAR;
				sp->s.pos.trTime = level.time;
				VectorCopy( vel, sp->s.pos.trDelta );
				VectorCopy( hullHit, sp->s.origin2 );
				VectorCopy( ang, sp->r.currentAngles );
				VectorCopy( ang, sp->s.angles );
				VectorCopy( ang, sp->s.apos.trBase );
				trap->LinkEntity( (sharedEntity_t *)sp );
			} else {
				// No Kaiju target: stick at endpoint
				g_evaSpear.phase = EVA_SPEAR_PINNED;
				g_evaSpear.phaseStartTime = level.time;
				sp->s.generic1 = (int)EVA_SPEAR_PINNED;
				sp->s.time = level.time;
				G_SetOrigin( sp, g_evaSpear.targetPos );
				VectorCopy( g_evaSpear.targetPos, sp->s.origin2 );
				sp->s.pos.trType = TR_STATIONARY;
				VectorClear( sp->s.pos.trDelta );
				trap->LinkEntity( (sharedEntity_t *)sp );
			}
		} else {
			EvaVecLerp( g_evaSpear.startPos, g_evaSpear.targetPos, t, pos );
			VectorCopy( pos, sp->r.currentOrigin );
		}
		return;
	}

	// 3. EVA_SPEAR_CARRY -> carry skewered 100m Gojira across the sky -> SLAM & PIN onto Star Destroyer ventral hull!
	if ( g_evaSpear.phase == EVA_SPEAR_CARRY ) {
		gentity_t *victim = ( g_evaSpear.victimEntNum >= 0 && g_evaSpear.victimEntNum < MAX_GENTITIES )
			? &g_entities[g_evaSpear.victimEntNum] : NULL;
		float t = ( g_evaSpear.phaseDurationMs > 0 )
			? (float)( level.time - g_evaSpear.phaseStartTime ) / (float)g_evaSpear.phaseDurationMs : 1.0f;

		if ( t >= 1.0f ) {
			// SLAM & PIN FLUSH AGAINST THE STAR DESTROYER VENTRAL HULL along the EXACT unbroken throw ray!
			vectoangles( g_evaSpear.dir, ang );

			g_evaSpear.phase = EVA_SPEAR_PINNED;
			g_evaSpear.phaseStartTime = level.time;

			if ( victim && G_Kaiju_IsKaijuEnt( victim ) ) {
				G_Kaiju_FinishImpalePin( victim, g_evaSpear.targetPos, g_evaSpear.faceYaw );
			}

			G_SetOrigin( sp, g_evaSpear.targetPos );
			VectorCopy( g_evaSpear.targetPos, sp->r.currentOrigin );
			VectorCopy( g_evaSpear.targetPos, sp->s.origin );
			VectorCopy( g_evaSpear.targetPos, sp->s.pos.trBase );
			sp->s.pos.trType = TR_STATIONARY;
			VectorClear( sp->s.pos.trDelta );
			VectorCopy( g_evaSpear.hullHitPos, sp->s.origin2 );
			VectorCopy( ang, sp->r.currentAngles );
			VectorCopy( ang, sp->s.angles );
			VectorCopy( ang, sp->s.apos.trBase );
			sp->s.generic1 = (int)EVA_SPEAR_PINNED;
			sp->s.time = level.time;
			trap->LinkEntity( (sharedEntity_t *)sp );
		} else {
			// Smooth high-momentum launch curve (accelerates hard into the Star Destroyer hull!)
			float ease = t * t * ( 1.4f - 0.4f * t );
			float nextT = Com_Clamp( 0.0f, 1.0f, t + 0.05f );
			float nextEase = nextT * nextT * ( 1.4f - 0.4f * nextT );
			vec3_t nextPos;

			EvaVecLerp( g_evaSpear.startPos, g_evaSpear.targetPos, ease, pos );
			EvaVecLerp( g_evaSpear.startPos, g_evaSpear.targetPos, nextEase, nextPos );
			VectorSubtract( nextPos, pos, vel );
			VectorScale( vel, 1.0f / ( 0.05f * (float)g_evaSpear.phaseDurationMs * 0.001f ), vel );

			VectorCopy( pos, sp->r.currentOrigin );
			VectorCopy( pos, sp->s.origin );
			VectorCopy( pos, sp->s.pos.trBase );
			sp->s.pos.trType = TR_LINEAR;
			sp->s.pos.trTime = level.time;
			VectorCopy( vel, sp->s.pos.trDelta );
			trap->LinkEntity( (sharedEntity_t *)sp );

			if ( victim && G_Kaiju_IsKaijuEnt( victim ) ) {
				G_Kaiju_UpdateImpaleCarry( victim, pos, vel, g_evaSpear.faceYaw );
			}
		}
	}
}

void G_Eva_InitGame( void ) {
	memset( g_evaUnits, 0, sizeof( g_evaUnits ) );
	memset( &g_evaSpear, 0, sizeof( g_evaSpear ) );
	g_evaSpear.spearEntNum = ENTITYNUM_NONE;
	g_evaSpear.victimEntNum = ENTITYNUM_NONE;
	g_evaSpear.ownerSlot = -1;
	g_evaSpear.pilotNum = -1;
}

void G_Eva_Shutdown( void ) {
	if ( g_evaSpear.active && g_evaSpear.spearEntNum >= MAX_CLIENTS && g_evaSpear.spearEntNum < MAX_GENTITIES ) {
		gentity_t *sp = &g_entities[g_evaSpear.spearEntNum];
		if ( sp->inuse && sp->s.weapon == EVA_SPEAR_WEAPON_TAG ) {
			G_FreeEntity( sp );
		}
	}
	memset( &g_evaSpear, 0, sizeof( g_evaSpear ) );
	memset( g_evaUnits, 0, sizeof( g_evaUnits ) );
}

void G_Eva_ClientDisconnect( int clientNum ) {
	evaUnitState_t *u = G_EvaFindByPilot( clientNum );
	if ( !u ) {
		return;
	}
	u->pilotNum = -1;
	u->phase = EVA_PHASE_PARKED;
	u->phaseStartTime = level.time;
	{
		gentity_t *e = G_EvaGetEnt( u );
		if ( e ) {
			e->s.frame = EVA_CLIP_TIRE_IDLE;
			e->s.angles2[0] = 0.0f;
			e->s.angles2[1] = 0.0f;
		}
	}
	G_EvaSyncState( u );
}

qboolean G_EvaIsPiloting( const gentity_t *ent ) {
	evaUnitState_t *u;
	if ( !ent || !ent->client ) {
		return qfalse;
	}
	u = G_EvaFindByPilot( ent->s.number );
	return ( u && u->phase == EVA_PHASE_PILOT ) ? qtrue : qfalse;
}

float G_EvaGetScale( const gentity_t *ent ) {
	evaUnitState_t *u;
	if ( !ent || !ent->client ) {
		return 1.0f;
	}
	u = G_EvaFindByPilot( ent->s.number );
	if ( u && u->phase == EVA_PHASE_PILOT ) {
		return u->scale;
	}
	return 1.0f;
}

void G_Eva_OnBeamHit( gentity_t *pilot, const vec3_t beamDir, float pushSpeed ) {
	evaUnitState_t *u;
	vec3_t flatDir;

	if ( !pilot || !pilot->client ) {
		return;
	}
	u = G_EvaFindByPilot( pilot->s.number );
	if ( !u || u->phase != EVA_PHASE_PILOT ) {
		return;
	}
	// Throttle rapid beam ticks into punchy ~240ms recoil pulses (crimson flash + camera jolt + braced stagger!)
	if ( level.time < u->hitReactUntil - 320 ) {
		return;
	}
	u->hitReactCount++;
	u->hitReactUntil = level.time + 560;
	G_EvaSyncState( u );

	VectorCopy( beamDir, flatDir );
	flatDir[2] = 0.0f;
	if ( VectorNormalize( flatDir ) > 0.001f ) {
		VectorMA( pilot->client->ps.velocity, pushSpeed, flatDir, pilot->client->ps.velocity );
		pilot->client->ps.pm_time = 200;
		pilot->client->ps.pm_flags |= PMF_TIME_KNOCKBACK;
	}
}

void G_EvaOnBladeModeCut( gentity_t *attacker, const vec3_t cutTangent ) {
	evaUnitState_t *u;
	gentity_t *e;
	vec3_t right;
	float rightDot = 0.0f, upDot = 0.0f;
	int clip;

	if ( !attacker || !attacker->client ) {
		return;
	}
	u = G_EvaFindByPilot( attacker->s.number );
	if ( !u || u->phase != EVA_PHASE_PILOT ) {
		return;
	}

	// Match EVA's giant lightsaber swing animation directly to the aimed Blade Mode cut plane!
	AngleVectors( attacker->client->ps.viewangles, NULL, right, NULL );
	if ( cutTangent ) {
		rightDot = DotProduct( cutTangent, right );
		upDot = cutTangent[2];
	}
	if ( fabsf( upDot ) > 0.72f ) {
		// Vertical cleave (| ~90 deg): overhead straight-down chop!
		clip = EVA_CLIP_ATTACK_VERT;
	} else if ( rightDot * upDot < -0.18f ) {
		// Diagonal top-left -> bottom-right (\): downward diagonal slash!
		clip = EVA_CLIP_ATTACK_DIAG_DOWN;
	} else if ( rightDot * upDot > 0.18f ) {
		// Diagonal bottom-left -> top-right (/): sweeping diagonal slash!
		clip = EVA_CLIP_ATTACK_DIAG_UP;
	} else {
		// Horizontal cut (0 deg): alternate massive L->R and R->L horizontal sweeps!
		u->attackCombo = ( u->attackCombo + 1 ) & 1;
		clip = ( u->attackCombo == 0 ) ? EVA_CLIP_ATTACK1 : EVA_CLIP_ATTACK2;
	}

	u->attackClip = clip;
	u->attackStartTime = level.time;
	u->attackDuration = 720;
	u->attackHitDone = qtrue; // Blade Mode itself handles the exact slice damage
	e = G_EvaGetEnt( u );
	if ( e ) {
		e->s.frame = clip;
	}
	G_EvaSyncState( u );
}

static void G_EvaStartBoarding( evaUnitState_t *u, gentity_t *pilot ) {
	gentity_t *e = G_EvaGetEnt( u );
	if ( !e || !pilot || !pilot->client ) {
		return;
	}
	u->pilotNum = pilot->s.number;
	u->phase = EVA_PHASE_BOARD_LEAP;
	u->phaseStartTime = level.time;
	u->attackStartTime = 0;
	u->attackDuration = 0;
	u->attackCombo = 0;
	u->attackHitDone = qtrue;
	VectorCopy( pilot->r.currentOrigin, u->pilotStartPos );
	e->s.frame = EVA_CLIP_TIRE_IDLE;
	e->s.angles2[0] = 0.0f;
	e->s.angles2[1] = 0.0f;
	G_EvaSyncState( u );

	// Face the open Entry Plug hatch on EVA's back during grapple-in
	{
		vec3_t hatch, dir, ang;
		BG_EvaOpenHatchPos( e->r.currentOrigin, e->r.currentAngles[YAW], u->scale, hatch );
		VectorSubtract( hatch, pilot->r.currentOrigin, dir );
		vectoangles( dir, ang );
		SetClientViewAngle( pilot, ang );
	}
}

static void G_EvaStartExiting( evaUnitState_t *u, gentity_t *pilot ) {
	gentity_t *e = G_EvaGetEnt( u );
	if ( !e || !pilot || !pilot->client ) {
		return;
	}
	// Exit Blade Mode if active
	if ( pilot->client->ps.eFlags & EF_BLADEMODE ) {
		pilot->client->ps.eFlags &= ~EF_BLADEMODE;
	}
	u->phase = EVA_PHASE_EXITING;
	u->phaseStartTime = level.time;
	e->s.frame = EVA_CLIP_WAKE_DOWN;
	e->s.angles2[0] = 0.0f;
	e->s.angles2[1] = 0.0f;
	G_EvaSyncState( u );
}

qboolean G_EvaTryUse( gentity_t *ent ) {
	evaUnitState_t *owned;
	evaUnitState_t *best = NULL;
	float bestDist = 999999.0f;
	int i;

	if ( !ent || !ent->client || ent->health <= 0 ) {
		return qfalse;
	}

	owned = G_EvaFindByPilot( ent->s.number );
	if ( owned ) {
		if ( owned->phase == EVA_PHASE_PILOT ) {
			G_EvaStartExiting( owned, ent );
		}
		// Consume +use while boarding/exiting/piloting so standard JKA use doesn't fire
		return qtrue;
	}

	for ( i = 0; i < EVA_MAX_UNITS; i++ ) {
		gentity_t *e;
		vec3_t nape;
		float dOrigin, dNape, dMin, maxRange;

		if ( !g_evaUnits[i].inUse || g_evaUnits[i].phase != EVA_PHASE_PARKED ) {
			continue;
		}
		e = G_EvaGetEnt( &g_evaUnits[i] );
		if ( !e ) {
			continue;
		}
		BG_EvaParkedNapePos( e->r.currentOrigin, e->r.currentAngles[YAW], g_evaUnits[i].scale, nape );
		dOrigin = Distance( ent->r.currentOrigin, e->r.currentOrigin );
		dNape = Distance( ent->r.currentOrigin, nape );
		dMin = ( dNape < dOrigin ) ? dNape : dOrigin;
		maxRange = 180.0f + 36.0f * g_evaUnits[i].scale;
		if ( dMin <= maxRange && dMin < bestDist ) {
			bestDist = dMin;
			best = &g_evaUnits[i];
		}
	}

	if ( best ) {
		G_EvaStartBoarding( best, ent );
		return qtrue;
	}
	return qfalse;
}

static void G_EvaDoMeleeSweep( evaUnitState_t *u, gentity_t *pilot ) {
	vec3_t fwd, right, origin, end;
	float reach, width;
	int i;

	AngleVectors( pilot->client->ps.viewangles, fwd, right, NULL );
	fwd[2] = 0.0f;
	if ( VectorNormalize( fwd ) < 0.01f ) {
		VectorSet( fwd, 1.0f, 0.0f, 0.0f );
	}
	VectorCopy( pilot->r.currentOrigin, origin );
	origin[2] += 26.0f * u->scale;
	reach = 56.0f * u->scale;
	width = 28.0f * u->scale;
	VectorMA( origin, reach, fwd, end );

	for ( i = 0; i < level.num_entities; i++ ) {
		gentity_t *targ = &g_entities[i];
		vec3_t toTarg;
		float along, lateral, dz;

		if ( !targ->inuse || targ == pilot || !targ->takedamage || targ->health <= 0 ) {
			continue;
		}
		if ( targ->s.weapon == EVA_ENTITY_WEAPON_TAG ) {
			continue;
		}
		{
			qboolean isKaiju = G_Kaiju_IsKaijuEnt( targ );
			float effReach = isKaiju ? ( 115.0f * u->scale ) : reach;
			float effWidth = isKaiju ? ( 58.0f * u->scale ) : width;
			float effDz = isKaiju ? ( 72.0f * u->scale ) : ( 58.0f * u->scale );

			VectorSubtract( targ->r.currentOrigin, origin, toTarg );
			along = DotProduct( toTarg, fwd );
			if ( along < -32.0f || along > effReach ) {
				continue;
			}
			lateral = fabsf( DotProduct( toTarg, right ) );
			if ( lateral > effWidth ) {
				continue;
			}
			dz = fabsf( targ->r.currentOrigin[2] - pilot->r.currentOrigin[2] );
			if ( dz > effDz ) {
				continue;
			}
			{
				vec3_t knockDir;
				VectorCopy( fwd, knockDir );
				knockDir[2] = 0.45f;
				VectorNormalize( knockDir );
				G_Damage( targ, pilot, pilot, knockDir, targ->r.currentOrigin, isKaiju ? 340 : 280, DAMAGE_NO_KNOCKBACK, MOD_SABER );
				if ( isKaiju ) {
					G_Kaiju_OnBloodHit( targ, knockDir );
				}
				if ( targ->client ) {
					VectorMA( targ->client->ps.velocity, 520.0f, knockDir, targ->client->ps.velocity );
					targ->client->ps.velocity[2] += 240.0f;
				}
			}
		}
	}
}

void G_Eva_ClientThink( gentity_t *ent, usercmd_t *ucmd ) {
	evaUnitState_t *u;
	gentity_t *e;
	int elapsed;

	if ( !ent || !ent->client ) {
		return;
	}
	u = G_EvaFindByPilot( ent->s.number );
	e = u ? G_EvaGetEnt( u ) : NULL;
	// a giant's step-up and weight while piloting (bg_pmove, EF2_GIANT_PILOT); cleared by exit, death or a lost unit
	if ( e && u->phase == EVA_PHASE_PILOT && g_evaGiantMove.integer && ent->health > 0 ) {
		ent->client->ps.eFlags2 |= EF2_GIANT_PILOT;
	} else {
		ent->client->ps.eFlags2 &= ~EF2_GIANT_PILOT;
	}
	if ( !u || !e ) {
		return;
	}
	elapsed = level.time - u->phaseStartTime;

	if ( u->phase == EVA_PHASE_BOARD_LEAP ) {
		vec3_t openPos, leapPos;
		qboolean visible;
		ucmd->forwardmove = 0;
		ucmd->rightmove = 0;
		ucmd->upmove = 0;
		ucmd->buttons &= ~( BUTTON_ATTACK | BUTTON_ALT_ATTACK );

		BG_EvaOpenHatchPos( e->r.currentOrigin, e->r.currentAngles[YAW], u->scale, openPos );
		visible = BG_EvaPilotGrapplePos( u->pilotStartPos, openPos, elapsed, u->scale, leapPos, NULL );
		VectorCopy( leapPos, ent->client->ps.origin );
		VectorClear( ent->client->ps.velocity );
		if ( visible ) {
			ent->s.eFlags &= ~EF_NODRAW;
			ent->client->ps.eFlags &= ~EF_NODRAW;
			if ( elapsed >= 180 && elapsed < 1080 ) {
				ent->client->ps.legsAnim = BOTH_FORCEJUMP1;
				ent->client->ps.torsoAnim = BOTH_FORCEJUMP1;
			}
		} else {
			ent->s.eFlags |= EF_NODRAW;
			ent->client->ps.eFlags |= EF_NODRAW;
		}
		return;
	}

	if ( u->phase == EVA_PHASE_BOARD_COCKPIT || u->phase == EVA_PHASE_BOARD_ACTIVATE || u->phase == EVA_PHASE_EXITING ) {
		ucmd->forwardmove = 0;
		ucmd->rightmove = 0;
		ucmd->upmove = 0;
		ucmd->buttons &= ~( BUTTON_ATTACK | BUTTON_ALT_ATTACK );
		VectorClear( ent->client->ps.velocity );
		// Anchor pilot over EVA's ground origin so PVS & camera stay centered on EVA
		VectorCopy( e->r.currentOrigin, ent->client->ps.origin );
		ent->client->ps.origin[2] += 24.0f;
		ent->s.eFlags |= EF_NODRAW;
		ent->client->ps.eFlags |= EF_NODRAW;
		return;
	}

	if ( u->phase == EVA_PHASE_PILOT ) {
		// Scale giant EVA ground speed proportionally to scale so 80m strides cover real giant ground (~1,900 u/s at 46x)
		float autoMult = Q_max( 2.2f, u->scale * 0.165f );
		float speedMult = ( g_evaSpeedScale.value > 2.5f ) ? g_evaSpeedScale.value : autoMult;
		float jumpMult = ( g_evaJumpScale.value > 0.5f ) ? g_evaJumpScale.value : 2.0f;

		ent->s.eFlags |= EF_NODRAW;
		ent->client->ps.eFlags |= EF_NODRAW;
		ent->client->ps.speed = (int)( g_speed.value * speedMult );
		ent->client->ps.basespeed = ent->client->ps.speed;
		ucmd->weapon = WP_SABER;
		ent->client->ps.weapon = WP_SABER;
		ent->client->ps.weaponstate = WEAPON_READY;
		ent->client->ps.saberHolstered = 2; // Keep hidden human-scale saber holstered (EVA renders its own giant lightsaber; prevents weapon-swap & wall-scrape buzz!)

		// Boost jump velocity on liftoff for towering EVA leaps
		if ( u->wasOnGround && ent->client->ps.groundEntityNum == ENTITYNUM_NONE && ent->client->ps.velocity[2] > 120.0f ) {
			ent->client->ps.velocity[2] *= jumpMult;
		}
		u->wasOnGround = ( ent->client->ps.groundEntityNum != ENTITYNUM_NONE ) ? qtrue : qfalse;

		// Giant lightsaber melee attack on primary fire (when not in Blade Mode)
		if ( ( ucmd->buttons & BUTTON_ATTACK ) && !( ent->client->ps.eFlags & EF_BLADEMODE ) ) {
			if ( level.time >= u->attackStartTime + u->attackDuration ) {
				u->attackCombo = ( u->attackCombo + 1 ) % 3;
				u->attackClip = ( u->attackCombo == 0 ) ? EVA_CLIP_ATTACK1 :
				                ( u->attackCombo == 1 ) ? EVA_CLIP_ATTACK2 : EVA_CLIP_ATTACK_HEAVY;
				u->attackStartTime = level.time;
				u->attackDuration = ( u->attackCombo == 2 ) ? 950 : 620;
				u->attackHitDone = qfalse;
				e->s.frame = u->attackClip;
				G_EvaSyncState( u );
			}
			// Suppress normal small-scale saber lunge so EVA stride stays solid
			ucmd->buttons &= ~BUTTON_ATTACK;
		}

		// Giant Saber-Spear Throw & Star Destroyer Hull Pin on alt-attack (right-click, outside Blade Mode)!
		if ( ( ucmd->buttons & BUTTON_ALT_ATTACK ) && !( ent->client->ps.eFlags & EF_BLADEMODE ) ) {
			G_EvaStartSpearThrow( u, ent );
			ucmd->buttons &= ~BUTTON_ALT_ATTACK;
		}
	}
}

static void G_DestroyerClampNPCs( void ) {
	int i;
	if ( !bg_destroyer.active ) {
		return;
	}
	for ( i = level.maxclients; i < level.num_entities; i++ ) {
		gentity_t *e = &g_entities[i];
		vec3_t rel;
		float sx, sy, sz, deckTop, worldTop, footZ;

		if ( !e->inuse || !e->client || e->s.eType != ET_NPC || e->health <= 0 ) {
			continue;
		}
		VectorSubtract( e->client->ps.origin, bg_destroyer.origin, rel );
		switch ( bg_destroyer.quarter ) {
		default: sx = rel[0];  sy = rel[1];  break;
		case 1:  sx = rel[1];  sy = -rel[0]; break;
		case 2:  sx = -rel[0]; sy = -rel[1]; break;
		case 3:  sx = -rel[1]; sy = rel[0];  break;
		}
		sz = rel[2];
		deckTop = BG_DestroyerDeckTop( sx, sy );
		if ( deckTop <= -1e8f ) {
			continue;
		}
		if ( sz < deckTop - 180.0f || sz > deckTop + 260.0f ) {
			continue;
		}
		worldTop = bg_destroyer.origin[2] + deckTop;
		footZ = e->client->ps.origin[2] + e->r.mins[2];
		if ( footZ <= worldTop + 6.0f ) {
			e->client->ps.origin[2] = worldTop - e->r.mins[2];
			if ( e->client->ps.velocity[2] < 0.0f ) {
				e->client->ps.velocity[2] = 0.0f;
			}
			e->client->ps.groundEntityNum = ENTITYNUM_WORLD;
			VectorCopy( e->client->ps.origin, e->r.currentOrigin );
			VectorCopy( e->client->ps.origin, e->s.origin );
			VectorCopy( e->client->ps.origin, e->s.pos.trBase );
			trap->LinkEntity( (sharedEntity_t *)e );
		}
	}
}

void G_Eva_RunFrame( void ) {
	int i;
	for ( i = 0; i < EVA_MAX_UNITS; i++ ) {
		evaUnitState_t *u = &g_evaUnits[i];
		gentity_t *e;
		gentity_t *pilot = NULL;
		int elapsed;

		if ( !u->inUse ) {
			continue;
		}
		e = G_EvaGetEnt( u );
		if ( !e ) {
			u->inUse = qfalse;
			continue;
		}
		if ( u->pilotNum >= 0 && u->pilotNum < MAX_CLIENTS ) {
			pilot = &g_entities[u->pilotNum];
			if ( !pilot->inuse || !pilot->client || pilot->health <= 0 ) {
				G_Eva_ClientDisconnect( u->pilotNum );
				continue;
			}
		}

		elapsed = level.time - u->phaseStartTime;

		switch ( u->phase ) {
		case EVA_PHASE_PARKED:
			if ( level.time < u->attackStartTime + u->attackDuration ) {
				e->s.frame = ( u->attackClip >= EVA_CLIP_ATTACK1 && u->attackClip < EVA_CLIP_COUNT )
					? u->attackClip : EVA_CLIP_ATTACK_HEAVY;
				e->s.angles2[0] = ( g_evaSpear.active && !g_evaSpear.windupPending &&
					g_evaSpear.ownerSlot == i ) ? 0.0f : 1.0f;
			} else if ( e->s.frame == EVA_CLIP_ATTACK_HEAVY || e->s.frame == EVA_CLIP_IDLE ) {
				e->s.frame = EVA_CLIP_IDLE;
				e->s.angles2[0] = ( g_evaSpear.active && !g_evaSpear.windupPending &&
					g_evaSpear.ownerSlot == i ) ? 0.0f : 1.0f;
			} else {
				e->s.frame = EVA_CLIP_TIRE_IDLE;
				e->s.angles2[0] = 0.0f;
			}
			e->s.angles2[1] = 0.0f;
			break;

		case EVA_PHASE_BOARD_LEAP:
			e->s.frame = EVA_CLIP_TIRE_IDLE;
			if ( elapsed >= EVA_BEAT_A_MS ) {
				if ( g_evaCockpitCutin.integer ) {
					u->phase = EVA_PHASE_BOARD_COCKPIT;
				} else {
					u->phase = EVA_PHASE_BOARD_ACTIVATE;
					e->s.frame = EVA_CLIP_WAKE_RISE;
				}
				u->phaseStartTime = level.time;
				G_EvaSyncState( u );
			}
			break;

		case EVA_PHASE_BOARD_COCKPIT:
			e->s.frame = EVA_CLIP_TIRE_IDLE;
			if ( elapsed >= EVA_BEAT_B_MS ) {
				u->phase = EVA_PHASE_BOARD_ACTIVATE;
				u->phaseStartTime = level.time;
				e->s.frame = EVA_CLIP_WAKE_RISE;
				G_EvaSyncState( u );
			}
			break;

		case EVA_PHASE_BOARD_ACTIVATE:
			e->s.frame = EVA_CLIP_WAKE_RISE;
			if ( elapsed >= EVA_SABER_IGNITE_MS ) {
				float frac = (float)( elapsed - EVA_SABER_IGNITE_MS ) / (float)EVA_SABER_EXTEND_MS;
				e->s.angles2[0] = Com_Clamp( 0.0f, 1.0f, frac );
			} else {
				e->s.angles2[0] = 0.0f;
			}
			if ( elapsed >= EVA_BEAT_C_MS ) {
				u->phase = EVA_PHASE_PILOT;
				u->phaseStartTime = level.time;
				e->s.frame = EVA_CLIP_IDLE;
				e->s.angles2[0] = 1.0f;
				if ( pilot ) {
					vec3_t ang;
					VectorSet( ang, 0.0f, e->r.currentAngles[YAW], 0.0f );
					SetClientViewAngle( pilot, ang );
					pilot->s.eFlags |= EF_NODRAW;
					pilot->client->ps.eFlags |= EF_NODRAW;
				}
				G_EvaSyncState( u );
			}
			break;

		case EVA_PHASE_PILOT:
			if ( !pilot ) {
				u->phase = EVA_PHASE_PARKED;
				u->phaseStartTime = level.time;
				G_EvaSyncState( u );
				break;
			}
			// Keep EVA entity tracking pilot's ground origin & yaw smoothly
			{
				vec3_t footOrg, yawAng;
				float horizSpeed;

				VectorCopy( pilot->r.currentOrigin, footOrg );
				footOrg[2] += pilot->r.mins[2]; // feet rest cleanly on Z=0
				VectorSet( yawAng, 0.0f, pilot->client->ps.viewangles[YAW], 0.0f );

				G_SetOrigin( e, footOrg );
				VectorCopy( footOrg, e->r.currentOrigin );
				VectorCopy( yawAng, e->r.currentAngles );
				VectorCopy( yawAng, e->s.apos.trBase );
				VectorCopy( yawAng, e->s.angles );

				horizSpeed = sqrtf( pilot->client->ps.velocity[0] * pilot->client->ps.velocity[0] +
				                    pilot->client->ps.velocity[1] * pilot->client->ps.velocity[1] );
				// Hide hand lightsaber while EVA's Giant Saber-Spear is thrown/pinned!
				e->s.angles2[0] = ( g_evaSpear.active && !g_evaSpear.windupPending &&
					g_evaSpear.ownerSlot == i ) ? 0.0f : 1.0f;
				e->s.angles2[1] = horizSpeed;

				// Fire delayed melee sweep impact at 35% of attack swing
				if ( !u->attackHitDone && level.time >= u->attackStartTime + (int)( u->attackDuration * 0.35f ) ) {
					u->attackHitDone = qtrue;
					G_EvaDoMeleeSweep( u, pilot );
				}

				// Choose active EVA animation clip
				if ( level.time < u->attackStartTime + u->attackDuration ) {
					e->s.frame = ( u->attackClip >= EVA_CLIP_ATTACK1 && u->attackClip < EVA_CLIP_COUNT )
						? u->attackClip : EVA_CLIP_ATTACK1;
				} else if ( level.time < u->hitReactUntil ) {
					// Visible heavy upright hunched/braced stagger stance when hit by Kaiju Atomic Breath!
					e->s.frame = EVA_CLIP_TIRE_IDLE;
				} else if ( pilot->client->ps.eFlags & EF_BLADEMODE ) {
					// Square back-to-camera, front-to-target ready stance with giant lightsaber held forward/up!
					e->s.frame = EVA_CLIP_IDLE;
				} else if ( horizSpeed > Q_max( 340.0f, 34.0f * u->scale ) ) {
					e->s.frame = EVA_CLIP_SPRINT;
				} else if ( horizSpeed > 55.0f ) {
					e->s.frame = EVA_CLIP_RUN;
				} else {
					e->s.frame = EVA_CLIP_IDLE;
				}

				trap->LinkEntity( (sharedEntity_t *)e );
			}
			break;

		case EVA_PHASE_EXITING:
			e->s.frame = EVA_CLIP_WAKE_DOWN;
			e->s.angles2[0] = 0.0f;
			if ( elapsed >= EVA_EXIT_MS ) {
				if ( pilot ) {
					vec3_t right, ang, exitPos;
					VectorSet( ang, 0.0f, e->r.currentAngles[YAW], 0.0f );
					AngleVectors( ang, NULL, right, NULL );
					VectorCopy( e->r.currentOrigin, exitPos );
					VectorMA( exitPos, 40.0f + 16.0f * u->scale, right, exitPos );
					exitPos[2] += 36.0f;
					VectorCopy( exitPos, pilot->client->ps.origin );
					VectorClear( pilot->client->ps.velocity );
					pilot->s.eFlags &= ~EF_NODRAW;
					pilot->client->ps.eFlags &= ~EF_NODRAW;
					pilot->client->ps.basespeed = g_speed.value;
					pilot->client->ps.speed = g_speed.value;
				}
				u->pilotNum = -1;
				u->phase = EVA_PHASE_PARKED;
				u->phaseStartTime = level.time;
				e->s.frame = EVA_CLIP_TIRE_IDLE;
				G_EvaSyncState( u );
			}
			break;
		}
	}

	G_EvaRunSpear();
	G_DestroyerClampNPCs();
}

// the one place an EVA is parked: the eva command and misc_eva. Returns the slot, or -1 when all are taken.
static int G_EvaCreate( const vec3_t spawnPos, float yaw, float scale, qboolean wantCage, qboolean stand ) {
	int slot = -1, i;
	vec3_t ang;
	gentity_t *e;
	evaUnitState_t *u;

	scale = Com_Clamp( 1.5f, 80.0f, scale );
	for ( i = 0; i < EVA_MAX_UNITS; i++ ) {
		if ( !g_evaUnits[i].inUse ) {
			slot = i;
			break;
		}
	}
	if ( slot < 0 ) {
		return -1;
	}
	VectorSet( ang, 0.0f, yaw, 0.0f );

	e = G_Spawn();
	e->classname = "xenjk_eva_unit01";
	e->s.eType = ET_GENERAL;
	e->s.weapon = EVA_ENTITY_WEAPON_TAG;
	e->s.modelindex = G_ModelIndex( EVA_MODEL_PATH );
	e->s.modelGhoul2 = 1;
	e->s.frame = EVA_CLIP_TIRE_IDLE;
	if ( stand ) {
		e->s.frame = EVA_CLIP_IDLE;
		e->s.angles2[0] = 1.0f;
	}
	e->r.svFlags = SVF_BROADCAST;
	e->r.contents = 0; // non-blocking so pilot can sprint cleanly around the gantry

	G_SetOrigin( e, (float *)spawnPos );
	VectorCopy( spawnPos, e->r.currentOrigin );
	VectorCopy( ang, e->r.currentAngles );
	VectorCopy( ang, e->s.apos.trBase );
	VectorCopy( ang, e->s.angles );
	trap->LinkEntity( (sharedEntity_t *)e );

	u = &g_evaUnits[slot];
	memset( u, 0, sizeof( *u ) );
	u->inUse = qtrue;
	u->entNum = e->s.number;
	u->scaffoldEntNum = ENTITYNUM_NONE;
	u->pilotNum = -1;
	u->phase = EVA_PHASE_PARKED;
	u->phaseStartTime = level.time;
	u->scale = scale;

	// NERV maintenance scaffolding gantry around the parked EVA
	if ( wantCage ) {
		gentity_t *sc = G_Spawn();
		sc->classname = "xenjk_eva_scaffold";
		sc->s.eType = ET_GENERAL;
		sc->s.weapon = EVA_SCAFFOLD_WEAPON_TAG;
		sc->s.iModelScale = EVA_SCALE_ENCODE( scale );
		sc->r.svFlags = SVF_BROADCAST;
		sc->r.contents = 0;
		G_SetOrigin( sc, (float *)spawnPos );
		VectorCopy( spawnPos, sc->r.currentOrigin );
		VectorCopy( ang, sc->r.currentAngles );
		VectorCopy( ang, sc->s.apos.trBase );
		VectorCopy( ang, sc->s.angles );
		trap->LinkEntity( (sharedEntity_t *)sc );
		u->scaffoldEntNum = sc->s.number;
	}

	G_EvaSyncState( u );
	return slot;
}

void Cmd_EvaSpawn_f( gentity_t *ent ) {
	float scale = g_evaScale.value;
	vec3_t fwd, spawnPos, start, end, ang;
	trace_t tr;
	qboolean exactPos = qfalse, snapGround = qfalse, wantCage = g_evaScaffold.integer ? qtrue : qfalse, stand = qfalse;
	float exactYaw;
	int ai;

	if ( !ent || !ent->client ) {
		return;
	}
	if ( trap->Argc() >= 2 ) {
		char arg[32];
		trap->Argv( 1, arg, sizeof( arg ) );
		scale = (float)atof( arg );
	}
	scale = Com_Clamp( 1.5f, 80.0f, scale );
	exactYaw = AngleMod( ent->client->ps.viewangles[YAW] + 135.0f );

	// Optional exact placement: /eva <scale> at <x> <y> <z> <yaw> [nocage] [stand]
	if ( trap->Argc() >= 7 ) {
		char kw[32];
		trap->Argv( 2, kw, sizeof( kw ) );
		if ( !Q_stricmp( kw, "at" ) ) {
			char sx[32], sy[32], sz[32], syaw[32];
			trap->Argv( 3, sx, sizeof( sx ) );
			trap->Argv( 4, sy, sizeof( sy ) );
			trap->Argv( 5, sz, sizeof( sz ) );
			trap->Argv( 6, syaw, sizeof( syaw ) );
			VectorSet( spawnPos, (float)atof( sx ), (float)atof( sy ), (float)atof( sz ) );
			exactYaw = (float)atof( syaw );
			exactPos = qtrue;
		}
	}
	for ( ai = 1; ai < trap->Argc(); ai++ ) {
		char tok[32];
		trap->Argv( ai, tok, sizeof( tok ) );
		if ( !Q_stricmp( tok, "stand" ) ) {
			stand = qtrue;
		} else if ( !Q_stricmp( tok, "ground" ) ) {
			snapGround = qtrue;
		} else if ( ai >= 2 && ( !Q_stricmp( tok, "nocage" ) || !Q_stricmp( tok, "open" ) ) ) {
			wantCage = qfalse;
		} else if ( ai >= 2 && !Q_stricmp( tok, "cage" ) ) {
			wantCage = qtrue;
		}
	}
	if ( exactPos && snapGround ) {
		VectorCopy( spawnPos, start );
		start[2] += 1024.0f;
		VectorCopy( spawnPos, end );
		end[2] -= 2048.0f;
		trap->Trace( &tr, start, NULL, NULL, end, ent->s.number, MASK_SOLID, qfalse, 0, 0 );
		if ( !tr.allsolid && tr.fraction < 1.0f ) {
			spawnPos[2] = tr.endpos[2];
		}
	}
	if ( !exactPos ) {
		float distFwd = Q_min( 110.0f + 32.0f * scale, 1600.0f );
		VectorSet( ang, 0.0f, ent->client->ps.viewangles[YAW], 0.0f );
		AngleVectors( ang, fwd, NULL, NULL );
		VectorCopy( ent->r.currentOrigin, start );
		start[2] += 48.0f;
		VectorMA( start, distFwd, fwd, end );
		trap->Trace( &tr, start, NULL, NULL, end, ent->s.number, MASK_SOLID, qfalse, 0, 0 );
		if ( tr.fraction < 1.0f ) {
			VectorMA( tr.endpos, -48.0f, fwd, spawnPos );
		} else {
			VectorCopy( end, spawnPos );
		}

		VectorCopy( spawnPos, start );
		start[2] += 192.0f;
		VectorCopy( spawnPos, end );
		end[2] -= 1024.0f;
		trap->Trace( &tr, start, NULL, NULL, end, ent->s.number, MASK_SOLID, qfalse, 0, 0 );
		if ( !tr.allsolid && tr.fraction < 1.0f ) {
			VectorCopy( tr.endpos, spawnPos );
		} else {
			spawnPos[2] = ent->r.currentOrigin[2] + ent->r.mins[2];
		}
	}

	if ( G_EvaCreate( spawnPos, exactYaw, scale, wantCage, stand ) < 0 ) {
		trap->SendServerCommand( ent->s.number, "print \"EVA limit reached (use /eva_clear first).\n\"" );
		return;
	}
	trap->SendServerCommand( ent->s.number,
		va( "print \"Spawned EVA Unit-01 (kneeling, scale %.1fx, %.0f u tall). Press +use near it to grapple-board!\n\"",
			scale, scale * EVA_BASE_HEIGHT ) );
}

/*QUAKED misc_eva (0 0.6 0.2) (-32 -32 0) (32 32 128) HIDDEN
EVA Unit-01 parked for boarding (+use near it), made a moment after the map loads (or when used, with HIDDEN).
"scale"	model scale (default g_evaScale)
"angle"	facing
"cage"	1 (default g_evaScaffold): the NERV gantry around it; 0: none
"stand"	1: standing instead of kneeling
*/
static void G_EvaSpawnerMake( gentity_t *self ) {
	G_EvaCreate( self->s.origin, self->s.angles[YAW], self->radius, self->genericValue1 ? qtrue : qfalse,
		self->genericValue2 ? qtrue : qfalse );
	G_FreeEntity( self );
}

static void G_EvaSpawnerUse( gentity_t *self, gentity_t *other, gentity_t *activator ) {
	(void)other; (void)activator;
	G_EvaSpawnerMake( self );
}

void SP_misc_eva( gentity_t *ent ) {
	G_SpawnFloat( "scale", va( "%f", g_evaScale.value ), &ent->radius );
	G_SpawnInt( "cage", g_evaScaffold.integer ? "1" : "0", &ent->genericValue1 );
	G_SpawnInt( "stand", "0", &ent->genericValue2 );
	G_SetOrigin( ent, ent->s.origin );
	if ( ent->spawnflags & 1 ) {
		ent->use = G_EvaSpawnerUse;
	} else {
		ent->think = G_EvaSpawnerMake;	// after G_Eva_InitGame clears the unit table
		ent->nextthink = level.time + 100;
	}
}

void Cmd_EvaBoard_f( gentity_t *ent ) {
	if ( !ent || !ent->client ) {
		return;
	}
	if ( !G_EvaTryUse( ent ) ) {
		// Convenience fallback: board the nearest parked EVA on the map
		int i;
		for ( i = 0; i < EVA_MAX_UNITS; i++ ) {
			if ( g_evaUnits[i].inUse && g_evaUnits[i].phase == EVA_PHASE_PARKED ) {
				G_EvaStartBoarding( &g_evaUnits[i], ent );
				return;
			}
		}
		trap->SendServerCommand( ent->s.number, "print \"No parked EVA Unit-01 found. Spawn one with /eva.\n\"" );
	}
}

void Cmd_EvaExit_f( gentity_t *ent ) {
	evaUnitState_t *u;
	if ( !ent || !ent->client ) {
		return;
	}
	u = G_EvaFindByPilot( ent->s.number );
	if ( u && u->phase == EVA_PHASE_PILOT ) {
		G_EvaStartExiting( u, ent );
	}
}

void Cmd_EvaThrow_f( gentity_t *ent ) {
	evaUnitState_t *u = NULL;
	int i;

	if ( ent && ent->client ) {
		u = G_EvaFindByPilot( ent->s.number );
	}
	if ( !u ) {
		// Showcase / trailer convenience: let any standing or active EVA Unit-01 hurl its giant spear!
		for ( i = 0; i < EVA_MAX_UNITS; i++ ) {
			if ( g_evaUnits[i].inUse ) {
				u = &g_evaUnits[i];
				break;
			}
		}
	}
	if ( !u ) {
		if ( ent && ent->client ) {
			trap->SendServerCommand( ent->s.number, "print \"No EVA Unit-01 found. Spawn one with /eva.\n\"" );
		}
		return;
	}
	G_EvaStartSpearThrow( u, ent );
}

void Cmd_EvaClear_f( gentity_t *ent ) {
	int i;
	G_EvaClearSpear();
	for ( i = 0; i < EVA_MAX_UNITS; i++ ) {
		if ( !g_evaUnits[i].inUse ) {
			continue;
		}
		if ( g_evaUnits[i].pilotNum >= 0 && g_evaUnits[i].pilotNum < MAX_CLIENTS ) {
			gentity_t *pilot = &g_entities[g_evaUnits[i].pilotNum];
			if ( pilot->inuse && pilot->client ) {
				pilot->s.eFlags &= ~EF_NODRAW;
				pilot->client->ps.eFlags &= ~EF_NODRAW;
			}
		}
		{
			gentity_t *e = G_EvaGetEnt( &g_evaUnits[i] );
			if ( e ) {
				G_FreeEntity( e );
			}
			if ( g_evaUnits[i].scaffoldEntNum >= MAX_CLIENTS && g_evaUnits[i].scaffoldEntNum < MAX_GENTITIES ) {
				gentity_t *sc = &g_entities[g_evaUnits[i].scaffoldEntNum];
				if ( sc->inuse && sc->s.weapon == EVA_SCAFFOLD_WEAPON_TAG ) {
					G_FreeEntity( sc );
				}
			}
		}
		g_evaUnits[i].inUse = qfalse;
	}
	if ( ent && ent->client ) {
		trap->SendServerCommand( ent->s.number, "print \"Cleared all EVA Unit-01 entities.\n\"" );
	}
}
