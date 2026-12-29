# Chaser: late shots, the wall, the last rockets (2026-12-22)

Four moments from a one-minute clip of the red chaser on Kejim. All four fixes are behind cvars that default to 0.

## What the tick log showed

| Clip | Seen | Cause |
|---|---|---|
| 0:12 | first rocket at 0:13.3, the enemy in view since 0:06.7 | The 800 ms engage wait ran once. The splash rule held until 0:11.7 (500-1,400 u away). Then the aim started over twice, from the movement's asked view and not the shown one: 60 degrees off at 0:11.5, 154 at 0:12.8. At a 300 ms lag each restart costs 0.7-1 s. |
| 0:21 | stands at the stand with one rocket | `pursue` sets `chasing`, and a chase fetches ammunition only with no gun stocked; the golan was. A box lay 370 u away, never taken. |
| 0:34 | no shot at a carrier with 28 health beside a wall | The lead went straight on through the wall the carrier was running into, so the shot counted as blocked for 0.4 s. |
| 0:36 | leaves the carrier 200 u away | Below three shots a gun counts as empty. With two rockets left it took the pistol and ran for a launcher. |

## The cvars

- **`bot_aimFromView 1`** (with `bot_viewHuman 1`): an aim reset starts from where the bot looks; the look stays on the
  target when the movement takes the view for under 250 ms; the aim's lag is 120 ms, as the flag carrier's is.
- **`bot_aimWalls 1`**: a predicted target stops at a wall or slides along it (every shooter using the aim kernel's
  lead). When a wall is in the way of the aim point but its burst would reach the target (within 0.6 of the splash
  radius of its middle, nothing between), the wall is the aim point. `bot_aimGate 2` is as it was, but counts no
  travel past the wall.
- **`bot_defenderLastShots 1`**: a gun with one or two shots left counts as a gun while an enemy is in sight within
  1,000 u, or was up to 2 s ago. All defender roles.
- **`bot_chaserTopUp D`** (1500 used): a chaser with a launcher, fewer than three rockets and no enemy in sight fetches
  rockets from up to D, also from the wait at its stand (job `rearm_rockets`).

## Check

Four two-minute 4v4 worlds each, `pn` before and `qa` with the four on:

| | before | after |
|---|---|---|
| chaser shots a world | 21, 26, 21, 23 | 33, 39, 36, 41 |
| first shot after the engage wait, median ms | 2752, 1672, 1876, 2092 | 712, 832, 1384, 1960 |
| chaser time spent still aiming | 1.6-4.5% | 0.5-0.8% |
| damage dealt, all bots | 1718, 2186, 2155, 1680 | 2251, 2525, 1795, 2245 |
| falls | 8, 6, 7, 8 | 12, 5, 3, 8 |
| prepared searches used | mean 353 | 365, 334, 329, 344 |

The worlds differ a lot from run to run, so the damage is a direction, not a figure. `rearm_rockets` did not come up in
the four; a throwaway build that counts any number of rockets as low went from the stand to the box and back to the
pursuit in 1 s (world `qb-2`, 51.87-52.83).
