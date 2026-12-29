# Blade Mode

Hold a button to slow the game down, aim a cut plane with the mouse, and slice whatever the plane crosses into two
pieces that keep their pose, tumble and bleed. The cut is real geometry clipping in the renderer, not a swapped model,
so any Ghoul2 character can be cut along any plane, and a piece can be cut again.

![Blade Mode on duel1: six cuts through a stormtrooper](../media/blade-mode.gif)

`g_bladeMode` (server, default 1) decides who has it: 0 nobody, 1 only a pilot in the [giant](GIANT_PILOT.md),
2 also anyone on foot with a saber.

**Blade Mode needs cheats** (`devmap`, or `sv_cheats 1`), however it is started: its slow motion slows the whole server
and a cut kills in one hit. Without cheats `+blademode` only prints that it needs them.

| Part | Path |
|---|---|
| Plane math shared by server and client | `codemp/game/bg_blademode.h` |
| Server: slow motion, hit test, damage | `codemp/game/g_blademode.c` |
| Client: guide, camera, tint, the sliced pieces | `codemp/cgame/cg_blademode.c` |
| Renderer: model clip planes and the seared rim | `codemp/rd-common/tr_types.h` (`RF_SLICE_PLANE`), `codemp/rd-vulkan/tr_backend.cpp`, `codemp/rd-vulkan/vk_shade_geometry.cpp`, `codemp/rd-vulkan/shaders/glsl/{global.h,gen_vert.tmpl,gen_frag.tmpl}` |
| Localhost test and capture | `tools/blademode_test.py`, `tools/blademode_video.py` |

## How it works

1. **One plane on both sides.** `BG_BladeMode_PlaneAxes` turns the view angles and a roll into the cut plane, so the
   server's hit test and the client's guide agree exactly:
   `slashTangent = right·cos(roll) + up·sin(roll)`, `planeNormal = up·cos(roll) − right·sin(roll)`.
   Roll 0 is a horizontal cut, 90 vertical, ±35 the diagonals.
2. **Slow motion.** Holding `+blademode` sets `EF_BLADEMODE` on the player and drops the server's timescale to
   `g_bladeModeScale` (0.15). The roll travels with the player state, so a demo replays the guide and the aim.
3. **The cut.** A cut (attack while held, or `blademode_cut [deg]`) tests every player, NPC and giant within
   `g_bladeModeRange` (160, times the attacker's model scale) against the plane. A lethal hit sends
   `EV_BLADEMODE_SLICE`. Stock damage caps (for example the Rancor's 10 per hit) are bypassed for a lethal cleave so
   one cut kills.
4. **Clipping in the renderer.** A `refEntity_t` with `RF_SLICE_PLANE` points at up to `MAX_SLICE_PLANES` (6)
   model-space planes `(nx, ny, nz, d)` plus a rim width and heat. The vertex shader passes the posed model-space
   position to the fragment shader, which discards everything behind any plane and colours a band near the plane as
   a seared or bloody rim. With width and heat 0 it is a plain clip plane, useful on its own (the giant's boarding
   uses it to slide a capsule into a socket).
5. **The pieces.** The client keeps each drawn character's last `refEntity_t`. On a slice it copies the Ghoul2
   instance frozen in that pose, moves the world plane into the copy's posed model space, and makes two pieces with
   opposite planes. While Blade Mode is held the pieces hang in place, and a later cut can split them again: each
   piece adds its own plane (up to 6), and a generation counter keeps a cut from re-cutting its own pieces. On
   release they fall with tumble, bounce, blood spray and [pools](../gore.md).
6. **Giant scale.** Reach, the guide's size and the pieces scale with the attacker's model scale, and the cut's origin
   rises to a giant's chest (feet + 20 × scale) instead of eye height.

## Commands and cvars

- Controls while `+blademode` is held: the mouse aims the plane, `+moveleft` / `+moveright` roll it, `+attack` cuts,
  `+altattack` steps through the presets (0, +35, 90, -35). On foot the player stands still and these commands do
  nothing else (`BG_BladeModeHoldCmd`); a giant's pilot keeps its controls.
- Commands: `+blademode` / `-blademode`, `blademode` (toggle), `blademode_angle <deg>`, `blademode_roll <delta>`,
  `blademode_cut [deg]`. All need cheats.
- Server: `g_bladeMode` (1), `g_bladeModeScale` (0.15), `g_bladeModeRange` (160), `g_bladeModeDebug` (0).
- Client: `cg_bladeModeCamRange` (78), `cg_bladeModeCamSide` (20), `cg_bladeModeTint` (1), `cg_bladeModeGuide` (1),
  `cg_bladeModeSearWidth` (2.4), `cg_bladeModeDemoScale` (0.22, the timescale used while a demo plays it back),
  `cg_bladeModeDebug` (0).

## Recording it

The engine's video export steps its clock by `cl_aviFrameRate × com_timescale`, so slow motion records at a fraction
of the frame rate. For smooth slow motion in a video, play the demo with `cg_bladeModeDemoScale` set to the inverse of
the slow-motion scale (about 5 for 0.2).

## Limits

- Clipping is in rd-vulkan only; other renderers draw the pieces uncut.
- A piece is a frozen copy of the pose: it does not ragdoll.
- Six planes per piece.
