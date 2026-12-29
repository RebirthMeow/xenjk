# Three faults of the chaser, 2026-12-29

Three faults seen in clip lune_33, to be fixed without making anything else worse.

Kejim, friendly fire on, four 10-minute matches a run. Before: be-mis08, be-meet, be-meet2 (about 50 minutes of chasing each).

## 1. Leaving with the last rocket (kept: bot_chaserLastNear 900)

Fewer than three shots count as an empty gun, except while an enemy is near (bot_defenderLastShots), and near meant in sight within
2 s. The carrier ran by below the chaser, out of sight, about 500 u off; after 2 s it put the rocket away and left for the golan.
CarrierNear: a carrier known (seen or heard) within 1.5 s and 900 u is near too, except with the item right there (300 u).

Last rockets put away unfired with the carrier within 900 u, a 40 minute run: before 8, 1, 2; with it 1, 0, 0, 1 (that one had the
item right there). Small numbers. A first count that took rockets just fired for rockets put away showed no change; it was wrong.

## 2. Going back and forth (not solved)

A turn: over 450 u run and under 220 u gained in 2 s, while the carrier gained over 500. Before 3.9 to 4.2 a minute of the chase.
Not all are faults: some follow a carrier that runs past, and the count cannot tell them apart. The goal is chosen anew every 500 ms
among close, intercept, meet and tail, each from the carrier's cheapest way home, whichever way it is running.

- bot_chaserInterceptAway 120 (no intercept the carrier has run away from for a second): 4.0. No change.
- With bot_chaserGoalHold 900 (a goal the other way waits until the old one is 900 ms old): 3.4, and 4.05 on the repeat. No change.

Both taken out again. A next try would use the carrier's direction in the way home itself, a larger change.

## 3. Rocket, golan, rocket without a shot (not kept)

The golan's alt was drawn 174 u behind a carrier, who was 370 u off when it was up; past 250 u that alt is dropped at once.
bot_chooseAhead .45 (is the target still in reach once the gun is up) did not change it: this swap without a shot happened 0 to 2 times
a run before, and twice with it. Golans drawn for a target past 250 u half a second later: 22 of 34 before, 21 of 34 with it. Taken out.

## Nothing got worse

| a 20 minutes | before (three runs) | the kept fix, with bot_chooseAhead still in |
|---|---|---|
| captures | 12, 12.5, 14 | 13 |
| kills | 232, 220.5, 233.5 | 226 |
| falls by a bot's own move | 2.5, 2.5, 5 | 3.5 |
| seconds a flag is carried a grab | 14.3, 13.8, 14.0 | 15.2 |

Captures a 20 minutes ran from 10.5 to 20.5 over the four longer runs here, so only a large change would show. The final build, with the kept fix
alone, ran 4 x 3 minutes: no crash.
