# FFA milestone, first build (2026-12-04)

Step 4 of [the large-maps design](../DESIGN-large-maps-2026-12-04.md) (section 5), with the whole of Beauclair (`w3_city`),
rockets with 999 ammo at spawn, no stock bots, no pickups. Bots only, 64-bit dedicated server, one world at a time. Single
observations, not distributions.

## What was built

- `ai_bot2_ffa.c`: `Hunter<n>_v2` bots in FFA. They chase the nearest opponent as movement guests (the runner's
  planner and hops, no graph writes), circle it at 500 u once it is in sight within 600 u, and fire rockets through the
  aim kernel. An opponent with no path is passed over for 10 s; with none left a hunter walks the deathmatch spawns; one
  in a pocket component `/kill`s after 3 s.
- `addffa [count]`; `bot_ffaLoadout 1` gives every player (humans too) the rocket launcher and 999 rockets at spawn and
  drops nothing at death.
- `Graph_Component`: strongly connected components of the cell graph (iterative Tarjan, built on demand).
- Hunters plan through bodies (see below).

## Results

| World | Hunters | Graph | Change | Bot ms/frame mean, p99 | Deaths: frags, other | Notes |
|---|---|---|---|---|---|---|
| s1-move2 | 2 | capped 262,144 | movement only | 3.5, 48 | 0 | neither moved: spawns in different pieces of the capped graph; every 500 ms a failed search (40-106 ms) |
| s1-move2-1m | 2 | 1M limit | movement only | 13.7, 464 | 0 | uncapped; one spawn in a 4-node pocket, failed searches 250-280 ms |
| s2-move4 | 4 | 1M | components, roaming | 5.3, 78 | 0 frags; 2 drowned, 2 pocket `/kill` | all four met (33-44 u apart, in sight); plans 300 ms with 1-7 nodes expanded |
| s3-fire4-spread | 4 | 1M | rockets on, guide spread 20,000 | 4.2, 57 | 0 | frame p99 151 -> 23 ms; 7 shots: they meet point-blank, where no rocket is safe |
| s4-orbit4 | 4 | 1M | standoff circle | 22.0, 526 | 10 frags (2 direct, 8 splash); 2 own rockets, 3 `/kill`, 2 drowned | frags by all four; mean speed 175-313 u/s, 31-57% over 300 u/s; server behind |
| s5-nobody4 | 4 | 1M | plan through bodies | 35.7, 1,119 | 7 frags; 2 own rockets, 1 `/kill`, 1 drowned | server further behind (174 s game in 240 s) |
| s6-nobody2 | 2 | 1M | as s5 | 2.9, 58 | 0 frags; 1 `/kill` | cheap, but they never met; one barely moved |
| s7-ret512-4 | 4 | 1M | as s5, retarget 512 | 32.8, 2,911 | 2 frags; 3 other | 129 s game in 180 s; circling re-goals 148-223 per hunter |

Findings:

1. **The whole city is one component uncapped.** With `bot_graphMaxCells 1048576` the build is 781,957 cells, 425 MB of
   arrays, 17 s, `capped=0`; 781,731 cells (99.97%) are one strongly connected component (49 ms to label). 13 of the 16
   deathmatch spawns are in it; three are pockets of 11, 3 and 212 cells (the pocket `/kill` handles them). The default
   262,144-cell cap splits the spawns into pieces with no path between them.
2. **A whole-map guide per goal.** Every new goal builds a goal-distance table over all cells (about 300 ms at 782k
   cells in one frame). `bot_movePlanGuideSpread 20000` spreads it (about 39 frames per build) and cut frame p99 from 151
   to 23 ms while hunters only chase. No `guide_overflow` in any 1M-limit world (the arc table's 2^23 holds).
3. **A body pass that fails floods the map.** The planner first routes around bodies within 512 u. An opponent's body
   covers the hunter's goal, so that pass expanded all 781,957 cells (2.5 s) before its fallback. Hunters now skip it. The largest
   frames still expand 300-455k cells (reroutes from candidate landings, not diagnosed).
4. **Combat works; its cost does not.** With the standoff circle the hunters fight with rockets (s4: 10 frags by all
   four hunters) and move much more (mean 175-313 u/s against 43-133 when chasing to a point). But four fighting hunters
   cost 22-36 ms of bot time per 25 ms frame, so the server falls behind real time. The cost is search restarts: goal
   changes (`reason=objective`) rose from 80 (s3, chasing) to 1,142-1,409 (s4, s5, s7, circling), and with them rollout
   steps (x5.5), traces (x6.6), cell expansions (x4) and guide pops (x3-4). The guide is about a sixth of the bot time
   (s5: 93M pops at about 0.38 us); the searches that restart on each new goal are the rest. Two hunters are cheap
   (2.9 ms) but rarely meet on a map 24,500 x 26,300 u across.
5. Hunters drowned in s2, s4, s5 and s7 (`MOD_WATER`), and 2 of s4's and s5's deaths were the shooter's own rocket
   (the burst check covers the aimed point, not a near wall the rocket meets first), and server hitches of 1.8-3.5 s just after the hunters spawn come from
   outside the bots' think (`bot_ms` 1). Neither is diagnosed.

## Combat mover (option A)

In sight within `bot_ffaStandoff` (now 800 u) a hunter moves itself round the opponent toward
`bot_ffaOrbit` (500 u), without the planner: the heading leans in or out by how far off the circle it is, the side
flips at random every 0.7-1.8 s and after 0.6 s slow, it hops when the floor under the landing holds, and a heading
whose floor ends within the stopping distance (new `Move_GuestHeadingHazard`: drops, liquid, hurt) is refused. With no
safe heading it stands and fights for 1.5 s, then the planner takes over for 2 s. Out of sight 1 s, or 200 u past the
standoff, the planner chases again. `bot_ffaCombat 0` keeps the planner orbit. Scripts: `cost.py` (bot ms/frame from
the cumulative `[FRAMECOST]` lines, combat tallies) and `windows.py` (bot time per second against how many hunters are
in combat).

| World | Change | Bot ms/frame mean | Goal changes | Combat s (4 hunters) | Shots | Frags; own rockets, `/kill`, drowned |
|---|---|---|---|---|---|---|
| s4-orbit4 (before) | planner orbit | 22.0 | 1,266 | - | 53 | 10; 2, 3, 2 |
| s8-combat4 | combat mover; no safe heading hands to the planner | 21.5 | 344 | 359 | 281 | 15; 2, 6, 1 |
| s9-hold4 | stands with no safe heading; chase goal held 0.25 x distance | 23.5 | 188 | 215 | 69 | 7; 3, 3, 1 |
| s10-final4 | stand capped at 1.5 s; chase hold off (commit) | 24.0 | 397 | 199 | 96 | 7; 3, 3, 0 |

Bot time per one-second window, by how many of the four hunters were in combat (seconds, mean ms/frame):

| World | 0 in combat | 1 | 2 | 3 | 4 |
|---|---|---|---|---|---|
| s8 | 40 s, 32.7 | 40 s, 27.6 | 95 s, 19.9 | 30 s, 10.3 | 10 s, 1.2 |
| s9 | 101 s, 28.0 | 28 s, 28.9 | 69 s, 17.4 | 10 s, 8.1 | 4 s, 2.6 |
| s10 | 95 s, 34.8 | 36 s, 17.2 | 54 s, 14.8 | 9 s, 9.5 | 8 s, 0.6 |

Findings:

1. **Combat is now nearly free:** a fighting hunter costs about 0.3-0.6 ms a frame. **The chase is the cost:** a hunter
   chasing with the planner costs 7-9 ms a frame on Beauclair, so the mean stays at 21-24 ms while hunters spend
   most of their time chasing. With two or more chasing, the guide spread runs at its budget (20,000 pops a frame,
   about a third of the chase's time); the hop searches' rollouts and traces are the rest.
2. Holding a far chase goal longer (`bot_ffaRetargetFrac 0.25`) halved goal changes (344 -> 188) with no fall in
   chase cost, so goal changes are not what the chase pays for; it is off by default.
3. Fighting varies a lot between single runs (7-15 frags, 69-281 shots). Hunters move fast in combat (mean 200-300
   u/s, a third to two thirds of samples airborne). Own-rocket deaths remain (2-3 a run).

## Bounded guidance tables 

`bot_movePlanGuideBound` (percent; default 0 keeps whole tables): a goal's table stops once it has
settled the asking search's root cell (time T) and every cell up to T x percent/100 + `bot_movePlanGuideBoundMs`
(2000). The table follows the chase: each new goal (the target 256 u from the last) builds a new table round the
target's position and the hunter's. Cells past the bound read as at least the bound; a search from a root the table
did not reach builds it again; pinned and preloaded goals stay whole; a bounded table is rebuilt, not folded, when edges
are logged (free while only guests plan). `addffa` now sets it to 150, with `bot_movePlanGuideSpread 20000`.
`bot_movePlanGuideBoundLog 1` prints each build.

| World | Guide | Bot ms/frame mean | Per-hunter p99 ms | Frames over 25 ms (per hunter) | Guide pops | Expansions | Rollout steps | `UNREACHABLE` |
|---|---|---|---|---|---|---|---|---|
| s10-final4 | whole map | 24.0 | 66, 91, 91, 1,090 | 669, 519, 502, 599 | 87.5M | 45.4M | 1.39M | 14 |
| s11-bound150 | bounded 150% + 2 s | 24.2 | 69, 43, 72, 76 | 399, 191, 276, 454 | 31.8M | 24.8M | 1.28M | 16 |

1. 192 bounded builds settled a median of 67,029 cells (p90 506,912) of 781,957; 6 were built again for a root they
   missed, and no search needed a cell past a bound (`past=0`). Unreachable verdicts did not rise.
2. Guide work fell 64% and expansions 45%, and the worst frames came down, but the frame mean did not move. A
   least-squares fit of bot time per second over the 820 one-second windows of s8-s11 (loose, r^2 0.27) puts hop-search
   rollout steps at about three quarters of bot time (about 116 us a step), expansions about 13%, guide pops about 12%
   (0.31 us a pop). The 56M pops saved are about 2 ms a frame, inside the 21.5-24 ms spread between single runs.

## Hop-search waste 

Hop quality matters most while closing in, and close range already runs without the planner
(the combat mover), so the chase's search should get cheaper without getting worse. In s11 only 8% of candidate
rollout frames ([SPIKE] `frames`) belonged to candidates that were admitted; the rest were rejected candidates, mostly
straight hops: fell 18%, `no_path` 20% (the walk after an off-path landing has nowhere to go with the navmesh off,
`bot_navmeshOff 1`), `no_progress` 18%, `off_graph` 9%.

`bot_moveRolloutFallStop` (default 0; `addffa` sets 1) ends a candidate's rollout (discovery,
gap/edge and straight policies) at the first frame `RolloutFell` would count as a fall, or once its plan is done and its
progress, more than 512 u from the objective, is short of `MOVE_PROGRESS_MIN` by more than a frame's travel (64 u).
Both were rejected anyway, and a rollout that meets neither runs exactly as before, so no admitted candidate changes.
`[ROLLSTOP]` counts the stops.

| World | Change | Rollout frames | Frames per candidate: fell, no_progress, admitted | Rollout steps | Search expansions | Bot ms/frame mean | Hunter mean speed |
|---|---|---|---|---|---|---|---|
| s11-bound150 | bounded guides | 1.27M | 106, 94, 88 | 1.28M | 24.8M | 24.2 | 84-352 |
| s12-fallstop | + fall stop (discovery/gap/edge only) | 1.30M | 105, 99, 92 | 1.37M | 85.8M | 20.0 | 99-247 |
| s13-progstop | + progress stop (same policies) | 1.47M | 107, 93, 92 | 1.58M | 20.1M | 25.8 | 266-369 |
| s14-stops | both stops on straight candidates too (commit) | 1.01M | 76, 69, 90 | 1.18M | 44.1M | 24.2 | 208-280 |
| s15-noreroute | as s14, `bot_moveReroute 0` (not adopted) | 1.13M | 78, 71, 91 | 0.84M | 24.0M | 18.4 | 130-283 |

1. s12 and s13 changed nothing: straight candidates, most of the waste, run under their own policy
   (`StraightCommand`). In s14 the stops fired (1,675 falls, 3,107 short plans) and rollout frames fell 31% against s13.
2. The frame mean does not show it. Single worlds diverge (where hunters meet, how long they chase), and the graph
   search's expansions swing 20-86M between worlds, which alone is several ms a frame. Work counts are the reliable
   signal here; a frame-cost comparison needs a fixed, repeatable chase instead of free play.
3. Without the reroute pass (s15) steps fell further, but it changes which hops are taken (s14 rescued about 1,180
   off-path candidates), so it stays on. The remaining `no_path` frames are not that pass: they persist without it.

## Correction: the cost was the server's priority (2026-12-04, evening)

Every world above (s1-s15) ran its server at below-normal priority (`run.py` passed `BELOW_NORMAL_PRIORITY_CLASS`)
with its home on a hard disk. With a sampler of the server's own CPU time (`memory.csv` `cpu_s`), the 5-10 s frames
that dominated the means were the server **using no CPU at all** for those seconds on a machine at about 30% load
(hybrid cores): throttled, not working. Staging the home on another drive alone did not remove them; launching at normal
priority did. All costs and comparisons in s1-s15 are inflated and noisy by this, not only in their tails; the
findings about where bot work goes (work counts) stand, the ms figures do not.

The repeatable chase bench (`bot_ffaBench 1`): hunters neither target nor fire; each walks a fixed tour
of the 13 deathmatch spawns of the main component, one teleport at the start (and back to the leg's start after a
death), every spawn-to-spawn leg an `[FFABENCH] CASE` line. `benchscore.py` pairs legs between worlds.

| World | Priority, home | Rollout stops | Game s in 300 s wall | Bot ms/frame mean | Per-hunter p99 ms | Worst frame ms |
|---|---|---|---|---|---|---|
| b1, b3 | below normal, hard disk | on | 212, 240 | 35.3, 30.9 | up to 8,572 | 8,614 |
| c1, c3 | below normal, other drive | on | 274, 248 | 25.4, 29.5 | up to 6,165 | 6,992 |
| d1, d3 | normal, other drive | on | 309, 309 | 9.9, 13.8 | 31-52 | 700 |
| d2 | normal, other drive | off | 309 | 11.5 | 36-52 | 1,089 |
| s16-normal (free play, fighting) | normal, other drive | on | 310 | 11.0 | 36-69 | 726 |

1. **Four hunters run in real time on the whole of Beauclair**: chasing (bench) 9.9-13.8 ms of bot time a 25 ms frame,
   free play with fighting 11.0 ms (chase-only seconds 13.6, combat seconds 0.7-3.4). s16: 14 frags (15 splash, 2 direct
   rocket kills in all), 6 pocket `/kill`s, 5 drownings.
2. The bench repeats: the two same-build normal-priority worlds differ by 47 ms mean on 23 matched legs (none identical:
   leg times still depend on wall-clock pacing). Their frame means differ by 4 ms, so a change needs more than that to
   show.
3. The rollout stops are inside that spread (on 9.9 and 13.8, off 11.5): kept, as they change no admitted
   hop, but their saving is not shown.

## Fix first (2026-12-04/05)

w3_city, 4 hunters, 600 s worlds at normal priority, `compare.py` in the lane (freeze: an alive hunter within 64 u
horizontally across STATE reports for 30 s or more; own-rocket: `Kill: N N 20`; drowning: `Kill: 1022 N 33`).

| Build | Worlds | Frozen s | Own-rocket deaths / fires | Drownings | Kills | Suicides (39) |
|---|---|---|---|---|---|---|
| ffa14 (before the fixes) | s20-base-a, b | 230, 350 | 11 / 644 | 11 | 105 | 27 |
| ffa17 (+ stuck rule out of combat) | s20-new-a, b | 81, 200 | 7 / 651 | 4 | 96 | 44 |
| ffa18 | s21-a..d | 0, 0, 0, 0 | 2 / 1,457 | 0 | 202 | 89 |

Earlier: s17a/b (ffa15, muzzle-path check) 3 drownings, 4 own-rocket; s18a/b (ffa16, + dot-product incoming check)
4 and 2; s19 was stopped early, not a measurement.

1. **Freeze.** After combat the walk declines with `recover reason=floor_missing decline=corridor` and holds (the Kejim
   pit rule in `bot2_move.c`); the replan returns the same path every 500 ms, so neither `NoPath` nor `WalkStall`
   fires (s18a: all four hunters still for the last 400 s). In s20 the rest was a combat deadlock: two hunters 102 u
   apart, too close to fire, entered combat every 1.5 s and ended it `no_heading`. `FFAStuck` (no further than 64 u in
   6 s, combat or not) ends both: strike 1 passes over the target (and ends combat), strike 2 the roam spot, strike 3
   /kills. Cost: 56-60 strikes and 9-13 /kills a world, over 37 spots (6 at one low spot near 2800,3800,2400).
2. **Own-rocket deaths.** `[FFA] BURST` showed every ffa17 one as `how=shot` with no inflictor: an opponent's rocket
   burst beside the shooter (`impact`) in the frame its new rocket was 25-50 ms old and 30-50 u out; the splash
   destroyed it (health 10, `RocketDie`) and that burst killed the shooter. The dot-product check missed floor shots
   aimed past the shooter. ffa18 traces each opponent rocket 500 ms ahead and holds the shot when the new rocket would
   then be inside that splash and within reach of the shooter.
3. **Drownings.** `[FFA] SINK` showed `upmove 127` with no forward or side key sinking at -60 u/s: `PM_CmdScale` leaves
   upmove out (the jump-to-surface block in `PM_WaterMove` is `#if 0`), so jump alone takes the no-input branch.
   The ascent adds `forwardmove 1`, which scales the climb to full swim speed with almost no drift.

## Open

1. The stuck /kill rate (the walk holds `FFAStuck` papers over), and the pocket spawns.
2. The graph search's large expansions (300-455k cells in some frames).
3. Straight candidates whose onward walk loses the path after landing (`no_path`, a quarter of rollout frames).
