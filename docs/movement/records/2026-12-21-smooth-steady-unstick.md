# Bots shown smoothly, a steady ground walk, and a way off other bots (2026-12-21)

Seen in a recorded bot game: too little strafe jumping, a jittery view, bots stuck. Three changes, each behind a cvar that defaults to 0.

- `bot_smoothShow` (`bot2_present.c`): a bot at `bot_decideMs 25` moves once every third 8 ms frame. The simulation is
  left alone; between game calls the snapshot's origin, velocity and view go evenly across the step, at most 16 ms behind
  the real state, which is put back before any game code runs. The net history records the shown place.
  `bot_decideMs 0` is not the answer: runners' air time fell from 47-65% to 14-24%.
- `bot_moveGroundSteady` (`SteadyGround`, `bot2_movecontrol.c`): the scan restarts every step, so W and W+D (views 45
  degrees apart) alternate on a straight walk. The held key is kept and the view turned 40% of the way a step, when
  the velocity left is within 40 u/s of the scan's best.
- `bot_moveBodyUnstick` (`BodyUnstick`, `bot2_move.c`): after 500 ms against or on another player, walk 400 ms in a
  clear direction, or jump. A bot on a head could not replan (the planner starts from standable ground only).

Two 6-minute 8-bot Kejim worlds each, one build, off against all three on, run together:

| | off | on |
| --- | --- | --- |
| Ground view reversals/s (clients 0, 2, 4; 24 ms samples) | 8.6-16.8 | 4.4-8.5 |
| Commonest step between demo positions | 24 ms | 8 ms |
| Stopped against a bot for 1 s or more, bot-seconds | 6.5, 16.75 | 5.25, 7.5 |
| Hops launched | 1,229, 1,247 | 1,235, 1,180 |
| First-hop landing error, median / p90 | 26 / 36, 26 / 37 | 25 / 36, 25 / 37 |
| Falls / kills | 2 / 82, 7 / 83 | 3 / 80, 1 / 78 |
| Captures | 5, 4 | 2, 6 |

Open: the unstick still fails in places (v-on2 304-307 s: client 5 against 4, four tries, three on one heading). No
human client or listen server was tried.
