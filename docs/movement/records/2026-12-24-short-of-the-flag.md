# Standing just short of a dropped flag (2026-12-24)

Clip lune_18: the base defender does not return its flag. At 0:43 the red base defender went for its dropped flag, stopped at
(864,-1221,1742), 80 u from the flag at (879,-1151,1705) on the ramp, and stood 6.5 s until the chaser touched it. The nearest graph cell to the flag
is (872,-1200,1734): the route was done there, and the straight walk onto an item starts at 72 u.

`bot_defenderReachShort 1` (default 0, in `ReachWalk`: flags, items, mine spots, the camper's goals): standing on the ground within 128 u of the point,
with clear floor to it, the bot walks straight at it for up to 1 s, then asks again. The hazard and keep-out tests of the straight walk still hold.

| 4 matches of 8 min each | stands over 0.5 s, route done, 72-81 u from the dropped flag |
|---|---|
| iq, ir, is, it, iu (without) | 4: 6936, 2352, 2040, 552 ms |
| iv (with) | 0 |

In iv it acted 37 times; 35 came within 45 u of the point inside 2 s (most in under 500 ms). Falls 34, chasers' kills 102: within the other sets' range.

Open: once (iq-m1, 0:32) a chaser stood 3.4 s on the spot `bot_defenderTouchCell` chose and the flag was not returned. And chasers still stand 0.6-1.6 s
now and then with 10 or more cells of route left to the flag.
