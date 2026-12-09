/*
===========================================================================
Copyright (C) 2026, xenjk contributors

This file is part of xenjk, an OpenJK derivative.

This program is free software; you can redistribute it and/or modify it
under the terms of the GNU General Public License version 2 as
published by the Free Software Foundation.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, see <http://www.gnu.org/licenses/>.
===========================================================================
*/

/*
=========================================================================
Frame-time overlay (UI-093)

cg_frameTime 1 draws, in the top-left corner (cg_frameTimeX/Y, 640x480
HUD units, default 4,60: below four console notify lines, which print
from the top-left corner), two lines and a graph:

  4.17 ms  240 fps
  p99 6.80 ms   1% low 142 fps   max 9.12 ms
  [bars, one per frame, newest on the right]

cg_frameTime 2 draws the two lines only. Off by default, not a cheat.

  ms / fps  mean frame time over the last FT_WINDOW_MSEC of real time, and
            the frame rate that mean gives
  p99       99th percentile frame time in that window: 99% of frames were
            this fast or faster
  1% low    1000 / the mean of the slowest 1% of frames in the window, the
            convention CapFrameX and most benchmark write-ups use
  max       the slowest frame in the window

The figures are recomputed every FT_STATS_MSEC; the graph moves every frame.
Bars are green up to 1.5x the window's median, yellow up to 2.5x, red past
that; the thin white line is the mean, the orange line the p99, and the
number at the top right is the graph's full height in ms.

The clock is QueryPerformanceCounter on Windows and CLOCK_MONOTONIC
elsewhere, sampled once per drawn frame, so a frame time is wall time from
one HUD draw to the next: the GPU wait and com_maxfps's sleep are in it,
as in cg_bench.c and PresentMon's FrameTime. trap->Milliseconds (what
cg_drawFPS and the cheat-only timegraph use) is whole milliseconds, too
coarse above 250 fps. A frame where the HUD was not drawn (cg_draw2D 0,
movie mode, intermission) breaks the chain instead of counting as one long
frame.
=========================================================================
*/

#include "cg_local.h"
#include "cg_frametime.h"
#include "ui/menudef.h"

#ifdef _WIN32
__declspec(dllimport) int __stdcall QueryPerformanceCounter( long long *count );
__declspec(dllimport) int __stdcall QueryPerformanceFrequency( long long *freq );
#else
#include <time.h>
#endif

#define FT_RING			8192	// frames kept; 5 s at 1600 fps
#define FT_WINDOW_MSEC	5000.0	// statistics window
#define FT_STATS_MSEC	250.0	// how often the text is recomputed
#define FT_MAX_MSEC		5000.0	// longer gaps are pauses, not frames

#define FT_GRAPH_W		200		// bars, one HUD unit each
#define FT_GRAPH_H		40
#define FT_TEXT_SCALE	0.55f

static vmCvar_t cg_frameTime;
static vmCvar_t cg_frameTimeX;
static vmCvar_t cg_frameTimeY;
static qboolean ftRegistered;

static struct {
	double	last;			// clock at the previous drawn frame, 0: no chain
	int		lastClientFrame;
	int		head;			// next slot
	int		filled;
	double	when[FT_RING];	// clock at the end of the frame
	float	ms[FT_RING];

	double	statsAt;
	int		n;
	float	mean, median, p99, low1, max;
	float	scale;			// graph full height, ms
	float	sorted[FT_RING];
} ft;

static double FT_NowMs( void ) {
#ifdef _WIN32
	static long long freq;
	long long now;

	if ( !freq )
		QueryPerformanceFrequency( &freq );
	QueryPerformanceCounter( &now );
	return (double)now * 1000.0 / (double)freq;
#else
	struct timespec ts;

	clock_gettime( CLOCK_MONOTONIC, &ts );
	return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1000000.0;
#endif
}

static int FT_CompareFloat( const void *a, const void *b ) {
	const float fa = *(const float *)a, fb = *(const float *)b;
	return ( fa > fb ) - ( fa < fb );
}

// the smallest of these that is at least ms
static float FT_NiceScale( float ms ) {
	static const float steps[] = { 2, 4, 5, 8, 10, 16, 20, 25, 33, 50, 100, 200, 500, 1000, 2000, 5000 };
	int i;

	for ( i = 0; i < (int)ARRAY_LEN( steps ); i++ ) {
		if ( steps[i] >= ms )
			return steps[i];
	}
	return steps[ARRAY_LEN( steps ) - 1];
}

static void FT_Stats( double now ) {
	int i, k, worst;
	double sum = 0.0;

	ft.n = 0;
	for ( i = 0; i < ft.filled; i++ ) {
		k = ( ft.head - 1 - i + FT_RING ) % FT_RING;
		if ( now - ft.when[k] > FT_WINDOW_MSEC )
			break;	// the ring is in time order, everything older is out too
		ft.sorted[ft.n++] = ft.ms[k];
	}
	if ( !ft.n )
		return;
	qsort( ft.sorted, ft.n, sizeof( ft.sorted[0] ), FT_CompareFloat );
	for ( i = 0; i < ft.n; i++ )
		sum += ft.sorted[i];
	ft.mean = (float)( sum / ft.n );
	ft.median = ft.sorted[ft.n / 2];
	ft.max = ft.sorted[ft.n - 1];
	k = (int)ceil( ft.n * 0.99 ) - 1;
	ft.p99 = ft.sorted[Com_Clampi( 0, ft.n - 1, k )];
	worst = ft.n / 100;
	if ( worst < 1 )
		worst = 1;
	sum = 0.0;
	for ( i = ft.n - worst; i < ft.n; i++ )
		sum += ft.sorted[i];
	ft.low1 = (float)( sum / worst );
	ft.scale = FT_NiceScale( Q_max( ft.p99 * 1.25f, ft.mean * 2.0f ) );
}

static void FT_Sample( void ) {
	const double now = FT_NowMs();

	if ( ft.last > 0.0 && cg.clientFrame == ft.lastClientFrame + 1 ) {
		const double ms = now - ft.last;

		if ( ms > 0.0 && ms < FT_MAX_MSEC ) {
			ft.when[ft.head] = now;
			ft.ms[ft.head] = (float)ms;
			ft.head = ( ft.head + 1 ) % FT_RING;
			if ( ft.filled < FT_RING )
				ft.filled++;
		}
	}
	ft.last = now;
	ft.lastClientFrame = cg.clientFrame;

	if ( now - ft.statsAt >= FT_STATS_MSEC ) {
		ft.statsAt = now;
		FT_Stats( now );
	}
}

static const float *FT_BarColor( float ms ) {
	static const vec4_t green = { 0.35f, 0.90f, 0.35f, 0.85f };
	static const vec4_t yellow = { 1.00f, 0.85f, 0.20f, 0.90f };
	static const vec4_t red = { 1.00f, 0.25f, 0.20f, 0.95f };

	if ( ms <= ft.median * 1.5f )
		return green;
	if ( ms <= ft.median * 2.5f )
		return yellow;
	return red;
}

static void FT_DrawGraph( float x, float y ) {
	static const vec4_t back = { 0.0f, 0.0f, 0.0f, 0.45f };
	static const vec4_t meanLine = { 1.0f, 1.0f, 1.0f, 0.55f };
	static const vec4_t p99Line = { 1.0f, 0.55f, 0.10f, 0.85f };
	static const vec4_t label = { 1.0f, 1.0f, 1.0f, 0.75f };
	const float bottom = y + FT_GRAPH_H;
	int i, k, bars;
	float h;
	const char *s;

	CG_FillRect( x, y, FT_GRAPH_W, FT_GRAPH_H, back );
	if ( ft.scale <= 0.0f )
		return;

	bars = Q_min( ft.filled, FT_GRAPH_W );
	for ( i = 0; i < bars; i++ ) {
		k = ( ft.head - 1 - i + FT_RING ) % FT_RING;
		h = ft.ms[k] / ft.scale * FT_GRAPH_H;
		if ( h > FT_GRAPH_H )
			h = FT_GRAPH_H;
		if ( h < 0.5f )
			h = 0.5f;
		CG_FillRect( x + FT_GRAPH_W - 1 - i, bottom - h, 1, h, FT_BarColor( ft.ms[k] ) );
	}

	h = ft.mean / ft.scale * FT_GRAPH_H;
	if ( h <= FT_GRAPH_H )
		CG_FillRect( x, bottom - h, FT_GRAPH_W, 0.5f, meanLine );
	h = ft.p99 / ft.scale * FT_GRAPH_H;
	if ( h <= FT_GRAPH_H )
		CG_FillRect( x, bottom - h, FT_GRAPH_W, 0.5f, p99Line );

	s = va( "%g ms", ft.scale );
	CG_Text_Paint( x + FT_GRAPH_W - 2 - CG_Text_Width( s, FT_TEXT_SCALE * 0.8f, FONT_SMALL ), y + 1,
		FT_TEXT_SCALE * 0.8f, (float *)label, s, 0, 0, ITEM_TEXTSTYLE_SHADOWED, FONT_SMALL );
}

void CG_FrameTime_Draw( void ) {
	static const vec4_t white = { 1.0f, 1.0f, 1.0f, 1.0f };
	static const vec4_t grey = { 0.80f, 0.80f, 0.80f, 1.0f };
	float x, y, lineH;
	const char *s;

	if ( !ftRegistered ) {
		trap->Cvar_Register( &cg_frameTime, "cg_frameTime", "0", CVAR_ARCHIVE );
		trap->Cvar_Register( &cg_frameTimeX, "cg_frameTimeX", "4", CVAR_ARCHIVE );
		trap->Cvar_Register( &cg_frameTimeY, "cg_frameTimeY", "60", CVAR_ARCHIVE );
		ftRegistered = qtrue;
	}
	trap->Cvar_Update( &cg_frameTime );
	if ( !cg_frameTime.integer ) {
		if ( ft.last > 0.0 )
			memset( &ft, 0, sizeof( ft ) );
		return;
	}
	trap->Cvar_Update( &cg_frameTimeX );
	trap->Cvar_Update( &cg_frameTimeY );

	FT_Sample();

	x = cg_frameTimeX.value;
	y = cg_frameTimeY.value;
	lineH = CG_Text_Height( "0", FT_TEXT_SCALE, FONT_SMALL ) + 2;

	if ( !ft.n ) {
		CG_Text_Paint( x, y, FT_TEXT_SCALE, (float *)grey, "frame time: measuring", 0, 0, ITEM_TEXTSTYLE_SHADOWED, FONT_SMALL );
		return;
	}

	s = va( "%.2f ms  %.0f fps", ft.mean, 1000.0f / ft.mean );
	CG_Text_Paint( x, y, FT_TEXT_SCALE, (float *)white, s, 0, 0, ITEM_TEXTSTYLE_SHADOWED, FONT_SMALL );
	y += lineH;
	s = va( "p99 %.2f ms   1%% low %.0f fps   max %.2f ms", ft.p99, 1000.0f / ft.low1, ft.max );
	CG_Text_Paint( x, y, FT_TEXT_SCALE, (float *)grey, s, 0, 0, ITEM_TEXTSTYLE_SHADOWED, FONT_SMALL );
	y += lineH + 2;

	if ( cg_frameTime.integer != 2 )
		FT_DrawGraph( x, y );
}
