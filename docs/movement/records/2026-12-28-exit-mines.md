# The base mines the ramp, not the stand, while its carrier waits (2026-12-28)

A clip showed the blue runner bring the flag home, wait for its own flag, and die in its base defender's mines. The waiting
spot was picked first and the mines laid round it afterwards; mines are not avoided when the goal lies inside them.
The base should not mine the stand then, but the middle top ramp, so enemies have to deal with the mine and the carrier
keeps the two side ramps; and bots should react as soon as a mine is placed or heard.

## Changes

- `bot_defenderMineWait` (default 1): while a teammate carries the enemy flag and the own flag is out, the base lays on
  `bot_defenderMineExit` points instead of the stand (`MineOn`, `bot2_defender.c`); with no points it lays none. Not with a known
  enemy within 800 u of the ramp spot. Team chat says "Placing mines on the ramp".
- Kejim's points (`tools/fixtures/bot2/kejim.cfg`): top and bottom of the middle ramp, (2464, 4800) and (2464, 4530) blue, mirrored
  for red. The ramp is 192 u wide and a mine goes off at 128, so one covers its width; the stand is outside the blast.
  Of the enemies who came within 600 u of a stand in 80 minutes, about half came up this ramp.
- A waiting carrier picks another spot at once when its team's mines cover the one it has (`CARRIER_MINED`).
- `bot_foeMines` (default 1): every bot knows the enemy mines it has seen (1,400 u) or heard being put down (900 u) and plans round
  them, until now only chasers did. A flag inside the mines is still gone for.
- Bots keep clear of the nearest mined place; with two mined places it was the first in the entity list.

## Kejim, friendly fire on, 4 x 10 minutes

| | be-ff89 | off arm of the avoidance test | this |
|---|---|---|---|
| mines on the stand / ramp | 186 / 0 | 155 / 0 | 95 / 36 |
| damage to teammates from mines | 734 | 726 | 219 |
| teammates killed by them | 2 | 1 | 0 |
| damage to enemies from mines | 5,182 | 3,287 | 2,422 |
| enemies killed by them | 16 | 11 | 10 |
| waits at home / died waiting | 80 / 32 | 78 / 30 | 76 / 30 |
| captures | 34 | 29 | 33 |

12 hits came from the ramp mines; 8 times an enemy was on a mined spot of the ramp. Waiting carriers still die as often: enemies
kill them, not mines. No crash.

Other maps have no ramp points yet, so their base lays no mines while its carrier waits.
