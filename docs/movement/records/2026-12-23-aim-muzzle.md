# Shots aimed from the gun, not the eye: `bot_aimMuzzle` (2026-12-23)

Even with `bot_chaserAimExact 1` many of the chaser's shots miss. Three reasons, from the red chaser's 68 rockets in 4 matches
with exact aim (`whymiss.py`):
- **Up close, a fault.** The aim was solved from the eye, but a shot leaves the gun 12 u forward, 8 u right and 4 u down of it (a
  rocket; 4.5-6 right and 6 down for the other guns, `WP_MuzzlePoint`) and flies beside the line it was aimed along. Under 200 u, where the aim is
  at the body, 9 of 25 rockets hit directly; 9 of the others went at a target within 15 u of the forecast.
- **At 200-400 u, on purpose.** The aim is at the feet: 23 of 24 hurt, mostly for 50-60.
- **Past 400 u, dodging.** Half a second of flight, and the target a median of 46 u off its straight line by then.

`bot_aimMuzzle 1` (default 0) solves every aimed projectile from the gun (the view and the gun's place depend on each other: three rounds; from the
eye within 40 u). All bots use it, the flag carrier too.

A second fault showed in the first check: five rockets in a row at a runner standing at a stand 1,020-1,040 u away did nothing. A rocket is 6 u wide and
caught on the lip of the ramp, while the line-of-fire check was a line that cleared it by about 1 u. With the cvar a defender's
check is as wide as the rocket. The carrier's own check (`ai_bot2_objective.c`) is still a line from the eye.

Exact aim in every match, 4 matches of 8 minutes a row, the red chaser:

| | rockets under 200 u, direct | shots from 200 u that hurt: golan | rocket | kills a match |
|---|---|---|---|---|
| from the eye (hc-a, hd-a) | 9 of 25 | 52 of 61 | 38 of 43 | 6-14, mean 11.8 |
| from the gun (he) | 21 of 30 | 54 of 57 | 42 of 65 | 11-23, mean 16.3 |
| and the wider check (hf) | 24 of 36 | 76 of 89 | 37 of 53 | 14-24, mean 17.5 |

Fewer of the far rockets hurt from the gun than from the eye. More of them were fired from far: 34 and 25 past 400 u against 19, at 780-830 ms of
flight against 496, so the rows do not compare like with like there; not looked into further. Not tested with the human miss on.

## Half the built-in error (`bot_aimErrorScale 0.5`)

Half the wobble, with the other error sources on: `bot_chaserAimExact` off, `bot_aimErrorScale 0.5` (read by the flag carriers
too), `bot_aimMuzzle 1`,
4 matches (hg): 85 of the red chaser's 155 shots from 200 u hurt (55%), against 167 of 210 (80%) with exact aim (hf); kills a match 12-14
against 14-24. The full error with `bot_aimMuzzle` was not run; from the eye it was 49%.
