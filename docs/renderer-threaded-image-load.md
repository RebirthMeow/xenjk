# Map-load images on worker threads (rd-vulkan): audit and design

Branch `claude/threaded-image-decode`, 2026-12-09. The owner's direction: "Decode images on worker threads at load".
The owner chose "Reads and decoding together", so the worker pool takes both the file reads (DDS and PNG/JPG/TGA)
and the PNG/JPG/TGA decoding. The Vulkan work stays on the main thread. This document records what was measured,
the groundwork now committed, an audit of what needs a finished image, and the design proposed for the deferral.
**The deferral itself is not implemented yet.**

Line numbers refer to the branch at 7df4204ce.

## 1. Where the time goes (measured)

The baseline is in `.codex-research/loadprof/20261209T0635-baseline/` (local, not published).
- Renderer: d4fb93c85.
- Each map was loaded twice in one process, with `r_loadProfile 1`.
- It ran inside the exclusive game lock at 1920x1080 windowed.
- The second load of each map is the warm case.

| ms (count) | Beauclair 1st | Beauclair 2nd | kejim 1st | kejim 2nd |
|---|---|---|---|---|
| images | 6999 (28638 finds) | 3874 | 3860 (29693) | 2880 |
| DDS found and used (`imgdds` − `imgddsmiss`) | 5380 (3969) | 2636 | 1352 (5487) | 1043 |
| failed lookups (`imgmiss` + `imgddsmiss`) | 401 | 349 | 566 | 395 |
| PNG/JPG/TGA reads that found a file (`imgread` − `imgmiss`) | 205 | 111 | 222 | 139 |
| PNG/JPG/TGA decoding (`imgdecode`) | 778 (319) | 610 | 1286 (413) | 971 |
| mip chain and upload (`imgprep` + `imgupload`) | 200 | 144 | 382 | 291 |
| CL_InitCGame | 14.6 s | 9.3 s | 9.8 s | 7.7 s |

- **Beauclair:** the scene's own DDS files (`scn/w3_city/*.dds`) dominate.
  - They are whole-file reads: a single `.xscn` does not stream its images. `st_sceneImages` is set only for scenes
    that stream their geometry (vk_stream.cpp:210).
  - At `r_loadProfile 2`, the 337 DDS loads over 5 ms total 2.2 s, and 1.5 s of that is the whole-file read.
- **kejim:** decoding PNG/JPG/TGA costs about as much as its DDS loads.

## 2. What is committed (groundwork, no change to what is drawn)

- **b37c84e60, d4fb93c85:** `r_loadProfile` sub-slots (`imgread`, `imgmiss`, `imgfallback`, `imgdecode`, `imgdds`,
  `imgddsmiss`, `imgprep`, `imgupload`, `imggrey`). At level 2, any PNG/JPG/TGA image over 5 ms prints a LOADIMG line.
- **455cee004:** `R_DecodePNG`, `R_DecodeJPG` and `R_DecodeTGA` in rd-common (declared in tr_common.h).
  - They decode a buffer from any thread. They make no FS, zone, hunk, cvar or print call.
  - Pixels come from a caller-supplied allocator, `malloc` by default.
  - A failure is returned as a status with its message. libpng and libjpeg warnings are collected for the main thread to print.
  - Reads are held to the buffer: a truncated file is `IMGDEC_CORRUPT`, where the old loaders read past its end.
  - A libjpeg error now longjmps back. The old handler returned into a destroyed decoder.
- **455cee004, test command:** `imgdecodetest <names> | @<list>`, in vk_image_threads.cpp.
  - It decodes each file with the file-reading loader, and with the new decoder on worker threads, 8 at once.
  - It then compares size, outcome and every byte.
- **7df4204ce:** `LoadPNG`, `LoadJPG` and `LoadTGA` now read the file and call the new decoders, so there is one
  decoder per format. `LoadPNGFromBuffer` keeps its own reader, because it is not given a length.

**Test:** every PNG/JPG/TGA in the installed base packs, 14,535 files (7,558 jpg, 5,794 png, 1,183 tga). The list and
logs are in `.codex-research/loadprof/decodetest/`.
- **Before 7df4204ce:** 14,529 identical, 6 refused by both (PNGs that are not 24- or 32-bit), 0 different.
- **After 7df4204ce:** the same.
- **Decode speed:** decoding took 141 s of thread time against 157 s for the old loaders. With 8 at a time it took
  46 s wall, about 3.1x faster. File reads happen in neither figure.
- **Map loads:** a kejim load with 7df4204ce gave the same image counts as the baseline (29,693 finds, 413 decoded)
  and no new messages.
- **Builds:** rd-vulkan, rd-vanilla and rd-rend2 all build clean.

## 3. What the packs hold

Compression of the image entries in an installed `GameData\base\*.pk3` (the test machine's full install):

| | stored | deflated |
|---|---|---|
| dds | 20,634 (34.4 GB) | 5 |
| png | 498 | 5,420 (4.8 GB) |
| jpg | 495 | 9,385 (1.5 GB) |
| tga | 26 | 1,294 (3.2 GB) |

So DDS can be read by offset and length, while PNG/JPG/TGA must be inflated first.

## 4. Audit: what needs a finished image before the first frame

A pending image is an `image_t` returned by `R_FindImageFile` whose VkImage, view and descriptor set are not made yet.

**Facts the design depends on:**
- **`R_NewImage` makes no Vulkan object** (vk_image.cpp:1751-1803).
  - `vk_create_image` (1590) makes the image and view, takes chunk memory under the VRAM budget, and allocates the
    descriptor set.
  - `vk_upload_image_data` records into the staging buffer.
  - So a "drain" means: make the VkImage and record its upload.
- **`tr.mapLoading` goes false at tr_bsp.cpp:3322, before `R_SceneLoad` (3359).**
  - A gate on `tr.mapLoading` alone covers only the BSP's shaders, sky and fog.
  - The scene's texture requests need their own opt-in around `R_SceneLoad`.
  - The cgame's registrations after the world (models, skins, HUD) also run with `tr.mapLoading` false. They stay
    synchronous in the first version.
- **Some state must be captured when the image is requested:** `tr.mapLoading` (picmip at vk_image.cpp:791, grey at
  2046/2074), `st_sceneImages` (vk_stream.cpp:210), `r_picmip`, `r_ddsMaxSize`, `r_texturebits`.
- **VRAM admission is order-dependent and must run on the main thread at drain, in request order:** `vk_vram_fit`
  (vk_image.cpp:815, vk_dds.cpp:205) and `R_StreamWholeLoaded` / `vk_vram_admit`.

**Safe to defer.** These store the pointer, or read only the name, flags or header size:
- shader stages and animMaps: tr_shader.cpp:1258, 1395, 1874, 1931, 2944/2977, 4207;
- the PBR suffix probes, which read `imgName` only (5600-5640);
- skins and fonts;
- surface sprites, which hash the name;
- world effects;
- every scene loader: `Scene_Image`, `scenePd.img`, `sceneFx.tex`, the moon, clouds and mirror. All of them read the
  image only when drawing;
- the stream "want" calls, which skip images with no `stream` (vk_stream.cpp:506/540/556);
- `R_FindImageArray`, which reads its own layer files and no other `image_t`.

Lightmaps, cinematics, xenui, portraits, probe images and the default images never go through `R_FindImageFile`.

**Needs a drain before it:**
1. **The scene's GPU-driven texture array:** `Scene_CreateGpuDriven` → `Scene_WriteTextures` (vk_scene.cpp:3921,
   called at 8244). It reads `view` and `mipLevels`.
2. **The scene light-shadow bake at load:** vk_scene.cpp:8249. It binds cut-out images' descriptor sets.
3. **The PLE format check:** vk_scene_ple.cpp:60 reads `internalFormat`. It is fine if a DDS's format is set at
   request time from its header.
4. **The probe bake** (`R_RenderAllCubemaps`, tr_bsp.cpp:3365) draws the whole world.
5. **Loading-screen frames:** `trap->UpdateScreen` → `RE_BeginFrame`/`RE_EndFrame` while the cgame registers media.
6. **Loops over every image:** `vk_texture_mode` (vk_image.cpp:265), `RB_ShowImages` and `imagelist`.
7. **Lifecycle:** `vk_delete_textures` (vid_restart, or an ERR_DROP mid-load) and `RE_EndRegistration`, which frees
   the scratch buffers. Jobs must be finished or cancelled first.

**Must stay synchronous (callers branch on NULL):**
- The power-of-two refusal (vk_image.cpp:2039).
- Every `DDS_FAIL` that falls through to PNG/JPG/TGA (vk_dds.cpp:150-220). All of them can be decided from the header
  and the file length.
- The suffix probes, `Scene_Image`'s found flag, the clouds' all-three-or-none rule, and the shader parser's
  fallbacks to the default image.
- `vk_add_compute_normalmap` (vk_normalmap.cpp:118) reads the albedo's `view` and `uploadWidth` at registration. It is
  off by default (`r_genNormalMaps 0`). With deferral on, it should drain its albedo first.
- `R_BuildSDRSpecGlossImage` and the packed-ORMS path call `R_LoadImage` + `R_CreateImage` themselves. They stay
  synchronous unless they get their own job type.

**Consequence:** finding the file and checking its header must stay on the main thread at request time. A decode that
fails after the header passed must give the image placeholder pixels, never a NULL. Only the bulk read and the decode
can be deferred.

## 5. Can a worker read the files? (codemp/qcommon/files.cpp)

**Not from a worker:** `FS_ReadFile`, `FS_FOpenFileRead`, `FS_Read`. They walk the unlocked search paths, use the
handle table `fsh[]`, reposition the pack's shared `unzFile`, and allocate from the zone (an unlocked list). Minizip
allocates through `Z_Malloc` too.

**The range API exists and works for stored pk3 entries:**
- `FS_RangeOpen` (main thread) resolves the name and records {pack path, data offset, length}. It refuses deflated
  entries and loose files.
- `FS_RangeReadAsync` must be called from the main thread. The read itself runs on the engine's single prefetch worker,
  which is shared with the folder read-ahead, and the caller polls `FS_RangeState`.
- vk_stream.cpp:1160 already uses it.

**What a worker could do with the details the main thread hands it:**
- a stored entry: open the pack itself and read {offset, length};
- a deflated entry: also inflate with raw zlib (`inflateInit2(-MAX_WBITS)`, default calloc allocator). zlib is already
  linked into rd-vulkan for libpng;
- a loose file: `fopen` an OS path.

No exported call returns the method, compressed size or OS path today.

**`R_LoadDDSImage` today:**
- Range reads on the main thread for streamed player images and stored DDS without mipmaps.
- A whole-file `FS_ReadFile` for everything else, which includes all mipmapped world and scene DDS.
- Everything after the read only needs the bytes: header parse, `vk_vram_fit`, `R_NewImage`, `vk_create_image`,
  `vk_upload_image_data`.
- The upload is a memcpy into the 24 MB staging buffer, with a flush and fence wait roughly every 4 images of 5.6 MB.
- How the remaining ~3.2 s of Beauclair's DDS time splits between read and upload is not measured. The deferral's
  per-job timers will give it.

## 6. Proposed design

**Cvar:** `r_imageThreads` (default 0 until qualified). 0 is the current path exactly. N is the number of workers,
capped at the hardware threads minus 2.

**When images are deferred:**
- `R_FindImageFile` calls with `tr.mapLoading`;
- an explicit window around `R_SceneLoad`'s texture requests (set before it, cleared at its drain).

Nothing else changes: cgame registration, mid-game loads, warm-ups and the streaming reloads keep today's path.

**Engine API.** Appended to `refimport_t`, with `fs_prefetchApi` raised. The client and renderer come from one tree.
- `FS_ResolveEntry( qpath, &entry )`, main thread only. It follows `FS_FOpenFileRead`'s search order and pure rules,
  with no `unz` I/O. It returns {OS path copy, data offset or central position, size, compressed size, method, loose}.
- The workers open packs with their own handles: one `FILE*` per worker per pack, kept until the drain at the end of
  the load. They read by offset and inflate deflated entries with zlib.
- Fallback with no engine change: stored DDS (99.98 % of them) through `FS_RangeOpen` + `FS_RangeReadAsync`. Those
  reads are serialised on the engine's single worker.

**At request (main thread):**
1. Hash lookup, unchanged.
2. **DDS:** resolve `name.dds`.
   - Read its 148-byte header by range: synchronous, small, cached.
   - Run every check `R_LoadDDSImageFrom` makes from the header and length. If it fails, fall through exactly as today.
   - Otherwise `R_NewImage` with the size after picmip and `r_ddsMaxSize`, and `internalFormat` from the header.
   - Queue a read job.
3. **PNG/JPG/TGA:** resolve each candidate in `R_LoadImage`'s order: the name's extension, then jpg, png, tga.
   - Read and inflate only the header bytes:
     - TGA: 18 bytes.
     - PNG: through IHDR, 33 bytes.
     - JPG: up to its SOF marker, a few KB. If SOF is not within 64 KB, decode synchronously.
   - Apply the refusals (power of two, colour type), so NULL returns stay exactly as today.
   - `R_NewImage` with the header size, then queue a read+decode job.
4. Return the pending `image_t`.

**Worker:**
- Read the bytes (inflating if needed) into a malloc'd buffer. For PNG/JPG/TGA, decode with `R_Decode*` into malloc'd
  pixels.
- On a failure after the header passed, record it. The drain gives the image the default image's pixels and prints
  the message.
- In-flight bytes are capped (for example 512 MB). A request beyond the cap waits for the oldest job.

**Drain (main thread, in request order):**
- Finish each job as today's code would:
  - DDS: `vk_vram_fit` skip, `vk_create_image`, `vk_upload_image_data`, stream attach;
  - decoded images: greyscale, `vk_generate_image_upload_data`, `vk_create_image` / `R_CreateStreamedRawImage`.
- Request order keeps VRAM admission and chunk placement deterministic, so the result matches `r_imageThreads 0`.
- `vk_generate_image_upload_data` (resample, mipmaps) stays on the main thread in this version. Its scratch buffers are
  being changed by another branch. Moving it to the workers is the next step after this lands.
- The main thread also drains opportunistically, finishing completed jobs while it keeps parsing, so uploads overlap
  the workers.

**Drain points:**
1. In `R_SceneLoad` after `Scene_LoadPDecals`, before `Scene_CreatePipelines` / `Scene_CreateGpuDriven`
   (vk_scene.cpp:8223-8244). This covers the scene's texture array and the light-shadow bake.
2. In `RE_LoadWorldMap` after `R_SceneLoad` and before `R_RenderAllCubemaps`, whether or not the map has probes
   (tr_bsp.cpp:3359-3365). No job outlives the world load, so the cgame never sees a pending image.
3. A guard in `RE_BeginFrame` after `R_WarmStep`/`R_StreamReloadStep` and before `vk_texture_mode`. With points 1 and
   2 it finds nothing; it is the safety net.
4. Finish or cancel jobs in `vk_delete_textures`, at renderer shutdown, before `RE_EndRegistration` frees the scratch
   buffers, and on an ERR_DROP during load. Workers must also stop before `FS_Shutdown` or an FS restart, since they
   hold copies of pack paths and their own handles.
5. `imagelist` / `RB_ShowImages` drain first.

**Profiling:**
- With workers on, `R_ImgProfRead`'s swap of `ri.FS_ReadFile` must not be used (vk_image.cpp:1929): it would race the
  workers.
- Per-job timers replace it: resolve and header (main thread), read, inflate and decode (worker), wait, prep and upload
  (drain).
- `loadprofile` adds `imgwait` (main-thread time blocked on workers).

**Expected effect:** an estimate, to be measured.
- The main thread keeps resolve (with the failed lookups), header reads, prep and upload: about 0.6 s on Beauclair and
  1.0 s on kejim, from the table, plus the DDS uploads.
- The DDS reads and the PNG/JPG/TGA reads and decoding go to the workers: up to 6.4 s (Beauclair) and 2.9 s (kejim) on
  the first load, less the DDS upload share, which is not yet measured apart. With N workers they overlap each other
  and the main thread's shader and scene parsing.
- Verify with a timing run in the exclusive game lock, the same two-load method, `r_imageThreads 0` against N.
- Check identical output with an `imagelist` comparison and screenshots of a fixed view.

## 7. Risks

- **Load order and VRAM.** Admission order decides which images are skipped under the budget. Finishing in request
  order keeps it as today, but only if no code path allocates VRAM between a request and its drain. Check the scene
  loader's buffers at drain point 1.
- **ERR_DROP mid-load and vid_restart.** Workers write into job buffers only, never into an `image_t`. Cancelling a job
  frees its buffer after the worker lets go of it.
- **32-bit client:** `Play_32bit.bat` still exists. The in-flight cap protects its address space. The files.cpp:3412
  comment that "the client is a 32-bit process" is stale for the default client (RND-605).
- **The pure-server and loose-file rules must be copied exactly** into `FS_ResolveEntry`.
- **Interlaced PNGs** load wrongly both before and after this change ("Interlace handling should be turned on" in the
  test log). This is unchanged behaviour, not a regression.

## 8. Implemented and measured (2026-12-09)

Commits: edd2e10b6 (engine: `FS_LocateEntry`, `FS_ReadEntry`, fs_prefetchApi 4) and 3d20724aa (rd-vulkan:
`r_imageThreads`, default -1 = min(threads - 2, 6)). These were measured with the worktree's dev engine (not
installed) and the 3d20724aa DLL. Records are in `.codex-research/loadprof/20261209-thr` and `20261209-time`.

**Correctness.** `r_imageHash 1` with `imagehashes` gives every image's name, size, upload size, format, levels and
an FNV-1a hash of its uploaded bytes. Threads 0 and -1 were identical in these runs:
- kejim and Beauclair, both loads (6388/6310 and 4814/4736 images);
- a lifecycle run (kejim, vid_restart, a change to mp/ctf1, a missing-map ERR_DROP, back to kejim) with threads
  toggled -1, 0, 2, compared against all-0.

Both mixed pairs load: the new DLL on the installed exe (imgreq 0, the old path) and the old DLL on the dev exe.

A first lifecycle pair, run under the shared lock with other clients, differed in 60 images. The threads-0 run had hit
the VRAM budget, and its console shows "VRAM: ... loaded at 256x256, not 512x512". Run alone, the pair matched.
So VRAM admission order depends on what else holds VRAM. Deferred images are created in request order, but direct
`R_CreateImage` callers (lightmaps, generated maps) do not wait for pending ones, so under budget pressure the
order can differ from threads 0. This is a known limit and is not fixed.

**Timing** (exclusive lock, 1920x1080 windowed, two loads per process, order 0, -1, -1, 0; ms, means of two
processes). A netcode lab dedicated server from another session (openjkded.x86, mp/ffa3) ran throughout.

| | Beauclair 1st t0 | t-1 | Beauclair 2nd t0 | t-1 | kejim 1st t0 | t-1 | kejim 2nd t0 | t-1 |
|---|---|---|---|---|---|---|---|---|
| images | 6695 | 4812 | 5069 | 4304 | 2875 | 2330 | 2591 | 1940 |
| imgdds | 5289 | 388 | 3931 | 279 | 1123 | 201 | 1068 | 165 |
| imgdecode | 774 | 622 | 617 | 467 | 1052 | 488 | 918 | 327 |
| imgreq (main) | | 2009 | | 1436 | | 581 | | 588 |
| imgfinish (main) | | 1199 | | 1607 | | 542 | | 466 |
| imgwait | | 0 | | 0 | | 0 | | 0 |
| imgwread (workers, summed) | | 7018 | | 6435 | | 719 | | 732 |
| imgwdecode (workers, summed) | | 166 | | 203 | | 643 | | 634 |
| CL_InitCGame (s) | 13.8 | 12.0 | 10.9 | 11.9 | 7.6 | 7.7 | 7.2 | 7.1 |
| whole load (s) | 26.1 | 24.9 | 23.5 | 24.9 | 12.1 | 12.3 | 11.7 | 11.8 |

The image phase is 0.5-1.9 s shorter, and workers are never waited on. The whole load is not measurably shorter:
within each pair, the run-to-run spread (Beauclair 2nd load with threads: 19.2 and 30.6 s) is larger than the
difference. Two things set the new floor, and either is the next step:
- **The main-thread lookup (imgreq).** On Beauclair it is 0.4-0.65 ms a request. It goes through `FS_FOpenFileRead`:
  an fopen attempt in each loose directory, `unzOpenCurrentFile` and a head read. Those reads compete with the
  workers' I/O. A lean locate (pk3 hash tables plus the loose directories' listings, no zip open) would cut it. So
  would moving the header check to the worker, with a synchronous fallback at finish.
- **Worker reads.** Each one fopens its pk3 again: 7 s summed on Beauclair. A per-thread handle cache would remove that.

## 9. Round 2 (2026-12-09): VRAM order, a lighter lookup, packs kept open

Commits: 5ba08e062 (engine) and 3775cc2ed (rd-vulkan).
- `FS_LocateEntry` now opens nothing. It walks the search path and gives a pk3 entry's central-directory record, or
  a loose file's path and size.
- `FS_ReadEntry` reads the zip headers (zip64 included) and the bytes on the worker. It keeps up to four packs open
  per thread until the worker calls `FS_ReadEntryRelease`, which it does when its queue empties.
- The request makes the image_t without a size; the size and format come at its finish. A DDS the finish can't
  use, or a failed decode, is loaded there by `R_LoadImage`, as the synchronous path would next. Only what that also
  can't load gets grey; there the synchronous path returned NULL.
- Every VRAM budget read (`vram_read`) first finishes the pending images (new slot imgvramdrain). So lightmaps,
  buffers and other images see the same admissions before them as with workers off.

**Correctness.** Threads 0 vs -1 were identical in all of these:
- kejim, both loads.
- The lifecycle run (vid_restart, a change to ctf1, a missing-map ERR_DROP, threads toggled -1/0/2).
- Beauclair at `r_vramBudgetMB 2600`, run alone, order 0, -1, -1, 0: identical on both loads, with 40 images
  degraded the same way in every run.

On the second load, two streamed character textures (`models/players/eva01`, synchronous by design) differed between
the two threads-0 runs and between the two threads-on runs, in the same way. Their hash sums every streamed upload,
so they vary from run to run on their own.

**Timing** (`.codex-research/loadprof/20261209-time2`). Exclusive lock, no other client or server running (sampled
every 30 s), three processes per setting in the order 0, -1, -1, 0, 0, -1, 1920x1080 windowed. Each cell is median
/ min, in ms unless marked s.

| | Beauclair 1st off | on | Beauclair 2nd off | on | kejim 1st off | on | kejim 2nd off | on |
|---|---|---|---|---|---|---|---|---|
| images | 3718 / 3606 | 3109 / 2453 | 5761 / 3325 | 2692 / 2194 | 3027 / 2909 | 1829 / 1809 | 2907 / 2877 | 1620 / 1580 |
| imgreq | | 166 / 114 | | 148 / 132 | | 397 / 393 | | 432 / 423 |
| imgfinish | | 1556 / 1178 | | 1371 / 1147 | | 404 / 402 | | 424 / 406 |
| imgwait | | 25 / 0 | | 0 / 0 | | 103 / 92 | | 98 / 96 |
| imgvramdrain | | 205 / 12 | | 17 / 9 | | 252 / 235 | | 252 / 238 |
| CL_InitCGame (s) | 9.8 / 9.4 | 9.6 / 8.9 | 11.5 / 8.0 | 8.3 / 7.0 | 7.9 / 7.6 | 6.8 / 6.6 | 7.9 / 7.8 | 6.6 / 6.3 |
| whole load (s) | 21.3 / 20.9 | 22.8 / 20.2 | 23.7 / 19.7 | 21.1 / 18.5 | 13.1 / 12.6 | 11.6 / 11.3 | 13.0 / 12.9 | 11.5 / 11.1 |

kejim's whole load is 1.5 s shorter on both loads, and its three runs agree closely. On Beauclair the image phase is
0.6-3 s shorter, but its whole load still moves by more than the difference from process to process. On Beauclair
the remaining main-thread image cost is the finish (creation and upload, 1.1-1.6 s). On kejim it is the request
(about 400 ms) and the drains that come before buffer allocations during the scene load (imgvramdrain).

## 10. Round 3 (2026-12-09): the finish's GPU waits, fewer VRAM drains

Commit 1fe303b80 (rd-vulkan). Evidence is in `.codex-research/loadprof/20261209-prof3*`, `-val3*`, `-life3`,
`-budget3` and `-time3`.

**Where Beauclair's finish went.** New `r_loadProfile` slots time every image's Vulkan work:
- `upcreate`: vkCreateImage and its view, 25 ms.
- `upbind`: chunk memory and the bind, 30 ms.
- `updesc`: the descriptor set, 7 ms.
- `upcopy`: the bytes copied into staging memory and the commands recorded, 0.5 s.
- `upflush`: GPU waits, 0.47 s in 255 waits.

The 2 MB staging buffer filled every few images, and each full buffer waited for the GPU's copy.

**Changes:**
- A job's finish uploads through a 64 MB staging buffer and a second one of the same size (host memory). When one
  fills, it is submitted, and the copying goes on in the other. That one is waited for only when its turn comes.
- The spare buffer's copies complete before anything else is submitted that could read their images:
  `vk_end_command_buffer`, the frame's final flush, the end of a drain. It is freed with the staging buffer, and
  before the command pool at shutdown.
- The spare is used only inside a job's finish, so `r_imageThreads 0` uploads as before.
- On Beauclair, `upflush` fell from 0.47 s (255 waits) to 0.01-0.04 s (85 waits).
- `upcopy` (0.5-1.1 s) is now the largest part of the finish. Workers could write straight into staging memory to
  remove it, but that needs a staging reservation made in request order. It was not done.
- A VRAM budget read now skips the drain when the room left exceeds three amounts together: an upper bound of the
  pending images' VRAM, `r_vramFloorMB`, and 2 GB. The bound is file bytes x2 for a DDS and x64 otherwise. The new
  `imgvramskip` slot counts the skips.
  - On kejim the drains (about 250 ms) are gone, with 10 skips.
  - Forced budgets up to 7000 MB still drain, as in round 2. At 9000 MB the skips fire.

**Correctness** (threads 0 vs -1):
- Vulkan validation with synchronization checks on Beauclair: the same messages with and without workers. All of
  them predate this work, and none involves the image uploads.
- The lifecycle run (vid_restart, a map change, a missing-map ERR_DROP, threads toggled -1/0/2): identical hashes.
- Beauclair at `r_vramBudgetMB 9000`, where the skips fire and about 1,360 images are still degraded: identical
  hashes on both loads.
- The owner cut the testing short ("i dont like excessive testing"), so the 2600 MB and normal-budget hash reruns
  were dropped.

**Timing** (`20261209-time3`). One process per setting, alone; the cells are the 1st / 2nd load. The machine was
slower overall than in round 2, and one process each is within the noise below.

| | Beauclair off | Beauclair on | kejim off | kejim on |
|---|---|---|---|---|
| images (ms) | 7781 / 4526 | 3922 / 3156 | 4310 / 3876 | 2136 / 2091 |
| imgfinish (ms) | | 1768 / 1155 | | 364 / 379 |
| upflush (ms) | 650 / 604 | 44 / 27 | 273 / 302 | 30 / 17 |
| whole load (s) | 30.8 / 23.1 | 25.6 / 26.9 | 15.8 / 16.3 | 12.9 / 12.8 |

**Why Beauclair's whole load varies by seconds from process to process.** The slow outlier was always the first
process after a pause:
- In both round 2 and the round 3 profile runs, the image read time (`imgddsread`) and the CPU-only phases were up to
  2x longer.
- A machine-wide disk counter showed that process reading about 8 GB from disk at about 1 GB/s, against about 4 GB
  at 2-3 GB/s for the next ones.
- Beauclair's packs total several GB, the machine has 32 GB of RAM, and the game itself takes 4+ GB.

So the cause is the file cache: whether the map's packs are still cached. Server-side work is not involved; no
dedicated server or other game client ran during these runs. Nothing was changed for this.
