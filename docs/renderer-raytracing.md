# Ray-traced lighting in rd-vulkan (`r_rt`)

What was built from the plan in [renderer-raytracing-research.md](renderer-raytracing-research.md) (sections 5 and 6), how it
fits the frame, what each cvar does, what it costs, and what is still partial. State as of 2026-12-14, uncommitted in the
local checkout.

`r_rt` is latched and off by default. With `r_rt 0` nothing below is created or run: no acceleration structures, no
passes, the raster's dynamic lights and the scene's marched reflections as before. The RT shaders live in their own
SPIR-V blob (`shaders/spirv/rt_shader_data.c`, built by `tools/rt_spirv.py`); the scene blob is unchanged except for
M5's `scene.frag` edit.

## 1. Frame order

All of it runs after the main view's resolve and the render scene's capture (`tr_backend.cpp`, both the MSAA and
non-MSAA paths), except the reflection trace, which takes the scene's own reflection pass slot.

1. **Front end** (`tr_scene.cpp`): the main world view's dynamic lights and saber glows are handed to `vk_rt_take_lights`;
   when it takes them the raster draws none (`num_dlights = 0`).
2. **Scene capture, reflection pass** (`vk_scene_post.cpp`): with `r_rtReflect`, `vk_rt_frame_prepare` builds this
   frame's TLAS (skinning and character BLASes first) and writes set 0; `vk_rt_ssr_bind` binds the `RT_TRACE` variant of
   `scene_ssr.comp`.
3. **`vk_rt_screen_passes`** (`vk_rt.cpp`), half resolution unless noted:
   - `rt_sun.comp`: the G-buffer ray (normal, albedo, depth, found in a window around the raster depth) and one sun ray
     toward a jittered point on the sun disk;
   - `rt_sun_temporal.comp` and `rt_sun_filter.comp`: reprojected accumulation, then a penumbra-sized 12-tap filter, into
     the scene's occlusion image (b channel) that `scene.frag` reads the next frame (`sunVisibility`), or the pass's own mask;
   - `rt_restir_temporal.comp` and `rt_restir_spatial.comp`: ReSTIR DI over the taken lights;
   - `rt_gi_resolve.comp`, `rt_gi.comp`, `rt_gi_filter.comp` (two modes): the diffuse bounce and its cache;
   - `rt_lights_composite.comp` (full resolution): albedo x (lights x `r_rtLightScale` + bounce x `r_rtGIScale`) added
     over the frame, then copied back to `vk.color_image`; since the second pass in linear light, and on render scenes
     handed to `scene.frag` instead (section 9, item 2);
   - `rt_rrguide.comp` (with Ray Reconstruction): the diffuse, specular and normal/roughness guides.
4. **DLSS** (`vk_dlss.cpp`): Ray Reconstruction when `r_rtDlssRR` and `nvngx_dlssd.dll` are present, else Super
   Resolution.

## 2. Milestones

| # | What | State |
|---|---|---|
| M1 | CORTAO as `r_ssao 3` (`vk_cortao.cpp`, `shaders/glsl/rt/cortao*`, MIT notice in `cortao/LICENSE.txt`) | works |
| M2 | Foundation: device features, BLAS/TLAS, `r_rtDebug 1..5` views | works |
| M3 | BSP world, inline models, render scene meshes, sky surfaces as misses, alpha test in the candidate loop, Ghoul2 characters skinned by compute into per-frame BLASes | works |
| M4 | Thin G-buffer (traced normal, albedo, depth at half resolution) | works |
| M5 | RT sun shadows feeding `scene.frag` | works on render scenes; partial on BSP maps (below) |
| M6 | DLSS Ray Reconstruction with SR fallback | works: `nvngx_dlssd.dll` 310.9.16 tested end to end (section 9) |
| M7 | ReSTIR DI over dynamic lights; sabers as tube (segment) lights | works on dlights, sabers and a render scene's own lights (section 9) |
| M8 | Diffuse GI: half resolution, bounce ray, hash-grid radiance cache | works; no ReSTIR GI resampling |
| M9 | RT reflections with probe fallback | works (the scene's reflection pass, traced) |
| M10 | Fallback denoiser, cvars, this document | partial: per-signal temporal + edge-aware spatial filters; an optional variance clip on the GI history (off by default); no full A-SVGF |

## 3. How each part works

The second pass (section 9) changed the composite, the saber falloff and the light sources; where this section
disagrees, section 9 holds.

**Geometry.** Static BLASes are built once per map: the BSP world and brush models (`RT_SRC_WORLD`), render scene
meshes at `r_rtSceneLod` (`RT_SRC_SCENE`). Characters are skinned each frame by `rt_skin.comp` into a vertex buffer and
rebuilt as BLASes at the drawn LOD plus `r_rtCharLodBias`. Every geometry has a record (`RtGeom`): vertex and index
addresses, flags (alpha test kind, two-sided, sky, has image, source) and an albedo texture slot. Alpha-tested surfaces
are non-opaque and tested in the candidate loop as the raster tests them.

**Sun (M5).** One ray per half-resolution texel toward a jittered point of a disk of `r_rtSunRadius` degrees. The
temporal pass accumulates with a least share of `r_rtSunBlend`; the spatial filter widens with the blocker distance
(penumbra). `scene.frag` takes the traced visibility where its reprojection finds a valid texel and the cascades
elsewhere. With RT sun on, the scene's contact shadows and async compute are off.

**Dynamic lights (M7).** ReSTIR DI (Bitterli et al. 2020), written from the paper. Each saber blade becomes a segment
light from hilt to tip that replaces the point light cgame places at its middle; its reach is `r_rtSaberReach` blade
lengths. The temporal pass draws 8 candidates by importance, traces visibility on the pick, and merges last frame's
reservoir (M capped at 20x). The spatial pass merges 4 neighbours with depth and normal tests and shades with one final
shadow ray. The falloff is the raster's q3-style dlight falloff.

**Diffuse GI (M8).** One cosine-weighted ray per half-resolution texel, up to `r_rtGIReach` units. At the hit: the sun
with a shadow ray, one random taken light with a shadow ray, and the cache's settled irradiance (further bounces), all
times the hit's albedo (texture level 4). The cache is a world-space hash grid in the manner of SHaRC (written for this
renderer, not NVIDIA's code): 262,144 cells about 1/48 of their distance from the eye, from 4 units, in powers of 2,
split by the normal's major axis. Every primary texel adds its estimate to its own cell with atomics; a resolve pass
blends each fed cell's mean in (15 percent) and frees cells unfed for 64 frames.

**Reflections (M9).** `scene_ssr.comp` compiled with `RT_TRACE` (in the RT blob) traces the reflected ray through the
TLAS (world and scene meshes, alpha tested; characters are neither hit nor mirrored, as in the march). A hit the frame
shows (on screen, history depth matching) takes the frame's light there, exactly as a marched hit; a hit the frame does
not show and a miss take the miss path: the area's baked reflection capture, else the sky. Wetness, Fresnel, the glossy
spread, the water band and the temporal settle are the scene's own.

**Denoising (M10).** Each signal settles over frames and is filtered in space: the sun by penumbra-sized Poisson taps,
ReSTIR DI by its reservoirs (no spatial denoise beyond the reuse), the GI by accumulation to 32 frames and a 12-tap disc
weighing depth, normal and, once the history is 4 frames old, luminance. `r_rtGIClamp` adds a variance clip in the
manner of A-SVGF's adaptive history (Schied et al. 2018; not its temporal gradients or a-trous passes): the
reprojected history is clipped to this frame's raw 3x3 neighbourhood mean plus or minus that many deviations, and its
frame count cut in step. It is off by default: at one ray a texel, sparse bounce light (a saber's, small sunlit
patches) leaves whole neighbourhoods dark, and the clip then darkens and speckles it
(`.codex-research/rt-check/m10-ffa3-clamp`, 2 against 0). With Ray Reconstruction running, the sun passes send raw rays
and DLSS denoises.

## 4. Cvars

Generated list with full descriptions: [xenjk-cvars.md, Ray-traced lighting](xenjk-cvars.md#ray-traced-lighting) (and
the CORTAO ones under SSAO).

| cvar | default | what |
|---|---|---|
| `r_rt` | 0 (latched) | the whole feature |
| `r_rtDebug` | 0 (cheat) | 1-5 camera ray views; 6 G-buffer normal, 7 albedo, 8 raw sun, 9 filtered sun, 10 lights' irradiance, 11 bounce light |
| `r_rtSceneLod` | 0 (latched) | the render scene LOD its BLASes use |
| `r_rtCharacters` | 1 | trace Ghoul2 characters |
| `r_rtCharLodBias` | 1 | traced characters' LOD bias |
| `r_rtSun` | 1 | RT sun shadows |
| `r_rtSunRadius` | 0.4 | sun disk radius, degrees |
| `r_rtSunBlend` | 0.1 | sun history's least new-frame share |
| `r_rtSunFilter` | 1 | sun spatial filter |
| `r_rtDlssRR` | 1 (latched) | DLSS Ray Reconstruction when available |
| `r_rtDlssRRGuides` | 3 | RR's extra inputs, bits: 1 the specular hit distance and the camera matrices, 2 the raster pixels' guides (characters, sky; 11.23) |
| `r_hairAfterUpscale` | 1 | with DLSS: hair cards drawn again after the upscale at the output's size, 4x MSAA, over DLSS's output (11.23) |
| `r_hairAfterUpscaleBias` | 2 | that pass's depth pushed back by this many units (plus 0.5% of the depth) so the hair meets its own lower-resolution depth |
| `r_rtShade` | 1 (since 2026-12-16; was 0) | a render scene's full-resolution traced shading (section 11); RR its denoiser with DLSS |
| `r_rtRefract` | 1 (read at map load) | thick glass refracts the rays (11.12) |
| `r_rtNormalMaps` | 1 (read at map load) | scene normal maps bend the traced hit normal (11.13) |
| `r_rtDlssRRTransparency` | 0 | feed RR the light before the blended passes (research input; no measured gain, 11.13) |
| `r_rtLights` | 1 | ReSTIR DI over dynamic lights and sabers |
| `r_rtLightScale` | 1 | traced lights' brightness |
| `r_rtSceneLights` | 1 | a render scene's own lights traced too (section 9) |
| `r_rtSaberReach` | 3 | a saber light's reach in blade lengths (soft falloff, section 9) |
| `r_rtGI` | 1 | diffuse bounce |
| `r_rtGIScale` | 1 | bounce brightness; 1 physical (was 0.5 by eye before the linear-light composite) |
| `r_rtGIReach` | 1024 | bounce ray length, units |
| `r_rtGIClamp` | 0 | GI history variance clip in deviations (0 plain accumulation) |
| `r_rtReflect` | 1 | the scene's reflections traced |
| `r_rtReflectRough` | 0.6 | render-scene surfaces smoother than this take a traced reflection (`rt_reflect.comp`, section 10) |
| `r_rtTestLights` | "" (cheat) | `"N x y z [orbit] [reach] [period] [bob] [power]"`: N coloured orbiting test lights (section 10) |
| `r_rtReference` | 0 (cheat) | 1 converged reference path trace from a still camera, 2 its hit mask (section 10) |
| `r_rtReferenceBounces` | 6 (cheat) | the reference's surface hits a path (1 direct only) |
| `r_ssao 3`, `r_cortaoRadius`, `r_cortaoSamples`, `r_cortaoScreenRadius` | | CORTAO |

## 5. Cost

First-pass figures; the second pass's costs are in section 9.

Measured 2026-12-14 with `tools/rt_check.py` (`r_gpuTimes`, mean over about 28 frames, 1920x1080, no DLSS), one run each;
the GPU is shared and clocks vary, so treat these as one sample, not a benchmark.

**cp_kabuki (render scene), view `1215 -2343 79 90`, `r_sceneClock 15`** (`.codex-research/rt-check/m10-kabuki-a`):

| pass | ms |
|---|---|
| rt tlas | 0.47 |
| rt sun (G-buffer + sun ray) | 0.37 |
| rt gi | 0.37 (0.41 after the cache's cells were made finer, `m10-kabuki-b`) |
| scene ssr, traced (0.24 marched) | 0.35 |
| rt sun filter | 0.09 |
| rt composite | 0.08 |
| rt lights (no dlights in view) | 0.05 |
| rt char blas, rt skin | 0.05 |
| whole frame, all on | 8.5 |
| whole frame, `r_rt 1` with sun, lights, GI and reflections off | 8.1 |

**mp/ffa3 (classic BSP), third person with a lit saber** (`.codex-research/rt-check/m10-ffa3-a`):

| pass | ms |
|---|---|
| rt gi | 0.41 |
| rt sun (G-buffer; the map has no sun) | 0.29 |
| rt lights (1 saber) | 0.18 |
| rt char blas | 0.09 |
| rt sun filter | 0.08 |
| rt composite | 0.07 |
| rt tlas, rt skin | 0.07 |
| whole frame, all on | 2.0 |
| whole frame, `r_rt 1` with the passes off | 1.1 |

A separate `r_rt 0` run on ffa3 (`m10-ffa3-rt0`) showed no RT sections and no errors; its frame time (3.1 ms) came from
another launch and is not comparable. The last `r_rt 0` run on Kabuki is M5's (`m5-kabuki-rt0`), from before the
reflection pass edits in `vk_scene_post.cpp`; those edits change nothing unless `r_rt` and `r_rtReflect` are on.

**With DLSS** (`r_renderScale 6`, 800x600 to 1440x1080, Super Resolution as the fallback; `m10-ffa3-dlss`): the traced
saber light and bounce survive DLSS (on against `r_rtLights 0; r_rtGI 0`). DLSS SR 1.6-1.7 ms; rt lights 0.43 ms.

The cascades still render with RT sun on (about 1.5 ms on Kabuki); skipping them where the traced sun covers the view
is the largest saving left.

## 6. Partial and known gaps

As of the second pass (section 9). Closed since the first pass: RR untested, render scene lights not traced, the composite in the frame's encoding, double counting with the ambient, the saber segment inside the hand, BSP surfaces and characters not taking the traced sun.

1. **One frame of lag** on everything scene.frag and gen_frag read back (the traced sun, the bounce image), reprojected.
2. **No ReSTIR GI resampling**: the bounce is plain accumulation plus the hash-grid cache. Night bounce off street lights
   is physically small and noisy at one ray a texel.
3. **Lightmapped BSP maps**: the bounce carries the dynamic lights only (the lightmaps hold the sun and sky and their
   bounce); the traced sun reaches BSP surfaces through gen_frag only where the map has a q3gl2 sun (ffa3 has none).
4. **Specular** of traced lights: added on BSP maps and characters by the composite (GGX toward the ReSTIR pick); on a
   render scene the traced dynamic lights (sabers) give diffuse only (scene.frag keeps the scene lights' own specular).
5. **Scene lights not traced**: tubes that keep their shape, interior-volume lights, signal lamps and haze-only lights
   stay rastered. Shadow rays toward lights that do not cast shadows in the source stop halfway (their fixtures).
6. **The raster still draws the scene's light shadow maps and the sun cascades** with RT on ("scene shadow" 1.3-1.8 ms on
   Kabuki). Skipping them where the trace covers the view (item 7 of the second pass) is not done.
7. **Reflections**: hits the frame does not show take the probe rather than being shaded from material data;
   characters are not reflected.
8. **RR's input flags**: Ray Reconstruction is created without the HDR flag; it looked right on the three maps
   (section 9), but the guide's expectations for `r_sceneLinear` frames were not checked.
9. **The saber's brightness** on BSP maps is tuned by eye against the raster blob (`rt_restir.glsl`, falloff 2).

## 7. Sources and credits

Designs studied (no code copied): Quake II RTX and Q2RTX-MOD (GPL-2) for the frame layout and the per-signal
denoisers; NVIDIA RTXDI, SHaRC and NRD for the ReSTIR DI, hash-cache and denoiser ideas (no SDK shader code used); the
papers: Bitterli et al. 2020 (ReSTIR), Ouyang et al. 2021 (ReSTIR GI), Schied et al. 2017 and 2018 (SVGF, A-SVGF).
CORTAO (Daniel Isheden, MIT) is included with its licence. Full list:
[renderer-raytracing-research.md, section 8](renderer-raytracing-research.md#8-sources).

## 8. Checking it

Build: `cmake --build build/rt-x64 --config Release --target rd-vulkan_x86_64` after
`python tools/rt_spirv.py` (RT shaders) or `tools/scene_spirv.py` (scene), with glslang from `GLSLANG_EXE`, else
`PATH`. One in-game check: `tools/rt_check.py --dll <dll> --tag <new> --map cp_kabuki|mp/ffa3 --set "r_rt 1" --shot NAME
"commands"` (one run at a time); outputs go to `.codex-research/rt-check/<tag>/`.

## 9. Second pass (2026-12-14): making the traced light matter

Owner's verdict on the first pass: cheap because it barely changed the picture. Changes, all behind `r_rt` (with `r_rt 0`
nothing below runs; the lit shaders' new camera fields and material binding are read only where `rtSun.x` is 1):

1. **Ray Reconstruction.** `nvngx_dlssd.dll` 310.9.16 from github.com/NVIDIA/DLSS (tag v310.9.16, Authenticode signed by
   NVIDIA) is in `build/dlss-sdk/lib/Windows_x86_64/rel/`; the renderer's CMake copies it beside the DLL when the SDK
   folder holds it. NGX creates RR on Kabuki, ffa3 and Beauclair and evaluates every frame; about 2.0 ms at
   800x600 -> 1440x1080 (Super Resolution 0.5 ms on Kabuki). No change to the guides was needed.
2. **Linear light.** On a render scene the traced diffuse light (bounce + traced lights) goes to scene.frag through the
   scene's half-size bounce image (`rt_lights_composite.comp` writes it, before exposure, view depth in a; scene.frag
   reads it next frame through `bounceAt`, `fr.sunPrev.w` the kind). Where it has the surface it **replaces** the
   ambient hemisphere, the screen AO on it and `r_sceneBounce` (no double counting); the material's own AO stays.
   The bounce rays' misses return the scene's sky and ground ambient, their hits are lit by the real sun colour (/pi as
   scene.frag's brdf), so `r_rtGIScale` is a physical 1. Characters, and every pixel on BSP maps, take the light in the
   composite in linear light (frame and albedo decoded from gamma 2.2; BSP light x pi as gen_frag scales its lights).
3. **The scene's own lights** (`r_rtSceneLights`): ReSTIR DI draws candidates from the pixel's light-grid cell
   (scene.frag's lists, half the candidates when dynamic lights exist too; 12 a texel), weighted by the unshadowed
   contribution with scene.frag's falloff, cone, fade and `r_sceneLightScale`, then a shadow ray (a quarter metre short of
   shadow-casting lights, halfway for the others, whose fixtures enclose them). scene.frag keeps only their specular where
   the trace has the surface. The bounce rays light their hits with one grid light too (night bounce).
4. **Sabers**: the segment starts 6 units up the blade (no self-shadow on the wielder), a soft falloff to
   `r_rtSaberReach` blade lengths (window x inverse square past a third of the reach) instead of q3's flat core, the
   blade's dlight colour, and a GGX specular term toward the pick (`rt_restir_spatial.comp` stores it per irradiance in
   the lights image's alpha). On render scenes the reach is the blade dlight's radius x `r_sceneDlightReach`, as the
   raster's; characters there take the traced lights only (no bounce, which washed them out).
5. **gen_frag reads the traced sun**: BSP surfaces with a q3gl2 sun and characters (on render scenes too) take last
   frame's traced visibility (`VK_MAT_RT_SUN`, the mask; on render scenes the occlusion image is copied into it),
   reprojected through the camera's new `rtSunPrevViewProj`, the cascades where no texel had the surface.
6. **Sheets**: `.codex-research/rt-check/compares2/` - `1_kabuki_rt0_vs_rt1.jpg` (22:00), `2_beau_rt0_vs_rt1.jpg`
   (w3_city noon, third person with a saber), `3_ffa3_rt0_vs_rt1.jpg` (saber), `4_beau_rr_vs_own_filters.jpg`,
   `5_beau_saber_raster_vs_traced.jpg`; each with the bounce-only (`r_rtDebug 11`) and traced-lights-only
   (`r_rtDebug 10`) views. Runs: `c2-*`, `z0-*`, `l2-*`..`l5-*`, `rr1-*`.
7. **`r_rt 0` unchanged** (`z0-*`, first-pass DLL against this one): ffa3 identical (max channel difference 2); Kabuki
   mean 0.2, 0.47% of pixels over 8, all on the animated Godzilla and the road's wet speckle.

**Cost** (`tools/rt_check.py`, one ~28-frame sample each, 1920x1080, no DLSS; the GPU is shared):

| pass | Kabuki 22:00 | Beauclair noon | ffa3 saber |
|---|---|---|---|
| rt tlas | 0.41 | 1.21 | 0.04 |
| rt gi | 0.39 | 0.63 | 0.38 |
| rt sun | 0.37 | 0.38 | 0.25 |
| rt lights | 0.25 | 0.23 | 0.28 |
| rt sun filter (+ mask copy) | 0.09 | 0.09 | 0.08 |
| rt composite | 0.08 | 0.08 | 0.07 |
| rt char blas + skin | 0.04 | 0.21 | 0.12 |
| scene ssr (traced) | 0.34 | 0.26 | - |
| whole frame, r_rt 1 | 9.29 | 8.17 | 2.08 |
| whole frame, r_rt 0 (separate launch) | 7.29 | 5.08 | 0.99 |

With DLSS RR on Beauclair (`c2-beau-rr`): DLSS RR 2.02 ms, frame 7.21 ms.

Not done in this pass: skipping the near sun cascades under `r_rt` (the traced sun replaces them where valid, but they
are still rendered; 1.3-1.8 ms of "scene shadow" on Kabuki).

## 10. Showcase, materials, emissive light, reference (2026-12-14)

Owner's ask: a Cornell-box style map showing light and reflections (metal and mirror spheres), moving lights, then water;
and a way to know the traced light is *better*, not just different.

1. **Showcase map `rt_showcase`** (`tools/levelport/rt_showcase.py` writes the glTF, `.xenv` and cameras; built as a BSP
   by `gltf2map.py` and a render scene by `gltf2scene.py`; packs in `.codex-research/levelport/rt_showcase/bsp-2` and
   `scene-4`, not installed). A 448 x 448 x 320 unit Cornell box (red left wall, green right, white elsewhere, a doorway,
   an emissive ceiling panel and a shadow-casting point light under it) holding a mirror sphere (rough 0.02, metal),
   gold (0.15, metal), rough aluminium (0.45, metal), a glossy blue dielectric (0.08), a matte sphere and a tall box;
   outside, a polished tile floor (0.12), a pool (water quad `lp_water`, rough 0.03) with chrome and stone pillars,
   chrome and copper spheres. Load: copy `zz_rt_showcase.pk3` and `zz_rt_showcase_scene.pk3` into `base`, then
   `devmap rt_showcase`, `r_rt 1`, `vid_restart`. Views: box `setviewpos 0 -60 24 90`, outdoors `760 -160 24 75`.
2. **Materials in the trace.** The geometry record (`rtGeom_t`, 48 bytes) carries the material's ORM image (roughness g,
   metal b) and its emissive light (half floats); the G-buffer writes roughness and metal (`gNormalImg.zw`).
   `rt_material.glsl` reads both for every hit. BSP surfaces and characters stay rough dielectrics.
3. **Traced glossy reflections** (`rt_reflect.comp`, `r_rtReflectRough`): every render-scene texel smoother than the cut
   (and not wet ground or water, which the scene's own traced reflection pass keeps) traces one GGX visible-normal ray
   (a mirror's along the mirror direction) against everything, characters included. The hit is shaded from its own
   material: emissive, or albedo x (sun + one grid light, both shadow-rayed) / pi + albedo x the bounce cache; a metal's
   surroundings tinted by its colour. Settled over frames (a mirror takes 80% of the new frame, a rough surface 12%),
   written as r_sceneSsrGlossy's premultiplied hits so scene.frag applies the Fresnel and colour. 0.03 ms in the box,
   0.24 ms on Kabuki.
4. **Emissive surfaces light the scene.** Bounce rays (`rt_gi.comp`) and reflection rays that hit an emissive material
   take its light (texture colour x the record's emissive x `r_sceneEmissive`'s scale after exposure); a GI hit's glow is
   capped at 6 (`RT_GLOW_MAX`: a small bright emitter seen by one cosine ray is a firefly that also poisons the cache).
   `gltf2scene.py` fix: the emissive record kept the glTF strength in the colour (about 700x too bright); it is now the
   colour (gamma) plus the strength. Signal lamps are excluded and windows halved. Kabuki 22:00: 956 emissive geometries,
   little visible change (small, dim emitters: plausible).
5. **Moving lights**: `r_rtTestLights` appends N hue-coloured point lights orbiting a point (by `tr.refdef.time`) to the
   traced dynamic lights. Box sheet `4_moving_lights_frames.jpg` (`r_rtTestLights 4 0 230 110 140 450 8 30 0.35`):
   0.18 ms rt lights. Saber check `4_saber_duel_box.jpg`: the player's saber light and its shadow are traced.
6. **Reference path trace** (`r_rtReference`, `rt_reference.comp`): full size, one jittered path a pixel a frame,
   averaged in an rgba32f image while the camera holds still (restart when the view or the cvars change). A path takes up
   to `r_rtReferenceBounces` (6) hits: at each, its emissive light (an emissive kind ends it, unlit as the raster draws
   it), the sun and one light with shadow rays through GGX + Lambert with Schlick Fresnel, then the next direction from
   the specular lobe (visible normals) or the diffuse (cosine) by their weights; Russian roulette past the second hit;
   misses past the first hit take the sky/ground ambient. Shown through scene.frag's exposure and tone curve
   (`vk_scene_rt_tone`; GT7 falls back to ACES) over the composite, so `screenshot_png` takes it; `r_rtReference 2` is
   the hit mask. Cost per path: 2.5 ms in the box, 7.1 ms on Beauclair at 1080p; ~1,500 paths in 15-40 s.
   Capture with `r_DynamicGlow 0; r_sceneGlow 0; r_sceneGrade 0; r_sceneFog 0; r_sceneAutoExposure 0` (the meter would
   expose r_rt 0 and r_rt 1 differently), and `r_ssaoWorld 0` for the reference and mask shots (world SSAO is blended
   after the frame). Metric script `.codex-research/rt-check/showcase/ref_error.py`: over the mask, the 8-bit captures
   decoded with gamma 2.2, RMSE/MAE relative to the reference's mean. The captures are tone mapped (ACES), so these are
   display-referred approximations of light ratios, not HDR measurements. The reference has no light sampling toward
   emissive geometry (paths find the panel by hitting it), so its bounce counts are one off for the panel's light.

   | scene | image | rel RMSE | rel MAE | brightness vs reference |
   |---|---|---|---|---|
   | Cornell box (run `ref6-box`) | raster | 1.218 | 0.856 | x1.52 |
   | Cornell box | r_rt 1 | 0.572 | 0.385 | x0.60 |
   | Cornell box, emissive off (point light only) | r_rt 1 | 0.674 | 0.351 | x0.65 |
   | Beauclair noon (`ref-beau`, auto exposure on) | raster | 0.661 | 0.564 | x0.43 |
   | Beauclair noon | r_rt 1 | 0.611 | 0.524 | x0.47 |

   In the box r_rt 1 has half the raster's error but is about 0.6x as bright as the reference, and stays at 0.65x with
   the emissive panel off: so the gap is not the GI's emissive cap (`RT_GLOW_MAX`); with only the point light, what
   is missing is indirect light, most likely the cache's second and later bounces (the hits do add `cacheValue`, so it
   under-delivers rather than lacks them). Not proven: the reference capped by bounces with the panel off (the run that
   would show r_rt 1 sitting at one bounce) stalled at load three times (`ref7-box`..`ref9-box`; the client stopped
   rendering after the map loaded, at the same line each time) and was not repeated. The rough aluminium sphere
   (rough 0.45, below the 0.6 cut, so it does get `rt_reflect` rays) is silver in the reference and dark grey in r_rt 1;
   raising the cut to 1 does not change it (`rt1rough` shot, x0.59): its cause is not established (candidates: the
   reflection's fade toward the cut, scene.frag's weighting of the premultiplied hits for rough metal).
   Beauclair's reference is not a valid yardstick yet: the trace's material model has one albedo texture a mesh, no
   terrain/material blending, tints or AO maps, so grass and cobbles turn to bright stone and the noon marble's bounces
   saturate the frame; those numbers only say r_rt 1 is brighter than the raster, not that it is closer to the truth.
   Sheets `5_box_reference_error.jpg` (fixed exposure), `5_box_emissive_off_error.jpg`, `5_box_reference_by_bounces.jpg` (first run, auto exposure on,
   panel included), `5_beauclair_noon_reference_error.jpg`.
7. **Water.** Render-scene water already gets traced reflections from `r_rtReflect` (the scene's reflection pass with
   rays): sheets `6_pool_rt0_marched_traced.jpg` (showcase pool: the pillars and wall reflect from beyond the screen
   edge) and `6_beauclair_harbour_rt0_marched_traced.jpg` (noon; traced 0.32 ms against 0.19 marched). Characters are
   not in those traced water rays (`scene_ssr.comp` traces `RT_MASK_WORLD | RT_MASK_SCENE`; `r_sceneWaterChars`,
   tr_watermirror.cpp, is the separate mirrored character draw, default off). Not done: characters in the traced water
   reflection (the mask plus shading a character hit from its material, as `rt_reflect.comp` does), and classic BSP
   water (its shaders' environment stages; a traced reflection there would need the world's geometry records to carry
   the lightmap so off-screen hits are lit, with the probe as the miss).

Sheets are in `.codex-research/rt-check/showcase/` (`run.sh`, `sheet.py`, `ref_error.py` beside them). Costs measured in
the showcase box: r_rt 0 frame 1.38 ms, r_rt 1 2.2 ms (rt gi 0.26, rt sun 0.13, rt lights 0.13, rt sun filter 0.09,
rt composite 0.07, rt tlas 0.07, rt reflect 0.06).

Still open: the GI cache's multi-bounce (above); the dark rough-metal sphere; skipping the near sun cascades under the
traced sun; the dark planter by the Kabuki check camera; saber specular on render-scene surfaces; a same-camera RR
against our filter comparison; Ray Reconstruction's specular albedo and hit distance from `rt_reflect.comp` (its guides
still come from the G-buffer only); the reference reading the raster's own material (albedo, AO) at the primary hit.

## 11. Full-resolution shading spine `r_rtShade` (2026-12-15)

Owner's direction: three tiers as in Cyberpunk: strong raster (`r_rt 0`), strong RT hybrid (`r_rt 1`, the target),
path tracing as an optional extra; judged in `rt_showcase` against `r_rtReference`, grain first. Sections 1-10 are the
first, "q2-style" layer (half-size bounce, lights and reflection passes); `r_rtShade 1` replaces their output on a
render scene with one full-resolution pass sharing the reference's material model. `r_rtShade 0` leaves sections 1-10
exactly as they were; `r_rt 0` is untouched by any of it. **Since 2026-12-16 (owner) `r_rtShade` defaults to 1**: with
`r_rt 1` a render scene gets this pass, and Ray Reconstruction (`r_rtDlssRR` 1) is its denoiser wherever RR runs (DLSS
on, `r_renderScale 6`, and `nvngx_dlssd.dll` on an NVIDIA driver with RR); without DLSS, or where RR cannot be made (no
NGX, not NVIDIA: `vk_dlss_start` falls back to Super Resolution), our own denoiser (11.1). A config that already holds
`r_rtShade 0` (it is archived) keeps it.

### 11.1 Architecture

- **Shared light transport.** `rt_bsdf.glsl` (the hit record, PCG random numbers, the material's two lobes: Lambert
  diffuse and GGX specular with Karis's environment fit for the directional albedo and a Kulla-Conty multiple-scattering
  term, the visible-normal sampler of Dupuy and Benyoub 2023, pdfs) and `rt_path.glsl` (direct light, the path loop) are
  used by both the reference (`rt_reference.comp`) and the real-time shading (`rt_shade.comp`), so they differ only in
  sample counts, caching and denoising, not in the material.
- **`rt_shade.comp`**, a full-resolution compute pass, primary ray from the raster's depth (so pixels line up with DLSS
  and RR): the surface's direct light (the sun with a shadow ray; lights and emissive triangles through ReSTIR DI), one
  diffuse and one specular ray each starting a path of `r_rtShadeBounces` hits (2). Outputs are demodulated: diffuse
  light / diffuse albedo, specular light / specular directional albedo, their albedos, emission, the specular hit
  distance, normal, view depth and roughness.
- **Emissive surfaces as lights** (`rt_emissive.glsl`, `rt_emis_build.comp`, `rt_emis_scan.comp`): every emissive
  triangle of the scene in one list with a power-proportional CDF, sampled for next-event estimation; BSDF rays that hit
  one are weighed against that (balance heuristic), so each emitter is counted once.
- **ReSTIR DI** (`rt_di.glsl`, `rt_di_temporal.comp`, `rt_di_spatial.comp`, Bitterli et al. 2020; Wyman et al. 2023's
  course notes for the boiling filter and 1/Z weights): a reservoir a pixel over the emissive triangles and the analytic
  lights, temporal and spatial reuse, the visibility ray at the end.
- **Radiance cache** (`rt_cache.glsl`, `rt_cache_resolve.comp`; the idea of NVIDIA's SHaRC, our own code over the
  section 3 hash grid): a quarter of the pixels a frame (one of each 2 x 2, rotating) train it with their path's outgoing
  light at every rough vertex; the other paths end at a confident cell once their footprint (each ray's length x its
  direction's cone from its pdf) is two cells wide, so a mirror's reflection shows the surface itself, not its cell.
  Gives the further bounces for the price of 2.
- **Mirrors**: a perfectly specular bounce does not count against the path's hits (up to 3 extra); without RR,
  **primary surface replacement** (`r_rtShadePSR`): a mirror pixel (metal, rough < 0.04) is followed through up to 3
  mirrors to the surface it shows, which is shaded and denoised in its place (albedos tinted by the mirrors' reflectance,
  point and normal mirrored back: the virtual surface), so its reflection settles and filters like what it reflects.
- **Own denoiser** (`rt_shade_temporal.comp`, `rt_shade_filter.comp`; SVGF-class after Schied et al. 2017 and
  Dammertz et al. 2010, with A-SVGF's idea of dropping history that changed): temporal reprojection (the specular of a
  smooth surface by its reflection's virtual point, the surface point pushed back along the eye ray by the hit
  distance), luminance moments, a history clamp to a fast running mean (`r_rtShadeClamp`), a firefly limit
  (`r_rtShadeFirefly`), then 5 a-trous iterations (steps 1 .. 16) weighed by depth, normal, and luminance in units of
  the prefiltered variance (`r_rtShadeFilterSigma`), the specular only up to a step its roughness allows. The first
  iteration's diffuse feeds the history.
- **Ray Reconstruction** (`r_rtDlssRR`, `r_renderScale 6`): with `r_rtShade 1` at creation RR is made HDR and given the
  linear light (`rt_shade_composite.comp` writes it; the frame's untraced pixels go back through the tone curve) and the
  lobes' albedos and normal-roughness as guides; `rt_rr_tone.comp` puts its output through the scene's tone curve.
  **DLAA**: `r_renderScale 6` with the render size equal to the window runs RR (or SR) at 1:1, NGX's DLAA quality.
  This applies at `r_rt 0` too (it used to fall back to no DLSS): a deliberate change. Otherwise `r_rt 0` renders as
  before: against the pre-work build, the per-channel mean difference is under 0.02/255 with auto exposure held, the
  same as two runs of one build.
- **Composite** (`rt_shade_composite.comp`): emission + diffuse albedo x diffuse light + specular albedo x specular
  light, through the scene's tone curve, over the frame (as the reference does: scene.frag's fog, grade and glow are not
  reapplied on those pixels). Characters and the sky keep the raster's pixels.
- **Measuring**: `r_rtAccum` (1 the mean of the raw frames, 2 of the filtered, 3 one filtered frame) and
  `rt_dumpAccum NAME` (the reference's or that mean to `NAME.pfm`, linear light after the exposure) for HDR comparisons.

### 11.2 Cvars (render scenes, `r_rt 1`)

| cvar | default | what |
|---|---|---|
| `r_rtShade` | 1 (was 0 till 2026-12-16) | the full-resolution shading above in place of the half-size passes |
| `r_rtShadeBounces` | 2 | surface hits a path takes past the first |
| `r_rtShadeDI` | 1 | ReSTIR DI over emissive triangles and lights (0: one light sample a hit) |
| `r_rtShadeCache` | 1 | the radiance cache |
| `r_rtShadePSR` | 1 | mirrors replaced by what they show (without RR) |
| `r_rtShadeChecker` | 1 | a rough dielectric traces its diffuse and specular paths on alternate frames, checkerboarded (11.6) |
| `r_rtShadeSparse` | -1 | without RR: the paths traced for one pixel of each 2 x 2 in turn and gathered by the rest; ReSTIR DI's new picks tested by turns (11.21). -1: the scene's `.xenv` decides (only rt_waterfall's says 1; 11.22), 0/1 forced |
| `r_rtShadeFilter` | 5 | a-trous iterations (0: temporal only) |
| `r_rtShadeFilterSigma` | 4 | the a-trous luminance tolerance, standard deviations |
| `r_rtShadeClamp` | 2 | the history clamp's width in fast-mean sigmas (0 off) |
| `r_rtShadeFirefly` | 8 | a raw sample limited to this many times its history and neighbourhood (0 off) |
| `r_rtRefract` | 1 (map load) | thick glass (closed blend bodies) refracts the rays: the eye's, the paths', the reference's (11.12) |
| `r_rtAccum` | 0 (cheat) | measuring: 1 raw mean, 2 filtered mean, 3 one filtered frame |
| `rt_dumpAccum NAME` | | the reference / accumulated mean to NAME.pfm |

### 11.3 Results (Cornell box `0 -60 24 90`, 1080p, RTX 3080; build a6g, before the 11.4 changes)

Measured against `r_rtReference 1` (6 bounces, 2500 paths a pixel) in linear light (`rt_dumpAccum`, `hdr_error.py`)
and flicker as the mean temporal coefficient of variation of an 8-frame burst (`stability.py`). Sheets in
`.codex-research/rt-check/showcase2/`.

| step | result |
|---|---|
| A1, where the grain came from | old `r_rt 1`: 0.60 of the reference's brightness, the error bias not noise; flicker 0.045, nearly all from the half-size bounce (0.076 on its own); camera moves reset history into salt and pepper |
| A2, full-resolution spine | 5 bounces x1.005 the reference (MAE 0.08: unbiased); 2 bounces x0.77 |
| A3, emissive NEE + MIS, ReSTIR DI | flicker 0.063 → 0.028; no bias (x1.004 at 5 bounces) |
| A4, radiance cache | 2 bounces 0.825 → 0.957; flicker 0.026 → 0.021; +0.8 ms |
| A6, own denoiser | flicker 0.021 → 0.003, pixels over 10% 2.8% → 0.1%; filtered mean 0.919 (raw 0.957; the clamp, firefly limit and a-trous luminance weights each take a little); about +1.3 ms |
| RR | LDR input 0.79 (it tone-mapped 1-sample noise before averaging) → HDR input 0.90, RMSE 0.153, flicker 0.003; DLAA 0.926, RMSE 0.128 (the best) |
| silhouettes | a 1-pixel rim where the raster's coverage took an object the pixel centre's ray misses: the ray now continues past the depth window |

**Cost** (GPU frame, one 400-frame shot, no screenshots; the box is 63k triangles):

| output | DLSS | render | path | frame | DLSS | rt shade | DI | own filter |
|---|---|---|---|---|---|---|---|---|
| 1440p | Quality | 1706x960 | `r_rt 0` + SR | 2.35 ms | 1.09 | | | |
| 1440p | Quality | 1706x960 | RT + own + SR | 9.44 ms | 0.94 | 3.87 | 1.66 | 1.42 |
| 1440p | Quality | 1706x960 | RT + RR | 13.3 ms | 6.04 | 4.00 | 1.70 | |
| 1440p | Performance | 1280x720 | RT + RR | 8.15 ms | 3.80 | 2.22 | 0.95 | |
| 4K | Quality | 2560x1440 | RT + RR | 30.9 ms | 13.5 | ~10 | 4.32 | |
| 4K | Performance | 1920x1080 | RT + RR | 21.7 ms | 10.2 | 6.44 | 2.75 | |

Ray Reconstruction is the largest single cost on Ampere (NGX's model hints D and F cost the same); our denoiser with
Super Resolution is about 4 ms cheaper at 1440p Quality.

### 11.4 Showcase bays (B)

Four bays south of the box in `rt_showcase` (`tools/levelport/rt_showcase.py`, `build_bays`), each with a fixed camera
(`setviewpos`), each sheet by `.codex-research/rt-check/showcase2/example.py NAME "x y z yaw"`: raster (`r_rt 0`), RT
with our denoiser, RT with Ray Reconstruction as DLAA (1080p), the reference, and both RT tiers' error against it.
Numbers below are display brightness and rel RMSE against the reference, burst flicker, and linear brightness / MAE of
our filtered mean (`ex_NAME.txt`). The GPU column is from 8-frame screenshot bursts, which inflate it by 1-4 ms; the
clean costs are in 11.3.

| bay, camera | raster | RT own | RT RR | own, linear | flicker own / RR | GPU own / RR (burst) |
|---|---|---|---|---|---|---|
| `ladder` `-656 -880 24 90`: 7 red dielectric + 7 gold metal spheres, roughness 0 → 1, checker | 1.22, 0.49 | 0.98, 0.064 | 1.01, 0.060 | 0.987, 0.037 | 0.002 / 0.010 | 11.9 / 17.8 |
| `mirrors` `-136 -880 24 90`: two facing mirror walls, a sphere, a box, an emissive strip | 1.02, 0.81 | 0.98, 0.178 | 1.02, 0.109 | 0.977, 0.096 | 0.003 / 0.003 | 13.3 / 18.1 |
| `area` `424 -880 24 90`: tube, large panel, small bright square; no point light | 0.93, 0.35 | 0.98, 0.063 | 1.01, 0.051 | 0.980, 0.036 | 0.001 / 0.001 | 9.4 / 15.4 |
| `cornell_e` `984 -880 24 90`: lit by an emissive panel only | 1.42, 0.74 | 0.97, 0.088 | 1.01, 0.067 | 0.986, 0.029 | 0.002 / 0.002 | 8.8 / 14.7 |

What the bays showed and what changed for them:

- **Mirrors** first rendered blocky (the radiance cache's cells seen in a reflection) and grainy (each mirror pixel a
  noisy path, no filter can use a neighbour across a reflected edge). Three fixes, in order: the cache is read only
  once the path's footprint is two cells wide; primary surface replacement (11.1): same build, same reference,
  flicker 0.043 → 0.003 and display brightness 0.60 → 0.73; then a mirror bounce no longer counts against the
  path's hits, which brought the reflections of reflections back (0.98 in the table). That last change is in the
  shared path code, so it changed the reference too: the yardstick moved with it. Checked with a still camera only.
  The raster's marched reflection there is a smear (no off-screen content between two mirrors).
- **The denoiser's darkening** in the mirror bay (filtered mean 0.815 of the reference against a raw 0.901, build b1)
  came from the firefly limit: comparing a pixel with its neighbours' mean *without itself* clipped the rare bright
  long paths that carry a mirror corridor's light (the limit alone took 4%). It compares with the 3 x 3 mean
  including the centre again, which makes it mild: a lone spike is trimmed by at most about 11%. `r_rtShadeClamp` is
  now a width (default 2 fast-mean sigmas, was a fixed 1); that moved the result by under 1%. Temporal-only 0.843 →
  0.885 (raw 0.901), with the a-trous filter 0.860, build b3 0.977 against the moved reference.
- **Ladder**: both RT tiers follow the roughness ramp; the remaining error is the smoothest gold spheres' reflections
  of the checker (a per-pixel mirror image the reference resolves finer), RR's slight extra flicker there (0.010).
  The raster has no GGX roughness response on the metals at all (dark flat gold).
- **Area / emissive Cornell**: soft shadows and colour bleed from the panels match the reference within 2-3%; the
  raster cannot light from an emissive surface (`cornell_e` 1.42 bright, from its flat ambient).

### 11.5 Gaps and next

- **Cost**: RR is 6 ms of 13 at 1440p Quality on an RTX 3080, the 4K numbers are 22-31 ms; Kabuki-class maps are not
  yet measured on this path. Next: 1 bounce plus the cache at the last vertex, checkerboard diffuse, a cheaper DI.
- **RR guides**: no specular hit distance or view/projection matrices yet (NGX's parameters exist); PSR is off with
  RR (RR does its own), so RR's mirror pixels are the plain noisy path (the mirror bay's RR error 0.109 is mostly the
  mirrors' edges).
- **Our filtered mean** sits 1-3% under the reference in every bay (0.977-0.987 linear); a variance-guided clamp or
  ReSTIR GI would remove the cause rather than the symptom. The firefly limit is mild now (above): a stronger one
  that does not darken is open.
- **Primary surface replacement under motion** is not yet checked (virtual-point reprojection, disocclusion at the
  mirrors' edges); the bays were measured from still cameras.
- **11.3's table is build a6g**; 11.6 has the current build's (c7) box results and costs.
- **Not built yet** (2026-12-14; built since, 11.8 and 11.9): glass and water bays (the trace has no transmission), sun
  through a doorway, moving lights and sabers in the box, foliage (alpha-tested triangles are traced opaque).
- `r_rtShade` stays 0 by default until a full map (Kabuki) is measured with it. (Measured in 11.7-11.11; default 1 since
  2026-12-16, 11.12.)

### 11.6 First cost pass (2026-12-15, build c7)

Profile at 1440p DLSS Quality (1706 x 960, box, build b3), by switching parts off: primary hit and sun 0.5 ms, the
diffuse path 1.3, the specular path 2.5, ReSTIR DI 1.7, RR 6.0. Changes, in order:

| change | rt shade | effect on the box (filtered mean, linear) |
|---|---|---|
| b3 (11.4) + a cache-training path goes one hit deeper | 5.3 ms | 0.919 → 0.990 (the cache now holds 3 bounces' light) |
| the two lobes' paths in one loop: the path compiled once, not inlined twice (occupancy) | 4.6 → 4.0 | none |
| `r_rtShadeChecker 1`: a rough dielectric (roughness > 0.35) traces one lobe a frame, checkerboarded, doubled | 4.0 → 3.9 (2 bounces), 3.7 → 3.0 (1) | 0.998 → 0.994, flicker 0.003 → 0.004 |
| ReSTIR DI 4 initial candidates (was 8) | DI 1.7 → 1.4 | none |
| the profiling switches taken back out (c7; measured in a separate run, so the drop is attributed, not isolated) | 3.9 → 3.0 | none |

A one-bounce path now ends in the cache's light at its hit (once the hit is a cache cell away), but in the box that
is 0.90 of the reference against 0.99 for two bounces, for 0.8 ms less; extending near hits by a bounce did not help,
so the darkness is the cache's own (open). The default stays 2 bounces.

**Cost** (box, 2 bounces, cache, DI, no screenshots, RTX 3080; was = build a6g, 11.3):

| output | DLSS | RT + RR | was | RR alone | RT + own + SR | was |
|---|---|---|---|---|---|---|
| 1440p | Quality | 12.2 ms | 13.3 | 6.1 | 8.4 ms | 9.4 |
| 1440p | Performance | 7.6 ms | 8.2 | 3.8 | 6.4 ms | |
| 4K | Quality | 27.1 ms | 30.9 | 13.6 | 17.8 ms | |
| 4K | Performance | 19.1 ms | 21.7 | 9.7 | 13.3 ms | |

Bays on c7 (display brightness, rel RMSE against the reference; own's filtered mean linear brightness, MAE):

| bay | RT own | RT RR | own, linear | flicker own / RR |
|---|---|---|---|---|
| ladder | 0.98, 0.062 | 1.00, 0.060 | 0.995, 0.036 | 0.003 / 0.004 |
| mirrors | 0.98, 0.192 | 1.02, 0.120 | 0.978, 0.099 | 0.003 / 0.003 |
| area | 0.97, 0.066 | 1.00, 0.053 | 0.980, 0.037 | 0.002 / 0.001 |
| cornell_e | 0.97, 0.089 | 1.01, 0.071 | 0.990, 0.029 | 0.002 / 0.002 |

The rest of the frame is Ray Reconstruction: half the RR path's time at every size. Our denoiser with Super
Resolution is the cheaper r_rt 1 (8.4 ms at 1440p Quality); RR is the cleaner one. Not measured on a full map yet.


### 11.7 Kabuki with `r_rtShade 1` (2026-12-15, build c7)

cp_kabuki, view `1215 -2343 79 90`, `r_sceneClock 15`, 1440p DLSS Quality (1706 x 960), RTX 3080, scene look as
installed (fog, grade, glow on). Sheet `showcase2/kabuki_c7_tiers.jpg`, reports `showcase2/kabuki_c7_rt*_report.txt`.

| tier | GPU frame | fps | largest parts |
|---|---|---|---|
| `r_rt 0` + SR | 6.1 ms | 164 | scene 2.1, shadows 1.25, SR 1.0 |
| `r_rt 1`, `r_rtShade 0` (sections 1-10) + SR | 8.5 ms | 118 | rt gi 0.3, rt reflect 0.2, rt lights 0.2, rt tlas 0.4 |
| `r_rtShade 1` + own denoiser + SR | 16.5 ms | 61 | rt shade 6.3, DI 1.9, filter 1.0, raster 4.2 |
| `r_rtShade 1` + RR | 20.4 ms | 49 | rt shade 6.5, RR 5.9, DI 1.9, raster 4.2 |

The traced shading costs twice the box's on Kabuki (4.6M triangles, 63k placements, 1997 textures, 65535 emissive
triangles: incoherent rays and texture reads). The raster's own passes (scene, cascades, depth: about 4.2 ms) still run
under the trace; skipping the cascades where the traced sun covers the view saves about 1.2.

What the sheet shows: `r_rtShade 1` loses the scene's look on traced pixels: no fog or haze (the billboard's halo, the
distance), no glow, and the wet street's sharp reflections are softer (the trace has no wetness layer). The composite
reapplies none of scene.frag's fog, grade and glow (11.1); for a real map that has to change before `r_rtShade 1`
can be a default: the composite must hand the traced light to the scene's fog, grade and glow rather than replace
the finished pixel.

**The haze (build d1).** `rt_shade_composite.comp` now puts the scene's haze over the traced light as scene.frag's
`throughHaze` does: the exponential height haze, its veil colour past `r_sceneFogStart` and the haze volume's scattered
light (`scene_fog.comp`'s 3D image, set 1 binding 38; the parameters from the scene's frame constants through
`vk_scene_rt_haze`), in the frame's encoding (light itself where `r_sceneLinear` holds it). Glow and the colour grade
already applied: they run after the composite (`vk_dglow_blend_1x`, `vk_scene_grade`). The measures (`r_rtAccum`) skip
the haze, as the reference has none. `r_rtShade` falls back to the half-size passes where the scene has no haze volume.
Cost: none measurable (composite 0.07 ms; frame 16.3 ms own, 20.5 RR). Sheet `showcase2/kabuki_d1_haze.jpg`: the
billboard's halo and the distance are back and match the raster. Still different from the raster: the wet street's
sharp streaks (no wet layer in the trace), the lit windows dimmer (the emissive scale of window materials), and with RR
a cooler, darker read of the facades. Not reproduced: The Witcher 3's fog (`w3Haze`, Beauclair), which leaves those
pixels unhazed (the composite skips the haze there).


**Wet ground (build d2).** The trace's materials take the scene's rain (`rt_bsdf.glsl` `rtWet`, in `rtHitAt`, so the
real-time shading, its paths and the reference alike): scene.frag's wet ground by `r_sceneWet`, `r_sceneWetPuddles`
and `r_sceneWetPorosity` (porous surfaces darkened, a smooth film on the rest, noise puddles as near mirrors over the
geometric normal), its parameters in the haze block ([8], [9]). Not reproduced: the rain view's cover (`rainReach`:
covered floors are wet in the trace) and puddle decals. Sheet `showcase2/kabuki_d2_wet.jpg`: the road and kerbs now
darken and mirror the street lamps and the neon in traced reflections; the raster's long streaks (its screen-space
reflection stretched along the wet asphalt's normal map) are still stronger than the trace's. Cost, measured
without screenshots (`kabuki_d2c_report.txt`): own denoiser 17.0 ms (59 fps) wet, 16.3 dry (`r_sceneWet 0`); RR 21.1 ms;
rt shade 6.5 → 6.9 ms with the wet ground (smooth wet surfaces' long specular paths, which the cache cannot end).

**Open, found on Kabuki:** the composite writes over the finished frame, so whatever the raster blended over the world
after its opaque pass (particles, glass, decals drawn late, additive signs) is replaced on traced pixels; and the
raster's own world shading (scene 2.1 ms) and sun cascades (1.25 ms) still run under it. Both point the same way:
compose the traced light after the opaque pass and before the transparent ones, and let scene.frag skip the world's
lighting where the trace replaces it. The cascades stay for the characters (their pixels keep the raster's sun shadow).


**The traced light before the transparent passes (build e1, `r_rtShadeEarly`, default 1).** With the own denoiser,
`r_rtShade`'s passes now run inside the main render pass right after its depth prepass (`vk_rt_shade_early`, called
from `RB_DrawSurfs`): the pass ends, the depth extract is taken (or `RB_CharOcclusion`'s reused), the view's TLAS is
built and the shading, filters and composite run, and the pass resumes in `main_reload`. The composite is not blitted
over the frame: it marks traced pixels (alpha 2) and the render scene's lit pass (`scene.frag`, draw binding 43) takes
that light on the opaque world (opaque, cutouts past their alpha test, emissive) in place of its own shading. Every
blended pass then draws over the traced light as over the raster's: rain and other particles, glass, additive signs,
late decals. The binding is written at a command slot's start (`vk_scene_rt_shade_slot`), never into sets already
bound; the frame flag (`charBed.y`) is set only when the bound view is the composite just written. The early sun goes
to the lit shaders' mask alone (the scene capture rewrites its occlusion image later in the frame), so the next frame's
scene.frag keeps its cascades for what it still lights (`vk_rt_early_last`). Ray Reconstruction, `r_rtReference`,
`r_rtAccum` and `r_rtDebug` keep the old path (composite over the finished frame); `r_rtShadeEarly 0` forces it.

Build e1 did not work: its early passes never shaded. The render scene's accessors for the traced sun's target and
the scene's light units (`vk_scene_rt_target`, `vk_scene_rt_light`) answer only after this frame's capture, which runs
later in the frame, so the early call fell back and the frame's usual call did everything (e1's measures, early 18.1
vs late 17.2 ms, were that fallback plus the aborted attempt). Found with `rt_dumpGeo NAME` (r_rtShade's primary
surfaces to NAME.pfm: view depth, roughness, -1 untraced): early and late traced the same pixels (1,319,989 vs
1,321,957 of 1706 x 960) at the same depths and roughness (0.4% differ), so the extra cost was not more tracing; and a
probe running the early code after the blended passes cost the same as at the prepass, so not the position either.
Build e3 lets the accessors answer for the early passes (`vk_scene_rt_early`: last frame's capture; the early passes
write neither image) and notes in the console (developer 1) when the lit pass takes the traced light.

Measured (e3, Kabuki as above, own denoiser, no screenshot bursts, early and late interleaved, idle GPU;
`showcase2/kabuki_e3t_report.txt`): early 16.5 / 17.0 ms, late 18.3 / 17.7 ms. The lit pass drops from 2.25 to 1.56 ms
(the world's shading skipped under the trace); `rt shade` 6.9-7.2 early, 7.3-7.5 late (within the session's drift).
About 60 fps with our denoiser at 1440p DLSS Quality. Image (`showcase2/kabuki_e3_early_late.jpg`, early left): the
billboard screens, signs and lit decals are brighter early, since the blended and additive passes now draw over the
traced light instead of being replaced by it; the rest matches (mean 46.3 vs 44.9 of 255). `r_rt 0` against d2 with
`r_sceneAutoExposure 0` (e1, same scene.frag): mean 50.386 vs 50.385, 0.1% of pixels above 4/255, all on the
animated monster and the rain's shimmer on the wet road.
Not yet covered: the lit pass skips its terrain virtual-texture requests on traced pixels (`tvtWant`, Beauclair), and
`r_sceneGradeEncode 1` grades neither path's traced pixels.

### 11.8 Moving lights and how fast the light settles (2026-12-15, build f5)

A test light both renderers see (`r_rtTestLight "x y z radius r g b"`, `r_rtTestLightOrbit`, `r_rtTestLightStep`
degrees a frame, `r_rtTestLightAngle`; added in `RE_RenderScene` as cgame's dynamic lights are; `r_rtTestLights` is
the older trace-only fixture). Measured in the Cornell box (`0 -40 24 90`, light `0 224 200`, radius 500, orange) by
`.codex-research/rt-check/showcase2/movelight.py TAG DLL [TIERS]`: the light circles 400 frames and stops ('stop'), or
is off 400 frames and switches on ('on'); 12 screenshots a few frames apart are compared with the image 900 frames
later (display mean abs error, 0..255), and the grain while it moves (the stop burst's first shots: mean abs of the
image less a 5 x 5 blur) beside the settled image's. Sheets `showcase2/ml1_settle.jpg` (before), `ml5_settle.jpg`.

The two ideas taken from RayEngine's RayDenoiser were already in our temporal filter (a fast mean the long history is
clamped to; a smooth surface's history fetched along its reflection's motion). Where the old light was held:

- **ReSTIR DI's reservoirs**: the temporal merge caps the history at 4 x this frame's candidates, a running average
  keeping 80% a frame. This lag is also in Ray Reconstruction's input. (With DI off the switch-on lag in the raw
  signal mostly went; with the cache off it stayed: `r_rtAccum 1` readings, which also ramp a little when settled.)
- **The radiance cache** (confidence up to 256 samples) holds the old bounce light.
- **Our temporal filter's clamp**: the change itself widens the moments' variance that sets the band, so it did not pull.

The fix (`RT_LightChanges` in vk_rt.cpp, `rtLightChanged` in rt_pass.glsl): each frame the dynamic lights are compared
with last frame's (as taken, before the exposure; 0.25 units, 2% colour); a light that appeared, went, moved or
changed leaves a sphere of its reach (overlapping ones merged: a moving light's path) for 12 frames, up to 32 in the
frame constants. Inside one: the DI history is capped at this frame's candidates; cache cells fed there have their
confidence cut to 8 (a mark bit in the count, masked in both resolves); in the temporal filter the fast mean is
quicker (2/5 a frame) and a history further from it than twice its noise keeps 4 frames. Where no light changed
nothing differs (settled noise 0.14 in every build).

| own denoiser | stop: first / after ~35 frames | on: first / after ~35 frames | grain moving (settled 0.40) |
|---|---|---|---|
| f1 (before) | 9.27 / 6.64 | 41.4 / 28.6 | 0.43 |
| f3 (4 frames everywhere in a sphere) | 2.54 / 1.06 | 42.7 / 5.24 | 0.85 |
| f4 (band from the raw variance only) | 9.90 / 6.80 | 52.4 / 26.2 | 0.43 |
| **f5 (kept)** | 4.63 / 2.07 | 48.3 / 8.67 | 0.59 |

f3 settled fastest but doubled the grain while the light moved (the light changes everywhere in its reach, so every
pixel kept 4 frames); f5 cuts only where the history disagrees with the fast mean. Ray Reconstruction with the DI and
cache change (f3): stop 5.06 / 2.86 (f1 5.2 / 3.45), on 31.4 / 12.8 (f1 31.7 / 18.9), no grain change; what is left
is likely its own history (not measured). Raster for scale: on 0.97 / 0.37.

Open: a saber (a segment light: `RT_SameLight` and the sphere's segment term) is not exercised by this fixture; a
held saber or a flickering dlight re-arms its sphere every frame, so the light round it always runs in the changed
mode (gated by the disagreement test, not a flat cap). The raster lights the same dynamic light far more weakly than
the trace (raster 'on' changes the image by about 1/255, the trace by 40): the tiers' dynamic-light brightness does
not match.

### 11.9 Sun through a doorway, foliage, glass and water (2026-12-15, builds f5, g1)

Three more bays north of the box (`tools/levelport/rt_showcase.py`, `build_north_bays`; packs
`.codex-research/levelport/rt_showcase/bsp-5` and `scene-6`), seen from the south toward the sun, sheets by
`showcase2/example.py` (now on these packs and build g1):

| bay, camera | raster | RT own | RT RR | own, linear | flicker own / RR |
|---|---|---|---|---|---|
| `sunroom` `-656 480 24 90`: a closed room, the sun in by a north doorway and window, a wooden floor | 4.53, 4.46 | 0.97, 0.256 | 1.02, 0.236 | 0.984, 0.056 | 0.004 / 0.003 |
| `foliage` `-136 480 24 90`: an open pergola of alpha-tested leaf cards, two bushes | 0.94, 0.33 | 0.99, 0.086 | 0.95, 0.104 | 0.973, 0.048 | 0.001 / 0.005 |
| `glass` `334 480 24 90`: a raised indoor pool, a clear and a red glass pane, lamp and panel | 1.07, 0.47 | 0.90, 0.232 | 0.86, 0.268 | 1.009, 0.035 | 0.011 / 0.011 |

- **Sun room**: the room is lit by the bounce off two small sun patches; both RT tiers match the reference's dim
  room (the relative error is high because the signal is low: edges of the patches and noise in the dark). The raster
  is 4.5 times too bright (its flat ambient): the clearest case yet for the traced tier.
- **Foliage**: the leaf cards' sun shadows are the leaves' shapes in both RT tiers and the reference; the trace's alpha
  test (rt_alpha.glsl) handles render-scene cutouts (11.5's "alpha-tested triangles are traced opaque" is out of
  date). RR left a soft blue smear of sky over the far beam's corner in its burst (its own history; not chased).
- **Glass and water** were missing entirely with Ray Reconstruction: the composite went over the finished frame and
  RR's input was the traced light alone, so every blended surface over a traced pixel (glass, water, effects) was
  lost. Fixed in g1: the early compose (11.7) now runs with RR too, the lit pass taking the raw traced light, and after
  the frame `RT_RRFromFrame` turns the whole finished frame back into light (the composite's mode +64, `frameLight`:
  the inverse of the frame's own encoding, which also fixes the untraced pixels' inverse where the frame holds light)
  as RR's input. Kabuki at 1440p DLSS Quality with RR, the same run: early 22.3 ms against late 23.3 (the lit pass
  skips its shading), 2% of pixels over 8/255 apart (signs and billboards, which the blended passes now draw over
  the traced light, as with our denoiser). The glass bay's error in both tiers is mostly the panes, which the
  reference does not draw.
- **What the trace still lacks there**: glass and water are drawn by the raster over the traced light; the trace has
  no transmission, so the red pane casts no tinted light (done since: 11.10) and nothing is refracted; the water's reflection is the
  scene's own traced reflection pass (`r_sceneSsrGlossy` on water). Cyberpunk's hybrid tier does the same (glass does
  not block its traced light); tinted shadows and refraction are later work.
- Two runs landed the camera elsewhere (the RR glass run and a Kabuki run, both repeated): a sheet whose error map
  shows whole shifted edges is a moved camera, not a rendering fault.

### 11.10 Dynamic-light power, sabers and tinted glass shadows (2026-12-15, builds h6, i9)

**Dynamic-light power.** `vk_scene_rt_light` gave the trace `r_sceneDlights` (150) as the lights' power; it now takes
the raster's own (`sf->dlightCount[1]`: `r_sceneDlightLevel / exposure` when `Scene_FrameLight()`), so the two tiers
cannot drift apart when the frame-light path is on. The box harness does not reach that path (it needs the grade on,
MSAA and no DLSS), so that half is correct by construction, not measured. Measured with `r_rtTestLight` set before
the reference starts: display reference 167.3, own 165.1; linear raw 0.568 against the reference's 0.576 (filtered
0.552). **RT matches the reference.** The raster's on/off delta is smaller (+33.6 against RT's +64.3 in display)
because it has no bounce light from dynamic lights: a raster-tier limit, left as it is. Two traps found on the way:
- `r_rtReference` does not restart its accumulation when a dynamic light changes: start it *after* the light is set
  (the first runs, which added the light afterwards, made RT look 10% too bright).
- With the radiance cache off the result is too dark (no bounces): the cache is not the error.

**Sabers** (`R_AddTestSaber` in `tr_scene.cpp`): `r_rtTestSaber "x y z length colour"` (blue, red, green, yellow,
orange, purple), `r_rtTestSaberPitch` (default 60), `r_rtTestSaberFlicker 1` (cgame's random radius flicker); it
swings `r_rtTestLightStep` degrees a frame. It adds the blade's glow (`RT_SABER_GLOW`, the colour's `_glow` shader)
and a dynamic light at mid-blade, radius `len * 1.4 + 1.5`, as cgame does; the trace takes it as a segment light.
- `RT_SameLight` now lets a light's reach and radius move 15% (with the same kind) before it counts as changed, so
  cgame's radius flicker no longer re-arms the change spheres (11.8) every frame. A sphere's radius is now
  `2 * reach + half the segment`.
- How far around a changed light each history is cut was measured, own tier, the saber at `-80 240 1`, pitch 50
  (`showcase2/movelight.py TAG DLL own saber`); error against the settled image at the first shot, then about 35
  frames later; grain is the moving image's (settled about 0.50):

| build | cut radius | saber on | saber stops | grain |
|---|---|---|---|---|
| h2 | cache, DI, denoiser 1x reach | 13.1 → 8.43 | 2.9 → 2.47 | 0.603 |
| h3 | all 2x | 12.6 → 5.94 | 2.42 → 2.14 | 0.73 |
| **h4 = h6, kept** | cache 2x; DI, denoiser 1x | 13.3 → 8.74 | 2.36 → 1.96 | **0.596** |
| h5 | cache, denoiser 2x | 12.8 → 5.83 | 2.42 → 2.09 | 0.713 |

  Wider cuts settle faster but grain more while the light moves; grain comes first (owner), so h6: the cache is cut
  out to twice the reach (`rtLightChanged(P, 1.0)`), DI and the denoiser to the reach (`rtLightChanged(P, 0.5)`).
  RR settles faster (on 9.5 → 5.9). Settled colour, saber on, mean RGB: raster [100, 104, 112], own [119, 110, 121],
  RR [118, 110, 115]: RT is brighter by its bounce light, as with the test light (not checked against the reference
  for the saber).

**Tinted glass shadows** (`r_rtGlass`, default 0, read when a map loads). A render scene's plain blended materials
(not water, decals, holograms or screens) are built into a second BLAS per mesh and placed in the TLAS after every
other scene placement (`RT_MASK_GLASS`; the emissive lookup's instance order is unchanged). Every other ray uses
`RT_MASK_ALL` (now 0x07) and never sees them. Shadow rays go through `rtTransmit` (`rt_trace.glsl`): the usual
visibility query, then, where the map has glass, a second query over the glass alone, its first hit taken as opaque;
the light is multiplied by that pane's colour by its opacity (`mix( 1, colour, alpha )`: the texture's last mip, its
mean, times the material's tint, as scene.frag draws it). One pane a ray: double glazing tints once. It is used by the
path's sun, emissive and light samples (`rt_path.glsl`: the shade pass and the reference), ReSTIR DI's final ray, and
the GI and reflection hits' lights.
- Glass bay: a red pane before the north wall with a lamp of its own (`glass_lamp2`; scene pack `scene-7`). With
  `r_rtGlass 1` the wall around the pane is lit pink through it, as in the reference; with 0 it is lit white
  (`showcase2/glass_tint_on_off.jpg`, build i9). The big clear pane also dims the lamp's glint on the sphere behind it.
- **Cost, and a mistake on the way.** The first version (i4) walked every pane in one query, multiplying their colours
  in a running product across `rayQueryProceedEXT`. On Kabuki it cost 2.6 ms of the shade pass (7.0 → 9.7 ms, h6
  against i4, alternated twice) and **1.9 ms of that even with `r_rtGlass 0`**: an on/off/on run in i4 read as "no
  cost" because the off shot paid it too. Bisected with experiment builds (all `--restart`, glass off): the old
  visibility test in `rt_path.glsl` 7.0; no texture in the loop 9.0; the loop without its glass branch 7.1. The state
  carried across the query loop was the cost, not the texture or the mask. The two-query form (i7) costs nothing with
  glass off (7.19 / 7.12 against h6's 7.13); with glass on, the second query's traversal of Kabuki's 25,781 panes
  costs 1.4 ms as a closest hit (i7) and 1.1 ms as a first hit (i8: 8.22 against 7.11 / 7.19), about 2.3 ms of the
  frame with DI and the bounces. Kabuki changes only at edges with it (1.8% of pixels over 8/255 at the street view),
  so it is **off by default**: on for the showcase and for maps where coloured glass matters.
- Lesson: an on/off toggle inside one build cannot see a cost the code pays in both states. Compare against the
  build before the change too.
- Refraction is not done (done since for thick glass: 11.12). The panes are thin and flat, so a ray through one comes out parallel and barely offset:
  refraction would show only on thick or curved glass, which these maps do not have.

### 11.11 The full-map pass on Kabuki (2026-12-15, build i9)

Seven views over the map: the street view (`1215 -2343 79 90`), the raised plaza view (`-1944 1731 440 315`), four
views on the plaza ring (`look/p240-views.txt`: east `2190 0 37 83`, north `224 2109 37 -169`, west `-1845 140 37 -89`,
south `-52 -1919 37 -4`) at `r_sceneClock 15`, and the street at 23; 1440p DLSS Quality, RTX 3080, idle GPU, glow on.
Three runs through the same shots: raster, `r_rtShade 1` with our denoiser, with RR
(`showcase2/kabuki_pass.py TAG DLL`; sheet `kpass_i9_sheet.jpg`, table `kpass_i9.txt`; columns raster, own, RR).

| view | raster | RT own | RT RR |
|---|---|---|---|
| street (first shot, after the load) | 6.1 | 20.1 | 21.2 |
| street at night (the same place, settled) | 6.1 | 17.1 | 21.6 |
| raised plaza | 6.3 | 20.6 | 19.8 |
| ring east / north / west / south | 4.4-5.6 | 16.0 / 16.0 / 16.6 / 16.1 | 19.5-20.6 |

GPU frame, ms. `rt shade` 7.0-7.7 ms in every view but the first, DI 2.0-2.4, RR 6.0-6.2.
- Image (single frames; flicker not measured here): no holes, black pixels or leaks in any view; the traced tiers add the street lamps' pools and the
  contact shading the raster lacks. Still raster's better: some wet roads' long reflection streaks (ring south).
  Kabuki reads the same at both clock values (the map's own night).
- Against the owner's target (about 60 fps at 1440p DLSS Quality, 16.7 ms): our denoiser meets it on the ring
  (60-63 fps) and misses on the raised view (49 fps); RR misses everywhere (46-51 fps; RR alone is 6 ms).
- `r_rtShade` stays 0 by default until the owner decides (it only matters with `r_rt 1`), and with it whether RR
  (`r_rtDlssRR`, default 1) stays the default denoiser under it. Decided 2026-12-16 (owner, "Rt and rr"): `r_rtShade` 1
  by default, RR its denoiser where it runs (11.12).

### 11.12 RT defaults and refraction through thick glass (2026-12-16, build j2)

**Defaults (owner, "Rt and rr, refraction yes").** `r_rtShade` now defaults to 1: with `r_rt 1` a render scene gets the
full-resolution shading, and Ray Reconstruction (`r_rtDlssRR`, already 1) is its denoiser wherever RR runs: DLSS on
(`r_renderScale 6`) and NGX's RR available. Without DLSS, or where RR cannot be made (no `nvngx_dlssd.dll`, not NVIDIA,
an old driver: `vk_dlss_start` falls back to Super Resolution), the pass uses our own denoiser. `r_rt 0` is unchanged:
nothing in `r_rtShade` runs without the RT device (`rt.deviceOn`). An archived `r_rtShade 0` in a config still wins.
On a BSP map (no render scene) `r_rt 1` keeps the half-size passes; RR is now made with its HDR flag there (the flag
follows `r_rtShade` at creation) and fed those passes' display-encoded frame, as before. Checked on mp/ffa3 (`r_rt 1`,
`r_renderScale 6`, 1280x720 to 1080p, one shot each): i9 (LDR RR) and j2 (HDR-flagged RR) mean 102.79 both, mean
difference 0.13/255, no pixel over 8/255; GPU 4.19 / 4.05 ms (`showcase2/ffa3_rr_i9_j2.jpg`).

**Refraction (`r_rtRefract`, default 1, read when a map loads).** A render scene's blend part that is a closed surface
(every edge, matched by position, shared by exactly two triangles) at least 4 units across its smallest extent is
*thick glass* (`RT_ThickGlass`, vk_rt.cpp): a sphere, a lens, a block, not a pane. It gets a BLAS of its own
(`2 numMeshes + m`), placed last in the TLAS with mask `RT_MASK_REFRACT` (and `RT_MASK_GLASS` too under `r_rtGlass`,
so shadow rays take its colour as through a pane); `RT_GEOM_THICK`; the frame constants' `changeHead.w` says the map has
some. Thick glass is found by its own query (`rtGlassHit`, rt_trace.glsl: opaque, its mask alone, after the usual
query; nothing carried across the traversal, the 11.10 lesson). `rtGlassEvent` (rt_path.glsl): n 1.5, Schlick's
Fresnel (F0 0.04), refraction in, a run to the far side (total internal reflection reflects it back, up to 6 times),
refraction out; leaving, the light takes the body's colour (its texture's mean by its opacity times its tint, as
`rtTransmit`'s pane). Enter or leave is told by the authored (outward) normal, not the winding.
- **The eye's rays** (`rt_shade.comp`, with RR too): glass is blended, so the raster's depth holds what is behind it. A
  query from the eye up to that surface finds the glass; the ray is followed through (always the refracted way, the
  throughput times both surfaces' transmission and the colour), up to 2 bodies, and the surface the bent ray reaches
  takes the pixel, as a mirror's does under primary surface replacement (11.1): its light, its albedos (and RR's
  guides) tinted, its distance along the bent ray as its depth; the DI passes skip it (its lights sampled in the pass).
  Bent into the sky: the sky and ground's light. The raster still draws the glass's surface (its reflection, its alpha)
  over the traced light, as for panes.
- **Paths** (bounces, the radiance cache's training, the reference): thick glass before a hit is a stochastic Fresnel
  event (reflect or go through), not counted as a bounce (up to 4 a path); an emitter seen through it keeps the MIS
  weight of the straight direction. **The reference** (`rt_reference.comp`) follows its eye ray through thick glass the
  same way, reflections included: the yardstick draws the glass itself.
- **Not modelled**: caustics (shadow rays go straight through, tinted only under `r_rtGlass`; the sphere casts no
  focused spot), dispersion, absorption by thickness, rough glass, thin panes (still unbent: a flat pane only shifts
  what is behind it), motion vectors through glass (the history reprojects the glass's pixels by the raster's surface
  behind it: smears inside a moving lens are possible; checked from a still camera only).
- **Tint counted twice, lightly**: the trace multiplies in the body's colour and both surfaces' transmission, and the
  raster then blends the glass's own surface over it by its alpha (about 0.1 for the showcase's clear glass).

**The cost trap, again.** Build j1 had the glass code in the one shade pipeline behind the uniform flag. On Kabuki,
which has no thick glass (no placements logged), RR at 1440p DLSS Quality, street view, alternated with i9 (calm
pairs): `rt shade` 9.16-9.49 ms against 7.37-7.51, about 1.8 ms for code never run (occupancy). j2 compiles
`rt_shade.comp` twice (`rt_shade_refract_comp_spv` with `RT_REFRACT`) and binds the refracting one only where the map
has thick glass. j2 against i9, three alternated pairs, idle GPU apart from another project's Blender render (which
made pairs 1-5 noisy: 21-58 ms; reports `kab-rr-*`): **GPU frame 20.59 / 20.66 / 20.85 ms against i9's 20.58 / 20.77 /
20.84, `rt shade` 7.20-7.29 against 7.24-7.40, RR 5.92-5.97 against 5.91-5.94: no cost** where there is no thick glass.

**Showcase.** Glass bay: a clear sphere (radius 32, `glass_lens`) before the clear pane and a clear block turned 30
degrees (`glass_block`) at the pool's edge, material `nbay_glass_thick` (alpha about 0.1; render only, so only the
scene pack changed: `scene-8`, glTF `src-5`); camera `glass_lens` `334 430 24 90`. Sheet `showcase2/ex_lens.jpg`
(`example.py lens`; captured on j1, whose shade pass is byte for byte j2's refracting variant, 127,484 bytes): the
matte sphere, the green box and the wall upside down in the sphere, the pool offset through the block, in both RT
tiers as in the reference; the raster shows the glass as a faint ghost with nothing bent.

| tier (display, against the reference) | brightness | rel RMSE | flicker |
|---|---|---|---|
| raster | 1.007 | 0.334 | |
| RT own | 0.965 | 0.123 | 0.004 |
| RT RR (DLAA) | 0.921 | 0.164 | 0.005 |

Our filtered mean in linear light: brightness 0.997, rel MAE 0.034 (`ex_lens_linear.jpg`: reference, mean, error). The
error left is where only the raster draws: the clear and red panes and the water (the reference draws none of them,
as in 11.9), and the glass bodies' surfaces (the trace's light there lacks the surface's reflection, which the raster
adds; the reference has it). The frames line up (phase correlation 0, 0 for own and RR against the reference). From
`334 480 24 90` (`ex_lens2.jpg`, nearer, the clear pane over more of the view): own 0.939 / 0.170, RR 0.851 / 0.247,
raster 0.945 / 0.369; linear 0.981 / 0.056. Shade pass at the lens view 7.9 ms (the refracting variant, 1080p,
`lens-j2-look`, the j2 build: refraction as in j1).

### 11.13 Fair raster, the glass gap, Kabuki normal maps (2026-12-16, builds k1-k4)

**Best raster for the showcase.** Every earlier `rt_showcase` BSP was built `--no-render` (q3map2: "0 luxels
illuminated"), so the raster column was the render scene's flat ambient. `gltf2map.py` gained what a fair bake needs:
`--gltf-emissive-light K` (glTF emissive x strength becomes q3map2 surface light 150 K strength,
`q3map_lightSubdivide 32`), factor-only materials as 4x4 images (+ ORM sidecar), material extras `lp_mirror`
(an idTech3 portal mirror, reflectance 0.95) and `lp_vertexlit`. `rt_showcase.py` has one material per mirror plane
(`-meta` merges same-material faces across planes), `misc_portal_surface` entities, and a single-mirror room
(`mirror1`, camera `1824 520 24 90`). Packs `bsp-10` (render, `--light full`, 4 bounces, ~350 s) and `bsp-11`
(collision). Render scenes skip portal views (`R_SceneAddView`), so mirrors exist only on the BSP path; idTech3 draws
one mirror view a frame and no mirror in a mirror.
- The old brush Cornell box (`xenjk_showcase`) bakes as well as RT traces: raster 0.97 / 0.13 against the reference,
  RT+RR 1.00 / 0.01. The showcase's glTF rooms bake mottled and dark (misc_model meshes light far worse than
  brushes): a converter limit, not baking's.
- Single mirror: a tie on the reflection. Facing mirrors, refraction, a light added at run time: RT wins.

**Glass and Ray Reconstruction.** k1: the eye's path through thick glass no longer multiplies the body's tint (the
raster overlay adds it: 11.12's "counted twice"); `r_rtDlssRRTransparency` feeds NGX's colour before/after
transparency (SDK: research only). k3: the reference treats thin panes as physical thin dielectrics (Fresnel
reflection, else the pane's colour by its opacity, up to 3 panes). The RR gap at the lens (0.93 brightness) was
mostly the capture's settle time: shot 0.4 s after the settings 0.932 / 0.124, after 3 s 0.995 / 0.099
(`lens-settle-k4`); toggling the transparency input made no difference in either order (`lens-rrtr-k3`, `-k3b`), so
k4 defaults it to 0. Left: the sphere 0.86, the clear pane 0.91, the red pane 0.66 of the reference's brightness.
Captures of RR should wait about 3 s before the burst (`example2.py` does).

**Normal maps in the trace (`r_rtNormalMaps`, default 1, read when a map loads).** The scene's normal map (slot from
`xscnMeshRt.matNormal`, packed in `g.orm >> 16`) bends the hit normal with the vertex tangent before `rtWet`: at the
primary hit in `rt_shade.comp` (`RT_HIT_NORMALMAP`, `rtHitNM`), at every hit in the reference. Kabuki: 4,333 scene
meshes with normal maps. Cost, alternated against j2 at 1440p DLSS Quality, 5 views: none measurable (GPU frame
23.7 / 25.8 ms against 26.6 / 24.0; another session's GPU load moved even RR by 0.7 ms). Effect: under 1.2% of
on/off differs no more than two identical runs do (street slightly above). The RT wet road still looks smoother
than the raster's; not resolved. The raster with `r_sceneFog 0` keeps its glints, so its haze in missed reflections
(`reflectedLight()`) is not the cause; a likely one, unverified, is the raster wet ground's ripple normals, which
`rtWet` lacks. Still open at the lens after settling: RR 0.86 on the sphere and 0.91 on the clear pane where our
denoiser is about 0.99 (RR-specific); what needs more than 0.4 s to settle is not identified. Sheets and numbers: `.codex-research/rt-check/showcase_final2/` (local).

### 11.14 Kabuki's streak and blotch, the wet road's detail layer, traced water (2026-12-16, builds k5-k13)

**The plaza streak is not the player.** In `rt_check` runs the player is a spectator (god/notarget run before a
team is joined: "You must be alive"), so no body is in any Kabuki shot. With `r_rtSceneLights 0` the streak goes; it
is the shadow of the N-O-RAMA sign pylon from a scene light behind it, a light that has the shadow bit, so the trace
is right to cast it. The raster draws it too (inside/outside 0.74 in linear luminance), filled by its flat ambient
and unshadowed fill lights; RT+RR 0.11, our denoiser 0.18. `r_rtSceneShadows 0` (unshadowed lights cast no shadow
rays, the raster's rule) does not remove it and lights a cyan patch beside it; `r_rtSceneShadowGap 2` changes nothing.
Defaults stay 1 and 9.375 (the cvars are new: see below). What is left is fill: 11.13's "RT darker between lights".

**The pawn shop's green blotch** was a scene light's highlight on the wall: it is in `r_rtReference` too, goes with
`r_rtSceneLights 0`, grows with `r_rtNormalMaps 0`, and neither shadow cvar touches it. scene.frag widens a scene
light's GGX lobe by `r_sceneLightSize` over twice its distance (`brdf`'s `spread`, Karis 2013); the trace used a
point. k6: `rtBrdfSpread` (rt_bsdf.glsl) with `rtLightSpread` (rt_restir.glsl; `rf.haze[10].w` = `r_sceneLightSize`)
at the ReSTIR DI sample and the path's light sample. The wall now matches the raster (`kblot-k6`, `kfix-sheets/k6.jpg`).

**The wet road's grain and glints** come from CP2077's multilayered detail layer (`maps/cp_kabuki.xdet` version 1,
2,755 materials), which scene.frag applies and the trace did not (raster with `r_sceneDetail 0` looks like RT; decals
off keeps them; `r_rtAccum 1` is as smooth, so not the denoiser). k5: `vk_rt_scene_detail` patches the opaque scene
geometries (`RT_GEOM_DETAIL`, slot and tile in `pad[0]`, normal strength and roughness range in `pad[1]`, colour
strength in `material`'s high half; 3,742 geometries, 115 more textures); `rtHitAt` tiles the layer, scales albedo
and roughness by its share (ORM red x `r_sceneDetail`) and adds its slope to the normal. Cvar `r_rtDetail` (1, read at
map load). k5 alone barely showed (ringS, detail 0 against 1: mean difference under 1/255 with RR and with
`r_rtAccum`): its level came from the ray cone's long side, which at a street's grazing angle blurred the layer to its
flat mean; forcing level 0 made it match the raster. k10 takes the footprint's short side (as an anisotropic filter
picks its level) and k11 subtracts 1.5 levels (DLSS's texture bias, NVIDIA's guide: log2 render/output width less 1).
Now the RT road has the raster's broken glints (`.codex-research/rt-check/waterfall/07_kabuki_wet_road_crop.jpg`).
Cost at 1440p DLSS Quality, ringS: rt shade 7.22 ms (k11) against 6.94 (k4), GPU frame 20.1 against 20.0.
New: `r_rtSceneShadows` (1: unshadowed lights' rays halfway, as before; 0 none; 2 full length) and
`r_rtSceneShadowGap` (9.375 units short of a shadowing light).

**Traced water reflection (`r_rtWaterReflect`, default 1; needs `r_rtShade`, `r_rtShadeEarly`, `r_rtReflect`).** Water
is raster-drawn and its reflection was scene_ssr.comp's look-up of the screen (no off-screen hits, no characters but
the raster's character mirror). Now, after the scene's reflection pass in the capture (`vk_rt_water_pass`, bindings
written by the early passes: `vk_scene_rt_water`), `rt_reflect.comp`'s water mode traces every water-band texel along
the flat water's mirror direction and shades the hit (`shadeHit`: sun, one light, the bounce cache; characters
included); a miss writes share 0 so scene.frag shows its own sky (k7: keeping the screen pass's march smeared a red
bridge over open water). The raster character mirror (`R_RenderWaterMirror`, `charMirror`) stands down while it is
on. k8: a hit with no cache entry (an underside the eye never saw) takes half the sky and ground ambient instead of
black. k9 (hardening): the texel's direction from its place on the screen (the reflection images and the trace's
size are not assumed equal) and NaN guards. k12: a character hit takes the whole ambient (characters are rastered,
so never in the cache, and stand in the open). k13: no history of its own; reprojecting into last frame's image
read the screen pass's values where there had been no water and, with the camera moving, scattered rainbow specks
(RR settles the per-frame noise). Cost: scene ssr 0.15 -> 0.31 ms at 1080p (`wf2-wr0`/`wr1`), 0.19-0.26 ms at 1440p
DLSS Quality. Proof that the reflected figure is the traced character: `r_rtCharacters 0` removes it
(`waterfall/05_reflection_crop.jpg`).

**The waterfall garden** (`tools/levelport/rt_waterfall.py`; live packs `.codex-research/levelport/rt_waterfall/bsp-c5`
collision, `bsp-r6` baked render BSP, `scene-6` render scene): a pond, a red taiko-bashi bridge, a waterfall
(an opaque pale sheet the trace sees, and a scrolling blend sheet over it through a `.xw3b` flow record, kind 3),
stepping stones, rocks, maples and pines (alpha-tested cards), five stone lanterns (emissive windows and a warm
unshadowed light), dusk (`time day`; sun yaw 240, elevation 14: from the south-south-west; at 215 the side of Tifa her
reflection shows was in shade). One spawn: Tifa (`models/players/tifa`, the installed pack) on a stepping stone. The
reflection reads best from the side (`cg_thirdPersonAngle 90`): against the sunset sky; seen from the front it falls
on the reflection of the bridge's dark underside and does not read. Captures use `r_sceneWaterWind 0` (the material's
ripples remain). 1440p DLSS Quality GPU frame: raster 2.5-3.0 ms, RT+RR 10.8-13.4 ms (RR 6.1, rt shade 2.3-3.7),
baked BSP 1.8-2.3 ms. The baked column is q3map2 `-light full` (`gltf2map.py --light full`, emissive lights 20,
lightmap scale 0.5) with the yavin sky; it has no water reflection and no dusk sky colours, so it is the BSP path's
best on this content, not a like-for-like with the render scene. Stills, the reflection crop and a 7 s orbit:
`.codex-research/rt-check/waterfall/` (local). Left: her reflection is dark (dusk: one light sample and ambient on her
reflected side), and `give all; weapon 2` shows a pistol in her hand (melee is weapon 2 in bg_weapons.h; not chased).

Gotcha: `rt_check.py` with 8 `--set` loses `+devmap`/`+exec` (the 32 command-line commands) and looks exactly like a
GPU hang at start (the world view renders at 100% GPU, no shot ever runs); keep it to 7.

### 11.15 4x MSAA with `r_rtShade`, the waterfall garden v2 (2026-12-16, builds m1-m3)

**What works.** `r_ext_multisample 4` with `r_rt 1`, `r_rtShade 1` (own denoiser, native resolution, no DLSS) now
shades: the traced light is still one value per pixel, and scene.frag takes it per sample only where the sample is
the surface the trace shaded. rt_shade_composite.comp's early-mode alpha is now `2 + viewZ` (was 2), and under MSAA
(`fr.fx2.w > 1.5`) scene.frag compares its fragment's view depth (`dot(vPos - eye, fogFwd)`) with the texel's,
tolerance `1 + 0.004 z + 2 fwidth(z)`; on a mismatch it searches the 8 neighbours for the best match and otherwise
falls back to its own raster shading (alpha 0). Edge samples (hair strands, rails against sky) are lit by the right
surface, so the resolve is as smooth as the raster's 4x MSAA. Non-MSAA keeps `t.a > 1.5` unchanged; `r_rt 0` is
untouched. **MSAA with Ray Reconstruction is not possible by design**: `vk_init.cpp` turns MSAA off whenever DLSS
runs (DLSS takes one sample per pixel). The RR alternative is DLAA (RR at native: `r_renderScale 6` at 2560x1440).

**Hair** (`waterfall2/03_hair_crop.jpg`, 2x nearest): RT + 4x MSAA strands match raster 4x MSAA; RT + RR (DLSS Q)
and DLAA smear thin strands into blobs; RT with no AA stair-steps.

**Cost** at 2560x1440, hero shot (contaminated: another process held 76-98 % of the GPU's SMs, so read the ratios):
raster 4x MSAA 3.7 ms; RT + 4x MSAA 25.2 (rt shade 14.1, di 3.5, filter 2.6); RT no AA 25.9 (MSAA itself about free);
RT + RR DLSS Quality 17.7 (rt shade 7.3, RR 6.2); RT + DLAA 35.2 (RR 13.0).

**Bugs fixed on the way** (all show at native resolution with our denoiser, where they were hidden by RR):
- A lit saber's light went NaN and spread black blocks through the temporal history: `rt_shade.comp` zeroes
  non-finite D/S; `rt_shade_temporal.comp` resets a non-finite history; `rt_di.glsl` (`diFinite`) stores a
  non-finite reservoir as empty; `rtCacheAdd` drops non-finite samples.
- Radiance cache sums wrapped at `RT_CACHE_FIX 256` (32-bit), giving cells of random colour (magenta, teal) that paths
  spread: r_rtShade's sums now use `RT_SHADE_CACHE_FIX 32` with stochastic rounding and a per-channel clamp of 64
  (`rt_cache_resolve.comp` divides by 32 n; r_rtGI keeps 256).

**Open: the radiance cache at native resolution.** Even with m3, `r_rtShadeCache 1` under 4x MSAA leaves black
specks and red/magenta blotches that sit on world spots (the bridge's side, Tifa's rock) and grow over an orbit
(`waterfall2/06_orbit_rt_msaa_BAD_cache_on_m3.mp4`, `wf2f-m3-orbit-psr0`); the hero still shows specks from load.
`r_rtShadeCache 0` from load is clean (`wf2f-m3-orbit-cache0`) at the same cost here (rt shade 14.0 against 13.9 ms).
DLAA shows a few white blobs on water too, DLSS Q none, so it scales with the samples a cell takes a frame; the
mechanism is not found yet (sums cannot wrap at these counts on paper; suspects: heavy-tailed `ΔL / vThr` samples from
a near-zero channel of throughput (guard 1e-3) rescaled by the luminance clamp, which shifts the cell's chroma).
An earlier conclusion that PSR (`r_rtShadePSR`) caused it was wrong: the debug run toggled cvars mid-run, and each
toggle reset accumulation. Until fixed, use `r_rtShadeCache 0` with MSAA. (Fixed in 11.16.)
Other open items: `r_rtShadeEarly 0` without DLSS is dark and blocky; Tifa's saber blade draws detached from the
hilt, and the saber's light is very bright in raster too.

**Scene v2** (`tools/levelport/rt_waterfall.py`, untracked; build `.codex-research/levelport/rt_waterfall/scene-9`,
`bsp-c9`): procedural mossy rocks with normal maps (moss tops, cracks, lichen, wet base), grass with alpha tufts,
~90 irises at the pond edge, ~60 lily pads, ~40 floating leaves kept off her reflection, 4 more trees, an unshadowed
hero lantern (`HERO_LANTERN`, power 60) on her water side, water ripple 0.012. Env: `WF_TIFA_TOP`, `WF_RIPPLE`,
`WF_SKIP` (debug). Captures: Tifa unarmed via `give weaponnum 2; wait 50; weapprev` (melee); `rt_check.py --cfg
"cvar value"` writes autoexec.cfg (more than 7 `--set` lost the `+devmap`).

Deliverables in `.codex-research/rt-check/waterfall2/`: `01_hero`, `02_side`, `05_wide` (raster 4x MSAA | RT + 4x
MSAA cache off | RT + RR), `03_hair_crop`, `04_edge_crop`, `06_orbit_rt_msaa.mp4` (cache off), `dll/m3.dll`.

### 11.16 Tifa's reflection in the pond, the radiance cache's specks (2026-12-16, build n4)

**Why her reflection did not read (v2, `waterfall2/01_hero`).** Not the trace: (1) the camera stood high and looked
down at her on a domed stone widest under the water, so the stone hid her legs' mirror image and the rest fell on
steep water; (2) the pond used gltf2scene's default water record (normal strength 0.8 over 4 m tiles), which with
`r_sceneWaterWaves` is open water's swell: big wobbles that tore the figure apart; (3) the water's reflection is
about 3 % of what it mirrors at these angles, raster and RT alike (linear luminance, mirrored column profiles in the
n4 hero at reflect 2.5: her white top 0.40 against its image 0.02-0.037, the bridge's face 0.43-0.63 against
0.03-0.04, the same ratio, about 7 % / 2.5), so a dark-clad figure vanished while the saturated red bridge showed.
A debug pass (`WF_DEBUG` variants of rt_reflect.comp, removed) confirmed the reflected character hit is shaded as
designed: the sun's N.L positive and unshadowed on her lit side, the frame constants right (sun w 1, colour 3.1,
sky 0.21); in v2 the hero lantern at (-118, -52) stood between her and the low sun and did shadow her lit side.

**Changes (scene 13, `tools/levelport/rt_waterfall.py`; gltf2scene.py):** her stone a low flat slab (top 2.5 units
over the water, radius 15, steep sides; `WF_TIFA_TOP`, `WF_TIFA_R`); a calm pond through a new `lp_water.xwat`
override (gltf2scene.py `WATER_XWAT_NAMES`: normal 0.06, tile 1.5 m, speed 0.03, visibility 0.8; `WF_WATER_N`,
`WF_WATER_TILE`); the hero lantern moved east of her (45, 15), out of the sun's line; the env sets
`r_sceneWaterReflect 2.5` (a look choice for a still dark pond; applies to raster too). Captures from a low camera
(`cg_thirdPersonVertOffset -36`, range 135, pitch 9). rt_reflect.comp also drops a non-finite light sample instead of
blacking out the hit (hardening; it was not the cause). Raster 4x MSAA shows no character in the water in these shots (not chased: `r_sceneWaterChars`, the raster
character mirror, should draw her); RT shows her whole figure.

**Radiance cache specks under MSAA: fixed.** `rt_cache_resolve.comp` blended a frame's mean in by `n / min(old + n,
256)`: once a cell took more than 256 samples in a frame (native resolution, a cell wide on screen) the weight passed
1, the mix overshot, the cell rang and the paths spread it (black specks, red and magenta blotches growing over an
orbit; DLSS Quality's fewer pixels stayed under the threshold, DLAA's did not). Now `n / (min(old, 256) + n)`.
A/B on the v2 scene and the same orbit from map load: m3 frame 159 blotched, n4 clean (`waterfall3/07_cache_fix_ab.jpg`).
Open: with the cache on, faint cell-sized grey squares remain in the waterfall's mirror image (`04_reflection_crop`;
gone with `r_rtShadeCache 0`); gating rt_reflect.comp's cache read on confidence and on rtCacheable did not remove
them (builds n5, n6, reverted), so they come from elsewhere (the pond bed's or the water's own traced light are next).

**Hair under RR (feasibility only).** DLSS takes one sample a pixel; drawing the hair cards after the upscale would
need: hair left out of RR's colour and guides; an output-resolution pass after `vk_dlss_evaluate` (vk_frame.cpp) with
its own depth (the character drawn again at output resolution, the world's from the upscaled depth) and its own 4x
target with alpha to coverage, resolved and composited in RR's output space; the hair lit by the raster character
light (not traced). Estimated 4-8 h of implementation and checks. Not started.

Deliverables `.codex-research/rt-check/waterfall3/`: `01_hero`, `02_side`, `05_wide` (raster 4x MSAA | RT + 4x MSAA,
cache on | RT + RR), `04_reflection_crop` (no hair crop: at this scene's low camera the old hair framing sat in the
bridge; waterfall2's stands), `06_orbit_rt_msaa_cache_on.mp4`, `07_cache_fix_ab`,
`dll/n4.dll`. Packs: `.codex-research/levelport/rt_waterfall/scene-13`, `bsp-c13`.
Cost at 2560x1440, hero (GPU shared with other work; read the ratios): raster 4x MSAA 3.2-7.7 ms, RT + 4x MSAA
25-33 ms, RT + RR DLSS Quality 16.5-17.7 ms.

### 11.17 The waterfall garden's art pass (2026-12-16, scene 20, build n4 unchanged)

Content only: no shader, renderer or converter change (`r_rt 0` is the same renderer; n4.dll). Generator
`tools/levelport/rt_waterfall.py` (v3) with a new kit `tools/levelport/rt_waterfall_art.py`; everything procedural
(credits: `.codex-research/levelport/rt_waterfall/scene-20/CREDITS.md`; nothing downloaded). v2's script is kept at
`src-13/rt_waterfall_v2_scene13.py`.

- **Materials:** 36 in the scene: 34 generated, of which 20 are full PBR sets (albedo + normal from height + ORM
  roughness/metal through gltf2scene's metallicRoughnessTexture path, factors 1) and 14 are albedo-only cutout or
  blend cards (leaves, needles, fern, grass, iris, lily, flower, floating leaf, fall sheets, foam, mist, the lanterns'
  shoji glow); plus the water and the cliff-top stream (a dark glossy flat material, not a second water plane).
  Swept members share one UV convention (main faces v 0-0.8, chamfers 0.82-0.98) so lacquer, planks and cut granite
  wear at their edges; rock bodies use zone UVs (v from the height over the water and how much a vertex faces up:
  moss on top, dry stone, an algae line, a wet base) and a separate planar-UV moss cap; flat stone tops are their own
  planar-UV primitive (zone UVs drew stump rings). `WF_TEXCACHE` keeps generated sets between runs. `WF_ASSETS`
  swaps in a scanned set per material (used in 11.18), and suits only plainly tiling materials (moss, ground, pebbles, bed,
  cliff, bark, stone tops): lacquer, planks, banded granite and the rock and stepping-stone zone sets depend on the
  custom v layout.
- **Bridge:** a circular arc, span 880, rise 120 (was a flat parabola, rise 90); 78 deck planks; fascia girders with a
  curb, inner beams, 11 cross beams with iron end caps; four piers (chamfered posts on granite footings, iron bands at
  the waterline, tie and cap beams); 12-bay railings (posts, three rails, struts, iron sleeves); bronze giboshi on the
  end posts and the crest; battered granite abutments, coping and landing slabs. Collision: one convex piece per arc
  segment for the deck and each rail (scene 19 swept the whole arc as one concave mesh at y 0: gltf2map hulled it,
  3 hull brushes, into a solid dome over the pond that held Tifa's stone and pushed the third-person camera; scene 20:
  102 brushes, no hulls).
- **Ground and water:** one terrain heightfield (banks, a wet pebble shore band, the pond bed) with an organic
  superellipse shoreline (`pond_d`), hills at the edges; the water plane as in 11.16 (calm xwat, reflect 2.5). Cliff:
  displaced layered face (ledges, buttresses, talus, a recessed water-worn notch), wings curving forward, sunk slabs,
  a mossy top with a stream channel. Waterfall: opaque traced strands with gaps, two scrolled blend sheets at
  different speeds (flow records `wf_fall`, `wf_fall2`), three foam rings, nine mist cards (`wf_mist` drifts up).
- **Dressing:** rock groups on the shore and banks, garden stepping-stone paths, five kasuga lanterns (hexagonal,
  shoji paper glow, curled roof corners) and a yukimi on the east shore, Japanese maples (two palettes) and black
  pines from branching tubes and leaf cards, a far ring of pines, ferns, grass, irises, lily pads and flowers, floating
  leaves, 12 koi. Tifa's stone, the hero lantern, the spawn and the clear reflection zone are as in 11.16. Env:
  ambient 0.17, fog 0.0007, exposure 1.35.
- **Cost (2560x1440, final scene 20, GPU shared with other work, one sample a state):** raster 4x MSAA 4.1-5.0 ms;
  RT + 4x MSAA 37.0-44.0 ms (rt shade 23.4-29.6); RT + RR Quality 20.8-23.3 ms (rt shade 10.0-12.0, RR 6.0). Against
  scene 13 that is about +35-45 % for RT + MSAA (scene 13 hero 26.6 ms in the same session as a v3 hero of 37.7) and
  RR 21-23 against 16.5-17.7. The alpha-tested cards are the cost: v3 with no trees and no ground cover measured 22.0
  ms (rt shade 11.1), with no ground cover 30.7 (19.6). The trim that followed (pine pads 9 -> 5 cards, maple tips
  5 -> 3, far pines 44 -> 26, fewer grass tufts and irises) did not show clearly in the shared-GPU readings. The lever
  for cost: fewer or smaller leaf and grass cards.
- **Known:** the player collision is the old boxes elsewhere (the organic bank inside the pond's rectangle is water
  to a player); the cliff and rocks still read soft at a distance (procedural textures; scanned CC0 sets would help
  most there); the cliff texture repeats on its wide flat stretches; the far pines read as tiers; raster still shows
  little of Tifa in the water (11.16), RT her whole figure.

Deliverables `.codex-research/rt-check/waterfall4/`: `01_hero`, `02_wide`, `03_bridge`, `04_rocks` (raster 4x MSAA |
RT + 4x MSAA | RT + RR), `05_reflection_crop` (her stone and reflection in all three), `rt_msaa_*_2560.jpg`
(full-resolution RT + 4x MSAA), `06_orbit_rt_msaa.mp4` (160 frames, 30 fps); capture, rebuild and compose scripts in
`waterfall4/work/`. Packs: `.codex-research/levelport/rt_waterfall/scene-20`, `bsp-c20` (texture cache
`texcache-v3`). Runs: `rt-check/wf4-j-*` (final), earlier looks `wf4-a..i`, calibration `wf4-cal-*`.
Superseded builds 14-19, the runs' pack copies and the orbits' raw frames were moved (by hand, in research_shed.py's
manifest format) to `.codex-trash/20261216-145744-wf4-superseded` (4.9 GiB with 11.18's; restore: `python tools/research_shed.py
--restore 20261216-145744-wf4-superseded`); the runs' renderer copies on C: to
`$XENJK_RT_DLLDIR/.trash-20261216-wf4` (3.1 GiB, MANIFEST.tsv with the original paths).

### 11.18 CC0 scans on the cliff, rocks, shore and bark (2026-12-16, scene 21)

Owner's yes to CC0 downloads (2026-12-16). Eight Poly Haven sets (CC0 1.0, 2k JPG diffuse, OpenGL normal, roughness;
79 MB, md5-checked) in `.codex-research/levelport/rt_waterfall/cc0/polyhaven/` (`credits.tsv`: file URLs; credits
table: `scene-21/CREDITS.md`, also `cc0/CREDITS.md`). `tools/levelport/rt_waterfall_scans.py` turns them into the
`WF_ASSETS` folder `cc0/assets-1024`: plainly tiling materials take a scan toned (cliff: Rock Face 03 desaturated, the
fall's wet face darkened; shore: Ganges River Pebbles wet-darkened; bed: River Small Rocks; bark: Trident Maple Bark,
Pine Bark; flat stone tops: Rock Boulder Dry); the rock and stepping-stone bodies keep the generator's zones, with the
scan as the stone and the generated moss, algae line and wet band laid over it (`rock_zones`/`step_zones` now return
their masks). Scale: `WF_CLIFF_UV 192` (was 384 units a repeat), `WF_ROCK_TILE 120` (was 220). Lacquer, planks, iron,
brass, granite, lantern stone, moss and ground stay generated (no pure moss scan on Poly Haven).

Result: the cliff, the boulders, the shore and the stepping stones read as real stone (`waterfall5/07`, `08`);
geometry and cost unchanged within the shared GPU's noise: raster 4x MSAA 4.7-5.9 ms, RT + 4x MSAA 34.2-41.6 ms
(rt shade 22.1-27.9), RT + RR Quality 21.2-23.7 ms (RR 6.1). Rebuild: see `scene-21/CREDITS.md`.

Deliverables `.codex-research/rt-check/waterfall5/`: `01_hero`, `02_wide`, `03_bridge`, `04_rocks` (raster 4x MSAA |
RT + 4x MSAA | RT + RR), `rt_msaa_*_2560.jpg`, `06_orbit_rt_msaa.mp4`, `07_procedural_vs_scans_rt_msaa` (scene 20 |
21), `08_rocks_crop_procedural_vs_scans`. Packs: `scene-21`, `bsp-c21`. Runs `rt-check/wf4-k-*`. Scene 20 (procedural
only) and the runs' bulk went to the trash stamps named in 11.17 (appended).

### 11.19 The dynamic-light showcase: a night walk with a lit saber (2026-12-17, scene 22, build o1)

Owner's ask: more dynamic light, "a little candle floating or have lightsaber on and her walk across the bridge".

- **Night scene** (`WF_NIGHT=1` in `tools/levelport/rt_waterfall.py`; packs `scene-22`, `bsp-c22`): `XENV_NIGHT`, a cool
  moon high in the north-east, little ambient, deep blue sky; the stone lanterns at 0.35 power (`WF_LAMP`); nine
  toro nagashi afloat (`TORO`: paper walls open at the top on a wooden raft, the shoji glow material, written to
  `src-22/candles.txt` for the renderer's flames); no collision on the railings (`WF_RAILCLIP`, default 0 at night) so
  the third-person camera over the water is not pulled in through them. Run-time look (in `walk.sh`): `r_sceneSun
  0.55`, `r_sceneExposure 1.9`, `r_sceneAmbient 0.03 0.04 0.075`, `cg_fov 70`.
- **Renderer fixtures** (`tr_scene.cpp`, build o1; test fixtures, both tiers see them): `r_rtTestCandles "x y z ..."`
  (up to 16 flame lights, `r_rtTestCandleLight "radius r g b"`, radius flicker `r_rtTestCandleFlicker` kept under
  `RT_SameLight`'s 15 % so the change tracking of 11.8 does not re-arm every frame) and `r_rtTestFireflies "x y z sx sy
  sz count"` (up to 12 wandering, pulsing green-yellow lights with an additive sprite, `wf6/firefly`). Frame-counted,
  so a capture repeats. Also fixed: `R_AddTestSaber` ran outside its `if` (no braces) in `RE_RenderScene`.
- **The walk**: Tifa spawns at the bridge's west landing, the saber ignites at frame 40 (`sv_saberswitch`), she walks
  (`cl_run 0`, about 55 units a second) across to the east end; `fixedtime 20` locks every mode to the same game
  frames (set before the spawn, so the pre-roll matches too: the first render set it only at the walk's start and its
  modes drifted by an animation phase; the split's seam was checked to line up); the camera is keyed per frame (`waterfall6/work/gen_walk.py`, Catmull-Rom over cg_thirdPerson cvars,
  chained cfgs in a pack). rd-vulkan takes a screenshot at the end of the next frame, so one lands every second frame:
  the game renders at 50 a second and the videos run at 25 (21 s), which is real-time-plausible for RT + RR at
  1440p (about 23 ms) and flatters RT + 4x MSAA (about 34 ms) by a factor of about 1.5.
- **The saber's blade is attached** in this setup (private home, `color1 4`, default hilt): the 11.15 detached blade
  was not seen. Its light casts the posts' shadows across the deck, lights the rails and the underside, and is lit in
  the traced water's reflection; **the blade itself is not in the traced reflection** (its glow is a raster sprite,
  not in the TLAS), where raster's screen-space water shows a smeared blade. Hand-off: a segment-emitter or a thin
  emissive capsule for the blade in the trace.
- **Grain**: at night the one-bounce light off the lit red lacquer left red and blue specks on the cliff with our
  denoiser; `r_rtShadeFirefly 3` (default 8) removed most of them at no cost (`rt-check/wf6-speck/speck_sheet.jpg`:
  default, 3, cache off, one bounce). The traced pond mirror of the lit underside is still broken into specks under
  4x MSAA (clean under RR). Raster lights the water with the fireflies' and flames' dlights as big soft green and
  orange blobs; RT does not.
- **Moving-saber check**: three consecutive full-resolution frames mid-walk, RT + MSAA and RR: the light pool and the
  posts' shadows move with her frame to frame, no blue trail or lagging shadow seen.
- **The stone clip** (`gen_walk.py --keys stone`, `PLACE=""`): 10 s on her low stone under the bridge, the saber lit at
  frame 40, the camera arcing round her front low over the water: the toro nagashi and their traced mirror images,
  the lit underside mirrored in the pond. Look issues: at exposure 1.9 the saber blows the near boulders to white-cyan
  and the flames the underside to saturated orange (levers: `r_sceneDlightLevel`, the candle radius); the toro
  nagashi are static (the trace sees only static scene meshes, brush models and Ghoul2 characters), only their
  flames flicker.
- **Cost** at 2560x1440, RTX 3080, saber lit, idle GPU, one sample a shot (GPU ms): RT + 4x MSAA 31.6 (close-up),
  34.2 (walk's end), 38.4-39.3 (on her stone under the bridge; rt shade 17.2-23.3); RT + RR DLSS Quality 22.1 / 23.3
  / 25.0 (rt shade 10.3-12.7, RR 6.0-6.2); raster 4x MSAA 4.4 / 4.7 / 5.7.

Deliverables `.codex-research/rt-check/waterfall6/`: `01_walk_rt_msaa4.mp4`, `02_walk_rt_rr_dlssq.mp4`,
`03_walk_raster_msaa4.mp4` (2560x1440, 25 fps), `04_split_raster_vs_rt.mp4` (left half raster, right half RT + MSAA,
the same frame), `05_side_by_side_raster_vs_rt.mp4`; `13_stone_rt_msaa4.mp4`, `14_stone_rt_rr_dlssq.mp4`, `15_stone_side_by_side_raster_vs_rt.mp4` (10 s); stills `06`/`07` (on her stone: raster | RT + MSAA | RT + RR),
`08_hero_stone_rt_msaa_2560`, `09_hero_closeup_rt_msaa_2560`, `10_hero_deck_shadows_rt_msaa_2560`,
`11_closeup_raster_vs_rt`, `12_walk_contact_rt_msaa`; `dll/o1.dll`; scripts in `work/` (`walk.sh TAG MODE`,
`stills.sh`, `encode.sh`). Frame runs `rt-check/wf6-g-*` (walk) and `wf6-st-*` (stone; raw frames kept for re-encodes), stills `wf6-h-*`.
Preview runs, the first (unlocked) walk render `wf6-f-*`, `wf6-s-*` and the runs' renderer copies were moved to `.codex-trash/20261217-022914-wf6-previews` (4.3 GiB; `python tools/research_shed.py --restore
20261217-022914-wf6-previews`) and `$XENJK_RT_DLLDIR/.trash-20261217-022914-wf6-previews` (3.2 GiB), each with a MANIFEST.tsv.

### 11.20 Exposure, the blade in the traced pond, waterfall v4, drifting toro nagashi (2026-12-17, scene 23, build p4)

Owner's ask after 11.19: fix the blown-out saber and lanterns, show the blade in the traced reflection, clean the
speckled traced water, upgrade the waterfall ("looks very low quality compared to the rest") and make the toro
nagashi drift.

- **Exposure**: `r_sceneDlightLevel` does nothing in a render scene (`Scene_FrameLight()` is off); the lever is
  `r_sceneDlights` (dynamic-light strength, default 150). Swept 0.5 / 3 / 4 / 8 (`wf7-x*`, moved to the trash): 4 keeps
  the boulders by the saber stone-grey and the lit underside red rather than orange. Run-time look now: `r_sceneDlights
  4`, `r_rtTestCandleLight 44 0.9 0.45 0.15`, `r_sceneExposure 1.8` (was 1.9). Both tiers read the same cvar.
- **The blade in the traced reflection** (`rt_reflect.comp` `rtBladeGlow`): `vk_rt_take_lights` pushes the sabers first
  and the light buffer's head carries their count (`lightHead.y`; the scene-light upload rewrites every `color.w`, so
  that could not mark them). Each reflected ray adds, for each blade segment it passes before its hit (or the sky), a
  white core and a blade-coloured halo by its closest distance, never thinner than about a texel. Water texels and
  glossy (rough < 0.15) texels. On a miss the glow is stored premultiplied by its share: `reflectedLightAt` in
  scene.frag divides the summed rgb by the summed share, so the first version (stored divided by the share) came
  out squared as broad cyan patches along every hit/miss edge (`wf7-h2`, now in the trash below), fixed in p4 (`12_blade_in_pond_reflection`).
  Raster is unchanged (its screen-space water already shows a smeared blade).
- **Traced water grain**: the water mode's hit is shaded from 4 light picks averaged (main reflections keep 1), and the
  mirror image settles over frames: its history is found through the hit's virtual image under the plane (the hit
  mirrored, reprojected into last frame), accepted where that texel's depth is the water's, Karis-weighted (share
  0.3). The 11.19 specks under the lit underside are gone under 4x MSAA.
- **Waterfall v4** (`build_fall4` in `rt_waterfall.py`, `WF_FALL=4` default; textures `fall_flow`, `foam2`, `spray` in
  `rt_waterfall_art.py`, all procedural): a rounded lip and a parabolic fall; an opaque body of ropes
  (`wf_fall_core`) under two translucent flow sheets (`wf_fall`, `wf_fall2`; streaks, ropes, clumps, Worley blobs,
  ridged filaments, droplets, 512x2048); a splash skirt, three foam rings, 10 spray and 10 mist cards; the wet cliff
  glossier (`gloss` 0.45); two night uplights behind the plunge stones (`WF_FALL_LIGHT` 30, 9 m, shadowed). Per-vertex
  aeration and alpha go in vertex colours (`src/fallcol.npz`, matched onto the scene's vertices and written into the
  xw3b stream by `rt_waterfall.py --flow`): scene.frag darkens the clear streaks towards blue-grey where aeration is
  low and thins their alpha. The `-8` flow record (`vk_scene_w3.cpp`) gained a second layer (`p6 > 0`: tiling,
  speed, weight), mixed brighter-over in scene.frag so the two scroll rates break the repeat.
- **Drifting toro nagashi**: `maps/<map>.xdrf` (text, "xdrf 1", one line per instance: origin, wander, period, bob,
  spin, phase; matched by origin within 2 units) makes scene instances drift on a closed two-sine wander with a bob,
  slow spin and a small rock (`vk_scene_cp77.cpp`, `Scene_DriftFrame`: the instance matrices updated per frame by
  `vkCmdUpdateBuffer`; bounds, culling and the shadow-caster spheres grow by the reach). The trace leaves them out of
  the static placements and adds them per frame as dynamic TLAS instances (scene, glass and thick BLASes), and the
  test candles follow them (`R_SceneDriftPoint`, `tr_scene.cpp`), so the flame lights move with the lanterns in both
  tiers. Nine toro, one mesh (`16_toro_drift_before_after`).
- **Still wrong / open**: raster's lantern shadows use the static shadow maps, so a drifting toro's own shadow does
  not move in raster; DLSS RR gets no motion vectors for the drifting instances (no RR motion frames were inspected
  for it); the foam rings at the plunge pool read as a repeating cell tile up close; a sawtooth of dark triangles
  runs down the cliff edge beside the fall (both tiers, e.g. walk frame 300); the fall's texture softens in a
  telephoto view (512 texels across 190 units); `setviewpos` near the pond is unreliable for stills (she sinks or the
  camera ends under water), so the close-up raster/RT pair (`11`) is not the same moment. The blade's mirror image is
  only in frame in `12` (a low camera over the water): in the hero stills and the clips it falls below the frame.
- **Build p5** (after the renders): the same premultiplied store for the glossy (rough < 0.15) miss branch in
  `main()`: scene.frag's `bounceAt` adds the rgb as it is and uses `a` only to dim the ambient, so a miss texel's glow
  was amplified by 1 / share. No visible change in the close-up's brass finial (its blue spot is a hit: the blade's
  real reflection); the videos and stills are p4.
- **Build p6: the saber faded over the waterfall** (owner, walk 01 at ~8 s; raster too). The render scene's blend pass
  (`vk_scene_draw( SCENE_PASS_BLEND )`: water, the fall's sheets, splash, foam, spray, mist) ran after all of the
  world's surfaces, the saber's blade and glow (additive, SS_BLEND1) among them. Neither writes depth, so the
  waterfall's sheets, behind her, were painted over the blade in front of them (also the low half of the blade over
  the plunge pool's mist at 7.0 s). `tr_backend.cpp` `RB_DrawMainSurfaces` / `RB_DrawMainSurfaceRange` now draw the
  scene's blends after the world's surfaces sorted before SS_BLEND0 and before the world's own blends (in the hair
  fringe path too: after the fringe). Before/after at 7.0, 8.0, 8.4, 9.0 s, RT + MSAA and raster:
  `fix_saber_over_waterfall.jpg` (runs `wf7-sab6-*`); `01` and `04` re-rendered on p6 (`wf7-w6-*`).
- **Grain in motion**: stone clip frame 150, 11.19 vs now (`17_stone_clip_frame150_wf6_vs_wf7_rt_msaa`): the red
  specks and orange sparkle in the traced mirror of the underside are gone; the mirror is a little soft and mottled.
- **Cost** at 2560x1440, RTX 3080, saber lit, one sample a shot (GPU ms). RT + 4x MSAA on her stone is now about
  49 ms: 49.2 (stone), 45.4 (stone2), 38.3 (close-up), 54.8 (in front of the waterfall, `wf7-i2`); RT + RR DLSS Quality
  26.0 / 25.6 / 24.6; raster 4x MSAA 6.4 / 6.4 / 4.5 / 11.4 (waterfall, `wf7-i2-raster`). Same session, build o1 with
  scene 22 and the 11.19 look: RT + MSAA 43.4 / 43.1 / 36.2, so this pass costs about 2-6 ms in RT + MSAA (the 4-pick
  water shading, the waterfall's layers in the trace, the uplights). The same o1 / scene 22 measured 39.3 / 38.4 / 31.6
  in 11.19: about 4 ms of drift between the sessions, unexplained.
- **C: space** (`tools/rt_check.py`): the game loads the renderer by a path relative to its own install on C:, so a
  run's renderer had to be copied to `$XENJK_RT_DLLDIR/<tag>/` (136 MB a run with the NGX DLLs; about 59 GB
  of them had built up). `place()` now keeps one copy of each distinct file in `xenjk-rt-dll/_store/<sha1>` and
  hard-links it into the run's folder (checked with RT + RR: NGX loads through the links).

Deliverables `.codex-research/rt-check/waterfall7/`: `01_walk_rt_msaa4.mp4`, `02_walk_rt_rr_dlssq.mp4`,
`03_walk_raster_msaa4.mp4`, `04_split_raster_vs_rt.mp4`, `05_side_by_side_raster_vs_rt.mp4` (21 s); `13_stone_rt_msaa4.mp4`,
`14_stone_rt_rr_dlssq.mp4`, `15_stone_side_by_side_raster_vs_rt.mp4` (10 s); stills `06`/`07` (raster | RT + MSAA | RT +
RR), `08_hero_stone_rt_msaa_2560`, `09_waterfall_closeup_rt_msaa_2560`, `10_hero_stone2_waterfall_rt_msaa_2560`,
`11_waterfall_closeup_raster_vs_rt`, `12_blade_in_pond_reflection_rt_msaa_2560`, `12b_walk_contact`,
`16_toro_drift_before_after_rt_msaa`, `17_stone_clip_frame150_wf6_vs_wf7_rt_msaa`; `dll/p4.dll` (the renders), `dll/p5.dll`, `dll/p6.dll` (current: the saber sort fix; `01`/`04` rendered on it); scripts in `work/` (`walk.sh`, `stills.sh`, `encode.sh`, `rebuild.sh
N`, `blade.sh`, `fall_i2.sh`). Scene packs `levelport/rt_waterfall/{src,bsp-c,scene}-23` (credits `scene-23/CREDITS.md`:
no new downloads). Runs `rt-check/wf7-{s,w,st}-*`, `wf7-h3`, `wf7-i2*`, `wf7-base-rtmsaa`. Preview runs and builds p1-p3
moved to `.codex-trash/20261217-045117-wf7-previews` (1.5 GiB) and the runs' renderer copies to
`$XENJK_RT_DLLDIR/.trash-20261217-045117-wf7-previews` (4.0 GiB), each with a MANIFEST.tsv.

### 11.21 RT + 4x MSAA cost pass: sparse paths (2026-12-17, scene 23, build p7)

Ask: RT + 4x MSAA in the waterfall scene from 38-55 ms to under about 20 ms at 2560x1440 without hurting her hair
(4x MSAA is why the mode exists) or the saber, water and reflections.

**Profile (p6, GPU timestamps, ms).** `rt shade` (cache resolve + `rt_shade.comp`: the eye's surface, mirrors, direct
light and two paths a pixel, 2 hits each) was 60-70 % of the frame. What the brief's other candidates cost:
- **MSAA itself: nothing.** The trace is already once a pixel (11.15); fallA without MSAA was 51.0 ms against 44.5 with.
- **The water's traced reflection (4 light picks): about 0.8 ms.** It runs inside `scene ssr` (1.5 → 0.7 with
  `r_rtWaterReflect 0`), which is why its own `rt water` label never prints (a section cannot open inside another).
  Left at 4 picks.
- **Mist and spray (`scene blend`): 5.2 ms in front of the fall (fallA), the same without MSAA** (5.19), so card fill
  rate, not per-sample shading. Raster pays it too. Not changed: it is the approved scene content.
- Levers on p6, one run each, cvars toggled in turn (`waterfall8/work/run-prof2-p6.log`, `run-prof3-p6.log`): at the
  stone, `rt shade` 30.8 ms; `r_rtShadeBounces 1` 20.5; then `r_rtShadeCache 0` (still 1 bounce) 19.0; 2 bounces, cache
  off 28.4; `r_rtShadeDI 0` (cache on) 35.2 in `rt shade` (its lights move there; `rt shade di` 4.9 → 0.4). At fallA
  (25.7): `r_rtShadeChecker 0` 27.3 (+1.6); `r_rtShadePSR 0` 24.4 (-1.3); `r_rtShadeFilter 3` the filter 3.3 → 2.1.

**The change: `r_rtShadeSparse` (default 1, our denoiser only; RR and `r_rtAccum` keep every pixel's paths).**
`rt_shade.comp` is compiled twice more (`RT_SHADE_PATHS`, `RT_SHADE_PRIMARY`, each also with `RT_REFRACT`):
- The paths pass runs at half size over a compacted grid: texel `id` traces pixel `2 id + rtSparseOffset(frame)`
  (the four pixels of the block in turn, so each pixel gets its own paths every 4th frame). It redoes that pixel's eye
  hit (and mirrors and thick glass), then the paths only, into three half-size images (`sPathD`, `sPathS`, `sPathG`:
  the demodulated diffuse and specular path light, the specular hit distance, the traced surface's normal, view depth
  and roughness; set 2 bindings 16-18). Half its pixels train the radiance cache (alternate rows by turns; all of them
  training was tried and smoothed the bridge planks' glints, so it was dropped). Checkerboard lobes go by block and turn.
- The primary pass at full size does the rest for every pixel as before (surface, albedos, emissive, the sun) and takes
  the paths' light from the 3 x 3 traced pixels round its block (`rtSparseGather`): weighted by distance (sigma about
  1.4 pixels), view depth (2 % + 1 unit), normal (cos^8) and roughness; a pixel none matches takes the depth-only
  match, else the nearest. Texture detail, the direct light and the MSAA edge match are per pixel as before.
- The masked alternative (skip 3 of 4 pixels inside the full 8 x 8 dispatch) was not built: idle lanes of a warp still
  wait for the tracing ones. The compacted pass costs about a quarter: 30 ms of paths became 5-6.5.
- ReSTIR DI's first pass (`rt_di_temporal.comp`) tests its new pick's visibility in a checkerboard by turns under
  sparse (push bit 32); the spatial pass's shadow ray stays every pixel's. **No saving measured** (`rt shade di` 4.68 →
  4.64 at the stone, 4.56 → 5.10 at fallA, 4.64 → 4.70 at the walk's end; an earlier 0.9 ms came from a walk that ran
  slow in every pass): the skipped tests are lanes idling inside 8 x 8 groups. Kept because it does no harm (the planks
  and walk frames match); removing it is an option. The whole gain is the sparse paths.

**Cost, p7 against p6, same session back to back, GPU idle (2-8 % before and after), ms** (`wf8-t4-p6`, `wf8-t4-p7`:
stills after 200 frames; the walk's last frame, frame-locked: `wf8-wp6-rtmsaa`, `wf8-w7-rtmsaa`):

| pass | stone p6 | stone p7 | fallA p6 | fallA p7 | walk end p6 | walk end p7 |
|---|---|---|---|---|---|---|
| **frame** | **44.60** | **22.85** | **47.62** | **26.91** | **34.48** | **19.34** |
| rt shade (p7: the paths pass) | 29.58 | 5.31 | 30.52 | 6.51 | 22.17 | 4.97 |
| rt shade primary (p7) | | 2.28 | | 1.97 | | 1.80 |
| rt shade di | 4.68 | 4.64 | 4.56 | 5.10 | 4.64 | 4.70 |
| rt shade filter | 2.59 | 2.71 | 2.62 | 2.91 | 2.43 | 2.50 |
| rt shade temporal + composite | 0.75 | 0.74 | 0.74 | 0.83 | 0.71 | 0.73 |
| scene ssr (with the water's trace) | 1.41 | 1.37 | 0.83 | 0.76 | 0.26 | 0.31 |
| scene blend (water, fall sheets, mist, spray) | 1.32 | 1.34 | 4.86 | 5.14 | 0.13 | 0.14 |
| scene shadow + rt sun + scene + main after | 2.63 | 2.77 | 1.97 | 1.97 | 2.57 | 2.55 |
| other | 1.63 | 1.69 | 1.52 | 1.71 | 1.55 | 1.62 |

Raster 4x MSAA for scale (11.20): 6.4 (stone), 11.4 (in front of the fall). **Goal met at the walk's end (19.3 ms), not
at the stills: 22.9 (stone) and 26.9 (fallA).** What is left there: paths 5-6.5, DI about 4.6-5.1, the filter 2.7-2.9,
the primary 2, and at fallA the mist and spray 5.1. Next levers, measured but not taken: `r_rtShadeBounces 1` with
sparse about -1.3 to -3 ms (timed only, never looked at); `r_rtShadeFilter 4` about -0.5; fewer or smaller mist cards
at the fall (scene content, the owner's call). Timing on this machine is noisy: another program took 20-98 % of the GPU
in several runs (those were retaken; the table's two runs had it idle).

**Look.** Walk frames 7.0 / 8.0 / 8.4 / 9.0 s, p6 against p7 (`waterfall7/18_walk_p6_vs_p7_rt_msaa.jpg`, 1:1 crops of the
saber over the fall and the bridge planks in `18b_walk_p6_vs_p7_crops_8.4s.jpg`): mean absolute difference 1.0-2.1 / 255
over the walk, against 0.7-1.9 for the same p7 build with `r_rtShadeSparse 0` (the noise floor: the fall's animated
sheets and the denoiser's grain); mean brightness within 0.3 / 255. Her hair is raster-shaded under `r_rtShade` (characters
are not traced), so MSAA's strands are untouched. A first read of a downscaled side-by-side looked darker on p7; at 1:1
and by numbers it was not (also with sparse off). The red post's mirror image in the pond, in the stone still: four of five
sparse stills sat below every p6 one, but those stills are not frame-locked (settling counts frames, the toro lanterns
and the saber move with time), and one run with both modes in turn (`wf8-ab-p7`) put the dense still the dimmest: not
separable from when the shot was taken. The frame-locked walk barely shows the pond.

**RT + RR (DLSS Quality) after the set layout change**, p6 then p7 back to back (`wf8-rr-p6`, `wf8-rr-p7`, `fall_i2.sh`):
fallA 26.9 / 26.7, fallB 19.1 / 19.0, fallC 25.8 / 25.8 ms; the stone (the first shot) 25.7 / 30.1, slower in every
pass including DLSS RR itself (6.1 / 7.1), which this change cannot touch: another load on the GPU. No `rt shade primary`
line under RR (sparse off there). `sparse` is gated on the caller's `rr`, which is `vk_dlss_rr_running()` and RR's guide
images allocated: were their allocation to fail while RR runs, sparse would run under RR (not seen; a stricter gate is a
one-line change for the next build).

**Not checked:** the refract variants (`RT_REFRACT`, maps with thick glass: the glass bay, Kabuki) with sparse; other
render scenes with `r_rtShadeSparse 1` (the archived default for all of them). `docs/xenjk-cvars.md` regenerated:
besides `r_rtShadeSparse` it picked up 13 cvars other work had registered since the last regeneration.

Deliverables (`.codex-research/rt-check/waterfall7/`): `01_walk_rt_msaa4.mp4` re-rendered on p7 (`01_walk_rt_msaa4_p6.mp4`
the p6 one); `03_walk_raster_msaa4.mp4` re-encoded from the p6 raster frames (`wf7-w6-raster`: the saber sort fix; the
earlier `03_*_p4.mp4` was the p4-era frames); `04_split_raster_vs_rt.mp4` and `05_side_by_side_raster_vs_rt.mp4` from
the p6 raster and p7 RT frames (`04_*_p6`, `*_p4` the earlier); `18_walk_p6_vs_p7_rt_msaa.jpg`, `18b_walk_p6_vs_p7_crops_8.4s.jpg`;
`dll/p7.dll` (current; `p6.dll` kept). Scripts and probe logs `waterfall8/work/` (`prof.sh` the probes, `ab.sh` the
one-run A/B, `encode7.sh`); p6's RT sources (untracked) copied to `waterfall8/work/src-p6/`. Runs `rt-check/wf8-prof*`,
`wf8-t*`, `wf8-ab-p7`, `wf8-wp6-rtmsaa`, `wf8-w7-rtmsaa`. Probe builds, interim walks and encodes moved to
`.codex-trash/20261217-062044-wf8-probes` and the runs' renderer copies to
`$XENJK_RT_DLLDIR/.trash-20261217-062044-wf8-probes`, each with a MANIFEST.tsv.

### 11.22 Waterfall close-up v5, the sawtooth cliff, saber glare, sparse by scene (2026-12-17, scene 24, build p8)

Ask: focus on the waterfall scene. Sparse paths on by default only there; a close-up fall that reads as water rather
than a flat blotchy sheet; the small bugs (saber glare on the stones, the sawtooth on the cliff edge, the foam ring's
tiling, grey squares in the fall's mirror image with the cache on); the lanterns' motion vectors and raster shadows if
time allowed. Build p8 (`waterfall9/dll/p8.dll`; p7 kept), scene pack 24 (`levelport/rt_waterfall/{src,bsp-c,scene}-24`,
built by `waterfall7/work/rebuild.sh 24`; 23 untouched). Nothing committed.

- **`r_rtShadeSparse` by scene.** Default now `-1`: the scene decides through its `maps/<map>.xenv` line
  `r_rtShadeSparse 1` (the cvar joined the look values; `Scene_EnvValue` in vk_scene.cpp returns the line's value whatever
  the cvar holds). A scene with no line runs dense; `0` or `1` set by the user forces it everywhere, from the config too
  (unlike the other look values, whose env line wins over an archived value). Only rt_waterfall's night env
  (`XENV_NIGHT` in rt_waterfall.py) carries the line; the day variant and every other scene are unchecked and stay off.
  An archived `1` from a p7-era config still forces it on. Checked: p8 with scene 24 prints `rt shade primary` (sparse);
  p8 with scene 23 (the same map, its env without the line) does not, and costs what dense p6 did (44.8 / 48.0 ms at
  stone / fallA, `wf9-env-p8s23`).
- **Saber glare: `r_sceneSaberLight` (new look value, default `1 0`: no change elsewhere).** The blade's cast light at a
  strength and a share of the way from its colour to its core's white (`Scene_SaberLightColor`): the blue blade's light
  is nearly pure blue once linear, so the grey stones in its flat 1 m core read saturated blue. Applied to the traced
  sabers (`vk_rt.cpp`, the first `numSabers` lights) and to the raster's saber dlights (`vk_scene.cpp`, a dlight within
  24 units of a blade's middle, as `vk_rt_take_lights` matches them; the raster path was not looked at). Swept at her
  stone in one run (`wf9-sab`; mean of two stone patches, 0-255): p7 / `1 0` rgb (40, 58, 129) luminance 59; `0.6 0.35`
  (the first pick) (71, 75, 104) 76, less blue but brighter; `0.45 0.3` 65; `0.35 0.3` 59; `0.28 0.25`
  (49, 52, 77) 53. rt_waterfall's env sets `0.3 0.25` (between the last two): the stones read dim grey with a blue cast (sheet row 3). The
  blade's own glow and its image in the pond are untouched.
- **The cliff's sawtooth: a material split, not a shadow.** Both tiers showed it, so not a ray bias: the wet face beside
  the fall (`wf_cliff_wet`, the CC0 scan darkened to half and glossy) was picked per triangle by its centre at
  |x| < 150, and the two halves of the quads astride that line fell on either side: one dark tooth a row down both
  edges. Now picked per quad, on 8-unit columns near the edge, the edge wandering with height by noise (a stain, not a
  ruled line). Walk frame 550: the teeth are gone; the stain's edge steps in 8 x 9-unit quads (sheet row 4).
- **The fall, v5 (`fall_flow5`, `foam5`, `mist5` in rt_waterfall_art.py; `build_fall4` changes behind them).** v4's
  512 x 2048 textures were blobs and clumps magnified 3-4x at the close views. v5: 1024 x 4096, made of fibres:
  wandering ridged strands at two scales (a domain warp along v keeps them tiling), lanes of clear and white water,
  surges across the fall that the scroll carries down, long stretched droplet streaks, a grain; u at 90 units a repeat
  (was 110). The first cut covered 0.35 / 0.20 of the two sheets (v4: 0.60 / 0.51) and the fall read as thin rain over
  dark rock; the density's level is now set by its quantile to v4's coverage (0.6 x density). Edge breakup: ten narrow
  ropes of the far sheet's water peel off the two sides, further out, swaying more and whiter (their own random draws);
  the sheets' fade at the bottom shortened (into the skirt, not above it). Impact: two whitewater skirts (the inner one
  tight against the sheets and 34 units tall), their tops torn by a vertex alpha and faded to nothing at the top edge
  and both ends (a first build's ruled edges showed as horizontal bands from fallA's low camera). Foam (`foam5`): dense
  bubbly foam near the plunge breaking into lace farther out, its mean alpha held at v4's (0.48; the skirts 0.58).
- **Mist and spray cards: hard vertical edges (older than v5).** Their textures carried the soft round window, and the
  `-8` record scrolls the texture (mist in u and v), so the window slid off the card and its sides cut hard edges. A
  first p8 build drew the edge strands from the generator that then places the cards: the cards moved, and veils with
  straight sides appeared over the boulder left of the fall in fallA. Now each card is a 7 x 7 grid whose vertex alpha
  is the window (fixed to the card; the textures `mist5` tile, a second layer over them), and the strands have their
  own generator, so the cards are where v4 put them.
- **Foam ring tiling: fixed.** The rings read 4 repeats of a 512 Worley texture a half ring (the cobbled cells at the
  bottom left of p7's fallA). Now the texture once and a half round, each ring in six rows whose vertex alpha (noise over
  the position) tears it into patches, and a second layer at its own scale and speed (the `-8` record's `md.w`, as the
  sheets; foam, skirts, mist and spray now carry vertex colours in the xw3b stream like the sheets: aerated, white).
  The inner edges of the outer rings fade in.
- **Grey squares with the cache on: not reproduced.** At 1:1 in p7's stills (stone, fallA) and p8's fallA with
  `r_rtShadeCache` 0 then 1 in one run (`wf9-s4-p8`, `fallAC0`/`fallAC1`), no cell-sized squares: the two differ in the
  boulder's bounce light and the moving fall. Last noted in 11.16 (scene 13, before sparse, the cache fix and the
  water's 4-pick shading); not chased further.
- **Lantern motion vectors and raster lantern shadows: not done.** RR's motion comes from the depth (camera) plus the
  Ghoul2 object pass (`vk_dlss_motion.cpp`); the drifting toro are scene instances, so they would need an object pass
  of their own over the velocity target (their meshes drawn with this and last frame's instance matrices, from
  `Scene_DriftFrame`): about 2-3 h of AI implementation time with an RR check. Raster's lantern shadows come from the
  static scene shadow maps; a moving caster needs those lights' maps redrawn every frame with the drift instances
  (about 1-2 h, and a cost per light). The renders here are RT + MSAA (our denoiser, camera reprojection only); the
  toro drift slowly (a wander of 16-26 units over a period of seconds), and no smear was seen in the frames looked at
  (a few walk frames and clip frames; not checked frame by frame).

**Cost, RT + 4x MSAA, 2560x1440, ms.** Stills: p7 + scene 23 then p8 + scene 24 back to back (`wf9-s4-p7`, `wf9-s4-p8`,
GPU 3-6 % before and after). Walk end (frame-locked): p8 (`wf9-w8-rtmsaa`), the clip, then p7 (`wf9-w7-rtmsaa`), the
same session. p8's first fallA sample was disturbed (every pass up, the filter 3.29 and the temporal 0.69 against
2.75 / 0.58 in the same view later): its fallA is `fallAC1`, the same view after the cache was turned off and on again
and 200 frames settled (that sample: 30.35).

| pass | stone p7 | stone p8 | fallA p7 | fallA p8 | fallT p7 | fallT p8 | walk end p7 | walk end p8 |
|---|---|---|---|---|---|---|---|---|
| **frame** | **23.44** | **23.51** | **25.24** | **26.16** | **25.58** | **25.88** | **17.96** | **18.43** |
| scene blend | 1.35 | 1.60 | 5.01 | 6.24 | 5.51 | 6.86 | 0.13 | 0.23 |
| rt shade (paths) | 6.08 | 5.54 | 6.86 | 5.67 | 6.89 | 5.39 | 4.51 | 4.65 |
| rt shade di | 4.40 | 4.75 | 4.20 | 4.59 | 4.08 | 4.41 | 4.32 | 4.40 |
| rt shade primary | 2.32 | 2.27 | 1.73 | 1.76 | 1.64 | 1.63 | 1.67 | 1.70 |
| rt shade filter | 2.64 | 2.69 | 2.68 | 2.75 | 2.62 | 2.86 | 2.36 | 2.40 |

The new fall costs its blend pass: +0.25 ms at her stone, +1.2 at fallA, +1.35 at fallT (the fall filling the frame),
+0.1 at the walk's end; from the second skirt, the edge strands, the grid cards and the 4x larger textures. The paths
pass moved by session noise (p7's 6.1-6.9 here against 5.3-5.7 in an earlier pair today), DI by +0.1-0.4. Frames:
+0.1 / +0.9 / +0.3 / +0.5 ms. Levers if wanted: the sheets' textures at 1024 x 2048 (v halved), one skirt, fewer edge
strands. `fallT` is a new view (first person from fallA's place through `cg_fov 38`); the old `close` view put the
camera under the water in both builds and was dropped.

**Look** (`waterfall9/03_p7_vs_p8_before_after.jpg`, p7 over scene 23 | p8 over scene 24): the fall close-up, the plunge
pool, her stone, the cliff edge (walk frame 550, brightened). Up close the fall reads as falling strands in layers over
the darker body instead of blotches; it is softer and lower in contrast than p7's from a distance. Still open: the
edge strands read as a soft veil beside the fall at fallA's angle; the lace foam's cells show as a net where a skirt is
seen flat on; `setviewpos` near the pond still sinks her (fallA, fallT and the clip have her in the water to her
shoulders, both builds). Not checked: raster on p8 + scene 24 (the saber light's raster path, the vertex-coloured foam,
mist and spray), RT + RR on p8.

Deliverables (`.codex-research/rt-check/waterfall9/`): `01_walk_rt_msaa4.mp4` (p8, scene 24, 21 s; the p7 one stays at
`waterfall7/01_walk_rt_msaa4.mp4`), `02_falls_closeup_rt_msaa4.mp4` (6 s: the camera behind her at the plunge pool's
edge through `cg_fov 50`, drifting left to right; the fall, the skirts and the foam fill the frame),
`03_p7_vs_p8_before_after.jpg`, `04_fall_closeup_p8_rt_msaa_2560.png`; `dll/p8.dll` (rebuilt once for a cvar
description's wording, no change in behaviour). Scripts `waterfall9/work/` (`stills9.sh`, `saber.sh`, `walk.sh` and
`gen_walk.py` with `--keys falls`, `sheet9.py`); p7's sources (renderer, RT shaders, rt_waterfall*.py) copied to
`waterfall8/work/src-p7/`. Runs `rt-check/wf9-s4-p7`, `wf9-s4-p8`, `wf9-w7-rtmsaa`, `wf9-w8-rtmsaa`, `wf9-f8-rtmsaa`,
`wf9-sab`, `wf9-env-p8s23`. Credits `scene-24/CREDITS.md` (no new downloads: the water is procedural).
`docs/xenjk-cvars.md` regenerated (`r_rtShadeSparse`'s default, `r_sceneSaberLight`). Moved to the trash, each with a
MANIFEST.tsv: `.codex-trash/20261217-152920-wf9-interim` and `.codex-trash/20261217-154848-wf9-interim2` (1.0 and
1.6 GiB: the interim scene-24 builds, superseded stills and walk runs, clip framing tests); their renderer copies to
`$XENJK_RT_DLLDIR/.trash-20261217-152920-wf9-interim` and `.trash-20261217-154848-wf9-interim2`.

### 11.23 Hair after the upscale, RR's inputs, the 4K timing (2026-12-18, scene 24, build p9)

Ask (`docs/rendering-optimization-research.md` items 0-2, plus one 4K timing): look at `r_charHairCoverage 1` under
DLSS; give Ray Reconstruction real guides on the raster's pixels, the specular hit distance and the camera matrices; draw
the hair after the DLSS upscale at the output's size with 4x MSAA; time 3840 x 2160 with DLSS Performance. The long-term
aim is 4K at 60 fps with RT on an RTX 3080, where MSAA is wanted only for the hair. Build p9
(`.codex-research/rt-check/waterfall10/dll/p9.dll`; p8 kept at `waterfall9/dll/p8.dll`, its sources copied to
`waterfall10/work/src-p8/`). Scene pack 24 is unchanged. Nothing committed.

**0. `r_charHairCoverage 1` under DLSS (p8, 2560 x 1440, DLSS Quality 1706 x 960; sheet `waterfall10/00_hair_coverage_p8.jpg`).**
- The fringe pass runs (0.19-0.42 ms), but it does not rescue the hair.
  - Under SR, the soft edge breaks into specks: DLSS treats the sub-pixel coverage as noise.
  - Under RR, the edge is hard and smoothed.
- Both show bright bars of saber glow through the hair. The fringe writes no depth, so the blended passes after it (the
  glow) draw over it.
- It stays a fallback for no DLSS and no MSAA; `r_hairAfterUpscale` replaces it under DLSS.

**1. Ray Reconstruction's inputs (`r_rtDlssRRGuides`, new, default 3).**
- **Bit 1: the specular hit distance and the camera matrices.**
  - `rt_shade.comp` writes the primary path's first specular hit distance in world units to a new R32F guide
    (`rrHitDist`, binding 39). Pixels with no hit, and the sky, get 65504, as NVIDIA's guide asks.
  - `vk_dlss_ngx.cpp` passes it as `pInSpecularHitDistance`, with `pInWorldToViewMatrix` / `pInViewToClipMatrix`.
  - The matrices are the unjittered view and projection that `vk_dlss_motion_record` keeps: column-major with the y
    flip, which reads the same as NGX's row-major left-multiply.
- **Bit 2: guides for the raster's pixels.** These used to get `clearPixel`'s zeros.
  - The sky gets NVIDIA's defaults: diffuse albedo 0.5; specular, normal and roughness 0.
  - Character pixels (negative depth in the extract) are filled in `rt_shade_composite.comp` (`rtCharGuides`):
    - diffuse albedo: the shown colour;
    - specular albedo: 0;
    - normal: rebuilt from the depth neighbours;
    - roughness: 0.5.
  - This is an approximation: the characters are not traced, so there is no true albedo to give.
- **Sparse paths stay off under RR.** The sparse gate also checks `vk_dlss_rr_running()`.
- **A/B under RR at 1440p (p9a, run `wf10-g1-rr`):**
  - Guides 3 against 0, at the hair views and the stone view.
  - `r_rtShadeChecker` 1 against 0, at the stone view.
  - Mean absolute differences: 1.5 to 6 out of 255. The idle animation's pose differences dominate them.
  - No regression is visible, and no improvement from the guides can be separated in stills. Motion (ghosting on the
    reflections) is where the hit distance should help, and that was not measured.
  - The checker A/B was equally inconclusive (3.2 out of 255, mostly pose).
- **Cost:** none measurable. At 4K RR, p8 traces 17.5 / 13.7 / 16.7 ms of `rt shade` at hairF / hairB / stone; p9 traces
  15.9 / 13.1 / 16.7 ms.
- Bit 64 of the shade flags is pushed whenever bit 2 is set, but the shader reads it only inside the RR branch (flag 1),
  so it does nothing under SR.

**2. Hair after the upscale (`r_hairAfterUpscale`, default 1; `vk_hairoverlay.cpp`, new).** After `vk_dlss_evaluate`,
`vk_dlss_finish_world` calls `RB_HairAfterUpscale`, which runs these steps:
1. Takes the main view's alpha-tested hair cards: `RB_HairCard`, the predicate factored out of the fringe code, which now
   also leaves first-person models out.
2. Sets the camera to DLSS's unjittered projection (`vk_dlss_motion_projection`).
3. Draws the cards into a 4x MSAA RGBA16F target at the output's size. Alpha-to-coverage is on, and alpha-to-one is on
   (a newly enabled device feature), so the resolve is premultiplied by the coverage.
4. Before the hair, primes the target's depth with a full-screen draw from the frame's depth extract
   (`hair_overlay_depth.frag`):
   - it takes the farthest of the 2 x 2 input texels;
   - it pushes that back by `r_hairAfterUpscaleBias` units plus 0.5% of the depth;
   - so the hair is hidden by whatever is in front of it, and not by the lower-resolution copy of itself.
5. Resolves the target, and `hair_overlay_composite.comp` puts it over DLSS's output in place.

Scope and limits:
- The camera block's `charReviewFix` carries the input-to-output scale as its fraction, so `ScreenOcclusion` (the
  character AO) samples at the input's size.
- It works under SR and RR. Both outputs hold the frame's encoding (RR's after `rt_rr_tone`).
- It is skipped when the scene's colour grade runs (`vk_scene_grade_on`): the grade applies before DLSS, and the hair
  drawn after it would be ungraded. The waterfall has no grade.

Results:
- **At 1440p** (DLSS Quality, runs `wf10-o1-sr`, `wf10-o1-rr`; sheet `waterfall10/02_hair_after_upscale_1440_on_off.jpg`):
  - The hair matches p8's 4x MSAA fine strands.
  - Without the pass, the cards show gaps with the saber glow through them.
  - Cost: 1.0-1.4 ms under SR, 1.2-1.6 ms under RR.
- **At 4K** (frame-locked on/off pair, `wf10-k-lkon` / `wf10-k-lkoff`; sheets `waterfall10/07_4k_sr_overlay_on_off_framelocked.jpg`
  and `08_4k_sr_hairB_1to1_on_off.jpg`):
  - The same holds: strands instead of cards with gaps.
  - Cost: 2.1-2.5 ms with her hair filling the view, 3.3-3.4 ms from behind, 0.9 ms at the stone (a fixed part: the
    full-screen 4x depth prime and the full-screen composite).
- **Known limits:**
  - Where her body occludes her hair (shoulder over the hair), the occlusion edge is the input's depth, so it is
    stair-stepped at the input's resolution.
  - The mist and glow drawn before DLSS are not drawn over the hair again; the hair sits above them.
  - Bloom comes from the pre-DLSS frame.
  - `r_dlssObjectMotion` stays 0 (default).
  - Memory at 4K is about 265 MB of colour, 130 MB of depth and 66 MB of resolve: about 460 MB, because the targets are
    full-screen.
- **Follow-ups:**
  - Crop the targets, the depth prime and the composite to the characters' screen rectangle. This would cut most of the
    memory and the fixed 0.9 ms.
  - Support the colour grade by applying the grade's LUT in the composite.

**3. Timing at 3840 x 2160** (RTX 3080, GPU frame from `rt_check`'s timers):
- SR and RR modes use DLSS Performance: 1920 x 1080 input. The log confirms `1920x1080 -> 3840x2160` for both.
- Each run used `fixedtime 20`, and I checked the GPU was idle with `nvidia-smi` before it. Other desktop apps were open.
- Run-to-run spread is about ±2 ms. For example, walk end SR measured 17.3 and 19.9 ms in two runs.

| view | p9 our denoiser + DLSS SR Perf + hair pass | p9 DLSS RR Perf + hair pass | p8 native 4K, 4x MSAA |
|---|---|---|---|
| stone (`cg_fov 70`, the hero framing) | 21.4 ms (DLSS SR 4.2, rt shade 4.0, hair 0.9) | 34.6 ms (rt shade 16.7, DLSS RR 8.8, hair 0.9) | - |
| walk end (frame 1049 of the scripted walk) | 17.3 / 19.9 ms (DLSS SR 4.2-4.7, hair 0.9) | 29.5 ms (rt shade 13.7, DLSS RR 8.6) | - |
| falls close-up (11.22's clip, frame 299) | 27.1 / 26.5 ms (DLSS SR 5.1-5.3, scene blend 3.8-3.9, hair 1.1) | 39.7 ms (rt shade 19.6, DLSS RR 9.0) | - |
| hair close-up, front / back | 21.2 / 23.5 ms (hair 2.1 / 3.3) | 35.1 / 32.7 ms (hair 2.5 / 3.3) | 47.4 / 47.6 ms |

The SR runs are `wf10-k-sr`, `wf10-k-wsr`, `wf10-k-wsr2`, `wf10-k-fsr` and `wf10-k-fsr2`. The RR runs are `wf10-k-rr9`,
`wf10-k-wrr` and `wf10-k-frr`. The p8 runs are `wf10-k-msaa8`, `wf10-k-rr` (p8 RR) and `wf10-k-sr8` (p8 SR, no hair pass).

What the numbers say:
- **Neither mode reaches 4K at 60 fps (16.7 ms) on these views.**
  - SR Performance is at 17-27 ms. Its largest single costs are DLSS SR itself (4.1-5.3 ms, the transformer model at
    4K), the traced shading (3-5 ms) and, in the falls, the blended mist and spray (3.9 ms).
  - RR Performance is at 30-40 ms. RR's denoiser costs 8.5-9 ms, and the dense full-rate paths RR needs cost 13-20 ms
    (p8 measured the same, so this is not new).
- Against p8 native 4K with 4x MSAA (47 ms), SR + the hair pass is less than half the cost. In stills it keeps the
  hair's strands (sheet `waterfall10/05_hair_4k_p8msaa_vs_p9.jpg`; the columns are at different idle poses).
- The walk end and the falls are in `waterfall10/06_walk_falls_4k_sr_rr.jpg`.

**A pre-existing artefact.** At 4K SR, a flat blue patch with wavy edges sometimes shows behind her head in the pond's
reflection of the fall, in the hairF framing as she leans forward.
- A frame-locked pair shows it on the same frame with the hair pass on and off (`07`, third column).
- p8 shows a thinner rim of it at the same framing (`wf10-k-sr8`).
- It is not the hair pass, and the item-1 changes act only under RR.
- It looks like the reflection's fallback where the reflected ray lands on her. It is not investigated here.

**Files:**
- New: `vk_hairoverlay.cpp` (added to `rd-vulkan/CMakeLists.txt`); `shaders/glsl/rt/hair_overlay_depth.vert`,
  `hair_overlay_depth.frag`, `hair_overlay_composite.comp` (added to `tools/rt_spirv.py`, which now picks the stage from
  the file's suffix).
- Changed:
  - `tr_backend.cpp` (`RB_HairCard`, `RB_HairAfterUpscale`), `vk_frame.cpp` (the hook);
  - `vk_local.h`, `vk_init.cpp`, `vk_instance.cpp` (alpha-to-one), `vk_pipelines.cpp` (the pass's samples,
    alpha-to-one), `gen_frag.tmpl` (`ScreenOcclusion`'s scale);
  - `vk_scene_post.cpp` (`vk_scene_grade_on`), `tr_init.cpp`, `tr_local.h`;
  - `vk_rt.cpp`, `rt_shade.comp`, `rt_shade_composite.comp`, `rt_shade_io.glsl` (guides);
  - `vk_dlss.cpp`, `vk_dlss_ngx.{cpp,h}`, `vk_dlss_motion.{cpp,h}` (the hit distance and matrices to NGX);
  - the regenerated SPIR-V (`rt_shader_data.c`, `shader_data_*.c`).
- Scripts: `waterfall10/work/` (`hair10.sh`, `walk10.sh`, `gen_walk.py`, `sheet10.py`).
- Moved to the trash, each with a `MANIFEST.tsv`:
  - `.codex-trash/20261218-011756-wf10-interim/`: the framing and tuning runs `wf10-h0-msaa` and `wf10-htune*`, and the
    interim DLLs `p9a.dll` (item 1 alone) and `p9b.dll` (identical to `p9.dll`).
  - `$XENJK_RT_DLLDIR/.trash-20261218-011756-wf10-interim/`: the per-run renderer copies.
- `docs/xenjk-cvars.md` regenerated for the three new cvars. It also picks up `r_sceneSaberLight`'s description
  (rt_waterfall's xenv value), already changed in the source.

### 11.24 Toward 4K60 with DLSS SR: the hair pass cropped, coarse mist, first-hit shadow rays, the SR model (2026-12-18, scene 24, build p10)

Ask: the four next levers from 11.23 toward 4K at 60 fps with RT on the RTX 3080 over DLSS Super Resolution
Performance (1920 x 1080 to 3840 x 2160). Build p10 (`.codex-research/rt-check/waterfall11/dll/p10.dll`; p9 kept at
`waterfall10/dll/p9.dll` as the backup). Scene pack 24 unchanged. Nothing committed.

**Timing caveat.** Every run in this section shared the GPU with other desktop work: `nvidia-smi` read 2-100% busy
just before runs, and DLSS SR alone (a fixed cost) read 4.1 to 9.5 ms across runs of one build. Single runs only; the
per-pass timers are the evidence, the frame totals are not. A clean A/B on an idle GPU is still owed.

**1. `r_hairAfterUpscale` cropped to the characters (`vk_hairoverlay.cpp`, `tr_backend.cpp RB_HairAfterUpscale`).**
- The rectangle: each hair-carrying entity's box in its model space, through the hair pass's (unjittered) camera.
  The box is r_charOccRect's posed joints, skeleton and hair chains (`RB_Ghoul2JointBox`), plus
  `r_hairAfterUpscaleMargin` (new, 12 units) for the cards beyond them; without a pose this frame, 48 across and
  -40..56 up about the origin. Full screen when a corner is behind the eye. Origin on even pixels, 8 px margin.
  - The first try, a fixed 72-unit cube, then 48, covered 80-90% of the screen at the stone's `cg_fov 70` framing;
    with r_charOccRectMargin's 24 units it was still 57% wide. At 12 it is about 36 x 88% of the screen from the
    front (`hairAfterUpscale rect 1272 56 2658 1951`) and covers her hair with room to spare from the side
    (`wf11-e-sr`, `r_hairAfterUpscale 2` tints and outlines the tiles; the rectangle prints once a second).
- **Memory:** the targets are one tile of half the output each way (1920 x 1080 at 4K: about 66 MB of 4x colour, the 4x
  depth and 17 MB of resolve, about 115 MB against 460). The rectangle is drawn in up to 2 x 2 tiles: each tile is its
  own pass (depth prime, hair, resolve) and composite, the views keeping the output's size shifted by the tile's origin
  (`get_viewport_rect`; the scissor is the tile). `ScreenOcclusion` adds the tile's origin (new camera field
  `hairTile`), as does the depth prime (`hair_overlay_depth.frag`, push `bias.zw`). No reallocation while playing.
- **Time:** the "hair after upscale" timer now includes the composite (p9's did not). Side view at the stone:
  1.02 ms (p9) to 0.67 ms (`wf11-t-p9`, `wf11-t-p10e`). Front stone: 1.14 / 1.12 ms, equal within the noise (the
  rectangle is 32% of the screen, but 1895 px tall, so two tiles, and the composite is now inside the timer).
  **Hair close-ups are slower:** they are whole-screen, four tiles, each redrawing all the hair: hairF 2.35-2.65 ms
  against p9's 2.1-2.3, hairB 3.77-3.97 against 3.09-3.33 (the quieter runs `wf11-a-sr`, `wf11-c-sr`). So the win is
  the memory; time is flat at the stone and 0.3-0.9 ms worse in close-ups. A cheaper split (tiles only as tall as the
  rectangle needs, or full-size targets when the rectangle is the screen and memory allows) is the follow-up.
- The 12-unit margin was checked on Tifa (chained hair) only: tall or spiky hair skinned to the head bone alone could
  reach past it and be cut at the rectangle's edge (`r_hairAfterUpscale 2` shows the tiles).
- The sets are written once a frame before the tiles (`vk_hair_overlay_sets`): writing a set again after the command
  buffer bound it is invalid, which the first tiled build did.

**2. Mist and spray shading per 2 x 2 (`r_sceneBlendCoarse`, `r_sceneBlendCoarseMaterials`, new; `vk_scene.cpp`,
`scene.vert`).** Not a half-resolution target: VRS primitive rates on those cards only. Coverage, depth and the blend
stay per pixel and in the blend list's order (no sort-order or upsample work), the shading runs once per 2 x 2 (or
4 x 4 with `r_sceneBlendCoarse 4`).
- The listed materials (indices; the scene's .xenv sets them) get info.w 256 (2 x 2) or 512 (4 x 4); `scene.vert`'s
  VRS module writes their primitive rate, and the GPU-driven blend pipeline now takes primitive rates
  (`VK_FRAGMENT_SHADING_RATE_COMBINER_OP_REPLACE_KHR`, as the lit pipelines). The image names in the pack are hashes,
  so the materials are listed by index. Loaded: `scene coarse blends: 2 soft cards shading per 2 x 2`.
- `rt_waterfall.py` now writes `r_sceneBlendCoarseMaterials` (wf_mist, wf_spray: 7 8 in pack 24) into the .xenv, and
  `add_flow` warns if the indices differ from `materials.json`; the cvar is in the xenv's look list. **Pack 24
  predates this, so the effect is off on it until the scene pack is rebuilt** (or `+set r_sceneBlendCoarseMaterials
  7,8`). The .xenv path was checked with an override pack holding pack 24's xenv plus the line
  (`waterfall11/work/zz__wf11_xenv.pk3`, run `wf11-k-sr`: `scene coarse blends: 2 soft cards shading per 2 x 2`).
- Falls view (setviewpos -60 20 40 90, behind her, `cg_fov 50`): `scene blend` 3.95 ms (off, `wf11-f-e0`) against
  2.15-2.85 ms with 2 x 2 over the later runs, so about 1.1-1.8 ms saved; 4 x 4 measured 2.54 on a contended run
  (`wf11-f-g4`), so 2 x 2 is the default. No 2 x 2 blocks show in the stills, but the runs are not frame-locked (the
  mist's drift differs), and the 2 x 2 crop has a horizontal edge at its upper right that the reference lacks: not
  resolved whether it is the mist's drift or the rate.

**3. Visibility rays stop at their first hit; the sky in its own BLAS (`vk_rt.cpp`, `rt_common.glsl`, `rt_trace.glsl`,
`rt_restir_*.comp`).**
- `vk_rt_world_load` moves the world's sky surfaces (`RT_GEOM_SKY`) out of bmodel 0 into a BLAS of their own
  (`rt.skyBlas`, past the brush models), instanced with a new mask `RT_MASK_SKY` 0x20. `RT_MASK_ALL` is now 0x27, so the
  closest-hit rays still end at the sky as a miss; `scene_ssr.comp`'s traced fallback includes it too.
- `rtUnblocked` (every NEE sample, the DI tests, `rtTransmit`) and ReSTIR's `rtVisible` use `RT_MASK_SOLID` 0x07 with
  `gl_RayFlagsTerminateOnFirstHitEXT`: any confirmed hit blocks, and the first one found ends the ray.
- Falls, the quiet pair (p10g `wf11-f-g2`, DLSS SR 4.29 ms; p10h `wf11-h-p10h`, 4.42 ms): rt shade 3.98 to 3.35 ms
  (-0.6), rt shade di 2.53 to 2.54 (no change). The contended p10g run (`wf11-h-p10g`, 6.1 ms) is not a baseline:
  passes with no visibility rays fell as much. Images match apart from animation (stone view mean difference 4.4 /
  255). So about 0.6 ms here, below the plan's 0.8-1.7 guess; the cliff and foliage views were not timed.
- The behaviour change 11.23's plan names: geometry beyond a sky surface now blocks a visibility ray. Render scenes are
  open; on BSP maps with geometry outside the sky shell (skybox areas) a long light ray could newly be shadowed. Not
  seen here; watch for it on BSP maps. `rt_sun.comp`'s sun shadow is a closest-hit query and is unchanged.

**4. The DLSS SR model (`r_dlssSrPreset`, new, latched; `vk_dlss_ngx.cpp`).** Sets NGX's render preset hint for every
quality mode before the feature is made: empty or 0 the default (Performance: M), a letter or its number. Falls view
at 4K Performance (`wf11-i-*`): **DLSS SR 5.06 ms (M, default), 2.53 ms (K), 1.14 ms (E, the last CNN model, marked
deprecated in SDK 310)**. In stills the three are close (K slightly softer on the fall's edge); the difference that
matters is in motion (ghosting, flicker on the fall), which stills cannot show. The default is unchanged: the owner
chooses after a look in motion.

**Where 4K60 stands.** With all four levers, the falls view measured 21.5 ms (default M, `wf11-i-0`), 20.9 ms (K,
`wf11-i-K`) and 19.2 ms (E, `wf11-i-E`), against p9's 26.5-27.1 ms there: better, but not 60 fps (16.7 ms) at the
falls, on a GPU shared with other work. The per-pass savings: hair 0-0.4 ms at wide views (0.3-0.9 ms worse in
close-ups), mist 1.1-1.8 ms at the falls only, first-hit rays about 0.6 ms, the SR model 2.5 (K) or 3.9 ms (E). The
stone and walk views (p9 17-21 ms) should come under 16.7 ms with K; not measured. An idle-GPU pass is needed for any
of these totals.

**Files:** `vk_hairoverlay.cpp`, `tr_backend.cpp`, `vk_frame.cpp`, `vk_init.cpp`, `vk_local.h`, `tr_init.cpp`,
`tr_local.h`, `global.h` (`hairTile`), `gen_frag.tmpl`, `hair_overlay_depth.frag`, `hair_overlay_composite.comp`;
`vk_scene.cpp`, `vk_scene_local.h`, `scene.vert`, `scene_ssr.comp`; `vk_rt.cpp`, `rt_common.glsl`, `rt_trace.glsl`,
`rt_restir_spatial.comp`, `rt_restir_temporal.comp`; `vk_dlss_ngx.cpp`; the regenerated SPIR-V; `tools/levelport/rt_waterfall.py`;
`docs/xenjk-cvars.md` regenerated (4 new cvars). Scripts: `waterfall11/work/hair11.sh`, `falls11.sh`. Interim DLLs
p10a-p10i (p10 is p10i plus the once-a-frame set writes and the xenv look entry) in `.codex-trash/20261218-020829-wf11-interim/`, the per-run renderer copies in
`$XENJK_RT_DLLDIR/.trash-20261218-020829-wf11-interim/`.

**Still open:** the idle-GPU timing; a scene pack rebuild to carry the coarse list. The blue patch and the presets' motion
look: 11.25.


### 11.25 The blue patch in the pond behind her head; the SR presets in motion (2026-12-18, scene 24, build p11)

**The patch.** It reproduces every run in the frame-locked close-up's third identical shot (`hair11.sh`, hairF3:
`cg_fov 24`, angle 168, range 120, pitch 19, vert -18, `fixedtime 20`, 4K SR). The other two shots of the same camera
are clean. Ruled out, each with a diagnostic build or a cvar, before the cause was found:

- The screen-space reflection pass's traced hit landing behind her on screen. A ring search there (the first p11) changed
  nothing, and colouring every miss of both of that pass's variants coloured nothing. Reverted.
- `rt_reflect.comp`, both modes. With `r_rtReflectRough` 0.6 the water mode never runs (`waterOn` needs `!reflectOn`),
  and the glossy mode leaves the water to the scene's pass.
- `rt_shade.comp`'s cleared pixels and scene.frag's acceptance of the traced composite.
- The water character mirror (`r_sceneWaterChars 0`) and the hair occluder (`r_charOccHair 0`).

Six of those diagnostic builds coloured nothing anywhere, and none had a control. The one that found it put the probe
where the water reads its reflection: scene.frag's `reflectedLightAt`, with every pixel that reaches it tinted (the
control) and each way it can come back empty in its own colour. The patch was exactly the "every tap holds no
surface" colour: all nine texels of last frame's reflection image had depth 0 there.

**Cause.** `scene_ssr.comp` stores nothing for a texel whose capture depth is a character (`d <= 0`: characters are
neither hit nor mirrored from). The water then reads last frame's image through `prevViewProj`. While her silhouette in
that image matches this frame's, the hole lies under her and never shows. In this shot it doesn't match: the hole is a
wider version of her shape. That leaves the water with no reflection, and it takes the flat sky fill
(`waterSky` / `pleReflect`). Why that one frame's silhouette differs (a camera settle, or a pose step at the shot) was
not chased; in motion the same hole can show as a fringe behind a moving edge.

**Fix.** `reflectedLightAt` in scene.frag. When no tap holds the surface (`wsum` 0), it looks for the nearest texels
around the hole that do: rings of 8 directions at 3, 12, 27, 48, 75 and 108 half-size texels, with the same depth test,
stopping at the first ring that finds any. It costs nothing where the taps hold the surface, which is every water pixel
outside such a hole.

**Check (frame-locked, p10 vs p11, 4K SR):** the patch is gone in hairF3, and hairF2 and hairF4 are unchanged. At 1:1
the filled region reads as the falls' reflection, a little darker in one spot above her head. There is no edge where
the fill meets the surrounding water. Sheet: `.codex-research/rt-check/waterfall11/13_pond_patch_p10_vs_p11_hairF3_1to1.jpg`;
runs `wf11-bp-p10`, `wf11-bp-p11c`.

**The SR presets in motion.** These are frame-locked falls clips, 300 frames at `fixedtime 20` with every second frame
kept (25 fps), at 4K SR from p10 with the xenv coarse list. Preset M is the NGX default; K and E were set by
`r_dlssSrPreset`, and each log confirms its preset. The video is
`.codex-research/rt-check/waterfall11/12_dlss_sr_presets_M_K_E_falls_motion_share.mp4`: full frames on top, 1:1 4K
crops of her hair, the waterline and the falls below. It went to the owner to pick the default. The owner saw no difference between the three and picked **K** (2026-12-18): `r_dlssSrPreset` now defaults to K (build p12). Empty or 0 still gives NGX's default, M. Check: run `wf11-p12` logs "preset K" with nothing set, and DLSS SR takes 1.80-1.82 ms in the close-up; p11dbg4 runs with M in the same shot took 3.9-4.3 ms.

**Debugging notes for next time.** Put a diagnostic where the visible value is read, with a control tint, before
probing the passes that write it. And check which passes run (the `r_gpuTimes` line) before probing a mode.

Builds: p11 in `waterfall11/dll/` (p10 kept as the backup). The diagnostic builds p11b and p11dbg1-7, their runs, the
first p11's run and the clips' raw frames are in `.codex-trash/20261218-032549-wf11-patch/`, about 2.5 GB. The per-run
renderer copies, about 2.5 GB, are in `$XENJK_RT_DLLDIR/.trash-20261218-032549-wf11-patch/`.

### 11.26 Raster chasing the RT look: R0, R2 the scene in the water, R1 probe GI from our path tracer (2026-12-18, scene 24, build p13)

The raster lane of `docs/rendering-optimization-research.md` section 5, judged against `r_rt 1` at the falls with
`.codex-research/rt-check/waterfall11/work/r0.sh` (1440p, 4x MSAA, `fixedtime 20`; two views: stone, the spawn,
third-person; falls, `setviewpos -60 20 40 90`, `cg_fov 50`). The owner asked for features and quality checks, not
timings: the PC was shared, so every time below is rough.

**R0, the off-by-default effects.** Contact shadows, specular occlusion, micro shadows, multi-bounce AO and soft sun
shadows, each against a control with all five off and the RT shot of the same frame (`r0_cmp.py`, scored only where an
effect changes pixels). First scores followed shot order (the scene moves between shots), so each effect shot was
matched to the control and RT shot taken at the same frame. At the stone the effects touch 1.5-3% of pixels, at the
noise level of the saber and fireflies. At the falls each moves its pixels slightly away from RT (log-luminance error,
control to effect: specular occlusion 0.082 to 0.142, micro 0.196 to 0.214, multi-bounce 0.176 to 0.199, soft 0.206 to
0.242, all five 0.204 to 0.242). They are sun effects in a moonlit scene, so the xenv keeps them off. A daylit scene is
needed to judge them.

**R2, the scene mirrored in the water (`r_sceneWaterScene`, a look value, on in rt_waterfall's xenv).** The water
character mirror (`tr_watermirror.cpp`) now also draws the render scene. Its view is the eye mirrored in the water
plane, with the oblique near plane at the water, over the whole view at `r_sceneWaterSceneScale` (0.5) texels a pixel
into the existing target. No far cut applies.
- Draws (`vk_scene_draw_water_chars`): after the opaque depth, the cutouts' depth, the lit opaque (no depth writes, as
  the eye's lit pass) and the blends (the falls). Three new pipelines are made for the mirror's render pass
  (`sc.gdPipeWaterScene`). `push.eye.w` -1 keeps every screen-space image out of the mirrored shading, and scene.vert
  drops the soft cards (the mist and spray, `r_sceneBlendCoarseMaterials`; no visible change at the falls).
- The characters and their blades are drawn into it with the scene. The screen's reflection under a full mirror is
  covered, so without them her reflection and the saber's went missing.
- scene.frag `charMirrorAt`: away from any character (over 512 units), the ripple offset uses a 512-unit proxy along
  the view, and the mirror is sharp: no softening with distance. `r_sceneWaterScene 2` puts the screen's reflection
  first and the mirror under it.
- Stands down with the traced water (`vk_rt_water_reflect()`); the RT shot is unchanged (r2b vs r0, under 0.7% of
  pixels differ by more than 8, the saber and fireflies).
- Result: at the stone, the flat grey-blue sky fill becomes the dark pond with the red posts, the falls and the
  cliffs, close to RT. About 0.7-0.8 ms at 1440p on the busy GPU. At the falls the falls' reflection stays far fainter
  than RT's crisp streaks. In the mirror image there the coverage averages 0.65, so the water takes part of its flat sky
  fill. At scale 1 the streaks show, still faint. Not chased further; the cause is in the mirrored view's coverage of
  the blended sheet, not the water's shading.
- Untested on Beauclair and Watson, which is why it is a look value and not on by default.

**R1, probe GI baked by our path tracer.** No new format: the FF7 Rebirth `.xple` path (`r_scenePle`,
`vk_scene_ple.cpp`) takes a regular grid written as one environment with hierarchy 1, one bound a cell and no occluder
triangles. A synthetic file (red east, blue west, a strong +x lobe;
`waterfall11/r1/xple_synth.py`) confirmed the axes, the units and the matrix before any tracer code.
- The bake: `r_rtReference 3` with `r_rtProbeGrid "x y z spacing nx ny nz"` (rt_reference.comp `probeMain`). Eight
  texels a grid point; for each axis the mean of cosine-weighted paths (`rtPath`, `r_rtReferenceBounces` hits,
  emissive hits taken whole) is irradiance / pi in the raster's ambient units, before the exposure. A seventh texel
  holds the share of random rays meeting a face's back. 4 paths a texel a frame. `rt_dumpAccum NAME` writes it, and
  `tools/levelport/xple_bake.py` writes the pack. A point whose rays meet backs 30% of the time or more is left out of
  its cells. The file's sun is the bake's `r_sceneSun`, so the probes scale with it.
- The bake for scene 24: `-480 -320 -64 32 31 26 15` (12,090 points, 1,950 inside), 301 frames (1,204 paths a lobe),
  her far above the grid and the test fireflies off, `r_sceneSun` 0.55. Median light 0.016 against the look's flat
  0.03-0.075: the pond sits in a bowl under the bridge and cliff.
- The screen-space bounce (`r_sceneBounce`) no longer adds over the probes (`!pleOn`): they hold it.
- Result (log2-luminance error against the RT shot, mean absolute / bias): stone 0.829 / +0.573 flat, 0.615 / +0.119
  with the probes. At the falls it gets worse, 0.455 / +0.179 flat to 0.55 / -0.27: the cliff -0.40 and the fall sheet
  -0.31 too dark, the water better (bias +0.42 to -0.16). The reference tracer is no yardstick here: it traces no water
  surface and no mist.
- Limits: a point holds one colour and six intensities, so red from one side and blue from above blend. The probes are
  static (the drifting toro and characters are not in them).
- The falls' darkness (build p15): blends keep the flat ambient (scene.frag, `pleOn` needs `mode != 2`). The traced
  paths that bake the probes never meet a blend (the scene's blends are glass-only geometry in RT, `RT_MASK_GLASS`),
  and under `r_rt 1` the falls' sheet and mist are lit by the flat ambient too. Against RT, falls view: overall 0.55 /
  -0.26 to 0.42 / +0.10 (flat 0.46 / +0.18), the cliff beside the fall 0.41 / -0.40 to 0.13 / -0.10, the sheet 0.37 /
  -0.31 to 0.21 / -0.06; the stone 0.614 to 0.579. Stricter inside tests (a back share of 0.15 or 0.08 in place of
  0.3) changed nothing that matters. Sheet: `waterfall11/19_r1_probes_blends_flat_p15.jpg`.
- Superseded 2026-12-20 (Xen: the probes built as the technique is meant to work, not tuned to a map's look; map
  tweaks belong in the assets). Both rules above are gone, and the probe blend changed:
  - Blends sample the probes like every other material. A probe holds the light arriving at a point, whatever surface
    stands there; that the baking rays never met a blend says nothing about the light at it.
  - `r_sceneBounce` adds over the probes again. The screen AO removes the occluded directions' share of the probes'
    light and the bounce returns what the near occluders send from those directions (near field from the screen, far
    field from the probes), so nothing counts twice. `r_sceneAOMultiBounce`'s fit, which stands in for that same
    returned light, is no longer applied to the diffuse when `r_sceneBounce` runs.
  - The 8 corner probes are interpolated linearly as six RGB faces (irradiance adds linearly), not as the file's
    colour and intensities in log2 space (a geometric mean, darker between unlike probes). One probe evaluates as
    before.
  - The bake's missing occluders and coarse grid are filled in on the bake side (§11.27). Its finding that the real
    rock hides every corner of about 22% of surface points is met here: a hidden probe keeps a floor weight (1e-4,
    DDGI's minimum weight), so such a point takes the plain trilinear blend of its corners instead of the flat
    ambient; a visible corner still dominates.
- Delivery: the probe file is in the wf11 override pack (`waterfall11/work/zz__wf11_xenv.pk3`, with the xenv), so
  every run that loads it has the probes. The rt_waterfall scene pack itself does not carry it yet: the scene-25
  rebuild should add `maps/rt_waterfall.xple`.

**R2 follow-up, the reflection's look (build p16).** Xen asked to bring the water's reflection closer to RT.
- `r_sceneWaterSceneBlends` (default 0): the mirror no longer draws the blended materials. RT's reflection rays pass
  through blends (glass-only geometry), so the traced water mirrors the falls' opaque core: streaks with dark gaps. The
  raster mirror drew the blended sheets over it as an even bright veil, which also made the falls view's reflection
  faint. Log2-luminance error against RT over the lower part of the frame: stone 0.69 / +0.47 to 0.57 / +0.24, falls
  0.72 / +0.31 to 0.60 / -0.11. The falls view now shows the streaks (sheet `waterfall11/20_water_reflection_blends.jpg`).
- `r_sceneWaterSceneRipple` (default 1): the scene's reflection is bent by the whole rippled normal, figures included,
  in place of `r_sceneWaterCharsRipple`'s 0.25. Edges break up as RT's; 2 added little.
- Full resolution (`r_sceneWaterSceneScale 1`) looked nearly the same as 0.5 at 1:1
  (`waterfall11/21_water_reflection_halfres_vs_full_1to1.jpg`) and took the mirror pass from about 0.61 to 1.04 ms at
  1440p (busy GPU, medians of 58 frames), so 0.5 stays.
- Left: RT's ripples bend the reflection farther (broad wavy bands); ours uses a fixed 512-unit proxy distance.

**R4, contact-hardening sun shadows (`r_sceneShadowPcss`, degrees of the sun disk's radius; 0 off, a look value;
build p14).** In `sunCascade` (scene.frag), in place of `r_sceneShadowSoft`'s fixed grid. The cascade is bound only as a
shadow sampler, so the blocker search uses comparisons alone. Eight taps over the widest penumbra are each compared at
P's depth and again with P moved 32, 96 and 256 units toward the sun. A tap still shadowed there has its blocker
farther above, and the mean gives the blocker distance. The filter is the 16-tap grid over that distance x 2 tan(radius),
between 1.5 and 6 texels: wider steps left the bilinear taps' gaps as bands. Its cost is 32 comparisons more a lit
fragment. At night (scene 24) the moon's shadows barely show, so it was judged on the daylit scene 9 (low sun; the
frame-locked `waterfall11/work/r4day.sh`). The railing's shadow on the rock behind her, at 0.4 degrees as `r_rtSunRadius`:
sharp with it off; with the uncapped first version (r4a) far softer than RT and banded; with the cap close to RT's
softness and unbanded (sheet `waterfall11/18_r4_pcss_day_rail_1to1.jpg`). Not turned on in any xenv. The soft lantern
shadows of R4 are not done.

**Scene 25 (2026-12-19).** `scene-25/zz_rt_waterfall_scene.pk3` is scene 24's pack patched, not regenerated: its
`.xenv` now carries `r_sceneWaterScene 1` and `r_sceneBlendCoarseMaterials 7 8` (wf_spray, wf_mist), and it holds
`maps/rt_waterfall.xple` (the R1 bake `wf11-r1-bake2`, `xple_bake.py --grid "-480 -320 -64 32 31 26 15" --sun 0.55`).
Both XENV templates in `rt_waterfall.py` now list the two values; the `.xple` is still a manual step (bake, then add it to
the pack). The waterfall11 run scripts (`r0.sh`, `hair11.sh`, `falls11.sh`, `walk11.sh`) load scene 25 unless `SCENE=` says
otherwise; `r0.sh` adds the old override pack only with `XENV_OVERRIDE=1`.

**R3, moving casters in the light shadow maps (build p17).** `r_sceneLightShadowMovers` (look value, default 0): at load
the light shadow faces whose instance lists hold a drifting instance (`.xdrf`) are kept, and each frame they are drawn
again after the drift moved it (`Scene_MoverFacesFrame`, sharing `Scene_DrawFacesInFrame` with the streaming redraw).
Without it the load's draw keeps a drifting toro's shadow where it started. Here 6 of the 12 faces (the fall
uplights') hold a toro. Result: no visible change in this scene, frame-locked, on or off (0 pixels differ by more than 4
of 255, view south from the plunge), and the RT shot of that view shows no toro shadow either: the uplights reach 9 m
and face the fall, so the toro's shadows fall where almost none of their light arrives. It stays off in the xenv (it
would redraw 6 faces a frame for nothing). Characters are not scene instances and do not reach these maps; RT's
lantern shadow rays (`r_rtSceneShadows 1` against 0, same build) changed nothing visible in the stone or falls views
either, so neither half of R3 has a target in this scene. The RT reference shots (`wf11-r0-rt`, build p12) are
brighter on the fall than RT on build p16 with scene 25; later raster scores should be taken against a fresh RT shot.

**R5, refraction (build p18).** `r_sceneWaterRefract` (look value, default 0; the strength, 1 as water bends it):
before the eye view's scene blends the main pass is ended (its MSAA colour resolved), the opaque frame blitted at half
size into its own image (`vk.sceneRefract_image`, draw binding 44) and the pass resumed in `main_reload`, as the occlusion
and `r_rtShadeEarly` splits do (`vk_scene_water_refract`, called from `RB_DrawMainSurfaceRange`). The water then takes its
bed from that image where the refracted ray meets it (only the ripples' bend moves the lookup, up to 256 units under;
a lookup landing on something nearer than the surface takes the bed unbent) and covers it itself (alpha 1). Checked with
clear water (`r_sceneWaterClarity 10`): the red post's underwater part bends. At this pond's own clarity (0.8 m) the bed
hardly shows, so it changes under 1% of pixels, even at strength 8. Not in the xenv: the split reloads the MSAA
attachments for no visible gain here. It pays in clear, shallow water.

**R4, soft lantern shadows (build p19).** `r_sceneLightShadowSoft` (look value, default 0; the light's radius in units):
contact-hardening PCF for the scene's shadowed lights in `lightShadow` (the atlas only compares, so the blocker distance
is found by comparing again with the receiver moved 0, 16, 48 and 128 units toward the light, 4 taps each; then 16 taps
over the penumbra). Against RT it is worse, not better (falls 0.376 to 0.397 mean |Δlog2|, stone 0.530 to 0.540, at 30
units): RT traces its scene lights as points (`rtLightPoint`, no jitter), so their shadows are hard. Off; it matches
only if RT's scene lights get a size.

**Still open:** R3 for characters (figures have no depth path into the light faces). In this scene it has no target:
RT's lantern shadow rays change nothing visible, and the shadowed uplights do not reach Tifa. Fresh RT shots on p17
with scene 25: `wf11-rt17` (scores above are against it).

### 11.27 The probe bake's occluders and its coarse grid (2026-12-20, tools only)

The baked grid had no occluder triangles, so nothing weighted down a probe behind a surface (light through thin walls
and floors), and past the grid's edge (x +-480, y -320..480, z -64..384, against a garden walkable to about +-1130) the
ambient switched hard to the flat one. Both are filled in on the bake side; the file format and the renderer are
unchanged (`pleVisible` and the environment walk were already there).
- Occluders (`xple_bake.py --glb`): the level's opaque render triangles (no blends, cutouts or water, as the bake's
  rays), vertex-clustered at half the spacing and inset a quarter of it along the inward normal (`pleField` takes the
  shaded point on its own surface, unoffset, and the test skips only hits under 1e-6). A cell keeps, greedily, the
  triangles that block the segments the true surface (clustered at 1/8 the spacing) blocks, between its kept corners
  and from up to 24 surface points in it to each corner, less twice the clear segments they would block; never one that
  leaves a surface point with no corner in sight (the shader then falls to the flat ambient); at most 16 a cell
  (`--cap`; 8 segment tests each a shaded point). For scale, FF7R's Costa file has 66 occluders, at most 8 a bound.
- Fine grid, scene 24 glb and the existing `wfbuild-probes` dump: 5,135 triangles in 1,243 of 10,262 cells (mean 6.1, 38
  capped). Offline replica of `pleVisible` on the written file, 784 surface points by area against the full-detail
  mesh: of the probes behind a point's surface that the real geometry blocks, 51% still light it (100% before); 5.8% of
  the clear probes are dropped; 1.0% of points have no probe left (0% before). The real geometry blocks every valid
  corner of 22% of surface points (rock relief), so a faithful test cannot go further while a point with no visible
  probe falls to the flat ambient: the standard technique keeps a floor (DDGI's minimum weight, or the unweighted
  trilinear blend when all are hidden). That is a renderer choice, left to the probe sampling's owner.
- Coverage: a second environment, `-1152 -1280 -96 64 37 42 13` (20,202 points, 64 apart) over the collision's walls
  and the ground to the treetops, baked in the same `rt_check.py` run after the fine one (`rt_dumpAccum <tag>_far`, 400
  frames). scene.frag takes the first environment that holds a point, so the fine grid wins inside it and the coarse one
  lights the rest; the step at the fine grid's edge is now between two probe estimates, not probes to flat. A cell whose
  corners are all inside a solid is written as empty (-1), so the lookup moves on to the coarse grid.
- Not baked or looked at in the game yet: the two-grid file was checked with a synthetic coarse dump (it parses, every
  occluder range in its table). The next `rt_waterfall_build.py --probes bake` makes it.
- Baked and looked at (2026-12-20, `rt_waterfall_build.py --probes bake`, the generator's own level: 301 and 201 frames,
  about 20 s of game time; raster, 1080p, views wide `0 -720 150 90`, bridge `-520 -420 120 60`, falls `-60 20 40 90`):
  past the fine grid's edge the light comes on from the coarse grid with no visible step. The occluders above cut
  faceted, triangle-shaped patches into the bridge's underside: on a part thinner than the inset (the deck), a
  clustered triangle lies across the real surface, and the yes-or-no test cuts its edges into the light. A candidate
  that comes within an eighth of the spacing of the real surface (its corners, edge midpoints or centre against the
  reference mesh) is now dropped: 25,171 of the fine grid's candidates and 10,144 of the coarse grid's, leaving 1,470 and
  517 occluders. The patches are gone and the views otherwise match the bake without occluders. Raster GPU frame (one
  sample each, 1080p): 5.3-5.8 ms. At 3840 x 2160 (before this fix, one sample each, two runs at the wide view): raster
  with 4x MSAA 16.2 / 14.6 ms wide and 18.5 ms at the falls; RT with our denoiser and DLSS SR Performance
  (`r_renderScale 6`, `r_renderWidth 1920`, `r_renderHeight 1080`, `r_rtDlssRR 0`) 16.2 / 16.7 ms wide and 17.2 ms at
  the falls.
