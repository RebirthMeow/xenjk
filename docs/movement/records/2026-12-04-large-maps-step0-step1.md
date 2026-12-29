# Large maps, steps 0 and 1: Beauclair geometry and today's runner on w3_city (2026-12-04)

Steps 0 and 1 of [DESIGN-large-maps-2026-12-04.md](../DESIGN-large-maps-2026-12-04.md). One world per arm: these are single
observations, not distributions.

## Step 0: offline geometry read

Five `w3_city` caches (all capped) and the Kejim cache, read by `geom.py`. Figures are the range over the five.

| | Beauclair | Kejim |
| --- | --- | --- |
| Cells (32 u) | 32,768 (capped) | 14,249 |
| Graph extent | about 12,600 x 13,800 u, middle of the city | whole map |
| World bounds (BSP model 0) | about 36,500 x 35,800 u | - |
| Linked components | 11-14 | 1 |
| Floor within one hop (256 u) of any drop | 48-54% | 82% |
| Floor within one hop of a real drop (over 64 u, or no floor below in the graph) | 17-22% | 82% |
| Re-jump eligible: on a run of 760 u or more, 128 u or wider, more than one hop from a real drop | 31-35% | 18% |
| Longest straight run | 3,264-4,320 u | 4,320 u |

- Most of Beauclair's drop-flagged cells are curbs and steps: median drop 28 u, 90th percentile 58-130 u. About a third
  have no lower floor in the graph (an edge of the capped graph, water or void).
- **Fall damage does not kill on solid ground.** In FFA, damage is `0.16 * delta`, with `delta = vz^2 / 10000`
  capped at 600 (`bg_pmove.c:3868-3869`, `g_active.c:962-1012`): 0.0256 HP per unit of drop, at most 96. Only falling
  out of the world kills.
- An ideal level-1 chain from 250 u/s (`d(v^2)/dt = 2 * wishspeed^2`) reaches 590 u/s in 1,024 u and 740 u/s in
  2,048 u. The longest runs would allow about 820-850 u/s, where the air turn radius (`v^2/250`) is 2,700-2,900 u. An
  upper bound: the measured worlds below peaked at 660-710 u/s.
- Best first district: the north, x -2,048..1,024, y 4,096..6,144 (most eligible cells per 1,024 u tile).

## Step 1: today's runner on w3_city

64-bit dedicated server, CTF gametype (`addrunner` refuses any other; w3_city has no flags, so
the declared goal chain is the objective), one blue runner, `bot_corner_start` at (-1728, 3456, 2534.5), a five-point
`bot_goalChain` loop through the north district of about 9,500 u straight-line, Kejim play settings (`run.py`). A first
world started at the rounded-down cell height 2533 and was refused as solid (kept as `failed-start-inside-floor`).

Every world ran with the Kejim settings' Force: the corner start reports `speed_level=3 jump_level=3`, and the runner
bought Force Speed (wishspeed 425 while it lasts, `PHYSICS.md`). Speeds below are not level-1 figures.

| Arm | DLL | Graph | Ready | Points reached | Loop time | Airborne | Mean / max speed | Server frames after start |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| installed | installed | cache, 32,768 cells, 54 ms | 13.2 s | 3 of 5, then stalled 3.5 min | - | 80% | 319 / 712 u/s | p99 4 ms (mostly the stall); 3 hitches 547-937 ms |
| control | master | cache, 32,768 cells | 13.2 s | 5 of 5 | 53.7 s | 83% | 240 / 696 u/s | p99 21 ms, max 61 ms, 15 of 2,325 (0.6%) over 25 ms |
| bigcaps | control with cells 262,144, nodes 131,072, edges 262,144, cache version 5 | built, 7.2 s, still capped | 22.3 s | 0 (server froze after `guide_overflow`) | - | - | - | - |
| bigcaps2 | bigcaps with guide arcs 2^23 and an overflow guard | built, 7.2 s, still capped | 22.2 s | 1 of 5 (in 10.1 s), then circled 5 min | - | 80% (first leg) | 301 / 659 u/s | p99 27 ms, max 330 ms, 151 of 11,993 (1.3%) over 25 ms, mostly while circling |

Memory (private bytes): about 2.4 GB peak while the BSP loads, then 1.5 GB with the capped graph, 1.67-1.77 GB with
the 8x graph. No world had a death (`play-game.log` has no kills).

**Airborne is not hopping on this map.** `movement_uptime` counts every airborne sample as strafing, which fits
Kejim's floors. Split by whether a planned edge launch started the airborne run (`hops.py`):

| Arm | Window | Hop launches | Air after a launch | Other air | Ground |
| --- | --- | --- | --- | --- | --- |
| installed (3 legs) | 24.5 s | 14 | 10.0 s (41%) | 9.2 s (38%) | 5.3 s |
| control (loop) | 53.7 s | 18 | 16.1 s (30%) | 27.8 s (52%) | 9.9 s |
| bigcaps2 (1 leg) | 10.1 s | 6 | 6.5 s (64%) | 1.5 s (15%) | 2.2 s |

In the control loop, 14.1 s of the other air is two stretches with vertical speed between -50 and +17 u/s and
speed near zero: the bot in `walk hold` with no ground under it, at (-348, 5860) for 6.1 s and (-1600, 4575) for
8.0 s, before it got free. That is the installed arm's stall (below) in a form that releases.

### What the worlds show

1. **The map loads and the runner runs, but hops for only part of the trip.** The 64-bit server loads w3_city in
   13 s and holds 1.5 GB. Planned hops cover 30-41% of the time on the capped graph (18 launches in the 53.7 s loop)
   and peak near 700 u/s with Force Speed. The rest is ground, short drops, and long holds with no ground under the
   bot. It averaged 240 u/s over the loop and reached the points at 60-170 u/s.
2. **The capped graph strands spawns.** Before the corner start, the runner at its spawn (-1868, -5268) had no path
   to the route: `no_path` every 500 ms. With 8x caps the same spawn has a 441-cell path. The flat graph's cap breaks
   FFA on this map, because bots spawn across 16 points in 11-14 disconnected pieces.
3. **8x caps join the city but are still capped.** 262,144 cells capped again (40,474 nodes, 483,814 links), over
   about 24,500 x 26,300 u. The graph is one piece: 261,918 cells in the largest component, against 11-14 pieces
   capped. On it, 27% of the floor is within one hop of a real drop and 46% is re-jump eligible
   (`summary-8x.json`). Building took 7.2 s inside a 19 s load frame.
4. **Raising the caps exposes the guide table.** `GUIDE_ARCS` is a fixed 2^20 (`bot2_graph.c:2045`). It overflowed,
   and the server stopped logging and made no progress for the remaining 5 minutes. Probable cause: `GuideArc` runs
   `GuideCompactArcs` before checking the overflow flag (`bot2_graph.c:2099-2102`), so every arc after the overflow
   costs a full compaction pass. Not verified beyond this run. bigcaps2 raised the table and returned early once it
   had overflowed; that world ran.
5. **Two stalls, one per failed arm.**
   - installed, level 38,850: after a deferred drop edge, the walk corridor refused a steep floor
     (`recover reason=floor_steep decline=corridor`). Recovery went to `hold` (`episodes=1`) and never released. The
     bot stood with no input for 3.5 minutes while a 102-cell walk path was replanned every 500 ms. The control arm
     passed the same place, but it is a different source and started on a different level (12,025 against 12,050).
     Whether master can stall permanently here is not shown by one world.
   - bigcaps2: after the first point the runner stayed within a few units of (-1360, 6770) for 5 minutes. It ran
     699 straight-hop searches (`kind=straight`), and after level 23,450 there were no more route replans.
     Not diagnosed.
6. **Hitches.** The installed arm had three 547-937 ms frames, all bot time (`[FRAME] slow ... bot_ms=`), during
   the stall. The per-client think maximum stayed at 64 ms (`[FRAMECOST]`), so the cost is outside the per-client
   think. bigcaps2's two slow frames (212 and 289 ms) logged `bot_ms=0`. Not diagnosed.

## Consequences for the design

- The design doc's step 1 kill test ("does not load or does not finish: fix that first") fired twice, on two
  different stalls. Both happen before any movement redesign matters.
- For FFA on Beauclair the graph cap is a first-order blocker. 8x caps join the city into one piece, but the guide
  table and the search cost grow with them (p99 21 to 27 ms; 0.6% to 1.3% of frames over 25 ms, one world each,
  the second mostly circling).
- "Does not strafe enough" is real here: planned hops cover 30-41% of the trip on the capped graph. The rest is lost
  to holds with no ground under the bot, slow approaches to bends and goals, and walking.

## Repeat: four starts per arm (2026-12-04)

Twelve worlds, one at a time: the same three DLLs (control = master; bigcaps2; installed), each started at
four points of the loop (`run.py --rot 0..3`, the chain rotated so each start is the previous chain point). A
watchdog stopped a world after 90 s without reaching a point. Counts from `count.py` (stuck stretch: under 100 u/s
with |vz| under 60 for 3 s or longer, gaps up to 500 ms merged); results in `repeat-counts.jsonl`, worlds `r<rot>-<arm>`.

| Arm | Finished | Loop times | Stall that ended the others |
| --- | --- | --- | --- |
| control | 2 of 4 | 52.2, 54.2 s | stood about 200 u short of (-1728, 3456) twice (one after 4 points) |
| bigcaps2 | 1 of 4 | 50.4 s | the floor_steep hold twice, a no_path hold once |
| installed | 1 of 4 | 65.2 s | the floor_steep hold twice, stood short of (-1728, 3456) once |

Three causes stop every unfinished world (8 of 12), each at a fixed place:

1. **floor_steep hold near (545, 5225)**, on the leg to (1024, 5120): 4 worlds (installed twice, bigcaps2 twice),
   plus the first installed world. The walk corridor refuses a steep floor (`recover reason=floor_steep
   decline=corridor`), recovery goes to `hold` on the ground, and it never releases while a 101-cell path is replanned
   every 500 ms (`replans=180`). The control arm passed this place in all four worlds, but bigcaps2 (master's move
   code with larger caps) held here twice, so master's move code can reach this hold.
2. **Standing short of the last point at (-1819, 3642)**, about 200 u from (-1728, 3456): 3 worlds (control twice,
   installed once). Speed 3-10 u/s on the ground; every 250 ms a `kind=straight` hop search finds no plan (24
   candidates, 15-18 `off_graph`), while the walk brakes on `floor_steep` every 200-300 ms
   (`walk brake why=floor_steep`): the same refusal as cause 1, met by the walk's brake instead of the hold.
3. **no_path hold** near (764, 5928) then (937, 5640): 1 world (bigcaps2).

Shorter airborne wedges recur at the same places in most worlds and release after 3.5-5 s: (-1600, 4544),
(-1793, 4210), (65, 5248). Each costs one loop about 4-16 s.

**Server hitches:** 8 of 12 worlds had frames of 1-10 s (the worst 10.2 s, bigcaps2), but these frames log
`bot_ms=0` or 1: the time is outside Bot2's think. Not diagnosed; the servers ran at below-normal priority on a
machine that was in use. Without the long frames, p99 was 15-26 ms across arms.

Load: ready in 12-24 s (one world 65 s); peak private memory 2.3-2.7 GB in every arm.

## Fix: the steep-floor bail (2026-12-04)

Both repeat stalls are one refusal: the walk's corridor sample meets a steep facet (`floor_steep`, normal z under
0.7) between two cells the 32-unit cell-to-cell graph linked, so every replan returns the same path and the same
refusal. The existing stuck bail (`bot_moveStuckBail`, for floor_startsolid/allsolid holds) now also takes
`floor_steep`, in the hold and in the walk's brake, behind a new `bot_moveSteepBail` (default 0): after 2 s within
16 u, walk straight at the waypoint for 400 ms when the hull's level trace is clear, and hop towards it from the
third bail. A bail now runs its 400 ms even after it carries the bot out of the 16 u radius. Also:
`GuideArc` returns at once when the guide table has already overflowed, instead of compacting on every arc.

Same four starts as the repeat (worlds `r<rot>-fix`, `r<rot>-fixbig`; `repeat2-counts.jsonl`):

| Arm | Finished | Loop times | Note |
| --- | --- | --- | --- |
| control (repeat, for reference) | 2 of 4 | 52.2, 54.2 s | |
| fix (master caps, bail on) | **4 of 4** | 54.3, 61.3, 63.3, 65.7 s | bails at both places, 4 episodes; each freed the bot on the third bail (the hop) |
| fixbig (fix, 8x caps, guide arcs 2^23) | 1 of 4 | 97.2 s | 3 worlds ended in `no_path` holds elsewhere on the larger graph; one bail episode at (560, 5234) freed the bot |

- Each bail episode costs about 3.5 s (2 s wait, then 3 bails 400 ms apart); the first two walk bails did not move
  the bot (hull trace blocked), the hop did. The loops with bails took 61-66 s against 52-54 s without.
- Frames: fix p99 18-21 ms, worst 50-163 ms; fixbig p99 8-32 ms, worst 88-183 ms. The 1-10 s frames of the repeat
  did not recur in any of these 8 worlds (both batches ran on the same machine; that supports machine load as their
  cause but does not prove it).
- **Overflow guard** (world `r0-guard`: 8x caps, stock 2^20 guide arcs, guard): the table overflowed four times and
  the server ran on, worst frame 78 ms (the unguarded bigcaps world froze). Without guidance the runner wandered
  about 11,000 u off the route and reached 1 point, so 8x caps also need the larger table.
- **Kejim** (world `kejim-steep-on`: the Kejim bot game, 7 bots, bail on, 6 minutes): no
  `floor_steep` refusal occurred, so the new bail never ran; the 15 bails were the existing floor_startsolid ones.
  The walk-brake hook was then limited to `floor_steep`, so with the cvar on, Kejim's behaviour is unchanged where
  it has no steep refusal. One game is not a fall study.
- Final source (gated, brake hook limited to `floor_steep`, `floor_nonworld` not included): confirmation worlds
  `r1-final` finished in 51.8 s with no bail, leg for leg as `r1-control`; `r3-final` bailed once at (-1812, 3632),
  where `r3-control` stalled for good, and finished in 56.0 s.

## Graph reach: the walk-stall release and capped caches (2026-12-04)

The three fixbig failures logged `no_path` holds, but a traced rerun (`r1-fixbig-trace`, `bot_moveWalkTrace 1`)
shows the cause: the runner stood in a dip 11 u below the path cell it steered at, near (-1715, 7112). The progress
index flipped between cells 22 and 23 and the steering target sat under its feet, with `walk hold` events on and
off, for the rest of the world. It is the same class as the steep stall: the 32-unit graph and the ported mesh's
collision disagree.

- **`bot_moveWalkStall`** (default 0): a grounded walk within 24 u for 2.5 s, away from the
  objective, not braking, with no edge takeoff in the next three path cells, hops towards the path cell two beyond
  its progress, once a second; from the third hop it also asks for a replan.
- **Capped caches**: a cache capped below every cap of the running build is refused
  (`capped_smaller`) and rebuilt. A raised cap then reaches w3_city without bumping `GRAPH_VERSION`, which would
  also discard Kejim's prepared seed (version 4, 94,711 edges).

| Arm (8x caps, guide arcs 2^23) | Finished | Loop times |
| --- | --- | --- |
| fixbig (steep bail only) | 1 of 4 | 97.2 s |
| stallbig (steep bail + walk stall) | **4 of 4** | 55.4, 61.1, 61.3, 68.1 s |
| reachbig (stallbig, cache version 4, capped-cache rule; start 3 only) | 1 of 1 | 90.9 s |

- The walk-stall release fired 6 times in the 4 stallbig worlds; its aim (the path cell two beyond) can be a path
  vertex about 2,000 u away on this graph, which sets a direction only.
- stallbig frames: p99 22-30 ms, worst 205-297 ms, 0.9-1.5% over 25 ms; ready in 28-50 s (the graph built at each
  load, 7 s, in worlds with fresh homes); peak private memory 2.4-2.7 GB, as before.
- reachbig: the installed capped cache was refused as `capped_smaller`, the 262,144-cell graph was built and saved to
  the second slot (`w3_city_1346865825.rebuilt.txt`).
- **Kejim** (`kejim-stall-on`: Kejim bot game, both releases on, 6 minutes): the walk-stall release fired once,
  on a bot standing still at (308, -715); a knock moved it 0.8 s later and no fall followed. Falls were 6 of 60
  kills, against 9 of 62 in `kejim-steep-on`. One game each; not a fall study.

Not fixed here: the 3.5-5 s airborne wedges at (-1600, 4544), (-1793, 4210), (65, 5248); the 1-10 s frames of the
repeat. The caps are still 32,768 cells in source: raising them is a memory decision for every map.

**What 8x caps cost on Kejim** (`kejim-mem-reach` / `kejim-mem-reachbig`: the Kejim bot game, 90 s, the same
source with today's and 8x caps, cache version 4): the prepared seed loaded under both (same graph identity,
`cached=1`); the server's peak private memory rose from 336 to 606 MB, and ready time from 14.8 to 26.8 s (one launch
each; not separated from launch variance).

## Graph storage sized per map (2026-12-04)

The graph is sized per map rather than the fixed caps raised. The 84 per-cell and per-node
arrays are allocated per map: a cache loads into arrays of its own counts; a build runs at the map's limit
(`bot_graphMaxCells`, 262,144 unless set; nodes half) and is copied into arrays of the counts it reached. Edges keep
the fixed 131,072. The guide arc table starts at 2^20 and doubles up to 2^23.

A review of the change found two defects, both fixed before the commit: nothing freed the
arrays at game shutdown, and the module unloads at every map change (measured: the unfixed build grew 11 MB per
Kejim reload, 292 to 325 MB over three reloads; fixed, 292-293 MB); and a `move_graph rebuild` during a guide table
spread over frames could write past the shrunk heap. Also fixed: repeated compaction of a nearly full guide table,
and `Graph_Nearest` reading unallocated arrays when no map was prepared (`bot_enable 0`).

| World | Result |
| --- | --- |
| `kejim-mem-permap` (Kejim bot game, 90 s) | seed loaded, same graph identity; arrays 10.7 MB; server 326 MB (336 MB at today's caps, 606 MB at fixed 8x caps) |
| `reload-permap2` (Kejim, three reloads) | 292, 293, 292, 293 MB after each load |
| `r0..r3-permap` (w3_city, both releases on) | 4 of 4 finished (55.3, 55.9, 66.5, 92.1 s); capped cache refused, 262,144 cells built (147 MB of arrays, 145 MB after the fit) |
| `r0-permap2`, `r3-permap2` (after the review fixes) | r3 finished (77.7 s); r0 stopped after 4 points, 60 u from the last point, on a steep facet the bot cannot stand on (pmove reports no ground), inside the 64 u where both releases stand down |

- w3_city fills the 262,144-cell limit again (capped), now as one piece over most of the city.
- Ready times on w3_city were 34-84 s in these worlds, which built the graph at every load (fresh homes); an
  installed game saves the rebuilt graph to the second cache slot and loads it after.
- Frames on w3_city: p99 19-57 ms, worst 117-2,045 ms (one 2 s frame in `r2-permap`, not diagnosed).
- The r0-permap2 stop is at the test loop's own start point, (-1728, 3456), where the earlier stalls also
  clustered; it is left open rather than tuning the releases to the fixture.
