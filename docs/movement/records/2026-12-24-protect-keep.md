# No protect at its bare price (2026-12-24)

Clip judy_20: Protect is switched on with only enough Force for a moment, which wastes it. At 0:22.0 Judy,
with 24 health and 10 Force, pressed protect: the press costs 10, Force went to 0 and protect was out in the same frame.

`bot_protectKeep 20` (default 0: the press's price, 10): no press below 20 Force. A hit costs protect a quarter of its damage, its upkeep is 3.3 a second.
It holds in `ProtectDecide`, for the runner and the camper.

| 4 matches of 8 min each | presses | under 20 Force | up for under 0.5 s |
|---|---|---|---|
| ix (without) | 352 | 114 (92 under 15: median 0 ms) | about 91 |
| iy (with) | 288 | 0 | about 7 |

The rest as before: attackers' deaths by enemies 209 (without: 213, 222, 216), health lost per 100 damage 89.8 (87.0, 89.6, 90.2), hits taken with protect
up 55% (53, 54, 54). It saves Force, it does not save lives.
