# The start of a match: off the stand, over the ammunition, to the launcher (2026-12-24)

The chaser should take the rocket ammunition without a stop. Its timing is compared with a player's starts.

## A player's starts against the bots'

39 match starts of a player as chaser were read; the 35 with the ammunition and then the launcher are used. Medians, ms from
the first movement (over 100 u/s); blue mirrored. Bots: both chasers in four matches a set.

| | player (35) | before, hp (8) | now, 8-minute check ib (6 of 8) | now, last one-minute set ic (7 of 8) |
|---|---|---|---|---|
| spawn to ammunition | 3432 | 4692 | 4332 | 4128 |
| ammunition to launcher | 825 | 1032 | 1008 | 1056 |
| spawn to launcher | 4290 | 5724 | 5364 | 5208 |
| best | 3168 | 5064 | 4848 | 4896 |
| speed at y 400 | 857 | 709 | 750 | 809 |

The bots left out of 8 took another order or were held up, so "now" flatters a little.

The player runs straight ahead for 165-200 ms, jumps the gap in front of the stand at 430-485 u/s, and is at the ammunition in three hops.
The bots walked round the gap (0.7 s), and ran the last 100-430 u to the ammunition (0.45 s).

## The jump off the stand (graph)

34 jump edges from the front of both stands to the top route (`addjump3.py`, seed `seedjump3`: `seedjump2` plus these). The
landings lie next to each other by start spot, not at one point.

## Teammates (`bot_moveGuestTeammate 2`, default 1)

With the same jump a chaser or base defender met a runner or camper in the air, up to 1 s into the match, in 4 of 4 one-minute
matches. Two causes: runners were never counted, and a route's jump left no record for others to avoid (only the straight search's
hops did). At 2 both count. A bot whose jump is blocked waits up to 250 ms, then goes; the edge is not charged for it. A first version
without the limit left a bot braking at the edge for over 0.6 s. In the first 2.5 s: one contact in the last four matches.

## The hop that takes an item (`bot_moveArriveItem 1`, default 0)

A hop was judged by the walk and the hop that follow it. Before the ammunition, which lies some 70 u from the pit, every one of 24
candidates read as a fall. Now a hop that takes the item arrives, as at a flag, when the bot can stop on that floor from its landing.
Near the item at speed it also tries single hops after a run-up of 32 to 192 u that sheds speed, and refuses a landing over 10 u past
the item (no room left for the jump over the pit). A landing 200 to 584 u before the item is avoided if there is another: from there
the next hop flies over it.

## Check (4 matches of 8 minutes, ib against hp)

Falls 30 (29). Kills by the red chaser 14, 8, 12, 15 (5, 9, 15, 8), blue 11, 13, 11, 9 (13, 14, 11, 17): inside the usual spread. The
250 ms limit came after this check and had only the one-minute set.

## Left

- The player is still 0.9 s quicker to the launcher, leaves the ground sooner and lands about 100 u further with each hop, so the
  third hop ends at the ammunition; ours often ends 400-500 u before it, and the rest is run.
- The player jumps the pit on the move (500-750 u/s); a bot is mostly down to 425.
- Now and then a landing after the first jump has no next hop, and costs 0.4 to 1 s.

## The same starting spots every match (`g_presetInitialSpawns 1`, default 0)

Fixed starting spawns by position also keep teammates from bumping into each other. This is base_enhanced's `SetInitialSpawns`, on
by default there, ported to `be_combat.c`. Of the four opening spawns nearest
the stand, base gets the nearest to the mines, chase the nearest to the point between golan and launcher, offense the other two. On
Kejim (red; blue mirrored): chase x 0, offense 64 and 256, base 320. The order they spawn in no longer matters: `matchstart` takes all
bots off the map before it places the first.

Four one-minute matches: all eight bots had the same spots in all four, no
contact in the first 2.5 s, and all 8 chasers took the ammunition and then the launcher. Medians: ammunition 4032 ms, launcher 5028 (4128
and 5208 with random spots). The four starts are now nearly one start repeated, so these medians rest on two runs, not eight. Blue's chaser
waits its 250 ms for the teammate beside it.

Left out: base_enhanced's fixed first respawns for offense, and players' own assigned positions, which this game does not know; a person
gets the first free spot that is not meant for a position.
