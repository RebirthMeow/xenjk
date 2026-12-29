# Kejim: the flag carrier defends itself and stays alive (2026-12-21)

In a clip, red's runner carried a rocket launcher and never used it, and stood still on its stand at low health without a weapon
or Protect. A carrier whose own flag is away should avoid enemies and stay alive. The two new cvars are off unless set.

**Causes.** The runner's command had both attack buttons cleared every frame, so a carrier's only offence was the saber
at arm's length. With its own flag taken its goal was still its own stand, so it arrived and stood: 19 s in the clip, 15
of them on 2 health with 76-97 Force unspent. And `bot_runnerAbsorb 3` held the slot protect needs (`PROTECT_SKIP reason=absorb`).

**`bot_carrierFight 1`.** With the flag, shoots the nearest enemy in sight within 1,500 u: rocket from 240 u out,
flechette under 500 u, repeater, blaster; the pistol only while it evades. Only on the ground with no hop committed,
because a hop's view is its steering; the keys turn with the view. `Move_HoldSearch` keeps a hop from being committed on that frame.

**`bot_carrierEvade 1`.** With the own flag away and the carrier within 1,000 u of its stand: goes to a spot at the stand's
level away from the enemies it knows of (seen in the last 5 s, or within 700 u), out of their sight, by a route that
does not pass within 450 u of one, 3 cells or more from a ledge. Takes a medpack under 70 health and a gun, or
ammunition for one it has, unless an enemy is nearer to it.

**`bot_runnerAbsorb 3` changed.** Protect replaces absorb under fire, and absorb is not raised under 40 Force.

**Faults found on the way, fixed before the last four worlds.** A spot chosen again every 1.2 s under an enemy's eyes made it go
back and forth between two; it stood 20 s on the repeater with an empty repeater in hand (a gun already owned cannot be
taken again); absorb raised at 10 Force went out at once, four times in 6 s.

6-minute worlds, both runners, `seedtop2`. "Before" is y-1, y-2 (absorb 0) and x-abs1, x-abs2, y-abs1, y-abs2 (absorb 3) on
build -w; "after" is u-1 to u-4, the final build:

| | before (6 worlds) | after (4 worlds) |
| --- | --- | --- |
| Standing still while waiting at base, by world | 12-44% | 1-5% |
| Mean wait at base before it ended (capture, flag back, death) | 6.5 s | 10.7 s |
| Mean seconds holding the flag | 14.5 (11.0-18.7) | 17.8 (13.8-23.1) |
| Enemies killed by the runners | 9 (1.5 a world) | 26 (6.5) |
| Captures, both teams | 24 (4.0) | 15 (3.8) |

The kills and the standing still are clear. The time held leans the right way but the worlds overlap, and captures did
not change. The two groups are different builds, not one build with the cvars off and on. A carrier waiting is still
usually killed or relieved within about 10 s.

Earlier versions: `z-*`, `q-*`, `s-*`. 

## Alt fire: `bot_carrierFight 2`

The carrier always used primary fire. It now chooses as the defenders do, but with more care about hurting itself with splash.

- From the defenders: the expected damage a second of a mode (`Bot2_WeaponRate`, taken out of `ChooseWeapon` unchanged),
  splash only at a target on the floor when the shot lands, flechette alt within `bot_defenderFlechetteMax`.
- The carrier's own: only on the ground between hops; the primary of a gun it has when no splash qualifies; and no burst
  within its radius + 64 u of itself (a defender accepts one when the knock ends on floor), with the arc followed to the
  first thing it hits and the carrier's own motion counted.

First version (`a2-1` to `a2-4`): four self hits (1 to 12 health), each with repeater alt. The arc was checked along the ideal aim;
the view is a few degrees off it. It is now checked again along the view at the trigger.

| 4 worlds of 6 minutes each | primary only (u-*) | final (b2-*) |
| --- | --- | --- |
| Carrier hits on itself | none logged for (no such log) | 0 |
| Runner kills credited to repeater alt | 0 | 8 |
| Kills by the runners, saber left out | 26 | 27 |
| Mean seconds holding the flag | 17.8 (13.8-23.1) | 20.2 (15.3-30.8) |
| Captures, both teams | 15 | 18 |

Alt works and does not cost health; the other differences are within the spread. The flechette alt was never fired: its
128 u burst plus the margin leaves only 192-250 u. Clip test8_reze was recorded on the first version.
