# The saber in a chase (2026-12-27)

In a clip a base twice put its saber away beside the thief for a repeater with 6 rounds, and 8 s of swinging did 17 damage.

**The empty gun.** The saber walk (`Melee`) lets go for a moment when the target is out of sight or the bot is off the ground. The frame
then went back to the loadout gun, shots in it or not. `HoldWeapon`: with no gun that can shoot, the saber stays in hand.

**The swings.** The saber reaches 60 units, middle to middle. Eight matches (`merge59-kejim`, `leash60`), raw damage per second of swinging at
an enemy with a saber: 24 to 56 within 40, 19 to 27 at 40 to 60, 6 or less past 60. 37 of the 60 s of swinging were at 60 to 100, most of it
behind the target. Thief and base both run on Speed, so it never closed, and in reach it circled, which costs headway.
Now: behind a target running away it goes straight at it, and from 90 units it takes the charged pistol, which a saber does not block from
behind (back to the saber within 60).

`saber61`, four 10-minute Kejim matches: swinging out of reach fell from 37 s in eight matches to 6.6 s in four, a third of what it was; damage per second in
reach at 40 to 60 is 43 to 47. No saber put away for a gun without the ammunition (one in each of the two runs before). The pistol did 2,217 raw damage
to carriers, against 2,963 and 1,757 before: the change stops wasted swings, it is not shown to kill more.

## What the base rule costs

`saber61-chase` is the same build with `bot_baseCarrierLeash 0` (the base chases as before). Captures per 20 minutes, both teams:

| base stays with its carrier | base chases |
|---|---|
| `leash60` 12 12 16 10, `saber61` 10 12 10 10: mean 11.5 | `merge59-kejim` 12 20 20 18, `saber61-chase` 18 14 12 16: mean 16.3 |

Eight matches a side; unlikely to be chance. Carriers that fell to their death with an enemy base or chaser credited, eight matches: 4 with
the rule (all the chaser's), 14 without (10 the chaser's, 4 the base's). (The first version said 8 and 28: it divided the fall damage by
3,500, and a fall counts 6,999.)

A middle version, tried and dropped: the base stays only while its chaser is alive (`stay62`, `stay62b`). Captures 14 16 12 14 and
8 14 14 8, mean 12.5; 11 such falls, all the chaser's. Not told apart from always staying (11.5), and the base still knocked nobody down: the chaser is
alive most of the time, so the base seldom goes. The code is not in the tree.
