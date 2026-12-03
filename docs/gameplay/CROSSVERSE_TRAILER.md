# Cross-Verse Trailer Systems — Architecture, Pipeline & Engine Notes

Working engineering notes for the real, playable, demo-recordable gameplay systems built on branch `feature/crossverse-trailer` (isolated worktree `<repo root>\.codex-research\wt-trailer`).

Everything documented here is live gameplay code (not cutscene fakes), runs in `xenjk` under `rd-vulkan`, records cleanly to `.dm_26` demos, and exports to 60 fps H.264 MP4s via xenjk's built-in FFmpeg exporter.

---

## 1. Workspace, Isolation & Build Layout

| Item | Path / Value |
|---|---|
| Active worktree | `<repo root>\.codex-research\wt-trailer` (`feature/crossverse-trailer`) |
| Main checkout (do not touch) | `<repo root>` (holds unrelated `rd-vulkan` / `levelport` work) |
| Installed game (read-only assets unless explicitly authorized) | `C:\xenjk-game\GameData` |
| CMake build tree | `<repo root>\.codex-research\wt-trailer\build\x64` (`Release`) |
| Built EVA asset pack | `<repo root>\.codex-research\eva-pack\zz_eva_unit01.pk3` |
| Captured showcase outputs | `<repo root>\.codex-research\eva-test\video-showcase\` and `video-blademode\` |
| Source EVA Battlefields assets | `<workspace>\exctractionD\eva\out\exp\PRJ\Content\Assets3D\...` and `...\exp2\PRJ\Content\Audio\SE` |

### Quick Commands

```powershell
# Rebuild EVA Unit-01 asset pack (.glm, .gla, .md3, textures, shaders, WAV SFX)
python <repo root>\.codex-research\wt-trailer\tools\eva\build_eva_pack.py --pk3 <repo root>\.codex-research\eva-pack\zz_eva_unit01.pk3

# Rebuild game + cgame DLLs (fast incremental, ~8s)
cmake --build <repo root>\.codex-research\wt-trailer\build\x64 --config Release --target jampgamex86_64 cgamex86_64 -j 8

# Rebuild rd-vulkan DLL (needed only when renderer / SPIR-V shaders change)
cmake --build <repo root>\.codex-research\wt-trailer\build\x64 --config Release --target rd-vulkan_x86_64 -j 8

# Isolated two-pass hidden captures (check >=20 GB free on C: and D:, muted via SDL_AUDIODRIVER=dummy)
python <repo root>\.codex-research\wt-trailer\tools\blademode_video.py
python <repo root>\.codex-research\wt-trailer\tools\eva\eva_video.py
python <repo root>\.codex-research\wt-trailer\tools\eva\eva_blademode_video.py
```

---

## 2. System 1 — MGR-Style Blade Mode (`3682e786a`, scaled for EVA in `6b544ad92`–`ddfaa56fc`)

### Files
- **Shared plane math:** `codemp/game/bg_blademode.h`
- **Server hit detection & slow-mo:** `codemp/game/g_blademode.c`
- **Client guide, camera, HUD & rigid-body chunks:** `codemp/cgame/cg_blademode.c`
- **Renderer 6-plane GPU clip + sear glow:** `codemp/rd-common/tr_types.h`, `codemp/rd-vulkan/tr_backend.cpp`, `codemp/rd-vulkan/vk_shade_geometry.cpp`, `codemp/rd-vulkan/shaders/glsl/{global.h,gen_vert.tmpl,gen_frag.tmpl}` (+ regenerated `spirv/shader_data_{1,2,3}.c`)
- **Automated tests / capture:** `tools/blademode_test.py`, `tools/blademode_video.py`

### How It Works
1. **Shared Plane Parity (`BG_BladeMode_PlaneAxes`):** Both server and client derive the exact world-space cut plane (`planeNormal`, `slashTangent`) from `(viewAngles, rollDeg)`:
   - `slashTangent = right * cos(rollDeg) + up * sin(rollDeg)`
   - `planeNormal  = up * cos(rollDeg) - right * sin(rollDeg)`
   - `0°` = horizontal `—`, `-35°` = downward diagonal `\`, `+35°` = upward diagonal `/`, `90°` = vertical `|`.
2. **Slow-Motion & Demo Sync:** Holding `+blademode` sets `EF_BLADEMODE` on the player and lowers server `timescale` (`g_bladeModeScale`, default `0.15` / `0.20` for EVA). Roll angle is synced so `.dm_26` playback reproduces the exact 3D glowing guide ribbon and aim angle.
3. **6-Plane Hardware Slicing (`RF_SLICE_PLANE`):**
   - `refEntity_t` carries a 64-bit pointer (`planesLo` / `planesHi`) to up to `MAX_SLICE_PLANES = 6` model-space clip planes `(nx, ny, nz, d)` plus `searWidth` and `searHeat`.
   - `gen_vert.tmpl` passes posed local position (`v_localPos`) to `gen_frag.tmpl`, which evaluates `dot(v_localPos, plane.xyz) - plane.w` for each active plane, discards `< 0`, and blends an incandescent orange-to-blood-red seared wound band near `0..searWidth`.
   - Crucially, passing `searWidth = 0, searHeat = 0` turns `RF_SLICE_PLANE` into a clean general-purpose mechanical clip plane (reused for EVA's Entry Plug sliding into the spine!).
4. **Recursive Multi-Slicing & Rigid-Body Halves (`bmHalf_t`):**
   - Every rendered player/NPC caches its exact `refEntity_t` per frame (`CG_BladeMode_CachePlayerRef`).
   - On `EV_BLADEMODE_SLICE`, `cg_blademode.c` duplicates the victim's Ghoul2 skeleton frozen at the exact pose, transforms the world cut plane into the frozen model's posed local space, and spawns two complementary halves (`+n` and `-n`).
   - While Blade Mode stays held, existing chunks remain suspended in slow-mo (`suspended = qtrue`). Subsequent cuts recursively test and split **existing chunks** (appending the new complementary clip plane up to 6 planes per chunk, incrementing `sliceGen` so a cut never re-slices its own children!).
   - Releasing `-blademode` drops all chunks under gravity with 3D angular tumble, floor bounces, blood sprays, and blood pools.
5. **Giant-Scale Support (`EVA Unit-01`):**
   - Range, aim plane width/depth, slash flashes, and chunk scale factor (`eventParm`) automatically scale by `max(iModelScale, G_EvaGetScale(ent))`.
   - Slice ray origin lifts to EVA's torso (`feet + 20 * scale`) instead of human eye height (`viewheight`).

### Controls & Cvars
- **Commands:** `+blademode` / `-blademode`, `blademode` (toggle), `blademode_angle <deg>`, `blademode_roll <delta>`, `blademode_cut [deg]`
- **Server cvars:** `g_bladeMode` (`1`: only while piloting the EVA; `2`: also on foot with a saber; `0`: off), `g_bladeModeScale` (`0.15`), `g_bladeModeRange` (`160`), `g_bladeModeDebug` (`0`)
- **Client cvars:** `cg_bladeModeCamRange` (`78`), `cg_bladeModeCamSide` (`20`), `cg_bladeModeTint` (`1`), `cg_bladeModeGuide` (`1`), `cg_bladeModeSearWidth` (`2.4`), `cg_bladeModeDemoScale` (`0.22`; set `5.0` during H.264 export!), `cg_bladeModeDebug` (`0`)

---

## 3. System 2 — Playable EVA Unit-01 & Anime Boarding Sequence (`b67d9de8c`–`783301376`)

### Files
- **Shared state, clip table & port math:** `codemp/game/bg_eva.h`
- **Server entity, boarding state machine, physics & Blade Mode hook:** `codemp/game/g_eva.c`
- **Client Ghoul2 rendering, giant lightsaber + trail, Beat A/B/C cameras, 3D LCL cockpit & audio:** `codemp/cgame/cg_eva.c`
- **Asset pack builder:** `tools/eva/build_eva_pack.py` -> `zz_eva_unit01.pk3`
- **Capture scripts:** `tools/eva/eva_video.py` (boarding + piloting), `tools/eva/eva_blademode_video.py` (EVA × Blade Mode)

### Asset Pipeline (`build_eva_pack.py`)
Converts extracted UE4 *Evangelion Battlefields* assets into a single self-contained `zz_eva_unit01.pk3`:
1. **Body (`models/players/eva01/model.glm` + `model.gla`):**
   - Reads `eva_001_001.psk` (keeps material 0 only = 19,470 clean tris; skips mat 1 knife and mat 2 anime outline shell).
   - Scales UE4 `157.2 cm` -> `64.0` JKA base units (`EVA_BASE_SCALE`, so `6.5×` = `416u`, `8.0×` = `512u` tall) with feet grounded at `Z = 0`.
   - Sorts tris by dominant bone and chunks into 27 GLM surfaces (`<= 850` verts, `<= 1700` tris, `<= 28` bone refs per surface — well under Ghoul2's 30-bone shader palette limit).
   - Packs **20 clips (773 frames)** from Battlefields `.psa` files into `model.gla`, with per-clip Z yaw centering so EVA faces `+X` world forward in every clip.
   - Adds 3 Ghoul2 bolt surfaces: `*r_hand` (on `JNT_Wrist_R`), `*entry_plug` (on `JNT_Chest_M` at the exact skinned circular dorsal port hole), and `*head_eyes` (on `JNT_Head_M`).
2. **Textures & Emissive Glow (`eva01.png`, `eva01_glow.png`, `shaders/eva01.shader`):**
   - Upscales albedo to 1024×1024 and composites crisp anime panel lines from the ILM alpha channel.
   - Extracts bright green stripes + yellow eyes into an additive emissive glow mask (`eva01_glow.png`).
   - Ships two shaders: `eva01_off` (dormant dark armor while parked / Beat A) and `eva01` (glowing eyes & neon-green stripes once activated in Beat C!).
3. **Supporting MD3 Props:**
   - `models/xenjk/eva/cockpit.md3`: Official Battlefields `SCN_001_001` NERV Entry Plug cockpit interior centered on the pilot seat (13 surfaces, 23,049 tris).
   - `models/xenjk/eva/entryplug.md3`: Slim anime-proportioned white `EVA-01` Entry Plug capsule (`11.5 × 0.98` base units, gold tail band, orange locking collar, amber open hatch).
   - `models/xenjk/eva/scaffolding.md3`: Procedural NERV launch gantry with 4 steel truss towers, two-tier hazard catwalks, stairs, shoulder restraint clamps, red warning beacons, and the coaxial olive-green `"1"` Entry Plug loader sleeve aligned straight down EVA's dorsal spine (`(-0.12, 0, 0.993)`).
4. **Audio (`sound/eva/*.wav`):** 11 official Battlefields SE clips converted to 22050 Hz PCM WAV (hatch, plug lock, cockpit CPU, alert, activate roar, saber charge, heavy footsteps, landing thud, giant saber swing, shutdown).

### Boarding State Machine & Entity Sync
EVA is a networked `ET_GENERAL` entity (`es->weapon == EVA_ENTITY_WEAPON_TAG (199)`) paired with an optional anchored gantry entity (`EVA_SCAFFOLD_WEAPON_TAG (198)`):
- `es->iModelScale`: 10-bit fixed-point scale (`scale * 50`, decoded `i * 0.02f`).
- `es->generic1`: `evaPhase_t`:
  1. `EVA_PHASE_PARKED`: Upright powered-down stance (`anm_ig_inactivity_v1.psa` `f=55..85`), dark shader, Entry Plug already extended & glowing amber inside the `"1"` loader sleeve.
  2. `EVA_PHASE_BOARD_LEAP` (**Beat A**, 2.2s): Pilot presses `+use`, shoots taut glowing wrist grapple cable straight up into the open hatch, hatch seals, and the white plug slides vertically straight down into the circular dorsal port (clipped cleanly at the socket rim by zero-sear `RF_SLICE_PLANE`).
  3. `EVA_PHASE_BOARD_COCKPIT` (**Beat B**, 2.1s): Full-screen interior cut-in inside `cockpit.md3` with isolated pilot Ghoul2 duplicate playing split-body base-JKA anims (`BOTH_SIT1` lower + `BOTH_CONSOLE1` -> `BOTH_VS_TURBO` upper) gripping dual control levers, while a depth-tested **3D undulating volumetric LCL liquid surface** + **36 3D glowing spherical oxygen bubbles** flood upward past the pilot + NERV sync HUD.
  4. `EVA_PHASE_BOARD_ACTIVATE` (**Beat C**, 2.2s): Low-angle hero camera outside gantry; eyes & green stripes flare, EVA rises upright (`anm_ig_inactivity_v1.psa` `f=90..150`), and the giant neon-green lightsaber ignites at `1250ms`.
  5. `EVA_PHASE_PILOT`: Full live player control (scaled run speed, jump height, footsteps/landing shake, giant lightsaber swings, and full MGR Blade Mode!). Local client uses `cg.predictedPlayerState` origin/yaw for zero snapshot jitter.
  6. `EVA_PHASE_EXITING` (1.4s): `+use` powers EVA down and ejects pilot cleanly beside EVA.
- `es->frame`: Current `evaClip_t` index (0..19).
- `es->time`: Phase start time (`level.time`).
- `es->time2`: Latest attack timestamp (triggers swing SFX and clean restart of consecutive Blade Mode slashes).
- `es->angles2`: `[0]` saber extend fraction (`0..1`), `[1]` horizontal speed, `[2]` attack combo index.

### Directional Blade Mode Slash Mapping (`G_EvaOnBladeModeCut`)
Measured in true world space along EVA's right-hand giant lightsaber tip trajectory:

| Aimed Blade Mode Cut | Clip Enum | Battlefields PSA | `yaw_fix` | Measured Screen Sweep |
|---|---|---|---|---|
| `0°` (`—` horizontal) | `EVA_CLIP_ATTACK1` / `2` | `WPS/KNF/anm_v01_wps_knf_attack1.psa` (36f) | `+10°` | `-2.1°` (level R->L, `tipX = +54.1u`) |
| `-35°` (`\` diag down) | `EVA_CLIP_ATTACK_DIAG_DOWN` | `WPS/CMN/anm_v01_wps_non_pollutionattack_st.psa` (41f) | `+7°` | `-26.0°` (`R=+64, U=-31`, rock-solid `±5°` forward body) |
| `+35°` (`/` diag up) | `EVA_CLIP_ATTACK_DIAG_UP` | `WPS/RPS/anm_v01_wps_rps_attack1.psa` (36f) | `-33°` | `+46.7°` (`R=-58, U=-61`, `tipX = +57.4u`) |
| `90°` (`\|` vertical) | `EVA_CLIP_ATTACK_VERT` | `WPS/KNF/anm_v01_wps_knf_attack3.psa` (36f) | `+13°` | `+78.1°` (`R=-14, U=-68`, true overhead chop!) |

### Controls & Cvars
- **Command:** `eva [scale]` (cheats; spawns parked EVA + NERV gantry; `+use` near EVA boards/ejects)
- **Map entity:** `misc_eva` — `scale`, `angle`, `cage` (0/1), `stand` (0/1); spawnflag 1 HIDDEN (appears when used)
- **Server cvars:** `g_evaScale` (`46.0`), `g_evaSpeedScale` (`2.2`), `g_evaJumpScale` (`2.0`), `g_evaScaffold` (`1`),
  `g_evaGiantMove` (`1`: the piloted EVA steps up 240 u and starts and stops with 0.3x ground acceleration and friction,
  via `EF2_GIANT_PILOT`, predicted on both sides; `0` for older captures), `g_evaBodyRadius` (`7.5` x scale: a Kaiju
  holds the piloted EVA this far outside its own body)
- **Client cvars:** `cg_evaCockpitCutin` (`1`), `cg_evaCamRange` (`460`), `cg_evaCamLift` (`240`), `cg_evaSaberColor` (`1` = neon green; `0`..`5` supported)

---

## 4. Hard-Won Engine Pitfalls & Lessons Learned

These are the sharpest OpenJK / Ghoul2 / `rd-vulkan` traps we hit during this work — keep them top-of-mind for Gojira and every future character/prop conversion:

### 1. Ghoul2 `identityMatrix` Is a `+90°` Z Rotation, NOT Identity!
- In `codemp/rd-vulkan/G2_API.cpp:2018` (`RootMatrix` -> `identityMatrix`):
  ```cpp
  { { 0, -1, 0, 0 }, { 1, 0, 0, 0 }, { 0, 0, 1, 0 } }
  ```
- Every Ghoul2 `.glm`/`.gla` model is rotated `+90°` around Z automatically at runtime (`-Y` model forward -> `+X` world forward; `+X` model left -> `+Y` world left).
- **Rule:** Author `.glm`/`.gla` models in **`-Y` forward, `+X` left, `+Z` up** (which happens to be UE4's native PSK/PSA orientation!). Do **NOT** pre-rotate them by `+90°`, or they will render `90°` sideways to the left.
- **Contrast with MD3:** `.md3` models (`scaffolding.md3`, `entryplug.md3`, `cockpit.md3`) do **NOT** go through Ghoul2's `identityMatrix` — they use standard Quake 3 **`+X` forward, `+Y` left, `+Z` up**.

### 2. `G2API_GetBoltMatrix` Applies an Extra `+90°` Column Swap in MP (`G2_API.cpp:2089`)
- Right before returning, `G2API_GetBoltMatrix` swaps column 0 and column 1 when `!gG2_GBMUseSPMethod`:
  ```cpp
  col0 = -old_col1;
  col1 =  old_col0;
  ```
- That's why every stock JKA saber/muzzle query (`cg_players.c:3526`, `cg_director.c:1090`) extracts **`NEGATIVE_Y`**, NOT `POSITIVE_X`.
- **Rule:** Build `*r_hand` tag triangles with `fwd_dir = -blade_dir` (so `old_col0 = -blade_dir` -> `new_col1 = -blade_dir` -> **`NEGATIVE_Y = +blade_dir`**), and always read `NEGATIVE_Y` in cgame.

### 3. Ghoul2 Bolt Surface Triangle Convention (`tr_ghoul2.cpp:2769`, `mdx_format.h:78`)
- `G2_ProcessSurfaceBolt2` hardcodes:
  - `MDX_TAG_ORIGIN = 2` -> `ORIGIN = pTri[2]`
  - `iG2_TRISIDE_SHORTEST = 2` -> `old_col0 = normalize(pTri[0] - pTri[2])`
  - `iG2_TRISIDE_LONGEST = 0` -> `old_col1 = orth(pTri[1] - pTri[0], old_col0)`
- **Rule:** Put the bolt origin at vertex `v2`, `v0 = origin + fwd * 1.0`, `v1 = origin + left * 2.0`. Putting origin at `v0` silently shifts the bolt and flips its orientation.

### 4. `G2API_GetBoltMatrix` Leaves Basis Columns Scaled by `scaleVec`
- Callers that pass `scaleVec = (6.5, 6.5, 6.5)` get scaled basis vectors back; using them directly in `VectorMA` or `refEntity_t.axis` multiplies offsets by `scale²` (`42.25×`!).
- **Rule:** Always `VectorNormalize` extracted axis vectors from `G2API_GetBoltMatrix` before multiplying by `scale`.

### 5. `MD3_MAX_VERTS = 1000` Silently Drops Oversized Surfaces
- `R_LoadMD3` silently discards any MD3 surface with `> 1000` vertices without crashing. Our first `scaffolding.md3` steel truss surface had 1,704 verts and rendered completely invisible.
- **Rule:** Auto-chunk procedural MD3 builders (`BoxBuilder` in `build_eva_pack.py`) to flush surfaces below ~820 verts.

### 6. Never Trust Animated Weapon Prop Bones Without Auditing Every Clip
- In Battlefields, `JNT_Weapon_R` is a weapon prop bone that flips 180° during knife combos (causing backhand/reversed blades mid-swing).
- **Rule:** Anchor weapon bolts on the physical anatomical wrist bone (`JNT_Wrist_R`) along `PinkyFinger1_R -> IndexFinger1_R` (thumb-out grip axis), and audit blade tip trajectories in Python across the full frame range of every clip before shipping.

### 7. Client Frame/Draw Timestamp Races Break Rapid Consecutive Animations
- `CG_Eva_Frame` (audio) and `CG_Eva_DrawEntity` (animation) both watch `es->time2`. Updating a single `slot->lastAttackTime` in `CG_Eva_Frame` caused `CG_Eva_DrawEntity` to miss rapid consecutive Blade Mode cuts.
- **Rule:** Keep `lastAttackTime` (audio) and `lastDrawnAttackTime` (Ghoul2 clip restart) completely separate.

### 8. Base JKA Caps `G_Damage` Against `CLASS_RANCOR` to 10 HP (`g_combat.c:4746`)
- Stock JKA clamps non-mouth damage on Rancors to `10` HP per hit, preventing one-shot Blade Mode cleaves on Mutant Rancors.
- **Rule:** In `g_blademode.c`, clamp `ent->health = 10` right before calling `G_Damage` on a lethal Blade Mode cleave so Rancors die and split cleanly on the first hit.

### 9. Smooth Slow-Mo H.264 Export Needs Inverted `cg_bladeModeDemoScale`
- `CL_VideoRecording` (`cl_main.cpp:2275`) computes output frame step from `cl_aviFrameRate * com_timescale`.
- **Rule:** During Pass 2 H.264 export (`cl_videoCodec h264`, `cl_videoGPU 1`), set `cg_bladeModeDemoScale 5.0` (the inverse of `0.20×`) so Blade Mode renders at true smooth 60 fps `0.20×` slow motion instead of choppy 12 fps.

### 10. `setviewpos` Takes Strictly 4 Args (`x y z yaw`)
- Passing a 5th pitch argument fails with a usage error and doesn't teleport the player.
- **Rule:** Use `setviewpos x y z yaw` followed by brief `+lookdown`/`-lookdown` or `+lookup`/`-lookup` waits in automated capture configs.

### 11. Avoid 2D Screen Overlays for 3D World Effects
- Using `CG_FillRect` for Beat B's rising LCL fluid looked flat and clipped awkwardly over the cockpit.
- **Rule:** Render true depth-tested 3D scene geometry (`R_AddPolysToScene` undulating liquid plane + 3D spherical bubbles inside the cockpit scene) so it properly occludes with the pilot and cockpit interior.

### 12. Visual Verification Discipline
- Never trust math diagnostics alone (`midYaw`, bolt printouts) — always visually inspect contact sheets AND full-res frames (`ffmpeg -ss ... -frames:v 1`) from the real rendered MP4s. A 2-second Python back-view skinning check vs in-game frame immediately isolated the Ghoul2 `identityMatrix` `+90°` double-rotation bug.

---

## 5. Current Status & Next Trailer Milestones

### Completed & Verified on `feature/crossverse-trailer`
- [x] **MGR Blade Mode** (`3682e786a`): 6-plane `rd-vulkan` GPU clip, seared/bloody wounds, recursive mid-air multi-slicing, rigid-body tumble & blood pools.
- [x] **Playable EVA Unit-01 + Boarding Sequence** (`b67d9de8c`–`bd56773f2`): Upright cage idle, NERV gantry scaffolding, open slim `EVA-01` Entry Plug + coaxial `"1"` sleeve + zero-sear GPU socket clip, Beat A grapple-in, Beat B active cockpit anims + true 3D LCL flood & bubbles, Beat C wake-up rise + giant saber ignition, Battlefields SFX.
- [x] **Blade Mode is the EVA's** (`3fb7ebfde`), **giants in a level and the Kaiju fight loop** (`97710188b`), **Kabuki dream chain** (`94cb88943`); EVA, Gojira and Kiryu packs installed as Install 140 (inert without these DLLs).
- [x] **EVA Unit-01 × MGR Blade Mode** (`6b544ad92`–`783301376`): Giant-scale aim plane & lethal cleave, corrected Ghoul2 `-Y` forward model space (back to camera, front to enemy), standard `NEGATIVE_Y` `*r_hand` bolt (rest blade pointing up & slightly left), 4 measured world-space directional slashes (`0°`, `-35°`, `+35°`, `90°`), luminous giant saber trail ribbon, verified under the Star Destroyer on `xenjk_showcase`.

## 6. Giants in a Level (`97710188b`, `94cb88943`)

### Placing giants: `maps/<map>.addents`
`G_SpawnAddedEntities` (`g_spawn.c`) reads `maps/<map>.addents` after the BSP's own entities (not in sub-BSPs) and
prints `<file>: N entities added`. Blocks use the `.map`/`.ent` text form, `//` comments allowed:
`{ "classname" "misc_kaiju" "origin" "x y z" ... }`. A loose file in a home dir is outranked by a pk3 in that same dir.

### `misc_kaiju` and `target_kaiju`
- `misc_kaiju`: `species` (gojira/kiryu), `scale`, `angle`, `mode` (idle/block/impaled), `fight` (default 1), `wakerange`
  (0: awake at once; else wakes when a player comes this close, or when hurt or used), `health`, `path` (first
  `path_corner`), `targetname`, `target` (fired on death or a Blade Mode slice). Spawnflag 1 HIDDEN: appears when used.
- `target_kaiju`: `target` = the Kaiju's targetname; `action` = wake, fight, sleep, roar, whip, block or kill.
- Console `kaiju` / `mecha` (cheats) accept a `fight` keyword; without it a commanded Kaiju stays a passive set piece
  so the capture scripts replay.

### Fight loop (`G_KaijuFightThink`)
Wakes with a roar; with nobody in `g_kaijuAggroRange` (`60000`) walks its `path_corner` loop. Otherwise turns to the
nearest player (an EVA pilot counts at 0.35x distance), 24 deg/s (34 enraged); walks in when within +-50 deg; tail
whips under 62 x scale; breathes (Gojira's atomic breath, Kiryu's Absolute Zero) at 40-240 x scale when facing within
14 deg with a clear line; staggers on more than maxHealth/16 in 1.5 s; enraged below half health. Ground follow is
clamped to its placed height -20/+6 x scale; players are pushed out of its body. `g_kaijuDebug 1` logs actions, `2`
also breath ticks. The packs carry `KAIJU_ANIM_WALK` and `KAIJU_ANIM_BREATH` after DEAD; cgame plays foot plants
(thud, dust, shake) and draws the beam to `origin2`.

### Kabuki dream chain (`tools/crossverse/`)
`build_dream_pack.py` packs `dream/maps/cp_kabuki.addents` and `dream/dream_kabuki.cfg` into
`zz_crossverse_dream.pk3`; `/exec dream_kabuki` loads it. A 12x Gojira patrols the main street (wakes at 2000 u), the
EVA kneels in its gantry to the west, Gojira's death brings a HIDDEN Kiryu, Kiryu's death announces 7th Heaven.
Kabuki's sky is about 1,250 u over the streets: too low for the destroyer or a skydive, so the drop leg needs a map
with a taller sky (or Kabuki rebuilt with one).

### The trailer: one Beauclair sequence (`tools/crossverse/trailer.py`)
`trailer.py <out> beau` records the whole dream as demos in one `w3_city` session (private homepath, the branch's
DLLs copied in, destroyer at `22527 125 8756 180`), then renders each with the engine's ffmpeg export:
b1 bow run, skydive and canopy (Jump opens it) - b2 web swing under the hull - b3 the flechette into a 58x Gojira
blocking the street, his roar - b4 boarding a 46x EVA (`nocage`) - b5 Blade Mode through a 35x Kiryu, Gojira out in
the bay beyond Blade Mode's reach - b6 the spear pins Gojira to the ventral hull - b7 Tifa below it.
`--render a,b` re-renders recorded demos with the current `RENDER` cameras (cgame changes apply without a re-record);
`--edit` cuts `EDL` with hard cuts and no cards until the end, brings each segment's game sound to one mean level,
lays a music bed under it, limits the sum and ends on the title card. Beats are timed in console waits, so a take
needs the machine to itself: GPU work beside it stretches every beat.

### Upcoming Trailer Beats
1. **Giant Kaiju ("Gojira")** (`bg_kaiju.h`, `g_kaiju.c`, `cg_kaiju.c` from `<repo root>\movie assets\PlayStation 3 - Godzilla - *`): Giant street-blocking tail collision, city destruction FX, and Blade Mode severable tail.
2. **Giant Saber-Spear Impale & Pin to Star Destroyer Hull:** Extend existing `SABER_SPEAR.md` mechanics to giant EVA scale so EVA can throw/impale Gojira and pin it onto the Star Destroyer hull with dripping blood.
3. **Star Destroyer Deck Pursuit + Skydive/Parachute + Heavy Shotgun Punch:** Tie into existing `PARACHUTE.md` / `bg_destroyer_deck.h` / CPM strafe-jump sequence and 7th Heaven finale.
