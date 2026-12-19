// r_rtLights: ReSTIR DI over the view's dynamic lights (Bitterli et al. 2020, "Spatiotemporal reservoir resampling for
// real-time ray tracing with dynamic direct lighting"; written for this renderer from the paper). A light is a point
// or a segment (a saber blade, a linear dlight): a sample is a light and a point along it. The target function is the
// unshadowed irradiance's luminance (the surface's albedo is applied by the composite).
struct RtLight { vec4 pos; vec4 color; vec4 axis; };	// pos.w radius; color.rgb, w the falloff (0 q3's, 1 a render scene's, 2 a saber's); axis.xyz the segment (0: a point)
layout(std430, set = 1, binding = 11) readonly buffer Lights { uvec4 lightHead; RtLight lights[]; };	// lightHead.x: count
layout(set = 1, binding = 12, rgba32f) uniform image2D resvImg;		// this frame's: x the sample (light + t), y W, z M, w depth
layout(set = 1, binding = 13, rgba32f) uniform image2D resvPrevImg;	// last frame's
layout(set = 1, binding = 14, rgba16f) uniform image2D lightOutImg;	// the shaded irradiance (rgb), a 1 where a surface

struct Reservoir { float y; float wsum; float M; float W; };

// a render scene's own lights (r_rtSceneLights; scene.frag's records, light grid, boxes and fades). A sample y >= 0 is
// a dynamic light (its index + t along it), y < 0 the scene's light -(index + 1)
struct RtSceneLight { vec4 posRadius; vec4 colorPower; vec4 dirCosOuter; vec4 cosInnerType; };
struct RtSceneBox { vec4 r0, r1, r2, pad, shape; };
layout(std430, set = 1, binding = 25) readonly buffer SceneLights { RtSceneLight sceneLights[]; };
layout(std430, set = 1, binding = 26) readonly buffer SceneCells { uvec2 sceneCells[]; };	// first, count (top bit: kept the strongest)
layout(std430, set = 1, binding = 27) readonly buffer SceneCellLights { uint sceneCellLights[]; };
layout(std430, set = 1, binding = 28) readonly buffer SceneBoxes { RtSceneBox sceneBoxes[]; };
layout(std430, set = 1, binding = 29) readonly buffer SceneFade { vec4 sceneFade[]; };

uint rtSceneIndex( const float y ) { return uint( -y + 0.5 ) - 1u; }

bool rtSampleValid( const float y )
{
	return y >= 0.0 ? uint( y ) < lightHead.x : ( rf.sceneL.x > 0.5 && rtSceneIndex( y ) < uint( rf.sceneL.x ) );
}

// P's light grid cell: its first entry and count of the scene's lights that may reach it (0: none)
uvec2 rtSceneCell( const vec3 P )
{
	if ( rf.sceneL.x < 0.5 )
		return uvec2( 0u );
	const ivec3 c = ivec3( floor( ( P - rf.grid.xyz ) / rf.grid.w ) );
	if ( any( lessThan( c, ivec3( 0 ) ) ) || any( greaterThanEqual( c, rf.gridDims.xyz ) ) )
		return uvec2( 0u );
	const uvec2 cell = sceneCells[( c.z * rf.gridDims.y + c.y ) * rf.gridDims.x + c.x];
	return uvec2( cell.x, cell.y & 0x7fffffffu );
}

// the scene's light traced (scene.frag leaves its diffuse to the traced light where the bounce image has the surface): not a
// haze-only, signal or interior-volume light, nor a tube that keeps its shape (scene.frag keeps rastering those)
bool rtSceneTraced( const uint li )
{
	const int type = int( sceneLights[li].cosInnerType.y );
	if ( ( type & 10 ) != 0 || sceneLights[li].cosInnerType.z > 0.5 )
		return false;
	return !( rf.sceneL.z > 0.5 && any( notEqual( sceneBoxes[li].shape.xyz, vec3( 0.0 ) ) ) );
}

// its unshadowed irradiance at P, as scene.frag lights it (the falloff, the cone, the fade, r_sceneLightScale)
vec3 rtSceneContrib( const uint li, const vec3 P, const vec3 N )
{
	const vec4 pr = sceneLights[li].posRadius;
	const vec3 Lv = pr.xyz - P;
	const float d2 = dot( Lv, Lv );
	if ( d2 >= pr.w * pr.w || !rtSceneTraced( li ) )
		return vec3( 0.0 );
	const float d = sqrt( d2 );
	const vec3 l = Lv / max( d, 1e-3 );
	const float NL = dot( N, l );
	const float fade = sceneFade[li].x;
	if ( NL <= 0.0 || fade <= 0.0 )
		return vec3( 0.0 );
	const RtSceneLight L = sceneLights[li];
	const float x = d / max( pr.w, 1.0 ), x4 = x * x * x * x, dm = d / 37.5;
	float att = clamp( 1.0 - x4, 0.0, 1.0 );
	att = att * att / ( dm * dm + 1.0 );
	if ( ( int( L.cosInnerType.y ) & 1 ) != 0 )
		att *= smoothstep( L.dirCosOuter.w, L.cosInnerType.x, dot( -l, L.dirCosOuter.xyz ) );
	return L.colorPower.rgb * ( L.colorPower.w * rf.sceneL.y * att * fade * NL );
}

// the widening of a light's highlight (rtBrdfSpread): the scene's lights at P (r_sceneLightSize, rf.haze[10].w), as
// scene.frag's light loop; the dynamic lights none
float rtLightSpread( const float y, const vec3 P )
{
	if ( y >= 0.0 || rf.haze[10].w <= 0.0 )
		return 0.0;
	return rf.haze[10].w / ( 2.0 * max( length( sceneLights[rtSceneIndex( y )].posRadius.xyz - P ) / 37.5, 0.1 ) );
}

vec3 rtLightPoint( const float y )
{
	if ( y < 0.0 )
		return sceneLights[rtSceneIndex( y )].posRadius.xyz;
	const uint i = min( uint( y ), lightHead.x - 1u );
	const float t = fract( y ) / 0.999;
	return lights[i].pos.xyz + lights[i].axis.xyz * t;
}

// the unshadowed irradiance at P (normal N) from the sample y
vec3 rtLightContrib( const float y, const vec3 P, const vec3 N )
{
	if ( y < 0.0 )
		return rtSceneContrib( rtSceneIndex( y ), P, N );
	const uint i = min( uint( y ), lightHead.x - 1u );
	const RtLight l = lights[i];
	const vec3 L = rtLightPoint( y ) - P;
	const float d2 = dot( L, L ), r2 = l.pos.w * l.pos.w;
	if ( d2 >= r2 )
		return vec3( 0.0 );
	const float NL = dot( N, L ) * inversesqrt( max( d2, 1e-4 ) );
	if ( NL <= 0.0 )
		return vec3( 0.0 );
	if ( l.color.w > 1.5 ) {	// a saber on a BSP map: a window to the reach over an inverse square past a third of it
		const float x2 = d2 / r2, w = 1.0 - x2, s2 = r2 / 9.0;
		return l.color.rgb * ( 2.0 * NL * w * w / ( 1.0 + d2 / s2 ) );	// (2 x the composite's pi: about the raster blob's brightness, added in linear light)
	}
	if ( l.color.w > 0.5 ) {	// scene.frag's dlight falloff (the source's lights': a window to the radius, the inverse square in metres)
		const float x2 = d2 / r2, w = clamp( 1.0 - x2 * x2, 0.0, 1.0 ), dm2 = d2 / ( 37.5 * 37.5 );
		return l.color.rgb * ( NL * w * w / ( dm2 + 1.0 ) );
	}
	// the raster's dlight falloff (pbr.glsl CalcLightAttenuation, q3's: full to half the radius, none at it)
	const float a = clamp( 0.5 * r2 / max( d2, 1e-4 ) - 0.5, 0.0, 1.0 );
	return l.color.rgb * ( NL * a );
}

float rtLum( const vec3 c ) { return dot( c, vec3( 0.2126, 0.7152, 0.0722 ) ); }

// where a shadow ray toward the sample ends. A scene light that casts shadows (its type's bit 2): a quarter metre short
// (its own fixture casts nothing, as scene.frag's shadow maps' near plane). One that does not (most of CP2077's fill
// lights, often placed inside their lamp or sign, which the raster leaves unshadowed): halfway, so what stands near the
// lit surface (props, characters, kerbs) still shadows it but the fixture round the light does not
// r_rtSceneShadows (rf.haze[10].y): 1 as above; 0 the raster's rule (one it leaves unshadowed casts none here either:
// a shadow ray a twentieth of a unit long); 2 every one full length. rf.haze[10].z (r_rtSceneShadowGap): how far short
// of a shadowing light the ray ends (units; scene.frag's shadow maps' near plane)
vec3 rtLightEnd( const float y, const vec3 o )
{
	const vec3 q = rtLightPoint( y );
	if ( y >= 0.0 )
		return q;
	const vec3 d = q - o;
	const float len = length( d );
	const float gap = rf.haze[10].z > 0.0 ? rf.haze[10].z : 9.375;
	if ( ( int( sceneLights[rtSceneIndex( y )].cosInnerType.y ) & 4 ) == 0 ) {
		const float mode = rf.haze[10].y;
		if ( mode < 0.5 )
			return o + d * ( 0.05 / max( len, 0.05 ) );
		if ( mode < 1.5 )
			return o + d * 0.5;
	}
	return len > gap + 0.625 ? q - d * ( gap / len ) : o + d * 0.1;
}

// a sample from the dynamic lights and the cell's scene lights (half each when both have some): y, and its source pdf
// (0: none)
float rtPickLight( const uvec2 cell, float u0, const float u1, out float pdf )
{
	const uint n = lightHead.x, m = cell.y;
	pdf = 0.0;
	if ( n + m == 0u )
		return 0.0;
	const float q = m == 0u ? 1.0 : n == 0u ? 0.0 : 0.5;
	if ( u0 < q ) {
		u0 /= q;
		const float li = min( floor( u0 * float( n ) ), float( n - 1u ) );
		pdf = q / float( n );
		return li + u1 * 0.999;
	}
	u0 = ( u0 - q ) / ( 1.0 - q );
	const uint k = min( uint( u0 * float( m ) ), m - 1u );
	pdf = ( 1.0 - q ) / float( m );
	return -( float( sceneCellLights[cell.x + k] ) + 1.0 );
}

bool rtResvUpdate( inout Reservoir r, const float y, const float w, const float u )
{
	r.wsum += w;
	r.M += 1.0;
	if ( w > 0.0 && u * r.wsum <= w ) {
		r.y = y;
		return true;
	}
	return false;
}
