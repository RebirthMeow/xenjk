# Kejim: three faults in a runner's minute (2026-12-21)

Three faults of red's runner, seen in a recorded bot game. Every change is behind a cvar that is off unless set.

**1. The pit at 0:56: braked in flight.** The runner landed at 828 u/s and committed its next hop on the landing frame.
A new objective had been waiting for that landing (`objective_held`) and was taken one step later, with the bot
already off the ground but its stage still reading run-up. That reset the plan, and with no path the decline hold's
walk brake (back key) flew the rest: 828 to 166 u/s, short of the far side. It happened about 20-30 times in a 6-minute
game; in five 20-minute games 27 of 109 pit deaths came within 4 s of one. `bot_moveObjectiveLand 1` holds the
objective while any committed hop is in the air and commits no new hop while one waits. Count with it on: 1 in 11
worlds (23 in the one control). The one left (x-abs2) is not looked into.

**2. The start route: down the side ramp past the trip mines (896 -1408 1776).** Two causes. The first plan was
priced at the walk's 250 u/s although Speed is bought on the next frame (`bot_movePlanSpeedAhead 1`: 19.6 to 15.2 s
for the same route), and the graph had no learned hop northbound from red's stand to y 700, because hops are only
learned where bots already go. Two solo runs held to the top route by `bot_moveCorridor` flew it in 10.3-13.3 s a
leg against a planned 16-20 s, and added 39 hops; `mirror.py` added the 180-degree copies of the upper level's hops
(428). With that graph (`seedtop2`) both runners' first run set out on the top in 4 of 4 worlds, red over the gap; 6 of the 8 runs stayed up, and
red came down off it in two (one at mid-map, one into the pit at blue's base, cause not looked into). Median time
to the flag over whole games did not move clearly (11-21 s a world).

**3. No absorb with the flag.** `bot_runnerAbsorb` has been 0 since 2026-10-02. In the clip
two pulls hit the carrier. `bot_runnerAbsorb 3`: with the flag, raise it when an enemy with 20 Force by the bot's
estimate was seen in the last second within 1,024 u. Six 6-minute worlds with it, five without (the other changes on in all; graphs differ):

| | absorb 0 | absorb 3 |
| --- | --- | --- |
| Runner pit deaths credited to an enemy | 11 (2.2 a world) | 6 (1.0) |
| Captures, both teams | 24 (4.8) | 24 (4.0) |
| Mean seconds holding the flag, by world | 15.3-18.7 | 11.0-20.2 |

The captures spread (1-6) is too wide to call; the direction agrees with 2026-10-02 (fewer throw pits, fewer captures).
