# The rocket first, and golan ammunition kept for close range (2026-12-24)

Two things from clip lune_10. Going for the golan and then the rocket means a stop; straight for the rocket, the chaser can strafe all
the way, take the ammunition on the way in or by a jump off, then the golan, then chase. And it fires too many plain golan shots from
a distance that do little damage, and has too little ammunition left up close.

## The golan's plain fire (`bot_chaserGolanFar 300`, was 450)

848 plain golan shots by both chasers in 15 matches of 8 minutes (hh, hj, hk, hl-m1..3):

| distance to the target | shots | hit | raw damage a shot |
|---|---|---|---|
| under 100 | 145 | 76% | 28 |
| 100-200 | 230 | 72% | 24 |
| 200-300 | 163 | 51% | 10 |
| 300-400 | 158 | 46% | 8 |
| 400-500 | 151 | 33% | 5 |

Half of them (426) were fired from past 250 u. A golan comes with ten. The value was lowered from 450 to 300; no new code. The charged pistol is
no substitute from there: 8 of 68 shots past 250 u hit.

## The order of the guns (`bot_chaserGuns 3`)

The nearest item by walked time came first, which is the golan (6.9 s against 11-13 s on the walk). `GunRank` (`bot2_defender.c`) now
counts the launcher as 8 s nearer; the rocket ammunition goes before it when the way over it is no more than 0.4 s longer (on Kejim
it is on the way), else after it, and in both cases before the golan. The ammunition right after the launcher is also finished under
`bot_chaserGunCommit`.

Only with the own flag home and no chase in the last 4 s. Without that it turned between the golan and the launcher every half second
(back-and-forth changes in 4 matches: 8 before, 45 with the first version, 31 with the flag rule alone, 5 now).

Openings, both chasers, 4 matches each:

| | launcher by 0:23 | mean time |
|---|---|---|
| golan first (hl) | 6 of 8 | 8.0 s |
| rocket first (hp) | 8 of 8 | 6.1 s |

On the way it reaches 840-1,050 u/s (750-855 before).

## Near the enemy carrier

Share of the time within 250 u of the carrier, in sight, with only a saber or pistol in hand (hl, hp): red chaser 21% and 4%, blue 15% and 8%.

Kills did not go up: red 14, 12, 14, 14 before, 5, 9, 15, 8 now; blue 13, 15, 12, 13 and 13, 14, 11, 17. The version before the last fix gave 16, 14,
14, 11 and 13, 15, 10, 15. hl-m4 replayed hl-m1, so "before" is three matches. The red chaser's low count was not looked into.
The golan now comes later: 4 of 8 had both guns by 0:23, against 6 of 8.
