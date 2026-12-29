# Keeping the intercept (2026-12-24)

Clip lune_18, 0:22-0:36: Aiba, with the red flag, dodged about the red stand. Every 500 ms the chaser took the first point it could reach in time on
the carrier's cheapest way home, and that way changed: (-160,480), none, (480,224), (-160,480), (448,416), none, (768,704,1368), none, (992,1504,1368).
Each "none" was a carrier in the air or on a ramp's edge; the chaser then left for the enemy stand, hopping (0:29.9, 0:31.9), and came back.

`bot_chaserInterceptKeep 1` (default 0):

- The spot is kept while the carrier's way home through it costs at most 2 s more than the cheapest, the carrier is not past it and the chaser is there
  no more than 0.5 s after it. A point at least 48 u nearer to the carrier replaces it.
- A carrier in the air counts as standing on the floor under it.
- The run ahead of the carrier (`bot_chaserInterceptLead`) starts only when a carrier in view moves at the spot with 200 u/s or more.

A turn-back: the goal's direction changes by over 120 degrees from one tick to the next, the goal more than 200 u away. 4 matches of 8 min each:

| | turn-backs a minute, flag gone | of them between intercepts and the enemy stand | new intercepts | carry within 700 u | carrier killed |
|---|---|---|---|---|---|
| it, iu, iv (without) | 7.6, 7.6, 7.3 | 75, 79, 103 | 1404 (iv) | 40, 35, 34% | 77, 71, 74% |
| iw (first two parts) | 7.8 | 68 | 985 | 39% | 74% |
| ix (all three) | 5.7 | 59 | 980 | 38% | 75% |

iw showed why the third part is needed: runs ahead begun and broken off went from 25-35 to 53. Carries end as before: fewer turns, no more kills.
Falls 33, chasers' kills 103: as before. Left: a chaser with one shot changes between fetching a gun and cutting off (12-22 a set).
