# The base stays home once its carrier is back (2026-12-27)

In a clip the base defender chases the enemy all the way down the ramp although its own flag carrier is back in base. It should not.

The base followed the thief until 1,500 units from the stand (1,800 once chasing), whoever else was home. `BaseLeash`
(bot2_defender.c): with a living teammate carrying the enemy flag within 1,200 units of the stand, the chase ends at
`bot_baseCarrierLeash` (default 600, 720 once chasing; 0 turns the rule off). The chaser goes on alone. No settings file change.

Four 10-minute Kejim matches a side (`merge59-kejim`, `leash60`), time with the own carrier in base:

| | before | after |
|---|---|---|
| carrier in base | 500 s | 820 s |
| base chasing | 94 s | 50 s |
| base chasing past 800 units | 46 s, 26 times | 14 s, 9 times |

Those left are not trips out after the thief: nearly all start with the base already away for a gun and end within 3 s.
No crash or error. Per 20 minutes: captures 17.5 before (12 20 20 18), 12.5 after (12 12 16 10); kills 232 and 240; falls after a
hit 12.5 and 7.5, falls by a bot's own move 3 and 1. The matches overlap in all of them. (The first version of this record had
before and after the wrong way round: bot_match.py prints the new run first.)
