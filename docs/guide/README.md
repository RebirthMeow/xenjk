# From OpenJK to xenjk

xenjk is an OpenJK fork for Jedi Academy multiplayer. It runs JKSunny's Vulkan renderer (`rd-vulkan`), rebuilt
around characters and levels taken from modern games. This guide is for a developer who knows stock OpenJK, or a
derivative such as EternalJK, japro, TaystJK or JKSunny's fork, and wants either to follow xenjk as a whole or
to take one piece of it into their own tree.

Every chapter stands on its own and follows the same layout:

- **What it does**: the mechanism.
- **Take this piece**: the files to copy, the stock functions they hook, the cvars, the data formats and the
  build steps.
- **Do it yourself**: for the pipelines, the steps from a game you own to something that loads in xenjk.
- **Limits and open issues**.
- **Further reading**: the dated records underneath.

The records in `docs/` keep the full history, the measurements and the dead ends. The guide is the path through them.

## The pieces

| Chapter | What you get | Depends on |
|---|---|---|
| [renderer.md](renderer.md) | rd-vulkan as xenjk builds it: shader generation, the 32- and 64-bit builds, the renderer API additions, and the upgrades every map gets (sun cascades, reflection probes, SSAO, bloom, PBR material sidecars, DDS/BC7, MSAA with alpha to coverage) | an OpenJK tree |
| [characters-converting.md](characters-converting.md) | taking a character from another game you own to an installed JKA player model: skeleton fit, GLM/GLA, materials, hair chains, cloth, packs, the model menu, voices | Blender; the renderer for the PBR and hair parts |
| [characters-rendering.md](characters-rendering.md) | how xenjk draws and animates characters: Ghoul2 blending and joints, hair and cloth at run time, character shadows, self-shadow, contact shadows and AO, the texture pool, loading players without a hitch | [renderer.md](renderer.md) |
| [levelport.md](levelport.md) | the level pipeline every port uses (glTF to `.map` to our q3map2 to a pk3), and the render scene (`.xscn`) that draws dense levels beside a gameplay BSP | [renderer.md](renderer.md) |
| [night-city.md](night-city.md) | converting Cyberpunk 2077's Night City from your own copy, and what the engine, renderer and cgame needed for a city: streamed collision chunks, the 64-bit client, CP lights, grade, haze, traffic signals | [levelport.md](levelport.md) |
| [beauclair.md](beauclair.md) | extracting Beauclair from The Witcher 3: Blood and Wine from your own copy, and how xenjk renders it: vertex-blend materials, foliage, sun, distance shading | [levelport.md](levelport.md) |
| [rt-waterfall.md](rt-waterfall.md) | the waterfall garden, a night scene built entirely from this repository's generator and eight CC0 scans in one command, and the map rd-vulkan's ray-traced lighting is judged at | [levelport.md](levelport.md), rd-vulkan |
| [netcode.md](netcode.md), [projectile-lag-credit.md](projectile-lag-credit.md) | 125 tick and one input clock, lag compensation with the exact pose, missile credit (with a picture walk-through for server owners), scheduled self-pushes, the command budget, transport fixes, and the test bench (an impairment relay and a net readout) | an OpenJK tree; the pose rewind needs the Ghoul2 bone-state call |
| [audio.md](audio.md) | OpenAL Soft at run time, the maps' EAX room data as EFX reverb, HRTF (your own sounds left unfiltered), and software mixer fixes | an OpenJK tree |
| [bots-101.md](bots-101.md) | for players: the packaged Kejim match step by step, picking your role, making the bots easier, adding and removing them | the release zip and the Kejim map |
| [bots-how-they-think.md](bots-how-they-think.md) | what each Bot2 role decides in a CTF match: targets, shots, jobs, mines, Force | Bot2 |
| [bot2-strafe-jumping.md](bot2-strafe-jumping.md) | how the bots strafe jump: plotting a map from its collision, planning by time, the strafe angle, trying each hop in the game's own physics, and not falling | Bot2; `bot2_movecontrol.c` stands alone |
| [bot2-porting.md](bot2-porting.md) | adding the bots to another server mod, after the port to base_enhanced: files, name layer, hooks, what the forecast must match, checks | a CTF mod's game module source |
| [bot2-servers.md](bot2-servers.md) | running Bot2 on a server: the CTF bot-server options, FFA hunters on city-sized maps (`addffa`), the graph on large maps, and the localhost launchers | Bot2 ([source map](../../codemp/game/ai_bot2_README.md)) |
| [bspz.md](bspz.md) | BSPZ: a map's `.bsp` coded by prediction and zstd, decoded byte for byte at load (Beauclair 603 MB to 173 MB); readable only by xenjk | an OpenJK tree and `lib/zstd` |
| [dmpack.md](dmpack.md) | lossless compression for `.dm_26` demos (about 18% of their size on a real match collection, byte-for-byte unpack): a part-by-part tour of a demo file and how each part is predicted (player physics, angle grid, copies, encrypted spec info), what did not pay, the tool and the `.dmz` format | nothing: a standalone Rust tool |

```
             renderer.md
           /      |      \
characters-   characters-   levelport.md
converting    rendering       /       \
                        night-city.md  beauclair.md
```

The pipelines (character conversion, both level ports) are Python and Blender tools in `tools/`. They write files
that stock JKA formats or the renderer read, so you can run them against xenjk's engine or lift them alone.
The render-side pieces need `rd-vulkan`. A tree that only has rd-vanilla or rend2 can still take the gameplay BSPs,
the converted models without their PBR maps, and the engine and gameplay pieces listed below.

## Assets stay yours

The pipelines read game files from your own installed copy and write the results to your machine. Nothing converted,
neither a level nor a character, goes into this repository or gets published, and nothing in this guide needs one.
When a chapter says "your extraction folder", it means the folder where you unpacked your own copy.

## How xenjk keeps a piece liftable

These conventions run through the code. They are how you find the edges of a piece:

- **New files over edits.** A feature lives in its own files where it can: `g_tick.c`, `g_labs.c`, `cg_signals.c`,
  `cg_modelwarm.c`, `cg_xenanims.c`, `cm_chunk.cpp`, `sv_chunk.cpp`, `vk_scene*.cpp`, `vk_dds.cpp`,
  `tr_charshadow.cpp`, `bot2_*.c`. Stock files get short calls into them. A 2026-11-19 review moved several
  features out of stock files into their own to make them easier to take; each chapter's file tables name the
  result, and the review's Liftability sections (`docs/review/2026-11-19/`) say what is still tangled.
- **Hooks are marked.** A change to a stock file carries `xenjk` in a nearby comment (`// xenjk: ...`,
  `// tick: <area> (g_tick.c)` for tick independence). `rg -n xenjk <file>` lists a file's hooks, and
  `git log --oneline -- <file>` dates them.
- **One switch per feature.** Each feature has a cvar, and 0 brings back the stock behaviour wherever that is
  possible. [xenjk-cvars.md](../xenjk-cvars.md) lists every cvar xenjk added since the Vulkan import, with its
  default, flags and description. It is generated by `tools/cvar_list.py`, so regenerate it rather than editing it.
- **API additions are appended and advertised.** The module APIs (`cgameImport_t`, `uiImport_t`, the renderer's
  `refexport_t`) gain functions at the end of their `ext` structs. The engine announces them through a cvar, and the
  module checks for it before calling. For example, the cgame calls the player warm-up functions only when the engine
  sets `cl_cgameWarmApi` (`codemp/cgame/cg_public.h`). So a cgame built from xenjk still runs on an engine
  without the addition, and the reverse.
- **rd-vulkan was imported in one commit**: JKSunny's renderer at e4fe7581. Everything in `codemp/rd-vulkan`
  after that commit is xenjk's: `git diff e4fe7581 --stat -- codemp/rd-vulkan` sizes it, and
  `git log e4fe7581.. -- <file>` explains one file.
- **AI policy and shared kernels are split.** Under `codemp/game/`, `ai_bot2*` holds the bot AI's policy and its
  integration with the game, and `bot2_*` holds the reusable kernels; see the
  [Bot2 map](../../codemp/game/ai_bot2_README.md).
- **Generated files are generated.** Don't edit them by hand; edit their sources and rerun the generator:
  - `codemp/rd-vulkan/shaders/spirv/shader_data.c` (SPIR-V, `tools/renderer_spirv.py`);
  - the scene and cloth shaders (`tools/scene_spirv.py`, `tools/cloth_spirv.py`);
  - [`docs/xenjk-cvars.md`](../xenjk-cvars.md) (`tools/cvar_list.py`).

## Building

The build is OpenJK's CMake build with three more targets:

- **`xenjk.x86` / `xenjk.x86_64`**: the client under its own name, built beside `openjk.*`. An executable named
  `xenjk.*` is a "branded" binary (`Sys_IsBrandedBinary`, `shared/sys/sys_main.cpp`). It keeps its home in
  `fs_basepath`, so the 32- and 64-bit clients share one `base/openjk.cfg` and nothing goes to the user's
  profile folder.
- **`rd-vulkan_x86` / `rd-vulkan_x86_64`**: the renderer (`BuildMPRdVulkan`).
- **xenui** (`BuildXenUI`): RmlUi and FreeType inside the MP UI module.

One option trims the game module: `BuildGameLabs` (default ON) compiles the console-only measurement labs (the saber
lab and bench, the hit-coverage probe and the level-port trace checks, `codemp/game/g_labs.h`). Stock files call five
hooks in `g_labs.c`; with it OFF they do nothing and the lab commands are unknown. The level-port chapters' engine
traces (`levelcheck.py ... --engine`) need it ON.

xenjk builds every multiplayer target for Win32 and x64:

```
cmake -S . -B build_x64 -G "Visual Studio 17 2022" -A x64 -DBuildSPEngine=OFF -DBuildSPGame=OFF -DBuildSPRdVanilla=OFF
cmake --build build_x64 --config Release
```

Use `-A Win32` for the 32-bit build. The 64-bit client is the default because the converted levels and characters
press on the 32-bit address space: the Watson slice of Night City held 1.9 GB in the 32-bit client. The 64-bit modules are `*x86_64.dll`. They sit
in `base/` beside the 32-bit ones, and the 64-bit client, renderer and SDL2 sit in their own `bin64/` folder. How
the native test builds are bound and checked is in the
[verification reference](../archive/strafe-movement-2026-09-14/STRAFE_MOVEMENT_VERIFICATION.md).

## What else is in xenjk

The following pieces are outside these chapters. Each has its own document:

| Piece | Where | Read |
|---|---|---|
| Movement styles: `g_moveStyle` 1 = CPM, 2 = freestyle (CPM plus JKA acrobatics, Force costs nothing), human players only | `bg_pmove.c`, `bg_saber.c`, `g_active.c` (`STAT_MOVEMENTSTYLE`) | [xenjk-cvars.md](../xenjk-cvars.md) |
| Tick independence: game results the same at any `sv_fps`, one `g_tick*` switch per area | `codemp/game/g_tick.c`, `g_tick.h` | [TICK_INDEPENDENCE.md](../gameplay/TICK_INDEPENDENCE.md), [SABER_LAB.md](../gameplay/SABER_LAB.md) |
| xenui: RmlUi beside the stock menus; the player screen | `codemp/ui/ui_xenui*`, `lib/rmlui` | [xenui-agents.md](../xenui-agents.md) |
| Gore: blood drops and decals, pools, dismemberment, gibs, blade drip, footprints (`cg_gore`, `g_gore`) | `codemp/cgame/cg_gore*.c`, `codemp/game/g_combat.c` | [gore.md](../gore.md) |
| Blade Mode: slow-motion plane cuts that slice characters into pieces, clipped in the renderer; needs cheats | `bg_blademode.h`, `g_blademode.c`, `cg_blademode.c`, `RF_SLICE_PLANE` in rd-vulkan | [BLADE_MODE.md](../gameplay/BLADE_MODE.md) |
| A pilotable giant: board it, drive it, cut with it | `bg_eva.h`, `g_eva.c`, `cg_eva.c` | [GIANT_PILOT.md](../gameplay/GIANT_PILOT.md) |
| Giant monsters with a fight loop, and `maps/<map>.addents` for adding entities to any map | `bg_kaiju.h`, `g_kaiju.c`, `cg_kaiju.c`, `g_spawn.c` | [GIANTS.md](../gameplay/GIANTS.md) |
| Spear saber throw that pins a kill to the wall | `g_saberspear.c`, `bg_saberspear.h` | [SABER_SPEAR.md](../gameplay/SABER_SPEAR.md) |
| Skydive and parachute drops from an airship | `bg_chute.c`, `g_chute.c`, `cg_chute.c` | [PARACHUTE.md](../gameplay/PARACHUTE.md) |
| DLSS Super Resolution and FSR 1 upscaling, and single-sample hair coverage (all opt-in) | `codemp/rd-vulkan/vk_dlss*`, `shaders/glsl/fsr*` | [dlss-super-resolution.md](dlss-super-resolution.md) |
| Movie mode for recorded demos: kill cams, per-player models, name cards (`cg_movie`), and a recorder that turns demos into videos | `codemp/cgame/cg_movie.c`, `tools/movie/` | [tools/movie/README.md](../../tools/movie/README.md), [xenjk-cvars.md](../xenjk-cvars.md) |
| Video capture through ffmpeg | `codemp/client/cl_video.cpp` (`cl_video*`) | [xenjk-cvars.md](../xenjk-cvars.md) |
| Ports from base_enhanced and newjk, with their upstream snapshots | `docs/ports/*.json` | [base_enhanced.json](../ports/base_enhanced.json), [newjk.json](../ports/newjk.json) |
| Library loading (stock OpenJK) | | [libraries.md](../libraries.md) |

## Where the history is

- [docs/review/2026-11-19/](../review/2026-11-19/): the lane reviews (engine, game, cgame/ui, scene, shading,
  characters, resources, level-port tools) with each finding's status and the Liftability notes.
