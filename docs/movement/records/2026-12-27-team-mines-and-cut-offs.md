# Allied mines, and a cut-off the carrier does not come by (2026-12-27, clip cloud_26)

The clip shows the chaser walking into allied trip mines at 0:10, a shuffle at 0:15 and a slow chase at 0:23. The base should say in
team chat that it mines the stand, and the other bots of the team should know the mines and avoid them.

**What happened** (level clock; video time is about 2 s less)
- 13.5: an enemy set off the base defender's mine by the stand. Mines spare the own side's health but throw it: Cloud lost his speed
  just before the flag went.
- 15.4 to 18.7: the cut-off on the ramp was kept while the carrier dropped to the lower route. Its due time there rose from 1.9 s
  to 3.1 s while 3 s passed.
- 19.0, 22.5: two pulls at a carrier out of sight, both missed, 20 Force each. No Force was left for Speed, so he ran at 250.
- 10.5 (not fixed): landed at 854 u/s with a ledge ahead and braked to 40, 1.2 s lost.

**Changes** (no settings)
- `MineCall`: "Placing mines on the flag stand" in team chat, at most every 20 s.
- `Bot2_TeamMineNear`: a chaser waits 330 to 400 units from a mined stand (`StandGoal`), and comes to the edge of the mines
  (`MinedGoal`). A flag carrier in hiding scores spots in the blast lower.
- `CarrierGone`: due 900 ms later than at best and 120 units further off: that spot is none for 3 s.
- `CarrierPull`: only with a clear line to where the carrier should be now.
- A chaser at a goal on the enemy stand moves about from 144 units (was 72): the first change left it standing up to 2.6 s there.

**Four ten-minute matches each**, before `be-post64`, after `be-clear65`, `be-clear66`, `be-clear67` (the last is the final code):

| | before | after |
|---|---|---|
| chasers thrown by own mines, per blast | 40 of 148 | final 26 of 192 |
| carriers in hiding thrown | 11 | 7, 6, 20: no gain |
| waited at a cut-off while the carrier went off | 31 | 6, 4, 3 |
| carrier pulls that landed | 215 of 314 (68%) | 668 of 840 (80%) |
| captures per 20 minutes | 17.0 | 17.5, 15.0, 15.0 |
| seconds with the path refused | 0.8 | 3.9, 0.7, 7.4 |

The refused seconds in the last run are base defenders, runners and campers, two of them blocking each other on the stand; no chaser.

**Open:** fast landings (over 600 u/s) that brake before an edge: 156 for the two chasers in forty minutes, about two a minute each.
A chaser's mean speed did not change (about 480 u/s in a chase).
