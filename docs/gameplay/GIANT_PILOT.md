# Pilotable giant

A giant humanoid (the code calls it the EVA) parked on the map that a player boards with `+use` and then drives as
their own body: scaled run speed and jump, heavy footsteps that shake the camera, a giant lightsaber, and
[Blade Mode](BLADE_MODE.md) mapped onto the giant's own attack clips. Boarding is a short three-part sequence played by
the client from networked state.

| Part | Path |
|---|---|
| Shared state, clip table, port math | `codemp/game/bg_eva.h` |
| Server: entity, boarding states, giant movement, Blade Mode hook | `codemp/game/g_eva.c` |
| Client: drawing, saber and trail, boarding cameras, cockpit cut-in, sound | `codemp/cgame/cg_eva.c` |
| Pack builder | `tools/eva/build_eva_pack.py` |
| Localhost captures | `tools/eva/eva_video.py`, `tools/eva/eva_blademode_video.py` |

## Placing one

- Map entity `misc_eva`: `scale` (default `g_evaScale`), `angle`, `cage` (1: a maintenance gantry around it),
  `stand` (1: standing, else kneeling). Spawnflag 1 HIDDEN: appears when used. Maps can add it without a recompile
  through [`maps/<map>.addents`](GIANTS.md#adding-entities-to-a-map).
- Console `eva [scale]` (cheats) parks one in front of you.

## States

The giant is an `ET_GENERAL` entity marked by `es->weapon == EVA_ENTITY_WEAPON_TAG` (199); the gantry is a second
entity (198). Fields:

| Field | Meaning |
|---|---|
| `es->iModelScale` | scale × 50 (decoded × 0.02) |
| `es->generic1` | phase: parked, boarding (leap, cockpit, activate), piloted, exiting |
| `es->frame` | current clip (0-19) |
| `es->time` | phase start |
| `es->time2` | last attack time: restarts the swing clip and its sound |
| `es->angles2` | saber extension (0-1), horizontal speed, attack combo index |

1. **Parked:** powered down, dark shader, the entry capsule out and waiting.
2. **Boarding** (about 6.5 s): the pilot grapples up into the capsule and it slides into the back, clipped at the
   socket by a zero-width `RF_SLICE_PLANE`; an interior cut-in shows the pilot at the controls with a rising liquid
   surface and bubbles drawn as depth-tested 3D polys (`g_evaCockpitCutin` / `cg_evaCockpitCutin` skip it); the giant
   lights up, stands and ignites its saber.
3. **Piloted:** full control. With `g_evaGiantMove 1` (`EF2_GIANT_PILOT`, predicted on both sides) it steps up 240
   units and starts and stops with 0.3× ground acceleration and friction. The local client draws it at the predicted
   origin and yaw, so it does not jitter between snapshots.
4. **Exiting:** `+use` powers it down and sets the pilot beside it.

Blade Mode needs cheats. Its cuts pick one of four measured attack clips by roll (horizontal, the two diagonals, vertical) so the
saber's tip actually sweeps along the aimed plane.

## The pack

`build_eva_pack.py` builds `zz_eva_unit01.pk3` from a UE4 PSK/PSA character set you extract yourself
(`$XENJK_EVA_EXTRACT`); nothing ships with the repository. It writes the GLM and an own GLA (20 clips), body and
emissive shaders (dark while parked, lit when active), three MD3 props (cockpit interior, entry capsule, procedural
gantry) and the sounds. Surfaces are split to stay under Ghoul2's 30-bone palette. The [conversion
guide](../guide/characters-converting.md#ghoul2-and-md3-conventions) lists the Ghoul2 and MD3 conventions the builder
follows.

## Cvars

- Server: `g_evaScale` (46), `g_evaSpeedScale` (2.2), `g_evaJumpScale` (2.0), `g_evaGiantMove` (1),
  `g_evaBodyRadius` (7.5 × scale: a [giant](GIANTS.md) keeps the pilot this far outside its body), `g_evaScaffold`
  (1), `g_evaCockpitCutin` (1).
- Client: `cg_evaCockpitCutin` (1), `cg_evaCamRange` (460), `cg_evaCamLift` (240), `cg_evaSaberColor` (1; 0-5 are the
  stock saber colours), `cg_evaSpearCam` (1: a tracking camera for a giant [spear throw](SABER_SPEAR.md)).

## Limits

- One clip set, authored for this model; another giant needs its own clip table in `bg_eva.h`.
- Boarding and the cockpit cut-in are client-side presentation; other players see the giant's own animation.
