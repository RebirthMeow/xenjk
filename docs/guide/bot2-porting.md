# Adding the bots to another mod

How to put Bot2, the CTF bots that strafe jump, in another Jedi Academy server mod. It follows the port we made to
base_enhanced, a mod with its own older code base, its own Force rules and its own server settings. Anything closer
to OpenJK (EternalJK, japro, TaystJK) needs less than what is here.

**Versions.** The port was made from xenjk's bots as they are in this repository on 2026-12-29 (`13ac6e046`; the bot files differ
only in comments) onto base_enhanced `5a4dc00` (2026-12-23). If you read this much later, check the names below against the code.

What the bots do is in [How the bots think](bots-how-they-think.md), how they move in
[How the bots strafe jump](bot2-strafe-jumping.md), and the settings in [Bot2 servers](bot2-servers.md).

## What it does

The bots live in the server's game module only. Players need no client mod, and nothing in the engine, renderer or cgame changes.

Three ideas made the port small enough to keep up to date:

1. **The bot files stay copies.** They aren't rewritten for the other mod. A small layer of names, included before each
   of them, makes the other mod's functions look like xenjk's.
2. **The hooks are applied by a script.** It starts from a clean checkout of the mod and refuses to run if a line it expects is
   missing or appears twice. Moving to a newer version of either side is then running it again and fixing what it names.
3. **Behaviour differences are fixed in one place:** the forecast, which plays the game forward in the bot's head and so has to follow
   the other mod's rules exactly.

The third is the real work; the first two are mostly names. If the third is skipped the bots play badly, without any error.

## Before you start

- **A dedicated server**, or `bot_moveListen 1` on a listen server. The strafe searches only run there.
- **The mod's game module as C source**, with OpenJK-style or original `trap_` engine calls.
- **CTF.** The runner and defenders need flag stands. The Free For All hunters need more hooks (below).
- xenjk's code is GPLv2, like OpenJK's. A mod that ships it must be able to publish under the same licence.

## Step 1: copy the files

From `codemp/game/`: every `ai_bot2*.c/.h` and `bot2_*.c/.h`, except these two pairs:

| Leave out | Why |
|---|---|
| `bot2_commands.c/.h` | client commands that draw the navmesh |
| `bot2_present.c/.h` | `bot_smoothShow`, which needs hooks round every engine call; optional |

Also copy the headers `g_navmesh.h` and `g_tick.h`, which the bot files include. You don't need the navmesh itself. Keep all of it in its own folder,
so the copies can be replaced as a whole.

Then the bots themselves, which `addbot` looks up by name:

- [`kejim_runner.bot`](../../tools/fixtures/strafe_play/kejim_runner.bot) and
  [`kejim_defender.bot`](../../tools/fixtures/movement/defender/kejim_defender.bot) go in `scripts/`;
- [`kejim_runner.jkb`](../../tools/fixtures/strafe_play/kejim_runner.jkb),
  [`kejim_base.jkb`](../../tools/fixtures/movement/defender/kejim_base.jkb) and
  [`kejim_defender.jkb`](../../tools/fixtures/movement/defender/kejim_defender.jkb) go in `botfiles/`. Keep their CRLF line endings. With LF the game
  doesn't find the bot's settings and gives it default Force powers and no saber, with only a console line: "Personality file contains no
  GeneralBotInfo group".

The names matter: `Runner_v2`, `Defender_v2`, `Chaser_v2`, `Camper_v2` and the second set (`Runner2_v2` and so on) are how a bot gets its role.

## Step 2: the name layer

Force-include one header before every bot file (`/FI` in MSVC, `-include` in GCC and Clang). It includes the mod's `g_local.h` and `ai_main.h`, then
supplies what is missing. **An OpenJK-based mod skips the first row and has most of the second.** The table is what base_enhanced lacked, not a
complete list: names the linker can't find show the rest for your mod.

| Missing | What we gave it |
|---|---|
| The `trap->` function table | a struct with the calls the bots use, each pointing at the mod's `trap_` function |
| Renamed cvars and functions | `#define`s: `sv_cheats` to `g_cheats`, `dedicated` to `g_dedicated`, `dmflags` to `g_dmflags`, `g_jediVmerc` to `g_trueJedi`, `Q_vsnprintf` to `vsnprintf` |
| `level.gametype` | a new last field in `level_locals_t`, set from `g_gametype` at init and every frame |
| `Rand_State()` | one line in `q_math.c` returning the generator's state, so a rollout can put it back |
| `G_TickNominalFrameMsec()` | the game frame in ms: `1000 / sv_fps` times `timescale` |
| `G_Kill()` | the mod's /kill |
| Four navmesh calls | stubs returning 0 (`NavMesh_GetNextWaypoint`, `...Ex`, `NavMesh_GetPath`, `NavMesh_OffMeshConnection`); run with `bot_navmeshOff 1` |
| `BE_FixDuration`, `BE_ForceTimerEnded` | how long a timed Force power lasts and when it ends; see step 4. With stock Force rules: return the duration unchanged, and `end < time` |
| `BE_TeamPowerTargetOk` | whether Team Heal or Team Energize would work on this teammate |

The table needs these calls: `Print`, `Error`, `Milliseconds`, the `Cvar_` calls (`VariableIntegerValue`, `VariableStringBuffer`, `Set`, `Update`,
`Register`), `Trace`, `PointContents`, `InPVS`, `LinkEntity`, `UnlinkEntity`, `EntityContact`, `EntitiesInBox`, `FS_Open`, `FS_Read`, `FS_Write`, `FS_Close`,
`Argc`, `Argv`, `SendServerCommand`, `SendConsoleCommand`, `BotGetServerCommand`, `BotUserCommand`, `EA_SayTeam`, `RealTime`,
`GetConfigstring`, `SetConfigstring` and `GetUserinfo`.

`Trace` has two more arguments than the old `trap_Trace`. Send it to `trap_G2Trace` when either is set and to `trap_Trace` otherwise.

Turn on the compiler's warning for undeclared functions and treat it as an error. C otherwise assumes such a function returns an `int`, and a
`float` comes back as nonsense.

## Step 3: the hooks

Mark each one with the same comment (we used `// Bot2:`) so they can be found again.

### Needed to play

| File | Hook |
|---|---|
| `ai_main.h` | a new `bot_state_t` field, `void (*customThink)(int clientNum, int time)`, and an include guard if it has none |
| `ai_main.c`, `BotAISetupClient` | `Bot2_ClearState(client)` after the bot's state is zeroed |
| `ai_main.c`, `BotAILoadMap` | `Move_PrepareMap()` first (it plots the map), and `Bot2_ClearState(i)` where each bot is reset |
| `ai_main.c`, `BotAIStartFrame` | `Bot2_UpdateManagedBots()` first. In both loops over the bots, one with a `customThink` skips the stock AI; the second loop calls it instead |
| `g_main.c`, `G_RunFrame`, after `level.time` is set | `Bot2_MoverFrame()`, `Graph_Frame()`, `RouteRecord_Frame()` |
| `g_main.c`, `G_RunFrame`, after the cvars update and **before any client runs** | `Bot2_AtFrame()`, then `Bot2_RunPlayFrame()`, not while the game is paused |
| `g_main.c`, `G_RunFrame`, near the end | `Bot2_CornerFrame()`, `Move_PoolFrameEnd()` |
| `g_main.c`, `G_ShutdownGame`, at the start | `Bot2_PlayLogStop()`, `Bot2_PlayRestoreArchived(restart)`, `Bot2_RoutePlayShutdown()`, `Bot2_MoveCostShutdown()`, `RouteRecord_Shutdown()`, `Graph_SaveFlush()` (saves what was learned) |
| `g_main.c`, `G_ShutdownGame`, after the bots shut down | `Graph_Shutdown()` |
| `g_active.c`, `ClientThink_real` | `Bot2_MoveBenchPmove(ent, &pm)` in place of `Pmove(&pm)`. This is where the hop searches run; people's movement passes straight through |
| `g_active.c`, `G_RunClient` | for a bot, return early if `Bot2_MoveBenchRunClient(ent)` or `Bot2_HeldFrame(ent->s.number)` says so |
| `g_utils.c`, `G_InitGentity` and `G_FreeEntity` | `bot2_entitySerial++`, which tells the bots their lists of entities are old |
| `g_utils.c`, `G_TempEntity` | if `Bot2_ForecastSuppressTempEntity()`, return a scratch entity instead of spawning one |
| `g_svcmds.c` | the commands: `addrunner`, `adddefender`, `defenderpost`, `matchstart`, `botat`, `botatran`, `botkill`, `botleveltime`, `botplayrate`, `move_graph`. Each is a `Svcmd_..._f` function in the bot files |

Three of these are easy to get wrong:

- **`Bot2_RunPlayFrame` goes before the clients.** The bot decides on the frame it moves in. A frame late, every hop is flown from a state it
  wasn't tried from.
- **`G_TempEntity`.** `Pmove` spawns effects and sounds. Without the hook each jump the bot tries in its head can leave a real one in the world.
- **The held frame.** With `bot_decideMs`, a bot sends one command for several server frames. If `G_RunClient` runs it in between, it moves on
  commands nobody planned.

### Worth having

| File | Hook | Without it |
|---|---|---|
| `g_session.c`, `g_client.c` | `bot_keepAddedTeam`: leave a bot on the team it was added to | the game moves bots to even the teams, and roles end up on the wrong side |
| `g_combat.c` | `Bot2_TickHurt(...)` where damage is dealt | the decision log (`bot_tickLog`) has no damage lines |
| `g_bot.c`, `G_AddBot` | handicap 100 for `_v2` bots | see below |

**Handicap.** The stock game gives a skill 3 bot, which these are, a handicap of 90: its hits do 90% of the damage and it has
less health. xenjk sets it back to 100 for its own bots in `G_AddBot`. base_enhanced sets the handicap too but no longer reads it, so the port needed nothing.
Check yours: search `g_client.c` for `handicap`. If it is read there, add the exception, or your bots are weaker than the same bots in xenjk.

### Only for more features

- **Free For All hunters** (`addffa`): `Bot2_FFASpawnLoadout` in `g_client.c`, `Bot2_FFANoDrops` in `g_combat.c`, and the `Bot2_FFARocketBurst` log calls
  in `g_weapon.c` and `g_missile.c`. The base_enhanced port doesn't have them.
- **Smooth bots at a high tick rate** (`bot_smoothShow`): `bot2_present.c` with its wrappers round the module's entry points in xenjk's `g_main.c`.
  Not in the port either; without it a bot is only seen to move on the frames it decides.
- Measuring tools: the probes, route replay and server cost timing. The [source map](../../codemp/game/ai_bot2_README.md) lists them all.

## Step 4: make the forecast follow your mod

A hop is tried by running the mod's own `Pmove`, so your movement physics is right without any work. What `Pmove` doesn't do is written out by hand in
[`bot2_forecast.c`](../../codemp/game/bot2_forecast.c) and has to be compared with your mod's `w_force.c`. If they differ, the bot plans a jump with
Force or Speed it won't have. This goes for a mod with stock Force rules too, since the forecast follows xenjk's.

| In the forecast | What was different in base_enhanced |
|---|---|
| Force coming back (`ForecastForceUpdate`) | at most one point a frame, on its own rounded clock, none while holding a wall |
| The regeneration clock while a power is on | left alone; xenjk pushes it along with the time |
| When a timed power ends | its own rounding, with and without its tick-rate fixes |
| Absorb and Protect draining | the same drain on a different clock |
| The Speed command (`ForecastGenericCommand`) | its own 300 ms wait for each command, where xenjk has one for all |

One line outside the forecast needs it too: the objective code in `ai_bot2_objective.c` reads `g_forceRegenTime` to work out how long Force takes. On
base_enhanced a setting of 200 really means a point every 250 ms, so it gets that number instead.

### The size of `level`

Before each batch of tries the forecast copies the world, and compares it afterwards to prove nothing changed. In xenjk that is cheap. In
base_enhanced `level` is 61 MB and one client 338 KB, because records and lag compensation history are kept in them. With whole copies, one try took
**320 ms**.

The port copies only the front of both structures, up to a field after everything `Pmove` or a try can touch (`offsetof(level_locals_t, wasRestarted)` and
`offsetof(gclient_t, lastInputTime)`). Print `sizeof(level)` and `sizeof(gclient_t)` before anything else. If they are large, do the same, and check that no field a try can change
lies behind the cut: a change there is neither undone nor noticed.

## Step 5: settings

Start from [`tools/fixtures/bot2/kejim.cfg`](../../tools/fixtures/bot2/kejim.cfg). Most of the newer behaviour is off unless it is set, so bots without this
file play noticeably worse. Then change what your server does differently.
It also sets things you may not want: a server name, `g_friendlyFire 1`, `bot_tickLog 1` (about 7 MB of log a minute) and Kejim as the map. A few of its `g_` lines are xenjk's
own and do nothing elsewhere.

- **Tick rate and gravity.** `addrunner` sets `sv_fps 40` and `g_gravity 800` unless told not to. With `bot_runnerKeepTick 1` and `bot_runnerKeepGravity 1`, both in
  the file, your own stay.
- **Set `g_gravity` and `g_speed` before the map loads.** The map is plotted for them and the saved plot is named after them. Changed
  later, the tries still use the new value, but the links were measured with the old.
- **`addrunner` sets more:** Force regeneration, ranks, disabled powers and a few others. Every `addrunner` sets them again. If your server uses other values, put them back with `botat` after the
  last one, for example `botat 5600 g_forceRegenTime 250`. The list is `settings[]` in
  [`bot2_svcmds.c`](../../codemp/game/bot2_svcmds.c).
- **At 125 tick** keep `bot_decideMs 25` and `bot_moveFixBM8 1`: one command every third frame, with the strafe angle worked out for 8 ms physics.
- **Other maps than Kejim.** Take out the `...Post`, `...Posts` and `...Spots` lines and keep `bot_autoSpots 1`, which works them out from the flags.

The commands at the end of the file add seven bots and leave red's fourth place for a player (`addrunner` has to come before `adddefender`):

```
botat 2000 addrunner blue
botat 2500 adddefender red
botat 3000 adddefender red chase
botat 3500 adddefender blue camper
botat 4000 addrunner red
botat 4500 adddefender blue
botat 5000 adddefender blue chase
botat 7000 matchstart
```

With `bot_startHold 1`, as in the file, the bots stand still until `matchstart`. The base_enhanced port leaves that setting out and ends with
`botat 8500 defenderpost` instead, which puts the defenders at their posts.

## Step 6: check it

In this order, on a local server. Each step rules out the ones before it.

1. **`move_graph`** after the map loads prints the size of the plot. Zero squares means `Move_PrepareMap` isn't called or found no flags or spawns.
2. **`addrunner red`** alone. It should strafe to the flag and home. If it only walks, look at whether the server is dedicated, then at
   `Bot2_MoveBenchPmove`.
3. **Do the predictions come true?** This is the test that says the port is right. With `bot_telemetry 1` the server prints `[BUDGET]` tally lines. The
   bot works out a jump ahead of time from where it expects to be. `hits` counts those that fitted when it got there, and `refused_state` those thrown
   away because it was in a different state. Compare the two with the same map and settings in xenjk. Many more refusals mean
   the forecast and the game disagree, and `last_field` names the value that was off. For a direct comparison, `bot_moveParity 1` checks every command.
4. **Watch the frame time** with all bots in. If it is far above xenjk's, look at the structure sizes first.
5. **Compare whole matches.** Four 4v4 matches on each side were enough for us to see that standing still, speed and turning back came out close to
   xenjk's.

If a mod's server runs without a window, send its console output to a file or drop it. Left going to a hidden console, it froze our server for
seconds at a time.

## Keeping it up to date

Keep three things under your own version control: the name layer, the hook script, and the few files of your mod that need replacing to build. Generate the rest:

```
1. check out the mod's clean game files
2. copy the bot files from the xenjk commit you want
3. run the hook script: hooks, forecast changes
4. build
```

Fix bots in xenjk and rebuild, not in the copy. Change a hook in the script, not in the output. When either side moves on, the script stops at the first
line that no longer matches.

New bot files in xenjk are listed in [`codemp/game/CMakeLists.txt`](../../codemp/game/CMakeLists.txt). A name that is new to your layer shows up as a link error.

## Limits

- The port was tested on Kejim, on a local server with seven bots and one player, not on a public server.
- It has no navmesh, no `bot_smoothShow` and no Free For All hunters.
- base_enhanced's own server program supplies some calls that a stock server doesn't. Ours ran on xenjk's server with stand-ins for those, so running on the
  mod's own server is untested.

## Further reading

- [Source map](../../codemp/game/ai_bot2_README.md): every bot file, and every hook in xenjk.
- [TICK_INDEPENDENCE.md](../gameplay/TICK_INDEPENDENCE.md): what changes with the tick rate.
