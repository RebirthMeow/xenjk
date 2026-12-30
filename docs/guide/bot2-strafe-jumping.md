# How the bots strafe jump

Bot2's bots (the runner, the defenders and camper with `bot_defenderStrafe 1`, and the FFA hunters) cross a map the way a player does: strafe jumps chained one
into the next, gaining speed in the air, over a route nobody recorded for them. This chapter follows one hop from
the map being plotted to the landing: where the bot can go, which way is quickest, what angle to strafe at, which
jump to take, and what keeps it from falling off.

What the bots do with that movement (flags, fights, mines) is in [How the bots think](bots-how-they-think.md).
Putting all of it in another mod is in [Adding the bots to another mod](bot2-porting.md).

Distances are game units, speeds units a second (u/s). Running speed is 250, and 425 with Force Speed.

## The short version

1. **Plot the map once.** At map load the bot fills the walkable floor with 32-unit squares and links them by walks,
   drops, jumps, wall climbs, jump pads and lifts.
2. **Plan the whole route by time.** It searches those links for the quickest way to the goal, not the shortest. The route can chain many
   strafe hops, each fed by the speed the one before it leaves.
3. **Think of up to about 30 jumps.** On a landing, or while running, it lines up different jumps along that route.
4. **Try each one in its head.** Every jump is run through the game's own player physics from exactly where the bot is now.
5. **Throw out the bad ones.** Anything that falls, hits somebody, touches a hurt trigger or lands nowhere useful is dropped.
6. **Take the best, or run.** The best one left has to beat simply running. If none does, it runs.
7. **Fly it.** In the air it holds forward and one strafe key and turns the view to the angle that adds the most speed.
8. **Jump again on the landing frame,** so the floor never slows it down.

The rule under all of it: **the route only suggests a jump, and the simulated jump decides.** A bad route costs time.
It can't by itself send the bot off a ledge.

## Plotting the map

Code: `Move_PrepareMap` and `Build` in [`bot2_graph.c`](../../codemp/game/bot2_graph.c).

The map's collision is the only source. No waypoint file or navmesh is needed.

**Filling the floor.** The fill starts from the flag stands and the player spawn points and spreads in 32-unit steps in four
directions. Each square keeps its own floor height, so a bridge and the floor under it are two squares. A step is
allowed only if a player could walk it (`Bot2_GroundSample` in
[`ai_bot2_localnav.c`](../../codemp/game/ai_bot2_localnav.c)):

- there is floor, at most one stair step (18 units) up or down;
- the floor isn't too steep to stand on (its normal's z is .7 or more);
- it isn't lava or slime, and no `trigger_hurt` is there;
- the player's box fits all the way across.

The bot's walking uses this same check while it moves, so the plotted map and the walk agree about what floor is.
A 32-unit step that is refused gets a second try through a 24-unit sample, so narrow ways aren't lost to the grid.

**Remembering the edges.** A side that was refused keeps the reason: drop, liquid, hurt, too high, blocked or too steep.
Those marks are how the planner knows a square is beside a ledge.

**Linking the floors.** Walking alone leaves islands, so these links are looked for as well:

| Link | How it is found |
|---|---|
| Drop | floor below a ledge, up to 400 units down |
| Jump | a gap of 64 to 192 units that a plain jump clears, landing up to 40 higher or 64 lower |
| Climb | a wall run up a face from 48 to 440 units high; needs the saber out |
| Jump pad | the pad's own arc, flown to where it lands |
| Lift | a platform's squares at both ends of its travel |
| Gap crossing (`bot_moveGapEdges`) | a jump off each ledge flown at running speed and at Force Speed's, kept when both land on the same floor |
| Deep drop (`bot_graphDropReach`) | drops from 400 units down to the number set |
| **Strafe hop** | learned: a hop the runner has flown, with its takeoff, landing, speeds and heading |

`bot_moveMapWays 1` also starts the fill at jump pads and weapons that the first fill didn't reach, and treats
automatic doors as open.

**Learning.** When the runner completes a hop, it is saved as a strafe link with the speed and heading it began and
ended with (`LearnStrafe` in [`bot2_move.c`](../../codemp/game/bot2_move.c)). Later plans can chain those hops, which is why routes get
better over the first games on a map. Only runners teach. The defenders, campers and FFA hunters read the graph but write
nothing to it.

**The cache.** The result is kept as `bot2-graph/<map>_<checksum>.txt`. With gravity or run speed other than 800 and 250
the name carries them, for example `_g750_s250`, because the same jump lands somewhere else. Both are read
when the map loads, so set `g_gravity` and `g_speed` before that. A graph holds up to 262,144 squares
(`bot_graphMaxCells`) and 131,072 links.

## Planning the route, many hops ahead

Code: `Graph_PlanState` in `bot2_graph.c`.

The search is A* and the cost is time. What makes it a strafe jumper's search is that a place is more than a square. It is a
square plus the state the bot arrives in: its speed (in bands of 32), whether this is a landing frame and then
which of eight headings, and whether Force Speed is on.

- **Walking is priced by the walk's own physics.** Ground friction and acceleration are applied link by link. Landing at
  700 makes the next few squares cheap, and that advantage fades as friction eats it.
- **A learned hop can only be used by a bot that arrives fit for it:** within 48 u/s of the speed it was learned at, within
  30 degrees of its heading, and within 48 units of its takeoff. A hop learned at 700 u/s isn't offered to a bot at 250.
- **Squares near a wall or a ledge cost more** (`bot_movePlanClearance`, within 6 squares by default, up to twice the price), so between two equal ways it
  takes the one with room.
- **Open floor can cost less** (`bot_movePlanRoom`, 0.25 on Kejim). There is room to hop there, so it will really be
  crossed faster than the walking price says.

Links that failed lately are left out for a while and the route is planned round them.

**Chains of hops.** Because a hop's landing speed and heading carry into the next step of the search, a route can be hop after hop after hop: a hop that
lands at 600 makes the next one, learned at 600, available. The whole trip to the goal is planned this way.

Planning and committing look different distances ahead:

| | How far ahead | How sure |
|---|---|---|
| The route | all the way to the goal, any number of hops | an estimate, from measured hops and the walk's physics |
| The jump it commits to | one or two hops, then at least 1.2 seconds past the landing | played through in the real physics |

It commits to no more than two hops because small differences add up: a few units off at the first landing is a different second hop. So
it looks again at every landing. With no other player within 2,048 units (`bot_moveSearchAlone`) it already works on the next jump while still in the air,
from where it expects to land. The route is planned again when the goal moves, a hop fails or a landing opens a quicker way.

No route is recorded or drawn by hand. On a map the runner hasn't played yet there are no learned hops, so the route is made of walks, drops, jumps and
the like, and the hops along it are found on the spot.

## The angle

Code: `MoveControl` in [`bot2_movecontrol.c`](../../codemp/game/bot2_movecontrol.c). The physics behind it is in
[PHYSICS.md](../movement/PHYSICS.md).

In the air, Jedi Academy only adds speed along the direction the keys push, and only until the speed *in that direction*
reaches your running speed. Push straight ahead at 500 and nothing happens, because you are already past 250. Push
well off to the side and the part of your speed in that direction is under the limit, so the push counts, and your total goes up.

The most speed comes from an angle `theta` between where you are travelling and where the keys push:

```
cos(theta) = (run speed - acceleration in one physics step) / current speed
```

The bot holds forward plus one strafe key, which pushes 45 degrees to the side of the view. So the view belongs
`theta - 45` degrees off its travel, on the side of the strafe key.

```
               travel
                 ^
                 |   . view       forward + right pushes 45 degrees
                 |  .             right of the view
                 | .
                 |.        . push = theta right of travel
                 +  .  '
```

It aims for 90% of the best gain rather than all of it (`bot_moveStrafeSkill 90`), which widens the angle a little.
Worked out from those formulas with 8 ms physics steps:

| Speed now | theta, running | view off travel | gain a second of flight | theta, Force Speed | view off travel | gain a second of flight |
|---|---|---|---|---|---|---|
| 300 | 42 | -3 | 186 | | | |
| 400 | 56 | 11 | 140 | | | |
| 500 | 63 | 18 | 112 | 41 | -4 | 323 |
| 600 | 68 | 23 | 93 | 51 | 6 | 269 |
| 700 | 71 | 26 | 80 | 57 | 12 | 231 |
| 800 | 74 | 29 | 70 | 62 | 17 | 202 |

Two things to read from it. The faster you go, the further the view turns off your travel and the less each jump adds. And Force
Speed nearly triples the gain at the same speed, which is why the bot buys it early.

**The step matters.** The game adds speed once a physics step. A bot sends one command of about 24 ms, but its physics
runs in 8 ms steps (`bot_pmoveFixed 1`, `pmove_msec 8`), so the angle has to be worked out for 8 ms.
`bot_moveFixBM8 1` does that; without it the command's length is used.

**On the ground** there is no formula. The bot goes through the eight key combinations and 72 view angles, works out what one step of each would do, and
takes the one that ends closest to the velocity it wants. A jump itself is always
pressed with forward only: back or side with the saber out would start a flip.

## One hop, from takeoff to landing

Code: `HopStep` in `bot2_move.c`.

**Which side.** The side is picked at takeoff: the one that turns the bot's travel toward where the hop is going. It is held for the
whole flight, as a person does it. It only switches in the air when the travel has swung more than 12 degrees past
the heading (`bot_moveFlightBand`). Consecutive hops therefore alternate left and right by themselves.

**Staying on the line.** Strafing bends the path, so holding a compass heading would leave the bot wide of its line. It steers
at a point on the hop's line instead, half a second of travel ahead and at least 128 units (`bot_moveFlightLine`). The view turns at most 360 degrees a second
(`bot_moveFlightTurn`).

**The landing frame.** Ground friction takes 6 times your speed every second, so even a few steps on the floor cost
what the hop gained. The game checks for a jump before it applies friction. The bot looks one command ahead, and if it will
touch down inside it, it already presses jump (`bot_moveLandingJump`, on by default). The next hop leaves in the same
instant and pays nothing.

**From a standstill.** At or below running speed it is also offered a circle run-up: 96 or 160 units on the ground, pushing off to the
side of its travel to get past the running speed before the first jump (`bot_moveCircleRunup`).

## Deciding which hop to take

Code: `StraightSearchCore` and `StraightJudge` in `bot2_move.c`.

**When.** It searches when it lands, at the takeoff of a planned hop, and about every 200 ms while it runs (250 ms after a
search that found nothing).

**What it lines up:**

| Jumps | How many |
|---|---|
| One or two hops along the route, aimed 85, 100 and 115% of the expected length ahead, jumping at once or after 24 units | 12 |
| The same after a circle run-up of 96 or 160 units, when slow | 12 |
| The route's next learned hop, alone or with the one after it | up to 4 |
| One hop held 20 or 40 degrees to either side, after a fast landing when nothing else worked (`bot_moveTurnHops`) | 4 |

The aim uses a measured rule: a hop covers about .695 times the takeoff speed plus 76 units. It is measured from 587 live hops at gravity
800, and only places the aim. Where the hop really lands is the simulation's answer.

**Trying them.** `Bot2_ForecastRun` ([`bot2_forecast.c`](../../codemp/game/bot2_forecast.c)) copies the bot's live player state
and runs the game's real `Pmove` on it, step by step, for up to 6.4 seconds. The keys and view for each step come from the same function that will
fly the bot afterwards. The Force pool, Speed running out and Force coming back are played
forward too. The world is put back after each try and checked to be unchanged.

**Judging.** A jump is dropped if it:

- drops more than 256 units under the highest floor it stood on (`bot_moveFallLeg` measures each hop from its own takeoff
  and allows more, with over 50 health);
- would take lethal fall damage, or touches lava, slime or a hurt trigger;
- runs into a player, or a moving door or lift;
- lands off the plotted floor, or away from the route, unless a new route from there saves at least 250 ms
  (`bot_moveReroute`);
- can't be carried on from: after the landing it has to get 128 units further and stay up for 1.2 seconds.

That last one matters most. A landing that looks fine but slides off the far side is refused, because the try keeps going past
the landing.

**Choosing.** What is left has to end at least 16 units further along the route than running for the same time. The jumps are then
ranked by that lead plus credit for landing fast: half a second at the exit speed (`bot_moveExitSpeed 500`). The route's own
learned hop is preferred when it passed (`bot_moveStatePrefer`), because the rest of the plan was built on it.

If nothing passes, the bot runs and tries again shortly. That is the usual reason for a stretch with no
strafing: on that floor, at that speed, every jump it could think of ended badly or gained nothing.

**Buying Speed.** Speed is bought on the ground with no jumps pending, enough Force and at least a second of route left
(`SpeedEdge`). Not during a chain: those hops were tried at the slower speed and would overshoot.

## Not falling

There are four separate guards.

**1. The route keeps to the middle of the floor**, away from ledges and walls, by the clearance price above.

**2. Every hop is flown in the bot's head first**, past its landing.

**3. The walk looks ahead** (`WalkStep`), on every command, in two directions:

- *where it is steering*: floor is checked up to 96 units ahead;
- *where its momentum is taking it*: a tenth of a second of travel, never under 32 units. If there is a drop or a
  hazard there, it brakes. A defender looks as far as it needs to stop, plus 24 units. At 425 u/s that is about 87.

The player's box still counts as standing with one corner on the floor, so a thinner box is also tested, to notice a ledge
before the bot is hanging over it (`bot_moveEdgeHull`, `bot_moveLedgeIn`).

**4. When it goes wrong anyway, it doesn't give up on the air it has left:**

| What happened | What it does |
|---|---|
| Pushed, pulled or hit hard (its velocity changed by over 100 u/s) | drops the plan and simulates where it can still steer to, aiming for floor (`KnockSearch`) |
| Bumped into someone in the air (`bot_moveUnstick`) | looks for a landing at once and flies on instead of braking |
| Landed too fast to stop before a drop (`bot_moveUnstick`) | jumps for floor it can reach instead of sliding off (`LeapSearch`) |
| Flew past the takeoff of its next hop | plans on from where it is (`bot_moveLandAhead`) |
| A hop is refused from where it really stands | avoids that link and plans again |
| Stuck or walking on the spot | steps to the middle of its square, walks, then hops; the stall rules release it (`StuckBail`, `WalkStall`) |
| In a pit, or stranded with no route | uses /kill (`bot_pitKill`, `bot_strandedKillMs`) |

## What it can't foresee

Falls still happen. The guards make them rarer, but a push at the wrong moment can still win. What the tries leave out:

- **People.** In a try, players stand where they are at that moment, except that fast runners a way off are left out and teammates' own
  planned flights are checked. Somebody stepping into the lane is a collision.
- **Shots.** With `bot_threatHideMoving 1`, missiles in flight are left out. A rocket under a bot in the air is handled by recovery, not by planning.
- **Held Force jumps** aren't planned as part of a chain. The hops are plain jumps.
- **Drowning** isn't modelled.
- **A listen server needs `bot_moveListen 1`.** Without it the hop searches run only on a dedicated server (`MoveSearchGates`), and
  elsewhere the bots walk their routes. The searches then share the host's frame time.

## Take this piece

| File | Part |
|---|---|
| `bot2_graph.c/.h` | plotting, links, cache, route search |
| `ai_bot2_localnav.c` | the one floor check that plotting and walking share |
| `bot2_mover.c/.h` | lifts, movers and automatic doors |
| `bot2_movecontrol.c/.h` | the angle; needs nothing from the world, so it lifts on its own |
| `bot2_forecast.c/.h` | running the real `Pmove` on a copy |
| `bot2_finecmd.c/.h` | slicing a command the same way live and in the tries |
| `bot2_move.c/.h` | searching, judging, flying, walking and recovering |

The hooks and what has to match in the other mod are in [Adding the bots to another mod](bot2-porting.md).

### Settings

Unset means the value in the second column. The third is what
[`kejim.cfg`](../../tools/fixtures/bot2/kejim.cfg) plays with.

| Cvar | Unset | Kejim | Effect |
|---|---|---|---|
| `bot_moveStrafeSkill` | 90 | | percent of the best possible gain a step |
| `bot_moveFlightMode` | 2 | | 2 holds a side for a whole flight; 0 and 1 are older ways of flying |
| `bot_moveFlightBand` | 12 | | degrees past the heading before it switches side |
| `bot_moveFlightTurn` | 360 | | fastest view turn in flight, degrees a second |
| `bot_moveFlightLine` | on | | steer at the hop's line, not its compass heading |
| `bot_moveLandingJump` | on | | press the next jump in the frame it lands |
| `bot_moveCircleRunup` | on | | circle run-ups from a slow start |
| `bot_moveTurnHops` | 0 | 1 | turning hops after a fast landing |
| `bot_moveExitSpeed` | 500 | 500 | ms of exit speed credited when ranking |
| `bot_moveReroute` | on | 1 | a landing off the route may open its own |
| `bot_moveStatePrefer` | on | 1 | prefer the route's learned hop |
| `bot_moveFallLeg` | 0 | 400 | fall allowed for each hop, from its own takeoff |
| `bot_movePlanClearance` | 6 | | squares from a wall or ledge that cost extra |
| `bot_movePlanRoom` | 0 | 0.25 | how much faster open floor is priced |
| `bot_moveUnstick` | 0 | 1 | the ways on when a route is refused, and the leap |
| `bot_moveMapWays` | 0 | 1 | pads, weapons and doors in the plot |
| `bot_moveGapEdges` | 0 | | gap crossings worked out from the map |
| `bot_graphDropReach` | 0 | 480 | drops deeper than 400 |
| `bot_moveFixBM8` | 0 | 1 | work the angle out for the physics step |
| `bot_decideMs` | 0 | 25 | ms between decisions; 0 is every server frame |

### Watching it work

- `bot_telemetry 1` prints `[MOVE]` lines: each plan, hop, miss and recovery, with the reason. `addrunner` turns it on.
- `move_graph` prints the plot's size and links. `move_graph path x y z x y z` plans between two points, and `move_graph rebuild` plots again.
- `bot_moveParity N` flies the runner while comparing it with the forecast made N commands earlier, field by field. When a bot misses jumps the simulation said were good,
  look here first.
- `bot_tickLog 1` with `tools/bot_lookup.py` answers "what was it doing at 0:23".

## Further reading

- [PHYSICS.md](../movement/PHYSICS.md): the movement law in detail.
- Dated test notes, each true for its day: [holding one side for a flight](../movement/records/2026-09-23-flight-mode-2.md),
  [how close to the best gain](../movement/records/2026-09-26-strafe-skill.md),
  [recovering from a push](../movement/records/2026-09-24-knock-recovery.md),
  [the same play at any tick rate](../movement/records/2026-10-21-tickrate-horizons.md),
  [doors, pads and floors on other maps](../movement/records/2026-12-26-other-maps.md).
