# A chaser stuck beside its dropped flag (2026-12-24)

lune_12, 0:29 to 0:38: Lune kills the carrier, goes for the dropped flag and stands 44 u from it for 8 s with the keys forward, then dies.

**Cause.** The flag lay at 1263,2147, just past a door post; Lune stood at 1263,2191 against the post. From 72 u a defender walks
straight at a flag, whatever is between. An item is picked up within 36 u in y, and the post held her at 44.

**Fix, `bot_defenderTouchCell 1` (default 0).** If a player's box can't go straight to a flag at rest, the bot goes to the graph cell
beside the flag from which it touches it, the one with the shortest route, by the route and not straight. The cell is chosen again
every 0.5 s.

**Check.** A throwaway build put a flag at that spot and Lune at four spots around the post, in two one-minute worlds each way:

| | stuck for 5 s | returned | mean time when returned |
|---|---|---|---|
| off | 6 | 4 | 1.0 s |
| on | 0 | 23 | 0.4 s |

Left out: tries over within one tick (the staging, not a walk; 7 off, 73 on), and one try each way in which Lune was busy elsewhere for
over 12 s. No normal full match was run with it. In the last eight 8-minute matches this corner did not come up; it is rare.

**Not fixed.** Those matches have 4 other stalls of 1.3 to 4.7 s in 326 trips to a dropped flag, all with the bot on the upper floor and
the flag below. In the longest (ib-m3, 1:39) the searches for a way to drop down failed one after another.
