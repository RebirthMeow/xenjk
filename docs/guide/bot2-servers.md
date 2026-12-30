# Bot2 servers: CTF bot-server options, FFA hunters on large maps, local play

Bot2's movement runner and defenders are described in the [source map](../../codemp/game/ai_bot2_README.md); what they decide in a match, and why, is in
[How the bots think](bots-how-they-think.md), and how they strafe jump in [its own chapter](bot2-strafe-jumping.md).
To run them in another mod, see [Adding the bots to another mod](bot2-porting.md). This chapter covers what a server owner sets: the options added for an
all-bot or mixed CTF server, the free-for-all hunters that play on city-sized maps, and the launchers that start a
private localhost game against them.

Bots run on the server and show as bots. Everything here is tested on localhost only.

## CTF bot-server options

Every option below is off by default except `bot_keepMoving`. The defenders' memory of enemies and their shared rules
(`bot_keepMoving`, `bot_itemErrands`, `bot_closeFights`) are on without any setting. They were added for a
Kejim CTF server with seven bots at the map's own gravity and 125 tick; each is read where it is used
(`trap->Cvar_VariableIntegerValue`), so set them in the server's config before `addrunner` and `adddefender`.

The table covers the first set. [`tools/fixtures/bot2/kejim.cfg`](../../tools/fixtures/bot2/kejim.cfg) is the whole tuned
Kejim setup, with every newer rule on (aim, mines, cutting the carrier off and more); start from it, since most of them
are off without it. It plays with `g_friendlyFire 1`: the bots hold shots and mines
that would hurt a teammate. Guard, mine and ambush spots are set by hand for Kejim; on other maps `bot_autoSpots 1`
works them out from the flags.

| Cvar | What it does |
|---|---|
| `bot_runnerKeepTick`, `bot_runnerKeepGravity` | `addrunner` keeps the server's `sv_fps` and `g_gravity` instead of setting 40 and 800. |
| `bot_decideMs` | Bot2 decides on a step of whole server frames, about this many ms (25 at 125 tick: one 24 ms command every third frame), so the live command and the forecast share a command time. With a step of more than one frame, each bot decides on its own frame of the step, so seven bots do not all think on one frame. |
| `bot_movePlanRoom` | Walk links are paced by the room around them (open floor walks faster than a ledge). |
| `bot_moveGapEdges` | Gap and drop crossings over ledges are added to the graph at load. They are not saved in the graph cache. |
| `bot_defenderTeamPowers` (`...HealBelow`, `...ForceBelow`, `...Reserve`) | The defender casts team heal and team energize. |
| `bot_threatHideMoving` | Missiles in flight are left out of the hop rollouts. |
| `bot_carrierExitVary` (`...ExitMs`, `...ExitSlack`) | A fresh flag carrier leaves by a random exit. |
| `bot_defenderLightForce` (`...LightFcHealth`, `...LightFcForce`, `...LightMs`) | The base defender respawns with a light Force loadout while its carrier is hurt. |
| `bot_keepMoving` | On by default. Whoever has to stay somewhere goes from spot to spot there instead of standing. It replaces `bot_defenderIdleStrafe` and `bot_defenderIdleStrafeFix`, which are gone. |
| `bot_keepAddedTeam` | Bots stay on the team `addbot`, `addrunner` or `adddefender` asked for. Stock moves a bot to the smaller team when it begins, and `g_teamAutoJoin` joins it there. |
| `bot_runnerCampWork` (`...CampEngageMs`, `...CampFightRange`, `...CampItemRange`, `...CampLeash`, `...CampMedHealth`) | A runner waiting at the enemy stand takes a medpack or repeater, fights the defenders and shoots the carrier from the stand. |
| `bot_chaserTheftAnyCarrier` | The chase defender reacts to any enemy flag carrier. |
| `bot_chaserReturnInBox` | The chase defender returns its own flag when it was dropped on an empty enemy stand; 2: also when both flags lie side by side. |
| `bot_camperSpotClearance` | A camp spot must be at least this many graph cells (32 units each) from the graph's edge, so a splash cannot knock a standing camper off a ledge. 3 on Kejim. |

## FFA hunters on large maps

`addffa [count]` (Free For All, `bot_enable 1`) adds up to eight hunters, `Hunter1_v2` to `Hunter8_v2` from
`scripts/bot2_ffa.bot` (copy [the file](../../tools/fixtures/ffa/bot2_ffa.bot) into the server's `base`). It sets
the runner's play settings and `bot_ffaLoadout 1`: every player has rockets with 999 ammo and no pickups or drops. If
no hunter can be added (no free slot, no definition), it changes no setting. Hunters are only those names and only
with `bot_movementOnly 2`, the mode `addffa` sets: a stock FFA game hands no bot to Bot2.

The hunters chase with the movement planner, fight with a local combat mover, swim up before drowning and check
their own rocket's path out of the muzzle. The `bot_ffa*` cvars tune them (range, reaction, retargeting, standoff);
search `ai_bot2_ffa.c` for the full list. `bot_ffaBench` is a chase bench.

**The graph on large maps.** The movement graph is now sized per map: up to `bot_graphMaxCells` cells (default
262,144, at least 32,768), then trimmed to what the map uses. A cache built under a smaller cap is rebuilt once and
saved. Guidance tables are bounded round the asking search (`bot_movePlanGuideBound`), and candidate rollouts end at
a fall (`bot_moveRolloutFallStop`).

**Two movement releases are on by default** for every Bot2 runner and hunter, on every map:

- `bot_moveSteepBail`: the stuck bail also takes steep floors.
- `bot_moveWalkStall`: a walk that stalls is released.

Set either to 0 for the old behaviour. On Kejim, eight 10-minute games showed no falls caused by them; the walk
stall fired 12 times and the steep bail never.

## Local play

- **CTF against the runner:** `python tools/play_vs_runner.py --build <a built Bot2 game>` starts a hidden 64-bit
  dedicated server on 127.0.0.1 with a private home, opens your installed client on your team and adds `Runner_v2`
  on the other; `--defenders` adds the base and chase defenders. `--stop <session>` keeps the logs and demos. The
  session records the hash of the game DLL it ran.
- **The packaged Kejim match:** `Bot2-Kejim.cmd` in the release zip hosts the match in your own game (a listen server) with
  [its config](../../tools/packaging/xenjk-moonrise/xenjk/bot2-server/kejim.cfg). `bot_moveListen 1` lets the bots strafe jump there.
  To pick your role, open the console and type `playas runner`, `playas base`, `playas chase` or `playas camper`: the bot
  that has it leaves, and a bot for a role nobody has takes the free place. `playas` alone lists your team's roles.
  By hand: `kick <name>`, `addrunner red|blue` and `adddefender red|blue [chase|camper]`. `addrunner` also turns server
  demos and the bots' diagnostic lines on (`sv_autoDemo 0`, `bot_telemetry 0` turn them off), and a defender, chaser or
  camper added by hand after `matchstart` waits for `defenderpost`, which puts all of them at their posts.
- **FFA against hunters:** [`tools/fixtures/ffa/play_ffa.ps1`](../../tools/fixtures/ffa/play_ffa.ps1) (started by
  `Play_Bots_Beauclair.bat`) runs a hidden 64-bit server with its own game DLL and connects the client. It only ever
  stops its own leftover server (same executable, its home, exactly its port) and refuses a port anything else holds.
- **Build output.** The build also writes the dedicated server as `xenjkded.<arch>` beside `openjkded.<arch>`.

## Testing full matches

`python tools/bot_match.py --name <run>` plays up to four bots-only matches at once, faster than real time, and prints
one report (scores, falls, bots standing or stuck, flags left lying); `--against <run>` compares two. With
`bot_tickLog 1` every decision is logged, and `python tools/bot_lookup.py <match folder> --bot <name> --from 0:20 --to 0:30`
reads a moment back.

## Limits

- About a dozen stuck hunters still need `/kill` in a long FFA game on a city map.
- The steep bail is untested on CTF maps other than Kejim.
- The CTF options were judged in all-bot Kejim games, not with human players.
