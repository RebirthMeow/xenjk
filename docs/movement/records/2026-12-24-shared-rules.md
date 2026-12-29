# Rules that only one role had (2026-12-24)

Do the changes made for the chaser reach the other roles that can use them? Read from the code: movement, aim and view
settings reach every Bot2 bot of both teams; standoffs, pistol, last shots and the rocket rules reach base, chase and camper. Two gaps:

- **`bot_carrierRocketRules 1` (default 0).** A fighting flag carrier has its own gun code. It now follows `bot_aimRocketReach` (no rocket
  past 400, 600 or 900 u by height) and `bot_aimAirRocket` (straight at a high jump, no built-in miss, only with the rocket already out).
  The distance to its own blast is still checked.
- **`bot_defenderGolanAll 1` (default 0).** `bot_chaserGolanClose` and `bot_chaserGolanFar` count for the base defender and the camper too.

Kept to the chaser: `bot_chaserGuns`, `GunCommit`, `TopUp`, `Meet`, `Tail`, `StandMove`, the intercept settings.

## Check (4 matches of 8 minutes; ig against ib, which also lacks the fixed spots, the teammate wait limit and `bot_defenderTouchCell`)

| | before | now |
|---|---|---|
| kills by base / chase / camper / runner names | 89 / 93 / 71 / 80 | 85 / 109 / 86 / 70 |
| falls | 30 | 29 |
| carrier rocket bursts logged, past 900 u | 10, 2 | 4, 0 |
| golan shots of base and camper names, second fire / plain | 90 / 38 | 57 / 158 |
| damage to itself per second-fire shot, clients 1 3 5 7 | 7.3 | 1.5 |
| standing over 1 s on the way to its dropped flag | 1 (4.7 s) | 0 |

Kills are within the usual spread. The names' roles change in a match, and a carrier's golan shots are not in the shot log, so damage per
shot is not given. No air rocket by a carrier was looked for; carriers seldom hold the launcher.
