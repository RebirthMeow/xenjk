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
  overlapN     A and B with overlapping boxes, B at one of three offsets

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
} hoWeapon_t;

static const hoWeapon_t hoWeapons[] = {
	{ "disruptor",	0.0f },	/* g_weapon.c WP_DisruptorMainFire: NULL mins/maxs */
	{ "rocket",		3.0f },	/* g_weapon.c ROCKET_SIZE */
};

typedef struct {
	int		entityNum;
	float	fraction;
	vec3_t	endpos;
	qboolean startsolid;
} hoResult_t;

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
	int examples;
} hoCounts_t;

static int hoLod;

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
	vec3_t mins, maxs;

	VectorSet( mins, -size, -size, -size );
	VectorSet( maxs, size, size, size );
	trap->Trace( &tr, start, size > 0.0f ? mins : NULL, size > 0.0f ? maxs : NULL, end,
		ENTITYNUM_NONE, mask, qfalse, flags, flags ? hoLod : 0 );
	r->entityNum = tr.entityNum;
	r->fraction = tr.fraction;
	r->startsolid = tr.startsolid;
	VectorCopy( tr.endpos, r->endpos );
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
		"exact_farther0=%d exact_farther1=%d\n",
		fixture, weapon->name, shooters, c->rays, c->hits0, c->hits1,
		c->victimChanged, c->endposChanged, c->fractionChanged,
		c->wrong0, c->wrong1, c->throughWorld0, c->throughWorld1, c->wrongTarget0, c->wrongTarget1,
		c->movedEnd0, c->movedEnd1, c->movedFar0, c->movedFar1, c->movedMax0, c->movedMax1,
		c->exactRays, c->exactWrong0, c->exactWrong1, c->exactFarther0, c->exactFarther1 );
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

void Svcmd_HitOrder_f( void ) {
	static const float offsets[][3] = { { 10.0f, 12.0f, 0.0f }, { 0.0f, 20.0f, 0.0f }, { 16.0f, 6.0f, 0.0f } };
	char arg[MAX_TOKEN_CHARS], saved[64];
	gentity_t *a, *b, *slot0 = &g_entities[0], *targets[2];
	vec3_t savedOrigin[3], savedMins[3], savedMaxs[3], savedAngles[3], from;
	qboolean unlinked[MAX_CLIENTS];
	gentity_t *used[3];
	float protrude = 8.0f;
	int i, legs, torso, numUsed;

	if ( trap->Argc() < 3 ) {
		trap->Print( "Usage: hitorder <clientA> <clientB> [lod:0-3] [protrude:0-15]\n"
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
		HO_RunCircle( name, from, targets, 2 );
	}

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
