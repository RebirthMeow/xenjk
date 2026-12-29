# The chaser follows a low-route carrier: `bot_chaserTail` (2026-12-23)

In a clip, at 0:14 and 0:16, Lune moves away from the enemy carrier, who is leaving by the lower route.

At 0:12.4 Lune was 500 u behind Aiba, who was going down the ramp to the lower route. No point of Aiba's way home was left to
cut off, so the goal became the blue stand (`bot_chaserGoal`), and Lune's own fastest way there was the upper route: it turned
back. At 0:14.5 its pull landed and the close after it (`bot_chaserPullClose`) aimed at the lower floor, about 60 cells away by the
ramp: it turned round again. At 0:16.5 that ended, and it turned once more. By 0:19.4 the gap was about 3,900 u.

`bot_chaserTail 1` (default 0), when there is no intercept:
- the goal is a point on the carrier's own route, 800 u past where it should be by now, for 4 s after the last sighting, when the
  chaser's way there is under 4 s (5.5 s once along it);
- with the carrier on the other floor within 1,500 u, the floor cell of its own level nearest that point, so it keeps level;
- a carrier within `bot_defenderHearRange` (1,500 u) counts as known without a view, for where to run, never for the aim, as a
  player knows by sound. In most of the remaining wrong-way runs of the two tries without this, the chaser did not know it was
  near;
- the close after a pull is skipped when its way there is over 3 s.

`awaywhy.py`: chasers with the carrier within 1,500 u, running at over 100 u/s away both from it and from where it is 1.5 s
later. Two 8-minute Kejim 4v4 worlds an arm, each version against its own control:

| | wrong way, of near ticks | runs over 1.5 s | mean distance to the carrier |
|---|---|---|---|
| off (gt, gu, gv; 6 worlds) | 11.3%, 13.2%, 15.8% | 7, 6, 12 | 1,378, 1,120, 1,201 |
| route only (gt) | 12.8% | 10 | 1,198 |
| and level with it (gu) | 12.5% | 5 | 1,125 |
| and heard (gv, the one kept) | 10.5% | 4 | 989 |

A modest gain, inside the spread of the controls for the share. Carries that ended in a capture: 14 of 86 on, 8 of 75 off in its
own pair, 18 of 72 and 13 of 82 off in the others: undecided.
