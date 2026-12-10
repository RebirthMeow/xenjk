# Beauclair map load: where the time goes after threaded images (2026-12-09)

Branch `claude/project-thread-gopbyp` (local, not pushed), on master 703cbe619. Follows
[renderer-threaded-image-load.md](renderer-threaded-image-load.md), which took the image phase from 7.8 s to 3.9 s.

## Method

- **`com_loadMarks 1`** (new, default 0) prints `LOADMARK <label> <ms>` at the load's steps: server spawn,
  `FS_Restart`, the collision map's read, checksum and lumps, game init, the hunk users (renderer, sound, UI),
  and every step of `UI_Init` and `CG_Init`. A mark labels the end of its step.
- **Stack samples.** A sampler (`.codex-research/loadprof/lp/sampler.py`, local) suspends the client's main
  thread every ~2 ms and walks its stack with DbgHelp and the build's PDBs. It needs no admin rights or ETW.
  It was used only to split the marked steps, not for their times.
- **Runs.** One process per build loads `w3_city` twice with Play_Beauclair's cvars, at 1920x1080 windowed, in
  the exclusive game lock. The times below are the second load, from `sv_start` to the end of `CG_Init`.
  Four `openjkded.x86` dedicated servers from another session were running throughout.
- **Builds.**
  - The baseline is the marks commit 403c6be53 before the marks were put behind the cvar. It prints them always,
    which makes no difference to the times.
  - The new build is 4b7bf558f, RelWithDebInfo, with the dev engine, renderer and game modules from the branch.
  - One check run used 09100845f (the follow-up tweak).
- **Order.** The runs were base then new, and later new then base, each pair back to back on a warm file cache.

## Where the 17.4 s went (baseline, warm second load)

| step | ms | what it is |
|---|---|---|
| `cm_read` | 3,904-3,975 | inflating `maps/w3_city.bsp`: 1.56 GB, deflated to 603 MB in `zz_w3_city.pk3`. About 80% is zlib's `inflate_fast` and 20% minizip's CRC-32. |
| `cm_checksum` | 2,028-2,038 | MD4 (`Com_BlockChecksum`) over the whole 1.56 GB, after the read. |
| `cm_lumps` | 521-534 | `CMod_LoadBrushes` and `CMod_LoadPlanes` (1.78 M brushes). |
| `sv_fsrestart` | 484-493 | `FS_Restart` reopens every pack. |
| `ui_q3models` | 1,934-1,935 | `UI_BuildQ3Model_List`: one `FS_GetFileList` per model folder (405 folders x 63,000 pk3 entries, each path copied before the prefix test), plus an `FS_Open` per skin icon (a pk3 open reopens the pack's central directory). |
| `ui_siege`, `ui_menus` | 484-491, 385-403 | siege classes and menus: synchronous shader and image registrations. |
| `cgi_serverinfo` | 570-588 | the start of `CG_Init` (cvars, gore, vehicles, HUD charset). Mostly shader registrations. |
| `cgi_graphics` | 3,676-3,767 | the world, scene, images and models (r_loadProfile: images 2.0 s, shaders 1.7 s with `mapprobes` 0.84 s, models 2.5 s with `modelread` 1.7 s, all overlapping). |
| `cgi_entities` | 1,238-1,278 | `misc_model_ghoul2` townsfolk: their GLAs are 53-86 MB each, deflated. This is the inflate plus the CRC. |
| the rest | about 2,000 | game init, renderer init, sounds, clients, crowd, and so on. |

## What changed (exact, code only)

1. **4b7bf558f: the BSP checksum is hashed on a worker during the read.**
   - `Com_BlockChecksumBegin/Blocks/End` are the same MD4 in parts, with their own context. The old code keeps a
     file-static one.
   - `CM_ReadMapAndChecksum` hashes each 16 MB part as it arrives.
   - The value is unchanged: `sv_mapChecksum` is 1346865825 before and after, and Bot2's graph cache still loads
     (`cached=1`).
   - Files under 32 MB are read and hashed as before. If the read starts over, the checksum is taken again.
2. **d7584fb2a: deflated pk3 entries are inflated straight from the pack.**
   - Applies to `FS_ReadFile` and the new `FS_ReadWhole`: raw zlib, 4 MB reads, no minizip stream and no CRC.
     Nothing ever read the CRC: `FS_FCloseFile` drops `unzCloseCurrentFile`'s result.
   - A failed fast read leaves the unzip stream untouched, so the file is read the old way.
   - `fs_deflateFast 0` restores the old path.
3. **2ee9e590e: the model grid's list.**
   - `FS_ListFilteredFiles` runs the prefix test before `FS_ReturnPath`. It is the same test.
   - The UI lists models/players' jpg/png/tga icons once and takes a yes from that list. A name the list lacks is
     still opened, so loose icons and a truncated listing answer as before.
   - Checked once on Beauclair: 1,466 listed icons all open, no listed icon fails to open, and 689 skins fall back
     to the open. The roster still drops 109 entries.

## Result (warm second load, ms)

| step | base (pair 1) | new (pair 1) | new (pair 2) | base (pair 2) |
|---|---|---|---|---|
| `cm_read` + `cm_checksum` | 5,932 | 3,114 | 3,070 | 6,013 |
| `ui_q3models` | 1,935 | 408 | 387 | 1,934 |
| `cgi_entities` | 1,278 | 1,079 | 1,039 | 1,238 |
| `cgi_graphics` | 3,767 | 4,696 | 3,643 | 3,676 |
| **whole (sv_start to end of CG_Init)** | **17,504** | **14,142** | **12,600** | **17,369** |

- **Pair 1's `cgi_graphics`.** The +0.9 s is file-cache noise. Its image workers' reads took 8.8 s summed against
  3.5 s, and pair 2 has the two builds level.
- **Check run new3** (09100845f, after the follow-up tweak): 12.5 s, with the same checksum and `cached=1`.
- **First load in the process** (rep 0, also warm here, from `sv_start`): 18.5-20.7 s before, 13.3-15.7 s after.
- **Cold (disk) loads were not measured.** The inflate still runs once either way.

Builds: engine, renderer, cgame, ui, game and the dedicated server all build clean (RelWithDebInfo x64).

## What is left (12.6 s) and the next candidates

- **`cm_read` 3.1 s, now only zlib inflate.**
  - A stored (uncompressed) BSP in `zz_w3_city.pk3` would leave the read bound by the MD4, about 2.0 s on the
    worker: roughly 1 s less. It costs about 0.96 GB more on disk.
  - This changes the installed pack, so it is the owner's call. The stored read would also want an `FS_ReadStored`
    in parts.
- **`cgi_entities` 1.0 s.** These are the winning townsfolk GLAs:
  - `zz_w3b_citizen_m_clips_b` 86 MB, `zz_w3b_trader_clips_c` 76 MB, `zz_w3b_citizen_m_crowd_a` 67 MB,
    `zz_w3b_poor_f_clips_b` 53 MB and `zz_w3b_citizen_f_clips_b` 53 MB, all deflated.
  - Storing them would save about 0.9 s for about 85 MB more on disk. That is also an install change.
  - Older copies of the same GLAs sit in earlier packs (`_clips_a`, `_a`, `_b`), shadowed and unused: disk only.
- **`cgi_graphics` 3.6 s.**
  - `mapprobes` (the PBR suffix probes) costs 0.84-0.89 s for 348 probes, about 2.5 ms each. These are failed
    lookups, and each one tries `fopen` in the loose folders.
  - `modelread` is 1.5 s.
  - The images' main-thread finish is 0.8 s.
- **Synchronous UI/cgame registrations, about 1.4 s.**
  - These are `ui_siege`, `ui_menus` and the start of `CG_Init`.
  - They run with `tr.mapLoading` false, so their images get no worker threads.
- **`FS_Restart` 0.5 s on every load.** A cache of pack directories keyed by path, size and mtime would remove most
  of it.

## Round 2 (2026-12-10): faster with the packs kept compressed

The owner's direction was to keep the packs compressed, because small files matter as much as fast loads. So the BSP
and the animations are not stored uncompressed. Three things were tried:

- **A faster MD4 loop.** A standalone benchmark (old against new, the same value for every tested length) ran at
  728 MB/s before and 779 MB/s after. That is not worth a change, so the checksum stays a 2.0 s floor on its worker
  unless it is cached.
- **Deflate in independent parts (f22a5f5dc).**
  - `tools/pk3_parts.py` rewrites a pk3's large deflated entries as parts, 8 MB by default. Each part has its own
    compressor and ends with a full flush.
  - The entry is still one ordinary deflate stream that any unzip reads; the tool checks every CRC through Python's
    zipfile after writing.
  - A central-directory extra field (0x6A78), which other readers ignore, lists where each part starts.
  - At level 9 the sizes stay the same or shrink: `zz_w3_city.pk3` went from 603.5 MB to 601.4 MB, and the five
    townsfolk animation packs changed by at most 0.1 MB.
  - The engine inflates the parts on up to 8 threads and still reports progress in order, so the checksum keeps
    hashing behind it. `fs_deflateParts 0` turns this off.
- **Checksum cache (715b36390).**
  - `mapchecksums.txt` in the home path keeps the checksum of a map whose pack has not changed. The key is the
    pack's path, size and time, plus the entry's CRC-32 and sizes.
  - Loose map files are always hashed. `cm_checksumCache 0` hashes on every load.
  - On Beauclair the stored value is `50478aa1` = 1346865825, the same `sv_mapChecksum` on a hit, and Bot2's graph
    cache still hits.

**Timing.** Test copies of the rewritten packs went in the test home only; nothing is installed. Each comparison is
one process per build, warm second load.

| step | before (new3) | parts (par1) |
|---|---|---|
| `cm_read` | 3,032 | 2,167 (now waiting on the checksum) |
| `cgi_entities` | 1,041 | 386 |
| whole | 12,482 | 11,808 |

Checksum cache, measured as a pair while another session kept the CPU at 95-100%:

| step | no cache | cache hit |
|---|---|---|
| `cm_read` | 2,429 | 509 |
| whole (both runs slowed by the load) | 15,185 | 13,936 |

On a quiet machine the expected total is about 11.8 − 1.7 ≈ 10.1 s. The loaded pair's other steps moved by up to
±1.7 s, so only the `cm_read` row is meaningful there.

**Installing it** would mean three steps:
- the new engine and dedicated server;
- running `tools/pk3_parts.py` on `zz_w3_city.pk3` and on the five winning townsfolk packs;
- replacing those six packs in GameData.

The rewritten packs still load in older builds and other tools, through their single-stream path.
