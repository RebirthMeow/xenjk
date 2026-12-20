# Local play launcher: 64-bit dedicated server smoke (2026-12-03)

Step 1 of [FORWARD-PLAN-2026-12-03.md](../FORWARD-PLAN-2026-12-03.md). Owner: "Yes, start step 1". Nothing was
installed; the launcher is staged in `.codex-research/bot2-launcher-20261203/GameData/` and waits for the owner's yes.

## What was built

- `openjkded.x86_64.exe` from master fe2e909ed (worktree `.claude/worktrees/ded64`, `cmake -A x64` with only
  `BuildMPDed` on, target `openjkded.x86_64`, Release); compiled clean. Copy and manifest:
  `.codex-research/ded64-build-20261203/` (sha256 407a0b66...). It loads the installed `base/jampgamex86_64.dll`
  (Install 168, d7e11e14...) from `fs_basepath`: no game DLL was built.
- The route data came from `.codex-research/bot2-play-inputs-20261203/` (copied out of laps staging the same day; the
  original research folders are gone). The Kejim seed loads with all 94,711 edges and its guide (76 goals).
- `tools/play_vs_runner.py` and `tools/defense_laps.py`: the seed, library and prepared-seed paths point at those
  copies, and a build whose manifest names `openjkded.x86_64.exe` stages that server alone (no Win32 game DLL).

## Bot-only smoke (`.codex-research/ded64-smoke-20261203/worlds/`)

4v4 (`defense_laps.py --two-sided --camper --roles base,chase --chaser-ambush`), 600 game seconds at rate 25,
unpinned, one world at a time; one discarded 120 s warm-up first.

| World | Team captures (red / blue) | Runner falls (blue / red runner) | Setup late | Identity |
| --- | --- | --- | --- | --- |
| kej-35 a, b | 3 / 4 | 4 / 5 | 0 | identical (game log 234 lines, 138,943 decision lines) |
| kej-36 a, b | 2 / 1 | 4 / 6 | 0 | identical (223, 128,606) |
| kej-37 | 2 / 8 | 3 / 4 | 0 | - |
| kej-38 | 6 / 1 | 6 / 2 | 0 | - |
| kej-39 | 6 / 5 | 3 / 4 | 0 | - |
| kej-40 | 7 / 2 | 6 / 2 | 0 | - |
| full-41 a, b (the 2026-11-09 control campaign's full settings: rearm, reset, mines 2, weapons, chaser goal) | 6 / 2 | 3 / 3 | 0 | identical (474, 152,007) |

- Bot2's hop search runs on x86_64: both runners plan 263-284 hops a world, defenders hop too; no stall, no crash.
- Captures average 3.9 a team a world over the six distinct seeds, in line with the records' about 4. Runner falls
  2-6 a runner, at or below the 7-9 on record. Four Win32 control worlds were not available (shed), so this shows
  no break, not equality with Win32.
- Wall time 73-79 s a world at rate 25.

## Launcher and client smoke

Staged files (GameData layout): `Play_Bots_Kejim.bat`, `bin64/xenjkded.x86_64.exe`, `bot2-server/` with
`play_bots.ps1`, `kejim.cfg`, `seed/` (seed and guide) and `files/` (bot files from `tools/fixtures`).

- `kejim.cfg` is full-41's config without the seed, play rate, rcon, frame meter and carry log, with
  `g_teamAutoJoin 1`, `com_hunkMegs 512` and seven bots (red's camper left out for the human). Real time, unpinned.
- `play_bots.ps1` copies the pristine seed, guide and bot files into `bot2-server/home/base` at every start, ends
  a leftover server on its port, starts the server hidden on 127.0.0.1:29170, starts `bin64/xenjk.x86_64.exe
  +connect`, and ends the server when the client exits. No console log unless `-Log`.
- Client smoke (installed client, private home, muted, minimised): it joined red with the owner's model (Tifa,
  layered hair; hair chains loaded), stayed 1.6 minutes, the bots planned 251 hops after the join, and the server
  ended with the client. Server home after the session: 32 MB (`-Log` console included). Screenshot:
  `ded64-smoke-20261203/clienthome/base/screenshots/bots_smoke.jpg` (the player menu that opens on first spawn).
- First try void: the smoke cfg's waits held back `+connect`, so the client never joined (kept in `client-try1/`).

## Server renamed xenjkded (2026-12-04, owner: "can we get the exe re-named if its ours and not openjk anymore")

The build now also writes the dedicated server as `xenjkded.<arch>`, as it writes the client as `xenjk.<arch>`
(post-build copy, `CMakeLists.txt` `MPDedBrandName`); tools keep staging `openjkded.<arch>`. Rebuilt
(`.codex-research/ded64-build-20261203-b`, both names sha256 22d83a91...; the relink changed the hash, not the source):
seed 35 replays kej-35-a exactly (game log 234 lines, 138,889 decision lines), and the launcher, now starting
`bin64/xenjkded.x86_64.exe`, passed the client smoke again (joined red, 260 hops after the join, server ended with
the client).

## Frame check, 10 minutes (2026-12-04; plan step 2, cut down: owner "45min is too long", "Run 10-min check")

Installed launcher pieces (`xenjkded`, Install 168 client with the owner's `openjk.cfg`: 3840x2160 window,
`com_maxfps 250`), stock Kejim, the client spectating from the fixed spectator start; arms 0, 7, 0, 7 bots, one
about 50-second measured window each (10 s after the join to the end). `com_speeds 1` on both sides, integer ms per
frame; PresentMon needs elevation here, so no present times. Another session's still-cooking client was running
during runs 1-2, not 3-4. Lane: `.codex-research/bot2-framecheck-20261204/` (run.py, analyze.py, summary.json).

| Run | Bots | Client fps | Client p50 / p99 / p99.9 / max ms | Client frames > 2x median | Server p99 / max ms | Server frames > 25 / 50 / 100 ms |
| --- | --- | --- | --- | --- | --- | --- |
| 1 | 0 | 239 | 4 / 8 / 11 / 22 | 93 | 0 / 0 | 0 / 0 / 0 |
| 2 | 7 | 231 | 4 / 8 / 12 / 25 | 98 | 15 / 35 | 1 / 0 / 0 |
| 3 | 0 | 242 | 3 / 6 / 8 / 15 | 64 | 0 / 0 | 0 / 0 / 0 |
| 4 | 7 | 247 | 4 / 6 / 10 / 21 | 15 | 14 / 90 | 5 / 2 / 0 |

- The client's frames do not move with the bots: each 7-bot run matches the 0-bot run beside it (runs 1-2 shared
  the GPU with the other client; 3-4 did not). With the bots in their own process, their cost stays off the
  render frame.
- The bot server runs p99 14-15 ms a frame; 1-5 frames over 25 ms in about 50 s, two over 50 ms (max 90 ms) in run
  4, none over 100 ms. A slow server frame shows as a late snapshot (a bot hitch), not a dropped client frame.
- Too short to see rare spikes; the owner's play (step 3) decides whether step 4 runs.

## Open

- Install (owner's yes): copy the staged files into the installed `GameData`; they add files and replace none.
- Not covered: a human actually playing (step 3), Dantooine's cfg, Kejim X.
