# Opening mines, base defender returns, runner pickups (2026-12-22)

Three questions: why the opening mines are late, whether the base defender can return its flag when the chaser is not closer, and
whether the runner can take shields, health or a gun close by without losing its strafe speed. Four a side on Kejim, two-minute worlds, 125 tick.

## Mines
With `bot_viewHuman 1`, `LayMines` pressed alt fire on the asked pitch while the shown view was still turning. The view held
the press back, and the defender waited 1,000 ms for a shot that never came, at each spot (and slid past the second).
It now presses again as soon as the gun is ready and nothing was fired; only with `bot_viewHuman`.

| | openings | both mines live before the flag was taken | second mine |
|---|---|---|---|
| before (qa) | 8 | 2 | 10.0 and 10.4 s, where it was in time |
| after (qc-qe, qh) | 26 | 25 | 7.1 to 8.8 s |

qc-3 repeated qc-2 and is left out. The miss (qh-2, blue): a runner took the trip mines first; the defender does not wait
for the 3 s respawn. An earlier note said five of eight openings had no mine: wrong, the first was laid in all eight and was
gone by the time the flag was taken.

## `bot_baseReturn 1` (default 0)
The base defender returns its dropped flag unless its chaser is alive and has the shorter route; once going it gives way only
to a chaser a quarter nearer. It may enter the flag's box and buy Speed meanwhile.
28 trips in 13 worlds; the flag was home at the end of 20.

## Runner pickups: tried, not kept
An item is taken only within 36 u of its height, so on foot or at a landing: a hop's arc passes over it.
- Route through the item: 0.3 to 3 s longer in 44 priced cases, one under 0.3 s, and it hopped over the item anyway.
- Hops aimed to land on it: in two one-minute worlds every one was refused (pad or hurt volume after the landing), fell, or
  left the graph. No pickup in any world.
