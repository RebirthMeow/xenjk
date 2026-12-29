# Aim closer to people's, 2026-12-28

Is the bots' aim too strong? It is compared with people's here, and made weaker.

## What was measured

Share of shots that hurt an enemy, by the distance to the enemy shot at. People: 120 demos (2026-09-28-human-aim-study.md).
Bots: Kejim, friendly fire on, four 10-minute matches a run, 3 s from shot to hit.

| | under 300 | 300-600 | 600-1000 | over 1000 |
|---|---|---|---|---|
| Repeater alt, people | 77 | 55 | 42 | 37 |
| before (80 min) | 85 | 73 | 51 | 39 |
| wobble 0.8 | 86 | 71 | 47 | 38 |
| wobble 0.8, misjudge 1.2, no levelling off | 82 | 46 | 14 | 45 |
| **wobble 0.8, misjudge 0.8** | 80 | 56 | 37 | 34 |
| Rocket, people | 79 | 53 | 38 | 37 |
| before | 77 | 65 | few shots | few shots |
| **wobble 0.8, misjudge 0.8** | 68 | 52 | few shots | few shots |
| Golan primary, people | 42 | 34 | 15 | 16 |
| before | 60 | 49 | 32 | 29 |
| **wobble 0.8, misjudge 0.8** | 60 | 41 | 14 | 23 |

A run has 370 to 660 repeater alt shots in each near band, 60 to 130 in each far one; far cells move by 10 points or more from
run to run. Bots fire about 20 rockets past 600 units in 40 minutes, since bot_aimRocketMs holds the ones that fly longer than 600 ms.
A first count took the enemy nearest the view for the target and gave long rockets 60 to 70 percent of many more shots: wrong,
since a rocket at the floor points away from its target.

## What changed

- bot_aimErrorScale 0.5 to 0.8. It moves the golan; splash covers small misses, so rocket and repeater alt barely moved.
- bot_aimMisjudge (Bot2_AimMisjudge, default 0, 0.8 in the Kejim setup): the target's velocity is taken wrong by 0.8 times its speed
  (at least 250) on each axis, one standard deviation, for the rocket and the repeater's alt fire only. None within 200 units, all
  from 400, and no wider a miss past 500. The guess drifts over a second, so the view does not jump. The choice of gun, the
  hold until a shot is likely and the rocket's reach still use the true run; every check on the shot itself uses the guess.
- Air rockets, bot_<role>AimExact and shots within bot_aimDirectRange (200) are as exact as before.

## Matches

No crash. Kills a 20 minutes 232 (before 220 to 236), own damage 5,833 in 40 minutes (5,200 to 6,640), damage to teammates 1,164
(927 to 1,000). Captures a 20 minutes 12.0; the four runs before had 16.5, 17.0, 14.5 and 14.0, and the three with weaker aim
12.0, 11.5 and 12.0. The matches overlap (8 to 14 against 10 to 24), but three runs in a row point to fewer captures. Why was not studied.

## Open

The golan within 300 units still hits 60 against people's 42: within 200 units (bot_aimDirectRange) all aim error is off, for every gun.
