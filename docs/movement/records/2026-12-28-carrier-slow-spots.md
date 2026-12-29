# A carrier's slow spots on the way home (2026-12-28)

Clip `judy_27` (Judy, blue runner): the slow spots at 0:28 and from 0:31 to 0:34, whether anyone takes the middle jump pad, and
whether the way home is planned round the enemy.

## 0:31 to 0:34, walking pace

The hop searches from level 38304 to 39072 refused all 24 candidates: 12 with `unsupported=2` (a body), 12 for the corridor. Cloud, a
teammate, ran 500 u ahead in the same lane at 425 u/s against her 250. A rollout held him where he stood at the search, so every hop
ended in him. Later she walked 300 u to the take-off of the route's next jump, launched at 41112.

`Bot2_RunnersHideBegin` (`bot_forecastRunners` 1): a living player at 150 u/s or more, 256 u or more away, who will have moved 64 u before the bot
could be there, is unlinked while one search's rollouts run (`Bot2_ForecastGuardBegin` to `End`). `TeammateBlocks` still checks teammates' predicted paths.

## 0:28, back up the ramp

The hop landed at level 35376 past the take-off of the route's next jump (edge 965, which wants 385 u/s). She walked back for it,
was refused it at 224 u/s, and planned again from there: about 1 s.

`LandedPast` (`bot_moveLandAhead` 1): steered back against its own speed for two frames after a landing, the bot plans again from where it is.
The first version asked at the landing frame and fired 827 times in 40 minutes; this one 14 times, and 8 of the 11 that could be followed went on ahead.

## Checks (Kejim, friendly fire on, 4 x 10 min, no crash)

| | `be-ff87` before | `be-ff88` first | `be-ff89` final |
|---|---|---|---|
| hops refused for a body | 40,660 | 21,854 | 23,350 |
| searches with every candidate refused | 1,337 | 1,158 | 1,203 |
| captures | 26 | 32 | 34 |
| falls by a bot's own move | 6 | 5 | 12 |
| carries through mid that ended in death | 53 of 104 | 79 of 125 | 54 of 115 |

Captures and falls overlap from match to match, so neither is shown to have changed. 

## Jump pads and the way home

Pad touches in 40 minutes. The middle pad (1312 2080): chasers 13, 24, 19 times, a carrier 4, 5, 8 (`be-ff87`, `88`, `89`). All three pads are
edges of the route graph, taken when they are the quickest way. In the clip she flew over the middle pad at 0:38.

Nothing plans the way home round enemies: it is the quickest route after a random way out of the base. Only a carrier waiting for its own
flag looks for a spot away from them (`CarrierSpot`), and the teammates' mines are kept out of. Of 104, 125 and 115 carries through mid, 57, 75 and 63 met an enemy ahead
on their own level within 900 u; 9, 6 and 3 changed level within 3 s.
