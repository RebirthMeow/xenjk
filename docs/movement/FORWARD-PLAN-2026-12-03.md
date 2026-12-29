# Bot2 forward plan (final, 2026-12-03) (outdated)

> **OUTDATED, kept for history.** This is a plan from early December 2026, not how the bots work now. For that, read
> [How the bots think](../guide/bots-how-they-think.md) and
> [How the bots strafe jump](../guide/bot2-strafe-jumping.md).

Nothing in this plan has been launched or built. It rests on three inputs:

- the postmortem: [POSTMORTEM-2026-11-25.md](POSTMORTEM-2026-11-25.md);
- two independent read-only reviews of it, written from the same brief, neither reading the other:
  - Fable 5.2, high effort: `postmortem-review-20261203/FABLE_REPORT.md`
  - Codex Astra 6.2, high effort: `postmortem-review-20261203/CODEX_ASTRA_REPORT.md`
  - the brief: `postmortem-review-20261203/BRIEF.md`;
- the owner's answer of 2026-12-03, quoted in section 2;
- a third review of this plan, which the owner passed on as a perspective, not a ruling. It is summarised in
  `postmortem-review-20261203/THIRD_REVIEW.md`. What I checked and took from it is in section 5.

## 1. What the reviews found

### Checked by me against the code or records

- **Hop search runs only on a dedicated server.**
  - `MoveSearchGates` returns `dedicated.integer && ...` (`codemp/game/bot2_move.c:3643`).
  - When that gate fails, the Pmove-boundary hook returns before any discovery (`bot2_move.c:8235`).
  - Every installed `Play_*.bat`, and `launch_ctf_kejim.bat`, starts a listen server (`+devmap` in the client, `dedicated 0`). Bots added in the owner's own game therefore walk their routes and never strafe-hop.
  - The only local mode in which they hop is `tools/play_vs_runner.py`. It runs the bots in a separate `openjkded` on 127.0.0.1 (`tools/play_vs_runner.py:145`) from a research fixture build, with map data from the local research folder.
  - The postmortem misses this. Its M0 ("0 against 7 bots") would have measured walking bots.
- **Independent search came close to 15 s.**
  - At skill 100 with the library off, the four pinned classes ran 11,650 / 15,925 / 14,325 / 16,175 ms, a median of about 15,125 (`records/2026-09-26-gates-current-defaults.md:36`).
  - The skill-90 default moved the control median to 17,737.5 (`records/2026-09-26-strafe-skill.md:58`).
  - The speed goal was therefore lost mostly to the skill-90 choice and to how candidates are ranked, not to search being incapable.
  - The postmortem's "never reached about 15 s" is wrong as stated. M2's question, whether a 15 s chain exists, is already answered: yes.

### Reported by both reviewers, not re-checked by me

- **The 26.8-to-0 win compares team layers, not movement.** Both sides moved with the new movement code, and the legacy side kept a test self-kill.
- **The capture statistics are mislabelled.**
  - `laps_compare.py` uses unpaired Welch errors, not paired ones.
  - The per-world SD is about 1.1 captures (Fable's figure). The postmortem calls 1.5 a paired SD, which it is not.
  - "About 200 worlds per arm to detect a 0.3 effect" holds roughly.
  - Several arms did close as "no change within 15%". The arms that never decided were the 16-20 seed ones.
- **Two figures are wrong or misread.**
  - "378-420 against 394-532 u/s" is in no record; Fable traced it to an agent memory note.
  - "74% of rollout work committed nothing" is 41% on slow frames. The candidates failed safety checks, so the figure is not evidence of plans and execution disagreeing.
- **Root cause 1 is true in the code, but it explains frame cost, not speed.**
  - The forecast overwrites `level.time`, the Pmove globals and the live entity's animation.
  - `SearchChunkWith` installs predicted state on the live bot.
  - One bot met the frame budget and still ran 16-18 s.
- **The re-entrant kernel (M1) is bigger than the postmortem says.**
  - It means a second build of about 27,500 lines of `bg_*` and about 8,000 of `cm_*`.
  - Collision now streams in chunks (`cm_chunk.cpp`), so "a copy of the collision world" does not fit chunked maps.
- **In-flight pre-search already exists** (`bot2_move.c:7136-7153`).
  - In one Dantooine 4v4 it served 775 of 4,201 searches. The rest were not ready, or failed validation because bodies and missiles had moved.
  - A worker planner with fixed-latency commits would inherit that failure mode.
- **Following stored chains is the redesign's untested assumption.**
  - Chains are very sensitive to the start state. One world at 15,975 ms ran 18,675 when run alone.
  - "No rollouts on the game thread" reverses the adopted rule that the committed manoeuvre is validated from the live state (`LESSONS.md:281-285`).

### Where the reviewers agree

1. Measure local play first, with bots that actually hop.
2. Start with Kejim; add Dantooine only after something passes.
3. Build no standalone kernel and no offline baker yet.
4. Drop M2.
5. Give every step a kill criterion and a cap on machine hours. Name the effect size and seed count before any arm.
6. Use capture arms last, after per-event counts, stand times and replay identity.

### Where they differ (ruled in section 2)

- **Codex: retrieve and validate.** Take a known-good candidate from the library, check it against the live state, and keep live search as the oracle on a bounded budget.
- **Fable: an in-process value table.**
  - Bake the onward value of each landing state headless with the existing forecast (`bot_moveExplore`), and use it to rank the candidates the live judge already admits.
  - Judge team results with arm-against-control matches (sides swapped, scored on the capture differential) instead of mirror worlds.

## 2. Owner decisions and tie-break rulings

**Launch mode (2026-12-03):** the first goal is that it runs locally; a listen server or a hidden side process are both fine.

**Owner, 2026-12-03:** Fable's final review is the tie-breaker and overrules the other reviewers
(`postmortem-review-20261203/FABLE_FINAL.md`). Its rulings, as now applied to this plan:

| Point | Ruling |
| --- | --- |
| Listen server or side process | Side process. Listen-server search is not pursued now. |
| Does step 1 touch bot code | No code and no game build: the installed `jampgamex86_64.dll` already has Bot2 through 438291cc. |
| Server binary | `openjkded.x86_64.exe` built from master and loading the installed game DLL. Fallback: a Win32 fixture build. |
| Launcher base | A `.bat` and one server cfg using `botat`, made from the retained `play_start.cfg`. Not `play_vs_runner.py`. |
| Rebuild the Kejim seed | No: it survives and has been copied (step 0). |
| Rebuild the decision library | No, and leave it off (`bot_moveTapeLibrary 0`). It is 8 tapes for one stand start and was off in every 4v4 world. |
| Retrieve-and-validate or value table | Neither first: cfg levers first, then the value table. Retrieval is rejected as a speed lever. |
| Skill 90 or 15 s | Closed: skill 90 for play; 15 s is a skill-100 reference only. |
| Frame limits (Codex or Fable) | Neither is a hard gate. Gate on server ticks, use client 1% low as a tripwire, and let the owner's play decide. |
| Step 2's arms | Side process only, 0 bots against 7. |
| Step 4 trigger | Only if the owner notices warps: ticks over 100 ms are already known to occur (4-7 a world). |
| Replay | Required only for changes claimed to be decision-identical, in bot-only worlds; never in play. |
| Funnel test | The third reviewer's split-axis version, parked under step 7. |
| Maps | Kejim first; Dantooine in the same session once Kejim's smoke passes. |
| Kernel, baker, M1, M2 | Parked. |
| Arm-against-control matches | Not funded: they need per-team cvars first. |

## 3. Plan

| Step | What | Pass | Kill / branch | Cost |
| --- | --- | --- | --- | --- |
| 0 | **Rescue the inputs. Done 2026-12-03.** Copied from play staging to `bot2-play-inputs-20261203/` (NOTES.md): the Kejim seed (sha256 3e5b1a9dda53..., matching `records/2026-09-22-seed-deaths-and-planner-reach.md:105`), its guide (identical to the repo fixture), the 2026-10-14 library, the Dantooine seed, bot files and the 4v4 `play_start.cfg`. `KEEP.txt` repaired. | Hash matches | - | done |
| 1 | **Launcher. Done, installed 2026-12-04** ([record](records/2026-12-03-local-launcher-smoke.md)). Build only the `openjkded.x86_64` target from master (`CMakeLists.txt:40, 180`; `codemp/CMakeLists.txt:674-766`); it was last built 2026-11-06 and may need fixes. Server home inside GameData (e.g. `GameData\bot2-server\base\`) with the seed, guide, bot files and cfg; `fs_basepath` on GameData so it loads the installed game DLL. Cfg from the retained `play_start.cfg`: no `g_randomSeed`, no `botplayrate`, `bot_moveTapeLibrary 0`, `sv_maxclients 8`, seven `botat` adds. The `.bat` copies the pristine seed in at every start, starts the server hidden, opens `bin64\xenjk.x86_64.exe +connect 127.0.0.1`, and ends the server when the client exits. **Smoke before the owner plays:** (a) one discarded warm-up world, then bot-only 8-bot worlds of 600 game seconds at `botplayrate 25`, two seeds each run twice. Declared beforehand: zero stalls and zero `setup_late_commands`; `[MOVE]` commits and hops nonzero for both runners; each seed's two runs identical by `tools/laps_identity.py`; captures within 4-12 a world; runner falls at most twice the 7-9 on record. (b) A client joins with a hero model and plays two minutes. Installing needs the owner's yes. | Smoke (a) and (b) pass; `base\` and `openjk.cfg` untouched | The server target does not compile: fix, capped at one session, then the Win32 fallback. A stall, or falls over the bound on both seeds, or non-identity that survives a rerun, that one session does not fix: Win32 server and game from a205683cc via `strafe_fixture_build.py` | 1 session; about 30 min of machine |
| 2 | **Short check, side process only. Done 2026-12-04 as a 10-minute check (owner): client frames unchanged by 7 bots; server p99 14-15 ms, max 90 ms (same record).** Stock `mp/ctf_kejim`, 0 bots against 7, three interleaved 5-minute repeats from a fixed view. Record server tick p99 and ticks over 50 and 100 ms, and client p50 / p99 / 1% low. The client instrument is still to be chosen. | Server ticks over 100 ms at most 2-4 per 5 minutes; client 1% low inside a tripwire set from the 0-bot repeats' spread | Outside the tripwire: tell the owner before step 3; it does not block the play check | 45 min of machine |
| 3 | **The owner plays** 20-30 minutes on the launcher. | Satisfied: add the Dantooine cfg, then check Kejim X | Warps: step 4. Runner too slow: step 5. Nothing flagged: stop | 20-30 min of the owner |
| 4 | **Only if the owner sees warps:** a sampling profile of one Kejim world, then the fold cap (`bot_movePlanGuideFoldCap`), then the split | Ticks over 100 ms at 0-1 a world; no new deaths or stalls; hops and stand times inside the control's spread | No drop after the fold cap: leave it off and accept rare warps | 1-2 sessions, 3 h |
| 5 | **Only if the owner finds the runner slow.** In order, each judged in play: (a) `bot_moveStrafeSkill 100`, listed only because it costs nothing; (b) deferrals off (`bot_moveWalkDefer`, `bot_moveDropDefer`, `bot_moveWindowDefer`, `bot_moveSearchAlone`), bought for the dropped two-core target and known to cost hops, with step 2's tick counts repeated; (c) Fable's value table as a ranking term | (a), (b): the owner prefers it and ticks over 100 ms do not rise. (c): skill-90 stand, library off, median better and no class slower than its control | Two failed code variants under (c): close the speed goal | (a), (b): 1 h. (c): 2-4 sessions |
| 6 | **Parked.** Search inside a listen server. Trigger: the side process cannot be made to play acceptably. | The threaded world replays the single-threaded one | No replay in 3 sessions | 3-5 sessions |
| 7 | **Parked.** Kernel and bake, funnel test first | Parity 0 on a covered corpus with a planted mismatch caught | Funnel under 70% | 4-8 sessions, then 15-30 |

**Launcher details nobody listed before the final review** (FABLE_FINAL.md section 3):

- **Slots and posts.** Defender posts follow slot names, and a slot goes to whoever joins first (`bot2_defender.c:996`, `:3396-3407`). Leave out only a second-slot bot (e.g. `Camper2_v2`) for the human's seat. `adddefender` refuses until `addrunner` has run.
- **Graph drift.** The server home's graph drifts from the seed (29 of 38 staged copies differ), so copy the seed in at every launch.
- **Logs and writes.** The console log ran 57 MB per 10 game minutes: one log per launch, overwritten, or none. Drop `g_logSync 1`. `addrunner` sets `sv_autoDemo 1` and opens its CSV itself, so a cfg cannot prevent either in advance. Demos are small (1-3 MB a session).
- **Bot models and affinity.** `com_hunkMegs 256` was sized for stock bot models, so join with a hero model in the smoke. Choose and record `com_affinity`; every timing on record pinned two logical CPUs.
- **64-bit is untested.** Bot2 search has never run on a 64-bit build: every record and staged server is Win32. Smoke (a) is what covers this.
- **Kejim X.** The installed Kejim launcher uses `mp/ctf_kejim_x`, where the seed will not bind (name and checksum, `bot2_graph.c:3474`). After step 3, check whether re-keying is a header edit (same `cells` and `nodes`).
- **Dantooine guide.** Use the repo's guide, not the staged one, which differs.

**Rules for every step:**

- Freeze skill, Force profile and defaults inside a step.
- Name the metric, the effect worth having and the seed count before running.
- Record failures.
- Launch one runner at a time.
- Check free space on both drives before any native run.

## Questions left for the owner (from the final review, with its recommendations)

1. **May the launcher, the 64-bit server exe and its `bot2-server` folder be installed in GameData once the smoke passes?** Recommended: yes; it adds files and changes none.
2. **Which seat do you take?** Recommended: red's camper seat (the cfg leaves out `Camper2_v2`), so both runners hop and you can play offence or defence. A second `.bat` in which you are a team's only runner costs nothing more.
3. **Stock Kejim first, Kejim X later?** Recommended: yes.

## 4. What happens to the old queue

The 2026-11-10 queue (camper-fall attribution, then the fold-cap and BM-8/9/10 arms) was frame-cost work for the old
dedicated-server target. It is parked. Step 4 takes the fold cap if the owner sees warps.

## 5. Third review: what was checked and taken

All of the third review's points were taken. What I checked myself:

- **`play_vs_runner.py`'s client is the 32-bit `openjk.x86.exe`** (`tools/play_vs_runner.py:132, 204`), its three
  research inputs are absent, and it sets `sv_maxclients` 4. True.
- **Dedicated-server dates and the 64-bit install.** True, as listed above.
- **The Kejim seed is missing** from the local research folder and the trash. True, but the final review found intact copies in
  play staging; they are now kept (step 0).
- **Roster files and defender defaults.** True.
- **`bot_movePlanSplit` was tried and does not replay.** The 2026-10-07 record says worlds diverge once routes
  change, with worst frames of 85 and 295 ms (`records/2026-10-06-frame-cost.md:424-436`). The fold cap 438291cc is on
  master. True.

Taken as reasoning, not checked: the master commit list behind the dedicated server, the funnel tolerances' sources
other than the route-follower record, and the `dedicated` gates named in step 6.

What changed in the plan:
- Step 1 now lists its prerequisites.
- Step 2 names the map and adds the server tick tail.
- The owner's play check moved up to step 3, which makes the tail and speed steps (4 and 5) demand-driven.
- Step 4 tries the profile and the fold cap before the split, and drops "replay identical".
- Step 5 no longer has a 15.5 s stand gate. That gate contradicted section 2's recommendation, so the step is
  judged in play, with a per-class guardrail.
- The funnel test feeds step 7 and has a reading for 70-89%.

## Not done

- The postmortem itself is unchanged. Its errata are in section 1 and in the two reports.
- `docs/movement/HANDOFF.md`'s "Next action" still points at the 2026-11-10 queue. It changes when this plan is accepted.
