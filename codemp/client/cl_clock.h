/*
===========================================================================
The client clock's drift rule, apart from the engine (netcode design, Layer C)

CL_AdjustTimeDelta (cl_cgame.cpp) calls this when a new snapshot arrives; tools/latency/clocksim.cpp runs the same
code against simulated links, so a change here is measured before it is played. No engine headers: plain C types.

Each new snapshot moves serverTimeDelta (cl.serverTime = realtime + serverTimeDelta). Far off: reset (> 500 ms) or
cut the gap in half (> 100 ms), as stock. Otherwise drift:
  stock    +1 ms, or -2 ms if a frame came within the edge (5 ms) of the newest snapshot;
  adaptive aim at mean(o) - interval - margin, at most +1 / -2 ms (cl_interpAdaptive).
Stock tuned those steps for one snapshot every 25 to 50 ms. At sv_fps 125 a snapshot comes every 8 ms, so the same
steps move the clock up to five times as far per second, and it steps nearly every frame. stepRef > 0 scales the
forward steps (and the adaptive clock's steps towards its target) by the server time they cover over stepRef ms,
1/16 to 1, keeping the remainder below a millisecond: the clock creeps forward as fast per second at any snapshot
rate as stock did at one snapshot every stepRef ms. The -2 ms back-off stays whole. 25 is stock JKA's 40 snapshots
a second, where it changes nothing; the default is 0 (stock) until it is tried in live play. Measured with
tools/latency/clocksim.cpp (see docs/guide/netcode.md).
Idea from NewJK (jkanewmod/NewJK 40e10bb), which scales both ways and up to 4x; clocksim showed both hurt.
===========================================================================
*/
#pragma once

typedef struct clClockParams_s {
	int		adaptive;		// cl_interpAdaptive
	float	jitterK;		// cl_interpJitterK
	float	floorMs;		// cl_interpFloor
	float	stepRef;		// cl_timeStepRef: ms of server time one stock step stands for; 0: one step a snapshot (stock)
	int		steady;			// timescale is 0 or 1 (drift is off otherwise, as stock)
} clClockParams_t;

typedef struct clClock_s {
	int		init, reseed;	// reseed: the clock was moved (fast adjust or reset); keep the jitter, restart the mean
	int		lastSnapTime, oPrev;
	float	interval, oMean, jitter, margin;
	int		lastAdjustTime;	// snapshot server time at the previous call
	float	frac;			// stepRef: the part of the scaled steps below a millisecond
} clClock_t;

enum { CLOCK_DRIFT, CLOCK_FAST, CLOCK_RESET };

// one new snapshot: moves *serverTimeDelta, clears *extrapolated when it was used; returns CLOCK_*
int CL_ClockAdjust( clClock_t *c, const clClockParams_t *p, int snapServerTime, int realtime,
	int *serverTimeDelta, int *extrapolated );

// how close to the newest snapshot (ms, without timeNudge) a frame counts as having nearly run out
int CL_ClockEdge( const clClockParams_t *p );
