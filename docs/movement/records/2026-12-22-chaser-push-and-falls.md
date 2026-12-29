# Early chasers push, and what the falls were (2026-12-22)

Follows [lune-stuck](2026-12-22-lune-stuck.md). Everything defaults to off.

**Waiting at the intercept.** `bot_chaserInterceptPush 1`: a chaser early at its point goes on toward the carrier. Three causes:
- The point was recalculated every 500 ms but kept until the new one was 256 u off. Within 400 u, 48 u now counts.
- `bot_chaserInterceptPath` compared the graph's cost, a walk's, about half a chaser's speed, and refused points toward the
  carrier. It now uses the route's length at `bot_chaserSpeed`; a long way round is still refused.
- Where the carrier's route jumps, the first point on it is the landing, and the chaser stood there. It now goes up its own way
  toward the carrier: half of it, 384 u at most, not past a jump and not round a detour.

**Falls.** The eight chaser falls in 12 worlds (`p2` to `p5`): two hops bumped by a player in the air, two landings on a player's head, two walks
off a ledge by `bot_moveBodyUnstick` (floor checked 48 u out, 72 and 86 u travelled), two others (a hit; a sudden launch, cause not found).
None on the added hop. `bot_moveBodyUnstick 2` ends the step at 48 u or with a drop inside the stopping distance.

Check, 2-minute worlds. Standing during intercept, share of the time: 16% without today's fixes (`p7-4`, `p8-2..4`), 7% with
the final build (`pa-1..4`). Longest wait 7.8 s and 3.3 s; those left are mostly at a gap's edge.
Chaser falls: 5 in 16 worlds with `bot_moveBodyUnstick 2` (`p6` to `pa`, builds in between included), 4 in 12 without today's fixes. No difference
to see. Mid-air bumps and landings on heads are not addressed.
