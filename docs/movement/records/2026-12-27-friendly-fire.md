# Friendly fire on: how much teammates hurt each other (2026-12-27)

Friendly fire is turned on to see how much there is and what needs fixing. Until now every bot test and clip
ran with `g_friendlyFire` 0, its default. `tools/fixtures/bot2/kejim.cfg` now sets 1.

Four ten-minute matches, same bots as `be-clear67` (nothing in them knows of friendly fire). Run `be-ff67`.

| health and armour lost to | lost | hits | deaths |
|---|---|---|---|
| enemies | 67,050 | 3,466 | 459 |
| teammates | 5,369 | 211 | 25 |
| oneself | 7,353 | 497 | 146 |

- Mines: 2,670 lost, 10 deaths. Of 72 mines that hurt a teammate a teammate was the nearest to 51, so most were set off by one: with
  friendly fire a teammate within 128 units sets off a mine. Chasers on their way to the stand 35, carriers in hiding 17.
- Guns and saber: 2,699 lost, 15 deaths; repeater alt splash 1,010, rocket splash 669, golan alt 343. 74 of 132 such shots hurt teammates only, 58 an enemy too.
- By role: base to chaser 2,636 (mostly mines), chaser to base 1,142. A teammate carrying the flag lost 766.
- Captures 14.5 per 20 minutes (15.0 off), kills 242 (231).

"Nearest" is read off the raw damage, so the split of who set a mine off is an estimate.

## Two fixes

Both work only with `g_friendlyFire` on.

- **Mines.** `Bot2_TeamMineBox` is the box around a team's mines (trigger 128, plus 24 to the sides). It is a forbidden volume for every
  teammate but the one who laid them (`ForbidMines` in `bot2_move.c`, the same means as the flag keep-out), and a defender's goal inside
  it moves to the nearest floor outside (`MineKeepOut`). It is off when the objective lies in it (a carrier coming in to capture), and for
  3 s when it leaves no route. A hiding carrier does not pick a spot inside (`CarrierSpot`).
- **Shots.** `Bot2_TeamHold`: the shot is followed to the first thing it hits. It is held if that is a teammate, or if the burst would hurt
  a teammate more than half as much as the enemy, kill one, or reach the one with the flag. A gun whose plain fire has no burst uses that.
  The tick log says `mate`. The charged pistol is held the same way.

Four ten-minute matches each. `be-ff68` had the two fixes without the `CarrierSpot` part: carriers chose spots inside
the mines and lost more to them than before. `be-ff70` has all of it.

| | before (`be-ff67`) | `be-ff68` | after (`be-ff70`) |
|---|---|---|---|
| lost to teammates | 5,369 | 3,140 | 2,299 |
| killed by teammates | 25 | 23 | 12 |
| of the loss, mines | 2,670 | 1,830 | 864 |
| mine hits on a teammate, a teammate the nearest (estimate) | 51 | 46 | 17 |
| shots that hurt only teammates | 74 | 51 | 52 |
| lost by a teammate carrying the flag | 766 | 1,192 | 317 |
| lost to enemies | 67,050 | 69,326 | 66,758 |
| captures, kills per 20 minutes | 14.5, 242 | 15.5, 244 | 20.0, 228.5 |

Seconds stopped with no way on: 3.8 before, 0 after. A flag lay dropped longer (53 s before, 113 after), which is inside the range of the
two runs before friendly fire (84 and 158).

Left: a carrier coming in to capture still sets off its own mines, since they stand round the flag. Four captures were met by them in
`be-ff70` and three of those carriers died. 

## Capturing through the team's own mines (2026-12-28)

Three ways to capture through them: somebody shoots the mines, an enemy who tries to grab the flag is left to die in them, or the
carrier dies running in while a base defender without an enemy on it picks the flag up and captures. With `g_friendlyFire` on
(`bot_captureMines`, `bot_captureGrab`,
both default 1):

- **Wait** (`CaptureWait`): the carrier circles outside the mines (`CarrierEvade`) for at most 4 s, while an enemy it can hear is nearer to
  them than it is, or until they are shot. It goes in with 150 health and armour, or with an enemy within 700. Under 75 it goes in only
  if the base is alive, within 700 of the stand and has no enemy within 700 (`Bot2_CaptureBaseFree`); otherwise it waits up to 9 s.
- **Shoot** (`Bot2_ShootMines`): base or carrier, standing for it. A shot mine keeps its full blast (below), so the shooter and
  teammates have to be 230 units off. The repeater's ball, else bolts.
- **Grab** (`CaptureGrab`): the base takes an enemy flag dropped within 900 of its own stand while its own is home, and caps it.
- The base lays no mines while its carrier is on the way in.

Four ten-minute matches each, friendly fire on. `be-ff71` was the first version: shots were taken walking and cleared nothing.

| | `be-ff70` (without) | `be-ff71` | `be-ff72` (final) |
|---|---|---|---|
| runs home with the own flag home, within 1,000 of the stand | 53 | 54 | 44 |
| captures (all four matches) | 40 | 28 | 30 |
| carriers killed there by their own mines | 3 | 1 | 1 |
| captured by the base with a flag dropped near home | not counted | 1 | 1 |
| times mines were shot by the carrier, by the base | - | 4, 0 | 1, 0 |

The captures differ by chance as much as by this: 14.5, 15.5, 20.0, 14.0 and 15.0 per 20 minutes over five runs, and mines were in the way
of only about eight runs home in 40 minutes. The one shot in `be-ff72` cleared the way and that carrier capped at full health.

### The base's shots (`be-ff77`)

A forced test (`bot_captureTest` 1, 2: as if a carrier were always coming in; 2 also with an enemy near the mines) showed the base aiming at
one mine for 5 s and firing at it without effect. `Bot2_AimSolveDirect` was given the mine as a target in the air: the aim point fell 3 to 6
units with the bolt's flight, below the floor, and bolts went in 10 to 30 units short. The mine is now a target at rest. The base also
stood inside the blast, and steps out of it first to the nearest floor with a mine in view (`CaptureStep`, job `clear_mines`). In the forced
test one pistol bolt from 241 to 308 units set a mine off and the base lost at most 11.

Four ten-minute matches, friendly fire on, without the test setting:

| | `be-ff72` | `be-ff77` |
|---|---|---|
| runs home with the own flag home, within 1,000 of the stand | 44 | 35 |
| captures (all four matches) | 30 | 27 |
| carriers killed there by their own mines | 1 | 0 |
| runs on which the carrier shot at the mines, and captured | 1, 1 | 4, 4 |
| lost by a teammate carrying the flag to teammates | 293 | 776 |
| lost to teammates, killed by teammates | 2,208, 10 | 2,240, 11 |

The base had two chances in these matches (3.5 and 1.8 s) and fired in neither. With an enemy in sight, at any distance, `Engage` calls
`Bot2_AimHumanReset` every frame its gun does not reach; that sets the hand's clock to now, so the step toward the mine had no time in it.
The first forced test had no enemy in view when it fired. The base now clears its mines before `Engage` runs (`be-ff78`): in the forced test
24 of 24 chances fired, 19 with an enemy in view.

`be-ff79`, four ten-minute matches without the test setting: 2 chances, 2 fired, both with an enemy in view; base lost 14 and 7. In both the
enemy took the own flag within 2 s, so neither carrier captured on that run: shot mines no longer guard the stand. 32 captures, 1 carrier killed
by its own mines on a run home, 1 capture by the base with a dropped flag, 2,078 lost to teammates (584 by a carrier), 12 killed.

### The mines stay up in a race to the flag (`be-ff81`)

In both `be-ff79` cases an enemy stood 909 and 959 from the stand with the carrier at 1,550 and 1,378. `Bot2_CaptureRaced`: base and carrier
do not shoot the mines while an enemy they know of (within bot_defenderHearRange of them) is nearer to the stand than the carrier plus 200.
The forced test still fired 18 of 18. Four ten-minute matches: the rule held a shot three times, each time the carrier's; the base had no
chance to shoot, so no case like the two above came up for it. One carrier shot the mines and captured. 31 captures.

Of the three held: once an enemy ran into the mines, lived and took the flag. Twice the carrier, with 87 and 91 health and an enemy
within 700, ran in and died in the mines (130 and 164 done). It counts on surviving from 75 (`CAPTURE_LOW`), which is too low with
three mines at full damage.
After the second of those deaths no living enemy was near, and the base picked the flag up at its own stand and captured. After the first an
enemy took the own flag 0.5 s later. Lost to teammates 2,822 (2,078 in `be-ff79`; one match of each run overlaps), killed by them 15 (12):
not explained, and not looked into.

## Full-strength mines, and playing round them (2026-12-28)

The cut to a shot mine's blast is removed, and the bots avoid mines and play round them. A mine shot by a player, or set off by
another player's mine, did a third of its damage over a third of its radius. The original
code did that for client 0 only, OpenJK (2013) for every client. Removed in `laserTrapDelayedExplode`. In four three-minute matches of
`x-ff87` 6 of 23 follow-on hits were over 35, the most the cut allowed; up to 52.

Lost to mines in 40 minutes (deaths), by whose mines and who was hit:

| | `be-ff79` | `be-ff81` | `be-ff85` | `be-ff86` | `be-ff87` |
|---|---|---|---|---|---|
| base, its own | 1,724 (10) | 1,480 (7) | 1,172 (4) | 788 (6) | 620 (4) |
| carrier, a teammate's | 499 (3) | 508 (4) | 441 (1) | 103 (0) | 332 (0) |
| camper, the enemy's | 1,953 (5) | 2,269 (10) | 2,069 (11) | 2,103 (5) | 2,036 (7) |
| chaser, the enemy's | 731 (4) | 627 (4) | 1,614 (5) | 1,405 (8) | 540 (1) |
| captures | 32 | 31 | 25 | 26 | 26 |

- `OwnBlast` (`bot_baseMineClear` 1): the base keeps 262 out of its own mines while an enemy is within 1,300 of the stand, or a mine is within
  1 s of its 30 s end.
- `CampClear` (`bot_campMines` 1): the camper shoots the enemy's mines on its way to the flag; 13 to 20 times in 40 minutes. What it lost while
  taking the flag went from about 1,150 to about 500; its loss to mines in all did not change.
- A carrier counts a teammate's mines for Protect (a hit costs .33 with it, 153 hits; 1.0 without, 101), and `CaptureWait` weighs its health
  against the number of mines (65, 125, 170; .4 of it with Protect and 40 Force) instead of a fixed 75 and 150.
- `Bot2_FoeMineBox` (`bot_chaserFoeMines` 1): from `be-ff87`. Chasers ran through the enemy's mines after a carrier waiting outside them.

Captures: 77 in the three runs with this, 63 in the two before, that is 25.7 against 31.5 a run; 27 to 32 in the earlier runs. Both teams alike,
so a base that lives longer is a likely reason, not shown.
