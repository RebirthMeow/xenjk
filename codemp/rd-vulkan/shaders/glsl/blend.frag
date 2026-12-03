#version 450
#extension GL_GOOGLE_include_directive : enable
#include "common/frame_light.glsl"

layout(set = 0, binding = 0) uniform sampler2D texture0;
layout(set = 1, binding = 0) uniform sampler2D texture1;
layout(set = 2, binding = 0) uniform sampler2D texture2;
layout(set = 3, binding = 0) uniform sampler2D texture3;

layout(location = 0) in vec2 tex_coord;

layout(location = 0) out vec4 out_color;

//layout(constant_id = 0) const float gamma = 1.0;
//layout(constant_id = 1) const float obScale = 2.0;
//layout(constant_id = 2) const float greyscale = 0.0;
//layout(constant_id = 3) const float threshold = 0.6;
layout(constant_id = 4) const float factor = 0.5;

// r_sceneLinear (vk_blend_push): x 1 when the frame it is added to holds light, y the tone curve. The glow is display
// colour (the glow pass draws it so): taken back to light, as gen_frag takes a drawn-over colour, so a halo over the
// dark keeps the look it has over a display frame
layout(push_constant) uniform BlendPush { vec4 frameLight; };

//const vec3 sRGB = { 0.2126, 0.7152, 0.0722 };

void main()
{
	vec3 base = texture(texture0, tex_coord).rgb + texture(texture1, tex_coord).rgb + texture(texture2, tex_coord).rgb + texture(texture3, tex_coord).rgb;

	if ( dot(base,base) == 0.0 )
	{
		discard;
	}

	out_color = vec4( base * factor, 0.0 );
	if ( frameLight.x > 0.5 )
		out_color.rgb = flToneInverse( out_color.rgb, frameLight.y );
}
