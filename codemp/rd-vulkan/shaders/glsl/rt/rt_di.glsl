// r_rtShade's ReSTIR DI (Bitterli et al. 2020; the course notes of Wyman et al. 2023 for the boiling filter and the 1/Z
// normalisation): one reservoir a pixel over every light at once: the emissive triangles (rt_emissive.glsl) and the
// analytic lights (the dynamic ones and the pixel's light-grid cell's scene lights, rt_restir.glsl). A sample is a light
// and a point on it (barycentrics; a segment's t). Its target is the luminance of its unshadowed light through the
// surface's BSDF, the emissive's weighed against the BSDF rays' chance of hitting it (rt_shade.comp's diffuse and
// specular rays count an emissive hit with the complementary weight: each emitter counted once). After rt_bsdf.glsl,
// rt_emissive.glsl, rt_shade_io.glsl. The sun stays a ray of its own (rt_path.glsl).
#define DI_NONE			0u
#define DI_EMIS			1u
#define DI_DYN			2u
#define DI_SCENE		3u

struct DiSurf { vec3 P; vec3 N; vec3 V; float z; Lobes l; bool ok; };

DiSurf diSurface( const ivec2 p )
{
	DiSurf s;
	const vec4 g = imageLoad( sGeo[CUR], p );
	const vec4 b = imageLoad( sBase, p );
	s.ok = g.z > 0.0 && imageLoad( sSpecAlb, p ).a > 0.0 && imageLoad( sEmis, p ).a > 0.0 && dot( imageLoad( sEmis, p ).rgb, vec3( 1.0 ) ) <= 0.0;
	const vec3 dir = rtFullViewDir( p );
	s.z = g.z;
	s.P = rf.eye.xyz + dir * ( g.z / max( dot( dir, rf.fwd.xyz ), 1e-4 ) );
	s.N = rtOctDecode( g.xy );
	s.V = -dir;
	s.l = rtLobes( b.rgb, vec2( g.w, b.a ), max( dot( s.N, s.V ), 1e-3 ) );
	return s;
}

float diAnalyticY( const uint type, const uint i, const vec2 uv ) { return type == DI_DYN ? float( i ) + uv.x * 0.999 : -( float( i ) + 1.0 ); }

// the sample's unshadowed light through the surface (diffuse cd, specular cs; the measure its source pdf is in), and
// where a shadow ray toward it ends (from o)
bool diEval( const uint id, const vec2 uv, const DiSurf s, const vec3 o, out vec3 cd, out vec3 cs, out vec3 q )
{
	cd = vec3( 0.0 );
	cs = vec3( 0.0 );
	q = s.P;
	const uint type = id >> 30, i = id & 0x3fffffffu;
	vec3 fd, fs;
	if ( type == DI_EMIS ) {
		if ( !rtEmisOn() || i >= emisHead.x )
			return false;
		vec3 nl, Le;
		q = rtEmisPoint( i, uv, nl, Le );
		const vec3 dv = q - s.P;
		const float d2 = dot( dv, dv ), d = sqrt( d2 );
		const vec3 L = dv / max( d, 1e-4 );
		const float cl = abs( dot( nl, L ) );
		if ( dot( s.N, L ) <= 0.0 || cl <= 1e-4 )
			return false;
		rtBrdf( s.N, s.V, L, s.l, fd, fs );
		const float pl = rtEmisPdf( i, d, cl );
		const float wd = pl / ( pl + rtPdfCosine( s.N, L ) ), ws = pl / ( pl + rtPdfSpecular( s.N, s.V, L, s.l ) );
		const float G = cl / max( d2, 1e-4 );
		cd = Le * fd * ( wd * G );
		cs = Le * fs * ( ws * G );
		const vec3 to = q - o;
		q = o + to * max( 1.0 - 0.25 / max( length( to ), 1e-3 ), 0.0 );	// (a quarter unit short of the emitter)
		return true;
	}
	if ( type == DI_DYN && i >= lightHead.x )
		return false;
	if ( type == DI_SCENE && !( rf.sceneL.x > 0.5 && i < uint( rf.sceneL.x ) ) )
		return false;
	if ( type != DI_DYN && type != DI_SCENE )
		return false;
	const float y = diAnalyticY( type, i, uv );
	const vec3 lp = rtLightPoint( y );
	const vec3 L = normalize( lp - s.P );
	const float NL = dot( s.N, L );
	if ( NL <= 0.0 )
		return false;
	const vec3 E = rtLightContrib( y, s.P, s.N );
	if ( dot( E, E ) <= 0.0 )
		return false;
	rtBrdfSpread( s.N, s.V, L, s.l, rtLightSpread( y, s.P ), fd, fs );
	cd = E / NL * fd;
	cs = E / NL * fs;
	q = rtLightEnd( y, o );
	return true;
}

// a candidate from the lights (half the emissive triangles by power, half the analytic ones as rt_path.glsl picks them,
// when both exist): its id, sample and source density
bool diDraw( const DiSurf s, inout uint rng, out uint id, out vec2 uv, out float pdf )
{
	const uvec2 cell = rtSceneCell( s.P );
	const bool hasE = rtEmisOn(), hasA = lightHead.x + cell.y > 0u;
	const float pE = hasE ? ( hasA ? 0.5 : 1.0 ) : 0.0;
	const float u0 = rtNext( rng ), u1 = rtNext( rng ), u2 = rtNext( rng ), u3 = rtNext( rng );
	id = 0u;
	uv = vec2( 0.0 );
	pdf = 0.0;
	if ( u0 < pE ) {
		float prob;
		const uint i = rtEmisPick( u1, prob );
		uv = rtTriSample( u2, u3 );
		id = ( DI_EMIS << 30 ) | i;
		pdf = pE * prob / max( emisTris[i].p0a.w, 1e-6 );
		return prob > 0.0;
	}
	if ( !hasA )
		return false;
	float pa;
	const float y = rtPickLight( cell, u1, u2, pa );
	if ( pa <= 0.0 )
		return false;
	if ( y >= 0.0 ) {
		const float fi = floor( y );
		id = ( DI_DYN << 30 ) | uint( fi );
		uv = vec2( clamp( ( y - fi ) / 0.999, 0.0, 1.0 ), 0.0 );
	} else
		id = ( DI_SCENE << 30 ) | rtSceneIndex( y );
	pdf = ( 1.0 - pE ) * pa;
	return true;
}

// a reservoir (as stored: the sample, its unbiased contribution weight W and its count M)
struct DiResv { uint id; vec2 uv; float W; float M; };
// (a non-finite weight or count is stored as an empty reservoir: the temporal and spatial reuse would otherwise spread it
// to the neighbours frame by frame, black regions growing over the screen)
bool diFinite( const float x ) { return !isnan( x ) && !isinf( x ); }
DiResv diLoad( const uvec4 v ) { DiResv r; r.id = v.x; r.uv = unpackUnorm2x16( v.y ); r.W = uintBitsToFloat( v.z ); r.M = uintBitsToFloat( v.w );
	if ( !diFinite( r.W ) || !diFinite( r.M ) ) { r.W = 0.0; r.M = 0.0; } return r; }
uvec4 diPack( const DiResv r ) { const bool ok = diFinite( r.W ) && diFinite( r.M );
	return uvec4( r.id, packUnorm2x16( r.uv ), floatBitsToUint( ok ? r.W : 0.0 ), floatBitsToUint( ok ? r.M : 0.0 ) ); }
