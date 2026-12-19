// Ray-traced lighting (r_rt): what every ray query pass shares. vk_rt.cpp fills these buffers; keep in step with it.
#extension GL_EXT_ray_query : require
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference_uvec2 : require
#extension GL_EXT_nonuniform_qualifier : require

// a geometry (48 bytes, vk_rt.cpp rtGeom_t): a BLAS geometry's triangles. vtx: its first vertex (28 bytes each: position, normal and tangent as snorm8x4,
// uv); idx: its first index (uint, three a triangle, relative to vtx). flags: RT_GEOM_*; material: the source's
// material (RT_SRC_WORLD: a tr.shaders index; RT_SRC_SCENE: the scene's material index); image: an alpha test's texture
// (rt_alpha.glsl's rtImages). Characters' records follow the static ones each frame.
// pad2: glass (RT_GEOM_GLASS): its material's tint, half floats (r, g in x; b, a in y; sRGB, as scene.frag multiplies)
// orm: a render scene material's ORM image (rtImages; 0 none: rough 1, metal 0); emis: its emissive light, linear, half
// floats (r, g in x; b in y) before r_sceneEmissive (rt_material.glsl)
struct RtGeom { uvec2 vtx; uvec2 idx; uint material; uint flags; uint image; uint orm; uvec2 emis; uvec2 pad2; };

#define RT_GEOM_ALPHA		1u		// alpha tested (a non-opaque geometry: the candidate loop tests its texture)
#define RT_GEOM_TWOSIDED	2u
#define RT_GEOM_SKY			4u		// a sky surface: a hit on it is a miss (the ray left the map)
#define RT_GEOM_GLASS		0x1000u	// r_rtGlass: a render scene blend (glass), seen by shadow rays alone (rt_trace.glsl rtTransmit)
#define RT_GEOM_THICK		0x2000u	// r_rtRefract: thick glass (a closed blend body): rays refract through it (rtGlassHit, rt_path.glsl rtGlassEvent)
#define RT_GEOM_DETAIL		0x4000u	// r_rtDetail: a render scene material's tiled detail layer (rt_bsdf.glsl; pad2, material's high bits)
#define RT_GEOM_IMAGE		8u		// image is its albedo texture (rt_alpha.glsl's rtImages)
#define RT_GEOM_ATEST_SHIFT	4u		// bits 4..7: the alpha test
#define RT_ATEST_GT_0		1u
#define RT_ATEST_LT_80		2u
#define RT_ATEST_GE_80		3u
#define RT_ATEST_GE_C0		4u
#define RT_GEOM_SRC_SHIFT	8u		// bits 8..11: the source
#define RT_SRC_WORLD		0u
#define RT_SRC_SCENE		1u
#define RT_SRC_CHAR			2u

#define RT_MASK_WORLD		0x01u	// the BSP world and its brush models
#define RT_MASK_SCENE		0x02u	// render scene placements
#define RT_MASK_CHAR		0x04u	// Ghoul2 characters
#define RT_MASK_GLASS		0x08u	// r_rtGlass: the scene's glass placements (rtTransmit only)
#define RT_MASK_ALL			0x27u	// everything a ray hits (not the glass): the sky ends a ray as a miss
#define RT_MASK_SOLID		0x07u	// what blocks a visibility ray (not the sky: those rays stop at their first hit)
#define RT_MASK_SKY			0x20u	// the world's sky surfaces (vk_rt.cpp: a BLAS of their own)
#define RT_MASK_REFRACT		0x10u	// r_rtRefract: the scene's thick glass placements (rtGlassHit only)

layout(buffer_reference, std430, buffer_reference_align = 4) readonly buffer RtIndices { uint i[]; };
layout(buffer_reference, std430, buffer_reference_align = 4) readonly buffer RtVertices { uint w[]; };	// 7 words a vertex

vec3 rtVertexPos( RtVertices v, uint k )
{
	return vec3( uintBitsToFloat( v.w[k * 7u] ), uintBitsToFloat( v.w[k * 7u + 1u] ), uintBitsToFloat( v.w[k * 7u + 2u] ) );
}

vec3 rtVertexNormal( RtVertices v, uint k )
{
	return unpackSnorm4x8( v.w[k * 7u + 3u] ).xyz;
}

vec2 rtVertexUV( RtVertices v, uint k )
{
	return vec2( uintBitsToFloat( v.w[k * 7u + 5u] ), uintBitsToFloat( v.w[k * 7u + 6u] ) );
}

uvec3 rtTriangle( RtGeom g, uint prim )
{
	RtIndices ix = RtIndices( g.idx );
	return uvec3( ix.i[prim * 3u], ix.i[prim * 3u + 1u], ix.i[prim * 3u + 2u] );
}

uint rtHash( uint x )
{
	x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16;
	return x;
}

vec3 rtHashColor( uint x )
{
	const uint h = rtHash( x + 1u );
	return vec3( float( h & 255u ), float( ( h >> 8 ) & 255u ), float( ( h >> 16 ) & 255u ) ) / 255.0 * 0.8 + 0.2;
}
