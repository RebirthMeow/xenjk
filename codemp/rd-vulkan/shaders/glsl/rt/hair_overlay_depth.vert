#version 450
// r_hairAfterUpscale (vk_hairoverlay.cpp): one triangle over the hair pass's target, for hair_overlay_depth.frag
void main()
{
	const vec2 p = vec2( ( gl_VertexIndex << 1 ) & 2, gl_VertexIndex & 2 );
	gl_Position = vec4( p * 2.0 - 1.0, 0.0, 1.0 );
}
