#version 450
// DLSS object motion (vk_dlss_motion.cpp): a Ghoul2 surface skinned with this frame's and the previous frame's bone
// palettes. Rasterised with the jittered projection, so it lands on the pixels the world pass drew; the motion itself
// comes from the unjittered current and previous clip positions.

layout(location = 0) in vec3 in_position;
layout(location = 1) in uvec4 in_bones;
layout(location = 2) in vec4 in_weights;
layout(location = 3) in vec2 in_texcoord;

// skeleton bones, then hair chain bones; rows of the 3x4 matrices as in vkUniformBones_t
layout(set = 0, binding = 1) uniform CurrentBones { mat3x4 cur[256]; };
layout(set = 0, binding = 2) uniform PreviousBones { mat3x4 prev[256]; };

layout(push_constant) uniform Motion {
	mat4 rasterMvp;		// this frame, jittered (as the world pass)
	mat4 currentMvp;	// this frame, unjittered
	mat4 previousMvp;	// previous camera and model placement, unjittered
	vec4 depth;			// fragment stage
	vec4 coverage;		// fragment stage
} pc;

layout(location = 0) out vec4 currentClip;
layout(location = 1) out vec4 previousClip;
layout(location = 2) out vec2 texcoord;

out gl_PerVertex {
	vec4 gl_Position;
};

vec3 skin(const mat3x4 b0, const mat3x4 b1, const mat3x4 b2, const mat3x4 b3) {
	const vec4 p = vec4(in_position, 1.0);
	const vec3 r0 = vec3(dot(b0[0], p), dot(b0[1], p), dot(b0[2], p));
	const vec3 r1 = vec3(dot(b1[0], p), dot(b1[1], p), dot(b1[2], p));
	const vec3 r2 = vec3(dot(b2[0], p), dot(b2[1], p), dot(b2[2], p));
	const vec3 r3 = vec3(dot(b3[0], p), dot(b3[1], p), dot(b3[2], p));
	return r0 * in_weights.x + r1 * in_weights.y + r2 * in_weights.z + r3 * in_weights.w;
}

void main() {
	const vec4 now = vec4(skin(cur[in_bones.x], cur[in_bones.y], cur[in_bones.z], cur[in_bones.w]), 1.0);
	const vec4 before = vec4(skin(prev[in_bones.x], prev[in_bones.y], prev[in_bones.z], prev[in_bones.w]), 1.0);
	gl_Position = pc.rasterMvp * now;
	currentClip = pc.currentMvp * now;
	previousClip = pc.previousMvp * before;
	texcoord = in_texcoord;
}
