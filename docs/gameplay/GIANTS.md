# Giant monsters

Map-scale creatures (the code calls them Kaiju: one organic, one mechanical) that sleep, wake, patrol, turn on the
nearest player, whip their tails, breathe a beam and can be cut by [Blade Mode](BLADE_MODE.md). They are set pieces a
level designer places and drives with targets, or fighters left to their own loop.

| Part | Path |
|---|---|
| Shared species, clips, flags | `codemp/game/bg_kaiju.h` |
| Server: entities, fight loop, collision, commands | `codemp/game/g_kaiju.c` |
| Client: drawing, foot plants, beam | `codemp/cgame/cg_kaiju.c` |
| Pack builders | `tools/kaiju/build_kaiju_pack.py`, `tools/kaiju/build_kiryu_pack.py` |
| Map entity files | `codemp/game/g_spawn.c` (`G_SpawnAddedEntities`) |

## Placing them

`misc_kaiju`:

| Key | Meaning |
|---|---|
| `species` | `gojira` (default) or `kiryu` |
| `scale` | model scale (defaults 58 and 35) |
| `angle` | facing |
| `mode` | `idle` (default), `block` (tail across the street) or `impaled` (pinned set piece) |
| `fight` | 1 (default): the fight loop below; 0: a set piece driven by `target_kaiju` |
| `wakerange` | 0: awake at once; else asleep until a player comes this close, it is hurt, or it is woken |
| `health` | default `g_kaijuHealth` |
| `path` | first `path_corner` of the loop it walks with nobody to fight |
| `targetname`, `target` | for `target_kaiju`; `target` fires when it dies or is sliced |

Spawnflag 1 HIDDEN: appears when used.

`target_kaiju` drives the named one (all of them without a `target`): `action` = `wake` (default), `fight`, `sleep`,
`roar`, `whip`, `block` or `kill` (a scripted defeat that fires its target).

Console (cheats): `kaiju [gojira|kiryu] ...` and `mecha` place one in front of you; add `fight` to start the fight
loop, otherwise it stays a passive set piece so scripted captures replay the same way.

## The fight loop (`G_KaijuFightThink`)

It wakes with a roar. With no player within `g_kaijuAggroRange` it walks its `path_corner` loop. Otherwise it turns to
the nearest player (a [giant pilot](GIANT_PILOT.md) counts at 0.35× distance) at 24°/s, 34 when enraged; walks in
when facing within ±50°; whips its tail under 62 × scale; breathes its beam at 40-240 × scale when facing within 14°
with a clear line; staggers after taking more than a sixteenth of its health in 1.5 s; and is enraged below half
health. It follows the ground within −20/+6 × scale of its placed height and pushes players out of its body.
`g_kaijuDebug 1` logs actions, 2 also beam ticks.

The packs append walk and breath clips after the death clip (`KAIJU_ANIM_WALK`, `KAIJU_ANIM_BREATH`); the client
plays foot plants (thud, dust, camera shake) and draws the beam to `origin2`.

## Adding entities to a map

`G_SpawnAddedEntities` reads `maps/<map>.addents` after the BSP's own entities (not for sub-BSPs) and prints
`<file>: N entities added`. Blocks use the `.map`/`.ent` text form with `//` comments:

```
{ "classname" "misc_kaiju" "origin" "1200 -340 64" "species" "gojira" "scale" "12" "wakerange" "2000" }
```

It works for any classname, so a pack can add giants, spawners or triggers to a stock or imported map without
recompiling it. A loose file in a home folder is outranked by a pk3 in that same folder.

## The packs

`build_kaiju_pack.py` and `build_kiryu_pack.py` build the two species' packs from model and animation files you
extract yourself; nothing ships with the repository. The [conversion
guide](../guide/characters-converting.md#ghoul2-and-md3-conventions) lists the Ghoul2 conventions they follow.

## Cvars

`g_kaijuScale` (58), `g_kaijuHealth` (2500), `g_kaijuAggroRange` (60000), `g_kaijuDebug` (0).
