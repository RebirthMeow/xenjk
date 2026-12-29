# Rockets by height and distance, and at high jumps (2026-12-24)

Four rockets fired at someone 1,000 u away and 116 u higher all missed: aiming up is the worst case. The one exception is a rocket at
someone in a high jump, which should be aimed for a direct hit.

## Where rockets hurt

Rockets of all defenders, chasers and campers in 52 fast 8-minute Kejim matches (gt to hg, mostly with the full built-in error), the share that did any
damage, by the horizontal distance and the shooter's height over the target when fired (count in brackets):

| shooter is | 200-400 u | 400-600 | 600-900 | 900+ |
|---|---|---|---|---|
| 60+ below | 62% (68) | 37% (41) | 17% (69) | 12% (77) |
| 20-60 below | 78% (94) | 56% (63) | 33% (24) | 17% (12) |
| level | 79% (446) | 73% (180) | 44% (52) | 42% (26) |
| 20-60 above | 81% (129) | 56% (61) | 37% (27) | 48% (23) |
| 60+ above | 74% (117) | 44% (71) | 37% (59) | 23% (64) |

`bot_aimRocketReach 1` (default 0): a rocket is fired within 400 u from 60 u or more below, 600 from 20-60 below, 900 otherwise. Past
that another gun is chosen, or the trigger waits (hold reason `reach`). The target's height is where it will be when the rocket arrives,
its landing height if it has landed by then. Defenders, chasers and campers (`bot2_defender.c`); not the flag carrier.

## High jumps

Before: of 26 rockets past 200 u at someone with 250 ms or more of the jump left on arrival, 3 hit directly (hc to hg).

How far a jump that peaks 100 u or more over the floor gets from the straight forecast (4 matches; the height is exact with gravity 750, and
9 u off after 0.6 s with the 800 the forecast used):

| ahead | sideways median, rising / top / falling | within 15 u |
|---|---|---|
| 0.2 s | 5 / 5 / 1 u | 97-99% |
| 0.4 s | 21 / 4 / 3 | 42 / 59 / 58% |
| 0.6 s | 31 / 25 / 45 | 36 / 49 / 34% |
| 0.8 s | 43 / 97 / 60 | 34 / 0 / 33% |

`bot_aimAirRocket MS` (default 0; 600 used, about 540 u): with the rocket already in hand, at a target whose arc peaks 100 u or more over the
floor and who is still more than 64 u up when the rocket arrives, within MS. It is aimed at the body, with no built-in miss and no old
sighting; the splash rule (`bot_aimGate`) and the reach rule do not apply. The wait before the first shot and the pace stay. A fall off a ledge
that high counts. The target's fall is forecast with the game's gravity, for every gun and the flag carrier too. FIRE lines carry `air=1`.

## Check

4 matches (hh) with both on against 4 without (hg), otherwise the same:

| | rockets | hurt | air rockets | direct |
|---|---|---|---|---|
| without | 264 | 181 (69%) | - | - |
| with | 203 | 155 (76%) | 8 | 4 |

Two of the five air rockets past 200 u hit directly, from 327 and 352 u. High jumps are rare: 78 of 2,238 times off the floor in one
match, all eight players, so two air rockets a match. The red chaser's kills were 13-18 a match against 12-14; too few matches to call.
