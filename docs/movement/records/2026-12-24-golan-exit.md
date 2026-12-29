# Long rockets and the jump off the golan (2026-12-24)

Clip lune_15: the shot at 0:08 lands far behind a fast target. And after the golan a player turns, jumps straight from it to the 25
shield and keeps the speed across mid; the bots did not.

## The shot (`bot_aimRocketMs 600`, default 0)

The rocket left at 8.79 s from 898 u, just under the level reach of 900, with a flight of 1013 ms. Judy had stopped against the stand's front
for 0.35 s, so the lead was 97 u; Judy moved off in the frame after the shot. The target's speed at the shot was taken for the whole flight.
Rockets of chasers, bases and campers in 12 matches of 8 minutes (`shotpeak.py`, sets ig ij il):

| flight | rockets | hurt | damage a shot |
|---|---|---|---|
| under 400 ms | 551 | 80% | 53 |
| 400-600 ms | 121 | 59% | 27 |
| over 600 ms | 96 | 27% | 9 |

`bot_aimRocketMs` holds a rocket that would fly longer, for a carrier under `bot_carrierRocketRules` too. Air rockets keep their own limit
(also 600). A target slow now but fast within the second before was hit no more often than one moving (28% and 24% past 600 ms), so there
is no rule on that. In the next 4 matches (im) no rocket flew longer than 600 ms.

## The golan (route graph `seedjump4`, `addjump4.py`)

A player's demos of Kejim: 296 pickups, 146 leaving for mid, off the floor 132 ms after the pickup at 513 u/s, landing
near (580,1490) when slow. The bots braked and walked round the hole east of the golan: 2.4 s to mid in the clip. `seedjump4` is `seedjump3` with
80 jump edges from the cells round both golans over the hole to the strip, 330-475 u long since a bot launches at about 400, not 500.

4 matches: planned 82 times by every role, jumped 78, landed on the strip's floor 77. The one that did not was a blue runner who had been hit. Typical: off
the floor 0.1-0.15 s after the plan, on the strip 0.94 s after it at 640 u/s, next landing near (1073,1745) at 1.87 s and 800 u/s. The player
passes that place at 1.68 s and 850.

Falls: 36 against 20-30 in the sets before, 23 of them by another player; 13 on their own against 7-9. Only that one was on a new jump.

## The hop after it (`bot_moveTurnHops 1`, default 0)

At the second landing, near (1073,1745) at 800 u/s, the straight search refused every candidate: all of them lie within six degrees of the
chord, and each flew over the far edge into the kill volume (`unsupported=256` at frame 91). The bot slid to 425 beside the 25 shield and
walked 0.6 s. The player lands there at (1280,1930) heading 46 degrees and turning left. Two things were missing:

1. A fast landing (100 u/s over ground speed) is also offered one hop held 20 or 40 degrees to either side, judged only when nothing before
   it was admitted.
2. A hop that landed on good floor off the path was dropped as `no_path` on its landing frame, before the reroute pass could look at it:
   Kejim has no mesh to walk by there. `TouchDown` reads the landing off that rollout, the reroute plans from it, and the
   rollout along that route is the one judged, as for any other rerouted hop.

Offering the hops alone (in) did nothing. Rolling the first pass on straight after the landing (io) helped little: it ran off the edge in its 1.2 s.

| 4 matches of 8 minutes | fast landings that keep their speed | beside the 25 shield | falls | chaser at the grab |
|---|---|---|---|---|
| im, without | 32% of 2467 | 17% of 161 | 36 | 1011 u |
| in, hops only | 30% of 2431 | 15% of 146 | 36 | 776 u |
| io, first pass rolled on | 32% of 2388 | 24% of 119 | 40 | 886 u |
| iq, with `TouchDown` | 38% of 2612 | 36% of 154 | 29 | 827 u |

Kept: over 600 u/s 0.48 s after a landing at over 650. Golan jumps in iq: planned 90, jumped 88, landed on the floor 87. One iq match was cut at 7:33 by the
script's time limit. The chaser's distance swings by this much between sets with no change to it.

## Standing at the intercept (`bot_chaserWaitMove 1`, default 0)

Clip lune_17, 0:50.4-0:53.0: the chaser stood at its intercept while the carrier, in sight, fought at the red stand 1320-1400 u away.
`bot_chaserMeet` keeps a chaser moving there only within 1200 u of a carrier it sees. Now it moves while it waits at any distance, carrier seen
or not, armed or not, until the carrier is due within 0.9 s (then `bot_chaserInterceptLead` as before).

4 matches of 8 minutes each, both chasers: stood still during the intercept 41 s (8% of it) without, 14 s (2%) with; stands over 1 s 10
and 1, the longest 8.6 s and 1.4 s. Falls 29 and 33, chasers' kills 109 and 92, inside the spread between sets.
