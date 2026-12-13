/*
clocksim: the client clock (codemp/client/cl_clock.cpp, built as it is) against simulated links, so a change to its
drift rule is measured before it is played (netcode design, Layer C).

    g++ -O2 -std=c++17 -I codemp/client tools/latency/clocksim.cpp codemp/client/cl_clock.cpp -o clocksim
    ./clocksim                      the standard matrix (profiles x server/client rates x clock modes)
    ./clocksim --seconds 300 --seeds 3

What it models, as the engine does it:
- the server makes a snapshot every 1000/sv_fps ms of server time (sv_snapsPolicy 1: every frame), sent up to 1 ms
  late (the server's frame loop sleeps in whole milliseconds);
- the link is netimpair.py's: one-way delay plus a normal sample of the jitter, never below zero, in order, loss,
  and holds of stall ms every few seconds that release as a burst; the profiles are netimpair's;
- the client runs frames of 1000/com_maxfps whole ms (Com_Frame), now and then 1 to 3 ms longer (a slow frame),
  with cls.realtime the frame's whole-ms start; packets that arrived by a frame's start are read in that frame
  (Com_EventLoop before CL_Frame), and the newest becomes cl.snap;
- CL_SetCGameTime: serverTime = realtime + delta, never backwards, the edge check, then CL_ClockAdjust when a new
  snapshot came, as cl_cgame.cpp calls it.

What it reports, per run, after 5 s to settle (the cl_clockLab counters, plus two):
  overrun%  frames drawn past the newest snapshot (the cgame has nothing to move towards: other players stutter)
  near%     frames within 5 ms of it
  buf       mean ms the drawn time is behind the newest snapshot: the delay the clock adds
  moves/s   frames a second where the drawn time did not advance by the frame's length (the clock stepped)
  stepErr   rms ms of those differences (cl_clockLab's "step err")
  holds/s   frames a second where the drawn time stood still (a back-off larger than the frame)
  rst/fst   resets and fast adjusts
*/
#include "cl_clock.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>
#include <vector>

struct Profile {
	const char	*name;
	double		delay, jitter, loss, stallMs, stallLo, stallHi;
};

// netimpair.py's profiles (delays one-way, jitter per direction)
static const Profile PROFILES[] = {
	{ "lan",       0,  0,   0,     0,   0, 0 },
	{ "clean50",   25, 0,   0,     0,   0, 0 },
	{ "jitter100", 50, 5.7, 0,     0,   0, 0 },
	{ "stall100",  50, 5.7, 0.005, 180, 3, 8 },
};

struct Mode {
	const char	*name;
	int			adaptive;
	float		stepRef;
};

static const Mode MODES[] = {
	{ "stock",           0, 0 },
	{ "stock ref25",     0, 25 },
	{ "stock ref33",     0, 33 },
	{ "stock ref50",     0, 50 },
	{ "adaptive",        1, 0 },
	{ "adaptive ref25",  1, 25 },
};

struct Result {
	long	frames = 0, overrun = 0, nearEdge = 0, moves = 0, holds = 0;
	double	bufSum = 0, errSq = 0, seconds = 0;
	int		resets = 0, fasts = 0;

	void add( const Result &o ) {
		frames += o.frames; overrun += o.overrun; nearEdge += o.nearEdge; moves += o.moves; holds += o.holds;
		bufSum += o.bufSum; errSq += o.errSq; seconds += o.seconds; resets += o.resets; fasts += o.fasts;
	}
};

static Result Run( const Profile &pf, const Mode &m, int svFps, int clFps, double seconds, unsigned seed ) {
	std::mt19937_64		rng( seed );
	std::normal_distribution<double>		gauss( 0.0, 1.0 );
	std::uniform_real_distribution<double>	uni( 0.0, 1.0 );

	// the link: snapshot server times and their arrival (client wall ms); the server clock runs offset from the wall
	const int		snapMsec = 1000 / svFps;
	const double	svOffset = 123456.0 + uni( rng ) * 1000;	// server time = wall + offset
	const double	endWall = seconds * 1000 + 1000;
	std::vector<std::pair<double, int>> arrivals;		// (arrival wall ms, snapshot server time)
	double			lastRelease = 0, stallStart = 1e18, stallEnd = 1e18;

	if ( pf.stallMs > 0 ) {
		stallStart = 1000 * ( pf.stallLo + uni( rng ) * ( pf.stallHi - pf.stallLo ) );
		stallEnd = stallStart + pf.stallMs;
	}
	for ( int st = (int)ceil( svOffset / snapMsec ) * snapMsec; st - svOffset < endWall; st += snapMsec ) {
		const double sent = st - svOffset + uni( rng );
		if ( pf.loss > 0 && uni( rng ) < pf.loss ) {
			continue;
		}
		double release = sent + std::max( 0.0, pf.delay + pf.jitter * gauss( rng ) );
		release = std::max( release, lastRelease );		// in order
		while ( release >= stallEnd ) {				// a later hold
			stallStart = stallEnd + 1000 * ( pf.stallLo + uni( rng ) * ( pf.stallHi - pf.stallLo ) );
			stallEnd = stallStart + pf.stallMs;
		}
		if ( release >= stallStart ) {
			release = stallEnd;					// held: released as a burst when the hold ends
		}
		lastRelease = release;
		arrivals.emplace_back( release, st );
	}

	// the client
	clClockParams_t	p = {};
	clClock_t		clk = {};
	p.adaptive = m.adaptive;
	p.jitterK = 2.5f;
	p.floorMs = 2.0f;
	p.stepRef = m.stepRef;
	p.steady = 1;

	const int	frameMsec = std::max( 1, 1000 / clFps );
	size_t		next = 0;
	int			wall = 0, snapTime = 0, active = 0, delta = 0, extrapolated = 0;
	int			serverTime = 0, oldServerTime = 0, prevWall = 0, prevDrawn = 0;
	Result		r;

	while ( wall < seconds * 1000 ) {
		// a frame: read what has arrived
		int newSnap = 0;
		while ( next < arrivals.size() && arrivals[next].first <= wall ) {
			snapTime = arrivals[next].second;
			newSnap = 1;
			next++;
		}
		const int realtime = wall;
		if ( !active ) {
			if ( newSnap ) {	// CL_FirstSnapshot
				active = 1;
				delta = snapTime - realtime;
				oldServerTime = snapTime;
				newSnap = 0;
			}
		}
		if ( active ) {
			// CL_SetCGameTime
			serverTime = realtime + delta;
			if ( serverTime < oldServerTime ) {
				serverTime = oldServerTime;
			}
			oldServerTime = serverTime;
			if ( realtime + delta >= snapTime - CL_ClockEdge( &p ) ) {
				extrapolated = 1;
			}

			if ( wall >= 5000 ) {
				const int buf = snapTime - serverTime;
				const int err = ( serverTime - prevDrawn ) - ( wall - prevWall );
				r.frames++;
				r.overrun += buf < 0;
				r.nearEdge += buf < 5;
				r.bufSum += buf;
				r.moves += err != 0;
				r.holds += serverTime == prevDrawn;
				r.errSq += (double)err * err;
			}
			prevDrawn = serverTime;
			prevWall = wall;

			if ( newSnap ) {
				const int res = CL_ClockAdjust( &clk, &p, snapTime, realtime, &delta, &extrapolated );
				if ( wall >= 5000 ) {
					r.resets += res == CLOCK_RESET;
					r.fasts += res == CLOCK_FAST;
				}
				if ( res == CLOCK_RESET ) {
					oldServerTime = snapTime;
				}
			}
		}

		// the next frame: the frame cap, now and then a slow frame
		int len = frameMsec;
		if ( uni( rng ) < 0.03 ) {
			len += 1 + (int)( uni( rng ) * 3 );
		}
		wall += len;
	}
	r.seconds = seconds - 5;
	return r;
}

int main( int argc, char **argv ) {
	double	seconds = 120;
	int		seeds = 3;

	for ( int i = 1; i + 1 < argc; i += 2 ) {
		if ( !strcmp( argv[i], "--seconds" ) ) seconds = atof( argv[i + 1] );
		else if ( !strcmp( argv[i], "--seeds" ) ) seeds = atoi( argv[i + 1] );
	}

	const int CASES[][2] = { { 125, 125 }, { 125, 250 }, { 125, 60 }, { 40, 125 } };	// sv_fps, com_maxfps

	for ( const auto &cs : CASES ) {
		for ( const Profile &pf : PROFILES ) {
			if ( !strcmp( pf.name, "lan" ) ) {
				continue;
			}
			printf( "\nsv_fps %d, com_maxfps %d, %s (%d s x %d seeds)\n", cs[0], cs[1], pf.name, (int)seconds, seeds );
			printf( "  %-15s %8s %7s %6s %8s %8s %8s %7s\n", "mode", "overrun%", "near%", "buf", "moves/s",
				"stepErr", "holds/s", "rst/fst" );
			for ( const Mode &m : MODES ) {
				Result t;
				for ( int s = 0; s < seeds; s++ ) {
					t.add( Run( pf, m, cs[0], cs[1], seconds, 1000u * s + 7u ) );
				}
				printf( "  %-15s %8.2f %7.1f %6.1f %8.1f %8.2f %8.2f %3d/%-3d\n", m.name,
					100.0 * t.overrun / t.frames, 100.0 * t.nearEdge / t.frames, t.bufSum / t.frames,
					t.moves / t.seconds, sqrt( t.errSq / t.frames ), t.holds / t.seconds, t.resets, t.fasts );
			}
		}
	}
	return 0;
}
