// r_rtShade's images (set 2, full input resolution but the sparse paths'; vk_rt.cpp RT_EnsureShade). [CUR] this frame's, [PREV] last frame's
// (the pair swaps each frame).
#define CUR 0
#define PREV 1
layout(set = 2, binding = 0, rgba16f) uniform image2D sGeo[2];		// xy the octahedral normal, z view depth (0: not traced), w roughness
layout(set = 2, binding = 1, rgba16f) uniform image2D sDiffAlb;		// rgb the diffuse lobe's albedo, a metal
layout(set = 2, binding = 2, rgba16f) uniform image2D sSpecAlb;		// rgb the specular lobe's directional albedo, a 1 traced
layout(set = 2, binding = 3, rgba16f) uniform image2D sEmis;		// rgb the emissive light
layout(set = 2, binding = 4, rgba16f) uniform image2D sDiffRaw;		// this frame's diffuse light / its albedo; a 1 when it has one
layout(set = 2, binding = 5, rgba16f) uniform image2D sSpecRaw;		// the specular's; a the specular ray's hit distance (0 a miss)
layout(set = 2, binding = 6, rgba16f) uniform image2D sDiffHist[2];	// settled: rgb, a the frames
layout(set = 2, binding = 7, rgba16f) uniform image2D sSpecHist[2];
layout(set = 2, binding = 8, rgba16f) uniform image2D sDiffOut;		// filtered (rt_shade_filter.comp): what the composite takes
layout(set = 2, binding = 9, rgba16f) uniform image2D sSpecOut;
layout(set = 2, binding = 10, rgba16f) uniform image2D sBase;		// rgb the base colour (linear), a metal (rt_di*.comp's material)
layout(set = 2, binding = 11, rgba32ui) uniform uimage2D sResv[2];	// ReSTIR DI's reservoirs (rt_di.glsl): light, sample, W, M
layout(set = 2, binding = 12, rgba16f) uniform image2D sMom[2];		// the settled luminance moments: x, y the diffuse's first and second, z, w the specular's
layout(set = 2, binding = 13, rgba16f) uniform image2D sDiffTmp;		// the a-trous filter's other image (rt_shade_filter.comp): rgb light, a its variance
layout(set = 2, binding = 14, rgba16f) uniform image2D sSpecTmp;
layout(set = 2, binding = 15, rgba16f) uniform image2D sRRColor;		// with HDR Ray Reconstruction: its input, the frame in linear light (rt_shade_composite.comp)
// r_rtShadeSparse (half size: a texel per 2 x 2 pixels): the paths of one pixel of each 2 x 2 (rt_shade.comp's paths pass,
// the pixel rtSparseOffset picks, in turn), which its full-size pass spreads over the block's pixels by their surfaces
layout(set = 2, binding = 16, rgba16f) uniform image2D sPathD;		// rgb the diffuse path's light (demodulated), a 1 with a diffuse lobe
layout(set = 2, binding = 17, rgba16f) uniform image2D sPathS;		// rgb the specular path's light / its albedo, a the specular ray's hit distance
layout(set = 2, binding = 18, rgba16f) uniform image2D sPathG;		// the traced pixel's surface: xy octahedral normal, z view depth (0: none), w roughness

// r_rtShadeSparse: the pixel of each 2 x 2 whose paths are traced this frame (the four in turn)
ivec2 rtSparseOffset( const uint frame )
{
	const uint k = frame & 3u;
	return ivec2( k == 1u || k == 2u ? 1 : 0, k == 1u || k == 3u ? 1 : 0 );
}

// x a path's surface hits past the first (r_rtShadeBounces), y bits: 1 write RR's guides, 2 ReSTIR DI takes the lights, 8 mirrors replaced (r_rtShadePSR), 16 checkerboard lobes (r_rtShadeChecker), 32 sparse (r_rtShadeSparse: ReSTIR DI's new picks tested by turns), 64 the raster pixels' RR guides (r_rtDlssRRGuides 2: the sky's defaults here, the characters' in the composite)
// (rt_di*.comp), 4 the radiance cache (rt_cache.glsl), z 1: last frame's images valid, w the composite's mode; opts2: x the tone curve, y its gain, z its gamma, w the accumulated frames (r_rtAccum);
// opts3 the a-trous filter's iteration (rt_shade_filter.comp): x its step (texels), y its index (even: Tmp to Out), z the iterations
layout(push_constant) uniform ShadePush { vec4 opts; vec4 opts2; vec4 opts3; } sp;

// the full-size pixel's eye ray (its centre)
vec3 rtFullViewDir( const ivec2 p )
{
	const vec2 ndc = ( vec2( p ) + 0.5 ) / vec2( rf.size.zw ) * 2.0 - 1.0;
	return normalize( rf.fwd.xyz + ndc.x * rf.right.xyz * rf.fwd.w - ndc.y * rf.up.xyz * rf.right.w );
}
