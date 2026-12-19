// r_rt: direct light at a surface and a path's further bounces, shared by the real-time shading (rt_shade.comp) and the
// reference (rt_reference.comp). After rt_bsdf.glsl. All light is in the render scene's units after its exposure (the
// sun, the sky and ground ambient, the lights, the emissive materials: rf.sunCol, rf.skyAmb, rf.groundAmb, rf.sceneL).

// the light a ray that leaves the map brings: the sky and ground ambient (the bounce's miss)
vec3 rtMissLight( const vec3 d ) { return mix( rf.groundAmb.rgb, rf.skyAmb.rgb, d.z * 0.5 + 0.5 ); }

// the sun (a ray toward a random point of its disk), one light (the dynamic ones or the cell's scene lights, picked
// uniformly) and one emissive triangle (rt_emissive.glsl, by power), each with a shadow ray: the reflected light split
// into the diffuse and specular parts. The emissive sample is weighed against the BSDF's (balance heuristic): ps < 0,
// each lobe has its own ray (rt_shade.comp: the diffuse part against the cosine's density, the specular against GGX's);
// else the path picks the specular lobe with chance ps (one ray, the mixture's density); ps > 1.5: no ray follows (the
// path's last hit), the light sample counts in full
void rtDirectSome( const Hit h, const vec3 V, const Lobes l, const vec3 oh, const float ps, const bool lights, inout uint rng, out vec3 Ld, out vec3 Ls )
{
	Ld = vec3( 0.0 );
	Ls = vec3( 0.0 );
	vec3 fd, fs;
	if ( rf.gi.w > 0.5 ) {
		const vec3 S = normalize( rf.sunDir.xyz );
		vec3 T, B;
		rtFrame( S, T, B );
		const float r = sqrt( rtNext( rng ) ) * rf.up.w, phi = 2.0 * RT_PI * rtNext( rng );
		const vec3 Ls0 = normalize( S + ( cos( phi ) * T + sin( phi ) * B ) * r );
		const vec3 Tg = ( dot( h.N, Ls0 ) > 0.0 && dot( h.Ng, Ls0 ) > -0.05 ) ? rtTransmit( oh, Ls0, 65536.0 ) : vec3( 0.0 );
		if ( Tg.r + Tg.g + Tg.b > 0.0 ) {	// (r_rtGlass: the sun through glass takes its colour)
			rtBrdf( h.N, V, Ls0, l, fd, fs );
			Ld += rf.sunCol.rgb * Tg * fd;
			Ls += rf.sunCol.rgb * Tg * fs;
		}
	} else {
		rtNext( rng );
		rtNext( rng );
	}
	if ( !lights )
		return;
	if ( rtEmisOn() ) {
		float prob;
		const uint i = rtEmisPick( rtNext( rng ), prob );
		const vec2 b = rtTriSample( rtNext( rng ), rtNext( rng ) );
		vec3 nl, Le;
		const vec3 q = rtEmisPoint( i, b, nl, Le );
		const vec3 dv = q - h.P;
		const float d = length( dv );
		const vec3 Le0 = dv / max( d, 1e-4 );
		const float cl = abs( dot( nl, Le0 ) );
		if ( dot( h.N, Le0 ) > 0.0 && dot( h.Ng, Le0 ) > -0.05 && cl > 1e-3 && dot( Le, Le ) > 0.0 && prob > 0.0 ) {
			const vec3 to = q - oh;
			const float len = length( to );
			const vec3 T = rtTransmit( oh, to / len, max( len - 0.25, 0.1 ) );
			if ( T.r + T.g + T.b > 0.0 ) {
				const float pl = rtEmisPdf( i, d, cl );
				rtBrdf( h.N, V, Le0, l, fd, fs );
				float wd, ws;
				if ( ps > 1.5 )
					wd = ws = 1.0;
				else if ( ps < 0.0 ) {
					const float pc = rtPdfCosine( h.N, Le0 ), pv = rtPdfSpecular( h.N, V, Le0, l );
					wd = pl / ( pl + pc );
					ws = pl / ( pl + pv );
				} else
					wd = ws = pl / ( pl + rtPdfMix( h.N, V, Le0, l, ps ) );
				Ld += Le * T * fd * ( wd / pl );
				Ls += Le * T * fs * ( ws / pl );
			}
		}
	}
	float pdf;
	const float u0 = rtNext( rng ), u1 = rtNext( rng );
	const float y = rtPickLight( rtSceneCell( h.P ), u0, u1, pdf );
	if ( pdf <= 0.0 )
		return;
	// rtLightContrib is the light's irradiance (its N.L in it): over the cosine, the radiance times the solid angle
	const vec3 q = rtLightPoint( y );
	const vec3 Ll = normalize( q - h.P );
	const float NL = dot( h.N, Ll );
	if ( NL <= 0.0 )
		return;
	const vec3 E = rtLightContrib( y, h.P, h.N );
	if ( dot( E, E ) <= 0.0 )
		return;
	const vec3 Lv = rtLightEnd( y, oh ) - oh;
	const float len = length( Lv );
	const vec3 T = rtTransmit( oh, Lv / len, max( len - 1.0, 0.1 ) );
	if ( T.r + T.g + T.b <= 0.0 )
		return;
	rtBrdfSpread( h.N, V, Ll, l, rtLightSpread( y, h.P ), fd, fs );
	Ld += E * T / ( pdf * NL ) * fd;
	Ls += E * T / ( pdf * NL ) * fs;
}

void rtDirect( const Hit h, const vec3 V, const Lobes l, const vec3 oh, const float ps, inout uint rng, out vec3 Ld, out vec3 Ls )
{
	rtDirectSome( h, V, l, oh, ps, true, rng, Ld, Ls );
}

// r_rtRefract: a ray meeting thick glass at P (N its normal facing the ray, from rtGlassHit; the ray enters there), n 1.5,
// Schlick's Fresnel (F0 0.04). stoch (paths, the reference): each surface reflects with its Fresnel chance, else the ray
// goes through (the throughput unchanged by the choice: an unbiased pick); deterministic (rt_shade.comp's eye ray): it
// always goes through, the throughput times each surface's transmission. Inside, a ray runs to the far side; total
// internal reflection (or the stochastic pick) reflects it back in, up to 6 times. Leaving, the throughput takes the body's
// colour (col). o, d: the ray after (outside); dist: the length travelled inside added. false: the ray was lost inside.
// Shadow rays do not refract (no caustics; with r_rtGlass they take its colour, as through a pane)
const float RT_GLASS_N = 1.5;
float rtGlassFresnel( const float c ) { const float x = 1.0 - clamp( c, 0.0, 1.0 ); return 0.04 + 0.96 * x * x * x * x * x; }
bool rtGlassEvent( inout vec3 o, inout vec3 d, const vec3 P, const vec3 N, const vec3 col, inout vec3 thr, inout float dist,
	const bool stoch, inout uint rng )
{
	const float F = rtGlassFresnel( dot( -d, N ) );
	if ( stoch ) {
		if ( rtNext( rng ) < F ) {	// reflected off the outside
			d = reflect( d, N );
			o = P + N * 0.05;
			return true;
		}
	} else
		thr *= 1.0 - F;
	vec3 dn = refract( d, N, 1.0 / RT_GLASS_N );
	vec3 p = P - N * 0.05;
	for ( int k = 0; k < 6; k++ ) {
		vec3 Nx, cx;
		bool en;
		const float t = rtGlassHit( p, dn, 0.01, 4096.0, Nx, en, cx );
		if ( t <= 0.0 ) {	// (not closed after all: out where it is)
			o = p;
			d = dn;
			thr *= col;
			return true;
		}
		dist += t;
		const vec3 X = p + dn * t;
		const vec3 out_ = refract( dn, Nx, RT_GLASS_N );	// (Nx faces the ray: inward)
		if ( dot( out_, out_ ) < 1e-6 ) {	// total internal reflection
			dn = reflect( dn, Nx );
			p = X + Nx * 0.05;
			continue;
		}
		const float Fx = rtGlassFresnel( dot( out_, -Nx ) );
		if ( stoch ) {
			if ( rtNext( rng ) < Fx ) {	// reflected back in
				dn = reflect( dn, Nx );
				p = X + Nx * 0.05;
				continue;
			}
		} else
			thr *= 1.0 - Fx;
		o = X - Nx * 0.05;
		d = out_;
		thr *= col;
		return true;
	}
	return false;
}

// the light arriving at o from direction d: up to `hits` surface hits (each with its direct light, then a direction from
// one lobe chosen by the lobes' albedos), Russian roulette past the second; an emissive surface ends the path with its
// light (unlit, as the raster draws it), weighed against the light samples' density for it (pdf: the density d was
// drawn with; 0: not weighed); a miss takes the sky and ground. t0: the first hit's distance (0 a miss)
#ifdef RT_PATH_CACHE
// cache: 0 none (the reference), 1 a vertex past the first takes the radiance cache's light where it has a confident cell
// (rt_cache.glsl) whose footprint is wide enough (the path's cone, from each direction's density: a mirror's or a
// smooth surface's narrow lobe keeps it small, so a reflection shows the surface itself, not its cell; wider than 2
// cells), 2 that and each traced vertex's outgoing light written to it
#define RT_PATH_MAXV 8
#endif
vec3 rtPath( vec3 o, vec3 d, const int hits, const float firstPdf, inout uint rng, out float t0, const int cache )
{
	vec3 L = vec3( 0.0 ), thr = vec3( 1.0 );
	float pdf = firstPdf;
	t0 = 0.0;
#ifdef RT_PATH_CACHE
	uint vSlot[RT_PATH_MAXV];
	vec3 vBefore[RT_PATH_MAXV], vThr[RT_PATH_MAXV];
	int nv = 0;
	float foot = 0.0;	// the path's footprint radius so far: each ray's length x its direction's cone (from its density)
#endif
	int hmax = hits;	// (a mirror's bounce is free, up to 3: a corridor of mirrors shows its reflections of reflections)
	int glassLeft = 4;	// (r_rtRefract: a thick glass body passed or reflected off is free too, up to 4)
	for ( int k = 0; k < hmax; k++ ) {
		uint gi, prim, inst;
		vec2 bary;
		mat4x3 o2w;
		const float t = rtTraceHitInst( o, d, 0.1, 65536.0, gi, prim, bary, o2w, inst );
#ifdef RT_REFRACT	// (rt_shade.comp's variant for maps with thick glass, and the reference: the code alone costs occupancy)
		if ( rf.changeHead.w > 0.5 && glassLeft > 0 ) {	// r_rtRefract: thick glass before the hit (a second query, its own mask)
			vec3 Ng, cg;
			bool en;
			const float tg = rtGlassHit( o, d, 0.1, t > 0.0 ? t : 65536.0, Ng, en, cg );
			if ( tg > 0.0 && en ) {
				if ( k == 0 )
					t0 = tg;
				float dg = tg;
				glassLeft--;
				if ( !rtGlassEvent( o, d, o + d * tg, Ng, cg, thr, dg, true, rng ) )
					break;
				k--;	// (the bounce is not counted; pdf kept: an emitter seen through the glass is weighed as if straight)
				continue;
			}
		}
#endif
		if ( t <= 0.0 ) {
			L += thr * rtMissLight( d );
			break;
		}
		if ( k == 0 )
			t0 = t;
		const float lod = clamp( log2( max( t / 96.0, 1.0 ) ), 0.0, 4.0 );
		const Hit h = rtHitAt( gi, prim, bary, o2w, o + d * t, d, lod );
		if ( h.glow.r + h.glow.g + h.glow.b > 0.0 ) {
			float w = 1.0;
			const uint li = pdf > 0.0 ? rtEmisIndex( inst, gi, prim ) : ~0u;
			if ( li != ~0u ) {
				const float pl = rtEmisPdf( li, t, abs( dot( h.Ng, d ) ) );
				w = pdf / ( pdf + pl );
			}
			L += thr * h.glow * w;
			break;
		}
#ifdef RT_PATH_CACHE
		foot += t * ( pdf > 0.0 ? min( inversesqrt( 3.14159265 * pdf ), 1.0 ) : 1.0 );
		if ( cache > 0 && rtCacheable( h.rm ) ) {
			vec3 Lc;
			// (past the first vertex; or at the path's last, so a one-hit path ends in the cache's light, all its bounces, once the hit
			// is two cells away: a near hit keeps its own direct light, the contact detail)
			if ( ( k >= 1 || k + 1 >= hits ) && foot > rtCacheCell( h.P ) && rtCacheLookup( h.P, h.Ng, Lc ) ) {
				L += thr * Lc;
				break;
			}
			if ( cache > 1 && nv < RT_PATH_MAXV && min( thr.r, min( thr.g, thr.b ) ) > 1e-3 ) {
				vSlot[nv] = rtCacheInsert( h.P, h.Ng );
				vBefore[nv] = L;
				vThr[nv] = thr;
				nv++;
			}
		}
#endif
		const vec3 V = -d;
		const Lobes l = rtLobes( h.albedo, h.rm, dot( h.N, V ) );
		const vec3 oh = h.P + h.Ng * ( 0.5 + 0.002 * t );
		const float ps = rtSpecChance( l );
		if ( h.rm.y > 0.5 && h.rm.x < 0.04 && hmax < hits + 3 )
			hmax++;
		vec3 Ld, Ls;
		rtDirect( h, V, l, oh, k + 1 >= hmax ? 2.0 : ps, rng, Ld, Ls );
		L += thr * ( Ld + Ls );
		if ( k + 1 >= hmax )
			break;
		if ( k >= 1 ) {
			const float q = clamp( max( thr.r, max( thr.g, thr.b ) ), 0.05, 0.95 );
			if ( rtNext( rng ) > q )
				break;
			thr /= q;
		}
		const float u0 = rtNext( rng ), u1 = rtNext( rng ), u2 = rtNext( rng );
		vec3 nd;
		if ( u0 < ps ) {
			vec3 w;
			if ( !rtSampleSpecular( h.N, V, l, u1, u2, nd, w ) )
				break;
			thr *= w / ps;
		} else {
			nd = rtSampleCosine( h.N, u1, u2 );
			thr *= l.diff / ( 1.0 - ps );
		}
		if ( dot( nd, h.Ng ) <= 0.0 )
			break;
		pdf = rtPdfMix( h.N, V, nd, l, ps );
		o = oh;
		d = nd;
	}
#ifdef RT_PATH_CACHE
	for ( int k = 0; k < nv; k++ )	// each recorded vertex's outgoing light: what the path found past it, over its throughput
		rtCacheAdd( vSlot[k], ( L - vBefore[k] ) / vThr[k] );
#endif
	return L;
}
