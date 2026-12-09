# HUD anchoring on wide windows, 2026-12-09

Branch `claude/hud-anchor` (from master 3d332fda6). Owner approved the HUD-scaling plan on 2026-12-09, with
`con_scale 0` as automatic console text (UI-080). Ledger rows: UI-012..014, 030, 031, 035..042, 047, 050, 074, 080
(`docs/reconciled/ui-and-ergonomics.md`).

## What changed

**cgame anchor layer** (`codemp/cgame/cg_hudanchor.c`). cgame filters `R_DrawStretchPic`, `R_DrawRotatePic`,
`R_DrawRotatePic2`, `R_Font_DrawString` and `R_RenderScene` from its own copy of the import table (hooked in
`GetModuleAPI` and in the legacy `TranslateSyscalls`, before `cgDC` captures the picture call). A region of the HUD
pushes an anchor (left/centre/right by top/centre/bottom); while it is pushed a 640x480 point maps to
`dst + (p - src) * k` on each axis, with `kx = coef * cg_hudScale`, `ky = cg_hudScale` and
`coef = (640*H)/(480*W)` (at most 1) under `cg_hudAspect`. Strings get the renderer's `STYLE_ASPECT` and their scale
times `cg_hudScale`; 3D views (heads, flags) are moved the same way in window pixels. With nothing pushed, or an
anchor that works out as identity, every call goes straight to the engine, so nothing outside the anchored regions
moves. Inside an aspect anchor `CG_HudCharWidth`, `CG_DrawNumField` and the proportional drawer no longer narrow the
text themselves.

**Regions** (`cg_draw.c`, push/pop around the existing calls): simple HUD corner numbers (bottom left, bottom
right); the menu HUD **by each item's rect**, not the menu's (see deviations); vehicle HUD menus; weapon, inventory and
Force select with the icon background (bottom centre); the upper-right column (fps, timer, snapshot, team overlay,
radar, enemy info, mini scoreboard, powerups); lagometer and net readout (bottom right); votes (top left);
follow/warmup (top centre); centre print, crosshair names and ammo warning (centre); pickup item, holocron and
active-power icons, jetpack/cloak/e-web bars and flag status (by their side); chat (bottom left; it still wraps at 550
of its units, measured under the same anchor it is drawn in); the scoreboard and the intermission scoreboard (centre,
4:3, without `cg_hudScale`). In-world items (brackets, name tags, health bars over heads, the crosshair's position,
2D effects, Blade Mode/EVA layers) are unchanged.

**Crosshair and masks.** Under `cg_hudAspect` the crosshair and its Force corona keep their square shape (UI-040); the
binocular and Disruptor masks draw at 4:3 in the centre with opaque black side bars (UI-041); the crosshair adds
`cg.refdef.x/y` divided by the screen scale, so it stays centred below `cg_viewsize 100` (UI-042).

**Text.** `CG_Text_Paint`/`CG_Text_Width` use `STYLE_ASPECT` under `cg_hudCharAspect` outside aspect anchors (UI-030),
so chat, scoreboard and HUD-menu text keep their glyph shapes like the charset text did. Both proportional drawers
subtract the full width for `UI_RIGHT` (UI-047); the one stock caller, the HUD score line, now asks for `UI_CENTER`,
which is where the old `UI_RIGHT` put it, so HUD files keep their look. The messagemode `Say:` field draws console-size
characters in window pixels below the notify lines and its `widthInChars` is the number that fits across the window
(UI-074).

**Menus and cursor** (`codemp/ui/ui_aspect.c`). The UI module keeps the cursor as a float in window pixels: one raw
count moves `H/480` pixels across and down (the stock vertical speed) times `ui_cursorSpeed`; the stock 640x480
cursor is derived from it, xenui gets the window pixels through two new host calls (`CursorPixelX/Y`), the 40x40
cursor art keeps its shape, and the first menu opens with the cursor in the middle (UI-012..014). `ui_menuAspect 1`
filters the UI's own copy of the import table while `Menu_PaintAll` runs: everything but a whole-screen picture is
drawn at 4:3 in the centre, model views keep their vertical field of view, and the cursor maps back through the same
transform for hit tests. xenui draws through its own renderer interface and is not transformed.

**Console.** `con_scale` registers `0`, automatic: `max(1, round(vidHeight / 720))` (UI-080). Explicit values are
unchanged.

**XenHud v2 pack** (not installed): `.codex-research/hud-anchor-20261209/zzz_XenHud_v2.pk3`. The installed
`zzz_XenHud.pk3` puts ammo at 290 over health at 300, and health's `999` against armour at 360. v2 spaces the four
numbers 75 units apart, centred: force -420 to -462, ammo -350 to -387 (ammoinfinite -300 to -367), health 300 to
328, armour 360 to 403. Nothing else in the file changed.

## Cvars

| cvar | default | meaning |
|---|---|---|
| `cg_hudAspect` | `1` | HUD keeps its 4:3 shape and holds to the edges and centre; 0 = stretched (stock) |
| `cg_hudScale` | `1.0` | anchored HUD size about its edge, 0.5 to 2 (scoreboard and masks excluded) |
| `cg_hudMaxAspect` | `0` | edge items stay inside a centred region of this aspect; 0 = screen edges |
| `ui_menuAspect` | `1` | stock menus and the painted player screen at 4:3 (out of a game, whole-screen backdrops too, black sides); 0 = stretched |
| `ui_cursorSpeed` | `1.0` | menu cursor speed (1 = stock vertical speed, same across) |
| `con_scale` | `0` | 0 = automatic (new default); explicit values as before |

## Deviations from the brief

- **Menu HUD anchored per item, not per menu rect.** XenHud's `lefthud` and `righthud` items sit in the centre of the
  screen while the menus' rects are the corners, so anchoring by the menu rect would have thrown the numbers to the
  sides. Each drawn item (health, armour, force, ammo, saber style, score line, frame) is anchored by its own rect;
  `Menu_Paint` itself uses the menu rect. Items choose left/right only from the **outer quarters** (centre otherwise),
  since the centred number row is wider than the middle third.
- **Scoreboard and zoom masks ignore `cg_hudScale`** (aspect only), so a large HUD scale cannot push the scoreboard off
  the screen.
- **The cursor art is drawn at its own shape in both `ui_menuAspect` settings** (it is part of the cursor fix, not of the
  menu stretch), so a `ui_menuAspect 0` main menu differs from the baseline by the cursor's width on wide windows.
- **Ledger rows not edited.** `docs/reconciled` and its `ledger/` are untracked in master and not in this branch, so
  their status is left for the ledger tooling.

## Results (captures, 2026-12-09)

The worktree build's exe and renderer ran from `.codex-research/hud-anchor-20261209/bin` against the installed basepath,
with the built cgame/ui modules (and XenHud v2 for `cg_hudFiles 0`) staged in each run's private home; nothing was
installed. The owner cut the matrix mid-run (less testing): the defaults pass (`a1`) was taken at all five sizes for
both HUDs, and the `cg_hudAspect 0`/`ui_menuAspect 0` pass at 1440x1080, 1920x1080 and 2560x1080 (hudFiles 1) before
the stop; the cg_hudMaxAspect and cg_hudScale passes were not run. Before/after sheets (before = the baseline shots of
the installed build): `.codex-research/hud-anchor-20261209/sheet_b_tp_gun.jpg`, `sheet_c_scores.jpg`,
`sheet_f_mainmenu.jpg`, `sheet_e_player.jpg` (1920x1080 and 3840x1080, hudFiles 1 and 0).

- **Works:** at 32:9 the corner numbers, fps/timer and score line hold to the edges at their 4:3 size; the weapon bar
  and its name sit at 4:3 in the centre; the scoreboard is a 4:3 board in the centre; the Disruptor and binocular
  masks are 4:3 with black sides and a square crosshair; the `Say:` field is console-size text on one line that fits;
  the chat box keeps its shape. XenHud v2 shows force, ammo, health and armour apart at every size (the old pack drew
  ammo over health).
- **Fixed after the pilot:** the player screen's stage is a whole-window view (the renderer's stage passes need the full
  screen); narrowing it lost the figure. It now stays whole and the picker places the figure where the menus put its
  item (2087a6f32).
- **Owner decision (2026-12-09, review at 16:33 UTC, replacing the 16:22 "keep it stretched" choice): whole-screen
  menu backdrops are pillarboxed (680f4d9a6).** The stretched backdrop's edge glows (made to sit under the stock
  left/right frames) showed at the window sides, already at 16:9. Under `ui_menuAspect 1`, out of a game
  (`connState < CA_CONNECTED`), whole-screen pictures now map into the 4:3 area over black sides filled when the menus
  start painting. In a game they are overlays on the world and still fill the window, as does the player screen's
  backdrop; its 3D studio stage stays full-window. Main menu re-shot at 1920x1080 and 3840x1080 only
  (`hud_shots.py --menu-only`, variant `pbox`): no glows, a clean 4:3 menu with black sides; `sheet_f_mainmenu.jpg` is
  now before | stretched | pillarboxed at those two sizes.
- **Fixed (c80efdbd4): player screen at 32:9, the figure's feet over the "TIFA" name label.** The cause was not the
  figure's height. The stage's fit keeps the figure left of the menu's clear line and right of a left limit
  (`PICKER_FIT_LEFT`), both in 640x480 units, but compared the figure with them unmapped while the menus draw in the
  4:3 area, so on 32:9 it slid the figure far left. Both now go through `UI_MenuAspectX`. Re-shot at 1920x1080 and
  3840x1080 only (`hud_shots.py --player-only`, variant `fit`): the overlap is gone, 32:9 matches 1920x1080 in its 4:3
  area, and 1920x1080 is unchanged. `sheet_e_player.jpg` is now before | 2087a6f32 | c80efdbd4 at those two sizes,
  hudFiles 1 (the player screen does not depend on the HUD files).
- **Fixed after review (452f708f2): the stage's whole-window test.** `Picker_PaintStage` insets its view by one
  640x480 unit a side (x = 3 at 1920x1080, 6 at 3840x1080), so the exemption added in 2087a6f32 never matched and the
  stage was still narrowed into the 4:3 area. The test now allows two units a side, and the 3D studio stage stays
  full-window. c80efdbd4 is still right and does not double-correct: the narrowing kept the vertical field of view, so
  it cropped the stage's sides without moving anything in it. Re-shot (variant `stage`): the figure stands where it
  did with c80efdbd4 at both sizes, clear of the label.
- **Fixed after review (3797b2bcf): the cursor in the side margins.** It was clamped to [0, 640] after the inverse map,
  so anywhere outside the 4:3 area it hovered and clicked items touching x 0 or 640; it is now clamped to [-1, 641].
- **Fixed after review (4adbc35c1):** `HUD_RenderScene` clamps the view to at least 1x1 pixels, like `UIA_RenderScene`.
- **Fixed at the merge spot check:** the crosshair was drawn twice narrowed (13x34 px at 3840x1080, 39x51 px at
  1920x1080 with cg_hudScale 1.5) and sized by `cg_hudScale`: `CG_DrawCrosshairNames` runs the crosshair scan, which
  draws it, inside the centre anchor. The scan now runs before that push (`CG_DrawCrosshairScan`), so the crosshair
  is square, stock size and on its world point. The capture runs above never showed it: the installed config has
  `cg_drawCrosshair 0`.
- **For the merge with master (7d07cc042, cg_frametime.c, UI-093):** master calls `CG_FrameTime_Draw()` right after
  `CG_NetReadout_Draw()` in `CG_Draw2D`. Here those two calls sit inside `CG_HudAnchorPush( HUDA_RIGHT, HUDA_BOTTOM )`,
  so the merged line would land in the right/bottom anchor, although the overlay draws top-left (cg_frameTimeX/Y 4, 60).
  At the merge, give it its own `CG_HudAnchorPush( HUDA_LEFT, HUDA_TOP )` ... `CG_HudAnchorPop()` after the lagometer's
  pop.
- **Still open:** first-person saber shots are third person, as in the baseline (the saber forces it).
