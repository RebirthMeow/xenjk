# DLSS Super Resolution in rd-vulkan

The Windows x64 Vulkan renderer can reconstruct a lower-resolution world view on a supported NVIDIA RTX GPU. For a 3840 × 2160 display, these console settings select a 2560 × 1440 input and DLSS Quality:

```
r_renderWidth 2560
r_renderHeight 1440
r_renderScale 6
vid_restart
```

The display resolution is configured separately. Use `r_renderScale 0` followed by `vid_restart` to return to native resolution. DLSS uses a single-sample scene and preserves the saved MSAA setting for other modes. The console prints `NGX evaluated the main world view` after the first successful reconstruction. If the backend is unavailable, the console reports the fallback and the renderer scales the scene with bilinear filtering.

**Model.** `r_dlssSrPreset` (latched, applied at `vid_restart`) picks NGX's render preset. It defaults to `K`, the
first transformer model: at 4K it costs about half of `M` (NGX's default for Performance) with no visible difference
in the waterfall scene. `E` is the last CNN model and lighter still; an empty value or `0` leaves NGX's default.

**DLAA.** `r_renderScale 6` with the render size equal to the window runs DLSS at 1:1 (NGX's DLAA quality); before,
it needed a larger output.

**Hair after the upscale.** `r_hairAfterUpscale 1` (default) draws the characters' alpha-tested hair again after the
upscale, at the output's size with its own 4x MSAA, only over the characters' screen boxes (about 115 MB of
targets). `r_hairAfterUpscaleBias` and `r_hairAfterUpscaleMargin` tune it; 0 turns it off.

The renderer supplies jittered world color, scene depth, and camera motion to DLSS. It composites HUD changes after reconstruction. A map change, a large camera cut, or a discontinuity in rendering resets the history. The existing volumetric smoke path requires MSAA.

Every pixel gets camera motion by default, so DLSS treats independently moving objects as static. `r_dlssObjectMotion 1` adds per-object motion for Ghoul2 models such as characters, their bolt-ons and hair chains. It redraws them into the motion target with the previous frame's bone poses and placement. A pixel takes the model's motion when the model's depth matches the scene there, or when hair blended under `r_charHairCoverage` covers it. A model drawn for the first time, one not drawn in the previous frame, and one that moved more than 256 units keep camera motion, as do simulated cloth, gore marks, first-person models, MD3 models, particles, and animated water. With the setting off, or with DLSS inactive, nothing is allocated or drawn. Values 2 and 3 print diagnostics every 10 frames.

The setting is off because the measured scenes show no gain. With the camera panning and the pose frozen, the object motion matches the camera motion to within 0.001 render pixels. With the camera fixed and a character running past at about 60 render pixels a frame, the sky behind her was already within one brightness level of the empty sky without object motion. With object motion, the character's own pixels drifted further from a native 4× MSAA frame: a mean error of 3.65 levels against 3.03. A translucent copy of the ponytail one frame behind became more visible, though the hair-coverage change reduced it. With the camera following her, the two modes matched within noise: 4.64 and 4.65 levels on the moving edges. Static frames do not change.

## Measured on an RTX 3080

Beauclair's skyline at 3840 × 2160, one aerial shot, each run's median frame time as FPS:

| Mode | FPS |
| --- | --- |
| Native, 4× MSAA | 57 |
| FSR 1 from 2560 × 1440 (`r_renderScale 5`), 4× MSAA | 70–72 |
| DLSS Quality from 2560 × 1440 (`r_renderScale 6`) | 71–88 |

The DLSS evaluation itself took 2.1–2.6 ms. Distant windows and roofs kept more detail with DLSS than with FSR 1.

DLSS runs the scene at one sample, which turns alpha-tested hair cards ragged. `r_charHairCoverage 1` (default 0;
see [characters rendering](characters-rendering.md)) adds a fringe pass for single-sample character hair. Across 13
matched frames of a moving character, the median brightness error in the hair against native 4× MSAA fell from 12.1
to 2.8 levels (0-255) at native 1× and from 12.3 to 2.9 under DLSS; fine strands stay softer under DLSS. It costs
0.12 ms for a full figure and 1.03 ms for a face close-up under DLSS (0.16 and 2.28 ms at native 4K 1×). Slow pans
flicker less in the bangs, and in a moving shot 99% of the sky more than 10 output pixels behind the silhouette was
within 0.8 levels of the empty sky. These are measurements, not a recommendation: whether the hair pass reads better
in play is still to be judged in game.

## Building the optional backend

Configure the x64 MSVC build with `-DXENJK_DLSS_SDK=<absolute SDK directory>` and build the `rd-vulkan_x86_64` target. The build copies the release `nvngx_dlss.dll` beside the renderer. The default build works without the SDK. This integration uses the [NVIDIA DLSS SDK at revision 9981c635](https://github.com/NVIDIA/DLSS/tree/9981c6350dc58c0ce21f024fd65e31e851c31689).
