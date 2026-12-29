# How the bots think

A plain-language guide to what goes on in each Bot2 bot's head during a Kejim 4v4, up to date with
the code and the Kejim settings of 2026-12-29.

**[new]** marks behaviour from the bot work of December 21 to 29. The Kejim bot settings
([`kejim.cfg`](../../tools/fixtures/bot2/kejim.cfg)) turn it on.

How they move is only touched on here: [How the bots strafe jump](bot2-strafe-jumping.md) has the map, the angles, choosing
a jump and not falling. [Adding the bots to another mod](bot2-porting.md) is for taking them elsewhere.

Four settings hold most of the newest rules together: `bot_keepMoving` (never stand in one place), `bot_itemErrands` (how an item is
fetched and when it is given up), `bot_closeFights` (an enemy right beside the bot) and `bot_moveUnstick` (finding a way on when the
route is refused). The section "The shared rules" lists them.

Distances are in game units. For scale: a player is about 64 tall, running speed is 250 a second, and Speed 3 makes
it 425 before any strafe jumping.

## The short version

There is no team brain. Each bot runs its own fixed list of priorities, goes through it about 42 times a second, and
does the first thing that applies. The base defender weighs most of its jobs against each other instead **[new]**. Nothing is learned from fights, and nobody gives orders. What looks like teamwork
is roles that fit together, plus a few small links listed under "What teammates share".

| Role | Red | Blue | In one line |
|---|---|---|---|
| Runner | Reze | Judy | Get the flag, get home, stay alive until it can be captured |
| Camper | Power | Aiba | Wait at the enemy stand, fight there, pick up the flag if the runner loses it |
| Base defender | Wesker | Yuffie | Hold the stand: energize, mines, block the way in |
| Chaser | Lune | Cloud | Get good guns, then cut off whoever has the flag |

Runner and camper are one job shared by two players **[new]**. Both run for the flag at the start. Whoever takes it is
the runner and the other becomes the camper. They only swap when the camper is the one who picks up the flag.


## What every bot does

Each decision goes through the same steps.

1. **Notice.** Who can I see or hear?
2. **Pick a target.** Which enemy matters most?
3. **Pick a job.** The role's priority list.
4. **Move.** Find the fastest route to that job and steer along it.
5. **Fight.** On top of the movement: throw, pull or shoot if there is a good chance.
6. **Turn the view.** Move the mouse the way a hand would **[new]**.

So the feet and the gun are mostly separate. A chaser doesn't stop to fight. It runs its route and shoots on the way.

### What they know, and what they shouldn't

The base defender, chaser and camper:

- **Sight** needs a clear line to the enemy, but works in every direction. Noticing people behind them stands in for
  sound: Kejim is open, and a player has a good idea where everyone is. They act on what they
  saw 0.25 s ago, and aim at where the target was 0.1 s ago.
- **Hearing** gives them the position of enemies within 1,500 units, through walls. It guides where they
  go, never where they aim.
- **Memory [new]:** they keep track of every enemy they see or hear, not only their target, and still count one as there
  for 0.7 s after losing them. What they do depends on the enemy who will arrive first; the target is only who they shoot.
- **The flag**: they know at once when their flag is taken, as you do from the HUD. The thief is assumed to be at the
  stand at that moment.
- **Items**: they know where everything spawns. If they took an item or saw it taken, they know exactly when it is
  back. If it was taken out of their sight, they treat it as gone until it is back, but they then know it is back
  without having to look.

The runner has no reaction delay on what it sees. A flag carrier also remembers enemies for 5 s and senses any within
700 units.

### Choosing a target

For the base defender, chaser and camper:

1. The enemy carrying our flag. The chaser always picks them. The others only do when they can see them or they are
   within 1,500 units.
2. Otherwise the current target, for at least 1 s, and after that until another is clearly closer **[new]**, so they don't
   flicker between people.
   While our flag is home, the chaser first takes an enemy who got past it, seen or heard: the one closest to our flag **[new]**.
3. Otherwise the visible enemy closest to our own flag carrier, if that carrier is within 1,500 units. If not, the one
   closest to the bot itself **[new]**. Before, a camper could stare across the map and ignore someone beside it.

### Deciding whether to shoot

This is for the base defender, chaser and camper. A runner carrying the flag has a stricter version, described in its section.

First, a gun has to be worth using. The three main ones are repeater alt, rocket and golan alt, and a gun counts as
ready with three shots in it. The bot estimates damage per second for each at this range and target speed. It only
switches if another gun is at least 50% better, and then keeps it for 2 s.

Then all of these must be true before the trigger is pulled:

- The enemy is in clear view within 1,500 units.
- **0.8 s have passed since it first had the enemy in view [new]**. Losing sight for up
  to 1 s doesn't restart the wait, and neither does turning to a second enemy for a moment **[new]**.
- **The splash rule:** a rocket or repeater alt is held if the target could move more than about one blast radius
  before it lands. That is why they often hold fire at long range.
- **How far a rocket is worth it [new]:** within 400 units if the enemy is 60 or more higher, 600 if 20 to 60 higher, and
  900 if level or lower. Past that the bot picks another gun or holds the rocket.
  It also holds a rocket that would fly longer than 0.6 seconds: over that, most miss **[new]**.
- **Teammates [new]:** with friendly fire on, a shot is held if a teammate is in its way, or if the blast would hurt a
  teammate more than half as much as the enemy, kill one, or reach the one with the flag.
- **Air rockets [new]:** if an enemy jumps high (100 units or more) and will still be in the air when the rocket gets there,
  within 0.6 s, a bot with the rocket out shoots straight at them, with no built-in miss. The two rules above don't apply.
  A flag carrier who fights back follows both rocket rules too **[new]**.
- A gun with one or two shots left counts as empty unless an enemy is near. For a chaser the enemy carrier within 900 units is near, also out of sight **[new]**.
- The golan's alt is only used within 250 units. The base defender, chaser and camper use its plain fire out to 300, to keep its ten shots for close range, and also up close when the
  alt's blast could cost it too much health **[new]**.
- With only a golan and an enemy too far for it, a base defender or camper walks in after 1.5 s instead of pacing without a shot,
  if it stays near its stand and has 40 health or more **[new]**.
- The blast won't knock the bot off a ledge. If it would, a repeater or golan switches to its plain fire, which has no
  blast. A rocket moves on, and fires anyway after 1.2 s **[new]**. Before, two bots could stand face to face, both waiting.
- The aim is within 3 degrees of where it wants to shoot, and the visible view has caught up to within 6 **[new]**.

They aim from where the shot leaves the gun, a little right of and below the eyes, and hold a rocket that would clip the
edge of a floor on its way **[new]**. They lead moving targets. The lead stops at walls, and if a wall is in the way but the blast there would still reach
the enemy, they shoot the wall **[new]**.

The aim is wrong on purpose, by amounts measured from human players. The typical miss is about 4 degrees with the
repeater's primary and 10 with the rocket, and it gets worse when the target crosses quickly. Rockets and repeater alt
go for the floor at the enemy's feet, and there the miss may carry the blast at most 40 units past or short of them, so
it doesn't sail over their head **[new]**. With the rocket and the repeater alt they also misjudge where the enemy is
running, a little from 200 units and fully from 400, except for a rocket at someone high in the air **[new]**. **Within 200 units all of
that is off:** no wait, no splash rule, no error. A switch per bot takes the built-in miss away at every distance, for
testing **[new]**.

With one or two shots left and an enemy close, they keep fighting **[new]**. With nothing left they use a charged
pistol shot. If the target has its own saber out, they walk in with theirs up close, and past 200 units switch to the
pistol, holding the charged shot until the target isn't facing them, since a saber only blocks from the front **[new]**.
Up close with the saber they circle the target, and a charged pistol shot is held while something is in the way **[new]**.

### Push and pull

For the base defender, chaser and camper, in this order, before any shot:

1. **The kill throw.** Within 1,000 units, the bot works out where a push or pull would send the enemy. If they would
   fall to their death and no steering in the air could save them, it throws.
2. **The carrier pull.** If the target has our flag, isn't behind a wall by now **[new]**, and is 350 to 700 units away, pull them. The chaser goes out to 1,000 if
   they are getting away, and runs straight at them for 2 s after a pull lands **[new]**.

There is no engage wait on throws. They are the fastest thing a bot does.

### Getting around

- The map is a web of walkable spots linked by walks, drops and jumps. The route is the one with the lowest estimated
  time, not the shortest.
- Before each strafe jump the bot tries several in its head using the game's real physics, and only takes one that
  lands safely and gains on running. If none does, it runs. This is the usual reason for a stretch with no strafing.
  [The whole story](bot2-strafe-jumping.md).
- When it lands fast and no hop straight ahead is safe, it also tries hops that turn left or right, and plans a new route
  from where one lands **[new]**. That keeps the speed from the golan going across mid.
- Once a jump has started it is normally finished, even if the plan changes in the air.
- Speed is bought when the bot has 50 Force, at least a second of travel left and no jump in progress.
- A base defender who gets to where it last saw the thief, and finds nobody, ends the chase until it sees them again **[new]**.
- When the enemy flag has fallen where nobody can get it, the runner camps around the enemy stand until it returns **[new]**.
- Dropped guns that fell, or are falling, where nobody can walk are ignored **[new]**.
- The base defender and chaser keep off the enemy flag while it's on its stand. If one picks it up anyway, it runs it home.
- A bot that falls in a pit dies right away instead of after the 3 s fall. One stuck somewhere with no route for 3 s
  uses /kill **[new]** (it was 10 s).
- Landing too fast to stop before a drop, it jumps for a spot it can reach instead of braking and sliding off **[new]**.
- A defender or camper that finds no spot to move to and has stood for 1.5 s paces side to side, if there is floor on both sides.
- A spot for cutting off the thief is dropped for 3 s once the thief is due there ever later and is getting further from it **[new]**.
- The chaser keeps the spot it chose for cutting off the thief while the thief can still come through it and the chaser is
  there first. It changes only for a spot nearer to the thief **[new]**.
- With no gun that can shoot, the saber stays in hand. Behind a target running away it runs straight at it, and from 90 units
  back it uses the charged pistol instead of swinging at air **[new]**.
- A base defender on its spot and a camper in a fight move side to side while they shoot, with an enemy in sight within 1,200 units **[new]**.
- When an attacker gets past the chaser and will reach the flag first, the chaser follows that attacker's route instead of
  its own way back **[new]**.
- For 2.5 s after the flag is taken nearby, a chaser with no way to cut the thief off goes to where the thief was last
  known, not to the other base **[new]**.

### The shared rules

**[new]** These are the same for every role they can apply to.

**Keep moving.** Whoever has to stay somewhere goes from spot to spot there instead of standing: the base defender around its post, the
chaser at either flag stand or where it means to cut a carrier off, the camper around the enemy stand or at the spot it backed off to, the
runner around the enemy stand while a teammate carries, and anyone waiting beside an item. The spots have clear floor on the way, are
across the line to the enemy rather than towards it, and keep clear of mines. Where there is little room, as between the mines at the
stand, the steps get shorter. A spot too far from the enemy stand is not a spot to camp at.

**Fetching an item.** The last steps are walked straight, from a side that can reach it. The bot gives up when the game would not let it have the
item (a gun it already holds), when the item was due back and isn't there because somebody else took it, when the wait is over 3 s with
something better to do, and after a second (a flag carrier: two seconds) beside an item it cannot get to. Time spent fighting on the way doesn't count.

**Spots on any map.** Guard, mine and ambush spots are hand-picked on Kejim. A map without them gets them by formula when it loads: three mines in
a triangle 60 to 120 units round the flag, guard spots 150, 500 and 1,000 units out on the ways from the other flag, ambushes 35 to 60% of the way there.

**Walls and elevators.** Between floors a bot takes whichever is quicker: a run up the wall, up to 440 units, or the elevator. A wall run only works
with the saber out, so it is drawn just before the wall and the gun comes back at the top. At an elevator that wants it, the bot looks at the call.

**An enemy right beside it.** If the target is over 300 units off and there is no shot at it, an enemy within 200 units is shot or struck
instead. Only the gun turns: the target and the route stay.

**Finding a way on.** Refused as blocked for 0.2 s, a bot steps to the middle of its floor square, then walks at the next point, then hops.
Laid mines and low edges are stepped over. A link of the route that other bots' failures switched off is planned round. A goal that moves while the bot is
about to jump waits for the landing. After bumping into someone in the air it looks for a landing at once and flies on, without braking.
A planned jump is dropped and planned again if the bot was steered off its run-up. At the edge of a ramp or a rim it steps to the next square of its
route. In the air with no route yet, it flies on if that ends on floor. A base that lost sight of the flag thief stops at the last place it saw them
and goes back to its job.

### The view

**[new]** The view follows the movement and the aim like a hand on a mouse: quick flicks, small pauses, a slightly
different pace each time, looking a little down while running. The speeds come from demos of three players.
Shots and throws wait for the view to arrive, so a big turn costs a little time.

## The runner

**Without the flag**

1. The enemy flag is loose or on its stand: go and get it.
2. Our flag is lying somewhere: go and return it.
3. A teammate has the enemy flag: wait near the enemy stand, ready to grab it again. With the shared roles the runner
   normally turns into the camper here.

It ignores enemies on the way in. It doesn't shoot, and doesn't detour for guns, shields or health: an item is only picked
up from close to the floor, so it would have to land right on it, and on Kejim that nearly always costs speed. If it is brought almost to a stop with
an enemy in saber reach, it swings.

**With the flag**

1. Our flag is lying somewhere reachable: touch it on the way.
2. Head home. For up to the first 6 s it aims for a randomly chosen way out of the base, so carries don't all look the same.
   It leaves out ways whose route home comes back past the stand, such as a ledge whose jump needs more Speed than it
   will have left **[new]**.
3. Our flag is gone: once within 1,000 units of our stand, **stay alive [new]**. It picks a spot away from known
   enemies, out of their sight and off the ledges, and moves on when it is found. Under 70 health it gets a medpack, and
   with only a pistol it gets a gun, unless an enemy is closer to it.

**Fighting with the flag [new].** It shoots the nearest enemy it sees within 1,500 units after 0.3 s, but only on the ground
between jumps. It picks guns the way defenders do and is stricter about its own splash: any shot that could reach itself
is not taken.
Close to a jump or drop on its way home it moves on first and aims after **[new]**.

With nothing left to shoot, or when hit by shots a saber can block (golan, repeater or blaster plain fire, pistol) while its own
gun is quiet, it takes the saber out and turns toward the shooter as far as its run allows **[new]**.

**Force with the flag**

- **Protect** when under fire: a missile closing in within 600 units, a hit in the last 0.3 s, or a mine it has seen close by.
  This also works without the flag.
  It waits for 20 Force: switching it on costs 10, and with less it went out again at once **[new]**.
- **Absorb [new]** when an enemy who could push or pull was seen within about 1,000 units in the last second and nobody is
  shooting. It needs 40 Force.
- Protect wins if both apply, because guns do the killing.

After a capture it uses /kill if any Force is spent, to start again with a full bar.

## The camper

1. **Has the flag:** run home. It becomes the runner as soon as it is on the ground **[new]**.
2. **The enemy flag is loose:** grab it before it's returned.
3. **The enemy flag is home and our runner is dead:** take it.
4. **The enemy carrier is near** (seen or heard within 1,500 units): fight them, following only within 1,000 units of the stand.
5. **Another enemy is that near:** fight. Under 50 health it backs off to a safer spot and looks for a medpack **[new]**.
   With no gun it goes for one.
6. **Nobody around:** medpack if under 50 health **[new]**, then a gun, then wait 200 to 500 units from the stand.

While waiting or fighting near the stand it changes spot every 0.9 s **[new]** instead of standing still. It uses Protect
under fire, as the runner does, but never Absorb.

## The base defender

**The opening [new].** It waits a moment for teammates to spend Force on Speed, energizes them together, then gets the
trip mines and lays three by the stand **[new]**. It stops when all are down, the flag is taken, or 30 s have passed.
All are usually down about 6 s in, and with no gun yet it then goes straight for the nearest one, on Kejim the repeater,
and is back about 9 s in, before the first enemy gets there **[new]**. A teammate who runs over the trip mines first leaves it with none.

**After that**

1. **Our flag is on the ground:** return it, unless the chaser is alive and has the shorter way to it **[new]**. A bot whose route
   ends just short of a flag or item walks the last steps straight to it **[new]**.
2. **Its target has our flag:** chase, but only while the thief was last seen within 1,500 units of the stand. Past that it
   leaves the job to the chaser. With our own carrier back within 1,200 units of the stand it stays with them, and stops
   at 600 units, the top of Kejim's ramp **[new]**. If the thief is seen in mid-jump, it heads for the floor below or the last floor they
   were on, where it used to stop dead **[new]**.
3. **Far from home with nothing going on:** /kill to respawn closer (see the chaser).
4. **Otherwise it weighs its jobs [new]**, from most to least important. A trip only counts if it can be there and back
   before the first enemy reaches the stand, and a job once begun is kept unless something is clearly better:
   - **Mines missing:** lay them, also while our flag is away. With only a pistol it lays them even with an enemy at the
     stand, unless they are within 200 units of it.
   - **Under 50 health and nobody coming:** medpack.
   - **No ready gun:** fetch one.
   - **An enemy within 2,500 units of the stand:** stand in their way, 200 to 700 units out on the route they are likely to
     take. It doesn't leave them for a medpack.
   - **Out of mines, or short of ammo:** fetch some.
   - **Nothing else:** guard, on the move around the post that is on the enemy's line to the flag.

**Force.** It energizes a teammate within about 500 units who has under 60 Force, and buys Speed
to chase or for a long way when it can spare it, switching it off again at home so Force comes back **[new]**. If our carrier is under 50 health but has 75 or more Force, it uses /kill to come back
on the light side and heal them. It goes back to dark at its next respawn after the carry ends.
For its own flag carrier with under 50 Force it keeps no reserve: it energizes at 25, and stays within reach of the carrier until then **[new]**.
With our flag away too, it goes to meet that carrier from up to 2,600 units off, before the enemy camper, mines or items, and buys
no Speed until the carrier is topped up. The carrier in turn waits nearer to a base that can energize it **[new]**.

It has grip and drain in its Force setup, but no logic to use them.

## The chaser

**When an enemy has our flag**

1. **No ready gun:** get one first, on the way if possible. Unarmed chasers let far more carriers escape.
2. **Just landed a pull:** go straight at them for 2 s, unless the way there takes over 3 s, as when they land on the
   other floor **[new]**.
3. **Cut them off:** guess the carrier's route home from where they were last seen, and run to the first point it can
   reach before them. This is worked out again every 0.5 s. As they arrive it starts running their way, so it isn't
   overtaken from a standstill **[new]**.
   In front of a carrier it can see, within 600 units and not much faster than itself, it stays there, moving from side to
   side and shooting, instead of running on ahead **[new]**.
4. **Can't cut them off:** follow the carrier's own route, aiming a little ahead of them, for 4 s after last noticing them.
   If they are close but on the other floor, keep level with them. It hears a carrier within 1,500 units, even through
   a floor, but only to decide where to run, not to aim **[new]**.
5. **Lost them, or too far to follow:** run for the enemy stand, where they have to end up.

**When our flag is safe**

1. **Its target is within 2,500 units of our stand, or about to run past it anywhere [new]:** run to the stand to be close and moving at the grab. If a gun it
   wants is within 600 units, and closer than any enemy it can see, it takes that first and doesn't change its mind on the
   way, for example in mid-jump to the rocket launcher **[new]**. With under 3 rockets and nobody in sight it gets ammo
   **[new]**.
   At the stand it keeps moving from spot to spot around the flag, clear of the trip mines, and faces the enemy as it
   goes **[new]**.
2. **Far from its post with nothing going on:** /kill to respawn closer. That means over 1,800 units away, the target not near our
   stand, and a respawn likely to save a good part of the trip. At most every 10 s, and not in the first 15 s of the match or
   around a gun trip **[new]**.
3. **Under 50 health:** medpack **[new]**.
4. **Guns:** rocket launcher first (the rocket ammo on the way in, or right after it), then the golan **[new]**. It won't
   leave an enemy within 1,000 units for a second gun **[new]**.
   At the start of a match it jumps straight off the front of the flag stand, as players do, and jumps through the ammo when
   it can. Teammates jump side by side, and wait up to a quarter second for each other **[new]**.
   A player running far ahead does not stop a jump: they will have left by then **[new]**.
   With three rockets or more it skips the golan while an attacker is running past it to our flag **[new]**.
5. **Otherwise:** hang out at one spot on the enemy's way in, or at its own post. On Kejim that is the outer edge of the golan
   platform, where whoever comes high has to go by and whoever comes low is in view. It keeps moving there **[new]**.

**When our flag is on the ground** it goes to return it, unless it fell somewhere unreachable, also when it lies right beside the enemy flag **[new]**. This comes before
medpacks, guns and waiting.

## What teammates share

- The base defender and chaser on a team tell each other which item they are going for, so two don't run for the same one.
- The base defender says "Placing mines on the flag stand" in team chat. Its chaser then waits just outside the blast instead of on the
  stand **[new]**. With friendly fire on, mines go off for teammates too, so everyone but the one who laid them walks around
  them, except to bring the flag in or fetch one **[new]**.
- With an enemy on the way in, the base defender steps out of the blast of its own mines and shoots from there **[new]**.
- The second attacker shoots the mines round the enemy flag before it goes in, when no enemy or teammate is too close **[new]**.
- Every bot knows the enemy mines it has seen, or was near enough to hear being placed, and walks round them, unless the flag it is
  after is among them **[new]**.
- While our carrier waits at home for our flag, the base defender mines the middle ramp up to the stand instead of the stand (Kejim), so
  the side ramps stay open. A carrier whose waiting spot gets mined picks another at once **[new]**.
- A carrier raises Protect before it crosses its own team's mines, and goes in only if it can live through them **[new]**.
- With friendly fire on, a carrier whose own mines are in the way of a capture waits up to 4 s outside them for an enemy to
  run into them, or shoots them. If an enemy is on it, it runs in, and if it dies there the base defender picks up the flag
  and caps **[new]**.
- The base defender watches teammates' Force and health for energize and heal.
- Campers look out for their own runner: whether they are alive, and who is near them.
- A fresh runner waiting at the enemy stand can ask a badly hurt carrier to /kill, so the flag goes back to the stand
  for a new run. With the shared roles this hardly ever comes up, and it never happened in the four matches below.

There are no calls, no "I'll go top, you go low", and no changing plan because of the score or the time.

## Where the time goes

Share of match time per job, both teams together, over four 2-minute test matches with everything on. It varies a lot
from match to match, so read it as a rough picture.

| Role | Main jobs |
|---|---|
| Runner | carrying home 42%, going for the flag 39%, staying alive near home 16% |
| Camper | waiting at the stand 36%, enemy carrier 19%, fighting others 16%, taking the flag 10%, getting guns 9%, loose flag 6% |
| Base | guarding 34%, chasing 21%, guns and mines from the map 21%, blocking 13%, laying mines 8% |
| Chaser | running for the enemy stand 29%, getting a gun mid-chase 17%, getting guns otherwise 13%, cutting off 12%, waiting for the grab at our stand 10%, closing after a pull 6%, returning the flag 5% |

## Looking up a moment

Every decision above is written to a log during recorded matches, including the job and the reason for not shooting:

```
python tools/bot_lookup.py <match folder> --bot lune --from 0:20 --to 0:30
```

## Testing full matches quickly

`tools/bot_match.py` plays up to four bots-only Kejim matches at once, faster than real time, and prints one report: scores, crashes, falls,
bots standing still or stuck, close enemies ignored, waits on empty item spots, flags left lying, and the worst moments with bot and clock.

```
python tools/bot_match.py --name before
python tools/bot_match.py --name after --dll <new jampgamex86_64.dll> --set bot_closeFights=0 --against before
python tools/bot_match.py --moment after 2 7:28
```

The first plays the installed bots with the installed settings (`bot2-server/kejim.cfg`), four matches of 20 minutes; `--minutes` and `--matches`
change that, and `--cfg` takes another settings file. The second tries a build and settings and sets the numbers side by side; a line says BETTER or WORSE only when every match of one
run is past every match of the other. The third lists what each bot did around that clock time. The speed does not change the game step, so the
bots play as at normal speed, but no two matches are alike: they part at the first random choice. Results are kept in
`.codex-research/bot-match/<name>/`.

The rules live in `codemp/game/`: runner and carrier in `ai_bot2_objective.c`, the other three roles in
`bot2_defender.c`, movement in `bot2_move.c`, aim in `bot2_aim.c`, the view in `bot2_view.c`. The
[source map](../../codemp/game/ai_bot2_README.md) covers the rest. The numbers are settings or constants there, so they
can change; the comment beside each rule says why it exists.
