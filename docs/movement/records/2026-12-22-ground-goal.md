# Chasing a carrier in mid-jump: `bot_defenderGroundGoal` (2026-12-22)

In a base defender clip Wesker stopped dead several times while chasing the flag carrier (0:16 to 0:26). A chase goes to where
the carrier was seen; when that was in the air there is no floor cell within the planner's 64 u, so there was no route
(`plan_none ... to=-1`) and the bot stood until the goal moved. In four 10-minute Kejim 4v4 worlds the base defenders stood
still (under 40 u/s) for 17% of their chase time; at least 60% of that was with no route to a goal over 80 u away.

`bot_defenderGroundGoal 1` (default 0): such a goal becomes the floor under it when that is at most 200 u down; over a pit, the last
goal that had a floor; once there, the nearest floor about that height; else the pit's floor.

Two 4-minute worlds each with the tick log (gh), plus two each without it (gg), all else equal:

| | off | on |
|---|---|---|
| base defender standing still while chasing (gh) | 11.5% | 4.4% |
| defender goals with no route (gg + gh) | 113 | 0 |
| defender falls (gg + gh) | 5 | 3 |

The chasers' remaining stops are at the enemy stand, where they wait for the carrier by design.
