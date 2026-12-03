// xenjk: Giant Kaiju ("Heisei Gojira") server entity, street-blocking tail barriers & Blade Mode hooks

#include "g_local.h"
#include "bg_kaiju.h"

#define MAX_KAIJU_UNITS		4
#define MAX_TAIL_BLOCKERS	3

typedef struct kaijuUnit_s {
	qboolean		active;
	int				entNum;
	int				tailBlockNums[MAX_TAIL_BLOCKERS];
	kaijuSpecies_t	species;
	float			scale;
	int				flags;
	int				clip;
	int				actionEndTime;

	// fight loop: only units spawned to fight (the kaiju/mecha "fight" keyword, misc_kaiju "fight" 1)
	qboolean		fight;
	qboolean		awake;
	float			wakeRange;		// 0: awake from the start; else wakes when a player comes this close (or when hurt or used)
	int				lastThink;
	int				nextTargetPick;
	int				targetNum;		// ENTITYNUM_NONE: none
	int				nextWhip;
	int				nextBreath;
	qboolean		whipHitDone;
	int				nextBreathTick;
	vec3_t			breathAim;
	float			yaw;
	float			baseZ;			// the ground it was placed on (ground following stays near it)
	gentity_t		*pathCorner;	// walking a path_corner chain while it has no target
	int				lastHealth;
	int				dmgWindowStart;
	int				dmgAccum;
	qboolean		enraged;
	int				lastShove[MAX_CLIENTS];
} kaijuUnit_t;

static kaijuUnit_t g_kaijuUnits[MAX_KAIJU_UNITS];

static gentity_t *G_KaijuGetEnt( const kaijuUnit_t *u ) {
	gentity_t *e;
	if ( !u || !u->active || u->entNum < 0 || u->entNum >= MAX_GENTITIES ) {
		return NULL;
	}
	e = &g_entities[u->entNum];
	if ( !e->inuse || e->s.weapon != KAIJU_ENTITY_WEAPON_TAG ) {
		return NULL;
	}
	return e;
}

static void G_KaijuClearTailBlockers( kaijuUnit_t *u ) {
	int i;
	for ( i = 0; i < MAX_TAIL_BLOCKERS; i++ ) {
		int num = u->tailBlockNums[i];
		if ( num > 0 && num < MAX_GENTITIES && g_entities[num].inuse &&
			g_entities[num].s.weapon == KAIJU_TAIL_BLOCK_TAG ) {
			G_FreeEntity( &g_entities[num] );
		}
		u->tailBlockNums[i] = -1;
	}
}

static void G_KaijuSpawnTailBlockers( kaijuUnit_t *u, const vec3_t origin, float yaw ) {
	// Place 3 invisible solid collision volumes along Gojira's curled street-blocking tail
	// (curving back-and-right in world space from Gojira's base!) so players on foot cannot walk past it.
	static const float offFwd[MAX_TAIL_BLOCKERS]   = { -24.0f, -44.0f, -54.0f };
	static const float offRight[MAX_TAIL_BLOCKERS] = { -14.0f, -42.0f, -74.0f };
	static const float halfW[MAX_TAIL_BLOCKERS]    = {   4.2f,   3.4f,   2.6f };
	static const float height[MAX_TAIL_BLOCKERS]   = {   6.5f,   4.5f,   3.2f };
	vec3_t ang, fwd, right;
	int i;

	G_KaijuClearTailBlockers( u );
	VectorSet( ang, 0.0f, yaw, 0.0f );
	AngleVectors( ang, fwd, right, NULL );

	for ( i = 0; i < MAX_TAIL_BLOCKERS; i++ ) {
		gentity_t *b = G_Spawn();
		vec3_t pos;
		if ( !b ) {
			continue;
		}
		VectorCopy( origin, pos );
		VectorMA( pos, offFwd[i] * u->scale, fwd, pos );
		VectorMA( pos, offRight[i] * u->scale, right, pos );

		b->classname = "kaiju_tail_blocker";
		b->s.eType = ET_GENERAL;
		b->s.weapon = KAIJU_TAIL_BLOCK_TAG;
		b->s.eFlags = EF_NODRAW;
		b->s.otherEntityNum = u->entNum;
		b->r.contents = CONTENTS_SOLID | CONTENTS_BODY;
		b->clipmask = MASK_SOLID;
		VectorSet( b->r.mins, -halfW[i] * u->scale, -halfW[i] * u->scale, 0.0f );
		VectorSet( b->r.maxs,  halfW[i] * u->scale,  halfW[i] * u->scale, height[i] * u->scale );
		G_SetOrigin( b, pos );
		trap->LinkEntity( (sharedEntity_t *)b );
		u->tailBlockNums[i] = b->s.number;
	}
}

static void G_KaijuSync( kaijuUnit_t *u ) {
	gentity_t *e = G_KaijuGetEnt( u );
	if ( !e ) {
		return;
	}
	e->s.modelindex2 = (int)u->species;
	e->s.iModelScale = KAIJU_SCALE_ENCODE( u->scale );
	e->s.generic1 = u->flags;
	e->s.frame = u->clip;
	trap->LinkEntity( (sharedEntity_t *)e );
}

static void G_KaijuStartAction( kaijuUnit_t *u, gentity_t *k, int clip, int durationMs ) {
	if ( g_kaijuDebug.integer ) {
		Com_Printf( "kaiju %i: clip %i for %i ms at %i (health %i/%i, target %i)\n", k->s.number, clip, durationMs,
			level.time, k->health, k->maxHealth, u->targetNum );
	}
	u->clip = clip;
	u->actionEndTime = level.time + durationMs;
	k->s.time2 = level.time;	// cgame restarts the clip on a new action time
	G_KaijuSync( u );
}

static kaijuUnit_t *G_KaijuUnitForEnt( const gentity_t *k ) {
	int i;
	if ( !k ) {
		return NULL;
	}
	for ( i = 0; i < MAX_KAIJU_UNITS; i++ ) {
		if ( g_kaijuUnits[i].active && g_kaijuUnits[i].entNum == k->s.number ) {
			return &g_kaijuUnits[i];
		}
	}
	return NULL;
}

extern qboolean G_EvaIsPiloting( const gentity_t *ent );
extern float G_EvaGetScale( const gentity_t *ent );

// the breath's muzzle (Gojira's mouth, Kiryu's chest cannon), from the clips' geometry
static void G_KaijuMuzzle( const kaijuUnit_t *u, const gentity_t *k, vec3_t out ) {
	vec3_t fwd, ang;
	VectorSet( ang, 0.0f, u->yaw, 0.0f );
	AngleVectors( ang, fwd, NULL, NULL );
	VectorCopy( k->r.currentOrigin, out );
	if ( u->species == KAIJU_SPECIES_KIRYU ) {
		VectorMA( out, 10.0f * u->scale, fwd, out );
		out[2] += 38.0f * u->scale;
	} else {
		VectorMA( out, 16.0f * u->scale, fwd, out );
		out[2] += 54.0f * u->scale;
	}
}

static void G_KaijuTargetPoint( const gentity_t *t, vec3_t out ) {
	VectorCopy( t->r.currentOrigin, out );
	if ( t->client && G_EvaIsPiloting( t ) ) {
		out[2] += 30.0f * G_EvaGetScale( t );	// the EVA's chest, not the hidden pilot's
	} else {
		out[2] += 24.0f;
	}
}

static qboolean G_KaijuValidTarget( const gentity_t *t ) {
	return ( t && t->inuse && t->client && t->health > 0 && t->client->sess.sessionTeam != TEAM_SPECTATOR &&
		!( t->flags & FL_NOTARGET ) && t->client->pers.connected == CON_CONNECTED ) ? qtrue : qfalse;
}

// the nearest player; an EVA pilot counts as much closer (the giants go for each other first)
static int G_KaijuPickTarget( const gentity_t *k, float range ) {
	int i, best = ENTITYNUM_NONE;
	float bestScore = 1e18f;
	for ( i = 0; i < level.maxclients && i < MAX_CLIENTS; i++ ) {
		gentity_t *t = &g_entities[i];
		vec3_t d;
		float dist;
		if ( !G_KaijuValidTarget( t ) ) {
			continue;
		}
		VectorSubtract( t->r.currentOrigin, k->r.currentOrigin, d );
		d[2] = 0.0f;
		dist = VectorLength( d );
		if ( dist > range ) {
			continue;
		}
		if ( G_EvaIsPiloting( t ) ) {
			dist *= 0.35f;
		}
		if ( dist < bestScore ) {
			bestScore = dist;
			best = i;
		}
	}
	return best;
}

// players the body has moved into are put back outside it with a shove (and a little damage, twice a second at
// most); a piloted EVA's hidden pilot is held outside by the EVA's own radius, so the two giants' bodies do not merge
static void G_KaijuClearBody( kaijuUnit_t *u, gentity_t *k ) {
	int i;
	float radius = 17.0f * u->scale;
	for ( i = 0; i < level.maxclients && i < MAX_CLIENTS; i++ ) {
		gentity_t *t = &g_entities[i];
		vec3_t d, to;
		trace_t tr;
		float dist, keep, top;
		qboolean pilot;
		if ( !G_KaijuValidTarget( t ) ) {
			continue;
		}
		top = k->r.currentOrigin[2] + KAIJU_BASE_HEIGHT * u->scale;
		if ( t->r.currentOrigin[2] > top || t->r.currentOrigin[2] + t->r.maxs[2] < k->r.currentOrigin[2] - 64.0f ) {
			continue;
		}
		pilot = G_EvaIsPiloting( t );
		keep = radius + 20.0f;
		if ( pilot && g_evaGiantMove.integer ) {
			keep = radius + g_evaBodyRadius.value * G_EvaGetScale( t );
		}
		VectorSubtract( t->r.currentOrigin, k->r.currentOrigin, d );
		d[2] = 0.0f;
		dist = VectorNormalize( d );
		if ( dist >= keep ) {
			continue;
		}
		if ( dist < 1.0f ) {
			vec3_t ang;
			VectorSet( ang, 0.0f, u->yaw, 0.0f );
			AngleVectors( ang, d, NULL, NULL );
		}
		VectorMA( k->r.currentOrigin, keep, d, to );
		to[2] = t->r.currentOrigin[2];
		trap->Trace( &tr, to, t->r.mins, t->r.maxs, to, t->s.number, t->clipmask, qfalse, 0, 0 );
		if ( !tr.startsolid && !tr.allsolid ) {
			VectorCopy( to, t->client->ps.origin );
			G_SetOrigin( t, to );
			trap->LinkEntity( (sharedEntity_t *)t );
		}
		if ( DotProduct( t->client->ps.velocity, d ) < 0.0f ) {	// no running back in
			float in = DotProduct( t->client->ps.velocity, d );
			VectorMA( t->client->ps.velocity, -in, d, t->client->ps.velocity );
		}
		if ( !pilot && level.time - u->lastShove[i] > 500 ) {
			u->lastShove[i] = level.time;
			VectorMA( t->client->ps.velocity, 420.0f, d, t->client->ps.velocity );
			t->client->ps.velocity[2] += 260.0f;
			G_Damage( t, k, k, d, t->r.currentOrigin, 10, DAMAGE_NO_KNOCKBACK, MOD_CRUSH );
		}
	}
}

static void G_KaijuWhipHit( kaijuUnit_t *u, gentity_t *k ) {
	int i;
	float reach = 70.0f * u->scale;
	for ( i = 0; i < level.maxclients && i < MAX_CLIENTS; i++ ) {
		gentity_t *t = &g_entities[i];
		vec3_t d;
		float dist;
		qboolean pilot;
		if ( !G_KaijuValidTarget( t ) ) {
			continue;
		}
		VectorSubtract( t->r.currentOrigin, k->r.currentOrigin, d );
		if ( d[2] > 30.0f * u->scale || d[2] < -8.0f * u->scale ) {
			continue;	// the tail sweeps low
		}
		d[2] = 0.0f;
		dist = VectorNormalize( d );
		if ( dist > reach ) {
			continue;
		}
		pilot = G_EvaIsPiloting( t );
		d[2] = 0.35f;
		VectorNormalize( d );
		G_Damage( t, k, k, d, t->r.currentOrigin, pilot ? 18 : 45, DAMAGE_NO_KNOCKBACK, MOD_CRUSH );
		if ( t->client ) {
			VectorMA( t->client->ps.velocity, pilot ? 700.0f : 950.0f, d, t->client->ps.velocity );
			t->client->ps.pm_time = 400;
			t->client->ps.pm_flags |= PMF_TIME_KNOCKBACK;
		}
	}
}

// the beam: a tenth-second damage tick along a trace from the muzzle through the aim point
static void G_KaijuBreathTick( kaijuUnit_t *u, gentity_t *k ) {
	vec3_t muzzle, dir, end;
	trace_t tr;
	float range = 260.0f * u->scale;
	G_KaijuMuzzle( u, k, muzzle );
	VectorSubtract( u->breathAim, muzzle, dir );
	if ( VectorNormalize( dir ) < 1.0f ) {
		return;
	}
	VectorMA( muzzle, range, dir, end );
	// a giant's muzzle is often inside a building's collision: the world stops the beam only once it is outside
	trap->Trace( &tr, muzzle, NULL, NULL, end, k->s.number, MASK_SHOT, qfalse, 0, 0 );
	if ( tr.startsolid || tr.allsolid ) {
		trap->Trace( &tr, muzzle, NULL, NULL, end, k->s.number, CONTENTS_BODY, qfalse, 0, 0 );
	}
	VectorCopy( tr.endpos, k->s.origin2 );

	// Check 3D giant-EVA torso intersection against Gojira's Atomic Breath so it slams squarely into EVA's chest!
	// (Skip crimson damage flash on Kiryu's icy Absolute Zero beam so Blade Mode opens pure razor-sharp midnight-teal!)
	if ( u->species == KAIJU_SPECIES_GOJIRA ) {
		extern qboolean G_EvaIsPiloting( const gentity_t *ent );
		extern float G_EvaGetScale( const gentity_t *ent );
		extern void G_Eva_OnBeamHit( gentity_t *pilot, const vec3_t beamDir, float pushSpeed );
		int c;
		for ( c = 0; c < level.maxclients && c < MAX_CLIENTS; c++ ) {
			gentity_t *pl = &g_entities[c];
			vec3_t chest, toChest, closest;
			float evaScale, proj, dist;
			if ( !pl->inuse || !pl->client || pl->health <= 0 || !G_EvaIsPiloting( pl ) ) {
				continue;
			}
			evaScale = G_EvaGetScale( pl );
			VectorCopy( pl->r.currentOrigin, chest );
			chest[2] += DEFAULT_MINS_2 + 32.0f * evaScale;
			VectorSubtract( chest, muzzle, toChest );
			proj = DotProduct( toChest, dir );
			if ( proj < 0.0f || proj > range ) {
				continue;
			}
			VectorMA( muzzle, proj, dir, closest );
			dist = Distance( chest, closest );
			if ( dist <= 42.0f * evaScale ) {
				// Splash beam impact cleanly onto EVA's chest armor & trigger crimson flash + camera jolt + braced stagger!
				VectorMA( muzzle, Q_max( 100.0f, proj - 12.0f * evaScale ), dir, k->s.origin2 );
				G_Eva_OnBeamHit( pl, dir, 340.0f );
			}
		}
	}

	if ( g_kaijuDebug.integer > 1 ) {
		Com_Printf( "kaiju %i: breath at %i hits %i at %.0f %.0f %.0f (%.0f u)\n", k->s.number, level.time, tr.entityNum,
			tr.endpos[0], tr.endpos[1], tr.endpos[2], Distance( muzzle, tr.endpos ) );
	}
	if ( tr.entityNum < ENTITYNUM_WORLD ) {
		gentity_t *hit = &g_entities[tr.entityNum];
		if ( hit->takedamage && hit != k ) {
			int dmg = ( hit->client && G_EvaIsPiloting( hit ) ) ? 4 : 14;
			if ( u->enraged ) {
				dmg += dmg / 3;
			}
			G_Damage( hit, k, k, dir, tr.endpos, dmg, DAMAGE_NO_KNOCKBACK, MOD_TARGET_LASER );
		}
	}
	G_RadiusDamage( tr.endpos, k, u->enraged ? 22.0f : 16.0f, 3.0f * u->scale, k, NULL, MOD_TARGET_LASER );
}

// a giant settles onto new ground over about a second instead of snapping, and only within a few of its own
// ankle heights of the ground it was placed on: it wades through roofs, bridges and walkways it is taller than
static void G_KaijuGroundFollow( const kaijuUnit_t *u, const gentity_t *k, vec3_t org, float dt ) {
	vec3_t from, to;
	trace_t tr;
	float lo = u->baseZ - 20.0f * u->scale, hi = u->baseZ + 6.0f * u->scale;
	VectorCopy( org, from );
	from[2] = hi;
	VectorCopy( org, to );
	to[2] = lo;
	trap->Trace( &tr, from, NULL, NULL, to, k->s.number, MASK_SOLID, qfalse, 0, 0 );
	if ( !tr.startsolid && tr.fraction < 1.0f ) {
		float maxStep = 300.0f * dt;
		org[2] += Com_Clamp( -maxStep, maxStep, tr.endpos[2] - org[2] );
	}
}

static void G_KaijuSetMotion( gentity_t *k, const vec3_t org, const vec3_t vel, float yaw ) {
	vec3_t ang;
	VectorCopy( org, k->r.currentOrigin );
	VectorCopy( org, k->s.origin );
	VectorCopy( org, k->s.pos.trBase );
	k->s.pos.trTime = level.time;
	if ( VectorLengthSquared( vel ) > 0.01f ) {
		k->s.pos.trType = TR_LINEAR;
		VectorCopy( vel, k->s.pos.trDelta );
	} else {
		k->s.pos.trType = TR_STATIONARY;
		VectorClear( k->s.pos.trDelta );
	}
	VectorSet( ang, 0.0f, yaw, 0.0f );
	VectorCopy( ang, k->r.currentAngles );
	VectorCopy( ang, k->s.angles );
	VectorCopy( ang, k->s.apos.trBase );
	k->s.apos.trType = TR_STATIONARY;
	trap->LinkEntity( (sharedEntity_t *)k );
}

static void G_KaijuWake( kaijuUnit_t *u, gentity_t *k ) {
	if ( u->awake || ( u->flags & ( KAIJU_FLAG_DEAD | KAIJU_FLAG_IMPALED ) ) ) {
		return;
	}
	u->awake = qtrue;
	u->flags &= ~( KAIJU_FLAG_BLOCKING | KAIJU_FLAG_TAIL_ONLY );
	G_KaijuClearTailBlockers( u );
	u->flags |= KAIJU_FLAG_ROARING;
	G_KaijuStartAction( u, k, KAIJU_CLIP_ROAR, KAIJU_ROAR_MS );
	u->nextWhip = level.time + KAIJU_ROAR_MS;
	u->nextBreath = level.time + KAIJU_ROAR_MS + 900;
}

void G_Kaiju_OnBloodHit( gentity_t *k, const vec3_t dir ) {
	kaijuUnit_t *u = G_KaijuUnitForEnt( k );
	vec3_t a;
	if ( !u || u->species != KAIJU_SPECIES_GOJIRA ) {
		return;
	}
	k->s.angles2[0] = (float)level.time;
	k->s.angles2[1] = 1.0f;
	if ( dir && VectorLengthSquared( dir ) > 0.001f ) {
		vectoangles( dir, a );
		k->s.angles2[2] = a[YAW];
	} else {
		k->s.angles2[2] = u->yaw;
	}
	G_KaijuSync( u );
}

static void G_KaijuFightThink( kaijuUnit_t *u, gentity_t *k ) {
	float dt = (float)( level.time - u->lastThink ) * 0.001f;
	vec3_t org, vel;
	gentity_t *t = NULL;
	float speed = KAIJU_WALK_SPEED_PER_SCALE * u->scale;
	float turnRate = u->enraged ? 34.0f : 24.0f;
	qboolean walking = qfalse;

	u->lastThink = level.time;
	if ( dt <= 0.0f ) {
		return;
	}
	if ( dt > 0.2f ) {
		dt = 0.2f;
	}
	VectorCopy( k->r.currentOrigin, org );
	VectorClear( vel );

	// hurt: a stagger when hit hard in a short window; below half health the enraged phase (faster turns and attacks)
	if ( k->health < u->lastHealth ) {
		if ( u->species == KAIJU_SPECIES_GOJIRA && ( u->lastHealth - k->health ) >= 20 ) {
			vec3_t backDir, ang;
			VectorSet( ang, 0.0f, u->yaw + 180.0f, 0.0f );
			AngleVectors( ang, backDir, NULL, NULL );
			G_Kaiju_OnBloodHit( k, backDir );
		}
		if ( !u->awake ) {
			G_KaijuWake( u, k );
		}
		if ( level.time - u->dmgWindowStart > 1500 ) {
			u->dmgWindowStart = level.time;
			u->dmgAccum = 0;
		}
		u->dmgAccum += u->lastHealth - k->health;
		if ( u->dmgAccum > k->maxHealth / 16 && u->clip != KAIJU_CLIP_BREATH && u->clip != KAIJU_CLIP_STAGGER ) {
			u->dmgAccum = 0;
			u->flags &= ~( KAIJU_FLAG_ROARING | KAIJU_FLAG_BREATH );
			G_KaijuStartAction( u, k, KAIJU_CLIP_STAGGER, KAIJU_STAGGER_MS );
		}
	}
	u->lastHealth = k->health;
	if ( !u->enraged && u->awake && k->health * 2 < k->maxHealth && u->clip != KAIJU_CLIP_STAGGER ) {
		u->enraged = qtrue;
		u->flags &= ~KAIJU_FLAG_BREATH;
		u->flags |= KAIJU_FLAG_ROARING;
		G_KaijuStartAction( u, k, KAIJU_CLIP_ROAR, KAIJU_ROAR_MS );
	}

	if ( !u->awake ) {
		if ( u->actionEndTime > 0 && level.time >= u->actionEndTime ) {	// a target_kaiju roar or whip while asleep
			u->actionEndTime = 0;
			u->flags &= ~( KAIJU_FLAG_ROARING | KAIJU_FLAG_BREATH );
			u->clip = ( u->flags & KAIJU_FLAG_BLOCKING ) ? KAIJU_CLIP_TAIL_BLOCK : KAIJU_CLIP_IDLE;
			G_KaijuSync( u );
		} else if ( u->clip == KAIJU_CLIP_TAIL_WHIP && !u->whipHitDone && level.time - k->s.time2 >= 420 ) {
			u->whipHitDone = qtrue;
			G_KaijuWhipHit( u, k );
		}
		if ( u->wakeRange > 0.0f && G_KaijuPickTarget( k, u->wakeRange ) != ENTITYNUM_NONE ) {
			u->actionEndTime = 0;
			G_KaijuWake( u, k );
		}
		return;
	}

	if ( u->targetNum != ENTITYNUM_NONE ) {
		t = &g_entities[u->targetNum];
		if ( !G_KaijuValidTarget( t ) ) {
			t = NULL;
			u->targetNum = ENTITYNUM_NONE;
		}
	}
	if ( level.time >= u->nextTargetPick ) {
		u->nextTargetPick = level.time + 500;
		u->targetNum = G_KaijuPickTarget( k, g_kaijuAggroRange.value );
		t = ( u->targetNum != ENTITYNUM_NONE ) ? &g_entities[u->targetNum] : NULL;
	}

	// Smoothly emerge upward if woken while submerged in deep/shallow bay water
	// Stop shin-deep (-340 u) so 100m Gojira stands realistically planted in Beauclair bay water!
	if ( org[2] < -340.0f ) {
		org[2] += 3200.0f * dt;
		if ( org[2] > -340.0f ) {
			org[2] = -340.0f;
		}
		u->baseZ = org[2];
	}

	// an action in progress: the whip lands mid-sweep; the beam fires in its window and walks toward the target
	if ( u->actionEndTime > 0 && level.time < u->actionEndTime ) {
		int elapsed = level.time - k->s.time2;
		if ( u->clip == KAIJU_CLIP_TAIL_WHIP && !u->whipHitDone && elapsed >= 420 ) {
			u->whipHitDone = qtrue;
			G_KaijuWhipHit( u, k );
		} else if ( u->clip == KAIJU_CLIP_BREATH ) {
			if ( elapsed >= KAIJU_BREATH_FIRE_START_MS && elapsed < KAIJU_BREATH_FIRE_END_MS ) {
				if ( t ) {	// slowly enough to outrun on foot
					vec3_t want, d;
					float len, step = 900.0f * dt;
					G_KaijuTargetPoint( t, want );
					VectorSubtract( want, u->breathAim, d );
					len = VectorNormalize( d );
					VectorMA( u->breathAim, Q_min( len, step ), d, u->breathAim );
				}
				if ( !( u->flags & KAIJU_FLAG_BREATH ) ) {
					u->flags |= KAIJU_FLAG_BREATH;
					u->nextBreathTick = level.time;
				}
				if ( level.time >= u->nextBreathTick ) {
					u->nextBreathTick = level.time + 100;
					G_KaijuBreathTick( u, k );
				}
				k->s.generic1 = u->flags;
			} else if ( u->flags & KAIJU_FLAG_BREATH ) {
				u->flags &= ~KAIJU_FLAG_BREATH;
				k->s.generic1 = u->flags;
			}
		}
		G_KaijuSetMotion( k, org, vel, u->yaw );
		G_KaijuClearBody( u, k );
		return;
	}
	if ( u->actionEndTime ) {
		u->actionEndTime = 0;
		u->flags &= ~( KAIJU_FLAG_BREATH | KAIJU_FLAG_ROARING );
		u->clip = -1;	// re-sent below
	}

	{
		vec3_t goal;
		qboolean haveGoal = qfalse;
		float stopDist = 0.0f;
		if ( t ) {
			VectorCopy( t->r.currentOrigin, goal );
			haveGoal = qtrue;
			stopDist = 23.0f * u->scale + ( G_EvaIsPiloting( t ) ? g_evaBodyRadius.value * G_EvaGetScale( t ) : 0.0f );
		} else if ( u->pathCorner ) {
			VectorCopy( u->pathCorner->s.origin, goal );
			haveGoal = qtrue;
		}
		if ( haveGoal ) {
			vec3_t d;
			float dist, diff;
			VectorSubtract( goal, org, d );
			d[2] = 0.0f;
			dist = VectorLength( d );
			diff = AngleNormalize180( vectoyaw( d ) - u->yaw );
			u->yaw = AngleNormalize360( u->yaw + Com_Clamp( -turnRate * dt, turnRate * dt, diff ) );

			if ( t ) {
				if ( dist < 62.0f * u->scale && level.time >= u->nextWhip ) {
					u->whipHitDone = qfalse;
					u->nextWhip = level.time + ( u->enraged ? 3200 : 4800 );
					G_KaijuStartAction( u, k, KAIJU_CLIP_TAIL_WHIP, KAIJU_WHIP_MS );
					G_KaijuSetMotion( k, org, vel, u->yaw );
					return;
				}
				if ( dist > 18.0f * u->scale && dist < 260.0f * u->scale && fabsf( diff ) < 24.0f && level.time >= u->nextBreath ) {
					vec3_t muzzle, aim;
					trace_t tr;
					G_KaijuMuzzle( u, k, muzzle );
					G_KaijuTargetPoint( t, aim );
					trap->Trace( &tr, muzzle, NULL, NULL, aim, k->s.number, MASK_SOLID, qfalse, 0, 0 );
					if ( tr.fraction > 0.97f || tr.entityNum == t->s.number ) {
						// the beam lands short of the target and walks onto it
						vec3_t m;
						VectorSubtract( aim, muzzle, m );
						VectorMA( muzzle, 0.6f, m, u->breathAim );
						u->breathAim[2] = aim[2] - 8.0f * u->scale;
						u->nextBreath = level.time + ( u->enraged ? 7000 : 10000 );
						G_KaijuStartAction( u, k, KAIJU_CLIP_BREATH, KAIJU_BREATH_MS );
						G_KaijuSetMotion( k, org, vel, u->yaw );
						return;
					}
				}
			}
			if ( dist > stopDist + 32.0f && fabsf( diff ) < 50.0f ) {
				vec3_t ang, fwd;
				VectorSet( ang, 0.0f, u->yaw, 0.0f );
				AngleVectors( ang, fwd, NULL, NULL );
				VectorScale( fwd, speed * ( u->enraged ? 1.2f : 1.0f ), vel );
				VectorMA( org, dt, vel, org );
				G_KaijuGroundFollow( u, k, org, dt );
				walking = qtrue;
			}
			if ( !t && u->pathCorner && dist < 24.0f * u->scale ) {
				u->pathCorner = u->pathCorner->target ? G_Find( NULL, FOFS( targetname ), u->pathCorner->target ) : NULL;
			}
		}
	}

	if ( u->clip != ( walking ? KAIJU_CLIP_WALK : KAIJU_CLIP_IDLE ) ) {
		if ( g_kaijuDebug.integer ) {
			Com_Printf( "kaiju %i: %s at %i, origin %.0f %.0f %.0f yaw %.0f\n", k->s.number, walking ? "walks" : "stands",
				level.time, org[0], org[1], org[2], u->yaw );
		}
		u->clip = walking ? KAIJU_CLIP_WALK : KAIJU_CLIP_IDLE;
		G_KaijuSync( u );
	}
	G_KaijuSetMotion( k, org, vel, u->yaw );
	G_KaijuClearBody( u, k );
}

void G_Kaiju_InitGame( void ) {
	int i, j;
	memset( g_kaijuUnits, 0, sizeof( g_kaijuUnits ) );
	for ( i = 0; i < MAX_KAIJU_UNITS; i++ ) {
		g_kaijuUnits[i].entNum = -1;
		for ( j = 0; j < MAX_TAIL_BLOCKERS; j++ ) {
			g_kaijuUnits[i].tailBlockNums[j] = -1;
		}
	}
}

void G_Kaiju_Shutdown( void ) {
	int i;
	for ( i = 0; i < MAX_KAIJU_UNITS; i++ ) {
		if ( g_kaijuUnits[i].active ) {
			gentity_t *e = G_KaijuGetEnt( &g_kaijuUnits[i] );
			G_KaijuClearTailBlockers( &g_kaijuUnits[i] );
			if ( e ) {
				G_FreeEntity( e );
			}
		}
	}
	G_Kaiju_InitGame();
}

void G_Kaiju_RunFrame( void ) {
	int i;
	for ( i = 0; i < MAX_KAIJU_UNITS; i++ ) {
		kaijuUnit_t *u = &g_kaijuUnits[i];
		gentity_t *e;
		if ( !u->active ) {
			continue;
		}
		e = G_KaijuGetEnt( u );
		if ( !e ) {
			G_KaijuClearTailBlockers( u );
			u->active = qfalse;
			u->entNum = -1;
			continue;
		}
		if ( u->fight && !( u->flags & ( KAIJU_FLAG_DEAD | KAIJU_FLAG_IMPALED ) ) && e->takedamage ) {
			G_KaijuFightThink( u, e );
			continue;
		}
		if ( u->actionEndTime > 0 && level.time >= u->actionEndTime ) {
			u->actionEndTime = 0;
			u->flags &= ~KAIJU_FLAG_ROARING;
			if ( !( u->flags & ( KAIJU_FLAG_DEAD | KAIJU_FLAG_IMPALED ) ) ) {
				u->clip = ( u->flags & KAIJU_FLAG_BLOCKING ) ? KAIJU_CLIP_TAIL_BLOCK : KAIJU_CLIP_IDLE;
				G_KaijuSync( u );
			}
		}
	}
}

qboolean G_Kaiju_IsKaijuEnt( const gentity_t *ent ) {
	return ( ent && ent->inuse && ent->s.eType == ET_GENERAL && ent->s.weapon == KAIJU_ENTITY_WEAPON_TAG ) ? qtrue : qfalse;
}

float G_Kaiju_GetScale( const gentity_t *ent ) {
	if ( !G_Kaiju_IsKaijuEnt( ent ) ) {
		return 1.0f;
	}
	return KAIJU_SCALE_DECODE( ent->s.iModelScale );
}

void G_Kaiju_OnSliced( gentity_t *ent ) {
	int i;
	if ( !G_Kaiju_IsKaijuEnt( ent ) ) {
		return;
	}
	for ( i = 0; i < MAX_KAIJU_UNITS; i++ ) {
		if ( g_kaijuUnits[i].active && g_kaijuUnits[i].entNum == ent->s.number ) {
			g_kaijuUnits[i].flags |= KAIJU_FLAG_DEAD;
			g_kaijuUnits[i].flags &= ~( KAIJU_FLAG_ROARING | KAIJU_FLAG_BLOCKING );
			g_kaijuUnits[i].clip = KAIJU_CLIP_DEAD;
			G_KaijuClearTailBlockers( &g_kaijuUnits[i] );
			break;
		}
	}
	ent->health = 0;
	ent->takedamage = qfalse;
	ent->r.contents = 0;
	ent->s.eFlags |= EF_NODRAW;
	ent->s.pos.trType = TR_STATIONARY;
	VectorClear( ent->s.pos.trDelta );
	VectorCopy( ent->r.currentOrigin, ent->s.pos.trBase );
	trap->LinkEntity( (sharedEntity_t *)ent );
	G_UseTargets( ent, ent );	// misc_kaiju "target"
}

// Killed by ordinary damage (G_Damage calls die unconditionally): collapse in place, still drawn,
// no longer solid or damageable. Blade Mode slices go through G_Kaiju_OnSliced instead.
static void G_KaijuDie( gentity_t *self, gentity_t *inflictor, gentity_t *attacker, int damage, int meansOfDeath ) {
	int i;
	(void)inflictor; (void)attacker; (void)damage; (void)meansOfDeath;
	for ( i = 0; i < MAX_KAIJU_UNITS; i++ ) {
		kaijuUnit_t *u = &g_kaijuUnits[i];
		if ( u->active && u->entNum == self->s.number ) {
			u->flags |= KAIJU_FLAG_DEAD;
			u->flags &= ~( KAIJU_FLAG_ROARING | KAIJU_FLAG_BLOCKING );
			u->clip = KAIJU_CLIP_DEAD;
			u->actionEndTime = 0;
			self->s.time2 = level.time;
			G_KaijuClearTailBlockers( u );
			G_KaijuSync( u );
			break;
		}
	}
	self->takedamage = qfalse;
	self->r.contents = 0;
	self->s.pos.trType = TR_STATIONARY;	// a fighting Kaiju falls where it stood
	VectorClear( self->s.pos.trDelta );
	VectorCopy( self->r.currentOrigin, self->s.pos.trBase );
	trap->LinkEntity( (sharedEntity_t *)self );
	if ( g_kaijuDebug.integer ) {
		Com_Printf( "kaiju %i: dies at %i, firing \"%s\"\n", self->s.number, level.time, self->target ? self->target : "" );
	}
	G_UseTargets( self, attacker );	// misc_kaiju "target": the level moves on
}

typedef struct kaijuSpawnParams_s {
	vec3_t			origin;
	float			yaw;
	kaijuSpecies_t	species;
	float			scale;
	qboolean		block;
	qboolean		tailOnly;
	qboolean		impaled;
	qboolean		fight;
	float			wakeRange;
	int				health;
} kaijuSpawnParams_t;

// the one place a Kaiju is made: the kaiju/mecha commands and misc_kaiju
static gentity_t *G_KaijuCreate( const kaijuSpawnParams_t *sp ) {
	kaijuUnit_t *u = NULL;
	gentity_t *k;
	vec3_t ang;
	float scale = sp->scale;
	int i;

	if ( scale < 1.0f ) scale = ( sp->species == KAIJU_SPECIES_KIRYU ) ? KAIJU_KIRYU_CANON_SCALE : KAIJU_GOJIRA_CANON_SCALE;
	if ( scale > 80.0f ) scale = 80.0f;

	for ( i = 0; i < MAX_KAIJU_UNITS; i++ ) {
		if ( !g_kaijuUnits[i].active ) {
			u = &g_kaijuUnits[i];
			break;
		}
	}
	if ( !u ) {
		// full: reuse a dead (killed or sliced) unit before evicting a live one
		for ( i = 0; i < MAX_KAIJU_UNITS; i++ ) {
			if ( g_kaijuUnits[i].flags & KAIJU_FLAG_DEAD ) {
				u = &g_kaijuUnits[i];
				break;
			}
		}
	}
	if ( !u ) {
		u = &g_kaijuUnits[0];
	}
	if ( u->active ) {
		gentity_t *old = G_KaijuGetEnt( u );
		G_KaijuClearTailBlockers( u );
		if ( old ) {
			G_FreeEntity( old );
		}
	}

	k = G_Spawn();
	if ( !k ) {
		return NULL;
	}
	VectorSet( ang, 0.0f, sp->yaw, 0.0f );
	k->classname = ( sp->species == KAIJU_SPECIES_KIRYU ) ? "kaiju_kiryu" : "kaiju_gojira";
	k->s.eType = ET_GENERAL;
	k->s.weapon = KAIJU_ENTITY_WEAPON_TAG;
	k->s.time = level.time;
	k->s.time2 = 0;
	k->r.svFlags = SVF_BROADCAST;
	k->r.contents = sp->impaled ? 0 : CONTENTS_BODY;
	k->clipmask = MASK_SOLID;
	k->takedamage = sp->impaled ? qfalse : qtrue;
	k->health = ( sp->health > 0 ) ? sp->health : ( ( g_kaijuHealth.integer > 0 ) ? g_kaijuHealth.integer : 2500 );
	k->maxHealth = k->health;
	k->die = G_KaijuDie;

	// Giant Kaiju torso bounding box (height = 64 * scale, width = 34 * scale)
	VectorSet( k->r.mins, -17.0f * scale, -17.0f * scale, 0.0f );
	VectorSet( k->r.maxs,  17.0f * scale,  17.0f * scale, KAIJU_BASE_HEIGHT * scale );

	G_SetOrigin( k, (float *)sp->origin );
	G_SetAngles( k, ang );
	VectorCopy( ang, k->s.angles );
	VectorCopy( ang, k->s.apos.trBase );

	memset( u, 0, sizeof( *u ) );
	for ( i = 0; i < MAX_TAIL_BLOCKERS; i++ ) {
		u->tailBlockNums[i] = -1;
	}
	u->active = qtrue;
	u->entNum = k->s.number;
	u->species = sp->species;
	u->scale = scale;
	u->flags = sp->impaled ? KAIJU_FLAG_IMPALED :
		( sp->tailOnly ? ( KAIJU_FLAG_BLOCKING | KAIJU_FLAG_TAIL_ONLY ) :
		( sp->block ? KAIJU_FLAG_BLOCKING : 0 ) );
	u->clip = sp->impaled ? KAIJU_CLIP_IMPALED : ( ( sp->block || sp->tailOnly ) ? KAIJU_CLIP_TAIL_BLOCK : KAIJU_CLIP_IDLE );
	u->actionEndTime = 0;
	u->fight = ( sp->fight && !sp->impaled ) ? qtrue : qfalse;
	u->wakeRange = sp->wakeRange;
	u->awake = qfalse;
	u->targetNum = ENTITYNUM_NONE;
	u->yaw = AngleNormalize360( sp->yaw );
	u->baseZ = sp->origin[2];
	u->lastThink = level.time;
	u->lastHealth = k->health;
	G_KaijuSync( u );

	if ( sp->block && !sp->impaled ) {
		G_KaijuSpawnTailBlockers( u, sp->origin, ang[YAW] );
	}
	if ( u->fight && u->wakeRange <= 0.0f ) {
		G_KaijuWake( u, k );
	}
	return k;
}

static void G_KaijuSpawnInternal( gentity_t *ent, kaijuSpecies_t defaultSpecies ) {
	kaijuSpawnParams_t sp;
	gentity_t *k;
	vec3_t fwd, traceEnd, ang;
	trace_t tr;
	qboolean explicitScale = qfalse;
	qboolean exactPos = qfalse;
	int i, argCount;

	if ( !ent || !ent->client ) {
		return;
	}
	memset( &sp, 0, sizeof( sp ) );
	sp.species = defaultSpecies;
	sp.scale = ( defaultSpecies == KAIJU_SPECIES_KIRYU ) ? KAIJU_KIRYU_CANON_SCALE : g_kaijuScale.value;

	argCount = trap->Argc();
	for ( i = 1; i < argCount; i++ ) {
		char tok[32];
		trap->Argv( i, tok, sizeof( tok ) );
		if ( !Q_stricmp( tok, "at" ) && i + 4 < argCount ) {
			char sx[32], sy[32], sz[32], syaw[32];
			trap->Argv( i + 1, sx, sizeof( sx ) );
			trap->Argv( i + 2, sy, sizeof( sy ) );
			trap->Argv( i + 3, sz, sizeof( sz ) );
			trap->Argv( i + 4, syaw, sizeof( syaw ) );
			VectorSet( sp.origin, (float)atof( sx ), (float)atof( sy ), (float)atof( sz ) );
			sp.yaw = (float)atof( syaw );
			exactPos = qtrue;
			i += 4;
		} else if ( !Q_stricmp( tok, "kiryu" ) || !Q_stricmp( tok, "mecha" ) || !Q_stricmp( tok, "mechagodzilla" ) ) {
			sp.species = KAIJU_SPECIES_KIRYU;
			if ( !explicitScale ) {
				sp.scale = KAIJU_KIRYU_CANON_SCALE;
			}
		} else if ( !Q_stricmp( tok, "gojira" ) || !Q_stricmp( tok, "godzilla" ) ) {
			sp.species = KAIJU_SPECIES_GOJIRA;
			if ( !explicitScale ) {
				sp.scale = g_kaijuScale.value;
			}
		} else if ( !Q_stricmp( tok, "block" ) ) {
			sp.block = qtrue;
		} else if ( !Q_stricmp( tok, "tailonly" ) ) {
			sp.block = qtrue;
			sp.tailOnly = qtrue;
		} else if ( !Q_stricmp( tok, "impaled" ) ) {
			sp.impaled = qtrue;
		} else if ( !Q_stricmp( tok, "idle" ) ) {
			sp.block = qfalse;
		} else if ( !Q_stricmp( tok, "fight" ) ) {
			sp.fight = qtrue;	// the fight loop; without it a commanded Kaiju stays a set piece
		} else {
			float v = (float)atof( tok );
			if ( v >= 1.0f && v <= 80.0f ) {
				sp.scale = v;
				explicitScale = qtrue;
			}
		}
	}

	if ( !exactPos ) {
		float distFwd = Q_min( 44.0f * sp.scale, 2200.0f );
		VectorSet( ang, 0.0f, ent->client->ps.viewangles[YAW], 0.0f );
		AngleVectors( ang, fwd, NULL, NULL );
		VectorMA( ent->r.currentOrigin, distFwd, fwd, sp.origin );
		sp.origin[2] += 120.0f;
		VectorCopy( sp.origin, traceEnd );
		traceEnd[2] -= 600.0f;
		trap->Trace( &tr, sp.origin, NULL, NULL, traceEnd, ent->s.number, MASK_SOLID, qfalse, 0, 0 );
		if ( tr.fraction < 1.0f && !tr.startsolid ) {
			VectorCopy( tr.endpos, sp.origin );
		} else {
			sp.origin[2] = ent->r.currentOrigin[2] + DEFAULT_MINS_2;
		}
		sp.yaw = AngleNormalize360( ent->client->ps.viewangles[YAW] + 180.0f );
	}

	k = G_KaijuCreate( &sp );
	if ( !k ) {
		return;
	}
	trap->SendServerCommand( ent - g_entities,
		va( "print \"Spawned %s (scale %.1fx, %.0f u tall%s%s).\n\"",
			( sp.species == KAIJU_SPECIES_KIRYU ) ? "Millennium Mechagodzilla (Kiryu)" : "Heisei Gojira",
			G_Kaiju_GetScale( k ), KAIJU_BASE_HEIGHT * G_Kaiju_GetScale( k ),
			sp.impaled ? ", impaled" : ( sp.block ? ", street-blocking tail" : "" ),
			( sp.fight && !sp.impaled ) ? ", fighting" : "" ) );
}

// --- level placement: misc_kaiju spawns one, target_kaiju drives it (maps/<map>.addents places them on a built map) ---

/*QUAKED misc_kaiju (1 0 0) (-32 -32 0) (32 32 128) HIDDEN
A giant: Heisei Gojira or Millennium Mechagodzilla, made a moment after the map loads (or when used, with HIDDEN).
"species"	"gojira" (default) or "kiryu"
"scale"		model scale (default canon: 58 Gojira, 35 Kiryu)
"angle"		facing
"mode"		"idle" (default), "block" (tail across the street) or "impaled" (pinned, a set piece)
"fight"		1 (default): walks, turns, whips its tail, breathes, staggers; 0: a set piece driven by target_kaiju
"wakerange"	0 (default): awake at once; else sleeps until a player comes this close, it is hurt, or a target_kaiju wakes it
"health"	(default g_kaijuHealth)
"path"		targetname of a path_corner chain it walks while it has nobody to fight
"targetname"	for target_kaiju; "target" is fired when it dies
*/
static void G_KaijuSpawnerMake( gentity_t *self ) {
	kaijuSpawnParams_t sp;
	gentity_t *k;

	memset( &sp, 0, sizeof( sp ) );
	VectorCopy( self->s.origin, sp.origin );
	sp.yaw = self->s.angles[YAW];
	sp.scale = self->genericValue1 ? (float)self->genericValue1 * 0.1f : 0.0f;
	sp.species = (kaijuSpecies_t)self->genericValue2;
	sp.block = ( self->genericValue3 == 1 ) ? qtrue : qfalse;
	sp.impaled = ( self->genericValue3 == 2 ) ? qtrue : qfalse;
	sp.fight = self->genericValue4 ? qtrue : qfalse;
	sp.wakeRange = self->radius;
	sp.health = self->health;

	k = G_KaijuCreate( &sp );
	if ( k ) {
		kaijuUnit_t *u = G_KaijuUnitForEnt( k );
		k->targetname = self->targetname;
		k->target = self->target;
		if ( u && self->target2 ) {
			u->pathCorner = G_Find( NULL, FOFS( targetname ), self->target2 );
		}
	}
	G_FreeEntity( self );
}

static void G_KaijuSpawnerThink( gentity_t *self ) {
	G_KaijuSpawnerMake( self );
}

static void G_KaijuSpawnerUse( gentity_t *self, gentity_t *other, gentity_t *activator ) {
	(void)other; (void)activator;
	G_KaijuSpawnerMake( self );
}

void SP_misc_kaiju( gentity_t *ent ) {
	char *str;
	float f;
	int i;

	G_SpawnString( "species", "gojira", &str );
	ent->genericValue2 = ( !Q_stricmp( str, "kiryu" ) || !Q_stricmp( str, "mecha" ) || !Q_stricmp( str, "mechagodzilla" ) )
		? KAIJU_SPECIES_KIRYU : KAIJU_SPECIES_GOJIRA;
	G_SpawnFloat( "scale", "0", &f );
	ent->genericValue1 = (int)( f * 10.0f + 0.5f );
	G_SpawnString( "mode", "idle", &str );
	ent->genericValue3 = !Q_stricmp( str, "block" ) ? 1 : ( !Q_stricmp( str, "impaled" ) ? 2 : 0 );
	G_SpawnInt( "fight", "1", &i );
	ent->genericValue4 = i;
	G_SpawnFloat( "wakerange", "0", &ent->radius );
	G_SpawnInt( "health", "0", &ent->health );
	G_SpawnString( "path", "", &str );
	ent->target2 = str[0] ? G_NewString( str ) : NULL;
	G_SetOrigin( ent, ent->s.origin );

	if ( ent->spawnflags & 1 ) {
		ent->use = G_KaijuSpawnerUse;	// HIDDEN: appears when triggered
	} else {
		ent->think = G_KaijuSpawnerThink;	// after G_Kaiju_InitGame clears the unit table
		ent->nextthink = level.time + 100;
	}
}

/*QUAKED target_kaiju (1 0 0) (-8 -8 -8) (8 8 8)
Drives the misc_kaiju named by "target" (every Kaiju when it has none).
"action"	"wake" (default), "fight" (wake and start fighting), "sleep" (stop and stand), "roar", "whip", "block",
		"kill" (a scripted defeat: dies and fires its target)
*/
static void G_TargetKaijuApply( gentity_t *k, const char *action ) {
	kaijuUnit_t *u = G_KaijuUnitForEnt( k );
	if ( !u || ( u->flags & ( KAIJU_FLAG_DEAD | KAIJU_FLAG_IMPALED ) ) ) {
		return;
	}
	if ( !Q_stricmp( action, "fight" ) ) {
		u->fight = qtrue;
		G_KaijuWake( u, k );
	} else if ( !Q_stricmp( action, "sleep" ) ) {
		u->awake = qfalse;
		u->wakeRange = 0.0f;
		u->flags &= ~( KAIJU_FLAG_BREATH | KAIJU_FLAG_ROARING );
		u->actionEndTime = 0;
		u->clip = KAIJU_CLIP_IDLE;
		G_KaijuSetMotion( k, k->r.currentOrigin, vec3_origin, u->yaw );
		G_KaijuSync( u );
	} else if ( !Q_stricmp( action, "roar" ) ) {
		u->flags |= KAIJU_FLAG_ROARING;
		G_KaijuStartAction( u, k, KAIJU_CLIP_ROAR, KAIJU_ROAR_MS );
	} else if ( !Q_stricmp( action, "whip" ) ) {
		u->whipHitDone = qfalse;
		G_KaijuStartAction( u, k, KAIJU_CLIP_TAIL_WHIP, KAIJU_WHIP_MS );
	} else if ( !Q_stricmp( action, "kill" ) ) {	// a scripted defeat: dies as if killed (fires its target)
		G_Damage( k, &g_entities[ENTITYNUM_WORLD], &g_entities[ENTITYNUM_WORLD], NULL, k->r.currentOrigin,
			k->health + 1000, DAMAGE_NO_PROTECTION | DAMAGE_NO_KNOCKBACK, MOD_UNKNOWN );
	} else if ( !Q_stricmp( action, "block" ) ) {
		u->awake = qfalse;
		u->flags |= KAIJU_FLAG_BLOCKING;
		u->clip = KAIJU_CLIP_TAIL_BLOCK;
		G_KaijuSpawnTailBlockers( u, k->r.currentOrigin, u->yaw );
		G_KaijuSync( u );
	} else {	// wake
		G_KaijuWake( u, k );
	}
}

static void G_TargetKaijuUse( gentity_t *self, gentity_t *other, gentity_t *activator ) {
	int i;
	(void)other; (void)activator;
	for ( i = 0; i < MAX_KAIJU_UNITS; i++ ) {
		gentity_t *k = G_KaijuGetEnt( &g_kaijuUnits[i] );
		if ( !k ) {
			continue;
		}
		if ( self->target && self->target[0] && ( !k->targetname || Q_stricmp( k->targetname, self->target ) ) ) {
			continue;
		}
		G_TargetKaijuApply( k, self->message ? self->message : "wake" );
	}
}

void SP_target_kaiju( gentity_t *ent ) {
	char *str;
	G_SpawnString( "action", "wake", &str );
	ent->message = G_NewString( str );
	ent->use = G_TargetKaijuUse;
}

void Cmd_KaijuSpawn_f( gentity_t *ent ) {
	G_KaijuSpawnInternal( ent, KAIJU_SPECIES_GOJIRA );
}

void Cmd_MechaSpawn_f( gentity_t *ent ) {
	G_KaijuSpawnInternal( ent, KAIJU_SPECIES_KIRYU );
}

static qboolean G_KaijuMatchesSpeciesArg( const kaijuUnit_t *u ) {
	char arg[32];
	if ( trap->Argc() < 2 ) {
		return qtrue;
	}
	trap->Argv( 1, arg, sizeof( arg ) );
	if ( !Q_stricmp( arg, "gojira" ) || !Q_stricmp( arg, "godzilla" ) ) {
		return ( u->species == KAIJU_SPECIES_GOJIRA ) ? qtrue : qfalse;
	}
	if ( !Q_stricmp( arg, "kiryu" ) || !Q_stricmp( arg, "mecha" ) || !Q_stricmp( arg, "metal" ) ) {
		return ( u->species == KAIJU_SPECIES_KIRYU ) ? qtrue : qfalse;
	}
	return qtrue;
}

void Cmd_KaijuRoar_f( gentity_t *ent ) {
	int i;
	(void)ent;
	for ( i = 0; i < MAX_KAIJU_UNITS; i++ ) {
		kaijuUnit_t *u = &g_kaijuUnits[i];
		gentity_t *k = G_KaijuGetEnt( u );
		if ( !k || ( u->flags & ( KAIJU_FLAG_DEAD | KAIJU_FLAG_IMPALED ) ) || !G_KaijuMatchesSpeciesArg( u ) ) {
			continue;
		}
		u->flags |= KAIJU_FLAG_ROARING;
		u->clip = KAIJU_CLIP_ROAR;
		u->actionEndTime = level.time + 2250;
		k->s.time2 = level.time;
		G_KaijuSync( u );
	}
}

void Cmd_KaijuWhip_f( gentity_t *ent ) {
	int i;
	(void)ent;
	for ( i = 0; i < MAX_KAIJU_UNITS; i++ ) {
		kaijuUnit_t *u = &g_kaijuUnits[i];
		gentity_t *k = G_KaijuGetEnt( u );
		if ( !k || ( u->flags & ( KAIJU_FLAG_DEAD | KAIJU_FLAG_IMPALED ) ) || !G_KaijuMatchesSpeciesArg( u ) ) {
			continue;
		}
		u->whipHitDone = qfalse;
		u->clip = KAIJU_CLIP_TAIL_WHIP;
		u->actionEndTime = level.time + 1450;
		k->s.time2 = level.time;
		G_KaijuSync( u );
	}
}

void Cmd_KaijuWake_f( gentity_t *ent ) {
	int i;
	(void)ent;
	for ( i = 0; i < MAX_KAIJU_UNITS; i++ ) {
		kaijuUnit_t *u = &g_kaijuUnits[i];
		gentity_t *k = G_KaijuGetEnt( u );
		if ( !k || ( u->flags & ( KAIJU_FLAG_DEAD | KAIJU_FLAG_IMPALED ) ) || !G_KaijuMatchesSpeciesArg( u ) ) {
			continue;
		}
		u->fight = qtrue;
		u->actionEndTime = 0;
		G_KaijuWake( u, k );
	}
}

void Cmd_KaijuBreath_f( gentity_t *ent ) {
	int i;
	for ( i = 0; i < MAX_KAIJU_UNITS; i++ ) {
		kaijuUnit_t *u = &g_kaijuUnits[i];
		gentity_t *k = G_KaijuGetEnt( u );
		vec3_t muzzle, aim, d;
		if ( !k || ( u->flags & ( KAIJU_FLAG_DEAD | KAIJU_FLAG_IMPALED ) ) || !G_KaijuMatchesSpeciesArg( u ) ) {
			continue;
		}
		if ( !u->awake ) {
			u->fight = qtrue;
			u->awake = qtrue;
			u->flags &= ~( KAIJU_FLAG_BLOCKING | KAIJU_FLAG_TAIL_ONLY );
			G_KaijuClearTailBlockers( u );
		}
		if ( ent && G_KaijuValidTarget( ent ) ) {
			u->targetNum = ent->s.number;
			G_KaijuTargetPoint( ent, aim );
			VectorSubtract( aim, k->r.currentOrigin, d );
			d[2] = 0.0f;
			if ( VectorLengthSquared( d ) > 1.0f ) {
				u->yaw = AngleNormalize360( vectoyaw( d ) );
			}
		} else {
			vec3_t fwd, ang;
			VectorSet( ang, 0.0f, u->yaw, 0.0f );
			AngleVectors( ang, fwd, NULL, NULL );
			VectorMA( k->r.currentOrigin, 60.0f * u->scale, fwd, aim );
			aim[2] += 28.0f * u->scale;
		}
		G_KaijuMuzzle( u, k, muzzle );
		if ( ent && ent->client && G_EvaIsPiloting( ent ) ) {
			extern float G_EvaGetScale( const gentity_t *ent );
			float evaScale = G_EvaGetScale( ent );
			VectorCopy( ent->r.currentOrigin, u->breathAim );
			u->breathAim[2] += DEFAULT_MINS_2 + 32.0f * evaScale;
		} else {
			VectorSubtract( aim, muzzle, d );
			VectorMA( muzzle, 0.65f, d, u->breathAim );
			u->breathAim[2] = aim[2] - 6.0f * u->scale;
		}
		u->flags &= ~KAIJU_FLAG_ROARING;
		u->nextBreath = level.time + 6000;
		G_KaijuStartAction( u, k, KAIJU_CLIP_BREATH, KAIJU_BREATH_MS );
		G_KaijuSetMotion( k, k->r.currentOrigin, vec3_origin, u->yaw );
	}
}

void Cmd_KaijuClear_f( gentity_t *ent ) {
	(void)ent;
	G_Kaiju_Shutdown();
}

// --- Giant EVA Saber-Spear impale / sky-carry / Star Destroyer hull pin helpers ---

gentity_t *G_Kaiju_FindTargetInArc( const vec3_t origin, const vec3_t fwd, float maxDist ) {
	int i;
	gentity_t *best = NULL;
	float bestScore = 1e9f;

	for ( i = 0; i < MAX_KAIJU_UNITS; i++ ) {
		kaijuUnit_t *u = &g_kaijuUnits[i];
		gentity_t *k = G_KaijuGetEnt( u );
		vec3_t chest, toK;
		float dist, dot, score;

		if ( !k || ( u->flags & ( KAIJU_FLAG_DEAD | KAIJU_FLAG_IMPALED ) ) ) {
			continue;
		}
		VectorCopy( k->r.currentOrigin, chest );
		chest[2] += 36.0f * u->scale;
		VectorSubtract( chest, origin, toK );
		dist = VectorNormalize( toK );
		if ( dist > maxDist ) {
			continue;
		}
		dot = DotProduct( toK, fwd );
		if ( dot < 0.15f ) {
			continue;
		}
		// Prefer targets closer to EVA's aim line (and prefer Heisei Gojira if tied)
		score = dist * ( 1.4f - dot );
		if ( u->species == KAIJU_SPECIES_GOJIRA ) {
			score *= 0.85f;
		}
		if ( score < bestScore ) {
			bestScore = score;
			best = k;
		}
	}
	return best;
}

void G_Kaiju_GetChestPos( const gentity_t *k, vec3_t outChest ) {
	float scale = G_Kaiju_GetScale( k );
	VectorCopy( k->r.currentOrigin, outChest );
	outChest[2] += 44.0f * scale;
}

void G_Kaiju_StartImpaleCarry( gentity_t *k, const vec3_t chestPos, const vec3_t vel, float faceYaw ) {
	int i;
	if ( !G_Kaiju_IsKaijuEnt( k ) ) {
		return;
	}
	for ( i = 0; i < MAX_KAIJU_UNITS; i++ ) {
		kaijuUnit_t *u = &g_kaijuUnits[i];
		if ( u->active && u->entNum == k->s.number ) {
			vec3_t org, ang;
			G_KaijuClearTailBlockers( u );
			u->flags &= ~( KAIJU_FLAG_ROARING | KAIJU_FLAG_BREATH | KAIJU_FLAG_BLOCKING );
			u->flags |= ( KAIJU_FLAG_IMPALED | KAIJU_FLAG_EXTERNAL_SPEAR );
			u->clip = KAIJU_CLIP_IMPALED;
			u->actionEndTime = 0;

			k->takedamage = qfalse;
			k->r.contents = 0;
			VectorCopy( chestPos, org );
			org[2] -= 44.0f * u->scale;
			VectorSet( ang, 0.0f, faceYaw, 0.0f );

			VectorCopy( org, k->r.currentOrigin );
			VectorCopy( org, k->s.origin );
			VectorCopy( org, k->s.pos.trBase );
			k->s.pos.trType = TR_LINEAR;
			k->s.pos.trTime = level.time;
			VectorCopy( vel, k->s.pos.trDelta );

			G_SetAngles( k, ang );
			VectorCopy( ang, k->s.angles );
			VectorCopy( ang, k->s.apos.trBase );
			G_KaijuSync( u );
			break;
		}
	}
}

void G_Kaiju_UpdateImpaleCarry( gentity_t *k, const vec3_t chestPos, const vec3_t vel, float faceYaw ) {
	int i;
	if ( !G_Kaiju_IsKaijuEnt( k ) ) {
		return;
	}
	for ( i = 0; i < MAX_KAIJU_UNITS; i++ ) {
		kaijuUnit_t *u = &g_kaijuUnits[i];
		if ( u->active && u->entNum == k->s.number ) {
			vec3_t org, ang;
			VectorCopy( chestPos, org );
			org[2] -= 44.0f * u->scale;
			VectorSet( ang, 0.0f, faceYaw, 0.0f );

			VectorCopy( org, k->r.currentOrigin );
			VectorCopy( org, k->s.origin );
			VectorCopy( org, k->s.pos.trBase );
			k->s.pos.trType = TR_LINEAR;
			k->s.pos.trTime = level.time;
			VectorCopy( vel, k->s.pos.trDelta );

			VectorCopy( ang, k->r.currentAngles );
			VectorCopy( ang, k->s.angles );
			VectorCopy( ang, k->s.apos.trBase );
			trap->LinkEntity( (sharedEntity_t *)k );
			break;
		}
	}
}

void G_Kaiju_FinishImpalePin( gentity_t *k, const vec3_t chestPos, float faceYaw ) {
	int i;
	if ( !G_Kaiju_IsKaijuEnt( k ) ) {
		return;
	}
	for ( i = 0; i < MAX_KAIJU_UNITS; i++ ) {
		kaijuUnit_t *u = &g_kaijuUnits[i];
		if ( u->active && u->entNum == k->s.number ) {
			vec3_t org, ang;
			VectorCopy( chestPos, org );
			org[2] -= 44.0f * u->scale;
			VectorSet( ang, 0.0f, faceYaw, 0.0f );

			G_SetOrigin( k, org );
			VectorCopy( org, k->r.currentOrigin );
			VectorCopy( org, k->s.origin );
			VectorCopy( org, k->s.pos.trBase );
			k->s.pos.trType = TR_STATIONARY;
			VectorClear( k->s.pos.trDelta );

			G_SetAngles( k, ang );
			VectorCopy( ang, k->s.angles );
			VectorCopy( ang, k->s.apos.trBase );
			u->flags &= ~( KAIJU_FLAG_ROARING | KAIJU_FLAG_BREATH | KAIJU_FLAG_BLOCKING );
			u->flags |= ( KAIJU_FLAG_IMPALED | KAIJU_FLAG_EXTERNAL_SPEAR );
			u->clip = KAIJU_CLIP_IMPALED;
			G_KaijuSync( u );
			break;
		}
	}
}
