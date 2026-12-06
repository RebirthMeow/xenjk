#version 450
#extension GL_GOOGLE_include_directive : require

layout(set = 0, binding = 0) uniform sampler2D texture0;

layout(location = 0) in vec2 frag_tex_coord;

layout(location = 0) out vec4 out_color;

#include "gamma_output.glsl"

void main() {
	out_color = gammaOutput(texture(texture0, frag_tex_coord).rgb);
}
