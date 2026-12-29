# Strafing in fights, and energizing the carrier (2026-12-24)

Clip yuffie_22 (base defender): strafing while it shoots, and energizing the carrier. She stood 2.3 s and 1.6 s trading shots, dying in the second,
and with 23 Force stood 300-660 u from her carrier, who had none; energize costs 25 and she kept 25 more in reserve.

- `bot_defenderFightMove 1` (default 0): with an enemy in sight within 1200 u the base defender on its post or block, and the camper in a fight, go from side to
  side as the chaser does around its stand (`StandGoal`, now around any point: floor all the way, clear of mines, across the line to the enemy). The aim
  follows the enemy between shots, as it did standing.
- `bot_defenderEnergizeFc 1` (default 0): a carrier under 50 Force is energized for the bare 25, no reserve kept. A guarding base defender whose flag is away
  goes to within 400 u of that carrier when it is within 1200 u (job `to_carrier`).

| 4 matches of 8 min | base standing in fights | camper | base deaths | base kills | base shots | damage by base | energizes for a carrier from under 50 Force |
|---|---|---|---|---|---|---|---|
| iy, iz (without) | 25%, 26% | 21%, 19% | 105, 114 | 90, 90 | 798, 793 | -, 21.3k | under 3 in iz |
| ja (with; aim let go between shots) | 4% | 9% | 85 | 64 | 683 | 17.5k | 29 |
| jb (with) | 3% | 9% | 106 | 70 | 703 | 18.3k | 21 |

The strafing costs: about a tenth of the shots and a fifth of the kills, with the damage per shot the same (26 and 27), and it saves no lives that one set
shows. Carrier's damage taken, falls (29, 36; without 26-41) and attackers' deaths (203, 210; without 209-230) are in the old
range. Kept as a choice of style, not for a gain.
