// r_rt: a hit's material as the rays shade it (after rt_common.glsl, rt_alpha.glsl and rt_pass.glsl): a render scene
// material's roughness and metal from its ORM image, its emissive light (an emissive kind: its texture's colour times
// the record's light, times r_sceneEmissive's scale after the exposure, rf.sceneL.w); BSP surfaces and characters are
// rough dielectrics that do not glow.

// x roughness, y metal
vec2 rtGeomRoughMetal( const RtGeom g, const vec2 uv, const float lod )
{
	const uint orm = g.orm & 0xffffu;	// (the high 16 bits: the normal map's slot, rt_bsdf.glsl RT_HIT_NORMALMAP)
	if ( orm == 0u )
		return vec2( 1.0, 0.0 );
	const vec3 o = textureLod( rtImages[nonuniformEXT( orm )], uv, lod ).rgb;
	return vec2( clamp( o.g, 0.02, 1.0 ), clamp( o.b, 0.0, 1.0 ) );
}

// the light it gives off, from its albedo texture's colour (linear)
vec3 rtGeomEmissive( const RtGeom g, const vec3 albedoLin )
{
	if ( g.emis.x == 0u && g.emis.y == 0u )
		return vec3( 0.0 );
	return albedoLin * vec3( unpackHalf2x16( g.emis.x ), unpackHalf2x16( g.emis.y ).x ) * rf.sceneL.w;
}
