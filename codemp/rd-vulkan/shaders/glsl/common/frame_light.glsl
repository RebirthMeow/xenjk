// r_sceneLinear: the render scene's tone curves undone (scene.frag toneInverse, r_sceneTonemap: mode 0 exponential,
// 1 ACES fit, 2 GT7): a stock shader's display colour taken back to the frame's light (gen_frag, smoke)
const float FL_TONE_TOP = 0.999, FL_TONE_LOG = 0.1;
float flGt7( const float x )
{
	if ( x <= 0.0 ) return 0.0;
	if ( x < 0.444 ) {
		const float wl = smoothstep( 0.0, 0.538, x );
		return ( 1.0 - wl ) * 0.538 * pow( x / 0.538, 1.28 ) + wl * x;
	}
	return min( 1.185333 - 1.349340 * exp( x * -1.348921 ), 1.0 );
}
float flGt7Inverse( const float y )
{
	if ( y <= 0.0 ) return 0.0;
	if ( y >= 0.444 ) return log( max( ( min( y, 0.99999 ) - 1.185333 ) / -1.349340, 1e-6 ) ) / -1.348921;
	float x = y;
	for ( int i = 0; i < 6; i++ ) {
		const float f = flGt7( x ) - y, df = ( flGt7( x + 1e-4 ) - flGt7( x ) ) / 1e-4;
		x = clamp( x - f / max( df, 1e-3 ), 0.0, 0.444 );
	}
	return x;
}
vec3 flToneInverse( vec3 y, const float mode )
{
	y = pow( clamp( y, 0.0, FL_TONE_TOP ), vec3( 2.2 ) );
	if ( mode > 1.5 ) return vec3( flGt7Inverse( y.r ), flGt7Inverse( y.g ), flGt7Inverse( y.b ) );
	if ( mode > 0.5 ) {
		const vec3 a = 2.51 - 2.43 * y, b = 0.03 - 0.59 * y, c = -0.14 * y;
		return ( -b + sqrt( b * b - 4.0 * a * c ) ) / ( 2.0 * a );
	}
	return -log( 1.0 - y );
}

// past the curve's top (an effect's colour over 1): on as an exponential, so it keeps rising
vec3 flToneInverseTop( const vec3 y, const float mode )
{
	const float top = flToneInverse( vec3( FL_TONE_TOP ), mode ).x;
	return mix( flToneInverse( y, mode ), top * exp( ( y - FL_TONE_TOP ) / FL_TONE_LOG ), greaterThan( y, vec3( FL_TONE_TOP ) ) );
}
