# The chaser finishes the jump to the launcher: `bot_chaserGunCommit` (2026-12-23)

In a clip Lune makes the jump to the rockets and does not take them.

At 0:07.9 she took the rocket ammunition and set off for the launcher, 480 u away across the pit. At 0:07.98 the enemy camper was
in sight at 963 u, so `bot_chaserGunsFight` (no second gun with an enemy within 1,000 u) sent her to the stand; at 0:08.13 the
launcher was wanted again; at 0:08.39, as she left the ground, the runner came into sight at 972 u and she was sent to the stand again.
She landed at 0:08.85, 110 u from the launcher, and jumped back without it. `ChaserGunNear` (a gun within 600 u comes before the
run to the stand) did not help: it asks the same fight rule, and it is always false once the run to the stand has begun.

`bot_chaserGunCommit 600` (default 0): with the own flag home, a chaser within 600 u of the launcher or golan it is fetching (or the
rocket ammunition before the launcher), and nearer to it than to any enemy in sight, takes it first. Decided once an item, for 3 s,
so an enemy that comes into sight in mid-jump does not end it. A gun farther off than the enemy is still left, and once the flag is
taken the chase comes first as before.

Kejim 4v4, 8 to 9 minutes a match, both chasers, trips that came within 600 u of a launcher or golan (`guntrips.py`):

| | trips | left without it |
|---|---|---|
| off (gz, 4 matches; ha, 2) | 135 | 11 |
| on (ha, 2) | 50 | 1 |

The one left was a dropped launcher at the chaser's feet that was gone a tick later, not a turn away. The trips off
include some that rightly ended because the flag was taken. Lines naming a kill and a chaser: 39 and 45 on, 43 and 45 off.

**The gap found in the next clip.** On the recorded take she took the ammunition at 0:06.1 and at 0:06.18, with the runner in
sight at 1,034 u, ran for the stand: the ammunition was gone, so the commit was over, and the launcher had not been chosen yet. The
ammunition taken under the commit now leads on to the launcher within 600 u of it, by the same rule (nearer than any enemy in sight).

Second check (hb, 2 matches each, 8 minutes, both chasers):

| | launcher within 5 s of the ammunition, none owned before | trips within 600 u | left without it |
|---|---|---|---|
| on | 17 of 18 | 48 | 1 |
| off | 16 of 19 | 45 | 5 |

The off matches of the earlier tests: 43 of 52 within 5 s; the first version alone (ha): 17 of 18. Few trips, so the size of the
gain is rough. The one left on the on side was a dropped launcher 128 u away at its nearest, after a carrier was killed beside it.
