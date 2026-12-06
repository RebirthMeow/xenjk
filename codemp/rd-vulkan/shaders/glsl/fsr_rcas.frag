#version 450
#extension GL_GOOGLE_include_directive : require

#define A_GPU 1
#define A_GLSL 1
#define FSR_RCAS_F 1
#include "fsr1/ffx_a.h"
#include "fsr1/ffx_fsr1.h"
#include "gamma_output.glsl"

layout(set = 0, binding = 0) uniform sampler2D sourceImage;
layout(location = 0) in vec2 frag_tex_coord;
layout(location = 0) out vec4 out_color;
layout(constant_id = 13) const float sharpnessStops = 1.0;

vec4 FsrRcasLoadF(ivec2 pixel) {
	ivec2 lastPixel = textureSize(sourceImage, 0) - 1;
	return texelFetch(sourceImage, clamp(pixel, ivec2(0), lastPixel), 0);
}

void FsrRcasInputF(inout float r, inout float g, inout float b) {
	// EASU wrote the display-referred color expected by RCAS.
}

void main() {
	uvec2 pixel = uvec2(frag_tex_coord * vec2(textureSize(sourceImage, 0)));
	uvec4 con;
	FsrRcasCon(con, sharpnessStops);
	vec3 rgb;
	FsrRcasF(rgb.r, rgb.g, rgb.b, pixel, con);
	// RCAS evaluates reciprocals at the ends of its range. Keep solid black
	// and white stable on devices that propagate a non-finite limiter.
	if (any(isnan(rgb)) || any(isinf(rgb))) {
		rgb = FsrRcasLoadF(ivec2(pixel)).rgb;
	}
	rgb = clamp(rgb, 0.0, 1.0);
	out_color = vec4(ditherMode == 1 ? dither(rgb) : rgb, 1.0);
}
