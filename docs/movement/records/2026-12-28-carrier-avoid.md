# Flag carriers steering round enemies on the way home (2026-12-28)

Nothing planned the way home round the enemy. Built, tried, and left **off**
(`bot_carrierAvoid 0`): it changed routes but carriers met and lost to enemies as often.

## What it does when on

- An enemy ahead that the carrier has seen in the last 5 s or could hear (700 u), within 1,800 u, makes nearby steps on its
  own level dearer (`Graph_DangerSet`, `bot2_graph.h`). `bot_carrierAvoid` is how many times their own time they cost more.
- The set of enemies is held for a second at a time. The route in hand is planned again only when it became 500 ms dearer,
  at most every 1.5 s (`DangerSync`, `bot2_move.c`).
- The way out of the enemy base leaves out exits whose way home is over 2 s dearer than the best (`Graph_ExitVia`).

## Kejim, friendly fire on, 4 x 10 minutes an arm, one build

| | off | 1 | 4 |
|---|---|---|---|
| carries through mid | 124 | 111 | 114 |
| met an enemy ahead, same level within 700 u | 93 | 79 | 77 |
| of those, never got within 900 u of home | 55 | 36 | 38 |
| seconds near an enemy ahead, a carry | 1.27 | 1.28 | 1.02 |
| captures | 29 | 28 | 26 |
| new plans asked for / danger at least halved | - | 309 / 43 | 342 / 91 |

The off arm was the worst of three such runs: the two builds before it met 71 of 112 (lost 30) and 69 of 112 (lost 32).
Against all three, meeting an enemy ahead (69% of carries; 71% at 1, 68% at 4) and losing then (50%; 46%, 49%) did not move.
No crash; the searches took 0.7 to 1.0 ms with a danger set, 6 at most.

## Why

- With the ways home printed at each ask (`bot_carrierAvoidCheck 1`, 12 minutes, 73 asks): a way with under half the danger
  existed for 38, within 2 s more for 4, within 4 s for 11. Once in a lane, the other level is usually far away.
- Mid-map, half the asks came with the enemy already within about 1,000 u.
- Where the plan did cut the danger by half, the carrier was dead within 10 s in 31 of 54, and in 63 of 121 where it did not.
  Most of those met ahead are chasers, who move to cut the carrier off; that they follow the detour is a guess, not measured.
