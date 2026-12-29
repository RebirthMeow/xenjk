# A 20-minute match, and what it showed

One 20-minute 4v4 bots-only match on `mp/ctf_kejim` with all of the bot systems on (`jx-m1`), read from its
tick log. Red won 16 to 12. Three faults, each fixed behind a setting (default 0), then four 8-minute matches (`jy-m`) against the four before (`jw-m`).

- `bot_defenderChaseDone 1`: a base defender chased to where it last saw the thief and stood there, up to 7 s, with the thief thousands of units
  away: about 30 s of the match for the two of them, 11 s of it without a gun. It is now done with the chase there, and does its other jobs until it sees the
  thief again. Standing there: 57 s in the four matches before, 0.5 s in the four after.
- `bot_defenderDropGone 1`: a chaser with only its pistol stood 7.6 s at the edge over a dropped gun at the bottom of the pit. A drop that lies, or is
  falling to, where nobody walks is not wanted. It happened once in the 20 minutes and not in the four matches.
- `bot_moveLeap 1`: a landing at 500-1000 u/s with no next hop ready was left to the walk's brake, which slid the bot over the next lip: one into the pit,
  one onto a ledge outside the graph, where it stood until the stranded kill. The brake is rolled out first and stands if it stops the bot; else the bot jumps
  to a landing the knock recovery's rollouts admit. In the four matches the brake was enough 1097 times and the bot leapt 8 times; none of the 8 fell. The
  two runners' change of role waits for the leap's end, since it starts the movement over.
- `bot_strandedKillMs 3000` (was 10000) in the match settings: a bot off the graph with no way back is out of it in 3 s.

Pit deaths of the six bots outside Reze and Judy: 22, against 23; 17 of them by an enemy's knock.

## The second one, with those fixes

`jz-m1`, 20 minutes: red 15, blue 5 (first written 18 and 8, see "Counting captures"). The three faults above did not come back (0
s at a stale last-seen spot, nobody over
the pit, no fall in 8 leaps). New ones, each behind a setting (default 0), then two 8-minute matches (`ka-m`) and, after a change to the first, one more (`kb-m1`):

- `bot_defenderGolanIn 1`: with only a golan, held past 300 u, the base defender and the camper paced to and fro 350-700 u from an enemy in sight without a
  shot (16 s, 12 s). After 1.5 s they walk in to 220 u, near their stand and on about the same level (140 u; 96 refused ramps and steps), with 40 health or
  more. Longest hold on guard or in a fight: 12 s before (16 with its gaps), 4.5 after; per 8 minutes 44, 25 and 31 s before, 25, 16 and 16 after. In `kb-m1` 9 of 10 walk-ins
  got a golan shot within 4 s. A chaser running after a carrier out of range still holds.
- `bot_runnerLostCamp 1`: with the enemy flag dropped out of reach the runner stood on the empty stand with its saber, twice for about 15 s, down from
  105 to 8 health and from 117 to 20. It camps the stand now (RunnerCamp), from spot to spot round it. Still on the empty stand: 14 s per 8 minutes, now 0.
- `bot_defenderWaitMax 3000`: a base defender with 45 health and a pistol stood 14 s on the spot of ammunition not back yet, its flag carried off. No more
  than 3 s of that with the flag away or an enemy in sight, for a chaser or camper at any time; and beside the spot, not to and fro over it. That was also the chaser that
  jittered 5 s on the rockets it had just taken. On such a spot: 30 s per 8 minutes, now 3, 0 and 0.

## The third one, with those fixes too

`kc-m1`, 20 minutes: red 14, blue 10 (first written 17 and 13). Held: nobody on an empty stand, 4 s per 8 minutes on empty item spots, longest golan hold 6.6 s (a chaser). Found, not fixed:

- An enemy within 200 u is ignored for a target over 400 u away: 105 s over the six defenders and campers (110 s in `jz-m1`), 32 spells over 1 s. At 7:28 Cloud
  (intercept, target the carrier 1000 u off) and Reze (retreat, target 5) stood body to body for 2.3 s, neither attacking the other.
- Chasers fire the rocket point blank, often after the 1.2 s hold of `bot_defenderStandoff`: 1113 damage to themselves (709 in `jz-m1`), 7 deaths by it, and twice (0:28, 7:08, at 35
  and 62 u) 44-46 health and thrown into the pit.
- Walked off a ledge at under 200 u/s: the carrier Power 1:44, Wesker 11:36.
- Judy stood 3.2 s, 70 u from a dropped gun it could not walk up to (11:48, `rearm`), an enemy 250-570 u away.

### The fixes (all default 0)

Six 10-minute matches: `ke` (first three), `kf` (and the first mine fix), `kg` (all of it).

- `bot_defenderNearFoe 1`: the close enemy is shot while the target is over 300 u away with no shot lined up; target, engage wait and way stay. Moments with an
  enemy within 200 u and the target over 400 u away: the close one hurt within 1.5 s in 8% (20 of 260: `jz-m1`, `kc-m1`), now 34% (113 of 336). No bodies standing together.
- `bot_moveObjectiveLip 1`: both slides at 1:44 and 11:36 were run-ups called off at the lip by a goal that moved over 64 u. The goal waits for the
  jump. None of that kind in the 60 minutes.
- `bot_defenderReachGiveup 1000`: an item within 128 u it cannot walk straight to is left after 1 s. Used once.
- `bot_moveMineFloor 1`, new: bots stood beside a laid mine at the stands ("floor_nonworld", "descent_cross_blocked"), in every match looked at: 7 s once,
  3.7 s with the flag at its own stand. A mine is now stepped over like a step. In the last 20 minutes one stop over 1 s was left (3.6 s).
- Chasers' own splash: no change. Chasers may shoot point blank.

Open: a hurt camper stands at its retreat spot, up to 15 s (`kg-m2` 4:55, `kh-m2` 9:16; 5.7 s in `jz-m1`).

`bot_chaserReturnInBox 2` (1 is what the game has): Lune, Wesker and Cloud stood 3-6 s near their own flags dropped on the slope around 640,-1475
(`kf-m2` 6:17). The ground there is an ordinary ramp; the other team's flag lay 20 u away, and base and chase keep out of its box. With both flags dropped side
by side the keep-out is off. Two 10-minute matches (`kh`) ran clean, but no two flags fell side by side in them: the case itself is not seen fixed yet.

## Counting captures

The log's `end=captured` was counted as captures here and in [the systems record](2026-12-25-bot-systems.md). It also ends a carry whose flag went home
because the carrier fell in the pit, so those counts are too high, for both sides of a comparison alike. `tools/bot_match.py` counts a capture when the flag
goes straight home from a carrier on its own stand.

## The five fixes in one run

`bot_match.py`, four 10-minute matches of the build before (`before196`), then four with the five settings above (`near21`); 40
game minutes in 4.4 and 4.5 minutes, no
crash or error. Per 20 minutes: enemies close by and not hurt 49 before, 25 after; flags lying dropped over 4 s at a time 121 s before, 15 after (both: no match of one
run reaches the other). Standing still 54 s before, 35 after, pressing keys and going nowhere 3.5 before, 11 after, golan held 95 and 126 s: within chance. Open: campers
press keys 2-7 s beside the item at 3199,5568 and its mirror -574,-1408 (`near21` m3 0:27, m2 7:06, m2 6:50).

`bot_defenderHeldGun 1` (default 0) is for that last one, and the 5.5 s of Cloud at the golan (`near21` m2 8:00): the gun was taken in passing, during a fight, and the
errand for it stayed open. The pad had it back 3 s later, and a pad never gives a gun already held (BG_CanItemBeGrabbed), so the bot stood on it until the giveup time or
until another bot took it. The errand now ends when the game would refuse the item. Four 10-minute matches (`held22`): used 18 times, no keys pressed in place, 0.5 s per 20 minutes on empty item spots (14 in `near21`).

`bot_moveOffReplan 1` (default 0): the runner Reze stood 28 s with no key pressed (`held22` m2 2:22). Two others had failed the jump of link 327, which switched it off for 30 s;
only the bot whose own try fails planned again, so Reze, whose route used the link already, walked to its takeoff and waited it out. A route with a link that is off is now
planned again at once. Four more matches with all seven settings (`off23`): used once, longest stand 5.7 s. Against the build
before, per 20 minutes: close enemies not hurt 25
(49), flags lying over 4 s 25 s (121), both past every match of the other run; the rest within chance. Open: hurt campers still stand up to 5 s at the retreat spot, and
the base defender pressed keys 2-4 s at 893,-1406 (`off23` m4 7:18, m1 6:09).

### The logs of `off23`, read through (fixed below)

No crash, engine error or suicide by the stranded rule. Found:
- An item taken out of sight while a bot is on its way: the known respawn passes, the item is not there, its return is unknown and counts as no wait, so WaitTooLong never
  ends it. Wesker stood on the empty mine pad (item 69) 4.3 s with 2 health (m4 7:18) and 2.3 s (m1 6:09).
- Hurt campers stand at the retreat spot: 3.4 to 5.4 s, five times.
- Lune stood 7 s at the enemy stand waiting for the carrier to come home, a rocket launcher in hand, the enemy base defender 230 to 620 u away (m1 6:19).
- Lune stood 5.7 s at 1274,2191,1368 in the middle: "descent_cross_blocked" on every way, with 72 health, while the carrier ran (m2 6:51). What blocked it is not known.

### Fixes for what those logs showed (all default 0)

- `bot_defenderWaitGone 1`: beside a spot whose item was due back and is not there, the errand ends (`WaitTooLong`).
- `bot_camperRetreatMove 1`: a hurt camper moves around its retreat spot (`CamperMove`).
- `bot_chaserTheirStandMove 1`: a chaser waiting at the enemy stand moves around it, as it does at its own.
- `bot_moveRecenter 1`: stopped with every way refused as blocked for 200 ms, the bot steps to the middle of its cell. Lune's 5.7 s stand was a stop a fraction of
  a unit behind a wall corner. In the first check (`stand24`) Lune stood 10.9 s in the middle of a cell by the red flag, so after 500 ms the bot now walks at the
  next point of its route at 0.6 speed, and hops from 1000 ms on. The one time that ran in `stand25` the obstacle was the map itself (hit 1022), not a mine.

4 x 10 minutes each, per 20 minutes, `off23` (before) | `stand24` | `stand25` (with the walk and hop):
standing still 56.8 | 29.4 | 31.5 s; path refused 2.8 | 6.2 | 0 s; waiting on an empty spot 9.9 | 1.5 | 0.6 s; own falls 0.5 | 1.5 | 1.0; no crash or error.
Close enemy not hurt within 1.5 s: 25 | 36 | 40.5 times. The added ones are chasers' (26, 49, 55 in 40 minutes; base defenders 24, 23, 26) and short: those over 0.7 s
are 20, 26, 25. Whether a setting here causes it is not known. A flag lay 30 s in m4 of `stand24`: it had fallen in the pit. Not looked into: Reze, carrying the
flag, stood 9.1 s in the red base (`stand25` m2 7:02, job evade, the nearest player 2624 u away).

### Another round, and four more reasons for standing still (`round26`, `near28`)

`round26` is the `stand25` build again. No crash or error. Close enemies not hurt: 26.5, so the 36 and 40.5 before it were chance. Fixed from its logs, all default 0:
- `bot_carrierTouch 1`: a carrier wanting a dropped gun stopped 54 u from it with its route done (Reze, 9.1 s, `stand25` m2 7:02). It walks the last steps straight,
  and leaves an item it has not got after 2 s beside it.
- `bot_moveObjectiveNear 1`: a goal that shifts by 64 u or less was not taken over. Reze stood 6 s on the blue stand where the flag had lain, 60 u from the flag back
  on its stand (`round26` m2 3:29). Standing at the old goal, the bot now takes the new one.
- `bot_camperRing 1`: a camper kept a spot beyond the ring its drift works in, and stood there 9 and 7 s (m3 4:32, m4 7:17).
- `bot_runnerCampMove 1`: a runner camping while its teammate carries goes from spot to spot instead of standing (10.5 s, m1 9:15).

4 x 10 minutes, per 20 minutes, `round26` | `near28` (all 15): standing 37.0 | 26.8 s, longest 10.5 | 4.2 s; own falls 4.0 | 3.5; close enemy not hurt 26.5 | 22.5.
CARRIER_LEAVES never fired. Own falls were 1.0 in `stand25` with the same build as `round26`; the falls are at different places and not looked into further.
Two of them: a runner at over 1,000 u/s loses its hop near 2320,3600 and drops in the pit (`round26` m4 1:49 and 2:37).

### The two runners that fell at 1,000 u/s were hit in the air (`fly29`)

Both had run into Cloud, the blue chaser, over the gap (`round26` m4, levels 116752 and 165088). The recovery search ran in that frame and was refused on
every heading by the body still touching; the next one came 200 ms later and the walk's brake flew the time between, at 10 u/s less each frame. A coast by hand from
the first one falls short as well (vy 843, about 400 u of the 750 left); the second comes about 20 u short.
`bot_moveContactFly 1` (default 0): after such a refusal the search runs again on the next frame, for up to 400 ms, and the bot flies on without the brake.
4 x 10 minutes each: mid-air collisions that got a landing, 48 of 51 (`fly29`) against 99 of 109 (`round26` and `near28` together); found inside
the first 200 ms after a refusal 10 against 0; deaths by falling within 4.5 s of one, 1 against 6. Collisions stood behind 11 of 97 falling deaths in `stand24` to
`near28`. Own falls 3.0 against 3.5 per 20 minutes: at different places, no common cause found.
