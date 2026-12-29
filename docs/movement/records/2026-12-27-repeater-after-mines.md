# The base goes straight for the repeater after its mines (2026-12-27)

After placing its mines the base should go straight for the repeater: there is time to spawn, use Team Energize, fetch and place the
mines and take the repeater before the enemy reaches the flag stand.

**Cause.** The trip was weighed as any other: there and back before the first enemy is due. The route estimate to the
repeater was 3.8 s and the walk takes about 2 s; with a fast runner on the way it did not fit, and the base stood in the enemy's way
with a pistol. In the clip the last mine was down at 5.7 s and the first enemy at the stand about 12 s.

**Change** (`GunNext` in `bot2_defender.c`, no setting). When the opening's mines are down, or a later life's last mine is
laid, and the base holds no stocked gun, the trip to the nearest gun comes before the block and is not held against the estimate.
Not with an enemy already within 600 units of the stand (unless the gun is within 300 units), not to wait for a gun that is
not there, and not once the flag is gone, where the old rule already goes.

**Openings, four ten-minute matches each** (seconds of the match; fixed opening spots):

| | last mine | repeater in hand | back within 500 units | first enemy within 400 units |
|---|---|---|---|---|
| red base before | 5.8 to 5.9 | never, 0 of 4 | - | 12.1 to 12.4 |
| red base after | 5.8 to 5.9 | 7.8 to 8.7, 4 of 4 | 8.3 to 10.8 | 11.9 to 13.6 |
| blue base before | 5.7 to 6.3 | 8.1 to 9.0, 4 of 4 | 8.7 to 9.6 | 11.8 to 13.4 |
| blue base after | 6.1 to 6.5 | 8.0 to 8.7, 4 of 4 | 8.7 to 9.2 | 12.9 to 14.2 |

In another set of matches both bases already got it in every opening before the change, as the first enemy arrived there about 16 to 17 s in.
Files: runs `be-gun63` against `be-new199b`, and `gun63` against `saber61`.
