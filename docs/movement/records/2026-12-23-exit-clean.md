# Carriers that turn back into the enemy base, and exact aim for one bot (2026-12-23)

## `bot_carrierExitClean`

In a clip, at 0:25, the enemy runner stays a long time in the enemy base.

Judy took the flag at 0:19.9 with 47 Force and no Speed left to buy, and `bot_carrierExitVary` picked a random way out, the ledge
north of the red stand (256, -480). She was there at 0:23.5, backing at 188 u/s for part of it to shoot the base defender. The route
home from there was 77 cells and 20.4 s, first back through the base and out by the other side. She walked past the stand again
without Speed or Force and died there at 0:30.

In 8 matches without this fix (ha, hb) 81 of 291 carriers that reached their way out came back at least 250 u nearer to the
stand within 14 s (`exitback.py`). Two causes:
- the way out has no way on: its route home comes back through the base;
- the jump on needs Speed. From the ledges north of the stands the route home was 11.5-14.8 s for carriers with more than about 2 s of
  Speed left and 17-21 s, back through the base, for nearly all with less. The table the ways out are priced with knows no speed.

`bot_carrierExitClean U` (default 0; 150 used) leaves out a way whose route home comes back U nearer to where the flag was taken: first
by the table, then the picked one by the planner with the Speed the carrier will have there (what is left, or a new one if it has 50
Force). One that fails gives way to the next, up to 3; with none it goes straight home.

| | reached their way out | went back in |
|---|---|---|
| off (ha, hb: 8 matches) | 291 | 81 (28%) |
| the table only (hc: 4) | 131 | 17 (13%) |
| both (hd: 4) | 127 | 7 (6%) |

Cost: the searches took 11 ms on average and 35 ms at most, once a carry, with four matches at four times real time on the machine. A
tick is 8 ms, so this can cost a short hitch at a grab; not measured in a single match at normal speed. Captures were not compared.

## `bot_<role>AimExact`

To see a role play without the built-in miss: `bot_chaserAimExact 1` (default 0; also
`bot_chaser2AimExact`, `bot_defenderAimExact` and so on, one bot each): no error, lag, turn cap or 100 ms old target in that bot's aim, and
the human view fires only within 1.5 degrees, on the point itself. The 0.8 s wait before the first shot, the pace and the splash
rules stay. A target can still turn while the shot flies.

The red chaser's shots from 200 u or more that hurt an enemy (`chasehits.py`), 4 matches each:

| | golan | golan alt | repeater alt | rocket | all | kills a match |
|---|---|---|---|---|---|---|
| built-in miss | 22 of 60 | 3 of 12 | 17 of 25 | 28 of 46 | 49% | 4-15, mean 9.8 |
| exact | 52 of 61 | 12 of 20 | 26 of 31 | 38 of 43 | 83% | 6-14, mean 11.8 |
