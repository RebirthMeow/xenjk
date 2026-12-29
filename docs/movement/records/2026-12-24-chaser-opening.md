# The chaser's failed opening (2026-12-24)

Clip lune_17: Lune's start fails. From the tick log:

- 0:08: Judy passes 51 u away while Lune is nearly stopped after its own rocket's knock. Lune's goal is its own stand by its own fastest
  route: the lower ramp at x 950, not Judy's top route. No view for the last 2 s before the grab, one hop refused, 1 s of walking.
- 0:12.9: the theft, known, with Lune 570 u from the stand. No intercept and no tail was found, and the fallback goal was the enemy stand 6,700 u away.
  Judy stayed at the red stand another 1.5 s. Leaving, Lune took a charged pistol for 76.
- Five pulls missed; three at 0:20.3-0:21.3 took 36 Force to 1.

## `bot_chaserFollow 1` (default 0; 2 only logs when it would)

Before the grab, behind an attacker that passed it and will be at the stand first, the goal is 700 u ahead along that attacker's way to the stand.
3 s after each case, 4 matches each: off (it, value 2) 52 cases, target in view 77%, 0.4 shots; on (iu) 59 cases, 85%, 0.9 shots. Median distance after 3 s
782 and 654 u, but the cases began at 798 and 708. The flag was taken within the 3 s in 25% and 44%: no sign that it saves the flag.

## `bot_chaserThiefNear 1200` (default 0)

For 2.5 s after a theft, with no intercept and no tail, the goal is where the thief was last known, taken again every 500 ms.

| thefts with the chaser within 1200 u | off to the enemy stand | from the thief 2 s later (the others) |
|---|---|---|
| without (iq, ir) | 36 of 196 | 741, 835 u |
| with (it, iu) | 10 of 201 | 388, 564 u |

A first version moved the goal every frame with a carrier it heard, for as long as it was known: chasers stood still 47 s in 4 matches, against 13-18
without; with the version above 15 and 23.

Whole matches: chasers' kills 132 (it) and 108 (iu), falls 31 and 41; sets without either 92-109 and 29-33.
