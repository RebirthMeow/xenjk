// r_rt: a render scene's emissive triangles as lights (each placement's triangles of an emissive material: vk_rt.cpp
// lists them at the scene's load, rt_emis_build.comp makes the world-space records and the CDF of their power). A light
// sample is a triangle picked by its power and a uniform point on it; its light is the material's (its texture at the
// point x the record's emissive x the scene's scale, rt_material.glsl), from both faces. Paths that hit an emissive
// surface by their BSDF and the samples drawn here are weighed against each other (the balance heuristic, Veach 1997),
// so each emitter's light is counted once by whichever finds it better. After rt_bsdf.glsl.
#ifndef EMIS_QUAL
#define EMIS_QUAL readonly
#endif
struct RtEmisTri { vec4 p0a; vec4 e1g; vec4 e2p; vec4 radPow; };	// p0, area; edges (w: geometry, primitive as bits); the centre's light, power
layout(std430, set = 1, binding = 34) readonly buffer EmisSrc { uvec4 emisHead; uvec4 emisList[]; };	// head: triangles, instances, geometries, aux's transforms offset
layout(std430, set = 1, binding = 35) readonly buffer EmisAux { uint emisAux[]; };	// instances' first triangle, geometries' offset, transforms (float bits)
layout(std430, set = 1, binding = 36) EMIS_QUAL buffer EmisTris { RtEmisTri emisTris[]; };
layout(std430, set = 1, binding = 37) EMIS_QUAL buffer EmisCdf { vec4 emisTotal; float emisCdf[]; };	// x the total power (0: none)

bool rtEmisOn() { return emisHead.x > 0u && emisTotal.x > 0.0; }

// the triangle a uniform u falls in (by power): its index and probability
uint rtEmisPick( const float u, out float prob )
{
	uint lo = 0u, hi = emisHead.x - 1u;
	while ( lo < hi ) {
		const uint mid = ( lo + hi ) >> 1;
		if ( emisCdf[mid] < u )
			lo = mid + 1u;
		else
			hi = mid;
	}
	prob = emisCdf[lo] - ( lo > 0u ? emisCdf[lo - 1u] : 0.0 );
	return lo;
}

float rtEmisProb( const uint i ) { return emisCdf[i] - ( i > 0u ? emisCdf[i - 1u] : 0.0 ); }

// the light index of a hit on TLAS instance `inst`, geometry `g`, primitive `prim` (~0u: not a sampled light)
uint rtEmisIndex( const uint inst, const uint g, const uint prim )
{
	if ( emisHead.x == 0u || inst >= emisHead.y || g >= emisHead.z )
		return ~0u;
	const uint first = emisAux[inst], off = emisAux[emisHead.y + g];
	return ( first == ~0u || off == ~0u ) ? ~0u : first + off + prim;
}

// a point on triangle i (b: the sample's barycentrics of vertices 1 and 2), its normal and light (the texture's colour)
vec3 rtEmisPoint( const uint i, const vec2 b, out vec3 n, out vec3 Le )
{
	const RtEmisTri t = emisTris[i];
	n = normalize( cross( t.e1g.xyz, t.e2p.xyz ) );
	const uint gi = floatBitsToUint( t.e1g.w ), prim = floatBitsToUint( t.e2p.w );
	const RtGeom g = geoms[gi];
	const uvec3 tri = rtTriangle( g, prim );
	RtVertices v = RtVertices( g.vtx );
	const vec2 uv = rtVertexUV( v, tri.x ) * ( 1.0 - b.x - b.y ) + rtVertexUV( v, tri.y ) * b.x + rtVertexUV( v, tri.z ) * b.y;
	vec3 alb = vec3( 0.5 );
	if ( ( g.flags & RT_GEOM_IMAGE ) != 0u )
		alb = pow( textureLod( rtImages[nonuniformEXT( g.image )], uv, 2.0 ).rgb, vec3( 2.2 ) );
	Le = rtGeomEmissive( g, alb );
	return t.p0a.xyz + t.e1g.xyz * b.x + t.e2p.xyz * b.y;
}

// uniform barycentrics (vertices 1, 2) from two uniforms
vec2 rtTriSample( const float u1, const float u2 ) { const float s = sqrt( u1 ); return vec2( s * ( 1.0 - u2 ), s * u2 ); }

// the solid-angle density with which rtEmisPick + rtTriSample choose a point at distance d whose normal makes cosine
// cl with the direction (as the other strategy sees it)
float rtEmisPdf( const uint i, const float d, const float cl )
{
	return rtEmisProb( i ) / max( emisTris[i].p0a.w, 1e-6 ) * d * d / max( cl, 1e-4 );
}
