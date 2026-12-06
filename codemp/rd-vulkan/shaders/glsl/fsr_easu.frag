#version 450
#extension GL_GOOGLE_include_directive : require

// AMD FidelityFX FSR 1.0, upstream a21ffb8f6c13233ba336352bdff293894c706575.
// The unmodified MIT-licensed GPUOpen headers are in fsr1/.
#define A_GPU 1
#define A_GLSL 1
#define FSR_EASU_F 1
#include "fsr1/ffx_a.h"
#include "fsr1/ffx_fsr1.h"
#include "gamma_output.glsl"

layout(set = 0, binding = 0) uniform sampler2D sourceImage;
layout(location = 0) in vec2 frag_tex_coord;
layout(location = 0) out vec4 out_color;
layout(constant_id = 11) const int outputWidth = 1;
layout(constant_id = 12) const int outputHeight = 1;

// The scene attachment can be floating point. EASU estimates contrast in
// bounded, display-referred color, so transform the taps before it fits edges.
vec4 displayGather(vec4 channel, vec2 uv) {
	if (greyscale != 0.0) {
		vec4 luma = textureGather(sourceImage, uv, 0) * sRGB.r
		          + textureGather(sourceImage, uv, 1) * sRGB.g
		          + textureGather(sourceImage, uv, 2) * sRGB.b;
		channel = greyscale == 1.0 ? luma : mix(channel, luma, greyscale);
	}
	if (gamma != 1.0) {
		channel = pow(max(channel, vec4(0.0)), vec4(gamma));
	}
	return clamp(channel * obScale, 0.0, 1.0);
}

vec4 FsrEasuRF(vec2 uv) { return displayGather(textureGather(sourceImage, uv, 0), uv); }
vec4 FsrEasuGF(vec2 uv) { return displayGather(textureGather(sourceImage, uv, 1), uv); }
vec4 FsrEasuBF(vec2 uv) { return displayGather(textureGather(sourceImage, uv, 2), uv); }

void main() {
	vec2 src = vec2(textureSize(sourceImage, 0));
	vec2 dst = vec2(outputWidth, outputHeight);
	uvec4 con0, con1, con2, con3;
	FsrEasuCon(con0, con1, con2, con3, src.x, src.y, src.x, src.y, dst.x, dst.y);

	vec3 rgb;
	FsrEasuF(rgb, uvec2(frag_tex_coord * dst), con0, con1, con2, con3);
	out_color = vec4(rgb, 1.0);
}
