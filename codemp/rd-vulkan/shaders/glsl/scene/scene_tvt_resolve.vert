#version 450
// r_sceneTerrainVb's resolve (vk_scene_tvt.cpp): one triangle over the view; scene.frag's TVT_RESOLVE variant reads its
// inputs from the lit pass's records
void main()
{
	const vec2 p = vec2( float( ( gl_VertexIndex << 1 ) & 2 ), float( gl_VertexIndex & 2 ) );
	gl_Position = vec4( p * 2.0 - 1.0, 0.0, 1.0 );
}
