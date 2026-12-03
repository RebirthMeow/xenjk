/*
===========================================================================
g_blademode.c -- MGR-style Blade Mode (server side)

Commands:
  bm_enter                          enter Blade Mode (slow-mo ramp)
  bm_exit                           exit Blade Mode
  bm_cut px py pz nx ny nz tx ty tz execute a slice along a 3D world plane
  blademode_cut [angleDeg]          one-shot cut along current view + roll

On hit: broadcasts EV_BLADEMODE_SLICE with exact world cutPoint (origin),
cutNormal (origin2), cutTangent (angles2), victim (otherEntityNum), and
attacker (otherEntityNum2), then cleanly kills and hides the original body
so cgame's two real rigid-body clipped halves replace it without a ghost.
===========================================================================
*/
#include "g_local.h"
#include "bg_blademode.h"

typedef struct bladeModeServer_s {
	qboolean	active[MAX_CLIENTS];
	float		rollDeg[MAX_CLIENTS];
	qboolean	rollLerp[MAX_CLIENTS];
	float		rollStartDeg[MAX_CLIENTS];
	float		rollTargetDeg[MAX_CLIENTS];
	int			rollStartTime[MAX_CLIENTS];
	int			rollDurationMs[MAX_CLIENTS];
	qboolean	pendingCut[MAX_CLIENTS];
	int			pendingCutTime[MAX_CLIENTS];
	vec3_t		pendingOrigin[MAX_CLIENTS];
	vec3_t		pendingNormal[MAX_CLIENTS];
	vec3_t		pendingTangent[MAX_CLIENTS];
	int			lastCutRealMs[MAX_CLIENTS];
	qboolean	drivingTimescale;
	float		currentScale;
	int			lastFrameRealMs;
	int			postSliceHoldUntilRealMs;
} bladeModeServer_t;

static bladeModeServer_t bmSrv;
void Cmd_BladeModeExit_f( gentity_t *ent );
static int G_BladeMode_ExecuteCut( gentity_t *attacker, const vec3_t cutOrigin,
	const vec3_t cutNormalIn, const vec3_t cutTangentIn, qboolean playAnim );

static int BM_PackRollByte( float deg ) {
	float norm = AngleNormalize360( deg );
	return ( (int)( ( norm / 360.0f ) * 255.0f + 0.5f ) ) & 255;
}

static qboolean BM_AnyClientActive( int nowRealMs ) {
	int i;
	qboolean any = qfalse;
	for ( i = 0; i < level.maxclients && i < MAX_CLIENTS; i++ ) {
		gentity_t *ent = &g_entities[i];
		if ( !ent->inuse || !ent->client || ent->client->pers.connected != CON_CONNECTED ) {
			bmSrv.active[i] = qfalse;
			continue;
		}
		if ( bmSrv.active[i] && ent->health > 0 ) {
			if ( bmSrv.rollLerp[i] ) {
				float t = ( bmSrv.rollDurationMs[i] > 0 )
					? Com_Clamp( 0.0f, 1.0f, (float)( level.time - bmSrv.rollStartTime[i] ) / (float)bmSrv.rollDurationMs[i] )
					: 1.0f;
				float s = t * t * ( 3.0f - 2.0f * t );
				bmSrv.rollDeg[i] = AngleNormalize180( bmSrv.rollStartDeg[i]
					+ AngleSubtract( bmSrv.rollTargetDeg[i], bmSrv.rollStartDeg[i] ) * s );
				if ( t >= 1.0f ) {
					bmSrv.rollLerp[i] = qfalse;
				}
			}
			ent->client->ps.eFlags |= EF_BLADEMODE;
			ent->client->ps.generic1 = BM_PackRollByte( bmSrv.rollDeg[i] );
			any = qtrue;
		} else {
			bmSrv.active[i] = qfalse;
			if ( ent->client->ps.eFlags & EF_BLADEMODE ) {
				ent->client->ps.eFlags &= ~EF_BLADEMODE;
				ent->client->ps.generic1 = 0;
			}
		}
	}
	if ( any || nowRealMs < bmSrv.postSliceHoldUntilRealMs ) {
		return qtrue;
	}
	return qfalse;
}

void G_BladeMode_InitGame( void ) {
	memset( &bmSrv, 0, sizeof( bmSrv ) );
	bmSrv.currentScale = 1.0f;
}

void G_BladeMode_Shutdown( void ) {
	if ( bmSrv.drivingTimescale ) {
		trap->Cvar_Set( "timescale", "1" );
		bmSrv.drivingTimescale = qfalse;
	}
	bmSrv.currentScale = 1.0f;
}

void G_BladeMode_ClientDisconnect( int clientNum ) {
	if ( clientNum >= 0 && clientNum < MAX_CLIENTS ) {
		bmSrv.active[clientNum] = qfalse;
	}
}

// The slow-motion ramp writes the engine's global timescale, so it runs only where it slows no one else:
// with cheats on, or with at most one human client connected (bots don't count).
// g_bladeMode 1: Blade Mode is the EVA's (the owner's fiction, 2026-11-30); 2: also on foot with a saber
// (the on-foot tools: blademode_test.py, blademode_video.py)
extern qboolean G_EvaIsPiloting( const gentity_t *ent );
static qboolean BM_CanUse( const gentity_t *ent ) {
	if ( G_EvaIsPiloting( ent ) ) {
		return qtrue;
	}
	return ( g_bladeMode.integer >= 2 && ent->client->ps.weapon == WP_SABER ) ? qtrue : qfalse;
}

static qboolean BM_SlowMoAllowed( void ) {
	int i, humans = 0;
	if ( sv_cheats.integer ) {
		return qtrue;
	}
	for ( i = 0; i < level.maxclients && i < MAX_CLIENTS; i++ ) {
		const gentity_t *ent = &g_entities[i];
		if ( ent->inuse && ent->client && ent->client->pers.connected != CON_DISCONNECTED && !( ent->r.svFlags & SVF_BOT ) ) {
			humans++;
		}
	}
	return ( humans <= 1 ) ? qtrue : qfalse;
}

void G_BladeMode_RunFrame( void ) {
	int nowRealMs = trap->Milliseconds();
	float dtReal, targetScale, rate;
	qboolean wantSlow;

	if ( bmSrv.lastFrameRealMs <= 0 ) {
		bmSrv.lastFrameRealMs = nowRealMs;
	}
	dtReal = (float)( nowRealMs - bmSrv.lastFrameRealMs ) * 0.001f;
	if ( dtReal < 0.0f ) dtReal = 0.0f;
	if ( dtReal > 0.1f ) dtReal = 0.1f;
	bmSrv.lastFrameRealMs = nowRealMs;

	{	// Fire delayed giant-EVA Blade Mode slice impacts right when the lightsaber blade sweeps through the target!
		int c;
		for ( c = 0; c < level.maxclients && c < MAX_CLIENTS; c++ ) {
			gentity_t *pl = &g_entities[c];
			if ( bmSrv.pendingCut[c] ) {
				if ( !pl->inuse || !pl->client || pl->health <= 0 ) {
					bmSrv.pendingCut[c] = qfalse;
				} else if ( level.time >= bmSrv.pendingCutTime[c] ) {
					bmSrv.pendingCut[c] = qfalse;
					G_BladeMode_ExecuteCut( pl, bmSrv.pendingOrigin[c], bmSrv.pendingNormal[c], bmSrv.pendingTangent[c], qfalse );
				}
			}
			// leaving the EVA (or losing the saber) ends Blade Mode
			if ( bmSrv.active[c] && pl->inuse && pl->client && !BM_CanUse( pl ) ) {
				Cmd_BladeModeExit_f( pl );
			}
		}
	}

	wantSlow = ( g_bladeMode.integer && BM_AnyClientActive( nowRealMs ) && BM_SlowMoAllowed() ) ? qtrue : qfalse;

	if ( !wantSlow && !bmSrv.drivingTimescale ) {
		return;
	}

	if ( wantSlow && !bmSrv.drivingTimescale ) {
		bmSrv.drivingTimescale = qtrue;
		bmSrv.currentScale = 1.0f;
	}

	targetScale = wantSlow ? Com_Clamp( 0.05f, 1.0f, g_bladeModeScale.value ) : 1.0f;
	rate = wantSlow ? 7.0f : 5.0f; // smooth ~150 ms ramp in, ~200 ms ramp out

	if ( bmSrv.currentScale < targetScale ) {
		bmSrv.currentScale += rate * dtReal;
		if ( bmSrv.currentScale > targetScale ) {
			bmSrv.currentScale = targetScale;
		}
	} else if ( bmSrv.currentScale > targetScale ) {
		bmSrv.currentScale -= rate * dtReal;
		if ( bmSrv.currentScale < targetScale ) {
			bmSrv.currentScale = targetScale;
		}
	}

	if ( !wantSlow && fabsf( bmSrv.currentScale - 1.0f ) < 0.005f ) {
		bmSrv.currentScale = 1.0f;
		bmSrv.drivingTimescale = qfalse;
		trap->Cvar_Set( "timescale", "1" );
	} else {
		trap->Cvar_Set( "timescale", va( "%.3f", bmSrv.currentScale ) );
	}
}

static void BM_PlaySlashAnim( gentity_t *attacker, const vec3_t cutTangent ) {
	vec3_t fwd, right, up;
	int anim;
	float hDot, vDot;

	if ( !attacker || !attacker->client ) {
		return;
	}

	AngleVectors( attacker->client->ps.viewangles, fwd, right, up );
	hDot = DotProduct( cutTangent, right );
	vDot = DotProduct( cutTangent, up );

	if ( fabsf( vDot ) > fabsf( hDot ) ) {
		anim = BOTH_A1_T__B_;
	} else if ( hDot >= 0.0f ) {
		anim = ( vDot > 0.25f ) ? BOTH_A1_BL_TR : ( vDot < -0.25f ) ? BOTH_A1_TL_BR : BOTH_A1__L__R;
	} else {
		anim = ( vDot > 0.25f ) ? BOTH_A1_BR_TL : ( vDot < -0.25f ) ? BOTH_A1_TR_BL : BOTH_A1__R__L;
	}

	G_SetAnim( attacker, NULL, SETANIM_TORSO, anim, SETANIM_FLAG_OVERRIDE | SETANIM_FLAG_HOLD, 50 );
	attacker->client->ps.torsoTimer = 260;
	attacker->client->ps.saberMove = LS_A_TL2BR;
}

static int G_BladeMode_ExecuteCut( gentity_t *attacker, const vec3_t cutOrigin,
	const vec3_t cutNormalIn, const vec3_t cutTangentIn, qboolean playAnim )
{
	vec3_t cutNormal, cutTangent, viewFwd, eye, cutPoint;
	float range, scaleMult;
	int i, hits = 0;
	int nowRealMs = trap->Milliseconds();

	if ( !attacker || !attacker->client || attacker->health <= 0 ) {
		return 0;
	}

	VectorCopy( cutNormalIn, cutNormal );
	if ( VectorNormalize( cutNormal ) < 0.001f ) {
		VectorSet( cutNormal, 0.0f, 0.0f, 1.0f );
	}
	VectorCopy( cutTangentIn, cutTangent );
	if ( VectorNormalize( cutTangent ) < 0.001f ) {
		PerpendicularVector( cutTangent, cutNormal );
	}

	// Ensure tangent is orthogonal to normal
	{
		float d = DotProduct( cutTangent, cutNormal );
		VectorMA( cutTangent, -d, cutNormal, cutTangent );
		if ( VectorNormalize( cutTangent ) < 0.001f ) {
			PerpendicularVector( cutTangent, cutNormal );
		}
	}

	AngleVectors( attacker->client->ps.viewangles, viewFwd, NULL, NULL );
	VectorCopy( attacker->r.currentOrigin, eye );
	eye[2] += attacker->client->ps.viewheight;

	scaleMult = ( attacker->s.iModelScale > 0 ) ? ( (float)attacker->s.iModelScale / 100.0f ) : 1.0f;
	{
		extern float G_EvaGetScale( const gentity_t *ent );
		extern void G_EvaOnBladeModeCut( gentity_t *attacker, const vec3_t cutTangent );
		float evaScale = G_EvaGetScale( attacker );
		if ( evaScale > scaleMult ) {
			scaleMult = evaScale;
		}
		if ( evaScale > 1.0f ) {
			// Lift slice origin to EVA Unit-01's mid-torso / Kaiju-chest height (feet + 20*scale)
			eye[2] = attacker->r.currentOrigin[2] + DEFAULT_MINS_2 + 20.0f * evaScale;
		}
		if ( playAnim ) {
			G_EvaOnBladeModeCut( attacker, cutTangent );
		}
	}
	if ( scaleMult < 1.0f ) scaleMult = 1.0f;
	range = g_bladeModeRange.value * scaleMult;
	if ( range < 64.0f ) range = 64.0f;

	// bm_cut takes the plane's point from the client: keep it within reach of the attacker
	if ( Distance( cutOrigin, eye ) > range ) {
		VectorCopy( eye, cutPoint );
	} else {
		VectorCopy( cutOrigin, cutPoint );
	}

	if ( playAnim ) {
		BM_PlaySlashAnim( attacker, cutTangent );
	}

	// Always emit a slash visual event even on empty air (otherEntityNum = ENTITYNUM_NONE)
	// if nothing is hit; if targets are hit, each victim gets its own EV_BLADEMODE_SLICE.
	for ( i = 0; i < level.num_entities; i++ ) {
		gentity_t *ent = &g_entities[i];
		vec3_t center, toEnt, hitPoint;
		float halfW, halfH, rad, dist, fwdDot, planeDist;
		gentity_t *te;

		if ( ent == attacker || !ent->inuse ) {
			continue;
		}
		if ( ent->health <= 0 ) {
			continue;
		}
		{
			extern qboolean G_Kaiju_IsKaijuEnt( const gentity_t *ent );
			qboolean isKaiju = G_Kaiju_IsKaijuEnt( ent );
			if ( !isKaiju && ent->s.eType != ET_PLAYER && ent->s.eType != ET_NPC ) {
				continue;
			}
		}
		if ( ent->s.eFlags & EF_NODRAW ) {
			continue;
		}
		// Protected targets are left out before the slice event goes out: a client that saw the event would
		// hide the body and spawn halves even though the kill below did not land
		if ( ent->client && ( ( ent->flags & FL_GODMODE ) || ent->client->sess.sessionTeam == TEAM_SPECTATOR
			|| ( !g_friendlyFire.integer && OnSameTeam( attacker, ent ) ) ) ) {
			continue;
		}

		// Target bounding box center and extents
		center[0] = ent->r.currentOrigin[0] + 0.5f * ( ent->r.mins[0] + ent->r.maxs[0] );
		center[1] = ent->r.currentOrigin[1] + 0.5f * ( ent->r.mins[1] + ent->r.maxs[1] );
		center[2] = ent->r.currentOrigin[2] + 0.5f * ( ent->r.mins[2] + ent->r.maxs[2] );

		halfW = 0.5f * Q_max( ent->r.maxs[0] - ent->r.mins[0], ent->r.maxs[1] - ent->r.mins[1] );
		halfH = 0.5f * ( ent->r.maxs[2] - ent->r.mins[2] );
		if ( halfW < 14.0f ) halfW = 14.0f;
		if ( halfH < 24.0f ) halfH = 24.0f;
		rad = Q_max( halfW, halfH );

		VectorSubtract( center, eye, toEnt );
		dist = VectorLength( toEnt );
		if ( dist > range + rad ) {
			continue;
		}

		fwdDot = DotProduct( toEnt, viewFwd );
		if ( fwdDot < -rad * 0.5f ) {
			continue;
		}

		// Lateral distance from the forward slash cone
		{
			vec3_t proj, lat;
			VectorMA( eye, Q_max( fwdDot, 0.0f ), viewFwd, proj );
			VectorSubtract( center, proj, lat );
			if ( VectorLength( lat ) > range * 0.65f + rad ) {
				continue;
			}
		}

		// Signed distance of target center to the cut plane
		{
			vec3_t rel;
			VectorSubtract( center, cutPoint, rel );
			planeDist = DotProduct( rel, cutNormal );
		}

		// Plane must pass through (or right across) the victim's body box
		if ( fabsf( planeDist ) > rad + 10.0f * Q_min( scaleMult, 3.0f ) ) {
			continue;
		}

		// Project center onto the cut plane, clamped inside the torso/body so chest-level aim splits cleanly
		{
			float clamped = Com_Clamp( -rad * 0.55f, rad * 0.55f, planeDist );
			VectorMA( center, -clamped, cutNormal, hitPoint );
		}

		// Broadcast exact slice plane event BEFORE killing/hiding the entity
		te = G_TempEntity( hitPoint, EV_BLADEMODE_SLICE );
		te->r.svFlags |= SVF_BROADCAST;
		VectorCopy( hitPoint, te->s.origin );
		VectorCopy( cutNormal, te->s.origin2 );
		VectorCopy( cutTangent, te->s.angles2 );
		te->s.otherEntityNum = ent->s.number;
		te->s.otherEntityNum2 = attacker->s.number;
		{
			float victimScale = ( ent->s.iModelScale > 0 ) ? ( (float)ent->s.iModelScale / 100.0f ) : 1.0f;
			float bboxScale = halfH / 32.0f; // accounts for natively giant NPCs (e.g. mutant_rancor!)
			float outScale = Q_max( victimScale, bboxScale );
			te->s.eventParm = (int)Com_Clamp( 10.0f, 255.0f, outScale * 100.0f );
		}

		{
			extern qboolean G_Kaiju_IsKaijuEnt( const gentity_t *ent );
			extern float G_Kaiju_GetScale( const gentity_t *ent );
			extern void G_Kaiju_OnSliced( gentity_t *ent );
			if ( G_Kaiju_IsKaijuEnt( ent ) ) {
				float ks = G_Kaiju_GetScale( ent );
				te->s.eventParm = (int)Com_Clamp( 10.0f, 255.0f, ks * 30.0f );
				G_Kaiju_OnSliced( ent );
			} else {
				if ( ent->client ) {
					ent->client->noCorpse = qtrue;
					// Base JKA caps G_Damage vs CLASS_RANCOR to 10 HP; Blade Mode giant saber cleave is lethal!
					if ( ent->client->NPC_class == CLASS_RANCOR && ent->health > 10 ) {
						ent->health = 10;
					}
				}

				G_Damage( ent, attacker, attacker, cutTangent, hitPoint, ent->health + 50, DAMAGE_NO_PROTECTION, MOD_SABER );

				// Hide original dead body so only cgame's two sliced physics halves render
				if ( ent->health <= 0 ) {
					ent->s.eFlags |= EF_NODRAW;
					if ( ent->client ) {
						ent->client->ps.eFlags |= EF_NODRAW;
						ent->client->noCorpse = qtrue;
					}
				}
			}
		}

		if ( g_bladeModeDebug.integer ) {
			trap->Print( "BLADEMODE SLICE attacker %d victim %d at %.1f %.1f %.1f n(%.2f %.2f %.2f) t(%.2f %.2f %.2f)\n",
				attacker->s.number, ent->s.number,
				hitPoint[0], hitPoint[1], hitPoint[2],
				cutNormal[0], cutNormal[1], cutNormal[2],
				cutTangent[0], cutTangent[1], cutTangent[2] );
		}

		hits++;
	}

	if ( hits == 0 ) {
		// Air / multi-slice event: broadcasts exact cut plane so cgame re-slices any suspended pieces in range
		vec3_t airPoint;
		gentity_t *te;
		VectorMA( cutPoint, 44.0f * scaleMult, viewFwd, airPoint );
		te = G_TempEntity( airPoint, EV_BLADEMODE_SLICE );
		te->r.svFlags |= SVF_BROADCAST;
		VectorCopy( airPoint, te->s.origin );
		VectorCopy( cutNormal, te->s.origin2 );
		VectorCopy( cutTangent, te->s.angles2 );
		te->s.otherEntityNum = ENTITYNUM_NONE;
		te->s.otherEntityNum2 = attacker->s.number;
		te->s.eventParm = (int)Com_Clamp( 10.0f, 255.0f, scaleMult * 100.0f );
		bmSrv.postSliceHoldUntilRealMs = nowRealMs + 220;
	} else {
		// Brief post-slice slow-mo hold so the MGR dramatic slide reads even on one-shot cuts
		bmSrv.postSliceHoldUntilRealMs = nowRealMs + 320;
	}

	bmSrv.lastCutRealMs[attacker->s.number] = nowRealMs;
	return hits;
}

void Cmd_BladeModeEnter_f( gentity_t *ent ) {
	if ( !g_bladeMode.integer || !ent || !ent->client || ent->health <= 0 || !BM_CanUse( ent ) ) {
		return;
	}
	bmSrv.active[ent->s.number] = qtrue;
	ent->client->ps.eFlags |= EF_BLADEMODE;
	ent->client->ps.generic1 = BM_PackRollByte( bmSrv.rollDeg[ent->s.number] );
	// Unholster saber if carrying one
	if ( ent->client->ps.weapon == WP_SABER && ent->client->ps.saberHolstered && !G_EvaIsPiloting( ent ) ) {
		ent->client->ps.saberHolstered = 0;
	}
}

void Cmd_BladeModeExit_f( gentity_t *ent ) {
	if ( !ent || !ent->client ) {
		return;
	}
	if ( bmSrv.pendingCut[ent->s.number] ) {
		bmSrv.pendingCut[ent->s.number] = qfalse;
		G_BladeMode_ExecuteCut( ent, bmSrv.pendingOrigin[ent->s.number],
			bmSrv.pendingNormal[ent->s.number], bmSrv.pendingTangent[ent->s.number], qfalse );
	}
	bmSrv.active[ent->s.number] = qfalse;
	ent->client->ps.eFlags &= ~EF_BLADEMODE;
	ent->client->ps.generic1 = 0;
}

void Cmd_BladeModeAngle_f( gentity_t *ent ) {
	char arg[32];
	float target;
	if ( !ent || !ent->client || trap->Argc() < 2 ) {
		return;
	}
	trap->Argv( 1, arg, sizeof( arg ) );
	target = AngleNormalize180( (float)atof( arg ) );
	if ( trap->Argc() >= 3 ) {
		trap->Argv( 2, arg, sizeof( arg ) );
		bmSrv.rollStartDeg[ent->s.number] = bmSrv.rollDeg[ent->s.number];
		bmSrv.rollTargetDeg[ent->s.number] = target;
		bmSrv.rollStartTime[ent->s.number] = level.time;
		bmSrv.rollDurationMs[ent->s.number] = (int)Com_Clamp( 30.0f, 3000.0f, (float)atoi( arg ) );
		bmSrv.rollLerp[ent->s.number] = qtrue;
	} else {
		bmSrv.rollLerp[ent->s.number] = qfalse;
		bmSrv.rollDeg[ent->s.number] = target;
		if ( bmSrv.active[ent->s.number] ) {
			ent->client->ps.generic1 = BM_PackRollByte( bmSrv.rollDeg[ent->s.number] );
		}
	}
}

void Cmd_BladeModeCut_f( gentity_t *ent ) {
	vec3_t cutOrigin, cutNormal, cutTangent, fwd;
	char arg[32];

	if ( !g_bladeMode.integer || !ent || !ent->client || ent->health <= 0 ) {
		return;
	}
	// bm_cut is what the client's Blade Mode sends on attack: without cheats it needs Blade Mode on (in the EVA,
	// or with a saber under g_bladeMode 2); cheats allow the scripted one-shot cuts (blademode_cut, tools/*_video.py)
	if ( !sv_cheats.integer && ( !bmSrv.active[ent->s.number] || !BM_CanUse( ent ) ) ) {
		return;
	}
	// the client throttles its cuts to one per 110 ms; hold a sent command to the same (allow fast scripted cuts under cheats)
	if ( !sv_cheats.integer && trap->Milliseconds() - bmSrv.lastCutRealMs[ent->s.number] < 100 ) {
		return;
	}

	{
		extern float G_EvaGetScale( const gentity_t *ent );
		extern void G_EvaOnBladeModeCut( gentity_t *attacker, const vec3_t cutTangent );
		float evaScale = G_EvaGetScale( ent );

		if ( trap->Argc() >= 10 ) {
			int k;
			for ( k = 0; k < 3; k++ ) {
				trap->Argv( 1 + k, arg, sizeof( arg ) ); cutOrigin[k] = (float)atof( arg );
				trap->Argv( 4 + k, arg, sizeof( arg ) ); cutNormal[k] = (float)atof( arg );
				trap->Argv( 7 + k, arg, sizeof( arg ) ); cutTangent[k] = (float)atof( arg );
			}
		} else {
			float rollDeg = bmSrv.rollDeg[ent->s.number];
			float heightFrac = 28.0f;
			vec3_t planeAng;
			if ( trap->Argc() >= 2 ) {
				trap->Argv( 1, arg, sizeof( arg ) );
				rollDeg = AngleNormalize180( (float)atof( arg ) );
				bmSrv.rollLerp[ent->s.number] = qfalse;
				bmSrv.rollDeg[ent->s.number] = rollDeg;
				if ( bmSrv.active[ent->s.number] ) {
					ent->client->ps.generic1 = BM_PackRollByte( rollDeg );
				}
			}
			if ( trap->Argc() >= 3 ) {
				trap->Argv( 2, arg, sizeof( arg ) );
				heightFrac = Com_Clamp( 8.0f, 48.0f, (float)atof( arg ) );
			}
			VectorCopy( ent->r.currentOrigin, cutOrigin );
			if ( evaScale > 1.0f ) {
				// Level yaw plane at Kaiju torso height so downward mid-back camera pitch never slices ankles!
				cutOrigin[2] += DEFAULT_MINS_2 + heightFrac * evaScale;
				VectorSet( planeAng, 0.0f, ent->client->ps.viewangles[YAW], 0.0f );
			} else {
				cutOrigin[2] += ent->client->ps.viewheight - 16.0f;
				VectorCopy( ent->client->ps.viewangles, planeAng );
			}
			BG_BladeMode_PlaneAxes( planeAng, rollDeg, fwd, cutNormal, cutTangent );
		}

		// For giant EVA Blade Mode, start the saber swing immediately and land the slice 135ms later
		// right as the glowing green blade sweeps through the target (never splitting before the swing connects!)
		if ( evaScale > 1.0f ) {
			if ( bmSrv.pendingCut[ent->s.number] ) {
				bmSrv.pendingCut[ent->s.number] = qfalse;
				G_BladeMode_ExecuteCut( ent, bmSrv.pendingOrigin[ent->s.number],
					bmSrv.pendingNormal[ent->s.number], bmSrv.pendingTangent[ent->s.number], qfalse );
			}
			G_EvaOnBladeModeCut( ent, cutTangent );
			BM_PlaySlashAnim( ent, cutTangent );
			bmSrv.pendingCut[ent->s.number] = qtrue;
			bmSrv.pendingCutTime[ent->s.number] = level.time + 135;
			VectorCopy( cutOrigin, bmSrv.pendingOrigin[ent->s.number] );
			VectorCopy( cutNormal, bmSrv.pendingNormal[ent->s.number] );
			VectorCopy( cutTangent, bmSrv.pendingTangent[ent->s.number] );
			return;
		}
	}

	G_BladeMode_ExecuteCut( ent, cutOrigin, cutNormal, cutTangent, qtrue );
}
