# Kejim: the chasers' guns, no reset in the opening, mines under pressure (2026-12-22)

How people open: the base defender lays mines, then takes the heavy repeater if there is time; the
chaser goes for the rocket, its ammo and the golan. In the `m-*` worlds one chaser took the repeater at 2.5-3.0 s in every
start and neither fetched a rocket. Default off.

- `bot_chaserGuns 1`: a chaser that is not chasing fetches the golan and the rocket launcher it does not own, from up to
  2600 u of its post (its own launcher is 2360-2400 away), tops up rocket ammunition under six, and leaves the repeater.
  Chasing unarmed it still takes any gun. Within 600 u of the gun it takes it before turning after a runner whose flag
  is still home. No self-kill reset on that trip and the 8 s after it, which would throw the guns away.
- `bot_defenderResetHold 15000`: no self-kill reset in the first 15 s of the match.
- `bot_baseOpening`: in the `p-*` worlds five of six base defenders laid no mine: they stood by their spots with the mines
  in hand, but laying stopped with a runner within 1200 u of the stand, and the runners came earlier. In the opening it is now
  400 u, and laying comes before the block.

Checks. `m-*` four 6-minute worlds before; `p-*` with the chaser changes, without the mine fix, three distinct worlds (`p-4`
replayed `p-1` exactly); `r-*` eight 30 s openings on the final code.

| | before (m) | chaser guns (p) |
| --- | --- | --- |
| Rocket launchers taken by chasers, per match | 0.8 | 5.0 |
| Chaser rocket kills, per match | 1.3 | 2.7 |
| Chaser kills, per match | 14.3 | 10.0 |
| Chaser deaths, per match | 22.8 | 19.0 |
| Chaser self-kill resets, per match | 12.5 | 7.0 |
| Captures, both teams, per match | 3.3 | 5.0 |

`r-*`: both mines down in 16 of 16 openings, 7.1-8.7 s after the start; 16 of 16 chasers had the golan by 5.6 s and 13 of 16
the rocket launcher by 10.9 s. No full-length worlds ran on the final code.

Open: chasers killed less with these guns in this small sample.

## Why chasers hold their fire on a carrier (same day)

Lune followed the carrier from 14.4 s to 34 s in the shared clip with three rockets and fired the first at 34 s. Four
3-minute worlds with `bot_defenderCarryLog 1` (`c-*`, final code), chaser samples every 250 ms of a carry, chaser alive: the
carrier was in sight in 1925 of 3780. Of those, 921 were beyond 1000 u (629 out of the 1500 u range). Within 1000 u (1004):
turning for its movement 259, the splash gate 206 (`bot_aimGate 2`: no splash shot when the target covers more than the
splash radius during the flight), the engage delay 157 (`bot_aimEngageMs`, default 1200), a throw's hand extend 105, a weapon
switch 80, blocked 38, the rest smaller. Half the stretches in sight were 1.0 s or shorter, under the 1.2 s delay, which restarts
at every loss of sight, weapon switch or throw because `bot_aimEngageGraceMs` is 0.

Test, settings only, two worlds each: `e-*` engage 400 ms with 1000 ms grace; `g-*` also `bot_aimReach 2.5`. Per world: chaser
shots 21.5 (c), 26.5 (e), 29.5 (g); hits on carriers by all defenders 258, 380, 386; chaser kills 7.0, 5.5, 8.0. The settings
reach every defender, not only chasers. Nothing adopted.

## Engage wait 0.8 s (same day)

`bot_aimEngageMs 800`, run with `bot_aimEngageGraceMs 1000`, settings only, every defender role. Four 3-minute worlds
`i8-1..4`, same binary and other settings as `c-*`. Per world, 1.2 s (`c`, 4 worlds) / 0.8 s (`i8`, 4) / 0.4 s (`e`, 2): chaser
shots 21.5 / 15 / 26.5; hits on carriers by all defenders 258 / 227 / 380; chaser kills 7.0 / 4.5 / 5.5. Within 1000 u of a
carrier in sight, the wait held the shot in 70 of 830 samples (8%) against 157 of 1004 (16%) at 1.2 s, while the splash gate held
290 of 830 (35%) against 206 (21%). So the wait binds half as often but no gain in shots, hits or kills showed; the samples are
small and worlds vary, so it does not show a loss either. In the video match settings (`match.py`); the code default stays 1200.

## The hop from the rocket ammo to the launcher (same day)

The chaser can jump from the rocket ammo to the launcher. On Kejim each side's launcher stands on a platform (floor 1888) across a
pit from its rocket ammo (floor 1808): 80 u up, about 240 u of pit. An ordinary tap hop at 425 u/s clears it with no Force. The
chaser took golan, the launcher by the ramp round the side, then went back for the ammo: in the shared clip launcher at 8.9 s,
ammo at 13.7 s.

- `bot_chaserGuns 2`: as 1, and with no launcher and no rockets the rocket ammo within 600 u of a launcher is wanted first (it
  lies on the way from the golan); after a pickup the next gun is chosen at once instead of up to 0.4 s later.
- `bot_moveArriveHop 1` (default 0): a graph edge's hop that lands and then stands within 24 u of the objective is admitted. It
  was refused as `no_onward`, because the walk stops at the launcher before covering 128 u from the landing.
- Six jump edges in the Kejim graph seed (three a side, mirrored), written by `addjump.py` into `seedjump/`. The native scan had
  none here. The edges are open to every bot; the cvars stay at 0 by default.

Check: 1-minute worlds `j-5..8`: 8 of 8 opening jumps made, ammo at 6.2-7.6 s, both by about 7.0-8.6 s. 3-minute worlds
`j3-1..4`: 15 more jumps, 14 landed, the last cut off by the end of the match. Chasers fell to their deaths 4 times in those four
worlds (0 in `i8`, 2 in `c`); none was at this jump (one a throw mid-flight, the others elsewhere). `j-1..4` ran unfinished code.
