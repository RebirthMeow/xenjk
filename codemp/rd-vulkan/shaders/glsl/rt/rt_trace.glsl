// r_rt: closest-hit and visibility ray queries through the alpha tests (sky surfaces end a ray as a miss)
layout(set = RT_SET, binding = 0) uniform accelerationStructureEXT tlas;
layout(std430, set = RT_SET, binding = 1) readonly buffer Geoms { RtGeom geoms[]; };

// (a macro: a ray query is no function parameter)
#define RT_CANDIDATES( rq ) \
	while ( rayQueryProceedEXT( rq ) ) { \
		if ( rayQueryGetIntersectionTypeEXT( rq, false ) == gl_RayQueryCandidateIntersectionTriangleEXT ) { \
			const uint cg_ = uint( rayQueryGetIntersectionInstanceCustomIndexEXT( rq, false ) + rayQueryGetIntersectionGeometryIndexEXT( rq, false ) ); \
			if ( rtAlphaPass( geoms[cg_], uint( rayQueryGetIntersectionPrimitiveIndexEXT( rq, false ) ), rayQueryGetIntersectionBarycentricsEXT( rq, false ) ) ) \
				rayQueryConfirmIntersectionEXT( rq ); \
		} \
	}

// the nearest hit's distance along d with the instance mask `mask` (-1: none, or the sky)
float rtTraceT( const vec3 o, const vec3 d, const float tmin, const float tmax, const uint mask )
{
	rayQueryEXT rq;
	rayQueryInitializeEXT( rq, tlas, gl_RayFlagsNoneEXT, mask, o, tmin, d, tmax );
	RT_CANDIDATES( rq )
	if ( rayQueryGetIntersectionTypeEXT( rq, true ) != gl_RayQueryCommittedIntersectionTriangleEXT )
		return -1.0;
	const uint g = uint( rayQueryGetIntersectionInstanceCustomIndexEXT( rq, true ) + rayQueryGetIntersectionGeometryIndexEXT( rq, true ) );
	return ( geoms[g].flags & RT_GEOM_SKY ) != 0u ? -1.0 : rayQueryGetIntersectionTEXT( rq, true );
}

// the hit's geometry record, primitive, barycentrics and placement; t -1 for none or the sky
float rtTraceHit( const vec3 o, const vec3 d, const float tmin, const float tmax, out uint gi, out uint prim, out vec2 bary, out mat4x3 o2w )
{
	rayQueryEXT rq;
	rayQueryInitializeEXT( rq, tlas, gl_RayFlagsNoneEXT, RT_MASK_ALL, o, tmin, d, tmax );
	RT_CANDIDATES( rq )
	gi = 0u;
	prim = 0u;
	bary = vec2( 0.0 );
	o2w = mat4x3( 1.0 );
	if ( rayQueryGetIntersectionTypeEXT( rq, true ) != gl_RayQueryCommittedIntersectionTriangleEXT )
		return -1.0;
	gi = uint( rayQueryGetIntersectionInstanceCustomIndexEXT( rq, true ) + rayQueryGetIntersectionGeometryIndexEXT( rq, true ) );
	if ( ( geoms[gi].flags & RT_GEOM_SKY ) != 0u )
		return -1.0;
	prim = uint( rayQueryGetIntersectionPrimitiveIndexEXT( rq, true ) );
	bary = rayQueryGetIntersectionBarycentricsEXT( rq, true );
	o2w = rayQueryGetIntersectionObjectToWorldEXT( rq, true );
	return rayQueryGetIntersectionTEXT( rq, true );
}

// nothing but sky between o and o + d * len: the sky left out (RT_MASK_SOLID), so any hit blocks and the first one found
// ends the ray (an alpha-tested one once its texture passes)
bool rtUnblocked( const vec3 o, const vec3 d, const float len )
{
	rayQueryEXT rq;
	rayQueryInitializeEXT( rq, tlas, gl_RayFlagsTerminateOnFirstHitEXT, RT_MASK_SOLID, o, 0.05, d, len );
	RT_CANDIDATES( rq )
	return rayQueryGetIntersectionTypeEXT( rq, true ) != gl_RayQueryCommittedIntersectionTriangleEXT;
}

// r_rtGlass: the light a shadow ray carries from o along d to len: 0 when blocked, else, where the scene has glass
// (rf.changeHead.z), the nearest pane's colour by its opacity (mix( 1, colour, alpha ): the raster draws it over what is
// behind by its alpha; light through a red pane comes out red), the pane's mean colour (its texture's last mip) times
// its tint. Two queries, the second over the glass alone (RT_MASK_GLASS), its first hit taken as opaque: a single
// query multiplying every pane in carried state across rayQueryProceedEXT cost 1.9 ms of Kabuki's 7 ms shade pass
// even with no glass. One pane a ray (the first the traversal finds, not the nearest): double glazing tints once
#ifdef RT_FRAME_UBO	// (rt_pass.glsl's constants: rf)
vec3 rtTransmit( const vec3 o, const vec3 d, const float len )
{
	if ( !rtUnblocked( o, d, len ) )
		return vec3( 0.0 );
	if ( rf.changeHead.z < 0.5 )
		return vec3( 1.0 );
	rayQueryEXT rq;
	rayQueryInitializeEXT( rq, tlas, gl_RayFlagsOpaqueEXT | gl_RayFlagsTerminateOnFirstHitEXT, RT_MASK_GLASS, o, 0.05, d, len );
	while ( rayQueryProceedEXT( rq ) ) {}
	if ( rayQueryGetIntersectionTypeEXT( rq, true ) != gl_RayQueryCommittedIntersectionTriangleEXT )
		return vec3( 1.0 );
	const uint g = uint( rayQueryGetIntersectionInstanceCustomIndexEXT( rq, true ) + rayQueryGetIntersectionGeometryIndexEXT( rq, true ) );
	const vec4 c = textureLod( rtImages[nonuniformEXT( geoms[g].image )], vec2( 0.5 ), 16.0 )
		* vec4( unpackHalf2x16( geoms[g].pad2.x ), unpackHalf2x16( geoms[g].pad2.y ) );
	return mix( vec3( 1.0 ), pow( c.rgb, vec3( 2.2 ) ), c.a );
}
#endif

// r_rtRefract: the nearest thick glass surface along o + d t, t in tmin .. tmax (-1: none), alone in its own query
// (RT_MASK_REFRACT, opaque: nothing carried across the traversal; a map without thick glass never calls it: rf.changeHead.w).
// N: its smooth normal facing the ray; enter: the ray comes from outside (against the authored normal, which points out);
// col: what light keeps passing through the body (its mean colour by its opacity, as rtTransmit's pane)
float rtGlassHit( const vec3 o, const vec3 d, const float tmin, const float tmax, out vec3 N, out bool enter, out vec3 col )
{
	N = vec3( 0.0, 0.0, 1.0 );
	enter = false;
	col = vec3( 1.0 );
	rayQueryEXT rq;
	rayQueryInitializeEXT( rq, tlas, gl_RayFlagsOpaqueEXT, RT_MASK_REFRACT, o, tmin, d, tmax );
	while ( rayQueryProceedEXT( rq ) ) {}
	if ( rayQueryGetIntersectionTypeEXT( rq, true ) != gl_RayQueryCommittedIntersectionTriangleEXT )
		return -1.0;
	const uint gi = uint( rayQueryGetIntersectionInstanceCustomIndexEXT( rq, true ) + rayQueryGetIntersectionGeometryIndexEXT( rq, true ) );
	const uint prim = uint( rayQueryGetIntersectionPrimitiveIndexEXT( rq, true ) );
	const vec2 bary = rayQueryGetIntersectionBarycentricsEXT( rq, true );
	const mat3 m = mat3( rayQueryGetIntersectionObjectToWorldEXT( rq, true ) );
	const RtGeom g = geoms[gi];
	const uvec3 tri = rtTriangle( g, prim );
	RtVertices v = RtVertices( g.vtx );
	const vec3 w = vec3( 1.0 - bary.x - bary.y, bary.x, bary.y );
	vec3 n = rtVertexNormal( v, tri.x ) * w.x + rtVertexNormal( v, tri.y ) * w.y + rtVertexNormal( v, tri.z ) * w.z;
	if ( dot( n, n ) < 1e-6 )	// (no normals: the winding's, taken as outward)
		n = cross( rtVertexPos( v, tri.y ) - rtVertexPos( v, tri.x ), rtVertexPos( v, tri.z ) - rtVertexPos( v, tri.x ) );
	N = normalize( transpose( inverse( m ) ) * n );
	enter = dot( N, d ) < 0.0;
	if ( !enter )
		N = -N;
	vec4 c = vec4( unpackHalf2x16( g.pad2.x ), unpackHalf2x16( g.pad2.y ) );
	if ( ( g.flags & RT_GEOM_IMAGE ) != 0u )
		c *= textureLod( rtImages[nonuniformEXT( g.image )], vec2( 0.5 ), 16.0 );
	col = mix( vec3( 1.0 ), pow( c.rgb, vec3( 2.2 ) ), c.a );
	return rayQueryGetIntersectionTEXT( rq, true );
}

// rtTraceHit with the hit's TLAS instance (its index: a scene placement's is its order among them)
float rtTraceHitInst( const vec3 o, const vec3 d, const float tmin, const float tmax, out uint gi, out uint prim, out vec2 bary, out mat4x3 o2w,
	out uint inst )
{
	rayQueryEXT rq;
	rayQueryInitializeEXT( rq, tlas, gl_RayFlagsNoneEXT, RT_MASK_ALL, o, tmin, d, tmax );
	RT_CANDIDATES( rq )
	gi = 0u;
	prim = 0u;
	bary = vec2( 0.0 );
	o2w = mat4x3( 1.0 );
	inst = ~0u;
	if ( rayQueryGetIntersectionTypeEXT( rq, true ) != gl_RayQueryCommittedIntersectionTriangleEXT )
		return -1.0;
	gi = uint( rayQueryGetIntersectionInstanceCustomIndexEXT( rq, true ) + rayQueryGetIntersectionGeometryIndexEXT( rq, true ) );
	if ( ( geoms[gi].flags & RT_GEOM_SKY ) != 0u )
		return -1.0;
	prim = uint( rayQueryGetIntersectionPrimitiveIndexEXT( rq, true ) );
	bary = rayQueryGetIntersectionBarycentricsEXT( rq, true );
	o2w = rayQueryGetIntersectionObjectToWorldEXT( rq, true );
	inst = uint( rayQueryGetIntersectionInstanceIdEXT( rq, true ) );
	return rayQueryGetIntersectionTEXT( rq, true );
}
