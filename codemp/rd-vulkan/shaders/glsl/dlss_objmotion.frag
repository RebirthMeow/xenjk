#version 450
// DLSS object motion (vk_dlss_motion.cpp): writes the surface's own motion where it is the visible surface: where its
// depth matches the world pass's depth, or, for hair with a blended fringe (r_charHairCoverage), where it lies in front
// of that depth with enough texture coverage (the fringe writes no depth). Alpha-cut holes and occluded surfaces keep the
// camera motion the compute pass already wrote. Motion is previous minus current, in render pixels, as the camera's.

layout(set = 0, binding = 0, r32f) uniform readonly image2D sceneDepth;	// raw device depth of the world pass
layout(set = 1, binding = 0) uniform sampler2D diffuse;					// the surface's first stage (fringe coverage)

layout(push_constant) uniform Motion {
	mat4 rasterMvp;
	mat4 currentMvp;
	mat4 previousMvp;
	vec4 depth;			// x, y: projection [10] and [14] (distance = y / (depth + x)); z: absolute, w: relative tolerance
	vec4 coverage;		// x: least texture alpha of a fringe pixel in front of the depth (above 1: no fringe)
} pc;

layout(location = 0) in vec4 currentClip;
layout(location = 1) in vec4 previousClip;
layout(location = 2) in vec2 texcoord;

layout(location = 0) out vec2 motion;

void main() {
	const ivec2 xy = ivec2(gl_FragCoord.xy);
	const float scene = pc.depth.y / (imageLoad(sceneDepth, xy).r + pc.depth.x);
	const float self = pc.depth.y / (gl_FragCoord.z + pc.depth.x);
	const float alpha = texture(diffuse, texcoord).a;	// sampled in uniform control flow
	const float tolerance = pc.depth.z + pc.depth.w * self;
	// also rejects the sky's infinite distance and any NaN
	const bool depthWriter = abs(self - scene) <= tolerance;
	const bool fringe = self < scene - tolerance && alpha >= pc.coverage.x;
	if (!depthWriter && !fringe)
		discard;
	const vec2 size = vec2(imageSize(sceneDepth));
	if (previousClip.w <= 1e-5 || currentClip.w <= 1e-5) {
		motion = vec2(0.0);
		return;
	}
	const vec2 delta = (previousClip.xy / previousClip.w - currentClip.xy / currentClip.w) * 0.5 * size;
	motion = clamp(delta, -size, size);
}
