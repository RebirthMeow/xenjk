# Kejim: one start for everyone, two runners, the base defender's opening (2026-12-21)

All bots should start together, with two runners: the one who does not get the flag becomes the camper. The base defender uses Team
Energize at the start, then fetches trip mines and places them. Three defender faults found in the same clip are fixed with it.
Everything is off unless set.

**The start.** Runners ran as they were added (2.0 and 4.0 s) and the defender roles stood until `defenderpost` at
8.5 s, which also moved them to their posts and gave them full guns, mines and Force. `bot_startHold 1` holds every Bot2
bot at its spawn; the new server command `matchstart` spawns them all again in one frame at the opening spawn points with
full Force and only the spawn's weapons, arms the roles where they stand, and sets the match clock to 0:00.

**`bot_offenseTwoRunners 1`.** The runner and camper of a team both run from the start; at every grab the one with the flag
is the runner and the other the camper, until the other takes it. It changes hands on the ground with no hop committed.

**`bot_baseOpening 1`** (needs `matchstart`). The base defender waits until all teammates in reach have bought Speed (or 500 ms after
the first, or before one leaves the 512 u reach), energizes them together, then fetches trip mines before any gun and
lays them on its spots.

**Faults.** `bot_defenderMedpack 50`: defenders took only guns and ammunition; under 50 health they now take a medpack near
home unless an enemy in sight is nearer to it. `bot_defenderRearmPause 1`: the 8 s giveup clock of an item errand ran on
while a fight kept the defender from it. `bot_baseKeepForce 1`: the base defender buys Speed (50 Force, and none
comes back while it runs) only when chasing the enemy carrier.

Four 6-minute worlds each: `b2-*` before, `m-*` after (another start as well, so not a clean comparison of one change):

| | before | after |
| --- | --- | --- |
| Base defender alive under 30 health | 15-18% of the time | 6-13% |
| Base defender under 20 Force | 26-34% | 13-18% |
| Item errands given up by base defenders | 26 | 1 |
| Team Energize uses | 82 | 144 |
| Base defender deaths | 73 | 73 |
| Captures, both teams | 18 | 13 (1, 3, 6, 3) |

Both mines lay 7.2-8.0 s after the start in 7 of 8 openings; in the eighth the flag was gone first (0 mines, 11.3 s).
Open: a chaser may take /kill to reset 3-4 s into the match (`RESET`, seen in the recorded game).
