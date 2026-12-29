# The chaser's hang-out, and three fixes from clip lune_25 (2026-12-27)

The outer edge of the golan platform is a better waiting spot for the chaser: people on the upper route have to pass it, and people
coming low can be seen from it.

**Spot.** `bot_chaserAmbushPosts` on Kejim is now that one place, (590, 928, 1808), and its mirror (2026, 3224, 1808) for blue, in place of
three posts each. It is 2,133 units from the stand. The post used in the clip was 2,740 out, past the 2,500 within which the chaser goes
after anybody: an attacker ran by at 55 units and it took up the chase 1.4 s later, from standing. It now moves about at the spot as
at every other post (`StandGoal`).

**Fixes** (`bot2_defender.c`, no settings):
- `ComesPast`: also after an enemy in sight, within 1,500 units, on its way to the stand and level with the chaser within 0.7 s.
- `FoughtSwitch`: the engage delay is kept for each enemy. A second enemy near for a moment had the whole 0.8 s wait start over on the
  carrier.
- At the end of its tail goal behind a carrier that circles its own stand it moves about instead of standing.

**Four ten-minute matches each** (before / after): turned back to an enemy within 0.9 s, delay started over 11 of 11 / 0 of 8
in one setup, 6 of 6 / 0 of 8 in the other. Seconds standing still at the hang-out 5 / 0 in both. Captures per 20 minutes
15.0 / 17.0 and 15.0 / 15.0; distance to the thief at the theft and chaser kills unchanged. In the first setup falls after a
hit went from 10 to 23 per 20 minutes, mostly runners and campers; in the second 10 and 9. Chasers' own deaths in the pits 2 / 6
and 2 / 4.

**How often it is there.** 1 to 2% of the time its flag is home. For half of it an enemy is already within 2,500 units of the stand and it
goes there; about 40% goes on fetching guns.

Runs `be-gun63` / `be-post64`, `gun63` / `post64`.
