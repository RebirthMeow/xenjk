// r_rt: the one material model every traced pass shades with (the real-time shading, rt_shade*.comp, and the reference,
// rt_reference.comp), so the reference comparison measures the estimators, not two BSDFs. After rt_common.glsl,
// rt_alpha.glsl, rt_pass.glsl, rt_trace.glsl and rt_material.glsl.
//
// The surface: a GGX microfacet specular lobe (Smith's uncorrelated masking-shadowing, Schlick's Fresnel) over a Lambert
// diffuse. Metal: the specular takes the albedo as F0 and there is no diffuse; dielectric: F0 0.04. The diffuse is
// weighted by 1 - the specular's directional albedo (preintegrated: what the specular reflects the diffuse does not get),
// and the specular gets a multiple-scattering compensation 1 + F0 (1 / E - 1) (Kulla and Conty 2017; Fdez-Aguera 2019's
// form), E the lobe's albedo with F0 = 1; so a rough metal is not darkened by the single-scattering energy loss. The
// preintegrated albedo is Karis' analytic fit (2014, "Physically based shading on mobile").
// Sampling: the diffuse lobe by the cosine, the specular by GGX's visible normals (Heitz 2018) with the spherical-cap
// form of Dupuy and Benyoub 2023.

struct Hit { vec3 P; vec3 Ng; vec3 N; vec3 albedo; vec3 glow; vec2 rm; uint flags; };

// a render scene's rain on the hit, as scene.frag's wet ground (r_sceneWet, r_sceneWetPuddles, r_sceneWetPorosity: its
// porosity, film and noise puddles; Lagarde 2013): up-facing surfaces darkened by what they soak up, a smooth film where
// they are not porous, puddles as near mirrors over the geometric normal. Not reproduced: the rain view's cover (rainReach:
// a covered floor is wet here) and puddle decals
const float RT_WET_ROUGH = 0.2;
float rtWetHash( const vec2 p ) { return fract( sin( dot( p, vec2( 127.1, 311.7 ) ) ) * 43758.5453 ); }
vec2 rtWetGrad( const vec2 i ) { const float a = rtWetHash( i ) * 6.2831853; return vec2( cos( a ), sin( a ) ); }
float rtWetNoise( const vec2 p )
{
	const vec2 i = floor( p ), f = fract( p ), u = f * f * f * ( f * ( f * 6.0 - 15.0 ) + 10.0 );
	const float a = dot( rtWetGrad( i ), f ), b = dot( rtWetGrad( i + vec2( 1.0, 0.0 ) ), f - vec2( 1.0, 0.0 ) );
	const float c = dot( rtWetGrad( i + vec2( 0.0, 1.0 ) ), f - vec2( 0.0, 1.0 ) ), d = dot( rtWetGrad( i + 1.0 ), f - 1.0 );
	return 0.5 + 0.75 * mix( mix( a, b, u.x ), mix( c, d, u.x ), u.y );
}
void rtWet( inout Hit h )
{
	if ( rf.haze[8].x <= 0.0 || rf.haze[7].w < 0.5 || h.Ng.z < 0.55 )
		return;
	float wet = rf.haze[8].x * smoothstep( 0.55, 0.9, h.Ng.z ), puddle = 0.0;
	if ( rf.haze[8].y > 0.0 ) {
		const vec2 q = h.P.xy / 37.5;
		const vec2 r = mat2( 0.8, 0.6, -0.6, 0.8 ) * q;
		const float n = rtWetNoise( q / 4.0 ) * 0.6 + rtWetNoise( r / 1.5 + 17.0 ) * 0.3 + rtWetNoise( q / 0.5 + 5.0 ) * 0.1;
		const float t = 1.0 - rf.haze[8].y;
		puddle = wet * smoothstep( t - 0.05, t + 0.05, n );
	}
	wet = max( wet, puddle );
	const bool porous = rf.haze[9].y > rf.haze[9].x;
	const float porosity = porous ? clamp( ( h.rm.x - rf.haze[9].x ) / ( rf.haze[9].y - rf.haze[9].x ), 0.0, 1.0 ) * ( 1.0 - h.rm.y ) : 0.0;
	h.rm.x = mix( h.rm.x, min( h.rm.x, RT_WET_ROUGH ), wet * ( 1.0 - porosity ) );
	h.rm.x = mix( h.rm.x, 0.05, puddle );
	h.N = normalize( mix( h.N, h.Ng, puddle ) );
	h.albedo *= ( porous ? mix( 1.0, rf.haze[9].z, wet * porosity ) : mix( 1.0, 0.45, wet ) ) * mix( 1.0, 0.7, puddle );
}

#ifdef RT_HIT_NORMALMAP
// r_rtNormalMaps: a render scene material's normal map (OpenGL convention, the high 16 bits of its record's orm) bends
// the hit's shading normal as scene.frag's lit pass does (the vertex tangent, its sign in w), before the rain's wet layer
// (puddles flatten it again). Compiled only where RT_HIT_NORMALMAP is defined (rt_shade.comp's primary hit, set per call
// by rtHitNM; the reference's every hit), so other passes pay nothing for it
bool rtHitNM = false;
// r_rtDetail (with rtHitNM): a multilayered material's main layer tiled over its bake, as scene.frag's (maps/<map>.xdet
// version 1; RT_GEOM_DETAIL: pad2.x its image's slot, low 16 bits, and tiles per UV unit, half; pad2.y its normal
// strength and roughness range, halves; material's high 16 bits its colour strength, half), where its ORM's red says
// the layer shows, by rf.haze[10].x (r_sceneDetail): its brightness, roughness and bumps (a wet road's grain and
// glints). rtHitCone: the eye ray's footprint a unit of distance (its pixel's angle; 0: the finest level), for the
// tiled image's level as the raster's derivatives pick it
float rtHitCone = 0.0;
#endif
Hit rtHitAt( const uint gi, const uint prim, const vec2 bary, const mat4x3 o2w, const vec3 Ph, const vec3 d, const float lod )
{
	Hit h;
	const RtGeom g = geoms[gi];
	const uvec3 tri = rtTriangle( g, prim );
	RtVertices v = RtVertices( g.vtx );
	const vec3 w = vec3( 1.0 - bary.x - bary.y, bary.x, bary.y );
	const vec3 a = rtVertexPos( v, tri.x ), b = rtVertexPos( v, tri.y ), c = rtVertexPos( v, tri.z );
	const mat3 m = mat3( o2w );
	h.Ng = normalize( m * cross( b - a, c - a ) );
	if ( dot( h.Ng, d ) > 0.0 )
		h.Ng = -h.Ng;
	const vec3 n = rtVertexNormal( v, tri.x ) * w.x + rtVertexNormal( v, tri.y ) * w.y + rtVertexNormal( v, tri.z ) * w.z;
	h.N = dot( n, n ) > 1e-6 ? normalize( transpose( inverse( m ) ) * n ) : h.Ng;
	if ( dot( h.N, h.Ng ) < 0.0 )
		h.N = -h.N;
	const vec2 uv = rtVertexUV( v, tri.x ) * w.x + rtVertexUV( v, tri.y ) * w.y + rtVertexUV( v, tri.z ) * w.z;
	h.albedo = vec3( 0.5 );
	if ( ( g.flags & RT_GEOM_IMAGE ) != 0u )
		h.albedo = pow( textureLod( rtImages[nonuniformEXT( g.image )], uv, lod ).rgb, vec3( 2.2 ) );
	h.glow = rtGeomEmissive( g, h.albedo );
	h.rm = rtGeomRoughMetal( g, uv, lod );
	h.P = Ph;
	h.flags = g.flags;
#ifdef RT_HIT_NORMALMAP
	vec2 slope = vec2( 0.0 );	// (the detail layer's normal slope, scene.frag's detailSlope)
	if ( rtHitNM && ( g.flags & RT_GEOM_DETAIL ) != 0u && rf.haze[10].x > 0.0 && ( g.orm & 0xffffu ) != 0u ) {
		const vec2 tn = unpackHalf2x16( g.pad2.x ), nr = unpackHalf2x16( g.pad2.y );
		const float tile = tn.y, colour = unpackHalf2x16( g.material ).y;
		const uint slot = g.pad2.x & 0xffffu;
		float dl = lod;
		if ( rtHitCone > 0.0 ) {	// (a ray cone's level: the tiled image's texels a pixel's footprint covers)
			const vec2 ua = rtVertexUV( v, tri.x ), ub = rtVertexUV( v, tri.y ), uc = rtVertexUV( v, tri.z );
			const vec2 du = ub - ua, dv = uc - ua;
			const float uvArea = abs( du.x * dv.y - du.y * dv.x ) * tile * tile;
			const float wArea = length( m * cross( b - a, c - a ) );
			const vec2 ts = vec2( textureSize( rtImages[nonuniformEXT( slot )], 0 ) );
			const float t = length( Ph - rf.eye.xyz );
			// (the footprint's short side, as the raster's anisotropic filter picks its level; its long side, by the
			// grazing angle, blurred a street a few metres off to its flat mean and lost the glints)
			const float foot = t * rtHitCone;
			// (less 1.5: DLSS's texture bias, log2 of the render over the output width less one, NVIDIA's guide: the
			// upscaler rebuilds the output's detail from the jittered frames, which a level picked for the render size blurs)
			dl = max( 0.5 * log2( max( uvArea * ts.x * ts.y / max( wArea, 1e-8 ), 1e-8 ) ) + log2( max( foot, 1e-6 ) ) - 1.5, 0.0 );
		}
		const vec4 dt = textureLod( rtImages[nonuniformEXT( slot )], uv * tile, dl );
		const float share = textureLod( rtImages[nonuniformEXT( g.orm & 0xffffu )], uv, lod ).r * rf.haze[10].x;
		h.albedo *= max( mix( 1.0, dt.b * 2.0, share * colour ), 0.0 );
		h.rm.x = clamp( h.rm.x + share * nr.y * ( dt.a - 0.5 ), 0.05, 1.0 );
		slope = ( dt.rg * 2.0 - 1.0 ) * ( share * nr.x );
	}
	if ( rtHitNM && ( ( g.orm >> 16u ) != 0u || slope != vec2( 0.0 ) ) ) {
		const vec4 t4 = unpackSnorm4x8( v.w[tri.x * 7u + 4u] ) * w.x + unpackSnorm4x8( v.w[tri.y * 7u + 4u] ) * w.y
			+ unpackSnorm4x8( v.w[tri.z * 7u + 4u] ) * w.z;
		vec3 T = m * t4.xyz;
		T -= h.N * dot( h.N, T );
		if ( dot( T, T ) > 1e-8 ) {
			T = normalize( T );
			// (scene.frag: B = cross( Ng, T ) x the tangent's sign x the side; h.N already faces the ray, so the side is
			// whether it was turned: the interpolated normal against the one used)
			const float side = dot( transpose( inverse( m ) ) * n, h.N ) < 0.0 ? -1.0 : 1.0;
			const vec3 B = cross( h.N, T ) * ( t4.w < 0.0 ? -1.0 : 1.0 ) * side;
			const vec3 nt = ( g.orm >> 16u ) != 0u ? textureLod( rtImages[nonuniformEXT( g.orm >> 16u )], uv, lod ).xyz * 2.0 - 1.0
				: vec3( 0.0, 0.0, 1.0 );
			const vec3 Nm = normalize( T * ( nt.x + slope.x ) + B * ( nt.y + slope.y ) + h.N * max( nt.z, 0.05 ) );
			if ( dot( Nm, h.Ng ) > 0.02 )	// (not bent past the face: the shading would light the back)
				h.N = Nm;
		}
	}
#endif
	rtWet( h );
	return h;
}

// ---- random numbers: a PCG stream a pixel and frame (independent across pixels, frames and draws)
uint rtSeed( const uvec2 p, const uint frame, const uint stream )
{
	return rtHash( rtHash( p.x + ( p.y << 16 ) ) ^ rtHash( frame * 0x9e3779b9u + stream * 0x85ebca6bu ) );
}
float rtNext( inout uint s )
{
	s = s * 747796405u + 2891336453u;
	uint w = ( ( s >> ( ( s >> 28u ) + 4u ) ) ^ s ) * 277803737u;
	w = ( w >> 22u ) ^ w;
	return float( w >> 8 ) / 16777216.0;
}

// ---- the lobes
vec3 rtFresnel( const vec3 F0, const float c ) { return F0 + ( 1.0 - F0 ) * pow( 1.0 - clamp( c, 0.0, 1.0 ), 5.0 ); }
float rtSmithG1( const float NX, const float a ) { const float a2 = a * a; return 2.0 * NX / ( NX + sqrt( a2 + ( 1.0 - a2 ) * NX * NX ) ); }
float rtAlpha( const float rough ) { return max( rough * rough, 0.0004 ); }

// Karis' fit: x the scale of F0, y the bias (the lobe's albedo is F0 x + y)
vec2 rtEnvBrdf( const float rough, const float NV )
{
	const vec4 c0 = vec4( -1.0, -0.0275, -0.572, 0.022 ), c1 = vec4( 1.0, 0.0425, 1.04, -0.04 );
	const vec4 r = rough * c0 + c1;
	const float a004 = min( r.x * r.x, exp2( -9.28 * NV ) ) * r.x + r.y;
	return vec2( -1.04, 1.04 ) * a004 + r.zw;
}

// a surface's lobe weights from the view: the directional albedos (what RR's guides take)
struct Lobes { vec3 F0; vec3 diff; vec3 spec; vec3 ms; float a; };
Lobes rtLobes( const vec3 albedo, const vec2 rm, const float NV )
{
	Lobes l;
	l.F0 = mix( vec3( 0.04 ), albedo, rm.y );
	const vec2 ab = rtEnvBrdf( rm.x, max( NV, 1e-3 ) );
	const float E = clamp( ab.x + ab.y, 0.05, 1.0 );
	l.ms = 1.0 + l.F0 * ( 1.0 / E - 1.0 );
	l.spec = clamp( ( l.F0 * ab.x + ab.y ) * l.ms, 0.0, 1.0 );
	// the dielectric's specular albedo (F0 0.04) is what the diffuse under it loses
	l.diff = albedo * ( 1.0 - rm.y ) * ( 1.0 - clamp( ( 0.04 * ab.x + ab.y ) * ( 1.0 + 0.04 * ( 1.0 / E - 1.0 ) ), 0.0, 1.0 ) );
	l.a = rtAlpha( rm.x );
	return l;
}

// the BRDF's two parts times N.L toward L (per the light's radiance), diffuse and specular. `spread`: a scene light's
// angular radius over 2 (r_sceneLightSize over twice its distance in metres), widening the highlight's lobe as scene.frag's
// brdf does (Karis 2013), so a light a hand's width from a glossy wall lights it as the raster does, not as a pinpoint
void rtBrdfSpread( const vec3 N, const vec3 V, const vec3 L, const Lobes l, const float spread, out vec3 fd, out vec3 fs )
{
	fd = vec3( 0.0 );
	fs = vec3( 0.0 );
	const float NL = dot( N, L ), NV = max( dot( N, V ), 1e-3 );
	if ( NL <= 0.0 )
		return;
	const vec3 H = normalize( V + L );
	const float NH = max( dot( N, H ), 0.0 ), a2 = l.a * l.a;
	const vec3 F = rtFresnel( l.F0, dot( V, H ) );
	const float aw = min( l.a + spread, 1.0 );
	const float dd = NH * NH * ( aw * aw - 1.0 ) + 1.0;
	const float D = a2 / ( RT_PI * dd * dd );
	const float G = rtSmithG1( NL, l.a ) * rtSmithG1( NV, l.a );
	fd = l.diff / RT_PI * NL;
	fs = D * G * F * l.ms / ( 4.0 * NV );	// (x N.L / (4 N.L N.V))
}
void rtBrdf( const vec3 N, const vec3 V, const vec3 L, const Lobes l, out vec3 fd, out vec3 fs ) { rtBrdfSpread( N, V, L, l, 0.0, fd, fs ); }

// GGX visible normals by spherical caps (Dupuy and Benyoub 2023), in the tangent frame with z the normal
vec3 rtSampleVndf( const vec3 Ve, const float alpha, const float u1, const float u2 )
{
	const vec3 Vh = normalize( vec3( alpha * Ve.x, alpha * Ve.y, Ve.z ) );
	const float phi = 2.0 * RT_PI * u1;
	const float z = ( 1.0 - u2 ) * ( 1.0 + Vh.z ) - Vh.z;
	const float s = sqrt( clamp( 1.0 - z * z, 0.0, 1.0 ) );
	const vec3 Hh = vec3( s * cos( phi ), s * sin( phi ), z ) + Vh;
	return normalize( vec3( alpha * Hh.x, alpha * Hh.y, max( Hh.z, 0.0 ) ) );
}

void rtFrame( const vec3 N, out vec3 T, out vec3 B )
{
	T = normalize( abs( N.z ) < 0.9 ? cross( N, vec3( 0.0, 0.0, 1.0 ) ) : cross( N, vec3( 1.0, 0.0, 0.0 ) ) );
	B = cross( N, T );
}

vec3 rtSampleCosine( const vec3 N, const float u1, const float u2 )
{
	vec3 T, B;
	rtFrame( N, T, B );
	const float r = sqrt( u1 ), phi = 2.0 * RT_PI * u2;
	return normalize( T * ( r * cos( phi ) ) + B * ( r * sin( phi ) ) + N * sqrt( max( 1.0 - u1, 0.0 ) ) );
}

// a specular direction about N from V; w the sample's weight (F G1(L) x the compensation: f N.L / pdf). false: below
bool rtSampleSpecular( const vec3 N, const vec3 V, const Lobes l, const float u1, const float u2, out vec3 L, out vec3 w )
{
	vec3 T, B;
	rtFrame( N, T, B );
	const vec3 Ve = vec3( dot( V, T ), dot( V, B ), max( dot( V, N ), 1e-3 ) );
	const vec3 He = rtSampleVndf( Ve, l.a, u1, u2 );
	const vec3 H = normalize( T * He.x + B * He.y + N * He.z );
	L = reflect( -V, H );
	const float NL = dot( N, L );
	w = vec3( 0.0 );
	if ( NL <= 0.0 )
		return false;
	w = rtFresnel( l.F0, dot( V, H ) ) * rtSmithG1( NL, l.a ) * l.ms;
	return true;
}

// the chance of taking the specular lobe for a path's next direction
float rtSpecChance( const Lobes l )
{
	const float s = rtLum( l.spec ), d = rtLum( l.diff );
	if ( d <= 0.0 )
		return 1.0;
	return clamp( s / max( s + d, 1e-4 ), 0.1, 0.9 );
}

// the solid-angle densities of the two samplers toward L (for weighing them against light samples)
float rtPdfCosine( const vec3 N, const vec3 L ) { return max( dot( N, L ), 0.0 ) / RT_PI; }
float rtPdfSpecular( const vec3 N, const vec3 V, const vec3 L, const Lobes l )
{
	const float NL = dot( N, L ), NV = max( dot( N, V ), 1e-3 );
	if ( NL <= 0.0 )
		return 0.0;
	const vec3 H = normalize( V + L );
	const float NH = max( dot( N, H ), 0.0 ), a2 = l.a * l.a;
	const float dd = NH * NH * ( a2 - 1.0 ) + 1.0;
	return a2 / ( RT_PI * dd * dd ) * rtSmithG1( NV, l.a ) / ( 4.0 * NV );
}
// a path's next direction: the specular lobe with chance ps, else the cosine
float rtPdfMix( const vec3 N, const vec3 V, const vec3 L, const Lobes l, const float ps )
{
	return ps * rtPdfSpecular( N, V, L, l ) + ( 1.0 - ps ) * rtPdfCosine( N, L );
}
