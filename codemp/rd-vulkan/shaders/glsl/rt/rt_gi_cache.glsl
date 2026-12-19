// r_rtGI's world-space irradiance cache: a hash grid (in the manner of SHaRC, the spatially hashed radiance cache; written
// for this renderer) whose cells grow with the distance from the eye. Primary surfaces add their one-bounce irradiance to
// their cell each frame (fixed point, atomics); rt_gi_resolve.comp folds the sums into the cell's settled value, which
// the bounce rays' hits read back: a second bounce, and through the frames further ones.
#define RT_CACHE_SIZE	262144u		// a power of 2 (vk_rt.cpp RT_CACHE_ENTRIES)
#define RT_CACHE_FIX	256.0
layout(std430, set = 1, binding = 21) buffer CacheKeys { uint cacheKey[]; };
layout(std430, set = 1, binding = 22) buffer CacheAccum { uvec4 cacheAccum[]; };	// rgb x RT_CACHE_FIX, count
layout(std430, set = 1, binding = 23) buffer CacheValue { vec4 cacheValue[]; };	// rgb settled, w frames since last fed

uint rtCacheHash( const vec3 P, const vec3 N, const vec3 eye, const float base )
{
	// a cell about 1/48 of its distance from the eye (a few half-size texels across), in powers of 2 from `base`
	const float level = clamp( floor( log2( max( distance( P, eye ) / 48.0, base ) / base ) ), 0.0, 15.0 );
	const float cell = base * exp2( level );
	const ivec3 c = ivec3( floor( P / cell ) );
	const vec3 a = abs( N );
	const uint axis = a.x > a.y && a.x > a.z ? ( N.x > 0.0 ? 0u : 1u ) : a.y > a.z ? ( N.y > 0.0 ? 2u : 3u ) : ( N.z > 0.0 ? 4u : 5u );
	uint h = rtHash( uint( c.x ) * 73856093u ^ uint( c.y ) * 19349663u ^ uint( c.z ) * 83492791u ^ ( uint( level ) << 3 | axis ) * 2654435761u );
	return max( h, 1u );	// (0: an empty slot)
}

// the cell's slot (inserted when `insert`), ~0u when not found or full
uint rtCacheSlot( const uint key, const bool insert )
{
	const uint mask = RT_CACHE_SIZE - 1u;
	for ( uint i = 0u; i < 8u; i++ ) {
		const uint s = ( key + i * i ) & mask;
		const uint k = cacheKey[s];
		if ( k == key )
			return s;
		if ( k == 0u ) {
			if ( !insert )
				return ~0u;
			const uint prev = atomicCompSwap( cacheKey[s], 0u, key );
			if ( prev == 0u || prev == key )
				return s;
		}
	}
	return ~0u;
}
