# Rendering optimisation research: the road to 4K60 RT on the RTX 3080

2026-12-18. Owner's ask: 4K60 with RT on the RTX 3080. MSAA is only really needed for hair, so either make hair look
right without it or keep MSAA to the hair. Ray Reconstruction (RR) costs time but looks better, so plan around it. No
cuts to the scene yet. Raster should chase RT quality too.

This is desk research only. I read the code and the measured profiles (docs/renderer-raytracing.md 5, 11.6, 11.15,
11.21, 11.22) and did web research. Nothing was built, rendered or timed for this document (the owner was gaming).
Every 4K figure below is an **estimate** scaled from 1440p runs on this machine, and section 2 says how. The measured
inputs are the clean back-to-back runs (11.21 `wf8-t4-p6/p7`, 11.22 `wf9-s4-p7/p8`, `wf9-w8-rtmsaa`) and the box cost
table (11.6, build c7). The run in 11.15 had another process holding the GPU, so it is used for ratios only.

Implementation times are AI implementation time (a Claude session, including builds and one quick targeted check).

---

## 0. The budget in one paragraph

A 60 fps frame is 16.7 ms. On the 3080, **RR by itself costs 13.6 ms at 4K Quality and 9.7 ms at 4K Performance**
(box, 11.6). That leaves 3 to 7 ms for all raster and RT. The waterfall scene's non-RR work at 4K Performance (1080p
internal) is an estimated 19 to 27 ms with RR's dense paths (section 2). So **4K60 with RR at 4K output is out of reach
on this card, by about 2x, unless RR itself gets cheaper.** Nothing in our own passes can recover 9.7 ms.

There are two realistic routes:

- **The 60 fps route: our denoiser plus DLSS Super Resolution (SR) at 4K Performance.** In the box this measured
  13.3 ms (11.6). Scaled to the waterfall it comes to an estimated 14 to 19 ms. It needs a hair answer, because MSAA
  is switched off whenever DLSS runs (`vk_init.cpp`, `r_ext_multisample && !vk_dlss_active()`). Hair under SR was never
  looked at.
- **The quality route: RR.** At 4K Performance it is about 29-37 ms today (27-34 fps), or about 26-30 ms once the paths
  are made cheaper per pixel (P4). NVIDIA's RR guide rules out our sparse/checkerboard tricks as RR input.
  Alternatively, run RR at a 1440p output, then a cheap spatial upscale to 4K with the hair drawn at 4K. That comes to
  an estimated 15-18 ms at 720p internal, or 23-29 ms at 960p internal.

**One piece of work serves both routes: draw the characters' hair after the upscale, at 4K, with its own 4x MSAA**
(section 4, item H1). It removes the "DLSS means no MSAA" conflict, takes hair out of RR's hands (RR smears it, 11.15),
and costs about 0.5 to 1 ms. The codebase already does almost this for the water's character mirror
(`tr_watermirror.cpp`).

---

## 1. The stack as it runs today (render scene, `r_rt 1`, `r_rtShade 1`)

Order within a frame: front end → raster main view → RT passes → DLSS → post.

| # | Pass (GPU timer label) | Where | Resolution | Work per pixel | Formats / memory | Sync |
|---|---|---|---|---|---|---|
| 1 | Scene cull, sort, occlusion (`scene cull`, `scene occ*`, `scene sort`) | vk_scene.cpp, scene_*.comp | fixed (instances) | — | buffers | graphics queue |
| 2 | Sun cascades (`scene shadow` part of "scene") | vk_scene.cpp | fixed (cascade maps) | depth only | `RENDER_PASS_SUN_SHADOW` | — |
| 3 | Main view (`scene`, `main …`) with 4x MSAA when no DLSS; hair alpha-to-coverage (`r_ext_alpha_to_coverage` 1) | tr_backend.cpp `RB_DrawMainSurfaces`, scene.frag | render res × samples | raster shading; the traced light read per sample (11.15 depth match) | color + depth ×4 samples | — |
| 4 | Water's character mirror (`water chars`) | tr_watermirror.cpp | own square target, `r_sceneWaterCharsSamples` 4 | characters only | own MSAA pass `RENDER_PASS_WATER_MIRROR` | before the frame |
| 5 | SSR / traced water reflection (`scene ssr`) | scene_ssr.comp (`RT_TRACE` variant via `vk_rt_ssr_bind`) | half | 1-2 rays; water trace shaded from 4 light picks | — | compute queue when `r_sceneAsync` (wet ground) |
| 6 | Skinning + character BLAS (`rt skin`, `rt char blas`) | vk_rt.cpp `RT_DrawCharacters` | fixed | — | refit (`ALLOW_UPDATE`, `PREFER_FAST_BUILD`, `MODE_UPDATE`) | graphics queue |
| 7 | TLAS (`rt tlas`) | vk_rt.cpp `RT_BuildTlas` | fixed | full rebuild each frame, `PREFER_FAST_TRACE`; static instances uploaded once | — | graphics queue |
| 8 | Radiance cache resolve (inside `rt shade`) | rt_cache_resolve.comp | `RT_CACHE_ENTRIES`/64 groups | — | hash grid | barrier |
| 9a | Dense shade (`rt shade`) | rt_shade.comp (`RT_REFRACT` variant where thick glass exists) | render res, 8×8 groups | eye ray in a window round the raster depth; mirrors (PSR up to 3); sun shadow ray; 1 diffuse + 1 specular path × `r_rtShadeBounces` 2 (checkerboard lobes on rough dielectrics); NEE at every vertex; cache lookups and training | writes 7 full-res images + RR guides | 1 barrier |
| 9b | Sparse (`rt shade` = paths, `rt shade primary`) — own denoiser only, `.xenv`-gated, **off under RR** | rt_shade.comp `RT_SHADE_PATHS` / `RT_SHADE_PRIMARY` | paths: half size, compacted; primary: full | paths for 1 pixel in 4 per frame; primary gathers 3×3 | `sPathD/S/G` half size | 1 barrier |
| 10 | ReSTIR DI (`rt shade di`) | rt_di_temporal.comp, rt_di_spatial.comp | render res | temporal: 4 candidates + visibility ray (checkerboarded under sparse) + history; spatial: 4 neighbours within 24 px, a Z loop re-evaluating each, + one `rtTransmit` (1-2 queries) | `sResv` RGBA32UI ×2 | 2 barriers |
| 11 | Own denoiser (`rt shade temporal`, `rt shade filter`) — not under RR | rt_shade_temporal.comp, rt_shade_filter.comp | render res | reprojection, moments, clamp; 5 à-trous iterations, 3×3 taps of diffuse + specular + geometry via `imageLoad` | RGBA16F | 1 barrier per iteration |
| 12 | Composite (`rt shade composite`) | rt_shade_composite.comp | render res | demodulated light × albedos, tone; under RR writes HDR input `rrColor` | — | barrier |
| 13 | Blends: water, fall sheets, mist, spray (`scene blend`) | vk_scene.cpp `SCENE_PASS_BLEND` | render res × samples | fill-bound: **5-6 ms at fallA at 1440p**, the same with or without MSAA (11.21) | — | — |
| 14 | DLSS SR or RR (`DLSS …`) | vk_dlss.cpp, vk_dlss_ngx.cpp | **output res** | RR: color, depth, MV, diffuse/specular albedo, normal+roughness (packed), optional before/after transparency | rr guides RGBA8/RGBA8/RGBA16F + RGBA16F color | — |
| 15 | RR tone, grade, bloom, HUD (`grade`, …) | rt_rr_tone.comp, vk_scene_post.cpp | output res | — | — | — |

Points the code shows that matter for cost:

- **Everything RT is on the graphics queue.** A compute-only queue exists (`vk.compute_queue`, vk_instance.cpp:830),
  but only the scene's wet-ground reflections use it (`r_sceneAsync`). TLAS, skinning, BLAS refit and every `rt_*`
  pass run in series with the raster work.
- **Shadow and visibility rays do a full closest-hit traversal.** `rtUnblocked` (rt_trace.glsl) uses
  `gl_RayFlagsNoneEXT` plus the alpha candidate loop, then checks whether the committed hit is a sky surface. It
  cannot use `TerminateOnFirstHit` because sky surfaces live in the same instances (flag `RT_GEOM_SKY`) and must count
  as open. That covers the sun ray, both DI visibility rays and next-event estimation at every path vertex: the most
  common ray type in the frame. Only the glass query uses `TerminateOnFirstHit`.
- **All 23 shade images are allocated whatever the mode** (`RT_EnsureShade`): 20 full size (18 RGBA16F, the two
  reservoirs RGBA32UI) and 3 half size, about 182 bytes a pixel. That is **377 MB at 1080p internal, 671 MB at 1440p
  and 1.51 GB at native 4K.** Under RR the temporal/filter/moment/history images (about 9 × 8 bytes a pixel, roughly
  150 MB at 1080p, 600 MB at native 4K) are never written, except `sDiffTmp`, which holds the before-transparency
  colour. Albedos and emission are RGBA16F where RGBA8 or R11G11B10 would do.
- **The eye ray is re-traced.** It is a short windowed query around the raster depth (`rt_shade.comp`:129). Sparse
  mode traces it twice per traced pixel, once in the paths pass and once in the primary pass.
- **RR gets no specular hit distance and no matrices.** `vk_dlss_ngx_evaluate` sets colour, depth, MV, diffuse and
  specular albedo, packed normal/roughness and the transparency pair. `rt_shade.comp` already computes a specular hit
  distance for our own denoiser. Feeding RR the hit distance was flagged as the next step in December's RT notes and
  never done.
- **RR's guides on character pixels are blank.** `rt_shade.comp` `clearPixel` writes diffuse albedo 0, specular
  albedo 0 and normal (0,0,1) with roughness 1 for every pixel the trace does not own, which means the sky and **every
  character pixel, hair included** (line 121: "the sky, a character: the raster's"). RR therefore sees Tifa's hair with
  no albedo and one flat normal, and has nothing to tell a strand from the background. That is a likely cause of 11.15's
  "RR smears thin strands into blobs". Hair motion vectors are already good: `vk_dlss_motion.cpp` draws Ghoul2 objects
  with their hair-chain bones and the fringe.
- **MSAA is global.** `vkSamples` drives the main render pass, pipelines and attachments. There is a precedent for a
  pass with its own sample count, though: `RENDER_PASS_WATER_MIRROR` draws characters into their own MSAA target,
  occluded by world depth, premultiplied with coverage in alpha, and resolved for the water to read. A hair/character
  overlay can be built the same way.
- BLAS/TLAS work is small: TLAS 0.47 ms and skin + character BLAS 0.05-0.1 ms (section 5 runs). It does not grow with
  resolution. Not worth more work for 4K.

---

## 2. 4K cost estimates per pass

**Method.** Every pass is one of three kinds:

- Render resolution (R): shade, DI, filter, composite, SSR, blend fill and the per-pixel part of the main view. These
  scale with internal pixels.
- Output resolution (O): RR, SR, grade. These scale with 4K output.
- Fixed (F): TLAS, skin, BLAS, cache resolve, cascades, cull. These do not scale.

Internal pixel counts relative to 2560×1440 (3.69 Mpx):

| Mode | Internal pixels | Factor |
|---|---|---|
| 4K native | 3840×2160 | 2.25 |
| 4K DLSS Quality | 2560×1440 | 1.00 |
| 4K Balanced | ~2227×1253 | 0.76 |
| 4K Performance | 1920×1080 | 0.5625 |
| 4K Ultra Performance | 1280×720 | 0.25 |

I split the main view's "scene shadow + rt sun + scene + main after" line (2.6-2.8 ms) into about 1.2 ms fixed
(cascades) and the rest scaled. Total fixed work is about 2.9 ms (that 1.2 plus "other", 1.6-1.7).

**Check against a measured run.** This model predicts RR at 1440p DLSS Quality (1706×960 internal, factor 0.444) in
11.21: fallA 27.6 ms against 26.7 measured, the stone 26.3 against 25.7 measured. That is within 4%, so the
estimates below are probably good to about ±15%.

### 2a. Per pass, the stone view (11.22 p8 sparse / 11.21 p6 dense), ms

| Pass | Class | 1440p native, measured | 4K native (est.) | 4K Perf internal (est.) |
|---|---|---|---|---|
| rt shade, sparse paths | R | 5.54 | 12.5 | 3.1 |
| rt shade primary (sparse) | R | 2.27 | 5.1 | 1.3 |
| rt shade, dense (RR uses this) | R | 29.6 (p6) | 66.6 | 16.6 |
| rt shade di | R | 4.75 | 10.7 | 2.7 |
| rt shade filter | R | 2.69 | 6.1 | 1.5 |
| temporal + composite | R | 0.75 | 1.7 | 0.4 |
| scene ssr (+ water trace) | R | 1.37 | 3.1 | 0.8 |
| scene blend (stone / fallA) | R | 1.60 / 6.24 | 3.6 / 14.0 | 0.9 / 3.5 |
| main view, cascades and the rest | R+F | 2.77 | ~4.7 | ~2.1 |
| other (TLAS, skin, BLAS, cull, grade) | F | ~1.7 | ~1.7 | ~1.7 |
| SR at 4K output | O | — | — | ~1-2.4 (NVIDIA: 3080 Ti 0.87 CNN E/F, 2.06 transformer K; 3.A) |
| RR at 4K output | O | — | — | **9.7** (box, measured) / 13.6 at Quality |

### 2b. Whole frame at 4K, three waterfall views, ms (estimates)

| Configuration | Stone | Walk end | fallA |
|---|---|---|---|
| Native 4K, 4x MSAA, own denoiser, sparse | ~49 | ~38 | ~55 |
| 4K Perf, own denoiser + SR, sparse (hair: see H1) | **~17** | **~14** | **~19** |
| 4K Perf, RR, dense (today's RR behaviour) | ~34 | ~29 | ~37 |
| 4K Perf, RR, paths made cheaper per pixel (P4 a+b, guessed −20-25% of the paths) | ~26-30 | ~23-25 | ~29-32 |
| RR at 1440p output, Perf internal (1280×720), dense + spatial upscale to 4K + 4K hair overlay | ~17 | ~15 | ~18 |
| RR at 1440p output, Quality internal (1706×960), dense + upscale + hair | ~27 | ~23 | ~29 |
| *If the experiment holds:* 4K Perf, RR, sparse under RR (against NVIDIA's guide, P4 c) | ~22 | ~19 | ~26 |

So:

- The own-denoiser + SR route is about 0 to 3 ms from 60 in the waterfall. The fall views are the hard ones, because
  of the mist fill.
- RR at 4K output needs RR to be cheaper than 9.7 ms before 60 is possible.
- RR at a 1440p output with 720p internal is the only RR configuration near 60.

**RR scales with input size as well as output.** In the box, RR at 1440p output cost 6.1 ms at Quality and 3.8 ms at
Performance (11.6). The RR rows above use the measured figure for each mode: 4K Perf 9.7, 1440p Perf 3.8, 1440p
Quality 6.1. Upscale and hair overlay: about 1 ms in total, a guess.

---

## 3. What the outside world does (web research)

Each claim is marked as follows:

- **[read]**: I read it in the source.
- **[snippet]**: it came only from a search summary, so it is unverified.
- **[inference]**: my own reasoning.

Links are in the Sources list at the end.

### 3.A Hair, DLSS and Ray Reconstruction

- **RR's cost on Ampere is the wall** [read, NVIDIA DLSS-RR Integration Guide, NGX 310.x].
  - RR at 4K output, Performance mode, takes **8.75 ms on a 3080 Ti and 13.63 ms on a 3070** with presets Default/F,
    and almost the same with D/E (8.83 / 13.31). Our measured 9.7 ms on the 3080 sits in that bracket.
  - At 1440p output the 3080 Ti takes 3.97 ms.
  - RR allocates **584-624 MB** of VRAM at 4K on RTX 30 cards.
  - Changing the RR preset does not make it cheaper on Ampere.
  - The press (Digital Foundry via Notebookcheck [read], KitGuru [snippet]) reports that the transformer models carry
    a larger penalty on RTX 30 (FP16-only tensor cores): about 17% fps on a 3090 with RR, against about 5% on RTX 40.
- **DLSS Super Resolution is far cheaper** [read, DLSS Programming Guide, 31 Mar 2026]. On a 3080 Ti at 4K
  Performance:

  | SR preset | Model (my label, not the table's) | Cost |
  |---|---|---|
  | E/F | CNN | 0.87 ms |
  | J/K | transformer | 2.06 ms |
  | M | transformer | 4.35 ms |
  | L | transformer | 5.32 ms |

  The guide calls L/M "peak performant on RTX 40 series and above". We set no preset (`vk_dlss_ngx.cpp` has no
  `Hint_Render_Preset`), so the DLL picks its default. Pinning SR to K, or to E for speed, should be explicit on
  Ampere. Expect about 1-2.4 ms on the 3080 [inference: a 3080 is about 10-15% slower than a 3080 Ti].
- **What RR wants as input** [read, RR guide]:
  - Diffuse albedo (sky 0.5) and specular albedo.
  - Normals (RGB16F, world space) and linear roughness, packable into the normal's alpha (we pack it).
  - **Either specular motion vectors or specular hit distance plus the world-to-view and view-to-clip matrices.** We
    give neither.
  - Optional: a **Transparency Overlay**, premultiplied RGBA, which RR upscales but does not denoise (the guide's
    example is particles). Also Colour Before Transparency (presets E/F) and a Responsivity Mask (preset F only, -1 to
    1).
  - At least 32 jitter phases.
  - **No checkerboard input, no screen-space dithering and no correlated hashes**. Use white noise of xxhash32
    quality.
  - **ReSTIR temporal and spatial reuse randomised ("permutation sampling")**, because RR assumes independent samples.
  - No dynamic resolution.
  - The guide has no hair-specific advice. The SR guide recommends **conservative-raster motion vectors for thin
    features** (§3.6.4).
  - `BiasCurrentColor` is now marked "should not be used" with the latest models.
  - **Consequences for our code** [inference]:
    - **`r_rtShadeChecker` is on under RR.** The lobe checkerboard in `rt_shade.comp`:290 is not gated on `rr`, which
      is the kind of input the guide warns against. 11.6's RR bays were measured with it on and matched the reference,
      so treat this as an A/B to run, not a known fault.
    - Sparse paths under RR (P4) are against the guide too.
    - Our ReSTIR DI reuse is not permuted.
- **Indiana Jones strand hair** (id Software / MachineGames, SIGGRAPH 2025 Advances) [read]:
  - A compute software rasterizer writes strands into a tiled hair-only visibility atlas: 64×64 tiles sized to each
    model's screen bounds, about 2 M pixels and 32 MB.
  - Each pixel keeps 3 front fragments plus an additive coverage layer, and coverage is reconstructed analytically.
  - The hair is composited like a transparent object, with exact hair motion vectors.
  - Cost: **1.6-2.4 ms in total** (PS5 Pro 2160p 1.64 ms; Series S 1080p 2.39 ms), about 0.5 ms of it hidden on async
    compute.
  - This is the high end of "MSAA-like coverage for a subset of the screen without frame-wide MSAA".
- **Unreal groom**: hair has its own visibility pass with **a 4-sample MSAA visibility buffer by default**, separate
  from scene MSAA, composed into the frame afterwards [snippet]. Frostbite (Dragon Age: The Veilguard) uses a compute
  hair rasterizer composited at resolve [snippet]. This is the industry pattern H1 follows: MSAA (or coverage) only
  where hair is, resolved into a one-sample frame.
- **AMD TressFX**: per-pixel linked lists or a K-buffer for hair. The "ShortCut" variant bounds memory [snippet].
  Relevant only if hair becomes alpha-blended.
- **Hashed alpha** (Wyman 2017): stable stochastic alpha for hair with TAA [snippet]. The RR guide's ban on dithering
  makes it risky under RR.

### 3.B RT cost

- **NVIDIA RTX best practices** (updated blog) [read]:
  - Variables live across a ray query cost registers.
  - Use compile-time ray flags and 8×8 or 16×8 groups.
  - Mark geometry opaque wherever possible.
  - Refit BLASes for limited deformation and rebuild them now and then.
  - Always rebuild the TLAS with PREFER_FAST_TRACE (we do).
  - Compaction can save up to about 50% for static BLASes (we compact static ones).
  - **Build acceleration structures on async compute, overlapped with G-buffer or shadow raster.**
- **Indiana Jones path tracing** (NVIDIA blogs, RTX 5080) [read]:
  - **Live-state reductions** cut the main trace by 24% together with SER, and still help without SER. They used:
    half4 radiance, half3 throughput, uint16 counters, a packed ray direction, and demodulation moved to a later pass.
    These apply to our inline `rt_shade.comp` on Ampere at no quality cost [inference].
  - OMMs halved the trace in alpha-heavy scenes, but OMM and SER are hardware-accelerated only on RTX 40/50.
  - A forum report describes driver hangs with OMMs on a 3090 Ti [snippet].
  - **Treat SER and OMM as unavailable on the 3080.**
  - Dynamic BLAS compaction saved 41% of BLAS memory.
- **ReSTIR GI** (Ouyang 2021): 9-166× lower MSE than 1-spp path tracing [read, abstract]. **ReSTIR PT / GRIS**
  (Lin 2022) costs about 40-80 ms at 1080p on a 3090 [snippet]. Out of reach for us.
- **SHaRC** (RTXGI 2.0 docs) [read]:
  - The update traces about 4% of paths (one pixel in a 5×5 block).
  - A query ends a path at the first eligible hit, but not when the segment is shorter than a voxel, and checks
    glossy rays with a roughness cone.
  - That matches our cache. We train 25% of pixels (one in a 2×2), about 6× SHaRC's rate, which is a lever on the
    paths pass (P11).
- **NRC** costs about 2-2.6 ms at 1080p on a 3090 [snippet]. Stay with the hash grid.
- **Half-resolution or checkerboard tracing** ships in games (Alan Wake 2 on PS5 Pro traces reflections at half
  resolution in a checkerboard) [read]. Under RR it is not allowed (above), so it belongs to the own-denoiser route.
- **Alan Wake 2 (Remedy, GDC 2025)**: OMM + SER together cut RT by about a third [read]. On Ada only.

### 3.C Raster chasing RT

- **DDGI** (Majercik 2019): probe irradiance with visibility moments against leaks. Cost depends on the number of
  probes, not the resolution. No published ms figures found.
- **AMD Brixelizer GI** (GDC 2024) [read]: sparse SDF bricks and screen probes at half resolution, about **2.2 ms at 4K
  on an RTX 4080**. That suggests about 3-4 ms on a 3080 [inference]. Memory is about 200 MB at half rate plus a
  128 MB SDF atlas.
- **Lumen**: screen traces, then SDF, then hardware RT. Fortnite at 60 fps spent about **4 ms on GI and reflections
  together** at about 1080p internal [snippet]. That is a useful 60 fps budget yardstick.
- **AMD SSSR and Hybrid Reflections**: hierarchical-Z SSR, with rays only where the screen fails. No published ms
  figures.
- **Bend Studio screen-space shadows** (Days Gone): ray-marched sun contact shadows, with public code.
- **GTAO and GTSO** (Activision 2016): AO plus specular occlusion at about 0.5 ms on PS4 at 1080p [snippet]. Lagarde's
  Frostbite PBR notes cover specular occlusion.

### 3.D Reality check

- **Indiana Jones hides path tracing on cards with 10 GiB or less, the 3080 10 GB included** [read, PCGH].
- Shipped hybrid RT on a 3080 at 4K comes near 60 only at DLSS Performance:
  - Cyberpunk's old RT Ultra: 58 fps at 4K DLSS Performance [snippet].
  - Path tracing does not come close (Alan Wake 2: a 4090 gets 32 fps at native 4K [snippet]).
- [inference] This agrees with section 2. 4K60 on this card means:
  - 1080p internal tracing, our own denoiser, DLSS SR (about 1-2.4 ms) and a hair-only coverage pass;
  - or RR at a 1440p output.

  VRAM (10 GB) is a second wall at 4K: RR alone is about 600 MB.

---

## 4. Ranked opportunities for RT cost and quality (the 4K60 path)

Ranked by how much of the gap to 60 each closes, per hour of work. Gains are at 4K Performance internal unless noted.
The "1440p" figures are for today's native-1440p mode.

### H1. Hair (and characters) drawn after the upscale, at output resolution, with their own 4x MSAA — **the key unlock**

- **What.** After DLSS (SR or RR) and RR's tone pass, but before grade, bloom and HUD, draw the main view's
  characters' alpha-tested hair stages again. Optionally draw whole characters. They go into a separate MSAA target at
  output resolution: premultiplied colour, coverage in alpha, depth-tested against the world.
- **World depth.** Either the output-resolution depth upsampled from the render depth (nearest of the 2×2 by depth, as
  `rt_rrguide.comp` already does), or the character's own opaque depth drawn first in the same pass.
- **Resolve.** Composite over the upscaled frame.
- **Before the upscale,** hair stays in the frame as it is now, so RR and SR see a body. The overlay replaces those
  pixels with the 4x MSAA strands. Alternatively, before the upscale, write hair pixels with proper guides (P2) so RR
  does not smear the base it shows through the fringe.
- **Why it fits our code.**
  - Characters are raster-shaded even under `r_rtShade` (11.21: "her hair is raster-shaded… characters are not
    traced"), so nothing traced is lost by shading them after the upscale.
  - `RENDER_PASS_WATER_MIRROR` (`tr_watermirror.cpp`, `r_sceneWaterCharsSamples`) is the template: its own sample
    count, characters only, world-depth occlusion, a premultiplied target with coverage alpha, a resolve.
  - Alpha-to-coverage hair (`r_ext_alpha_to_coverage` 1, the one-pixel ramp on Ghoul2) then works again, because the
    overlay pass has samples.
- **Target size.** Size the target to the characters' screen rectangle, as the water mirror crops to
  `R_WaterMirrorRect`. A full-screen 4K 4x target would bring back the ~400 MB this saves.
- **Expected cost.** The hair covers a small part of the screen, so the cost is a 4x MSAA raster of one or two
  characters' hair at 4K. My guess is about 0.5-1 ms (for scale, raster 4x MSAA of the whole 1440p stone frame is
  6.4 ms, 11.21; Indiana Jones' far more elaborate hair costs 1.6-2.4 ms).
- **What it removes.**
  - The need for global MSAA, which also lets 4K native and DLAA run without MSAA buffers. Four samples of colour and
    depth at 4K are about 400 MB.
  - RR's hair smear, in the pixels the overlay covers.
- **Quality.** Hair as at 4x MSAA today: the owner's standard (MSAA 4).
- **Risk: medium.**
  - Hair is lit by the frame's raster lights either way, but it must be drawn in the same colour space RR's tone pass
    leaves.
  - Characters' contact shadows and occlusion (vk_charocc) must read the same inputs.
  - Where the world occludes hair, the depth is upsampled from the lower internal resolution, and that depth is
    **jittered** under DLSS: un-jitter it, or test with a small tolerance. The edge between a strand and a wall in front
    of it stays at internal resolution.
  - The hair left in the pre-upscale frame may leave a smeared halo beside the overlay's strands. Clearing hair pixels
    to the background before the upscale is not possible (nothing is behind them), so this needs testing. P2's guides
    reduce the smear underneath.
  - Translucent things drawn after hair (mist in front of her) would be composited under it: either keep the
    overlay's depth test against the blends' coverage, or limit the overlay to the opaque/alpha-tested part and accept
    mist under strands.
- **Alternatives, from the research (3.A):**
  - Hand the lit hair to RR as its **Transparency Overlay**, which RR upscales without denoising. This is cheaper to
    build, but the hair is still upscaled from internal resolution, so strands are softer than 4x MSAA at 4K.
  - Indiana Jones' compute hair rasterizer with analytic coverage: the high end, about 2 ms, and days of work.
- **AI implementation time:** about 4-6 h, including builds and a hair crop check at 4K Perf.

### P1. Visibility rays that stop at the first hit (sky in its own instance mask)

- **What.**
  - Move sky surfaces into their own BLAS instance with a new mask bit (`RT_MASK_SKY` 0x20). They are currently
    geometries flagged `RT_GEOM_SKY` inside the world and scene instances.
  - Closest-hit rays include the mask and keep treating a sky hit as a miss.
  - `rtUnblocked` excludes it and uses `gl_RayFlagsTerminateOnFirstHitEXT`. Opaque geometry already skips the
    candidate loop (`VK_GEOMETRY_OPAQUE_BIT_KHR`), and alpha-tested geometry keeps it.
- **Why it fits our code.** Every NEE sample on every path vertex, the sun ray, and both DI visibility tests go
  through `rtUnblocked`/`rtTransmit`. NVIDIA's ray tracing best practices recommend terminate-on-first-hit for shadow
  rays (3.B).
- **Gain (guesses, not measured).** Shadow rays may be 30-50% of rays here. A first-hit stop shortens traversal most
  in dense scenes (foliage, the cliff). Estimate: 1440p native −1.5 to −3 ms across shade + DI; 4K Perf −0.8 to
  −1.7 ms. Worth a single A/B when the GPU is free.
- **Quality — one behaviour change.** Today a sky surface as the *closest* hit counts as open. With the sky excluded
  from visibility rays, geometry *beyond* a sky surface would newly block. That matters for the 65536-unit sun ray on
  BSP maps, where sky brushes box the world and outside geometry (skybox portals, other areas) could cast shadows in.
  - Fix: cap the sun ray at the sky shell's distance, or put geometry outside the shell under its own mask.
  - Render scenes are open, so they are unaffected.
- **Risk: low-medium.** The BSP's sky surfaces are handled in `RT_AppendSurface`/`vk_rt_world_load`.
- **AI implementation time:** about 2 h.

### P2. Proper RR guides: character pixels, specular hit distance, matrices, real specular albedo

- **What.**
  1. On character pixels, write diffuse albedo, normal and roughness from the raster (a guide write in the character
     draw, or a small pass over the motion pass's character mask) instead of `clearPixel`'s zeros.
  2. Pass `pInSpecularHitDistance` plus the world-to-view and view-to-clip matrices. `rt_shade.comp` already computes
     the hit distance for our own denoiser.
  3. Specular albedo from our split-sum (`sSpecAlb`) everywhere. The old `rt_rrguide.comp` writes a constant 0.04.
     The shade path's guide write should be confirmed to carry the real value.
- **Why it fits our code.** NVIDIA's RR integration guide treats the hit distance and correct albedos as primary
  quality inputs, especially for reflections and thin features (3.A). Blank guides on hair are the likeliest cause of
  the smear.
- **Gain:** quality, not time: less hair smear, steadier reflections. It changes what RR can be trusted with before H1
  is done.
- **Risk:** low. **AI implementation time:** about 2-3 h, plus an RR crop check.

### P3. Mist and spray at reduced resolution (no content cut)

- **What.** Draw `scene blend`'s particle cards (mist, spray, the fall's edge strands) into a half-resolution
  offscreen target. Composite with a depth-aware (bilateral) upsample. Water and the fall sheets stay at full
  resolution.
- **Why it fits our code.** At fallA, `scene blend` is 5-6 ms at 1440p native whatever the MSAA: fill-bound
  overdraw of soft cards (11.21, 11.22). It is the largest single raster cost in the waterfall and grows 2.25× at 4K
  native. Low-resolution particles are a standard shipped technique.
- **Gain:** about 60-70% of the cards' share. fallA at 1440p native about −3 to −4 ms; at 4K Perf internal about −2
  ms.
- **Quality:** soft mist is low-frequency, so there is little visible change. Hard edges of cards crossing
  foreground need the bilateral upsample.
- **Risk:** medium (sort order with the full-resolution blends). **AI implementation time:** about 3-4 h.

### P4. Cheaper paths under RR (sparse is against NVIDIA's guide)

- **What.** The dense paths under RR are 16.6 ms at 4K Perf internal, against about 4.4 sparse. That −12 ms is the
  biggest lever on the RR route (section 2b: 34 → 22 ms at the stone). But the RR guide forbids checkerboard and
  dithered input and asks for independent samples (3.A), so lifting the `!rr` gate on `r_rtShadeSparse` is a guess
  against the vendor's rules.
- **Options, in order of how well they respect RR's assumptions:**
  - (a) **Cheaper per-pixel paths:** 1 bounce plus the cache under RR (−1.3 to −3 ms at 1440p native measured with
    sparse, more when dense), the cache training share cut (P11), and the live-state diet (P12).
  - (b) Paths every pixel, with the specular lobe's path only where roughness < ~0.6 and the cache's light above that
    (RR denoises a cache-terminated signal fine, since it is per pixel).
  - (c) Sparse under RR as an experiment only, judged on the walk.
- **Also:** A/B `r_rtShadeChecker` off under RR (it is a checkerboard, which the guide warns against). It costs about
  +0.1 to +1.6 ms (11.6, 11.21), and 11.6's bays were fine with it on.
- **Gain:** (a)+(b) maybe −4 to −8 ms at 4K Perf internal (estimate); (c) −12 ms.
- **AI implementation time:** about 2-3 h plus an RR look check on the walk.

### P5. ReSTIR DI cost (4.4-4.75 ms at 1440p: as much as the sparse paths)

- **What to look at.**
  - The spatial pass's Z loop re-evaluates every neighbour (`diSurface` + `diEval`, emissive triangle fetches through
    buffer references) after the selection loop. That makes about 9 surface or light evaluations a pixel on top of
    the temporal pass's 4 candidates + history.
  - The 24-pixel random neighbourhood is cache-unfriendly.
  - Under sparse, the temporal pass's checkerboarded visibility test saved nothing, because lanes idle inside 8×8
    groups (11.21). A compacted half-size test would.
  - Options:
    - Fewer spatial samples (2-3) with a smaller radius at 4K Perf.
    - Fold the Z test into the selection loop (pairwise/streaming MIS as in Wyman et al.'s course notes).
    - Store the target's luminance per neighbour to avoid the second `diEval`.
    - Run DI at half resolution with a joint upsample, as RTXDI's "checkerboard" mode does.
- **Gain:** estimate −1 to −2 ms at 1440p native, −0.6 to −1.2 ms at 4K Perf.
- **Risk:** low-medium (DI boiling filter and noise).
- **AI implementation time:** about 3 h. A 5-minute timestamp split of the two DI passes first, when the GPU is idle,
  to see which one is the cost.

### P6. Image diet (VRAM and bandwidth)

- **What.**
  - Allocate the denoiser-only images (histories, moments, filter ping-pong, outputs) only when our denoiser runs.
  - Make `sDiffAlb`, `sSpecAlb` and `sEmis` RGBA8 or R11G11B10F.
  - Pack `sGeo` (octahedral normal + depth + roughness) into RGBA16F, or RG32UI if it is not already minimal.
- **Gain:** 150-600 MB of VRAM, the larger figure at native 4K, which matters on a 10 GB card with 4K textures and
  Tifa-class characters.
- **Time:** a few % of the bandwidth-bound filter and temporal passes (about −0.1 to −0.3 ms).
- **Risk:** low. **AI implementation time:** about 1.5 h.

### P7. À-trous filter in shared memory, or fewer iterations at 4K

- **What.** The filter is 5 iterations × 9 taps × (diffuse + specular + geometry), all `imageLoad`, and costs
  2.4-2.9 ms at 1440p.
  - Load an 8×8 tile + apron into shared memory per iteration for the first 1-2 steps.
  - Or fold the first iteration into the temporal pass.
  - Or use 4 iterations at 4K Perf internal: −0.5 ms measured at 1440p for `r_rtShadeFilter 4`, 11.21.
- **Gain:** −0.5 to −1 ms at 1440p native, −0.3 to −0.6 ms at 4K Perf. **Risk:** low. **AI implementation time:**
  about 2 h.

### P8. Async compute: RT beside the fill-bound blends and the cascades

- **What.** Move independent work to `vk.compute_queue`:
  - TLAS build, skin and BLAS refit can overlap the sun cascades.
  - The path trace can overlap `scene blend` (mist and spray are ROP/fill-bound; the path trace is RT-core and
    ALU-bound) once the opaque depth is resolved.
  - This needs semaphores between the queues and queue-family ownership of the shade images. `vk_scene.cpp` already
    does this for the wet ground's reflections.
- **Why.** Ampere overlaps compute with graphics. NVIDIA's guidance is to pair work that stresses different units
  (3.B).
- **Gain:** up to the smaller of the two overlapped passes, typically 10-30% of it. fallA at 1440p native maybe −1 to
  −2 ms. Uncertain until measured.
- **Risk: medium-high:** frame-order changes (the early composite feeds scene.frag in the same frame). **AI
  implementation time:** about 4-6 h.

### P9. RR cost itself (the biggest single number), and SR's preset

- **RR presets do not help.** NVIDIA's table shows D/E and Default/F within 0.4 ms of each other on RTX 30 (3.A). The
  only lever on RR's 9.7 ms is the output size: **RR at 1440p output** (3.8 ms at Performance, 6.1 ms at Quality on our 3080 in the box, 11.6) plus a cheap spatial
  upscale to 4K, with H1 drawing the hair at 4K. Section 2b gives this route about 12-18 ms.
- **SR's preset matters on Ampere.**
  - We set none, so the DLL's default runs, which is probably transformer K in 310.x (*verify in the log*).
  - K costs about 2 ms at 4K Perf on a 3080 Ti, against 0.87 ms for CNN E.
  - Add a cvar for the SR preset (`NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_*`; check the names in the SDK header),
    and leave L/M off on Ampere.
- **AI implementation time:** about 1 h for the preset cvar; about 3 h for the two-stage upscale.

### P10. Eye hit from a visibility buffer (no re-trace)

- **What.** Raster writes instance and primitive IDs, plus barycentrics or a derivative of them, for traced surfaces.
  `rt_shade.comp` rebuilds the hit from them instead of tracing in a window round the depth, and sparse's two eye
  traces go away.
- **Gain:** about −0.3 to −0.6 ms at 4K Perf (estimate). **Risk:** medium: every scene draw would need IDs; refraction
  and mirrors still trace. **AI implementation time:** about 4 h. Low priority.

### P11. Train the radiance cache on fewer pixels

- **What.** Today a quarter of the pixels a frame (one of each 2×2, rotating) train the cache and go one hit deeper
  (11.1, 11.6). Under sparse, half of the traced pixels do. NVIDIA's SHaRC trains about 4% (one pixel per 5×5, 3.B).
  - Try 1/9 (3×3 rotating) and 1/16 at 4K Perf internal: more pixels a frame exist there, so the cache's sample count
    per cell holds up.
  - Watch the bridge planks' glints, which smoothed when *more* pixels trained (11.21), and the box's brightness
    (0.99 with deeper training).
- **Gain:** the training paths' extra hit on 25% of pixels is about 0.25 of a bounce frame-wide. Estimate −0.5 to
  −1.5 ms at 1440p dense, less sparse. **Risk:** low. **AI implementation time:** about 1.5 h.

### P12. Live-state diet in `rt_shade.comp` / `rt_path.glsl`

- **What.** The Indiana Jones measures (3.B) applied to our inline shader. A ray query holds traversal state, and
  everything live across `rayQueryProceedEXT` costs registers and occupancy.
  - Throughput as half3 and radiance as half4.
  - uint16 counters, and packed directions and flags.
  - Turn the path loop's per-lobe state into a branch.
  - Keep demodulation out of the loop.
  - We have seen this effect once: compiling the path once instead of inlining it twice took 4.6 → 4.0 ms (11.6).
- **Gain:** 10-25% of the path pass, estimate −0.5 to −1.5 ms at 1440p sparse, more dense. **Risk:** low (precision
  of half throughput over 2-3 bounces is fine). **AI implementation time:** about 3 h, with a register count check
  from the SPIR-V compiler.

### P13. ReSTIR DI reuse made RR-safe

- **What.** RR asks for permuted (randomised) temporal and spatial reuse so its samples stay independent (3.A). Our
  temporal pass reads the same reprojected pixel, and the spatial pass picks random neighbours in a 24-pixel disc.
  Add a per-frame random permutation of the temporal source (a ±1-pixel shuffle within the reprojected 2×2; my reading of the guide's "permutation sampling", not its code), as in
  the guide.
- **Gain:** quality (less RR blotching on lit areas). **AI implementation time:** about 1 h.

### Not worth chasing on this card

- **SER, opacity micromaps:** Ada-only hardware. The 3080 has neither (3.B).
- **The ray tracing pipeline instead of ray query:** our passes are inline compute, which NVIDIA considers fine for
  simple shading. Not worth a rewrite.
- **BLAS/TLAS:** < 0.6 ms in total, resolution-independent.
- **Neural Radiance Cache:** an SDK with tensor-core cost, and our hash-grid cache already gives further bounces
  cheaply.

---

## 5. Ranked opportunities for raster chasing RT (`r_rt 0`)

**First, what already exists but defaults to off.** Turning these on is free work: compare each against the RT
reference with the existing tools (`rt_dumpAccum`, `example.py`).

| Cvar (default 0) | What it is | What it brings toward RT |
|---|---|---|
| `r_sceneAO` | SSAO on the ambient | ambient occlusion like the traced GI's |
| `r_sceneBounce` | SSGI bounce from AO's samples | colour bleed |
| `r_sceneContactShadow` | screen ray to the sun | small sun shadows the cascades miss |
| `r_sceneSpecOcclusion` | Lagarde specular occlusion | darker reflections in creases |
| `r_sceneSsrGlossy` | glossy SSR | rough reflections |
| `r_sceneMicroShadow` | AO cone on the sun | micro shadows from the material's AO |
| `r_sceneAOMultiBounce` | GTAO multi-bounce | bright surfaces keep their colour in AO |
| `r_sceneShadowSoft` | wider PCF | softer sun penumbrae |

**R0. A raster "look preset" per scene** that turns these on where they match the reference, with a one-run
comparison sheet. Free in performance terms (each is 0.1-0.5 ms at half size). AI implementation time: about 2 h.

**What is actually missing**, ranked:

1. **R1. An RT-baked probe or lightmap GI for scenes without FF7 PLE probes.**
   - The raster tier's ambient on scenes outside FF7 is a flat hemisphere or q3map2 bakes. Mesh-heavy (misc_model)
     rooms bake "mottled and dark" (11.13, a converter limit).
   - We already have a reference path tracer that shares the RT tier's material (`rt_reference.comp`, `rt_path.glsl`).
     Use it at load time or offline to bake a DDGI-style irradiance probe grid (or lightmaps) into a `.xple`-like file
     the raster tier reads through the existing PLE path (`r_scenePle`).
   - This is the single biggest step toward RT-like GI in raster. It costs nothing at run time beyond a probe lookup.
   - Static only (moving lights excluded). DDGI (Majercik 2019) is the reference for probe layout and visibility (3.C).
   - AI implementation time: about 6-8 h (baker, file, reader hook, a box comparison).
2. **R2. Planar reflection of the scene for the dominant water plane.**
   - Raster water mirrors only what the screen holds, plus probes. It already has a mirrored character pass
     (`tr_watermirror.cpp`) with the plane, the clip and the ripple offsets.
   - Extend it to the scene's static geometry at reduced resolution (half or quarter) with the same occlusion and
     ripple logic. The pond then shows the red post, the bridge and the fall as the RT pond does.
   - Cost: a second, cheaper scene view (estimate 1-3 ms at 1440p, depending on how much is drawn; cull by distance).
   - AI implementation time: about 4-6 h.
3. **R3. Shadows for moving casters from scene lights** (the drifting toro, characters under lanterns).
   - Raster lantern shadows are static maps (11.22). Redraw a light's map only when a dynamic caster is inside its
     radius, with the drift instances.
   - AI implementation time: about 1-2 h (estimated in 11.22). Cost: per light per frame while a caster is near.
4. **R4. Contact-hardening sun shadows (PCSS) and soft lantern shadows,** to match the RT tier's jittered sun disk
   and area lights. A blocker search over the cascade, then a variable-radius PCF.
   - About 0.3-0.8 ms at 1440p.
   - AI implementation time: about 2-3 h.
5. **R5. Screen-space refraction through water and thick glass.**
   - Raster water reads the frame without bending. Offset the refracted lookup by the normal and the depth
     difference.
   - Cheap (<0.2 ms). AI implementation time: about 2 h.
6. **R6. SSR with a probe-and-planar fallback order** (SSR → planar R2 → PLE reflection capture → sky) instead of
   SSR → probe. That follows the hybrid reflections approach (3.C). It mostly falls out of R2.

---

## 6. Recommended order to reach 4K60 RT

Ranked by the gap closed per hour, keeping RR as the quality mode.

0. **Zero-code first test: `r_charHairCoverage 1`** (default 0). This is the existing one-sample hair-edge path: it
   blends alpha-tested hair fringes over the opaque scene without MSAA (`RB_DrawMainSurfaces`), and the motion pass
   already gives the fringe the hair's motion (`vk_dlss_motion.cpp`:464). Look at Tifa's hair under SR and RR with it
   on before building anything.
1. **P2 + the checker A/B (RR guides on hair, hit distance, specular albedo; `r_rtShadeChecker` off under RR)**,
   about 2-3 h. Cheap, and it shows how much of the hair smear was our own doing.
2. **H1 (characters' hair drawn after the upscale at 4K with 4x MSAA)**, about 4-6 h. This unlocks DLSS for the MSAA
   look on both routes.
3. **P1 (first-hit visibility rays)**, about 2 h. Free speed everywhere.
4. **P9's SR preset cvar + P6 (image diet)**, about 2.5 h. Up to −1.2 ms of SR on Ampere, and VRAM headroom for 4K.
5. **Measure** the own-denoiser + SR route at 4K Perf on the stone, walk and fallA views, with hair via H1. One clean
   run when the GPU is free. The estimate is 14-19 ms, so this is the likely 60 fps mode.
6. **P3 (half-resolution mist)**, about 3-4 h. This closes fallA.
7. **P12 (live-state diet), P11 (cache training share), P5 (DI)**: −2 to −4 ms at 1440p together (estimate). This
   gives margin on both routes.
8. **The RR quality mode:** P4 (cheaper per-pixel paths under RR), P13, and RR at 1440p output plus an upscale (P9).
   Estimates: about 26-30 ms (33-38 fps) with RR at 4K Perf; about 15-18 ms (55-65 fps) with RR at 1440p output from
   720p internal, upscaled to 4K with the hair drawn at 4K.
9. P7 (filter) and P8 (async) as needed for what is left.

Raster, in parallel when convenient: R0 (presets of what exists), then R1 (RT-baked probes), then R2 (planar water).

---

## Sources

- NVIDIA DLSS-RR Integration Guide (NGX 310.x): https://github.com/NVIDIA/DLSS/blob/main/doc/DLSS-RR%20Integration%20Guide.pdf
- NVIDIA DLSS Programming Guide (31 Mar 2026): https://github.com/NVIDIA/DLSS/blob/main/doc/DLSS_Programming_Guide_Release.pdf
- Strand Hair in Indiana Jones and the Great Circle, SIGGRAPH 2025 Advances: https://www.advances.realtimerendering.com/s2025/content/Strand%20Hair%20in%20IJGC%20-%20Final%20Slides%20(Post-Conference).pdf
- Unreal groom scalability: https://dev.epicgames.com/documentation/unreal-engine/groom-scalability-and-performance-with-unreal-engine
- EA, strand hair in Dragon Age: The Veilguard: https://www.ea.com/technology/news/strand-hair-dragon-age-the-veilguard
- AMD TressFX 3.1: https://gpuopen.com/tressfx-3-1/
- Wyman, Hashed Alpha Testing: https://research.nvidia.com/labs/rtr/publication/wyman2017hashed
- Notebookcheck on DLSS 4.5 and RTX 30: https://www.notebookcheck.net/Nvidia-DLSS-4-5-brings-2nd-gen-Transformer-and-6x-multi-frame-gen-to-RTX-50-Blackwell-RTX-20-and-RTX-30-stand-to-benefit-with-caveats.1197464.0.html
- PCGH, DLSS 4.5 RR benchmarks: https://www.pcgameshardware.de/Nvidia-Geforce-Grafikkarte-255598/Specials/DLSS-45-Ray-Reconstruction-Release-Test-Benchmarks-1552042/3/
- NVIDIA, best practices for RTX ray tracing (updated): https://developer.nvidia.com/blog/best-practices-for-using-nvidia-rtx-ray-tracing-updated/
- NVIDIA, AS compaction tips: https://developer.nvidia.com/blog/tips-acceleration-structure-compaction
- Indiana Jones PT: SER and live state: https://developer.nvidia.com/blog/path-tracing-optimization-in-indiana-jones-shader-execution-reordering-and-live-state-reductions/
- Indiana Jones PT: OMM and dynamic BLAS compaction: https://developer.nvidia.com/blog/path-tracing-optimizations-in-indiana-jones-opacity-micromaps-and-compaction-of-dynamic-blass
- Microsoft, D3D12 opacity micromaps (Alan Wake 2 figure): https://devblogs.microsoft.com/directx/d3d12-opacity-micromaps/
- Remedy, Alan Wake 2 on PS5 Pro: https://remedygames.com/article/alan-wake-2-on-playstation-5-pro---behind-the-scenes
- ReSTIR GI (Ouyang 2021): https://research.nvidia.com/publication/2021-06_restir-gi-path-resampling-real-time-path-tracing
- GRIS / ReSTIR PT (Lin 2022): https://research.nvidia.com/labs/rtr/publication/lin2022generalized
- SHaRC integration guide: https://github.com/NVIDIAGameWorks/Spatial-Hash-Radiance-Cache/blob/main/docs/Integration.md
- Neural Radiance Cache paper: https://arxiv.org/pdf/2106.12372.pdf
- DDGI (Majercik 2019): https://research.nvidia.com/publication/2019-05_dynamic-diffuse-global-illumination-ray-traced-irradiance-fields
- AMD Brixelizer GI, GDC 2024: https://gpuopen.com/download/GDC2024_GI_with_AMD_FidelityFX_Brixelizer.pdf
- Lumen in Fortnite: https://www.unrealengine.com/en-US/tech-blog/lumen-brings-real-time-global-illumination-to-fortnite-battle-royale-chapter-4
- AMD SSSR: https://gpuopen.com/fidelityfx-sssr/ ; Hybrid Reflections: https://gpuopen.com/learn/hybrid-reflections/
- Bend Studio screen-space shadows: https://www.bendstudio.com/blog/inside-bend-screen-space-shadows/
- GTAO / GTSO (Activision): https://research.activision.com/publications/archives/atvi-tr-16-01practical-realtime-strategies-for-accurate-indirect-occlusion
- Lagarde & de Rousiers, Moving Frostbite to PBR: https://blog.selfshadow.com/publications/s2014-shading-course/frostbite/s2014_pbs_frostbite_slides.pdf
- PCGH, Indiana Jones path tracing VRAM: https://www.pcgameshardware.de/Indiana-Jones-und-der-Grosse-Kreis-Spiel-74506/Specials/Pathtracing-vs-Raytracing-Benchmarks-Test-Release-1461366/
- Neural hair G-buffer AA (arXiv 2605.17557): https://arxiv.org/abs/2605.17557

Some pages could not be opened (403 errors from TechPowerUp, TechSpot and the EG digital library). Numbers from them
are marked [snippet] in section 3.
