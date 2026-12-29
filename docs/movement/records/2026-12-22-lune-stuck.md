# Lune stuck: the ramp, the takeoff, the pit flag, the second gun (2026-12-22)

The chase5 clip showed: no jump when leaving the rocket at 0:08, stuck at 0:22, other standing still, and at 0:54 going for the
rocket with the golan in hand and enemies near. Causes from the tick log; every cvar defaults to off.

- **0:08.** The graph had the hop from the rocket ammo up to the launcher platform, not the one back, so the way out was the side
  ramp, where the straight stretches are too short for the hop search. `seedjump2` adds the hop down on both sides (six type 4
  edges). Leaving the launcher, 700 u away after about 1.7 s in most cases, 2.6 s before.
- **0:22, 8.7 s.** Going for the dropped flag, the route's first hop needs 412-468 u/s at its takeoff. She was beside it, too slow, so the
  edge was "stale", the route was searched again and gave the same hop or its neighbour. `bot_moveStaleAvoid 5000`: a strafe edge
  stale twice within 3 s and 200 u is left out for 5 s.
- **0:51, 3 s.** The flag was falling into a pit. In the air it is on no graph cell, so there was no route and she stood.
  `bot_chaserDropLand 1` follows its fall: she goes to where it lands, and leaves it when that is no floor. (First version
  never applied: it tested a ground entity dropped items do not set.)
- **0:54.** `bot_chaserGunsFight 1`: with a stocked gun, no trip for a second one while an enemy is in sight within 1,000 u, nor for 2 s after,
  unless the item is within 300 u.
- **Standing over the intercept** (seen in the check, 3.5 s). The point was 440 u straight below and 12 s away by route.
  `bot_chaserInterceptPath 1`: the point must also be reached in time by the chaser's own route.

Check, 2-minute worlds (`p2` to `p5`, against `l2`, `p4-0`): both pit flags met (`p5-2`, `p5-3`) were skipped; the old setting stood 3 s at
one (`p4-0`). Stale loops of 2.5-2.8 s in the old worlds, 0.8 s at most in `p2`.
**Chaser falls: 8 in 11 worlds with these on, 2 in 8 without.** The causes differ (rocket hits, bumps, mid-chain hops), none on the new hop,
and the samples are small, so this is open, not cleared.
Still there: slow or stopped walking in other roles, for example the base defender 5 s by its stand (`p3-3` 63 s).
