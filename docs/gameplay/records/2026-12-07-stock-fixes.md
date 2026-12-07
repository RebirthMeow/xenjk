# Three stock faults: key timing, smoothing of other players, hit ordering

2026-12-07. Three faults that xenjk inherited from JKA through OpenJK, each fixed behind a cvar whose default keeps
the stock behaviour, each with a test that shows the fault before the fix and its absence after. They are written so
another OpenJK mod can copy them: each fix is a few dozen lines in one area, with no protocol or file format change.

| Fix | Where | Cvar | Default | Ledger rows |
|---|---|---|---|---|
| Key timing | client engine | `in_keyTiming` | `0` (stock) | NET-565, NET-566 |
| Smoothing of other players | cgame | `cg_smoothClientsFPS` | `0` (stock) | NET-081, MOV-066 |
| Hit ordering | server engine | `sv_g2HitOrder` | `0` (stock) | CMB-004, CMB-005 (background CMB-001, CMB-006, CMB-007) |

All three fault sites are in stock OpenJK unchanged. They were compared against a local copy of OpenJK (a fork
checkout whose cited files carry only upstream OpenJK commits; the newest is `407a56fb`, 2025-12-07, in
`sdl_input.cpp`): `shared/sdl/sdl_input.cpp:832` and `:898` queue keys and buttons with time 0,
`shared/sys/sys_event.cpp:93` and `:111` stamp them at poll time, `codemp/client/cl_input.cpp:493` counts held time
from that stamp, `codemp/qcommon/common.cpp:1559` sleeps the whole wait, `codemp/cgame/cg_players.c:8516-8532`
moves other players by a fixed share per frame, and `codemp/server/sv_world.cpp:706-788` keeps the box fraction
after a mesh hit.

Results and proposals are kept apart below. Every number under "Measured" came from the test named with it.

Charts of all three: [2026-12-07-stock-fixes-charts.html](2026-12-07-stock-fixes-charts.html), drawn from the
measured output by `tools/stockfix_visuals.py`. The effects are milliseconds and a few units, mostly too small to
see on one frame, so the page shows them as charts and to-scale drawings.

## 1. Key timing (`in_keyTiming`)

### The fault

SDL key and mouse button events are queued with time 0, so the engine stamps them with the time of the poll, and
the poll happens once per frame, at the frame start. `CL_KeyState` then counts a key as held from that stamp. A key
pressed during the wait between frames is counted from the next frame start, so the first command after a press
carries almost no movement and the next one carries a full frame. A release is counted as held up to the next poll.
At 125 fps this is up to 8 ms of lost onset per press, and the first command after `+forward` holds a forwardmove
near 0 instead of the share of the frame the key was really down.

### The ledger row was wrong about the fix

NET-565 proposes stamping each event with SDL's own event timestamp. The probe below read that timestamp for every
tap. On both SDL 2.0.12 (the DLL in `lib/SDL2/bin/x86`) and SDL 2.30.7 (the DLL the installed game ships), SDL's
`e.key.timestamp` equals the poll time to within the probe's resolution (the "SDL timestamp late" column in the raw
output, 4.05 to 7.89 ms late with the stock frame loop, the same as the engine's own stamp), so it carries no
information the poll time does not. The
Windows message time (`GetMessageTime`) runs on `GetTickCount`, which the probe measured stepping in 15 to 16 ms, so
it is no better.

NET-566 (a key that went down since the last command counts as a full frame) was not done. The ledger says to do
NET-565 or NET-566, not both, and the fix below addresses the cause.

### The fix

With `in_keyTiming 1` the engine reads input every millisecond while it waits for the next frame:

- `codemp/qcommon/common.cpp`, `Com_Frame`: the wait loop sleeps in 1 ms slices (`IN_WaitSlice`) and polls input
  after each slice (`IN_PollDuringWait`), instead of one sleep for the whole wait.
- `shared/sdl/sdl_input.cpp`, `IN_ProcessEvents`: a key or button event is stamped halfway between the previous
  read and this one, so its error is at most half a millisecond either way plus the sleep's overshoot.
- `IN_PollDuringWait` reads at most once per millisecond. Other events (mouse motion, text, window) are handled as
  before; mouse motion was already summed per frame and is unchanged.
- The cvar is registered with its description in `CL_Init` (`codemp/client/cl_main.cpp`) and read through
  `IN_Init`; the dedicated server and the null input layer get stubs (`codemp/null/null_input.cpp`). The SP engine
  shares `sdl_input.cpp` and builds with the 3-argument `Cvar_Get`. The SP wait loop was not changed, so in SP
  `in_keyTiming 1` only moves each stamp to the midpoint between this frame's poll and the last one: centred, but
  still up to half a frame off. Not measured in SP.

Default `0` keeps the stock loop exactly: one sleep, one poll, time-0 events.

### The test

`tools/input_timing/key_timing_probe.c` is a stand-alone program that loads a given SDL2.dll, opens a hidden SDL
window and posts real key messages to it at known times (taps of random length at random points in the frame). It
runs the stock frame loop and the `in_keyTiming 1` loop around SDL's own event queue, and feeds the events through a
copy of `IN_KeyDown`, `IN_KeyUp`, `CL_KeyState` and `CL_KeyMove` from `cl_input.cpp`. For each tap it prints the
true press time, the stamp, SDL's timestamp, and the forwardmove of the first and last command against the true
value. It touches no other window.

    tools\input_timing\build_probe.bat <folder>
    python tools/input_timing/run_key_timing.py <folder>/key_timing_probe.exe <SDL2.dll> [<SDL2.dll>...] --taps 40

### Measured (40 taps per row, no other native runs on the machine)

| SDL | frame / work ms | stamp late, stock | stamp late, `in_keyTiming 1` | first command error, stock | first command error, fixed | held ms true / in commands, fixed |
|---|---|---|---|---|---|---|
| 2.0.12 | 8 / 0 | 4.47 ms | 0.50 ms | 52.4 | 6.1 | 14.0 / 15.1 |
| 2.0.12 | 8 / 3 | 4.06 ms | 0.96 ms | 56.6 | 13.8 | 13.9 / 15.0 |
| 2.0.12 | 4 / 1 | 2.42 ms | 0.47 ms | 55.7 | 16.8 | 7.9 / 8.9 |
| 2.0.12 | 16 / 4 | 7.61 ms | 0.71 ms | 46.0 | 4.8 | 25.9 / 28.6 |
| 2.30.7 | 8 / 0 | 4.33 ms | 0.50 ms | 55.7 | 6.0 | 13.9 / 14.9 |
| 2.30.7 | 8 / 3 | 4.14 ms | 1.00 ms | 62.4 | 15.5 | 13.8 / 15.7 |
| 2.30.7 | 4 / 1 | 2.45 ms | 0.61 ms | 53.7 | 12.9 | 8.0 / 8.6 |
| 2.30.7 | 16 / 4 | 7.90 ms | 0.78 ms | 58.5 | 5.0 | 25.8 / 28.4 |

"Work" is time the frame spends busy before it waits; it shortens the wait the fix can poll in. "First command
error" is the mean absolute difference, in forwardmove units (127 is a full frame), between the first command after
a press and the share of that command's time the key was really down. On 8 ms frames with no work the stock first
command was about 0 against a true value of about 55, and the last command of a tap was 127; with the fix the first
command was about 50 against about 55.

What the fix does not do: with the fix the held time summed from commands is about 1 ms longer than the true held
time (the stamp rounds to the read after the key moved). The error grows with the share of the frame spent working,
because input is only read during the wait.

### Not verified

No in-engine run. The probe waits with `Sleep(1)` at 1 ms timer resolution; the engine waits with `NET_Sleep`
(`select`), whose slice length in the engine was not measured. A freshly built client exe cannot be run on this
machine without a firewall prompt, and the installed game was not changed. The client engine, the SP engine and the
cgame were compiled from these sources (a check build); none was run.

### Cost, measured

The worry with reading input every millisecond is CPU time and late frames. `tools/input_timing/poll_cost_probe.c`
runs the engine's own wait loop (`select` on a bound UDP socket as `NET_Sleep` does in a client, the 1 ms timer
`Sys_PlatformInit` sets, `SDL_PollEvent` until empty) around a hidden SDL window, 10 s per row, SDL 2.30.7, and
measures the frame thread's CPU time with `QueryThreadCycleTime`. One other dedicated server was running.

| Frame rate | CPU ms per second waiting and reading, stock | with `in_keyTiming 1` | input reads per second, stock / fixed | latest frame start, stock / fixed |
|---|---|---|---|---|
| 60 fps (16 ms, 4 ms work) | 22.7 | 27.7 | 63 / 562 | 0.02 / 0.00 ms |
| 125 fps (8 ms, no work) | 45.6 | 49.3 | 125 / 794 | 0.45 / 0.00 ms |
| 125 fps (8 ms, 3 ms work) | 48.8 | 50.2 | 125 / 546 | 0.04 / 0.00 ms |
| 250 fps (4 ms, 1 ms work) | 90.6 | 84.6 | 250 / 748 | 0.00 / 0.01 ms |
| 333 fps (3 ms, 1 ms work) | 109.6 | 113.6 | 333 / 775 | 3.74 / 0.07 ms |

- The added cost is at most 5 ms of CPU per second, half a percent of one core. The 250 fps row came out cheaper with
  the cvar, which is run-to-run noise of the same size.
- Most of both columns is stock's own spin: `Com_Frame` busy-waits the last millisecond of every wait
  (`NET_Sleep(0)` in a loop), about 53,000 wake-ups per second at 125 fps in both modes.
- An empty input read costs 1 to 3 microseconds. Real input events are read once each in either mode, only sooner
  with the cvar.
- No frame started late because of the 1 ms slices.

## 2. Smoothing of other players (`cg_smoothClientsFPS`)

### The fault

With `cg_smoothClients 1` (the default) the cgame moves each other player's drawn origin a fixed share of the
remaining gap per drawn frame (0.5 normally, 0.6 with Speed or Rage, 0.2 while held by another client). The drawn lag
behind the true position is therefore a fixed number of frames, so it depends on the viewer's frame rate: twice the
lag at 60 fps as at 125, half at 250. The local player's prediction clips against that drawn position.

### The ledger rows were partly wrong

NET-081 proposes `1 - pow(1 - 0.5, frametime / 8)`. That form gives a decay time constant that is the same at every
frame rate, but the steady lag behind a moving target is not. For the 0.5 share the steady lag `dt * (1 - f) / f`
is 5.3, 8, 9.7 and 10.6 ms at 60, 125, 250 and 500 fps (arithmetic, not run in the harness). MOV-066's `1 - exp(-frametime / tau)` is the same family. The form below keeps the
steady lag fixed instead, which is what a player sees as a moving target.

### The fix

`codemp/cgame/cg_smoothclients.c`, `CG_SmoothClientsFactor(perFrame, frameMsec, refFPS)`:

- `refFPS <= 0` returns the stock share (the default, `cg_smoothClientsFPS 0`).
- A frame exactly `1000 / refFPS` ms long returns the stock share unchanged, so at the reference rate the result is
  bit for bit the stock path.
- Otherwise it returns `dt / (dt + L)` with `L = ref * (1 - s) / s`, the share that gives the same steady lag `L` as
  the stock share `s` at the reference frame `ref`.

`cg_players.c` calls it once, after the snap test: the snap distance test still uses the per-frame share. Setting
`cg_smoothClientsFPS 125` gives at every frame rate the look the game has at 125 fps today.

### The test

`tools/smoothing/smooth_lag_harness.c` links `cg_smoothclients.c` and runs the same update `cg_players.c` runs, on a
remote player moving at a constant 300 u/s, sampled over 2 to 4 s:

    cl /O2 tools\smoothing\smooth_lag_harness.c codemp\cgame\cg_smoothclients.c

### Measured (drawn lag behind the true position, ms of motion, mean)

| Share | 60 fps | 125 fps | 250 fps | 500 fps | 125 fps, 7/8/9 ms frames (mean / max) |
|---|---|---|---|---|---|
| 0.5, stock | 16.00 | 8.00 | 4.00 | 2.00 | 8.00 / 8.53 |
| 0.5, `cg_smoothClientsFPS 125` | 8.00 | 8.00 | 8.00 | 8.00 | 8.00 / 8.00 |
| 0.6, stock | 10.67 | 5.33 | 2.67 | 1.33 | 5.33 / 5.75 |
| 0.6, fixed | 5.33 | 5.33 | 5.33 | 5.33 | 5.33 / 5.33 |
| 0.2, stock | 64.00 | 32.00 | 16.00 | 8.00 | 32.00 / 32.86 |
| 0.2, fixed | 32.00 | 32.00 | 32.00 | 32.00 | 32.00 / 32.00 |

On steady 8 ms frames, `cg_smoothClientsFPS 125` and stock gave identical positions on all 5000 frames for all three
shares.

The cvar is a choice, not a strict improvement: at frame rates above the reference it adds lag that stock does not
have (8 ms instead of 4 ms at 250 fps for the 0.5 share). That is why the default stays 0. A player at 250 fps who
wants a fixed look would set `cg_smoothClientsFPS 250`.

### Not verified

Not checked in the game. The prediction checks the ledger asks for (NET-081: prediction against other players at
125 fps) were not run; at the reference rate the drawn position is unchanged, so prediction is unchanged there.

## 3. Hit ordering (`sv_g2HitOrder`)

### The fault

`SV_ClipMoveToEntities` (`codemp/server/sv_world.cpp`) ranks entities by where the trace enters their bounding box.
For a Ghoul2 entity it then runs the mesh test and, on a mesh hit, replaces the end point with the mesh point but
keeps the box-entry fraction. So:

- **CMB-004.** Of two overlapping players, the one whose box the trace enters first is hit, even when the other
  body is nearer along the trace. The reported fraction and end point disagree.
- **CMB-005.** The mesh test runs to the full trace end. A world hit after the box entry but before the mesh point
  does not stop it, so the hit and end point can land behind a wall.
- The radius test (every trace with `G2TRFLAG_THICK`, which the instant-hit traces in `g_weapon.c` and the missile trace in
  `g_missile.c` use) keeps the first 16 triangles
  within the radius in model order, not the nearest (`MAX_G2_COLLISIONS 16`), and reports where the trace meets each
  triangle's plane. For a triangle nearly along the trace that point can be far from the body, even behind the shot's
  start.
- **Client 0.** The box trace leaves `trace.entityNum` at 0 when nothing is hit (the trace is cleared with memset).
  When client 0's box is touched by the swept bounds, the mesh test then runs on client 0 and a mesh hit moves the
  end point of whatever the shot really hit.

### The fix

With `sv_g2HitOrder 1`, after the stock mesh test:

1. Work out the part of the trace inside the entity's box (enter: the box fraction, or 0 if the trace starts inside;
   leave: a slab test on the box grown by the trace's mins and maxs).
2. If the test used a radius, run the mesh test again along the centre line with radius 0 (the exact triangle test a
   point trace uses), and take this entity's nearest record that lies inside the box.
3. Otherwise, or if the centre line missed (a graze within the radius), take this entity's nearest radius record
   that lies inside the box.
4. If none does, take the first record and clamp its place to the box, putting the end point on the trace.
5. The hit's fraction is that place along the trace. If it is not nearer than the best hit so far (the world or an
   earlier entity), this entity is not hit and the earlier result stands. Otherwise the fraction and end point are
   set from the mesh record.

One comparison covers both CMB-004 and CMB-005 in any entity order. With the cvar at 0 the code path is stock. The
end point only changes where it was clamped or replaced by the exact record.

The cvar also covers the client 0 fault, by reading the code: when the box trace missed client 0, its fraction is
1, so the part of the trace inside the box is empty, the mesh point is clamped to 1 and refused against any real hit.
The `slot0` numbers below agree. A shot at someone else that only touches client 0's box was not built as a fixture.

### The test

The game lab command `hitorder` (`codemp/game/g_hitorder.c`) fires grids of shots shaped like the disruptor (a point
trace) and the rocket (a 3 unit box), with the flags `g_weapon.c` and `g_missile.c` use, at fixtures built where a
bot stands on a real map. Each shot is traced with the cvar at 0 and at 1 and compared with two references:

- **Same-rule reference.** Trace the world and every other entity without the targets, then each target alone,
  and take the nearest. This is what the cvar should give.
- **Exact reference.** A point trace without `G2TRFLAG_THICK` (the exact triangle test). Where it hits a target,
  the body that is really on the centre line is known.

The fixtures:

- `single`: the target alone where it stands.
- `pointblank`: shots that start inside its box.
- `slot0`: client 0 alone at the same spot.
- `corner`: the target standing just past a wall end, found by searching 8 directions; shots that cross the wall
  before reaching the body.
- `overlap`: two targets at mirrored offsets, boxes overlapping, bodies apart.

`tools/hit_order_lab.py` runs one private localhost dedicated world per map with three bots, runs `hitorder` three
times as they move, and prints the table:

    python tools/hit_order_lab.py --build <fixture build> --maps mp/ffa3,mp/ctf3,mp/ctf4 --runs 3 --out <dir>
    python tools/hit_order_lab.py --report <dir>

### Measured

Run 2026-12-07 on the frozen fixture build `stockfix-build-20261207-b` (dedicated engine and game built from the
working tree that became this commit), three maps (mp/ffa3, mp/ctf3, mp/ctf4), `hitorder` three times per map as the
bots moved, `g_g2TraceLod 0`. Output: `.codex-research/hitorder-20261207-final` (local; the raw output of the fix 1 and 2 tests is kept beside it
in `.codex-research/stockfix-evidence-20261207`). Column "0" is
`sv_g2HitOrder 0` (stock), "1" is the fix. Shots are all grid shots; most miss the targets.

| Fixture | Weapon | Shots | Target hit, 0 / 1 | Off the same-rule reference, 0 / 1 | Through the world, 0 / 1 | Farther of two targets, 0 / 1 | End point off the victim by over 16 u, 0 / 1 | Largest end point offset, 0 / 1 |
|---|---|---|---|---|---|---|---|---|
| single | disruptor | 118800 | 15023 / 14986 | 37 / 0 | 37 / 0 | - | 2633 / 0 | 463 u / 0 |
| single | rocket | 118800 | 20992 / 20649 | 343 / 0 | 342 / 0 | - | 7739 / 0 | 458 u / 0 |
| pointblank | disruptor | 64800 | 22674 / 22801 | 155 / 0 | 14 / 0 | - | 2074 / 0 | 61 u / 0 |
| pointblank | rocket | 64800 | 43029 / 43304 | 787 / 0 | 256 / 0 | - | 5681 / 0 | 63 u / 0 |
| corner | disruptor | 102600 | 10397 / 10397 | 0 / 0 | 0 / 0 | - | 1928 / 0 | 505 u / 0 |
| corner | rocket | 102600 | 14134 / 13158 | 976 / 0 | 976 / 0 | - | 4812 / 0 | 517 u / 0 |
| overlap | disruptor | 342000 | 70703 / 70571 | 1471 / 0 | 132 / 0 | 1339 / 0 | 11930 / 0 | 514 u / 0 |
| overlap | rocket | 342000 | 92535 / 91242 | 5167 / 0 | 1282 / 0 | 3874 / 0 | 32049 / 0 | 465 u / 0 |

The same-rule reference is the fix's own rule applied to each target alone, so the "1" columns at 0 show the
ordering and the world test work as written, not that the rule is right. The exact reference is the independent
check:

| Fixture | Weapon | Shots whose centre line hits a target | Victim differs from the exact reference, 0 / 1 | Victim is a body on the centre line but not the nearest one there, 0 / 1 |
|---|---|---|---|---|
| single | disruptor / rocket | 9504 / 9238 | 0 / 0, 0 / 0 | - |
| pointblank | disruptor / rocket | 12780 / 12617 | 57 / 0, 69 / 0 | - |
| corner | disruptor / rocket | 6721 / 6248 | 0 / 0, 0 / 0 | - |
| overlap | disruptor | 48707 | 3869 / 3897 | 289 / 13 |
| overlap | rocket | 47237 | 6928 / 8641 | 258 / 4 |

Reading the numbers:

- **CMB-005, through the world.** Stock hit a target through the world on 976 corner rocket shots and on 37
  disruptor and 342 rocket shots at single spots (bots standing near walls), and 14 and 256 times from inside the box.
  With the fix: 0. Disruptor shots at the corner had none in stock either; why was not looked into. In the logged
  example shots these are not hits through thick walls: the target stands against the wall, and the mesh point
  stock takes is a body part 0.2 to about 21 units behind the wall's face, while the shot's centre line passes the
  body and meets the wall.
- **CMB-004, overlapping players.** Stock hit the farther of two targets 1339 (disruptor) and 3874 (rocket) times
  against the same-rule reference. Against the exact centre line, stock hit a body that was on the line but behind
  the nearest one 289 and 258 times; the fix 13 and 4. Those 17 were not examined.
- **The fix is off the exact reference more often for overlapping rockets** (8641 against 6928). These are shots
  where the 3 unit rocket box touches the nearer body within its radius while the centre line goes on to the farther
  body. The fix takes the nearer graze; stock took whichever box came first. For a box-shaped missile the graze is a
  real touch, so this is the intended result, but it is a change players could notice.
- **End points.** Stock put the end point more than 16 units from where the hit is along the trace on thousands of
  shots in every fixture, up to 517 units: the radius test's point on a triangle's plane, not on the body. The fix: 0.
  This moves where impact effects and splash start, so it is a visible change.
- **Target hit counts change a little.** The fix hits fewer targets in single and overlap (the through-the-world
  shots are refused) and more from inside the box (pointblank: 22801 against 22674, 43304 against 43029). Why stock
  missed those was not traced.
- **Client 0.** The `slot0` fixture puts client 0 at the target spot instead of client 1. Hits and victims matched
  `single` exactly, but stock moved more end points: 4234 against 2633 over 16 u (disruptor), 10313 against 7739
  (rocket). With the fix: 0 in both. Why client 0 differs is code reading (see the fault list), not measured.

The fixtures found a usable wall end in 6 of 9 runs (mp/ffa3 twice, mp/ctf4 three times, mp/ctf3 none), so the
corner numbers come from those spots. One overlap offset on mp/ffa3 was skipped because the second box would have
been in solid. The corner coordinates and every example shot are in the run's console logs.

### Not verified

- No game was played with the cvar on. The lab measures traces, not damage, knockback or effects; splash from a
  corrected end point was not measured.
- Only disruptor-shaped and rocket-shaped traces were fired. Melee, saber and other weapons use other paths
  (`G_G2TraceCollide` for the saber) that this cvar does not touch.
- Cost: the fix runs a second mesh test for every thick trace that hits a Ghoul2 body. Its CPU cost was not measured.
- Rocket rows: the lab fires rocket-shaped box traces the full length of the grid (about 500 units). A real rocket
  traces only the distance it flies in one server frame, so the far-off stock end points (up to 517 units here) are
  shorter in play. A real disruptor shot traces 8192 units (`g_weapon.c`), longer than the lab's.
- Client 0 as a bystander (client 0's box touched by a shot at someone else) was not built as a fixture; the
  claim that its mesh test can move that shot's end point is from reading the code.
- Bounce timing (CMB-006) was not checked; the fraction it reads changes under the cvar.

## Proposals (not done)

- Client 0, with the cvar at 0 as well: run the mesh test only when the box trace really hit the entity
  (`trace.fraction < 1`). A smaller change than the cvar, but a rule change of its own.
- The 16-record radius cap: keep the nearest 16, not the first 16. Inside the renderer's collision code
  (`G2_misc.cpp`), so a renderer change.
- In-game checks of fixes 1 and 2 with the installed client loading a dev cgame from a private home.
