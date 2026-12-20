# Netcode: 125 tick, one input clock, and hits judged by what the shooter saw

xenjk's netcode is one design in layers. Each layer does one of three things about latency, or removes latency
outright:

- **Rewind**: judge an action against the world as the actor saw it. Used for things you do to others: shots and
  Force picks. The target pays, because they can be hit shortly after reaching cover.
- **Schedule**: agree that an event takes effect a little in the future, so the affected player can predict it.
  Used for things done to you, such as your own splash. Everyone watching pays, because they see it start late.
- **Budget**: limit how much command time one player may claim at once. The player whose connection bursts pays.

Every layer has a cap, and the cap decides who pays. Beyond it, the player with the high ping leads the rest.
Histories, schedules and budgets are all kept in game time (`level.time`), never in wall-clock time, so seeded and
accelerated worlds replay exactly.

Code comments name the layers as "netcode design, Layer X". This chapter is where those names are defined.

## The layers

| Layer | What it is | Where it lives | State |
|---|---|---|---|
| 0 | The test bench: `tools/netimpair.py` (a seeded localhost relay that adds delay, jitter, loss, reordering, stalls and a packet-size ceiling), the input journal (`g_netJournal`), and the net readout (`cg_netReadout`) | tools, game, cgame | in master |
| A | Transport and pacing: 125 tick, rate guards, every fragment of a split snapshot sent at once, far clients' updates spaced to keep delta compression | server, client engine | in master, on |
| B | One clock for input: movement commands on a fixed 8 ms clock at any frame rate, with clicks at their own frame | client engine | in master, on |
| C | The client's view of other players: `cg_smoothClientsFPS` (see the stock fixes below), an option to count the clock's forward creep per 25 ms of server time instead of per snapshot (`cl_timeStepRef`), and an adaptive clock that keeps the render time behind the newest snapshot by a margin that follows arrival jitter (`cl_interpAdaptive`, `cl_interpFloor`, `cl_interpJitterK`) | client engine, cgame | in master, all three off |
| D | Prediction that matches the server | cgame | ongoing |
| E | What the shooter saw: a position and pose history, and hitscan, melee and Force picks rewound to it | game, Ghoul2 | in master, on |
| F | Projectiles: missile flight credited to the shooter, your own rocket drawn at the click, seeded spread | game, cgame | in master, on (seeded spread off) |
| G | Scheduled pushes, starting with your own splash | game, cgame | in master, on |
| H | The command budget for bursty connections | game | in master, on |
| I | Levelling pings | not built | |
| J | One announcement table: configstring 33 (`CS_NET_TABLE`) lists the net rules a server runs and their caps; demos record it, stock clients ignore it, and the net readout shows it as a "rules:" line | game, cgame | in master, on |

## What it does, with the defaults

**125 tick and the input clock (Layers A and B).** `sv_fps 125` and `cl_maxpackets 125` send one packet per 8 ms
server frame. `cl_cmdRate 125` makes commands on a fixed 8 ms clock, whatever the frame rate. The view still turns
and is predicted every frame. With `cl_cmdRateClicks 1` (the default), a press of attack between two ticks gets a
command of its own, made at that frame with that frame's aim. Sabers keep their 30 Hz damage at 125 Hz
(`g_tickSaberMark 1`, within 1%). `cl_compat 1` adapts to the server: it asks base_enhanced for its lag compensation
when that server offers it, and it runs the input clock at the server's step under `pmove_fixed`. `cl_compatServer`
shows what it found.

**Clock step scaling (Layer C).** Each new snapshot moves the client clock (how far behind the newest snapshot the
game draws) 1 ms forward, or 2 ms back after a frame came within 5 ms of it. Stock tuned that for 20 to 40
snapshots a second. At 125 tick the clock stepped on nearly every frame. `cl_timeStepRef 25` counts the forward
creep per 25 ms of server time, so it creeps at stock's 40-a-second speed at any snapshot rate. The 2 ms back-off
stays whole. At `sv_fps 40` and below it changes nothing, with or without `cl_interpAdaptive`. The default is 0
(stock): under jitter 25 adds about 3 ms of delay, and it has not been tried in live play yet.
The idea is NewJK's (`jkanewmod/NewJK` 40e10bb), which also scales the back-off and scales steps up to 4x after
a loss; `tools/latency/clocksim.cpp` showed that both hurt (more frames past the newest snapshot at 60 fps, and
freezes after stalls).
`clocksim` runs `codemp/client/cl_clock.cpp` as it is against netimpair's links; at `sv_fps 125`, 125 fps,
it found these, as the simulation's figures (not live servers):

| Link | Clock | Frames past the newest snapshot | Clock steps a second | Step error, rms | Delay added |
|---|---|---|---|---|---|
| clean50 | stock | 0.19% | 122 | 1.41 ms | 6.2 ms |
| clean50 | `cl_timeStepRef 25` | 0.06% | 52 | 0.91 ms | 6.7 ms |
| jitter100 | stock | 8.7% | 83 | 1.15 ms | 8.4 ms |
| jitter100 | `cl_timeStepRef 25` | 3.2% | 45 | 0.85 ms | 11.6 ms |
| stall100 | stock | 11.5% | 80 | 1.13 ms | 5.8 ms |
| stall100 | `cl_timeStepRef 25` | 5.9% | 44 | 0.84 ms | 9.0 ms |

To rerun it, from the repository root (with no options it runs 120 s and 3 seeds per case):

```
g++ -O2 -std=c++17 -I codemp/client tools/latency/clocksim.cpp codemp/client/cl_clock.cpp -o clocksim
./clocksim --seconds 300 --seeds 3
```

**Transport guards (Layer A).** `sv_fragmentsAtOnce 1` sends every fragment of a split snapshot in the frame it is
made. Stock sent one fragment per frame and skipped snapshots while it did. `sv_snapsLagFit 1` spaces a far client's
snapshots so that its round trip fits the update history, which keeps delta compression working. The rate cvars
accept 0 as "no bound", and a rate of 0 no longer divides by zero. A reassembled fragmented message commits its
sequence number, so a repeated train is not processed twice.

**True ping (Layer E).** `g_netping.c` measures how old a command is on arrival, Unlagged-style. It reads more
than the round trip, because a command waits for the client's next packet and the client draws a little behind the
newest update. How much more depends on the server's frame rate: a 33 ms round trip reads 41 to 45 ms at
`sv_fps 125` and 47 to 48 ms at `sv_fps 40`. Missile credit and the rewind both use it.

**Lag compensation (Layer E).** `g_netHistory 1` keeps, for every player, the last server frames of what a hit test
reads: origin, box, angles and the Ghoul2 bone state (`G2API_BoneState`, `G2_bonestate.cpp`). With `g_netRewind 2`,
a hitscan shot is judged against that history at the shooter's command time, up to `g_netRewindMs 125` ms back.
`g_netRewind 1` only counts how often a rewind would change a shot, and changes nothing. The
skeleton itself goes back in time, not just the box. Other JKA mods move the box and test the present pose at a past
place. Melee, the stun baton and the DEMP2 burst take the same rewind. Force powers aimed at players pick their
targets where the caster saw them, up to `g_netRewindForce 80` ms back (0 turns it off). Only the pick is rewound: the effects and
the checks on the target (Absorb, team, alive) run in the present. A bot's shots are never rewound: it has no delay to
make up for. Sabers are not rewound. `g_netSaberLab <ms>` (off) only counts how each blade sweep would
change if the other players were where they were that many ms ago.

**Missiles (Layer F).** Projectile lag credit has [its own section](#projectile-lag-credit-layer-f) below.



**Your own splash (Layer G).** `g_netPushSelf 1` applies a push from your own splash on a command time that the
server and your client agree on in advance, so a rocket jump at ping no longer jerks. The push waits at most
`g_netPushCap 250` ms. Only clients that announce `cg_netPush 1` (an xenjk cgame) get scheduled pushes. Other
clients, and bots, keep the stock push.

**The command budget (Layer H).** `g_netBudget 1` lets a human's commands run no faster than game time allows
(`g_netBudgetRate 1.10`), with a burst of `g_netBudgetBurst 100` ms after a hiccup. A stalled connection can no
longer make its player warp. It was written from a description of ET: Legacy's anti-warp, not from its code.

**Stock fixes beside the layers.**
- `in_keyTiming 1` (off) times key presses to about 1 ms instead of to the frame.
- `cg_smoothClientsFPS` (off) keeps other players' drawn lag the same at every frame rate.
- `sv_g2HitOrder 1` (off) ranks a Ghoul2 hit by its mesh point, so the nearer of two bodies on a shot is hit.

All three are measured in [the stock-fixes record](../gameplay/records/2026-12-07-stock-fixes.md).

**The announcement table (Layer J).** Configstring 33 (`CS_NET_TABLE`) holds every net rule the server runs, as an
info string. The game module writes it once a second, and only when something changed. Each feature writes its own
rows (`G_NetTableSet`), so a server announces exactly what its build runs. Demos record the table, so a demo replays
with the rules it was recorded under. A stock client never reads it. With `cg_netReadout 1`, the readout shows the
rules that are on as a second line, and `cg_netReadout 2` also prints that line to the console when it changes.

| Key | Cvar | Meaning |
|---|---|---|
| `v` | | the table's version (1); readers ignore keys they don't know |
| `fps` | `sv_fps` | server frames a second |
| `pmf`, `pmx`, `pmms` | `pmove_float`, `pmove_fixed`, `pmove_msec` | player physics: unrounded velocity, fixed steps, the step |
| `grav` | `g_gravity` | gravity |
| `hist` | `g_netHistory` | 1: the pose history is recorded |
| `rw` | `g_netRewind` | 1 only when shots are rewound (`g_netRewind 2`); a server that only counts (`1`) shows 0 |
| `rwms` | `g_netRewindMs` | the most a shot is rewound, ms |
| `rwd` | `g_netRewindDrawn` | 1: rewound to the drawn place, not the server's |
| `rwf` | `g_netRewindForce` | the most a Force power's target pick is rewound, ms (80 by default; 0 when rewind is off) |
| `mc`, `mcf`, `mcc`, `mcw` | `g_netMissileCredit`, `Floor`, `Cap`, `Weapons` | missile credit: on, the floor, the cap, the weapons it covers |
| `sps` | `g_netSpreadSeed` | 1: spread drawn from a seed the client knows |
| `smc` | `g_smoothClients` | 1: other players pushed ahead between snapshots |
| `ps` | `g_netPushSelf` | 1: your own splash push is predicted on your screen |
| `bud` | `g_netBudget` | 1: commands run no faster than game time, so no warping after a stall |

The full list is in `codemp/game/bg_nettable.h`. Slot 33 is free in stock and in base_enhanced (which uses 26 and 34).

## Projectile lag credit (Layer F)

The same story with pictures, for server owners: [projectile-lag-credit.md](projectile-lag-credit.md).

**The problem.** In stock JKA the server makes your missile when your fire command reaches it. You fired at what you
saw, which was already in the past, so the missile loses that much flight: your ping plus about 14 ms at
`sv_fps 125` (47 ms of flight at a 33 ms round trip, 111 ms at 97). The higher your ping, the further ahead you
must aim. For a rocket at a target running across 600 u away, a 97 ms player aims 36 u further ahead than a 33 ms
player, more than a body's width, and relearns their lead whenever their ping changes.

**The fix.** With `g_netMissileCredit 1`, the server starts the missile back at the moment you fired, crediting the
part of your true ping above `g_netMissileFloor 45`, up to `g_netMissileCap 64` ms. It flies the credited part one
server frame at a time against the history, every player where they were at that moment, skeletons included, so a
missile cannot start past a wall or pass through a player. The hit itself lands in the present, so damage and splash
use where players are now. A flat head start traced against the present agreed with the truth on 67% of hits at
150 ms; stepping through the past poses agreed on all of them.

| Round trip | Credited | Extra aim vs 33 ms, stock | Extra aim vs 33 ms, credited |
|---|---|---|---|
| 33 ms or less | 0 (stock play) | 0 | 0 |
| 70 ms | about 34 ms | +1.5° | +0.1° |
| 97 ms | 64 ms | +2.5° | 0 |
| 150 ms | 64 ms (the cap) | +4.5° | +2.1° |

At `sv_fps 125`, for the rocket above. Above 97 ms a player leads by their ping less 97: better than stock, never
better than 33 ms.

**What the target sees, and why the credit stops at 64 ms.** The target sees a missile only once the server's copy
reaches them, so each millisecond credited to the shooter comes off the time the missile is on the target's screen
before it hits. Measured with two real clients 200 u apart (at `sv_fps 40`), a rocket was on the target's screen:

| Shooter | Credited | On the target's screen before the hit | Hit after the target reached cover |
|---|---|---|---|
| 33 ms, stock | 0 | 168 ms | 0 |
| 97 ms | 63 ms | 102 ms | 0 |
| 150 ms, no cap | 117 ms | 62 ms; 2 hits never drawn | 0 |
| 300 ms, full credit | about 330 ms | never drawn | 5 of 24 |

The target loses about what is credited. Up to 64 ms that buys something: a 97 ms player leads like a 33 ms one,
and the target still sees the rocket for about 100 ms. Past it, every millisecond only moves more of the shooter's
ping onto the target, until they die to rockets they never saw, some after reaching cover. The floor follows the same
reasoning from the other side: crediting down to 0 would take warning from every target, even between two good
connections, so nobody at 33 ms or less is credited. Missiles keep this partial credit while hitscan gets the full
rewind for the same reason: a target should see a missile coming from near the shooter.

**Which missiles.** `g_netMissileWeapons 1` covers every weapon's own missile that flies straight or falls: rockets,
blaster bolts, the repeater's blob, the thermal detonator, the flechette's bombs. Homing and other steered missiles
are not credited, and `g_netMissileWeapons 0` limits it to the rocket's primary fire. A missile's lifetime is
shortened by its credit, so it never flies longer in total. Bots are never credited: they have no delay.

**Your server's frame rate.** The floor is a true ping, and a 33 ms round trip reads 41 to 45 ms at `sv_fps 125`
but 47 to 48 at `sv_fps 40`. The default, 45, keeps a 33 ms player stock at 125; at 40, use 48. To set it for your
server, connect at the round trip that should stay stock, set `g_netMissileLab 1`, fire, and read the true ping it
prints. Leave the cap at 64 at any frame rate: it is what the target can spare.

**The shooter's screen.** `cg_netMissileDraw 1` draws your missile leaving the muzzle when the server starts it, on
the server's own path, and hands it over to the real one 0.0 u apart (31 of 31 rockets at `sv_fps 125`). Wall
impacts show at once. Hits on players wait for the server (`cg_netMissileImpact 2`), because a drawn hit that never
happened is worse than a late one; none have been drawn since. On the defaults, checked with a real client, 18 of 18
rockets from a 100 ms shooter were credited 54 to 67 ms, and 17 hit.

**Beside the credit.** `g_netSpreadSeed 1` (off by default) seeds weapon spread from the firing command, so the
client draws the same spread. `cg_netMissileAhead 1` (off) draws other players' straight missiles at the newest
update instead of one behind, which gives a target about 25 ms more warning. `g_rocketSurfing 1` keeps stock rocket
behaviour; at 0, moving into a rocket sets it off, as on base_enhanced.

## Take this piece

Each layer lives in its own files, with short calls from stock code. Each call is commented with the cvar or file
it belongs to (`// g_netRewind`, `// g_netmissile.c: …`), so `rg -n "G_Net|G_Rewind" codemp` finds the game and
cgame hooks. The engine pieces are listed by file below.

| Piece | Files | Hooks |
|---|---|---|
| History and rewind | `g_nethistory.c/h`, `g_netrewind.c/h`, `g_netping.c/h`, `codemp/ghoul2/G2_bonestate.cpp` | init in `G_InitGame` and a frame call at the end of `G_RunFrame`; `G_RewindTrace` in place of `trap->Trace` at the hitscan sites in `g_weapon.c`; `G_NetForceBegin/End` and `G_NetForceTrace` around Force picks in `w_force.c` and `be_force.c`; the bone-state calls in `g_public.h` and `sv_gameapi.cpp` |
| Missiles | `g_netmissile.c/h`, `bg_netspread.h`, `cg_netmissile.c/h` | `g_missile.c` (launch and first move), `G_NetSpread` in place of `Q_flrand` in `g_weapon.c`'s spread; cgame: `cg_ents.c`, `cg_event.c`, `cg_predict.c`, `cg_servercmds.c` |
| Pushes | `g_netpush.c/h`, `bg_netpush.c/h`, `cg_netpush.c/h` | `G_Damage`'s knockback (`g_combat.c`), `G_NetPushThink` before each command (`g_active.c`); cgame: `cg_predict.c` |
| Budget | `g_netbudget.c/h` | `g_active.c` (each frame's queued commands) and `g_main.c` |
| Input clock and compat | `cl_input.cpp`, `cl_compat.cpp`, `cl_main.cpp` | client engine only, so it helps on any server |
| Transport | `sv_snapshot.cpp`, `sv_client.cpp`, `sv_main.cpp`, `sv_init.cpp`, `net_chan.cpp` | server engine only, so it works with every existing client |
| Announcement table | `g_nettable.c/h`, `bg_nettable.h` | `G_NetTableInit` and `G_NetTableFrame` in `g_main.c`; each feature calls `G_NetTableSet` for its own rows |
| Client clock | `cl_clock.cpp/h` (the drift rule), `tools/latency/clocksim.cpp` (its simulator) | `CL_AdjustTimeDelta` and `CL_SetCGameTime` in `cl_cgame.cpp`; client engine only |
| Readout and bench | `cg_netreadout.c/h`, `g_netjournal.c/h`, `tools/netimpair.py` | `cg_draw.c`, `cg_snapshot.c`; the journal in `g_active.c`, `g_client.c`, `g_main.c` |

The server-side layers (E, F, G, H) work with stock clients. A stock client simply doesn't predict the scheduled
push, and it draws its rocket when the server's arrives. Cvars ending in `Lab`, `Stats`, `Log` or `Check` are
measurement tools, off by default. Some labs change the game while they are set.

## Limits and open issues

- The adaptive client clock (Layer C) is off by default: it cuts the frames drawn with no next snapshot far below
  stock, at the cost of a little more delay on a clean link.
- Some features still set serverinfo keys beside their table rows, until every reader has moved to the table.
- Levelling pings (Layer I) is not built.
- `g_netMissileFloor` follows the true ping, which moves with `sv_fps` and `cl_maxpackets`. Re-measure it when
  either changes.
- The target's warning times for missiles were measured at `sv_fps 40`, before 125 tick; the rule behind them (the
  target loses what the shooter is credited) does not depend on the frame rate, but the times are not re-measured.
- Everything was measured on localhost through `tools/netimpair.py`, not on live servers.

## Further reading

- [docs/gameplay/records/2026-12-07-stock-fixes.md](../gameplay/records/2026-12-07-stock-fixes.md): `in_keyTiming`,
  `cg_smoothClientsFPS` and `sv_g2HitOrder`, with charts and in-game pictures.
- [docs/gameplay/TICK_INDEPENDENCE.md](../gameplay/TICK_INDEPENDENCE.md): game results at any `sv_fps`, which 125
  tick relies on.
- The file headers (`g_netrewind.c`, `g_netmissile.c`, `g_netpush.c`, `g_netbudget.c`, `cg_netmissile.c`) give each
  cvar's full meaning and the measurements behind each default.
