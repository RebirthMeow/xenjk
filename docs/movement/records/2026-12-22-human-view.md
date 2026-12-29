# Human view, 2026-12-22

The bots' view should move like a person's mouse. `bot_viewHuman 1` (default 0). `bot_viewFireDeg` (default 6) is how close, in
degrees, the sent view has to be to the
aim before a gun fires.

Second pass the same day, after the first clip: at 0:02 a strafe seemed to be refused and at 0:26 Lune was stuck. People move the
mouse a lot in this game, so the view should be smooth and human but still allowed to be quick.

## What was wrong before

- The walk steers by turning the view 360 deg/s one way and back (8.6 degrees a command), with the keys changing under it.
- The aim takes the view for a shot and hands it back to the movement between shots, and its error is redrawn every command.
- While running the bots looked exactly level; people look 10-18 degrees down.

## What it does

`bot2_view.c`. The movement and the aim keep the view they ask for: it is in the playerState while they run and while
Pmove runs their command. After Pmove the playerState gets the view of a hand on a mouse, a spring that follows the
asked one. Shots, throws, the demo and everyone else see that one, and the legs are turned to match it.

- Running: it looks along its way, with half of the strafe's swing, a little down; small changes do not move it.
- Between shots it keeps looking at the target while that is within 70 degrees of its way.
- A shot, a throw or a mine waits until the view is there.
- Each turn has its own quickness (about 0.65 to 1.54 of the normal one, never under 1 for a shot).

## The first version got Lune stuck

It sent keys turned to the shown view instead, a quarter of a degree off at most. The hop searches prepared ahead
compare the live state with the predicted one bit for bit, and refused nearly all of it. In the clip Lune stood on the
lower-route ramp from 0:24.8 to 0:37: she had run past three takeoffs with no hop ready, and all 38 searches she had
prepared there were refused.

| four two-minute worlds, mean | no human view | keys turned | view after Pmove, legs direction left changed | final |
|---|---|---|---|---|
| prepared searches used | 334 | 2 | 176 | 353 |
| walking hops given up (`deferred_none`) | 73 | 304 | 211 | 99 |
| falls, total | 8 | 9 | 17 | 4 |

The third column: the legs' direction (`movementDir`) is one of the compared fields, so it is put back before the bot thinks.
The refusals left are the same kinds with and without the view (two worlds each, `bot_moveSearchWhy 1`: origin 193 / 224,
power timers 43 / 56, the view 28 / 13), and commits are the same (314 / 324 a world).

Damage a world: 2,047 in the ten worlds with the view after Pmove, 2,495 in the six without it; single worlds go from
1,647 to 3,249. So waiting for the view probably costs something; how much is not known.

## Quickness, from people's demos

Flicks: runs of yaw one way at 120 deg/s or more. Chase POVs on Kejim, up to 4 minutes a demo. Bot views are taken at
even 33 ms steps like the demos; the first pass took uneven ones, which made the bots look jerkier than they were.

| | player 1 (56.6 min) | player 2 (20.9) | player 3 (14.3) | first version | final |
|---|---|---|---|---|---|
| 60-120 degree flick, peak deg/s median / top tenth | 578 / 963 | 649 / 968 | 680 / 1185 | 540 / 886 | 609 / 1026 |
| over 120 degrees, peak | 884 / 1342 | 1078 / 1564 | 1042 / 1597 | 733 / 1003 | 879 / 1401 |
| over 120 degrees, ms median | 238 | 232 | 257 | 363 | 330 |
| flicks over 120 degrees a minute | 2.8 | 1.8 | 3.1 | 10.9 | 13.0 |
| there and back, 5 degrees or more, a minute | 0.7 | 1.3 | 1.1 | 5.3 | 7.7 |
| 90 degrees in one step, a minute | 0 | 0 | 0 | 0 | 0 |

Without the human view the bots turn there and back 54 times a minute and 90 degrees in one step 14 times. Left: bots
make big turns far more often than people, because they change their mind about where to go more often.

Those were the four worlds of the first commit. After them: the view stops following the walk's shuffle under 150 u/s,
shows half of the strafe's swing instead of a fifth, and is never slow about a shot. In a hop at 350 u/s or more the view
swings (median, and a quarter of the hops at least) 28 and 52 degrees for player 1, 30 and 51 player 2, 35 and 58 player 3;
the bots 23 and 39 before, 31 and 47 now, 46 and 62 with the view off. Two worlds of that build: there and back 7.5 a
minute, flicks over 120 degrees 10.6.

The tick log's `cyaw,cpitch` are the asked view, `vyaw,vpitch` the shown one.

## The stop at 0:02

She landed at 887 u/s at (-254, 492) and the walk braked to a stand in 170 ms: `floor_missing` ahead, and none of the 14
hops from there was safe (8 fell). Stops like it are as common without the human view (21 a world, 16 with), so it is
the movement's own: a hop is chosen that lands with no next hop. Not changed here.
