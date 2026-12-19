#version 450
// r_hairAfterUpscale (vk_hairoverlay.cpp): the hair pass's depth (its 4x MSAA target at the output's size) from the
// frame's, before the hair is drawn there: the depth extract (linear view depth at the input's size, characters' stored
// negated), the farthest of the 2 x 2 input texels under the output pixel (so a strand's edge is not hidden by the
// lower-resolution copy of itself, nor by the input's jitter), pushed back by a little (bias.x + bias.y x depth: the hair
// drawn again meets its own lower-resolution depth there), then back to the pipelines' depth (not reversed: the
// projection's z, w as depth_extract.tmpl's viewZFromDepth undoes them). The sky (0) stays at the far plane.
layout(set = 0, binding = 0) uniform sampler2D depthTex;
layout(push_constant) uniform Push {
	vec4 proj;	// x, y: output pixel to input texel scale; z, w: the projection's [10], [14]
	vec4 bias;	// x units, y share of the depth; z, w the tile's origin in output pixels
} pc;

void main()
{
	const ivec2 size = textureSize( depthTex, 0 );
	const vec2 c = ( gl_FragCoord.xy + pc.bias.zw ) * pc.proj.xy - 0.5;
	const ivec2 q = ivec2( floor( c ) );
	float z = 0.0;
	bool sky = false;
	for ( int k = 0; k < 4; k++ ) {
		const float d = abs( texelFetch( depthTex, clamp( q + ivec2( k & 1, k >> 1 ), ivec2( 0 ), size - 1 ), 0 ).r );
		if ( d <= 0.0 )
			sky = true;
		z = max( z, d );
	}
	if ( sky || z <= 0.0 ) {
		gl_FragDepth = 1.0;
		return;
	}
	z += pc.bias.x + pc.bias.y * z;
	// view z = -z; clip z = [10] * vz + [14], clip w = -vz = z: depth = [10] * -1 + [14] / z
	gl_FragDepth = clamp( -pc.proj.z + pc.proj.w / z, 0.0, 1.0 );
}
