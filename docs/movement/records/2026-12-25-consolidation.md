# The bot rules put together (2026-12-25)

All the adjustments since the last consolidation put together, tested, and the logs read for faults. The last one was
[2026-12-25-bot-systems.md](2026-12-25-bot-systems.md) (enemy memory, jobs,
Force budget); the adjustments since are in [2026-12-25-twenty-minutes.md](2026-12-25-twenty-minutes.md).

What the bots do is meant to stay the same as in the build before ("before" below). Where the same thing was said twice with
different numbers, the numbers stayed.

## The settings

| Setting | Default | Takes the place of |
| --- | --- | --- |
| `bot_keepMoving` | 1 | `bot_chaserStandMove`, `bot_chaserTheirStandMove`, `bot_chaserWaitMove`, `bot_defenderFightMove`, `bot_camperDrift`, `bot_camperRing`, `bot_camperRetreatMove`, `bot_runnerLostCamp`, `bot_runnerCampMove`, `bot_defenderChaseDone` (no setting), `bot_defenderIdleStrafe`, `bot_defenderIdleStrafeFix` |
| `bot_itemErrands` | 1 | `bot_defenderReachShort`, `bot_defenderTouchCell`, `bot_defenderPadYield`, `bot_defenderRearmPause`, `bot_defenderDropGone`, `bot_defenderHeldGun`, `bot_defenderWaitMax`, `bot_defenderWaitGone`, `bot_defenderReachGiveup`, `bot_carrierTouch` |
| `bot_closeFights` | 1 | `bot_defenderMeleeMove`, `bot_defenderKeepCharge`, `bot_defenderGolanIn`, `bot_defenderNearFoe` |
| `bot_moveUnstick` | 0, 1 in play | `bot_moveLeap`, `bot_moveObjectiveLip`, `bot_moveObjectiveNear`, `bot_moveRecenter`, `bot_moveMineFloor`, `bot_moveOffReplan`, `bot_moveContactFly` |

The names on the right are not read any more. A `kejim.cfg` with them does no harm, but the movement's rules are off without
`bot_moveUnstick 1`. Its default stays 0 because the movement fixtures and the laps tools run on the defaults.

Gone, with the code of their other value: `bot_enemyMemory`, `bot_jobs`, `bot_baseForceBudget`, `bot_systemsTeam` (always on now, also in the laps
tools, whose earlier numbers are of the old defenders), `bot_defenderRearmPlan` 0 (the nearest-item pick) and `bot_defenderFixBA4`, `5`, `6`, `10`, `21` 0.

`kejim.cfg` goes from 173 `bot_` lines to 141.

## The code

- **Waiting somewhere** is one question, `StandGoal`: either stand, a post, a retreat spot, an item that is due. The camper's two copies of "round the
  stand, or back into the ring" are `CampRing`.
- **Giving an item up** is `ErrandEnd` (held, wait, stuck, giveup), and how long a bot has been beside something without having it is
  `Bot2_BesideItem`, for the defenders and the flag carrier.
- **The movement's keys only** (no shot, no power but Speed) is `MoveKeysOnly`, twelve copies before.
- `bot2_defender.c` is about 120 lines shorter.

## Not merged

- The two ways out of a refusal in `DeclineHeld` (`bot_moveStuckBail` and the step, walk, hop of `bot_moveUnstick`): other causes, other times.
- `CarrierTouch` and `ReachWalk`: the same walk, but the carrier's stops at bodies and the defenders' brakes at edges; one of them would change.
- `bot_chaserInterceptKeep` and `bot_defenderTargetNear`: the review thought the memory made them unneeded. Taking them out changes play and needs its own comparison.
- The three gun choosers and item pickers (runner, carrier, defenders).

## What the adjustments point at

- About ten fixes are the same fact in different places: the planner arrives at a floor square, not at a thing or a person. One step in front of the planner
  that turns a flag, item or player into a place to stand and the last steps to it would replace them.
- "Stands still" was fixed nine times, once per job, because each job decides itself what to do when it has arrived. It is one rule now; a new job
  gets it by asking `StandGoal`.

## Standing still, once more

The first round of the merged rules played like the build before (every rule fired as often as before) but its log still held long
stands. None came from the
merge; each was a place the shared rules did not reach yet:

- **The base defender on its block spot**, enemy still over 1,200 units off (4.9 s), and **the camper at the end of its leash** (2.9 s): both now ask `StandGoal`.
- **No spot found between the mines at the stand** (8.5 s): shorter steps are tried, and walking away from a mine the bot already stands beside is fine.
- **A chaser against a door post** (7.7 s), refused with `floor_startsolid`: to the middle of its square, as for the other refusals.
- **A bot at a ledge searching the same drop 28 times** (4.6 s): the search failed, but a clock had moved, so the failure was never counted and the
  route never changed. Standing on the same spot now counts as the same state.
- **The base defender at a low lip beside the flag stand** (7 s, in three of four matches of the second round). Two causes: the walk's check stepped over
  mines but not over a low edge of the map, as a player does; and the "back to the middle of the square" step was too slow to cover its last unit
  and never gave way to the walk and hop after it.

All are inside `bot_keepMoving` and `bot_moveUnstick`. The map's route preparation is unchanged.

## Checked

Four matches of 10 minutes each round, against the four of the build before (`tools/bot_match.py`). Per 20 minutes:

| | before | merged | merged, first fixes | merged, all fixes |
| --- | --- | --- | --- | --- |
| Standing still, over 1.2 s at a time | 16.5 s | 38.9 s | 18.8 s | **4.2 s** |
| Stopped, path refused | 2.6 s | 6.2 s | 6.9 s | 1.4 s |
| Own falls | 3.0 | 1.0 | 3.0 | 1.5 |
| Kills | 247 | 223.5 | 221 | 225 |
| Captures | 13 | 16 | 16.5 | 17 |
| Enemy close by and not hurt | 28.5 | 32 | 40.5 | 35.5 |

Then the old and the last version once more, one after the other:

| | before, again | merged, all fixes again |
| --- | --- | --- |
| Standing still, over 1.2 s at a time | 24.6 s (18.4 to 34.8) | **7.3 s** (3.1 to 11.5) |
| Kills | 236 | 234 |
| Captures | 18.5 | 15 |
| Own falls | 2.0 | 3.5 |
| Enemy close by and not hurt | 30 | 29.5 |

No crash and no error in any round. Kills were 221 to 225 in the three merged rounds against 230 to 247 in the nine rounds before, which is why the old
version was run again. Every changed line of the merge was read again and none explains it; side by side the two are level. Over both rounds of
each it is 229.5 against 241.5: most likely chance, a few percent fewer cannot be ruled out.
