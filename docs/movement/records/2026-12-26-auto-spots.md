# Spots by formula, for any map (2026-12-26)

Guard, mine and ambush spots from a formula that works on any map, such as trip mines in a pattern at a set distance from the flag.

`bot_autoSpots` (default 0): 1 fills in the spots a map has none set for, 2 takes the formula's in place of the set ones too (for comparing).
`bot2_spots.c` works them out once a map, on first use, from the two flags and the route graph; 19 to 29 ms on five maps.

| Spot | Formula |
| --- | --- |
| Ways | the shortest walked way from the other flag, then others kept off those before, up to 1.6 times as long, at most six |
| Mines | three floor squares 60-120 u from the flag, on its level, floor on all sides, in an even triangle (150 u apart is enough), one towards the way in |
| Base posts | 150 u out on the shortest way; up to three 500 u out, one a way; one 1,000 u out. None over 160 u above or below the flag |
| Chaser's post | the one 1,000 u out |
| Chaser's ambushes | 60, 45 and 35% of the way to the other flag, on ways up to 1.25 times the shortest |
| Camper's post | the base posts of the enemy flag (its camp spots were a formula already) |

## Kejim: formula against hand-picked

Four matches of 10 minutes with `bot_autoSpots 2`, against the eight of the same rules with the hand-picked spots. Per match:

| | hand-picked (8) | formula (4) |
| --- | --- | --- |
| mines laid | 45 (40-51) | 45 (32-55) |
| mine hits on enemies | 33 (28-41) | 44 (32-57) |
| mine damage to enemies | 1,077 (911-1,364) | 1,408 (1,000-1,665) |
| mine hits on itself | 16 (13-21) | 20 (9-29) |

Per 20 minutes: kills 220.5 against 229.5, captures 11.5 against 16, standing still 10.5 s against 5.8 s, own falls 0.5 against 2.5. The ranges
overlap everywhere, so none of it is decided; the formula is not visibly worse. Kejim keeps its hand-picked spots.

## Other maps (one 10-minute match each, `bot_autoSpots 1`)

| Map | captures | mines laid | bots standing still, all eight together | why |
| --- | --- | --- | --- | --- |
| Dantooine v3 | 9 | 12 | 75 s | |
| Talay | 10 | 36 | 431 s | lifts: runners wait below and beside the flag, one 113 s wedged there |
| ctf4 | 3 | 0 | 540 s | chasers stand still; the base never fetches the trip mines |
| Korriban | 0 | 0 | the whole match | both flag rooms are shut by sliding doors, a wall to the route graph: no way between the flags |

What is left there is movement, not spots. `tools/bot_match.py --map NAME` (more than one: a match on each) runs any map; it used Kejim's stands to count
captures, so on other maps it counted none, and reads them from the log now.
