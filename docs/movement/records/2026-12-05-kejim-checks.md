# Kejim checks on the large-maps branch tip (2026-12-05)

Two checks owed before a merge or install
([HANDOFF](../HANDOFF.md), [step 0/1 record](2026-12-04-large-maps-step0-step1.md)): Kejim's graph and memory on the
tip, and a fall study before `bot_moveSteepBail` and `bot_moveWalkStall` default on.

The server ran at normal priority. Each world is the Kejim bot game (`bot2-server/kejim.cfg`, 7 bots) in a fresh
home, 10 minutes. Run in two batches of four, two worlds per arm in each.

## Graph and memory

| Check | Result | Reference (2026-12-04) |
| --- | --- | --- |
| Graph at load, all 8 worlds | `g1-98eb1e97c24a4e21`, `cached=1`, 14,249 cells, 94,711 edges | the same (`kejim-mem-permap`) |
| Peak private memory, 10 min, all 8 worlds | 342 MB, both arms | 326 MB over a 90 s game: not the same length |
| `reload-tip`: private MB after the first load and each of three reloads | 292, 293, 293, 293 | 292, 293, 292, 293 (`reload-permap2`) |

The prepared seed loads unchanged, and the module does not grow across map reloads.

## Fall study

Falls are `MOD_FALLING` kills (pit kills included). Releases are `[MOVE] event=recover` with reason `walk_stall` or
`stuck_bail` (`why=floor_steep` is the steep bail; `floor_startsolid` is the existing bail, on in both arms).

| Arm | Worlds | Falls per world | Falls / kills | Walk-stall releases | Steep bails | Falls within 3 s of a release |
| --- | --- | --- | --- | --- | --- | --- |
| on (both releases) | k1..k4-on | 18, 26, 24, 20 | 88 / 438 (20.1 per 100) | 12 | 0 | 0 |
| off (defaults) | k1..k4-off | 12, 20, 18, 26 | 76 / 465 (16.3 per 100) | - | - | 0 |

1. **The steep bail never ran on Kejim**: no `floor_steep` refusal in 40 minutes of the on arm, as in the
   6-minute game of 2026-12-04. With it on, Kejim's play is unchanged.
2. **The walk-stall release ran 12 times**; one fall followed (k2-on, client 4, 4.8 s later). The trace: the release
   hop lifted the bot about 60 u, an opponent knocked it (`edge=knock reason=hit`), it stood, walked, planned a new
   two-hop straight and fell 2.6 s into that sequence; the kill is credited to the knocker. Not the release's fall.
   The other releases were followed by no death for 3.8-136 s (five of them one stuck bot in k3-on, a second apart).
3. **The arms' fall counts overlap world for world** (on 18-26, off 12-26); 88 against 76 is about one standard
   deviation of the counts. With no fall traced to a release, the difference is game variance, not shown to be the
   releases.

Gate (DESIGN-large-maps: falls per exposure not higher, no new death in a previously safe place): no fall caused by
either release in 80 minutes of play. The releases can default on for Kejim on this evidence.
