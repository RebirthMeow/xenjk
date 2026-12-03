/*
===========================================================================
g_chute.c -- server side of the skydive / parachute / airship (movement: bg_chute.c)

g_chute      "key value ..." handling overrides for bg_chute.c (systeminfo: the client predicts with the same numbers)
g_airship    "0" (none; the default since the destroyer took its place), "auto" (a circle over the map's spawns) or "cx cy cz radius lapSeconds"
g_airshipPath  the path in use, set by the server for both sides (systeminfo)
g_destroyer  "auto" (the default: maps/<map>.destroyer's place where the map has one, else over the map's spawns, high
             under the sky), "0" (none) or "x y z [yaw]"
g_destroyerPath  where it is, set by the server for both sides (systeminfo)

/airship         board the drop airship (Jump leaves it)
/skydive [h]     start a skydive h units (default 12000) above where you stand, as far as the sky allows
/destroyer       stand on the destroyer's bow deck facing the tip (walk off it into the drop)
===========================================================================
*/
#include "g_local.h"
#include "bg_chute.h"

void G_ChuteConfigChanged( void )
{
	BG_ChuteConfig( g_chute.string );
}

void G_AirshipPathChanged( void )
{
	BG_AirshipConfig( g_airshipPath.string );
}

void G_DestroyerPathChanged( void )
{
	BG_DestroyerConfig( g_destroyerPath.string );
}

// Highest the open air goes above a point (a point trace up, up to maxUp).
static float G_ChuteHeadroom( const vec3_t from, float maxUp )
{
	trace_t	tr;
	vec3_t	end;

	VectorCopy( from, end );
	end[2] += maxUp;
	trap->Trace( &tr, from, NULL, NULL, end, ENTITYNUM_NONE, MASK_PLAYERSOLID, qfalse, 0, 0 );
	if ( tr.startsolid || tr.allsolid )
		return 0.0f;
	return tr.fraction * maxUp;
}

// Every point of the circle and of the ramp's track (AIRSHIP_DECK_X off the circle) has world under it.
static qboolean G_AirshipCircleOverMap( float cx, float cy, float alt, float radius, float floorZ )
{
	float	rr[2], ang;
	int		k, n;
	trace_t	tr;
	vec3_t	from, to;

	rr[0] = radius;
	rr[1] = sqrtf( radius * radius + AIRSHIP_DECK_X * AIRSHIP_DECK_X );
	for ( n = 0; n < 2; n++ )
	{
		for ( k = 0; k < 16; k++ )
		{
			ang = k * ( 2.0f * M_PI / 16.0f );
			VectorSet( from, cx + cosf( ang ) * rr[n], cy + sinf( ang ) * rr[n], alt + AIRSHIP_DECK_Z );
			VectorSet( to, from[0], from[1], floorZ );
			trap->Trace( &tr, from, NULL, NULL, to, ENTITYNUM_NONE, MASK_PLAYERSOLID, qfalse, 0, 0 );
			if ( tr.startsolid || tr.fraction >= 1.0f || ( tr.surfaceFlags & SURF_SKY ) )
				return qfalse;
		}
	}
	return qtrue;
}

// "auto": a circle over the spawn points, as high as the open sky over any of them allows above the highest spawn (at most 14000 u, ~380 m).
static void G_AirshipAutoPath( char *out, size_t outSize )
{
	vec3_t	mins = { 1e9f, 1e9f, 1e9f }, maxs = { -1e9f, -1e9f, -1e9f };
	float	ceiling = 1e9f, radius, alt;
	int		i, n = 0;

	out[0] = '\0';
	for ( i = MAX_CLIENTS; i < level.num_entities; i++ )
	{
		gentity_t *e = &g_entities[i];
		float room;

		if ( !e->inuse || !e->classname || Q_stricmpn( e->classname, "info_player_", 12 ) )
			continue;
		AddPointToBounds( e->s.origin, mins, maxs );
		room = G_ChuteHeadroom( e->s.origin, 20000.0f );	// a spawn under a roof says nothing about the sky
		if ( room > 0.0f && ( ceiling > 1e8f || e->s.origin[2] + room > ceiling ) )
			ceiling = e->s.origin[2] + room;
		n++;
	}
	if ( !n )
		return;
	alt = maxs[2] + 14000.0f;
	if ( alt > ceiling - 900.0f )
		alt = ceiling - 900.0f;
	if ( alt < maxs[2] + 2500.0f )
	{
		Com_Printf( "Airship: only %.0f u of sky over the spawns; no airship (g_airship sets a path)\n", ceiling - maxs[2] );
		return;
	}
	radius = 0.35f * sqrtf( ( maxs[0] - mins[0] ) * ( maxs[0] - mins[0] ) + ( maxs[1] - mins[1] ) * ( maxs[1] - mins[1] ) );
	radius = Com_Clamp( 2500.0f, 12000.0f, radius );
	// the circle (and the ramp riders jump from) must have ground under it: shrink it until it does
	while ( !G_AirshipCircleOverMap( 0.5f * ( mins[0] + maxs[0] ), 0.5f * ( mins[1] + maxs[1] ), alt, radius,
		mins[2] - 4000.0f ) )
	{
		radius *= 0.8f;
		if ( radius < 1200.0f )
		{
			Com_Printf( "Airship: no circle over the map at %.0f u; no airship (g_airship sets a path)\n", alt );
			return;
		}
	}
	// ~24 m/s along the circle
	Com_sprintf( out, outSize, "%.0f %.0f %.0f %.0f %.0f", 0.5f * ( mins[0] + maxs[0] ), 0.5f * ( mins[1] + maxs[1] ), alt,
		radius, 2.0f * M_PI * radius / 900.0f );
}

// "auto": the bow deck over the middle of the spawns, 600 u under the open sky over them (the rest of the hull may
// rise through the sky and run past the map: it is only drawn).
static void G_DestroyerAutoPath( char *out, size_t outSize )
{
	vec3_t	mins = { 1e9f, 1e9f, 1e9f }, maxs = { -1e9f, -1e9f, -1e9f };
	float	ceiling = 1e9f, deck;
	int		i, n = 0;

	out[0] = '\0';
	for ( i = MAX_CLIENTS; i < level.num_entities; i++ )
	{
		gentity_t *e = &g_entities[i];
		float room;

		if ( !e->inuse || !e->classname || Q_stricmpn( e->classname, "info_player_", 12 ) )
			continue;
		AddPointToBounds( e->s.origin, mins, maxs );
		room = G_ChuteHeadroom( e->s.origin, 30000.0f );
		if ( room > 0.0f && ( ceiling > 1e8f || e->s.origin[2] + room > ceiling ) )
			ceiling = e->s.origin[2] + room;
		n++;
	}
	if ( !n )
		return;
	// 16,500 u over the highest spawn (Beauclair, owner 2026-11-27: the hull's underside at about twice the height from
	// the water to the tallest steeple), and 600 u under any sky over it
	deck = Q_min( maxs[2] + 16500.0f, ceiling - 600.0f );
	if ( deck < maxs[2] + 3000.0f )
	{
		Com_Printf( "Destroyer: only %.0f u of sky over the spawns; no destroyer (g_destroyer sets a place)\n",
			ceiling - maxs[2] );
		return;
	}
	// the bow deck where /destroyer starts you over the middle of the map; the hull runs back from it far past the map
	Com_sprintf( out, outSize, "%.0f %.0f %.0f 0", 0.5f * ( mins[0] + maxs[0] ) - DESTROYER_SPAWN_X,
		0.5f * ( mins[1] + maxs[1] ), deck - BG_DestroyerDeckTop( DESTROYER_SPAWN_X, 0.0f ) );
}

// "auto" on a map with maps/<map>.destroyer: its place, "x y z [yaw]" (// comments). Beauclair's parks the ship far out
// past the north lake, low enough that the town's roofs see it mirrored in the lake (owner 2026-11-27)
static qboolean G_DestroyerMapPath( char *out, size_t outSize )
{
	char			name[MAX_QPATH], buf[512];
	fileHandle_t	f;
	int				len;
	float			v[4] = { 0, 0, 0, 0 };
	const char		*at;

	trap->Cvar_VariableStringBuffer( "mapname", buf, sizeof( buf ) );
	Com_sprintf( name, sizeof( name ), "maps/%s.destroyer", buf );
	len = trap->FS_Open( name, &f, FS_READ );
	if ( len <= 0 || !f )
	{
		if ( f )
			trap->FS_Close( f );
		return qfalse;
	}
	len = Q_min( len, (int)sizeof( buf ) - 1 );
	trap->FS_Read( buf, len, f );
	trap->FS_Close( f );
	buf[len] = '\0';
	for ( at = buf; *at; )
	{	// the first line that is not a comment
		while ( *at == ' ' || *at == '\t' || *at == '\r' || *at == '\n' )
			at++;
		if ( at[0] == '/' && at[1] == '/' )
		{
			while ( *at && *at != '\n' )
				at++;
			continue;
		}
		break;
	}
	if ( sscanf( at, "%f %f %f %f", &v[0], &v[1], &v[2], &v[3] ) < 3 )
	{
		Com_Printf( "%s: needs \"x y z [yaw]\"\n", name );
		return qfalse;
	}
	Com_sprintf( out, outSize, "%.0f %.0f %.0f %.0f", v[0], v[1], v[2], v[3] );
	return qtrue;
}

void G_ChuteInitGame( void )
{
	char path[256];

	if ( !Q_stricmp( g_airship.string, "auto" ) )
		G_AirshipAutoPath( path, sizeof( path ) );
	else if ( !Q_stricmp( g_airship.string, "0" ) )
		path[0] = '\0';
	else
		Q_strncpyz( path, g_airship.string, sizeof( path ) );
	trap->Cvar_Set( "g_airshipPath", path );
	trap->Cvar_Update( &g_airshipPath );
	G_AirshipPathChanged();
	if ( bg_airship.active )
		Com_Printf( "Airship: %s\n", path );

	if ( !Q_stricmp( g_destroyer.string, "auto" ) )
	{
		if ( !G_DestroyerMapPath( path, sizeof( path ) ) )
			G_DestroyerAutoPath( path, sizeof( path ) );
	}
	else if ( !Q_stricmp( g_destroyer.string, "0" ) )
		path[0] = '\0';
	else
		Q_strncpyz( path, g_destroyer.string, sizeof( path ) );
	trap->Cvar_Set( "g_destroyerPath", path );
	trap->Cvar_Update( &g_destroyerPath );
	G_DestroyerPathChanged();
	if ( bg_destroyer.active )
		Com_Printf( "Destroyer: %s\n", path );
}

void Cmd_Destroyer_f( gentity_t *ent )
{
	vec3_t org, ang = { 0, 0, 0 };
	float yaw;

	if ( !BG_DestroyerStart( org, &yaw ) )
	{
		trap->SendServerCommand( ent - g_entities, "print \"No destroyer on this map (g_destroyer).\n\"" );
		return;
	}
	if ( ent->client->ps.m_iVehicleNum || ent->client->ps.pm_type != PM_NORMAL )
		return;
	{	// a ship parked past the map's edge (scenery: maps/<map>.destroyer) has no world under its deck to fall to
		trace_t tr;
		vec3_t down;
		VectorSet( down, org[0], org[1], org[2] - 65536.0f );
		trap->Trace( &tr, org, NULL, NULL, down, ENTITYNUM_NONE, MASK_PLAYERSOLID, qfalse, 0, 0 );
		if ( tr.fraction >= 1.0f || tr.allsolid )
		{
			trap->SendServerCommand( ent - g_entities, "print \"The destroyer is out past the map here: nothing under it to drop to.\n\"" );
			return;
		}
	}
	ent->client->ps.eFlags &= ~( EF_SKYDIVE | EF_CHUTE | EF_AIRSHIP | EF_SWING | EF_SWUNG );
	ent->client->ps.eFlags ^= EF_TELEPORT_BIT;
	VectorClear( ent->client->ps.velocity );
	if ( ent->client->ps.weapon == WP_SABER )
		ent->client->ps.saberHolstered = 2;	// a walk to the drop, not a fight
	ang[YAW] = yaw;
	G_SetOrigin( ent, org );
	VectorCopy( org, ent->client->ps.origin );
	SetClientViewAngle( ent, ang );
	trap->LinkEntity( (sharedEntity_t *)ent );
}

void Cmd_Airship_f( gentity_t *ent )
{
	if ( !bg_airship.active )
	{
		trap->SendServerCommand( ent - g_entities, "print \"No airship on this map.\n\"" );
		return;
	}
	if ( ent->client->ps.m_iVehicleNum || ent->client->ps.pm_type != PM_NORMAL )
		return;
	ent->client->ps.eFlags &= ~( EF_SKYDIVE | EF_CHUTE | EF_SWING | EF_SWUNG );
	ent->client->ps.eFlags |= EF_AIRSHIP;
	ent->client->ps.eFlags ^= EF_TELEPORT_BIT;
	ent->client->ps.pm_flags |= PMF_JUMP_HELD;
	{
		vec3_t org, vel, ang = { 0, 0, 0 };
		float yaw;
		if ( BG_AirshipDeck( level.time, ent->s.number, org, vel, &yaw ) )
		{
			ang[YAW] = yaw;
			G_SetOrigin( ent, org );
			VectorCopy( org, ent->client->ps.origin );
			SetClientViewAngle( ent, ang );
			trap->LinkEntity( (sharedEntity_t *)ent );
		}
	}
}

void Cmd_Skydive_f( gentity_t *ent )
{
	char	arg[32];
	float	h = 12000.0f, room;
	vec3_t	org;

	if ( ent->client->ps.m_iVehicleNum || ent->client->ps.pm_type != PM_NORMAL )
		return;
	if ( trap->Argc() > 1 )
	{
		trap->Argv( 1, arg, sizeof( arg ) );
		h = Com_Clamp( 500.0f, 60000.0f, atof( arg ) );
	}
	{	// open sky over you, or the nearest clear column within ~3000 u (under a roof or a tree, step out of it)
		static const float radii[] = { 0.0f, 300.0f, 700.0f, 1400.0f, 3000.0f };
		float best = 0.0f;
		int r, k;

		VectorCopy( ent->client->ps.origin, org );
		for ( r = 0; r < (int)ARRAY_LEN( radii ) && best < h + 599.0f; r++ )
		{
			for ( k = 0; k < ( r ? 12 : 1 ) && best < h + 599.0f; k++ )
			{
				vec3_t p;
				float a = k * ( 2.0f * M_PI / 12.0f );

				VectorCopy( ent->client->ps.origin, p );
				p[0] += radii[r] * cosf( a );
				p[1] += radii[r] * sinf( a );
				room = G_ChuteHeadroom( p, h + 600.0f );
				if ( room > best )
				{
					best = room;
					VectorCopy( p, org );
				}
			}
			if ( best >= 1200.0f && r >= 1 )
				break;	// the nearest ring with open sky, even if lower than asked
		}
		room = best;
	}
	if ( room < 1200.0f )
	{
		trap->SendServerCommand( ent - g_entities, "print \"Not enough sky near you to skydive.\n\"" );
		return;
	}
	if ( h > room - 600.0f )
		h = room - 600.0f;
	org[2] += h;
	G_SetOrigin( ent, org );
	VectorCopy( org, ent->client->ps.origin );
	VectorClear( ent->client->ps.velocity );
	ent->client->ps.eFlags &= ~( EF_CHUTE | EF_AIRSHIP | EF_SWING | EF_SWUNG );
	ent->client->ps.eFlags |= EF_SKYDIVE;
	ent->client->ps.eFlags ^= EF_TELEPORT_BIT;
	ent->client->ps.groundEntityNum = ENTITYNUM_NONE;
	ent->client->ps.pm_flags |= PMF_JUMP_HELD;
	trap->LinkEntity( (sharedEntity_t *)ent );
}

// Aimed tactical grapple attach:
//   `grapple` or `grapple aim` -> traces straight down player's crosshair onto visible building/tower architecture!
//   `grapple release`          -> cleanly releases current swing mid-air for controlled landing!
//   `grapple <x> <y> <z>`      -> latches onto a specific world anchor point.
// In all cases, once latched, 100% real PM_SwingMove pendulum physics drives the arc!
void Cmd_Grapple_f( gentity_t *ent )
{
	char arg[32];
	vec3_t anchor, r, dir;
	float speed, out;
	int argc;

	if ( !ent || !ent->client || ent->client->ps.m_iVehicleNum || ent->client->ps.pm_type != PM_NORMAL )
		return;
	argc = trap->Argc();
	if ( argc >= 2 )
	{
		trap->Argv( 1, arg, sizeof( arg ) );
		if ( !Q_stricmp( arg, "release" ) || !Q_stricmp( arg, "off" ) )
		{
			if ( ent->client->ps.eFlags & ( EF_SWING | EF_SWUNG ) )
			{
				ent->client->ps.eFlags = ( ent->client->ps.eFlags & ~EF_SWING ) | EF_SWUNG;
				ent->client->ps.userInt3 = 0;
				// Sleek natural ballistic release arc (never moon-floats or skyrockets like a superjump!)
				if ( ent->client->ps.velocity[2] > 20.0f )
					ent->client->ps.velocity[2] = 20.0f;
				Com_Printf( "Grapple released at %.0f %.0f %.0f vel %.0f %.0f %.0f\n",
					ent->client->ps.origin[0], ent->client->ps.origin[1], ent->client->ps.origin[2],
					ent->client->ps.velocity[0], ent->client->ps.velocity[1], ent->client->ps.velocity[2] );
				trap->LinkEntity( (sharedEntity_t *)ent );
			}
			return;
		}
	}

	if ( argc >= 4 )
	{
		vec3_t req, eye, rayDir, rayEnd;
		trace_t tr;
		trap->Argv( 1, arg, sizeof( arg ) ); req[0] = (float)atof( arg );
		trap->Argv( 2, arg, sizeof( arg ) ); req[1] = (float)atof( arg );
		trap->Argv( 3, arg, sizeof( arg ) ); req[2] = (float)atof( arg );

		// Trace along eye -> requested point so the grapple claw ALWAYS bites into REAL solid building geometry (never empty air!)
		VectorCopy( ent->client->ps.origin, eye );
		eye[2] += (float)ent->client->ps.viewheight;
		VectorSubtract( req, eye, rayDir );
		if ( VectorNormalize( rayDir ) > 0.001f )
		{
			VectorMA( eye, 3400.0f, rayDir, rayEnd );
			trap->Trace( &tr, eye, NULL, NULL, rayEnd, ent->s.number, MASK_SOLID, qfalse, 0, 0 );
			if ( tr.fraction < 1.0f && !( tr.surfaceFlags & SURF_SKY ) && !tr.startsolid && !tr.allsolid
				&& tr.endpos[2] >= eye[2] + 150.0f )
			{
				VectorMA( tr.endpos, 8.0f, tr.plane.normal, anchor );
			}
			else
			{
				VectorCopy( req, anchor );
			}
		}
		else
		{
			VectorCopy( req, anchor );
		}
		Com_Printf( "Grapple latched solid anchor: %.0f %.0f %.0f (dist %.0f dz %.0f)\n",
			anchor[0], anchor[1], anchor[2], Distance( eye, anchor ), anchor[2] - eye[2] );
	}
	else
	{
		// Crosshair-aimed building-cornice grapple: scans strictly inside the player's visible camera frame
		// (+-24 deg yaw, -30..+20 deg pitch) and snaps onto the highest visible building roofline with open swing air!
		static const float yawCone[] = { 0.0f, -8.0f, 8.0f, -16.0f, 16.0f, -24.0f, 24.0f };
		static const float pitchCone[] = { 0.0f, -10.0f, 10.0f, -20.0f, 20.0f, -30.0f };
		vec3_t eye;
		float maxRange = 3600.0f;
		float bestScore = -1e9f;
		qboolean found = qfalse;
		int iy, ip;

		VectorCopy( ent->client->ps.origin, eye );
		eye[2] += (float)ent->client->ps.viewheight;

		for ( ip = 0; ip < (int)ARRAY_LEN( pitchCone ); ip++ )
		{
			for ( iy = 0; iy < (int)ARRAY_LEN( yawCone ); iy++ )
			{
				vec3_t ang, fwd, end, bestAnchor, downEnd;
				trace_t tr, trDown;
				float d, dz, room, score;

				VectorSet( ang,
					Com_Clamp( -75.0f, 60.0f, ent->client->ps.viewangles[PITCH] + pitchCone[ip] ),
					ent->client->ps.viewangles[YAW] + yawCone[iy],
					0.0f );
				AngleVectors( ang, fwd, NULL, NULL );
				VectorMA( eye, maxRange, fwd, end );
				trap->Trace( &tr, eye, NULL, NULL, end, ent->s.number, MASK_SOLID, qfalse, 0, 0 );
				if ( tr.fraction >= 1.0f || ( tr.surfaceFlags & SURF_SKY ) || tr.startsolid || tr.allsolid )
					continue;
				d = Distance( eye, tr.endpos );
				if ( d < 280.0f || d > 2400.0f )
					continue;

				// Snap up the aimed building face to its upper cornice/roofline so the pendulum arc stays below anchor!
				VectorMA( tr.endpos, 26.0f, tr.plane.normal, bestAnchor );
				if ( bestAnchor[2] < eye[2] + 520.0f )
				{
					float upOff;
					for ( upOff = 60.0f; upOff <= 620.0f; upOff += 45.0f )
					{
						vec3_t pFrom, pTo;
						trace_t trUp;
						VectorMA( tr.endpos, 34.0f, tr.plane.normal, pFrom );
						pFrom[2] += upOff;
						VectorMA( tr.endpos, -28.0f, tr.plane.normal, pTo );
						pTo[2] += upOff;
						trap->Trace( &trUp, pFrom, NULL, NULL, pTo, ent->s.number, MASK_SOLID, qfalse, 0, 0 );
						if ( trUp.fraction < 1.0f && !trUp.startsolid && !( trUp.surfaceFlags & SURF_SKY ) )
						{
							VectorMA( trUp.endpos, 26.0f, trUp.plane.normal, bestAnchor );
						}
						else
						{
							break;
						}
					}
				}

				dz = bestAnchor[2] - eye[2];
				if ( dz < 160.0f )
					continue;
				// Ensure open vertical swing room beneath the building cornice so PM_SwingMove never hits "too low"
				VectorCopy( bestAnchor, downEnd );
				downEnd[2] -= 600.0f;
				trap->Trace( &trDown, bestAnchor, NULL, NULL, downEnd, ent->s.number, MASK_SOLID, qfalse, 0, 0 );
				room = trDown.startsolid ? 0.0f : trDown.fraction * 600.0f;
				if ( room < 200.0f )
					continue;

				// Prefer anchors dead-center in camera view, nicely elevated above player, at comfortable swing distance (~700..1500u)
				score = dz * 1.5f + room * 0.4f - fabsf( yawCone[iy] ) * 16.0f - fabsf( pitchCone[ip] ) * 10.0f
					- fabsf( d - 950.0f ) * 0.25f;
				if ( score > bestScore )
				{
					bestScore = score;
					VectorCopy( bestAnchor, anchor );
					found = qtrue;
				}
			}
		}
		if ( !found )
		{
			trap->SendServerCommand( ent - g_entities, "print \"Grapple: no solid anchor in crosshair!\n\"" );
			return;
		}
		Com_Printf( "Grapple latched aimed anchor: %.0f %.0f %.0f (dist %.0f dz %.0f)\n",
			anchor[0], anchor[1], anchor[2], Distance( eye, anchor ), anchor[2] - eye[2] );
	}

	if ( ent->client->ps.groundEntityNum != ENTITYNUM_NONE )
	{
		ent->client->ps.origin[2] += 36.0f;
		ent->client->ps.groundEntityNum = ENTITYNUM_NONE;
	}
	VectorCopy( anchor, ent->client->ps.lastHitLoc );
	ent->client->ps.eFlags = ( ent->client->ps.eFlags & ~( EF_SKYDIVE | EF_CHUTE | EF_AIRSHIP | EF_SWUNG ) ) | EF_SWING;
	ent->client->ps.fd.forceJumpZStart = 0;

	VectorSubtract( ent->client->ps.origin, anchor, r );
	VectorNormalize( r );
	speed = VectorLength( ent->client->ps.velocity );
	out = DotProduct( ent->client->ps.velocity, r );
	VectorCopy( ent->client->ps.velocity, dir );
	if ( out > 0.0f )
		VectorMA( dir, -out, r, dir );
	if ( VectorLength( dir ) < 80.0f )
	{
		dir[0] = cosf( DEG2RAD( ent->client->ps.viewangles[YAW] ) );
		dir[1] = sinf( DEG2RAD( ent->client->ps.viewangles[YAW] ) );
		dir[2] = 0.0f;
		VectorMA( dir, -DotProduct( dir, r ), r, dir );
	}
	VectorNormalize( dir );
	if ( speed < 960.0f )
		speed = 960.0f;
	if ( speed > 1140.0f )
		speed = 1140.0f;
	VectorScale( dir, speed, ent->client->ps.velocity );
	// Natural pendulum arc BELOW the building anchor (enough lift to clear tail & cottage eaves, ZERO superjump!)
	if ( ent->client->ps.velocity[2] > 205.0f )
		ent->client->ps.velocity[2] = 205.0f;
	if ( ent->client->ps.velocity[2] < 165.0f )
		ent->client->ps.velocity[2] = 165.0f;
	ent->client->ps.userInt3 = 1;
	trap->LinkEntity( (sharedEntity_t *)ent );
}

// Smooth deterministic camera look-at (eases player's viewangles onto a visible world target over ms milliseconds)
typedef struct gLookAtState_s {
	qboolean	active;
	int			entNum;
	int			startTime;
	int			durationMs;
	vec3_t		startAng;
	vec3_t		targetPos;
} gLookAtState_t;

static gLookAtState_t g_lookAt;

void Cmd_LookAt_f( gentity_t *ent )
{
	char arg[32];
	int argc;

	if ( !ent || !ent->client )
		return;
	argc = trap->Argc();
	if ( argc < 4 )
	{
		g_lookAt.active = qfalse;
		return;
	}
	trap->Argv( 1, arg, sizeof( arg ) ); g_lookAt.targetPos[0] = (float)atof( arg );
	trap->Argv( 2, arg, sizeof( arg ) ); g_lookAt.targetPos[1] = (float)atof( arg );
	trap->Argv( 3, arg, sizeof( arg ) ); g_lookAt.targetPos[2] = (float)atof( arg );
	g_lookAt.durationMs = 280;
	if ( argc >= 5 )
	{
		trap->Argv( 4, arg, sizeof( arg ) );
		g_lookAt.durationMs = (int)Com_Clamp( 50.0f, 3000.0f, (float)atoi( arg ) );
	}
	g_lookAt.active = qtrue;
	g_lookAt.entNum = ent->s.number;
	g_lookAt.startTime = level.time;
	VectorCopy( ent->client->ps.viewangles, g_lookAt.startAng );
}

void G_ChuteRunLookAt( gentity_t *ent )
{
	vec3_t eye, dir, wantAng, curAng;
	float t, s;

	if ( !g_lookAt.active || !ent || !ent->client || ent->s.number != g_lookAt.entNum )
		return;
	VectorCopy( ent->client->ps.origin, eye );
	eye[2] += (float)ent->client->ps.viewheight;
	VectorSubtract( g_lookAt.targetPos, eye, dir );
	if ( VectorLengthSquared( dir ) < 1.0f )
	{
		g_lookAt.active = qfalse;
		return;
	}
	vectoangles( dir, wantAng );
	t = ( g_lookAt.durationMs > 0 )
		? Com_Clamp( 0.0f, 1.0f, (float)( level.time - g_lookAt.startTime ) / (float)g_lookAt.durationMs )
		: 1.0f;
	s = t * t * ( 3.0f - 2.0f * t );

	curAng[PITCH] = AngleNormalize180( g_lookAt.startAng[PITCH] )
		+ AngleSubtract( AngleNormalize180( wantAng[PITCH] ), AngleNormalize180( g_lookAt.startAng[PITCH] ) ) * s;
	curAng[YAW] = AngleNormalize360( g_lookAt.startAng[YAW]
		+ AngleSubtract( wantAng[YAW], g_lookAt.startAng[YAW] ) * s );
	curAng[ROLL] = 0.0f;
	SetClientViewAngle( ent, curAng );

	if ( t >= 1.0f )
		g_lookAt.active = qfalse;
}

void Cmd_ProbeGrid_f( gentity_t *ent )
{
	char arg[32];
	float x0, y0, x1, y1, step, x, y;
	trace_t tr;
	vec3_t s, e;

	if ( trap->Argc() < 6 )
		return;
	trap->Argv( 1, arg, sizeof( arg ) ); x0 = (float)atof( arg );
	trap->Argv( 2, arg, sizeof( arg ) ); y0 = (float)atof( arg );
	trap->Argv( 3, arg, sizeof( arg ) ); x1 = (float)atof( arg );
	trap->Argv( 4, arg, sizeof( arg ) ); y1 = (float)atof( arg );
	trap->Argv( 5, arg, sizeof( arg ) ); step = Q_max( 50.0f, (float)atof( arg ) );
	for ( x = x0; x <= x1 + 0.5f; x += step )
	{
		for ( y = y0; y <= y1 + 0.5f; y += step )
		{
			VectorSet( s, x, y, 3600.0f );
			VectorSet( e, x, y, -600.0f );
			trap->Trace( &tr, s, NULL, NULL, e, ent ? ent->s.number : ENTITYNUM_NONE, MASK_SOLID, qfalse, 0, 0 );
			if ( !tr.allsolid && tr.fraction < 1.0f && !( tr.surfaceFlags & SURF_SKY ) )
			{
				Com_Printf( "PROBE %.0f %.0f %.0f %.2f\n", x, y, tr.endpos[2], tr.plane.normal[2] );
			}
		}
	}
}
