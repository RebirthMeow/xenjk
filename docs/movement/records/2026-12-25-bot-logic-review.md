# The bot logic as a whole (2026-12-25)

Rules have been added to the bots one at a time. Which should be merged, and which point at an underlying fault that needs a system of
its own? Read: `bot2_defender.c` (base, chaser, camper), `ai_bot2_objective.c` (runner, carrier), the 44 records from 2026-12-21 on. Measured:
the four 8-minute 4v4 matches `jg-m1..4` (all fixes on), about 62 minutes alive a role. No code changed.

Size: `bot2_defender.c` has 4,900 lines and 164 settings; the Kejim settings set 142 `bot_` settings.

## What the logs show

| | camper | base | chaser | runner |
| --- | ---: | ---: | ---: | ---: |
| job changes a minute | 27.5 | 34.2 | 36.0 | 5.6 |
| taken back within 2 s | 40% | 37% | 28% | 5% |
| target switches a minute | 23.6 | 15.4 | 10.4 | - |
| take-backs with a target switch in the 300 ms before | 77% | 48% | 37% | - |
| mean Force | 32 | 65 | 42 | 29 |
| mean Force at death | 6 | 63 | 29 | 12 |

Most common take-backs: base guard/rearm 332, block/rearm 170; camper camp/fight 302, camp/rearm 214; chaser intercept/meet 199,
guard/pursue 146.

## 1. One target is all a defender knows (underlying)

`Remember` stores sightings of the current target only, and `ChooseTarget` clears them when the target changes. Until
`bot_defenderReactMs` (250 ms) has passed `Perceived` returns nothing, `Known` is NULL, and every rule that asks "is an enemy near?"
answers no: the job falls to guard, rearm or camp and comes back. 30 to 44% of the take-backs set off by a switch last 200 to 320 ms.
The others alternate between two enemies: "is an enemy near the stand" is asked of the target, not of the enemies. The switch also
restarts the engage wait (`engageSince=0`).
The carrier (`CarrierKnown`) and the runner (`RunnerUpdateThreats`) each keep their own, different memory.

Patches that work around it: `bot_defenderTargetNear`, `bot_chaserPassed`, `bot_chaserFollow`, `bot_chaserThiefNear`,
`bot_chaserTheftAnyCarrier`, `bot_chaserTail`, `bot_aimEngageGraceMs`, `TARGET_HOLD_MS`.

System: each bot keeps a sighting history for every enemy (seen, heard, the HUD's flag news), read by all roles through one set of
questions: nearest enemy to me, nearest to the stand, who arrives first and when, where is the carrier. The target is then only who to
shoot at.

## 2. No job is ever committed to (underlying)

The job is the first rule in an if/else list that says yes, asked again every 24 ms. Each rule has its own thresholds, and the ones that needed
staying power got a private one: 32 fields that hold, skip or expire something.

Patches: `bot_chaserInterceptKeep`, `bot_chaserGunCommit`, `bot_chaserGunsFight`, `bot_defenderRearmPause`, `bot_defenderResetHold`,
`bot_chaserInterceptLead`, `bot_chaserMeet`, `bot_defenderMinesFirst` (its 0.7), `bot_moveStaleAvoid`, `bot_aimEngageGraceMs`. The mine fixes of
today are this: three rules disagreed on whether there was time.

System: every job offers how long it takes, what it is worth now, and until when it must be done (the enemy's arrival, from 1). The best is
taken and kept until it is done, impossible, or clearly beaten. Jobs stay as they are inside; the list and the private timers go.
Known gap it would close too: the block comes before the medpack at 10 health.

## 3. Force has no budget (underlying for the base)

Each power has its own reserve: Speed at 50, `bot_baseKeepForce`, `bot_protectKeep`, `bot_runnerAbsorb`, `bot_defenderEnergizeFc`,
`bot_defenderTeamReserve`, `bot_chaserPullClose`.
The base defender has 75 or more Force 52% of the time and dies with 63. On trips over 700 u it spent 702 s of 1,152 with 75 or more and no
Speed, at 297 u/s; with Speed on it made 457. `bot_baseKeepForce` was right for standing at the stand and wrong for the way back to it.

(Later the same day: half of this was a bug, Speed lost after a change of Force side; see
[2026-12-25-bot-systems.md](2026-12-25-bot-systems.md).)

This, not the job flips, is why it walks after a far respawn (be_base_4, 0:27 to 0:36): within 1.5 s of a take-back it makes 329 u/s against
347 otherwise.

System: one function per role that says what the Force is for in the next seconds (get there, throw, energize, protect), and what is spare.

## 4. Six answers to "don't stand still" (merge)

`bot_defenderIdleStrafe`(`Fix`), `bot_camperDrift`, `bot_chaserStandMove`, `bot_chaserWaitMove`, `bot_defenderFightMove`, and the carrier's
`CarrierSpot`: each picks a spot near a point, away from ledges and enemies, on its own timer. One spot picker with a centre, a ring, and what to
keep away from.

## 5. Goals the planner cannot arrive at (merge)

`bot_defenderGroundGoal`, `bot_chaserDropLand`, `bot_moveObjectiveLand`, `bot_moveArriveHop`, `bot_moveArriveItem`, `bot_defenderReachShort`,
`bot_defenderTouchCell`, `bot_moveLedgeIn`, `bot_defenderPadYield`, `bot_defenderDropReach`. The planner arrives at a cell; flags, items and
people in the air are not cells. One step in front of the planner: a thing to touch or a person to reach becomes a place to stand, and the last
steps to it.

## 6. Rules written for one role (merge)

Three gun choosers (`ChooseWeapon`, `CarrierChoose`, `CampGun`) and three item pickers (`RearmBest`, `CarrierItem`/`CampItem`, `MedMove`). The golan and rocket
rules were written for one and copied by a setting (`bot_defenderGolanAll`, `bot_carrierRocketRules`).

## 7. Settings that are settled

Most of the 83 newest have one right value. Once a system replaces them, or they have been played with, the old path goes and the setting with it.

## Not to touch

The movement search, the aim, throws and pulls, the opening: their fixes are separate bugs that stayed fixed. A team plan ("you go top") is
not needed for any of the above; it would build on 1 and 2.

## Order

1, then 2 for the base defender (most changes, today's bugs), then the camper and chaser; 3 beside it, as it is small and separate; 4 to 6 while the jobs are moved; 7 last.
Each step behind one setting, compared on the same four matches: take-backs a minute, time to first shot, kills, deaths, captures, then a clip.
