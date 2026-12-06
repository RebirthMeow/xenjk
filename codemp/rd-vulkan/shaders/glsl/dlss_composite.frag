#version 450
#extension GL_GOOGLE_include_directive : require

layout(set = 0, binding = 0) uniform sampler2D finalColor;
layout(set = 1, binding = 0) uniform sampler2D worldBeforeUI;
layout(set = 2, binding = 0) uniform sampler2D reconstructedWorld;

layout(location = 0) in vec2 frag_tex_coord;
layout(location = 0) out vec4 out_color;

#include "gamma_output.glsl"

void main() {
	vec3 final = texture(finalColor, frag_tex_coord).rgb;
	vec3 before = texture(worldBeforeUI, frag_tex_coord).rgb;
	vec3 world = texture(reconstructedWorld, frag_tex_coord).rgb;
	// The snapshot and the live attachment have identical format and sampling.
	// A changed pixel contains the actual blended HUD (including its original
	// alpha/additive material); a matching pixel can use the temporal result.
	vec3 color = any(notEqual(final, before)) ? final : world;
	out_color = gammaOutput(max(color, vec3(0.0)));
}
