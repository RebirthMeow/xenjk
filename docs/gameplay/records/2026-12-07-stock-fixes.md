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

**In short (the triangle part, the one in the pictures).** Stock keeps any triangle near the shot, gives each one a
hit point by stretching its plane to meet the shot, and takes the nearest point. A tilted triangle the shot never
touches can get a hit point in front of the body and win. The fix takes the nearest triangle the shot actually passes
through. The diagram [ho_damage_triangle.png](images/2026-12-07-hit-order/ho_damage_triangle.png) shows both for one
head shot. The detail, and the other faults on the same path, follow.

`SV_ClipMoveToEntities` (`codemp/server/sv_world.cpp`) ranks entities by where the trace enters their bounding box.
For a Ghoul2 entity it then runs the mesh test and, on a mesh hit, replaces the end point with the mesh point but
keeps the box-entry fraction. So:

- **CMB-004.** Of two bodies on one shot, the one whose box the trace enters first is hit, even when the other body
  is nearer along the trace. The reported fraction and end point disagree.
- **CMB-005.** The mesh test runs to the full trace end. A world hit after the box entry but before the mesh point
  does not stop it, so the hit and end point can land behind a wall.
- The radius test (every trace with `G2TRFLAG_THICK`, which the instant-hit traces in `g_weapon.c` and the missile
  trace in `g_missile.c` use) records the triangles that come within the radius of the trace, walking the model in its
  stored order and stopping at 16 (`MAX_G2_COLLISIONS`), so the true nearest can be left out. Each record's point is
  where the trace meets the triangle's plane, extended past the triangle's edges. `G2API_CollisionDetect` sorts the
  records by that distance and the server takes the nearest. For a triangle nearly along the trace that point can be
  far from the body, even behind the shot's start, and so be the nearest by this measure. The end point moves with it, and so does
  the hit location: the damage code reads the body part from the Ghoul2 surface the trace reports
  (`G_LocationBasedDamageModifier`, `g_combat.c`, with `d_projectileGhoul2Collision 1`).
- **Client 0.** The box trace leaves `trace.entityNum` at 0 when it meets nothing (the trace is cleared with memset).
  When client 0's box is touched by the swept bounds, the mesh test then runs on client 0 and a mesh hit moves the
  end point of whatever the shot really hit.

### Where it happens in play

Living players are solid to each other (`MASK_PLAYERSOLID` has `CONTENTS_BODY`), so two living players' boxes never
overlap. The fault needs two bodies on one shot, or a body against a wall, so in play it comes from:

- **A corpse underfoot.** Players walk through corpses (`CONTENTS_CORPSE`), and a dead player keeps its hit mesh
  until it respawns, at least 1.7 s. Body-queue corpses (after respawn) have no Ghoul2 instance and are not
  mesh-tested.
- **Bodies side by side.** Touching boxes, standing or running. A point shot (the disruptor) cannot pass a body's box
  it is inside to reach the next, so this needs the rocket's 3 unit box, for which touching boxes overlap.
- **A corner or a wall.** A player standing against a wall or peeking past its end.
- **Every shot.** The end point and the body part, from the radius test, on any hit.
- **Client 0.** On a listen server the host is client 0.

The overlapping-players fixture below is kept as a stress test, not as a play situation.

### The fix

With `sv_g2HitOrder 1`, after the stock mesh test:

1. If the box trace did not really meet this entity's box (not start-solid, fraction 1), the entity is not hit. This
   is the client 0 case.
2. Work out the part of the trace inside the entity's box (enter: the box fraction, or 0 if the trace starts inside;
   leave: a slab test on the box grown by the trace's mins and maxs).
3. If the test used a radius, run the mesh test again along the centre line with radius 0 (the exact triangle test
   a point trace uses), and take this entity's nearest record anywhere on the trace. A centre-line point is a true
   place on the trace, so it counts where the mesh reaches out of the box (an arm, a corpse lying past its box).
4. Otherwise, or if the centre line missed (a graze within the radius), take this entity's nearest radius record that
   lies inside the box.
5. If none does, take the first record and clamp its place to the box, putting the end point on the trace.
6. The hit's fraction is that place along the trace. If it is not nearer than the best hit so far (the world or an
   earlier entity), this entity is not hit and the earlier result stands. Otherwise the fraction and end point are
   set from the mesh record.

One comparison covers CMB-004 and CMB-005 in any entity order. With the cvar at 0 the code path is stock.

### The test

The game lab command `hitorder` (`codemp/game/g_hitorder.c`) fires grids of shots shaped like the disruptor (a point
trace) and the rocket (a 3 unit box), with the flags `g_weapon.c` and `g_missile.c` use, at fixtures built where a
bot stands on a real map. The rocket is traced one server frame at a time (900 units a second at `sv_fps`), as
`G_RunMissile` moves it, including its rule for a frame that starts inside something: it redoes that frame as a plain
box test at its start and hits that, with no mesh test (`g_missile.c`). Each shot is traced with the cvar at 0 and
at 1 and compared with two references:

- **Same-rule reference.** Trace the world and every other entity without the targets, then each target alone,
  and take the nearest. This is what the cvar should give.
- **Exact reference.** A point trace without `G2TRFLAG_THICK` (the exact triangle test). Where it hits a target,
  the body that is really on the centre line is known.

The fixtures:

- `single`: the target alone where it stands. `pointblank`: shots that start inside its box.
- `slot0`: client 0 alone at the same spot.
- `corner`: the target standing just past a wall end, found by searching 8 directions.
- `overlap`: two targets with overlapping boxes (a stress test).
- `corpse`: a standing target with a corpse at its feet (dead flag, corpse contents, the short dead box, the last
  frame of `BOTH_DEAD1`), at three offsets.
- `touch_stand`, `touch_run`: two targets with touching boxes, both standing, or both on the middle frame of
  `BOTH_RUN1`. `touch0`: the same as `touch_stand` with client 0 as the second body.

`hitorder live` moves and poses nothing: in a running match, from each living player's eye at every other living
player in sight, 12 shots at the body, traced both ways and against the exact reference.

`tools/hit_order_lab.py` runs one private localhost dedicated world per map, and `--live` plays a capture-the-flag
match with eight bots:

    python tools/hit_order_lab.py --build <fixture build> --maps mp/ffa3,mp/ctf3,mp/ctf4 --runs 3 --workers 3 --timeout 1500 --out <dir>
    python tools/hit_order_lab.py --build <fixture build> --live --maps mp/ctf3,mp/ctf4 --runs 24 --workers 2 --out <dir>
    python tools/hit_order_lab.py --report <dir>

`tools/hit_order_shots.py` takes the in-game pictures (see below), and `tools/stockfix_situations.py` draws real
example shots of each situation:
[2026-12-07-hit-order-situations.html](2026-12-07-hit-order-situations.html).

### Measured

Run 2026-12-07 on the frozen fixture build `stockfix-build-20261207-e` (dedicated engine and game built from the
working tree that became this commit, before the picture mode was added), `g_g2TraceLod 0`. Fixtures: three maps
(mp/ffa3, mp/ctf3, mp/ctf4), `hitorder` three times per map as the bots moved. Output:
`.codex-research/hitorder-20261207-situations-e` and `-live-e` (local). Column "0" is `sv_g2HitOrder 0` (stock),
"1" is the fix. Most grid shots miss the targets.

Disruptor (a point trace, `G2TRFLAG_THICK` radius 1):

| Fixture | Shots | Target hit, 0 / 1 | Through the world, 0 / 1 | Farther of two targets, 0 / 1 | End point over 16 u off the victim, 0 / 1 | Largest offset, 0 / 1 | Stock hits the fix drops |
|---|---|---|---|---|---|---|---|
| single | 117000 | 11977 / 11963 | 14 / 0 | - | 2115 / 0 | 463 u / 0 | 2 |
| slot0 (client 0) | 117000 | 11977 / 11963 | 14 / 0 | - | 6667 / 0 | 463 u / 0 | 2 |
| pointblank | 64800 | 22815 / 22809 | 6 / 0 | - | 2079 / 0 | 61 u / 0 | 0 |
| corner | 91800 | 3279 / 3277 | 2 / 0 | - | 712 / 0 | 478 u / 0 | 0 |
| corpse | 351000 | 45719 / 45646 | 73 / 0 | 376 / 0 | 8896 / 0 | 463 u / 0 | 31 |
| touch_stand | 351000 | 64789 / 64727 | 62 / 0 | 0 / 0 | 11653 / 0 | 504 u / 0 | 10 |
| touch_run | 351000 | 62387 / 62299 | 88 / 0 | 0 / 0 | 11849 / 0 | 512 u / 0 | 0 |
| touch0 (client 0) | 351000 | 64789 / 64727 | 62 / 0 | 0 / 0 | 27198 / 0 | 504 u / 0 | 10 |
| overlap | 351000 | 58720 / 58664 | 56 / 0 | 1170 / 0 | 9961 / 0 | 514 u / 0 | 6 |

"Stock hits the fix drops": stock hits a target and the fix hits nothing nearer than that point.

Rocket (a 3 unit box, one server frame at a time):

| Fixture | Shots | Target hit, 0 / 1 | Through the world, 0 / 1 | Farther of two targets, 0 / 1 | End point over 16 u off the victim, 0 / 1 | Stock hits the fix drops |
|---|---|---|---|---|---|---|
| single | 117000 | 16940 / 16865 | 20 / 0 | - | 405 / 0 | 72 |
| pointblank | 64800 | 43540 / 43343 | 48 / 0 | - | 228 / 0 | 197 |
| corner | 91800 | 4158 / 4075 | 59 / 0 | - | 275 / 0 | 45 |
| corpse | 351000 | 64230 / 63972 | 129 / 0 | 1525 / 1255 | 2766 / 0 | 211 |
| touch_stand | 351000 | 87882 / 87487 | 143 / 0 | 1319 / 1277 | 3530 / 0 | 346 |
| touch_run | 351000 | 84748 / 84533 | 75 / 0 | 1586 / 1639 | 3716 / 0 | 154 |
| overlap | 351000 | 77598 / 77261 | 133 / 0 | 3722 / 3474 | 2518 / 0 | 295 |

Against the exact centre line, where it hits one of two bodies:

| Fixture | Weapon | Centre line hits a body | Victim differs, 0 / 1 | Victim is a body on the centre line but behind the nearest, 0 / 1 |
|---|---|---|---|---|
| corpse | disruptor | 31899 | 1240 / 1141 | 97 / 0 |
| corpse | rocket | 30966 | 2360 / 2357 | 88 / 47 |
| touch_stand | disruptor | 42668 | 1356 / 1356 | 0 / 0 |
| overlap | disruptor | 40578 | 3263 / 3233 | 262 / 5 |
| overlap | rocket | 39929 | 7447 / 7489 | 170 / 183 |

The live match (eight bots, capture the flag, 24 samples per map; nothing moved or posed):

| Weapon | Shots | Victim changed | End point over 16 u off the body, 0 / 1 | Body part shots | Body part differs from the centre line, 0 / 1 | Head or not differs, 0 / 1 |
|---|---|---|---|---|---|---|
| disruptor | 6888 | 2 | 460 / 20 | 3236 | 1431 / 17 | 72 / 0 |
| rocket | 6888 | 2 | 860 / 647 | 3232 | 1775 / 1025 | 122 / 43 |

The damage, from a second match on build `stockfix-build-20261207-i` (build e plus damage counters and the damage
picture case; same command, output `.codex-research/hitorder-20261207-live-i`, local). For every shot whose three
traces (stock, the fix, the centre line) hit the same living player, the lab passes each hit through
`G_LocationBasedDamageModifier` with the Ghoul2 surface set as the weapon code sets it, and counts the shots whose
damage differs from the centre line's. Disruptor base damage 30, rocket direct hit 100, before armor. This fork and
base_enhanced default to `g_locationBasedDamage 2` (head 1.3 times, legs and feet 0.7, everything else 1); the stock
table, 1, also scales arms (0.85), hands (0.6) and feet (0.5).

| Weapon | Shots on one body | Body part differs, 0 / 1 | Damage differs, table 2, 0 / 1 | Damage differs, table 1, 0 / 1 | Head or not differs, 0 / 1 |
|---|---|---|---|---|---|
| disruptor | 1814 | 766 / 0 | 286 / 0 | 567 / 0 | 32 / 0 |
| rocket | 1807 | 993 / 651 | 396 / 239 | 809 / 572 | 55 / 33 |

So with this fork's settings stock's disruptor hit dealt a different damage from the centre line's on 16% of hits
(286 of 1814), and on 31% with the stock table; the fix on none. This is the gameplay effect of the body-part fault.

Reading the numbers:

- **The body part, every shot.** In the match, stock's disruptor hit took a different body part from the one the
  shot's centre line meets on 1431 of 3236 hits (44%), and changed whether it was a head hit on 72. The fix: 17 and
  0. Not every part change changes the damage: see the damage table below. The rocket's 3 unit box can truly touch a
  part its centre line misses, so its fixed column is not expected to be 0.
- **The end point, every shot.** Stock put the end point more than 16 units from where the hit is along the trace on
  thousands of fixture shots, up to 512 units, and on 460 of 6888 match disruptor shots. The fix: 0 in the fixtures,
  20 in the match. The end point is where the game draws the impact and the disruptor beam's end
  (`WP_DisruptorMainFire`), and where a rocket explodes and centres its splash (`G_MissileImpact`, from reading the
  code; splash moved this way was not measured).
- **A corpse underfoot.** Stock hit the farther of the standing player and the corpse 376 times (disruptor); the fix
  0. On the centre line, stock hit a body behind the nearest one 97 times; the fix 0. The fix hits a corpse when the
  corpse is nearer along the shot, which stock would not; this is the rule working, and it is a change players could
  notice (a shot at someone's legs stopped by the body they stand on). What the weapon then does, from reading
  `g_weapon.c` (not measured): the primary disruptor shot stops at the first thing it hits, so a corpse in front
  takes it. A charged shot (`WP_DisruptorAltFire`) damages a client it hits, dead or alive, and traces on through it
  if its charge allows another trace (2 traces from 250 ms of charge, 3 from 500 ms), so it still reaches the player
  behind. base_enhanced's `g_fixCorpseSniping` (on by default, also in this fork) lets a charged shot pass a
  `bodyque` copy, the body left after a respawn, which has no hit mesh and stops stock's charged shot; it does not
  touch a dead player before respawn, the case here. Players who expect corpses never to block a shot would see the
  fix's corpse hits on the primary fire as a regression.
- **Through the world (CMB-005).** Stock hit a target through the world in every fixture (up to 143 times); the fix
  0. In the logged examples the target stands against the wall and the mesh point stock takes is a body part a few
  units behind the wall's face.
- **Client 0.** `slot0` and `single` put the same target at the same spot, once as client 0: hits and victims
  match, but stock moved more end points for client 0 (6667 against 2115 over 16 u), and for `touch0` against
  `touch_stand` 27198 against 11653. The fix: 0 in all four.
- **Rockets between two bodies change little.** For two bodies the fix changes the rocket's wrong-body count
  little against the same-rule reference (1319 to 1277 standing, 1586 to 1639 running), and against the centre line
  not at all (corpse 2360 / 2357). The rocket is traced one frame (22.5 units at `sv_fps 40`) at a time, and the
  reference traces each body alone the same way, so the two can meet a body on different frames. Why the counts
  stay close was not traced.
- **Hits the fix drops.** On 0.4% of rocket hits on a lone target (72 of 16940) and fewer on the disruptor (2 of
  11977), stock hit and the fix finds no hit at all; with two bodies, up to 346 rocket and 31 disruptor shots
  (corpse). The likely cause, from reading the code and a few logged shots, not traced shot by shot: grazes where
  the centre line misses the mesh and the radius test's points lie outside the box span, so the fix clamps the hit
  to the box's far side, which is not nearer than the end of the trace. The same spot gave the same drop on the
  build before this rule change (2666 / 2628 stock / fixed rocket hits). Whether those were true touches was not
  checked. `pointblank` (197) starts inside the
  box, which a live shooter cannot.

### In-game pictures

`tools/hit_order_shots.py` runs a private localhost dedicated server from the fixture build, puts the lab's held
scenes in it (`hitorder show`), and has the installed client join as a spectator and take screenshots. Two bots are
held in their own animations (`bot_movebench_hold 1`); for the corpse case one is killed for real and its body moved
to the other's feet, so the client draws the same model in the same animation the server traces. The lab picks the shot where the two settings
differ most for each case and draws it with test lines (white the shot, orange stock's hit, blue the fix's, yellow
the boxes). The pictures are on the situations page; their captions give the server's numbers for each shot.

Taken 2026-12-07 on mp/ffa3 with fixture build `stockfix-build-20261207-h` (build e plus the picture mode), at a
spot the situations run used. Output: `.codex-research/hitshots-20261207-d` (local); the pictures, scaled to 1200 wide,
are in [images/2026-12-07-hit-order](images/2026-12-07-hit-order/) with the lab's lines in `shots.log`.

- **End point.** A disruptor shot hits the player under both settings, but stock's hit point is 64.5 units short of
  the body, in the air in front of it (181.9 units along the shot; the body is met at 246.5).
- **Corner.** A rocket comes in low over a raised walkway and past its edge, where the player stands 0.5 units from
  the wall. The fix stops where it meets the walkway's edge (248.6 units); stock hits the player's foot behind it
  (265.3). Splash plays no part. From the logged positions, the rocket's box (3 units each way) meets the player's
  box at 248.5 units, about 0.1 unit before it meets the edge, so the box test ranks the player nearer than the world
  and stock's mesh test then runs on to the foot. The search kept the best of 21,600 shots.
- **Corpse.** A disruptor shot low along the floor. Stock hits the standing player's leg (246.5 units); the fix hits
  the corpse's foot, which lies outside the corpse's box, nearer to the shooter (223.5).
- **Damage.** A disruptor shot whose centre line meets the player's head (255.6 units along). Stock's radius test
  kept a chest triangle and reports the chest at the front face of the box (241.7); the fix reports the head. The
  damage, through `G_LocationBasedDamageModifier` with the surface set as the weapon sets it: stock 30, the fix 39,
  with this fork's `g_locationBasedDamage 2` and with the stock table (1) alike. A headshot stock does not count.
  The triangle stock took, from a lab-only engine switch (`sv_g2DebugTri 1`, `codemp/rd-dedicated`, off by default:
  the dedicated server publishes the corners of the triangle the radius test kept) and the same shot again with
  build `stockfix-build-20261207-j`: a torso triangle about 1.9 units from the shot that the shot never touches,
  wholly outside the test's 2 by 2 unit square tube; it is kept because its corners lie outside different sides of
  the tube. Its plane meets the shot 14.4 units in front of it, at 241.7 units, which became stock's hit point. With
  the cvar at 1 the same shot's centre-line test found 4 triangles the line passes through, the nearest a head
  triangle at 255.6 units, which the fix takes (build `stockfix-build-20261207-k`, which also publishes the
  centre-line test's triangle; output `.codex-research/hitshots-20261207-h2`). The game's test lines are thicker than
  the triangles, so both are drawn as a diagram from those numbers
  ([ho_damage_triangle.png](images/2026-12-07-hit-order/ho_damage_triangle.png), `tools/hit_order_triangle.py`,
  output `.codex-research/hitshots-20261207-g`, local). In another held pose the endpoint search took a left-leg
  triangle 0.03 units from the shot, nearly along it, whose plane met the shot 106 units behind the muzzle.
  Taken with build `stockfix-build-20261207-i` (build h plus the damage case), output
  `.codex-research/hitshots-20261207-e` (local).
- **Touching boxes.** No rocket shot of the grid, with the second player at any of three spots, hit a different body
  under the two settings here, so that case has no picture.

The installed client's own configuration draws every enemy as one model in one colour (`cg_enemyModel`,
`cg_enemyColors`), which would show a body the server does not trace; the picture client clears both in its private
home.

### In recorded human games

`tools/hit_order_demos.py` reads recorded pickup games (`.dm_26`, base_enhanced servers at `sv_fps 30`) for the one
signature a demo can show. For each hit on a player it takes the reported end point and the shot's muzzle from the
server's events and every player's position from the same snapshot:

- primary disruptor: `EV_DISRUPTOR_MAIN_SHOT` paired with `EV_DISRUPTOR_HIT` (weapon 1, a player); the victim is the
  player whose box the shot's line crosses nearest the end point;
- charged disruptor: `EV_DISRUPTOR_SNIPER_SHOT`, whose `otherEntityNum` names the victim, paired with its alt-fire
  impact at the same point;
- rocket: `EV_MISSILE_HIT` on the missile, `otherEntityNum` the victim.

A demo cannot say what the fix would have done, the body part, or the damage. Positions are the snapshot's, after
the server frame, so a moving victim may be elsewhere when the trace met it; each hit gets an allowance of the
victim's speed times one snapshot interval plus one server frame, plus 2 units. Whether the servers compensated lag
is not in the demo; for a victim that is not moving it does not matter.

Run 2026-12-07 on the 40 demos the 2026-09-28 aim study selected (Kejim and Dantooine v3, 4v4), output
`.codex-research/hitorder-demos-20261207-b` (local; demos are named by a hash of their path):

| Weapon | Hits on a player | Line crosses the victim's box, end point more than 16 u plus the allowance off it | Of those, victim slower than 100 u/s |
|---|---|---|---|
| disruptor, primary | 93 | 8 | 2 |
| disruptor, charged | 420 | 20 | 5 |
| rocket (direct hit) | 760 | 3 | 2 |

Nearly all of these end points are short of the body, in the air between the shooter and the victim, as in the
end-point picture. Examples (demo hash, server time):

- `3e373056ba50` at 681.1 s: a charged shot from 3725 units hits a player who had not moved for half a second. The
  shot's end point, where the beam ended and the impact was drawn, is 83 units short of the player's box, on the
  shot's line.
- `034b48e0a4ff` at 777.3 s: a charged shot from 1029 units at a player standing still; the end point is 151 units
  short.
- `00d862febdc7` at 802.9 s: a primary shot at a player walking at 66 u/s; the end point is 193 units short.
- `0298ecdb3e00` at 1040.5 s: a rocket counted as a direct hit on a player standing still exploded 120 units from
  the player's box. That is where its splash was centred.

These fit stock's end-point fault; a demo cannot rule out another cause, such as a body much larger than the
standing box. Rows where the named victim's box is far off the shot's line (a few charged shots, hundreds of units)
are left out as positions the demo got wrong, not counted as examples. A charged shot passes through a body it hits,
so a corpse on its line does not show stock's corpse fault in a demo.

### Not verified

- No game was played with the cvar on. The lab measures traces and, since build i, the location damage
  modifier on a hit; not health after armor, knockback or effects. Splash from a corrected end point was not
  measured.
- Only disruptor-shaped and rocket-shaped traces were fired. Melee, saber and other weapons use other paths
  (`G_G2TraceCollide` for the saber) that this cvar does not touch.
- Cost: the fix runs a second mesh test for every thick trace that enters a Ghoul2 body's box. Its CPU cost was not
  measured.
- The dropped grazes above were counted, not examined one by one.
- A real disruptor shot traces 8192 units (`g_weapon.c`), longer than the lab's.
- Bounce timing (CMB-006) was not checked; the fraction it reads changes under the cvar.

## Proposals (not done)

- Corpses and the primary disruptor shot: with the fix, a dead player's body in front of a target takes the
  primary shot. If corpses should never block, the primary fire could trace on through a dead client as the charged
  shot does. A game-code choice for the owner, separate from the engine rule.
- Client 0 with the cvar at 0 as well: run the mesh test only when the box trace really met the entity (rule 1 of the
  fix on its own). A smaller change than the cvar, but a rule change of its own.
- The 16-record radius cap: keep the nearest 16, not the first 16. Inside the renderer's collision code
  (`G2_misc.cpp`), so a renderer change.
- In-game checks of fixes 1 and 2 with the installed client loading a dev cgame from a private home.
