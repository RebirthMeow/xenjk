# The chaser goes after an attacker who got past it (2026-12-24)

Clip lune_13 at 0:09: an attacker has already passed the chaser, which should go after them. From the log: at 8.0 s Judy, 1,150 u ahead
of Lune on the way to the stand, went out of sight. The target rule takes the nearest enemy in sight, so Lune turned to Aiba behind and
fought there for three seconds. She headed for the stand from 9.6 s and Judy took the flag at 11.0, 900 u ahead of her.

**`bot_chaserPassed 1` (default 0).** With its flag home, the chaser's target is the living enemy already nearer that flag than itself (by
100 u or more, within `bot_chaserPursueRange` of the flag), in sight or within `bot_defenderHearRange` (1,500 u, by sound), the nearest to the
flag first. An enemy carrying its flag still comes before that, and a throw being followed is not dropped. The target sets the run (the
existing pursuit) and the aim; it does not shoot at someone else in sight meanwhile.

## Check (4 matches of 8 minutes each, ij against ig)

| | before | now |
|---|---|---|
| time with an attacker past the chaser in which it is the target | 59% | 92% |
| of that time, pursuing | 52% | 65% |
| distance to the thief at the grab, median (about 147 grabs) | 921 u | 884 u |
| within 500 u at the grab | 32% | 39% |
| flags taken from home, both teams | 154 | 161 |
| share of time a flag is away | 0.68-0.73 | 0.69-0.72 |
| chasers' kills | 109 | 92 |

Corrected the same day: the first version of this table said 1283 and 837 u, from a script that caught only 11 and 13 of the grabs.
Counting them all, the chaser is on the right target but hardly closer at the grab, no fewer flags are taken and they are not back sooner. The kills are one set of four matches
against one. Still open: it fetches guns or ammunition for about a quarter of the time an attacker is past it.

## No golan while an attacker runs past (`bot_chaserGolanSkip 1`, default 0)

With its flag home and three rockets or more, the chaser leaves the golan while an enemy is past it on the
way to that flag, or will be within a second as it runs now, and for 1.5 s after. Otherwise it still fetches it.

At the match start (the same in every match with the fixed spots) Lune turned for the stand at 5.8 s instead of 8.1 s and was 431 u from
Judy at the grab instead of 1037; Cloud was 557 u away instead of 367. Judy still took the flag at 11.0 s. Four matches of 8 minutes (il
against ij): 917 u at the grab against 884, 34% within 500 u against 39%, chasers' kills 95 against 92, falls 20 against 27. It applied 23
times in the four matches, 8 of them at the start, so it changes the opening and little else.
