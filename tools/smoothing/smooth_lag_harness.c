/*
smooth_lag_harness: drawn lag of a smoothed remote player at several frame rates.

Builds codemp/cgame/cg_smoothclients.c as it is and runs a copy of the
cg_smoothClients block of CG_Player (codemp/cgame/cg_players.c): the snap test
on the per-frame factor, then beamEnd += (lerpOrigin - beamEnd) * factor, with
the factor from CG_SmoothClientsFactor. lerpOrigin is a remote player moving
at a constant speed along x, as snapshot interpolation would place it.

Frame times are what com_maxfps gives: 1000 / N ms in whole milliseconds
(60 -> 16 ms, 125 -> 8, 250 -> 4, 500 -> 2), plus a 125 fps run with 7, 8 and
9 ms frames.

Part 2 checks that cg_smoothClientsFPS 125 on 8 ms frames gives the same drawn
origins, bit for bit, as the stock code, along a path with turns, speed
changes and a teleport, for each of the three factors.

Build: cl /nologo /O2 /fp:precise /I codemp/cgame tools/smoothing/smooth_lag_harness.c codemp/cgame/cg_smoothclients.c
Run:   smooth_lag_harness
*/
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "cg_smoothclients.h"

typedef float vec3_t[3];

static float DistanceSquared(const vec3_t a, const vec3_t b)
{
	float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
	return x * x + y * y + z * z;
}

/* the block from CG_Player, ordinary case (fTolerance 20000) */
static void Smooth(vec3_t beamEnd, vec3_t lerpOrigin, float smoothFactor, int frametime, int refFPS)
{
	vec3_t posDif;
	int k;
	const float fTolerance = 20000.0f;

	if ( DistanceSquared(beamEnd, lerpOrigin) > smoothFactor * fTolerance ) {
		beamEnd[0] = lerpOrigin[0]; beamEnd[1] = lerpOrigin[1]; beamEnd[2] = lerpOrigin[2];
	}
	for ( k = 0; k < 3; k++ )
		posDif[k] = lerpOrigin[k] - beamEnd[k];
	smoothFactor = CG_SmoothClientsFactor(smoothFactor, frametime, refFPS);
	for ( k = 0; k < 3; k++ ) {
		beamEnd[k] = beamEnd[k] + posDif[k] * smoothFactor;
		lerpOrigin[k] = beamEnd[k];
	}
}

/* mean drawn lag, ms of motion, over the second half of 4 s */
static double Lag(float factor, const int *frames, int nFrames, int refFPS, float speed, double *maxLag)
{
	vec3_t beamEnd = {0, 0, 0}, lerp;
	double t = 0, sum = 0, worst = 0;
	int i = 0, n = 0;
	while ( t < 4000 ) {
		int dt = frames[i++ % nFrames];
		double truePos, lag;
		t += dt;
		truePos = speed * t / 1000.0;
		lerp[0] = (float)truePos; lerp[1] = 0; lerp[2] = 0;
		Smooth(beamEnd, lerp, factor, dt, refFPS);
		lag = (truePos - lerp[0]) / speed * 1000.0;
		if ( t > 2000 ) {
			sum += lag; n++;
			if ( lag > worst ) worst = lag;
		}
	}
	*maxLag = worst;
	return sum / n;
}

int main(void)
{
	static const int f60[] = {16}, f125[] = {8}, f250[] = {4}, f500[] = {2}, f125j[] = {8, 7, 9, 8, 8, 9, 7, 8};
	struct { const char *name; const int *frames; int n; } rates[] = {
		{"60 (16 ms)", f60, 1}, {"125 (8 ms)", f125, 1}, {"250 (4 ms)", f250, 1}, {"500 (2 ms)", f500, 1},
		{"125 (7/8/9 ms)", f125j, 8},
	};
	static const float factors[] = {0.5f, 0.6f, 0.2f};
	static const char *factorNames[] = {"0.5 ordinary", "0.6 Speed or Rage", "0.2 held"};
	int r, f, refs[] = {0, 125};

	printf("Part 1: drawn lag behind lerpOrigin, remote player at a constant 300 u/s, ms of motion (mean / max over 2..4 s)\n\n");
	printf("| factor | viewer fps (frame) | stock (cg_smoothClientsFPS 0) | cg_smoothClientsFPS 125 |\n|---|---|---|---|\n");
	for ( f = 0; f < 3; f++ ) {
		for ( r = 0; r < 5; r++ ) {
			double m0, m1, w0, w1;
			m0 = Lag(factors[f], rates[r].frames, rates[r].n, refs[0], 300.0f, &w0);
			m1 = Lag(factors[f], rates[r].frames, rates[r].n, refs[1], 300.0f, &w1);
			printf("| %s | %s | %.2f / %.2f | %.2f / %.2f |\n", factorNames[f], rates[r].name, m0, w0, m1, w1);
		}
	}

	printf("\nPart 2: cg_smoothClientsFPS 125 against stock on 8 ms frames, same path, bit-for-bit\n\n");
	for ( f = 0; f < 3; f++ ) {
		vec3_t a = {0, 0, 0}, b = {0, 0, 0};
		int i, differ = 0, snaps = 0;
		for ( i = 0; i < 5000; i++ ) {
			double t = i * 8 / 1000.0;
			vec3_t la, lb;
			/* curving, speeding up and slowing down, and a 500 u teleport every 1000 frames */
			la[0] = (float)(300.0 * t + 80.0 * sin(t * 3.0) + (i / 1000) * 500.0);
			la[1] = (float)(150.0 * cos(t * 1.7) * (1.0 + 0.5 * sin(t)));
			la[2] = (float)(fabs(sin(t * 2.3)) * 40.0);
			memcpy(lb, la, sizeof(la));
			if ( DistanceSquared(a, la) > factors[f] * 20000.0f ) snaps++;
			Smooth(a, la, factors[f], 8, 0);
			Smooth(b, lb, factors[f], 8, 125);
			if ( memcmp(a, b, sizeof(a)) || memcmp(la, lb, sizeof(la)) ) differ++;
		}
		printf("factor %s: 5000 frames, %d snaps, %d frames differ\n", factorNames[f], snaps, differ);
	}
	return 0;
}
