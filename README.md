# xenjk


https://github.com/user-attachments/assets/b2815f48-83eb-4698-9d78-8ed18c2c7eb2


xenjk is a Jedi Academy multiplayer engine with a Vulkan renderer, a strafe-jumping capture-the-flag bot, and
import pipelines for high-detail characters and city-scale levels. It is shared as a resource: take the whole
thing, or lift the one piece you need into your own fork.

## A few things up front

**This is all AI-coded.** Everything xenjk adds was written by AI coding agents, directed and play-tested by one
person. It works, it is measured and reviewed, and it is still worth reading with that in mind.

**Bring your own agent.** xenjk wasn't written with a human reader in mind. The documentation is the agents' working
record (dated, dense, full of measurements and dead ends), there is no installer, and there is no support channel.
It is easiest to work with alongside a coding agent of your own: point it at the repository and let it do the
digging.

**One download, the rest from source.** The one prebuilt package is XenJK + Moonrise on the
[Releases](https://github.com/RebirthMeow/xenjk/releases/latest) page: the engine, the Vulkan renderer and the game
code built from the tagged commit, with Moonrise, a night waterfall garden built by this repository from CC0 scans,
a Bot2 capture-the-flag launcher and a few extras ([Download and play](#download-and-play)). Everything else you
build from source, with your own copy of Jedi Academy.

**Bring your own game.** You need your own copy of Jedi Academy: the download goes beside it and changes none of
its files. The import pipelines
are tools: they run on files you supply, on your own machine. They take real time and space: the largest level
recipe is **4+ hours of processing** and tens of gigabytes of disk, and the others are smaller but still more than
one click.

## What we have, and how you can use it

With those out of the way: here is what is in the box.

- **Renderer.** JKSunny's `rd-vulkan`, extended: sun shadow cascades, reflection probes, SSAO, bloom, PBR material
  sidecars, DDS/BC7, MSAA with alpha to coverage, a 64-bit client, and a render scene that draws dense modern levels
  beside a gameplay BSP. Every map gets the lighting upgrades, stock or imported. [Guide](docs/guide/renderer.md).
  - **4K without upscaling.** Beauclair's skyline aerial at 4K with MSAA 4 went from 57 fps to about 107: terrain
    LODs, the terrain's material as a virtual texture (`r_sceneTerrainVt`) and far terrain shaded once per 2 x 2
    block (`r_sceneTerrainVb`) ([how](docs/guide/beauclair.md#performance-at-4k)).
  - **Ray-traced lighting, opt-in.** `r_rt 1` traces sun shadows, dynamic lights and sabers, bounce light,
    reflections and refraction, denoised by its own filter or DLSS Ray Reconstruction; at 4K through DLSS Super
    Resolution Performance it runs about as fast as the raster at 4K with MSAA 4 on the
    [waterfall garden](docs/guide/rt-waterfall.md), a night scene built from this repository and eight CC0 scans in
    one command. The raster chases its look with baked probe GI from the same path tracer
    ([how](docs/renderer-raytracing.md)).
  - **Steady sun shadows through a day/night cycle.** `r_sunShadowStep 1` holds the cascades for a degree of sun
    and dissolves into the next set, so shadow edges no longer vibrate: flickering frames 216 of 540 to 0
    ([how](docs/guide/beauclair.md#performance-at-4k)).
- **Characters.** A pipeline from rigged models in other formats to JKA player models (skeleton fit, GLM/GLA,
  materials, packs) and the run-time side: Ghoul2 blending, hair chains, cloth, body springs and character shadows.
  [Pipeline](docs/guide/characters-converting.md), [rendering](docs/guide/characters-rendering.md).
- **Levels.** One pipeline for every level (glTF to `.map` to a patched q3map2 to a pk3), with streamed collision
  chunks for a whole city. [Pipeline](docs/guide/levelport.md), and two worked recipes: a
  [city](docs/guide/night-city.md) and a [town](docs/guide/beauclair.md).
- **Bot2.** A movement runner that builds a movement graph from a map's own collision, plans strafe-jump routes over
  it and checks every hop with the game's `Pmove` before leaving the ground, plus defenders that guard, chase and
  camp, and free-for-all hunters that chase with rockets across city-sized maps (`addffa`). In a CTF match the bots
  remember enemies they lost sight of, lay and avoid trip mines, hold fire when a teammate is in the way, cut the
  flag carrier off, and aim and turn with a person's errors and speed.
  [How they think](docs/guide/bots-how-they-think.md), [how they strafe jump](docs/guide/bot2-strafe-jumping.md),
  [adding them to another mod](docs/guide/bot2-porting.md), [server guide](docs/guide/bot2-servers.md),
  [source map](codemp/game/ai_bot2_README.md).
- **Netcode.** 125 tick with one 8 ms input clock at any frame rate; hitscan, melee and Force picks judged where
  the shooter saw the target, with the skeleton itself rewound; missile flight credited above a 33 ms round trip;
  your own rocket drawn at the click; your own splash scheduled so rocket jumps don't jerk at ping; a command
  budget against warping; transport fixes for split snapshots and rates; a net readout and a seeded localhost
  impairment relay to measure it all. The server-side parts work with stock clients.
  [Guide](docs/guide/netcode.md), and [projectile lag credit](docs/guide/projectile-lag-credit.md) with pictures.
- **Audio.** OpenAL Soft (opt-in, `s_UseOpenAL 1`) with the maps' own EAX room data played as EFX reverb on any
  sound card, HRTF for headphones (your own sounds left unfiltered), and fixes to the software mixer's voice stealing, clock, Doppler and WAV loading.
  [Guide](docs/guide/audio.md).
- **Loading.** Images read and decoded on worker threads (`r_imageThreads`), faster pk3 reads, and BSPZ: a map's
  `.bsp` coded by prediction and zstd, decoded byte for byte at load: Beauclair's map pack went from 603 MB to
  173 MB. BSPZ packs only load in xenjk ([BSPZ guide](docs/guide/bspz.md),
  [threaded images](docs/renderer-threaded-image-load.md)).
- **Demo compression.** `dmpack` packs a collection of match demos (`.dm_26`) to about 18% of its size, a quarter
  of what `xz -9e`, 7-Zip or zstd leave (about 71%), and unpacks them byte for byte, checked by SHA-256. A standalone
  Rust tool for archiving demo collections.
  [Guide](docs/guide/dmpack.md).
- **Client features.** Visual sound indicators ([docs](docs/SOUND_INDICATORS.md)), Ogg Theora cinematics
  ([docs](docs/THEORA.md)), and visibility cvars (`r_picmip_world_only`, `cg_enemyModel`, `cg_enemyColors`). The HUD
  keeps its 4:3 shape on wide screens, anchored to the edges and scalable (`cg_hudScale`, `cg_hudMaxAspect`), with
  4:3 menus and an automatic console size ([record](docs/ui/records/2026-12-09-hud-anchor.md)). Optional overlays
  show frame times with a graph (`cg_frameTime`), your inputs (`cg_inputHud`) and the connection (`cg_netReadout`).
  Steps ease by their measured rise in first person, demos and follow view (`cg_stepSmooth`), and the third-person
  model keeps its run through brief lift-offs instead of flicking into the jump pose (`cg_airAnimDebounce`).
- **Other.**
  - **Gore.** Client-side blood drops that splat on floors and run down walls, pools, body marks, dismemberment,
    gibs, blade drip and bloody footprints, with its art built by the repository's own tools; `cg_gore 0` turns it
    off ([docs](docs/gore.md)).

    <img src="docs/media/gore.gif" width="480" alt="A rocket kill throws limbs and blood, then a saber kill cuts a trooper apart (cg_gore 2)">

  - **Blade Mode.** Hold a button to slow time, aim a cut plane with the mouse and slice any Ghoul2 character along
    it. The renderer clips the model on that plane, so the pieces keep their pose, can be cut again and fall. It needs
    cheats (`devmap`) ([docs](docs/gameplay/BLADE_MODE.md)).

    <img src="docs/media/blade-mode.gif" width="480" alt="Blade Mode: six slow-motion cuts through a stormtrooper">

  - **A pilotable giant.** Board it with `+use` and drive it as your own body: heavy footsteps that shake the
    camera, a giant lightsaber, and Blade Mode mapped onto its own attack clips
    ([docs](docs/gameplay/GIANT_PILOT.md)).
  - **Giant monsters.** Map-scale creatures that wake, patrol, turn on the nearest player, whip their tails and
    breathe a beam, placed as set pieces or left to their own fight loop; `maps/<map>.addents` adds entities to any
    map without recompiling it ([docs](docs/gameplay/GIANTS.md)).
  - **Saber spear.** `g_saberSpear 1` turns the saber throw into a spear throw that pins a kill to the wall behind
    it ([docs](docs/gameplay/SABER_SPEAR.md)).

    <img src="docs/media/saber-spear.gif" width="480" alt="Saber spear: the thrown saber pins a stormtrooper to the wall">

  - **Skydives.** Jump out of an airship circling the map, fall belly-down, then fly a parachute down into it
    ([docs](docs/gameplay/PARACHUTE.md)).
  - **Movement styles.** `g_moveStyle 1` is CPM; `2` is freestyle, CPM plus JKA's acrobatics with Force costing
    nothing ([cvars](docs/xenjk-cvars.md)).
  - **Tick independence.** Game results stay the same at any `sv_fps`, one switch per area
    ([docs](docs/gameplay/TICK_INDEPENDENCE.md)).
  - **Stock fixes, measured.** Key presses timed to about 1 ms (`in_keyTiming`), other players' drawn lag the same
    at every frame rate (`cg_smoothClientsFPS`), and a Ghoul2 hit given to the nearer body (`sv_g2HitOrder`), each
    off by default ([record](docs/gameplay/records/2026-12-07-stock-fixes.md)).
  - **Upscaling.** DLSS Super Resolution (transformer preset K, DLAA, hair redrawn after the upscale) and FSR 1,
    both opt-in ([docs](docs/guide/dlss-super-resolution.md)).
  - **Movie mode.** Slow-motion kill cams, per-player models and name cards for recorded demos, a recorder that turns demos into
    videos, and in-game capture through ffmpeg ([docs](tools/movie/README.md)).
  - **xenui.** An RmlUi interface beside the stock menus, starting with a player screen
    ([docs](docs/xenui-agents.md)).

**Where to start.** [`docs/guide/`](docs/guide/README.md) is the path from a stock engine to xenjk, one chapter per
piece. Each chapter says what the piece does, which files to take and which stock functions they hook, how to run
its pipeline on your own files, and what is still open. [`AGENTS.md`](AGENTS.md) holds the working rules the agents
follow here; hand it to yours along with the chapter you care about.

All testing runs on localhost; nothing here connects to a live server. Bots run on the server and show as bots.

## Download and play

The [latest release](https://github.com/RebirthMeow/xenjk/releases/latest) has two zips, both xenjk
built from the release's commit, without DLSS, with a Bot2 capture-the-flag launcher and a few extras:

- `XenJK.zip` (about 24 MB): all you need to play, bots included.
- `XenJK-Moonrise.zip` (about 180 MB): the same with the Moonrise map ([how it is built](docs/guide/rt-waterfall.md)) and
  an extra player model.

Either goes beside your own Jedi Academy and changes none of its files. **Here for the bots?**
[Bots 101](docs/guide/bots-101.md) goes from the download to picking your role. `Bot2-Kejim.cmd` hosts the match in your
own game (a listen server).

[![Moonrise: the red bridge, the falls and the moon](docs/media/moonrise.jpg)](https://github.com/RebirthMeow/xenjk/releases/latest/download/Moonrise-Raster-720p.mp4)

A 41-second flythrough with sound, raster lighting: [720p, 10 MB](https://github.com/RebirthMeow/xenjk/releases/latest/download/Moonrise-Raster-720p.mp4)
or [1440p, 330 MB](https://github.com/RebirthMeow/xenjk/releases/latest/download/Moonrise-Raster-1440p.mp4).

You need:

- Jedi Academy (Steam, GOG or disc), updated to 1.01.
- 64-bit Windows 10 or 11 and a graphics card with a current Vulkan driver.
- The Microsoft Visual C++ 2015-2022 Redistributable (x64). Most PCs have it already; if the game says
  `MSVCP140.dll` or `VCRUNTIME140.dll` is missing, install it from Microsoft.

Then:

1. Unzip it into the folder that holds `GameData` (on Steam usually
   `C:\Program Files (x86)\Steam\steamapps\common\Jedi Academy`), so that `Moonrise.cmd` ends up in `GameData`.
   It adds `GameData\xenjk-bin` (the engine), `GameData\xenjk` (game code, packs, your settings) and three launchers.
2. Run `GameData\Moonrise.cmd` to start in the garden, or `GameData\XenJK.cmd` for the main menu.
   `GameData\Bot2-Kejim.cmd` starts a 4v4 CTF match against Bot2 on Kejim; it needs the community map `mp/ctf_kejim`
   in your `base` folder.

Lighting is raster by default. The zip's own
`README-XenJK-Moonrise.txt` lists the settings. To remove it, delete the two folders and the three launchers.

## Building

You need Windows, Visual Studio 2022 with the C++ workload, and CMake 3.21 or newer. There are two ways in.

**With the helper script.** From the repository folder:

```cmd
set JK_GAMEDATA=C:\path\to\Jedi Academy\GameData
build_and_install.bat
```

That builds the 64-bit client and lists what it would copy into your `GameData`, and where. Nothing is copied yet.
When the list looks right:

```cmd
build_and_install.bat install
```

Any file it replaces is moved to a `xenjk_backup` folder beside `GameData` first, so you can always put the old one
back. Add `win32` for the 32-bit client, `debug` for a Debug build, `theora` for Ogg Theora cinematics, or `clean`
to start the build folder over. The script ends by printing the command that starts the game.

**With CMake or Visual Studio directly.** `CMakePresets.json` has `x64` and `win32`:

```cmd
cmake --preset x64
cmake --build --preset x64-release
```

or open the folder in Visual Studio and pick a preset from the toolbar. The output is in `build\x64\Release`. Copy
it the way the script lists: the exe, `rd-vulkan` and `SDL2.dll` in `GameData\bin64` (32-bit: `GameData` itself),
and `cgame`, `jampgame` and `ui` in `GameData\base`.

Windows is the only platform built here.

## Repository map

| Path | What it is |
|---|---|
| [`docs/guide/`](docs/guide/README.md) | The guide, one chapter per piece |
| [`AGENTS.md`](AGENTS.md) | Working rules for coding agents in this repository |
| `codemp/rd-vulkan/` | The Vulkan renderer |
| `codemp/game/bot2_*`, `ai_bot2*` | Bot2: the runner's shared parts, and the AI and its hooks into the game |
| `tools/characters/`, `tools/hair/`, `tools/cloth/` | Character pipeline, hair chains, cloth |
| `tools/levelport/` | The level pipelines |
| `docs/` | Dated records: measurements, designs, reviews, dead ends |

## Credits

Built on [OpenJK](https://github.com/JACoders/OpenJK) and the original Raven Software / Activision source release.
The Vulkan renderer comes from JKSunny's work. Smaller pieces are ported from EternalJK, TaystJK, base_enhanced and
NewJK; each is attributed where it lands. Third-party libraries live in `lib/` under their own licences.

## License

GPLv2, as the source it is built on. See [LICENSE.txt](LICENSE.txt). Jedi Academy game assets are not included and
are not covered by this license. Games named in the documentation belong to their owners; xenjk is not affiliated
with or endorsed by any of them.
