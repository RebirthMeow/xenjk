# Bot2 on Kejim after the December merges (2026-12-11)

Owner: "time to switch to bot2 on kejim ... not sure if we have looked at how it performs after all the recent
changes". One clean build and one 10-minute world, as asked; no matrix.

## What was run

- Build: master 524f79f3c, x64 Release, dedicated server and game DLL only (labs on, as installed), fresh
  `.codex-research/bot2-kejim-master-build-20261211-a/` (log beside it). Compiled clean; 5 warnings, none new to Bot2
  (`bot2_defender.c` C4142 benign `Detour` redefinition is old).
- World `m1`: the installed Play_Bots_Kejim game (`bot2-server/kejim.cfg`: `mp/ctf_kejim`, CTF 4v4 less red's camper,
  7 bots, its seed and guide) in a fresh home, master's `openjkded.x86_64.exe` and DLL, `com_speeds 1`, 10 minutes,
  normal priority, alone. Harness: `.codex-research/bot2-kejim-master-20261211/` (`kejim.py` is the 2026-12-05 copy
  with `--ded`; `falls.py` unchanged).
- Comparison: the 2026-12-05 `k1..k4-off` worlds ([record](2026-12-05-kejim-checks.md)): same cfg, seed and length,
  on the large-maps branch DLL with its releases off and the pre-net engine.

Master's `ai_bot2*` / `bot2_*` files have not changed since 2026-11-19, so this tests the game around Bot2, not Bot2.

## Results

| | m1 (master) | k1..k4-off (2026-12-05) |
| --- | --- | --- |
| Graph at load | `g1-9820877d91994ed7`, **cached=0**, 14,249 cells, **98 edges** (strafe 0, pad 20, jump 64, climb 14) | `g1-98eb1e97c24a4e21`, cached=1, 14,249 cells, 94,711 edges (strafe 94,701) |
| Guide preload | 76 goals, 105,658 arcs | 76 goals, 303,248 arcs |
| Runner captures (client 0 / 4) | 8 / 10 = 18 | 10/8, 5/9, 8/8, 8/8 = 14-18 |
| Kills, falls (MOD_FALLING) | 103, 13 | 105-124, 12-26 |
| Strafe edges taken | 814 | 1,137, 1,365, 1,089, 1,187 |
| Stuck bails (`floor_startsolid`) | 6, no fall within 3 s | 6 (k1) |
| Peak private memory | 344 MB | 342 MB |
| Server frame (`com_speeds` all/gm), 23,802 frames | p50 1, p99 13, p99.9 23, max 39 ms; 11 frames over 25 ms, none over 50 (on the unseeded graph, see below) | not metered (12-04 launcher check: p99 14-15, max 35-90 in 50 s windows) |

No crash, freeze or stall; the bots planned, hopped (4,010 hop edges) and captured at the usual rate.

## Finding: gravity 750 throws the Kejim seed away

- Master's worldspawn fallback is `g_gravity 750` (movement/gravity750, 2026-12-07). Bot2 binds its graph to
  `g_gravity` at map load (`bot2_graph.c` `Binding`), before any bot joins, so the cache it looks for is
  `mp_ctf_kejim_-1301924053_g750_s250.txt`, which does not exist. It builds an unseeded graph instead (98 edges) and
  saves its learned edges there (578 at exit).
- At `botat 2000` the first `addrunner` sets `g_gravity 800`, `sv_fps 40`, `pmove_float 1` (the settings table in
  `bot2_svcmds.c`). The bots then play at 800 on a graph whose pad and jump flights were computed at 750.
- The installed Play_Bots_Kejim uses DLL a3b51dd01 (Install of 2026-12-10), which has gravity750 and 125 tick in its
  history, so it should do the same (by ancestry, not run). Its home folder `bot2-server/home` does not exist, which
  suggests it has not been launched on that install.
- Laps and bench tools (`defense_laps.py`, `play_vs_runner.py`) set no gravity after the map loads, and
  `movement_cost_runner.py` sets `g_gravity 800` before it, which worldspawn overwrites: on a master build they should
  bind at 750 too (read from code, not run).
- Consequences: the prepared seed (94,701 strafe edges from the campaigns) and two thirds of the guide's arcs are
  unused; strafe edges taken were 814 against 1,089-1,365 in the four 12-05 worlds.
  The frame cost above was measured on this smaller graph and guide, so it does not answer the cost question for the
  seeded game. One world cannot show an effect on captures or falls: both are inside
  the range of the four 12-05 worlds.
- Also from the same table: a human in the bot game plays at 800 gravity and 40 tick, not the 750 / 125 the owner
  chose for normal play.

## Not covered

- 125 tick and gravity 750 play for Bot2: `addrunner` pins 40 and 800, so neither ran. Bot2 at 125 needs the command
  cadence work (INTEGRATION item 8); at 750 it needs a seed and a re-check.
- Net features: bots are exempt from the command budget, own-splash prediction and missile credit (`SVF_BOT`
  checks), and a bot's hitscan rewind time is 0 ("bots see the present", `g_netrewind.c` `RewindTime`, unless
  `g_netRewindLabBots`); rewind and credit only change what human shots hit. A bot-only world does not exercise them.
- One world: only gross regressions show.

## Branches not on master

- `bot2/large-maps-stalls` (13 commits, 20 files, +1,478/-113): FFA hunters (`addffa`, `bot_ffaLoadout`,
  `bot_ffaBench`), steep bail and walk stall (default on), per-map graph storage, guide bound, rollout fall stop.
  `git merge-tree` against master: one textual conflict, `g_combat.c` (its `TossClientItems` hook). Its
  `g_missile.c` / `g_weapon.c` hooks (own-rocket muzzle check, incoming-rocket burst trace) sit beside master's
  missile credit and need a semantic read. Its Kejim checks ran on the pre-net engine at 800.
- `bot2/local-launcher` (3 commits): the 64-bit server staging in `play_vs_runner.py` / `defense_laps.py`, the
  `xenjkded` name in CMake, docs. Merges clean. The launcher itself is already installed (Install 171).
- Already on master despite HANDOFF wording: the ms horizons (49a9eb0f) and the 2026-11-10 review defaults (1fb110d0).

## Owner's choice (2026-12-11): bot games at gravity 750 and 125 tick

Xen: "2 and yes we should run at 125 tick". Branch `claude/project-thread-7pz93t` (not pushed, not installed).

- `bot_runnerKeepTick` / `bot_runnerKeepGravity` (default 0): `addrunner` leaves `sv_fps` / `g_gravity` alone when
  set. Every other row of its table, and every bench and campaign, is unchanged. Build `-b`.

Two unseeded worlds on build `-b`, same harness, `bot_moveFixBM8 1` (the executor's frame counts in ms) and
`bot_moveFrameMeter 1`:

| | m1: 750 graph, plays 800 / 40 | g1: 750 / 40 | t1: 750 / 125 |
| --- | --- | --- | --- |
| Captures (client 0 / 4) | 8 / 10 | 10 / 6 | 8 / 3 |
| Falls / kills | 13 / 103 | 21 / 112 | 2 / 102 |
| Hop / strafe / onward edges flown | 4,010 / 814 / 1,097 | 3,718 / 764 / 1,000 | 1,559 / 387 / 461 |
| Sequences committed (`hop0`) | 1,610 | - | 668 |
| Straight candidates judged (`[SPIKE]`) | - | 71,795 (10,284 admitted) | 16,406 (1,966 admitted) |
| Forecast steps, whole world | - | 5.8 M | 26.4 M |
| `[FRAMECOST]` all bots: mean / p99 / max | - | 4.06 / 18.3 / 59 ms (24,080 frames) | 2.25 / 12.0 / 62 ms (75,250 frames) |
| `com_speeds` all: p99 / max; frames over 8 / 25 / 50 ms | 13 / 39; - / 11 / 0 | 19 / 60; - / 62 / 4 | 12 / 83; 1,171 / 185 / 19 |
| `event=miss` | 106 | 98 | 53 |

- **Gravity 750 alone plays normally**, unseeded (g1 against m1 and the 12-05 worlds).
- **125 tick cuts the runners' hopping by about 60%.** Rollouts step one server frame, so at 8 ms a flight takes
  three times the steps; the search budgets keep work per second of game time about constant, so 4.4 times fewer
  straight candidates were judged, while the bots used about 1.7 times the CPU per game second (2.25 ms x 125
  against 4.06 x 40). Fewer hops, fewer falls, fewer captures.

Fix tried: `bot_decideMs` (default 0, off), Bot2 decides and forecasts on a step of whole server frames nearest
to it, holding its last command between (generic_cmd not repeated; a death, respawn or teleport decides at once).
The forecast's Speed duration keeps the live frame (`BE_FixDuration`). Build `-c`.

| 750 / 125, `bot_decideMs 25`, unseeded | d1 (build -c) | d2 (build -d: held frames skip the boundary) |
| --- | --- | --- |
| Captures (client 0 / 4) | 5 / 7 | 7 / 5 |
| Falls / kills (self falls) | 30 / 119 | 35 / 113 (33 self; g1: 10 of 21) |
| Pit deaths (telemetry z < 1000), airborne in the last sample above 1700 | - | 34, 31 airborne (g1: 19, 17) |
| Hop / strafe / knock edges | 3,199 / 548 / 165 | 3,278 / 605 / 450 |
| Knock plans committed | 156 | 366 |
| Straight candidates (admitted) | 71,948 (11,294) | 69,479 (10,862) |
| Forecast steps | 6.5 M | 6.2 M |
| `[FRAMECOST]` mean / p99 / max | 1.17 / 12.5 / 49 ms | 1.13 / 12.3 / 48 ms |
| `com_speeds` frames over 8 / 25 / 50 ms; max | 2,521 / 41 / 0; 49 | 2,403 / 35 / 0; 47 |

- d1: the movement boundary still ran on held frames, and the hit test compared against the last held Pmove, so a
  hit between decisions was missed (knock plans 156 against 342-466). d2 runs the boundary on decisions only and
  keeps the hit and teleport tests on held frames for the next decision: knocks back to normal.
- Falls stayed high, airborne, both runners and defenders. Cause: Pmove writes to the command it steps
  (`PM_CheckJump`: a held jump clears `upmove`, so the next substep sees it released and clears `PMF_JUMP_HELD`).
  A 24 ms rollout command releases the jump after its first 8 ms slice; the live bot re-sends the held command
  every frame, so the jump stays held and a landing inside the hold does not hop. Build -e: rollouts step a held
  command one server frame at a time from a fresh copy (`Bot2_Pmove`, `bot2_finecmd.c`).

- d3 (build -e, rollouts stepped per frame from fresh copies): falls 42 / 112, 35 self. Not the cause.
  First-hop landing error against the planned cell (`hop0 reason=land` against the sequence's `c0`): g1 median 26 u,
  p90 37, 2.5% over 64 u; t1 27 / 41 / 8%; d2 31 / 68 / 11%; d3 30 / 75 / 15%. The holds put live and forecast apart.
- Parity check (build -f, `bot_moveParity 64`, 3 minutes, compared once a decision step): every walk mismatched at
  frame 0 on `commandTime`, by 16 ms of travel. Cause: on held frames the bot moved, so at a decision its
  commandTime was the previous frame's (T-8). The decision's command then ran (T-8, T] and its repeats (T, T+16],
  while every rollout runs its first command (T-8, T] and its second decision from T: the live commands lag the
  forecast's by 16 ms, through every turn and tap of a flight.
- Build -g: between decisions a Bot2 bot sends nothing and `G_RunClient` does not run it, so a decision's command
  covers the whole step from T-24, one command per 24 ms as a client at about 42 fps; the forecast is then exact as
  at 40 tick. The held-frame boundary, hit-test and slicing changes of -d / -e are reverted (not needed: no Pmove
  runs between decisions).

| 750 / 125, unseeded | g1 (750 / 40, reference) | d4 (build -g, `bot_decideMs 25`) |
| --- | --- | --- |
| Captures (client 0 / 4) | 10 / 6 | 8 / 7 |
| Falls / kills (self) | 21 / 112 (10) | 6 / 96 (3) |
| Hop / strafe / onward / knock edges | 3,718 / 764 / 1,000 / 430 | 3,776 / 677 / 992 / 423 |
| Sequences, knock plans, misses | -, 342, 98 | 1,476, 343, 69 |
| Straight candidates (admitted) | 71,795 (10,284) | 68,843 (9,648) |
| First-hop landing error: median / p90 / over 64 u | 26 / 37 / 2.5% | 25 / 36 / 1.7% |
| Bot CPU (`[FRAMECOST]` mean x metered frames) | 98 s in 600 s | 80 s in 600 s |
| `com_speeds` all: p99 / max; frames over 8 / 25 / 50 ms | 19 / 60; - / 62 / 4 | 12 / 48; 2,032 / 42 / 0 |

In the bots' own numbers d4 matches g1 (one world each). The frames over 8 ms (2.7%) are the decision frames, where all seven bots think at once;
spreading the bots over the three frames would cut them (not done).

## A 750 seed: the 800 seed relabelled (trial)

The Kejim seed is the 2026-09-16 explorer seed (`g1-98eb1e97c24a4e21`); its explorer lane is gone, and rebuilding
the explorer at 750 is several hours with unknown repairs. Every planned edge is rolled out again from the live state
before the bot commits to it (`bot2_move.c`, "Planned edges"), and a refused edge is disabled after repeated
failures, so a stale seed edge costs a replan. Trial: the seed with its header changed to `gravity=750`, saved as
`mp_ctf_kejim_-1301924053_g750_s250.txt` (body byte-identical; lane `seed750/`). Its landing points and costs are
800's: a 750 flight carries about 3-7% further, and flown edges re-price themselves (`Graph_EdgeCost`).

| | k1-off, k2-off (800 seed at 800 / 40, 2026-12-05) | s1 (750 seed, 750 / 125, build -g, `bot_decideMs 25`) |
| --- | --- | --- |
| Graph at load | 94,711 edges, cached | 94,711 edges, cached (`g1-424d77d8e26f054d`); guide 303,248 arcs |
| Captures | 18, 14 | 12 (8 / 4) |
| Falls / kills | 12 / 105, 20 / 124 | 13 / 106 (8 self) |
| Strafe edges flown | 1,137, 1,365 | 1,210 |
| Seed strafe edges refused at commit | 137, 199 | 151 |
| Sequences | 1,490, 1,480 | 1,430 |
| First-hop landing error median / p90 / over 64 u | - | 26 / 37 / 1.9% |
| `com_speeds` all: p99 / p99.9 / max; frames over 25 / 50 ms | not metered | 13 / 34 / 171; 130 / 49 |

The relabelled seed is refused at commit no more often at 750 than the real one at 800; one world, captures
undecided (12 against 14-18). Re-pricing by flown edges does not carry across launches: `play_bots.ps1` copies
the pristine seed at every start. The seeded graph's search is costlier: 49 frames over 50 ms (max 171 ms) against none unseeded;
at 125 tick such a frame delays every player's snapshot, not only the bots'.

## Planning without a seed (owner, 2026-12-11: "do 1-4")

Xen asked for the seed's benefits without precompute. Four pieces, each behind a cvar that defaults to the old
behaviour (none in the installed game):

1. **Decision stagger** (`bot_decideMs`, already the cadence cvar): each bot decides on frame
   `(level.time/frame + clientNum) % frames`, so seven bots at three 8 ms frames think two or three to a frame. A bot
   is still never moved between its own decisions (`G_RunClient` skip), so a death, respawn or teleport waits for
   its next own frame, at most one step.
2. **Room pricing** (`bot_movePlanRoom`, a fraction, default 0, capped 0.5; read at map load). `Room()` in
   `bot2_graph.c` runs after `Clearance()`. Per cell and per 8 directions it counts the run of linked cells ahead,
   up to 12; each cell needs headroom for a tap's apex (33.8 u at 750) and clearance of at least 2 cells. A link's
   walk time is multiplied by a pace falling from 1 at 4 cells to `1 - bot_movePlanRoom` at 12. The guide's link
   arcs take the same pace, so its table stays a lower bound on the state search's cost. A discounted link keeps
   the walk's exit speed, so the friction potential argument still holds. Cost on Kejim: 3-4 ms at load.
3. **Gap edges** (`bot_moveGapEdges`, default 0; at map load, before `FreezeLoaded`). From each refused side, and
   along the diagonal off each outer corner, a tap is flown unsteered from the ledge (`GapLedge`) at the run speed
   and at Force Speed's. Where both land on the same floor, on an interior cell no 8-link walk reaches, a native edge
   is added. It is a drop when the lower floor starts within 96 u past the ledge (what `DropBuild`/`DropFloor` can
   plan). Otherwise it is a jump, and only for falls up to 220 u, because the edge rollouts end a fall past 256.
   - r1 (takeoff at the cell centre): 56 drops, 121 drop plans, none with a candidate.
   - r2 (takeoff at the ledge): 68 drops, 154 plans, `lines=0` every time. These cross voids to a floor further
     out, which the drop executor does not plan.
   - r3: 16 jumps. Bots flew one, and 32 plans failed (17 on one edge).
   Kejim has no short ledges for this to find; `DropsAndJumps` also finds no drop there (`drops=0`).
4. **Roomy headings first** needed no code. The straight search's candidates aim along the planned path
   (`PathPointAt`), so routing through room already steers them.
5. **Keep learned hops** (staged only, `.codex-research/bot2-kejim-master-20261211/play_bots_keep.ps1`, `-EdgeCap
   20000`). Each launch copies only the `.guide` and deletes a learned graph whose header has more edges than the
   cap. The installed launcher ends the server with `Stop-Process -Force`, so the deferred graph write
   (`Graph_SaveFlush` at shutdown) never ran and nothing learned was ever kept. The copy sets a per-launch
   `rconpassword` and sends `rcon quit`, then waits up to 10 s before forcing. Not run in a world.

### Results (10-minute Kejim worlds, 750/125, no seed, `bot_decideMs 25`, `bot_moveFixBM8 1`, one each)

| | d4 (build -g) | e1 stagger (-h) | r1 + room 0.25 + gaps (-i) | r2 ledge fix (-j) | r3 jump split (-k) |
|---|---|---|---|---|---|
| Captures | 15 | 15 | 11 | 14 | 15 |
| Falls / kills | 6 / 96 | 14 / 110 | 11 / 121 | 8 / 109 | 5 / 124 |
| Strafe edges flown | 677 | 750 | 862 | 799 | 775 |
| Straight candidates judged | 68,843 | 72,728 | 74,764 | 75,858 | 80,759 |
| Server frames over 8 / 25 / 50 ms | 2,032 / 42 / 0 | 1,430 / 28 / 0 | 2,063 / 38 / 0 | 1,397 / 26 / 3 | 1,096 / 16 / 1 |
| Server frame max (ms) | 48 | 43 | 47 | 285 (sv) | 235 (sv) |
| `[FRAMECOST]` mean / p99 (us) | 2,530* / 15,250 | 1,047 / 11,000 | 1,189 / 12,000 | 1,076 / 10,500 | 1,067 / 9,750 |
| First-hop landing p90 / over 64 u | 36 / 20 | 36 / 13 | 37 / 10 | 37 / 15 | 35 / 4 |

\* d4's meter counted per decision (31,620 frames), the others per frame (75,000). Read only the p99 against it.
The 285 and 235 ms frames are `sv:` time with `gm: 0`: engine-side, not game code.

The stagger did what it was for: frames over 8 ms fell 30% at an unchanged per-frame meter. r1 had both the
broken drop plans and room pricing, and is the only world where slow frames rose. With the failing drop plans gone
(r3), room pricing is not worse on any measure, and slow frames, landing error and falls are the best of the set.
These are single worlds: falls ranged 12-26 across four identical worlds on 12-05, so room pricing's gain is not
yet separated from noise. Gap edges contribute next to nothing on Kejim.

Scripts: `score.sh` (all the above), `falls.py`, `landerr.py`. Builds -h to -k: `.codex-research/bot2-kejim-master-build-20261211-*`.

## Caveats

- Every 750 world (g1, t1, d1-d4, s1) ran `bot_moveFixBM8 1`; m1 and the 12-05 worlds did not. Besides the executor's
  frame counts it sets the held-side air strafe's gain per pmove slice (`StrafeSlice`), a second difference in those
  comparisons. The staged cfg keeps it, as measured.
- No run had a human client. With `bot_decideMs 25` a bot moves once every third 8 ms frame, so to a 125 tick client
  it looks like a player at about 42 fps; `g_smoothClients` is 0 (1444c1482). The rewind history records the bot
  where it is each frame, as the client draws it.
- No metered seeded 40 tick world exists on this build, so whether s1's 171 ms frame is new cannot be told
  (HANDOFF's 2026-10-07 Kejim worst frames: about 144 ms).

## State (2026-12-11)

Branch `claude/project-thread-7pz93t`: `bot_runnerKeepTick`, `bot_runnerKeepGravity`, `bot_decideMs` (all default 0:
every bench, campaign and the installed game unchanged). Staged, not installed: `kejim-750-125.cfg` and `seed750/` in
`.codex-research/bot2-kejim-master-20261211/`; DLL `bot2-kejim-master-build-20261211-g`. Later the same day: the decision stagger,
`bot_movePlanRoom` and `bot_moveGapEdges` (section above), all default off; best staged settings `bot_decideMs 25` plus
`bot_movePlanRoom 0.25`, no seed, build -k. Open: the seeded worst frames; a true 750 seed (explorer) if the
relabelled one shows trouble in play; pinned bench worlds on master still bind their graph at 750 and play at 800.
