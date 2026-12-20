# Moonrise at the waterfall garden (rt_waterfall)

`rt_waterfall` opens on a path of worn stones leading through silver grass to a moonlit pond. The pagoda and moon
frame the falls above the bridge. Below it, paper lanterns (toro nagashi) drift through the reflections. Walk forward
to the pond, follow the stepping stones under the bridge or cross the bridge and look back at the garden.
The original garden was the test scene for ray-traced lighting (`r_rt 1`) and raster lighting in
([renderer-raytracing.md](../renderer-raytracing.md) section 11).

The generator in `tools/levelport/rt_waterfall.py` uses `rt_waterfall_art.py` for geometry and materials,
`rt_waterfall_valley.py` for the landscape, moon, lamps and planting, `rt_waterfall_maple.py` for the trees
and leaves, and `rt_waterfall_pagoda.py` for the temple. It fetches eight CC0 scans from Poly Haven (below).
The BSP uses Jedi Academy's `yavin` sky. The render scene draws its own sky, clouds and textured moon.

The Hotaru version adds twelve koi, water lilies, fireflies, weathered bridge finishes and optional scanned
undergrowth. The scene pack with those scans is about 100 MB. Use the current rd-vulkan build for both modes.
Older builds leave the fish at their rest positions and limit the number of fireflies.

## Listening in the garden

The night garden has eight positional ambience loops. The main waterfall and each side cascade
have their own voices. Bubbles rise by the lilies, two canopies rustle independently, and insects
call from opposite sides of the approach. The game mixes these mono sounds as you move. There
is no score. The release films use the game's stereo mix with short crossfades at camera cuts.
For headphones, try `s_UseOpenAL 1`, `s_alHRTF 1`, `s_volume 0.5` and `s_musicvolume 0`.
Restart sound with `snd_restart` after changing the backend.

Two bronze wind bells hang from the stone lantern to the right of the approach and a lantern
bracket on the south rail of the bridge. To inspect them as a spectator, use `cg_fov 59` with
`benchcam 2 -488 51 66 1` or `benchcam -175 -4 131 67 0`. Use `benchcam off` to move again.

`rt_waterfall_furin.py` simulates each pendulum and its paper sail at build time. The resulting
47 and 53 second cycles play on the game clock. The clapper speed at contact selects a soft or
strong strike. There is no player or live weather input. `rt_waterfall_sound.py` generates the
ambient loops. The BSP contains the eight looping speakers. The scene pack contains all twelve
WAVs, the motion and the strike times. Both packs and a **current multiplayer cgame** are needed
for the full effect. Older clients play the loops but skip the timed strikes.

The optional `cue periodMs atMs x y z sound/path.wav` records in `maps/<map>.signals` schedule
one positional sound per cycle. A file without traffic lamps starts with `xsig 1 0`. Cues use the
same time as the scene animation, independent of the traffic signal time shift. A seek or a gap
of half a second or more skips missed sounds. To check the two compiled packs run
`python -I tools/levelport/check_waterfall_sound.py <bsp.pk3> <scene.pk3>`.

## Watching the pond

Walk to the first stepping stone and look down to the right. Two pairs of koi swim near the south bank.
The patterned white and red fish are Kohaku, the tricolours are Sanke, and the gold fish are Yamabuki.
`rt_waterfall_koi.py` builds the three skins and jointed meshes. The renderer reads each part's route from
`maps/rt_waterfall.xdrf` and transforms its body, forked tail and two pectoral fins on the game clock.
The garden bakes the koi's response to the current when generating the level. The fish do not react to players.

In a spectator view with cheats enabled, use `benchcam 9 -265 145 90 57` and `cg_fov 87` for
the full pond, or `benchcam -40 -220 87 90 58` and `cg_fov 77` for the south pair. Use
`benchcam off` to return to the free camera.

To watch the circulating water from the bridge, use `benchcam 10 136 58 86 23` and `cg_fov 83`.
The two lanterns nearest the falls move faster in the outflow and take a slower return path through
the lee of the rocks. The other seven drift in quiet water. Look for leaves spinning on tighter paths,
and the much shorter tethered motion of the stems, blossoms and pads along the bank.

`rt_waterfall_current.py` turns the velocity field into closed paths. It integrates travel time for
the leaves and rafts and smooths the rafts' turns. `rt_waterfall_school.py` samples the same field
along the koi routes and changes heading, speed, effort and bank near a jet. Each course repeats
on the game clock. There is no runtime collision solver. The water shader bends the surface normals
under moving leaves, lanterns and shallow fish. At each frame the renderer sorts these wake sources
into a 12 x 12 grid so a pixel only evaluates nearby objects. Up to 128 sources can affect the water.
The lights, raster geometry and RT instances use the same sampled poses.

Run `python -I tools/levelport/check_waterfall_current.py <path/to/zz_rt_waterfall_scene.pk3>` on the night
garden to check the compressed field, placement pivots, loop seams and motion against the current.
Filter the field's four channels separately when resizing. Premultiplying by foam coverage would erase
the velocity in clear water.

The new `xdrf 1` records are optional. Keep each record on a single line.

- `pond x0 y0 tileWidth z` defines the wake grid in game units.
- `course period count ...` gives uniformly spaced keys over one period, without duplicating the endpoint.
  Each key contains an XYZ offset and yaw, followed by roll and pitch for floating objects or bank and
  fin effort for koi. Angles are radians. Yaw takes the shorter arc between consecutive keys.
- `ride x y z part jx jy jz phase` binds an instance at its rest pivot to the most recent course.
  Part 0 carries a lantern light, 1 to 4 share a fish course, 5 is a tethered plant and 6 is a loose leaf.
  The wind bells also use part 5 for the same wake-free transform. Non-fish records use zero joint offsets.

The renderer still accepts the original eight-number lantern records. For legacy fish use
`swim x y z rx signedRy period phase part jx jy jz`. The first three coordinates must identify
a unique instance at its rest pivot. Subtract the final three coordinates to get the route centre.
Radii and offsets are in game units, period in seconds and phase in radians. The sign of the Y
radius chooses the direction. Parts 1 through 4 are the body, tail, left fin and right fin.
All four records share the same route, period and phase.

`rt_waterfall_lilies.py` makes the cupped pads, blossoms and buds. `rt_waterfall_finishes.py` supplies
the lacquer, cedar, bronze and granite. The scene pack includes `rt_waterfall/hotaru.tga` and
`shaders/rt_waterfall.shader`. The Vulkan renderer discovers shader definitions in `shaders/`.
The optional eighth number on `r_rtTestFireflies` sets a dynamic light budget. This map uses 78 insects,
with nine eligible to illuminate nearby surfaces. Each group flashes and drifts at its own pace.

## At the foot of the falls

For a low view use `benchcam 0 134 38 90 4` with `cg_fov 88`. To follow the currents from above,
use `benchcam 0 176 205 90 48` with `cg_fov 94`. The main curtain, both side cascades and both
rock shelves share their landing positions across three effects.

- `rt_waterfall_plunge.py` bakes a pond-wide flow field from the three water impacts. It bends
  the flow around the plunge rocks and fades it before the bridge. The water shader uses the
  field to move foam, roughen local reflections and carry wave crests into clear water.
- Short curved meshes give the breaking water height at all five landings. Their opacity falls
  toward the crest while the bubble texture moves through them.
- `rt_waterfall_spray.py` places mist, spindrift and ballistic drops using the existing GPU
  particle system. Use `r_sceneFx 0` to inspect the surface alone and `r_sceneFx 1` to restore spray.

Wakes affect reflections and refraction. They do not change collision height. Players do not generate wakes.
The water material's `lp_water.impact` names two glTF textures. The RGBA field uses the mesh UVs
for current XY, travel distance over six metres and aeration. The seamless bubble pattern uses
the ORM slot, with roughness supplied separately. The converter writes the field into the XWAT
detail slot and sets the foam band to -1. Other water materials keep the existing shore foam path.
Use the accompanying rd-vulkan build for raster and RT. After changing the GLSL, regenerate
`scene_shader_data.c` with `tools/scene_spirv.py` before compiling the renderer.

## Collision on the garden path

The collision BSP holds the bridge deck, a player clip along either rail, the pier posts and
footings, the abutments and the pond floor. The rails follow the arch and leave the openings
permeable to shots. `WF_RAILCLIP=0` reproduces older camera tests without rail collision.

`rt_waterfall_collision.py` uses the rendered terrain vertices for the bank and pond floor. It
adds vertices until the interpolated heights agree with the quarter-unit samples to within 1.35
game units. Triangular brushes extend down below the pond. Larger shoreline rocks use simplified
convex hulls fitted to extreme points of the stone and its moss cap. Tiny decorative rocks are
excluded. The resulting collision is an approximation, particularly at rock overhangs.

Use a fresh work folder for the BSP. A previous folder can reuse the old geometry. Run
`python -I tools/levelport/check_waterfall_collision.py <path/to/zz_rt_waterfall.pk3>` to test the
three screenpos reports, the bank under the crosshair, clearance down the deck and both rail stops
at nine positions. These are brush sweeps. For an in-game check, drop a player vertically from
above the recorded XY. A normal `setviewpos` launches the player forward at 400 units per second.

## Build it

```
python -I tools/levelport/rt_waterfall_build.py --work <new work dir> --out <new out dir> --probes none
```

Needs:

- Python 3 with numpy, Pillow and scipy (the generator), and the network once (the CC0 fetch).
- For the additional bank planting, set `WF_UNDERSTORY` to a directory containing the extracted Poly Haven
  2K glTF folder `fern_02`, including its BIN file and textures. Set this before
  building into a fresh work directory. Leaving it unset skips the extra ferns.
- `Q3MAP2`: q3map2 with this repository's patches ([levelport.md](levelport.md)). The BSP holds collision,
  spawns and ambient speakers (`gltf2map.py --no-render`). The render scene draws everything.
- `XENJK_GAMEDATA`: a Jedi Academy `GameData` (q3map2 reads the base shaders).
- The Moonrise preview uses the map's own ambient and local lights on raster to keep the 4K frame cost down.
  RT is available with the same packs. For the optional probe bake (the tool default, `--probes bake`), use an
  installed xenjk with rd-vulkan (`XENJK_RT_GAME`, its
  `GameData`), a GPU with ray queries, and `--dll` naming the renderer to bake with (default: the build tree's
  `rd-vulkan_x86_64.dll`). The bake runs the game hidden for under a minute (two grids: a fine one over the
  pond and bridge, a coarse one over the whole garden). `--probes none` skips it: the raster then lights the ambient
  flat instead of from the probes.

It writes two packs to `<out dir>`: `zz_rt_waterfall.pk3` (the BSP) and `zz_rt_waterfall_scene.pk3` (the render scene,
its look, the waterfall's flow, the drifts and the probes). Copy both into `GameData/base` and run `devmap rt_waterfall`
with `cl_renderer rd-vulkan`. Another renderer loads the BSP but draws nothing of the scene.

The steps, each skipped when its output is there (`--clean` rebuilds the generated parts and keeps the downloads):

| Step | Tool | Output |
|---|---|---|
| 1. CC0 scans | `rt_waterfall_fetch_cc0.py` | `cc0/<id>/{diff,nor_gl,rough}.jpg`, md5-checked; `cc0/credits.tsv` |
| 2. Material sets | `rt_waterfall_scans.py` | `assets-1024/<material>/{albedo,normal,rough}.png` |
| 3. The level | `rt_waterfall.py --out` (night: `WF_NIGHT 1`) | glTF, `.xenv`, `.xdrf`, `impacts.json`, the fall's flow colours |
| 4. Gameplay BSP | `gltf2map.py --no-render` | `bsp/zz_rt_waterfall.pk3` |
| 5. Render scene | `gltf2scene.py`, then `rt_waterfall.py --flow` | `scene/zz_rt_waterfall_scene.pk3` including `.xwat`, `.xw3b`, `.xfx`, `.xdrf`, spray textures and the firefly shader |
| 6. Probe GI | `rt_check.py` (`r_rtProbeGrid`, `r_rtReference 3`, `rt_dumpAccum`), then `xple_bake.py` | `maps/rt_waterfall.xple` in the scene pack |

## What the map sets

Its look is in `maps/rt_waterfall.xenv` (a scene environment: [levelport.md](levelport.md)). The values hold while the
map is loaded, and a cvar set in the console wins over its line:

- the moon (`sun`, from the north-east), the night sky and haze, the exposure;
- `r_sceneWaterScene 1` (the whole scene mirrored in the pond) and `r_sceneBlendCoarseMaterials` (the translucent
  sheets shaded once per 2 x 2 pixels on supported GPUs, with the opaque core at full rate),
- the toro's flames (`r_rtTestCandles`, one point a lantern, riding the drifting lanterns), the fireflies over the banks
  (`r_rtTestFireflies`, their glow `rt_waterfall/firefly`), and the game's dynamic lights dimmed to suit the scene
  (`r_sceneDlights 4`),
- with `r_rt 1`: sparse traced paths (`r_rtShadeSparse 1`).

The comparisons in the record were also run with `r_rtShadeFirefly 3`, the RT denoiser's clamp on single bright pixels.
Set it in the console to match them (default 8).

## Views

Use these `setviewpos` arguments in spectator mode after `devmap rt_waterfall`. The generator also writes
`src/cameras.json`. Older character checks assumed the stone as the spawn. For those checks, join the game
and run `setviewpos -60 20 40 270` before applying the third-person camera settings.

| View | x y z yaw | cg_fov |
|---|---|---|
| South path | -124 -615 54 80 | 90 |
| Approach | -160 -489 58 77 | 93 |
| Stepping stones | -165 -335 47 75 | 94 |
| Under the bridge | -60 14 18 86 | 80 |
| Bridge toward the garden | 0 112 155 265 | 85 |
| Bridge toward the falls | 0 110 172 90 | 90 |

## Credits

| Asset | Authors | Source | Used for |
|---|---|---|---|
| Rock Face 03 | Dario Barresi, Rico Cilliers | https://polyhaven.com/a/rock_face_03 | the cliff, dry and wet |
| Lichen Rock | Rico Cilliers | https://polyhaven.com/a/lichen_rock | warm rocks |
| Mossy Rock | Rob Tuytel | https://polyhaven.com/a/mossy_rock | rocks (moss, algae and wet bands generated over it) |
| Rock Boulder Dry | Dimitrios Savva, Rico Cilliers | https://polyhaven.com/a/rock_boulder_dry | stepping stones and their tops |
| River Small Rocks | Rob Tuytel, Rico Cilliers | https://polyhaven.com/a/river_small_rocks | the pond bed |
| Ganges River Pebbles | Amal Kumar | https://polyhaven.com/a/ganges_river_pebbles | the shore |
| Trident Maple Bark | Charlotte Baglioni | https://polyhaven.com/a/trident_maple_bark | maple bark |
| Pine Bark | Dimitrios Savva | https://polyhaven.com/a/pine_bark | pine bark |

All eight are CC0 1.0 (public domain), from [Poly Haven](https://polyhaven.com). The optional
[Fern 02](https://polyhaven.com/a/fern_02) is also CC0. `rt_waterfall_understory.py` places the ferns on the
banks.

The playable maples have branching roots that follow the local terrain and taper below it.
`rt_waterfall_maple.py` uses the trunk bark for the roots and a separate random stream for their
curves to preserve the canopies. Use `cg_fov 90` and `benchcam 140.38 -573.38 107.88 20.21 23.63`
to check the east maple from the camera of the earlier root report. The earlier roots had an exposed
cut face here. The small roots are decorative and the trunk retains its collision.

## Limits

- It needs rd-vulkan. It was made to show and test the renderer.
- The pagoda, upper ridge and distant forest are scenery beyond the garden's playable paths.
- If using probes, rebake after geometry or light changes. Earlier gardens' probes do not match this layout.
- The candle and firefly cvars are named `r_rtTest*` for history; they are map look values now and light the raster
  too.

## Further reading

- [renderer-raytracing.md](../renderer-raytracing.md) sections 11.18 to 11.26: how the scene grew, and every
  raster-against-RT comparison made at it.
- [levelport.md](levelport.md): the glTF to BSP and render-scene pipeline it is built on.
