// Movie mode's own shaders (cg_movie.c). A loose file here works; or pack it in a pk3.

// cg_movieGlow: a player's outline on a slightly larger copy of the model, back faces only, so the body hides it
// except past the silhouette; colour from the entity (team colour x strength). No glow keyword: kept out of the bloom.
xen_movie/glow
{
	cull back
	nopicmip
	{
		map *white
		blendFunc GL_ONE GL_ONE
		rgbGen entity
	}
}

// cg_movieAbsorb: force absorb, protect and team heal as a plain sheen in the entity's colour
xen_movie/absorb
{
	nopicmip
	{
		map *white
		blendFunc GL_DST_COLOR GL_ONE
		rgbGen entity
	}
}

// cg_movieGlowPush: the team outline, two-sided and pushed behind the body by the cgame, so only its rim shows
xen_movie/outline
{
	cull disable
	nopicmip
	{
		map *white
		blendFunc GL_ONE GL_ONE
		rgbGen entity
	}
}
