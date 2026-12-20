// The client clock's drift rule (see cl_clock.h). Plain C types, no engine headers: tools/latency/clocksim.cpp
// builds this file as it is.
#include "cl_clock.h"
#include <math.h>
#include <stdlib.h>

#define	RESET_TIME	500

static float ClockClampf( float v, float lo, float hi ) {
	return v < lo ? lo : v > hi ? hi : v;
}

// the arrival estimates, kept in either mode (cl_clockLab shows them)
static void ClockEstimate( clClock_t *c, const clClockParams_t *p, int snapServerTime, int newDelta ) {
	const int dt = snapServerTime - c->lastSnapTime;

	if ( !c->init ) {
		c->init = 1;
		c->oMean = (float)newDelta;
		c->oPrev = newDelta;
		c->jitter = 0;
		c->interval = dt > 0 && dt < 200 ? (float)dt : 25.0f;
	} else if ( c->reseed ) {
		// a stall or a burst moved the clock: restart the mean, but keep the jitter, which is what that stall showed
		c->reseed = 0;
		c->oMean = (float)newDelta;
		c->oPrev = newDelta;
	} else {
		if ( dt > 0 && dt < 200 ) {
			c->interval += ( dt - c->interval ) / 16.0f;
		}
		c->jitter += ( abs( newDelta - c->oPrev ) - c->jitter ) / 16.0f;
		c->oMean += ( newDelta - c->oMean ) / 16.0f;
		c->oPrev = newDelta;
	}
	c->lastSnapTime = snapServerTime;
	c->margin = p->floorMs + p->jitterK * c->jitter;
}

// stepRef: what one step a snapshot is worth, from the server time this snapshot covers. Never more than a whole
// step: after a stall or a loss the covered time is long, and a step of several ms back freezes the drawn time
// (clocksim: 0.04 to 0.25 freezes a second at a scale of up to 4, none at 1).
static float ClockStepScale( const clClock_t *c, const clClockParams_t *p, int covered ) {
	const float span = covered > 0 && covered < 1000 ? (float)covered : c->interval;
	return ClockClampf( span / p->stepRef, 1.0f / 16.0f, 1.0f );
}

// move the delta by step ms (fractional with stepRef), keeping what is below a millisecond for later
static void ClockStep( clClock_t *c, float step, int *serverTimeDelta ) {
	int whole;

	c->frac += step;
	whole = (int)c->frac;	// toward zero
	*serverTimeDelta += whole;
	c->frac -= whole;
}

int CL_ClockAdjust( clClock_t *c, const clClockParams_t *p, int snapServerTime, int realtime,
	int *serverTimeDelta, int *extrapolated ) {
	const int	newDelta = snapServerTime - realtime;
	const int	deltaDelta = abs( newDelta - *serverTimeDelta );
	const int	covered = c->lastAdjustTime ? snapServerTime - c->lastAdjustTime : 0;
	int			scaled = p->stepRef > 0;
	float		scale;

	c->lastAdjustTime = snapServerTime;

	if ( deltaDelta > RESET_TIME ) {
		c->reseed = 1;
		c->frac = 0;
		*serverTimeDelta = newDelta;
		return CLOCK_RESET;
	}
	if ( deltaDelta > 100 ) {
		// fast adjust, cut the difference in half
		c->reseed = 1;
		c->frac = 0;
		*serverTimeDelta = ( *serverTimeDelta + newDelta ) >> 1;
		return CLOCK_FAST;
	}

	ClockEstimate( c, p, snapServerTime, newDelta );
	// the granularity of +1 / -2 is too high for timescale modified frametimes
	if ( !p->steady ) {
		return CLOCK_DRIFT;
	}
	scale = scaled ? ClockStepScale( c, p, covered ) : 1.0f;
	if ( scale >= 1.0f ) {
		// a whole step: exactly stock's rule, so sv_fps 40 and below are unchanged (the fractional path truncates
		// the adaptive clock's step, where stock rounds: a target 0.75 ms ahead would never be reached). Any
		// remainder from faster snapshots is kept for later; the forward step is +1 either way
		scaled = 0;
	}

	// if any of the frames between this and the previous snapshot had to be extrapolated (adaptive: ran past the
	// newest snapshot), nudge our sense of time back a little. Whole, with stepRef too: the back-off only comes when
	// the clock ran short, and scaled down it recovers too slowly (clocksim at 60 fps: more frames past the newest
	// snapshot than stock; whole, fewer at every rate)
	if ( *extrapolated ) {
		*extrapolated = 0;
		*serverTimeDelta -= 2;
		return CLOCK_DRIFT;
	}

	if ( p->adaptive ) {
		// aim at the target, at most 1 ms forward and 2 back per step
		const float target = c->oMean - c->interval - c->margin;

		if ( scaled ) {
			ClockStep( c, ClockClampf( target - ( *serverTimeDelta + c->frac ), -2.0f * scale, scale ), serverTimeDelta );
		} else {
			const int step = (int)floorf( target - *serverTimeDelta + 0.5f );
			*serverTimeDelta += step < -2 ? -2 : step > 1 ? 1 : step;
		}
	} else {
		// otherwise, move our sense of time forward to minimize total latency
		if ( scaled ) {
			ClockStep( c, scale, serverTimeDelta );
		} else {
			*serverTimeDelta += 1;
		}
	}
	return CLOCK_DRIFT;
}

int CL_ClockEdge( const clClockParams_t *p ) {
	return p->adaptive ? 0 : 5;
}
