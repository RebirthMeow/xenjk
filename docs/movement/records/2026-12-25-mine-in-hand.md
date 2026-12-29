# The base defender kept an empty trip mine in hand (2026-12-25)

In a clip Yuffie places her mines at 0:40, then still holds trip mines until she picks up rocket ammo,
though she already had three rockets.

Cause: `Engage` returned early on a moving defender whose command held the trip mine, meant for "it is laying mines". The
command starts each frame with the weapon in hand, so any move (rearm, block, guard) with a mine in hand counted as laying:
no gun was chosen and no shot was fired. An empty weapon left in the command also restarts the 500 ms out-of-ammo wait. It
ended when the defender started to chase (chasing is not guard movement), not with the ammo pickup.

`bot_defenderMineAway 1` (default 0): the early return only while the job is laying mines.

Four 8-minute 4v4 matches each, same settings (`jb-m1..4` without, `jc-m1..4` with), both base defenders:

| | without | with |
| --- | ---: | ---: |
| mine in hand, not laying | 221 s | 28 s |
| of it with no mines left | 129 s | 15 s |
| of it with an enemy in sight within 1000 u | 121 s | 3 s |
| kills by the base defenders | 70 | 96 |
| their deaths | 106 | 101 |
| captures, both teams | 76 | 75 |
| mines laid | 62 | 72 |

What is left is the time a weapon switch takes; no hold lasted over a second. Kills vary between runs, so take the direction,
not the size.
