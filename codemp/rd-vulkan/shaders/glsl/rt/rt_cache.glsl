// r_rtShade's world radiance cache (in the manner of NVIDIA's SHaRC, the spatially hashed radiance cache; written for this
// renderer): rt_gi_cache.glsl's hash grid (cells about 1/48 of their distance from the eye, by the normal's major axis)
// holding the light leaving each cell's surfaces (diffuse: the same toward every direction), after the exposure.
// Paths write it: each traced vertex's outgoing light (what the path found past it, over the throughput that reached it),
// from a quarter of the pixels a frame; and read it: a path's later vertex takes the cell's light instead of tracing on
// (rt_path.glsl), so the light of every further bounce builds up over the frames (paths that end in the cache feed it
// back). rt_cache_resolve.comp folds each frame's sums into the cells.
// value.w: the cell's confidence (samples, capped; decays while unfed, the cell freed below a quarter)

#define RT_CACHE_MIN_CONF	4.0
#define RT_SHADE_CACHE_FIX	32.0	// r_rtShade's sums' fixed point (rt_cache_resolve.comp)

// a surface the cache may stand for (a diffuse-ish one: its light much the same toward every direction)
bool rtCacheable( const vec2 rm ) { return ( rm.y < 0.5 && rm.x > 0.25 ) || rm.x > 0.6; }

float rtCacheCell( const vec3 P )
{
	const float base = rf.gi.y;
	const float level = clamp( floor( log2( max( distance( P, rf.eye.xyz ) / 48.0, base ) / base ) ), 0.0, 15.0 );
	return base * exp2( level );
}

// the cell's light (false: none, or not yet confident)
bool rtCacheLookup( const vec3 P, const vec3 Ng, out vec3 L )
{
	L = vec3( 0.0 );
	const uint s = rtCacheSlot( rtCacheHash( P, Ng, rf.eye.xyz, rf.gi.y ), false );
	if ( s == ~0u )
		return false;
	const vec4 v = cacheValue[s];
	L = v.rgb;
	return v.w >= RT_CACHE_MIN_CONF;
}

// (a cell where a dynamic light changed lately is marked: the resolve cuts its confidence, so it takes the new light in
// a few frames rather than over its 256 samples' memory)
uint rtCacheInsert( const vec3 P, const vec3 Ng )
{
	const uint s = rtCacheSlot( rtCacheHash( P, Ng, rf.eye.xyz, rf.gi.y ), true );
	if ( s != ~0u && rtLightChanged( P, 1.0 ) )
		atomicOr( cacheAccum[s].w, 0x80000000u );
	return s;
}

void rtCacheAdd( const uint s, vec3 L )
{
	if ( s == ~0u )
		return;
	const float m = rtLum( L );
	if ( !( m < 3.0e38 ) || any( isnan( L ) ) )
		return;	// (non-finite: its uint conversion is undefined and would poison the cell)
	if ( m > 32.0 )
		L *= 32.0 / m;	// (a firefly would poison the cell for many frames)
	// fixed point at RT_SHADE_CACHE_FIX (coarser than r_rtGI's, rounded stochastically so a dim cell keeps its mean), each
	// channel at most 64: a far cell (cells grow with the distance) takes the bounce vertices of most of the screen, and
	// at RT_CACHE_FIX the 32-bit sums wrapped round, leaving cells of random colour that the paths spread (magenta, teal)
	const uint hs = rtHash( s * 747796405u ^ floatBitsToUint( L.x + L.y * 3.0 + L.z * 7.0 ) );
	const vec3 rnd = vec3( float( hs & 1023u ), float( ( hs >> 10u ) & 1023u ), float( ( hs >> 20u ) & 1023u ) ) / 1024.0;
	const uvec3 q = uvec3( clamp( L, vec3( 0.0 ), vec3( 64.0 ) ) * RT_SHADE_CACHE_FIX + rnd );
	atomicAdd( cacheAccum[s].x, q.x );
	atomicAdd( cacheAccum[s].y, q.y );
	atomicAdd( cacheAccum[s].z, q.z );
	atomicAdd( cacheAccum[s].w, 1u );
}
