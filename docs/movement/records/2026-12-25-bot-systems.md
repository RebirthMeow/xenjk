# One enemy memory, a job chooser, a Force budget (2026-12-25)

What the review of the same day ([2026-12-25-bot-logic-review.md](2026-12-25-bot-logic-review.md)) proposed.

| Setting | Value | What it is |
| --- | --- | --- |
| `bot_enemyMemory` | 1 | sightings kept for every enemy; rules about who is coming ask about the enemy due first (`ThreatTo`) |
| `bot_jobs` | 1 | the base defender's jobs carry a value and a time, and the chosen one is kept (`BaseJob`) |
| `bot_jobs` | 2 | also camper and chaser: jobs begun run past their starting limits; one spot picker; guns of the camping runner |
| `bot_baseForceBudget` | 1 | Speed for long trips from what is spare, off again at home, Protect on the light side |

All default off.

## Memory

Each defender, chaser and camper remembers every enemy (`sightings[slot][enemy]`), not its target alone. An enemy just out of sight
and hearing stays known for 700 ms. The block, mines, rearm, medpack, guard and pursuit go by the enemy that is due first at the
stand; the camper's by its target or, with that far off, whoever presses it. The target is only who to shoot at, and changes to
another only when that one is clearly nearer. The wait before the first shot still starts anew with a new target.

## Jobs

After the flag's return and the opening, the base defender compares mines, block, medpack, rearm and guard. An errand counts there and
back against one estimate of when the enemy is at the stand (`ThreatMs`), which the mine rule uses too. The current job is worth more and may run
over a little. The medpack never beats the block (the rule: a low defender does not leave an attacker for health); it is taken when nobody threatens.
At its post it moves from spot to spot.

## Merged

`SideSpot`: standing ground (`StandGoal`), meeting a carrier (`MeetGoal`), fights and the camper's drift. `TouchMove`: the last steps to
flags, items and medpacks for all three roles. The camping runner shoots by `CarrierFight` instead of its own gun list.

## A bug behind the slow walks

`bot_defenderSpeed` gave Speed once, at the release. A respawn on the light side to heal the carrier (`LightSwitch`) sets the powers anew, and
the base defender had no Speed for the rest of the match, back on the dark side too. In four matches with switches there was no Speed purchase
after the first one. It is granted at every respawn now, whatever the settings. The review blamed saved Force
alone for the walks; this was the other half.

## Measured

Four 8-minute 4v4 matches each, Speed fix in both: `jt-m` everything off, `ju-m` everything on (the finished build).

| | off | on |
| --- | ---: | ---: |
| base: job changes taken back within 2 s, a minute | 12.4 | 5.2 |
| camper | 11.5 | 2.3 |
| chaser | 9.8 | 5.8 |
| base: speed on trips over 700 u | 372 | 410 |
| base: time standing still | 8% | 4% |
| camper: time standing still | 7% | 4% |
| energizes, both teams | 188 | 232 |
| captures | 38 | 50 |
| base kills / deaths | 105 / 110 | 104 / 109 |
| chaser kills / deaths | 105 / 115 | 99 / 111 |
| camper kills / deaths | 70 / 65 | 81 / 65 |

Kills, deaths and captures are within what varies between batches: the bots change their minds less and get home faster, they are not shown to win
more. The Speed fix costs energizes: 300 in `jg-m`, before it.

`js-m`, the same but for one fault (`MineToLay`: with every mine down and some in hand, "mines" stayed the job and nothing was done), had
41 captures: that number is luck as much as anything.

## Old against new

`bot_systemsTeam` (default 0) gives the systems and the Speed fix to one team only: 1 red, 2 blue. Eight 8-minute 4v4 matches,
sides swapped after four: captures 36 new, 33 old; kills 344 and 323; the new bots won 3 matches, lost 4 and drew 1. No difference
that shows.

A clip then showed the new base defender pacing its stand with only the pistol: a gun trip had to be back before the enemy arrived, and with one about none was.
With its flag away it guarded unarmed 31% of the time (`ju-m`; 9% with everything off, `jt-m`). Without a gun and with the flag gone it now goes whoever is about:
1.8% (`jv-m`). The tables above are from before this fix. Eight more matches with it: captures 32 new, 35 old; kills 357 and 353; 3 won, 5 lost.
All 16: 68 captures each. The systems make the bots steadier, not winners.

## From the clips: standing in saber reach, and charged shots let go

Both default 0; four 8-minute matches each (`jv-m` without, `jw-m` with).

`bot_defenderMeleeMove 1`: a defender, chaser or camper with nothing left but the saber stood still in reach of its target. The floor test 48 u ahead hit the
target itself, read it as no floor, and released the keys: a chaser with its last rocket gone took four saber hits standing 39 u from the enemy. It now goes
round the target, and backs off while the saber is still coming out. Standing still in reach: 46% to 8% of the time, longest 2.6 s to 1.2 s.

`bot_defenderKeepCharge 1`: a charged pistol fires when the button is let go, and every frame without a shot let go of it. 269 of 878 charges went off
because something was in the way, now 4 of 733; pistol damage 5,654 to 7,430. One had hit the bot's own chaser in the back and pushed it into the pit; it had
first looked like a late change of goal. Pit deaths of the three roles were 14 and 23 (15 and 23 in the two batches before); none of the 23 came from the new
saber steps.

## Open

The settings these replace (`bot_chaserInterceptKeep`, `bot_defenderTargetNear`, the drift and stand settings and so on) and their
old paths stay until the clips have been looked at; then the old paths go and the settled settings become defaults.
