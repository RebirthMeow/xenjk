# Parachute drops

An arcade skydive and ram-air parachute, styled after the parachute drops in Final Fantasy VII Revelation's 2026
trailers: you jump out of an airship, fall belly-down, then fly a red arched canopy down into the map. The game isn't
out yet, so the handling is ours: forgiving and fast, not a canopy simulator.

## Playing

| | |
|---|---|
| `/airship` | board the drop airship (with `g_airship auto`; it circles the map; the map must have the sky for it) |
| Jump (on the ramp) | leave the airship into a skydive |
| `/skydive [height]` | start a skydive above where you stand (default 12000 u, capped by the sky) |
| | `/airship`, `/skydive` and `/destroyer` are teleports, so they need cheats (`devmap`, or `sv_cheats 1`) |
| any big fall | with `g_chute "enabled 1"`: becomes a skydive by itself (falling faster than 900 u/s with at least 900 u of air below). Off by default, so bots, benches and ordinary maps keep their falls |

**Skydive.** Belly-down at about 40 m/s. Steer with WASD relative to where you look. Holding W while looking
down puts you head-down in a dive, up to about 70 m/s. Jump opens the chute. If you don't, it opens by itself about
1400 u (37 m) above the ground.

**Canopy.** The canopy turns toward where you look. W speeds it up (and sinks faster), S brakes, and A/D slip
sideways. Jump cuts away into another skydive when there are at least 600 u of air below. Landing under the canopy
deals no fall damage.

Weapons are put away for the whole drop: the saber is holstered and attacks are blocked. The camera goes third
person and pulls back (`cg_chuteThirdPerson 0` keeps first person; `cg_chuteCamRange`, 220 by default, sets the
distance).

## Tuning

`g_chute` holds `key value` pairs over the defaults in `codemp/game/bg_chute.c`. It is a systeminfo cvar, so the
client predicts with the same numbers, and it applies at once.
Example: `/set g_chute "glideSink 180 turnRate 110"`.

| Key | Default | Meaning |
|---|---|---|
| `enabled` | 0 | 1: big ordinary falls turn into a skydive (jump off a tower). The airship and `/skydive` work either way |
| `enterSpeed`, `enterClear` | 900, 900 | how fast and how high above the ground a fall must be to become a skydive |
| `autoDeploy` | 1400 | the chute opens by itself with this little air below (0: never) |
| `bellyTerminal`, `diveTerminal` | 1500, 2600 | terminal speeds, u/s |
| `trackSpeed`, `trackRate` | 650, 1.4 | skydive horizontal speed and how fast it follows the keys (1/s) |
| `glideSpeed`, `glideSink` | 480, 230 | canopy, hands off |
| `fastSpeed`, `fastSink` | 720, 430 | canopy, W |
| `slowSpeed`, `slowSink` | 250, 120 | canopy, S |
| `slipSpeed` | 170 | canopy A/D slip |
| `turnRate` | 85 | canopy turn rate toward the view, deg/s |
| `openTime`, `flyTau` | 0.45, 0.30 | velocity time constants while the canopy bites, and once it flies (s) |
| `cutawayClear` | 600 | air needed below to cut away |

## The airship

`g_airship` (latched, so it applies from the next map; default `0` since the destroyer took its place in the sky)
chooses the path:
- `auto`: a circle over the map's spawn points, up to 14000 u (about 380 m) above the highest one and 900 u under
  the sky.
- `0`: no airship.
- `"cx cy cz radius lapSeconds"`: your own circle.

The server sets the path in use in `g_airshipPath`, a read-only systeminfo cvar. The ship's pose depends only on
time, so no entity is sent and every client draws it in the same place. Riders stand on the lowered stern ramp.
The ship has no collision: it is scenery that carries its riders.

## Web swing

The swing needs cheats (`devmap`, or `sv_cheats 1`), from the Use key as well as from the `grapple` command. Without them
Use does nothing special in the air.

Hold **Use** in the air and a web fires at the best anchor ahead and above you: rays fan out round where you look,
and the pick is the hit nearest the preferred rope length, straight ahead and 60 degrees up. Sky, walls facing you and
anchors with no room under them for an arc are skipped, so webs go to the buildings beside the street. Hold W to pump
along the arc, steer with the mouse, and push sideways with A/D. Keep holding Use to chain: past the top of an arc the
web lets go and the next one fires once you start falling. Let go of Use to drop with your momentum, or press Jump to
launch upward with a flip. Landing out of a swing deals no fall damage.

The feel follows Insomniac's Marvel's Spider-Man (and NetEase's Ananta, which previews say plays the same). The rope
is Jamie Fristrom's from Spider-Man 2 (his Envato Tuts+ article "Swinging Physics for Player Movement"): each step is
pulled back onto the rope's sphere and the velocity is rebuilt from the result. The rope only shortens, reeling in to
keep the bottom of the arc off the ground, and it passes through whatever comes between you and the anchor. Speed you
carry into a web, a dive included, turns onto the arc. If the arc runs into a wall you kick off it.

The anchor rides in `ps.lastHitLoc`, which every client already receives as `s.origin2`, so no engine change is needed.
The web line is drawn from the right hand.

| Key | Default | Meaning |
|---|---|---|
| `swing` | 1 | 0: Use does nothing special in the air; 2: also log why each web lets go |
| `swingRange`, `swingLength` | 2400, 900 | anchor search distance and the preferred rope length |
| `swingGravity` | 1.6 | gravity multiplier on the rope (snappier arcs) |
| `swingPump` | 600 | W acceleration along the arc |
| `swingMinSpeed`, `swingMaxSpeed` | 650, 1700 | a slow catch is tugged up to / the rope caps you at |
| `swingTug` | 2400 | the catch's tug along the arc (u/s²) while under `swingMinSpeed`; with gravity ~0.25 s from a standstill |
| `swingTurn`, `swingStrafe` | 90, 500 | heading follows the view (deg/s); A/D sideways push |
| `swingClear`, `swingReel` | 110, 450 | the arc's bottom stays this far over the ground; reel-in speed |
| `swingRelease`, `swingLaunch` | 160, 480 | upward pop on letting go; Jump launch |

## The destroyer

`g_destroyer` (latched, default `auto`; `0` none) parks a Star Destroyer high over the map. `auto` takes the map's own
place where it has one: `maps/<map>.destroyer` in a pack, one line `x y z [yaw]` like the cvar's (`//` comments).
Beauclair's (`zz_w3_city_ship.pk3`) parks the ship far out past the north lake and lower down, so that from the town's
roofs it is seen mirrored in the lake (`r_sceneWaterMirror`); a ship placed past the map's edge like that is scenery,
and `/destroyer` refuses when there is no world under its deck to drop to. Without one, `auto` puts its bow deck over the
middle of the spawns, 16,500 u (about 440 m) above the highest one or 600 u under the sky, whichever is lower
(Beauclair's sky box has no roof, so its hull's underside sits about 480 m up, twice the palace steeple's height), and `"x y z [yaw]"` places the model origin yourself (yaw in quarter
turns). The server sets the place in use in `g_destroyerPath` (read-only, systeminfo). `/destroyer` stands you on the
dorsal centre trench about 3,800 u short of the bow tip, facing it. Run to the tip, or off the side, and once you are
400 u (and less than 2,000 u) under the deck the fall becomes a skydive, whatever `g_chute enabled` says.

The ship is ~39,600 u (about 1.07 km; the canon one is about 1.6 km), so the bridge tower rises thousands of units
behind you and most of the hull runs far past the map. It is only drawn. The walkable part is the dorsal hull from
mid-ship to the bow, the hull's height sampled every 250 u (`codemp/game/bg_destroyer_deck.h`); each cell is two
sloped triangles over its corners, so you walk over the ridge and down the sides as on the drawn hull. Pmove clips
against them (each a 400 u deep prism) on both sides by wrapping `pm->trace` for the move, so prediction stays exact.
Only pmove sees the deck: missiles, items and corpses fall through it. Higher parts of the hull may rise through the map's
sky, where the sky stops you.

`tools/chute/make_destroyer.py SHIP.obj OUT --pk3 zz_xenjk_destroyer.pk3 --deck codemp/game/bg_destroyer_deck.h`
converts the model: it splits the mesh into MD3 parts under the renderer's surface limits and raycasts the deck grid
from the same triangles. No model ships with the repository: the pack is built from a model you supply.

## Files

- `codemp/game/bg_chute.{c,h}`: the states (`EF_SKYDIVE`, `EF_CHUTE`, `EF_AIRSHIP` in eFlags) and the predicted
  movement. Its hooks are in `bg_pmove.c`: `PM_ChuteUpdate` before the move, `PM_ChuteMove` in place of the air
  move, and `PM_ChuteLand` at the top of `PM_CrashLand`.
- `codemp/game/g_chute.c`: the cvars, the auto path, `/airship` and `/skydive`.
- `codemp/cgame/cg_chute.c`: the rider's pose, the canopy (opening and stow animations), the pack, the airship,
  sounds and the camera.
- `tools/chute/make_assets.py`: writes the pack (`zz_xenjk_chute.pk3`). Every model, texture and sound in it is
  procedural.
- `tools/chute/drop_test.py`: a scripted drop in the installed 64-bit client (hidden, muted, private home) with
  screenshots and `cg_chuteDebug` log lines.

## Reference

The design reference is the press screenshots of Final Fantasy VII Revelation, in RPGFan's gallery. Shot 007 shows
the canopy: a red ram-air wing of about nine puffed cells with a strong arch, its lines fanned to two risers, orange
toggles, and a grey rig pack. Shot 006 shows the belly-down freefall. Nothing from the game is used: the models,
textures and sounds are generated, and the airship is an original design (a gas envelope over a gondola with a stern
ramp), not the Highwind.
