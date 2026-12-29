# The base defender carried mines and never placed them (2026-12-25)

In a clip Yuffie has mines from about 0:34 and never places them. In the log she stood at her post from
0:32 to 0:36 with three mines while her flag was away (no laying without the flag home), took one out as it came back, and was
sent to block 0.5 s later because the enemy chaser was seen 2,390 u from the stand (the block starts at 2,500 u and comes
first). Enemies then came one after another until she died at 0:51, mines still in the pack.

`bot_defenderMinesFirst 1` (default 0), base defender only, one rule for mines after the opening: with a mine in the pack and a
spot open, the mine goes down first (before the block and the guns, own flag home or away) when it is down before the known enemy
arrives.

- Its time: the walk to the spot at 320 u/s, 0.8 s to place it, 0.45 s more to take the mine in hand; cut by 0.3 once begun.
- The enemy's: the way to 400 u from the stand at its speed towards the stand, at least 250.
- At the spot with the mine in hand it is put down unless the enemy is within 600 u of the stand. Nobody lays with an enemy there.
- With no enemy known it lays, unless its health is under `bot_defenderMedpack`.
- The 6 s limit of a walk does not run while something else holds the defender.

The first version kept the old order beside the new one and took any enemy as rushing in at 500 u/s. In the next clip she
stood 14 u from the spot, mine in hand, and left it for an enemy that then hung back 1,350 u out for eight seconds.

Four 8-minute 4v4 matches each, `bot_defenderMineAway 1` in all, both base defenders:

| | without (`jc-m`) | first version (`jd-m`) | now (`jf-m`) |
| --- | ---: | ---: | ---: |
| mine pickups | 78 | 80 | 83 |
| mines laid | 72 | 134 | 117 |
| mines taken in hand and put away unlaid | 27 of 66 | 72 of 136 | 51 of 126 |
| kills by their mines, their own deaths included | 5 | 10 | 7 |
| all kills by the base defenders | 96 | 101 | 87 |
| their deaths | 101 | 100 | 94 |
| captures, both teams | 75 | 58 | 79 |

More mines go down; kills, deaths and captures move within what runs differ by. Guarding with mines in the pack now: about 460 s of
3,744, half of it with an enemy within 600 u of the stand. (A set between the two, `je-m`, had two identical matches: not used.)

## The mine before the pistol

A mine on the flag is a better choice than the pistol it was put away for. Of the 50 put away for a gun in `jf-m`, 18
were for the pistol, 13 of them with an enemy within 600 u of the stand.

`bot_defenderMinesFirst 2`: with no stocked gun of its loadout, and a spot within 600 u, the mine is laid with an enemy at the stand
too, unless that enemy is within 200 u of the defender.

| four matches each | 1 (`jf-m`) | 2 (`jg-m`) |
| --- | ---: | ---: |
| mines laid | 117 | 136 |
| put away for the pistol | 18 | 14 |
| enemies killed by a mine (`jc-m`, without either: 3) | 6 | 13 |
| base defenders killed by their own mine (`jc-m`: 2) | 1 | 4 |
| all their deaths | 94 | 107 |
| captures, both teams | 79 | 67 |

The 14 left: ten with the enemy within about 200 u, the rest mostly at low health.
