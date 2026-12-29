# Bots held up on other maps (2026-12-26)

Follows [2026-12-26-auto-spots.md](2026-12-26-auto-spots.md): with spots by formula, what held the bots up on other maps was movement. Five causes:

1. **Doors.** Korriban's flag rooms are shut by sliding doors, a wall to the route graph and to the walk's look-ahead. `bot_moveMapWays` (default 0,
   1 in play): an upright `func_door` that opens for whoever walks up (no targetname, health, lock, toggle or use key) is open to both. The graph
   built this way has its own cache name (`_doors`); a map without such doors keeps its cache.
2. **Jump pads in rooms no seed's fill came to** (same setting). Korriban's 8 were refused with `no_cell`, so the only way out of the pit at each base was a
   312 u wall climb. A pad without a cell is a seed now: 7,406 more cells, all 8 pads, flag to flag 16,169 instead of 19,902. This only
   changes a graph when it is built; a cache made before stays as it was.
3. **A floor above or below the goal counted as there** (`bot_moveUnstick`). The walk brakes by flat distance to the goal: right under Talay's flag stand it
   asked for 27 u/s with 17 cells of route left, up to 113 s. A goal over 64 u above or below is not near.
4. **ctf4's trip mines** lie 2,286 u from each flag; the base fetched nothing over 1,500 from its stand. With `bot_autoSpots`, on a map with no trip mines
   that near, the nearest pad counts up to 2,600.
5. **ctf4's rocket launchers** lie on platforms halfway down a shaft, 290 u under the upper floor. Weapons without a cell are seeds too (as 2), a drop
   that lands at the objective is admitted as other hops there were (`bot_moveArriveHop`), and an item with no way to it is left for 20 s
   instead of priced by its distance (`bot_itemErrands`, log `REARM_NO_WAY`). Before, in 5 minutes: 8 trips given up, none taken; after, in 10: 1 given
   up, 20 taken.

Per 20 minutes, one match a map (before: 10 minutes; after: 5 minutes):

| Map | standing still, s, before | after | captures, before | after | mines laid a 10 minutes, before | after |
| --- | --- | --- | --- | --- | --- | --- |
| ctf4 | 790 | 565 | 6 | 16 | 0 | 38 |
| Dantooine v3 | 139 | 23 | 18 | 12 | 12 | 24 |
| Talay | 848 | 36 | 20 | 16 | 36 | 34 |
| Korriban | 2,266 | 381 | 0 | 4 | 0 | 0 |

Korriban, share of bot time in the two pits: 35% with the doors alone, 15% with the pads; one stay in ten over 28 s, then over 4.8 s.
Kejim (four 10-minute matches against `merge32b`): kills 226.5 against 234, captures 15 against 15, standing 4.9 s against 7.3 s, nothing past chance.

Tried and taken out: switching Speed off to save Force for that climb, and stepping back for a run-up. The climb almost never works from standing
(3 of 3,747 searches), whatever the Force, and with the run-up bots paced in the pit instead of standing in it: 35% of the time as before.

The table is from before fix 5. With it ctf4 stands 537 s per 20 minutes (two 5-minute matches): the waits at the guns are gone, most of the rest is
lift rides, and now and then a runner or camper is refused by the corridor check for 17 to 25 s (open). Kejim after fix 5: kills 229.5, captures 14.5,
standing 7.0 s.

## ctf4: wall runs and elevators (same day)

The route map had both already: 88 wall runs (384 u, lower to upper floor; 280 u to a ledge) and 112 ride links on 6 lifts. The four 626 u shafts are
ride only: one wall run reaches 462 u. What kept bots from using them:

1. **A wall run needs the saber out** (Pmove: saber or bare hands). Every climb was a runner's; with a gun in hand all 66 timings failed at each of a
   wall's 12 links (0.7 s of 22 ms searches), then the bot took the lift. `Move_ClimbCommand` draws the saber 400 u before the wall and keeps it, and
   the climb's own keys and view, to the top (`bot_moveMapWays`).
2. **Lift calls that want a view** (trigger flag FACING, ctf4's four upper ones): the bot stood in the call looking elsewhere, up to 41 s. It turns there
   now (`Bot2_MoverCallYaw`). It also crept to a stop short of a lift's boarding point, below the speed friction allows.
3. **Stands on the way** (`bot_moveUnstick`): the steep lip of a low step or a ramp's bevelled side refused (27 s with the flag, once 442 s): on to the
   route's next square; a landing's last stage that never ended before a wall (76 s): released; a run-up pushing into a wall (18 s): given up after 0.6 s.

| ctf4 | before (`guns43`, 2 x 5 min) | after (`climb50`, 4 x 10 min) |
| --- | --- | --- |
| wall runs up a 10 minutes, all / not by runners | 37 / 0 | 96 / 61 |
| climb searches that found nothing, a 10 minutes | 1,040 | 16 |
| lift rides up the 384 u shafts a 10 minutes | 42 | 0 |
| lift rides missed for no call or no start | 9 in 10 min | 0 in 40 min |
| standing still, s a 20 minutes | 537 | 225 |
| path refused, s a 20 minutes | 154 | 35 |
| kills / captures a 20 minutes | 130 / 14 | 159 / 10 |

Captures: 7 against 20 in all, not past chance. Falls by a bot's own move 2 before, 2.5 to 6.5 after (runs of the last builds): not settled.
Kejim (`kejim49`, before the FACING change, which it has no call for): kills 233, captures 16, standing 9.5 s; as before.
Open: an item with no way to it from where the bot stands (`no_path`, up to 18 s, base going for trip mines).

## ctf4 and Dantooine: stands and falls (same day)

Dantooine (`ctf_dantooine_v3`) already played well: 110 to 130 wall runs a match by every role, 5 s standing still per 20 minutes. What was left on
the two maps, all under `bot_moveUnstick` unless named:

1. **A run-up resumed from the wrong place** (most of ctf4's own falls). A jump was planned, a hit or another job steered for 1 to 3 s, then the old
   run-up went on from wherever the bot was, off an edge. More than 64 u off its line, behind it or 500 ms late it is dropped and planned again
   (`runup_stale`).
2. **A drop aimed past its goal.** Landings were taken at run speed, 400 to 500 u out, and all refused as `no_path`: a chaser stood 30 s on the deck
   above its own dropped flag. A drop now lands no farther out than the route goes on that line, plus 24 u (`DropRouteOut`). Failed drop searches in
   two matches: 367 and 146, then 89 and 81.
3. **A drop onto the foot of a wall run** was refused as `no_onward`, the walk stopping there. Stopping where the route's next edge takes off counts as
   arriving (`ArriveEdgeFrame`): a carrier stood 8 s on a ledge.
4. **The edge of a ramp**, refused as `floor_steep` or `floor_missing`: on to the route's next square. Up to 48 s on ctf4 and 37 s on Dantooine; the
   first tries walked only to a square within 64 u and the next one across a corner is 72 to 89 u off, so they did nothing. The nearer one then.
   `held_still` in the log says once a second what a held bot is held by.
5. **A chaser under a carrier it can't see** stood 13 to 25 s below ctf4's stand: that goal ends once it is there (`TailGoal`, `Bot2_KeepMoving`).
6. **An item with no way to it** is dropped as an errand at once (`RearmPlan`): a base stood 18 s.
7. **A base chasing a thief it can't see** (`CHASE_STOOD_MS`, `Bot2_KeepMoving`): the last sighting was in the air over a drop, and it stood 8 s under
   that point, or 15 s with no way to it. The chase ends after 0.7 s of that.
8. **Braking in the air into the pit** (`CoastLands`). A jump that took a gun was judged as flying on over the pit behind it; with no route yet the live
   bot held the brake and dropped short. With no route it flies on if that ends on floor of the graph.

`tools/bot_match.py` counts a fall after a touch with another player in the air as a bump, not as the bot's own.

Four 10-minute matches each, per 20 minutes; no crash or error in any. Falls: by a bot's own move.

| run | captures | kills | falls | standing, s | path refused, s | flag dropped, s |
| --- | --- | --- | --- | --- | --- | --- |
| ctf4 before (`climb50`) | 10 | 159 | 5.5 | 225 | 35 | 49 |
| ctf4 with 1 to 6 (`ctf57`) | 12 | 165 | 1.5 | 195 | 6 | 43 |
| ctf4 with all (`base198-ctf4`) | 8 | 165.5 | 0.5 | 234 | 7 | 65 |
| Dantooine before (`dant50`) | 16 | 257 | 1.5 | 5 | 9 | 119 |
| Dantooine with all (`dant58`) | 17.5 | 235 | 3 | 26 | 7 | 86 |
| Kejim before (`kejim49`) | 16 | 233 | 3 | 10 | 4 | 81 |
| Kejim with all (`kejim58`) | 10 | 246.5 | 1.5 | 4 | 1 | 35 |
| Kejim with all, again (`kejim58b`) | 15.5 | 235 | 2 | 11.5 | 4.5 | 30.5 |

Nothing here is past chance except single stands that are gone. ctf4's standing is mostly lift waits; Dantooine's
is flag carriers hiding at low health (5 to 11 s) and chasers in ambush. Dantooine's falls did not go down: 0 to 6 per 20 minutes in every build, mostly
in jumps along the pit; in two looked at, the goal changed in the air. A flag dropped in its pit lies 30 s, out of anyone's reach: the map's own.
Open: a bot pressed keys for 5 s at a flag on ctf4 (335,2266,88), once.
