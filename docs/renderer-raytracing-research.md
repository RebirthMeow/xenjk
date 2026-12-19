# Ray-traced lighting for rd-vulkan: research and plan

Written 2026-12-14 for Xen. This is research only: no code has changed. Estimates are **AI implementation time**:
how long a Claude thread would take, builds and a quick in-game check included. One "day" in the plan is one thread
working session of about 5 to 7 hours.

Contents:

1. What xenjk already has (and two corrections to the pitch)
2. Xen's links: WTS_RTX.pdf, reflection probes + SSR, surfel GI, CORTAO
3. Existing implementations worth studying
4. Papers and SDKs
5. Recommended architecture
6. Day-by-day plan
7. Risks and open questions
8. Sources

---

## 1. What xenjk already has

Read from `codemp/rd-vulkan` (GitHub master and Xen's local tree have the same file set).

| Piece | Where | What it gives ray tracing |
|---|---|---|
| Vulkan 1.2 device, buffer device address, descriptor indexing, push descriptors, timeline semaphores, Vulkan memory model | `vk_instance.cpp:700-800` | BDA is the hard prerequisite for acceleration structures and is already on. The bundled `vulkan_core.h` already defines `VK_KHR_acceleration_structure`, `VK_KHR_ray_query` and even `VK_KHR_opacity_micromap`, so no header update is needed. |
| Render scenes (`.xscn`): one device-local vertex and index buffer, storage buffers of instances, meshes and LODs, GPU culling, GPU-driven indirect draws, bindless image array, material buffer | `vk_scene.cpp` header comment, `scene_cull.comp`, `scene_compact.comp` | The ideal shape for BLAS/TLAS: one BLAS per unique mesh LOD, one TLAS instance per placement, and the material buffer + image array are already what a hit shader needs. Beauclair city: 79,939 instances of 4,097 meshes, 8.8 M triangles at LOD 0 (`docs/levelport-beauclair.md:440`). |
| BSP world in a static device-local VBO | `vk_vbo.cpp` | One or a few BLASes per map, built once at load. Patches are already tessellated. |
| Ghoul2 models **skinned on the GPU** (bone palettes in the geometry buffer, skinning in the vertex shader) | `tr_ghoul2.cpp:4395-4544`, `vk_dlss_motion.cpp` | The pitch said "CPU-skinned"; they are not. That is good news: a compute pass can run the same skinning math into a buffer and the BLAS is refit from it on the GPU, with no CPU upload. |
| DLSS Super Resolution through **NGX directly** (no Streamline), camera motion from depth, Ghoul2 object motion from this and last frame's bone palettes | `vk_dlss_ngx.cpp`, `vk_dlss_motion.cpp`, `dlss_objmotion.vert` | Ray Reconstruction is a second NGX feature (`NVSDK_NGX_Feature_RayReconstruction`, `nvngx_dlssd.dll`) next to the existing one. The motion vectors it needs are done, which is usually the hardest input. |
| Sun cascades with normal-offset PCF, static shadow maps for the scene's shadow-casting lights (atlas) | `vk_sunshadow.cpp`, `scene.frag` | Kept as the fallback and for the far range; RT sun shadows replace the near cascades. |
| Clustered lights (40 x 24 x 32 froxels, 126 lights a cluster), point, spot, box-interior and **tube** lights | `scene_cluster.comp`, `scene.frag:691` (`tubeFalloff`) | The per-pixel light list for picking which lights get shadow rays. Tube-light falloff already exists, so sabers as tubes reuse it. |
| World light grid for the scene's lights (every light reaching each cell) plus the BSP light grid | `vk_lightgrid.cpp`, `vk_scene.cpp` (`Scene_BinLights`) | Lights that reach a ray **hit point** off screen, where the view's clusters do not exist. |
| Reflection probes: `misc_cubemap`, parallax correction against a box fitted at load, 8-probe blend, roughness cut, specular occlusion, irradiance for model ambient | `vk_cubemap.cpp`, `tr_bsp.cpp:3156`, `r_cubeMap*` | The miss fallback for RT reflections. |
| SSR, but only for the render scenes' wet ground: half-size history, glossy jitter, temporal settle | `scene_capture.comp`, `scene_ssr.comp` | Stays as the non-RT path; the RT path replaces it. |
| GTAO (`r_ssao`, `r_charAO`), with normals reconstructed from depth | `vk_ssao.cpp`, `ssao.frag` | Where CORTAO would drop in. |
| PBR materials (`r_pbrMaterials`: detail normals, skin SSS, hair anisotropy, cloth sheen, masks, emissive, layers) | `tr_shader.cpp`, `vk_scene_*.cpp` | Albedo, roughness and metalness exist per material for RR's guide buffers and for hit shading. |
| GPU timing per pass (`r_gpuTimes`) | `vk_gputime.cpp` | Every new pass is measured with no new tooling. |
| Async compute queue already used for SSR (`r_sceneAsync`) | `vk_scene.cpp` | BLAS refits and the TLAS build can overlap the depth prepass, as GIBS does. |

**What is missing**, and it shapes the plan:

- **No G-buffer.** xenjk is forward shaded with a depth prepass. SSAO reconstructs normals from depth. Ray tracing
  from compute needs a per-pixel normal, roughness and albedo, and DLSS RR needs them as guides. The depth prepass
  has to grow a thin G-buffer (two colour targets). This is the single biggest piece of plumbing, because the BSP
  side has many pipeline permutations (`gen_frag.tmpl`, `light_frag.tmpl`).
- **No bindless images on the BSP side.** Alpha-tested BSP surfaces (grates, leaves) need their texture at a ray hit.
  The scene layer already has a bindless array; the BSP's images need one too (or alpha-tested BSP surfaces are left
  out of the BLAS at first).

**Two corrections to the original pitch:**

1. Ghoul2 models are GPU-skinned, not CPU-skinned (see above). The per-frame BLAS cost is a compute skinning pass
   plus a refit, which is small (estimate 0.1 to 0.3 ms for 16 to 32 characters at a reduced LOD; to be measured).
2. "Beauclair's 2.7 M terrain triangles": the census in `docs/levelport-beauclair.md` gives the whole city scene as
   8.8 M triangles at LOD 0 over 4,097 unique meshes. The BLAS cost scales with unique meshes, not placements, so the
   right lever is which LOD each BLAS is built from (section 5.2).

**The frame budget matters.** Xen's stated goal for Kabuki is 240 fps at 4K (about 4.2 ms), and Kabuki is at
~8.7-9.3 ms now. On the RTX 3080 that the docs name as the test machine, no form of RT GI fits a 4 ms frame. So RT
lighting should be a **looks mode** (`r_rt 1`, latched) alongside the competitive raster path, which stays exactly as
it is when `r_rt 0`. Realistic target for the RT mode: 60 to 120 fps at 4K with DLSS Performance (1080p internal).

---

## 2. Xen's links

### 2.1 WTS_RTX.pdf ("Symplectic Ray Relaxation", A. M. Schutza, Jan 2026)

**What it is.** A four-page, self-published draft marked "Confidential IP Draft". It claims O(1) global illumination
by treating radiance as a scalar field Φ that relaxes under a screened Poisson equation (∇²Φ − Φ/β = −J), with β a
"material stiffness" from roughness/metalness. Rays are traced sparsely (section 3.1 says one ray per 4x4 block,
which is 1/16 of a ray a pixel; Algorithm 1 says 0.25 rays a pixel, so the draft contradicts itself), and the gaps are filled by iterating a diffusion step "on Tensor Cores".

**What it would bring to xenjk: nothing usable as a method.** Reasons, concretely:

- There are no results: no images, no timings, no error measurements, no comparison against a reference. The claims
  (75-90% less RT core load, photorealistic, "O(1) relative to light count") are asserted, not shown.
- A scalar Φ throws away direction. Radiance depends on direction; a single number per pixel cannot give a glossy
  reflection, a normal-mapped response, or which side of a wall a light is on.
- The screened Poisson equation has no visibility term. Shadows come from occlusion, which only rays (or shadow maps)
  find. Diffusing sparse samples cannot create a shadow edge that no sample hit; the paper says shadows "harden near
  occluders ... because that is the lowest energy configuration", which is not how occlusion works.
- Mechanically, Algorithm 1 is an iterated, edge-stopped blur (Laplacian smoothing weighted by a roughness map) plus
  temporal blending with history. That is a denoiser, and a weaker one than SVGF/ReBLUR/DLSS RR, which use normals,
  depth, variance and motion to decide where not to blur.
- "Inertia ... creates physically accurate motion blur and temporal stability for free" describes ghosting.
- "O(1) in light count" holds only because the light sources never enter the computation (J is just the seed map).

**The one idea worth keeping** is "trace sparsely, reconstruct smartly", which is exactly what the real pipeline
below does with ReSTIR (reuse samples) and RR/SVGF (reconstruct). **Cost: none. Fit: none.**

### 2.2 Reflection probes and SSR

**What it is.** The standard hybrid: screen-space reflections where the reflected point is on screen, probes
(cubemaps) where it is not, and ray-traced reflections replacing SSR's misses where hardware allows. Unreal, Frostbite,
Cyberpunk and Remix all layer it SSR or RT first, probe last.

**What xenjk has.** The probe side is strong already: parallax-corrected `misc_cubemap` probes with an 8-probe blend,
a roughness cut, specular occlusion, and irradiance used for model ambient (`r_cubeMap*`, section 1). SSR exists only
for wet ground in render scenes (`scene_ssr.comp`).

**What it would bring.**

- With RT: glossy RT reflections (one ray a pixel for roughness under ~0.3, half resolution above) replace SSR on the
  RT path, and the probes stay as the miss fallback and for rough surfaces. This removes SSR's edge-of-screen fade and
  its "only what the camera sees" problem (a saber's reflection on a floor when the saber is off screen).
- Without RT (independent quick win): generalise `scene_ssr.comp` from wet ground to every glossy surface in render
  scenes (Watson and Kabuki's polished floors, glass), probe as fallback. Most of the machinery exists.
- Later: RT can **relight the probes** at runtime (re-render or re-trace a probe a frame) so they follow a moving sun
  or lights switching, instead of being baked at load.

**Cost.** RT reflections: about 1 day (6 h) once the RT foundation, G-buffer and hit shading exist (they are shared
with GI). SSR generalised without RT: about 0.5 to 1 day. **Fit: high**; the probe half is done.

### 2.3 Surfel-based GI (EA SEED's GIBS)

**What it is.** Global Illumination Based on Surfels: small disks spawned on visible surfaces from the G-buffer
(screen tiles, fill the least covered pixel each frame), kept in a world-space grid, each surfel traces a few rays a
frame and accumulates irradiance with a multi-scale mean estimator; pixels gather nearby surfels like deferred lights.
Shipped: Skate (Xbox Series X, 1440p, 60 fps target) averaged ~3.2 ms and after optimisation ~2.5 ms
(~0.5 ms compute, ~0.5 ms apply at quarter rate, ~0.7 ms probe updates, ~1.6 ms surfel spawn + trace), ~100 k live
surfels, up to 200 k rays a frame, with a DDGI-style probe clipmap as fallback for long rays and for transparents and
crowds. College Football 25 freezes it during 60 fps gameplay because its 2 ms budget can't hold it. Lessons they
report: use vertex normals not depth-reconstructed ones (fewer spurious surfels), store a per-surfel position error
to size ray offsets (fixed leaks), cap ray iterations and fall back to probes, exclude alpha-tested geometry and
vegetation from RT, and use one averaged albedo per mesh-material.

**What it would bring to xenjk.** Stable, low-noise, multi-bounce diffuse GI that does not depend on screen-space
history (no disocclusion noise when turning a corner), and it lights characters and the haze through the probe
fallback. Several of its lessons apply whatever GI we choose (averaged albedo per material, iteration caps, offset by
position error, exclude vegetation).

**Cost.** High. The surfel lifecycle (spawn, recycle, grid binning twice a frame, skinned surfels on characters) is
the hard part; Team Wisp estimated 6-8 weeks of human work for surfels plus 2-4 for GI. In AI time, a first working
version is about 4 to 6 thread-days on its own, before tuning. It needs the G-buffer normals first.
**Fit: good as a phase 2**, not inside the 1-2 week window. The plan below picks a cheaper screen-space GI with a
world-space hash cache that delivers most of the look sooner; if its disocclusion noise is the complaint, surfels are
the upgrade.

### 2.4 CORTAO (Circular Occluder Ray-Traced Ambient Occlusion, Daniel Isheden, MIT, v1.0.3 Nov 2026)

**What it is.** A screen-space AO that, instead of marching horizons like GTAO, builds circular occluder proxies from
a mipmapped packed depth+normal buffer and ray traces 4 to 32 rays a pixel against them using a precomputed occluder
lookup table. Three compute passes (prepass, main, optional 5-tap filter meant to feed a temporal filter such as DLSS).
GLSL is supported for Vulkan (needs `GL_EXT_control_flow_attributes`; optional 16-bit types). Outputs AO and a bent
normal. Its own benchmarks (complex scene): CORTAO 8 samples 0.42 ms with error 0.019 against GTAO 8x2 0.54 ms with
error 0.025; CORTAO 16 0.75 ms error 0.014 against GTAO 16x2 0.88 ms error 0.029. Reference was 49 ms. Unlike GTAO it
does not fall apart on surfaces seen at an angle, and its look stays consistent across quality levels.

**What it would bring to xenjk.** A drop-in replacement for the GTAO in `vk_ssao.cpp` (`r_ssao`, `r_charAO`) on the
raster path: better AO for the same or less time, and bent normals that could steer the probe and light grid lookups
(`r_cubeMapDiffuse` already biases ambient by direction). It wants real normals; it would benefit from the same thin
G-buffer the RT work adds, but it works with reconstructed normals too.

**With RT on**, ray-traced GI makes screen-space AO largely redundant (occlusion comes from the GI rays). CORTAO then
matters for the raster mode, which is the 240 fps competitive mode, so it is worth doing on its own merits.

**Cost.** About 0.5 to 1 day (4-6 h): three compute shaders, the lookup tables as images, wiring into the existing
SSAO pass and its blur/blend. **Fit: high, independent of RT, MIT licence.**

---

## 3. Existing implementations worth studying

Ranked by how useful each is for xenjk.

### 3.1 Quake II RTX Overdrive (`mstewart248/Q2RTX-MOD`, GPL-2, active: last commit 2026-12-14)

**What it is.** A fork of NVIDIA's Q2RTX that path traces Quake II (and its 2023 remaster), Quake, **Quake III Arena**
(its shaders, curved patches, `q3map_sun`, fog brushes, mirrors and portals, skeletal player models) and Doom 3, with
Vulkan and D3D12 path tracers.

**Why it is the top reference.** It is the closest engine family to JKA (id Tech 3 content in a path tracer), and it
integrates DLSS exactly the way xenjk does: **directly against NGX, no Streamline**. Its README is a field guide to
Ray Reconstruction pitfalls:

- RR replaces the classic denoiser; it wants raw, independent samples (A-SVGF's temporal accumulation in front of it
  hurts).
- Don't checkerboard (they split glass/water reflection and refraction into full fields).
- Feed diffuse and specular hit-distance guides, or RR sizes its spatial filter wrong.
- A responsivity mask for animated textures and screens with no motion vectors; a transparency/particle layer so
  particles don't ghost.
- Use `nvngx_dlssd.dll` 310.9.16 or newer: older DLLs crashed or drew only particles.
- Mirror guides for chrome surfaces (give RR the mirror's normal and roughness, not the reflected surface's).

Its path tracer has ReSTIR DI (temporal + spatial, pairwise MIS, boiling filter; they measured and removed +20% to
+60% brightness bias), ReSTIR GI (temporal only, ~0.2 ms), a SHaRC radiance cache for multi-bounce (~0.5 ms), full
materials at bounces with ray-cone texture LOD, and Quake III shader stages evaluated in the path tracer (glowing
stages become lights).

**What it brings.** Since xenjk is GPL-2 too, code can be read and adapted with attribution: the RR guide setup, the
ReSTIR bias fixes, the Q3 shader-stage handling at hits, the SHaRC implementation. **Cost to study: 2-3 h of focused
reading of `src/refresh/vkpt` and the DLSS code. Fit: very high.**

### 3.2 Quake II RTX (NVIDIA, GPL-2, Vulkan)

**What it is.** The original: a full path tracer on Q2PRO, from Christoph Schied's Q2VKPT. A-SVGF denoising, light
lists per BSP cluster (PVS-aware light sampling), emissive textures as area lights, MD2/MD3 vertex animation into a
per-frame BLAS, glass and water, a procedural sky and sun. Overdrive inherits all of it.

**What it brings.** The A-SVGF implementation (GPL-2 GLSL, the right fallback denoiser for non-NVIDIA or DLSS-off),
and the BSP-cluster light list idea, which maps onto JKA's BSP clusters for the classic maps. **Fit: high (as code),
cost to study 2 h.**

### 3.3 RTGL1 (sultim-t, MIT) and the games on it: vkQuake-RT, Xash-RT (Half-Life), Serious Engine RT, PrBoom-plus-RT

**What it is.** A C library that a legacy renderer hands its geometry, textures and lights to, and that path traces
the frame: A-SVGF, ReSTIR DI and ReSTIR GI, shader hot reload, Vulkan. vkQuake-RT ("Quake: Ray Traced") is the
Quake 1 port on it.

**What it brings.** A clean example of the boundary between an old engine's surface submission and an RT backend
(static vs dynamic geometry, how sprites and particles are treated, how legacy lights are upgraded). **Not a good
library to embed** in xenjk: it owns the whole frame and would replace rd-vulkan's scene layer, DLSS, haze, grade and
everything else xenjk has built. **Fit: medium as reading, low as a dependency.**

### 3.4 RTX Remix (runtime `dxvk-remix`, MIT) and the JK2 Remix demo

**What it is.** NVIDIA's runtime that intercepts DX8/DX9 fixed-function games and path traces them (RTXDI ReSTIR,
NRD, DLSS RR, opacity micromaps, volumetrics), plus a toolkit to replace assets. A JK2: Jedi Outcast Remix demo
(ArjaanAuinger, July 2025) got the OpenGL game into Remix through the QindieGL wrapper with heavy config work: one
level, visual issues, ~50 fps at 1080p on an RTX 3070.

**What it brings.** As a route for xenjk: no. xenjk is Vulkan with its own renderer features (scene layer, DLSS,
cloth, hair, haze), and Remix replaces all of that. As a code reference: yes, for specific modules (ray portals,
particles in a path tracer, RR integration, OMM baking). It is large; read selectively. **Fit: low as a path, medium
as reference.**

### 3.5 Quetoo

**What it is.** A Quake II-family engine with an SDL_GPU renderer, voxel light volumes and realtime shadowed lights,
no lightmaps and no hardware RT (see the project's `quetoo-comparison/README.md`). **Fit: low** for this work; its
voxel light volumes are a cousin of DDGI, nothing to port.

### 3.6 kajiya (Embark Studios, Rust, Vulkan, MIT/Apache)

**What it is.** An experimental research renderer: ReSTIR GI with a world-space irradiance cache, RT reflections,
temporal reprojection, written up in detail by its author (Tomasz Stachowiak). **What it brings:** the clearest public
write-up of "screen-space ReSTIR GI + world cache" as a combined system, which is the GI design recommended below.
**Fit: medium (reading only; Rust, not portable code). Cost 1-2 h.**

### 3.7 NVIDIA samples and SDKs (reference code)

- **`nvpro-samples/vk_denoise_dlssrr`**: a Vulkan path tracer with DLSS RR through NGX directly; the wrapper is "a
  little over 400 lines". Inputs: noisy colour, diffuse albedo, specular albedo, normal+roughness packed, motion
  vectors, linear or hardware depth, optional specular hit distance. **This is the template for xenjk's RR step.**
- **RTXPT 1.9** (Oct 2026, ~20% faster than 1.8): NVIDIA's reference real-time path tracer (ReSTIR DI/GI via RTXDI,
  NRD, DLSS RR, SHaRC). Big; useful for checking how they compose the pieces.
- **RTXDI** (ReSTIR DI/GI SDK), **RTXGI 2.0** (SHaRC, NRC, DDGI; SHaRC runs on any DXR/Vulkan RT GPU, NRC is
  experimental and uses tensor cores), **NRD 4.18** (Oct 2026: ReBLUR, ReLAX, SIGMA; history now counted in time, not
  frames; SIGMA gained checkerboard support and a 12-tap kernel). Licences are NVIDIA's RTX SDK licences, not
  GPL; xenjk already ships DLSS the same way, so it's the same decision, but copying their shader code into the GPL
  tree is different from linking a library. Prefer reimplementing from the papers or porting from the GPL Q2RTX code.

---

## 4. Papers

| Paper | What it is | What it brings xenjk | Fit |
|---|---|---|---|
| **SVGF** (Schied et al., HPG 2017) and **A-SVGF** (Schied, Peters, Dachsbacher, 2018) | Temporal accumulation + variance-guided à-trous filter; A-SVGF adds gradient estimation so history reacts to light changes | The fallback denoiser when RR is unavailable (AMD, DLSS off, DLSS DLL missing). Q2RTX's GLSL is GPL-2. | High (fallback) |
| **ReSTIR DI** (Bitterli et al., SIGGRAPH 2020) | Reservoir resampling of light candidates, reused across time and neighbours: one or two shadow rays a pixel for thousands of lights | Sabers, blaster bolts, scene lights and dlights all cast RT shadows from one shadow ray a pixel. | High |
| **ReSTIR GI** (Ouyang et al., HPG 2021) | Same reuse for the first indirect bounce's sample | Makes 1 GI ray at half resolution look like many. Overdrive: ~0.2 ms temporal-only. | High |
| **GRIS / ReSTIR PT** (Lin et al., 2022), **Area ReSTIR** (2024), **ReSTIR PT Enhanced** (Lin 2026) | Generalised path resampling; reuse for full paths, area-integrated reuse | Theory to read only; full path tracing is beyond this project. | Low |
| **NRD: ReBLUR / ReLAX / SIGMA** (Zhdan, Ray Tracing Gems II ch. 49 and NRD docs) | Production denoisers: ReBLUR (recurrent blur, hit-distance driven), ReLAX (for ReSTIR signals), SIGMA (shadows) | SIGMA's shadow-specific approach (penumbra size from blocker distance) is the model for the RT sun shadow filter before RR exists. | Medium |
| **DLSS Ray Reconstruction** (NVIDIA, 2023; transformer model 2025, 4.5 in 2026) | A neural denoiser + upscaler in one, replacing hand-tuned denoisers | The primary denoiser on Xen's RTX card. xenjk's NGX path and motion vectors make it the cheapest big win. | Very high |
| **DDGI** (Majercik et al., JCGT 2019) and scaling follow-ups | Grids of probes with octahedral irradiance + depth moments, a few rays per probe a frame | A noise-free GI source for characters, transparents and the haze; could replace the light grid later. Leaks at thin walls; needs clipmaps for Beauclair's size. | Medium (phase 2) |
| **GIBS** (Halen et al., SIGGRAPH Advances 2021; Apers, Advances 2024) | Surfel GI, shipped | Section 2.3. | Medium (phase 2) |
| **Path-space filtering by jittered spatial hashing** (Binder et al., 2018) → **SHaRC** | A world-space hash grid of radiance, sized by screen footprint, filled by a few rays a frame, read at path ends | Multi-bounce for the price of a lookup, and a cheap terminator for long GI rays. Overdrive: ~0.5 ms. | High |
| **Real-time Neural Radiance Caching** (Müller et al., SIGGRAPH 2021) | A small MLP trained online as the cache | Research; NRC is experimental in RTXGI 2. Skip. | Low |
| **GI-1.0** (AMD, 2023) | Two-level radiance cache: screen probes + world hash cache, low ray counts | A close cousin of the recommended GI; good read for how to place screen probes. | Medium |
| **Lumen** (Wright et al., SIGGRAPH 2022) | Surface cache + screen probes + software/hardware RT | The "how do you make it robust at scale" reference for later. | Low-medium |
| **Ray cones** (Akenine-Möller et al., Ray Tracing Gems 2019, improved 2021) | Texture LOD at ray hits | Hit shading reads the right mip so GI and reflections don't sparkle. | High (small) |

---

## 5. Recommended architecture

### 5.1 Shape

- **Ray queries from compute** (`VK_KHR_ray_query`), not ray tracing pipelines. xenjk is already compute-heavy
  (`scene_*.comp`), there is no shader binding table to manage, GIBS shipped this way, and hit shading here is simple
  (averaged albedo + emissive + light lookups), so the divergence argument for RT pipelines doesn't bite. Alpha tests
  run in the ray query candidate loop.
- **Device extensions** when `r_rt 1` and supported: `VK_KHR_acceleration_structure`, `VK_KHR_ray_query`,
  `VK_KHR_deferred_host_operations`; SPIR-V 1.4 (core in 1.2). Shaders compile with `--target-env vulkan1.2`.
  Everything off when unsupported; the raster path stays untouched with `r_rt 0`.
- **Hybrid forward+**: raster stays the primary visibility. The depth prepass gains a **thin G-buffer**
  (RGBA: octahedral normal + roughness + metal; RGBA8: diffuse albedo; optionally specular albedo or derive it). RT
  compute passes read depth + G-buffer and write screen-space results; `scene.frag` and the BSP lighting templates read
  those at `gl_FragCoord` instead of (or blended with) their current shadow/ambient/reflection terms. Transparent
  surfaces keep the raster lighting.
- **One TLAS a frame**, built on the GPU from an instance buffer that `scene_cull.comp` (scene instances) and a small
  CPU list (BSP inline models, movers, characters) fill.

### 5.2 Geometry

| Source | BLAS | Per frame | Notes |
|---|---|---|---|
| Render scene meshes | One per unique mesh at a chosen LOD (`r_rtSceneLod`), compacted | none | Shadows want the raster's LOD near the camera, or self-shadow acne appears where LODs differ. Two BLASes per mesh (LOD 0 and coarse) with the TLAS picking by distance, plus a ray offset sized by the LOD's error (GIBS's lesson). Beauclair: 4,097 meshes; measure compacted size (rough expectation a few hundred MB on 10 GB). |
| BSP world | A few BLASes (world split by region for BVH quality), built once | none | Sky surfaces marked so a hit returns "sky". Deformed surfaces (`deformVertexes`) as static first. |
| BSP inline models (doors, lifts) | One each | instance transform only | |
| Alpha-tested surfaces | Non-opaque geometry | alpha test in the candidate loop | Needs bindless images for BSP materials. Foliage is the expensive case on a 3080: opacity micromaps are hardware accelerated only on RTX 40 and newer. Start by leaving vegetation out of shadow and GI rays (GIBS does), keep cascades for foliage shadows. |
| Ghoul2 characters | One per visible character at a reduced LOD | compute skinning (the vertex shader's math) into a buffer, BLAS refit; rebuild on LOD change | 16-32 players. Cloth and hair left out at first. |
| Particles, effects, sprites, saber blades | none | | Sabers are lights, not geometry. |

### 5.3 Lighting passes (in frame order)

1. **AS update** (async compute, overlapping the depth prepass): character skinning + refits, TLAS build.
2. **Depth prepass + thin G-buffer.**
3. **RT sun shadows** (`r_rtSun`): one ray a pixel toward a jittered point on the sun disk (true contact-hardening
   penumbrae), at render resolution, all ranges inside `r_rtSunDistance`; cascades beyond and for foliage. Filter:
   temporal + small blocker-distance-aware spatial pass (SIGMA's idea) until RR is in; with RR, raw.
4. **RT local lights** (`r_rtLights`): ReSTIR DI over the pixel's cluster list (`scene_cluster.comp`), the BSP
   dlights, and **sabers as tube lights**: the renderer already sees each blade as an `RT_SABER_GLOW` / `RT_LINE`
   entity with its start and end (`tr_surface.cpp:2143-2149`), so the segment comes from the renderer with no game or
   cgame change. Sample a point along the blade (and its radius), one shadow ray, temporal reservoir reuse, one
   spatial neighbour.
5. **RT diffuse GI** (`r_rtGi`): one cosine ray a pixel at half resolution. Hit shading: per-material **averaged
   albedo** (computed at load, GIBS's simplification) + emissive + sun with a shadow ray + the world light grid's lights
   (not the view's clusters, which don't exist off screen) + sky on miss. ReSTIR GI temporal reuse. Path end reads a
   **SHaRC-style world hash cache** for multi-bounce, filled by a small stride of rays a frame.
   - **Render scenes** (Beauclair, Watson, Kabuki, Night City): this is where GI pays most, since they have no baked
     GI (the Beauclair notes describe black shadows with "no sky light").
   - **Classic BSP maps** already have baked GI in their lightmaps. Default: RT GI lights characters and dynamic
     objects there and leaves lightmaps as they are; an opt-in mode replaces lightmaps with RT direct + GI.
6. **RT reflections** (`r_rtReflect`): roughness below ~0.3 one ray a pixel, up to ~0.6 half resolution; same hit
   shading as GI; miss falls back to the existing parallax probes. Replaces SSR on the RT path. The water mirror
   pass (`tr_watermirror.cpp`) stays for now.
7. **Forward lit pass** reads the shadow mask, light-visibility results, irradiance and reflection.
8. **Denoise + upscale**: DLSS Ray Reconstruction on NVIDIA (second NGX feature beside SR; guides from the G-buffer;
   hit-distance guides from the GI and reflection passes; responsive mask for animated shader stages and screens;
   particles on the transparency layer). Fallback: A-SVGF ported from Q2RTX for the GI and reflection signals and
   the shadow filter from step 3.

### 5.4 Expected cost (estimates on an RTX 3080, 4K output, DLSS Performance = 1080p internal; all to be measured with `r_gpuTimes`)

| Pass | Estimate |
|---|---|
| AS update (characters + TLAS of ~80 k instances) | 0.2-0.5 ms |
| Thin G-buffer outputs in the prepass | 0.2-0.4 ms |
| Sun shadows, 1 rpp | 0.5-1.0 ms |
| Local lights, ReSTIR DI, 1 shadow ray | 0.5-1.0 ms |
| GI, half resolution + cache | 1.0-2.0 ms |
| Reflections | 0.5-1.5 ms |
| Ray Reconstruction at 4K instead of SR | more than SR; measure (RR's newer models cost noticeably more on 20/30-series cards) |

Total added: roughly 3 to 7 ms over the raster frame, which is why RT is a looks mode.

---

## 6. Day-by-day plan (AI implementation time)

Each day is one thread session of about 5-7 hours including builds and one quick in-game check on a fixed view
(Xen's minimal-verification rule: a clean build plus one targeted look, `r_gpuTimes` for cost). Xen reviews the look
at the end of each day.

| Day | Work | Hours | Done when |
|---|---|---|---|
| 0 (optional, independent) | **CORTAO** replaces GTAO in `vk_ssao.cpp` behind `r_ssao 3` | 4-6 | Same view AO A/B, pass time printed |
| 1 | **RT foundation**: extensions and features behind latched `r_rt`, AS memory and scratch allocator, BLAS builder with compaction, per-frame TLAS from a GPU instance buffer, render-scene BLASes at load, debug view `r_rtDebug 1` (camera rays showing instance id / hit normal) | 6-7 | Debug view lines up with the raster on Watson |
| 2 | **BSP world + characters in the TLAS**: world BLASes, inline models as instances, sky flag; bindless images for BSP materials and alpha test in the candidate loop; Ghoul2 compute skinning + refit | 6-7 | Debug view lines up on a classic map with bots moving |
| 3 | **Thin G-buffer** from the depth prepass, scene and BSP pipelines (normal+roughness+metal, diffuse albedo), debug views | 6-7 | Normals/albedo debug views correct on both paths |
| 4 | **RT sun shadows** with temporal + blocker-aware spatial filter; read in `scene.frag` and the BSP light path; cascades kept for range and foliage | 5-6 | A/B against cascades on Beauclair and Kabuki, cost printed |
| 5 | **DLSS Ray Reconstruction**: second NGX feature, guide buffers, responsive mask, particle layer, fall back to SR when `nvngx_dlssd.dll` is missing or old | 5-6 | RR on/off A/B on the shadow pass |
| 6 | **Local lights + sabers**: ReSTIR DI over clusters + dlights, sabers as tubes from `RT_SABER_GLOW`, shadow rays, temporal + one spatial neighbour | 6-7 | Saber duel in a dark room casts moving soft shadows |
| 7 | **Diffuse GI**: half-res ray, averaged material albedo at load, hit shading (sun ray, world light grid, emissive, sky), ReSTIR GI temporal; scenes by default, BSP characters only | 6-7 | Beauclair courtyard no longer black in shade; cost printed |
| 8 | **World hash radiance cache** (SHaRC-style) for multi-bounce and long-ray termination; light-leak offsets by LOD error | 5-6 | Interior bounce visible on Watson; no leak at the checked spots |
| 9 | **RT reflections** with probe fallback, replacing SSR on the RT path; hit-distance guide to RR | 5-6 | Polished floor / wet street A/B against SSR |
| 10 | **Fallback denoiser** (A-SVGF port from Q2RTX, GPL-2) for DLSS-off and non-NVIDIA; presets (`r_rt 1` low/high), cvars documented in `docs/xenjk-cvars.md`, a renderer doc | 6-7 | RT mode usable without DLSS; docs written |
| 11-12 (buffer) | Beauclair memory (BLAS LOD choice, compaction), foliage strategy, the opt-in BSP lightmap replacement, perf pass on Watson/Beauclair/a classic map | 6-12 | Numbers recorded in a dated renderer doc |

Total: about 60-75 hours of thread time, 10 days without the buffer. That matches the 1-2 week window **for a working
looks mode**; production polish (leaks everywhere, every map, foliage) is the part most likely to spill past it.

If time gets tight, the order already front-loads the most visible wins: RT sun shadows + RR (days 1-5) are a
complete, shippable step by themselves.

---

## 7. Risks and open questions

1. **G-buffer plumbing on the BSP side** (day 3) is the most uncertain day: many pipeline permutations. Fallback:
   reconstruct normals from depth on the BSP side first (as SSAO does), real normals only for scenes and characters.
2. **Foliage and alpha-tested geometry** on Ampere: no hardware OMM. Leave vegetation out of rays first, keep
   cascades for it.
3. **LOD mismatch acne** between raster and BLAS: offset by LOD error, LOD 0 BLAS near the camera.
4. **RR cost on the 3080** is unknown until measured. If it is too high, the A-SVGF fallback becomes primary and RR
   is the quality option.
5. **VRAM on Beauclair** (2.98 GB pack, 10 GB card): BLAS memory to be measured on day 1 with compaction queries.
6. **Classic maps' lightmaps**: do we replace them in RT mode (consistent look, lose the mapper's baked light) or
   layer on top (default here)? Xen's call after seeing day 7.
7. **Licences**: Q2RTX, Overdrive and A-SVGF are GPL-2 (compatible, attribute). NRD, RTXDI, RTXGI and DLSS are NVIDIA
   SDK licences; read them, reimplement from papers rather than copying their shaders into the tree.

---

## 8. Sources

- WTS-RT draft: https://github.com/aaronschutza/Research/blob/main/WTS_RTX.pdf (read in full)
- CORTAO: https://github.com/theagentd/CORTAO (README, benchmark images, licence read)
- Quake II RTX Overdrive: https://github.com/mstewart248/Q2RTX-MOD (README read), news: https://techspot.com/news/114870-fan-made-quake-ii-rtx-fork-adds-path.html
- Quake II RTX: https://github.com/NVIDIA/Q2RTX ; Q2VKPT: https://github.com/cschied/q2vkpt/
- RTGL1: https://github.com/sultim-t/RayTracedGL1 ; Quake RT: https://www.techspot.com/news/96229-quake-1-receives-ray-tracing-mod.html
- JK2 RTX Remix demo: https://www.dsogaming.com/mods/star-wars-jedi-knight-ii-jedi-outcast-rtx-remix-demo-released/
- dxvk-remix: https://www.github.com/NVIDIAGameWorks/dxvk-remix
- kajiya: https://github.com/EmbarkStudios/kajiya
- DLSS RR on Vulkan: https://gh.r-mj.com/nvpro-samples/vk_denoise_dlssrr , https://deepwiki.com/NVIDIA/DLSS/3-dlss-ray-reconstruction , https://forums.developer.nvidia.com/t/ngx-reports-dlss-rr-as-unavailable-on-linux/353770
- NRD 4.18: https://mixed-news.com/en/nvidia-nrd-4-18-0-time-based-accumulation-reblur-relax/ ; https://developer.nvidia.com/nrd
- RTXGI 2.0 (SHaRC, NRC, DDGI): https://wccftech.com/nvidia-rtxgi-2-0-available-next-frontier-ray-traced-visuals-neural-radiance-cache-spatial-hash-radiance-cache-dynamic-diffuse-global-illumination/
- RTXPT 1.9: https://www.techpowerup.com/354124/nvidia-rtxpt-1-9-path-tracer-gets-around-20-faster-adds-windows-on-arm-support
- GIBS: https://www.ea.com/seed/news/siggraph21-global-illumination-surfels ; https://advances.realtimerendering.com/s2024/content/EA-GIBS2/Apers_Advances-s2024_Shipping-Dynamic-GI.pdf ; https://www.ea.com/technology/news/gibs-lighting-ea-sports-college-football-25 ; Team Wisp notes: https://teamwisp.github.io/research/surfels.html
- ReSTIR GI: https://research.nvidia.com/publication/2021-06_restir-gi-path-resampling-real-time-path-tracing ; Area ReSTIR: https://graphics.cs.utah.edu/research/projects/area-restir/AreaReSTIR-SIGGRAPH2024.pdf ; ReSTIR PT Enhanced: https://research.nvidia.com/labs/rtr/publication/lin2026restirptenhanced/lin2026restirptenhanced.pdf ; GRIS: https://graphics.cs.utah.edu/research/projects/gris/sig22_GRIS.pdf
- GI-1.0: https://ar5iv.labs.arxiv.org/html/2310.19855
- xenjk: `codemp/rd-vulkan/*`, `docs/levelport-beauclair.md`, `docs/levelport-kabuki.md`
