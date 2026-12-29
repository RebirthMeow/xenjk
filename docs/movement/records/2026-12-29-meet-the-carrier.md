# The base meets its own flag carrier, 2026-12-29

A flag carrier running circles should have 50 Force or more. Coming back for Team Energize is its job, but the base should also try to
meet it on the way, and may put keeping the carrier alive before keeping the base clear of the enemy camper. In a clip the base
set off for its carrier and turned back at 1,200 units. The carrier circled the upper mid on 0 Force for 11 s
while the base stood at home with 50, and the enemy chaser killed it.

## What changed

- bot_defenderMeetFc U (default 0, 2600 on Kejim), MeetFc: with its flag away and its carrier within U under 50 Force, the base goes to
  it before the camper, mines and items. Returning its own dropped flag still comes first.
- The same setting keeps its Force for that carrier (SavesForCarrier): no Speed is bought then, and one that runs is switched off.
- bot_carrierMeetBase W (default 0, 0.5 on Kejim): a carrier under 50 Force prefers waiting spots near a base that can energize it.

## Kejim, friendly fire on, four 10-minute matches a run

A carrier waits while both flags are out. Before: be-ff94, be-aim08, be-mis12, be-mis08.

| | before (four runs) | meet only | meet and save Force |
|---|---|---|---|
| waiting carriers energized, 40 min | 114, 101, 85, 72 | 75 | 137 |
| share of that time under 20 Force | 56 to 66% | 66% | 56% |
| base on its way to the carrier | 5 to 6% | 27% | 26% |
| waits that ended in death | 53 to 54% | 55% | 57% |
| captures a 20 minutes | 12 to 16.5 | 12.5 | 14 |

Meeting alone did nothing: the base spent 60% of its Force on Speed (50 each, none back while it runs), half of it bought with its
flag away and its carrier out, and set off with a median of 25.

So carriers get more Force, and no fewer of them die. Carriers energized at least once got home in 23 of 39 waits, the others in 66 of
167; those that live longer also have more time to be energized, so this does not show that it helps.

Falls by a bot's own move were 5.0 a 20 minutes (2.5 before); none was a base on its way to its carrier or a carrier waiting. No crash.
