// r_rt: the screen passes' shared inputs (set 1, vk_rt.cpp vk_rt_screen_passes). Half resolution: a texel per 2 x 2
// pixels of the main view's depth extract (r: linear view depth, 0 where empty or sky, negative on characters), the nearest
// of the four. The thin G-buffer is rebuilt from it by one ray per texel (the raster's depth, the hit's attributes).
#define RT_FRAME_UBO	// (rt_trace.glsl rtTransmit reads rf)
layout(set = 1, binding = 0) uniform sampler2D depthTex;	// full size
layout(set = 1, binding = 1, rgba16f) uniform image2D gNormalImg;	// xy octahedral normal (shading), z roughness, w metal (0 xy: no surface)
layout(set = 1, binding = 2, rgba8) uniform image2D gAlbedoImg;		// rgb albedo (the hit's texture), a: 1 traced, 0.5 depth only
layout(set = 1, binding = 3, rgba16f) uniform image2D sunRawImg;	// this frame's ray: x visibility, y blocker distance (0 none), z the texel's depth
layout(set = 1, binding = 4, rgba16f) uniform image2D sunHistImg;	// settled: x visibility, y frames, z view depth, w blocker distance
layout(set = 1, binding = 5, rgba16f) uniform image2D sunPrevImg;	// last frame's settled
layout(set = 1, binding = 6, rgba16f) uniform image2D outImg;		// the render scene's occlusion image: r AO, g depth, b sun, a SSR's
layout(std140, set = 1, binding = 7) uniform RtFrame {
	vec4 eye;		// w: frame number
	vec4 fwd;		// w: tan( fovX / 2 )
	vec4 right;		// w: tan( fovY / 2 )
	vec4 up;		// w: the sun disk's angular radius (tan)
	vec4 sunDir;	// w: 1 when the scene has a sun
	vec4 prevEye;	// w: 1 when last frame's settled image is valid
	vec4 prevFwd;
	mat4 prevViewProj;
	uvec4 size;		// half width, height; full width, height
	vec4 opts;		// x: keep the AO channel (r_sceneAO's), y: the temporal blend's least share, z: the spatial filter's widest radius (texels), w: spatial on
	vec4 sunCol;	// the sun's colour (the bounce's direct light)
	vec4 gi;		// r_rtGI: x the bounce rays' reach, y the cache's nearest cell size, z 1: a render scene's units (below), w 1: the scene has a sun
	vec4 skyAmb;	// a render scene's sky and ground ambient after its exposure: a bounce ray's miss
	vec4 groundAmb;
	vec4 grid;		// r_rtLights on a render scene: its light grid's origin and cell size, its dimensions
	ivec4 gridDims;
	vec4 sceneL;	// x its lights' count (0: not traced), y their scale after the exposure, z tubes keep their shape
	vec4 haze[11];	// r_rtShade's composite: the main view's haze (vk_scene_rt_haze: scene.frag's fog, fog2, shade3, fogVol,
					// fogFwd, fogLeft, fogUp; [7] x the exposure, y 1 the frame holds light, z 1 The Witcher 3's fog, w 1 on);
					// [8], [9] the wet ground (scene.frag's wet, wet2; rt_bsdf.glsl rtWet); [10] x the detail layers'
					// strength (r_sceneDetail; rt_bsdf.glsl RT_GEOM_DETAIL), y, z the scene lights' shadow rays
					// (r_rtSceneShadows: rt_restir.glsl rtLightEnd)
	vec4 changeHead;	// the dynamic lights changed since last frame (vk_rt.cpp RT_LightChanges): x the spheres, y 1 everywhere
	vec4 change[32];	// a centre and radius each, where a light appeared, went, moved or changed (the last 12 frames)
} rf;

// a dynamic light changed lately within reach of P (k: of the sphere's radius, twice the light's reach: 1 its bounce
// light, the radiance cache's; 0.5 its own reach, the direct light's histories): the histories there are cut short
bool rtLightChanged( const vec3 P, const float k )
{
	if ( rf.changeHead.y > 0.5 )
		return true;
	const int n = int( rf.changeHead.x + 0.5 );
	for ( int i = 0; i < n; i++ ) {
		const vec3 d = P - rf.change[i].xyz;
		if ( dot( d, d ) < k * k * rf.change[i].w * rf.change[i].w )
			return true;
	}
	return false;
}

const float RT_PI = 3.14159265;

// the half-size texel's depth: the nearest of its four pixels' (0: all empty)
float rtHalfDepth( const ivec2 p )
{
	const ivec2 ds = textureSize( depthTex, 0 );
	float best = 0.0;
	for ( int k = 0; k < 4; k++ ) {
		const float z = texelFetch( depthTex, min( p * 2 + ivec2( k & 1, k >> 1 ), ds - 1 ), 0 ).r;
		if ( z != 0.0 && ( best == 0.0 || abs( z ) < abs( best ) ) )
			best = z;
	}
	return best;
}

vec3 rtViewDir( const vec2 texel )
{
	const vec2 ndc = ( texel + 0.5 ) / vec2( rf.size.xy ) * 2.0 - 1.0;
	return normalize( rf.fwd.xyz + ndc.x * rf.right.xyz * rf.fwd.w - ndc.y * rf.up.xyz * rf.right.w );
}

// the texel's surface point from its view depth (0: none)
vec3 rtPosition( const ivec2 p, const float depth, out vec3 dir )
{
	dir = rtViewDir( vec2( p ) );
	return rf.eye.xyz + dir * ( abs( depth ) / max( dot( dir, rf.fwd.xyz ), 1e-4 ) );
}

vec2 rtOctEncode( vec3 n )
{
	n /= abs( n.x ) + abs( n.y ) + abs( n.z );
	const vec2 w = ( 1.0 - abs( n.yx ) ) * vec2( n.x >= 0.0 ? 1.0 : -1.0, n.y >= 0.0 ? 1.0 : -1.0 );
	return n.z >= 0.0 ? n.xy : w;
}

vec3 rtOctDecode( const vec2 e )
{
	vec3 n = vec3( e, 1.0 - abs( e.x ) - abs( e.y ) );
	const float t = max( -n.z, 0.0 );
	n.xy += vec2( n.x >= 0.0 ? -t : t, n.y >= 0.0 ? -t : t );
	return normalize( n );
}

float rtRand( uvec2 p, uint frame, uint salt )
{
	return float( rtHash( p.x * 1973u + p.y * 9277u + frame * 26699u + salt * 7919u ) & 0xffffffu ) / 16777216.0;
}
