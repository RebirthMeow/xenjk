# Step 2: offline screen of re-jump on landing without a search (2026-12-04)

Step 2 of [DESIGN-large-maps-2026-12-04.md](../DESIGN-large-maps-2026-12-04.md). No game ran.

## What was scored

Two samples, both from the logged straight-hop searches and their candidates (`[SPIKE]`): every **landing** whose
first straight-hop search (same client, on the ground, within 150 ms of the `land` event) was logged, and every
grounded straight-hop **search root** anywhere on the route. Counts are given raw and as distinct sites (64 u cell
and 30-degree heading bin), since stalled and repeated worlds pass the same places many times.

- **Kejim:** the 11 retained 64-bit smoke worlds of 2026-12-03 (7 bots each), 12,271
  landings, each against its own world's graph cache.
- **Beauclair:** today's 40 step-1 worlds (one runner, the north-district loop), 418 landings, each against the graph
  it ran on (capped, 8x or per-map).

Two rules, fixed in the script before any scoring:

- **R1 (heading-aware):** march along the velocity heading for max(760 u, two hops at the landing speed). Every 16 u
  the path and the columns 64 u to either side must have graph floor within a step of the last, and every such cell
  must be more than one hop (8 link steps) from a real drop (step 0's definition: over 64 u, or no floor below).
- **R0 (step 0, direction-free):** the landing cell lies on a straight run of 760 u or more, 128 u or wider, more than
  one hop from a real drop.

Truth is the search's own verdict on its straight-ahead candidate (no run-up, `r0 = 0`; smallest heading offset
`d0`; fewest hops), with the forecast's stop flags (`unsupported`, the rollout's refusal flags):
**lethal** = `fell` (a drop over 256 u), `lip`, or a forecast stopped by a hurt trigger, liquid or fall damage;
**bump** = stopped by a solid or a body; **safe** = admitted, or judged flyable but not chosen (slower, no onward
step, rerouted, ...); **other** = no_path, miss, corridor, off_graph and the like.

## Results

| | Kejim | Beauclair (capped graphs) | Beauclair (larger graphs) |
| --- | --- | --- | --- |
| Landings (sites) | 12,271 (2,670) | 172 (120) | 246 (186) |
| Search roots (sites) | 47,888 (5,501) | 1,346 (194) | 3,017 (497) |
| Search roots judged lethal | 10,521 | 16 | 28 |
| **R1** qualifies: landing sites | 0 | 21 (18%) | 21 (11%) |
| **R1** qualifies: root sites | 0 | 28 (14%) | 83 (17%) |
| **R1** false-safe (straight-ahead lethal), roots | 0 | 0 | 0 |
| R1 roots where another candidate was lethal | 0 | 0 | 8 |
| R0 qualifies: root sites | 250 (5%) | 128 (66%) | 294 (59%) |
| **R0** false-safe, roots (sites) | **232 (81)** | 0 | 7 (6) |
| R0 roots where any candidate was lethal | 837 of 1,704 | 1 | 32 |

- **R1 is safe where it applies.** None of the 444 Beauclair search roots it qualifies (108 sites) was judged lethal
  straight ahead, and it excludes all 44 roots the searches judged lethal there. On Kejim it qualifies nothing:
  97% of landings are within one hop of a real drop, and in the one world checked in detail
  (`full-41-a`) the other 3% meet one within 200 u. So the false-safe gate
  was never tested against Kejim's hazards: R1 avoids them by never applying there.
- **R0 is ruled out.** Ignoring heading, it would jump on 232 Kejim roots (81 sites) the search judged lethal
  straight ahead; a clearance test cannot decide a hop, as version 1's reviewers said.
- **How much R1 could add.** It qualifies 11-18% of the Beauclair sites the runner lands on or searches from, and
  none on Kejim. At landings, a launch followed within 1 s in 213 of 418 Beauclair landings (51%); of the 51
  landings R1 qualifies, 21 had no launch within 1 s (37 within 300 ms). Those are first-order additions only: each
  added hop makes a new landing, and chains are not counted.
- Why R1 rejects Beauclair landings: the floor 64 u to the side runs out along the path (206 of 418: streets, curbs
  and stairs narrower than 128 u or stepped), the landing is within a hop of a real drop (83), a drop beside or ahead
  (65), no floor ahead (13). The median clear run ahead of a landing is 160 u; a quarter have 512 u or more.
  Exploratory only (`variant-side32.json`, decided after seeing these numbers): with a 32 u side check, R1 qualifies
  148 of 418 landings, still none lethal, 106 without a launch within 300 ms.

## Verdict against the design's gates

- **Kill gate (false-safe not near zero):** did not fire: 0 false-safe at every qualified landing and root. Its power
  is limited: Beauclair has 44 lethal roots in all, and on Kejim the rule never applies.
- **Pass gate (a clear gain in hops on straights):** not shown. R1 applies to about a sixth of Beauclair's visited
  sites and to none of Kejim's; the first-order gain is 21 landings in 418 without a launch within 1 s.

So the cheap re-jump is safe but narrow: it can only help on Beauclair-like open maps, on about a sixth of the
places the runner goes. Step 3 (the re-jump law in the executor) would be a small, low-risk experiment there, not
the main lever for "strafes more".
