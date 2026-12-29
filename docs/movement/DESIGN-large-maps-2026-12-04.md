# Bot2 on large maps (design, version 2, 2026-12-04) (outdated)

> **OUTDATED, kept for history.** This is a design from early December 2026, not how the bots work now. For that, read
> [How the bots think](../guide/bots-how-they-think.md) and
> [How the bots strafe jump](../guide/bot2-strafe-jumping.md).

The question: how do we get a bot working on a large map such as Beauclair (`w3_city`), playing
FFA, given that the current approach is (1) too slow, (2) does not strafe enough, and (3) needs a large per-map
bake.

Version 1 proposed: hop by default, steered by a clearance field; physics proofs only at hazards; a two-level
(region and portal) map built on demand on chunked collision; route planning on worker threads; a utility AI for
FFA. Two independent reviews said not to build it as written, for the same reasons.
Background: [POSTMORTEM-2026-11-25.md](POSTMORTEM-2026-11-25.md).

## 1. Facts (checked 2026-12-04)

- **Beauclair's collision is not chunked.** `zz_w3_city.pk3` holds one merged `maps/w3_city.bsp` of 1,564,732,592
  bytes and no `.chunks` manifest; the Beauclair build record says chunked collision was not needed
  (`docs/levelport-beauclair.md:52`). Chunk streaming belongs to the Watson builds. Version 1's region design,
  its risk 3 and its spike B addressed a problem Beauclair does not have.
- **Beauclair has no items.** Its entity override (`zz_w3_city_townsfolk.pk3`, `maps/w3_city.ent`) holds
  worldspawn, 16 `info_player_deathmatch` and 4 `misc_model_ghoul2`: no weapons, ammo, health or powerups.
- **Bot2 has never strafe-hopped on Beauclair.** Hop search runs only on a dedicated server
  (`MoveSearchGates`, `bot2_move.c:3643`), and `Play_Beauclair.bat` starts a listen server. The five `w3_city`
  graph caches hold only drop, jump and climb edges (1,115-1,466 / 1,254-1,698 / 84-122), with no hop or strafe
  edges.
- **The graph cap.** A flat 32-unit grid capped at 32,768 cells, 16,384 nodes and 131,072 edges
  (`bot2_graph.c:30-32`), plus a 1,024-cell path limit (`bot2_graph.h:15`) and cap-sized search arrays. All five
  Beauclair caches and the Watson slice hit the cell cap; one of three Kabuki caches does. Measured 2026-12-04: the
  capped graph covers about 12,600 x 13,800 u of a city about 36,000 u across, in 11-14 disconnected pieces.
- **Kejim's 94,711 edges are the bake.** The prepared seed holds 94,701 learned strafe edges and 10 pads. Kejim's
  ordinary cache, without that seed, has 90 edges.
- **Clearance already exists** (`cellClear`, `bot2_graph.c:1341`). The 2026-10-30 hop-room study found that
  node width, the longest straight run, and drops ahead predict hop flow, and that the wall-distance term goes
  negative once those are in (`records/2026-10-30-hop-room-offline.md:111-116`).
- **The turning limit.** In the air, acceleration is at most `1 * wishspeed * dt` (`PHYSICS.md:27`): 250 u/s² at
  wishspeed 250. So a bot at speed v cannot turn tighter than a radius of v²/250: 810 u at 450 u/s, 1,440 u at
  600 u/s. Stopping in the air takes about v²/500: 405 u at 450 u/s.
- **Bot cost stays off the client already.** With the bots in a hidden local server, 7 bots left the client's
  frame times unchanged (10-minute check, 2026-12-04; server p99 14-15 ms, worst 90 ms).

## 2. What version 1 got wrong, and what survives

**Wrong:**
- *A clearance test can decide that a hop chain fits.* The records say the opposite. What matters is the entry
  state (speed, heading, side) and whether the landing and its exit are reachable. In one record, a line 100 u off a
  wall in a 1,024-unit lane hit the wall on the second hop and landed at 45 u/s. Open-loop routes diverged within
  2 s at 16 u of cross-track offset (`records/2026-09-18-route-follower.md:34-45`).
- *Proofs only at hazards will be cheap.* On Kejim, 82% of cells are within one hop (256 u) of a drop (Fable's
  count). The proofs would run almost everywhere, and the spike would not test the claim.
- *A downward trace ahead catches lethal drops.* At speed, stopping takes about 400 u, so the decision has to be
  made before takeoff, not in the air.
- *Worker threads, regions and streaming are needed first.* The side process already keeps bot cost off the
  client. The graph build uses the engine trace throughout, so it cannot move to a worker as it stands. Beauclair
  is not chunked.
- *FFA is a utility AI away.* Beauclair has no items to fight over, and FFA combat is new work.

**Survives:**
- **The target is chaining.** In 12 stand runs, 107 of 227 landings broke the chain; 73 of those breaks came from
  a search that started on the landing frame (`records/2026-09-18-where-the-stand-time-goes.md:17-55`).
- **The cheap move:** on a long, straight, hazard-free run, jump again on landing without a search. Use geometry
  (straight run, node width, drops ahead) to choose where to try it, and keep the proof of landing and exit near
  drops.
- **A speed plan, not a clearance test:** the bot has to arrive at a bend at a speed whose turning radius fits,
  so it plans its speed down before bends and goals.

## 3. Revised path

Measure first, in cheap layers. Change the movement core only once the measurements say where the loss is. Every
step names a pass and a kill result, a cost cap, and tail-based gates (p99 and worst frame, not medians).

| Step | What | Pass | Kill / branch | Cost |
| --- | --- | --- | --- | --- |
| 0 | **Offline geometry read of `w3_city`** from the existing cache and BSP: node width, straight runs, drop heights (which are lethal), share of travel within one hop of a drop, and a kinematic estimate of reachable speed per route | A table per district: where hop chains could fit and how fast | The capped graph covers too little to read: go to step 1's raised-cap arm first | 1 session, no game |
| 1 | **Today's runner on Beauclair, side process.** Load `w3_city` in `xenjkded` (memory, load time, tick cost, graph build time). Run today's runner on a `bot_goalChain` route through one district; score with `tools/movement_uptime.py` (airborne share, chained distance, falls). A second arm raises the flat-grid caps for that run only. | Loads under the memory budget; the runner completes the route; numbers for hops, falls and cost | Does not load or does not finish: fix that before any movement design | 1 session, about 1 machine-hour |
| 2 | **Offline screen of a re-jump rule.** Take the retained launches and refusals (Kejim smoke worlds) and score a "re-jump on landing without search" rule against them: how often it would have jumped where the search refused (false-safe), and where it adds hops | False-safe rate near zero on refused lips; a clear gain in hops on straights | False-safe rate not near zero: the rule needs proof everywhere; stop here | 1 session, no game |
| 3 | **Re-jump law inside the current executor.** No search on qualifying landings; speed planned into bends with the v²/250 limit; proofs kept near drops; contact recovery kept. Test on Kejim and on the step 1 Beauclair route against today's runner, same seeds and starts. Fixtures: a long straight, a tight bend, a lip, a body bump. | Completed trips not lower; trip time better; chained distance per eligible distance up; falls per exposure not higher; no new death in a previously safe fixture | Any repeatable new fatality, or no gain after two variants | 2-3 sessions, 2-4 machine-hours |
| 4 | **FFA, first milestone: encounters, not items.** Pick one Beauclair district. Either place pickups in an entity override or declare a few contested targets. 2-4 bots that find an opponent, fight with one weapon, recover and re-engage. As a baseline, try stock JKA bots on a `.wnt` exported from the Bot2 graph (feasibility not checked). | Bots meet within a set time, fight, and recover; a person plays a short round and judges it | Encounters too rare or bots stuck: shrink the district | 2-4 sessions plus playtest time |
| 5 | **Graph reach (triggered by step 1: capped spawns had no path).** Raise the caps further, or add a coarse layer for long routes, or plan routes on a worker over an immutable graph. Each needs its measured trigger. | Every spawn reaches every district; frame tails no worse | - | Open |

### Results of steps 0 and 1 (2026-12-04)

Record: [2026-12-04-large-maps-step0-step1.md](records/2026-12-04-large-maps-step0-step1.md).

- **Step 0.** On Beauclair, 17-22% of the floor is within one hop of a real drop (over 64 u, or into the void),
  against Kejim's 82%. 31-35% of the floor qualifies for re-jump without search, against Kejim's 18%. In FFA a fall
  onto ground cannot kill: at most 96 HP. The capped graph covers the middle of the city in 11-14 disconnected pieces.
  The north district (x -2,048..1,024, y 4,096..6,144) is the best place to start.
- **Step 1.** The map loads in 13 s and the server holds 1.5 GB. Planned hops cover only 30-41% of the trip on the
  capped graph, peaking near 700 u/s with Force Speed. In the one loop that finished (53.7 s, 240 u/s average), 14 s
  went to two holds with no ground under the bot.
  - The capped graph left a spawn with no path to the route.
  - 8x caps join the city into one piece (99.9% of cells), are still capped, and overflow the fixed guide table,
    which froze one server.
  - What stops worlds outright: a recovery `hold` with no ground under the bot that never released (one world;
    the control released it after 6-8 s), circling with no replans on the 8x graph, and bot hitches of 0.5-0.9 s.
  - No deaths in any world.

**Repeat (four starts per arm, same day):** 4 of 12 worlds finished the loop (control 2 of 4, bigcaps2 1 of 4,
installed 1 of 4). Every unfinished world stopped where the walk refused a steep facet (`floor_steep`) between two
cells the graph had linked: the hold or the walk's brake then stood the bot there for good (7 worlds), or in a
`no_path` hold on the 8x graph (1).

**Fix:** the existing stuck bail also takes `floor_steep`, behind
`bot_moveSteepBail` (default 0, since `floor_steep` is also a momentum hazard), plus a guard so an overflowed guide
table no longer stalls the server. With the bail on, 4 of 4 worlds finished on the capped graph; 8x caps still
finish 1 of 4 (`no_path` holds) and need the larger guide table. Kejim showed no `floor_steep` refusal in a 6-minute
game, so the bail did not change it there.

**Graph reach (same branch):** the 8x graph's stops were the same class, a walk standing under its own target where
graph and collision disagree. A walk-stall release (`bot_moveWalkStall`, default 0) hops it free: with both releases
on, 4 of 4 worlds finished on the 8x graph (55-68 s). A cache capped below the running build's caps is now rebuilt,
so raising the caps needs no cache version bump (which would discard Kejim's seed). The caps themselves are still the
old ones in source.

**Graph storage per map :** cell and node storage is now sized per map; Kejim stays at its old
memory (326 MB) and w3_city builds a 262,144-cell graph that joins the city. 4 of 4 loops finished on it with both
releases on, 1 of 2 after the review fixes (the other stopped at the fixture's own start point).

**Step 2 (re-jump screen, [record](records/2026-12-04-rejump-screen.md)):** the heading-aware rule (R1) was never
false-safe: no qualified landing or search root was judged lethal straight ahead. But it qualifies about a sixth of
the sites the runner visits on Beauclair and none on Kejim (97% of Kejim landings are within a hop of a real drop).
The kill gate did not fire; the gain gate was not shown. The direction-free rule (R0) is ruled out: 232 Kejim search
roots it qualifies were judged lethal.

**Next, revised:** step 3 is now a small optional experiment on Beauclair, not the main lever. Open: whether to run
it or go to the FFA milestone (step 4); whether to turn `bot_moveSteepBail` and `bot_moveWalkStall` on by default
after a Kejim fall study.

## 4. Decisions this version leaves open

1. **District.** Which part of Beauclair first? Wide streets and squares suit hop chains best.
2. **Items.** May we add pickups to Beauclair's entity file for FFA, or should the first milestone use declared
   targets only?
3. **Combat scope.** One weapon first, saber and Force later, or saber first?
4. **Stock bots.** Is a stock-bot baseline on an exported waypoint file worth a session?

**Answers (2026-12-04), going to step 4:** the whole of Beauclair; every bot spawns with the rocket
launcher and 999 rockets; no stock-bot baseline; no items are added to the entity file. Step 3 is not run first.

## 5. FFA milestone plan (step 4, 2026-12-04)

Built on the per-map graph and both stall releases.

- **Role.** A new `ai_bot2_ffa.c` hunter, one state per client. The defender code keeps one global state and
  CTF errands, so it is not reused whole; its seams are: `MoveGuest` (the hunter runs the runner's searches and
  hops but writes nothing to the shared graph), `bot_defenderRetarget`-style goal hysteresis (a goal moved
  more than 64 u resets movement), the aim kernel (`Bot2_AimSolve`, `Bot2_AimHumanStep`) and the defender's
  key rotation, which keeps the movement's wish direction while the view aims.
- **Target.** The nearest live opponent, kept until another is clearly nearer. The hunter knows where
  opponents are (no search for unseen ones in this milestone); it shoots only one it can see.
- **Fire.** Rockets, primary, at the kernel's lead; no shot whose burst would reach the shooter, none while
  a committed hop sequence owns the view, none that would turn a grounded run backwards.
- **Loadout and items.** `bot_ffaLoadout 1`: every player spawns with the rocket launcher and 999 rockets
  (humans too, so everyone plays the same game), and a death drops nothing.
- **Setup.** `addffa <count>` (FFA only) adds `Hunter1_v2`.. bots with the play settings `addrunner` uses.
  A `w3_city` config for the bot server, beside `kejim.cfg`.
- **Pass.** In a bots-only world, bots find each other, fire, kill, respawn and re-engage, with frags spread
  over the bots and the frame cost recorded. Then a person plays a short round.

**First build (2026-12-04, [record](records/2026-12-04-ffa-milestone.md)):** hunters fight with rockets on the
whole uncapped city (781,957 cells, one component holding 13 of 16 spawns): 10 frags in 4 minutes, by all
four hunters, mean speed 175-313 u/s. But four fighting hunters cost 22-36 ms of bot time per 25 ms frame: every
orbit point is a new goal, and every goal restarts the searches and builds a whole-map guide. Open: how a hunter moves inside rocket range.

## 6. Hunter ideas from Quetoo (not decided, 2026-12-09)

Ideas only. Nothing here is built, measured or approved, and each one changes how bots play, so each needs a decision and a `bot_ffaBench` comparison first. The source is jdolan/quetoo at `07b24ca9e`. Line numbers on our side are from 2026-12-09.

- **Hearing and memory in place of knowing where everyone is.** The hunter picks the nearest opponent anywhere on the
  map today (section 5, "Target"). Quetoo's bots know only what they see, hear or feel. A sound marks an alert at
  its source for enemies within its range (`G_Ai_Hear`, `g_ai_main.c:4495`), and damage marks one at the attacker
  (`G_Ai_Damaged`). A lost target is kept for 750 ms, and after that the bot chases the last seen spot or
  investigates the alert, with a chance that rises with aggression. A player who has just spawned isn't targeted for
  3 s. For us, the last seen or heard spot becomes the held goal. That may also lower the frame cost above, because a
  remembered spot doesn't move the way an orbit point does.
- **Late reading of the target's motion.** `Shoot` (`ai_bot2_ffa.c:261`) passes the target's true current velocity to
  the lead, so a dodge is seen on the frame it happens; the 300 ms view lag hides only part of it. Quetoo aims from a
  perceived velocity that follows the real one with a 50 to 250 ms delay set by skill (`g_ai_combat.c:1311-1330`).
  Smoothing `t.velocity` per hunter the same way would make dodging pay. This is the main aim idea, a few lines.
- **A lead mistake that lasts the fight.** On each new target, draw a lead error (Quetoo: up to 30% for the weakest
  bot and 5% for the best, `g_ai_combat.c:369-370`) and keep it until the target changes. Today's lead is exact
  plus random noise.
- **Missing the first turn.** Start each new target with an error that is a share of the turn needed (Quetoo: 25%
  down to 8% by skill, `g_ai_combat.c:357-367`), so a 180-degree turn misses by more than a 10-degree one. Today
  `Bot2_AimHumanReset` starts every target from the same error state.
- **Perfect aim up close.** Under `FFA_CLOSE` (200 u) the hunter zeroes its lag, turn cap and error (`close` in
  `Shoot`, `ai_bot2_ffa.c:280`; the defender does the same at `bot2_defender.c:1739`). No human aims like that.
  Check whether the human aim study supports any close-range error before keeping it.
