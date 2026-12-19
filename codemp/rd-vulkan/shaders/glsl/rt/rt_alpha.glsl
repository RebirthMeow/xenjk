// r_rt: the alpha test of a non-opaque candidate: the alpha-tested surface's texture at the hit (vk_rt.cpp keeps the
// textures in binding 3: the world's stage textures, the scene's cutout albedos, the characters' stage textures),
// tested as the raster pass tests it (RT_ATEST_*). The finest level: a ray carries no footprint yet.
#ifndef RT_SET
#define RT_SET 0	// (scene_ssr.comp's ray-traced variant binds the set as its set 1)
#endif
layout(set = RT_SET, binding = 3) uniform sampler2D rtImages[];

bool rtAlphaPass( RtGeom g, uint prim, vec2 bary )
{
	const uint test = ( g.flags >> RT_GEOM_ATEST_SHIFT ) & 15u;
	if ( test == 0u )
		return true;
	const uvec3 tri = rtTriangle( g, prim );
	RtVertices v = RtVertices( g.vtx );
	const vec2 uv = rtVertexUV( v, tri.x ) * ( 1.0 - bary.x - bary.y ) + rtVertexUV( v, tri.y ) * bary.x + rtVertexUV( v, tri.z ) * bary.y;
	const float a = textureLod( rtImages[nonuniformEXT( g.image )], uv, 0.0 ).a;
	if ( test == RT_ATEST_GT_0 )
		return a > 0.0;
	if ( test == RT_ATEST_LT_80 )
		return a < 0.5;
	if ( test == RT_ATEST_GE_80 )
		return a >= 0.5;
	return a >= 0.75;
}
