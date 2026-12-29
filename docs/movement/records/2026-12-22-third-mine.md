# A third trip mine by the flagstand (2026-12-22)

Does a third mine near the flag stand help or hurt? The October test ([record](2026-10-01-golan-refit-mines-jitter.md)) compared
two floor mines with those
two plus one on top of the pedestal; its scoring script was not kept, so `mines_score.py` is rebuilt from the table.

Setup: 16 Kejim 4v4 bot matches of 10 game minutes, all this month's Bot2 settings on, `bot_defenderMines 3` for both.
One side has three spots, the other two, swapped every other match. Third spot, on the floor by the stand, about 100 u from
each of the others: red (190, -1055), blue (2426, 5207). Run with `kejim.py --rate 4`: `sv_fps 500` with `timescale 4` keeps the
125-tick server's 8 ms step (`botplayrate` forces 25 ms); four at once reached about twice real time.

Per side a match (standard deviation), 16 sides each:

| | 2 mines | 3 mines | difference in standard errors |
|---|---|---|---|
| mines laid | 7.8 (3.7) | 11.8 (3.1) | +3.3 |
| mine hits on enemies | 6.3 (4.4) | 7.3 (1.7) | +0.9 |
| mine damage taken by enemies | 180 (143) | 185 (47) | +0.1 |
| mine kills | 0.62 (0.8) | 0.19 (0.4) | -1.9 |
| base defender's deaths to its own mines | 0.25 (0.4) | 0.12 (0.5) | -0.7 |
| damage to itself | 46 (38) | 49 (40) | +0.2 |
| flag taken by the enemy | 25.8 (3.1) | 25.6 (2.1) | -0.1 |
| captures by the enemy | 3.9 (2.0) | 3.6 (1.7) | -0.6 |
| kills by the side | 48.1 (6.5) | 49.9 (6.6) | +0.8 |

The first take came at 12.4 s against 12.7 s (standard error 0.4 each).

Neither helps nor hurts by a measurable amount. Half again as many mines are laid, but only about one more hits. A hit does 45 to
48 raw damage, so a healthy runner survives it, and only about one take in seven has a mine hit just before it. Three were chosen.
October's runner died to mines ten times as often (6.3 a world), in a different setup (one runner, 40 tick).
