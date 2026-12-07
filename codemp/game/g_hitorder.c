/*
===========================================================================
Copyright (C) 2026, xenjk contributors

This file is part of xenjk, an OpenJK derivative.

This program is free software; you can redistribute it and/or modify it
under the terms of the GNU General Public License version 2 as
published by the Free Software Foundation.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, see <http://www.gnu.org/licenses/>.
===========================================================================
*/

/*
===========================================================================
Hit-order laboratory: which body does a Ghoul2 shot hit?

SV_ClipMoveToEntities ranks entities by where the trace enters their bounding
box. A Ghoul2 mesh hit then replaces the end point but keeps that box-entry
fraction, so the first box entered wins even when another body is nearer, and
a mesh point beyond a wall can win over the wall. Separately, the mesh test
runs for entity 0 whenever its box is touched by the swept bounds, because
the box trace leaves trace.entityNum at 0: a mesh hit on client 0 then moves
the end point of whatever was hit. The engine cvar sv_g2HitOrder 1 ranks a
mesh hit by its own place along the trace and refuses one that is not the
nearest.

"hitorder" fires grids of shots shaped like the disruptor (a point trace) and
the rocket (a 3 unit box, ROCKET_SIZE), with the flags g_weapon.c and
g_missile.c use, at these fixtures:

  single       target A alone where it stands; nothing should change
  pointblank   A alone, shot from inside its box (the startsolid path)
  slot0        client 0 alone at the same spot: the entity 0 mesh test
  corner       A hugging a nearby wall near its end, its box past the edge
               (a player peeking round a corner)
  overlapN     A and B with overlapping boxes, B at one of three offsets.
               Live players are solid to each other (MASK_PLAYERSOLID has
               CONTENTS_BODY), so this is not a play situation between two
               live players; corpse and touchN are the ones that are
  corpseN      A standing over B's fresh corpse: B dead (EF_DEAD,
               CONTENTS_CORPSE, box top -8, the BOTH_DEAD1 pose), boxes
               overlapping. Players walk through corpses, and a dead client
               keeps its mesh until it respawns (1.7 s at least)
  touch_P_N    A and B side by side, boxes touching but not overlapping, both
               in pose P (stand or run): a mesh can reach out of its box
  touch0_N     the same with B = client 0 (a listen server's host): client 0
               as a bystander to a shot at A

The rocket is traced as it flies: in segments of ROCKET_VELOCITY / sv_fps
units, one per server frame, each a separate trace from where the last ended.

"hitorder live" moves and poses nothing: from each live client's eye it fires
a small grid at every other live client it can see, as they stand in the
match, and reports the shots whose result differs between the two settings,
with every client near the target (origin, yaw, animations, dead or alive).

Every shot is traced with sv_g2HitOrder 0 and 1, and against two references
(see HO_Reference): the world and each target traced alone, the nearest
winning. The exact reference measures each body on the shot's centre line
with the Ghoul2 test's exact triangle path. Every client other
than the targets is unlinked for the command. Console only; it moves and
poses the clients it uses and puts them back.
===========================================================================
*/

#include "g_local.h"
#include "ghoul2/G2.h"
#include "g_hitcoverage.h"
#include "g_hitorder.h"

#define HO_WORLD_MASK	(CONTENTS_SOLID|CONTENTS_TERRAIN)
#define HO_BODY_MASK	(CONTENTS_BODY|CONTENTS_CORPSE)
#define HO_CLEAR_MASK	(CONTENTS_SOLID|CONTENTS_PLAYERCLIP|CONTENTS_TERRAIN)
#define HO_G2FLAGS		(G2TRFLAG_DOGHOULTRACE|G2TRFLAG_GETSURFINDEX|G2TRFLAG_THICK|G2TRFLAG_HITCORPSES)
#define HO_SHOOTER_DIST	256.0f
#define HO_EXAMPLES		3

typedef struct {
	const char	*name;
	float		size;	/* half width of the trace box; 0 = point */
	qboolean	flies;	/* a missile: traced one server frame at a time */
	int			damage;	/* the direct hit's base damage, before the body part */
	int			mod;
} hoWeapon_t;

static const hoWeapon_t hoWeapons[] = {
	{ "disruptor",	0.0f, qfalse, 30, MOD_DISRUPTOR },	/* g_weapon.c WP_DisruptorMainFire: NULL mins/maxs, DISRUPTOR_MAIN_DAMAGE */
	{ "rocket",		3.0f, qtrue, 100, MOD_ROCKET },		/* g_weapon.c ROCKET_SIZE, ROCKET_VELOCITY 900, ROCKET_DAMAGE */
};

#define HO_ROCKET_SPEED	900.0f

typedef struct {
	int		entityNum;
	float	fraction;
	vec3_t	endpos;
	qboolean startsolid;
	int		surface;	/* the Ghoul2 surface index (G2TRFLAG_GETSURFINDEX), as the weapon code reads it */
} hoResult_t;

/* g_combat.c */
extern qboolean G_GetHitLocFromSurfName( gentity_t *ent, const char *surfName, int *hitLoc, vec3_t point, vec3_t dir,
	vec3_t bladeDir, int mod );
extern int G_GetHitLocation( gentity_t *target, vec3_t ppoint );
extern void G_LocationBasedDamageModifier( gentity_t *ent, vec3_t point, int mod, int dflags, int *damage );

typedef struct {
	int rays, hits0, hits1, victimChanged, endposChanged, fractionChanged;
	int wrong0, wrong1;
	int throughWorld0, throughWorld1;	/* a target hit where the world is nearer */
	int wrongTarget0, wrongTarget1;		/* the farther of two targets hit */
	int movedEnd0, movedEnd1;			/* the right victim, but the end point not on it */
	int movedFar0, movedFar1;			/* ... more than 16 units off */
	float movedMax0, movedMax1;			/* the largest offset, units along the shot */
	int exactRays, exactWrong0, exactWrong1;	/* against the exact reference, where it hits a target */
	int exactFarther0, exactFarther1;			/* ... a body also on the centre line, but farther */
	int lost1;							/* stock hits a target; the fix hits nothing nearer, only something past it */
	int corpseWrong0, corpseWrong1;		/* of wrongTarget: the body taken is a corpse */
	int examples;
} hoCounts_t;

static int hoLod;
static int hoPass = ENTITYNUM_NONE;	/* the shooter in live mode */
static float hoStep;				/* units a rocket flies per server frame; 0 = one trace */

static float HO_RocketStep( void ) {
	int fps = trap->Cvar_VariableIntegerValue( "sv_fps" );
	return HO_ROCKET_SPEED / ( fps > 0 ? fps : 40 );
}

static float HO_Along( const vec3_t start, const vec3_t end, const vec3_t point ) {
	vec3_t dir, rel;
	float len2;

	VectorSubtract( end, start, dir );
	VectorSubtract( point, start, rel );
	len2 = DotProduct( dir, dir );
	return len2 > 0.0f ? DotProduct( rel, dir ) / len2 : 0.0f;
}

static void HO_Trace( hoResult_t *r, const vec3_t start, const vec3_t end, float size, int mask, int flags ) {
	trace_t tr;
	vec3_t mins, maxs, dir, a, b;
	float length, done;

	VectorSet( mins, -size, -size, -size );
	VectorSet( maxs, size, size, size );
	VectorSubtract( end, start, dir );
	length = VectorNormalize( dir );
	if ( size <= 0.0f || hoStep <= 0.0f || length <= hoStep ) {
		trap->Trace( &tr, start, size > 0.0f ? mins : NULL, size > 0.0f ? maxs : NULL, end,
			hoPass, mask, qfalse, flags, flags ? hoLod : 0 );
		r->entityNum = tr.entityNum;
		r->fraction = tr.fraction;
		r->startsolid = tr.startsolid;
		r->surface = tr.surfaceFlags;
		VectorCopy( tr.endpos, r->endpos );
		return;
	}
	/* a missile: one trace per server frame, from where the last one ended
	   (G_RunMissile traces currentOrigin to the next position) */
	VectorCopy( start, a );
	for ( done = 0.0f; ; done += hoStep ) {
		float seg = length - done < hoStep ? length - done : hoStep;

		VectorMA( a, seg, dir, b );
		trap->Trace( &tr, a, mins, maxs, b, hoPass, mask, qfalse, flags, flags ? hoLod : 0 );
		if ( done == 0.0f ) r->startsolid = tr.startsolid;
		if ( tr.startsolid || tr.allsolid ) {
			/* G_RunMissile: stuck in something at the start of this frame's move, it
			   redoes the trace as a plain box test where it is and hits that at
			   fraction 0 (g_missile.c), whatever the mesh test said */
			int surface = tr.surfaceFlags;

			trap->Trace( &tr, a, mins, maxs, a, hoPass, mask, qfalse, 0, 0 );
			r->entityNum = tr.entityNum;
			r->surface = surface;
			r->fraction = done / length;
			VectorCopy( a, r->endpos );
			return;
		}
		if ( tr.fraction < 1.0f || tr.startsolid || done + seg >= length ) {
			r->entityNum = tr.fraction < 1.0f || tr.startsolid ? tr.entityNum : ENTITYNUM_NONE;
			r->surface = tr.surfaceFlags;
			r->fraction = ( done + tr.fraction * seg ) / length;
			VectorCopy( tr.endpos, r->endpos );
			if ( tr.fraction >= 1.0f && !tr.startsolid ) r->fraction = 1.0f;
			return;
		}
		VectorCopy( b, a );
	}
}

/* Two references for one shot. Each traces everything but the targets (the
   world and other entities) at the shot's own size, then each target alone;
   the nearest wins.

   same rule (exact qfalse): each target alone is traced as the game traces it
   with sv_g2HitOrder 1, so its place is the fix's own measure of that body.
   It checks how the fix combines bodies and the world, not that measure.

   exact (qtrue): each target alone is traced with sv_g2HitOrder 0 as a point
   trace without G2TRFLAG_THICK. That takes the Ghoul2 test's exact triangle
   path (G2_TracePolys) instead of its radius path, so the mesh point is a true
   distance along the shot's centre line, independent of the fix. A body is hit
   only if its box is entered; its place is not before that. */
static int HO_Reference( const vec3_t start, const vec3_t end, float size,
	gentity_t **targets, int numTargets, float *fractionOut, qboolean exact, float *perTarget ) {
	hoResult_t r;
	int i, j, best = ENTITYNUM_NONE;
	float bestFraction = 1.0f;

	/* everything but the targets: the world and any other entity a shot hits */
	for ( j = 0; j < numTargets; j++ ) {
		trap->UnlinkEntity( (sharedEntity_t *)targets[j] );
	}
	trap->Cvar_Set( "sv_g2HitOrder", exact ? "0" : "1" );
	HO_Trace( &r, start, end, size, MASK_SHOT, HO_G2FLAGS );
	for ( j = 0; j < numTargets; j++ ) {
		trap->LinkEntity( (sharedEntity_t *)targets[j] );
	}
	if ( r.fraction < 1.0f ) {
		best = r.entityNum;
		bestFraction = r.fraction;
	}
	for ( i = 0; i < numTargets; i++ ) {
		float f;

		if ( perTarget ) perTarget[i] = 2.0f;	/* not hit */
		for ( j = 0; j < numTargets; j++ ) {
			if ( j != i ) trap->UnlinkEntity( (sharedEntity_t *)targets[j] );
		}
		if ( exact ) {
			trap->Cvar_Set( "sv_g2HitOrder", "0" );
			HO_Trace( &r, start, end, 0.0f, HO_BODY_MASK, HO_G2FLAGS & ~G2TRFLAG_THICK );
		}
		else {
			trap->Cvar_Set( "sv_g2HitOrder", "1" );
			HO_Trace( &r, start, end, size, HO_BODY_MASK, HO_G2FLAGS );
		}
		for ( j = 0; j < numTargets; j++ ) {
			if ( j != i ) trap->LinkEntity( (sharedEntity_t *)targets[j] );
		}
		if ( r.entityNum != targets[i]->s.number ) {
			continue;
		}
		if ( exact ) {
			float enter = r.startsolid ? 0.0f : r.fraction;
			f = HO_Along( start, end, r.endpos );
			if ( f < enter ) f = enter;
		}
		else {
			f = r.fraction;
		}
		if ( perTarget ) perTarget[i] = f;
		if ( f < bestFraction ) {
			bestFraction = f;
			best = targets[i]->s.number;
		}
	}
	*fractionOut = bestFraction;
	return best;
}

static qboolean HO_IsTarget( int entityNum, gentity_t **targets, int numTargets ) {
	int i;
	for ( i = 0; i < numTargets; i++ ) {
		if ( targets[i]->s.number == entityNum ) return qtrue;
	}
	return qfalse;
}

static void HO_Count( hoCounts_t *c, const hoResult_t *r, int reference, float refFraction,
	const vec3_t start, const vec3_t end, int which, gentity_t **targets, int numTargets ) {
	qboolean hit = HO_IsTarget( r->entityNum, targets, numTargets );

	if ( which == 0 ) c->hits0 += hit; else c->hits1 += hit;
	if ( r->entityNum == reference ) {
		/* the right victim: is the end point where the reference puts it? A
		   world hit's end point lies on the shot at its fraction. */
		float off = fabsf( HO_Along( start, end, r->endpos ) - refFraction ) * Distance( start, end );
		if ( off > 1.0f ) {
			if ( which == 0 ) c->movedEnd0++; else c->movedEnd1++;
		}
		if ( off > 16.0f ) {
			if ( which == 0 ) c->movedFar0++; else c->movedFar1++;
		}
		if ( which == 0 && off > c->movedMax0 ) c->movedMax0 = off;
		if ( which == 1 && off > c->movedMax1 ) c->movedMax1 = off;
		return;
	}
	if ( which == 0 ) c->wrong0++; else c->wrong1++;
	if ( hit && reference == ENTITYNUM_WORLD ) {
		if ( which == 0 ) c->throughWorld0++; else c->throughWorld1++;
	}
	else if ( hit && HO_IsTarget( reference, targets, numTargets ) ) {
		if ( which == 0 ) c->wrongTarget0++; else c->wrongTarget1++;
		if ( g_entities[r->entityNum].s.eFlags & EF_DEAD ) {
			if ( which == 0 ) c->corpseWrong0++; else c->corpseWrong1++;
		}
	}
}

static const char *HO_Name( int entityNum ) {
	if ( entityNum == ENTITYNUM_WORLD ) return "world";
	if ( entityNum == ENTITYNUM_NONE ) return "none";
	if ( entityNum >= MAX_CLIENTS ) return va( "entity%d", entityNum );
	return va( "client%d", entityNum );
}

static void HO_Example( const char *kind, const char *fixture, const hoWeapon_t *weapon, const vec3_t shooter,
	const vec3_t end, const hoResult_t *r0, const hoResult_t *r1, int reference, float refFraction ) {
	trap->Print( "%s fixture=%s weapon=%s start=%.1f,%.1f,%.1f end=%.1f,%.1f,%.1f "
		"g2HitOrder0=%s@%.1f,%.1f,%.1f,f%.4f g2HitOrder1=%s@%.1f,%.1f,%.1f,f%.4f reference=%s,f%.4f\n",
		kind, fixture, weapon->name, shooter[0], shooter[1], shooter[2], end[0], end[1], end[2],
		HO_Name( r0->entityNum ), r0->endpos[0], r0->endpos[1], r0->endpos[2], r0->fraction,
		HO_Name( r1->entityNum ), r1->endpos[0], r1->endpos[1], r1->endpos[2], r1->fraction,
		HO_Name( reference ), refFraction );
}

/* A grid of shots from one shooter, aimed around center: -39..39 across and
   -39..49 up in 2 unit steps, through to 256 units past the aim point. */
static void HO_Scan( const char *fixture, const vec3_t shooter, const vec3_t center,
	const hoWeapon_t *weapon, gentity_t **targets, int numTargets, hoCounts_t *c ) {
	vec3_t forward, right, up = { 0.0f, 0.0f, 1.0f };
	float h, v;

	VectorSubtract( center, shooter, forward );
	forward[2] = 0.0f;
	VectorNormalize( forward );
	VectorSet( right, -forward[1], forward[0], 0.0f );

	for ( v = -39.0f; v < 50.0f; v += 2.0f ) {
		for ( h = -39.0f; h < 40.0f; h += 2.0f ) {
			vec3_t aim, dir, end;
			hoResult_t r0, r1;
			int reference, exact;
			float refFraction, exactFraction, exactPer[2];

			VectorMA( center, h, right, aim );
			VectorMA( aim, v, up, aim );
			VectorSubtract( aim, shooter, dir );
			VectorNormalize( dir );
			VectorMA( aim, 256.0f, dir, end );

			hoStep = weapon->flies ? HO_RocketStep() : 0.0f;
			trap->Cvar_Set( "sv_g2HitOrder", "1" );
			HO_Trace( &r1, shooter, end, weapon->size, MASK_SHOT, HO_G2FLAGS );
			trap->Cvar_Set( "sv_g2HitOrder", "0" );
			HO_Trace( &r0, shooter, end, weapon->size, MASK_SHOT, HO_G2FLAGS );
			reference = HO_Reference( shooter, end, weapon->size, targets, numTargets, &refFraction, qfalse, NULL );
			exact = HO_Reference( shooter, end, weapon->size, targets, numTargets, &exactFraction, qtrue, exactPer );
			if ( HO_IsTarget( exact, targets, numTargets ) ) {
				int k;

				c->exactRays++;
				if ( r0.entityNum != exact ) c->exactWrong0++;
				if ( r1.entityNum != exact ) c->exactWrong1++;
				/* the victim is on the centre line too, but farther than the nearest body there */
				for ( k = 0; k < numTargets; k++ ) {
					if ( exactPer[k] > 1.0f || targets[k]->s.number == exact ) continue;
					if ( r0.entityNum == targets[k]->s.number ) c->exactFarther0++;
					if ( r1.entityNum == targets[k]->s.number ) c->exactFarther1++;
				}
			}

			c->rays++;
			HO_Count( c, &r0, reference, refFraction, shooter, end, 0, targets, numTargets );
			HO_Count( c, &r1, reference, refFraction, shooter, end, 1, targets, numTargets );
			if ( r0.entityNum != r1.entityNum ) c->victimChanged++;
			if ( HO_IsTarget( r0.entityNum, targets, numTargets ) && !HO_IsTarget( r1.entityNum, targets, numTargets ) &&
				HO_Along( shooter, end, r1.endpos ) > HO_Along( shooter, end, r0.endpos ) ) c->lost1++;
			if ( !VectorCompare( r0.endpos, r1.endpos ) ) c->endposChanged++;
			if ( r0.fraction != r1.fraction ) c->fractionChanged++;

			if ( ( r0.entityNum != r1.entityNum || r1.entityNum != reference ) && c->examples < HO_EXAMPLES ) {
				c->examples++;
				HO_Example( "HITORDER_EXAMPLE", fixture, weapon, shooter, end, &r0, &r1, reference, refFraction );
			}
		}
	}
}

static void HO_Report( const char *fixture, const hoWeapon_t *weapon, const hoCounts_t *c, int shooters ) {
	trap->Print( "HITORDER_RESULT fixture=%s weapon=%s shooters=%d rays=%d hits0=%d hits1=%d "
		"victim_changed=%d endpos_changed=%d fraction_changed=%d "
		"off_reference0=%d off_reference1=%d through_world0=%d through_world1=%d "
		"wrong_target0=%d wrong_target1=%d moved_end0=%d moved_end1=%d moved_far0=%d moved_far1=%d "
		"moved_max0=%.1f moved_max1=%.1f exact_rays=%d exact_wrong0=%d exact_wrong1=%d "
		"exact_farther0=%d exact_farther1=%d lost1=%d corpse_wrong0=%d corpse_wrong1=%d\n",
		fixture, weapon->name, shooters, c->rays, c->hits0, c->hits1,
		c->victimChanged, c->endposChanged, c->fractionChanged,
		c->wrong0, c->wrong1, c->throughWorld0, c->throughWorld1, c->wrongTarget0, c->wrongTarget1,
		c->movedEnd0, c->movedEnd1, c->movedFar0, c->movedFar1, c->movedMax0, c->movedMax1,
		c->exactRays, c->exactWrong0, c->exactWrong1, c->exactFarther0, c->exactFarther1, c->lost1,
		c->corpseWrong0, c->corpseWrong1 );
}

static void HO_Place( gentity_t *ent, const vec3_t origin, float yaw ) {
	trap->UnlinkEntity( (sharedEntity_t *)ent );
	G_SetOrigin( ent, (float *)origin );
	VectorCopy( origin, ent->client->ps.origin );
	VectorSet( ent->r.mins, -15.0f, -15.0f, DEFAULT_MINS_2 );
	VectorSet( ent->r.maxs, 15.0f, 15.0f, DEFAULT_MAXS_2 );
	VectorSet( ent->s.apos.trBase, 0.0f, yaw, 0.0f );
	trap->LinkEntity( (sharedEntity_t *)ent );
}

/* Is a player box at origin clear of the world? */
static qboolean HO_Clear( const vec3_t origin, int passEntityNum ) {
	vec3_t mins, maxs;
	trace_t tr;

	VectorSet( mins, -15.0f, -15.0f, DEFAULT_MINS_2 );
	VectorSet( maxs, 15.0f, 15.0f, DEFAULT_MAXS_2 );
	trap->Trace( &tr, origin, mins, maxs, origin, passEntityNum, HO_CLEAR_MASK, qfalse, 0, 0 );
	return !tr.startsolid && !tr.allsolid;
}

/* Shooters inside the target's box (each shot starts in solid for it), as at
   point-blank range. */
static void HO_RunPointBlank( const char *fixture, const vec3_t center, gentity_t **targets, int numTargets ) {
	static const float spots[][3] = { { 12.0f, 0.0f, 20.0f }, { -12.0f, 4.0f, 0.0f }, { 3.0f, 12.0f, 30.0f }, { 0.0f, -12.0f, -10.0f } };
	size_t w, i;

	for ( w = 0; w < ARRAY_LEN( hoWeapons ); w++ ) {
		hoCounts_t c;
		int shooters = 0;

		memset( &c, 0, sizeof( c ) );
		for ( i = 0; i < ARRAY_LEN( spots ); i++ ) {
			vec3_t shooter;

			VectorAdd( center, spots[i], shooter );
			if ( trap->PointContents( shooter, ENTITYNUM_NONE ) & HO_WORLD_MASK ) continue;
			shooters++;
			HO_Scan( fixture, shooter, center, &hoWeapons[w], targets, numTargets, &c );
		}
		HO_Report( fixture, &hoWeapons[w], &c, shooters );
	}
}

/* Shooters on a circle around center, skipping any inside the world. */
static void HO_RunCircle( const char *fixture, const vec3_t center, gentity_t **targets, int numTargets ) {
	size_t w;

	for ( w = 0; w < ARRAY_LEN( hoWeapons ); w++ ) {
		hoCounts_t c;
		int yaw, shooters = 0;

		memset( &c, 0, sizeof( c ) );
		for ( yaw = 0; yaw < 360; yaw += 45 ) {
			vec3_t shooter;
			float a = DEG2RAD( (float)yaw );

			VectorSet( shooter, center[0] + cosf( a ) * HO_SHOOTER_DIST, center[1] + sinf( a ) * HO_SHOOTER_DIST, center[2] + 16.0f );
			if ( trap->PointContents( shooter, ENTITYNUM_NONE ) & HO_WORLD_MASK ) continue;
			shooters++;
			HO_Scan( fixture, shooter, center, &hoWeapons[w], targets, numTargets, &c );
		}
		HO_Report( fixture, &hoWeapons[w], &c, shooters );
	}
}

/* Is the wall face at distance D (along d, normal -d) there at sideways offset s? */
static int HO_WallAt( const vec3_t from, const vec3_t d, const vec3_t t, float D, float s ) {
	static const float heights[] = { -16.0f, 32.0f };
	int i, present = 0;

	for ( i = 0; i < 2; i++ ) {
		vec3_t start, end;
		trace_t tr;

		VectorMA( from, s, t, start );
		start[2] += heights[i];
		VectorMA( start, D + 16.0f, d, end );
		trap->Trace( &tr, start, NULL, NULL, end, ENTITYNUM_NONE, HO_WORLD_MASK, qfalse, 0, 0 );
		if ( tr.startsolid ) return -1;
		if ( tr.fraction < 1.0f && fabsf( tr.fraction * ( D + 16.0f ) - D ) < 1.0f && DotProduct( tr.plane.normal, d ) < -0.995f )
			present++;
	}
	return present;	/* 2 = wall at both heights, 0 = open at both */
}

/* Drops a player box at spot onto the floor below it (within 32 up and 64
   down), and checks it is clear. */
static const char *hoStandWhy = "";
static qboolean HO_Stand( vec3_t spot, int passEntityNum ) {
	static const float rise[] = { 32.0f, 18.0f, 8.0f, 2.0f };
	vec3_t mins, maxs, top, bottom;
	trace_t tr;
	int i;

	VectorSet( mins, -15.0f, -15.0f, DEFAULT_MINS_2 );
	VectorSet( maxs, 15.0f, 15.0f, DEFAULT_MAXS_2 );
	VectorCopy( spot, bottom );
	bottom[2] -= 64.0f;
	for ( i = 0; i < (int)ARRAY_LEN( rise ); i++ ) {
		VectorCopy( spot, top );
		top[2] += rise[i];
		trap->Trace( &tr, top, mins, maxs, bottom, passEntityNum, HO_CLEAR_MASK, qfalse, 0, 0 );
		if ( !tr.startsolid && !tr.allsolid ) break;
	}
	if ( tr.startsolid || tr.allsolid ) { hoStandWhy = "solid above"; return qfalse; }
	if ( tr.fraction >= 1.0f ) { hoStandWhy = "no floor"; return qfalse; }
	if ( tr.plane.normal[2] < 0.7f ) { hoStandWhy = "steep floor"; return qfalse; }
	VectorCopy( tr.endpos, spot );
	spot[2] += 0.125f;
	hoStandWhy = "solid on the floor";
	return HO_Clear( spot, passEntityNum );
}

/* A vertical wall face near from, the end of that wall, and a clear spot on
   the floor for a player box hugging the face with protrude units of box past
   the end. Looks in eight directions; d is turned to face the wall square on. */
static qboolean HO_FindCorner( const vec3_t from, float protrude, int passEntityNum,
	vec3_t dOut, vec3_t tOut, vec3_t edgeOut, vec3_t centerOut, float *DOut, float *gapOut ) {
	static const float gaps[] = { 0.5f, 2.0f, 4.0f, 8.0f };
	int dirIndex, side;

	for ( dirIndex = 0; dirIndex < 8; dirIndex++ ) {
		vec3_t d, end;
		trace_t tr;
		float D, a = DEG2RAD( dirIndex * 45.0f );

		VectorSet( d, cosf( a ), sinf( a ), 0.0f );
		VectorMA( from, 768.0f, d, end );
		trap->Trace( &tr, from, NULL, NULL, end, ENTITYNUM_NONE, HO_WORLD_MASK, qfalse, 0, 0 );
		if ( tr.startsolid || tr.fraction >= 1.0f || fabsf( tr.plane.normal[2] ) > 0.01f ) continue;
		/* face the wall square on */
		VectorSet( d, -tr.plane.normal[0], -tr.plane.normal[1], 0.0f );
		VectorNormalize( d );
		VectorMA( from, 1024.0f, d, end );
		trap->Trace( &tr, from, NULL, NULL, end, ENTITYNUM_NONE, HO_WORLD_MASK, qfalse, 0, 0 );
		if ( tr.startsolid || tr.fraction >= 1.0f || DotProduct( tr.plane.normal, d ) > -0.995f ) continue;
		D = tr.fraction * 1024.0f;
		if ( D < 48.0f ) continue;

		for ( side = -1; side <= 1; side += 2 ) {
			vec3_t t, center;
			float s, lo, hi;
			int i, state = 2;

			VectorSet( t, -d[1] * side, d[0] * side, 0.0f );
			for ( s = 4.0f; s <= 512.0f; s += 4.0f ) {
				state = HO_WallAt( from, d, t, D, s );
				if ( state != 2 ) break;
			}
			if ( state != 0 ) continue;	/* no clean end: open at both heights */
			lo = s - 4.0f;
			hi = s;
			for ( i = 0; i < 10; i++ ) {
				float mid = 0.5f * ( lo + hi );
				if ( HO_WallAt( from, d, t, D, mid ) == 2 ) lo = mid; else hi = mid;
			}
			/* hugging the face (gap units off it, the first gap clear of
			   trim), box reaching protrude units past the end */
			for ( i = 0; i < (int)ARRAY_LEN( gaps ); i++ ) {
				VectorMA( from, lo - 15.0f + protrude, t, center );
				VectorMA( center, D - 15.0f - gaps[i], d, center );
				if ( HO_Stand( center, passEntityNum ) ) break;
			}
			if ( i == (int)ARRAY_LEN( gaps ) ) {
				trap->Print( "HITORDER_CORNER skipped: %s for the box at %.1f,%.1f,%.1f\n", hoStandWhy, center[0], center[1], center[2] );
				continue;
			}
			*gapOut = gaps[i];
			VectorCopy( d, dOut );
			VectorCopy( t, tOut );
			VectorMA( from, lo, t, edgeOut );
			VectorMA( edgeOut, D, d, edgeOut );
			edgeOut[2] = center[2];
			VectorCopy( center, centerOut );
			*DOut = D;
			return qtrue;
		}
	}
	return qfalse;
}

static void HO_Corner( gentity_t *target, vec3_t *froms, int numFroms, float protrude ) {
	vec3_t d, t, center, edge;
	float D, gap = 0.0f;
	gentity_t *targets[1];
	size_t w;
	int f;

	for ( f = 0; f < numFroms; f++ ) {
		if ( HO_FindCorner( froms[f], protrude, target->s.number, d, t, edge, center, &D, &gap ) ) break;
		trap->Print( "HITORDER_CORNER none: no usable wall end within 768 units of %.1f,%.1f,%.1f\n", froms[f][0], froms[f][1], froms[f][2] );
	}
	if ( f == numFroms ) {
		return;
	}
	trap->Print( "HITORDER_CORNER wall_normal=%.0f,%.0f along=%.0f,%.0f face_distance=%.1f edge=%.1f,%.1f,%.1f "
		"target=%.1f,%.1f,%.1f protrude=%.1f gap=%.1f\n", -d[0], -d[1], t[0], t[1], D, edge[0], edge[1], edge[2],
		center[0], center[1], center[2], protrude, gap );

	HO_Place( target, center, 0.0f );
	targets[0] = target;

	/* Shooters on an arc around the wall end, from straight in front of the
	   face (0) through along it (90) to behind its plane (over 90). */
	for ( w = 0; w < ARRAY_LEN( hoWeapons ); w++ ) {
		static const float angles[] = { 15, 35, 55, 70, 80, 85, 88, 92, 95, 105, 120, 140 };
		hoCounts_t c;
		int shooters = 0;
		size_t i;

		memset( &c, 0, sizeof( c ) );
		for ( i = 0; i < ARRAY_LEN( angles ); i++ ) {
			vec3_t shooter;
			float a = DEG2RAD( angles[i] );

			VectorMA( edge, -cosf( a ) * HO_SHOOTER_DIST, d, shooter );
			VectorMA( shooter, sinf( a ) * HO_SHOOTER_DIST, t, shooter );
			shooter[2] = center[2] + 16.0f;
			if ( trap->PointContents( shooter, ENTITYNUM_NONE ) & HO_WORLD_MASK ) continue;
			shooters++;
			HO_Scan( "corner", shooter, center, &hoWeapons[w], targets, 1, &c );
		}
		HO_Report( "corner", &hoWeapons[w], &c, shooters );
	}
}

/* Legs and torso frozen on one frame of an animation (as HitCoverageSetPose). */
static void HO_Pose( gentity_t *ent, int anim, qboolean last ) {
	static const char *angleBones[] = { "model_root", "lower_lumbar", "upper_lumbar", "thoracic", "cervical", "cranium" };
	animation_t *an = &bgAllAnims[ent->localAnimIndex].anims[anim];
	int frame = an->firstFrame + ( last ? an->numFrames - 1 : an->numFrames / 2 );
	int i, flags = BONE_ANIM_OVERRIDE_FREEZE;

	trap->G2API_SetBoneAnim( ent->ghoul2, 0, "model_root", frame, frame + 1, flags, 1.0f, level.time, frame, 0 );
	trap->G2API_SetBoneAnim( ent->ghoul2, 0, "lower_lumbar", frame, frame + 1, flags, 1.0f, level.time, frame, 0 );
	trap->G2API_SetBoneAnim( ent->ghoul2, 0, "Motion", frame, frame + 1, flags, 1.0f, level.time, frame, 0 );
	for ( i = 0; i < (int)ARRAY_LEN( angleBones ); ++i ) {
		trap->G2API_SetBoneAngles( ent->ghoul2, 0, angleBones[i], vec3_origin, BONE_ANGLES_POSTMULT, POSITIVE_X,
			NEGATIVE_Y, NEGATIVE_Z, NULL, 0, level.time );
	}
}

/* One line per body of a fixture, enough to draw it and to stand there. */
static void HO_Scene( const char *fixture, gentity_t *ent, const char *pose ) {
	trap->Print( "HITORDER_SCENE fixture=%s ent=%d origin=%.1f,%.1f,%.1f yaw=%.0f mins=%.0f,%.0f,%.0f maxs=%.0f,%.0f,%.0f "
		"pose=%s dead=%d\n", fixture, ent->s.number, ent->r.currentOrigin[0], ent->r.currentOrigin[1],
		ent->r.currentOrigin[2], ent->s.apos.trBase[YAW], ent->r.mins[0], ent->r.mins[1], ent->r.mins[2],
		ent->r.maxs[0], ent->r.maxs[1], ent->r.maxs[2], pose, ( ent->s.eFlags & EF_DEAD ) ? 1 : 0 );
}

/* Is a box with these bounds at origin clear of the world? */
static qboolean HO_ClearBox( const vec3_t origin, const vec3_t mins, const vec3_t maxs, int passEntityNum ) {
	trace_t tr;

	trap->Trace( &tr, origin, mins, maxs, origin, passEntityNum, HO_CLEAR_MASK, qfalse, 0, 0 );
	return !tr.startsolid && !tr.allsolid;
}

/* corpse: A standing, B's corpse at its feet, the boxes overlapping. */
static void HO_Corpse( gentity_t *a, gentity_t *b, const vec3_t from ) {
	static const float spots[][3] = { { 18.0f, 0.0f, 90.0f }, { 0.0f, -16.0f, 0.0f }, { -14.0f, 12.0f, 225.0f } };
	gentity_t *targets[2];
	int i, savedFlags = b->s.eFlags, savedContents = b->r.contents;
	vec3_t mins, maxs;

	VectorSet( mins, -15.0f, -15.0f, DEFAULT_MINS_2 );
	VectorSet( maxs, 15.0f, 15.0f, -8.0f );	/* player_die: maxs[2] = -8 */
	targets[0] = a;
	targets[1] = b;
	HO_Place( a, from, 0.0f );
	for ( i = 0; i < (int)ARRAY_LEN( spots ); i++ ) {
		char name[32];
		vec3_t spot;
		int mirror;

		for ( mirror = 0; mirror < 4; mirror++ ) {
			VectorSet( spot, from[0] + ( mirror & 1 ? -1.0f : 1.0f ) * spots[i][0],
				from[1] + ( mirror & 2 ? -1.0f : 1.0f ) * spots[i][1], from[2] );
			if ( HO_ClearBox( spot, mins, maxs, b->s.number ) ) break;
		}
		Com_sprintf( name, sizeof( name ), "corpse%d", i );
		if ( mirror == 4 ) {
			trap->Print( "HITORDER_SCENE fixture=%s skipped: the corpse's box is in solid\n", name );
			continue;
		}
		HO_Place( b, spot, spots[i][2] );
		trap->UnlinkEntity( (sharedEntity_t *)b );
		VectorCopy( mins, b->r.mins );
		VectorCopy( maxs, b->r.maxs );
		b->s.eFlags |= EF_DEAD;
		b->r.contents = CONTENTS_CORPSE;
		trap->LinkEntity( (sharedEntity_t *)b );
		HO_Pose( b, BOTH_DEAD1, qtrue );
		HO_Scene( name, a, "stand" );
		HO_Scene( name, b, "dead1" );
		HO_RunCircle( name, from, targets, 2 );
	}
	trap->UnlinkEntity( (sharedEntity_t *)b );
	b->s.eFlags = savedFlags;
	b->r.contents = savedContents;
	HitCoverageSetPose( b, "stand", &i, &i );
}

/* touch: A and B side by side, boxes touching, both in one pose. */
static void HO_Touch( const char *prefix, gentity_t *a, gentity_t *b, const vec3_t from, int anim, const char *pose ) {
	static const float offsets[][3] = { { 31.0f, 0.0f, 90.0f }, { 0.0f, 31.0f, 180.0f }, { -31.0f, 14.0f, 0.0f } };
	gentity_t *targets[2];
	int i, legs, torso;

	targets[0] = a;
	targets[1] = b;
	HO_Place( a, from, 0.0f );
	for ( i = 0; i < (int)ARRAY_LEN( offsets ); i++ ) {
		char name[32];
		vec3_t spot;
		int mirror;

		for ( mirror = 0; mirror < 4; mirror++ ) {
			VectorSet( spot, from[0] + ( mirror & 1 ? -1.0f : 1.0f ) * offsets[i][0],
				from[1] + ( mirror & 2 ? -1.0f : 1.0f ) * offsets[i][1], from[2] );
			if ( HO_Clear( spot, b->s.number ) ) break;
		}
		Com_sprintf( name, sizeof( name ), "%s_%d", prefix, i );
		if ( mirror == 4 ) {
			trap->Print( "HITORDER_SCENE fixture=%s skipped: B's box is in solid\n", name );
			continue;
		}
		HO_Place( b, spot, offsets[i][2] );
		if ( anim < 0 ) {
			HitCoverageSetPose( a, "stand", &legs, &torso );
			HitCoverageSetPose( b, "stand", &legs, &torso );
		}
		else {
			HO_Pose( a, anim, qfalse );
			HO_Pose( b, anim, qfalse );
		}
		HO_Scene( name, a, pose );
		HO_Scene( name, b, pose );
		HO_RunCircle( name, from, targets, 2 );
	}
	trap->UnlinkEntity( (sharedEntity_t *)b );
	HitCoverageSetPose( a, "stand", &legs, &torso );
	HitCoverageSetPose( b, "stand", &legs, &torso );
}

/* live: nothing moved. From each live client's eye at every other live client
   it can see, a small grid; report the shots whose result differs. */
#define HO_LIVE_EXAMPLES	400
static int hoLiveExamples;

/* The hit location G_LocationBasedDamageModifier would find: with
   d_projectileGhoul2Collision 1, from the Ghoul2 surface the trace reports;
   otherwise (or with no surface) from the end point. */
static int HO_HitLoc( gentity_t *ent, hoResult_t *r ) {
	char surf[MAX_QPATH];
	int loc = -1;

	surf[0] = 0;
	if ( d_projectileGhoul2Collision.integer && ent->client && ent->ghoul2 ) {
		trap->G2API_GetSurfaceName( ent->ghoul2, r->surface, 0, surf );
		if ( surf[0] ) G_GetHitLocFromSurfName( ent, surf, &loc, r->endpos, vec3_origin, vec3_origin, MOD_UNKNOWN );
	}
	if ( loc == -1 ) loc = G_GetHitLocation( ent, r->endpos );
	return loc;
}

/* The damage G_Damage deals for this hit before armor: the weapon's base
   damage through G_LocationBasedDamageModifier, with the Ghoul2 surface set as
   the weapon code sets it after its trace. table is the g_locationBasedDamage
   value to use (1 the stock table, 2 base_enhanced's), or -1 the server's own. */
static int HO_Damage( gentity_t *ent, const hoResult_t *r, const hoWeapon_t *wp, int table ) {
	int damage = wp->damage, saveHit, saveTime, saveTable = g_locationBasedDamage.integer;
	vec3_t point;

	if ( !ent->client ) return damage;
	saveHit = ent->client->g2LastSurfaceHit;
	saveTime = ent->client->g2LastSurfaceTime;
	ent->client->g2LastSurfaceHit = r->surface;
	ent->client->g2LastSurfaceTime = level.time;
	if ( table >= 0 ) g_locationBasedDamage.integer = table;
	VectorCopy( r->endpos, point );
	G_LocationBasedDamageModifier( ent, point, wp->mod, DAMAGE_NORMAL, &damage );
	g_locationBasedDamage.integer = saveTable;
	ent->client->g2LastSurfaceHit = saveHit;
	ent->client->g2LastSurfaceTime = saveTime;
	return damage;
}

/* Where a trace box of this half size first meets ent's own box, in units
   along the shot (the box test alone, no mesh); -1 if it never does. */
static float HO_BoxAlong( const vec3_t start, const vec3_t end, float size, gentity_t *ent ) {
	float tmin = 0.0f, tmax = 1.0f;
	int i;

	for ( i = 0; i < 3; i++ ) {
		float lo = ent->r.currentOrigin[i] + ent->r.mins[i] - size, hi = ent->r.currentOrigin[i] + ent->r.maxs[i] + size;
		float d = end[i] - start[i], t0, t1, tt;

		if ( fabsf( d ) < 1e-6f ) {
			if ( start[i] < lo || start[i] > hi ) return -1.0f;
			continue;
		}
		t0 = ( lo - start[i] ) / d;
		t1 = ( hi - start[i] ) / d;
		if ( t0 > t1 ) { tt = t0; t0 = t1; t1 = tt; }
		if ( t0 > tmin ) tmin = t0;
		if ( t1 < tmax ) tmax = t1;
		if ( tmin > tmax ) return -1.0f;
	}
	return tmin * Distance( start, end );
}

static qboolean HO_Alive( gentity_t *e ) {
	return e->inuse && e->client && e->ghoul2 && e->r.linked && e->health > 0 && !( e->s.eFlags & EF_DEAD ) &&
		e->client->sess.sessionTeam != TEAM_SPECTATOR;
}

static void HO_Live( void ) {
	static const float heights[] = { -16.0f, 0.0f, 16.0f, 30.0f };
	static const float sides[] = { -6.0f, 0.0f, 6.0f };
	int i, j, w, shots[2] = { 0, 0 }, changed[2] = { 0, 0 }, corpse[2] = { 0, 0 }, farEnd[2][2] = { { 0, 0 }, { 0, 0 } };
	int exactRays[2] = { 0, 0 }, exactWrong[2][2] = { { 0, 0 }, { 0, 0 } }, pairs = 0;
	int locShots[2] = { 0, 0 }, locDiff[2][2] = { { 0, 0 }, { 0, 0 } }, headDiff[2][2] = { { 0, 0 }, { 0, 0 } };
	int dmgDiff[2][2][2];	/* [weapon][table 2, table 1][setting]: the damage differs from the centre line's */

	memset( dmgDiff, 0, sizeof( dmgDiff ) );

	for ( i = 0; i < level.maxclients; i++ ) {
		gentity_t *s = &g_entities[i];
		vec3_t eye;

		if ( !HO_Alive( s ) ) continue;
		VectorCopy( s->client->ps.origin, eye );
		eye[2] += s->client->ps.viewheight;
		for ( j = 0; j < level.maxclients; j++ ) {
			gentity_t *t = &g_entities[j], *cluster[8];
			vec3_t fwd, right, up = { 0.0f, 0.0f, 1.0f };
			trace_t tr;
			int k, n = 0, h, sd;
			float dist;

			if ( j == i || !HO_Alive( t ) ) continue;
			VectorSubtract( t->r.currentOrigin, eye, fwd );
			dist = VectorNormalize( fwd );
			if ( dist > 1500.0f ) continue;
			trap->Trace( &tr, eye, NULL, NULL, t->r.currentOrigin, i, HO_WORLD_MASK, qfalse, 0, 0 );
			if ( tr.fraction < 1.0f ) continue;	/* not in sight */
			pairs++;
			/* the bodies near the target: it, and anyone (or any corpse) within 64 units */
			for ( k = 0; k < level.maxclients && n < (int)ARRAY_LEN( cluster ); k++ ) {
				gentity_t *c = &g_entities[k];
				if ( k == i || !c->inuse || !c->client || !c->ghoul2 || !c->r.linked ) continue;
				if ( k != j && Distance( c->r.currentOrigin, t->r.currentOrigin ) > 64.0f ) continue;
				cluster[n++] = c;
			}
			VectorSet( right, -fwd[1], fwd[0], 0.0f );
			VectorNormalize( right );
			for ( h = 0; h < (int)ARRAY_LEN( heights ); h++ ) {
				for ( sd = 0; sd < (int)ARRAY_LEN( sides ); sd++ ) {
					vec3_t aim, dir, end;

					VectorMA( t->r.currentOrigin, sides[sd], right, aim );
					VectorMA( aim, heights[h], up, aim );
					VectorSubtract( aim, eye, dir );
					VectorNormalize( dir );
					VectorMA( aim, 256.0f, dir, end );
					for ( w = 0; w < (int)ARRAY_LEN( hoWeapons ); w++ ) {
						const hoWeapon_t *wp = &hoWeapons[w];
						hoResult_t r0, r1, rx;
						int exact, m, loc[3] = { -1, -1, -1 };
						float exactFraction, along[2], L = Distance( eye, end );
						qboolean far0, far1;

						hoStep = wp->flies ? HO_RocketStep() : 0.0f;
						hoPass = i;
						trap->Cvar_Set( "sv_g2HitOrder", "0" );
						HO_Trace( &r0, eye, end, wp->size, MASK_SHOT, HO_G2FLAGS );
						trap->Cvar_Set( "sv_g2HitOrder", "1" );
						HO_Trace( &r1, eye, end, wp->size, MASK_SHOT, HO_G2FLAGS );
						exact = HO_Reference( eye, end, wp->size, cluster, n, &exactFraction, qtrue, NULL );
						/* the centre line through the whole scene, for its body part */
						trap->Cvar_Set( "sv_g2HitOrder", "0" );
						HO_Trace( &rx, eye, end, 0.0f, MASK_SHOT, HO_G2FLAGS & ~G2TRFLAG_THICK );
						hoPass = ENTITYNUM_NONE;
						if ( r0.entityNum == r1.entityNum && r0.entityNum == rx.entityNum && r0.entityNum < MAX_CLIENTS &&
							!( g_entities[r0.entityNum].s.eFlags & EF_DEAD ) ) {
							gentity_t *v = &g_entities[r0.entityNum];
							loc[0] = HO_HitLoc( v, &r0 );
							loc[1] = HO_HitLoc( v, &r1 );
							loc[2] = HO_HitLoc( v, &rx );
							locShots[w]++;
							for ( m = 0; m < 2; m++ ) {
								int tb;

								if ( loc[m] != loc[2] ) locDiff[w][m]++;
								if ( ( loc[m] == HL_HEAD ) != ( loc[2] == HL_HEAD ) ) headDiff[w][m]++;
								for ( tb = 0; tb < 2; tb++ ) {
									if ( HO_Damage( v, m ? &r1 : &r0, wp, 2 - tb ) != HO_Damage( v, &rx, wp, 2 - tb ) ) dmgDiff[w][tb][m]++;
								}
							}
						}
						shots[w]++;
						along[0] = HO_Along( eye, end, r0.endpos );
						along[1] = HO_Along( eye, end, r1.endpos );
						far0 = far1 = qfalse;
						if ( HO_IsTarget( exact, cluster, n ) ) {
							exactRays[w]++;
							for ( m = 0; m < 2; m++ ) {
								const hoResult_t *r = m ? &r1 : &r0;
								if ( r->entityNum != exact ) exactWrong[w][m]++;
								else if ( fabsf( along[m] - exactFraction ) * L > 16.0f ) {
									farEnd[w][m]++;
									if ( m ) far1 = qtrue; else far0 = qtrue;
								}
							}
						}
						if ( r0.entityNum != r1.entityNum ) {
							changed[w]++;
							if ( r0.entityNum < MAX_CLIENTS && ( g_entities[r0.entityNum].s.eFlags & EF_DEAD ) ) corpse[w]++;
						}
						if ( ( r0.entityNum != r1.entityNum || far0 != far1 || loc[0] != loc[1] ) && hoLiveExamples < HO_LIVE_EXAMPLES ) {
							hoLiveExamples++;
							trap->Print( "HITORDER_LIVE_EXAMPLE map=%s weapon=%s shooter=%d eye=%.1f,%.1f,%.1f aim=%d end=%.1f,%.1f,%.1f "
								"g2HitOrder0=%d@%.1f,%.1f,%.1f g2HitOrder1=%d@%.1f,%.1f,%.1f exact=%d,f%.4f loc0=%d loc1=%d locx=%d\n",
								level.mapname, wp->name, i, eye[0], eye[1], eye[2], j, end[0], end[1], end[2],
								r0.entityNum, r0.endpos[0], r0.endpos[1], r0.endpos[2],
								r1.entityNum, r1.endpos[0], r1.endpos[1], r1.endpos[2], exact, exactFraction,
								loc[0], loc[1], loc[2] );
							for ( k = 0; k < n; k++ ) {
								gentity_t *c = cluster[k];
								trap->Print( "HITORDER_LIVE_BODY ent=%d origin=%.1f,%.1f,%.1f yaw=%.0f maxs_z=%.0f legs=%d torso=%d dead=%d\n",
									c->s.number, c->r.currentOrigin[0], c->r.currentOrigin[1], c->r.currentOrigin[2],
									c->s.apos.trBase[YAW], c->r.maxs[2], c->client->ps.legsAnim, c->client->ps.torsoAnim,
									( c->s.eFlags & EF_DEAD ) ? 1 : 0 );
							}
						}
					}
				}
			}
		}
	}
	hoStep = 0.0f;
	for ( w = 0; w < (int)ARRAY_LEN( hoWeapons ); w++ ) {
		trap->Print( "HITORDER_LIVE map=%s weapon=%s pairs=%d shots=%d victim_changed=%d stock_hit_corpse=%d exact_rays=%d "
			"exact_wrong0=%d exact_wrong1=%d end_off_body0=%d end_off_body1=%d loc_shots=%d loc_diff0=%d loc_diff1=%d "
			"head_diff0=%d head_diff1=%d dmg2_diff0=%d dmg2_diff1=%d dmg1_diff0=%d dmg1_diff1=%d\n", level.mapname, hoWeapons[w].name, pairs,
			shots[w], changed[w], corpse[w], exactRays[w], exactWrong[w][0], exactWrong[w][1], farEnd[w][0], farEnd[w][1],
			locShots[w], locDiff[w][0], locDiff[w][1], headDiff[w][0], headDiff[w][1],
			dmgDiff[w][0][0], dmgDiff[w][0][1], dmgDiff[w][1][0], dmgDiff[w][1][1] );
	}
}

/* show: held scenes for in-game pictures (tools/hit_order_shots.py).

     hitorder show place <endpoint|touch|corner|corpse|damage> <a> <b> <x> <y> <z>
     hitorder show shoot
     hitorder show draw
     hitorder show cam <side|eye|top|tri>

   place sets bot_movebench_hold 1, so the bots send no input: they stand in
   their real idle animation, and a dead bot stays dead (the runner sets
   g_forcerespawn 0). The corpse is a real one: B is killed where it is and its
   body moved beside A. So the client draws the same model in the same
   animation the server traces, which is not true of the one-frame fixtures
   above. Run corpse last:
   B is not brought back.

   shoot searches a grid for the shot where the two settings differ most in
   the way the case is about (for touch and corpse, with B at each of its
   three spots beside A, leaving B at the best); draw draws it with test
   lines for 15 seconds:
   white the shot, orange stock's hit point, blue the fix's (each a small cross
   with a pin above it), yellow the bodies' boxes. cam moves the first
   spectator to look at it. */
#define HO_SHOW_LINE_MS	15000
enum { HO_SHOW_ENDPOINT, HO_SHOW_TOUCH, HO_SHOW_CORNER, HO_SHOW_CORPSE, HO_SHOW_DAMAGE, HO_SHOW_CASES };
static const char *hoShowCases[HO_SHOW_CASES] = { "endpoint", "touch", "corner", "corpse", "damage" };
static int hoShowCase = -1, hoShowA = -1, hoShowB = -1;
static vec3_t hoShowFrom, hoShowD, hoShowT, hoShowEdge, hoShowStart, hoShowEnd, hoShowFocus;
static qboolean hoShowShot, hoShowTwo;
static vec3_t hoShowStock, hoShowFix;
/* the triangle stock's hit was taken from (engine lab debug sv_g2DebugTri), and where its plane meets the shot */
static qboolean hoShowTriOk, hoShowFixTriOk;
static vec3_t hoShowTri[3], hoShowTriHit, hoShowFixTri[3], hoShowFixTriHit;

extern void G_TestLine( vec3_t start, vec3_t end, int color, int time );

static void HO_ShowLine( const vec3_t a, const vec3_t b, int color ) {
	G_TestLine( (float *)a, (float *)b, color, HO_SHOW_LINE_MS );
}

/* color: the saber colour index CG_TestLine takes, 0 white */
static void HO_ShowMark( const vec3_t p, int color ) {
	vec3_t a, b;
	int i;

	for ( i = 0; i < 3; i++ ) {
		VectorCopy( p, a );
		VectorCopy( p, b );
		a[i] -= 6.0f;
		b[i] += 6.0f;
		HO_ShowLine( a, b, color );
	}
	VectorCopy( p, b );
	b[2] += 48.0f;
	HO_ShowLine( p, b, color );
}

static void HO_ShowBox( gentity_t *ent, int color ) {
	static const int edges[12][2] = { { 0, 1 }, { 1, 3 }, { 3, 2 }, { 2, 0 }, { 4, 5 }, { 5, 7 }, { 7, 6 }, { 6, 4 },
		{ 0, 4 }, { 1, 5 }, { 2, 6 }, { 3, 7 } };
	vec3_t lo, hi, c[8];
	int i;

	VectorAdd( ent->r.currentOrigin, ent->r.mins, lo );
	VectorAdd( ent->r.currentOrigin, ent->r.maxs, hi );
	for ( i = 0; i < 8; i++ ) {
		VectorSet( c[i], i & 1 ? hi[0] : lo[0], i & 2 ? hi[1] : lo[1], i & 4 ? hi[2] : lo[2] );
	}
	for ( i = 0; i < 12; i++ ) {
		HO_ShowLine( c[edges[i][0]], c[edges[i][1]], color );
	}
}

/* Moves a client and keeps its box (a corpse keeps its short one). */
static void HO_ShowMove( gentity_t *ent, const vec3_t origin, float yaw ) {
	vec3_t angles;

	trap->UnlinkEntity( (sharedEntity_t *)ent );
	G_SetOrigin( ent, (float *)origin );
	VectorCopy( origin, ent->client->ps.origin );
	VectorClear( ent->client->ps.velocity );
	ent->client->ps.eFlags ^= EF_TELEPORT_BIT;
	VectorSet( angles, 0.0f, yaw, 0.0f );
	SetClientViewAngle( ent, angles );
	trap->LinkEntity( (sharedEntity_t *)ent );
}

static void HO_ShowScene( const char *what, gentity_t *ent ) {
	trap->Print( "HITORDER_SHOW_BODY case=%s %s=%d origin=%.1f,%.1f,%.1f yaw=%.0f mins=%.0f,%.0f,%.0f maxs=%.0f,%.0f,%.0f "
		"dead=%d legsAnim=%d torsoAnim=%d\n", hoShowCases[hoShowCase], what, ent->s.number, ent->r.currentOrigin[0],
		ent->r.currentOrigin[1], ent->r.currentOrigin[2], ent->client->ps.viewangles[YAW], ent->r.mins[0], ent->r.mins[1],
		ent->r.mins[2], ent->r.maxs[0], ent->r.maxs[1], ent->r.maxs[2], ( ent->s.eFlags & EF_DEAD ) ? 1 : 0,
		ent->client->ps.legsAnim, ent->client->ps.torsoAnim );
}

/* where B goes beside A, as the corpse and touch fixtures put it: x, y offset and yaw */
static const float hoCorpseSpots[3][3] = { { 18.0f, 0.0f, 90.0f }, { 0.0f, -16.0f, 0.0f }, { -14.0f, 12.0f, 225.0f } };
static const float hoTouchSpots[3][3] = { { 31.0f, 0.0f, 90.0f }, { 0.0f, 31.0f, 180.0f }, { -31.0f, 14.0f, 0.0f } };

static void HO_ShowPlace( int which, gentity_t *a, gentity_t *b, vec3_t from ) {
	float D, gap;
	vec3_t center;
	int i, mirror;

	trap->Cvar_Set( "bot_movebench_hold", "1" );
	hoShowCase = which;
	hoShowA = a->s.number;
	hoShowB = b->s.number;
	hoShowShot = qfalse;
	if ( !HO_Stand( from, a->s.number ) ) {
		trap->Print( "HITORDER_SHOW_FAIL case=%s no standing spot at %.1f,%.1f,%.1f (%s)\n", hoShowCases[which],
			from[0], from[1], from[2], hoStandWhy );
		hoShowCase = -1;
		return;
	}
	if ( which == HO_SHOW_CORNER ) {
		if ( !HO_FindCorner( from, 8.0f, a->s.number, hoShowD, hoShowT, hoShowEdge, center, &D, &gap ) ) {
			trap->Print( "HITORDER_SHOW_FAIL case=corner no usable wall end near %.1f,%.1f,%.1f\n", from[0], from[1], from[2] );
			hoShowCase = -1;
			return;
		}
		VectorCopy( center, from );
		trap->Print( "HITORDER_SHOW_CORNER edge=%.1f,%.1f,%.1f wall_normal=%.0f,%.0f along=%.0f,%.0f gap=%.1f\n",
			hoShowEdge[0], hoShowEdge[1], hoShowEdge[2], -hoShowD[0], -hoShowD[1], hoShowT[0], hoShowT[1], gap );
	}
	VectorCopy( from, hoShowFrom );
	HO_ShowMove( a, from, 0.0f );
	HO_ShowScene( "a", a );

	if ( which == HO_SHOW_TOUCH || which == HO_SHOW_CORPSE ) {
		const float (*spots)[3] = which == HO_SHOW_TOUCH ? hoTouchSpots : hoCorpseSpots;
		vec3_t mins, maxs, spot;

		if ( which == HO_SHOW_CORPSE && b->health > 0 ) {
			/* a real death where B stands, then the body moved */
			G_Damage( b, NULL, NULL, NULL, NULL, 99999, DAMAGE_NO_PROTECTION | DAMAGE_NO_ARMOR, MOD_SUICIDE );
		}
		VectorCopy( b->r.mins, mins );
		VectorCopy( b->r.maxs, maxs );
		for ( i = 0; i < 3; i++ ) {
			for ( mirror = 0; mirror < 4; mirror++ ) {
				VectorSet( spot, from[0] + ( mirror & 1 ? -1.0f : 1.0f ) * spots[i][0],
					from[1] + ( mirror & 2 ? -1.0f : 1.0f ) * spots[i][1], from[2] );
				if ( HO_ClearBox( spot, mins, maxs, b->s.number ) ) break;
			}
			if ( mirror < 4 ) break;
		}
		if ( i == 3 ) {
			trap->Print( "HITORDER_SHOW_FAIL case=%s B's box is in solid at every spot\n", hoShowCases[which] );
			hoShowCase = -1;
			return;
		}
		HO_ShowMove( b, spot, spots[i][2] );
		HO_ShowScene( "b", b );
	}
	trap->Print( "HITORDER_SHOW_PLACED case=%s from=%.1f,%.1f,%.1f\n", hoShowCases[which], from[0], from[1], from[2] );
}

/* the shortest distance between the line through s along unit d and the segment a-b */
static float HO_LineSegDist( const vec3_t s, const vec3_t d, const vec3_t a, const vec3_t b ) {
	vec3_t e, w, p, q;
	float best = 1e9f;
	int k;

	VectorSubtract( b, a, e );
	for ( k = 0; k <= 64; k++ ) {	/* sampled: the triangles are a few units across */
		float t, dist;
		VectorMA( a, k / 64.0f, e, p );
		VectorSubtract( p, s, w );
		t = DotProduct( w, d );
		VectorMA( s, t, d, q );
		dist = Distance( p, q );
		if ( dist < best ) best = dist;
	}
	return best;
}

/* The fix's triangle: the same shot with sv_g2HitOrder 1. The fix runs the radius test and then the exact
   centre-line test (radius 0); the engine publishes after each, so the cvar ends with the centre-line test's
   nearest triangle, if that test found one. Prints HITORDER_SHOW_TRI_FIX. */
static void HO_ShowFixTriangle( gentity_t *a, const hoWeapon_t *weapon, const vec3_t start, const vec3_t end ) {
	char buf[MAX_CVAR_VALUE_STRING], surf[MAX_QPATH];
	hoResult_t rt;
	int surface = -1, poly = -1, count = 0, n;
	float along;

	hoShowFixTriOk = qfalse;
	trap->Cvar_Set( "sv_g2DebugTriOut", "" );
	trap->Cvar_Set( "sv_g2DebugTri", "1" );
	trap->Cvar_Set( "sv_g2HitOrder", "1" );
	hoStep = weapon->flies ? HO_RocketStep() : 0.0f;
	HO_Trace( &rt, start, end, weapon->size, MASK_SHOT, HO_G2FLAGS );
	hoStep = 0.0f;
	trap->Cvar_Set( "sv_g2DebugTri", "0" );
	trap->Cvar_Set( "sv_g2HitOrder", "0" );
	trap->Cvar_VariableStringBuffer( "sv_g2DebugTriOut", buf, sizeof( buf ) );
	n = sscanf( buf, "%d %d %d %f %f %f %f %f %f %f %f %f %f %f %f", &surface, &poly, &count,
		&hoShowFixTri[0][0], &hoShowFixTri[0][1], &hoShowFixTri[0][2], &hoShowFixTri[1][0], &hoShowFixTri[1][1],
		&hoShowFixTri[1][2], &hoShowFixTri[2][0], &hoShowFixTri[2][1], &hoShowFixTri[2][2], &hoShowFixTriHit[0],
		&hoShowFixTriHit[1], &hoShowFixTriHit[2] );
	/* the published point must be the fix's end point, or it was the radius test's */
	if ( n != 15 || rt.entityNum != a->s.number || Distance( hoShowFixTriHit, rt.endpos ) > 0.5f ) {
		trap->Print( "HITORDER_SHOW_TRI_FIX case=%s none (%s)\n", hoShowCases[hoShowCase], buf[0] ? buf : "no record" );
		return;
	}
	hoShowFixTriOk = qtrue;
	surf[0] = 0;
	trap->G2API_GetSurfaceName( a->ghoul2, surface, 0, surf );
	along = HO_Along( start, end, hoShowFixTriHit ) * Distance( start, end );
	trap->Print( "HITORDER_SHOW_TRI_FIX case=%s surface=%s surf=%d poly=%d records=%d a=%.2f,%.2f,%.2f b=%.2f,%.2f,%.2f "
		"c=%.2f,%.2f,%.2f hit=%.2f,%.2f,%.2f along=%.1f fix_end=%.2f,%.2f,%.2f\n",
		hoShowCases[hoShowCase], surf[0] ? surf : "?", surface, poly, count,
		hoShowFixTri[0][0], hoShowFixTri[0][1], hoShowFixTri[0][2], hoShowFixTri[1][0], hoShowFixTri[1][1], hoShowFixTri[1][2],
		hoShowFixTri[2][0], hoShowFixTri[2][1], hoShowFixTri[2][2], hoShowFixTriHit[0], hoShowFixTriHit[1], hoShowFixTriHit[2],
		along, rt.endpos[0], rt.endpos[1], rt.endpos[2] );
}

/* Asks the engine (sv_g2DebugTri) which triangle stock's radius test took for this shot, by tracing it once more
   with the cvar at 0. Fills hoShowTri / hoShowTriHit and prints HITORDER_SHOW_TRI. */
static void HO_ShowTriangle( gentity_t *a, const hoWeapon_t *weapon, const vec3_t start, const vec3_t end ) {
	char buf[MAX_CVAR_VALUE_STRING], surf[MAX_QPATH];
	hoResult_t rt;
	int surface = -1, poly = -1, count = 0, n;
	vec3_t d, ab, ac, nrm, c;
	float gap, along, plane;
	qboolean pierces = qfalse;

	hoShowTriOk = qfalse;
	trap->Cvar_Set( "sv_g2DebugTriOut", "" );
	trap->Cvar_Set( "sv_g2DebugTri", "1" );
	trap->Cvar_Set( "sv_g2HitOrder", "0" );
	hoStep = weapon->flies ? HO_RocketStep() : 0.0f;
	HO_Trace( &rt, start, end, weapon->size, MASK_SHOT, HO_G2FLAGS );
	hoStep = 0.0f;
	trap->Cvar_Set( "sv_g2DebugTri", "0" );
	trap->Cvar_VariableStringBuffer( "sv_g2DebugTriOut", buf, sizeof( buf ) );
	n = sscanf( buf, "%d %d %d %f %f %f %f %f %f %f %f %f %f %f %f", &surface, &poly, &count,
		&hoShowTri[0][0], &hoShowTri[0][1], &hoShowTri[0][2], &hoShowTri[1][0], &hoShowTri[1][1], &hoShowTri[1][2],
		&hoShowTri[2][0], &hoShowTri[2][1], &hoShowTri[2][2], &hoShowTriHit[0], &hoShowTriHit[1], &hoShowTriHit[2] );
	if ( n != 15 || rt.entityNum != a->s.number ) {
		trap->Print( "HITORDER_SHOW_TRI case=%s none (%s)\n", hoShowCases[hoShowCase], buf[0] ? buf : "no record published" );
		return;
	}
	hoShowTriOk = qtrue;
	surf[0] = 0;
	trap->G2API_GetSurfaceName( a->ghoul2, surface, 0, surf );
	VectorSubtract( end, start, d );
	VectorNormalize( d );
	/* does the centre line pass through the triangle? (the plane point inside it) */
	VectorSubtract( hoShowTri[1], hoShowTri[0], ab );
	VectorSubtract( hoShowTri[2], hoShowTri[0], ac );
	CrossProduct( ab, ac, nrm );
	{
		int k;
		pierces = qtrue;
		for ( k = 0; k < 3; k++ ) {
			vec3_t e, w, cr;
			VectorSubtract( hoShowTri[( k + 1 ) % 3], hoShowTri[k], e );
			VectorSubtract( hoShowTriHit, hoShowTri[k], w );
			CrossProduct( e, w, cr );
			if ( DotProduct( cr, nrm ) < 0.0f ) pierces = qfalse;
		}
	}
	gap = pierces ? 0.0f : HO_LineSegDist( start, d, hoShowTri[0], hoShowTri[1] );
	if ( !pierces ) {
		float g1 = HO_LineSegDist( start, d, hoShowTri[1], hoShowTri[2] ), g2 = HO_LineSegDist( start, d, hoShowTri[2], hoShowTri[0] );
		if ( g1 < gap ) gap = g1;
		if ( g2 < gap ) gap = g2;
	}
	VectorAdd( hoShowTri[0], hoShowTri[1], c );
	VectorAdd( c, hoShowTri[2], c );
	VectorScale( c, 1.0f / 3.0f, c );
	along = HO_Along( start, end, hoShowTriHit ) * Distance( start, end );
	plane = Distance( c, hoShowTriHit );
	HO_ShowFixTriangle( a, weapon, start, end );
	trap->Print( "HITORDER_SHOW_TRI case=%s surface=%s surf=%d poly=%d records=%d a=%.2f,%.2f,%.2f b=%.2f,%.2f,%.2f "
		"c=%.2f,%.2f,%.2f plane_hit=%.2f,%.2f,%.2f along=%.1f pierces=%d gap=%.2f tri_to_plane_hit=%.1f stock_end=%.2f,%.2f,%.2f\n",
		hoShowCases[hoShowCase], surf[0] ? surf : "?", surface, poly, count, hoShowTri[0][0], hoShowTri[0][1], hoShowTri[0][2],
		hoShowTri[1][0], hoShowTri[1][1], hoShowTri[1][2], hoShowTri[2][0], hoShowTri[2][1], hoShowTri[2][2],
		hoShowTriHit[0], hoShowTriHit[1], hoShowTriHit[2], along, pierces ? 1 : 0, gap, plane,
		rt.endpos[0], rt.endpos[1], rt.endpos[2] );
}

static void HO_ShowShoot( void ) {
	gentity_t *a, *b, *targets[2];
	const hoWeapon_t *weapon;
	vec3_t shooters[16], up = { 0.0f, 0.0f, 1.0f };
	int numShooters = 0, numTargets, s, bestExact = ENTITYNUM_NONE, tries = 0, spot, numSpots, bestSpot = -1;
	float best = 0.0f, bestExactFraction = 1.0f;
	hoResult_t best0, best1;
	vec3_t bestStart, bestEnd, bestPlace;

	if ( hoShowCase < 0 ) {
		trap->Print( "HITORDER_SHOW_FAIL shoot: nothing placed\n" );
		return;
	}
	a = &g_entities[hoShowA];
	b = &g_entities[hoShowB];
	targets[0] = a;
	targets[1] = b;
	numTargets = ( hoShowCase == HO_SHOW_TOUCH || hoShowCase == HO_SHOW_CORPSE ) ? 2 : 1;
	weapon = &hoWeapons[( hoShowCase == HO_SHOW_TOUCH || hoShowCase == HO_SHOW_CORNER ) ? 1 : 0];
	hoLod = 0;
	hoPass = ENTITYNUM_NONE;
	hoStep = weapon->flies ? HO_RocketStep() : 0.0f;

	if ( hoShowCase == HO_SHOW_CORNER ) {
		static const float angles[] = { 15, 35, 55, 70, 80, 85, 88, 92, 95, 105, 120, 140 };
		for ( s = 0; s < (int)ARRAY_LEN( angles ); s++ ) {
			float r = DEG2RAD( angles[s] );
			VectorMA( hoShowEdge, -cosf( r ) * HO_SHOOTER_DIST, hoShowD, shooters[numShooters] );
			VectorMA( shooters[numShooters], sinf( r ) * HO_SHOOTER_DIST, hoShowT, shooters[numShooters] );
			shooters[numShooters][2] = hoShowFrom[2] + 16.0f;
			numShooters++;
		}
	}
	else {
		for ( s = 0; s < 360; s += 45 ) {
			float r = DEG2RAD( (float)s );
			VectorSet( shooters[numShooters], hoShowFrom[0] + cosf( r ) * HO_SHOOTER_DIST,
				hoShowFrom[1] + sinf( r ) * HO_SHOOTER_DIST, hoShowFrom[2] + 16.0f );
			numShooters++;
		}
	}

	/* touch and corpse: B at each of its spots in turn (the first clear mirror of each), the best kept */
	numSpots = numTargets == 2 ? 3 : 1;
	for ( spot = 0; spot < numSpots; spot++ ) {
		vec3_t place;

		VectorCopy( hoShowFrom, place );
		if ( numTargets == 2 ) {
			const float (*spots)[3] = hoShowCase == HO_SHOW_TOUCH ? hoTouchSpots : hoCorpseSpots;
			int mirror;

			for ( mirror = 0; mirror < 4; mirror++ ) {
				VectorSet( place, hoShowFrom[0] + ( mirror & 1 ? -1.0f : 1.0f ) * spots[spot][0],
					hoShowFrom[1] + ( mirror & 2 ? -1.0f : 1.0f ) * spots[spot][1], hoShowFrom[2] );
				if ( HO_ClearBox( place, b->r.mins, b->r.maxs, b->s.number ) ) break;
			}
			if ( mirror == 4 ) continue;
			HO_ShowMove( b, place, spots[spot][2] );
		}
		for ( s = 0; s < numShooters; s++ ) {
			vec3_t forward, right;
			float h, v;

			if ( trap->PointContents( shooters[s], ENTITYNUM_NONE ) & HO_WORLD_MASK ) continue;
			VectorSubtract( hoShowFrom, shooters[s], forward );
			forward[2] = 0.0f;
			VectorNormalize( forward );
			VectorSet( right, -forward[1], forward[0], 0.0f );
			for ( v = -39.0f; v < 50.0f; v += 2.0f ) {
				for ( h = -39.0f; h < 40.0f; h += 2.0f ) {
					vec3_t aim, dir, end;
					hoResult_t r0, r1;
					float score = 0.0f, exactFraction, len, along0, along1;
					int exact;

					VectorMA( hoShowFrom, h, right, aim );
					VectorMA( aim, v, up, aim );
					VectorSubtract( aim, shooters[s], dir );
					VectorNormalize( dir );
					VectorMA( aim, 256.0f, dir, end );
					trap->Cvar_Set( "sv_g2HitOrder", "1" );
					HO_Trace( &r1, shooters[s], end, weapon->size, MASK_SHOT, HO_G2FLAGS );
					trap->Cvar_Set( "sv_g2HitOrder", "0" );
					HO_Trace( &r0, shooters[s], end, weapon->size, MASK_SHOT, HO_G2FLAGS );
					tries++;
					len = Distance( shooters[s], end );
					along0 = HO_Along( shooters[s], end, r0.endpos ) * len;
					along1 = HO_Along( shooters[s], end, r1.endpos ) * len;
					/* the score without the exact reference first; the reference only for a new best */
					switch ( hoShowCase ) {
					case HO_SHOW_ENDPOINT:	/* one body; stock's end point far from where the shot meets it */
						if ( r0.entityNum == a->s.number && r1.entityNum == a->s.number )
							score = Distance( r0.endpos, r1.endpos );
						break;
					case HO_SHOW_TOUCH:		/* two bodies; stock takes the farther */
					case HO_SHOW_CORPSE:
						if ( r0.entityNum != r1.entityNum && HO_IsTarget( r0.entityNum, targets, 2 ) &&
							HO_IsTarget( r1.entityNum, targets, 2 ) && along1 < along0 )
							score = along0 - along1;
						break;
					case HO_SHOW_CORNER:	/* stock hits the body past the wall the fix stops at */
						if ( r0.entityNum == a->s.number && r1.entityNum == ENTITYNUM_WORLD )
							score = along0 - along1;
						break;
					case HO_SHOW_DAMAGE:	/* one body; stock's body part changes the damage (head first) */
						if ( r0.entityNum == a->s.number && r1.entityNum == a->s.number ) {
							int d0 = HO_Damage( a, &r0, weapon, -1 ), d1 = HO_Damage( a, &r1, weapon, -1 );

							if ( d0 != d1 )
								score = 100.0f * abs( d0 - d1 ) +
									( ( HO_HitLoc( a, &r0 ) == HL_HEAD ) != ( HO_HitLoc( a, &r1 ) == HL_HEAD ) ? 1000.0f : 0.0f ) +
									0.01f * Distance( r0.endpos, r1.endpos );
						}
						break;
					}
					if ( score <= best ) continue;
					exact = HO_Reference( shooters[s], end, weapon->size, targets, numTargets, &exactFraction, qtrue, NULL );
					if ( hoShowCase == HO_SHOW_ENDPOINT && exact != a->s.number ) continue;
					if ( hoShowCase == HO_SHOW_CORPSE && exact != r1.entityNum ) continue;
					if ( hoShowCase == HO_SHOW_CORNER && exact != ENTITYNUM_WORLD ) continue;
					if ( hoShowCase == HO_SHOW_DAMAGE ) {
						/* the shot's centre line must meet the same body part as the fix */
						hoResult_t rx;

						if ( exact != a->s.number ) continue;
						HO_Trace( &rx, shooters[s], end, 0.0f, MASK_SHOT, HO_G2FLAGS & ~G2TRFLAG_THICK );
						if ( rx.entityNum != a->s.number || HO_HitLoc( a, &rx ) != HO_HitLoc( a, &r1 ) ) continue;
					}
					best = score;
					best0 = r0;
					best1 = r1;
					bestExact = exact;
					bestExactFraction = exactFraction;
					bestSpot = spot;
					VectorCopy( place, bestPlace );
					VectorCopy( shooters[s], bestStart );
					VectorCopy( end, bestEnd );
				}
			}
		}
	}
	if ( numTargets == 2 && bestSpot >= 0 ) {
		const float (*spots)[3] = hoShowCase == HO_SHOW_TOUCH ? hoTouchSpots : hoCorpseSpots;
		HO_ShowMove( b, bestPlace, spots[bestSpot][2] );
		HO_ShowScene( "b", b );
	}
	trap->Cvar_Set( "sv_g2HitOrder", "0" );
	hoStep = 0.0f;
	if ( best <= 0.0f ) {
		trap->Print( "HITORDER_SHOW_FAIL case=%s weapon=%s no shot of %d differs that way\n", hoShowCases[hoShowCase],
			weapon->name, tries );
		return;
	}
	hoShowShot = qtrue;
	hoShowTwo = numTargets == 2;
	hoShowTriOk = qfalse;
	if ( best0.entityNum == a->s.number && ( hoShowCase == HO_SHOW_ENDPOINT || hoShowCase == HO_SHOW_DAMAGE ) )
		HO_ShowTriangle( a, weapon, bestStart, bestEnd );
	VectorCopy( bestStart, hoShowStart );
	VectorCopy( bestEnd, hoShowEnd );
	VectorCopy( best0.endpos, hoShowStock );
	VectorCopy( best1.endpos, hoShowFix );
	VectorAdd( best0.endpos, best1.endpos, hoShowFocus );
	VectorScale( hoShowFocus, 0.5f, hoShowFocus );
	{
		float len = Distance( bestStart, bestEnd );
		trap->Print( "HITORDER_SHOW case=%s weapon=%s tries=%d start=%.1f,%.1f,%.1f end=%.1f,%.1f,%.1f "
			"stock=%s@%.1f,%.1f,%.1f,along%.1f fix=%s@%.1f,%.1f,%.1f,along%.1f exact=%s,along%.1f score=%.1f "
			"stock_loc=%d fix_loc=%d stock_dmg=%d fix_dmg=%d stock_dmg1=%d fix_dmg1=%d dmg_table=%d box_along=%.2f\n",
			hoShowCases[hoShowCase], weapon->name, tries, bestStart[0], bestStart[1], bestStart[2], bestEnd[0], bestEnd[1], bestEnd[2],
			HO_Name( best0.entityNum ), best0.endpos[0], best0.endpos[1], best0.endpos[2], HO_Along( bestStart, bestEnd, best0.endpos ) * len,
			HO_Name( best1.entityNum ), best1.endpos[0], best1.endpos[1], best1.endpos[2], HO_Along( bestStart, bestEnd, best1.endpos ) * len,
			HO_Name( bestExact ), bestExactFraction * len, best,
			best0.entityNum < MAX_CLIENTS ? HO_HitLoc( &g_entities[best0.entityNum], &best0 ) : -1,
			best1.entityNum < MAX_CLIENTS ? HO_HitLoc( &g_entities[best1.entityNum], &best1 ) : -1,
			best0.entityNum < MAX_CLIENTS ? HO_Damage( &g_entities[best0.entityNum], &best0, weapon, -1 ) : -1,
			best1.entityNum < MAX_CLIENTS ? HO_Damage( &g_entities[best1.entityNum], &best1, weapon, -1 ) : -1,
			best0.entityNum < MAX_CLIENTS ? HO_Damage( &g_entities[best0.entityNum], &best0, weapon, 1 ) : -1,
			best1.entityNum < MAX_CLIENTS ? HO_Damage( &g_entities[best1.entityNum], &best1, weapon, 1 ) : -1,
			g_locationBasedDamage.integer, HO_BoxAlong( bestStart, bestEnd, weapon->size, a ) );
	}
}

/* Drawn by its own command, not by shoot: the search can hold the server for
   seconds, and the frames it then catches up free the test lines' temp
   entities (EVENT_VALID_MSEC) before any snapshot carries them. */
static void HO_ShowDraw( void ) {
	if ( !hoShowShot ) {
		trap->Print( "HITORDER_SHOW_FAIL draw: no shot\n" );
		return;
	}
	HO_ShowLine( hoShowStart, hoShowEnd, 0 );
	HO_ShowMark( hoShowStock, SABER_ORANGE );
	HO_ShowMark( hoShowFix, SABER_BLUE );
	HO_ShowBox( &g_entities[hoShowA], SABER_YELLOW );
	if ( hoShowTwo ) HO_ShowBox( &g_entities[hoShowB], SABER_YELLOW );
	if ( hoShowTriOk ) {
		int k;
		for ( k = 0; k < 3; k++ ) {
			HO_ShowLine( hoShowTri[k], hoShowTri[( k + 1 ) % 3], SABER_GREEN );
			HO_ShowLine( hoShowTri[k], hoShowTriHit, SABER_PURPLE );	/* in the triangle's plane */
		}
	}
	trap->Print( "HITORDER_SHOW_DRAWN case=%s\n", hoShowCases[hoShowCase] );
}

static void HO_ShowCam( const char *view ) {
	gentity_t *cam = NULL;
	vec3_t dir, perp, pos, look, angles, up = { 0.0f, 0.0f, 1.0f };
	trace_t tr;
	int i, side;

	for ( i = 0; i < level.maxclients; i++ ) {
		gentity_t *e = &g_entities[i];
		if ( e->inuse && e->client && !( e->r.svFlags & SVF_BOT ) && e->client->sess.sessionTeam == TEAM_SPECTATOR ) {
			cam = e;
			break;
		}
	}
	if ( !cam || !hoShowShot ) {
		trap->Print( "HITORDER_SHOW_FAIL cam: %s\n", cam ? "no shot drawn" : "no spectator" );
		return;
	}
	VectorSubtract( hoShowEnd, hoShowStart, dir );
	dir[2] = 0.0f;
	VectorNormalize( dir );
	VectorSet( perp, -dir[1], dir[0], 0.0f );
	VectorCopy( hoShowFocus, look );
	if ( !Q_stricmp( view, "tri" ) ) {
		if ( !hoShowTriOk ) {
			trap->Print( "HITORDER_SHOW_FAIL cam: no triangle\n" );
			return;
		}
		/* between the triangle and the plane point, from the side of the shot away from the body */
		VectorAdd( hoShowTri[0], hoShowTri[1], look );
		VectorAdd( look, hoShowTri[2], look );
		VectorScale( look, 1.0f / 3.0f, look );
		VectorAdd( look, hoShowTriHit, look );
		VectorScale( look, 0.5f, look );
	}
	for ( side = 0; side < 2; side++ ) {
		float sign = side ? -1.0f : 1.0f;

		if ( !Q_stricmp( view, "tri" ) ) {
			float r = 18.0f + 0.6f * Distance( hoShowTriHit, look );
			vec3_t away;
			VectorSubtract( look, g_entities[hoShowA].r.currentOrigin, away );
			away[2] = 0.0f;
			if ( DotProduct( away, perp ) < 0.0f ) sign = -sign;	/* side 0: the side of the shot away from the body */
			VectorMA( look, r * sign, perp, pos );
			VectorMA( pos, -0.35f * r, dir, pos );
			pos[2] = look[2] + 0.25f * r;
		}
		else if ( !Q_stricmp( view, "eye" ) ) {
			VectorMA( hoShowStart, -48.0f, dir, pos );
			VectorMA( pos, 18.0f * sign, perp, pos );
			VectorMA( pos, 10.0f, up, pos );
		}
		else if ( !Q_stricmp( view, "top" ) ) {
			VectorMA( look, 150.0f, up, pos );
			VectorMA( pos, -70.0f, dir, pos );
			VectorMA( pos, 30.0f * sign, perp, pos );
		}
		else {
			VectorMA( look, 120.0f * sign, perp, pos );
			VectorMA( pos, -30.0f, dir, pos );
			pos[2] = look[2] + 20.0f;
		}
		trap->Trace( &tr, look, NULL, NULL, pos, ENTITYNUM_NONE, HO_WORLD_MASK, qfalse, 0, 0 );
		if ( tr.fraction >= 1.0f && !tr.startsolid ) break;
	}
	if ( side == 2 ) {
		/* both sides blocked: come in short of the wall */
		vec3_t to;
		VectorSubtract( pos, look, to );
		VectorMA( look, tr.fraction * 0.85f, to, pos );
	}
	{
		vec3_t to;
		VectorSubtract( look, pos, to );
		vectoangles( to, angles );
	}
	angles[ROLL] = 0.0f;
	{
		/* the view is the origin plus the eye height */
		vec3_t origin;
		VectorCopy( pos, origin );
		origin[2] -= cam->client->ps.viewheight;
		HO_ShowMove( cam, origin, 0.0f );
	}
	SetClientViewAngle( cam, angles );
	trap->Print( "HITORDER_SHOW_CAM case=%s view=%s client=%d pos=%.1f,%.1f,%.1f angles=%.1f,%.1f look=%.1f,%.1f,%.1f side=%d\n",
		hoShowCases[hoShowCase], view, cam->s.number, pos[0], pos[1], pos[2], angles[PITCH], angles[YAW],
		look[0], look[1], look[2], side );
}

static void HO_Show( void ) {
	char arg[MAX_TOKEN_CHARS];
	int i;

	trap->Argv( 2, arg, sizeof( arg ) );
	if ( !Q_stricmp( arg, "place" ) && trap->Argc() >= 8 ) {
		gentity_t *a, *b;
		vec3_t from;
		int which;

		trap->Argv( 3, arg, sizeof( arg ) );
		for ( which = 0; which < HO_SHOW_CASES; which++ ) {
			if ( !Q_stricmp( arg, hoShowCases[which] ) ) break;
		}
		trap->Argv( 4, arg, sizeof( arg ) );
		a = &g_entities[atoi( arg )];
		trap->Argv( 5, arg, sizeof( arg ) );
		b = &g_entities[atoi( arg )];
		for ( i = 0; i < 3; i++ ) {
			trap->Argv( 6 + i, arg, sizeof( arg ) );
			from[i] = (float)atof( arg );
		}
		if ( which == HO_SHOW_CASES || a == b || !a->inuse || !a->client || !a->ghoul2 || !b->inuse || !b->client || !b->ghoul2 ) {
			trap->Print( "HITORDER_SHOW_FAIL place: unknown case or clients\n" );
			return;
		}
		HO_ShowPlace( which, a, b, from );
		return;
	}
	if ( !Q_stricmp( arg, "shoot" ) ) {
		HO_ShowShoot();
		return;
	}
	if ( !Q_stricmp( arg, "draw" ) ) {
		HO_ShowDraw();
		return;
	}
	if ( !Q_stricmp( arg, "cam" ) && trap->Argc() >= 4 ) {
		trap->Argv( 3, arg, sizeof( arg ) );
		HO_ShowCam( arg );
		return;
	}
	trap->Print( "Usage: hitorder show place <endpoint|touch|corner|corpse|damage> <a> <b> <x> <y> <z>\n"
		"       hitorder show shoot\n"
		"       hitorder show draw\n"
		"       hitorder show cam <side|eye|top|tri>\n" );
}

void Svcmd_HitOrder_f( void ) {
	static const float offsets[][3] = { { 10.0f, 12.0f, 0.0f }, { 0.0f, 20.0f, 0.0f }, { 16.0f, 6.0f, 0.0f } };
	char arg[MAX_TOKEN_CHARS], saved[64];
	gentity_t *a, *b, *slot0 = &g_entities[0], *targets[2];
	vec3_t savedOrigin[3], savedMins[3], savedMaxs[3], savedAngles[3], from;
	qboolean unlinked[MAX_CLIENTS];
	gentity_t *used[3];
	float protrude = 8.0f;
	int i, legs, torso, numUsed;

	if ( trap->Argc() >= 2 ) {
		trap->Argv( 1, arg, sizeof( arg ) );
		if ( !Q_stricmp( arg, "live" ) ) {
			trap->Cvar_VariableStringBuffer( "sv_g2HitOrder", saved, sizeof( saved ) );
			HO_Live();
			trap->Cvar_Set( "sv_g2HitOrder", saved[0] ? saved : "0" );
			trap->Print( "HITORDER_DONE\n" );
			return;
		}
		if ( !Q_stricmp( arg, "show" ) ) {
			HO_Show();
			return;
		}
	}
	if ( trap->Argc() < 3 ) {
		trap->Print( "Usage: hitorder <clientA> <clientB> [lod:0-3] [protrude:0-15]\n"
			"       hitorder live\n"
			"       hitorder show ... (held scenes for pictures; hitorder show for usage)\n"
			"Compares sv_g2HitOrder 0 and 1 for disruptor and rocket shots. A and B should not be client 0;\n"
			"client 0, when present, is used for the slot0 fixture.\n" );
		return;
	}
	trap->Argv( 1, arg, sizeof( arg ) );
	a = &g_entities[atoi( arg )];
	trap->Argv( 2, arg, sizeof( arg ) );
	b = &g_entities[atoi( arg )];
	hoLod = 0;
	if ( trap->Argc() >= 4 ) {
		trap->Argv( 3, arg, sizeof( arg ) );
		hoLod = atoi( arg );
	}
	if ( trap->Argc() >= 5 ) {
		trap->Argv( 4, arg, sizeof( arg ) );
		protrude = (float)atof( arg );
	}
	if ( a == b || a - g_entities >= level.maxclients || b - g_entities >= level.maxclients ||
		!a->inuse || !a->client || !a->ghoul2 || !b->inuse || !b->client || !b->ghoul2 ) {
		trap->Print( "hitorder: need two different active clients with server Ghoul2 instances\n" );
		return;
	}
	trap->Cvar_VariableStringBuffer( "sv_g2HitOrder", saved, sizeof( saved ) );
	if ( !saved[0] ) {
		trap->Print( "hitorder: this engine has no sv_g2HitOrder\n" );
		return;
	}
	if ( a == slot0 || b == slot0 || !slot0->inuse || !slot0->client || !slot0->ghoul2 ) {
		slot0 = NULL;
	}

	used[0] = a;
	used[1] = b;
	used[2] = slot0;
	numUsed = slot0 ? 3 : 2;
	for ( i = 0; i < numUsed; i++ ) {
		VectorCopy( used[i]->r.currentOrigin, savedOrigin[i] );
		VectorCopy( used[i]->r.mins, savedMins[i] );
		VectorCopy( used[i]->r.maxs, savedMaxs[i] );
		VectorCopy( used[i]->s.apos.trBase, savedAngles[i] );
		HitCoverageSetPose( used[i], "stand", &legs, &torso );
	}
	/* every other linked client, and the ones used, out of the way */
	for ( i = 0; i < level.maxclients; i++ ) {
		gentity_t *ent = &g_entities[i];
		unlinked[i] = ent->inuse && ent->r.linked;
		if ( unlinked[i] ) trap->UnlinkEntity( (sharedEntity_t *)ent );
	}
	VectorCopy( savedOrigin[0], from );
	trap->Print( "HITORDER_BEGIN a=%d b=%d slot0=%d lod=%d protrude=%.1f from=%.1f,%.1f,%.1f sv_g2HitOrder=%s\n",
		a->s.number, b->s.number, slot0 ? 0 : -1, hoLod, protrude, from[0], from[1], from[2], saved );

	/* single: A alone where it stood */
	targets[0] = a;
	HO_Place( a, from, 0.0f );
	HO_RunCircle( "single", from, targets, 1 );
	HO_RunPointBlank( "pointblank", from, targets, 1 );
	trap->UnlinkEntity( (sharedEntity_t *)a );

	/* slot0: client 0 alone at the same spot */
	if ( slot0 ) {
		targets[0] = slot0;
		HO_Place( slot0, from, 0.0f );
		HO_RunCircle( "slot0", from, targets, 1 );
		trap->UnlinkEntity( (sharedEntity_t *)slot0 );
	}

	/* corner: A hugging the end of a wall near where A, B or client 0 stood */
	HO_Corner( a, savedOrigin, numUsed, protrude );

	/* overlap: A where it stood, B beside it (or mirrored), boxes overlapping */
	HO_Place( a, from, 0.0f );
	targets[0] = a;
	targets[1] = b;
	for ( i = 0; i < (int)ARRAY_LEN( offsets ); i++ ) {
		char name[32];
		vec3_t spot;
		int mirror;

		for ( mirror = 0; mirror < 4; mirror++ ) {
			VectorSet( spot, from[0] + ( mirror & 1 ? -1.0f : 1.0f ) * offsets[i][0],
				from[1] + ( mirror & 2 ? -1.0f : 1.0f ) * offsets[i][1], from[2] + offsets[i][2] );
			if ( HO_Clear( spot, b->s.number ) ) break;
		}
		Com_sprintf( name, sizeof( name ), "overlap%d", i );
		if ( mirror == 4 ) {
			trap->Print( "HITORDER_OVERLAP %s skipped: B's box is in solid at every mirror of %.0f,%.0f\n", name, offsets[i][0], offsets[i][1] );
			continue;
		}
		HO_Place( b, spot, 90.0f );
		trap->Print( "HITORDER_OVERLAP %s b_offset=%.0f,%.0f,%.0f\n", name, spot[0] - from[0], spot[1] - from[1], spot[2] - from[2] );
		HO_Scene( name, a, "stand" );
		HO_Scene( name, b, "stand" );
		HO_RunCircle( name, from, targets, 2 );
	}

	/* the situations play can produce */
	HO_Corpse( a, b, from );
	HO_Touch( "touch_stand", a, b, from, -1, "stand" );
	HO_Touch( "touch_run", a, b, from, BOTH_RUN1, "run" );
	if ( slot0 ) {
		HO_Touch( "touch0", a, slot0, from, -1, "stand" );
	}
	hoStep = 0.0f;

	for ( i = 0; i < numUsed; i++ ) {
		trap->UnlinkEntity( (sharedEntity_t *)used[i] );
		G_SetOrigin( used[i], savedOrigin[i] );
		VectorCopy( savedOrigin[i], used[i]->client->ps.origin );
		VectorCopy( savedMins[i], used[i]->r.mins );
		VectorCopy( savedMaxs[i], used[i]->r.maxs );
		VectorCopy( savedAngles[i], used[i]->s.apos.trBase );
	}
	for ( i = 0; i < level.maxclients; i++ ) {
		if ( unlinked[i] ) trap->LinkEntity( (sharedEntity_t *)&g_entities[i] );
	}
	trap->Cvar_Set( "sv_g2HitOrder", saved );
	trap->Print( "HITORDER_DONE\n" );
}
