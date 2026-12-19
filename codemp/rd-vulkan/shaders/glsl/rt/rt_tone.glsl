// r_rt: scene.frag's toDisplay (its exposure already in the light): the tone curve (mode: 0 exponential, 1..2 ACES with
// a hue-preserving share, 3 GT7 falling back to ACES), r_sceneToneAdjust's gain and gamma (gamma 0: off), and past the
// curve's top a soft log shoulder. For the passes that write the frame themselves (rt_reference.comp, rt_shade_composite.comp).
vec3 rtAcesFit( vec3 c ) { return clamp( ( c * ( 2.51 * c + 0.03 ) ) / ( c * ( 2.43 * c + 0.59 ) + 0.14 ), 0.0, 1.0 ); }
vec3 rtToneCurve( vec3 c, const float mode )
{
	if ( mode > 0.5 ) {
		const vec3 p = rtAcesFit( c );
		const float share = mode > 2.5 ? 0.0 : clamp( ( mode - 1.0 ) * 2.0, 0.0, 1.0 );
		if ( share > 0.0 ) {
			const float L = max( dot( c, vec3( 0.2126, 0.7152, 0.0722 ) ), 1e-6 );
			const vec3 h = clamp( c * ( rtAcesFit( vec3( L ) ).x / L ), 0.0, 1.0 );
			c = mix( p, h, share * ( 1.0 - smoothstep( 0.1, 0.8, L ) ) );
		} else {
			c = p;
		}
	} else {
		c = vec3( 1.0 ) - exp( -c );
	}
	return pow( c, vec3( 1.0 / 2.2 ) );
}
float rtToneInverseTop( const float mode )
{
	const float y = pow( 0.999, 2.2 );
	if ( mode > 0.5 ) {
		const float a = 2.51 - 2.43 * y, b = 0.03 - 0.59 * y, c = -0.14 * y;
		return ( -b + sqrt( b * b - 4.0 * a * c ) ) / ( 2.0 * a );
	}
	return -log( 1.0 - y );
}
vec3 rtToDisplay( vec3 c, const float mode, const float gain, const float gamma )
{
	if ( gamma > 0.0 )
		c = pow( max( c * gain, vec3( 0.0 ) ), vec3( 1.0 / gamma ) );
	const float top = rtToneInverseTop( mode );
	return mix( rtToneCurve( c, mode ), 0.999 + 0.1 * log( max( c, vec3( 1e-6 ) ) / top ), greaterThan( c, vec3( top ) ) );
}
// rtToDisplay undone (approximately: the ACES curve's hue-preserving share is not), for the frame's pixels the
// shading did not trace when Ray Reconstruction takes linear light
vec3 rtFromDisplay( vec3 y, const float mode, const float gain, const float gamma )
{
	const float top = rtToneInverseTop( mode );
	vec3 c;
	for ( int i = 0; i < 3; i++ ) {
		if ( y[i] > 0.999 ) {
			c[i] = top * exp( ( y[i] - 0.999 ) / 0.1 );
			continue;
		}
		const float x = pow( clamp( y[i], 0.0, 0.999 ), 2.2 );
		if ( mode > 0.5 ) {
			const float a = 2.51 - 2.43 * x, b = 0.03 - 0.59 * x, k = -0.14 * x;
			c[i] = ( -b + sqrt( max( b * b - 4.0 * a * k, 0.0 ) ) ) / ( 2.0 * a );
		} else
			c[i] = -log( 1.0 - x );
	}
	if ( gamma > 0.0 )
		c = pow( max( c, vec3( 0.0 ) ), vec3( gamma ) ) / max( gain, 1e-6 );
	return c;
}
