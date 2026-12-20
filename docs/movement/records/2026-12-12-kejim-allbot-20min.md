# Kejim all-bot 20-minute game (2026-12-12)

Owner ask: "run an all bot kejim 20min game and then we study results". Install 182's module and `bot2-server/kejim.cfg`,
the owner's learned graph (1,646 edges) as seed, an eighth bot (`adddefender red camper`) in the owner's slot. Worlds in
`.codex-research/bot2-kejim-master-20261211/`: g20 (installed module), g20b (build -o: + `bot_keepAddedTeam 1`).

## Teams were wrong in g20 (and in every earlier all-bot world)

Stock `ClientBegin` (g_client.c) moves a bot to `PickTeam(-1)` in team games, and `G_InitSessionData` auto-joins a bot
like a human when `g_teamAutoJoin` is 1 (SVF_BOT is not set yet there). Bots alternate by slot: 0,2,4,6 blue, 1,3,5,7
red, whatever `addrunner`/`adddefender` asked for. g20: both runners and both chasers blue, both defenders and campers
red; blue 20, red 0. The owner's 2026-12-12 game (owner in slot 3): red Defender, Runner2, Chaser2; blue Runner,
Chaser, Camper, Defender2. `bot_keepAddedTeam` (default 0) keeps the asked-for team in both places. g20b checked: red
Defender 1, Chaser 2, Runner2 4, Camper2 7; blue Runner 0, Camper 3, Defender2 5, Chaser2 6.

## g20b results (20 minutes)

- Captures 5 (Runner, blue) to 3 (Runner2, red). Flag grabs: Runner 30 red-flag touches, Runner2 25 blue-flag touches.
- Hops: 3,379 first-hop plans; landing error median 26 u, p90 36, over 64 u 25 of 2,695 (0.9%).
- Falls 24 of 278 kills (8.6 per 100; g20 32 of 263): Camper 6, Camper2 5, Runner2 4, Chaser 4, Defender 2, Chaser2 2,
  Runner 1. 23 `stuck_bail/floor_startsolid` releases (g20 6), none followed by a fall within 3 s.
- Team powers: Defender (red) 41 energize; Defender2 (blue) 64 energize, 18 heal. Light switches: Defender2 7, each
  back to dark at the next spawn; 6 of 7 for Runner (fc health 18-49, Force 83-100), 1 for Camper. 10 heals went to
  Runner (from 15 health to 65 in one case). Red's Defender never switched: Runner2 never met both conditions.
- Carrier exits: Runner 28 picks, 20 different cells, none used more than 4 times; Runner2 25 picks, 16 cells, max 3.
- Still 4 s or more: 37 periods, 292 s. Runners at the enemy stand waiting for a teammate's run (objective 3): Runner 8
  (58 s), Runner2 7 (56 s). Carriers on their own stand while their flag is away: 5 (43 s), plus Camper (blue) 12.7 s
  holding the red flag on the blue stand. Posted bots 16 periods (122 s), including Chaser (red) 12.4 s at 2435,5417
  in the blue base with no movement input (path from=to=864, no defender event): pacing did not reach it. No still
  period had movement input over half its samples (no body-push stalls).
- Server frames: game module mean 1.08 ms, p99 10 ms, 2,725 over 8 ms (1.8%), 40 over 25 ms, max 44; all game time.

## Follow-ups (same day)

- Owner: a runner waiting at the enemy stand "should take the medpack if they are low, get the repeater if they dont
  have it ... fight [the base defender] ... take shots [at the FC] but want to stay near flagstand":
  `bot_runnerCampWork`. World w1 (8 minutes, build -p): medpack 3, repeater 8, fight_defender 4, fight_fc 6 goals;
  Runner2 fired about 300 repeater shots at the carrier from 211-308 u without leaving the stand.
- The red Chaser's 13 s hold: its target switched from Runner (on the blue stand) to Chaser2, who had just taken the red
  flag at the red stand. The theft check read only the current target, so it missed the theft, lastSeen stayed on the
  blue stand, InterceptGoal had no route from there, and chase D's goal stayed the enemy stand; the flag-box keepout
  put it at the cell it stood on (route from=864 to=864). `bot_chaserTheftAnyCarrier` notices a theft whoever takes the
  flag; `bot_chaserLowHealth 50` fetches a health item within 1,500 u first. World w2 (10 minutes, build -q, all on):
  86 THEFT lines, 20 CHASE_HEALTH, 9 captures, 12 falls of 134 kills. The red Chaser held 4 s or more twice: 4.5 s at
  its own stand, and 5.3 s next to the blue stand after it killed the blue carrier there; its own flag lay dropped
  inside the blue flag box, which the keepout does not let it enter to return it (open).

- Owner 2026-12-12: "remove the chaser grabbing health thing": `bot_chaserLowHealth` removed from the code (build -r).
- `bot_chaserReturnInBox` (build -s): no keep-out for chase D while its own flag lies dropped in the box of an empty enemy stand. World w3 (12 minutes, installed cfg plus it): 16 chase-D returns started at a stand box (5 of them the red Chaser at the blue stand), red Chaser touched its flag 16 times, blue Chaser2 12; 8 captures, 13 falls of 176 kills.

## g20c: full 20 minutes, Install 184 settings plus bot_chaserReturnInBox (build -s)

- Captures 13 (Runner 5, Runner2 8). Falls 24 of 277 kills: Camper 11, Camper2 5, Runner2 3, Runner 2, Chaser 2,
  Defender2 1. Landing error over 128 u: 29 of 2,721 (g20b 16).
- Chaser self-kill resets (`bot_defenderReset 1`): 51 RESET lines; Chaser 23 and Chaser2 24 MOD_SUICIDE of 277
  deaths (g20b: 23 and 22).
- Camper (blue) falls: 7 of 11 from the lower floor under the red base (z 800-990: 400,-493; 591,-621; 394,-403;
  246,-1253; 437,-1091; 575,-1156; 463,-559) into the pit (z about 700). Camper2: 4 from the matching floor under the
  blue base (1974,4788; 2279,4707; 2228,5439; 2319,4779; 2353,4815).
- Frames: one 1,478 ms frame at 12:09:00 wall (level 787848) with sv 1,475 ms and the game 3 ms (engine-side, as the
  earlier 285/235 ms ones); two game-side 208 and 218 ms frames at level 608568 and 610920 ([FRAME] slow bot_ms 153
  and 0); 14 frames over 50 ms in all (g20b none), 64 over 25 ms.

## Hangs (owner: "profile 3 in detail ... put a player client simulated as well")

`.codex-research/bot2-kejim-master-20261211/hangs.py` runs a kejim.py world (7 bots, build -s, installed cfg plus
bot_chaserReturnInBox) with optional load: the installed client connected as a player (960x540, muted, private home,
idle), N CPU burners, a disk writer; `sampler.py` logs the server's page faults, CPU, working set and free RAM a second.
8 minutes each; server frames from com_speeds (after the first 400).

| world | load | frames | mean ms | >50 ms | max ms | free RAM |
|---|---|---|---|---|---|---|
| g20b (20 min) | bots only | 149,813 | 1.08 | 0 | 44 | not sampled |
| h1 | client | 52,528 | 2.74 | 88 | 5,911 | not sampled (Blender 20 GB) |
| h2 | client, 16 CPU burners | 23,345 | 16.11 | 186 | 14,495 | not sampled |
| h3 | disk writer (256 MB files, fsync) | 58,244 | 1.87 | 65 | 271 | not sampled |
| h4 | client | 58,711 | 1.73 | 19 | 286 | 0.4-13 GB |
| h5 | client, 16 burners, server above normal | 61,919 | 1.91 | 30 | 5,209 | not sampled |
| h6 | as h5 (working-set lock failed, error 5) | 65,718 | 1.36 | 4 | 150 | 18.7 GB min (Blender closed) |

- The long frames are game-module time (gm) with ordinary work: per wall second the log holds as many events as
  usual, over far fewer frames. h5's run of 1.4-5.2 s frames came in the first minute, while the client loaded.
- Above-normal priority restored the frame rate under CPU load (h2 23,345 frames, mean 16 ms; h5 61,919, 1.9 ms).
- The multi-second stalls left over track free RAM: h1/h5 ran with Blender holding about 20 GB (0.4-4 GB free seen),
  h6 with 18.7 GB free had none. The server keeps only 100-150 MB resident of 344 MB private.

## Camper pit falls (2026-12-19)

- The "lower floor" read was wrong: those z values were mid-fall samples. The falls start at the ledges in front of each base (about 100-700,-640 below red; 2170-2370,4480-4830 below blue). Causes in g20c: knocks, the walk brake (`floor_missing`) too late, hops, and idle pacing (blue Camper 4 of 11, at 224-269,-640: the side check looked 40 u out).
- `bot_defenderIdleStrafeFix` (build -t): the side is checked to 128 u in 32 u steps, both sides must pass, walk input 64. World g20d (20 minutes, Install 185 cfg plus it): falls 15 of 281 kills (g20c 24 of 277); Camper 0 (11), Camper2 5 (5), Runner 4, Runner2 2, one each Chaser, Chaser2, Defender, Defender2; no fall after pacing; 13 captures.
- Also fixed: 67 doubled line endings (CR CR LF) my 2026-12-12 additions left in bot2_defender.c.
- `bot_camperSpotClearance` (build -u): camp spots at least N cells from the graph edge. World g20e (as g20d plus clearance 3): falls 15 of 274 kills; campers 2 (g20d 5, g20c 16), Chaser2 6, Runner2 3, Defender 2, one each Camper, Chaser, Runner; 11 captures (13); camper takes 50 (46).
