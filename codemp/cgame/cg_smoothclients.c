// cg_smoothclients.c -- frame-rate independent smoothing of other players (cg_smoothClientsFPS)
//
// The stock code moves the drawn origin a fixed fraction f of the way to the
// interpolated origin each frame. For a player moving at constant speed v the
// drawn origin then trails by v * dt * (1 - f) / f: a time lag of
// dt * (1 - f) / f, one frame at f = 0.5. Choosing the fraction as
// dt / (dt + L), with L the stock lag at the reference frame time, keeps the
// lag at L for every dt. (1 - pow(1 - f, dt / ref) keeps the step response
// instead, and its lag still changes with the frame rate.)
// Self-contained so tools/smoothing/smooth_lag_harness.c can build it alone.

#include "cg_smoothclients.h"

float CG_SmoothClientsFactor( float perFrame, int frameMsec, int refFPS ) {
	float refMsec, lagMsec;

	if ( refFPS <= 0 || perFrame <= 0.0f || perFrame >= 1.0f ) {
		return perFrame;	// stock: a fixed fraction per drawn frame
	}
	if ( frameMsec <= 0 ) {
		return 0.0f;	// no time has passed
	}
	refMsec = 1000.0f / refFPS;
	if ( (float)frameMsec == refMsec ) {
		return perFrame;	// exactly the stock step on a reference frame
	}
	lagMsec = refMsec * ( 1.0f - perFrame ) / perFrame;
	return frameMsec / ( frameMsec + lagMsec );
}
