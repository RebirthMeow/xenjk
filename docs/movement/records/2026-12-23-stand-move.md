# The chaser keeps moving at its stand: `bot_chaserStandMove` (2026-12-23)

In two clips the chaser stood still on the red stand for 3 s and 6 s with an enemy walking up. It should keep moving while it guards the stand.

Before a grab the chaser's goal is its own stand (`bot_chaserPursue`, `bot_chaserGoal`), and once there it stood: within 400 u of it
47-50% of its time was under 60 u/s, with an enemy in sight too.

`bot_chaserStandMove 1` (default 0): within 288 u of the stand the goal is one spot after another on two rings around it (128 and
224 u), a leg of at least 160 u, up to 1.5 s each:
- across the line to the enemy rather than away from it, and none within 160 u of the enemy;
- on the stand's own floor, with a clear walk and floor all the way;
- 72 u clear of trip mines, whose beam goes off for any player.

The first two tries held the view to within 89 degrees of the run, as everywhere else on the ground, so frames with no shot because
of it went from 31-35% to 44-50%, and the chasers fired less. The kept version faces the enemy whichever way it walks there, also
backwards at 0.75 speed, except during a committed hop.

Kejim 4v4, 8 to 9 minutes a match, chasers within 400 u of their stand before a grab:

| | still | shots a second, enemy in sight | damage done / taken a second | chaser kills a match |
|---|---|---|---|---|
| off (gx, gy; the two pairs are near repeats) | 47-50% | 0.96-1.16 | 14.7-16.6 / 5.6-5.7 | 22-30 |
| first two tries (gx, gy) | 3% | 0.89-0.93 | 12.4-15.4 / 0.6-3.7 | 15-21 |
| kept (gz, 4 matches) | 8% | 1.20 | 13.2 / 1.5 | 23-28 |

So it moves, shoots as often and is hit less there (few hits, so a rough number). Captures a match 4-7 on, 2-5 in the off
matches of this test, 1-8 in others with the same settings: no difference shown either way. None of the falls looked at in the first try began near a stand.
