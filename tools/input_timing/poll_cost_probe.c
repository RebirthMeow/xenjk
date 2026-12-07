/*
 * poll_cost_probe: what in_keyTiming 1 costs while the engine waits for the next frame.
 *
 *     poll_cost_probe SDL2.dll frame_ms work_ms seconds mode
 *
 * Runs Com_Frame's wait loop (codemp/qcommon/common.cpp) around a hidden SDL window, with
 * NET_Sleep as the client has it (select() on a bound UDP socket, timer resolution 1 ms as
 * Sys_PlatformInit sets it), for mode 0 (stock: one sleep of timeVal - 1, then the busy last
 * millisecond) or mode 1 (in_keyTiming 1: 1 ms slices and an input read after each).
 * "Work" is a busy loop standing in for the client frame and the renderer.
 *
 * It measures, by QueryThreadCycleTime on the frame thread:
 *   - CPU spent in the wait (sleeping costs nothing; waking, select and reads do),
 *   - CPU spent reading input (SDL_PollEvent until empty),
 *   - wakeups and reads per second,
 *   - how late each frame starts against its schedule (does slicing make frames late?).
 * The window gets no input, so a read here is the cost of an empty read: the events a
 * player makes are read either way, once each, only sooner with mode 1.
 */
#include <winsock2.h>
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>

#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "winmm.lib")

typedef int (__cdecl *pInit)(unsigned);
typedef void *(__cdecl *pCreateWindow)(const char *, int, int, int, int, unsigned);
typedef int (__cdecl *pPollEvent)(void *);
typedef void (__cdecl *pQuit)(void);
#define SDL_INIT_VIDEO 0x20u
#define SDL_WINDOW_HIDDEN 0x8u

static pPollEvent sdlPoll;
static SOCKET sock = INVALID_SOCKET;
static unsigned __int64 readCycles, frameReadCycles;
static long reads, wakeups;

static unsigned __int64 Cycles(void) {
	ULONG64 c;
	QueryThreadCycleTime(GetCurrentThread(), &c);
	return c;
}

static void ReadInput(void) {	/* IN_ProcessEvents: SDL_PollEvent until empty */
	unsigned char ev[64];
	unsigned __int64 c0 = Cycles();
	while ( sdlPoll(ev) )
		;
	readCycles += Cycles() - c0;
	frameReadCycles += Cycles() - c0;
	reads++;
}

static void NetSleep(int msec) {	/* NET_Sleep, client with its socket open */
	fd_set set;
	struct timeval tv;
	FD_ZERO(&set);
	FD_SET(sock, &set);
	tv.tv_sec = msec / 1000;
	tv.tv_usec = (msec % 1000) * 1000;
	select(0, &set, NULL, NULL, &tv);
	wakeups++;
}

int main(int argc, char **argv) {
	HMODULE dll;
	WSADATA wsa;
	struct sockaddr_in a;
	int frameMs, workMs, seconds, mode, frames = 0, lastPoll = 0;
	LARGE_INTEGER qf, q0, q1;
	unsigned __int64 waitCycles = 0, workCycles = 0, c0, c1, cyclesPerMs;
	double lateSum = 0, lateMax = 0, start, next;
	long lateOver1 = 0;

	if ( argc < 6 ) {
		fprintf(stderr, "usage: %s SDL2.dll frame_ms work_ms seconds mode\n", argv[0]);
		return 2;
	}
	frameMs = atoi(argv[2]); workMs = atoi(argv[3]); seconds = atoi(argv[4]); mode = atoi(argv[5]);

	dll = LoadLibraryA(argv[1]);
	if ( !dll ) { fprintf(stderr, "cannot load %s\n", argv[1]); return 1; }
	sdlPoll = (pPollEvent)GetProcAddress(dll, "SDL_PollEvent");
	if ( ((pInit)GetProcAddress(dll, "SDL_Init"))(SDL_INIT_VIDEO) != 0 ) return 1;
	if ( !((pCreateWindow)GetProcAddress(dll, "SDL_CreateWindow"))("poll_cost_probe", 0, 0, 64, 64, SDL_WINDOW_HIDDEN) ) return 1;

	WSAStartup(MAKEWORD(2, 2), &wsa);
	sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
	memset(&a, 0, sizeof(a));
	a.sin_family = AF_INET;
	a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	bind(sock, (struct sockaddr *)&a, sizeof(a));
	timeBeginPeriod(1);
	QueryPerformanceFrequency(&qf);

	/* cycles per millisecond of this core, for converting thread cycles to time */
	QueryPerformanceCounter(&q0);
	c0 = Cycles();
	do QueryPerformanceCounter(&q1); while ( (q1.QuadPart - q0.QuadPart) * 1000 < qf.QuadPart * 200 );
	cyclesPerMs = (Cycles() - c0) / 200;

	QueryPerformanceCounter(&q0);
	start = next = q0.QuadPart * 1000.0 / qf.QuadPart;
	while ( 1 ) {
		double now, late;
		int timeVal;

		/* frame start: how late against the schedule */
		QueryPerformanceCounter(&q1);
		now = q1.QuadPart * 1000.0 / qf.QuadPart;
		if ( now - start > seconds * 1000.0 ) break;
		late = now - next;
		if ( frames > 0 ) {
			lateSum += late;
			if ( late > lateMax ) lateMax = late;
			if ( late > 1.0 ) lateOver1++;
		}
		frames++;
		next += frameMs;
		if ( next < now - frameMs ) next = now;	/* fell behind: as Com_Frame, do not catch up */

		/* work */
		c0 = Cycles();
		do QueryPerformanceCounter(&q1); while ( (q1.QuadPart * 1000.0 / qf.QuadPart) - now < workMs );
		workCycles += Cycles() - c0;

		/* Com_Frame's wait (common.cpp), Com_TimeVal in whole ms */
		c0 = Cycles();
		frameReadCycles = 0;
		{
			for ( ;; ) {
				QueryPerformanceCounter(&q1);
				timeVal = (int)(next - q1.QuadPart * 1000.0 / qf.QuadPart);
				if ( timeVal <= 0 ) break;
				if ( timeVal < 1 ) NetSleep(0);
				else NetSleep(mode == 1 && timeVal - 1 > 1 ? 1 : timeVal - 1);	/* IN_WaitSlice */
				if ( mode == 1 ) {	/* IN_PollDuringWait: at most once per ms */
					int ms = (int)timeGetTime();
					if ( ms != lastPoll ) { lastPoll = ms; ReadInput(); }
				}
			}
		}
		c1 = Cycles();
		waitCycles += (c1 - c0) - frameReadCycles;	/* the wait without its reads */
		ReadInput();	/* IN_Frame, both modes */
	}

	{
		double secs = seconds;
		double readMs = (double)readCycles / cyclesPerMs;
		double waitMs = (double)waitCycles / cyclesPerMs;
		printf("COST frame=%d work=%d in_keyTiming=%d seconds=%d frames=%d fps=%.1f "
			"wakeups_per_s=%.0f reads_per_s=%.0f read_us=%.2f "
			"wait_cpu_ms_per_s=%.2f read_cpu_ms_per_s=%.2f work_cpu_ms_per_s=%.1f "
			"late_mean_ms=%.3f late_max_ms=%.2f frames_late_over_1ms=%ld\n",
			frameMs, workMs, mode, seconds, frames, frames / secs,
			wakeups / secs, reads / secs, reads ? readMs * 1000.0 / reads : 0.0,
			waitMs / secs, readMs / secs, (double)workCycles / cyclesPerMs / secs,
			lateSum / (frames - 1), lateMax, lateOver1);
	}
	((pQuit)GetProcAddress(dll, "SDL_Quit"))();
	timeEndPeriod(1);
	return 0;
}
