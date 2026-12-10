# Projectile lag credit

A player at 97 ms leads a rocket, a blaster bolt or a repeater shot exactly as a player at 33 ms does. Their shot
leaves the muzzle on their screen when it really starts. Players at 33 ms or less play stock, and the target still
sees every shot coming.

[The problem](#the-problem-your-ping-moves-your-aim) ·
[The fix](#the-fix-credit-the-missile-the-flight-it-lost) ·
[What the target sees](#what-the-target-sees-and-why-we-dont-credit-more) ·
[Why 33 ms, not 0](#why-33-ms-not-0) ·
[Every weapon](#the-same-credit-for-every-weapon) ·
[Keeping it clean](#keeping-it-clean-for-both-players) ·
[Settings](#settings) ·
[Your server](#your-servers-frame-rate-sets-the-floor) ·
[Limits](#limits)

![Stock: a rocket shot at a target running across at 425 u/s, 600 u away. At 33 ms the shooter aims 347 u ahead; at 97 ms, 36 u further; at 150 ms, 67 u further.](images/projectile-lag-credit-aim-stock.svg)

*These numbers are worked out from the flight each ping loses on the server, measured at `sv_fps 125` (see below).
The target runs across at 425 u/s, 600 u from the shooter. One body is 30 u wide, so at 97 ms on stock you must aim
more than a body width further ahead than at 33 ms. The extra time is the same for every projectile, so the extra
lead is much the same for every weapon.*

## The problem: your ping moves your aim

In stock Jedi Academy, the server makes your missile when your fire command reaches it. But you fired at what you
saw, which is already in the past. Every millisecond in between is flight your missile never gets.

### Flight lost per shot

| Ping | Flight lost | Extra aim vs 33 ms |
|---|--:|--:|
| 0 ms | about 14 ms | −1.3° (18 u less) |
| 33 ms | 47 ms | 0 |
| 50 ms | about 64 ms | +0.7° (10 u) |
| 97 ms | 111 ms | +2.5° (36 u) |
| 150 ms | about 164 ms | +4.5° (67 u) |

The 33 and 97 ms rows were measured at `sv_fps 125` and `cl_maxpackets 125`; the others are worked out from the same
rule. The flight lost is the ping plus about 14 ms, because your command waits for your client's next packet, and
your client draws others a little behind the newest update. At `sv_fps 40`, that extra was about 27 ms. "Extra aim"
is for the shot in the picture: how many degrees further you turn, and in brackets how much further along the
target's path the aim point is.

### And you wait to see your own shot

Your missile appears only when the server's copy reaches you, a whole round trip after the click. At 97 ms that was
**157 ms** (141 to 174 ms, at `sv_fps 40`), and by then the missile is already well out from the muzzle.

So the higher your ping, the further ahead you must aim, by a different amount on every connection, and the later
your hand and your screen agree. A good player has to relearn their lead each time their ping changes.

## The fix: credit the missile the flight it lost

The server starts your missile back at the moment you fired. It credits the part of your ping above 33 ms, up to
64 ms. Then it flies the skipped part one server frame at a time, against every player *where they were* at that
moment.

| | |
|--:|---|
| **≤ 33 ms** | no credit: stock play |
| **64 ms** | the most credited, so a 97 ms player plays like a 33 ms one |
| **0** | hits drawn that the server didn't make |

| Ping | Credited | Extra aim vs 33 ms, stock | Extra aim vs 33 ms, credited | Your shot leaves the muzzle on your screen |
|---|--:|--:|--:|---|
| 33 ms | 0 | 0 | 0 | when it starts on the server, about 47 ms after the click |
| 70 ms | about 34 ms | +1.5° | +0.1° | about 50 ms after the click |
| **97 ms** | **64 ms** | **+2.5°** | **0°** | **47 ms after the click, as at 33 ms** |
| 150 ms | 64 ms (cap) | +4.5° | +2.1° | about 100 ms after the click |

These are at `sv_fps 125`. At 97 ms the credit was measured at 64 ms, which leaves 47 ms of flight lost, the same as
a 33 ms player. Above 97 ms you still lead by your ping minus 97: better than stock, but never better than at 33 ms.

![The same shot with the credit on. A 97 ms player aims exactly where a 33 ms player does, and a 150 ms player 30 u further.](images/projectile-lag-credit-aim-credited.svg)

*The same shot as at the top, with the credit on: the 33 ms and 97 ms lines are one line.*

### Why it is stepped, not a flat head start

Some mods start the missile further along its path and trace the whole skipped distance against where players are
*now*. We replayed the same shots against the truth:

| At 150 ms | Agreed with the truth |
|---|--:|
| Flat head start, traced against the present | 67% of hits |
| Stepped through the past, hit boxes only | 85% |
| Stepped through the exact past poses | **100%** |

Only the stepping looks into the past. The hit itself lands in the present, so splash damage uses where players are
now.

## What the target sees, and why we don't credit more

Credit is not free. The target sees the rocket only once the server's copy reaches them, so every millisecond given
to the shooter comes off the time the rocket is on the target's screen before it hits. Credit too much, and the
target is hit by rockets they never saw.

![The target's screen for a rocket fired from 200 u away. Stock 33 ms shooter: the rocket is drawn 168 ms before the hit, from 151 u away. A 97 ms shooter credited 63 ms: 102 ms, from 92 u. A 150 ms shooter capped at 64 ms: about 100 ms. With no cap, a 150 ms shooter credited 117 ms: 62 ms, from 56 u, and two hits never drawn. A 300 ms shooter with full credit: never drawn, and 5 of 24 hits landed after the target had reached cover.](images/projectile-lag-credit-target-screen.svg)

*Each bar is the rocket as drawn on the target's screen, from where it first appears to the hit. These were
measured with two real clients 200 u apart, except the capped 150 ms row, which is worked out: the cap credits it
64 ms, the same as a 97 ms shooter.*

### Measured from the target's seat

| Shooter | Credited | On screen before the hit | Hit behind cover |
|---|--:|--:|--:|
| 33 ms, stock | 0 | 168 ms | 0 |
| 70 ms | 37 ms | 125 ms | 0 |
| **97 ms** | **63 ms** | **102 ms** | **0** |
| 120 ms, no cap ⚠ | 87 ms | 70 ms | 0 |
| 150 ms, no cap ⚠ | 117 ms | 62 ms (2 never drawn) | 0 |
| 300 ms, full credit ⚠ | about 330 ms | never drawn | 5 of 24 |

⚠ = not shipped. These are medians of about 26 shots a run, at `sv_fps 40`. The target loses about what the
shooter is credited. The stock 168 ms minus the credit predicts 131, 105, 81 and 51 ms; the measured times were 125,
102, 70 and 62.

### Where the line is drawn

**The cap.** Each millisecond credited moves one millisecond of the shooter's ping onto the target.

- **Up to 64 ms, that buys something worth having.** A 97 ms player leads like a 33 ms one, and the target still
  sees the rocket for about 100 ms, over 90 u of its flight.
- **Past 64 ms, it only takes warning away.** The shooter already plays as well as anyone at 33 ms. At 150 ms
  uncapped, the rocket shows for 62 ms and some never show at all. At 300 ms, the target dies to rockets they never
  saw, some after reaching cover.

**The floor.** Crediting down to 0 would take the same warning from every target, even when both players are on
good connections, just to make a 33 ms player play like 0 ms. So nobody at 33 ms or less is credited.

That means a high-ping player keeps leading by their ping minus 97. Beyond that point they pay for their own
connection; the target doesn't.

## Why 33 ms, not 0

The goal is to bring higher-ping players up to good low-ping play, not to make a 33 ms player play like 0 ms.

A credit down to 0 would buff every player, including those on a good connection, and take the same time away from
every target. With the floor at 33 ms, a player on a good connection plays exactly as on any stock server. Only the
ping above 33 ms is credited, so nobody gains on a 33 ms player.

## The same credit for every weapon

One rule for every weapon keeps a 97 ms player's lead the same across all of them. Fast bolts give the target less
warning, as they always did.

| Weapon (speed) | Warning, stock 33 ms | Warning, 97 ms shooter credited 64 ms |
|---|--:|--:|
| Rocket (900 u/s) | 175 ms | 100 ms |
| Pistol (1600) | 100 ms | 50 ms |
| Repeater (1600) | 100 ms | 25 ms |
| E-11 (2300) | 75 ms | 0 ms |
| Flechette (3500) | 50 ms | 0 ms |

These are at 200 u and `sv_fps 40`. Fast bolts were already under human reaction time from a 33 ms player, and at
longer range the target keeps more warning.

### A client option for the target

`cg_netMissileAhead 1` draws other players' straight missiles at the newest update instead of one behind. That gives
the target back about 25 ms of warning: a rocket at 200 u shows for 175 and 100 ms instead of 168 and 102. It
changes only what that player's own screen draws, not the rules.

## Keeping it clean for both players

Crediting the flight is the easy part. Most of the work went into making the shooter's screen and the target's
screen agree with the server.

### The shooter

- **Drawn when it starts, not a round trip later.** Your missile is drawn leaving the muzzle at the moment the server
  starts it, on the exact path the server gives it. It is handed over to the real one 0.0 u apart: 72 of 72 rockets
  from 0 to 150 ms, and 31 of 31 at `sv_fps 125`.
- **Spread drawn exactly.** With seeded spread on, every pellet and bolt is drawn with the server's own direction
  (194 of 194).
- **Lobbed shots on their arc,** and bouncing ones bounce as they do on the server.
- **Wall impacts on the click.** A hit on a wall shows at once.
- **Player hits wait for the server.** A hit effect can't be taken back, and guessing gained only about 16 ms, so a
  hit shows with the server's pain sound and damage. Since that change, 0 hits have been drawn that didn't happen.
- **Misses let go fast.** If the server's missile flew past, yours is drawn flying on within 14 to 39 ms, not 250.
- **Saber blocks wait for the server.**
- **Your delay is sent to you,** so the drawn missile starts exactly when the server's does.
- **Fired at the click's own frame.** The client sends commands on a fixed 8 ms clock. A click between two ticks
  gets its own command, stamped at the frame you clicked and sent at once. Every scripted shot started at its click
  to the millisecond (18 of 18).

### The server and the target

- **Stepped against the exact past poses,** skeletons included, so a credited missile can't pass through a player or
  skip a wall.
- **The hit lands in the present:** damage and splash use where players are now.
- **Lifetime shortened by the credit,** so a missile never flies longer in total.
- **Humans only.** Bots have no ping.
- **On by default.** This was checked with a real client on the defaults, with nothing set by hand. 18 of 18 rockets
  from a 100 ms shooter were credited 54 to 67 ms, and 17 of them hit. Their true ping was 115 to 127 ms, so the
  credit stayed within one server frame of the cap.
- **Floor and cap** (33 and 64 ms): good connections play stock, and the target keeps its warning.
- **Present drawing for the target** (optional): about 25 ms more warning.
- **Stock engines:** the server part runs with hit boxes alone. The exact poses need two small engine additions.

## Settings

| Setting | Default | What it does |
|---|---|---|
| `g_netMissileCredit` | 1 (on) | credits flight, stepped through past poses; 0 is stock |
| `g_netMissileFloor` | 45 | a true ping at or below this gets no credit (45 is a 33 ms round trip at `sv_fps 125`; see [your server](#your-servers-frame-rate-sets-the-floor)) |
| `g_netMissileCap` | 64 | the most flight credited, ms: this is what keeps the target's warning |
| `g_netHistory` | 1 | keeps the past positions and poses the credit steps through |
| `g_netMissileWeapons` | 1 | every weapon's own missile that flies straight or falls, blaster bolts included (0: rocket primary only); homing rockets are never credited |
| `g_netSpreadSeed` | 0 | 1 seeds spread from the command, so it is drawn exactly |
| `cg_netMissileDraw` | 1 | draws your own missile as the server starts it, on a crediting server |
| `cg_netMissileImpact` | 2 | walls at once, player hits from the server |
| `cg_netMissileAhead` | 0 | 1 draws others' straight missiles at the newest update |

**True ping.** The credit uses a true ping: how old each command is when it reaches the server, to the millisecond,
as Unlagged measures it. The scoreboard ping is rounded to whole server frames.

**Announcing the rules.** The server announces its rules, including the credit's floor and cap, in one configstring
that clients, demos and server browsers can read, and also in serverinfo. A stock client on a crediting server plays
as stock, and still gets the server's credit.

**Instant-hit weapons** follow a different rule on the same server: they are judged where you saw the target, up to
125 ms back, so you never lead them. Missiles keep a partial credit so the target still sees them coming.

## Your server's frame rate sets the floor

The floor is a true ping, and the true ping a connection shows depends on how often the server runs a frame and how
often clients send packets. Set it from your own server.

### True ping of a 33 ms round trip, measured

| Server | Client | True ping |
|---|---|--:|
| **`sv_fps 125`** | **125 fps, `cl_maxpackets 125`** | **41 to 45** |
| `sv_fps 125` | 250 to 500 fps | 41 to 44 |
| `sv_fps 40` | 60 fps | 47 to 48 |

A 97 ms round trip read 105 to 108 at `sv_fps 125`, and 111 to 113 at `sv_fps 40`. With the client's 8 ms command
clock on, the true ping stays within 2 ms of stock at 125 and 500 fps, and reads about 3 ms higher at 60 fps.

### Setting it

- **The default, 45, is for `sv_fps 125`.** On a server at `sv_fps 40`, 48 keeps a 33 ms player stock.
- **To find yours,** connect at the round trip you want to stay stock, set `g_netMissileLab 1` and fire. The server
  prints each shot's true ping. Set the floor to what it reads.
- **Too low,** and good connections get a little credit they don't need, taken from their targets. **Too high,** and
  a player just above it gets none.
- **Leave the cap at 64** at any frame rate: it is what the target can spare.
- **Nothing else depends on `sv_fps`.** The server runs commands as they arrive, and the credit steps through the past
  one server frame at a time at any frame rate.

## Limits

- **Not played yet.** Everything was measured on one computer with simulated ping, scripted shooters and strafing
  targets. Nobody has played it yet.
- **Warning times are from before 125 tick.** The target's warning times were measured at `sv_fps 40`. The rule
  behind them, that the target loses what the shooter is credited, doesn't depend on the frame rate, but the exact
  times at 125 tick haven't been re-measured.
- **Jitter and packet loss** haven't been measured yet with the latest client changes.
- **Stock rockets are solid to players.** One at the edge of a running target can stop them for a frame and then fly
  on. The real hit decides it, and the screen now waits for that.
- **Above 97 ms,** players still lead by their ping minus 97.
