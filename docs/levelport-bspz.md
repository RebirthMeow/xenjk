# BSPZ: map BSPs coded by prediction

A BSPZ file stands in for a map's `.bsp` (same name, same place in the pack). The engine decodes it at load to the
original file, byte for byte, so the map checksum, the Bot2 graph cache keyed on it and every reader of the BSP see
exactly what they saw before. Started 2026-12-10 for Beauclair (`w3_city`), whose 1.56 GB BSP is mostly collision
brushes cooked by `tools/levelport/colbrushes.py`.

- Codec: [`codemp/qcommon/bspz_codec.h`](../codemp/qcommon/bspz_codec.h), shared by the engine and the encoder (one
  routine codes both ways, so they cannot drift apart).
- Engine: [`codemp/qcommon/cm_bspz.cpp`](../codemp/qcommon/cm_bspz.cpp), called from `CM_LoadMap_Actual`.
- Encoder: [`tools/levelport/bspz/`](../tools/levelport/bspz/) (`bspz.cpp`, `pack.py`, `build.bat`).

## Results (w3_city.bsp, 1,564,732,592 bytes)

| Form | Size | Notes |
|---|---:|---|
| Deflate in the pk3 (today) | 602 MB | |
| zstd 19 `--long`, whole file | 518 MB | |
| XBSZ chunk format (lump byte-shuffle + zstd) | ~445 MB | 0.74x deflate |
| BSPZ, one segment (prototype) | 158.5 MB | not parallel |
| **BSPZ, 48 segments** | **173.2 MB** | what the engine reads |

Decode (in place, zstd and hash checks included): 638 ms on 16 threads with the MSVC tool build, about 5 s on one
thread. (The prototype without hash checks took 574 ms with MSVC and 468 ms with GCC.)

Load check (dev build of the branch, private home, `lpnew/run1.sh`, 2026-12-10): checksum 1346865825 as before, Bot2
`cached=1`. The map file's part of the load (`sv_fsrestart` to `cm_checksum`):

| | first load in a process | second load |
|---|---:|---:|
| deflate pk3 (`deflate1`) | 6,108 ms | 434 ms |
| BSPZ (`bspz1`): read 173 MB + decode | 187 + 730 = 917 ms | 205 + 680 = 885 ms |
| BSPZ (`vid1`, stored-entry fast read) | 1,585 + 762 ms | (vid_restart instead) |

**Warm, BSPZ is about 0.45 s slower than the deflate pk3.** Its first loads are faster, but why the deflate path's
first load takes 6 s is not established: all three runs today show it (6.1, 6.6, 7.2 s) while the parts index is
read the same way both times. The likely cause is the file cache: 601 MB at about 100 MB/s is 6 s, and the
`vid1` BSPZ read of 173 MB took 1.6 s when not cached (the `bspz1` pack had just been written, so it was). Cold
loads were not measured on purpose. Logs: `.codex-research/loadprof/lp/runs/{bspz1,deflate1,vid1}.qconsole.log`.

## How it codes

Only the planes, brush sides and brushes lumps are coded; everything else is stored as it is (one zstd frame).

Per brush: first side (delta from where the last brush ended), side count, shader. Per side: shader, surface flags,
and its plane. A side either reuses a plane (named relative to the next unused plane index, or implied, below) or
brings a new one, coded from what the brush already has:

- **Core sides** (real shaders):
  - an exact negation of an earlier core plane of the brush (a slab's back face), its distance from the front's and
    the slab thickness 8 (`-d + 8|n.z|`, `-d + 8`, `-d`) plus a residual;
  - a flip or copy of a plane an earlier brush brought (distance back in the plane list);
  - otherwise the normal (axial; one zero component; general, with the large component predicted as
    `sqrt(1 - a² - b²)` plus a residual) and the distance through one of the last six brushes' corners plus a
    residual, or raw.
- **Bevel sides** (`noshader`: the compiler's box and edge bevels, 65% of all sides): the brush's corners are the core
  planes' triple intersections (double precision, Cramer's rule). Box sides are the bounds snapped to integers within
  0.005; edge bevels are an edge direction crossed with an axis, normalised, through one of the edge's endpoints.
  Residuals are a few float steps at most.
- **Implied box planes:** a box side that takes the newest existing plane of its value names no index (the compiler
  reuses planes that way); 8.3M sides.

Residuals are counted in representable float steps (floats mapped to ordered integers, -0 below +0).

**Segments.** The brushes are cut into 48 segments decoded on separate threads. Each owns a range of plane indices
(starting near the lowest plane it brings); a side that uses another segment's plane names it, and carries its value
when a core side needs it for the corners. Costs 14.7 MB over one segment.

**Floating point.** The predictions use + - * / and sqrt only, in a fixed order, in float and double. A fused
multiply-add rounds differently: a GCC build with `-march=native -ffp-contract=fast` decodes a different file (caught
by the hash check). The engine's CMake builds `cm_bspz.cpp` with `-ffp-contract=off` off MSVC, and the header asks
MSVC and Clang for the same with pragmas. MSVC `/fp:precise` and GCC `-O3` both decode the original.

## Container

`"BSPZ"`, version 1, frame count, a 13-byte table entry per frame (tag, raw size, packed size, transposed flag), then
the zstd frames. Tags: meta, rest, and `segment << 8 | stream` for each segment's 20 symbol streams. The `dist` stream
(raw float distances) is byte-transposed before zstd. The meta frame holds the counts, the original lump table, the
segments, the out-of-range planes, orphan sides and unused planes (stored as they are), the map checksum
(`Com_BlockChecksum` of the original file) and an XXH64 per 32 MB of the original file.

The decoder checks every index and length it reads (maps arrive from servers), refuses a damaged or truncated file
with a clear `ERR_DROP`, and refuses a decode whose hashes differ. It takes the stored checksum only after the hashes
match, so the checksum cache and the 2 s hash are skipped.

## Using it

```
tools\levelport\bspz\build.bat
tools\levelport\bspz\bspz.exe encode maps\w3_city.bsp <dir> [segs=48]
python -I tools\levelport\bspz\pack.py <dir> w3_city.bspz 19
tools\levelport\bspz\bspz.exe check w3_city.bspz [out.bsp] [threads]
```

Put the container in the pack as `maps/<name>.bsp`, **stored** (not deflated: it is already compressed). Encoding
w3_city takes about 45 s plus about 2 minutes of zstd 19 in `pack.py`.

A renderer reads the decoded copy `CM_LoadMap` keeps (`gpvCachedMapDiskImage`). When it reads the file itself (after
`vid_restart`, for a sub-BSP, or under low memory), `FS_ReadFile` decodes a `.bsp` that is a BSPZ container and
returns the BSP. Checked: `vid_restart` on Beauclair reloads the world (`vid1`). `FS_ReadWhole` now reads a stored
pack entry with one `fread` (as `FS_ReadFile` already did).

## Tried and dropped

- General normals coded as deltas from the previous general normal: +2.2 MB.
- Face and wall normals predicted from nearby brushes' corners: the corners are too coarse (most errors over 1,000
  float steps).
- A per-plane twin stream (9.6 MB) instead of a code in the code byte: +1.9 MB.
- Smaller or tag-only tables for implied box planes: +2.4 to +8 MB for no measurable speed.

## Open

- Engine decode is 680-760 ms against the tool's 640 ms. Decoding segments as their frames arrive would overlap the
  read and the decode.
- Python readers of the BSP (`colbsp.read`) do not read BSPZ yet; keep the plain BSP beside the build.
- Smaller still: the face normals (`comp2`, 43 MB) and wall normals (`comp1`, 25 MB) are stored raw.
