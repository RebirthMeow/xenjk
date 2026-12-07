/*
key_timing_probe: how much of a key tap reaches the movement commands?

Windows only, a test for in_keyTiming (shared/sdl/sdl_input.cpp). It loads the
SDL2.dll named on the command line, opens a hidden SDL window and runs a frame
loop shaped like Com_Frame (codemp/qcommon/common.cpp): some work (standing in
for the client and renderer), a wait until the frame is due, then one read of
SDL. A second thread posts WM_KEYDOWN / WM_KEYUP for W to the window at known
times. Real Windows messages go through SDL's own message pump, so the stamps
are the ones the engine would see.

Each key event is stamped the way Sys_QueEvent stamps it (time 0 = the time it
is read). Mode 0 reads SDL once per frame after the wait (stock). Mode 1 also
reads it every millisecond during the wait (in_keyTiming 1: IN_WaitSlice and
IN_PollDuringWait) and stamps each key event halfway between the previous read
and the one that found it. The stamps then go through a copy of IN_KeyDown, IN_KeyUp,
CL_KeyState and CL_KeyMove (codemp/client/cl_input.cpp, run on) to give the
forwardmove of every command. rightmove and upmove use the same CL_KeyState
path with the same speed, so they would read the same.

The probe also prints, per event, SDL's own event timestamp and the Windows
message time (GetMessageTime in the SDL message hook), to show whether either
carries the press time.

Usage: key_timing_probe <SDL2.dll> <frame ms> <work ms> <taps> <mode 0|1>
Lines: TAP (one per tap), STAMP (one per event), SUMMARY.
*/
#include <windows.h>
#include <mmsystem.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define SDL_MAIN_HANDLED
#include "SDL.h"

typedef int (SDLCALL *pInit)(Uint32);
typedef SDL_Window *(SDLCALL *pCreateWindow)(const char *, int, int, int, int, Uint32);
typedef int (SDLCALL *pPollEvent)(SDL_Event *);
typedef Uint32 (SDLCALL *pGetTicks)(void);
typedef void (SDLCALL *pGetVersion)(SDL_version *);
typedef void (SDLCALL *pSetHook)(SDL_WindowsMessageHook, void *);
typedef void (SDLCALL *pQuit)(void);

static pPollEvent sdlPoll;
static pGetTicks sdlTicks;

#define MAX_TAPS 256
#define MAX_CMDS 20000
static volatile LONG postTime[2][MAX_TAPS];	/* timeGetTime() at post: 0 down, 1 up */
static volatile LONG postTick[2][MAX_TAPS];	/* GetTickCount() at post, GetMessageTime()'s base */
static int msgTime[2][MAX_TAPS], msgCount[2];
static int frameMs, workMs, taps;
static HWND gameWnd;

static void SDLCALL Hook(void *userdata, void *hWnd, unsigned int message, Uint64 wParam, Sint64 lParam)
{
	(void)userdata; (void)hWnd; (void)lParam;
	if ( wParam != 'W' )
		return;
	if ( message == WM_KEYDOWN && msgCount[0] < MAX_TAPS )
		msgTime[0][msgCount[0]++] = (int)GetMessageTime();
	else if ( message == WM_KEYUP && msgCount[1] < MAX_TAPS )
		msgTime[1][msgCount[1]++] = (int)GetMessageTime();
}

/* Taps of 1.5 frames plus 0..2 ms, presses spread over the frame by
   stepping the gap 1 ms at a time. */
static DWORD WINAPI Poster(LPVOID arg)
{
	int n;
	(void)arg;
	Sleep(500);
	for ( n = 0; n < taps; n++ ) {
		Sleep(frameMs * 3 + (n % frameMs));
		postTime[0][n] = (LONG)timeGetTime();
		postTick[0][n] = (LONG)GetTickCount();
		PostMessageA(gameWnd, WM_KEYDOWN, 'W', 0x00110001);
		Sleep(frameMs + frameMs / 2 + (n % 3));
		postTime[1][n] = (LONG)timeGetTime();
		postTick[1][n] = (LONG)GetTickCount();
		PostMessageA(gameWnd, WM_KEYUP, 'W', 0xC0110001);
	}
	return 0;
}

/* --- the engine's event queue, reduced to W presses ------------------- */
typedef struct { int time, down, sdlTime; } keyEvent_t;
static keyEvent_t que[1024];
static int queHead, queTail;
static int sdlStamp[2][MAX_TAPS], queStamp[2][MAX_TAPS], seen[2];

/* IN_ProcessEvents + Sys_QueEvent( keyTime, SE_KEY, ... ): mode 0 stamps an
   event when it is read; mode 1 halfway between the previous read and this one */
static int mode, lastRead;
static void ReadSDL(void)
{
	SDL_Event e;
	int keyTime, now = (int)timeGetTime();
	keyTime = now;
	if ( mode == 1 && lastRead && now - lastRead < 1000 )
		keyTime = lastRead + (now - lastRead) / 2;
	lastRead = now;
	while ( sdlPoll(&e) ) {
		if ( (e.type == SDL_KEYDOWN || e.type == SDL_KEYUP) && e.key.keysym.scancode == SDL_SCANCODE_W && !e.key.repeat ) {
			int ticksOffset = (int)timeGetTime() - (int)sdlTicks();
			keyEvent_t *ev = &que[queHead++ & 1023];
			ev->time = keyTime;
			ev->down = e.type == SDL_KEYDOWN;
			ev->sdlTime = (int)e.key.timestamp + ticksOffset;
		}
	}
}

/* --- copy of codemp/client/cl_input.cpp IN_KeyDown / IN_KeyUp / CL_KeyState */
typedef struct { int down[2]; unsigned downtime; unsigned msec; int active; } kbutton_t;
static kbutton_t in_forward;
static int com_frameTime, old_com_frameTime;
static unsigned frame_msec;

static void IN_KeyDown(kbutton_t *b, int k, unsigned time)
{
	if ( k == b->down[0] || k == b->down[1] ) return;
	if ( !b->down[0] ) b->down[0] = k; else if ( !b->down[1] ) b->down[1] = k; else return;
	if ( b->active ) return;
	b->downtime = time;
	b->active = 1;
}

static void IN_KeyUp(kbutton_t *b, int k, unsigned uptime)
{
	if ( b->down[0] == k ) b->down[0] = 0; else if ( b->down[1] == k ) b->down[1] = 0; else return;
	if ( b->down[0] || b->down[1] ) return;
	b->active = 0;
	if ( uptime ) b->msec += uptime - b->downtime; else b->msec += frame_msec / 2;
	b->active = 0;
}

static float CL_KeyState(kbutton_t *key)
{
	float val;
	int msec = key->msec;
	key->msec = 0;
	if ( key->active ) {
		if ( !key->downtime ) msec = com_frameTime;
		else msec += com_frameTime - key->downtime;
		key->downtime = com_frameTime;
	}
	val = (float)msec / frame_msec;
	if ( val < 0 ) val = 0;
	if ( val > 1 ) val = 1;
	return val;
}

static int ClampChar(int i) { return i < -128 ? -128 : (i > 127 ? 127 : i); }

/* one command per frame: time and forwardmove */
static int cmdTime[MAX_CMDS], cmdForward[MAX_CMDS], cmdCount;

int main(int argc, char **argv)
{
	HMODULE dll;
	pInit sdlInit; pCreateWindow sdlCreate; pGetVersion sdlVersion; pSetHook sdlHook; pQuit sdlQuit;
	SDL_version v;
	int n, k, nextFrame, lastPoll = 0;
	double errSum[3] = {0};
	long errCount = 0;
	double heldTrue = 0, heldCmd = 0, firstErrSum = 0;

	if ( argc < 6 ) {
		fprintf(stderr, "usage: %s SDL2.dll frame_ms work_ms taps mode\n", argv[0]);
		return 2;
	}
	frameMs = atoi(argv[2]);
	workMs = atoi(argv[3]);
	taps = atoi(argv[4]);
	if ( taps > MAX_TAPS ) taps = MAX_TAPS;
	mode = atoi(argv[5]);

	dll = LoadLibraryA(argv[1]);
	if ( !dll ) { fprintf(stderr, "cannot load %s\n", argv[1]); return 1; }
	sdlInit = (pInit)GetProcAddress(dll, "SDL_Init");
	sdlCreate = (pCreateWindow)GetProcAddress(dll, "SDL_CreateWindow");
	sdlPoll = (pPollEvent)GetProcAddress(dll, "SDL_PollEvent");
	sdlTicks = (pGetTicks)GetProcAddress(dll, "SDL_GetTicks");
	sdlVersion = (pGetVersion)GetProcAddress(dll, "SDL_GetVersion");
	sdlHook = (pSetHook)GetProcAddress(dll, "SDL_SetWindowsMessageHook");
	sdlQuit = (pQuit)GetProcAddress(dll, "SDL_Quit");

	timeBeginPeriod(1);
	sdlVersion(&v);
	if ( sdlInit(SDL_INIT_VIDEO) != 0 ) { fprintf(stderr, "SDL_Init failed\n"); return 1; }
	if ( !sdlCreate("key_timing_probe", 0, 0, 64, 64, SDL_WINDOW_HIDDEN) ) { fprintf(stderr, "no window\n"); return 1; }
	gameWnd = FindWindowA(NULL, "key_timing_probe");
	if ( !gameWnd ) { fprintf(stderr, "no hwnd\n"); return 1; }
	sdlHook(Hook, NULL);

	CreateThread(NULL, 0, Poster, NULL, 0, NULL);
	com_frameTime = old_com_frameTime = nextFrame = (int)timeGetTime();
	while ( seen[1] < taps && cmdCount < MAX_CMDS ) {
		int now, start = (int)timeGetTime();
		/* work: the client frame and the renderer, input not read */
		while ( (int)timeGetTime() - start < workMs )
			;
		/* Com_Frame's wait, then IN_Frame */
		nextFrame += frameMs;
		while ( (now = (int)timeGetTime()) < nextFrame ) {
			Sleep(1);	/* NET_Sleep(IN_WaitSlice(timeVal - 1)) with in_keyTiming 1 */
			if ( mode == 1 && (now = (int)timeGetTime()) != lastPoll ) {	/* IN_PollDuringWait */
				lastPoll = now;
				ReadSDL();
			}
		}
		if ( nextFrame < (int)timeGetTime() - frameMs )
			nextFrame = (int)timeGetTime();
		ReadSDL();	/* IN_Frame */

		/* Com_EventLoop: run the events, com_frameTime = time the queue emptied */
		while ( queTail < queHead ) {
			keyEvent_t *ev = &que[queTail++ & 1023];
			int d = ev->down ? 0 : 1;
			if ( seen[d] < MAX_TAPS ) {
				queStamp[d][seen[d]] = ev->time;
				sdlStamp[d][seen[d]] = ev->sdlTime;
				seen[d]++;
			}
			if ( ev->down ) IN_KeyDown(&in_forward, 17, (unsigned)ev->time);
			else IN_KeyUp(&in_forward, 17, (unsigned)ev->time);
		}
		com_frameTime = (int)timeGetTime();

		/* CL_CreateNewCommands + CL_KeyMove, cl_run 1 */
		frame_msec = com_frameTime - old_com_frameTime;
		if ( frame_msec < 1 ) frame_msec = 1;
		if ( frame_msec > 200 ) frame_msec = 200;
		old_com_frameTime = com_frameTime;
		cmdTime[cmdCount] = com_frameTime;
		cmdForward[cmdCount] = ClampChar((int)(127 * CL_KeyState(&in_forward)));
		cmdCount++;
	}

	printf("SDL %d.%d.%d frame %d ms work %d ms taps %d in_keyTiming %d\n", v.major, v.minor, v.patch, frameMs, workMs, taps, mode);
	for ( n = 0; n < taps && n < seen[0] && n < seen[1]; n++ ) {
		int down = postTime[0][n], up = postTime[1][n];
		int first = -1, last = -1, sum = 0;
		double trueFirst, trueLast;
		for ( k = 0; k < cmdCount; k++ ) {
			if ( cmdTime[k] > down && cmdForward[k] && first < 0 ) first = k;
			if ( cmdTime[k] > down && cmdForward[k] ) { last = k; sum += cmdForward[k]; }
			if ( cmdTime[k] > up + 3 * frameMs ) break;
		}
		/* the first and last command whose frame contains the press or release */
		{
			int fd = -1, fu = -1;
			for ( k = 1; k < cmdCount; k++ ) {
				if ( fd < 0 && cmdTime[k] >= down ) fd = k;
				if ( fu < 0 && cmdTime[k] >= up ) fu = k;
			}
			if ( fd < 0 || fu < 0 ) continue;
			trueFirst = 127.0 * (cmdTime[fd] - down) / (cmdTime[fd] - cmdTime[fd - 1]);
			trueLast = 127.0 * (up - cmdTime[fu - 1]) / (cmdTime[fu] - cmdTime[fu - 1]);
			if ( trueFirst > 127 ) trueFirst = 127;
			if ( trueLast > 127 ) trueLast = 127;
			printf("TAP n=%d press_in_frame=%d/%d held=%d first_cmd=%d (true %.0f) last_cmd=%d (true %.0f) cmds=%d sum=%d (true %.0f)\n",
				n, down - cmdTime[fd - 1], cmdTime[fd] - cmdTime[fd - 1], up - down,
				cmdForward[fd], trueFirst, cmdForward[fu], trueLast, last - first + 1, sum,
				127.0 * (up - down) * cmdCount / (double)(cmdTime[cmdCount - 1] - cmdTime[0]));
			firstErrSum += abs(cmdForward[fd] - (int)(trueFirst + 0.5));
			heldTrue += up - down;
			heldCmd += sum * (double)(cmdTime[cmdCount - 1] - cmdTime[0]) / cmdCount / 127.0;
		}
		for ( k = 0; k < 2; k++ ) {
			int post = postTime[k][n];
			printf("STAMP tap=%d %s queued=%+d sdl=%+d msg=%+d (against GetTickCount at post)\n", n, k ? "up" : "down",
				queStamp[k][n] - post, sdlStamp[k][n] - post, msgTime[k][n] - postTick[k][n]);
			errSum[0] += abs(queStamp[k][n] - post);
			errSum[1] += abs(sdlStamp[k][n] - post);
			errCount++;
		}
	}
	if ( errCount )
		printf("SUMMARY SDL %d.%d.%d frame=%d work=%d in_keyTiming=%d taps=%ld mean_stamp_late_ms=%.2f mean_sdl_stamp_late_ms=%.2f mean_first_cmd_err=%.1f held_ms_true=%.1f held_ms_from_cmds=%.1f\n",
			v.major, v.minor, v.patch, frameMs, workMs, mode, errCount / 2, errSum[0] / errCount, errSum[1] / errCount,
			firstErrSum / (errCount / 2), heldTrue / (errCount / 2), heldCmd / (errCount / 2));
	sdlQuit();
	timeEndPeriod(1);
	return 0;
}
