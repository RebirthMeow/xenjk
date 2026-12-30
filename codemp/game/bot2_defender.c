// Declared fixture defender: one enemy bot (Defender_v2) that holds a post and
// pushes or pulls the movement runner when a throw would put it into a lethal
// hurt volume (a pit). Localhost movement worlds only; the runner's policy is
// untouched and learns nothing from it.
//
// The throw is the native one (ForceThrow, GENCMD_FORCE_THROW/PULL); the
// defender only chooses when. Its choice replays ForceThrow's velocity rule on
// the runner's state as it perceived it bot_defenderReactMs ago, then sweeps
// the runner's hull ballistically (no input, gravity, slides off steep planes)
// until it lands, touches a lethal trigger_hurt or reaches the horizon. It
// throws only when the throw is lethal and the runner's own flight is not.
// Whether the native throw hit and what became of the runner are logged, so
// the prediction is scored against the world, never assumed.
//
// bot_defender 0 holds the post and throws nothing (a body only); 1 throws
// when the passive flight is lethal; 2 only when no held air input escapes.
//
// bot_defenderChase 1 makes it a chaser: it holds the post until the runner
// carries its flag, then walks the runner's own movement graph
// (Bot2_ExecuteMovement) toward where it last saw the carrier, throwing by
// the same rule and turning to aim only on the throw frame. It walks: the
// hop searches stay the runner's (MoveSearchGates), so a chaser learns no
// strafe edges into the shared graph and cannot change the runner's routes.
//
// bot_defenderStrafe 1 (with bot_defenderChase 1) is the strafing chaser
//: the chaser runs the runner's own searches - hops,
// strafe chords, drops, pads - as a guest (MoveGuest, bot2_move.c) that writes
// nothing into the shared graph and never touches the runner's parity harness,
// decision tape or directives. Its goal is still the carrier where it was last
// seen, but held: every goal change is a movement reset that drops a committed
// hop, so a new sighting replaces the goal only once it is
// bot_defenderRetarget units (default 256) from it, or the chaser has come
// within DEFENDER_GOAL_REACHED of the goal it holds. bot_defenderSpeed 1 gives
// it Speed 3 at the release, as the corner start gives the runner its Speed
// (declared fixture setup; movement_bench.py --defender-speed), and it buys
// Speed as the runner does, from the pool its throws use; a lethal throw it could not afford is logged as
// STARVED (at most every DEFENDER_STARVED_MS), so the two bidders can be read.
//
// The base defender (position around the flag, shoot the enemy, chase him if he
// takes the flag, pull him if he is getting too far, ideally shooting and
// pulling), all off by default:
//   bot_defenderGuard 1     while not chasing it stands on one of its posts
//                           (bot_defenderPosts "x y z;x y z;...", else the
//                           release post): the first, or while the runner is
//                           within DEFENDER_GUARD_RANGE of the own flag stand
//                           the post nearest the runner's line to the stand,
//                           moving there by the movement owner.
//   bot_defenderWeapon N    gives it weapon N (bg_weapons.h) with full ammo at
//                           the release and shoots the perceived runner within
//                           bot_defenderShootRange (default 1500): primary, or
//                           alt with bot_defenderAlt 1, a pistol charged for
//                           bot_defenderChargeMs when set. Where to point is the
//                           shared kernel's (Bot2_AimSolve, bot2_aim.c: lead,
//                           gravity arcs, splash at the floor); how the view
//                           gets there is its humanized view (Bot2_AimHumanStep:
//                           bot_aimLagMs, bot_aimTurnRate, bot_aimErrorDeg,
//                           bot_aimErrorMs; all 0 is exact). It fires when the
//                           view is within bot_aimFireDeg (default 3) of the
//                           solution. bot_aimStyle 1 is the human style
//                           (records/2026-09-28-human-aim-study.md): the human
//                           aim point (no lead; disruptor 75 ms behind), the
//                           humans' error by mode and target angular speed
//                           (Bot2_AimHumanError, times bot_aimErrorScale),
//                           lag 300 ms and 500 deg/s unless set, fire only
//                           bot_aimEngageMs (default 1200) after the target has
//                           been continuously in sight and range, and shots
//                           paced at bot_aimPace (default 1.15) times the
//                           weapon's refire time. bot_aimStyle 2 is the
//                           competent style: the kernel's lead (Bot2_AimSolve)
//                           through the same humanized view, error, engage
//                           delay and pacing, firing a splash or lobbed weapon
//                           only when the shot is synced (the target on the
//                           floor when it arrives: BOT2_AIM_SYNC), as the old
//                           Bot2 combat held unsynced shots. bot_aimGate 2
//                           holds a splash shot instead while the runner can
//                           travel more than bot_aimReach (default 1) splash
//                           radii during its flight: the measured rule
//                           (records/2026-09-28-aim-kernel.md).
//   bot_defenderWeapons "11,8a,15" carries several weapons ("a": alt fire) and
//                           each frame the weapon not in use is chosen by the
//                           most expected damage a second: measured hit chance
//                           at its reach ratio times damage over refire time,
//                           a switch needing 50% more and no switch within
//                           DEFENDER_SWITCH_HOLD_MS of the last (WEAPON lines).
// Standing, it aims continuously; moving
//                           (chasing, changing post) its view is the movement's
//                           and it turns to aim only bot_aimFlickMs (default
//                           250) before the weapon is ready. Each damaging hit
//                           (the defender's PERS_HITS) is a DAMAGE line.
//   bot_defenderPullCarrier D  pulls the runner carrying its flag when it is
//                           between D and bot_defenderPullMax (default 700,
//                           at most the pull's 1,024) away; bot_defenderPullRate
//                           R > 0 also requires it to be receding faster than
//                           R u/s over the last 250 ms perceived (the demo study
//                           found humans pull at a median range rate of 0, so
//                           unset by default); bot_defenderComboMs M > 0 pulls
//                           only within M ms after a shot at it (shoot, then
//                           pull as soon as the refire time allows).
// Priority each frame: a lethal throw (bot_defender 1/2; default 2:
// only escape-free lethal throws), then the carrier
// pull, then a shot. Every shot is a FIRE line; the pull is a THROW line with
// reason=carrier, followed to its outcome as a lethal throw is. Parameters
// from records/2026-09-28-base-defender-study.md.
//
// Roles (a basic chase D logic and a basic base D
// logic). Two declared defenders may play at once, each with its own state:
//   Defender_v2, bot_defenderRole 1: base D. It guards its posts; after a
//     steal it fights the carrier only while the carrier is within
//     bot_defenderLeash (default 1,500) of its own stand, then goes back to
//     its posts (base players rarely cross: records/2026-09-27-position-pilot.md).
//     The leash holds only against more than one attacker: with a lone
//     attacker there is no second one to stay home for, so it chases.
//     bot_defenderRole 0 keeps the single-defender behaviour above.
//   Chaser_v2 (adddefender <team> chase): chase D. It holds its own posts
//     (bot_chaserPost, bot_chaserPosts) while its flag is home; after a steal it
//     intercepts: along the carrier's graph route to the carrier's own stand
//     (map knowledge), the first cell it can reach first (its straight-line
//     distance x 1.3 at bot_chaserSpeed, default 450, plus 0.3 s, against the
//     route distance at the carrier's perceived speed, at least 500, within
//     DEFENDER_INTERCEPT_MAX_S of the chaser) is its
//     goal, recomputed every 500 ms (INTERCEPT lines); with none, it tails.
//     Following the carrier along its own route at the same speed never closes.
//
// From a human 1v1 (records/2026-09-29-human-defense-session.md), all off
// by default:
//   bot_defenderRearm 1     a defender with no loadout weapon stocked (three
//                           shots; a respawn keeps only the spawn loadout)
//                           walks to the nearest item it can grab that gives
//                           one (BG_CanItemBeGrabbed), a drop priced at
//                           DEFENDER_ITEM_DROP_COST, never one a lethal fall
//                           was charged to; armed, it still takes a lacking
//                           loadout weapon within DEFENDER_ITEM_TOPUP; within
//                           DEFENDER_ITEM_HOME of its home (the stand; chase D's
//                           post) or DEFENDER_ITEM_NEAR of itself, unless its role is busy: base
//                           D with the runner within DEFENDER_GUARD_RANGE of the
//                           stand, chase D with its flag taken. REARM lines.
//   bot_defenderReset 1     the self-kill reset: with its own flag home and the
//                           runner dead or over DEFENDER_RESET_CLEAR from the
//                           stand, a defender farther than bot_defenderResetDist
//                           (default 1,800) from its home (the stand; chase D's
//                           post), or over 1,000 u away and missing a weapon
//                           with none of its items to grab, kills
//                           itself to respawn at base (RESET lines; at most one
//                           every DEFENDER_RESET_MS, none within 5 s of a spawn).
//   bot_defenderMines N     base D keeps a proximity mine (trip mine alt fire:
//                           arms in 2 s, fires on an enemy within 128 u, lasts
//                           30 s) on up to N of bot_defenderMineSpots "x y z;..."
//                           (the runner's approaches to the stand) while its
//                           flag is home and the runner is over
//                           DEFENDER_MINE_CLEAR from the stand: it walks onto
//                           the spot, looks down and places one (MINE lines).
//   bot_defenderPatience 1  a lethal throw the runner could still escape waits
//                           while the same throw two frames on (the runner
//                           ballistic) is lethal with fewer escapes.
//   bot_defenderWalkErrands 1  no hop searches except while chasing: the
//                           errands (posts, items, mines, ambush) are walked.
//   bot_aimEngageGraceMs G  the engage delay (bot_aimEngageMs) restarts only
//                           after the runner has been out of sight or range
//                           for G ms; a weapon not ready or a throw's hand
//                           extend no longer restarts it. 0 (default): any
//                           frame out of sight, out of range or not ready does.
//   bot_defenderFollowMs M  (default 3,000) a throw that hits lets shots skip the engage delay
//                           for M ms: carrier kills were a pull,
//                           then a shot.
//   bot_defenderThrowMin/Max  lethal throws only from this far (default 0 and
//                           1,000); outside it the defender shoots instead.
//   bot_aimViewMs V         the aim tracks the runner as seen V ms ago
//                           (default 100); decisions keep bot_defenderReactMs.
//                           V at or above the reaction time aims from that.
//   bot_defenderFlechetteMax D  no flechette alt beyond D (default 250): it
//                           is dropped for the best other weapon and not fired.
//                           0 lifts the cap.
//   bot_aimDirectRange D    within D (default 200) the aim is exact: the
//                           current runner, at its body (a splash weapon too),
//                           no view lag, error, engage delay, pacing or gate.
//   bot_defenderHearRange H the runner within H (default 1,500) is known
//                           when unseen (heard), for positioning only.
//   bot_defenderBlock 1     (default) base D stands on the runner's route to the stand
//                           (BlockGoal) while its flag is home and the runner
//                           is known within bot_defenderBlockRange (2,500);
//                           the block outranks rearming and mines.
//   bot_chaserPursue 1      (default) chase D strafes after a runner known within
//                           bot_chaserPursueRange (2,500) of the own stand
//                           while its flag is home, ahead of the grab.
//   bot_chaserPullMax D     chase D also pulls a receding carrier out to D
//                           (default 1,000; 0 turns it off).
//   bot_chaserGoal 1        (default) chase D's movement goal is where the
//                           runner is going (own stand before the grab, the
//                           runner's stand with the flag); the runner is only
//                           shot and pulled. 0: intercept, else tail it.
//   bot_chaserReturn 1      (default) chase D touches its dropped flag to
//                           return it, ahead of every other errand.
//   bot_aimGolan 1          the flechette alt is aimed by its balls' rolls
//                           (bot2_aim.c) and chosen by their chance;
//                           bot_aimGolanMin C then holds one below chance C.
//   bot_chaserAmbush 1      chase D, while its flag is home, waits on the
//                           ambush post (bot_chaserAmbushPosts, where a human
//                           threw the runner into the chasm) farthest along the
//                           runner's way to the stand that it can reach before
//                           the runner passes it, else its own post; the
//                           lethal-throw rule does the rest (AMBUSH lines).
//
// Falls and the route (records/2026-09-30-defender-falls-and-route.md):
//   Posts on the graph. At the release every post, ambush post and mine spot
//                           is snapped to the centre of its graph cell
//                           (Graph_Nearest, 128 u, 64 u tolerance; a point off
//                           the floor is first dropped onto it), or refused
//                           when none is found: POST_SNAP lines. A post with
//                           no cell was a no_path goal: Kejim's ambush posts
//                           at z 1887 were 79 u above the walkway.
//   bot_chaserPullClose M   (default 0) for M ms after chase D's carrier pull
//                           hits, its goal is the carrier's landing cell, so
//                           the exact aim inside bot_aimDirectRange can fire
//                           (CLOSE lines).
//   bot_chaserRearmChase 0 (default 1) an unarmed chase D (no loadout
//                           weapon stocked) rearms during a chase, as when
//                           idle (REARM_CHASE lines); it needs bot_defenderRearm.
//   bot_defenderKnockSafe 0 (default 1) fires a close splash shot even when
//                           its knock would carry the shooter off the floor
//                           (KnockSafe; PRE_SELF while it waits).
//   bot_defenderResetSpawnMs N (default 2000) no self-kill reset this soon
//                           after a spawn (was 5000).
//   bot_chaserRearmDetour N (default 600, 0 any) chase D takes a weapon in a
//                           chase only this far off its way (Rearm).
//   (bot_defenderRearm)     the item is the soonest *usable*
//                           one (RearmPlan): present items by route time
//                           (RouteMs, the shared graph's own Graph_Path cost,
//                           not straight-line), and items seen taken by their
//                           own recorded respawn (ITEM_SEEN_TAKEN: a defender
//                           only knows a respawn when it took the item itself
//                           or had line of sight the frame it vanished; read
//                           straight off the item's own ent->nextthink, which
//                           Touch_Item, g_items.c, already schedules under the
//                           game's respawn rules - not reconstructed from
//                           them). usable(item) = max(eta, time still away);
//                           a known-respawning item is walked to and waited at
//                           rather than retargeted. The two declared defenders
//                           share item claims so they stop racing each other:
//                           a claimed item is another's only when it is more
//                           than 1,500 ms earlier. Hysteresis: a new item must
//                           beat the held one by over 1,500 ms, or the held
//                           one must have become impossible (taken unseen,
//                           outclaimed), to retarget. REARM_PLAN logs each
//                           change; 0 leaves Rearm (above) untouched.
//   bot_chaserIntercept 0   (default 1) with bot_chaserGoal 1, no intercept
//                           ahead of the carrier: the stand only.
//   bot_defenderFlagKeepOut 0 (default 1) base and chase D
//                           may walk onto the enemy flag. With 1, a movement
//                           goal within the enemy flag's pickup box (plus
//                           bot_defenderFlagKeepOutMargin, default 40) becomes
//                           the nearest graph cell outside it, and no straight
//                           item walk steps into it (FlagKeepOut); with
//                           bot_defenderFlagKeepOutRoute (default 1) the box
//                           is a forbidden volume of its plans, searches and
//                           walk, Bot2_DefenderKeepOutBox); 0
//                           none (the nine-body lattice, 2, was removed;
//                           any nonzero value is the box).
//   bot_defenderLateRelease 0 (default 1) a defender dead at the
//                           release is skipped, as before; with 1 it is
//                           cleared and released at its respawn (late=1).
//   bot_defenderClampHold 0 (default 1) an aim out of a moving defender's
//                           reach (SetView) shows the old 89 degree edge, not
//                           the movement's view.
//   bot_defenderViewLog 1   (default 0) a VIEW line for every frame whose view
//                           turns 8 degrees or more, with its writers.
//   bot_defenderCarryLog 1  (default 0) a route diagnostic: every 250 ms of a
//                           carry a CARRY_SAMPLE line (distance to the
//                           carrier, visible, in range, the shot's last
//                           PRESHOT reason, decline hold, airborne), and a
//                           CARRY summary when the carry ends.
//   bot_defenderMeleeEdge 0 (default 1) the saber walk
//                           (Melee) without the movement's guest brake test
//                           (Move_GuestEdgeAhead). On, floor ending within
//                           the stopping distance along the heading releases
//                           the keys, along the velocity pushes against it
//                           (MELEE_EDGE line per episode).
//   bot_closeFights 1 (default 1) the saber walk goes round its target
//                           in reach instead of standing there: its floor
//                           test hit the target itself and released the keys.
//                           It backs off while the saber is not out yet.
//   bot_closeFights 1       (default 1) a charged pistol stays charged while
//                           there is no shot (KeepCharge); letting go of the
//                           button fired it, into whatever was in the way.
//   bot_defenderKeepSequence L  (default 2; 1 also holds the
//                           view in the air, which cost 1-1.5 captures in ten
//                           minutes) while a committed hop sequence
//                           (Move_SequenceActive) is between its run-up and
//                           its last landing, this layer leaves the
//                           movement's command alone instead of overriding it
//                           for an item/flag/mine reach or a brace, and
//                           SetView leaves the view and keys alone too
//                           (held=1, no shot). 40 of 122 missed hop landings
//                           were this layer rewriting a committed sequence's
//                           command (records/2026-10-01-errand-falls-library-
//                           test.md, "why defender hops land off their
//                           rollout", class A). L=1 guards the whole
//                           sequence; L=2 guards ground frames only, so an
//                           airborne frame may still turn the view to aim.
//                           KEEP_SEQUENCE lines log a guarded episode's length.
//
// bot_defenderShadow 1 is a route diagnostic, not a player: while the runner
// carries, every frame it asks whether a thrower standing on the carrier's
// own track 250, 500 or 1,000 ms behind it (a perfect tail at that lag, with
// line of sight) could pull or push it into the pit with no air-input escape
// (the mode-2 test). It throws nothing; it logs each window of such frames
// (SHADOW_OPEN/SHADOW_CLOSE) and a SHADOW_SUMMARY when the carry ends.
#include "g_local.h"
#include "ai_main.h"
#include "ai_bot2.h"
#include "ai_bot2_internal.h"
#include "bot2_defender.h"
#include "bot2_spots.h"
#include "bot2_ticklog.h"
#include "bot2_svcmds.h"
#include "bot2_aim.h"
#include "bot2_graph.h"
#include "bot2_move.h"
#include "bot2_movecost.h"

// The declared bots by name, two of each role (milestone B: one per
// team for the two-sided 2v2 and the 4v4). Slot % 3 is the role: base (or
// solo), chase, camper. A slot's position cvars carry its prefix
// (bot_defender2Post, bot_chaser2Posts, ...); behaviour cvars are shared.
#define DEFENDER_MAX 6
static const char *slotNames[DEFENDER_MAX]={"Defender_v2","Chaser_v2","Camper_v2","Defender2_v2","Chaser2_v2","Camper2_v2"};
static const char *slotPrefix[DEFENDER_MAX]={"defender","chaser","camper","defender2","chaser2","camper2"};
enum {DROLE_SOLO,DROLE_BASE,DROLE_CHASE,DROLE_CAMPER};
static const char *roleNames[4]={"solo","base","chase","camper"};
#define TARGET_LOST_MS 700            // and while it is out of sight no longer than this
#define TARGET_KEEP .7f               // another is taken as the target when it is this much nearer
#define TARGET_HOLD_MS 1000           // a chosen target is kept at least this long
#define DEFENDER_HISTORY 256         // runner frames kept: the 1,000 ms reaction cap plus 250 ms (Perceived(react+250))
                                     // down to 5 ms frames (64 covered it only at 25 ms)
#define DEFENDER_OUTCOME_MS 4000     // how long a hit throw is followed
#define DEFENDER_GOAL_REACHED 96.0f  // a strafing chaser this close to its goal takes the next sighting
#define DEFENDER_STARVED_MS 500      // STARVED lines at most this often
#define DEFENDER_POSTS 8
#define DEFENDER_GUARD_RANGE 1500.0f // a runner this close to the own stand moves the guard
#define DEFENDER_POST_REACHED 48.0f
#define DEFENDER_POST_SWITCH 96.0f   // another post must be this much better to move
#define DEFENDER_PULL_RANGE 1024.0f  // ForceThrow's radius
#define DEFENDER_SWITCH_HOLD_MS 2000 // a weapon choice is kept this long
#define DEFENDER_INTERCEPT_MAX_S 5.0f // chase D takes no intercept further than this
#define DEFENDER_ITEM_REACHED 72.0f   // closer than this to an item it steers straight onto it
#define DEFENDER_ITEM_GIVEUP_MS 8000  // an item not reached in this long is skipped
#define DEFENDER_ITEM_SKIP_MS 20000   // for this long
#define DEFENDER_ITEM_HOME 1500.0f    // items this near its home are its to grab
#define DEFENDER_ITEM_NEAR 700.0f     // and any this near where it stands
#define DEFENDER_ITEM_DROP_COST 3.0f  // units of walk each unit of drop to an item counts as
#define DEFENDER_ITEM_TOPUP 600.0f    // armed, it still takes a wanted item this near
#define DEFENDER_FALL_CHARGE_MS 12000 // a lethal fall this soon after choosing an item is charged to it
// A charged item is skipped for bot_defenderFallChargeMs (default 60,000): skipped for good, a
// chase D whose only reachable weapon had been charged stood unarmed beside the enemy carrier for eight
// minutes of a 4v4 world (records/2026-10-02-b3-stalls.md).
#define DEFENDER_RESET_MS 10000       // self-kill resets at most this often
#define DEFENDER_RESET_CLEAR 2500.0f  // the runner this far from the stand leaves time to reset
#define STANDOFF_PLAIN_MS 600
#define STANDOFF_LEAN_MS 400
#define STANDOFF_FIRE_MS 1200
#define DEFENDER_MINE_SPOTS 6
#define DEFENDER_MINE_COVER 96.0f     // a live own proximity mine this close covers a spot
// The opening's mines go down until the runner is nearly on the stand: with 1200 a fast runner stopped both of them
// in five of six openings with the defender at its spots, mines in hand (Kejim 2026-12-22).
#define DEFENDER_MINE_CLEAR_OPENING 400.0f
#define DEFENDER_MINE_CLEAR 1200.0f   // no mine laying with the runner this close to the stand
#define DEFENDER_MINE_GIVEUP_MS 6000
#define DEFENDER_AMBUSH_POSTS 8
#define DEFENDER_SNAP_RADIUS 128.0f   // a post's cell is looked for this far out
#define DEFENDER_SNAP_TOLERANCE 64.0f // and this far up or down
#define DEFENDER_CARRY_SAMPLE_MS 250
enum {PRE_UNSEEN,PRE_RANGE,PRE_WEAPON,PRE_BLOCKED,PRE_MOVING,PRE_REFIRE,PRE_ENGAGE,PRE_PACE,PRE_GATE,PRE_ALIGN,PRE_FIRED,PRE_SELF,PRE_REACH,PRE_MATE,PRE_OTHER,PRE_REASONS};
static const char *preNames[PRE_REASONS]={"unseen","range","weapon","blocked","moving","refire","engage","pace","gate","align","fired","self","reach","mate","other"};

extern int forcePowerNeeded[NUM_FORCE_POWER_LEVELS][NUM_FORCE_POWERS];
extern qboolean WP_ForcePowerUsable(gentity_t *self, forcePowers_t forcePower);

typedef struct {
    int time;
    vec3_t origin, velocity;
    qboolean visible, grounded;
    int known;                  // seen or heard then, or within KNOWN_LAST_MS before
} defenderSeen_t;

typedef struct {
    qboolean armed;
    int client, placedSpawn, releaseTime, role;
    // The last throw, followed until its outcome is known.
    int fireTime, fireKind, fireRunner, predictedMs, outcomeDone, hit;
    // The forecast of the throw as issued, from live positions: the runner's
    // counter level and the horizontal speed it predicts (HIT compares them).
    int fireCounter; float fireModelH;
    // After a hit: the first grounded frame, and the runner's own airborne input.
    int landed, airFrames, airInputFrames, dead;
    // The chaser's goal: the carrier where it was last seen, and since when.
    int chasing, chaseSeenTime, retargets;
    vec3_t chaseGoal;
    // Shadow tails, one per lag: frames judged, passive-lethal, inescapable.
    int shadowCarrying, shadowCarryStart;
    int shadowFrames[3], shadowLethal[3], shadowTrapped[3], shadowWindows[3], shadowOpen[3], shadowOpenAt[3];
    vec3_t predictedEnd;
    int throws, hits, misses, pits, deaths, survived, refusedBaseline;
    int starved, starvedNext;
    // Guarding, shooting and the receding pull.
    vec3_t posts[DEFENDER_POSTS], stand;
    int standTeam;              // the sessionTeam stand and enemyStand were read for (Stands)
    int postCount, post, guardMoving, weapon, lastShot, shots, carrierPulls, damageHits;
    int mode, loadout[8], loadoutMode[8], loadoutCount, switches, switchTime;
    // A pressed shot, confirmed as fired when the ammo falls (a press the
    // weapon did not act on, e.g. under a throw's hand extend, is no shot).
    int pressTime, pressAmmo, pressWeaponTime, pressCarrying;float pressDistance, pressLead;
    // The shot's situation, logged on its FIRE line to learn shot selection.
    int pressSync, pressGrounded, pressLandMs, pressMode, pressCost;float pressChance, pressTof, pressSpeed, pressVz, pressAngular;
    int engageSince;            // the runner continuously in sight and range since
    int engageLast;             // the last frame it was in sight and range (bot_aimEngageGraceMs)
    int shootTime;              // the last frame Shoot ran
    int followUntil;            // a throw hit: shots skip the engage delay until then (bot_defenderFollowMs)
    int sightState;             // the last logged SIGHT state (bot_defenderSightLog)
    // Why each frame before the pickup did not fire (PRESHOT at the chase).
    int pre[PRE_REASONS];
    int airTime,pressAir;         // bot_aimAirRocket: the last frame aimed at a high jump, and whether the shot pressed was one
    // Chase D's intercept, and where the carrier was last seen (base D's leash).
    vec3_t enemyStand, lastSeen;
    vec3_t leadTo;
    vec3_t leadGoal;                  // past the intercept on the carrier's way home, and when the carrier is due there
    int leadHave,leadPass,leadUntil;  // (bot_chaserInterceptLead); leadUntil: running for it
    int intercepting, interceptNext;
    int following, followNext; vec3_t followTo;   // bot_chaserFollow
    int theftTime, thiefNext, thiefHave; vec3_t thiefTo;   // bot_chaserThiefNear
    // When lastSeen was true (a sighting's time, or the theft's), and whether
    // the own flag was on its stand last frame (the HUD's flag status).
    int knownTime, theftWasHome;
    // Rearming: the item walked to, since when, and items skipped until a time.
    int rearmSkip[MAX_GENTITIES/32], rearmSkipUntil, pickups, spawnTime, resets, resetTime;
    int fallUntil[MAX_GENTITIES], fallCharges;   // items a lethal fall was charged to, skipped until then (FallCharged)
    int patienceHolds;                              // lethal throws held for a better next frame
    // Mines: the spots, the one being laid, and a pressed placement.
    vec3_t mineSpots[DEFENDER_MINE_SPOTS];
    int mineStand;              // the first so many are the stand's, the rest the ways to it (MineOn)
    int mineSpotCount, mineSpot, mineSince, minePress, mineAmmo, mines, mineSkipUntil[DEFENDER_MINE_SPOTS];
    // Chase D's ambush posts and the one it holds.
    vec3_t ambush[DEFENDER_AMBUSH_POSTS];
    int ambushCount, ambushPost, ambushNext;
    // Base D's block on the runner's approach, chase D's early pursuit.
    int blocking, blockNext, pursuing;vec3_t blockGoal;
    int returning, returnSince, returns;   // chase D walking to its dropped flag
    // The movement goal latch (DefenderMove): the goal held, when it last changed, holds.
    vec3_t moveGoal;
    vec3_t standSpot;
    int standUntil, standFrame, standNone;float standReach;   // StandGoal; standNone: no spot was found then
    vec3_t fightAt;int fightFrame,fightMoving;   // FightMove: what the camper moves around, and the last frame of a fight
    int meetUntil, meeting;vec3_t meetSpot;   // bot_chaserMeet
    vec3_t tailTo;
    int tailing, tailNext;   // bot_chaserTail
    int heldSince, heldLast, plainUntil, plainWeapon;   // bot_defenderStandoff
    int farSince, farLast, golanUntil;   // GolanIn
    int nearFoe, nearSince, nearLast, farHot;   // NearFoe: that enemy + 1, its engage times, when the target was last shootable
    // The last frame's shot decision (any time, carrying or not), for CARRY.
    int lastPre, lastPreTime;
    int clampTime;   // the last frame SetView found the view out of the movement's reach
    // The frame's view writers, for bot_defenderViewLog: SetView calls and movement commands.
    int viewSets, viewMoves;
    // The last throw was a carrier pull; chase D closes on the carrier until then.
    int fireCarrier, closeUntil, closing, rearmChasing;
    // The carry diagnostic (bot_defenderCarryLog).
    int carryOn, carryStart, carryNext, carrySamples, carryVisible, carryInRange, carryHold, carryAir, carryDead;
    int carryPre[PRE_REASONS+1], carryShots, carryPulls, carryThrows, carryHits;float carryDistSum, carryDistMin;
    const char *lastWeap;   // the last PRE_WEAPON's sub-reason (Shoot)
    // Bracing against its own splash (Brace): until when,
    // the burst point, whether the knock has come, how many.
    int braceUntil, braceKnocked, braces;vec3_t braceTo;
    // bot_defenderKeepSequence: 1 while a committed sequence is being left
    // alone this frame, since when, and the frames of the episode that just
    // ended (KEEP_SEQUENCE).
    int keepActive, keepSince, keepFrames;
    // RearmPlan: per-item respawn memory (RearmObserve), the
    // held target and its last-logged decision, and the claim the teammate
    // reads (rpClaimItem<0: none). rpPresent/rpUnknown are bitmasks over
    // entity index, as rearmSkip is; rpRespawnAt is level.time ms, valid only
    // when the matching rpUnknown bit is clear and the item is not present.
    int rpPresent[MAX_GENTITIES/32], rpUnknown[MAX_GENTITIES/32], rpRespawnAt[MAX_GENTITIES];
    int rpItem, rpSince, rpWaiting, rpEtaMs, rpWaitMs, rpUsableMs, rpNextEval, rpDeadline;
    int rpWayEvalAt;            // level.time+1 of an evaluation bounded by a way (RearmPlan); 0 none
    int rpWalkedAt;             // the last frame it walked for rpItem: other work stops the giveup clock
    int gunTripUntil;           // no self-kill reset on the way to and back from its guns (bot_chaserGuns)
    int opening, openingNeed;   // the base defender's opening (Opening): 1 energize, 2 mines, 0 over; the first need
    int medItem, medSince, medSkipUntil;   // the medpack it is walking to (MedMove), entity number, 0 none
    int rpClaimedCheckAt;       // the top-up's verdict on a teammate-claimed item holds until then
    int rpClaimItem, rpClaimUsableMs;
    // The enemy it perceives and fights (DefenderRunner): a client number,
    // since when, and the frame it was last chosen.
    int target, targetSince, targetFrame, targetSwitches;
    int meetSeen, meetSince, interceptFound;
    int gunNext;                // its mines are down and it holds no gun: that trip comes before the block (GunNext)
    int jobHeld, jobSince, jobFrame, toCarrierAt;   // the job kept, since when, the last frame it was asked
    int threat;                 // 1 + the enemy due first (ThreatTo), 0 none
    // The camper's goal (CamperMove): what it is doing, since when, and counts.
    int camperGoal, camperGoalSince, takes, retakes;
    int carryingHome, carriesHome;
    int meleeOn, melees;   // the unarmed saber fallback (Melee)
    int meleeSide, meleeSideAt;   // MeleeMove: the way round it goes, and since when
    const char *meleeWhy;  // Melee's last refusal, for the carry diagnostic (CARRY_SAMPLE melee=)
    int meleeEdge;         // Melee's last edge test (bot_defenderMeleeEdge): 0, 1 hold, 2 brake
    int reachEdge;         // ReachWalk's last edge test (bot_defenderReachEdge): 0, 1 refused, 2 brake
    int returnSkip;        // the dropped flag ReturnFlag last left as unreachable (bot_defenderDropReach), else 0
    int pistols;           // switches to the pistol fallback (PistolChoose)   // holding the enemy flag, running it home (bot_defenderCarryHome)
    int campHave, campTime;vec3_t campSpot;   // the camping spot it walks to (CampSpot)
    int campSide;                        // CampDrift: the side of the next step
    int campRetry;          // a search that found no spot is not tried again before this level time (CampSearch)
    // The enemy-flag keep-out (FlagKeepOut): the stand-off cell a goal on the
    // enemy flag becomes, when it was chosen, and counts.
    int keepOutHave, keepOutTime, keepOutActive, keepOuts;vec3_t keepOutSpot, keepOutFlag;
    int inFlagBox, flagBoxEntries;   // the origin inside the keep-out box last frame; entries ([FLAGBOX] lines)
    const char *job,*over; // this frame's errand and what replaced its movement, for the tick log (literals)
    float aimLeft;int aimTime;   // degrees left to the aim, and the frame it was measured
    int pendingRelease;    // dead at its release: armed at its post when it respawns
} defenderState_t;

// Each declared defender's state; `defender` is the one being run now.
static defenderState_t defenders[DEFENDER_MAX];
static defenderState_t *defenderCur=&defenders[0];
#define defender (*defenderCur)
// The engage delay is kept for each enemy (2026-12-27: not started over on somebody it was already fighting): since when it has
// had them in sight and range, and the last frame it did. It was kept for the target only, so a chaser that turned to a second
// enemy for a moment waited the whole delay again on the carrier. bot_aimEngageGraceMs out of sight still starts it over.
static struct {int since,last;} fought[DEFENDER_MAX][MAX_CLIENTS];
static void FoughtSwitch(int from,int to) {
    int slot=(int)(defenderCur-defenders);
    if(from>=0 && from<MAX_CLIENTS) {fought[slot][from].since=defender.engageSince;fought[slot][from].last=defender.engageLast;}
    defender.engageSince=defender.engageLast=0;
    if(to>=0 && to<MAX_CLIENTS && fought[slot][to].last<=level.time) {defender.engageSince=fought[slot][to].since;defender.engageLast=fought[slot][to].last;}
}
// This frame's errand for the tick log. 1, so a condition can name what it took.
static int Job(const char *name) {defender.job=name;return 1;}
// A [DEFENDER] line. With bot_tickLog the client is added at its end: two bots a role share the line otherwise.
static void QDECL DefenderPrint(const char *format,...) {
    va_list args;char line[1024];size_t n;
    va_start(args,format);Q_vsnprintf(line,sizeof(line),format,args);va_end(args);
    n=strlen(line);
    if(n && line[n-1]=='\n' && n<sizeof(line)-16 && Bot2_TickLogOn())Com_sprintf(line+n-1,(int)(sizeof(line)-n+1)," client=%d\n",defender.client);
    trap->Print("%s",line);
}
static int FallCharged(int item) {return level.time<defender.fallUntil[item];}

// The cvar for this slot's position: bot_<prefix><suffix> (bot_defenderPost,
// bot_chaser2Posts, bot_defenderMineSpots, ...).
static float CvarFloat(const char *name,float fallback);   // a cvar's value, or fallback when unset

static const char *RoleCvar(const char *suffix) {
    return va("bot_%s%s",slotPrefix[defenderCur-defenders],suffix);
}

// The declared bot's slot (slotNames), -1 not one.
// bot_offenseTwoRunners 1 (default 0; 2026-12-21; the one without the flag becomes the camper): a team's two offense bots (its runner and
// its camper, by name) both run from the match
// start, and at every grab the one with the flag is the runner and the other the camper, until the other one takes it.
// A role changes hands only on the ground with no hop committed; the new camper takes the camper's slot (its posts
// and settings) where it stands, with what it carries.
static struct {int enterTime,role,slot,want;} offense[MAX_CLIENTS];
static int OffenseByName(int clientNum) {   // 1 a runner, 2+slot a camper, 0 neither
    char name[MAX_NETNAME];const gentity_t *e=&g_entities[clientNum];
    if(!e->inuse || !e->client || !(e->r.svFlags&SVF_BOT) || e->client->pers.connected!=CON_CONNECTED)return 0;
    Q_strncpyz(name,e->client->pers.netname,sizeof(name));Q_CleanStr(name);
    if(!Q_stricmp(name,"Runner_v2") || !Q_stricmp(name,"Runner2_v2"))return 1;
    if(!Q_stricmp(name,slotNames[2]))return 2+2;
    if(!Q_stricmp(name,slotNames[5]))return 2+5;
    return 0;
}
int Bot2_OffenseRole(int clientNum) {
    if(clientNum<0 || clientNum>=MAX_CLIENTS || !offense[clientNum].role || !g_entities[clientNum].client ||
       offense[clientNum].enterTime!=g_entities[clientNum].client->pers.enterTime)return 0;
    return offense[clientNum].role;
}

static int releaseInPlace;   // set by the matchstart and the role change: no post, no given weapons, mines or Force
static int DefenderSlot(int clientNum) {
    char name[MAX_NETNAME];int s;
    if(trap->Cvar_VariableIntegerValue("bot_movementOnly")!=2)return -1;
    if(clientNum<0 || clientNum>=MAX_CLIENTS || !g_entities[clientNum].inuse || !g_entities[clientNum].client ||
       !(g_entities[clientNum].r.svFlags&SVF_BOT))return -1;
    {
        // The slot is a function of the name alone: kept per client by the raw netname, so the clean and the
        // compares run once per name, not on every call (the movement asks per simulated step through MoveGuest;
        // records/2026-10-03-perf-lossless.md).
        static char seen[MAX_CLIENTS][MAX_NETNAME];static int slot[MAX_CLIENTS];
        const char *raw=g_entities[clientNum].client->pers.netname;
        int role=Bot2_OffenseRole(clientNum);
        if(role)return role==2?offense[clientNum].slot:-1;
        if(seen[clientNum][0] && !strcmp(seen[clientNum],raw))return slot[clientNum];
        Q_strncpyz(name,raw,sizeof(name));Q_CleanStr(name);
        slot[clientNum]=-1;
        for(s=0;s<DEFENDER_MAX;s++)if(!Q_stricmp(name,slotNames[s])) {slot[clientNum]=s;break;}
        Q_strncpyz(seen[clientNum],raw,sizeof(seen[clientNum]));
        return slot[clientNum];
    }
}

int Bot2_CtfPosition(int clientNum) {
    int slot=DefenderSlot(clientNum);
    if(slot>=0)return slot%3+1;
    return clientNum>=0 && clientNum<MAX_CLIENTS && OffenseByName(clientNum)?3:0;
}

// The teammate whose rearm claims a defender reads: the other armed base or
// chase D on its team; the camper (an offense) has none.
static const defenderState_t *Mate(int slot) {
    static const defenderState_t none;int s;
    if(slot<0 || slot%3==2 || !defenders[slot].armed)return &none;
    for(s=0;s<DEFENDER_MAX;s++) {
        const defenderState_t *d=&defenders[s];
        if(s==slot || s%3==2 || !d->armed || !g_entities[d->client].client || !g_entities[defenders[slot].client].client)continue;
        if(DefenderSlot(d->client)!=s)continue;   // its client number now holds another player
        if(g_entities[d->client].client->sess.sessionTeam==g_entities[defenders[slot].client].client->sess.sessionTeam)return d;
    }
    return &none;
}

qboolean Bot2_DefenderIs(int clientNum) {
    return DefenderSlot(clientNum)>=0;
}

// A defender on an errand (post, item, mine spot, ambush) walks its planned
// path: the hop searches near the Kejim walkway put both defenders into the
// chasm 3-12 times in ten laps minutes once they moved about that much, and
// every goal change restarts the search (Move_Reset clears its avoid list).
qboolean Bot2_DefenderHops(int clientNum) {
    int slot=DefenderSlot(clientNum);
    if(slot<0)return qfalse;
    // The slot's state is this client's only while it is the one armed there.
    if(!defenders[slot].armed || defenders[slot].client!=clientNum)return !trap->Cvar_VariableIntegerValue("bot_defenderWalkErrands");
    return !trap->Cvar_VariableIntegerValue("bot_defenderWalkErrands") || defenders[slot].chasing || defenders[slot].blocking ||
           defenders[slot].returning;
}

// bot_defenderKeepSequence (default 2): see the cvar block above. Level
// (the cvar value) 0 leaves this off; 1 or 2 is SequenceGuard's threshold.
static int KeepSequenceLevel(void) {return (int)CvarFloat("bot_defenderKeepSequence",2);}

// Whether a defender's own layer must leave the movement's command alone this
// frame: a committed hop sequence is between its run-up and its last landing,
// and the cvar asks for it. Covers the item/flag/mine "reached" straight
// walks and the splash brace.
static int SequenceGuard(int clientNum) {
    return KeepSequenceLevel()>0 && Move_SequenceActive(clientNum);
}

// SetView's guard: level 1 covers the whole sequence (run-up and flight), as
// SequenceGuard does; level 2 covers ground frames only, so an airborne frame
// may still turn the view to aim (Pmove's backwards-speed penalty that
// SetView's clamp exists for is a ground-only rule).
static int ViewGuard(int clientNum) {
    int keep=KeepSequenceLevel();
    if(keep<=0 || !Move_SequenceActive(clientNum))return 0;
    return keep==1 || Move_GroundedThisFrame(clientNum);
}

static qboolean Visible(gentity_t *self,gentity_t *runner);

// What each defender remembers of its enemies: a history for every one, kept when the target changes. The rules about who is coming
// (block, mines, rearm, medpack, guard, pursue, the camper's jobs) ask about the enemy that is due first (ThreatTo), not the one it
// happens to aim at (records/2026-12-25-bot-logic-review.md, 2026-12-25-bot-systems.md).
//
// The settled rules come in three groups, each with one setting (default 1; 0 is for comparing):
//   bot_keepMoving    waiting, guarding, camping or fighting in one place it goes from spot to spot (SideSpot), never stands
//   bot_itemErrands   how the last steps to an item are walked, and when it is given up (ErrandEnd)
//   bot_closeFights   who to shoot and how to move with an enemy beside it
// A fourth, bot_moveUnstick (default 0, 1 in play), is the movement's (bot2_move.c).
// The movement's keys and its Speed stay; shots and other powers are the fight's.
static void MoveKeysOnly(usercmd_t *cmd) {
    cmd->buttons&=~(BUTTON_ATTACK|BUTTON_ALT_ATTACK|BUTTON_FORCEPOWER);
    if(cmd->generic_cmd!=GENCMD_FORCE_SPEED)cmd->generic_cmd=0;
}
int Bot2_KeepMoving(void) {return CvarFloat("bot_keepMoving",1)>0;}
int Bot2_ItemErrands(void) {return CvarFloat("bot_itemErrands",1)>0;}
static int CloseFights(void) {return CvarFloat("bot_closeFights",1)>0;}
#define JOB_EDGE 1.2f            // a job begun runs on this much past the distance it starts at
#define TOUCH_NEAR 400.0f       // where the way to touch it is worth looking for
#define KNOWN_LAST_MS 700        // out of sight and hearing for a moment is not gone
typedef struct {defenderSeen_t seen[DEFENDER_HISTORY];int next,count,lastVisible,lastKnown;} sightings_t;
static sightings_t sightings[DEFENDER_MAX][MAX_CLIENTS];
static sightings_t *Sights(int slot,int enemy) {return &sightings[slot][enemy>=0 && enemy<MAX_CLIENTS?enemy:0];}
static sightings_t *TargetSights(void) {return Sights((int)(defenderCur-defenders),defender.target);}
static void ForgetSightings(int slot) {
    int i;
    for(i=0;i<MAX_CLIENTS;i++)sightings[slot][i].next=sightings[slot][i].count=sightings[slot][i].lastVisible=sightings[slot][i].lastKnown=0;
}
static const defenderSeen_t *PerceivedOf(const sightings_t *m,int react) {   // the newest at least `react` ms old
    int i;
    for(i=1;i<=m->count;i++) {
        const defenderSeen_t *s=&m->seen[(m->next-i+DEFENDER_HISTORY)%DEFENDER_HISTORY];
        if(s->time<=level.time-react)return s;
    }
    return NULL;
}

// An enemy this one may fight: any connected client on the other team, bot
// (the runner, the declared defenders and camper, legacy Bot2 opponents) or
// human. Bots alone before: a human was fought only
// when no enemy bot existed, so a camper teammate hid a human on offense.
static qboolean TargetCandidate(gentity_t *self,int i) {
    gentity_t *ent=&g_entities[i];
    return ent->inuse && ent->client && ent->client->pers.connected==CON_CONNECTED &&
       ent->client->sess.sessionTeam!=self->client->sess.sessionTeam &&
       (ent->client->sess.sessionTeam==TEAM_RED || ent->client->sess.sessionTeam==TEAM_BLUE);
}

// The enemy it perceives, shoots and throws at, chosen once a frame among the
// candidates: the one carrying its own flag first; else the current one for
// at least TARGET_HOLD_MS, and while a throw at it is being followed; else
// the visible one nearest its own team's carrier (the camper guarding its
// runner), or nearest itself. A lone candidate (the runner, before the camper
// existed) is always the target, as before. A new target restarts the
// perception history, so it is reacted to as a new sighting.
// bot_chaserPassed 1 (default 0; 2026-12-24; go after an attacker who got past): with
// its flag home, the chaser's target is the enemy already nearer that flag than itself, seen or heard, the nearest to the flag
// first, not whoever is nearest itself. The chaser turned to a second attacker as the first went out of sight on its way to
// the stand, and the flag was taken (records/2026-12-24-attacker-passed.md).
#define PASSED_MARGIN 100.0f
static int PassedBy(gentity_t *self,int i) {
    const gentity_t *ent=&g_entities[i];float d;
    if(!TargetCandidate(self,i) || ent->health<=0)return 0;
    d=Distance(ent->client->ps.origin,defender.stand);
    return d<CvarFloat("bot_chaserPursueRange",2500) && d+PASSED_MARGIN<Distance(self->client->ps.origin,defender.stand) &&
        (Visible(self,&g_entities[i]) || Distance(self->client->ps.origin,ent->client->ps.origin)<CvarFloat("bot_defenderHearRange",1500));
}
static int PassedTarget(gentity_t *self,int cur) {
    int i,best=-1;float bestD=0;
    if(defender.role!=DROLE_CHASE || CvarFloat("bot_chaserPassed",0)<=0 || !FlagHome(self))return -1;
    if(cur>=0 && level.time-defender.targetSince<TARGET_HOLD_MS && PassedBy(self,cur))return cur;
    for(i=0;i<level.maxclients;i++) {
        float d;
        if(!PassedBy(self,i))continue;
        d=Distance(g_entities[i].client->ps.origin,defender.stand);
        if(best<0 || d<bestD)best=i,bestD=d;
    }
    return best;
}

static gentity_t *ChooseTarget(gentity_t *self) {
    int i,n=0,first=-1,carrier=-1,best=-1,cur=defender.target,ownFlag,enemyFlag,passed;
    float bestD=0;const float *anchor=self->client->ps.origin;const char *why=NULL;
    ownFlag=self->client->sess.sessionTeam==TEAM_RED?PW_REDFLAG:PW_BLUEFLAG;
    enemyFlag=ownFlag==PW_REDFLAG?PW_BLUEFLAG:PW_REDFLAG;
    for(i=0;i<level.maxclients;i++) {
        gentity_t *ent=&g_entities[i];
        if(!ent->inuse || !ent->client || ent->client->pers.connected!=CON_CONNECTED || ent==self)continue;
        // bot_defenderTargetNear R (default 0 off): a teammate carrying the flag further off than R is not the anchor. With it
        // at the far base, a camper took enemies in sight 3,000 u away near that carrier over the base defender 460 u from
        // itself, and stood there (records/2026-12-22-camper-still.md).
        if(ent->client->sess.sessionTeam==self->client->sess.sessionTeam && ent->health>0 && ent->client->ps.powerups[enemyFlag] &&
           (CvarFloat("bot_defenderTargetNear",0)<=0 || Distance(ent->client->ps.origin,self->client->ps.origin)<=CvarFloat("bot_defenderTargetNear",0)))
            anchor=ent->client->ps.origin;
    }
    for(i=0;i<level.maxclients;i++) {
        if(!TargetCandidate(self,i))continue;
        n++;if(first<0)first=i;
        // The carrier of its own flag comes first, for chase D wherever it is (its
        // job); for the others only when perceived (seen, or within hearing):
        // base D near its stand ignored a visible chase D for an unseen carrier
        // across the map (the enemy base should be killing
        // the chase; records/2026-10-02-b3-stalls.md).
        if(carrier<0 && g_entities[i].client->ps.powerups[ownFlag] && (defender.role==DROLE_CHASE ||
           Visible(self,&g_entities[i]) || Distance(self->client->ps.origin,g_entities[i].client->ps.origin)<CvarFloat("bot_defenderHearRange",1500)))
            carrier=i;
    }
    if(!n)return NULL;
    if(cur<0 || cur>=level.maxclients || !TargetCandidate(self,cur))cur=-1;
    if(n==1)best=first,why="only";
    else if(carrier>=0)best=carrier,why="carrier";
    else if(!(cur>=0 && defender.fireTime>=0 && !defender.outcomeDone && defender.fireRunner==cur) && (passed=PassedTarget(self,cur))>=0)
        best=passed,why="passed";
    else if(cur>=0 && g_entities[cur].health>0 &&
            (level.time-defender.targetSince<TARGET_HOLD_MS || (defender.fireTime>=0 && !defender.outcomeDone && defender.fireRunner==cur)))best=cur;
    else {
        for(i=0;i<level.maxclients;i++) {
            gentity_t *ent=&g_entities[i];float d;
            if(!TargetCandidate(self,i) || ent->health<=0 || !(Visible(self,ent) || (i==cur && TargetSights()->lastVisible &&
               level.time-TargetSights()->lastVisible<TARGET_LOST_MS)))continue;
            d=Distance(anchor,ent->client->ps.origin);
            if(i==cur)d*=TARGET_KEEP;   // two at about the same distance are not swapped every second
            if(best<0 || d<bestD)best=i,bestD=d;
        }
        why="nearest";
        if(best<0) {
            best=cur>=0 && g_entities[cur].health>0?cur:-1;why="kept";
            for(i=0;best<0 && i<level.maxclients;i++)if(TargetCandidate(self,i) && g_entities[i].health>0)best=i;
            if(best<0)best=cur>=0?cur:first;
        }
    }
    if(best!=defender.target) {
        if(n>1 || defender.target>=0)
            DefenderPrint("[DEFENDER] TARGET level=%d role=%s from=%d to=%d reason=%s candidates=%d switches=%d\n",level.time,
                roleNames[defender.role],defender.target,best,why?why:"kept",n,defender.targetSwitches+1);
        if(defender.target>=0)FoughtSwitch(defender.target,best);
        defender.target=best;defender.targetSince=level.time;defender.targetSwitches++;
    }
    return &g_entities[best];
}

static gentity_t *DefenderRunner(gentity_t *self) {
    int i;
    if(defender.armed && defender.client==self->s.number) {
        gentity_t *t;
        if(defender.targetFrame==level.time && defender.target>=0 && TargetCandidate(self,defender.target))return &g_entities[defender.target];
        if((t=ChooseTarget(self))!=NULL) {defender.targetFrame=level.time;return t;}
    } else {
        for(i=0;i<level.maxclients;i++) {
            gentity_t *ent=&g_entities[i];
            if(ent->inuse && ent->client && ent->client->pers.connected==CON_CONNECTED && Bot2_IsMovementOnly(i) &&
               ent->client->sess.sessionTeam!=self->client->sess.sessionTeam)return ent;
        }
    }
    // With no runner bot in the game, a human on the other team is the runner
    // (a human playing offense, tools/play_vs_runner.py --offense).
    for(i=0;i<level.maxclients;i++) {
        gentity_t *ent=&g_entities[i];
        if(ent->inuse && ent->client && ent->client->pers.connected==CON_CONNECTED && !(ent->r.svFlags&SVF_BOT) &&
           (ent->client->sess.sessionTeam==TEAM_RED || ent->client->sess.sessionTeam==TEAM_BLUE) &&
           ent->client->sess.sessionTeam!=self->client->sess.sessionTeam)return ent;
    }
    return NULL;
}

// One "key=value" of bot_defenderPostState / bot_chaserPostState into `out`
// (empty when the key is absent).
static void PostStateValue(const char *key,char *out,int size) {
    char text[256],*c;int n=(int)strlen(key);
    out[0]=0;
    trap->Cvar_VariableStringBuffer(RoleCvar("PostState"),text,sizeof(text));
    for(c=text;*c;) {
        while(*c==' ')c++;
        if(!Q_strncmp(c,key,n) && c[n]=='=') {
            int k=0;c+=n+1;
            while(*c && *c!=' ' && k<size-1)out[k++]=*c++;
            out[k]=0;return;
        }
        while(*c && *c!=' ')c++;
    }
}

// bot_defenderPost "x y z yaw": dropped to the floor below, refused if solid.
// A post state with air=1 (a fixture scenario's defender in flight) keeps
// the declared height instead.
static qboolean DefenderPlace(gentity_t *ent) {
    char text[128];float values[4]={0,0,0,0};vec3_t origin,top,bottom,angles={0,0,0};trace_t down,stand;
    playerState_t *ps=&ent->client->ps;int air;
    trap->Cvar_VariableStringBuffer(RoleCvar("Post"),text,sizeof(text));
    if(sscanf(text,"%f %f %f %f",&values[0],&values[1],&values[2],&values[3])<3) {
        DefenderPrint("[DEFENDER] REFUSED %s \"x y z [yaw]\" required\n",RoleCvar("Post"));return qfalse;
    }
    PostStateValue("air",text,sizeof(text));air=atoi(text);
    VectorSet(top,values[0],values[1],values[2]+32);VectorSet(bottom,values[0],values[1],values[2]-256);
    trap->Trace(&down,top,ent->r.mins,ent->r.maxs,bottom,ent->s.number,MASK_PLAYERSOLID,qfalse,0,0);
    if(!air && (down.startsolid || down.allsolid || down.fraction>=1 || down.plane.normal[2]<.7f)) {
        DefenderPrint("[DEFENDER] REFUSED post x=%.1f y=%.1f z=%.1f floor_fraction=%.3f normal=%.3f solid=%d\n",
            values[0],values[1],values[2],down.fraction,down.plane.normal[2],down.startsolid||down.allsolid);return qfalse;
    }
    if(air)VectorCopy(values,origin);
    else VectorCopy(down.endpos,origin);
    trap->Trace(&stand,origin,ent->r.mins,ent->r.maxs,origin,ent->s.number,MASK_PLAYERSOLID,qfalse,0,0);
    if(stand.startsolid || stand.allsolid) {DefenderPrint("[DEFENDER] REFUSED post occupied\n");return qfalse;}
    trap->UnlinkEntity((sharedEntity_t*)ent);
    VectorCopy(origin,ps->origin);VectorClear(ps->velocity);ps->groundEntityNum=air?ENTITYNUM_NONE:down.entityNum;
    // bot_defenderPostVelocity / bot_chaserPostVelocity "vx vy vz" (fixture
    // scenarios, unset: at rest): the defender starts moving, as it was a
    // moment before a recorded fall (tools/defense_laps.py --scenario).
    trap->Cvar_VariableStringBuffer(RoleCvar("PostVelocity"),text,sizeof(text));
    if(text[0] && sscanf(text,"%f %f %f",&ps->velocity[0],&ps->velocity[1],&ps->velocity[2])!=3)VectorClear(ps->velocity);
    ps->pm_flags&=~(PMF_JUMP_HELD|PMF_TIME_KNOCKBACK);ps->pm_time=0;
    // A thrower only: a drawn blade would add contact damage the fixture does not declare.
    ps->saberHolstered=2;
    angles[YAW]=AngleNormalize180(values[3]);SetClientViewAngle(ent,angles);
    VectorCopy(origin,ent->r.currentOrigin);trap->LinkEntity((sharedEntity_t*)ent);
    defender.placedSpawn=ps->persistant[PERS_SPAWN_COUNT];
    DefenderPrint("[DEFENDER] POST level=%d client=%d team=%d x=%.3f y=%.3f z=%.3f yaw=%.1f push=%d pull=%d speed=%d force=%d mode=%d react_ms=%d\n",
        level.time,ent->s.number,ent->client->sess.sessionTeam,origin[0],origin[1],origin[2],values[3],
        ps->fd.forcePowerLevel[FP_PUSH],ps->fd.forcePowerLevel[FP_PULL],ps->fd.forcePowerLevel[FP_SPEED],ps->fd.forcePower,
        (int)CvarFloat("bot_defender",2),trap->Cvar_VariableIntegerValue("bot_defenderReactMs"));
    return qtrue;
}

// "x y z;x y z;..." from a cvar.
static int ParsePoints(const char *cvar,vec3_t *out,int max) {
    char text[512],*cursor;int n=0;
    trap->Cvar_VariableStringBuffer(cvar,text,sizeof(text));
    for(cursor=text;*cursor && n<max;) {
        if(sscanf(cursor,"%f %f %f",&out[n][0],&out[n][1],&out[n][2])==3)n++;
        while(*cursor && *cursor!=';')cursor++;
        if(*cursor==';')cursor++;
    }
    return n;
}

// Snaps each point to the centre of its graph cell, dropping a point off the
// floor onto the floor below first; refuses (removes) a point with no cell.
// A goal with no cell is a no_path plan every replan (to=-1), and a no_path
// hold taken at speed was most of the defenders' falls.
static void SnapPoints(gentity_t *ent,const char *kind,vec3_t *pts,int *count) {
    int i,k;
    if(Graph_CellCount()<=0)return;
    for(i=0;i<*count;) {
        float *p=pts[i];int cell=Graph_Nearest(p,DEFENDER_SNAP_RADIUS,DEFENDER_SNAP_TOLERANCE);float dropped=0;
        if(cell<0) {
            vec3_t top,bottom;trace_t down;
            VectorSet(top,p[0],p[1],p[2]+32);VectorSet(bottom,p[0],p[1],p[2]-256);
            trap->Trace(&down,top,ent->r.mins,ent->r.maxs,bottom,ent->s.number,MASK_PLAYERSOLID,qfalse,0,0);
            if(!down.startsolid && !down.allsolid && down.fraction<1 && down.plane.normal[2]>=.7f) {
                dropped=p[2]-down.endpos[2];
                cell=Graph_Nearest(down.endpos,DEFENDER_SNAP_RADIUS,DEFENDER_SNAP_TOLERANCE);
            }
        }
        if(cell<0) {
            DefenderPrint("[DEFENDER] POST_SNAP level=%d role=%s kind=%s index=%d from=%.1f,%.1f,%.1f refused=1\n",level.time,roleNames[defender.role],
                kind,i,p[0],p[1],p[2]);
            for(k=i;k+1<*count;k++)VectorCopy(pts[k+1],pts[k]);
            (*count)--;continue;
        }
        {
            const graphCell_t *c=Graph_Cell(cell);vec3_t to;
            VectorSet(to,c->ix*(float)GRAPH_GRID,c->iy*(float)GRAPH_GRID,c->z);
            DefenderPrint("[DEFENDER] POST_SNAP level=%d role=%s kind=%s index=%d from=%.1f,%.1f,%.1f to=%.1f,%.1f,%.1f cell=%d distance=%.1f dropped=%.1f refused=0\n",
                level.time,roleNames[defender.role],kind,i,p[0],p[1],p[2],to[0],to[1],to[2],cell,Distance(p,to),dropped);
            VectorCopy(to,p);
        }
        i++;
    }
}

// bot_defenderFlagKeepOut (default 1: a base D should not
// take the enemy flag except in an emergency, and for a chase holding it
// correlates with losing, so the defenders take it not at all for now;
// records/2026-10-02-chase-enemy-flag.md). With bot_chaserGoal 1 chase D's
// goal with the flag gone is the runner's own stand, or the intercept's last
// cell, which is the stand's: it walked onto the enemy flag 8 times in the 8
// ce laps worlds. A flag is taken from within its pickup box
// (BG_PlayerTouchesItem: x -50..44, y and z +-36 from the flag), so a goal in
// that box plus bot_defenderFlagKeepOutMargin (default 40) becomes the graph
// cell outside it nearest the goal (a little toward the defender), on the
// flag's level; the defender stands at the stand's edge, in the carrier's way,
// instead of on the flag. The camper's take is its job: it is exempt.
static gentity_t *EnemyFlag(gentity_t *self,qboolean dropped);
void G_Kill(gentity_t *ent);   // g_cmds.c: the /kill self-kill (MOD_SUICIDE; a carried flag returns to its stand)
static qboolean InFlagBox(const float *p,const float *flag,float margin) {
    return p[0]-flag[0]<44+margin && p[0]-flag[0]>-50-margin && fabsf(p[1]-flag[1])<36+margin && fabsf(p[2]-flag[2])<36+margin;
}
// The enemy flag a defender must keep out of, or NULL: a dropped one, else
// its stand whether the flag is on it or not. While the flag is carried it is
// neither home nor dropped, and a chase D with bot_chaserGoal 1 walked onto the
// empty stand; the flag returned under it and it was taken (the
// 4v4's pickups, records/2026-10-02-b3-stalls.md).
// bot_chaserReturnInBox (default 0): no keep-out for chase D while its own flag lies dropped inside the box of an
// empty enemy stand (the enemy flag carried, so there is nothing there to take): a carrier killed on its own stand
// drops the flag in the box, and the keep-out held chase D beside it until someone else took it.
static gentity_t *DroppedFlag(gentity_t *self);
static int CaptureGrab(const gentity_t *self,const gentity_t *flag);
static const float *KeepOutFlag(gentity_t *self) {
    gentity_t *flag=NULL;const float *at;
    if(defender.role==DROLE_CAMPER || !CvarFloat("bot_defenderFlagKeepOut",1))return NULL;
    if((flag=EnemyFlag(self,qtrue))!=NULL) {
        if(CaptureGrab(self,flag))return NULL;
        // bot_chaserReturnInBox 2: nor while both flags lie dropped side by side. Three bots stood 3-6 s off their own flag for the
        // enemy flag 20 u from it (records/2026-12-25-twenty-minutes.md); one that takes that flag along runs it home.
        if((defender.role==DROLE_CHASE || defender.returning) && CvarFloat("bot_chaserReturnInBox",0)>=2) {
            gentity_t *own=DroppedFlag(self);
            if(own && InFlagBox(own->r.currentOrigin,flag->r.currentOrigin,CvarFloat("bot_defenderFlagKeepOutMargin",40)+32))return NULL;
        }
        return flag->r.currentOrigin;
    }
    flag=Bot2_BaseFlag(self->client->sess.sessionTeam==TEAM_RED?TEAM_BLUE:TEAM_RED);
    if(!flag)return NULL;
    at=VectorLength(flag->s.origin)>0?flag->s.origin:flag->r.currentOrigin;
    if((defender.role==DROLE_CHASE || defender.returning) && CvarFloat("bot_chaserReturnInBox",0) && (flag->s.eFlags&EF_NODRAW)) {
        gentity_t *own=DroppedFlag(self);
        if(own && InFlagBox(own->r.currentOrigin,at,CvarFloat("bot_defenderFlagKeepOutMargin",40)+32))return NULL;
    }
    return at;
}
// 0 when a straight walk from the defender to `to` would cross the keep-out box.
static qboolean StraightOk(gentity_t *self,const float *to) {
    const float *f=KeepOutFlag(self);float margin=CvarFloat("bot_defenderFlagKeepOutMargin",40);int i;
    if(!f)return qtrue;
    for(i=0;i<=8;i++) {
        vec3_t p;VectorMA(self->client->ps.origin,i/8.0f,to,p);
        VectorMA(p,-i/8.0f,self->client->ps.origin,p);
        if(InFlagBox(p,f,margin))return qfalse;
    }
    return qtrue;
}
// 1 when `goal` is inside the keep-out box; `out` is then the cell to use instead.
static int FlagKeepOut(gentity_t *self,const float *goal,vec3_t out) {
    const float *f=KeepOutFlag(self);float margin=CvarFloat("bot_defenderFlagKeepOutMargin",40),best=0,levelZ;int i,n,have=0;
    if(!f || !InFlagBox(goal,f,margin)) {defender.keepOutActive=0;return 0;}
    if(defender.keepOutHave && level.time-defender.keepOutTime<1000 && Distance(f,defender.keepOutFlag)<8) {
        VectorCopy(defender.keepOutSpot,out);return 1;
    }
    n=Graph_CellCount();levelZ=CvarFloat("bot_defenderFlagKeepOutLevel",64);
    for(i=0;i<n;i++) {
        const graphCell_t *c=Graph_Cell(i);vec3_t p;float score;
        if(c->flags || c->mover)continue;
        VectorSet(p,c->ix*(float)GRAPH_GRID,c->iy*(float)GRAPH_GRID,c->z);
        if(fabsf(p[2]-f[2])>levelZ || Distance(p,f)>400 || InFlagBox(p,f,margin))continue;
        score=Distance(p,goal)+.25f*Distance(p,self->client->ps.origin);
        if(c->link[0]<0 || c->link[1]<0 || c->link[2]<0 || c->link[3]<0)score+=64;   // prefer interior cells
        if(!have || score<best) {best=score;VectorCopy(p,out);have=1;}
    }
    if(!have) {defender.keepOutActive=0;return 0;}
    VectorCopy(out,defender.keepOutSpot);VectorCopy(f,defender.keepOutFlag);defender.keepOutTime=level.time;defender.keepOutHave=1;
    if(!defender.keepOutActive) {
        defender.keepOutActive=1;defender.keepOuts++;
        DefenderPrint("[DEFENDER] FLAG_KEEPOUT level=%d role=%s goal=%.0f,%.0f,%.0f flag=%.0f,%.0f,%.0f spot=%.0f,%.0f,%.0f self=%.0f,%.0f,%.0f keepouts=%d\n",
            level.time,roleNames[defender.role],goal[0],goal[1],goal[2],f[0],f[1],f[2],out[0],out[1],out[2],
            self->client->ps.origin[0],self->client->ps.origin[1],self->client->ps.origin[2],defender.keepOuts);
    }
    return 1;
}

// ---- capturing through the team's own mines (2026-12-28): somebody shoots the mines, an enemy who tries to grab
// the flag dies in them, or the carrier dies running in and an unpressured base picks the flag up and captures.
#define CAPTURE_LURE 700.0f          // an enemy this near the mines is about to set them off
#define CAPTURE_NEAR 2000.0f         // the carrier this near its stand: the base clears the way
#define CAPTURE_SELF 230.0f          // from a mine that is shot: its blast is 256 (85 in OpenJK's own code, which cuts it to a third)
#define CAPTURE_FREE 700.0f
#define CAPTURE_GRAB 900.0f          // the base fetches a dropped enemy flag this near its own stand
static qboolean FlagHome(gentity_t *self);
static int TeamMine(const gentity_t *self,const gentity_t *e) {
    return e->inuse && e->classname && !strcmp(e->classname,"laserTrap") && !e->count && e->takedamage && e->parent && e->parent->client &&
           e->parent->client->sess.sessionTeam==self->client->sess.sessionTeam && e->s.pos.trType==TR_STATIONARY;
}
static int FoeMine(const gentity_t *self,const gentity_t *e) {
    return e->inuse && e->classname && !strcmp(e->classname,"laserTrap") && !e->count && e->takedamage && e->parent && e->parent->client &&
           e->parent->client->sess.sessionTeam!=self->client->sess.sessionTeam && e->s.pos.trType==TR_STATIONARY;
}
static int shootFoeMines;            // Bot2_ShootMines: the enemy's, for CampClear
static const float *TeamStand(int team) {
    const gentity_t *flag=Bot2_BaseFlag(team);
    return flag?(VectorLength(flag->s.origin)>0?flag->s.origin:flag->r.currentOrigin):NULL;
}
int Bot2_CaptureMined(const gentity_t *self,float near,gentity_t **carrier,vec3_t stand) {
    int team=self->client->sess.sessionTeam,i,n=0;const gentity_t *flag;const float *at;
    if(!g_friendlyFire.integer || !CvarFloat("bot_captureMines",1) || (team!=TEAM_RED && team!=TEAM_BLUE))return 0;
    flag=Bot2_BaseFlag(team);at=TeamStand(team);
    if(!at || (flag->s.eFlags&EF_NODRAW))return 0;   // its own flag is away: no capture
    *carrier=NULL;
    for(i=0;i<level.maxclients;i++) {
        gentity_t *o=&g_entities[i];
        if(o->inuse && o->client && o->health>0 && o->client->sess.sessionTeam==team &&
           o->client->ps.powerups[team==TEAM_RED?PW_BLUEFLAG:PW_REDFLAG] && Distance(o->client->ps.origin,at)<near)*carrier=o;
    }
    // bot_captureTest 1 (default 0): as if a carrier were always on its way in, to check the shooting without waiting for one.
    if(!*carrier && !(near>=CAPTURE_NEAR && CvarFloat("bot_captureTest",0)>0))return 0;
    VectorCopy(at,stand);
    for(i=MAX_CLIENTS;i<level.num_entities;i++)if(TeamMine(self,&g_entities[i]) && Distance(g_entities[i].r.currentOrigin,at)<300)n++;
    return n;
}
// Known as the bot itself would: in sight, or within hearing.
int Bot2_MinesLure(const gentity_t *self,const gentity_t *carrier,const vec3_t stand) {
    float hear=CvarFloat("bot_defenderHearRange",1500),mine=carrier?Distance(carrier->client->ps.origin,stand):1e9f;int i;
    for(i=0;i<level.maxclients;i++) {
        const gentity_t *o=&g_entities[i];float d;
        if(!o->inuse || !o->client || o->health<=0 || (o->client->sess.sessionTeam!=TEAM_RED && o->client->sess.sessionTeam!=TEAM_BLUE) ||
           o->client->sess.sessionTeam==self->client->sess.sessionTeam || Distance(o->client->ps.origin,self->client->ps.origin)>hear)continue;
        d=Distance(o->client->ps.origin,stand);
        if(d<CAPTURE_LURE && d<mine && fabsf(o->client->ps.origin[2]-stand[2])<200)return 1;
    }
    return 0;
}
// The first two times the base shot its mines in matches an enemy 900 u from the stand took the flag 2 s later, with the carrier at 1,400
// and 1,550 (records/2026-12-27-friendly-fire.md).
#define CAPTURE_RACE 200.0f          // the carrier has to be this much nearer
int Bot2_CaptureRaced(const gentity_t *self,const gentity_t *carrier,const vec3_t stand) {
    static int said[MAX_CLIENTS];
    float hear=CvarFloat("bot_defenderHearRange",1500),mine=carrier?Distance(carrier->client->ps.origin,stand):1e9f;int i,c=self->s.number;
    for(i=0;i<level.maxclients;i++) {
        const gentity_t *o=&g_entities[i];float d;
        if(!o->inuse || !o->client || o->health<=0 || (o->client->sess.sessionTeam!=TEAM_RED && o->client->sess.sessionTeam!=TEAM_BLUE) ||
           o->client->sess.sessionTeam==self->client->sess.sessionTeam || Distance(o->client->ps.origin,self->client->ps.origin)>hear)continue;
        d=Distance(o->client->ps.origin,stand);
        if(d>=mine+CAPTURE_RACE)continue;
        if(level.time-said[c]>1000 || level.time<said[c]) {
            said[c]=level.time;
            trap->Print("[MINES] KEEP level=%d client=%d enemy=%d to_stand=%.0f carrier=%.0f\n",level.time,c,i,d,mine);
        }
        return 1;
    }
    return 0;
}
int Bot2_CaptureBaseFree(const gentity_t *carrier,const vec3_t stand) {
    int i,k;
    for(i=0;i<level.maxclients;i++) {
        const gentity_t *b=&g_entities[i];int slot=DefenderSlot(i),free=1;
        if(slot<0 || !b->inuse || !b->client || b->health<=0 || !defenders[slot].armed || defenders[slot].client!=i || defenders[slot].role!=DROLE_BASE ||
           b->client->sess.sessionTeam!=carrier->client->sess.sessionTeam || Distance(b->client->ps.origin,stand)>CAPTURE_FREE)continue;
        for(k=0;k<level.maxclients && free;k++) {
            const gentity_t *o=&g_entities[k];
            if(o->inuse && o->client && o->health>0 && (o->client->sess.sessionTeam==TEAM_RED || o->client->sess.sessionTeam==TEAM_BLUE) &&
               o->client->sess.sessionTeam!=b->client->sess.sessionTeam && Distance(o->client->ps.origin,b->client->ps.origin)<CAPTURE_FREE)free=0;
        }
        if(free)return 1;
    }
    return 0;
}
int Bot2_ShootMines(gentity_t *self,vec3_t view,int *weapon,int *mode,int *fire) {
    static struct {int time,shot,mine;} last[MAX_CLIENTS];
    static const int guns[4]={WP_REPEATER,WP_BRYAR_PISTOL,WP_BLASTER,WP_FLECHETTE};
    playerState_t *ps=&self->client->ps;const gentity_t *best=NULL;float bestD=1e9f;int i,w=WP_NONE,m=BOT2_AIM_PRIMARY,c=self->s.number;
    vec3_t eye;bot2_aimTarget_t t;bot2_aimSolution_t sol;bot2_aimHuman_t h;float left;
    *fire=0;
    VectorCopy(ps->origin,eye);eye[2]+=ps->viewheight;
    for(i=MAX_CLIENTS;i<level.num_entities;i++) {
        const gentity_t *e=&g_entities[i];trace_t tr;float d;int k,near=0;
        if(!(shootFoeMines?FoeMine(self,e):TeamMine(self,e)))continue;
        d=Distance(ps->origin,e->r.currentOrigin);
        if(d<CAPTURE_SELF || d>1200)continue;
        if(i==last[c].mine && level.time-last[c].time<500)d*=.3f;   // the one it is aiming at
        if(d>=bestD)continue;
        for(k=0;k<level.maxclients;k++) {
            const gentity_t *o=&g_entities[k];
            if(o->inuse && o->client && o->health>0 && o->client->sess.sessionTeam==self->client->sess.sessionTeam &&
               Distance(o->client->ps.origin,e->r.currentOrigin)<CAPTURE_SELF)near=1;
        }
        if(near)continue;
        trap->Trace(&tr,eye,NULL,NULL,e->r.currentOrigin,c,MASK_SHOT,qfalse,0,0);
        if(tr.fraction<1 && tr.entityNum!=i)continue;
        best=e;bestD=d;
    }
    if(!best)return 0;
    bestD=Distance(ps->origin,best->r.currentOrigin);last[c].mine=best->s.number;
    // The gun in hand if it is one of these, else the first of them it has.
    for(i=-1;i<4 && w==WP_NONE;i++) {
        int g=i<0?ps->weapon:guns[i];
        if(i<0 && g!=WP_REPEATER && g!=WP_BRYAR_PISTOL && g!=WP_BLASTER && g!=WP_FLECHETTE)continue;
        if((ps->stats[STAT_WEAPONS]&(1<<g)) && ps->ammo[weaponData[g].ammoIndex]>=weaponData[g].energyPerShot)w=g;
    }
    if(w==WP_NONE)return 0;
    memset(&t,0,sizeof(t));VectorCopy(best->r.currentOrigin,t.origin);VectorCopy(best->r.mins,t.mins);VectorCopy(best->r.maxs,t.maxs);t.skip=best->s.number;
    t.grounded=qtrue;t.origin[2]+=1.5f;   // it lies still: forecast as falling, the bolts went into the floor 10-30 u short of it
    // The repeater's ball takes all of them with one burst.
    if(w==WP_REPEATER && ps->ammo[weaponData[w].ammoIndex]>=weaponData[w].altEnergyPerShot && (Bot2_AimSolveDirect(eye,w,BOT2_AIM_ALT,&t,&sol)&BOT2_AIM_OK) &&
       !(sol.flags&BOT2_AIM_RANGE) && !Bot2_TeamHold(self,NULL,eye,w,BOT2_AIM_ALT,&sol,NULL))m=BOT2_AIM_ALT;
    else if(!(Bot2_AimSolveDirect(eye,w,BOT2_AIM_PRIMARY,&t,&sol)&BOT2_AIM_OK))return 0;
    memset(&h,0,sizeof(h));h.lagMs=100;h.turnRate=CvarFloat("bot_aimTurnRate",500);
    if(level.time-last[c].time>100 || level.time<last[c].time)Bot2_AimHumanReset(c,ps->viewangles);
    last[c].time=level.time;
    left=Bot2_AimHumanStep(c,sol.angles,&h,view);
    *weapon=w;*mode=m;
    *fire=ps->weapon==w && ps->weaponstate==WEAPON_READY && ps->weaponTime<=0 && left<(m==BOT2_AIM_ALT?3:max(.5f,atan2f(3.5f,bestD)*180/(float)M_PI));
    if(*fire && (level.time-last[c].shot>1000 || level.time<last[c].shot)) {
        last[c].shot=level.time;
        trap->Print("[MINES] SHOOT level=%d client=%d gun=%d mode=%d distance=%.0f\n",level.time,c,w,m,bestD);
    }
    return 1;
}
// Where the base shoots them from: the nearest floor out of the blast of all of them, with one in view. 1 with `out`; 0 when it is
// there already or there is none.
static int CaptureStep(gentity_t *self,vec3_t out) {
    static struct {int time,have;vec3_t spot;} kept[DEFENDER_MAX];
    int k=(int)(defenderCur-defenders),i,j,n=0,count=Graph_CellCount();float best=0,near=1e9f;const float *o=self->client->ps.origin;vec3_t mines[8];
    for(i=MAX_CLIENTS;i<level.num_entities && n<8;i++)if(TeamMine(self,&g_entities[i]) && Distance(g_entities[i].r.currentOrigin,o)<1200)
        {VectorCopy(g_entities[i].r.currentOrigin,mines[n]);near=min(near,Distance(mines[n],o));n++;}
    if(!n || near>CAPTURE_SELF+10)return 0;
    if(kept[k].time && level.time>=kept[k].time && level.time-kept[k].time<800) {VectorCopy(kept[k].spot,out);return kept[k].have;}
    kept[k].time=level.time;kept[k].have=0;
    for(i=0;i<count;i++) {
        const graphCell_t *c=Graph_Cell(i);vec3_t p,eye;trace_t tr;float d;int seen=0;
        if(c->flags || c->mover || c->link[0]<0 || c->link[1]<0 || c->link[2]<0 || c->link[3]<0)continue;
        VectorSet(p,c->ix*(float)GRAPH_GRID,c->iy*(float)GRAPH_GRID,c->z);d=Distance(p,o);
        if(d>700 || fabsf(p[2]-o[2])>100 || (kept[k].have && d>=best))continue;
        for(j=0;j<n && Distance(p,mines[j])>CAPTURE_SELF+30;j++) {}
        if(j<n)continue;
        VectorCopy(p,eye);eye[2]+=self->client->ps.viewheight;
        for(j=0;j<n && !seen;j++) {trap->Trace(&tr,eye,NULL,NULL,mines[j],self->s.number,MASK_SOLID,qfalse,0,0);seen=tr.fraction>=.97f;}
        if(!seen)continue;
        best=d;kept[k].have=1;VectorCopy(p,kept[k].spot);
    }
    VectorCopy(kept[k].spot,out);
    return kept[k].have;
}
// 1 when the base is to clear the way in for its carrier now.
static int CaptureClear(gentity_t *self,const defenderSeen_t *seen) {
    gentity_t *carrier;vec3_t stand;
    return defender.role==DROLE_BASE && !defender.minePress && Bot2_CaptureMined(self,CAPTURE_NEAR,&carrier,stand) &&
           (CvarFloat("bot_captureTest",0)>=2 || !Bot2_CaptureRaced(self,carrier,stand)) &&
           !(seen && seen->visible && Distance(seen->origin,self->client->ps.origin)<500);
}
// bot_campMines 1 (default 1): the camper on its way to the enemy flag shoots the mines round it instead of running through them (8 matches:
// 2,310 health and 8 deaths). From outside their blast, at most CAMP_CLEAR_MS at a time, not with an enemy on top of it.
#define CAMP_CLEAR_MS 1800
#define CAMP_CLEAR_AGAIN 6000
static int CampClear(gentity_t *self,const defenderSeen_t *seen) {
    static int since[DEFENDER_MAX];
    int k=(int)(defenderCur-defenders),i,n=0;float d=Distance(self->client->ps.origin,defender.enemyStand);const gentity_t *flag;
    if(defender.role!=DROLE_CAMPER || !CvarFloat("bot_campMines",1) || !defender.job || strcmp(defender.job,"take") || d>800 ||
       fabsf(self->client->ps.origin[2]-defender.enemyStand[2])>150 || self->client->ps.powerups[PW_REDFLAG] || self->client->ps.powerups[PW_BLUEFLAG] ||
       (seen && seen->visible && Distance(seen->origin,self->client->ps.origin)<300))return 0;
    flag=Bot2_BaseFlag(self->client->sess.sessionTeam==TEAM_RED?TEAM_BLUE:TEAM_RED);
    if(!flag || (flag->s.eFlags&EF_NODRAW))return 0;
    if(since[k] && level.time>=since[k] && level.time-since[k]>CAMP_CLEAR_MS && level.time-since[k]<CAMP_CLEAR_AGAIN)return 0;
    for(i=MAX_CLIENTS;i<level.num_entities;i++)if(FoeMine(self,&g_entities[i]) && Distance(g_entities[i].r.currentOrigin,defender.enemyStand)<300)n++;
    if(!n)return 0;
    if(!since[k] || level.time<since[k] || level.time-since[k]>=CAMP_CLEAR_AGAIN)since[k]=level.time;
    return n;
}
// bot_baseMineClear 1 (default 1): with an enemy near its stand about to set the mines off, or one of them about to go off by itself, the base
// keeps out of their blast (8 matches: 3,204 health and 17 deaths by its own). A goal within it is moved to the nearest floor outside, and
// on from there from side to side.
#define OWN_BLAST 262.0f
#define OWN_FOE 1300.0f       // 1.5 s before one at 500 u/s is on the mines
#define OWN_FOE_ON 330.0f     // on them: they go off one after the other, 0.1 s apart, and it ran in after the flag at the first
static int OwnBlast(gentity_t *self,const float *goal,vec3_t out) {
    static struct {int time;vec3_t spot;} kept[DEFENDER_MAX];
    static int said[DEFENDER_MAX];
    int k=(int)(defenderCur-defenders),i,j,n=0,ends=0,foe=0,on=0,in=0,count,have=0;float best=0;const float *o=self->client->ps.origin;vec3_t mines[8];
    const char *job=defender.job?defender.job:"";
    if(defender.role!=DROLE_BASE || !CvarFloat("bot_baseMineClear",1) || !strcmp(job,"clear_mines") || !strcmp(job,"cap_drop") ||
       !strcmp(job,"return_flag") || !strcmp(job,"medpack") || !strcmp(job,"to_carrier"))return 0;
    if(Distance(o,defender.stand)>900)return 0;
    for(i=MAX_CLIENTS;i<level.num_entities && n<8;i++) {
        const gentity_t *e=&g_entities[i];
        if(!TeamMine(self,e) || Distance(e->r.currentOrigin,defender.stand)>300)continue;
        VectorCopy(e->r.currentOrigin,mines[n]);n++;
        if(e->genericValue15-level.time<1000)ends=1;
        if(Distance(e->r.currentOrigin,o)<OWN_BLAST || Distance(e->r.currentOrigin,goal)<OWN_BLAST)in=1;
    }
    if(!n || !in)return 0;
    for(i=0;i<level.maxclients;i++) {
        const gentity_t *e=&g_entities[i];float d;
        if(!e->inuse || !e->client || e->health<=0 || (e->client->sess.sessionTeam!=TEAM_RED && e->client->sess.sessionTeam!=TEAM_BLUE) ||
           e->client->sess.sessionTeam==self->client->sess.sessionTeam || fabsf(e->client->ps.origin[2]-defender.stand[2])>250)continue;
        d=Distance(e->client->ps.origin,defender.stand);
        if(d<OWN_FOE)foe=1;
        if(d<OWN_FOE_ON)on=1;
    }
    // Nothing of its own to do there is worth the blast, but laying them, or going after a flag that has left.
    if(!ends && !on && (!foe || defender.chasing || !strcmp(job,"mines") || !FlagHome(self)))return 0;
    if(kept[k].time && level.time>=kept[k].time && level.time-kept[k].time<700 && Distance(kept[k].spot,o)>40) {VectorCopy(kept[k].spot,out);return 1;}
    count=Graph_CellCount();
    for(i=0;i<count;i++) {
        const graphCell_t *c=Graph_Cell(i);vec3_t p;float d,score;
        if(c->flags || c->mover || c->link[0]<0 || c->link[1]<0 || c->link[2]<0 || c->link[3]<0)continue;
        VectorSet(p,c->ix*(float)GRAPH_GRID,c->iy*(float)GRAPH_GRID,c->z);d=Distance(p,o);
        if(d>700 || fabsf(p[2]-defender.stand[2])>100)continue;
        score=.4f*Distance(p,goal)+d+(d<110?250:0);
        if(have && score>=best)continue;
        for(j=0;j<n && Distance(p,mines[j])>OWN_BLAST;j++) {}
        if(j<n)continue;
        best=score;have=1;VectorCopy(p,out);
    }
    if(!have)return 0;
    kept[k].time=level.time;VectorCopy(out,kept[k].spot);
    if(level.time-said[k]>3000 || level.time<said[k]) {
        said[k]=level.time;
        trap->Print("[MINES] CLEAR_OF level=%d client=%d %s mines=%d to=%.0f,%.0f\n",level.time,self->s.number,ends?"ending":"enemy",n,out[0],out[1]);
    }
    return 1;
}
// The base takes an enemy flag that a carrier dropped by the base's own stand, with its own flag home, and caps it.
static int CaptureGrab(const gentity_t *self,const gentity_t *flag) {
    const float *at=TeamStand(self->client->sess.sessionTeam);const gentity_t *own=Bot2_BaseFlag(self->client->sess.sessionTeam);
    return defender.role==DROLE_BASE && CvarFloat("bot_captureGrab",1) && flag && at && own && !(own->s.eFlags&EF_NODRAW) &&
           Distance(flag->r.currentOrigin,at)<CAPTURE_GRAB && fabsf(flag->r.currentOrigin[2]-at[2])<200 &&
           !Bot2_DropOutOfReach(self->s.number,(gentity_t *)flag,self->client->sess.sessionTeam==TEAM_RED?TEAM_BLUE:TEAM_RED);
}
// Friendly fire: a goal in reach of a teammate's mines is moved to the nearest floor out of it, unless it brings the enemy flag in or its own
// lies about. The way there goes round them (bot2_move.c ForbidSync).
static int MineKeepOut(gentity_t *self,const float *goal,vec3_t out) {
    static struct {int time;vec3_t goal,spot;} kept[DEFENDER_MAX];
    int k=(int)(defenderCur-defenders),i,n,have=0;float best=0;vec3_t mins,maxs;
    const playerState_t *ps=&self->client->ps;
    if(!(defender.role==DROLE_CHASE && Bot2_FoeMineBox(self->s.number,mins,maxs)) &&
       (defender.role==DROLE_BASE || !g_friendlyFire.integer || ps->powerups[PW_REDFLAG] || ps->powerups[PW_BLUEFLAG] || !FlagHome(self) ||
        !Bot2_TeamMineBox(self->s.number,mins,maxs)))return 0;
    if(goal[0]<mins[0] || goal[0]>maxs[0] || goal[1]<mins[1] || goal[1]>maxs[1] || goal[2]<mins[2] || goal[2]>maxs[2])return 0;
    if(kept[k].time && level.time>=kept[k].time && level.time-kept[k].time<1000 && Distance(goal,kept[k].goal)<64) {VectorCopy(kept[k].spot,out);return 1;}
    n=Graph_CellCount();
    for(i=0;i<n;i++) {
        const graphCell_t *c=Graph_Cell(i);vec3_t p;float score;
        if(c->flags || c->mover || c->link[0]<0 || c->link[1]<0 || c->link[2]<0 || c->link[3]<0)continue;
        VectorSet(p,c->ix*(float)GRAPH_GRID,c->iy*(float)GRAPH_GRID,c->z);
        if(fabsf(p[2]-goal[2])>64 || Distance(p,goal)>600 || (p[0]>=mins[0] && p[0]<=maxs[0] && p[1]>=mins[1] && p[1]<=maxs[1]))continue;
        score=Distance(p,goal)+.5f*Distance(p,ps->origin);
        if(!have || score<best) {best=score;VectorCopy(p,out);have=1;}
    }
    if(!have)return 0;
    kept[k].time=level.time;VectorCopy(goal,kept[k].goal);VectorCopy(out,kept[k].spot);
    return 1;
}
// The same keep-out for the routes: a goal outside the box can
// still be reached over it, as chase D walked off the runner's stand after a
// capture, across the flag, toward its post (b1-merge record: 9 pickups in 24
// worlds). bot_defenderFlagKeepOutRoute (default 1): 1 the box is a forbidden
// volume of the defender's plans and searches (records/2026-10-09-flag-avoid.md: Graph_ForbidSet, Bot2_ForecastForbidSet and
// the walk's target, bot2_move.c ForbidSync); 0 none. The old nine-body
// lattice (2) was removed; any nonzero value is the box.
// Returns 1 and the flag's origin and box (hull origins: the pickup box plus the margin) when this
// client is a declared defender that keeps out of it, else 0; *mode the cvar.
int Bot2_DefenderKeepOutBox(int clientNum,vec3_t at,vec3_t mins,vec3_t maxs,int *mode) {
    defenderState_t *was=defenderCur;const float *f=NULL;int slot=DefenderSlot(clientNum);float margin;
    if(mode)*mode=(int)CvarFloat("bot_defenderFlagKeepOutRoute",1);
    if(slot<0 || !defenders[slot].armed || defenders[slot].client!=clientNum)return 0;
    defenderCur=&defenders[slot];
    f=KeepOutFlag(&g_entities[clientNum]);
    defenderCur=was;
    if(!f)return 0;
    margin=CvarFloat("bot_defenderFlagKeepOutMargin",40);
    VectorCopy(f,at);
    VectorSet(mins,f[0]-50-margin,f[1]-36-margin,f[2]-36-margin);
    VectorSet(maxs,f[0]+44+margin,f[1]+36+margin,f[2]+36+margin);
    return 1;
}

// Diagnostic (both route modes): a base or chase D's origin entering the
// keep-out box prints one [FLAGBOX] line (records/2026-10-09-flag-avoid.md).
// flag= the enemy flag's state: home on its stand, dropped, or away (carried;
// the box is then the empty stand's).
static void FlagBoxWatch(gentity_t *self) {
    const float *f=KeepOutFlag(self);int in;
    in=f && self->health>0 && InFlagBox(self->client->ps.origin,f,CvarFloat("bot_defenderFlagKeepOutMargin",40));
    if(in && !defender.inFlagBox) {
        defender.flagBoxEntries++;
        trap->Print("[FLAGBOX] enter level=%d client=%d role=%s flag=%s goal_in=%d mode=%d self=%.0f,%.0f,%.0f flag_at=%.0f,%.0f,%.0f entries=%d\n",
            level.time,self->s.number,roleNames[defender.role],EnemyFlag(self,qtrue)?"dropped":EnemyFlag(self,qfalse)?"home":"away",
            InFlagBox(defender.moveGoal,f,CvarFloat("bot_defenderFlagKeepOutMargin",40)),(int)CvarFloat("bot_defenderFlagKeepOutRoute",1),
            self->client->ps.origin[0],self->client->ps.origin[1],self->client->ps.origin[2],f[0],f[1],f[2],defender.flagBoxEntries);
    }
    defender.inFlagBox=in;
}

// Every movement goal of a defender goes through here; the goal is kept for
// the carry diagnostic (CARRY_SAMPLE goal=).
// bot_defenderGroundGoal 1 (default 0): a goal with no floor cell by it (the planner takes one within 64 u) is a carrier
// seen in mid-jump: no route, and the bot stood until the goal moved, the most common way a chasing base defender stood
// still (records/2026-12-22-ground-goal.md). The floor under it, when that is at most GROUND_GOAL_DROP down; over
// a pit the last goal that had a floor; at that one, the nearest floor about its height; else the pit's floor.
#define GROUND_GOAL_DROP 200.0f
static struct {vec3_t at;int have;} groundGoal[MAX_CLIENTS];
static const float *GroundGoal(gentity_t *self,const float *goal,float *out) {
    int n=self->s.number,cell;trace_t tr;vec3_t down;float deep=0;
    if(CvarFloat("bot_defenderGroundGoal",0)<=0 || Graph_CellCount()<=0)return goal;
    if(Graph_Nearest(goal,64,64)>=0) {VectorCopy(goal,groundGoal[n].at);groundGoal[n].have=level.time;return goal;}
    VectorCopy(goal,down);down[2]-=4096;
    trap->Trace(&tr,goal,NULL,NULL,down,ENTITYNUM_NONE,MASK_PLAYERSOLID&~CONTENTS_BODY,qfalse,0,0);
    if(!tr.startsolid && tr.fraction<1 && Graph_Nearest(tr.endpos,64,64)>=0) {
        VectorCopy(tr.endpos,out);out[2]+=24;deep=goal[2]-tr.endpos[2];
        if(deep<=GROUND_GOAL_DROP+24)return out;
    }
    if(groundGoal[n].have && level.time>=groundGoal[n].have && level.time-groundGoal[n].have<5000) {
        vec3_t flat;
        if(Distance(self->client->ps.origin,groundGoal[n].at)>128)return groundGoal[n].at;
        VectorSet(flat,goal[0],goal[1],groundGoal[n].at[2]);
        if((cell=Graph_Nearest(flat,384,128))>=0) {
            const graphCell_t *c=Graph_Cell(cell);
            VectorSet(out,c->ix*(float)GRAPH_GRID,c->iy*(float)GRAPH_GRID,c->z);return out;
        }
    }
    return deep>0?out:goal;
}

static void DefenderMove(int clientNum,gentity_t *self,usercmd_t *cmd,const float *goal) {
    vec3_t spot,ground;
    goal=GroundGoal(self,goal,ground);
    if(MineKeepOut(self,goal,spot) || OwnBlast(self,goal,spot))goal=spot;
    if(FlagKeepOut(self,goal,spot))goal=spot;
    VectorCopy(goal,defender.moveGoal);defender.viewMoves++;
    Bot2_ExecuteMovement(clientNum,cmd,(float *)goal);
    Move_GuestRawCommand(clientNum,cmd);
}

// The own and the enemy flag stands, for the team it is on now: read at the
// release and again after a team change (forceteam).
static void Stands(gentity_t *ent) {
    gentity_t *flag;playerState_t *ps=&ent->client->ps;
    defender.standTeam=ent->client->sess.sessionTeam;
    flag=G_Find(NULL,FOFS(classname),ent->client->sess.sessionTeam==TEAM_RED?"team_CTF_redflag":"team_CTF_blueflag");
    if(flag)VectorCopy(VectorLength(flag->s.origin)>0?flag->s.origin:flag->r.currentOrigin,defender.stand);
    else VectorCopy(ps->origin,defender.stand);
    // The carrier's home: the runner's own flag stand (map knowledge).
    flag=G_Find(NULL,FOFS(classname),ent->client->sess.sessionTeam==TEAM_RED?"team_CTF_blueflag":"team_CTF_redflag");
    if(flag)VectorCopy(VectorLength(flag->s.origin)>0?flag->s.origin:flag->r.currentOrigin,defender.enemyStand);
}

// The posts, the own flag stand and the weapon, at the release.
// bot_autoSpots (default 0; 1 in play): spots by formula (bot2_spots.c), 1 where the map has none of its own set, 2 instead of those too.
// The camper's are the guard's of the enemy flag.
static void AutoSpots(gentity_t *ent,int kind,vec3_t *out,int *count,int max) {
    int on=(int)CvarFloat("bot_autoSpots",0),team=ent->client->sess.sessionTeam,n;vec3_t at[SPOTS_MAX];
    if(on<=0 || (on<2 && *count))return;
    if(defender.role==DROLE_CAMPER)team=team==TEAM_RED?TEAM_BLUE:TEAM_RED;
    if((n=Bot2_AutoSpots(team,kind,at,min(max,SPOTS_MAX)))>0) {memcpy(out,at,n*sizeof(at[0]));*count=n;}
}
static void GuardSetup(gentity_t *ent) {
    char text[512],*cursor;playerState_t *ps=&ent->client->ps;int w;
    defender.postCount=0;defender.post=0;defender.lastShot=-100000;
    trap->Cvar_VariableStringBuffer(RoleCvar("Posts"),text,sizeof(text));
    for(cursor=text;*cursor && defender.postCount<DEFENDER_POSTS;) {
        float *p=defender.posts[defender.postCount];
        if(sscanf(cursor,"%f %f %f",&p[0],&p[1],&p[2])==3)defender.postCount++;
        while(*cursor && *cursor!=';')cursor++;
        if(*cursor==';')cursor++;
    }
    AutoSpots(ent,defender.role==DROLE_CHASE?SPOTS_OUTER:SPOTS_GUARD,defender.posts,&defender.postCount,DEFENDER_POSTS);
    if(!defender.postCount) {VectorCopy(ps->origin,defender.posts[0]);defender.postCount=1;}
    Stands(ent);
    w=trap->Cvar_VariableIntegerValue("bot_defenderWeapon");
    defender.weapon=w>WP_SABER && w<WP_NUM_WEAPONS?w:0;
    defender.mode=trap->Cvar_VariableIntegerValue("bot_defenderAlt")?BOT2_AIM_ALT:BOT2_AIM_PRIMARY;
    defender.loadoutCount=0;
    {
        char list[64],*c;
        trap->Cvar_VariableStringBuffer("bot_defenderWeapons",list,sizeof(list));
        for(c=list;*c && defender.loadoutCount<8;) {
            int n;
            while(*c==' ' || *c=='\t')c++;   // "11, 8a": the alt flag follows the digits, not a space
            n=atoi(c);
            while(*c>='0' && *c<='9')c++;
            if(n>WP_SABER && n<WP_NUM_WEAPONS) {
                defender.loadout[defender.loadoutCount]=n;defender.loadoutMode[defender.loadoutCount]=*c=='a'?BOT2_AIM_ALT:BOT2_AIM_PRIMARY;
                defender.loadoutCount++;
            }
            while(*c && *c!=',')c++;
            if(*c==',')c++;
        }
        if(defender.loadoutCount) {defender.weapon=defender.loadout[0];defender.mode=defender.loadoutMode[0];}
    }
    for(w=0;!releaseInPlace && (w<defender.loadoutCount || (w==0 && defender.weapon));w++) {
        int give=defender.loadoutCount?defender.loadout[w]:defender.weapon;
        ps->stats[STAT_WEAPONS]|=1<<give;
        ps->ammo[weaponData[give].ammoIndex]=ammoData[weaponData[give].ammoIndex].max;
    }
    defender.damageHits=ps->persistant[PERS_HITS];
    defender.mineSpotCount=ParsePoints(RoleCvar("MineSpots"),defender.mineSpots,DEFENDER_MINE_SPOTS);
    if(defender.role==DROLE_BASE)AutoSpots(ent,SPOTS_MINES,defender.mineSpots,&defender.mineSpotCount,DEFENDER_MINE_SPOTS);
    if(defender.mineSpotCount && trap->Cvar_VariableIntegerValue("bot_defenderMines")>0 && defender.role!=DROLE_CHASE && defender.role!=DROLE_CAMPER && !releaseInPlace) {
        // Declared fixture setup, as the loadout: the mines it starts with; after a death it picks them up.
        ps->stats[STAT_WEAPONS]|=1<<WP_TRIP_MINE;
        ps->ammo[weaponData[WP_TRIP_MINE].ammoIndex]=ammoData[weaponData[WP_TRIP_MINE].ammoIndex].max;
    }
    defender.ambushCount=ParsePoints(RoleCvar("AmbushPosts"),defender.ambush,DEFENDER_AMBUSH_POSTS);
    if(defender.role==DROLE_CHASE)AutoSpots(ent,SPOTS_AMBUSH,defender.ambush,&defender.ambushCount,DEFENDER_AMBUSH_POSTS);
    SnapPoints(ent,"post",defender.posts,&defender.postCount);
    if(!defender.postCount) {VectorCopy(ps->origin,defender.posts[0]);defender.postCount=1;}
    SnapPoints(ent,"ambush",defender.ambush,&defender.ambushCount);
    SnapPoints(ent,"mine",defender.mineSpots,&defender.mineSpotCount);
    defender.mineStand=defender.mineSpotCount;
    if(defender.role==DROLE_BASE && defender.mineSpotCount<DEFENDER_MINE_SPOTS) {
        int more=ParsePoints(RoleCvar("MineExit"),defender.mineSpots+defender.mineStand,DEFENDER_MINE_SPOTS-defender.mineStand);
        SnapPoints(ent,"mine_exit",defender.mineSpots+defender.mineStand,&more);defender.mineSpotCount+=more;
    }
    defender.ambushPost=-1;defender.mineSpot=-1;
    defender.rpItem=-1;defender.rpClaimItem=-1;
    defender.spawnTime=level.time;defender.resetTime=-DEFENDER_RESET_MS;
    DefenderPrint("[DEFENDER] GUARD level=%d role=%s client=%d posts=%d stand=%.1f,%.1f,%.1f weapon=%d guard=%d pull_carrier=%d combo_ms=%d speed=%d\n",
        level.time,roleNames[defender.role],ent->s.number,defender.postCount,defender.stand[0],defender.stand[1],defender.stand[2],defender.weapon,
        trap->Cvar_VariableIntegerValue("bot_defenderGuard"),trap->Cvar_VariableIntegerValue("bot_defenderPullCarrier"),
        trap->Cvar_VariableIntegerValue("bot_defenderComboMs"),ps->fd.forcePowerLevel[FP_SPEED]);
}

// bot_defenderPostState / bot_chaserPostState "health=H force=F speed_ms=S
// weapon=W[a] air=0|1 knock=0|1" (fixture scenarios, unset: the spawn
// state; knock=1 arms the movement's knock recovery at release): the
// defender as it was a moment before a recorded fall, after the loadout is
// given. The weapon is put in hand ready and held as a fresh choice; one not
// in the loadout is refused and the loadout's first stays.
static void PostState(gentity_t *ent) {
    playerState_t *ps=&ent->client->ps;char text[32];int v,k;
    PostStateValue("health",text,sizeof(text));
    if(text[0] && (v=atoi(text))>0 && v<=200)ent->health=ps->stats[STAT_HEALTH]=v;
    PostStateValue("force",text,sizeof(text));
    if(text[0] && (v=atoi(text))>=0 && v<=100)ps->fd.forcePower=v;
    PostStateValue("speed_ms",text,sizeof(text));
    if(text[0] && (v=atoi(text))>0 && v<=60000) {
        ps->fd.forcePowersActive|=1<<FP_SPEED;ps->fd.forcePowerDuration[FP_SPEED]=level.time+v;
    }
    PostStateValue("weapon",text,sizeof(text));
    if(text[0]) {
        int mode=strchr(text,'a')?BOT2_AIM_ALT:BOT2_AIM_PRIMARY;
        v=atoi(text);
        for(k=0;k<defender.loadoutCount;k++)if(defender.loadout[k]==v && defender.loadoutMode[k]==mode)break;
        if(k<defender.loadoutCount && (ps->stats[STAT_WEAPONS]&(1<<v))) {
            defender.weapon=v;defender.mode=mode;defender.switchTime=level.time;
            ps->weapon=v;ps->weaponstate=WEAPON_READY;ps->weaponTime=0;
        } else DefenderPrint("[DEFENDER] REFUSED post weapon=%s not in the loadout\n",text);
    }
    trap->Cvar_VariableStringBuffer(RoleCvar("PostState"),text,sizeof(text));
    if(text[0])DefenderPrint("[DEFENDER] POST_STATE level=%d role=%s health=%d force=%d speed=%d weapon=%d%s ground=%d\n",level.time,
        roleNames[defender.role],ent->health,ps->fd.forcePower,!!(ps->fd.forcePowersActive&(1<<FP_SPEED)),defender.weapon,
        defender.mode==BOT2_AIM_ALT?"a":"",ps->groundEntityNum);
}

// bot_defenderSpeed: Speed at level 3, at the release and at every respawn. A respawn that takes a new Force loadout
// (LightSwitch) sets the powers anew, and the base defender had no Speed for the rest of the match, back on the dark side too.
static void GrantSpeed(gentity_t *ent) {
    if(!trap->Cvar_VariableIntegerValue("bot_defenderSpeed"))return;
    ent->client->ps.fd.forcePowersKnown|=1<<FP_SPEED;
    ent->client->ps.fd.forcePowerLevel[FP_SPEED]=FORCE_LEVEL_3;
}

// The release of one defender (defenderCur is its slot): role, post, Force,
// loadout, then armed. `late` is a defender that was dead at its world's
// release and is armed at its respawn.
static void ReleaseOne(gentity_t *ent,int i,int slot,int late,int releasedAt) {
    memset(&defender,0,sizeof(defender));ForgetSightings((int)(defenderCur-defenders));
    defender.role=slot%3==2?DROLE_CAMPER:slot%3==1?DROLE_CHASE:trap->Cvar_VariableIntegerValue("bot_defenderRole")==1?DROLE_BASE:DROLE_SOLO;
    defender.client=i;defender.releaseTime=releasedAt;defender.fireTime=-1;defender.target=-1;defender.camperGoal=-1;
    if(releaseInPlace)defender.placedSpawn=ent->client->ps.persistant[PERS_SPAWN_COUNT];
    else {
        if(!DefenderPlace(ent))return;
        ent->client->ps.fd.forcePower=100;
    }
    defender.spawnTime=level.time;defender.rpItem=-1;
    GrantSpeed(ent);
    GuardSetup(ent);
    PostState(ent);
    Bot2_AimHumanReset(i,ent->client->ps.viewangles);
    Bot2_ClearState(i);   // a chaser's movement starts from the post
    {
        char knock[8];
        PostStateValue("knock",knock,sizeof(knock));
        if(atoi(knock)==1)Move_DeclareKnock(i);
    }
    defender.armed=qtrue;
    if(late)DefenderPrint("[DEFENDER] RELEASE level=%d client=%d role=%s late=1 released=%d\n",level.time,i,roleNames[defender.role],releasedAt);
    else DefenderPrint("[DEFENDER] RELEASE level=%d client=%d role=%s\n",level.time,i,roleNames[defender.role]);
}

// bot_defenderLateRelease (default 1, records/2026-10-09-flag-avoid.md): a defender dead at
// the release (every fixture releases once a world) has its slot cleared, so nothing of an earlier release leaks,
// and is released at its post when it respawns, with a RELEASE line marked late=1. 0: as before, skipped (never
// armed in that world, or still armed with the earlier release's state).
void Bot2_DefenderRelease(void) {
    int i,late=(int)CvarFloat("bot_defenderLateRelease",1);
    for(i=0;i<level.maxclients;i++) {
        gentity_t *ent=&g_entities[i];
        int slot=DefenderSlot(i);
        if(slot<0 || ent->client->pers.connected!=CON_CONNECTED)continue;
        if(ent->health<=0) {
            if(!late)continue;
            defenderCur=&defenders[slot];
            memset(&defender,0,sizeof(defender));ForgetSightings((int)(defenderCur-defenders));
            defender.role=slot%3==2?DROLE_CAMPER:slot%3==1?DROLE_CHASE:trap->Cvar_VariableIntegerValue("bot_defenderRole")==1?DROLE_BASE:DROLE_SOLO;
            defender.client=i;defender.releaseTime=level.time;defender.pendingRelease=1;
            DefenderPrint("[DEFENDER] RELEASE_PENDING level=%d client=%d role=%s dead=1\n",level.time,i,roleNames[defender.role]);
            continue;
        }
        defenderCur=&defenders[slot];
        ReleaseOne(ent,i,slot,0,level.time);
    }
}

static int OffenseSettled(int i) {
    // Not in the middle of a leap off a ledge either: the change of role starts the movement over.
    return g_entities[i].health>0 && Move_GroundedThisFrame(i) && !Move_SequenceActive(i) && !Move_Leaping(i);
}
static void OffenseTo(int i,int role,int slot) {
    offense[i].enterTime=g_entities[i].client->pers.enterTime;
    if(Bot2_OffenseRole(i)==role && (role==1 || offense[i].slot==slot))return;
    if(role==1) {
        int was=DefenderSlot(i);
        if(was>=0 && defenders[was].client==i)defenders[was].armed=qfalse;
        offense[i].role=1;offense[i].slot=-1;
        Bot2_ClearState(i);
    } else {
        offense[i].role=2;offense[i].slot=slot;
        defenderCur=&defenders[slot];
        releaseInPlace=1;ReleaseOne(&g_entities[i],i,slot,0,level.time);releaseInPlace=0;
    }
    trap->Print("[OFFENSE] ROLE level=%d client=%d team=%d role=%s carrying=%d\n",level.time,i,g_entities[i].client->sess.sessionTeam,
        role==1?"runner":"camper",g_entities[i].client->ps.powerups[PW_REDFLAG] || g_entities[i].client->ps.powerups[PW_BLUEFLAG]);
}
// playas (and adddefender on a listen server) adds a bot in the middle of a match, after the matchstart that arms the defenders: such a one is armed where it
// spawns, in the first frame it is alive.
static int joinArm[DEFENDER_MAX];
static void JoinArmFrame(void) {
    int s,i;
    for(s=0;s<DEFENDER_MAX;s++) {
        if(!joinArm[s])continue;
        if(CvarFloat("bot_startHold",0) || level.time>joinArm[s]+10000 || level.time<joinArm[s]) {joinArm[s]=0;continue;}   // matchstart will, or it never came
        for(i=0;i<level.maxclients;i++) {
            gentity_t *e=&g_entities[i];
            if(DefenderSlot(i)!=s || e->client->pers.connected!=CON_CONNECTED || e->health<=0 || e->client->sess.sessionTeam==TEAM_SPECTATOR)continue;
            defenderCur=&defenders[s];
            releaseInPlace=1;ReleaseOne(e,i,s,0,level.time);releaseInPlace=0;
            joinArm[s]=0;break;
        }
    }
}
void Bot2_OffenseFrame(void) {
    int team,i;
    JoinArmFrame();
    if(!CvarFloat("bot_offenseTwoRunners",0) || CvarFloat("bot_startHold",0))return;
    for(team=TEAM_RED;team<=TEAM_BLUE;team++) {
        int who[2],n=0,slot=-1,flagPw=team==TEAM_RED?PW_BLUEFLAG:PW_REDFLAG,run=-1;
        for(i=0;i<level.maxclients;i++) {
            int kind=OffenseByName(i);
            if(!kind || g_entities[i].client->sess.sessionTeam!=team)continue;
            if(kind>=2)slot=kind-2;
            if(n<2)who[n]=i;
            n++;
        }
        // Its mate left (playas, a kick): the one still here goes back to the role of its name.
        if(n==1) {
            int kind=OffenseByName(who[0]),role=Bot2_OffenseRole(who[0]);
            if(role && role!=(kind>=2?2:1) && OffenseSettled(who[0]))OffenseTo(who[0],kind>=2?2:1,kind>=2?kind-2:-1);
        }
        if(n!=2 || slot<0)continue;   // a pair, one of them the camper by name
        for(i=0;i<2;i++) {
            // Both run until the first grab.
            if(!Bot2_OffenseRole(who[i])) {OffenseTo(who[i],1,-1);offense[who[i]].want=0;}
            if(g_entities[who[i]].health>0 && g_entities[who[i]].client->ps.powerups[flagPw])run=i;
        }
        if(run>=0) {offense[who[run]].want=1;offense[who[!run]].want=2;}
        // The camper's slot is freed before the other takes it.
        for(i=0;i<2;i++)if(offense[who[i]].want==1 && Bot2_OffenseRole(who[i])!=1 && OffenseSettled(who[i]))OffenseTo(who[i],1,-1);
        for(i=0;i<2;i++)if(offense[who[i]].want==2 && Bot2_OffenseRole(who[i])!=2 && Bot2_OffenseRole(who[!i])==1 && OffenseSettled(who[i]))
            OffenseTo(who[i],2,slot);
    }
}

// matchstart: with bot_startHold 1 every Bot2 bot has stood at its spawn since it joined; now all of them spawn again
// in one frame at their team's opening spawn points, with full Force and the spawn's own weapons, the defender roles
// are armed where they stand (no post, nothing given), and the match clock starts at 0:00. Humans are left alone.
void Svcmd_MatchStart_f(void) {
    int i,n=0;
    trap->Cvar_Set("bot_startHold","0");
    level.startTime=level.time;
    trap->SetConfigstring(CS_LEVEL_START_TIME,va("%i",level.startTime));
    memset(offense,0,sizeof(offense));memset(defenders,0,sizeof(defenders));memset(sightings,0,sizeof(sightings));
    // They all move in this frame: one still standing where it waited must not keep a spot from the bot it is meant for.
    if(g_presetInitialSpawns.integer)for(i=0;i<level.maxclients;i++) {
        gentity_t *e=&g_entities[i];
        if(e->inuse && e->client && e->client->pers.connected==CON_CONNECTED && (e->r.svFlags&SVF_BOT) &&
           (Bot2_IsMovementOnly(i) || DefenderSlot(i)>=0))trap->UnlinkEntity((sharedEntity_t*)e);
    }
    for(i=0;i<level.maxclients;i++) {
        gentity_t *e=&g_entities[i];
        if(!e->inuse || !e->client || e->client->pers.connected!=CON_CONNECTED || !(e->r.svFlags&SVF_BOT) ||
           (!Bot2_IsMovementOnly(i) && DefenderSlot(i)<0))continue;
        e->client->pers.teamState.state=TEAM_BEGIN;
        ClientSpawn(e);
        e->client->ps.fd.forcePower=100;
        Bot2_ClearState(i);n++;
    }
    Bot2_OffenseFrame();
    releaseInPlace=1;
    Bot2_DefenderRelease();
    releaseInPlace=0;
    for(i=0;i<DEFENDER_MAX;i++)if(defenders[i].armed && defenders[i].role==DROLE_BASE)defenders[i].opening=CvarFloat("bot_baseOpening",0)?1:0;
    trap->Print("[BOT2 PLAY] MATCH_START level=%d bots=%d\n",level.time,n);
}

// bot_baseKeepForce 1 (default 0): the base defender buys no Speed unless it is after the enemy carrier. Speed costs 50
// and stops the Force from coming back while it runs; it stood at its stand with 5 Force for a third of a minute, with
// no push, pull or energize (Kejim 2026-12-21).
// The Force budget: what is spare above the next throw or energize buys Speed for a long way, and all of it does when
// an enemy is known: it walked home from a far respawn at 300 u/s on 75 Force and more (records/2026-12-25-bot-logic-review.md).
#define FORCE_TRIP 700.0f        // from here on a trip is a long one
#define FORCE_IN_HAND 25         // a push, a pull or an energize
static qboolean FlagHome(gentity_t *self);
static qboolean CanEnergize(const gentity_t *ent);
static int SpeedSpare(int slot) {
    const defenderState_t *d=&defenders[slot];const playerState_t *ps=&g_entities[d->client].client->ps;
    int left=ps->fd.forcePower-forcePowerNeeded[ps->fd.forcePowerLevel[FP_SPEED]][FP_SPEED];
    if(Distance(ps->origin,d->moveGoal)<FORCE_TRIP)return 0;
    return left>=(d->threat && Distance(ps->origin,d->stand)>=FORCE_TRIP?0:FORCE_IN_HAND);
}
// bot_defenderMeetFc: with its flag away and its own carrier low on Force the base keeps its Force for that one. Half of its Speeds
// were bought then, 50 Force each and none back for 20 s, so that it reached the carrier with 25 or less.
static gentity_t *LowCarrier(gentity_t *self);
static int SavesForCarrier(int clientNum) {
    int slot=DefenderSlot(clientNum);gentity_t *self=&g_entities[clientNum],*fc;float far=CvarFloat("bot_defenderMeetFc",0);
    if(far<=0 || slot<0 || !defenders[slot].armed || defenders[slot].client!=clientNum || defenders[slot].role!=DROLE_BASE || defenders[slot].returning ||
       FlagHome(self) || !CanEnergize(self) || (fc=LowCarrier(self))==NULL)return 0;
    return Distance(fc->client->ps.origin,self->client->ps.origin)<=far;
}
int Bot2_DefenderSavesForce(int clientNum) {
    int slot=DefenderSlot(clientNum);
    if(SavesForCarrier(clientNum))return 1;
    return slot>=0 && defenders[slot].armed && defenders[slot].client==clientNum && defenders[slot].role==DROLE_BASE &&
        !defenders[slot].chasing && !defenders[slot].returning && CvarFloat("bot_baseKeepForce",0)>0 && !SpeedSpare(slot);
}

// A lethal hurt volume (fall to blackness, or damage the runner cannot take)
// that the hull at `origin` touches.
static qboolean HurtContactOf(gentity_t *runner,const vec3_t origin) {
    int list[MAX_GENTITIES],n,i;vec3_t mins,maxs;
    VectorAdd(origin,runner->r.mins,mins);VectorAdd(origin,runner->r.maxs,maxs);
    n=trap->EntitiesInBox(mins,maxs,list,MAX_GENTITIES);
    for(i=0;i<n;i++) {
        gentity_t *hit=&g_entities[list[i]];
        if(!hit->inuse || !hit->classname || Q_stricmp(hit->classname,"trigger_hurt") || (hit->flags&FL_INACTIVE))continue;
        if(hit->damage!=-1 && hit->damage<runner->health)continue;
        if(trap->EntityContact(mins,maxs,(sharedEntity_t*)hit,qfalse))return qtrue;
    }
    return qfalse;
}

// Timed for the perf counters: the hurt test each throw-sweep step makes.
static qboolean HurtContact(gentity_t *runner,const vec3_t origin) {
    qboolean hit;
    BOT2_PERF_BEGIN(perfHurt);
    hit=HurtContactOf(runner,origin);
    BOT2_PERF_END(BOT2_PERF_SWEEP,perfHurt);
    return hit;
}

enum {SWEEP_LANDS,SWEEP_LETHAL,SWEEP_HORIZON,SWEEP_SOLID};

// The runner's hull from `start`: gravity, one clip per contact with a steep
// plane, until a floor (normal z >= 0.7), a lethal hurt volume or the
// horizon. With `wishdir` the runner holds full air input that way, under
// PM_Accelerate's air rule (pm_airaccelerate 1: up to wishspeed per second,
// only while its speed along wishdir is under wishspeed); NULL is no input.
static int Sweep(gentity_t *runner,const vec3_t start,const vec3_t velocity,const vec3_t wishdir,int horizon,vec3_t end,int *atMs) {
    vec3_t pos,v,next;trace_t tr;int t;const float dt=.025f;
    float d,add,gravity=runner->client->ps.gravity,wishspeed=runner->client->ps.speed;
    VectorCopy(start,pos);VectorCopy(velocity,v);
    for(t=25;t<=horizon;t+=25) {
        if(wishdir && (add=wishspeed-DotProduct(v,wishdir))>0) {
            if(add>dt*wishspeed)add=dt*wishspeed;
            VectorMA(v,add,wishdir,v);
        }
        v[2]-=gravity*dt;
        VectorMA(pos,dt,v,next);
        trap->Trace(&tr,pos,runner->r.mins,runner->r.maxs,next,runner->s.number,MASK_PLAYERSOLID,qfalse,0,0);
        if(tr.startsolid || tr.allsolid) {VectorCopy(pos,end);*atMs=t;return SWEEP_SOLID;}
        VectorCopy(tr.endpos,pos);
        if(HurtContact(runner,pos)) {VectorCopy(pos,end);*atMs=t;return SWEEP_LETHAL;}
        if(tr.fraction<1) {
            if(tr.plane.normal[2]>=.7f) {VectorCopy(pos,end);*atMs=t;return SWEEP_LANDS;}
            d=DotProduct(v,tr.plane.normal);VectorMA(v,-1.001f*d,tr.plane.normal,v);
        }
    }
    VectorCopy(pos,end);*atMs=horizon;return SWEEP_HORIZON;
}

// How many of eight held air-input directions keep a lethal flight out of
// the hurt volume: zero means no air-control response reaches floor. With
// `any`, 1 at the first that does: for a caller that tests only for zero
// (Sweep has no side effects).
#define DEFENDER_ESCAPE_DIRECTIONS 8
static int Escapes(gentity_t *runner,const vec3_t start,const vec3_t velocity,int horizon,int any) {
    int i,n=0,ms;vec3_t wishdir,end;
    for(i=0;i<DEFENDER_ESCAPE_DIRECTIONS;i++) {
        float yaw=i*2*M_PI/DEFENDER_ESCAPE_DIRECTIONS;
        VectorSet(wishdir,cosf(yaw),sinf(yaw),0);
        if(Sweep(runner,start,velocity,wishdir,horizon,end,&ms)!=SWEEP_LETHAL && (n++,any))break;
    }
    return n;
}

// The target's counter to a throw (ForceThrow, CanCounterThrow): its own
// push or pull level, one less while it presses a move, and only on the
// ground, with its hand free, no weapon refire or charge and no counter in
// the last one. `grounded` is the frame the thrower perceives; the rest is
// the target's current state. 0 when it cannot counter.
static int CounterLevel(gentity_t *target,qboolean pull,qboolean grounded) {
    playerState_t *ps=&target->client->ps;int power=pull?FP_PULL:FP_PUSH,counter=ps->fd.forcePowerLevel[power];
    if(target->client->pers.cmd.forwardmove || target->client->pers.cmd.rightmove)counter--;
    if(counter<=0 || !grounded || ps->forceHandExtend!=HANDEXTEND_NONE || ps->weaponTime>0 || target->health<=0 ||
       ps->powerups[PW_DISINT_4]>level.time || ps->weaponstate==WEAPON_CHARGING || ps->weaponstate==WEAPON_CHARGING_ALT ||
       !WP_ForcePowerUsable(target,(forcePowers_t)power))return 0;
    return counter;
}

// ForceThrow's velocity rule for a target without absorb: 256*level, cut by
// the target's counter (all of it at an equal or higher level, else 80, 40
// or 20% for a gap of 1, 2 or 3 levels), then less 0.7*distance (at least
// 16) along the line between the origins; vertical the same, raised to 128
// when the target was not moving vertically. A countered throw still sets
// the target's velocity: it stops a runner even when it cannot move it.
static void ThrowVelocity(const vec3_t self,const vec3_t target,float targetVz,int powerLevel,int counter,qboolean pull,vec3_t out) {
    vec3_t dir;float length,mod;
    if(pull)VectorSubtract(self,target,dir);else VectorSubtract(target,self,dir);
    length=VectorNormalize(dir);
    mod=256*powerLevel;
    if(counter>=powerLevel)mod=0;
    else if(counter)mod-=mod*(powerLevel-counter>=3?.2f:powerLevel-counter==2?.4f:.8f);
    mod-=length*.7f;if(mod<16)mod=16;
    out[0]=dir[0]*mod;out[1]=dir[1]*mod;out[2]=dir[2]*mod;
    if((int)targetVz==0 && out[2]<128)out[2]=128;
}

static qboolean CanThrow(gentity_t *self,int power) {
    playerState_t *ps=&self->client->ps;int powerLevel=ps->fd.forcePowerLevel[power];
    return powerLevel>0 && ps->fd.forcePower>=forcePowerNeeded[powerLevel][power] && ps->forceHandExtend==HANDEXTEND_NONE &&
        ps->weaponTime<=0 && ps->powerups[PW_DISINT_4]<=level.time && WP_ForcePowerUsable(self,(forcePowers_t)power);
}

// Every throw condition but the Force it costs: the throw a Speed purchase
// (or an earlier throw) left it unable to afford.
static qboolean Starved(gentity_t *self,int power) {
    playerState_t *ps=&self->client->ps;int powerLevel=ps->fd.forcePowerLevel[power];
    return powerLevel>0 && ps->fd.forcePower<forcePowerNeeded[powerLevel][power] &&
        ps->forceHandExtend==HANDEXTEND_NONE && ps->weaponTime<=0 && ps->powerups[PW_DISINT_4]<=level.time;
}

static qboolean Visible(gentity_t *self,gentity_t *runner) {
    vec3_t eye,center;trace_t tr;
    VectorCopy(self->client->ps.origin,eye);eye[2]+=self->client->ps.viewheight;
    VectorAdd(runner->r.absmin,runner->r.absmax,center);VectorScale(center,.5f,center);
    if(!trap->InPVS(eye,center))return qfalse;
    trap->Trace(&tr,eye,NULL,NULL,center,self->s.number,MASK_SHOT,qfalse,0,0);
    return tr.fraction>=1 || tr.entityNum==runner->s.number;
}

// The sight state for the SIGHT log: 0 not in the eye's PVS, 1 in it but the
// line to the hull centre and to the head both blocked, 2 the head only, 3 the
// centre (what Visible, and so the defender, uses).
static int SightState(gentity_t *self,gentity_t *runner) {
    vec3_t eye,head;trace_t tr;
    if(Visible(self,runner))return 3;
    VectorCopy(self->client->ps.origin,eye);eye[2]+=self->client->ps.viewheight;
    VectorCopy(runner->client->ps.origin,head);head[2]+=runner->client->ps.viewheight;
    if(!trap->InPVS(eye,head))return 0;
    trap->Trace(&tr,eye,NULL,NULL,head,self->s.number,MASK_SHOT,qfalse,0,0);
    return tr.fraction>=1 || tr.entityNum==runner->s.number?2:1;
}

static void Remember(gentity_t *self,gentity_t *runner) {
    sightings_t *m=Sights((int)(defenderCur-defenders),runner->s.number);defenderSeen_t *s;
    if(runner->health<=0) {m->next=m->count=m->lastVisible=m->lastKnown=0;return;}   // it comes back somewhere else
    s=&m->seen[m->next];
    s->time=level.time;VectorCopy(runner->client->ps.origin,s->origin);VectorCopy(runner->client->ps.velocity,s->velocity);
    s->grounded=runner->client->ps.groundEntityNum!=ENTITYNUM_NONE;
    s->visible=runner->health>0 && Visible(self,runner);
    if(s->visible)m->lastVisible=level.time;
    if(s->visible || Distance(s->origin,self->client->ps.origin)<CvarFloat("bot_defenderHearRange",1500))m->lastKnown=level.time;
    s->known=m->lastKnown && level.time-m->lastKnown<KNOWN_LAST_MS;
    if(runner->s.number==defender.target && trap->Cvar_VariableIntegerValue("bot_defenderSightLog")) {
        // Every change of sight, with both positions (a diagnostic for the
        // 2D approach view; no decision reads it).
        int state=runner->health>0?SightState(self,runner):-1;
        if(state!=defender.sightState) {
            const float *d=self->client->ps.origin,*r=runner->client->ps.origin;
            defender.sightState=state;
            DefenderPrint("[DEFENDER] SIGHT level=%d state=%d runner=%.0f,%.0f,%.0f defender=%.0f,%.0f,%.0f distance=%.0f carrying=%d\n",
                level.time,state,r[0],r[1],r[2],d[0],d[1],d[2],Distance(d,r),
                !!runner->client->ps.powerups[self->client->sess.sessionTeam==TEAM_RED?PW_REDFLAG:PW_BLUEFLAG]);
        }
    }
    m->next=(m->next+1)%DEFENDER_HISTORY;
    if(m->count<DEFENDER_HISTORY)m->count++;
}

// The newest remembered frame at least `react` ms old.
static const defenderSeen_t *Perceived(int react) {return PerceivedOf(TargetSights(),react);}

// Points the command's view at `view` and turns forwardmove/rightmove with it,
// so the movement already in the command keeps its world direction and wish
// speed (the largest component) while the defender looks elsewhere.
// Unless `free`, a moving defender on the ground
// is not turned more than 89 degrees from where it is going: past 90 the
// turned command has forwardmove < 0, and BG_AdjustClientSpeed runs a
// grounded player backwards at 0.75 of its speed. The movement's rollouts
// never see that, and chase D's hops launched at 0.6-0.9 of the speed their
// rollout measured (43% of its launches, 1% of base D's) and fell short of
// Kejim's walkway (records/2026-09-30-defender-falls-and-route.md, "Second
// attempt"). Returns 1 when the view was held back, so no shot goes along it.
static int SetView(gentity_t *self,const vec3_t view,usercmd_t *cmd,int free) {
    int yaw,held=0;
    // bot_defenderKeepSequence: a committed sequence is flying or running up
    // (ViewGuard); its own view and command go to Pmove unchanged, and held=1
    // so no shot fires along a view this frame never aimed. `free` (Throw's
    // one-frame aim regardless of the move) is never held back this way.
    if(!free && ViewGuard(self->s.number))return 1;
    // On a walk around its stand it faces the enemy whichever way it goes, backwards at 0.75 speed
    // too, as a player does; held to the run, a third more of its frames there had no shot.
    if(defender.standFrame==level.time && !Move_SequenceActive(self->s.number))free=1;
    defender.viewSets++;
    yaw=ANGLE2SHORT(view[YAW])-self->client->ps.delta_angles[YAW];
    // On the ground, or touching down within this command: Pmove's substeps
    // after the touchdown pay the backwards speed too (the guest flight trace
    // found 53 landing frames turned backwards by the aim).
    if((cmd->forwardmove || cmd->rightmove) && !free && Move_GroundedThisFrame(self->s.number)) {
        float wish=SHORT2ANGLE(cmd->angles[YAW])+atan2f(-(float)cmd->rightmove,(float)cmd->forwardmove)*180/(float)M_PI;
        float off=AngleNormalize180(SHORT2ANGLE((short)yaw)-wish);
        // The mirror case: the movement's own command runs backwards (its
        // controller brakes and steers with the back key), and its rollout
        // ran at 0.75 speed. Turned so forwardmove >= 0, the live run went at
        // full speed, 1/0.75 faster than the rollout, and the hop launched
        // from the wrong state (the guest flight trace). That
        // frame keeps the movement's view and command; no shot goes along it.
        // bot_defenderClampHold (default 1): an out-of-reach view keeps the
        // movement's own view rather than the 89 degree edge, and the reach
        // narrows to 75 until a frame finds it in reach. The edge sits on the
        // travel direction, which the movement's controller swings from frame
        // to frame, and on whichever side the target is: aiming behind a
        // walking chase D it turned by up to 178 degrees a frame, the largest
        // group of its view flips (records/2026-10-01-golan-refit-mines-
        // jitter.md).
        float reach=CvarFloat("bot_defenderClampHold",1) && level.time-defender.clampTime<=50?75:89;
        if(cmd->forwardmove<0) {yaw=cmd->angles[YAW];held=1;}
        else if(off>reach || off<-reach) {
            yaw=CvarFloat("bot_defenderClampHold",1)?cmd->angles[YAW]:ANGLE2SHORT(wish+(off>0?89:-89));held=1;
            defender.clampTime=level.time;
        }
    }
    if(cmd->forwardmove || cmd->rightmove) {
        float d=SHORT2ANGLE((short)(yaw-cmd->angles[YAW]))*(float)M_PI/180,s=sinf(d),c=cosf(d);
        float f=cmd->forwardmove,r=cmd->rightmove,nf=f*c-r*s,nr=f*s+r*c;
        float was=max(fabsf(f),fabsf(r)),now=max(fabsf(nf),fabsf(nr)),k=now>0?was/now:0;
        cmd->forwardmove=(signed char)floorf(Com_Clamp(-127,127,nf*k)+0.5f);
        cmd->rightmove=(signed char)floorf(Com_Clamp(-127,127,nr*k)+0.5f);
    }
    cmd->angles[PITCH]=ANGLE2SHORT(view[PITCH])-self->client->ps.delta_angles[PITCH];
    cmd->angles[YAW]=yaw;
    cmd->angles[ROLL]=0;
    return held;
}

// The view at a target, held within 89 degrees of a moving defender's travel
// on the ground (SetView). Moving to or holding an ambush post never set
// guardMoving, so this idle aim turned chase D's run backwards at 0.75 speed
// until it clamped too (the guest flight trace, 182 frames in 16 worlds).
static int AimAt(gentity_t *self,const vec3_t target,usercmd_t *cmd,int free) {
    vec3_t eye,dir,angles;
    VectorCopy(self->client->ps.origin,eye);eye[2]+=self->client->ps.viewheight;
    VectorSubtract(target,eye,dir);vectoangles(dir,angles);
    return SetView(self,angles,cmd,free);
}
static void Aim(gentity_t *self,const vec3_t target,usercmd_t *cmd) {AimAt(self,target,cmd,0);}

static void Follow(gentity_t *runner) {
    playerState_t *ps;
    if(defender.fireTime<0 || defender.outcomeDone)return;
    // The client thrown at, not the target now: a carrier or a lone candidate replaces the target mid-window and
    // its push stamp and landing were scored instead.
    if(defender.fireRunner<0 || defender.fireRunner>=level.maxclients || !g_entities[defender.fireRunner].inuse ||
       !g_entities[defender.fireRunner].client) {defender.outcomeDone=1;return;}   // gone: the window closes
    runner=&g_entities[defender.fireRunner];
    ps=&runner->client->ps;
    if(!defender.hit) {
        // ForceThrow stamps the target's push effect at the throw's level time.
        // And the push named this thrower (ForceThrow stamps otherKiller with it).
        if(runner->client->pushEffectTime==defender.fireTime+600 &&
           ps->otherKiller==defender.client && ps->otherKillerTime==defender.fireTime+5000) {
            defender.hit=1;defender.hits++;
            // Carrier kills were a pull and then a shot: a hit throw
            // opens a window in which shots skip the engage delay.
            if(CvarFloat("bot_defenderFollowMs",3000)>0)defender.followUntil=level.time+(int)CvarFloat("bot_defenderFollowMs",3000);
            if(defender.fireCarrier && defender.fireKind==FP_PULL && defender.role==DROLE_CHASE && CvarFloat("bot_chaserPullClose",0)>0)
                defender.closeUntil=level.time+(int)CvarFloat("bot_chaserPullClose",0);
            DefenderPrint("[DEFENDER] HIT level=%d kind=%s runner_v=%.1f,%.1f,%.1f runner_z=%.1f ground=%d counter=%d predicted_counter=%d model_h=%.1f native_h=%.1f\n",
                level.time,defender.fireKind==FP_PULL?"pull":"push",ps->velocity[0],ps->velocity[1],ps->velocity[2],
                ps->origin[2],ps->groundEntityNum!=ENTITYNUM_NONE,
                ps->forceHandExtend==HANDEXTEND_FORCEPUSH || ps->forceHandExtend==HANDEXTEND_FORCEPULL,defender.fireCounter,
                defender.fireModelH,(float)sqrt(ps->velocity[0]*ps->velocity[0]+ps->velocity[1]*ps->velocity[1]));
        } else if(level.time>defender.fireTime+50) {
            defender.misses++;defender.outcomeDone=1;
            DefenderPrint("[DEFENDER] MISS level=%d kind=%s throws=%d hits=%d misses=%d\n",
                level.time,defender.fireKind==FP_PULL?"pull":"push",defender.throws,defender.hits,defender.misses);
        }
        return;
    }
    if(!defender.landed) {
        if(ps->groundEntityNum==ENTITYNUM_NONE) {
            defender.airFrames++;
            if(runner->client->pers.cmd.forwardmove || runner->client->pers.cmd.rightmove)defender.airInputFrames++;
        } else {
            defender.landed=1;
            DefenderPrint("[DEFENDER] LANDED level=%d after_ms=%d predicted_ms=%d x=%.1f y=%.1f z=%.1f predicted_end=%.1f,%.1f,%.1f miss_xy=%.1f air_frames=%d air_input_frames=%d\n",
                level.time,level.time-defender.fireTime,defender.predictedMs,ps->origin[0],ps->origin[1],ps->origin[2],
                defender.predictedEnd[0],defender.predictedEnd[1],defender.predictedEnd[2],
                sqrtf((ps->origin[0]-defender.predictedEnd[0])*(ps->origin[0]-defender.predictedEnd[0])+
                      (ps->origin[1]-defender.predictedEnd[1])*(ps->origin[1]-defender.predictedEnd[1])),
                defender.airFrames,defender.airInputFrames);
        }
    }
    if(ps->fallingToDeath || runner->health<=0) {
        if(ps->fallingToDeath)defender.pits++;else defender.deaths++;
        defender.outcomeDone=1;
        DefenderPrint("[DEFENDER] OUTCOME level=%d result=%s after_ms=%d predicted_ms=%d x=%.1f y=%.1f z=%.1f throws=%d hits=%d pits=%d deaths=%d survived=%d\n",
            level.time,ps->fallingToDeath?"pit":"death",level.time-defender.fireTime,defender.predictedMs,
            ps->origin[0],ps->origin[1],ps->origin[2],defender.throws,defender.hits,defender.pits,defender.deaths,defender.survived);
    } else if(level.time>=defender.fireTime+DEFENDER_OUTCOME_MS) {
        defender.survived++;defender.outcomeDone=1;
        DefenderPrint("[DEFENDER] OUTCOME level=%d result=survived after_ms=%d predicted_ms=%d x=%.1f y=%.1f z=%.1f predicted_end=%.1f,%.1f,%.1f throws=%d hits=%d pits=%d deaths=%d survived=%d\n",
            level.time,level.time-defender.fireTime,defender.predictedMs,ps->origin[0],ps->origin[1],ps->origin[2],
            defender.predictedEnd[0],defender.predictedEnd[1],defender.predictedEnd[2],
            defender.throws,defender.hits,defender.pits,defender.deaths,defender.survived);
    }
}

static const int shadowLag[3]={250,500,1000};

// The runner as remembered at least `lag` ms ago, visible or not.
static const defenderSeen_t *Remembered(int lag) {return PerceivedOf(TargetSights(),lag);}

static void ShadowClose(int k,const char *why) {
    if(!defender.shadowOpen[k])return;
    defender.shadowOpen[k]=0;
    DefenderPrint("[DEFENDER] SHADOW_CLOSE level=%d lag_ms=%d open_ms=%d why=%s\n",
        level.time,shadowLag[k],level.time-defender.shadowOpenAt[k],why);
}

static void Shadow(gentity_t *self,gentity_t *runner) {
    int k,i,ms,escapes,carrying,kinds[2]={FP_PULL,FP_PUSH};
    vec3_t from,eye,center,velocity,end;trace_t tr;playerState_t *ps=&runner->client->ps;
    if(!trap->Cvar_VariableIntegerValue("bot_defenderShadow"))return;
    carrying=runner->health>0 && !ps->fallingToDeath &&
        ps->powerups[self->client->sess.sessionTeam==TEAM_RED?PW_REDFLAG:PW_BLUEFLAG];
    if(carrying && !defender.shadowCarrying) {
        defender.shadowCarrying=1;defender.shadowCarryStart=level.time;
        memset(defender.shadowFrames,0,sizeof(defender.shadowFrames));memset(defender.shadowLethal,0,sizeof(defender.shadowLethal));
        memset(defender.shadowTrapped,0,sizeof(defender.shadowTrapped));memset(defender.shadowWindows,0,sizeof(defender.shadowWindows));
    }
    if(!carrying) {
        if(defender.shadowCarrying) {
            defender.shadowCarrying=0;
            for(k=0;k<3;k++)ShadowClose(k,"carry_end");
            DefenderPrint("[DEFENDER] SHADOW_SUMMARY level=%d carry_ms=%d end=%s frames=%d,%d,%d lethal=%d,%d,%d trapped=%d,%d,%d windows=%d,%d,%d\n",
                level.time,level.time-defender.shadowCarryStart,runner->health<=0 || ps->fallingToDeath?"death":"no_flag",
                defender.shadowFrames[0],defender.shadowFrames[1],defender.shadowFrames[2],
                defender.shadowLethal[0],defender.shadowLethal[1],defender.shadowLethal[2],
                defender.shadowTrapped[0],defender.shadowTrapped[1],defender.shadowTrapped[2],
                defender.shadowWindows[0],defender.shadowWindows[1],defender.shadowWindows[2]);
        }
        return;
    }
    VectorAdd(runner->r.absmin,runner->r.absmax,center);VectorScale(center,.5f,center);
    for(k=0;k<3;k++) {
        const defenderSeen_t *past=Remembered(shadowLag[k]);
        int lethal=0,trapped=0,kind=-1,bestEscapes=DEFENDER_ESCAPE_DIRECTIONS;
        if(!past || past->time<defender.shadowCarryStart || Distance(past->origin,ps->origin)>=1000) {ShadowClose(k,"no_tail");continue;}
        VectorCopy(past->origin,from);VectorCopy(from,eye);eye[2]+=DEFAULT_VIEWHEIGHT;
        trap->Trace(&tr,eye,NULL,NULL,center,runner->s.number,MASK_SHOT,qfalse,0,0);
        if(tr.fraction<1) {ShadowClose(k,"no_sight");continue;}
        defender.shadowFrames[k]++;
        for(i=0;i<2;i++) {
            ThrowVelocity(from,ps->origin,ps->velocity[2],FORCE_LEVEL_3,
                CounterLevel(runner,kinds[i]==FP_PULL,ps->groundEntityNum!=ENTITYNUM_NONE),kinds[i]==FP_PULL,velocity);
            if(Sweep(runner,ps->origin,velocity,NULL,3000,end,&ms)!=SWEEP_LETHAL)continue;
            lethal=1;
            escapes=Escapes(runner,ps->origin,velocity,3000,0);
            if(escapes<bestEscapes) {bestEscapes=escapes;kind=kinds[i];}
            if(!escapes)trapped=1;
        }
        defender.shadowLethal[k]+=lethal;defender.shadowTrapped[k]+=trapped;
        if(trapped && !defender.shadowOpen[k]) {
            defender.shadowOpen[k]=1;defender.shadowOpenAt[k]=level.time;defender.shadowWindows[k]++;
            DefenderPrint("[DEFENDER] SHADOW_OPEN level=%d lag_ms=%d kind=%s carry_ms=%d runner=%.1f,%.1f,%.1f runner_v=%.1f,%.1f,%.1f tail=%.1f,%.1f,%.1f distance=%.1f\n",
                level.time,shadowLag[k],kind==FP_PULL?"pull":"push",level.time-defender.shadowCarryStart,
                ps->origin[0],ps->origin[1],ps->origin[2],ps->velocity[0],ps->velocity[1],ps->velocity[2],
                from[0],from[1],from[2],Distance(from,ps->origin));
        } else if(!trapped)ShadowClose(k,"escapable");
    }
}

static float SegmentDistance(const vec3_t p,const vec3_t a,const vec3_t b) {
    vec3_t ab,ap,c;float len=0,t=0;
    VectorSubtract(b,a,ab);VectorSubtract(p,a,ap);len=DotProduct(ab,ab);
    if(len>0)t=Com_Clamp(0,1,DotProduct(ap,ab)/len);
    VectorMA(a,t,ab,c);
    return Distance(p,c);
}

// The post to stand on: the first, or while the runner is near the own stand
// the one nearest its line to the stand, kept unless another is clearly
// better. Moves there by the movement owner; 1 while moving.
static int BlockMove(int clientNum,gentity_t *self,gentity_t *runner,const defenderSeen_t *seen,usercmd_t *cmd);
static qboolean FlagHome(gentity_t *self);
static int StandGoal(gentity_t *self,const vec3_t center,const float *enemy,vec3_t out);
static const float *Known(gentity_t *self,const defenderSeen_t *seen);
#define STAND_ROUND 260.0f       // how far its spots are from the post (StandGoal)
#define INTERCEPT_LOST_MS 900

// bot_keepMoving in a fight (2026-12-24): the base defender on its post or its block, and
// the camper in a fight, move from side to side within FIGHT_RANGE of an enemy in sight, as the chaser does around its stand, instead
// of trading shots from a standstill (25% of the base defender's time in fights; records/2026-12-24-fight-move.md). `center` is what
// they stay near. 1 when it wrote the command.
#define FIGHT_RANGE 1200.0f
#define FIGHT_KEEP_MS 1000
// bot_closeFights: a golan is held past 300 u (bot_defenderFlechetteMax, bot_chaserGolanFar), and with no other gun to
// take over a base defender or camper paced to and fro at 350-700 u from its enemy without a shot, up to 16 s
// (records/2026-12-25-twenty-minutes.md). After GOLAN_IN_MS of that it walks in, on about the same level and near its stand, and fights there.
#define GOLAN_IN_MS 1500
#define GOLAN_IN_NEAR 220.0f
#define GOLAN_IN_HOME 750.0f     // no further from the stand it works at
#define GOLAN_IN_HEALTH 40
static int RouteMs(const vec3_t from,const vec3_t to);
static int GolanIn(gentity_t *self,const defenderSeen_t *seen,vec3_t to) {
    const float *o=self->client->ps.origin,*home=defender.role==DROLE_CAMPER?defender.enemyStand:defender.stand;float d=Distance(o,seen->origin);int cell;vec3_t p;
    if(!CloseFights() || defender.weapon!=WP_FLECHETTE || self->health<GOLAN_IN_HEALTH)return 0;
    if(level.time>=defender.golanUntil && !(defender.farSince && level.time-defender.farLast<700 && defender.farLast-defender.farSince>=GOLAN_IN_MS))return 0;
    if(Distance(seen->origin,home)>GOLAN_IN_HOME+GOLAN_IN_NEAR || fabsf(seen->origin[2]-o[2])>140)return 0;
    if(d<=GOLAN_IN_NEAR+40) {defender.golanUntil=level.time+1500;return 2;}
    VectorSubtract(o,seen->origin,p);VectorNormalize(p);VectorMA(seen->origin,GOLAN_IN_NEAR,p,p);   // on a ramp or steps the floor is between the two
    if((cell=Graph_Nearest(p,64,80))<0 || Graph_Cell(cell)->flags)return 0;
    {const graphCell_t *c=Graph_Cell(cell);VectorSet(to,c->ix*(float)GRAPH_GRID,c->iy*(float)GRAPH_GRID,c->z);}
    if(Distance(to,home)>GOLAN_IN_HOME || RouteMs(o,to)>2500)return 0;
    if(level.time>=defender.golanUntil)DefenderPrint("[DEFENDER] GOLAN_IN level=%d role=%s target=%d distance=%.0f held_ms=%d\n",level.time,
        roleNames[defender.role],defender.client,d,defender.farLast-defender.farSince);
    if(level.time>=defender.golanUntil || d<=320)defender.golanUntil=level.time+2500;
    return 1;
}
static int FightMove(int clientNum,gentity_t *self,const defenderSeen_t *seen,const float *center,usercmd_t *cmd) {
    const float *o=self->client->ps.origin;vec3_t spot;int in;
    if(!Bot2_KeepMoving() || !seen || !seen->visible || Distance(seen->origin,o)>=FIGHT_RANGE)return 0;
    if((in=GolanIn(self,seen,spot))==1) {
        defender.standUntil=0;
        DefenderMove(clientNum,self,cmd,spot);defender.standFrame=defender.fightMoving=level.time;
        MoveKeysOnly(cmd);
        return 1;
    }
    if(in==2)center=NULL;
    if(!center) {   // the camper: around where this fight found it
        if(!defender.fightFrame || level.time<defender.fightFrame || level.time-defender.fightFrame>FIGHT_KEEP_MS)VectorCopy(o,defender.fightAt);
        defender.fightFrame=level.time;center=defender.fightAt;
    }
    if(!StandGoal(self,center,seen->origin,spot))return 0;
    DefenderMove(clientNum,self,cmd,spot);defender.standFrame=defender.fightMoving=level.time;
    MoveKeysOnly(cmd);
    return 1;
}

// How far from the stand the base follows the thief. With a teammate back in base with the enemy flag it stays with them: the
// chase ends bot_baseCarrierLeash (default 600, 0 off) from the stand, the top of Kejim's ramp (2026-12-27): with
// its own carrier back in base it does not chase the enemy all the way down. The chaser goes on alone.
#define BASE_CARRIER_NEAR 1200   // the carrier counts as back this close to the stand, and as gone JOB_EDGE past it
static float BaseLeash(gentity_t *self) {
    static int back[MAX_CLIENTS];
    float leash=CvarFloat("bot_defenderLeash",1500),home=CvarFloat("bot_baseCarrierLeash",600);
    int i,n=self->s.number,was=back[n],pw=self->client->sess.sessionTeam==TEAM_RED?PW_BLUEFLAG:PW_REDFLAG;
    for(i=back[n]=0;i<level.maxclients && home>0;i++) {
        gentity_t *mate=&g_entities[i];
        if(mate!=self && mate->inuse && mate->client && mate->health>0 && mate->client->ps.powerups[pw] && OnSameTeam(self,mate) &&
           Distance(mate->client->ps.origin,defender.stand)<BASE_CARRIER_NEAR*(was?JOB_EDGE:1))back[n]=1;
    }
    return back[n]?min(leash,home):leash;
}

// bot_defenderEnergizeFc 1 (default 0; 2026-12-24): the own flag carrier, low on Force, is energized for the bare price
// (TeamPowers leaves the reserve out), and a guarding base defender whose flag is away stays within reach of it until then: one with
// 23 Force stood 300-660 u from a carrier with none, and 0.7 s after it had the price the carrier died.
#define ENERGIZE_FC_BELOW 50     // energize gives one teammate 50
#define ENERGIZE_FC_NEAR 400.0f  // it reaches 512
#define ENERGIZE_FC_FAR 1200.0f
static gentity_t *LowCarrier(gentity_t *self) {
    int i,pw=self->client->sess.sessionTeam==TEAM_RED?PW_BLUEFLAG:PW_REDFLAG;
    if(CvarFloat("bot_defenderEnergizeFc",0)<=0)return NULL;
    for(i=0;i<level.maxclients;i++) {
        gentity_t *o=&g_entities[i];
        if(o!=self && o->inuse && o->client && o->health>0 && OnSameTeam(self,o) && o->client->ps.powerups[pw])
            return o->client->ps.fd.forcePower<ENERGIZE_FC_BELOW?o:NULL;
    }
    return NULL;
}
static qboolean CanEnergize(const gentity_t *ent) {
    const playerState_t *ps=&ent->client->ps;
    return CvarFloat("bot_defenderTeamPowers",0) && (ps->fd.forcePowersKnown&(1<<FP_TEAM_FORCE)) && ps->fd.forcePowerLevel[FP_TEAM_FORCE]>=FORCE_LEVEL_3;
}
// bot_defenderMeetFc U (default 0 off; 2026-12-29; keeping the carrier alive comes before keeping the base clear): with its flag away the
// base goes to
// its own carrier when that is under ENERGIZE_FC_BELOW Force and within U, before the enemy camper, mines and items. It turned back at
// 1,200 u with 37 Force and stood at home with 50 while the carrier circled 2,000 u off on none for 11 s, until the chaser came.
#define MEET_FC_CLOSE 250.0f
static int MeetFc(int clientNum,gentity_t *self,const defenderSeen_t *seen,usercmd_t *cmd) {
    float far=CvarFloat("bot_defenderMeetFc",0),d;gentity_t *fc;
    if(far<=0 || defender.role!=DROLE_BASE || FlagHome(self) || !CanEnergize(self) || (fc=LowCarrier(self))==NULL)return 0;
    d=Distance(fc->client->ps.origin,self->client->ps.origin);
    if(d>far*(level.time-defender.toCarrierAt<500?JOB_EDGE:1))return 0;
    if(level.time-defender.toCarrierAt>=500 || level.time<defender.toCarrierAt)
        trap->Print("[DEFENDER] MEET_FC level=%d client=%d carrier=%d distance=%.0f force=%d carrier_force=%d\n",level.time,clientNum,
            fc->s.number,d,self->client->ps.fd.forcePower,fc->client->ps.fd.forcePower);
    defender.toCarrierAt=level.time;
    if(d<=MEET_FC_CLOSE && FightMove(clientNum,self,seen,NULL,cmd))return 1;
    DefenderMove(clientNum,self,cmd,fc->client->ps.origin);MoveKeysOnly(cmd);
    return 1;
}
// Where the base defender is who can energize this carrier now, for the carrier's choice of a place to wait.
int Bot2_EnergizerAt(int clientNum,vec3_t out) {
    int i;
    for(i=0;i<DEFENDER_MAX;i++) {
        const gentity_t *o;
        if(!defenders[i].armed || defenders[i].role!=DROLE_BASE || defenders[i].client==clientNum)continue;
        o=&g_entities[defenders[i].client];
        if(!o->inuse || !o->client || o->health<=0 || !OnSameTeam((gentity_t *)o,&g_entities[clientNum]) || !CanEnergize(o) ||
           o->client->ps.fd.forcePower<forcePowerNeeded[o->client->ps.fd.forcePowerLevel[FP_TEAM_FORCE]][FP_TEAM_FORCE])continue;
        VectorCopy(o->client->ps.origin,out);
        return 1;
    }
    return 0;
}
static int GuardMove(int clientNum,gentity_t *self,gentity_t *runner,const defenderSeen_t *seen,usercmd_t *cmd) {
    int i,best=defender.post;vec3_t aim={1,0,0};
    if(seen && seen->visible && Distance(seen->origin,defender.stand)<DEFENDER_GUARD_RANGE && defender.postCount>1) {
        float cur=SegmentDistance(defender.posts[defender.post],seen->origin,defender.stand),bestD=cur;
        for(i=0;i<defender.postCount;i++) {
            float d=SegmentDistance(defender.posts[i],seen->origin,defender.stand);
            if(d<bestD-DEFENDER_POST_SWITCH) {bestD=d;best=i;}
        }
    } else if(!seen || !seen->visible || Distance(seen->origin,defender.stand)>=DEFENDER_GUARD_RANGE)best=0;
    if(best!=defender.post) {
        DefenderPrint("[DEFENDER] POST_MOVE level=%d from=%d to=%d x=%.1f y=%.1f z=%.1f\n",level.time,defender.post,best,
            defender.posts[best][0],defender.posts[best][1],defender.posts[best][2]);
        defender.post=best;
    }
    {
        const float *p=defender.posts[defender.post];const float *o=self->client->ps.origin;
        const playerState_t *ps=&self->client->ps;gentity_t *fc=NULL;
        if(CvarFloat("bot_defenderTeamPowers",0) && (ps->fd.forcePowersKnown&(1<<FP_TEAM_FORCE)) && ps->fd.forcePowerLevel[FP_TEAM_FORCE]>=FORCE_LEVEL_3 &&
           !FlagHome(self) && (fc=LowCarrier(self))!=NULL && Distance(fc->client->ps.origin,p)>ENERGIZE_FC_NEAR && Distance(fc->client->ps.origin,o)<ENERGIZE_FC_FAR*(level.time-defender.toCarrierAt<500?JOB_EDGE:1)) {
            if(Distance(fc->client->ps.origin,o)<=ENERGIZE_FC_NEAR)return FightMove(clientNum,self,seen,NULL,cmd);
            p=fc->client->ps.origin;Job("to_carrier");defender.toCarrierAt=level.time;
        } else if(FightMove(clientNum,self,seen,p,cmd))return 1;
        else if(sqrtf((p[0]-o[0])*(p[0]-o[0])+(p[1]-o[1])*(p[1]-o[1]))<=(Bot2_KeepMoving()?STAND_ROUND:DEFENDER_POST_REACHED) && fabsf(p[2]-o[2])<64) {
            // On the move around its post, as the chaser around its stand; it stood there with nobody in sight.
            vec3_t spot;
            if(!StandGoal(self,p,Known(self,seen),spot)) {
                if(sqrtf((p[0]-o[0])*(p[0]-o[0])+(p[1]-o[1])*(p[1]-o[1]))<=DEFENDER_POST_REACHED)return 0;
                VectorCopy(p,spot);
            }
            DefenderMove(clientNum,self,cmd,spot);
            MoveKeysOnly(cmd);
            return 1;
        }
    }
    {
        gentity_t *fc=defender.job && !strcmp(defender.job,"to_carrier")?LowCarrier(self):NULL;
        DefenderMove(clientNum,self,cmd,fc?fc->client->ps.origin:defender.posts[defender.post]);
    }
    MoveKeysOnly(cmd);
    return 1;
}

// Milliseconds until the perceived airborne runner lands on the floor below it
// (ballistic, gravity 800); 0 when grounded, -1 when no floor is within 1,024.
static int LandMs(gentity_t *runner,const defenderSeen_t *seen) {
    vec3_t below;trace_t tr;float h,vz=seen->velocity[2],g=800;
    if(seen->grounded)return 0;
    VectorCopy(seen->origin,below);below[2]-=1024;
    trap->Trace(&tr,seen->origin,runner->r.mins,runner->r.maxs,below,runner->s.number,MASK_SOLID,qfalse,0,0);
    if(tr.fraction>=1 || tr.startsolid)return -1;
    h=seen->origin[2]-tr.endpos[2];
    return (int)((vz+sqrtf(vz*vz+2*g*h))/g*1000);
}

static float *eye0(gentity_t *self) {
    static vec3_t eye;
    VectorCopy(self->client->ps.origin,eye);eye[2]+=self->client->ps.viewheight;
    return eye;
}

// The weapon in hand is kept while it is firing or charging; otherwise the
// loadout entry with the most expected damage a second at the runner now
// (measured hit chance at its reach ratio, damage, refire time) is taken
// when it beats the one in hand by 25%.
// A splash shot whose burst reaches the shooter is still fired, and the
// shooter braces against it (Brace; KnockSafe may make it wait). A
// defender's own rocket or repeater alt fired at a runner 50-120 u away
// knocked it 180-400 u/s, and 22 of 77 defender falls in the laps
// arms followed one within 3 s (records/2026-09-30-defender-falls-and-
// route.md, "Second attempt"). The damage is not given up, and not the repeater's bolts, which the runner's saber reflects.
#define DEFENDER_SELF_SPLASH_MARGIN 32.0f
#define DEFENDER_BOXES 30.0f       // between two players' origins when they touch
#define DEFENDER_BRACE_MS 400      // bracing lasts the flight time plus this
#define DEFENDER_BRACE_PUSH 150.0f // moving away from the burst faster than this is the knock
#define DEFENDER_BRACE_FLOOR 48.0f // leaning in needs floor this far towards the burst

// bot_defenderKnockSafe (default 1): a splash shot whose burst reaches the
// shooter waits (PRE_SELF, leaning into the burst) only while the knock it
// would take could not end on floor. At 40-75 u a rocket arrives in one or
// two frames and lifts the shooter (dv up to 570, vz up to 300), and no
// bracing after the press saves a shot fired running at an edge. The knock is
// the 90th percentile of the measured self-knocks by weapon and burst
// distance (BRACE against knock dv, 16 worlds of the brace arms); it lifts
// the shooter by 0.6 of it and pushes it by 0.8 of it away from the burst, on
// top of its own velocity. The flight to the height it left from and a slide
// of v/6 + 16 u after it must stay on graph floor within two steps of that
// height; a landing on a lower walkway step at 500 u/s went on over the next
// edge in the first version (build falls3 d), which only asked for any floor
// within 128 u below.
static float SelfKnock(int weapon,int mode,float d) {
    if(weapon==WP_ROCKET_LAUNCHER)return d<60?500:d<80?430:d<130?385:300;
    if(weapon==WP_REPEATER && mode==BOT2_AIM_ALT)return d<60?390:d<80?280:d<100?240:d<130?225:210;
    // The flechette alt: the 90th percentile of 75 single-blast knocks with
    // g_fixGolanDamage 1 and KnockSafe off (refit-20261001-a). The stock
    // double blast needed 1050/675/425 (records/2026-10-01-knock-replays.md).
    if(weapon==WP_FLECHETTE && mode==BOT2_AIM_ALT)return d<80?460:d<130?345:200;
    if(weapon==WP_CONCUSSION && mode==BOT2_AIM_PRIMARY)return d<100?450:350;
    return 0;
}
static int FloorAt(const vec3_t p,float z) {
    vec3_t at;int cell;const graphCell_t *c;
    VectorSet(at,p[0],p[1],z);
    cell=Graph_CellAt(at,2*STEPSIZE);
    if(cell<0)return 0;
    c=Graph_Cell(cell);
    return c && fabsf(c->z-z)<=2*STEPSIZE;
}
static int KnockSafe(gentity_t *self,const vec3_t burst,int weapon,int mode) {
    playerState_t *ps=&self->client->ps;float r=Bot2_AimSplashRadius(weapon,mode),d=Distance(ps->origin,burst),k,dx,dy,h,vx,vy,vz,t,v,slide;
    vec3_t p;int i;
    if(!CvarFloat("bot_defenderKnockSafe",1) || r<=0 || d>=r+DEFENDER_SELF_SPLASH_MARGIN)return 1;
    k=SelfKnock(weapon,mode,d);
    if(k<=0)return 1;
    dx=ps->origin[0]-burst[0];dy=ps->origin[1]-burst[1];h=sqrtf(dx*dx+dy*dy);
    if(h<1) {dx=dy=0;} else {dx/=h;dy/=h;}
    vx=ps->velocity[0]+.8f*k*dx;vy=ps->velocity[1]+.8f*k*dy;vz=max(ps->velocity[2],0.0f)+.6f*k;
    // Where it comes down at the height it left from (a gap on the way is cleared).
    t=2*vz/g_gravity.value;
    VectorSet(p,ps->origin[0]+vx*t,ps->origin[1]+vy*t,ps->origin[2]);
    if(!FloorAt(p,ps->origin[2]))return 0;
    v=sqrtf(vx*vx+vy*vy);slide=v/6+16;
    if(v>1)for(i=1;i<=3;i++) {
        vec3_t q;
        VectorSet(q,p[0]+vx/v*slide*i/3,p[1]+vy/v*slide*i/3,p[2]);
        if(!FloorAt(q,ps->origin[2]))return 0;
    }
    return 1;
}
static qboolean Stocked(gentity_t *self,int k);
static qboolean Armed(gentity_t *self);
static qboolean LastShots(gentity_t *self);
float Bot2_WeaponRate(int w,int m,float speed,const bot2_aimSolution_t *sol) {
    float radius=Bot2_AimSplashRadius(w,m);
    // The flechette alt's own chance (two balls, half the pair's damage
    // each) replaces the measured table, fitted on floor-aimed balls.
    return (w==WP_FLECHETTE && m==BOT2_AIM_ALT && trap->Cvar_VariableIntegerValue("bot_aimGolan")?2*sol->chance1*Bot2_AimDamage(w,m)*.5f:
            Bot2_AimHitChance(w,m,radius>0?speed*sol->tof/radius:99)*Bot2_AimDamage(w,m))/
           ((m==BOT2_AIM_ALT?weaponData[w].altFireTime:weaponData[w].fireTime)/1000.0f);
}
static int SaberFaces(gentity_t *self,gentity_t *target);

// bot_aimRocketReach 1 (default 0): how far a rocket is worth firing, by how high the shooter stands over where the target will
// be. Of 1,300 rockets, those from 60 u or more below hurt 62% within 400 u and 12-17% past 600, from level 79% and 44%: aimed up,
// a rocket that misses flies on instead of bursting at the feet (2026-12-23; records/2026-12-24-rocket-reach.md).
//
// bot_aimRocketMs MS (default 0 off; 600 used): nor one that flies longer. A runner stopped at a corner for half a second counted
// as standing for the whole second the rocket flew, and was gone (2026-12-24). Of 768
// rockets, those that fly over 600 ms hurt 27%, 9 damage a shot; under 400 ms 80% and 53 (records/2026-12-24-golan-exit.md).
int Bot2_RocketReach(const vec3_t from,const bot2_aimTarget_t *t,const bot2_aimSolution_t *sol) {
    float dx=t->origin[0]-from[0],dy=t->origin[1]-from[1],over,reach;
    int most=trap->Cvar_VariableIntegerValue("bot_aimRocketMs");
    if(most>0 && sol->tof*1000>most)return 0;
    if(trap->Cvar_VariableIntegerValue("bot_aimRocketReach")<=0)return 1;
    over=from[2]-(sol->flags&BOT2_AIM_SPLASH?sol->point[2]-2-t->mins[2]:sol->point[2]-(t->mins[2]+t->maxs[2])*.5f);
    reach=over<=-60?400:over<=-20?600:900;
    return dx*dx+dy*dy<=reach*reach;
}

// bot_aimAirRocket MS (default 0; 600 used): a rocket straight at someone in a high jump, who cannot dodge much (2026-12-24).
// High: the arc peaks AIR_PEAK over the floor below, and they are
// still clear of the floor when the rocket arrives, at most MS from now. The height is known to the unit; sideways half of the
// high jumps are within a body's width of the forecast after 0.4 s and 2 in 5 after 0.6.
#define AIR_PEAK 100.0f
#define AIR_HOLD_MS 50
int Bot2_AirShot(const bot2_aimTarget_t *t,int weapon,const bot2_aimSolution_t *sol) {
    float most=trap->Cvar_VariableIntegerValue("bot_aimAirRocket"),rise;vec3_t below;trace_t tr;
    if(most<=0 || weapon!=WP_ROCKET_LAUNCHER || t->grounded || (sol->flags&(BOT2_AIM_SYNC|BOT2_AIM_SPLASH)) || sol->tof*1000>most)return 0;
    rise=t->velocity[2]*t->velocity[2]/(2*max(1,g_gravity.value));   // still to rise, or already fallen from the peak
    VectorCopy(t->origin,below);below[2]-=1024;
    trap->Trace(&tr,t->origin,t->mins,t->maxs,below,t->skip,MASK_SOLID,qfalse,0,0);
    return !tr.startsolid && t->origin[2]-tr.endpos[2]+rise>=AIR_PEAK;
}

static void ChooseWeapon(gentity_t *self,gentity_t *runner,const defenderSeen_t *seen,const float *eye) {
    playerState_t *ps=&self->client->ps;int i,best=-1,forced,empty;float bestScore=0,current=0,speed,dist=Distance(eye,seen->origin);
    float flechetteMax=CvarFloat("bot_defenderFlechetteMax",250);
    // The pistol PistolChoose took holds until a loadout weapon is stocked (Armed).
    if(defender.weapon==WP_BRYAR_PISTOL && !Armed(self) && !LastShots(self))return;
    empty=ps->ammo[weaponData[defender.weapon].ammoIndex]<(defender.mode==BOT2_AIM_ALT?weaponData[defender.weapon].altEnergyPerShot:
        weaponData[defender.weapon].energyPerShot);
    // An empty weapon in hand is never held, and not waited out either: the
    // engine's own out-of-ammo switch keeps weaponTime running while the
    // command forces the empty weapon back, so the weaponTime wait never ended.
    if(defender.loadoutCount<2 || (!empty && (ps->weaponTime>0 || ps->weaponstate==WEAPON_CHARGING || ps->weaponstate==WEAPON_CHARGING_ALT)))return;
    // A flechette alt in hand beyond bot_defenderFlechetteMax is dropped for
    // the best other weapon at once: its direct hits cannot be forecast past
    // about 250 ms of flight (records/2026-09-29-defender-gaps.md).
    forced=empty || (flechetteMax>0 && defender.weapon==WP_FLECHETTE && defender.mode==BOT2_AIM_ALT && dist>flechetteMax);
    // A switch costs a lower and a raise, time it cannot fire: hold a choice
    // DEFENDER_SWITCH_HOLD_MS (the first validation switched 215 times in 48
    // worlds and fired almost only the concussion).
    if(!forced && defender.switchTime && level.time-defender.switchTime<DEFENDER_SWITCH_HOLD_MS)return;
    if(!forced && defender.airTime && level.time-defender.airTime<=AIR_HOLD_MS)return;   // the air rocket first
    speed=sqrtf(seen->velocity[0]*seen->velocity[0]+seen->velocity[1]*seen->velocity[1]);
    for(i=0;i<defender.loadoutCount;i++) {
        bot2_aimTarget_t t;bot2_aimSolution_t sol;float score;int w=defender.loadout[i],m=defender.loadoutMode[i];
        if(!(ps->stats[STAT_WEAPONS]&(1<<w)) ||
           ps->ammo[weaponData[w].ammoIndex]<(m==BOT2_AIM_ALT?weaponData[w].altEnergyPerShot:weaponData[w].energyPerShot))continue;
        if(flechetteMax>0 && w==WP_FLECHETTE && m==BOT2_AIM_ALT && dist>flechetteMax)continue;
        VectorCopy(seen->origin,t.origin);VectorCopy(seen->velocity,t.velocity);
        VectorCopy(runner->r.mins,t.mins);VectorCopy(runner->r.maxs,t.maxs);t.grounded=seen->grounded;t.skip=runner->s.number;
        if(trap->Cvar_VariableIntegerValue("bot_aimLeadReact"))Bot2_AimAdvance(&t,(level.time-seen->time)/1000.0f);
        if(!(Bot2_AimSolve(eye,w,m,&t,&sol)&BOT2_AIM_OK))continue;
        if(sol.flags&BOT2_AIM_RANGE)continue;   // an arc that cannot reach scores nothing
        if(w==WP_ROCKET_LAUNCHER && !Bot2_RocketReach(ps->origin,&t,&sol) && !(w==defender.weapon && Bot2_AirShot(&t,w,&sol)))continue;
        score=Bot2_WeaponRate(w,m,speed,&sol);
        if(w==defender.weapon && m==defender.mode)current=score;
        if(best<0 || score>bestScore) {best=i;bestScore=score;}
    }
    // The weapon in hand cannot fire a shot and no stocked weapon solved: take
    // any stocked one. Both chase D's of a frozen 4v4 world held an
    // empty weapon beside the enemy carrier for four minutes: at 100 u nothing
    // else solved, and Armed() kept the rearm and the saber off
    // (records/2026-10-02-b3-stalls.md).
    if(best<0 && empty)for(i=0;i<defender.loadoutCount && best<0;i++)if(Stocked(self,i))best=i;
    if(best<0 || (defender.loadout[best]==defender.weapon && defender.loadoutMode[best]==defender.mode))return;
    if(!forced && bestScore<=current*1.5f)return;
    defender.switches++;defender.switchTime=level.time;
    DefenderPrint("[DEFENDER] WEAPON level=%d from=%d%s to=%d%s score=%.1f current=%.1f distance=%.1f switches=%d\n",level.time,
        defender.weapon,defender.mode==BOT2_AIM_ALT?"a":"",defender.loadout[best],defender.loadoutMode[best]==BOT2_AIM_ALT?"a":"",
        bestScore,current,Distance(eye,seen->origin),defender.switches);
    defender.weapon=defender.loadout[best];defender.mode=defender.loadoutMode[best];
}

// A mode that bursts at the floor, whose shot waits for a synced target in
// style 2. The flechette alt's balls bounce off the floor: aimed at the body.
static int Splashes(int weapon,int mode) {
    return weapon==WP_ROCKET_LAUNCHER || weapon==WP_CONCUSSION && mode==BOT2_AIM_PRIMARY ||
           weapon==WP_REPEATER && mode==BOT2_AIM_ALT;
}

// bot_aimWalls 1 (default 0): the way to the aim point ends at a wall, but the burst there reaches the target when it
// arrives: aim at the wall. (A person shoots the wall next to an enemy; Kejim 2026-12-22.)
#define WALL_BURST_REACH .6f       // of the splash radius, from the burst to the target's middle: about half the damage
static int WallBurst(const vec3_t head,const gentity_t *target,const bot2_aimTarget_t *t,const trace_t *hit,int weapon,int mode,bot2_aimSolution_t *sol) {
    bot2_aimTarget_t then=*t;vec3_t eye,burst,middle,dir;trace_t tr;float radius=Bot2_AimSplashRadius(weapon,mode),tof;
    Bot2_AimMuzzle(head,weapon,sol->angles,eye);
    if(!Splashes(weapon,mode) || radius<=0 || (sol->flags&BOT2_AIM_LOB) || !trap->Cvar_VariableIntegerValue("bot_aimWalls"))return 0;
    tof=sol->tof*Distance(eye,hit->endpos)/max(1,Distance(eye,sol->point));
    Bot2_AimAdvance(&then,tof);
    VectorCopy(then.origin,middle);middle[2]+=(then.mins[2]+then.maxs[2])*.5f;
    VectorMA(hit->endpos,2,hit->plane.normal,burst);
    if(Distance(burst,middle)>WALL_BURST_REACH*radius)return 0;
    trap->Trace(&tr,burst,NULL,NULL,middle,target->s.number,MASK_SOLID,qfalse,0,0);
    if(tr.startsolid || tr.fraction<1)return 0;
    VectorCopy(burst,sol->point);sol->tof=tof;sol->flags&=~BOT2_AIM_SPLASH;
    VectorSubtract(burst,eye,dir);vectoangles(dir,sol->angles);sol->angles[ROLL]=0;
    return 1;
}

// One frame before the pickup, by why it did or did not fire.
static void PreTally(gentity_t *self,gentity_t *runner,int reason) {
    defender.lastPre=reason;defender.lastPreTime=level.time;
    if(runner->client->ps.powerups[self->client->sess.sessionTeam==TEAM_RED?PW_REDFLAG:PW_BLUEFLAG] || runner->health<=0)return;
    defender.pre[reason]++;
}

static float CvarFloat(const char *name,float fallback) {
    char text[32];
    trap->Cvar_VariableStringBuffer(name,text,sizeof(text));
    return text[0]?(float)atof(text):fallback;
}

// bot_<role>AimExact 1 (default 0; bot_chaserAimExact, bot_chaser2AimExact, ...): no miss built in for that bot. Its aim has no
// error, lag or turn cap at any distance, and the human view fires only once it is on the point (bot2_view.c). The wait
// before the first shot, the pace and the splash rules stay.
int Bot2_DefenderAimExact(int client) {
    int slot=DefenderSlot(client);
    if(slot<0)return 0;
    // An air rocket (bot_aimAirRocket) has no miss built in either: the jump itself is hard enough to forecast.
    if(defenders[slot].airTime && level.time>=defenders[slot].airTime && level.time-defenders[slot].airTime<=AIR_HOLD_MS)return 1;
    return CvarFloat(va("bot_%sAimExact",slotPrefix[slot]),0)>0;
}

// Friendly fire (2026-12-27). Of 132 shots that hurt a teammate in four ten-minute matches 74 hurt no enemy
// (records/2026-12-27-friendly-fire.md). bot2_defender.h says when a shot is held.
#define TEAM_SHARE .5f          // of what the enemy is expected to take
#define TEAM_HURT_MIN 8.0f      // a graze is none
#define TEAM_AHEAD_S .6f        // a teammate's run is good for this long
int Bot2_TeamHold(const gentity_t *self,const gentity_t *foe,const vec3_t eye,int weapon,int mode,const struct bot2_aimSolution_s *sol,const float *view) {
    static const vec3_t mins={-3,-3,-3},maxs={3,3,3};
    float radius=Bot2_AimSplashRadius(weapon,mode),damage=Bot2_AimDamage(weapon,mode),tof=max(sol->tof,.01f),g=(sol->flags&BOT2_AIM_LOB)?g_gravity.value:0,gain;
    vec3_t v,from,to,burst,fwd;trace_t tr;int i,near=0,steps=g>0?6:1;
    if(!g_friendlyFire.integer || level.gametype<GT_TEAM)return 0;
    for(i=0;i<level.maxclients && !near;i++) {
        const gentity_t *o=&g_entities[i];
        if(o!=self && o->inuse && o->client && o->health>0 && OnSameTeam((gentity_t *)self,(gentity_t *)o) &&
           Distance(o->client->ps.origin,eye)<Distance(eye,sol->point)+radius+400)near=1;
    }
    if(!near)return 0;
    for(i=0;i<3;i++)v[i]=(sol->point[i]-eye[i])/tof;
    v[2]+=.5f*g*tof;
    if(view) {float speed=VectorLength(v);AngleVectors(view,fwd,NULL,NULL);VectorScale(fwd,speed,v);}
    VectorCopy(eye,from);VectorCopy(sol->point,burst);
    for(i=1;i<=steps;i++) {
        float s=tof*i/steps;
        VectorMA(eye,s,v,to);to[2]-=.5f*g*s*s;
        trap->Trace(&tr,from,mins,maxs,to,self->s.number,MASK_SHOT,qfalse,0,0);
        if(tr.fraction<1) {
            const gentity_t *hit=&g_entities[tr.entityNum];
            if(tr.entityNum<MAX_CLIENTS && hit!=foe && hit->client && OnSameTeam((gentity_t *)self,(gentity_t *)hit))return 1;
            VectorCopy(tr.endpos,burst);break;
        }
        VectorCopy(to,from);VectorCopy(to,burst);
    }
    if(radius<=0)return 0;
    {
        // What the foe takes, on the shot arriving as meant.
        float d=foe?max(0,Distance(burst,sol->point)-32):0;
        gain=damage*max(0,1-d/radius)*.8f;
        if(foe && foe->client)gain=min(gain,(float)(foe->health+foe->client->ps.stats[STAT_ARMOR]));
    }
    for(i=0;i<level.maxclients;i++) {
        const gentity_t *o=&g_entities[i];vec3_t at;float cost,d;
        if(o==self || !o->inuse || !o->client || o->health<=0 || !OnSameTeam((gentity_t *)self,(gentity_t *)o))continue;
        VectorMA(o->client->ps.origin,min(tof,TEAM_AHEAD_S),o->client->ps.velocity,at);
        if(o->client->ps.groundEntityNum!=ENTITYNUM_NONE)at[2]=o->client->ps.origin[2];
        d=max(0,min(Distance(at,burst),Distance(o->client->ps.origin,burst))-DEFENDER_BOXES/2);
        cost=damage*(1-d/radius);
        if(cost<TEAM_HURT_MIN)continue;
        if(o->client->ps.powerups[PW_REDFLAG] || o->client->ps.powerups[PW_BLUEFLAG] || cost>=o->health+o->client->ps.stats[STAT_ARMOR] || cost>gain*TEAM_SHARE)return 1;
    }
    return 0;
}

// Shoots the perceived runner with the declared weapon, aimed by the shared
// kernel through the humanized view. A frame that does not aim hands the view
// back to the movement, and the humanized view restarts from where it is.
static void Shoot(gentity_t *self,gentity_t *runner,const defenderSeen_t *perceived,usercmd_t *cmd) {
    playerState_t *ps=&self->client->ps;vec3_t eye,view;trace_t tr;float dist,range,left;
    bot2_aimTarget_t t,truly;bot2_aimSolution_t sol;float aimTof;bot2_aimHuman_t h;int mode,cost,grace,charge,moving,charging,flick,style,hold=0,gated=0,engaging=0,pacing=0,air=0,far=0,golan;float angular=0;
    int react=trap->Cvar_VariableIntegerValue("bot_defenderReactMs"),viewMs=(int)CvarFloat("bot_aimViewMs",100);
    // The decisions (to engage, to throw) run on the runner as perceived
    // bot_defenderReactMs ago; the aim tracks it as seen bot_aimViewMs ago
    // (default 100; humans track what they see about 50-100 ms late,
    // records/2026-09-28-human-aim-study.md). Tracking the 250 ms state held
    // repeater alt to 47% against 81% with a current one (defender-gaps).
    const defenderSeen_t *seen=perceived;
    int close,selfHeld=0,mateHeld=0,gap=level.time-defender.shootTime;
    float closeRange=CvarFloat("bot_aimDirectRange",200);
    defender.shootTime=level.time;
    if(viewMs>=0 && viewMs<react) {const defenderSeen_t *v=Perceived(viewMs);if(v && v->visible)seen=v;}
    // Within bot_aimDirectRange (default 200) the aim is exact: the runner as it is now, at its
    // body, with no view lag, turn cap, error, engage delay, pacing or gate.
    close=Distance(eye0(self),seen->origin)<closeRange;
    if(close || Bot2_DefenderAimExact(self->s.number)) {const defenderSeen_t *v=Perceived(0);if(v && v->visible)seen=v;}
    if(!defender.weapon || runner->health<=0 || runner->client->ps.fallingToDeath) {
        Bot2_AimHumanReset(self->s.number,ps->viewangles);defender.engageSince=defender.engageLast=0;PreTally(self,runner,PRE_OTHER);return;
    }
    if(!(ps->stats[STAT_WEAPONS]&(1<<defender.weapon))) {
        int k;
        for(k=0;k<defender.loadoutCount;k++)if(ps->stats[STAT_WEAPONS]&(1<<defender.loadout[k])) {
            defender.weapon=defender.loadout[k];defender.mode=defender.loadoutMode[k];break;
        }
    }
    cmd->weapon=defender.weapon;
    ChooseWeapon(self,runner,seen,eye0(self));
    cmd->weapon=defender.weapon;
    mode=defender.mode;
    // bot_defenderGolanAll 1 (default 0): the two golan rules below for the base defender and the camper too.
    golan=(defender.role==DROLE_CHASE || CvarFloat("bot_defenderGolanAll",0)>0) && defender.weapon==WP_FLECHETTE;
    if(golan && mode==BOT2_AIM_ALT && CvarFloat("bot_chaserGolanClose",0)>0) {
        // bot_chaserGolanClose S (default 0): the golan's plain fire, which has no splash, when the alt's two blasts could cost
        // more than S (0.4 used) of the health and armor left, by the distance now or when the balls get there. Not at any
        // health: up close the alt does about three times the plain fire's damage (records/2026-12-22-chaser-golan-close.md).
        float now=Distance(ps->origin,seen->origin),tof=min(now/1100,.3f),reach=Bot2_AimSplashRadius(WP_FLECHETTE,BOT2_AIM_ALT),worst;vec3_t me,them;
        VectorMA(ps->origin,tof,ps->velocity,me);VectorMA(seen->origin,tof,seen->velocity,them);
        worst=Bot2_AimDamage(WP_FLECHETTE,BOT2_AIM_ALT)*(1-max(0,min(now,Distance(me,them))-DEFENDER_BOXES)/reach);
        if(worst>CvarFloat("bot_chaserGolanClose",0)*(self->health+ps->stats[STAT_ARMOR]))mode=BOT2_AIM_PRIMARY;
    }
    if(golan && mode==BOT2_AIM_ALT && CvarFloat("bot_chaserGolanFar",0)>0) {
        // bot_chaserGolanFar R (default 0): the golan's plain fire past bot_defenderFlechetteMax, where the alt is held, out to
        // R (700 used). A chaser with no other gun ran 2 s behind the carrier at 400 u, on target, without a shot
        // (records/2026-12-22-ledge-in.md).
        float now=Distance(ps->origin,seen->origin),alt=CvarFloat("bot_defenderFlechetteMax",250);
        if(alt>0 && now>alt && now<=CvarFloat("bot_chaserGolanFar",0))mode=BOT2_AIM_PRIMARY;
    }
    if(level.time<defender.plainUntil && defender.plainWeapon==defender.weapon)mode=BOT2_AIM_PRIMARY;   // bot_defenderStandoff
    cost=mode==BOT2_AIM_ALT?weaponData[defender.weapon].altEnergyPerShot:weaponData[defender.weapon].energyPerShot;
    charge=defender.weapon==WP_BRYAR_PISTOL?(int)CvarFloat("bot_defenderPistolChargeMs",1000):trap->Cvar_VariableIntegerValue("bot_defenderChargeMs");
    charging=ps->weaponstate==WEAPON_CHARGING_ALT || ps->weaponstate==WEAPON_CHARGING;
    range=(float)trap->Cvar_VariableIntegerValue("bot_defenderShootRange");if(range<=0)range=1500;
    VectorCopy(ps->origin,eye);eye[2]+=ps->viewheight;
    dist=Distance(eye,seen->origin);
    grace=trap->Cvar_VariableIntegerValue("bot_aimEngageGraceMs");
    if(dist<range) {
        // With a grace, the engage delay restarts only after the runner has been
        // out of sight or range that long (latency was measured
        // from a sighting after 1 s out of view); a weapon not ready, a throw's
        // hand extend or one hidden frame no longer restart it.
        if(grace>0 && defender.engageSince && level.time-defender.engageLast>grace)defender.engageSince=0;
        defender.engageLast=level.time;
    }
    if(ps->weapon!=defender.weapon || ps->forceHandExtend!=HANDEXTEND_NONE || ps->weaponstate==WEAPON_DROPPING ||
       ps->weaponstate==WEAPON_RAISING || ps->ammo[weaponData[defender.weapon].ammoIndex]<cost ||
       dist>=range) {
        Bot2_AimHumanReset(self->s.number,ps->viewangles);if(grace<=0)defender.engageSince=0;
        // Which weapon refusal, for the carry diagnostic: none of the loadout
        // owned, a throw's hand extend, a switch (raising, dropping or not yet
        // selected) or the ammo.
        defender.lastWeap=!(ps->stats[STAT_WEAPONS]&(1<<defender.weapon))?"noweap":ps->forceHandExtend!=HANDEXTEND_NONE?"hand":
            ps->weapon!=defender.weapon || ps->weaponstate==WEAPON_DROPPING || ps->weaponstate==WEAPON_RAISING?"switch":"ammo";
        PreTally(self,runner,dist>=range?PRE_RANGE:PRE_WEAPON);return;
    }
    if(!defender.engageSince)defender.engageSince=level.time;
    style=trap->Cvar_VariableIntegerValue("bot_aimStyle");
    VectorCopy(seen->origin,t.origin);VectorCopy(seen->velocity,t.velocity);
    VectorCopy(runner->r.mins,t.mins);VectorCopy(runner->r.maxs,t.maxs);t.grounded=seen->grounded;t.skip=runner->s.number;
    // bot_aimLeadReact 1: the perceived state is bot_defenderReactMs old, so
    // it is carried forward that long before the lead (perceived facts only).
    if(trap->Cvar_VariableIntegerValue("bot_aimLeadReact") && style!=1)Bot2_AimAdvance(&t,(level.time-seen->time)/1000.0f);
    if(style!=1) {
        if(!(Bot2_AimSolve(eye,defender.weapon,mode,&t,&sol)&BOT2_AIM_OK)) {Bot2_AimHumanReset(self->s.number,ps->viewangles);return;}
        // An arc that cannot reach is held, not fired short.
        if(sol.flags&BOT2_AIM_RANGE) {
            Bot2_AimHumanReset(self->s.number,ps->viewangles);PreTally(self,runner,PRE_RANGE);return;
        }
        if((sol.flags&BOT2_AIM_SPLASH) && close) {
            // Close in, the body instead of the floor (going for directs over ground
            // splash makes sense this close): a direct hit does the full damage, and the forecast is
            // good to about 13 u over the first 250 ms.
            bot2_aimSolution_t direct;
            if(Bot2_AimSolveDirect(eye,defender.weapon,mode,&t,&direct)&BOT2_AIM_OK) {direct.flags|=sol.flags&BOT2_AIM_SYNC;sol=direct;}
        }
        {
            vec3_t across;float along;
            VectorSubtract(t.origin,eye,across);VectorNormalize(across);along=DotProduct(t.velocity,across);
            VectorMA(t.velocity,-along,across,across);
            angular=VectorLength(across)/max(dist,1.0f)*180/M_PI;
        }
    } else {
        // Humans aim at the target as it is (the disruptor as it was 75 ms
        // before) with the error they show at its angular speed.
        const defenderSeen_t *past=defender.weapon==WP_DISRUPTOR?Perceived(react+75):NULL;
        vec3_t across;float along;
        if(past && past->visible) {VectorCopy(past->origin,t.origin);VectorCopy(past->velocity,t.velocity);}
        if(!(Bot2_AimHumanPoint(eye,defender.weapon,mode,&t,&sol)&BOT2_AIM_OK)) {Bot2_AimHumanReset(self->s.number,ps->viewangles);return;}
        VectorSubtract(t.origin,eye,across);VectorNormalize(across);along=DotProduct(t.velocity,across);
        VectorMA(t.velocity,-along,across,across);
        angular=VectorLength(across)/max(dist,1.0f)*180/M_PI;
    }
    air=style!=1 && Bot2_AirShot(&t,defender.weapon,&sol);
    defender.airTime=air?level.time:0;
    far=!air && defender.weapon==WP_ROCKET_LAUNCHER && !Bot2_RocketReach(ps->origin,&t,&sol);
    truly=t;aimTof=sol.tof;
    if(style!=1 && !air && !close && !Bot2_DefenderAimExact(self->s.number)) {
        // bot_aimMisjudge: from here on the shot is the one that will be fired, checks included.
        bot2_aimTarget_t guess;bot2_aimSolution_t off;
        if(Bot2_AimMisjudge(self->s.number,eye,defender.weapon,mode,&t,&guess) &&
           (Bot2_AimSolve(eye,defender.weapon,mode,&guess,&off)&BOT2_AIM_OK) && !(off.flags&BOT2_AIM_RANGE)) {t=guess;sol=off;}
    }
    if(!(sol.flags&BOT2_AIM_LOB)) {
        vec3_t gun,mins,maxs;
        // bot_aimMuzzle: the rocket is 6 u wide, and caught on the lip of a floor that a line just clears.
        float wide=defender.weapon==WP_ROCKET_LAUNCHER && trap->Cvar_VariableIntegerValue("bot_aimMuzzle")?3:0;
        VectorSet(mins,-wide,-wide,-wide);VectorSet(maxs,wide,wide,wide);
        Bot2_AimMuzzle(eye,defender.weapon,sol.angles,gun);
        trap->Trace(&tr,gun,mins,maxs,sol.point,self->s.number,MASK_SHOT,qfalse,0,0);
        // A floor burst the shooter cannot see (a ledge between it and the
        // floor under the target): the same lead at the body instead.
        if(tr.fraction<1 && tr.entityNum!=runner->s.number && Distance(tr.endpos,sol.point)>64 && (sol.flags&BOT2_AIM_SPLASH) && style!=1) {
            bot2_aimSolution_t direct;
            if(Bot2_AimSolveDirect(eye,defender.weapon,mode,&t,&direct)&BOT2_AIM_OK) {
                trace_t again;
                Bot2_AimMuzzle(eye,defender.weapon,direct.angles,gun);
                trap->Trace(&again,gun,mins,maxs,direct.point,self->s.number,MASK_SHOT,qfalse,0,0);
                if(again.fraction>=1 || again.entityNum==runner->s.number || Distance(again.endpos,direct.point)<=64) {
                    direct.flags|=sol.flags&BOT2_AIM_SYNC;sol=direct;tr=again;
                }
            }
        }
        if(tr.fraction<1 && tr.entityNum!=runner->s.number && Distance(tr.endpos,sol.point)>64 && !WallBurst(eye,runner,&t,&tr,defender.weapon,mode,&sol)) {
            Bot2_AimHumanReset(self->s.number,ps->viewangles);PreTally(self,runner,PRE_BLOCKED);return;
        }
    }
    if(!KnockSafe(self,sol.point,defender.weapon,mode)) {
        int since;
        if(level.time-defender.heldLast>500 || level.time<defender.heldLast)defender.heldSince=level.time;
        defender.heldLast=level.time;since=level.time-defender.heldSince;
        selfHeld=1;   // lean into the burst while it waits (Brace, next frame)
        if(CvarFloat("bot_defenderStandoff",0)>0) {
            // bot_defenderStandoff 1 (default 0): two bots 48 u apart by a ledge each held their fire, since the knock of their
            // own burst would throw them off, and the lean stopped both: up to 50 s face to face (records/
            // 2026-12-22-standoff.md). The gun's plain fire, which has no burst, takes over (next frame); a gun without one
            // (the rocket) leans for STANDOFF_LEAN_MS, moves on after that, and fires anyway after STANDOFF_FIRE_MS.
            if(mode==BOT2_AIM_ALT && Bot2_AimSplashRadius(defender.weapon,mode)>0 && Bot2_AimSplashRadius(defender.weapon,BOT2_AIM_PRIMARY)<=0) {
                defender.plainUntil=level.time+STANDOFF_PLAIN_MS;defender.plainWeapon=defender.weapon;
            } else if(since>=STANDOFF_FIRE_MS)selfHeld=0;
        }
        if(CvarFloat("bot_defenderStandoff",0)<=0 || (since<STANDOFF_LEAN_MS && level.time>=defender.plainUntil)) {
            defender.braceUntil=level.time+100;VectorCopy(sol.point,defender.braceTo);defender.braceKnocked=0;
        }
    }
    // Moving in a fight it keeps its eyes on the enemy between shots, as it did standing; a walk to somewhere else looks ahead.
    moving=(defender.chasing || defender.guardMoving) && defender.fightMoving!=level.time;
    flick=trap->Cvar_VariableIntegerValue("bot_aimFlickMs");if(flick<=0)flick=250;
    if(moving && !charging && ps->weaponTime>flick) {Bot2_AimHumanReset(self->s.number,ps->viewangles);PreTally(self,runner,PRE_MOVING);return;}
    h.lagMs=CvarFloat("bot_aimLagMs",style?300:0);
    // bot_aimFromView: the hand (bot2_view.c) has a lag of its own, and on top of the 300 ms it took 0.7 s to turn 25
    // degrees; people take 0.2 s for 60-120. The flag carrier's aim has the same 120.
    if(trap->Cvar_VariableIntegerValue("bot_aimFromView") && trap->Cvar_VariableIntegerValue("bot_viewHuman"))h.lagMs=min(h.lagMs,120);
    h.turnRate=CvarFloat("bot_aimTurnRate",style?500:0);
    h.errorDeg=style?Bot2_AimHumanError(defender.weapon,mode,angular,CvarFloat("bot_aimErrorScale",1)):CvarFloat("bot_aimErrorDeg",0);
    h.errorMs=CvarFloat("bot_aimErrorMs",style?200:0);
    if(close || Bot2_DefenderAimExact(self->s.number))h.lagMs=h.turnRate=h.errorDeg=h.errorMs=0;
    // bot_aimGate: 1 (default) holds a splash shot until synced, 0 fires at will.
    if(style==2 && Splashes(defender.weapon,mode) && !close && !air) {
        int gate=(int)CvarFloat("bot_aimGate",1);
        gated=1;
        float radius=Bot2_AimSplashRadius(defender.weapon,mode),travel;
        travel=sqrtf(seen->velocity[0]*seen->velocity[0]+seen->velocity[1]*seen->velocity[1])*aimTof;
        if(gate==2 && trap->Cvar_VariableIntegerValue("bot_aimWalls")) {
            // No further than the wall in its way.
            bot2_aimTarget_t then=truly;vec3_t d;
            Bot2_AimAdvance(&then,aimTof);VectorSubtract(then.origin,t.origin,d);d[2]=0;
            travel=min(travel,VectorLength(d));
        }
        if(gate==1 && !(sol.flags&BOT2_AIM_SYNC))hold=1;
        if(gate==2 && radius>0 && travel>CvarFloat("bot_aimReach",1)*radius)hold=1;
        gated=hold;
    }
    if(defender.weapon==WP_FLECHETTE && mode==BOT2_AIM_ALT && CvarFloat("bot_defenderFlechetteMax",250)>0 &&
       dist>CvarFloat("bot_defenderFlechetteMax",250)) {   // no flechette lob beyond the cap
        hold=gated=1;
        if(level.time-defender.farLast>700 || level.time<defender.farLast)defender.farSince=level.time;
        defender.farLast=level.time;
    }
    if(defender.weapon==WP_FLECHETTE && mode==BOT2_AIM_ALT && style!=1 && sol.chance<CvarFloat("bot_aimGolanMin",0)) {
        // bot_aimGolanMin: hold a flechette alt whose two balls are less
        // likely than this to land one direct hit.
        hold=gated=1;
    }
    if(style && !close) {
        // Engage delay and pacing: aiming continues, the trigger waits.
        int engage=(int)CvarFloat("bot_aimEngageMs",1200);
        float pace=CvarFloat("bot_aimPace",1.15f);
        int refire=mode==BOT2_AIM_ALT?weaponData[defender.weapon].altFireTime:weaponData[defender.weapon].fireTime;
        engaging=level.time-defender.engageSince<engage && level.time>=defender.followUntil;
        pacing=defender.lastShot>0 && level.time-defender.lastShot<(int)(refire*pace);
        hold=hold || engaging || pacing;
    }
    if(style!=1 && Bot2_TeamHold(self,runner,eye,defender.weapon,mode,&sol,NULL)) {
        mateHeld=1;
        // The gun's plain fire has no burst: that one next.
        if(mode==BOT2_AIM_ALT && Bot2_AimSplashRadius(defender.weapon,mode)>0 && Bot2_AimSplashRadius(defender.weapon,BOT2_AIM_PRIMARY)<=0) {
            defender.plainUntil=level.time+STANDOFF_PLAIN_MS;defender.plainWeapon=defender.weapon;
        }
    }
    hold=hold || selfHeld || far || mateHeld;
    if(defender.weapon==WP_BRYAR_PISTOL && SaberFaces(self,runner))hold=gated=1;
    // After frames without Shoot the view restarts from the body's, and a held frame
    // does not advance it.
    if(gap>100)Bot2_AimHumanReset(self->s.number,ps->viewangles);
    Bot2_AimLow(self->s.number,eye,defender.weapon,mode,&sol);
    left=Bot2_AimHumanStep(self->s.number,sol.angles,&h,view);defender.aimLeft=left;defender.aimTime=level.time;
    if(SetView(self,view,cmd,0)) {
        Bot2_AimHumanReset(self->s.number,ps->viewangles);
        if(charging)cmd->buttons|=mode==BOT2_AIM_ALT?BUTTON_ALT_ATTACK:BUTTON_ATTACK;   // keep a charge, do not release it off target
        PreTally(self,runner,PRE_MOVING);return;
    }
    // Only an alt-fire that charges (bg_pmove.c PM_Weapon: the pistols, DEMP2, thermal, the rocket lock) is held for
    // a charge; any other would fire on the press and keep firing, past the gates below.
    if(charge>0 && mode==BOT2_AIM_ALT && defender.weapon!=WP_BRYAR_PISTOL && defender.weapon!=WP_BRYAR_OLD &&
       defender.weapon!=WP_DEMP2 && defender.weapon!=WP_THERMAL && defender.weapon!=WP_ROCKET_LAUNCHER)charge=0;
    if(charge>0 && mode==BOT2_AIM_ALT) {
        // A charged shot: alt held from ready until charged and aligned; the
        // release fires it.
        int charged=ps->weaponstate==WEAPON_CHARGING_ALT?level.time-ps->weaponChargeTime:0;
        if(!charging && ps->weaponTime>0)return;
        if(charged<charge || hold || left>CvarFloat("bot_aimFireDeg",3)) {cmd->buttons|=BUTTON_ALT_ATTACK;return;}
    } else {
        if(ps->weaponTime>0 || hold || left>CvarFloat("bot_aimFireDeg",3)) {
            PreTally(self,runner,ps->weaponTime>0?PRE_REFIRE:selfHeld?PRE_SELF:mateHeld?PRE_MATE:far?PRE_REACH:engaging?PRE_ENGAGE:pacing?PRE_PACE:gated?PRE_GATE:PRE_ALIGN);
            return;
        }
        if(style!=1 && Bot2_TeamHold(self,runner,eye,defender.weapon,mode,&sol,view)) {PreTally(self,runner,PRE_MATE);return;}   // as the hand has it
        cmd->buttons|=mode==BOT2_AIM_ALT?BUTTON_ALT_ATTACK:BUTTON_ATTACK;
    }
    PreTally(self,runner,PRE_FIRED);
    if(Bot2_AimSplashRadius(defender.weapon,mode)>0 &&
       Distance(ps->origin,sol.point)<Bot2_AimSplashRadius(defender.weapon,mode)+DEFENDER_SELF_SPLASH_MARGIN) {
        defender.braceUntil=level.time+(int)(sol.tof*1000)+DEFENDER_BRACE_MS;VectorCopy(sol.point,defender.braceTo);
        defender.braceKnocked=0;defender.braces++;
        DefenderPrint("[DEFENDER] BRACE level=%d role=%s weapon=%d mode=%d burst=%.0f,%.0f,%.0f distance=%.1f tof_ms=%d grounded=%d braces=%d\n",
            level.time,roleNames[defender.role],defender.weapon,mode,sol.point[0],sol.point[1],sol.point[2],Distance(ps->origin,sol.point),
            (int)(sol.tof*1000),ps->groundEntityNum!=ENTITYNUM_NONE,defender.braces);
    }
    defender.pressTime=level.time;defender.pressAmmo=ps->ammo[weaponData[defender.weapon].ammoIndex];defender.pressWeaponTime=ps->weaponTime;
    defender.pressDistance=dist;defender.pressLead=Distance(sol.point,seen->origin);
    defender.pressSync=!!(sol.flags&BOT2_AIM_SYNC);defender.pressGrounded=seen->grounded;defender.pressAir=air;defender.pressMode=mode;
    defender.pressCost=ps->ammo[weaponData[defender.weapon].ammoIndex]<0?0:cost;defender.pressChance=sol.chance;
    defender.pressTof=sol.tof;defender.pressSpeed=sqrtf(seen->velocity[0]*seen->velocity[0]+seen->velocity[1]*seen->velocity[1]);
    defender.pressVz=seen->velocity[2];defender.pressAngular=angular;defender.pressLandMs=LandMs(runner,seen);
    defender.pressCarrying=!!runner->client->ps.powerups[self->client->sess.sessionTeam==TEAM_RED?PW_REDFLAG:PW_BLUEFLAG];
}

// The press of the last frame fired when the ammo fell since, or (a shot
// that spends none, the pistol) its refire time started: a FIRE line. A dry
// press also starts the refire time, so a shot with a cost needs the ammo.
static void ShotConfirm(gentity_t *self) {
    playerState_t *ps=&self->client->ps;
    if(!defender.weapon || !defender.pressTime)return;
    if(defender.pressCost>0?ps->ammo[weaponData[defender.weapon].ammoIndex]<defender.pressAmmo:ps->weaponTime>defender.pressWeaponTime) {
        defender.lastShot=defender.pressTime;defender.shots++;
        DefenderPrint("[DEFENDER] FIRE level=%d role=%s weapon=%d mode=%d distance=%.1f lead=%.1f tof_ms=%d sync=%d grounded=%d land_ms=%d speed=%.0f vz=%.0f angular=%.0f carrying=%d chasing=%d shots=%d chance=%.2f self_air=%d air=%d\n",
            defender.pressTime,roleNames[defender.role],defender.weapon,defender.pressMode,defender.pressDistance,defender.pressLead,(int)(defender.pressTof*1000),
            defender.pressSync,defender.pressGrounded,defender.pressLandMs,defender.pressSpeed,defender.pressVz,defender.pressAngular,
            defender.pressCarrying,defender.chasing,defender.shots,defender.pressChance,ps->groundEntityNum==ENTITYNUM_NONE,defender.pressAir);
    }
    defender.pressTime=0;
}

// The throw as issued: aimed at the runner, followed to its outcome.
// Bracing against its own burst, on the ground: before the knock it leans
// into the burst (full forward towards it) where the floor goes on that way,
// else it brakes against its velocity; once knocked away from the burst it
// runs against its velocity until the window ends. Ground acceleration undoes
// a 300 u/s knock in a few frames, where air control cannot. The command
// owns the move for those frames; the view is set later (SetView keeps the
// move's world direction). Airborne, the movement's knock recovery owns it.
static void Brace(gentity_t *self,usercmd_t *cmd) {
    playerState_t *ps=&self->client->ps;float dx,dy,d,vx=ps->velocity[0],vy=ps->velocity[1],v=sqrtf(vx*vx+vy*vy);
    if(!defender.braceUntil || level.time>=defender.braceUntil) {defender.braceUntil=0;return;}
    if(ps->groundEntityNum==ENTITYNUM_NONE)return;
    // Standing on a player: no brace; the movement's step-off owns the
    // move. On the enemy carrier's head the burst
    // is straight below, the lean has no direction (d<1) and stopped the move,
    // so the step-off never left: a 4v4 world froze for 247 s with chase D on
    // the carrier and the carrier refusing every hop under it
    // (records/2026-10-03-b3-dantooine.md).
    if(ps->groundEntityNum<MAX_CLIENTS)return;
    // bot_defenderKeepSequence: a committed sequence owns forwardmove/
    // rightmove/upmove this frame; braced or not, let it fly or run up.
    if(SequenceGuard(self->s.number))return;
    // bot_chaserChaseBrace 0 (default 1): a chaser after the flag carrier takes the knock and keeps running.
    if(defender.role==DROLE_CHASE && defender.chasing && !defender.pursuing && !CvarFloat("bot_chaserChaseBrace",1))return;
    dx=defender.braceTo[0]-ps->origin[0];dy=defender.braceTo[1]-ps->origin[1];d=sqrtf(dx*dx+dy*dy);
    if(v>DEFENDER_BRACE_PUSH && vx*dx+vy*dy<0) {
        if(!defender.braceKnocked)DefenderPrint("[DEFENDER] BRACE_KNOCK level=%d role=%s speed=%.0f\n",level.time,roleNames[defender.role],v);
        defender.braceKnocked=1;
    }
    if(defender.braceKnocked || d<1) {dx=-vx;dy=-vy;d=v;}
    else {
        // Leaning in only where the floor goes on (the burst can be over a lip).
        vec3_t start,end,mins={-8,-8,0},maxs={8,8,8};trace_t tr;
        VectorSet(start,ps->origin[0]+dx/d*DEFENDER_BRACE_FLOOR,ps->origin[1]+dy/d*DEFENDER_BRACE_FLOOR,ps->origin[2]);
        VectorSet(end,start[0],start[1],start[2]-64);
        trap->Trace(&tr,start,mins,maxs,end,self->s.number,MASK_PLAYERSOLID,qfalse,0,0);
        if(tr.startsolid || tr.fraction>=1) {dx=-vx;dy=-vy;d=v;}
    }
    // bot_defenderBraceSettle 1 (default 0): against its velocity only while a frame's push does not reverse it; below
    // that friction stops it. The push overshot, and the keys flipped every frame until the brace ran out.
    if(d<1 || (dx==-vx && dy==-vy && CvarFloat("bot_defenderBraceSettle",0)>0 && v<10*ps->speed*Bot2_GameStepMsec()*.001f)) {
        cmd->forwardmove=cmd->rightmove=0;cmd->upmove=0;defender.over="brace_stop";return;
    }
    cmd->angles[YAW]=ANGLE2SHORT(atan2f(dy,dx)*180/(float)M_PI)-ps->delta_angles[YAW];
    cmd->forwardmove=127;cmd->rightmove=0;cmd->upmove=0;defender.over=defender.braceKnocked?"brace_knock":"brace";
}

static void Throw(gentity_t *self,gentity_t *runner,const defenderSeen_t *seen,usercmd_t *cmd,int kind,const char *reason,
                  int react,int predictedMs,const vec3_t predictedEnd,int baseline,int escapes,int mode) {
    int replaced=cmd->generic_cmd;   // a Speed purchase this frame is dropped (THROW replaced=)
    defender.over=kind==FP_PULL?"pull":"push";
    AimAt(self,seen->origin,cmd,1);   // the throw faces the runner whatever it costs one frame
    cmd->buttons&=~(BUTTON_ATTACK|BUTTON_ALT_ATTACK);
    cmd->generic_cmd=kind==FP_PULL?GENCMD_FORCE_PULL:GENCMD_FORCE_THROW;
    defender.fireTime=level.time;defender.fireKind=kind;defender.fireRunner=runner->s.number;
    {
        playerState_t *rps=&runner->client->ps;vec3_t v;
        defender.fireCounter=CounterLevel(runner,kind==FP_PULL,rps->groundEntityNum!=ENTITYNUM_NONE);
        ThrowVelocity(self->client->ps.origin,rps->origin,rps->velocity[2],self->client->ps.fd.forcePowerLevel[kind],
            defender.fireCounter,kind==FP_PULL,v);
        defender.fireModelH=(float)sqrt(v[0]*v[0]+v[1]*v[1]);
    }
    defender.predictedMs=predictedMs;VectorCopy(predictedEnd,defender.predictedEnd);
    defender.fireCarrier=!strcmp(reason,"carrier");
    defender.hit=0;defender.outcomeDone=0;defender.landed=0;defender.airFrames=defender.airInputFrames=0;defender.throws++;
    DefenderPrint("[DEFENDER] THROW level=%d role=%s kind=%s reason=%s react_ms=%d seen_level=%d distance=%.1f runner=%.1f,%.1f,%.1f runner_v=%.1f,%.1f,%.1f predicted_ms=%d predicted_end=%.1f,%.1f,%.1f baseline=%d escapes=%d mode=%d carrying=%d chasing=%d force=%d since_shot=%d throws=%d replaced=%d self_air=%d self_speed=%.0f\n",
        level.time,roleNames[defender.role],kind==FP_PULL?"pull":"push",reason,react,seen->time,Distance(self->client->ps.origin,seen->origin),
        seen->origin[0],seen->origin[1],seen->origin[2],seen->velocity[0],seen->velocity[1],seen->velocity[2],
        predictedMs,predictedEnd[0],predictedEnd[1],predictedEnd[2],baseline,escapes,mode,
        !!runner->client->ps.powerups[self->client->sess.sessionTeam==TEAM_RED?PW_REDFLAG:PW_BLUEFLAG],defender.chasing,
        self->client->ps.fd.forcePower,level.time-defender.lastShot,defender.throws,replaced,
        self->client->ps.groundEntityNum==ENTITYNUM_NONE,
        sqrtf(self->client->ps.velocity[0]*self->client->ps.velocity[0]+self->client->ps.velocity[1]*self->client->ps.velocity[1]));
}

// The carrier pull: the runner carrying its flag between
// bot_defenderPullCarrier and bot_defenderPullMax away; receding faster than
// bot_defenderPullRate when that is set; with bot_defenderComboMs only right
// after a shot.
static int CarrierPull(gentity_t *self,gentity_t *runner,const defenderSeen_t *seen,usercmd_t *cmd,int react) {
    int minDist=trap->Cvar_VariableIntegerValue("bot_defenderPullCarrier"),combo=trap->Cvar_VariableIntegerValue("bot_defenderComboMs");
    float rate=(float)trap->Cvar_VariableIntegerValue("bot_defenderPullRate"),maxDist=(float)trap->Cvar_VariableIntegerValue("bot_defenderPullMax");
    float dist;vec3_t none={0,0,0};
    if(minDist<=0 || !runner->client->ps.powerups[self->client->sess.sessionTeam==TEAM_RED?PW_REDFLAG:PW_BLUEFLAG])return 0;
    if(runner->health<=0 || runner->client->ps.fallingToDeath || !CanThrow(self,FP_PULL))return 0;
    if(combo>0 && defender.weapon && level.time-defender.lastShot>combo)return 0;
    if(maxDist<=0 || maxDist>DEFENDER_PULL_RANGE)maxDist=maxDist<=0?700:DEFENDER_PULL_RANGE;
    dist=Distance(self->client->ps.origin,seen->origin);
    if(dist>=maxDist && defender.role==DROLE_CHASE && dist<min(CvarFloat("bot_chaserPullMax",1000),DEFENDER_PULL_RANGE)) {
        // bot_chaserPullMax D: chase D also pulls a receding carrier out to D
        // (at most the pull's reach) to close on it (using pull to catch up and shoot).
        const defenderSeen_t *prev=Perceived(react+250);
        if(!prev || !prev->visible || seen->time<=prev->time ||
           Distance(self->client->ps.origin,prev->origin)>=dist)return 0;
    } else if(dist<minDist || dist>=maxDist)return 0;
    if(rate>0) {
        const defenderSeen_t *prev=Perceived(react+250);float before,dt;
        if(!prev || !prev->visible || seen->time<=prev->time)return 0;
        before=Distance(self->client->ps.origin,prev->origin);dt=(seen->time-prev->time)/1000.0f;
        if((dist-before)/dt<rate)return 0;
    }
    // Not at one that is behind something by now: a third of the pulls missed, 20 Force each, and none was left for Speed.
    if(!seen->visible)return 0;
    {
        vec3_t eye,at;trace_t tr;
        VectorCopy(self->client->ps.origin,eye);eye[2]+=self->client->ps.viewheight;
        VectorMA(seen->origin,(level.time-seen->time)*.001f,seen->velocity,at);if(seen->grounded)at[2]=seen->origin[2];
        trap->Trace(&tr,eye,NULL,NULL,at,self->s.number,MASK_SOLID,qfalse,0,0);
        if(tr.fraction<1 && Distance(tr.endpos,at)>32)return 0;
    }
    defender.carrierPulls++;
    Throw(self,runner,seen,cmd,FP_PULL,"carrier",react,0,none,-1,-1,(int)CvarFloat("bot_defender",2));
    return 1;
}

// Chase D's intercept: the carrier's graph route from where it was last seen
// to its own stand, and the first cell on it the chaser reaches first.
// Returns 0 when none (then it tails).
// elapsedS: seconds since the carrier was at `carrier` (bot_chaserInterceptAge,
// default 1). It has moved on along its route since; a point it
// would already have passed is no intercept, and with none left chase D runs for
// the enemy stand, where an unseen carrier waits for its own flag. Without it a
// chase D held for 171 s at an intercept on a route the carrier had finished
// (records/2026-10-03-hud-knowledge.md).
#define DEFENDER_INTERCEPT_LATE_MS 500
// bot_chaserInterceptPush 1 (default 0): a chaser at its intercept early goes on toward the carrier. The point is worked out
// again every 500 ms, but was kept until the new one was 256 u off, so it stood there up to 2.9 s; within
// DEFENDER_PUSH_NEAR of it every new point counts, and is measured without the spare time a long run needs.
#define DEFENDER_PUSH_NEAR 400.0f
#define DEFENDER_PUSH_RETARGET 48.0f
#define DEFENDER_LEAD 960.0f       // how far past the intercept the chaser runs on
#define DEFENDER_LEAD_NEAR 256.0f
#define DEFENDER_LEAD_MIN 384.0f    // no less: the route ends there (the enemy stand)
#define DEFENDER_LEAD_MS 600       // the carrier due this soon; also how long past it the run goes on
// The carrier's route jumps to the point: there is none in the middle of a jump, so the landing is the first one and the
// chaser stood on it. It goes on along its own way toward the carrier instead: half of it, DEFENDER_PUSH_STEP at most and
// no further than the first jump; not when that way is a detour.
#define DEFENDER_PUSH_STEP 384.0f
static int PushGoal(gentity_t *self,int carrierCell,vec3_t out) {
    static int cells[GRAPH_MAX_PATH],edges[GRAPH_MAX_PATH];
    const float *o=self->client->ps.origin;int mine=Move_RootCell(o),n,i,ms,have=0;float total=0,along=0;vec3_t a,b;const graphCell_t *c;
    if(mine<0 || mine==carrierCell)return 0;
    n=Graph_PathTable(mine,carrierCell,cells,edges,GRAPH_MAX_PATH,&ms);
    VectorCopy(o,a);
    for(i=0;i<n;i++) {c=Graph_Cell(cells[i]);VectorSet(b,c->ix*GRAPH_GRID,c->iy*GRAPH_GRID,c->z);total+=Distance(a,b);VectorCopy(b,a);}
    if(n<=0 || total>Distance(o,a)*1.5f+128)return 0;
    VectorCopy(o,a);
    for(i=0;i<n && edges[i]<0;i++) {
        c=Graph_Cell(cells[i]);VectorSet(b,c->ix*GRAPH_GRID,c->iy*GRAPH_GRID,c->z);along+=Distance(a,b);VectorCopy(b,a);
        if(along>min(total*.5f,DEFENDER_PUSH_STEP))break;
        if(along>=DEFENDER_PUSH_RETARGET*2) {VectorCopy(b,out);have=1;}
    }
    return have;
}
// The chaser's cell, in the air the one below it, else the last it had. In the air Move_RootCell has none, so every point
// passed the route check there and was refused again on landing: the goal went back and forth every hop.
static int RootBelow(gentity_t *self) {
    static int last[MAX_CLIENTS],lastTime[MAX_CLIENTS];
    int n=self->s.number,cell=Move_RootCell(self->client->ps.origin);
    if(cell<0) {
        vec3_t down;trace_t tr;
        VectorCopy(self->client->ps.origin,down);down[2]-=160;
        trap->Trace(&tr,self->client->ps.origin,self->r.mins,self->r.maxs,down,n,MASK_PLAYERSOLID,qfalse,0,0);
        if(tr.fraction<1 && !tr.startsolid)cell=Move_RootCell(tr.endpos);
    }
    if(cell>=0) {last[n]=cell;lastTime[n]=level.time;}
    else if(lastTime[n] && level.time>=lastTime[n] && level.time-lastTime[n]<2000)cell=last[n];
    return cell;
}
// bot_chaserInterceptKeep 1 (default 0): the chaser keeps the spot it is running to while that spot still works. Every 500 ms it took
// the first point of the carrier's cheapest way home: a carrier dodging about the stand changes that way back and forth, and the
// chaser turned round each time; while the carrier was in the air it had no cell and so no way home, and the chaser left for the
// enemy stand (records/2026-12-24-keep-the-intercept.md). The spot is kept while the carrier's way home through it costs at most
// KEEP_DETOUR_MS more than the cheapest, the carrier is not past it and the chaser is there first. A point nearer to the carrier replaces it.
#define KEEP_DETOUR_MS 2000
static int CarrierCell(const vec3_t carrier) {
    int from=Graph_Nearest(carrier,96,96);
    if(from<0 && CvarFloat("bot_chaserInterceptKeep",0)>0) {   // in the air: the floor under it
        vec3_t down;trace_t tr;
        VectorCopy(carrier,down);down[2]-=1024;
        trap->Trace(&tr,carrier,NULL,NULL,down,ENTITYNUM_NONE,MASK_PLAYERSOLID&~CONTENTS_BODY,qfalse,0,0);
        if(tr.fraction<1 && !tr.startsolid)from=Graph_Nearest(tr.endpos,96,96);
    }
    return from;
}
static float RouteSeconds(gentity_t *self,int to);
static int KeepIntercept(gentity_t *self,const vec3_t carrier,float carrierSpeed,float elapsedS,float *tCarrier,float *tMe,vec3_t lead) {
    static int cells[GRAPH_MAX_PATH],edges[GRAPH_MAX_PATH];
    int from,spot,to,n,i,best,first,rest;float along=0,them,me;vec3_t prev,p;
    if(CvarFloat("bot_chaserInterceptKeep",0)<=0 || !defender.intercepting)return 0;
    from=CarrierCell(carrier);spot=Graph_Nearest(defender.chaseGoal,64,64);to=Graph_Nearest(defender.enemyStand,128,128);
    if(from<0 || spot<0 || to<0 || from==spot || Graph_PathTable(from,to,cells,edges,GRAPH_MAX_PATH,&best)<=0)return 0;
    if((n=Graph_PathTable(from,spot,cells,edges,GRAPH_MAX_PATH,&first))<=0)return 0;
    VectorCopy(carrier,prev);
    for(i=0;i<n;i++) {
        const graphCell_t *c=Graph_Cell(cells[i]);
        VectorSet(p,c->ix*GRAPH_GRID,c->iy*GRAPH_GRID,c->z);along+=Distance(prev,p);VectorCopy(p,prev);
    }
    them=along/max(carrierSpeed,500.0f)-elapsedS;me=RouteSeconds(self,spot);
    if(them<0 || me<0 || me>them+DEFENDER_INTERCEPT_LATE_MS*.001f)return 0;
    if((n=Graph_PathTable(spot,to,cells,edges,GRAPH_MAX_PATH,&rest))<=0 || first+rest>best+KEEP_DETOUR_MS)return 0;
    VectorCopy(defender.chaseGoal,lead);VectorCopy(lead,prev);along=0;
    for(i=0;i<n && along<DEFENDER_LEAD;i++) {
        const graphCell_t *c=Graph_Cell(cells[i]);
        VectorSet(p,c->ix*GRAPH_GRID,c->iy*GRAPH_GRID,c->z);along+=Distance(prev,p);VectorCopy(p,prev);VectorCopy(p,lead);
    }
    *tCarrier=them;*tMe=me;
    return 1;
}
// Whether the carrier runs at the spot. When it is due is reckoned at 500 u/s at least, also for one dodging about: the chaser
// set off ahead of it (bot_chaserInterceptLead) and turned back when it did not come. With bot_chaserInterceptKeep; one out of sight counts as coming.
// A carrier that goes another way than by the intercept: due there ever later, and further from it than when the wait began. The chaser
// went to and fro on Kejim's ramp for 3 s while the carrier dropped to the lower route (2026-12-27, clip cloud_26): the spot
// was kept, as the way by it was not much longer. That spot is none for GONE_MS then.
#define GONE_LATE_MS 900
#define GONE_AWAY 120.0f
#define GONE_MS 3000
static struct {int on,due,until;float dist;vec3_t spot,gone;} going[DEFENDER_MAX];
static int CarrierGone(const vec3_t spot,const vec3_t carrier,int themMs) {
    int k=(int)(defenderCur-defenders),due=level.time+themMs;float d=Distance(spot,carrier);
    if(going[k].until>level.time+GONE_MS)going[k].until=0;   // another map
    if(level.time<going[k].until && Distance(spot,going[k].gone)<512)return 1;
    if(!defender.intercepting || !going[k].on || Distance(spot,going[k].spot)>=384) {going[k].on=1;going[k].due=due;going[k].dist=d;VectorCopy(spot,going[k].spot);return 0;}
    going[k].due=min(going[k].due,due);going[k].dist=min(going[k].dist,d);
    if(due-going[k].due<GONE_LATE_MS || d-going[k].dist<GONE_AWAY)return 0;
    going[k].until=level.time+GONE_MS;going[k].on=0;VectorCopy(spot,going[k].gone);
    DefenderPrint("[DEFENDER] INTERCEPT_GONE level=%d spot=%.0f,%.0f,%.0f late_ms=%d carrier=%.0f,%.0f,%.0f\n",level.time,spot[0],spot[1],spot[2],
        due-going[k].due,carrier[0],carrier[1],carrier[2]);
    return 1;
}
static int CarrierComes(const defenderSeen_t *seen) {
    float dx,dy,d;
    if(CvarFloat("bot_chaserInterceptKeep",0)<=0 || !seen || !seen->visible)return 1;
    dx=defender.chaseGoal[0]-seen->origin[0];dy=defender.chaseGoal[1]-seen->origin[1];d=sqrtf(dx*dx+dy*dy);
    return d<1 || (dx*seen->velocity[0]+dy*seen->velocity[1])/d>=200;
}
static int InterceptGoal(gentity_t *self,const vec3_t carrier,float carrierSpeed,float elapsedS,vec3_t out,float *tCarrier,float *tMe,vec3_t lead) {
    int found=0,checks=0,mine=-1,nextCheck=0,byRoute=CvarFloat("bot_chaserInterceptPath",0)>0,push=CvarFloat("bot_chaserInterceptPush",0)>0;float foundAlong=0;
    static int cells[GRAPH_MAX_PATH],edges[GRAPH_MAX_PATH];
    int from=CarrierCell(carrier),to=Graph_Nearest(defender.enemyStand,128,128),n,i,cost;
    float along=0,vc=max(carrierSpeed,500.0f),vd=CvarFloat("bot_chaserSpeed",450);vec3_t prev,p;
    if(from<0 || to<0)return 0;
    n=Graph_PathTable(from,to,cells,edges,GRAPH_MAX_PATH,&cost);
    VectorCopy(carrier,prev);
    for(i=0;i<n;i++) {
        const graphCell_t *c=Graph_Cell(cells[i]);float me,them;
        VectorSet(p,c->ix*GRAPH_GRID,c->iy*GRAPH_GRID,c->z);
        along+=Distance(prev,p);VectorCopy(p,prev);
        if(found) {   // the route's cell DEFENDER_LEAD past the intercept, or its last
            VectorCopy(p,lead);
            if(along-foundAlong>=DEFENDER_LEAD)return 1;
            continue;
        }
        me=Distance(self->client->ps.origin,p);
        me=push && me<DEFENDER_PUSH_NEAR?me/vd+.1f:me*1.3f/vd+.3f;them=along/vc-elapsedS;
        if(them<0)continue;   // already passed
        if(me>DEFENDER_INTERCEPT_MAX_S)continue;   // a point it cannot reach soon is no intercept
        // bot_chaserInterceptPath 1 (default 0): in time by its own route too, not only by the straight line. From Kejim's
        // upper floor the point 440 u straight below was 12 s away, and it stood over it (records/2026-12-22-lune-stuck.md).
        if(me<=them && byRoute) {
            static int myCells[GRAPH_MAX_PATH],myEdges[GRAPH_MAX_PATH];int ms=0;
            if(i<nextCheck)continue;
            if(!checks)mine=RootBelow(self);
            if(++checks>3)return 0;
            if(mine>=0 && mine!=cells[i]) {
                // By the route's length at the chaser's speed. The graph's own cost is a walk's, about half that speed: it
                // refused every point toward the carrier, and the chaser waited where it stood.
                int k,count=Graph_PathTable(mine,cells[i],myCells,myEdges,GRAPH_MAX_PATH,&ms);float far=0;vec3_t a,b;
                VectorCopy(self->client->ps.origin,a);
                for(k=0;k<count;k++) {
                    const graphCell_t *q=Graph_Cell(myCells[k]);
                    VectorSet(b,q->ix*GRAPH_GRID,q->iy*GRAPH_GRID,q->z);far+=Distance(a,b);VectorCopy(b,a);
                }
                if(count<=0 || far/vd>them+DEFENDER_INTERCEPT_LATE_MS*.001f) {nextCheck=i+12;continue;}   // the next one asked 384 u on
            }
        }
        if(me<=them) {
            VectorCopy(p,out);VectorCopy(p,lead);
            if(push && edges[i]>=0 && elapsedS<1 && Distance(self->client->ps.origin,p)<DEFENDER_PUSH_NEAR)PushGoal(self,from,out);
            *tCarrier=them;*tMe=me;found=1;foundAlong=along;}
    }
    return found;
}

// bot_chaserTail 1 (default 0; 2026-12-23). A chaser with no
// intercept left ran for the enemy stand by its own fastest route: 480 u behind a carrier on the lower route it turned back
// to the upper one. It now goes along the carrier's route: to the point TAIL_AHEAD past where the carrier should be, for
// TAIL_KNOWN_MS after the last sighting, while its own way there is no longer than TAIL_REACH_S; else the stand, as before.
// And the close after a pull (CloseGoal) needs a way there within TAIL_CLOSE_S (records/2026-12-23-chaser-tail.md).
#define TAIL_AHEAD 800.0f
#define TAIL_KNOWN_MS 4000
#define TAIL_REACH_S 4.0f
#define TAIL_KEEP_S 5.5f      // once along it
#define TAIL_CLOSE_S 3.0f
#define TAIL_PACE_NEAR 1500.0f
#define TAIL_PACE_RADIUS 512.0f
#define TAIL_STEP 384.0f     // the goal moves on by this much or more
static const float *Known(gentity_t *self,const defenderSeen_t *seen);
static float RouteSeconds(gentity_t *self,int to) {
    static int cells[GRAPH_MAX_PATH],edges[GRAPH_MAX_PATH];
    int mine=RootBelow(self),n,i,ms;float far=0;vec3_t a,b;
    if(mine<0 || to<0)return -1;
    if(mine==to)return 0;
    n=Graph_PathTable(mine,to,cells,edges,GRAPH_MAX_PATH,&ms);
    if(n<=0)return -1;
    VectorCopy(self->client->ps.origin,a);
    for(i=0;i<n;i++) {
        const graphCell_t *c=Graph_Cell(cells[i]);
        VectorSet(b,c->ix*GRAPH_GRID,c->iy*GRAPH_GRID,c->z);far+=Distance(a,b);VectorCopy(b,a);
    }
    return far/CvarFloat("bot_chaserSpeed",450);
}
// bot_keepMoving (2026-12-23: keep the chaser moving while it guards the stand). The goal before a
// grab is the own stand itself, and a chaser that reached it stood there, about half its time there, also with an enemy in
// sight. Within STAND_NEAR of it the goal is now one spot after another around it: across the line to the enemy rather than
// away from it, a straight walk on the stand's own floor, and
// clear of the trip mines, whose beam any player sets off (records/2026-12-23-stand-move.md).
#define STAND_NEAR 288.0f
#define STAND_REACHED 72.0f
#define STAND_LEG_MS 1500
#define STAND_LEG_MIN 160.0f
#define STAND_LEG_SHORT 72.0f
#define STAND_NONE_MS 200     // no spot: looked for again this much later
#define STAND_MINE 72.0f
#define MINE_BLAST BOT2_MINE_BLAST
#define MINE_CALL_MS 20000
#define STAND_MINED_NEAR 440.0f   // with a teammate's mines there: from this far, and that far round it
#define STAND_MINED_OUT 400.0f
#define STAND_MINED_IN 330.0f
#define STAND_CLOSE 160.0f    // no spot this near the enemy
// 2026-12-27: the base defender says in team chat that it mines the flag stand, and its teammates know the mines are there and
// keep clear of them. A mine spares its own side, but the enemy who sets it off throws whoever stands by: 83 teammates in forty minutes,
// half of them chasers waiting on the stand. How far `p` is from the nearest live proximity mine of `self`'s side; its own not counted.
float Bot2_TeamMineNear(const gentity_t *self,const vec3_t p) {
    float near=1e9f;int i;
    for(i=MAX_CLIENTS;i<level.num_entities;i++) {
        const gentity_t *e=&g_entities[i];
        if(!e->inuse || !e->classname || strcmp(e->classname,"laserTrap") || e->count || !e->parent || !e->parent->client || e->parent==self ||
           e->parent->client->sess.sessionTeam!=self->client->sess.sessionTeam)continue;
        near=min(near,Distance(e->r.currentOrigin,p));
    }
    return near;
}
#define MINE_TRIGGER 128.0f      // proxMineThink: splashRadius/2
#define MINE_TRIGGER_MARGIN 24.0f
// The enemy's mines a bot knows of: each one it has seen, or was near enough to hear being put down (2026-12-28). trTime is when the mine
// stuck, so a new one in the same slot is not known.
#define FOE_MINES_NEAR 1400.0f
#define FOE_MINES_HEAR 900.0f
static struct {int time;unsigned int by;} mineKnown[MAX_GENTITIES];
static void MineLook(int clientNum) {
    static int looked[MAX_CLIENTS];const gentity_t *self=&g_entities[clientNum];vec3_t eye;int i;
    if(level.time>=looked[clientNum] && level.time-looked[clientNum]<200)return;
    looked[clientNum]=level.time;
    VectorCopy(self->client->ps.origin,eye);eye[2]+=self->client->ps.viewheight;
    for(i=MAX_CLIENTS;i<level.num_entities;i++) {
        const gentity_t *e=&g_entities[i];float d;trace_t tr;
        if(!FoeMine(self,e))continue;
        if(mineKnown[i].time!=e->s.pos.trTime) {mineKnown[i].time=e->s.pos.trTime;mineKnown[i].by=0;}
        if((mineKnown[i].by&(1u<<clientNum)) || (d=Distance(e->r.currentOrigin,self->client->ps.origin))>FOE_MINES_NEAR)continue;
        if(d>FOE_MINES_HEAR || level.time-e->s.pos.trTime>600) {
            trap->Trace(&tr,eye,NULL,NULL,e->r.currentOrigin,clientNum,MASK_SOLID,qfalse,0,0);
            if(tr.fraction<.97f)continue;
        }
        mineKnown[i].by|=1u<<clientNum;
    }
}
static int MineOf(const gentity_t *self,const gentity_t *e,int foe) {   // a teammate's, or an enemy's it knows of
    if(foe)return FoeMine(self,e) && mineKnown[e->s.number].time==e->s.pos.trTime && (mineKnown[e->s.number].by&(1u<<self->s.number));
    return e->inuse && e->classname && !strcmp(e->classname,"laserTrap") && !e->count && e->parent && e->parent->client && e->parent!=self &&
        e->parent->client->sess.sessionTeam==self->client->sess.sessionTeam && e->s.pos.trType==TR_STATIONARY;
}
// The box in which the nearest such mine, and those laid with it, go off. (It took the first one's place: with mines on the stand and on
// a ramp a bot kept clear of one place only, the wrong one as often as not.)
static int MineBox(const gentity_t *self,int foe,vec3_t mins,vec3_t maxs) {
    int i,j,n=0,nearest=-1;float best=1e9f;
    for(i=MAX_CLIENTS;i<level.num_entities;i++)if(MineOf(self,&g_entities[i],foe)) {
        float d=Distance(g_entities[i].r.currentOrigin,self->client->ps.origin);
        if(d<best) {best=d;nearest=i;}
    }
    if(nearest<0)return 0;
    VectorCopy(g_entities[nearest].r.currentOrigin,mins);VectorCopy(mins,maxs);
    for(i=MAX_CLIENTS;i<level.num_entities;i++) {
        const float *p=g_entities[i].r.currentOrigin;
        if(!MineOf(self,&g_entities[i],foe) || p[0]<mins[0]-256 || p[0]>maxs[0]+256 || p[1]<mins[1]-256 || p[1]>maxs[1]+256 || fabsf(p[2]-mins[2])>128)continue;
        n++;for(j=0;j<3;j++) {mins[j]=min(mins[j],p[j]);maxs[j]=max(maxs[j],p[j]);}
    }
    for(j=0;j<3;j++) {mins[j]-=MINE_TRIGGER+(j<2?MINE_TRIGGER_MARGIN:0);maxs[j]+=MINE_TRIGGER+(j<2?MINE_TRIGGER_MARGIN:0);}
    return n;
}
int Bot2_TeamMineBox(int clientNum,vec3_t mins,vec3_t maxs) {
    const gentity_t *self=&g_entities[clientNum];
    if(!g_friendlyFire.integer || !self->client || (self->client->sess.sessionTeam!=TEAM_RED && self->client->sess.sessionTeam!=TEAM_BLUE))return 0;
    return MineBox(self,0,mins,maxs);
}
// bot_chaserFoeMines 1 (default 1): 8 matches in which carriers waited outside their own mines for an enemy to run into them cost the chasers
// 3,019 health and 13 deaths, twice as much as the 8 before; the carrier was 200 units or more from the stand in all but 6 of 57.
// bot_foeMines 1 (default 1): the others too, and the way to a flag that lies in the mines stays open (ForbidMines).
int Bot2_FoeMineBox(int clientNum,vec3_t mins,vec3_t maxs) {
    const gentity_t *self=&g_entities[clientNum],*own;int i,n,slot=DefenderSlot(clientNum),chase;
    if(!self->client || self->health<=0 || (self->client->sess.sessionTeam!=TEAM_RED && self->client->sess.sessionTeam!=TEAM_BLUE))return 0;
    chase=slot>=0 && defenders[slot].armed && defenders[slot].client==clientNum && defenders[slot].role==DROLE_CHASE;
    if(!CvarFloat(chase?"bot_chaserFoeMines":"bot_foeMines",1))return 0;
    MineLook(clientNum);
    own=Bot2_BaseFlag(self->client->sess.sessionTeam);
    if(chase && (!own || !(own->s.eFlags&EF_NODRAW)))return 0;   // home: nobody to go after there
    if(!(n=MineBox(self,1,mins,maxs)))return 0;
    // Its own flag in there, lying or carried: that is worth it.
    for(i=0;i<level.num_entities;i++) {
        const gentity_t *e=&g_entities[i];const float *p;
        if(!e->inuse)continue;
        if(i<MAX_CLIENTS) {
            if(!e->client || e->health<=0 || !e->client->ps.powerups[self->client->sess.sessionTeam==TEAM_RED?PW_REDFLAG:PW_BLUEFLAG])continue;
            p=e->client->ps.origin;
        } else {
            if(!(e->flags&FL_DROPPED_ITEM) || !e->item || e->item->giType!=IT_TEAM || e->item->giTag!=(self->client->sess.sessionTeam==TEAM_RED?PW_REDFLAG:PW_BLUEFLAG))continue;
            p=e->r.currentOrigin;
        }
        if(p[0]>=mins[0] && p[0]<=maxs[0] && p[1]>=mins[1] && p[1]<=maxs[1] && p[2]>=mins[2] && p[2]<=maxs[2])return 0;
    }
    return n;
}
// The nearer of the two, for the routes (bot2_move.c ForbidMines).
int Bot2_MineBox(int clientNum,vec3_t mins,vec3_t maxs) {
    vec3_t lo,hi,a,b;const float *o=g_entities[clientNum].client->ps.origin;int foe=Bot2_FoeMineBox(clientNum,mins,maxs),team=Bot2_TeamMineBox(clientNum,lo,hi);
    if(!team)return foe;
    if(foe) {
        VectorAdd(mins,maxs,a);VectorScale(a,.5f,a);VectorAdd(lo,hi,b);VectorScale(b,.5f,b);
        if(Distance(a,o)<=Distance(b,o))return foe;
    }
    VectorCopy(lo,mins);VectorCopy(hi,maxs);return team;
}
static void MineCall(int clientNum,int exit) {
    static int said[MAX_CLIENTS],place[MAX_CLIENTS];
    if(place[clientNum]!=exit)said[clientNum]=0;
    place[clientNum]=exit;
    if(said[clientNum] && level.time>=said[clientNum] && level.time-said[clientNum]<MINE_CALL_MS)return;
    said[clientNum]=level.time;
    trap->EA_SayTeam(clientNum,exit?"Placing mines on the ramp":"Placing mines on the flag stand");
}
static int StandClear(gentity_t *self,const vec3_t to) {
    const float *o=self->client->ps.origin;vec3_t end,lo;trace_t tr;int i;
    VectorCopy(to,end);end[2]=max(end[2],o[2]);
    VectorCopy(self->r.mins,lo);lo[2]+=STEPSIZE;
    trap->Trace(&tr,o,lo,self->r.maxs,end,self->s.number,MASK_PLAYERSOLID&~CONTENTS_BODY,qfalse,0,0);
    if(tr.startsolid || tr.fraction<1)return 0;
    for(i=1;i<8;i++) {   // floor all the way
        vec3_t a,b;
        VectorSet(a,o[0]+(to[0]-o[0])*i/8,o[1]+(to[1]-o[1])*i/8,end[2]);VectorCopy(a,b);b[2]=min(o[2],to[2])-64;
        trap->Trace(&tr,a,NULL,NULL,b,self->s.number,MASK_PLAYERSOLID&~CONTENTS_BODY,qfalse,0,0);
        if(tr.fraction>=1)return 0;
    }
    for(i=MAX_CLIENTS;i<level.num_entities;i++) {
        gentity_t *e=&g_entities[i];float dx,dy,len,k,x,y;
        if(!e->inuse || !e->classname || strcmp(e->classname,"laserTrap") || fabsf(e->r.currentOrigin[2]-o[2])>160)continue;
        dx=to[0]-o[0];dy=to[1]-o[1];len=dx*dx+dy*dy;
        k=len>0?((e->r.currentOrigin[0]-o[0])*dx+(e->r.currentOrigin[1]-o[1])*dy)/len:0;k=max(0,min(1,k));
        x=o[0]+dx*k-e->r.currentOrigin[0];y=o[1]+dy*k-e->r.currentOrigin[1];
        dx=o[0]-e->r.currentOrigin[0];dy=o[1]-e->r.currentOrigin[1];
        if(x*x+y*y<STAND_MINE*STAND_MINE && x*x+y*y<.8f*(dx*dx+dy*dy))return 0;   // walking away from one it stands beside is fine
    }
    return 1;
}
// The one way to stay on the move in one place: a spot `odd` or `even` units around `around`, a clear straight walk of `leg` or more,
// across the line to `enemy` and not within `near` of it (`back` 1: nor away from it), and between lo and hi of `centre`.
typedef struct {const float *around,*enemy,*centre;float odd,even,leg,near,lo,hi;int back,mined;} side_t;
static int SideSpot(gentity_t *self,const side_t *q,vec3_t out) {
    const playerState_t *ps=&self->client->ps;const float *o=ps->origin;int i,have=0;float best=0;
    for(i=0;i<16;i++) {
        float yaw=(i+Q_flrand(0.0f,1.0f))*(float)M_PI/8,radius=i&1?q->odd:q->even,len,score,dir[2];vec3_t p;int cell;
        VectorSet(p,q->around[0]+cosf(yaw)*radius,q->around[1]+sinf(yaw)*radius,q->around[2]);
        if((cell=Graph_Nearest(p,48,40))<0)continue;
        {const graphCell_t *c=Graph_Cell(cell);VectorSet(p,c->ix*GRAPH_GRID,c->iy*GRAPH_GRID,c->z);}
        dir[0]=p[0]-o[0];dir[1]=p[1]-o[1];len=sqrtf(dir[0]*dir[0]+dir[1]*dir[1]);
        if(len<q->leg)continue;
        dir[0]/=len;dir[1]/=len;
        score=.4f*Q_flrand(0.0f,1.0f)+.3f*(dir[0]*ps->velocity[0]+dir[1]*ps->velocity[1])/425;
        if(q->enemy) {
            float ex=q->enemy[0]-o[0],ey=q->enemy[1]-o[1],el=sqrtf(ex*ex+ey*ey),along;
            if(el>1) {along=(dir[0]*ex+dir[1]*ey)/el;score+=q->back && along<-.3f?-1:1-fabsf(along);}
            if(Distance(p,q->enemy)<q->near)score-=1;
        }
        if(q->centre && (Distance(p,q->centre)>q->hi || Distance(p,q->centre)<q->lo))score-=1;
        if(q->mined) {   // out of a teammate's mines, and not by way of them
            vec3_t mid;
            if(Bot2_TeamMineNear(self,p)<MINE_BLAST)score-=2;
            VectorSet(mid,(o[0]+p[0])/2,(o[1]+p[1])/2,(o[2]+p[2])/2);
            if(Bot2_TeamMineNear(self,mid)<min(MINE_BLAST*.8f,Bot2_TeamMineNear(self,o)))score-=1;
        }
        if(have && score<=best)continue;
        if(!StandClear(self,p))continue;
        have=1;best=score;VectorCopy(p,out);
    }
    return have;
}
// Where to wait at a place: every job that has to stay somewhere (either stand, a post, a retreat, an item that is due) asks this.
static int StandGoal(gentity_t *self,const vec3_t center,const float *enemy,vec3_t out) {
    const float *o=self->client->ps.origin;vec3_t spot;side_t q={center,enemy,NULL,224,128,STAND_LEG_MIN,STAND_CLOSE,0,0,1};
    if(defender.role!=DROLE_BASE && Bot2_TeamMineNear(self,center)<MINE_BLAST) {q.odd=STAND_MINED_OUT;q.even=STAND_MINED_IN;q.mined=1;}
    if(!Bot2_KeepMoving() || Distance(o,center)>(q.mined?STAND_MINED_NEAR:STAND_NEAR) || fabsf(o[2]-center[2])>64) {defender.standUntil=0;return 0;}
    if(self->client->ps.groundEntityNum==ENTITYNUM_NONE) {
        if(!defender.standUntil)return 0;
        VectorCopy(defender.standSpot,out);return 1;
    }
    if(defender.standUntil && level.time<defender.standUntil) {
        float dx=defender.standSpot[0]-o[0],dy=defender.standSpot[1]-o[1];
        if(dx*dx+dy*dy>defender.standReach*defender.standReach) {VectorCopy(defender.standSpot,out);return 1;}
    }
    if(defender.standNone && level.time>=defender.standNone && level.time-defender.standNone<STAND_NONE_MS)return 0;
    defender.standReach=STAND_REACHED;defender.standNone=0;
    if(!SideSpot(self,&q,spot)) {   // a tight place, as between the mines at the stand: shorter steps
        q.odd=160;q.even=96;q.leg=STAND_LEG_SHORT;defender.standReach=STAND_LEG_SHORT/3;
        if(!SideSpot(self,&q,spot)) {defender.standUntil=0;defender.standNone=level.time;return 0;}
    }
    VectorCopy(spot,defender.standSpot);defender.standUntil=level.time+STAND_LEG_MS;VectorCopy(spot,out);
    DefenderPrint("[DEFENDER] STAND_MOVE level=%d to=%.0f,%.0f,%.0f distance=%.0f\n",level.time,spot[0],spot[1],spot[2],Distance(o,spot));
    return 1;
}

// On its way to a stand its teammate has mined: to the edge of the mines on its own side, not into the middle of them.
static int MinedGoal(gentity_t *self,const vec3_t center,vec3_t out) {
    static struct {int time;vec3_t center,spot;} edge[DEFENDER_MAX];
    int k=(int)(defenderCur-defenders),cell,i;float len;vec3_t dir,p;
    if(defender.role==DROLE_BASE || Bot2_TeamMineNear(self,center)>=MINE_BLAST)return 0;
    if(edge[k].time && level.time>=edge[k].time && level.time-edge[k].time<200 && Distance(edge[k].center,center)<1) {
        edge[k].time=level.time;VectorCopy(edge[k].spot,out);return 1;   // one spot for the whole way
    }
    VectorSubtract(self->client->ps.origin,center,dir);dir[2]=0;len=VectorNormalize(dir);
    if(len<STAND_MINED_IN)return 0;
    for(i=0;i<3;i++) {
        VectorMA(center,STAND_MINED_IN+i*40,dir,p);
        if((cell=Graph_Nearest(p,96,48))<0)continue;
        {const graphCell_t *c=Graph_Cell(cell);VectorSet(p,c->ix*GRAPH_GRID,c->iy*GRAPH_GRID,c->z);}
        if(Bot2_TeamMineNear(self,p)<MINE_BLAST*.9f || RouteSeconds(self,cell)<0)continue;
        edge[k].time=level.time;VectorCopy(center,edge[k].center);VectorCopy(p,edge[k].spot);VectorCopy(p,out);
        return 1;
    }
    return 0;
}
// bot_chaserMeet 1 (default 0; 2026-12-24; no running away from a carrier it is already in front of). An
// intercept moves on ahead of the carrier, and bot_chaserInterceptLead runs on along its way home so that a faster carrier does
// not leave a standing chaser behind. In front of a carrier it sees within MEET_NEAR, no faster than itself, neither is needed: it
// moves from side to side where it is, facing the carrier, and shoots. The same at its intercept, where it stood waiting for a
// carrier further off. Once the carrier is past it the chase goes on as before.
#define MEET_NEAR 600.0f
#define MEET_FAR 1200.0f      // at its intercept
#define MEET_FASTER 1.25f     // the carrier's speed over the chaser's own run: past this it runs on
#define MEET_CLOSE 200.0f     // no spot nearer the carrier than this
#define MEET_LEG_MS 1100
// bot_keepMoving: it moves like that at its intercept for as long as it waits, however far off the carrier is
// and seen or not. With the carrier fighting at the stand 1400 u away it stood still for 2.6 s (records/2026-12-24-golan-exit.md).
// Not once the carrier is due: the run on along its way home (bot_chaserInterceptLead) starts then.
#define WAIT_DUE_MS 900
#define MEET_SETTLE_MS 700
#define MEET_AWAY 150.0f
static int MeetGoal(gentity_t *self,gentity_t *runner,const defenderSeen_t *seen,vec3_t out) {
    playerState_t *ps=&self->client->ps;const float *o=ps->origin;int atGoal,wait,visible=seen && seen->visible;float dist,speed,run,edge=defender.meeting?JOB_EDGE:1;vec3_t to,spot,at;
    if(CvarFloat("bot_chaserMeet",0)<=0 || !defender.intercepting || defender.closing || runner->health<=0)return 0;
    VectorCopy(visible?seen->origin:defender.lastSeen,at);
    VectorSubtract(o,at,to);dist=VectorLength(to);
    atGoal=Distance(o,defender.chaseGoal)<(defender.meeting?256:96);
    wait=atGoal && Bot2_KeepMoving() && !defender.leadUntil && defender.leadPass-level.time>WAIT_DUE_MS &&
        (!visible || dist>MEET_FAR || fabsf(to[2])>400 || !(Armed(self) || LastShots(self)));
    // Begun, it is kept through a moment out of sight, and a little past the limits it starts at.
    if(!wait && defender.meeting && !visible && seen && level.time-defender.meetSeen<KNOWN_LAST_MS) {speed=0;goto keep;}
    if(visible)defender.meetSeen=level.time;
    // In its first MEET_SETTLE_MS only a carrier that is getting away ends it: one strafing in front of it is past and not past by turns.
    if(!wait && defender.meeting && visible && level.time-defender.meetSince<MEET_SETTLE_MS && dist<MEET_FAR &&
       to[0]*seen->velocity[0]+to[1]*seen->velocity[1]>-MEET_AWAY*dist) {speed=0;goto keep;}
    if(!wait) {
    if(!visible || !(Armed(self) || LastShots(self)))return 0;
    if(dist>(atGoal?MEET_FAR:MEET_NEAR)*edge || fabsf(to[2])>(atGoal?400:160))return 0;
    speed=sqrtf(seen->velocity[0]*seen->velocity[0]+seen->velocity[1]*seen->velocity[1]);
    run=g_speed.value*((ps->fd.forcePowersActive&(1<<FP_SPEED))?Graph_SpeedFactor():1.0f);
    if(speed>run*MEET_FASTER*edge)return 0;
    if(speed>60 && to[0]*seen->velocity[0]+to[1]*seen->velocity[1]<=0)return 0;   // it is past
    } else speed=0;
    if(!defender.meeting)defender.meetSince=level.time;
keep:
    if(ps->groundEntityNum==ENTITYNUM_NONE) {
        if(!defender.meeting)return 0;
        VectorCopy(defender.meetSpot,out);return 1;
    }
    if(defender.meeting && level.time<defender.meetUntil) {
        float dx=defender.meetSpot[0]-o[0],dy=defender.meetSpot[1]-o[1];
        if(dx*dx+dy*dy>STAND_REACHED*STAND_REACHED) {VectorCopy(defender.meetSpot,out);return 1;}
    }
    {
        side_t q={o,at,atGoal?defender.chaseGoal:NULL,240,170,120,MEET_CLOSE,0,256,0};
        if(!SideSpot(self,&q,spot))return 0;
    }
    if(!defender.meeting)DefenderPrint("[DEFENDER] MEET level=%d distance=%.0f carrier_speed=%.0f at_goal=%d\n",level.time,dist,speed,atGoal);
    VectorCopy(spot,defender.meetSpot);defender.meetUntil=level.time+MEET_LEG_MS;VectorCopy(spot,out);
    return 1;
}
#define TAIL_UP_MS 8000      // on its way up to the carrier's floor for this long
static int TailGoal(gentity_t *self,const defenderSeen_t *seen,vec3_t out) {
    static int cells[GRAPH_MAX_PATH],edges[GRAPH_MAX_PATH];
    int age=level.time-defender.knownTime,from,to,n,i,cost,cell=-1;float along=0,want,speed=500,own;vec3_t at,prev,p;
    if(!defender.knownTime || age<0 || age>TAIL_KNOWN_MS) {defender.tailing=0;return 0;}
    if(level.time<defender.tailNext && level.time>=defender.tailNext-500) {
        if(defender.tailing)VectorCopy(defender.tailTo,out);
        return defender.tailing;
    }
    defender.tailNext=level.time+500;
    VectorCopy(defender.lastSeen,at);
    from=Graph_Nearest(at,96,96);
    if(from<0) {   // seen in the air: the floor under it
        vec3_t down;trace_t tr;
        VectorCopy(at,down);down[2]-=1024;
        trap->Trace(&tr,at,NULL,NULL,down,ENTITYNUM_NONE,MASK_PLAYERSOLID&~CONTENTS_BODY,qfalse,0,0);
        if(tr.fraction<1 && !tr.startsolid)from=Graph_Nearest(tr.endpos,96,96);
    }
    to=Graph_Nearest(defender.enemyStand,128,128);
    if(from<0 || to<0) {if(defender.tailing)VectorCopy(defender.tailTo,out);return defender.tailing;}
    if(seen && defender.knownTime==seen->time)speed=max(speed,sqrtf(seen->velocity[0]*seen->velocity[0]+seen->velocity[1]*seen->velocity[1]));
    want=speed*age*.001f+TAIL_AHEAD;
    n=Graph_PathTable(from,to,cells,edges,GRAPH_MAX_PATH,&cost);
    VectorCopy(at,prev);
    for(i=0;i<n;i++) {
        const graphCell_t *c=Graph_Cell(cells[i]);
        VectorSet(p,c->ix*GRAPH_GRID,c->iy*GRAPH_GRID,c->z);
        along+=Distance(prev,p);VectorCopy(p,prev);cell=cells[i];
        if(along>=want && edges[i]<0)break;
    }
    own=cell>=0?RouteSeconds(self,cell):-1;
    if((own<0 || own>(defender.tailing?TAIL_KEEP_S:TAIL_REACH_S)) && Distance(self->client->ps.origin,at)<TAIL_PACE_NEAR) {
        // On the other floor from a carrier this near: level with it on the chaser's own floor, where it can shoot and
        // pull, instead of off to the enemy stand.
        VectorSet(p,p[0],p[1],self->client->ps.origin[2]);
        cell=Graph_Nearest(p,TAIL_PACE_RADIUS,96);own=RouteSeconds(self,cell);
        if(cell>=0) {const graphCell_t *c=Graph_Cell(cell);VectorSet(p,c->ix*GRAPH_GRID,c->iy*GRAPH_GRID,c->z);}
        // Under a carrier that stays up there out of sight it has nothing to do: it stood 25 s below ctf4's stand. Up to it then.
        {
            static int upUntil[MAX_CLIENTS];int c=self->s.number;
            if(level.time>upUntil[c] || upUntil[c]-level.time>TAIL_UP_MS)upUntil[c]=0;
            if(Bot2_KeepMoving() && cell>=0 && !(seen && seen->visible) && Distance(self->client->ps.origin,p)<96)upUntil[c]=level.time+TAIL_UP_MS;
            if(upUntil[c])own=-1;
        }
    }
    if(own<0 || own>(defender.tailing?TAIL_KEEP_S:TAIL_REACH_S)) {
        if(defender.tailing)DefenderPrint("[DEFENDER] TAIL level=%d end own_ms=%d age_ms=%d\n",level.time,(int)(own*1000),age);
        defender.tailing=0;return 0;
    }
    if(!defender.tailing || Distance(p,defender.tailTo)>=TAIL_STEP) {
        if(!defender.tailing)DefenderPrint("[DEFENDER] TAIL level=%d goal=%.0f,%.0f,%.0f own_ms=%d age_ms=%d distance=%.0f\n",level.time,p[0],p[1],p[2],
            (int)(own*1000),age,Distance(self->client->ps.origin,at));
        VectorCopy(p,defender.tailTo);
    }
    defender.tailing=1;VectorCopy(defender.tailTo,out);
    return 1;
}

// bot_chaserFollow 1 (default 0; 2026-12-24, the opening of clip lune_17): before the grab the chaser's goal is its own stand by
// its own fastest way. Behind a runner that has passed it that way was another one, by the lower ramp: out of the runner's
// sight for its last 2 s. When the runner will be at the stand first, the goal is now FOLLOW_AHEAD along the runner's way there.
#define FOLLOW_AHEAD 700.0f
#define FOLLOW_REACH_S 4.0f
static int FollowGoal(gentity_t *self,int target,const float *enemy,vec3_t out) {
    static int cells[GRAPH_MAX_PATH],edges[GRAPH_MAX_PATH];
    int from,to,n,i,cost,cell=-1;float along=0,own;vec3_t prev,p;
    if(CvarFloat("bot_chaserFollow",0)<=0 || !enemy || !PassedBy(self,target)) {defender.following=0;return 0;}
    if(level.time<defender.followNext && level.time>=defender.followNext-500) {
        if(defender.following)VectorCopy(defender.followTo,out);
        return defender.following;
    }
    defender.followNext=level.time+500;
    from=Graph_Nearest(enemy,96,96);to=Graph_Nearest(defender.stand,128,128);
    if(from<0) {   // in the air: the floor under it
        vec3_t down;trace_t tr;
        VectorCopy(enemy,down);down[2]-=256;
        trap->Trace(&tr,enemy,NULL,NULL,down,ENTITYNUM_NONE,MASK_PLAYERSOLID&~CONTENTS_BODY,qfalse,0,0);
        if(tr.fraction<1 && !tr.startsolid)from=Graph_Nearest(tr.endpos,96,96);
    }
    if(from<0 || to<0) {if(defender.following)VectorCopy(defender.followTo,out);return defender.following;}
    n=Graph_PathTable(from,to,cells,edges,GRAPH_MAX_PATH,&cost);
    VectorCopy(enemy,prev);
    for(i=0;i<n;i++) {
        const graphCell_t *c=Graph_Cell(cells[i]);
        VectorSet(p,c->ix*GRAPH_GRID,c->iy*GRAPH_GRID,c->z);
        along+=Distance(prev,p);VectorCopy(p,prev);
        if(cell<0 && along>=FOLLOW_AHEAD && edges[i]<0) {cell=cells[i];if(!defender.following || Distance(p,defender.followTo)>=TAIL_STEP)VectorCopy(p,defender.followTo);}
    }
    own=RouteSeconds(self,to);
    // The stand is that near for the runner, or the chaser is there first by its own way: the stand itself.
    if(cell<0 || (own>=0 && own*CvarFloat("bot_chaserSpeed",450)<along)) {defender.following=0;return 0;}
    own=RouteSeconds(self,Graph_Nearest(defender.followTo,96,96));
    if(own<0 || own>FOLLOW_REACH_S) {defender.following=0;return 0;}
    if(!defender.following)DefenderPrint("[DEFENDER] FOLLOW level=%d goal=%.0f,%.0f,%.0f own_ms=%d runner_way=%.0f distance=%.0f\n",level.time,
        defender.followTo[0],defender.followTo[1],defender.followTo[2],(int)(own*1000),along,Distance(self->client->ps.origin,enemy));
    defender.following=1;VectorCopy(defender.followTo,out);
    if(CvarFloat("bot_chaserFollow",0)>=2) {defender.following=0;defender.followNext=level.time+3000;return 0;}   // 2: only says when it would
    return 1;
}
// bot_chaserThiefNear R (default 0; 1200 used): with no intercept and no tail to be had, the chaser ran for the enemy stand, also
// with the carrier just gone from the stand beside it: 36 of 196 thefts it was near, and 1,000 u apart 2 s later with the carrier
// still 540 u from the stand. For THIEF_MS after a theft, within R of where the carrier was last known, the goal is that place, taken
// again every 500 ms: a carrier heard moves every frame, and a goal that did too left the chaser standing.
#define THIEF_MS 2500
static int ThiefGoal(gentity_t *self,vec3_t out) {
    float reach=CvarFloat("bot_chaserThiefNear",0),own;int cell;
    if(reach<=0 || !defender.theftTime || level.time-defender.theftTime>THIEF_MS)return 0;
    if(level.time>=defender.thiefNext || defender.thiefNext>level.time+500) {
        defender.thiefNext=level.time+500;defender.thiefHave=0;
        if(Distance(self->client->ps.origin,defender.lastSeen)<=reach && (cell=Graph_Nearest(defender.lastSeen,128,128))>=0 &&
           (own=RouteSeconds(self,cell))>=0 && own<=TAIL_REACH_S) {
            const graphCell_t *c=Graph_Cell(cell);
            VectorSet(defender.thiefTo,c->ix*GRAPH_GRID,c->iy*GRAPH_GRID,c->z);defender.thiefHave=1;
        }
    }
    if(!defender.thiefHave || Distance(self->client->ps.origin,defender.thiefTo)<96)return 0;
    VectorCopy(defender.thiefTo,out);
    return 1;
}

// Where the runner is known to be: as perceived (bot_defenderReactMs ago)
// when in sight, or when within bot_defenderHearRange (default 1,500) of the
// defender, heard (footsteps, jumps, Force Speed); NULL otherwise. For
// positioning only: the aim uses sight alone.
static const float *Known(gentity_t *self,const defenderSeen_t *seen) {
    if(!seen)return NULL;
    return seen->known?seen->origin:NULL;
}

// The enemy known (as Known: in sight or heard, bot_defenderReactMs ago) and due first at `at`, with what is known
// of it; the one of the last frame unless another is due clearly sooner. With nobody known, the target.
#define THREAT_KEEP .5f          // half: an enemy that turns away for a moment is due twice as late
#define THREAT_SPEED 250.0f      // an enemy that is not coming still counts as walking there
typedef struct {gentity_t *ent;const defenderSeen_t *seen;} threat_t;
static threat_t ThreatTo(gentity_t *self,const vec3_t at,gentity_t *target,const defenderSeen_t *seen,int react) {
    threat_t best;float bestT=0;int i,was=defender.threat;
    best.ent=target;best.seen=seen;
    defender.threat=0;
    for(i=0;i<level.maxclients;i++) {
        const defenderSeen_t *s;const float *known;float d,closing,t;
        if(!TargetCandidate(self,i) || g_entities[i].health<=0)continue;
        s=PerceivedOf(&sightings[defenderCur-defenders][i],react);
        if(!(known=Known(self,s)))continue;
        d=Distance(known,at);
        closing=(s->velocity[0]*(at[0]-known[0])+s->velocity[1]*(at[1]-known[1]))/max(d,1);
        t=d/max(closing,THREAT_SPEED);
        if(i+1==was)t*=THREAT_KEEP;
        if(!defender.threat || t<bestT) {defender.threat=i+1;bestT=t;best.ent=&g_entities[i];best.seen=s;}
    }
    if(defender.threat!=was)DefenderPrint("[DEFENDER] THREAT level=%d role=%s from=%d to=%d target=%d\n",level.time,roleNames[defender.role],
        was-1,defender.threat-1,defender.target);
    return best;
}

// The base defender's jobs after the flag's return and the opening are offered with a value and the time
// they take, and the best that is done before the enemy arrives is kept until it is done or clearly beaten (BaseJob). 0: the first in
// a fixed order whose own test passes, asked again every frame: it changed jobs 34 times a minute and took 37% back within 2 s
// (records/2026-12-25-bot-logic-review.md).
// When the enemy due first is at the stand: the one estimate every job is measured against. JOB_NOBODY with nobody known.
#define JOB_NOBODY 1000000
#define THREAT_ARRIVE 400.0f     // it counts as there this far from the stand
static int ThreatMs(gentity_t *self,const defenderSeen_t *seen) {
    const float *known=Known(self,seen);float far,closing;
    if(!known)return JOB_NOBODY;
    far=Distance(known,defender.stand);
    // Its speed towards the stand: one that hangs back 1,300 u out for seconds is no reason to leave a mine.
    closing=(seen->velocity[0]*(defender.stand[0]-known[0])+seen->velocity[1]*(defender.stand[1]-known[1]))/max(far,1);
    return (int)(1000*(far-THREAT_ARRIVE)/max(closing,THREAT_SPEED));
}

// Base D's block (if it is coming on the top route, stand in its way): the runner's graph route to the own stand
// (map knowledge), and the first cell on it between bot_defenderBlockMin and
// bot_defenderBlockMax (default 200 and 700) from the stand that base D
// reaches before the runner; with none, the last such cell (nearest the stand).
static int BlockGoal(gentity_t *self,const vec3_t runner,float runnerSpeed,vec3_t out) {
    static int cells[GRAPH_MAX_PATH],edges[GRAPH_MAX_PATH];
    int from=Graph_Nearest(runner,96,96),to=Graph_Nearest(defender.stand,128,128),n,i,cost,have=0;
    float along=0,vc=max(runnerSpeed,500.0f),vd=CvarFloat("bot_chaserSpeed",450);
    float lo=CvarFloat("bot_defenderBlockMin",200),hi=CvarFloat("bot_defenderBlockMax",700);vec3_t prev,p;
    if(from<0 || to<0)return 0;
    n=Graph_PathTable(from,to,cells,edges,GRAPH_MAX_PATH,&cost);
    VectorCopy(runner,prev);
    for(i=0;i<n;i++) {
        const graphCell_t *c=Graph_Cell(cells[i]);float me,them,ds;
        VectorSet(p,c->ix*GRAPH_GRID,c->iy*GRAPH_GRID,c->z);
        along+=Distance(prev,p);VectorCopy(p,prev);
        ds=Distance(p,defender.stand);
        if(ds>hi)continue;
        if(ds<lo)break;
        me=Distance(self->client->ps.origin,p)*1.3f/vd+.3f;them=along/vc;
        VectorCopy(p,out);have=1;
        if(me<=them)return 1;
    }
    return have;
}

// bot_defenderBlock 1: base D, with its flag home and the runner known within
// bot_defenderBlockRange (default 2,500) of the stand, stands on the block.
// -1 when not blocking (the posts), else 1 while moving, 0 when on it.
static int BlockMove(int clientNum,gentity_t *self,gentity_t *runner,const defenderSeen_t *seen,usercmd_t *cmd) {
    const float *known=Known(self,seen),*o=self->client->ps.origin;vec3_t aim={1,0,0},goal;
    if(defender.role!=DROLE_BASE || !CvarFloat("bot_defenderBlock",1) || runner->health<=0 || !known ||
       !FlagHome(self) || Distance(known,defender.stand)>=CvarFloat("bot_defenderBlockRange",2500)*(defender.blocking?JOB_EDGE:1)) {
        if(defender.blocking)DefenderPrint("[DEFENDER] BLOCK level=%d end\n",level.time);
        defender.blocking=0;return -1;
    }
    if(!defender.blocking || level.time>=defender.blockNext) {
        defender.blockNext=level.time+500;
        if(BlockGoal(self,known,sqrtf(seen->velocity[0]*seen->velocity[0]+seen->velocity[1]*seen->velocity[1]),goal) &&
           (!defender.blocking || Distance(goal,defender.blockGoal)>=128)) {
            VectorCopy(goal,defender.blockGoal);
            DefenderPrint("[DEFENDER] BLOCK level=%d goal=%.0f,%.0f,%.0f to_stand=%.0f runner_to_stand=%.0f seen=%d\n",level.time,
                goal[0],goal[1],goal[2],Distance(goal,defender.stand),Distance(known,defender.stand),seen->visible);
        } else if(!defender.blocking)return -1;
    }
    defender.blocking=1;
    if(FightMove(clientNum,self,seen,defender.blockGoal,cmd))return 1;
    if(StandGoal(self,defender.blockGoal,known,goal)) {DefenderMove(clientNum,self,cmd,goal);MoveKeysOnly(cmd);return 1;}   // the enemy still far
    if(sqrtf((defender.blockGoal[0]-o[0])*(defender.blockGoal[0]-o[0])+(defender.blockGoal[1]-o[1])*(defender.blockGoal[1]-o[1]))<=DEFENDER_POST_REACHED &&
       fabsf(defender.blockGoal[2]-o[2])<64)return 0;
    DefenderMove(clientNum,self,cmd,defender.blockGoal);
    MoveKeysOnly(cmd);
    return 1;
}

// ------------------------------------------------ learnings from human play

// The own flag on its stand (the base flag entity is drawn only while home).
static qboolean FlagHome(gentity_t *self) {
    gentity_t *flag=Bot2_BaseFlag(self->client->sess.sessionTeam==TEAM_RED?TEAM_RED:TEAM_BLUE);   // the first non-dropped match, cached
    return flag?!(flag->s.eFlags&EF_NODRAW):qfalse;
}

// Whether an item lies where whoever walks to it is in a jump pad's trigger.
static int OnPad(const gentity_t *item) {
    gentity_t *push=NULL;const float *o=item->r.currentOrigin;
    while((push=Bot2_NextPush(push))!=NULL)
        if(push->r.linked && o[0]+15>=push->r.absmin[0] && o[0]-15<=push->r.absmax[0] && o[1]+15>=push->r.absmin[1] && o[1]-15<=push->r.absmax[1] &&
           o[2]+40>=push->r.absmin[2] && o[2]-24<=push->r.absmax[2])return 1;
    return 0;
}

// The last few units onto a point (an item, a mine spot, a flag): the planner arrives at a cell, not a point, so
// inside DEFENDER_ITEM_REACHED the defender walks straight at it, unless a movement sequence holds the frame or
// (keepOut) the walk would cross the enemy flag's keep-out box (StraightOk). 1 when it wrote the command, else 0 and
// the caller moves by DefenderMove. pitchZero levels the view as the item and flag walks always did.
// bot_defenderReachEdge (default 1): these walks replaced the movement's command and with
// it the guest brake, as the saber walk did before bot_defenderMeleeEdge. On, the walk takes the movement's test
// (Move_GuestReachAhead): a chord to the point that is a hazard refusal is not walked straight (DefenderMove
// instead), and floor ending within the stopping distance along the velocity brakes against it. REACH_EDGE logs a
// change of the test's answer.
// bot_itemErrands: on a jump pad, and through its throw, the movement keeps the command (it steers to a
// landing only when it sees the bot in the pad's trigger; this walk had it in just that frame, and the bot rose and came
// down on the pad until the item was given up). And a dropped weapon lying on a pad is not gone for: whoever walks to it
// is thrown first.
// bot_itemErrands: a route that ended short of the point is walked on. The nearest cell to a flag lying on a ramp
// can be 70-80 u from it: the route was done, the straight walk began at 72 u, and the bot stood there until somebody else touched the
// flag (records/2026-12-24-short-of-the-flag.md). Standing within REACH_SHORT of the point with clear floor to it, it walks straight.
#define REACH_SHORT 128.0f
#define REACH_SHORT_MS 1000
#define REACH_GIVEUP_MS 1000
static int WalkClear(const gentity_t *self,const vec3_t to);
static struct {int until;vec3_t to;} reachShort[MAX_CLIENTS];
static float ReachFrom(gentity_t *self,const vec3_t to) {
    const playerState_t *ps=&self->client->ps;int n=self->s.number;float d=Distance(ps->origin,to);
    if(d<DEFENDER_ITEM_REACHED || d>=REACH_SHORT || !Bot2_ItemErrands())return DEFENDER_ITEM_REACHED;
    if(reachShort[n].until>level.time && reachShort[n].until<=level.time+REACH_SHORT_MS && Distance(reachShort[n].to,to)<32)return REACH_SHORT;
    if(ps->groundEntityNum==ENTITYNUM_NONE || ps->velocity[0]*ps->velocity[0]+ps->velocity[1]*ps->velocity[1]>30*30 || !WalkClear(self,to))
        return DEFENDER_ITEM_REACHED;
    reachShort[n].until=level.time+REACH_SHORT_MS;VectorCopy(to,reachShort[n].to);
    DefenderPrint("[DEFENDER] REACH_SHORT level=%d role=%s distance=%.0f to=%.0f,%.0f,%.0f\n",level.time,roleNames[defender.role],d,to[0],to[1],to[2]);
    return REACH_SHORT;
}
static int ReachWalk(int clientNum,gentity_t *self,usercmd_t *cmd,const vec3_t to,int keepOut,int pitchZero) {
    playerState_t *ps=&self->client->ps;int edge=0;
    if((bot2_states[clientNum].state==BOT_STATE_JUMPPAD || IsInTriggerPush(self)) && Bot2_ItemErrands())return 0;
    if(Distance(ps->origin,to)>=ReachFrom(self,to) || SequenceGuard(clientNum) || (keepOut && !StraightOk(self,to)))return 0;
    if(CvarFloat("bot_defenderReachEdge",1)) {
        edge=Move_GuestReachAhead(self->s.number,to);
        if(edge!=defender.reachEdge && edge)
            DefenderPrint("[DEFENDER] REACH_EDGE level=%d role=%s kind=%s speed=%.0f x=%.0f y=%.0f z=%.0f to=%.0f,%.0f,%.0f\n",level.time,
                roleNames[defender.role],edge==2?"brake":"refuse",sqrtf(ps->velocity[0]*ps->velocity[0]+ps->velocity[1]*ps->velocity[1]),
                ps->origin[0],ps->origin[1],ps->origin[2],to[0],to[1],to[2]);
        defender.reachEdge=edge;
        if(edge==1)return 0;
    }
    Aim(self,to,cmd);
    if(pitchZero)cmd->angles[PITCH]=ANGLE2SHORT(0)-ps->delta_angles[PITCH];
    cmd->forwardmove=127;cmd->rightmove=0;
    if(edge==2) {   // push against the velocity, as Melee's brake
        float yaw=atan2f(to[1]-ps->origin[1],to[0]-ps->origin[0])*180/(float)M_PI;
        float rel=DEG2RAD(atan2f(ps->velocity[1],ps->velocity[0])*180/(float)M_PI-yaw);
        cmd->forwardmove=(signed char)(-cosf(rel)*127);cmd->rightmove=(signed char)(sinf(rel)*127);
    }
    return 1;
}

// The own flag lying dropped (a killed carrier's), or NULL.
static gentity_t *DroppedFlag(gentity_t *self) {
    gentity_t *flag=NULL;
    while((flag=Bot2_NextFlag(self->client->sess.sessionTeam==TEAM_RED?TEAM_RED:TEAM_BLUE,flag))!=NULL)
        if((flag->flags&FL_DROPPED_ITEM) && flag->inuse && flag->r.contents)return flag;
    return NULL;
}

// bot_chaserReturn (default 1: when the carrier is killed the
// flag drops to the ground and must be returned to the stand): chase D goes to
// its dropped flag and touches it, which returns it (Team_TouchOurFlag)
// before the runner can take it again or the 40 s auto-return. 1 while going.
// bot_defenderDropReach (default 1): the runner takes a dropped flag only when
// Bot2_ReachableDrop finds it on the graph with no hazard on it, the camper only when it has a cell; chase D took any.
// A flag at the bottom of a pit was a no-path goal held until its native return, outranking every other errand.
// On, chase D and the camper leave a dropped flag that lies
// at rest with no cell or a hazard on it (Bot2_DropOutOfReach: the first two arms left flags in flight, pending ones
// and ones a chase D in the air could not route to, 20-49 skips a Kejim world); RETURN_SKIP logs a flag it leaves.
// bot_chaserDropLand 1 (default 0): where a dropped flag still in the air comes down, on its present course: 1 with
// the spot, 0 when that is no floor of the graph (a pit), -1 at rest. A flag in the air is on no cell, so the chaser had no
// route to it and stood for 3 s while it fell into Kejim's pit (records/2026-12-22-lune-stuck.md).
static int DropLand(gentity_t *flag,vec3_t out) {
    vec3_t at,v,next;trace_t tr;int k;
    if(flag->s.pos.trType==TR_STATIONARY)return -1;
    VectorCopy(flag->r.currentOrigin,at);BG_EvaluateTrajectoryDelta(&flag->s.pos,level.time,v);
    for(k=0;k<60;k++) {
        VectorMA(at,.05f,v,next);v[2]-=DEFAULT_GRAVITY*.05f;
        trap->Trace(&tr,at,NULL,NULL,next,flag->s.number,MASK_SOLID,qfalse,0,0);
        VectorCopy(tr.endpos,at);
        if(tr.startsolid || tr.allsolid)break;
        if(tr.fraction<1) {
            if(tr.plane.normal[2]>.7f) {VectorCopy(at,out);return Graph_Nearest(at,64,64)>=0;}
            v[0]=v[1]=0;VectorMA(at,1,tr.plane.normal,at);   // off a wall: down along it
        }
    }
    return 0;
}
// bot_baseReturn 1 (default 0; 2026-12-22): the base
// defender returns its dropped flag too, unless its chaser is alive and has the shorter route to it. Once on its way it
// gives way only to a chaser a quarter nearer. Asked every 250 ms.
static int RouteMs(const vec3_t from,const vec3_t to);
static struct {int time,mine;} baseReturn[MAX_CLIENTS];
static int BaseReturns(gentity_t *self) {
    int n=self->s.number,his;const defenderState_t *mate;const gentity_t *flag;
    if(defender.role!=DROLE_BASE || CvarFloat("bot_baseReturn",0)<=0 || (flag=DroppedFlag(self))==NULL) {baseReturn[n].time=0;return 0;}
    if(baseReturn[n].time && level.time>=baseReturn[n].time && level.time-baseReturn[n].time<250)return baseReturn[n].mine;
    mate=Mate(DefenderSlot(n));
    baseReturn[n].time=level.time;baseReturn[n].mine=1;
    if(mate->armed && mate->role==DROLE_CHASE && g_entities[mate->client].health>0) {
        his=RouteMs(g_entities[mate->client].client->ps.origin,flag->r.currentOrigin);
        baseReturn[n].mine=RouteMs(self->client->ps.origin,flag->r.currentOrigin)<his*(defender.returning?1.25f:1.0f);
    }
    return baseReturn[n].mine;
}
// TouchCell (bot_itemErrands): a dropped flag at rest behind a corner is returned from a spot that touches it. It was
// walked at in a straight line from 72 u: on Kejim a chaser pushed against a door post 44 u from the flag for 8 s and never
// returned it (records/2026-12-24-flag-corner.md). The spot is the graph cell within the pickup box with the shortest route.
static int WalkClear(const gentity_t *self,const vec3_t to) {
    trace_t tr;vec3_t mins,maxs,from,end;
    VectorCopy(self->r.mins,mins);VectorCopy(self->r.maxs,maxs);mins[2]+=STEPSIZE;
    VectorCopy(self->client->ps.origin,from);VectorCopy(to,end);end[2]=from[2];
    trap->Trace(&tr,from,mins,maxs,end,self->s.number,MASK_SOLID,qfalse,0,0);
    return !tr.startsolid && !tr.allsolid && tr.fraction>=1;
}
static struct {int time,entity,cell;} touchCell[MAX_CLIENTS];
static int TouchCell(gentity_t *self,gentity_t *flag) {
    int n=self->s.number,dx,dy,best=0;const graphCell_t *c;
    if(touchCell[n].entity==flag->s.number && touchCell[n].time && level.time>=touchCell[n].time && level.time-touchCell[n].time<500)
        return touchCell[n].cell;
    touchCell[n].time=level.time;touchCell[n].entity=flag->s.number;touchCell[n].cell=-1;
    for(dx=-1;dx<=1;dx++)for(dy=-1;dy<=1;dy++) {
        vec3_t at;playerState_t probe;int i,cost;
        VectorCopy(flag->r.currentOrigin,at);
        at[0]=(floorf(at[0]/GRAPH_GRID+.5f)+dx)*GRAPH_GRID;at[1]=(floorf(at[1]/GRAPH_GRID+.5f)+dy)*GRAPH_GRID;
        if((i=Graph_Nearest(at,1,36))<0 || (c=Graph_Cell(i))==NULL)continue;
        VectorSet(probe.origin,c->ix*(float)GRAPH_GRID,c->iy*(float)GRAPH_GRID,c->z);
        if(fabsf(probe.origin[0]-flag->r.currentOrigin[0])>32 || !BG_PlayerTouchesItem(&probe,&flag->s,level.time))continue;
        cost=RouteMs(self->client->ps.origin,probe.origin);
        if(touchCell[n].cell<0 || cost<best) {best=cost;touchCell[n].cell=i;}
    }
    return touchCell[n].cell;
}
// The one way to something that has to be touched (a flag, an item): to a spot that touches it when no clear walk leads there
// (TouchCell), else the last steps straight, else the movement.
static void TouchMove(int clientNum,gentity_t *self,usercmd_t *cmd,gentity_t *thing,const vec3_t at,int keepOut,int own) {
    vec3_t to;int around=0;
    VectorCopy(at,to);
    if(Bot2_ItemErrands() && thing->s.pos.trType==TR_STATIONARY && !WalkClear(self,to) &&
       (own || Distance(self->client->ps.origin,to)<TOUCH_NEAR)) {
        int cell=TouchCell(self,thing);
        if(cell>=0) {
            const graphCell_t *c=Graph_Cell(cell);
            VectorSet(to,c->ix*(float)GRAPH_GRID,c->iy*(float)GRAPH_GRID,c->z);
            around=!WalkClear(self,to);
        }
    }
    if(!around && ReachWalk(clientNum,self,cmd,to,keepOut,1))return;
    DefenderMove(clientNum,self,cmd,to);
    MoveKeysOnly(cmd);
}
static int ReturnFlag(int clientNum,gentity_t *self,usercmd_t *cmd) {
    gentity_t *flag;vec3_t to,land;int falls=-1,returns=defender.role==DROLE_CHASE || BaseReturns(self);
    if((flag=returns?DroppedFlag(self):NULL)!=NULL && CvarFloat("bot_defenderDropReach",1) &&
       (Bot2_DropOutOfReach(clientNum,flag,self->client->sess.sessionTeam) ||
        (CvarFloat("bot_chaserDropLand",0)>0 && (falls=DropLand(flag,land))==0))) {
        if(defender.returnSkip!=flag->s.number)
            DefenderPrint("[DEFENDER] RETURN_SKIP level=%d flag=%.0f,%.0f,%.0f distance=%.0f\n",level.time,flag->r.currentOrigin[0],
                flag->r.currentOrigin[1],flag->r.currentOrigin[2],Distance(self->client->ps.origin,flag->r.currentOrigin));
        defender.returnSkip=flag->s.number;flag=NULL;
    } else defender.returnSkip=0;
    if(!returns || (defender.role==DROLE_CHASE && !CvarFloat("bot_chaserReturn",1)) || flag==NULL) {
        if(defender.returning) {
            defender.returns+=FlagHome(self);
            DefenderPrint("[DEFENDER] RETURN level=%d done=%s ms=%d returns=%d\n",level.time,FlagHome(self)?"home":"gone",
                level.time-defender.returnSince,defender.returns);
        }
        defender.returning=0;return 0;
    }
    VectorCopy(falls==1?land:flag->r.currentOrigin,to);
    if(!defender.returning) {
        defender.returning=1;defender.returnSince=level.time;
        DefenderPrint("[DEFENDER] RETURN level=%d flag=%.0f,%.0f,%.0f distance=%.0f\n",level.time,to[0],to[1],to[2],
            Distance(self->client->ps.origin,to));
    }
    TouchMove(clientNum,self,cmd,flag,to,1,1);
    return 1;
}

// Loadout entry k: owned with at least three shots of its mode's ammo.
static qboolean Stocked(gentity_t *self,int k) {
    playerState_t *ps=&self->client->ps;
    int w=defender.loadoutCount?defender.loadout[k]:defender.weapon;
    int shot=defender.loadoutCount && defender.loadoutMode[k]==BOT2_AIM_ALT?weaponData[w].altEnergyPerShot:weaponData[w].energyPerShot;
    return (ps->stats[STAT_WEAPONS]&(1<<w)) && ps->ammo[weaponData[w].ammoIndex]>=3*max(shot,1);
}

// Owns a loadout weapon, stocked or not (a fresh spawn owns none).
static qboolean OwnsLoadout(gentity_t *self) {
    int k;
    for(k=0;k<defender.loadoutCount;k++)if(self->client->ps.stats[STAT_WEAPONS]&(1<<defender.loadout[k]))return qtrue;
    return !defender.loadoutCount && defender.weapon && (self->client->ps.stats[STAT_WEAPONS]&(1<<defender.weapon));
}

// Armed: any loadout weapon stocked. A human took whatever was nearest
// (repeater, flechette, rocket); a defender needs one, not all.
static qboolean Armed(gentity_t *self) {
    int k;
    for(k=0;k<defender.loadoutCount || (k==0 && defender.weapon);k++)if(Stocked(self,k))return qtrue;
    return !defender.loadoutCount && !defender.weapon;
}

// Base D laying mines with none left.
static qboolean MinesWanted(gentity_t *self) {
    playerState_t *ps=&self->client->ps;
    return defender.mineSpotCount && trap->Cvar_VariableIntegerValue("bot_defenderMines")>0 && defender.role!=DROLE_CHASE && defender.role!=DROLE_CAMPER &&
        (!(ps->stats[STAT_WEAPONS]&(1<<WP_TRIP_MINE)) || ps->ammo[weaponData[WP_TRIP_MINE].ammoIndex]<1);
}

// Whether it has to go and get something (unarmed, or out of mines).
static qboolean Wants(gentity_t *self,int unused) {
    return !Armed(self) || MinesWanted(self);
}

// bot_chaserGuns 1 (default 0; 2026-12-22: a human chaser goes for the rocket, its ammo and the golan, the
// base defender for the repeater): a chaser that is not chasing fetches the golan and the rocket launcher it does
// not own, from as far as CHASER_GUN_HOME of its post, and leaves the repeater. Chasing unarmed it takes any gun.
#define CHASER_GUN_HOME 2600.0f        // the team's own rocket launcher on Kejim is 2360-2400 from its post
#define CHASER_ROCKETS 6               // it picks up rocket ammunition below this many
#define CHASER_GUN_BACK_MS 8000        // the way back from it
static qboolean ChaserGuns(void) {
    return defender.role==DROLE_CHASE && !defender.chasing && CvarFloat("bot_chaserGuns",0)>0;
}
// bot_chaserGunsFight 1 (default 0): with a stocked gun, no trip for a second one while an enemy is in sight within
// CHASER_FIGHT_RANGE, nor for CHASER_FIGHT_MS after, unless the item is right there. With the golan it ran past the enemy
// camper, 300 u away, for the rocket 1400 u off (Kejim 2026-12-22).
#define CHASER_FIGHT_RANGE 1000.0f
#define CHASER_FIGHT_MS 2000
static struct {int checked,until;} chaserFight[MAX_CLIENTS];
// An enemy in sight that near, or up to CHASER_FIGHT_MS ago, and no item it is after right there.
static qboolean EnemyNear(gentity_t *self) {
    int i,c=self->s.number;
    if(level.time<chaserFight[c].checked)chaserFight[c].until=0;
    if(level.time!=chaserFight[c].checked) {
        chaserFight[c].checked=level.time;
        for(i=0;i<level.maxclients;i++) {
            gentity_t *o=&g_entities[i];
            if(i==c || !o->inuse || !o->client || o->health<=0 || o->client->pers.connected!=CON_CONNECTED ||
               o->client->sess.sessionTeam==TEAM_SPECTATOR || OnSameTeam(self,o) ||
               Distance(self->client->ps.origin,o->client->ps.origin)>=CHASER_FIGHT_RANGE || !Visible(self,o))continue;
            chaserFight[c].until=level.time+CHASER_FIGHT_MS;break;
        }
    }
    if(level.time>=chaserFight[c].until)return qfalse;
    return defender.rpItem<0 || Distance(self->client->ps.origin,g_entities[defender.rpItem].r.currentOrigin)>=300;
}
// bot_chaserGunCommit D (default 0; 600 used): with its flag still home, a chaser within D of the launcher or golan it is
// fetching (or the rocket ammunition before the launcher), and nearer to it than to any enemy in sight, takes it before it
// fights or runs for the stand. In the air to the launcher it turned for the stand, landed 110 u from the gun and jumped
// back without it (Kejim 2026-12-23). Decided once an item, for CHASER_COMMIT_MS, so that an enemy coming into
// sight or closer in mid-jump does not end it. The rocket ammunition taken so leads on to the launcher by it: the run to the
// stand began in the tick after the ammunition, before the launcher was chosen.
#define CHASER_COMMIT_MS 3000
static struct {int item,since;} chaserCommit[MAX_CLIENTS];
// bot_chaserGolanSkip 1 (default 0; 2026-12-24): with its flag home and CHASER_LOW rockets or
// more, no golan while an enemy is past the chaser on the way to that flag (PassedBy) or will be within GOLAN_SKIP_AHEAD
// seconds as it runs now, and for GOLAN_SKIP_MS after. The errand took 1.7 s as the runner went by 800 u away.
#define GOLAN_SKIP_AHEAD 1.0f
#define GOLAN_SKIP_MS 1500
#define CHASER_LOW 3
static struct {int checked,until;} golanSkip[MAX_CLIENTS];
static int GolanSkip(gentity_t *self) {
    const playerState_t *ps=&self->client->ps;int i,c=self->s.number;float mine;
    if(defender.role!=DROLE_CHASE || CvarFloat("bot_chaserGolanSkip",0)<=0 || !(ps->stats[STAT_WEAPONS]&(1<<WP_ROCKET_LAUNCHER)) ||
       ps->ammo[weaponData[WP_ROCKET_LAUNCHER].ammoIndex]<CHASER_LOW || !FlagHome(self))return 0;
    if(level.time<golanSkip[c].checked)golanSkip[c].until=0;
    if(level.time!=golanSkip[c].checked) {
        golanSkip[c].checked=level.time;mine=Distance(ps->origin,defender.stand);
        for(i=0;i<level.maxclients;i++) {
            const playerState_t *o;vec3_t ahead;
            if(!TargetCandidate(self,i) || g_entities[i].health<=0)continue;
            o=&g_entities[i].client->ps;VectorMA(o->origin,GOLAN_SKIP_AHEAD,o->velocity,ahead);
            if(!PassedBy(self,i) && !(Distance(ahead,defender.stand)<CvarFloat("bot_chaserPursueRange",2500) && Distance(ahead,defender.stand)<mine &&
               Distance(o->origin,ps->origin)<CvarFloat("bot_defenderHearRange",1500)))continue;
            if(level.time>=golanSkip[c].until)DefenderPrint("[DEFENDER] GOLAN_SKIP level=%d enemy=%d distance=%.0f\n",level.time,i,Distance(o->origin,ps->origin));
            golanSkip[c].until=level.time+GOLAN_SKIP_MS;break;
        }
    }
    return level.time<golanSkip[c].until;
}
static qboolean ChaserGunCommit(gentity_t *self) {
    const playerState_t *ps=&self->client->ps;const gentity_t *e;
    int i,c=self->s.number,item=defender.rpItem;float near,range=CvarFloat("bot_chaserGunCommit",0);
    if(range<=0 || defender.role!=DROLE_CHASE || CvarFloat("bot_chaserGuns",0)<=0 || defender.rpWaiting)return qfalse;
    if((item<0 || !g_entities[item].r.contents) && chaserCommit[c].item>0 && level.time>=chaserCommit[c].since &&
       level.time<chaserCommit[c].since+CHASER_COMMIT_MS && ps->ammo[weaponData[WP_ROCKET_LAUNCHER].ammoIndex]>0) {
        const gentity_t *last=&g_entities[chaserCommit[c].item];
        item=-1;
        if(last->item && last->item->giType==IT_WEAPON)item=chaserCommit[c].item;
        else if(last->item && last->item->giType==IT_AMMO)for(i=MAX_CLIENTS;i<level.num_entities;i++) {
            e=&g_entities[i];
            if(e->inuse && e->s.eType==ET_ITEM && e->item && e->r.contents && e->item->giType==IT_WEAPON && e->item->giTag==WP_ROCKET_LAUNCHER &&
               Distance(e->r.currentOrigin,last->r.currentOrigin)<range) {item=i;break;}
        }
    }
    if(item<0)return qfalse;
    e=&g_entities[item];
    if(!e->inuse || !e->item || !e->r.contents)return qfalse;
    if(e->item->giType==IT_WEAPON) {
        if(e->item->giTag==WP_FLECHETTE && GolanSkip(self))return qfalse;
        if((e->item->giTag!=WP_ROCKET_LAUNCHER && e->item->giTag!=WP_FLECHETTE) || (ps->stats[STAT_WEAPONS]&(1<<e->item->giTag)))return qfalse;
    } else if(e->item->giType!=IT_AMMO || e->item->giTag!=weaponData[WP_ROCKET_LAUNCHER].ammoIndex)return qfalse;
    else if(CvarFloat("bot_chaserGuns",0)>=3 && (ps->stats[STAT_WEAPONS]&(1<<WP_ROCKET_LAUNCHER))) {
        if(ps->ammo[e->item->giTag]>=CHASER_ROCKETS)return qfalse;
    } else if(ps->ammo[e->item->giTag]>0 || CvarFloat("bot_chaserGuns",0)<2 || (ps->stats[STAT_WEAPONS]&(1<<WP_ROCKET_LAUNCHER)))return qfalse;
    if(chaserCommit[c].item==item && level.time>=chaserCommit[c].since && level.time<chaserCommit[c].since+CHASER_COMMIT_MS)return qtrue;
    near=Distance(ps->origin,e->r.currentOrigin);
    if(near>=range)return qfalse;
    for(i=0;i<level.maxclients;i++) {
        gentity_t *o=&g_entities[i];
        if(i==c || !o->inuse || !o->client || o->health<=0 || o->client->pers.connected!=CON_CONNECTED ||
           o->client->sess.sessionTeam==TEAM_SPECTATOR || OnSameTeam(self,o))continue;
        if(Distance(ps->origin,o->client->ps.origin)<=near && Visible(self,o))return qfalse;
    }
    chaserCommit[c].item=item;chaserCommit[c].since=level.time;
    DefenderPrint("[DEFENDER] GUN_COMMIT level=%d item=%d class=%s distance=%.0f\n",level.time,item,e->classname,near);
    return qtrue;
}
static qboolean ChaserFights(gentity_t *self) {
    return CvarFloat("bot_chaserGunsFight",0) && Armed(self) && EnemyNear(self) && !ChaserGunCommit(self);
}
// bot_defenderLastShots 1 (default 0): a gun with one or two shots left counts as a gun while an enemy is near. Below three
// shots it counted as empty: with two rockets left a chaser took the pistol and ran for a launcher, 200 u from the enemy
// carrier (Kejim 2026-12-22).
static qboolean HasShot(gentity_t *self,int k) {
    playerState_t *ps=&self->client->ps;int w=defender.loadout[k];
    return (ps->stats[STAT_WEAPONS]&(1<<w)) &&
        ps->ammo[weaponData[w].ammoIndex]>=max(1,defender.loadoutMode[k]==BOT2_AIM_ALT?weaponData[w].altEnergyPerShot:weaponData[w].energyPerShot);
}
// bot_chaserLastNear D (default 0; 900 used): the enemy carrier it is after is near too while out of sight, known within D. A chaser
// above the lower route left with its last rocket for the golan as the carrier ran by below it (clip lune_33).
#define CARRIER_NEAR_MS 1500
static qboolean CarrierNear(gentity_t *self) {
    float far=CvarFloat("bot_chaserLastNear",0);
    return far>0 && defender.role==DROLE_CHASE && defender.chasing && !defender.pursuing && defender.knownTime &&
        level.time-defender.knownTime<CARRIER_NEAR_MS && Distance(self->client->ps.origin,defender.lastSeen)<far &&
        (defender.rpItem<0 || Distance(self->client->ps.origin,g_entities[defender.rpItem].r.currentOrigin)>=300);
}
static qboolean LastShots(gentity_t *self) {
    int k;
    if(!CvarFloat("bot_defenderLastShots",0) || Armed(self))return qfalse;
    for(k=0;k<defender.loadoutCount;k++)if(HasShot(self,k))return EnemyNear(self) || CarrierNear(self);
    return qfalse;
}
// bot_chaserTopUp D (default 0; 1500 used): a chaser with a launcher and fewer than three rockets, and no enemy in sight,
// fetches rockets from as far as D, also while it waits at its stand for a runner (the pursuit). It waited there four
// seconds with one rocket, 370 u from the box (Kejim 2026-12-22).
static qboolean ChaserLow(gentity_t *self) {
    return defender.role==DROLE_CHASE && CvarFloat("bot_chaserTopUp",0)>0 && (self->client->ps.stats[STAT_WEAPONS]&(1<<WP_ROCKET_LAUNCHER)) &&
        self->client->ps.ammo[weaponData[WP_ROCKET_LAUNCHER].ammoIndex]<CHASER_LOW && !EnemyNear(self);
}
static float TopUp(gentity_t *self) {
    return ChaserLow(self)?max(DEFENDER_ITEM_TOPUP,CvarFloat("bot_chaserTopUp",0)):DEFENDER_ITEM_TOPUP;
}
static qboolean ChaserGunMissing(gentity_t *self,int w) {
    int k;
    if((w!=WP_ROCKET_LAUNCHER && w!=WP_FLECHETTE) || (self->client->ps.stats[STAT_WEAPONS]&(1<<w)) || !ChaserGuns())return qfalse;
    if(ChaserFights(self) || (w==WP_FLECHETTE && GolanSkip(self)))return qfalse;
    for(k=0;k<defender.loadoutCount;k++)if(defender.loadout[k]==w)return qtrue;
    return qfalse;
}

// bot_chaserGuns 2 (2026-12-22: jump from the rocket ammo to the rocket): with no launcher and no rockets, the
// rocket ammunition lying by a launcher is wanted before the launcher. On Kejim it is on the way there from the
// golan, and the launcher's platform is a hop across the pit from it (a jump edge in the graph).
#define CHASER_AMMO_BY_GUN 600.0f
static qboolean ChaserAmmoFirst(gentity_t *self,const gentity_t *item) {
    int i;
    if(item->item->giType!=IT_AMMO || item->item->giTag!=weaponData[WP_ROCKET_LAUNCHER].ammoIndex ||
       CvarFloat("bot_chaserGuns",0)<2 || self->client->ps.ammo[item->item->giTag]>0 || !ChaserGunMissing(self,WP_ROCKET_LAUNCHER))return qfalse;
    for(i=MAX_CLIENTS;i<level.num_entities;i++) {
        const gentity_t *e=&g_entities[i];
        if(e->inuse && e->s.eType==ET_ITEM && e->item && e->item->giType==IT_WEAPON && e->item->giTag==WP_ROCKET_LAUNCHER &&
           Distance(e->r.currentOrigin,item->r.currentOrigin)<CHASER_AMMO_BY_GUN)return qtrue;
    }
    return qfalse;
}

// The gun it is after is a second away: it takes it before it turns after a runner whose flag is still to be grabbed
// (it turned back 160 u from the launcher, Kejim 2026-12-22).
static qboolean ChaserGunNear(gentity_t *self) {
    const gentity_t *e;
    if(defender.rpItem<0 || defender.rpWaiting)return qfalse;
    if(ChaserGunCommit(self))return qtrue;
    e=&g_entities[defender.rpItem];
    return e->inuse && e->item && e->r.contents &&
        ((e->item->giType==IT_WEAPON && ChaserGunMissing(self,e->item->giTag)) || ChaserAmmoFirst(self,e)) &&
        Distance(self->client->ps.origin,e->r.currentOrigin)<600;
}

// Whether an item gives a loadout weapon (or ammo for one) it does not have
// stocked, or the mines it lacks.
// bot_itemErrands: a dropped gun or ammunition that lies, or is falling to, where nobody walks is not wanted: on
// Kejim a chaser with only its pistol stood 7.6 s at the edge over a golan at the bottom of the pit. Asked again every 100 ms while it moves.
static struct {int spawn,time,gone;} dropGone[MAX_GENTITIES];
static int DropGone(gentity_t *item) {
    int n=item->s.number;vec3_t at;
    if(!(item->flags&FL_DROPPED_ITEM) || Graph_CellCount()<=0 || !Bot2_ItemErrands())return 0;
    if(item->s.pos.trType==TR_STATIONARY)return Graph_Nearest(item->r.currentOrigin,64,64)<0;
    if(dropGone[n].spawn!=item->nextthink || level.time<dropGone[n].time || level.time-dropGone[n].time>=100) {
        dropGone[n].spawn=item->nextthink;dropGone[n].time=level.time;dropGone[n].gone=DropLand(item,at)==0;
    }
    return dropGone[n].gone;
}
static qboolean ItemWantedKind(gentity_t *self,gentity_t *item);
static qboolean ItemWanted(gentity_t *self,gentity_t *item) {return ItemWantedKind(self,item) && !DropGone(item);}
static qboolean ItemWantedKind(gentity_t *self,gentity_t *item) {
    int k,tag;
    if(!item->inuse || item->s.eType!=ET_ITEM || !item->item)return qfalse;   // a tracked drop can expire or be taken and freed
    if((item->flags&FL_DROPPED_ITEM) && Bot2_ItemErrands() && OnPad(item))return qfalse;
    tag=item->item->giTag;
    if(item->item->giType==IT_WEAPON && tag==WP_TRIP_MINE)return MinesWanted(self);
    if(defender.opening==2)return qfalse;   // the opening: the mines first
    if(item->item->giType!=IT_WEAPON && item->item->giType!=IT_AMMO)return qfalse;
    // A launcher comes with three rockets, which counts as stocked: a chaser fills up on the rocket ammunition too.
    if(item->item->giType==IT_AMMO && tag==weaponData[WP_ROCKET_LAUNCHER].ammoIndex && ChaserGuns() &&
       (self->client->ps.stats[STAT_WEAPONS]&(1<<WP_ROCKET_LAUNCHER)) && self->client->ps.ammo[tag]<CHASER_ROCKETS)return qtrue;
    if(ChaserAmmoFirst(self,item))return qtrue;
    for(k=0;k<defender.loadoutCount || (k==0 && defender.weapon);k++) {
        int w=defender.loadoutCount?defender.loadout[k]:defender.weapon;
        if(Stocked(self,k) || (w==WP_REPEATER && (ChaserGuns() || ChaserLow(self))))continue;
        if(item->item->giType==IT_WEAPON?tag==w:(weaponData[w].ammoIndex==tag && (self->client->ps.stats[STAT_WEAPONS]&(1<<w))))return qtrue;
    }
    if(item->item->giType==IT_AMMO && MinesWanted(self) && (self->client->ps.stats[STAT_WEAPONS]&(1<<WP_TRIP_MINE)) &&
       weaponData[WP_TRIP_MINE].ammoIndex==tag)return qtrue;
    return qfalse;
}

// Where a defender's role keeps it: its post for chase D (the ambush post it
// holds), the stand for the others.
static const float *Home(void) {
    if(defender.role==DROLE_CHASE)return defender.ambushPost>=0?defender.ambush[defender.ambushPost]:defender.posts[0];
    if(defender.role==DROLE_CAMPER)return defender.enemyStand;
    return defender.stand;
}

// How far from its home an item is still its to fetch. bot_autoSpots: on a map with no trip mines within DEFENDER_ITEM_HOME of the stand the
// nearest pad counts up to MINE_PAD_HOME (ctf4's lie 2,286 u from each flag, and its base never laid one).
#define MINE_PAD_HOME 2600.0f
static float ItemHome(const gentity_t *item) {
    int i;float best=1e9f;
    if(defender.role==DROLE_CHASE || defender.role==DROLE_CAMPER || item->item->giType!=IT_WEAPON || item->item->giTag!=WP_TRIP_MINE ||
       trap->Cvar_VariableIntegerValue("bot_autoSpots")<=0)return DEFENDER_ITEM_HOME;
    for(i=MAX_CLIENTS;i<level.num_entities;i++) {
        const gentity_t *e=&g_entities[i];
        if(e->inuse && e->s.eType==ET_ITEM && e->item && e->item->giType==IT_WEAPON && e->item->giTag==WP_TRIP_MINE && !(e->flags&FL_DROPPED_ITEM))
            best=min(best,Distance(defender.stand,e->r.currentOrigin));
    }
    return best>DEFENDER_ITEM_HOME && best<MINE_PAD_HOME?best+64:DEFENDER_ITEM_HOME;
}

// The nearest grabbable wanted item within `range` of it and within
// DEFENDER_ITEM_HOME of its home or DEFENDER_ITEM_NEAR of where it is, or -1.
static int NearestItem(gentity_t *self,float range) {
    int i,best=-1;float bestD=1e9f;
    for(i=MAX_CLIENTS;i<level.num_entities;i++) {
        gentity_t *e=&g_entities[i];float d;
        if(!e->inuse || e->s.eType!=ET_ITEM || !e->item || !e->r.contents)continue;   // taken items have no contents
        if(level.time<defender.rearmSkipUntil && (defender.rearmSkip[i>>5]&(1<<(i&31))))continue;
        if(FallCharged(i))continue;   // a lethal fall was charged to it
        if(!BG_CanItemBeGrabbed(level.gametype,&e->s,&self->client->ps) || !ItemWanted(self,e))continue;
        d=Distance(self->client->ps.origin,e->r.currentOrigin);
        if(d>range)continue;
        if(Distance(Home(),e->r.currentOrigin)>ItemHome(e) && d>DEFENDER_ITEM_NEAR)continue;   // not across the map
        // A drop to reach it is priced: the falls of the first laps worlds
        // followed walks to the ledges 190 u below the red stand.
        d+=DEFENDER_ITEM_DROP_COST*max(0.0f,self->client->ps.origin[2]-e->r.currentOrigin[2]-64);
        if(d<bestD) {bestD=d;best=i;}
    }
    return best;
}

// The extra walk an item costs on the way to `goal`.
static float Detour(gentity_t *self,const vec3_t item,const vec3_t goal) {
    return Distance(self->client->ps.origin,item)+Distance(item,goal)-Distance(self->client->ps.origin,goal);
}

// ------------------------------------------------ Rearming

#define RP_MAX_CANDIDATES 8   // the route-cost query is the expensive part; only the this-many nearest pay for it
#define RP_HYSTERESIS_MS 1500 // a new item must be this much better to take over an already-held one
#define RP_EVAL_MS 500        // candidates are re-scored at most this often
#define RP_STALE_MS 2000      // a known respawn this far past due with the item still gone is forgotten (wrong, or wait -1)

// Whether `self` can see `item`'s own position (PVS, then a trace, as Visible
// does for the runner): used only to learn a respawn timer, not to aim or move.
static qboolean ItemVisible(gentity_t *self,gentity_t *item) {
    vec3_t eye;trace_t tr;
    VectorCopy(self->client->ps.origin,eye);eye[2]+=self->client->ps.viewheight;
    if(!trap->InPVS(eye,item->r.currentOrigin))return qfalse;
    trap->Trace(&tr,eye,NULL,NULL,item->r.currentOrigin,self->s.number,MASK_SHOT,qfalse,0,0);
    return tr.fraction>=1 || tr.entityNum==item->s.number;
}

// The route time in ms from `from` to `to`: the shared graph's own search
// cost (Graph_Path, bot2_graph.c; the same query chase D's INTERCEPT and base
// D's BLOCK already pay for) when both ends are on the graph, else distance
// at 250 u/s, as Rearm's greedy pick effectively assumed throughout.
static int RouteMs(const vec3_t from,const vec3_t to) {
    static int cells[GRAPH_MAX_PATH],edges[GRAPH_MAX_PATH];
    int a=Graph_Nearest(from,96,96),b=Graph_Nearest(to,96,96),cost;
    if(a>=0 && b>=0 && Graph_PathTable(a,b,cells,edges,GRAPH_MAX_PATH,&cost)>0)return cost;
    return (int)(Distance(from,to)/250.0f*1000.0f);
}

// bot_itemErrands: an item with no way to it. RouteMs falls back on the distance there, and ctf4's chasers stood up to 14 s for a rocket
// launcher the graph did not have.
static int NoWayTo(const gentity_t *self,const vec3_t item) {
    static int cells[GRAPH_MAX_PATH],edges[GRAPH_MAX_PATH];
    int a,b,cost;
    if(!Bot2_ItemErrands() || (a=Graph_Nearest(self->client->ps.origin,96,96))<0)return 0;
    b=Graph_Nearest(item,64,64);   // as near as the movement's own goal has to be (Replan)
    return b<0 || Graph_PathTable(a,b,cells,edges,GRAPH_MAX_PATH,&cost)<=0;
}

// Learns respawn timers: every frame, any item that goes from present to
// taken is a known timer (ITEM_SEEN_TAKEN) when `self` just took it itself or
// had line of sight to it the frame it vanished, read straight off the item
// entity's own ent->nextthink - the exact time Touch_Item (g_items.c) schedules
// RespawnItem for, after pricing the take under the game's own respawn rules
// (RESPAWN_AMMO/RESPAWN_TEAM_WEAPON, g_weaponRespawn, adjustRespawnTime's
// g_adaptRespawn scaling, ent->wait/ent->random overrides: Pickup_Weapon,
// Pickup_Ammo, Touch_Item) - the authoritative value, not a reconstruction of
// it. Unseen, the item is unknown (unavailable) until it is seen present
// again. A dropped item taken is freed outright (no nextthink, no respawn):
// it is simply gone, as a dropped item always was to Rearm.
static void RearmObserve(gentity_t *self) {
    int i;
    for(i=MAX_CLIENTS;i<level.num_entities;i++) {
        gentity_t *e=&g_entities[i];int bit=1<<(i&31),idx=i>>5;qboolean was,present;
        if(!e->inuse || e->s.eType!=ET_ITEM || !e->item)continue;
        was=!!(defender.rpPresent[idx]&bit);present=e->r.contents!=0;
        if(present) {
            defender.rpPresent[idx]|=bit;defender.rpUnknown[idx]&=~bit;defender.rpRespawnAt[i]=0;
            continue;
        }
        defender.rpPresent[idx]&=~bit;
        if(was) {
            qboolean self_took=Distance(self->client->ps.origin,e->r.currentOrigin)<DEFENDER_ITEM_REACHED;
            if((self_took || ItemVisible(self,e)) && e->nextthink>level.time) {
                defender.rpRespawnAt[i]=e->nextthink;defender.rpUnknown[idx]&=~bit;
                DefenderPrint("[DEFENDER] ITEM_SEEN_TAKEN level=%d role=%s item=%d respawn_ms=%d by=%s\n",level.time,
                    roleNames[defender.role],i,e->nextthink-level.time,self_took?"self":"seen");
            } else {
                defender.rpUnknown[idx]|=bit;defender.rpRespawnAt[i]=0;
            }
        } else if(defender.rpRespawnAt[i] && level.time>defender.rpRespawnAt[i]+RP_STALE_MS) {
            // Due back and still gone (picked up again before arrival, or a
            // wait -1 item that never returns): the timer was wrong, forget it.
            defender.rpUnknown[idx]|=bit;defender.rpRespawnAt[i]=0;
        }
    }
}

// usable(item) = max(eta, wait): eta the route time (RouteMs), or in chase
// mode (`way` set) the extra time the detour via the item costs over going
// straight for `way`; wait how long a known-respawning item (rpRespawnAt) is
// still away, 0 for one present now.
// direct: RouteMs(self, way), the same for every candidate of one RearmBest, so it is computed there once
// (records/2026-10-03-perf-lossless.md); unused without `way`.
static void RearmItemCost(gentity_t *self,int idx,const float *way,float direct,int *outEta,int *outWait,int *outUsable) {
    gentity_t *e=&g_entities[idx];int eta,wait;
    if(way) {
        float detourMs=RouteMs(self->client->ps.origin,e->r.currentOrigin)+RouteMs(e->r.currentOrigin,way)-direct;
        eta=(int)(detourMs<0?0:detourMs);
    } else eta=RouteMs(self->client->ps.origin,e->r.currentOrigin);
    wait=e->r.contents?0:max(0,defender.rpRespawnAt[idx]-level.time);
    *outEta=eta;*outWait=wait;*outUsable=max(eta,wait);
}

// bot_itemErrands: how long a spot whose item is not back yet is worth waiting at. No longer than WAIT_MAX_MS for a chaser or camper at any
// time and for the base defender with its flag away or an enemy in sight (it waited up to 17 s with 45 health and a pistol while its flag
// was carried off); and not at all beside one that was due and is not there: someone else took it.
#define WAIT_MAX_MS 3000
#define WAIT_GONE_MS 300
#define WAIT_GONE_NEAR 256.0f
static int WaitTooLong(gentity_t *self,int idx,int eta) {
    const gentity_t *item=&g_entities[idx];
    if(!Bot2_ItemErrands() || item->r.contents)return 0;
    if(level.time>defender.rpRespawnAt[idx]+WAIT_GONE_MS && Distance(self->client->ps.origin,item->r.currentOrigin)<WAIT_GONE_NEAR)return 1;
    if(defender.rpRespawnAt[idx]-level.time-eta<=WAIT_MAX_MS)return 0;
    return defender.role!=DROLE_BASE || !FlagHome(self) || (defender.engageLast && level.time-defender.engageLast<2000);
}

// The soonest-usable wanted item within `range` (today's filters: ItemWanted,
// BG_CanItemBeGrabbed, fallUntil, rearmSkip, home/near radius; `way` set also
// bounds a chase-mode detour by the extra walk, Detour), honoring the
// teammate's claim (Mate(slot)->rpItem) unless this defender is more
// than RP_HYSTERESIS_MS earlier. Up to RP_MAX_CANDIDATES items, nearest by
// straight line first, pay for the route-cost query. Returns the item index
// or -1; *eta/*wait/*usable/*alternatives/*teammateItem describe the winner
// (usable = max(eta, wait) - eta alone for a present item, wait=0).
// existsOnly (the armed top-up check, which reads only whether an item qualifies): the first candidate that is
// not the teammate's claim qualifies whatever its cost, so it returns that one without routing; only the claimed
// item, whose hysteresis test needs its cost, is routed. The outputs are then not the best item's. The first
// route query a full pass would make expires timed-off edges (Graph_Path's OffExpire) and prints edge_back; the
// short pass makes the same call at the same point (Graph_Generation), so the world and the log are unchanged.
// bot_chaserGuns 3 (2026-12-24: straight to the rocket, strafing all the way, its ammunition on the way in or by a jump
// off after it, then the golan, then the chase): the launcher counts as GUN_FIRST_MS nearer than the golan; the ammunition
// comes before it only when the way over it is no more than GUN_AMMO_WAY_MS longer, and before the golan after it.
// Only with its own flag home and no chase in the last GUN_CHASE_MS: there the nearest gun counts, and between a chase and an
// errand by turns it turned between the golan and the launcher every half second.
#define GUN_CHASE_MS 4000
static int gunChaseAt[MAX_CLIENTS];
#define GUN_FIRST_MS 8000            // on Kejim the walked route to the launcher is about 6 s longer than to the golan
#define GUN_AMMO_WAY_MS 400
static int GunRank(gentity_t *self,int idx,const float *way,int usable) {
    const gentity_t *e=&g_entities[idx];const playerState_t *ps=&self->client->ps;int i,rockets=weaponData[WP_ROCKET_LAUNCHER].ammoIndex;
    if(way || defender.chasing || !FlagHome(self))gunChaseAt[self->s.number]=level.time;
    if(!ChaserGuns() || CvarFloat("bot_chaserGuns",0)<3 ||
       (gunChaseAt[self->s.number]>0 && level.time-gunChaseAt[self->s.number]<GUN_CHASE_MS && level.time>=gunChaseAt[self->s.number]))return usable;
    if(e->item->giType==IT_WEAPON && e->item->giTag==WP_ROCKET_LAUNCHER && ChaserGunMissing(self,WP_ROCKET_LAUNCHER))return usable-GUN_FIRST_MS;
    if(e->item->giType!=IT_AMMO || e->item->giTag!=rockets)return usable;
    if(ps->stats[STAT_WEAPONS]&(1<<WP_ROCKET_LAUNCHER))
        return ps->ammo[rockets]<CHASER_ROCKETS && Distance(ps->origin,e->r.currentOrigin)<2*CHASER_AMMO_BY_GUN?usable-GUN_FIRST_MS:usable;
    if(!ChaserAmmoFirst(self,e))return usable;
    for(i=MAX_CLIENTS;i<level.num_entities;i++) {
        const gentity_t *g=&g_entities[i];
        if(g->inuse && g->s.eType==ET_ITEM && g->item && g->r.contents && g->item->giType==IT_WEAPON && g->item->giTag==WP_ROCKET_LAUNCHER &&
           Distance(g->r.currentOrigin,e->r.currentOrigin)<CHASER_AMMO_BY_GUN)
            return usable+(int)RouteMs(e->r.currentOrigin,g->r.currentOrigin)-GUN_FIRST_MS-GUN_AMMO_WAY_MS;
    }
    return usable;
}
static int RearmBest(gentity_t *self,float range,const float *way,int slot,
                      int *outEta,int *outWait,int *outUsable,int *outAlts,int *outTeammate,int existsOnly) {
    int cand[RP_MAX_CANDIDATES],candCount=0,i,k,best=-1,bestRank=0,bestUsable=0,bestEta=0,bestWait=0,alts=0;
    float candD[RP_MAX_CANDIDATES];
    float detourCap=way?CvarFloat("bot_chaserRearmDetour",600):0;
    const defenderState_t *mate=slot>=0?Mate(slot):NULL;
    *outTeammate=mate && mate->armed && mate->rpItem>=0?mate->rpItem:-1;
    for(i=MAX_CLIENTS;i<level.num_entities;i++) {
        gentity_t *e=&g_entities[i];float d;qboolean present;
        if(!e->inuse || e->s.eType!=ET_ITEM || !e->item)continue;
        if(FallCharged(i))continue;
        if(level.time<defender.rearmSkipUntil && (defender.rearmSkip[i>>5]&(1<<(i&31))))continue;
        present=e->r.contents!=0;
        if(!present && (defender.rpUnknown[i>>5]&(1<<(i&31)) || !defender.rpRespawnAt[i]))continue;   // unseen taken: unavailable
        if(!BG_CanItemBeGrabbed(level.gametype,&e->s,&self->client->ps) || !ItemWanted(self,e))continue;
        d=Distance(self->client->ps.origin,e->r.currentOrigin);
        if(d>range)continue;
        if(Distance(Home(),e->r.currentOrigin)>ItemHome(e) && d>DEFENDER_ITEM_NEAR &&
           !(((e->item->giType==IT_WEAPON && ChaserGunMissing(self,e->item->giTag)) || ChaserAmmoFirst(self,e)) &&
             Distance(defender.posts[0],e->r.currentOrigin)<CHASER_GUN_HOME))continue;
        if(way && detourCap>0 && Detour(self,e->r.currentOrigin,way)>detourCap)continue;
        // Keep the RP_MAX_CANDIDATES nearest by straight line; the route
        // query below is paid only for those.
        for(k=0;k<candCount && candD[k]<=d;k++);
        if(k<RP_MAX_CANDIDATES) {
            int m=min(candCount,RP_MAX_CANDIDATES-1);
            for(;m>k;m--) {cand[m]=cand[m-1];candD[m]=candD[m-1];}
            cand[k]=i;candD[k]=d;if(candCount<RP_MAX_CANDIDATES)candCount++;
        }
    }
    if(existsOnly) {
        // Whether any candidate is wanted: an unclaimed one at once; the teammate's claimed item only when this
        // defender would clearly beat its claim, a route query, so that verdict is kept for RP_EVAL_MS as the
        // full evaluation is (it ran every frame).
        *outEta=*outWait=*outUsable=*outAlts=0;
        if(candCount)Graph_Generation();
        for(k=0;k<candCount;k++)if(!(mate && mate->armed && mate->rpItem==cand[k]))return cand[k];
        if(!candCount || level.time<defender.rpClaimedCheckAt)return -1;
        defender.rpClaimedCheckAt=level.time+RP_EVAL_MS;
        for(k=0;k<candCount;k++) {
            int eta,wait,usable;
            RearmItemCost(self,cand[k],way,0,&eta,&wait,&usable);
            if(usable+RP_HYSTERESIS_MS<mate->rpUsableMs) {defender.rpClaimedCheckAt=0;return cand[k];}
        }
        return -1;
    }
    {
    float direct=way && candCount?RouteMs(self->client->ps.origin,way):0;
    for(k=0;k<candCount;k++) {
        int eta,wait,usable;
        RearmItemCost(self,cand[k],way,direct,&eta,&wait,&usable);
        if(mate && mate->armed && mate->rpItem==cand[k] && !(usable+RP_HYSTERESIS_MS<mate->rpUsableMs))continue;   // claimed, not clearly beaten
        if(NoWayTo(self,g_entities[cand[k]].r.currentOrigin)) {
            if(level.time>=defender.rearmSkipUntil)memset(defender.rearmSkip,0,sizeof(defender.rearmSkip));
            defender.rearmSkip[cand[k]>>5]|=1<<(cand[k]&31);defender.rearmSkipUntil=level.time+DEFENDER_ITEM_SKIP_MS;
            DefenderPrint("[DEFENDER] REARM_NO_WAY level=%d item=%d class=%s client=%d\n",level.time,cand[k],g_entities[cand[k]].classname,self->s.number);
            continue;
        }
        if(WaitTooLong(self,cand[k],eta))continue;
        alts++;
        {
            int rank=GunRank(self,cand[k],way,usable);
            if(best>=0 && rank>=bestRank)continue;
            best=cand[k];bestRank=rank;bestUsable=usable;bestEta=eta;bestWait=wait;}
    }
    }
    *outEta=bestEta;*outWait=bestWait;*outUsable=bestUsable;*outAlts=alts;
    return best;
}

static void RearmPlanClear(void) {
    defender.rpItem=-1;defender.rpClaimItem=-1;defender.rpWaiting=0;
}
// The errand is over without the item. skip 1: that item is left alone for DEFENDER_ITEM_SKIP_MS.
static void ErrandEnd(const char *why,int skip) {
    DefenderPrint("[DEFENDER] REARM level=%d role=%s done=%s item=%d\n",level.time,roleNames[defender.role],why,defender.rpItem);
    if(skip) {
        if(level.time>=defender.rearmSkipUntil)memset(defender.rearmSkip,0,sizeof(defender.rearmSkip));
        defender.rearmSkip[defender.rpItem>>5]|=1<<(defender.rpItem&31);defender.rearmSkipUntil=level.time+DEFENDER_ITEM_SKIP_MS;
    }
    RearmPlanClear();
}
// How long a bot has been beside an item without having it, in ms; the clock starts anew with another item, away from it (beside 0), or
// after `gap` ms in which nobody asked (0: however long). For the defenders and the flag carrier.
int Bot2_BesideItem(int client,int item,int beside,int gap) {
    static struct {int item,since,last;} at[MAX_CLIENTS];
    if(!beside) {at[client].item=0;return 0;}
    if(at[client].item!=item+1 || level.time<at[client].last || (gap && level.time-at[client].last>gap)) {at[client].item=item+1;at[client].since=level.time;}
    at[client].last=level.time;
    return level.time-at[client].since;
}

// Goes for the wanted item it can have soonest, by route time and known respawns; 1 while on the way (with `way`, a chase, only
// what lies near it). The arrival is TouchMove's (walk
// straight on within DEFENDER_ITEM_REACHED, else DefenderMove); only the
// item choice differs (RearmBest, above) and the two declared defenders
// share item claims (rpItem) so they stop racing each other for one pickup.
static int RearmPlan(int clientNum,gentity_t *self,usercmd_t *cmd,const float *way) {
    int slot=DefenderSlot(clientNum),want,topup=0;gentity_t *item;vec3_t to;
    if(slot<0)return 0;
    RearmObserve(self);
    want=Wants(self,0) || ChaserGunMissing(self,WP_FLECHETTE) || ChaserGunMissing(self,WP_ROCKET_LAUNCHER);
    if(!want && defender.rpItem<0) {
        int eta,wait,usable,alts,teammateItem;
        if(RearmBest(self,TopUp(self),NULL,slot,&eta,&wait,&usable,&alts,&teammateItem,1)>=0) {want=1;topup=1;}
    }
    if(defender.rpItem>=0 && !want && ItemWanted(self,&g_entities[defender.rpItem]) &&
       Distance(self->client->ps.origin,g_entities[defender.rpItem].r.currentOrigin)<TopUp(self))want=1;
    // bot_itemErrands: the giveup clock stands while other work (a fight at the stand, a block, a
    // chase) keeps it from the errand; a 2 s trip was given up after 8 s of it, and the item skipped for a while.
    if(cmd && defender.rpItem>=0 && defender.rpWalkedAt && level.time-defender.rpWalkedAt>200 && Bot2_ItemErrands())
        defender.rpDeadline+=level.time-defender.rpWalkedAt;
    if(cmd)defender.rpWalkedAt=level.time;   // without a command: only which item, for BaseJob
    if(defender.rpItem>=0) {
        qboolean present;
        item=&g_entities[defender.rpItem];
        present=item->inuse && item->r.contents!=0;
        if(present && defender.rpWaiting) {   // there to be grabbed: no longer a respawn wait
            defender.rpWaiting=0;defender.rpDeadline=level.time+max(DEFENDER_ITEM_GIVEUP_MS,2*defender.rpEtaMs);
        }
        // rpItem may be a
        // known-respawning item chosen on purpose while absent (rpWaiting):
        // its contents==0 is the held state, not a "someone took it" signal.
        // "Taken" is a present target's contents falling to 0 (walked onto
        // it, or it beat us to it); "dropped" is a present target no longer
        // wanted or grabbable; neither applies while legitimately waiting.
        if(!item->inuse || (present && (!want || !ItemWanted(self,item))) || (!present && !defender.rpWaiting)) {
            if(want==0 || !present) {
                defender.pickups+=!present;
                DefenderPrint("[DEFENDER] REARM level=%d role=%s done=%s item=%d ms=%d pickups=%d weapons=%d\n",level.time,roleNames[defender.role],
                    present?"dropped":"taken",defender.rpItem,level.time-defender.rpSince,defender.pickups,self->client->ps.stats[STAT_WEAPONS]);
                // The next gun is chosen at once, with the speed it arrived at, not up to RP_EVAL_MS later.
                if(ChaserGuns() && CvarFloat("bot_chaserGuns",0)>=2)defender.rpNextEval=0;
            }
            RearmPlanClear();
        } else if(cmd && !defender.rpWaiting && level.time>defender.rpDeadline) {
            // The giveup clock only runs while walking to a present item: a
            // known respawn can legitimately be waited on far longer. It
            // scales with the planned trip, fixed when the target is chosen and
            // restarted when a waited-for item comes back (the eta and wait are
            // refreshed every evaluation and shrink): base D's only mine source
            // is 7-9 s away by route and the flat 8 s gave it up on the way
            // (integ-20261001-a, keep2-20261001-a).
            ErrandEnd("giveup",1);
        }
    }
    // The errand ends when the game would refuse the item (a gun taken in passing is back on its pad 3 s later, and a pad never gives a gun
    // already held), and when the wait has become too long.
    if(defender.rpItem>=0 && Bot2_ItemErrands() && g_entities[defender.rpItem].inuse && g_entities[defender.rpItem].r.contents &&
       !BG_CanItemBeGrabbed(level.gametype,&g_entities[defender.rpItem].s,&self->client->ps)) {ErrandEnd("held",0);defender.rpNextEval=0;}
    if(defender.rpItem>=0 && defender.rpWaiting && WaitTooLong(self,defender.rpItem,RouteMs(self->client->ps.origin,g_entities[defender.rpItem].r.currentOrigin))) {
        ErrandEnd("wait",0);defender.rpNextEval=0;
    }
    if(!want) {RearmPlanClear();return 0;}
    // The chase's fallback anywhere (bot_chaserRearmAny) is asked in the same frame as the evaluation along the way
    // that found nothing, so it evaluates too; the throttle had refused it every time.
    if(level.time>=defender.rpNextEval || (!way && defender.rpWayEvalAt==level.time+1)) {
        int eta,wait,usable,alts,teammateItem,bestItem;
        defender.rpNextEval=level.time+RP_EVAL_MS;defender.rpWayEvalAt=way?level.time+1:0;
        bestItem=RearmBest(self,topup?TopUp(self):4000,way,slot,&eta,&wait,&usable,&alts,&teammateItem,0);
        if(defender.rpItem>=0) {
            const defenderState_t *mate=Mate(slot);qboolean impossible=qfalse;
            int curEta,curWait,curUsable;
            // Refresh the held item's own estimate (it gets closer every
            // tick) so the comparison, and what the teammate reads, stay current.
            RearmItemCost(self,defender.rpItem,way,way?RouteMs(self->client->ps.origin,way):0,&curEta,&curWait,&curUsable);
            defender.rpEtaMs=curEta;defender.rpWaitMs=curWait;defender.rpUsableMs=curUsable;defender.rpClaimUsableMs=curUsable;
            defender.rpWaiting=g_entities[defender.rpItem].r.contents==0;
            if(mate->armed && mate->rpItem==defender.rpItem && mate->rpUsableMs+RP_HYSTERESIS_MS<curUsable)impossible=qtrue;
            // The item it was after has no way to it any more (RearmBest just put it aside): a base stood 18 s for one (ctf4).
            if(Bot2_ItemErrands() && level.time<defender.rearmSkipUntil && (defender.rearmSkip[defender.rpItem>>5]&(1<<(defender.rpItem&31))))impossible=qtrue;
            if(impossible || (bestItem>=0 && bestItem!=defender.rpItem && GunRank(self,bestItem,way,usable)+RP_HYSTERESIS_MS<GunRank(self,defender.rpItem,way,curUsable))) {
                DefenderPrint("[DEFENDER] REARM_PLAN level=%d role=%s item=%d class=%s eta_ms=%d wait_ms=%d usable_ms=%d reason=%s alternatives=%d teammate_item=%d\n",
                    level.time,roleNames[defender.role],bestItem,bestItem>=0?g_entities[bestItem].classname:"none",eta,wait,usable,
                    impossible?"impossible":"better",alts,teammateItem);
                if(bestItem>=0) {
                    defender.rpItem=bestItem;defender.rpSince=level.time;defender.rpEtaMs=eta;defender.rpWaitMs=wait;defender.rpUsableMs=usable;
            defender.rpDeadline=level.time+max(DEFENDER_ITEM_GIVEUP_MS,2*eta+wait);
                    defender.rpWaiting=g_entities[bestItem].r.contents==0;defender.rpClaimItem=bestItem;defender.rpClaimUsableMs=usable;
                } else RearmPlanClear();
            }
        } else if(bestItem>=0) {
            DefenderPrint("[DEFENDER] REARM_PLAN level=%d role=%s item=%d class=%s eta_ms=%d wait_ms=%d usable_ms=%d reason=init alternatives=%d teammate_item=%d\n",
                level.time,roleNames[defender.role],bestItem,g_entities[bestItem].classname,eta,wait,usable,alts,teammateItem);
            defender.rpItem=bestItem;defender.rpSince=level.time;defender.rpEtaMs=eta;defender.rpWaitMs=wait;defender.rpUsableMs=usable;
            defender.rpDeadline=level.time+max(DEFENDER_ITEM_GIVEUP_MS,2*eta+wait);
            defender.rpWaiting=g_entities[bestItem].r.contents==0;defender.rpClaimItem=bestItem;defender.rpClaimUsableMs=usable;
        }
    }
    if(defender.rpItem<0)return 0;
    if(!cmd)return 1;
    if(ChaserGuns())defender.gunTripUntil=level.time+CHASER_GUN_BACK_MS;
    item=&g_entities[defender.rpItem];VectorCopy(item->r.currentOrigin,to);
    if(defender.rpWaiting && Bot2_ItemErrands() && defender.rpRespawnAt[defender.rpItem]-level.time>1200) {
        // Waiting beside it: about, not to and fro over the spot.
        vec3_t spot;
        if(StandGoal(self,to,NULL,spot)) {
            DefenderMove(clientNum,self,cmd,spot);
            MoveKeysOnly(cmd);
            return 1;
        }
    }
    // Standing REACH_GIVEUP_MS within REACH_SHORT of an item it cannot walk straight to, it leaves it.
    if(Bot2_ItemErrands()) {
        const playerState_t *ps=&self->client->ps;
        int still=!defender.rpWaiting && ps->groundEntityNum!=ENTITYNUM_NONE && Distance(ps->origin,to)<REACH_SHORT &&
            ps->velocity[0]*ps->velocity[0]+ps->velocity[1]*ps->velocity[1]<30*30;
        if(Bot2_BesideItem(clientNum,defender.rpItem,still,0)>=REACH_GIVEUP_MS) {
            Bot2_BesideItem(clientNum,0,0,0);ErrandEnd("stuck",1);defender.rpNextEval=0;
        }
    }
    TouchMove(clientNum,self,cmd,item,to,1,0);
    return 1;
}

// The mean distance from the team's respawn points (CTF respawns pick one of
// them at random) to a point.
static float SpawnDistance(gentity_t *self,const float *point) {
    gentity_t *spot=NULL;float sum=0;int n=0;
    while((spot=G_Find(spot,FOFS(classname),self->client->sess.sessionTeam==TEAM_RED?"team_CTF_redspawn":"team_CTF_bluespawn"))!=NULL) {
        sum+=Distance(spot->s.origin,point);n++;
    }
    return n?sum/n:1e9f;
}

// The self-kill reset; 1 when it killed itself. Only when a respawn is
// expected to put it much nearer its home than it is (Kejim's respawn points
// spread over the team's half; the first laps worlds reset chase D 24 times
// in ten minutes, mostly for no gain, and it fell walking back from them).
static int Reset(gentity_t *self,gentity_t *runner) {
    float far=CvarFloat("bot_defenderResetDist",1800),away,spawn;
    if(level.time-defender.resetTime<DEFENDER_RESET_MS || level.time-defender.spawnTime<CvarFloat("bot_defenderResetSpawnMs",2000) ||
       !FlagHome(self))return 0;
    // bot_defenderResetHold M (default 0): none in the first M ms of the match, which only throws the opening away.
    if(level.time-level.startTime<CvarFloat("bot_defenderResetHold",0) || level.time<defender.gunTripUntil)return 0;
    if(runner->health>0 && Distance(runner->client->ps.origin,defender.stand)<DEFENDER_RESET_CLEAR)return 0;
    away=Distance(self->client->ps.origin,Home());
    if(away<=far && !(away>1000 && Wants(self,0) && NearestItem(self,4000)<0))return 0;
    spawn=SpawnDistance(self,Home());
    if(spawn>=away*.6f)return 0;
    defender.resets++;defender.resetTime=level.time;
    DefenderPrint("[DEFENDER] RESET level=%d role=%s away=%.0f spawn=%.0f wants=%d runner_alive=%d runner_to_stand=%.0f resets=%d\n",level.time,
        roleNames[defender.role],away,spawn,Wants(self,0),runner->health>0,Distance(runner->client->ps.origin,defender.stand),defender.resets);
    G_Kill(self);
    return 1;
}

// bot_defenderMineExit "x y z;..." (2026-12-28): while a teammate has the enemy flag and the own flag is away, the carrier waits
// about the stand and nothing stands there to guard. The mines of the base defender are then not laid on the stand, where they killed the
// carrier, but on the way up these points are on: on Kejim the middle ramp, which half the enemies come by, so that the two side ramps
// stay open to the carrier. Without points it lays none meanwhile.
static int CarrierWaits(const gentity_t *self) {
    int i,team=self->client->sess.sessionTeam;
    if(defender.role!=DROLE_BASE || !CvarFloat("bot_defenderMineWait",1) || FlagHome((gentity_t *)self))return 0;
    for(i=0;i<level.maxclients;i++) {
        const gentity_t *o=&g_entities[i];
        if(o->inuse && o->client && o->health>0 && o->client->sess.sessionTeam==team && o->client->ps.powerups[team==TEAM_RED?PW_BLUEFLAG:PW_REDFLAG])return 1;
    }
    return 0;
}
static int MineOn(const gentity_t *self,int i) {return (i>=defender.mineStand)==CarrierWaits(self);}
// A live own proximity mine covering the spot.
static qboolean MineCovers(gentity_t *self,const vec3_t spot) {
    gentity_t *m=NULL;
    while((m=G_Find(m,FOFS(classname),"laserTrap"))!=NULL)
        if(m->parent==self && !m->count && Distance(m->r.currentOrigin,spot)<DEFENDER_MINE_COVER)return qtrue;
    return qfalse;
}

// bot_defenderMinesFirst: a mine in hand at its spot is put down (under a second) unless the enemy is MINE_FINISH from the stand.
#define MINE_FINISH 600.0f
static int MinesFirstOn(void) {return defender.role==DROLE_BASE && CvarFloat("bot_defenderMinesFirst",0)>0;}
// bot_defenderMinesFirst 2 (2026-12-25: a pistol is no better than a mine on the flag): with no stocked gun of its loadout the
// mine goes down with an enemy at the stand too, unless one is this close to the defender itself or no spot is near.
#define MINE_OVER_PISTOL_ENEMY 200.0f
#define MINE_OVER_PISTOL_WALK 600.0f
static int MineOverPistol(gentity_t *self) {return MinesFirstOn() && CvarFloat("bot_defenderMinesFirst",0)>=2 && !Armed(self);}
static int MineAtHand(const gentity_t *self) {
    return self->client->ps.weapon==WP_TRIP_MINE && defender.mineSpot>=0 &&
           Distance(self->client->ps.origin,defender.mineSpots[defender.mineSpot])<96;
}

// Base D lays proximity mines on its spots; 1 while it is doing so.
static int LayMines(int clientNum,gentity_t *self,gentity_t *runner,usercmd_t *cmd) {
    playerState_t *ps=&self->client->ps;int want=trap->Cvar_VariableIntegerValue("bot_defenderMines"),i,covered=0,best=-1;
    float bestD=1e9f;vec3_t aim={1,0,0};int ammo=ps->ammo[weaponData[WP_TRIP_MINE].ammoIndex];
    if(want<=0 || !defender.mineSpotCount || defender.role==DROLE_CHASE)return 0;
    if(!defender.minePress && defender.role==DROLE_BASE) {   // none laid in the way of a capture
        gentity_t *carrier;vec3_t stand;
        Bot2_CaptureMined(self,CAPTURE_NEAR,&carrier,stand);
        if(g_friendlyFire.integer && CvarFloat("bot_captureMines",1) && FlagHome(self) && carrier)return 0;
    }
    if(defender.minePress) {   // a placement pressed: confirmed by the ammo, else dropped after a second
        if(ammo<defender.mineAmmo) {
            defender.mines++;
            DefenderPrint("[DEFENDER] MINE level=%d spot=%d x=%.0f y=%.0f z=%.0f ms=%d mines=%d ammo=%d\n",level.time,defender.mineSpot,
                ps->origin[0],ps->origin[1],ps->origin[2],level.time-defender.mineSince,defender.mines,ammo);
            MineCall(clientNum,defender.mineSpot>=defender.mineStand);defender.minePress=0;defender.mineSpot=-1;
            if(ammo<=0 && defender.role==DROLE_BASE)defender.gunNext=1;
        } else if(level.time-defender.minePress>1000 ||
                  // The human view holds a press back until the hand is there, so nothing was fired: it waited the whole
                  // second at every spot, or slid past it (records/2026-12-22-mines-returns-pickups.md).
                  (trap->Cvar_VariableIntegerValue("bot_viewHuman") && level.time>defender.minePress && ps->weaponTime<=0))defender.minePress=0;
        else {cmd->weapon=WP_TRIP_MINE;return 1;}
    }
    if(defender.mineSpot>=0 && !MineOn(self,defender.mineSpot))defender.mineSpot=-1;
    if(!(ps->stats[STAT_WEAPONS]&(1<<WP_TRIP_MINE)) || ammo<1 || (!FlagHome(self) && !MinesFirstOn()) ||
       (runner->health>0 && !(defender.opening!=2 && MineOverPistol(self)) && Distance(runner->client->ps.origin,defender.stand)<(defender.opening==2?DEFENDER_MINE_CLEAR_OPENING:MinesFirstOn()?MINE_FINISH:DEFENDER_MINE_CLEAR))) {defender.mineSpot=-1;return 0;}
    if(defender.mineSpot>=0 && (MineCovers(self,defender.mineSpots[defender.mineSpot]) ||
       level.time-defender.mineSince>DEFENDER_MINE_GIVEUP_MS)) {
        if(!MineCovers(self,defender.mineSpots[defender.mineSpot])) {
            defender.mineSkipUntil[defender.mineSpot]=level.time+10000;
            DefenderPrint("[DEFENDER] MINE level=%d spot=%d giveup\n",level.time,defender.mineSpot);
        }
        defender.mineSpot=-1;
    }
    if(defender.mineSpot<0) {
        for(i=0;i<defender.mineSpotCount;i++) {
            float d;
            if(!MineOn(self,i))continue;
            if(MineCovers(self,defender.mineSpots[i])) {covered++;continue;}
            if(level.time<defender.mineSkipUntil[i])continue;
            d=Distance(ps->origin,defender.mineSpots[i]);
            if(d<bestD) {bestD=d;best=i;}
        }
        if(covered>=want || best<0)return 0;
        defender.mineSpot=best;defender.mineSince=level.time;
    }
    {
        const float *spot=defender.mineSpots[defender.mineSpot];
        if(sqrtf((spot[0]-ps->origin[0])*(spot[0]-ps->origin[0])+(spot[1]-ps->origin[1])*(spot[1]-ps->origin[1]))>32) {
            // Only the mine-spot walk skipped the keep-out test; it takes it with the edge test.
            if(ReachWalk(clientNum,self,cmd,spot,CvarFloat("bot_defenderReachEdge",1)!=0,0)) {}
            else {
                DefenderMove(clientNum,self,cmd,spot);
                MoveKeysOnly(cmd);
            }
            cmd->weapon=WP_TRIP_MINE;return 1;
        }
    }
    // On the spot: trip mine out, look at the floor, alt fire once. A
    // committed sequence still flying this close to the spot (bot_defender-
    // KeepSequence) keeps its own move; the mine waits a frame.
    if(SequenceGuard(clientNum))return 1;
    cmd->weapon=WP_TRIP_MINE;cmd->forwardmove=cmd->rightmove=0;
    cmd->angles[PITCH]=ANGLE2SHORT(80)-ps->delta_angles[PITCH];
    if(ps->weapon==WP_TRIP_MINE && ps->weaponstate==WEAPON_READY && ps->weaponTime<=0 && ps->viewangles[PITCH]>60) {
        cmd->buttons|=BUTTON_ALT_ATTACK;defender.minePress=level.time;defender.mineAmmo=ammo;
    }
    return 1;
}

// bot_defenderMinesFirst 1 (default 0; 2026-12-25: mines carried from 0:34 and never placed): mines go down while the own
// flag is away too, and before the block and the guns, whenever one is down before the known enemy arrives (it blocked from 2,500 u
// out). This is then the one rule for mines after the opening.
#define MINE_WALK_SPEED 320.0f   // to the spot, on foot
#define MINE_EXIT_ENEMY 800.0f
#define MINE_PLACE_S .8f         // look down, press, the shot's time
static int MinesFirst(gentity_t *self,const defenderSeen_t *seen) {
    const playerState_t *ps=&self->client->ps;const float *known;float near=1e9f,far,me,out=1e9f;int i;
    if(!(ps->stats[STAT_WEAPONS]&(1<<WP_TRIP_MINE)) || ps->ammo[weaponData[WP_TRIP_MINE].ammoIndex]<1)return 0;
    if(defender.minePress)return 1;   // pressed: seen through
    if(!(known=Known(self,seen)))return self->health>=CvarFloat("bot_defenderMedpack",0);   // nobody known: the medpack first when low
    for(i=0;i<defender.mineSpotCount;i++) {
        if(!MineOn(self,i) || level.time<defender.mineSkipUntil[i] || MineCovers(self,defender.mineSpots[i]))continue;
        near=min(near,Distance(ps->origin,defender.mineSpots[i]));
        if(i>=defender.mineStand)out=min(out,Distance(known,defender.mineSpots[i]));
    }
    if(near>1e8f)return 0;
    if(out<MINE_EXIT_ENEMY)return 0;   // not out on the way up with the enemy on it
    far=Distance(known,defender.stand);
    if(MineAtHand(self) && far>MINE_FINISH)return 1;
    if(MineOverPistol(self) && near<MINE_OVER_PISTOL_WALK)return Distance(known,ps->origin)>MINE_OVER_PISTOL_ENEMY;
    me=near/MINE_WALK_SPEED+MINE_PLACE_S+(ps->weapon==WP_TRIP_MINE?0:.45f);
    if(ps->weapon==WP_TRIP_MINE && defender.mineSpot>=0)me*=.7f;   // begun: not dropped at the edge of the rule
    return me*1000<ThreatMs(self,seen);
}

// Chase D's ambush post while its flag is home: the one farthest from the
// own stand (the runner meets it first) that the runner has not yet passed
// and the chaser reaches first, else its own post (-1).
static int AmbushChoose(gentity_t *self,gentity_t *runner,const defenderSeen_t *seen) {
    int i,best=-1;float bestAhead=-1,runnerLeft,vc,vd=CvarFloat("bot_chaserSpeed",450);
    const float *from=seen && seen->visible?seen->origin:defender.lastSeen;
    if(runner->health<=0 || !defender.chaseSeenTime)from=defender.enemyStand;   // it comes from its base
    runnerLeft=Distance(from,defender.stand);
    vc=seen && seen->visible?max(sqrtf(seen->velocity[0]*seen->velocity[0]+seen->velocity[1]*seen->velocity[1]),500.0f):500.0f;
    // The post it holds is kept until the runner is well past it: the throw
    // comes as the runner crosses by (the first laps worlds left each post
    // just as the runner reached it).
    if(defender.ambushPost>=0 && runner->health>0 &&
       Distance(defender.ambush[defender.ambushPost],defender.stand)<runnerLeft+500)return defender.ambushPost;
    for(i=0;i<defender.ambushCount;i++) {
        float postLeft=Distance(defender.ambush[i],defender.stand),me,them;
        if(postLeft>runnerLeft-300)continue;   // passed, or it is on it
        me=Distance(self->client->ps.origin,defender.ambush[i])*1.3f/vd+.3f;
        them=runner->health<=0?99:(runnerLeft-postLeft)/vc;
        if(me>them)continue;
        if(postLeft>bestAhead) {bestAhead=postLeft;best=i;}
    }
    return best;
}

// Moves chase D to its ambush post; 1 while it holds one.
static int AmbushMove(int clientNum,gentity_t *self,gentity_t *runner,const defenderSeen_t *seen,usercmd_t *cmd) {
    vec3_t aim={1,0,0},spot;const float *p,*o=self->client->ps.origin;
    if(defender.role!=DROLE_CHASE || !defender.ambushCount || !trap->Cvar_VariableIntegerValue("bot_chaserAmbush"))return 0;
    if(level.time>=defender.ambushNext) {
        int pick=AmbushChoose(self,runner,seen);
        defender.ambushNext=level.time+500;
        if(pick!=defender.ambushPost) {
            DefenderPrint("[DEFENDER] AMBUSH level=%d post=%d x=%.0f y=%.0f z=%.0f runner_alive=%d runner_to_stand=%.0f\n",level.time,pick,
                pick>=0?defender.ambush[pick][0]:defender.posts[0][0],pick>=0?defender.ambush[pick][1]:defender.posts[0][1],
                pick>=0?defender.ambush[pick][2]:defender.posts[0][2],runner->health>0,Distance(runner->client->ps.origin,defender.stand));
            defender.ambushPost=pick;
        }
    }
    if(defender.ambushPost<0)return 0;
    p=defender.ambush[defender.ambushPost];
    if(Distance(p,o)<=STAND_ROUND && StandGoal(self,p,Known(self,seen),spot)) {   // on the move around it, as at every other post
        DefenderMove(clientNum,self,cmd,spot);
        MoveKeysOnly(cmd);
        defender.guardMoving=1;
        return 1;
    }
    if(sqrtf((p[0]-o[0])*(p[0]-o[0])+(p[1]-o[1])*(p[1]-o[1]))<=DEFENDER_POST_REACHED && fabsf(p[2]-o[2])<64) {defender.guardMoving=0;return 1;}
    DefenderMove(clientNum,self,cmd,p);
    MoveKeysOnly(cmd);
    defender.guardMoving=1;
    return 1;
}

// bot_chaserPullClose M (L3): for M ms after chase D's carrier pull hits, its
// goal is where the carrier will land (ballistic from its perceived state),
// snapped to that cell, so the exact aim inside bot_aimDirectRange gets its shot.
static void CloseGoal(gentity_t *self,gentity_t *runner,const defenderSeen_t *seen) {
    vec3_t pt;int ms,cell;
    if(!seen)return;
    VectorCopy(seen->origin,pt);
    if(!seen->grounded && (ms=LandMs(runner,seen))>0) {
        float s=ms/1000.0f;
        pt[0]+=seen->velocity[0]*s;pt[1]+=seen->velocity[1]*s;pt[2]+=seen->velocity[2]*s-400*s*s;
    }
    if((cell=Graph_Nearest(pt,128,128))>=0) {
        const graphCell_t *c=Graph_Cell(cell);
        VectorSet(pt,c->ix*GRAPH_GRID,c->iy*GRAPH_GRID,c->z);
    }
    if(!defender.closing && CvarFloat("bot_chaserTail",0)>0) {   // it landed on another floor: no close, the goal stays
        float own=RouteSeconds(self,cell);
        if(own<0 || own>TAIL_CLOSE_S) {
            DefenderPrint("[DEFENDER] CLOSE level=%d refused own_ms=%d\n",level.time,(int)(own*1000));
            defender.closeUntil=0;return;
        }
    }
    if(!defender.closing)
        DefenderPrint("[DEFENDER] CLOSE level=%d goal=%.0f,%.0f,%.0f cell=%d distance=%.0f window_ms=%d\n",level.time,pt[0],pt[1],pt[2],cell,
            Distance(self->client->ps.origin,pt),defender.closeUntil-level.time);
    defender.closing=1;
    VectorCopy(pt,defender.chaseGoal);
}

// bot_defenderCarryLog 1: the route diagnostic. Each defender samples every
// DEFENDER_CARRY_SAMPLE_MS of a carry (CARRY_SAMPLE) and sums the carry at
// its end (CARRY): how far it was from the carrier, whether it saw it and
// had it in range, why its last shot decision did not fire, and whether its
// movement was held or airborne.
static void CarryLog(int clientNum,gentity_t *self,gentity_t *runner) {
    int carrying,k;
    if(!CvarFloat("bot_defenderCarryLog",0))return;
    carrying=runner->health>0 && runner->client->ps.powerups[self->client->sess.sessionTeam==TEAM_RED?PW_REDFLAG:PW_BLUEFLAG];
    if(carrying && !defender.carryOn) {
        defender.carryOn=1;defender.carryStart=defender.carryNext=level.time;
        defender.carrySamples=defender.carryVisible=defender.carryInRange=defender.carryHold=defender.carryAir=defender.carryDead=0;
        memset(defender.carryPre,0,sizeof(defender.carryPre));defender.carryDistSum=0;defender.carryDistMin=1e9f;
        defender.carryShots=defender.shots;defender.carryPulls=defender.carrierPulls;defender.carryThrows=defender.throws;
        defender.carryHits=defender.damageHits;
    }
    if(!defender.carryOn)return;
    if(!carrying) {
        char line[320]="";
        for(k=0;k<=PRE_REASONS;k++)
            if(defender.carryPre[k])Q_strcat(line,sizeof(line),va(" pre_%s=%d",k<PRE_REASONS?preNames[k]:"none",defender.carryPre[k]));
        DefenderPrint("[DEFENDER] CARRY level=%d role=%s ms=%d end=%s samples=%d visible=%d in_range=%d hold=%d air=%d dead=%d dist_mean=%.0f dist_min=%.0f shots=%d pulls=%d throws=%d hits=%d%s\n",
            level.time,roleNames[defender.role],level.time-defender.carryStart,runner->health<=0?"killed":FlagHome(self)?"captured":"other",
            defender.carrySamples,defender.carryVisible,defender.carryInRange,defender.carryHold,defender.carryAir,defender.carryDead,
            defender.carrySamples?defender.carryDistSum/defender.carrySamples:0.0f,defender.carrySamples?defender.carryDistMin:0.0f,
            defender.shots-defender.carryShots,defender.carrierPulls-defender.carryPulls,defender.throws-defender.carryThrows,
            defender.damageHits-defender.carryHits,line);
        defender.carryOn=0;return;
    }
    if(level.time>=defender.carryNext) {
        const movement_t *mv=Move_State(clientNum);const float *o=self->client->ps.origin,*r=runner->client->ps.origin;
        int react=trap->Cvar_VariableIntegerValue("bot_defenderReactMs"),hold=mv && mv->declineHold.active;
        int air=self->client->ps.groundEntityNum==ENTITYNUM_NONE,dead=self->health<=0,visible,inRange,pre;
        float dist=Distance(o,r),range=CvarFloat("bot_defenderShootRange",1500);const defenderSeen_t *seen;
        if(range<=0)range=1500;
        seen=Perceived(react<0?0:react>1000?1000:react);
        visible=seen && seen->visible;inRange=visible && dist<range;
        pre=level.time-defender.lastPreTime<=60?defender.lastPre:PRE_REASONS;
        defender.carryNext=level.time+DEFENDER_CARRY_SAMPLE_MS;
        defender.carrySamples++;defender.carryVisible+=visible;defender.carryInRange+=inRange;defender.carryHold+=hold;
        defender.carryAir+=air;defender.carryDead+=dead;defender.carryPre[pre]++;defender.carryDistSum+=dist;
        if(dist<defender.carryDistMin)defender.carryDistMin=dist;
        DefenderPrint("[DEFENDER] CARRY_SAMPLE level=%d role=%s t=%d distance=%.0f visible=%d in_range=%d pre=%s weap=%s hold=%d air=%d dead=%d chasing=%d closing=%d returning=%d blocking=%d self=%.0f,%.0f,%.0f speed=%.0f runner=%.0f,%.0f,%.0f runner_speed=%.0f goal=%.0f,%.0f,%.0f melee=%s\n",
            level.time,roleNames[defender.role],level.time-defender.carryStart,dist,visible,inRange,pre<PRE_REASONS?preNames[pre]:"none",
            pre==PRE_WEAPON && defender.lastWeap?defender.lastWeap:"-",
            hold,air,dead,defender.chasing,defender.closing,defender.returning,defender.blocking,o[0],o[1],o[2],
            sqrtf(self->client->ps.velocity[0]*self->client->ps.velocity[0]+self->client->ps.velocity[1]*self->client->ps.velocity[1]),r[0],r[1],r[2],
            sqrtf(runner->client->ps.velocity[0]*runner->client->ps.velocity[0]+runner->client->ps.velocity[1]*runner->client->ps.velocity[1]),
            defender.moveGoal[0],defender.moveGoal[1],defender.moveGoal[2],defender.meleeWhy?defender.meleeWhy:"-");
    }
}

static void DefenderCommand(int clientNum,int time,usercmd_t *cmd);
// bot_defenderViewLog 1 (default 0), a diagnostic: a VIEW line for every frame
// whose view turns 8 degrees or more, with what wrote it (SetView calls, movement
// commands), whether it moved or chased, and the frame's shot decision.
// bot_defenderTeamPowers (default 0 off): a defender-layer bot that knows team heal or team energize uses it when the
// frame's one generic_cmd is free (Speed, a throw or protect come first): a teammate it would reach (the native
// radius, 256 u x 1 / 1.5 / 2 by level, and its target rule: ForcePowerUsableOn and BE_TeamPowerTargetOk) is under
// bot_defenderTeamHealBelow health (default 75) for heal, or under bot_defenderTeamForceBelow Force (default 60) for
// energize, and the bot keeps bot_defenderTeamReserve Force (default 25) above the power's cost after it. The native
// debounce paces it. Before this no Bot2 bot used either power; it is the base defender's job.
int ForcePowerUsableOn(gentity_t *attacker,gentity_t *other,forcePowers_t forcePower);
qboolean WP_ForcePowerUsable(gentity_t *self,forcePowers_t forcePower);
qboolean BE_TeamPowerTargetOk(gentity_t *self,gentity_t *ent,forcePowers_t forcePower);
static struct {int used[2];} teamPowers[MAX_CLIENTS];
static void TeamPowers(int clientNum,gentity_t *self,usercmd_t *cmd) {
    static const forcePowers_t powers[2]={FP_TEAM_HEAL,FP_TEAM_FORCE};
    playerState_t *ps=&self->client->ps;int k,i;gentity_t *carrier;
    if(self->health<=0 || cmd->generic_cmd || !CvarFloat("bot_defenderTeamPowers",0))return;
    carrier=LowCarrier(self);   // bot_defenderEnergizeFc: no reserve is kept from it
    {   // the opening waits until all its teammates need it (OpeningEnergize)
        int slot=DefenderSlot(clientNum);
        if(slot>=0 && defenders[slot].client==clientNum && defenders[slot].opening==1)return;
    }
    for(k=0;k<2;k++) {
        forcePowers_t p=powers[k];int lv=ps->fd.forcePowerLevel[p],need=0,rich;float radius=256;
        if(!(ps->fd.forcePowersKnown&(1<<p)) || lv<=0 || ps->fd.forcePowerDebounce[p]>=level.time)continue;
        rich=ps->fd.forcePower>=forcePowerNeeded[lv][p]+(int)CvarFloat("bot_defenderTeamReserve",25);
        if(!rich && (p!=FP_TEAM_FORCE || !carrier || ps->fd.forcePower<forcePowerNeeded[lv][p]))continue;
        if(!WP_ForcePowerUsable(self,p))continue;
        if(lv==FORCE_LEVEL_2)radius*=1.5f;else if(lv>=FORCE_LEVEL_3)radius*=2;
        for(i=0;i<MAX_CLIENTS;i++) {
            gentity_t *o=&g_entities[i];
            if(o==self || !o->inuse || !o->client || o->health<=0 || !OnSameTeam(self,o) || (!rich && o!=carrier))continue;
            if(Distance(o->client->ps.origin,ps->origin)>radius)continue;
            if(p==FP_TEAM_HEAL?o->client->ps.stats[STAT_HEALTH]>=CvarFloat("bot_defenderTeamHealBelow",75) ||
                                o->client->ps.stats[STAT_HEALTH]>=o->client->ps.stats[STAT_MAX_HEALTH]:
                               o->client->ps.fd.forcePower>=CvarFloat("bot_defenderTeamForceBelow",60))continue;
            if(!ForcePowerUsableOn(self,o,p) || !BE_TeamPowerTargetOk(self,o,p))continue;
            need=1;break;
        }
        if(!need)continue;
        cmd->generic_cmd=p==FP_TEAM_HEAL?GENCMD_FORCE_HEALOTHER:GENCMD_FORCE_FORCEPOWEROTHER;
        teamPowers[clientNum].used[k]++;
        DefenderPrint("[DEFENDER] TEAM_POWER level=%d client=%d power=%s for=%d health=%d force=%d uses=%d\n",level.time,clientNum,
            k?"energize":"heal",i,g_entities[i].client->ps.stats[STAT_HEALTH],g_entities[i].client->ps.fd.forcePower,teamPowers[clientNum].used[k]);
        return;
    }
}

// bot_defenderLightForce (a forcepowers string, default empty: off): the base defender carries a second, light-side
// loadout: dark by default, light only while an allied carrier is low on health and high on Force, when a heal helps
// it and energize does not. A Force config takes effect only at a spawn (WP_InitForcePowers through
// forceDoInit), as for a player who changes it, so the switch is a self-kill: with an allied carrier alive under
// bot_defenderLightFcHealth health (default 50) and at or over bot_defenderLightFcForce Force (default 75) - energize
// would not help it, a heal would - a dark base defender takes the light loadout and kills itself, respawning in its
// base with team heal. Once no ally carries the flag the dark loadout is set back, for its next spawn (no self-kill).
// At most one switch every bot_defenderLightMs (default 20,000).
static struct {int light,switched;char dark[MAX_FORCE_INFO_SIZE];} defenderSide[MAX_CLIENTS];
static void LightSwitch(int clientNum,gentity_t *self) {
    char light[MAX_FORCE_INFO_SIZE];int slot=DefenderSlot(clientNum),i;gentity_t *fc=NULL;bot_state_t *bs=botstates[clientNum];
    trap->Cvar_VariableStringBuffer("bot_defenderLightForce",light,sizeof(light));
    if(!light[0] || !bs || slot<0 || defenders[slot].role!=DROLE_BASE)return;
    for(i=0;i<MAX_CLIENTS;i++) {
        gentity_t *o=&g_entities[i];
        if(o==self || !o->inuse || !o->client || o->health<=0 || !OnSameTeam(self,o))continue;
        if(o->client->ps.powerups[self->client->sess.sessionTeam==TEAM_RED?PW_BLUEFLAG:PW_REDFLAG]) {fc=o;break;}
    }
    if(defenderSide[clientNum].light) {
        if(!fc) {   // back to dark at the next spawn
            Q_strncpyz(bs->forceinfo,defenderSide[clientNum].dark,sizeof(bs->forceinfo));
            self->client->ps.fd.forceDoInit=1;defenderSide[clientNum].light=0;
            DefenderPrint("[DEFENDER] FORCE_SIDE level=%d client=%d side=dark at=spawn\n",level.time,clientNum);
        }
        return;
    }
    if(!fc || self->health<=0 || level.time-defenderSide[clientNum].switched<(int)CvarFloat("bot_defenderLightMs",20000))return;
    if(fc->health>=CvarFloat("bot_defenderLightFcHealth",50) || fc->client->ps.fd.forcePower<CvarFloat("bot_defenderLightFcForce",75))return;
    if(self->client->ps.fd.forceSide==FORCE_LIGHTSIDE)return;
    Q_strncpyz(defenderSide[clientNum].dark,bs->forceinfo,sizeof(defenderSide[clientNum].dark));
    Q_strncpyz(bs->forceinfo,light,sizeof(bs->forceinfo));
    defenderSide[clientNum].light=1;defenderSide[clientNum].switched=level.time;
    self->client->ps.fd.forceDoInit=1;
    DefenderPrint("[DEFENDER] FORCE_SIDE level=%d client=%d side=light fc=%d fc_health=%d fc_force=%d\n",level.time,clientNum,
        fc->s.number,fc->health,fc->client->ps.fd.forcePower);
    G_Kill(self);
}

// The last resort of bot_keepMoving, where no spot was found: a defender-layer bot that has stood still on the ground for 1.5 s with no
// movement input of its own paces side to side at walk input, 500 ms each way, while it keeps its aim. Both sides must have floor out to
// 128 u (a ledge, a hurt or liquid volume: it stands).
static struct {int stillSince,phase;} idleStrafe[MAX_CLIENTS];
static qboolean IdleSideOk(gentity_t *self,const vec3_t side) {
    trace_t tr;vec3_t from,to,down;const vec3_t mins={-15,-15,-24},maxs={15,15,40};
    int k;
    VectorCopy(self->client->ps.origin,from);
    for(k=1;k<=4;k++) {
        VectorMA(self->client->ps.origin,32.0f*k,side,to);
        trap->Trace(&tr,from,mins,maxs,to,self->s.number,MASK_PLAYERSOLID,qfalse,0,0);
        if(tr.startsolid || tr.fraction<1)return qfalse;
        VectorCopy(to,down);down[2]-=STEPSIZE+8;
        trap->Trace(&tr,to,mins,maxs,down,self->s.number,MASK_PLAYERSOLID|CONTENTS_LAVA|CONTENTS_SLIME|CONTENTS_TRIGGER,qfalse,0,0);
        if(tr.startsolid || tr.fraction>=1 || tr.plane.normal[2]<=.7f || (tr.contents&(CONTENTS_LAVA|CONTENTS_SLIME|CONTENTS_TRIGGER)))
            return qfalse;
        VectorCopy(tr.endpos,from);from[2]+=.125f;
    }
    return qtrue;
}
static void IdleStrafe(int clientNum,gentity_t *self,usercmd_t *cmd) {
    playerState_t *ps=&self->client->ps;vec3_t fwd,right,left;int dir;
    if(!Bot2_KeepMoving() || self->health<=0)return;
    if(cmd->forwardmove || cmd->rightmove || cmd->upmove || ps->groundEntityNum==ENTITYNUM_NONE ||
       (VectorLength(ps->velocity)>15 && !idleStrafe[clientNum].stillSince)) {idleStrafe[clientNum].stillSince=0;return;}
    if(!idleStrafe[clientNum].stillSince) {idleStrafe[clientNum].stillSince=level.time;return;}
    if(level.time-idleStrafe[clientNum].stillSince<1500)return;
    dir=((level.time-idleStrafe[clientNum].stillSince)/500)&1?-1:1;
    AngleVectors(ps->viewangles,fwd,right,NULL);right[2]=0;VectorNormalize(right);
    if(dir<0)VectorScale(right,-1,right);
    VectorScale(right,-1,left);
    if(!IdleSideOk(self,right) || !IdleSideOk(self,left))return;   // a spot beside a drop: stand still
    cmd->rightmove=(signed char)(dir>0?64:-64);
}

// Speed runs for 20 s and no Force comes back meanwhile; home from its trip the base defender switches it off
// (a second press does), so that there is a throw or an energize again when the enemy comes.
#define SPEED_OFF_LEFT 3000      // not for the last moments of it
static void SpeedOff(gentity_t *self,usercmd_t *cmd) {
    const playerState_t *ps=&self->client->ps;const defenderState_t *d;int slot=DefenderSlot(self->s.number);
    if(slot<0 || self->health<=0)return;
    d=&defenders[slot];
    if(!d->armed || d->role!=DROLE_BASE || d->chasing || d->returning || d->carryingHome || d->opening || cmd->generic_cmd || cmd->upmove>0 ||
       !(ps->fd.forcePowersActive&(1<<FP_SPEED)) || ps->fd.forcePowerDuration[FP_SPEED]-level.time<SPEED_OFF_LEFT ||
       ps->forceAllowDeactivateTime>=level.time || ps->groundEntityNum==ENTITYNUM_NONE || ps->fd.forcePower>=75 ||
       ((Distance(ps->origin,d->stand)>=FORCE_TRIP*.6f || Distance(ps->origin,d->moveGoal)>=FORCE_TRIP*.6f) && !SavesForCarrier(self->s.number)) ||
       Move_SequenceActive(self->s.number))return;
    cmd->generic_cmd=GENCMD_FORCE_SPEED;
    DefenderPrint("[DEFENDER] SPEED_OFF level=%d left_ms=%d force=%d\n",level.time,ps->fd.forcePowerDuration[FP_SPEED]-level.time,ps->fd.forcePower);
}

// bot_closeFights: a charged pistol without a shot this frame (something in the way, the target gone or out
// of range) stays charged for the next one. Letting go of the button fires it: 269 of 878 charges in four matches went into what
// blocked them, one of them into the own chaser's back, which it pushed off a ledge.
static void KeepCharge(int clientNum,gentity_t *self,usercmd_t *cmd) {
    const playerState_t *ps=&self->client->ps;
    if(!defender.armed || self->health<=0 || ps->weapon!=WP_BRYAR_PISTOL || ps->weaponstate!=WEAPON_CHARGING_ALT || cmd->weapon!=WP_BRYAR_PISTOL ||
       defender.weapon!=WP_BRYAR_PISTOL || (cmd->buttons&(BUTTON_ATTACK|BUTTON_ALT_ATTACK)) ||
       (defender.lastPreTime==level.time && defender.lastPre==PRE_FIRED) || !CloseFights())return;
    cmd->buttons|=BUTTON_ALT_ATTACK;
}

void Bot2_DefenderCommand(int clientNum,int time,usercmd_t *cmd) {
    int slot=DefenderSlot(clientNum);gentity_t *self=&g_entities[clientNum];
    if(slot>=0) {defenders[slot].viewSets=defenders[slot].viewMoves=0;}
    DefenderCommand(clientNum,time,cmd);
    if(slot>=0)KeepCharge(clientNum,self,cmd);
    TeamPowers(clientNum,self,cmd);
    LightSwitch(clientNum,self);
    SpeedOff(self,cmd);
    // On the light side it has Protect and no Speed; with a heal still to spare it protects itself as the camper does.
    if(slot>=0 && defenders[slot].armed && defenders[slot].role==DROLE_BASE && self->health>0 && !cmd->generic_cmd &&
       (self->client->ps.fd.forcePowersKnown&(1<<FP_PROTECT)) && self->client->ps.fd.forcePower>=75)Bot2_ProtectCommand(clientNum,cmd);
    IdleStrafe(clientNum,self,cmd);
    if(slot>=0 && defenders[slot].armed && self->health>0 && trap->Cvar_VariableIntegerValue("bot_defenderViewLog")) {
        const defenderState_t *d=&defenders[slot];
        float turn=AngleNormalize180(SHORT2ANGLE(cmd->angles[YAW]+self->client->ps.delta_angles[YAW])-self->client->ps.viewangles[YAW]);
        if(fabsf(turn)>=8)
            DefenderPrint("[DEFENDER] VIEW level=%d role=%s turn=%.1f sets=%d moves=%d moving=%d chasing=%d pre=%s ground=%d f=%d r=%d\n",level.time,
                roleNames[d->role],turn,d->viewSets,d->viewMoves,d->guardMoving,d->chasing,
                d->lastPreTime==level.time?preNames[d->lastPre]:"none",self->client->ps.groundEntityNum!=ENTITYNUM_NONE,cmd->forwardmove,cmd->rightmove);
    }
}

// Aiming, shooting and throwing at the target, after the frame's movement:
// the splash brace, the idle aim, then a lethal throw, the carrier pull or a
// shot (bot_defender's mode). Shared by every role; the camper's target is an
// enemy defender.
// bot_defenderMelee (default 1): with no stocked weapon and the
// target seen within bot_defenderMeleeRange (default 250), draw the saber, walk
// straight at it while there is floor a step below the next 48 u (traced), and
// swing within 96 u.
// In the 4v4 every bot stood still for seven minutes: both chase D's out of
// ammo beside the enemy carriers, who held on their own stands
// (records/2026-10-02-b3-stalls.md). It walks into the enemy stand's keep-out
// box only while the enemy flag is not on the stand. 1 when it took the frame.
// bot_defenderPistol (default 1: get the pistol online, an
// unlimited-ammo starting weapon; do not shoot at a reflecting saber
// but other gun users (enemy base and chase) are good targets for the
// pistol alt fire): with no stocked loadout weapon, a bot that owns
// the Bryar pistol fires its charged alt (bot_defenderPistolChargeMs, default
// 1,000) at a target not holding an active saber; at one that does, the saber
// fallback (Melee). A stocked loadout weapon takes over again through
// ChooseWeapon (the pistol is not in the loadout, so it scores nothing).
// How fast the target runs away from it, level (u/s; below 0 it comes closer).
static float RunsAway(gentity_t *self,gentity_t *target) {
    float dx=target->client->ps.origin[0]-self->client->ps.origin[0],dy=target->client->ps.origin[1]-self->client->ps.origin[1];
    return (target->client->ps.velocity[0]*dx+target->client->ps.velocity[1]*dy)/max(1,sqrtf(dx*dx+dy*dy));
}
// The saber reaches 60 units from middle to middle. Behind a target that runs as fast as it does it swings at air: in eight
// matches 20 to 55 damage a second within 60, 2 to 6 behind one at 60 to 100, and most of the swinging was there. From
// MELEE_TAIL on it takes the pistol, which a saber does not block from behind, and the saber again within MELEE_TAIL_BACK.
#define MELEE_TAIL 90.0f
#define MELEE_TAIL_BACK 60.0f
#define MELEE_RUNS 150.0f
static qboolean PistolOk(gentity_t *self,gentity_t *target) {
    const playerState_t *t=&target->client->ps;float far=CvarFloat("bot_defenderPistolFar",0);
    // bot_defenderPistolFar R (default 0; 200 used, 2026-12-22; the pistol for a target out of saber range):
    // past R units a saber in the target's hand no longer keeps the pistol away; the saber is back within 3/4 R. Unarmed,
    // it ran 4 s behind a carrier with nothing drawn but its saber (records/2026-12-22-pistol-far.md).
    {
        int drawn=defender.weapon==WP_BRYAR_PISTOL;float reach=far*(drawn?.75f:1);
        if(CloseFights() && RunsAway(self,target)>(drawn?0:MELEE_RUNS))reach=min(reach,drawn?MELEE_TAIL_BACK:MELEE_TAIL);
        if(far>0 && Distance(self->client->ps.origin,target->r.currentOrigin)<=reach)far=0;
    }
    return CvarFloat("bot_defenderPistol",1) && (self->client->ps.stats[STAT_WEAPONS]&(1<<WP_BRYAR_PISTOL)) &&
           (far>0 || !(t->weapon==WP_SABER && !t->saberHolstered));
}
// A saber blocks only what comes from in front (WP_SaberCanBlock): the charged pistol waits until a target with its saber
// out looks elsewhere, as a carrier running home does.
static int SaberFaces(gentity_t *self,gentity_t *target) {
    const playerState_t *t=&target->client->ps;
    return CvarFloat("bot_defenderPistolFar",0)>0 && t->weapon==WP_SABER && !t->saberHolstered &&
           InFront(self->client->ps.origin,(float*)t->origin,(float*)t->viewangles,.3f);
}
// The weapon to hold: the saber sooner than a gun without a shot in it. With the target out of sight for a moment, or itself
// off the ground, a base put its saber away beside the thief for a repeater with 6 rounds, whose alt takes 15 (2026-12-27).
static int HoldWeapon(gentity_t *self) {
    if(defender.weapon && defender.weapon!=WP_BRYAR_PISTOL && CloseFights() && !Armed(self) && !LastShots(self) &&
       (self->client->ps.stats[STAT_WEAPONS]&(1<<WP_SABER)))return WP_SABER;
    return defender.weapon;
}
static void PistolChoose(gentity_t *self,gentity_t *target) {
    int k;
    if(!Armed(self) && !LastShots(self) && PistolOk(self,target)) {
        if(defender.weapon!=WP_BRYAR_PISTOL) {
            defender.pistols++;
            DefenderPrint("[DEFENDER] PISTOL level=%d role=%s target=%d distance=%.0f from=%d pistols=%d\n",level.time,roleNames[defender.role],
                target->s.number,Distance(self->client->ps.origin,target->r.currentOrigin),defender.weapon,defender.pistols);
            defender.weapon=WP_BRYAR_PISTOL;defender.mode=BOT2_AIM_ALT;defender.switchTime=level.time;
        }
    } else if(defender.weapon==WP_BRYAR_PISTOL) {
        // Back to the loadout: a stocked weapon if there is one, else its first.
        for(k=0;k<defender.loadoutCount;k++)if(Stocked(self,k))break;
        if(k>=defender.loadoutCount)for(k=0;k<defender.loadoutCount;k++)if(HasShot(self,k))break;
        if(k>=defender.loadoutCount)k=0;
        if(defender.loadoutCount) {defender.weapon=defender.loadout[k];defender.mode=defender.loadoutMode[k];defender.switchTime=level.time;}
    }
}

// bot_closeFights: in saber reach of `yaw`'s target, sideways round it, in when it is a bit off, and
// back while the saber is still coming out. It takes the other way round every MELEE_SIDE_MS, sooner when that way is
// closed (no headway, or the floor ends there), and keeps still only when both are.
#define MELEE_REACH 96.0f
#define MELEE_CLOSE 52.0f
#define MELEE_SIDE_MS 700
static void MeleeMove(gentity_t *self,float yaw,float d,usercmd_t *cmd) {
    const playerState_t *ps=&self->client->ps;int k,held=level.time-defender.meleeSideAt;
    int out=ps->weapon==WP_SABER && ps->weaponstate!=WEAPON_RAISING && ps->weaponstate!=WEAPON_DROPPING;
    float v=sqrtf(ps->velocity[0]*ps->velocity[0]+ps->velocity[1]*ps->velocity[1]);
    if(!defender.meleeSide || held<0 || held>2*MELEE_SIDE_MS) {defender.meleeSide=Q_flrand(0.0f,1.0f)<.5f?-1:1;defender.meleeSideAt=level.time;}
    else if(held>=MELEE_SIDE_MS || (held>=200 && v<60)) {defender.meleeSide=-defender.meleeSide;defender.meleeSideAt=level.time;}
    for(k=0;k<2;k++) {
        int f=!out?-127:d>MELEE_CLOSE?127:0,r=defender.meleeSide*127;
        if(!Move_GuestEdgeAhead(self->s.number,yaw-RAD2DEG(atan2f((float)r,(float)f)))) {cmd->forwardmove=(signed char)f;cmd->rightmove=(signed char)r;return;}
        defender.meleeSide=-defender.meleeSide;defender.meleeSideAt=level.time;
    }
    cmd->forwardmove=cmd->rightmove=0;
}

static int Melee(gentity_t *self,gentity_t *target,const defenderSeen_t *seen,usercmd_t *cmd) {
    playerState_t *ps=&self->client->ps;vec3_t delta,ahead;float d,yaw,way,pitch,horizontal;gentity_t *home;
    defender.meleeWhy=!CvarFloat("bot_defenderMelee",1)?"off":Armed(self) || LastShots(self)?"armed":PistolOk(self,target)?"pistol":!seen || !seen->visible?"unseen":
        target->health<=0?"dead":ps->groundEntityNum==ENTITYNUM_NONE?"air":!(ps->stats[STAT_WEAPONS]&(1<<WP_SABER))?"nosaber":NULL;
    if(defender.meleeWhy) {defender.meleeOn=defender.meleeEdge=0;return 0;}
    d=Distance(ps->origin,target->r.currentOrigin);
    if(d>=CvarFloat("bot_defenderMeleeRange",250)) {defender.meleeWhy="range";defender.meleeOn=defender.meleeEdge=0;return 0;}
    defender.meleeWhy="on";
    VectorSubtract(target->r.currentOrigin,ps->origin,delta);
    horizontal=sqrtf(delta[0]*delta[0]+delta[1]*delta[1]);
    yaw=atan2f(delta[1],delta[0])*180/(float)M_PI;pitch=-atan2f(delta[2],max(1,horizontal))*180/(float)M_PI;
    way=yaw;   // where the keys take it
    VectorSet(ahead,ps->origin[0]+cosf(yaw*(float)M_PI/180)*48,ps->origin[1]+sinf(yaw*(float)M_PI/180)*48,ps->origin[2]);
    home=EnemyFlag(self,qfalse);
    ps->saberHolstered=0;cmd->weapon=WP_SABER;
    cmd->angles[YAW]=ANGLE2SHORT(yaw)-ps->delta_angles[YAW];cmd->angles[PITCH]=ANGLE2SHORT(pitch)-ps->delta_angles[PITCH];
    // Floor ahead by a trace, not the graph: the flag pedestal a carrier holds
    // on is no graph floor, and a graph check stopped the saber 97 u short of it.
    {
        vec3_t top,bottom;trace_t tr;
        VectorSet(top,ahead[0],ahead[1],ahead[2]+STEPSIZE);VectorSet(bottom,ahead[0],ahead[1],ahead[2]-2*STEPSIZE);
        trap->Trace(&tr,top,self->r.mins,self->r.maxs,bottom,self->s.number,MASK_PLAYERSOLID,qfalse,0,0);
        cmd->forwardmove=!tr.startsolid && !tr.allsolid && tr.fraction<1 && tr.plane.normal[2]>=.7f &&
            !(home && InFlagBox(ahead,home->r.currentOrigin,CvarFloat("bot_defenderFlagKeepOutMargin",40)))?127:0;
    }
    cmd->rightmove=cmd->upmove=0;
    if(d<MELEE_REACH && CloseFights() && RunsAway(self,target)<MELEE_RUNS) {MeleeMove(self,yaw,d,cmd);way=yaw-RAD2DEG(atan2f((float)cmd->rightmove,(float)cmd->forwardmove));}
    // bot_defenderMeleeEdge (default 1; Kejim base D falls -2.06 +- 0.69 a world, chase D -2.12 +- 0.86,
    // records/2026-10-06-base-walkway-goals.md): the movement's guest brake test (Move_GuestEdgeAhead)
    // as well: floor ending along the heading within the stopping distance releases
    // the keys; along the velocity, the keys push against the velocity.
    if(CvarFloat("bot_defenderMeleeEdge",1)) {
        int edge=Move_GuestEdgeAhead(self->s.number,way);
        if(edge)cmd->forwardmove=cmd->rightmove=0;
        if(edge==2) {
            float rel=DEG2RAD(atan2f(ps->velocity[1],ps->velocity[0])*180/(float)M_PI-yaw);
            cmd->forwardmove=(signed char)(-cosf(rel)*127);cmd->rightmove=(signed char)(sinf(rel)*127);
        }
        if(edge && !defender.meleeEdge)
            DefenderPrint("[DEFENDER] MELEE_EDGE level=%d role=%s kind=%s speed=%.0f x=%.0f y=%.0f z=%.0f\n",level.time,roleNames[defender.role],
                edge==2?"brake":"hold",sqrtf(ps->velocity[0]*ps->velocity[0]+ps->velocity[1]*ps->velocity[1]),ps->origin[0],ps->origin[1],ps->origin[2]);
        defender.meleeEdge=edge;
    }
    cmd->buttons&=~(BUTTON_ALT_ATTACK|BUTTON_FORCEPOWER);
    if(d<96)cmd->buttons|=BUTTON_ATTACK;
    if(!defender.meleeOn) {
        defender.meleeOn=1;defender.melees++;
        DefenderPrint("[DEFENDER] MELEE level=%d role=%s target=%d distance=%.0f melees=%d\n",level.time,roleNames[defender.role],
            target->s.number,d,defender.melees);
    }
    return 1;
}

// bot_closeFights: an enemy in sight within NEAR_FOE is fought when the target is over
// NEAR_FAR away and had no shot lined up in the last NEAR_HOT_MS. The target, its engage wait and the way it goes stay: only the
// gun turns. A bot stayed on a far carrier with an enemy beside it 105 s of a 20-minute match, once body to body for 2 s, neither
// attacking the other (records/2026-12-25-twenty-minutes.md).
#define NEAR_FOE 200.0f
#define NEAR_FOE_KEEP 260.0f
#define NEAR_FAR 300.0f
#define NEAR_HOT_MS 700
static void EngageTarget(gentity_t *self,gentity_t *runner,const defenderSeen_t *seen,usercmd_t *cmd,int react);
static gentity_t *NearFoe(gentity_t *self,gentity_t *runner,int react,const defenderSeen_t **out) {
    const float *me=self->client->ps.origin;int i,best=-1;float bestD=0;
    if(!CloseFights() || (defender.fireTime>=0 && !defender.outcomeDone) ||
       (runner->health>0 && Distance(me,runner->client->ps.origin)<NEAR_FAR) || (defender.farHot && level.time-defender.farHot<NEAR_HOT_MS))return NULL;
    for(i=0;i<level.maxclients;i++) {
        const defenderSeen_t *s;float d;
        if(i==defender.target || !TargetCandidate(self,i) || g_entities[i].health<=0 || g_entities[i].client->ps.fallingToDeath)continue;
        s=PerceivedOf(Sights((int)(defenderCur-defenders),i),react);
        if(!s || !s->visible || fabsf(s->origin[2]-me[2])>100)continue;
        d=Distance(s->origin,me);
        if(d>=(i+1==defender.nearFoe?NEAR_FOE_KEEP:NEAR_FOE))continue;
        if(i+1==defender.nearFoe)d*=.6f;
        if(best<0 || d<bestD) {best=i;bestD=d;*out=s;}
    }
    return best<0?NULL:&g_entities[best];
}
// Called before Engage: with an enemy in view, however far, its aim starts the hand over every frame, and it never got to the mine. 1 when it
// has the frame's gun and view.
static int ShootMinesNow(int clientNum,gentity_t *self,const defenderSeen_t *seen,usercmd_t *cmd) {
    vec3_t view;int w,m,fire,shoot;
    if(self->client->ps.weaponstate==WEAPON_CHARGING || self->client->ps.weaponstate==WEAPON_CHARGING_ALT)return 0;
    shootFoeMines=CampClear(self,seen)>0;
    shoot=(shootFoeMines || CaptureClear(self,seen)) && Bot2_ShootMines(self,view,&w,&m,&fire);
    shootFoeMines=0;
    if(!shoot)return 0;
    cmd->weapon=w;defender.over="clear_mines";
    // It stands for the shot: walking past, the view was never on a mine.
    if(self->client->ps.groundEntityNum!=ENTITYNUM_NONE && !SequenceGuard(clientNum))cmd->forwardmove=cmd->rightmove=cmd->upmove=0;
    if(!SetView(self,view,cmd,0) && fire)cmd->buttons|=m==BOT2_AIM_ALT?BUTTON_ALT_ATTACK:BUTTON_ATTACK;
    return 1;
}
static void Engage(gentity_t *self,gentity_t *runner,const defenderSeen_t *seen,usercmd_t *cmd,int react) {
    const defenderSeen_t *nearSeen=NULL;gentity_t *foe=NULL;int target=defender.target,since=defender.engageSince,last=defender.engageLast;
    if(!(defender.guardMoving && cmd->weapon==WP_TRIP_MINE && defender.job && strstr(defender.job,"mines")))foe=NearFoe(self,runner,react,&nearSeen);
    if(!foe) {
        defender.nearFoe=0;
        EngageTarget(self,runner,seen,cmd,react);
        if(defender.lastPreTime==level.time && (defender.lastPre==PRE_FIRED || defender.lastPre==PRE_REFIRE || defender.lastPre==PRE_PACE ||
           defender.lastPre==PRE_ALIGN || (defender.lastPre==PRE_ENGAGE && runner->client->ps.powerups[self->client->sess.sessionTeam==TEAM_RED?PW_REDFLAG:PW_BLUEFLAG])))
            defender.farHot=level.time;
        return;
    }
    if(defender.nearFoe!=foe->s.number+1) {
        defender.nearFoe=foe->s.number+1;
        FoughtSwitch(target,foe->s.number);
        defender.nearSince=defender.engageSince;defender.nearLast=defender.engageLast;defender.engageSince=since;defender.engageLast=last;
        DefenderPrint("[DEFENDER] NEAR_FOE level=%d role=%s foe=%d distance=%.0f target=%d target_distance=%.0f\n",level.time,roleNames[defender.role],
            foe->s.number,Distance(self->client->ps.origin,foe->client->ps.origin),target,Distance(self->client->ps.origin,runner->client->ps.origin));
    }
    defender.target=foe->s.number;defender.engageSince=defender.nearSince;defender.engageLast=defender.nearLast;   // Perceived reads the target's sightings
    PistolChoose(self,foe);
    if(!defender.chasing && !defender.guardMoving && Melee(self,foe,nearSeen,cmd))defender.over="melee";
    else {
        Brace(self,cmd);
        if(defender.weapon)cmd->weapon=HoldWeapon(self);
        if(!defender.chasing && !defender.guardMoving)Aim(self,nearSeen->origin,cmd);
        Shoot(self,foe,nearSeen,cmd);
    }
    defender.nearSince=defender.engageSince;defender.nearLast=defender.engageLast;
    FoughtSwitch(foe->s.number,-1);
    if(since && seen && seen->visible && level.time-last<=trap->Cvar_VariableIntegerValue("bot_aimEngageGraceMs"))last=level.time;   // still in sight meanwhile
    defender.target=target;defender.engageSince=since;defender.engageLast=last;
}

static void EngageTarget(gentity_t *self,gentity_t *runner,const defenderSeen_t *seen,usercmd_t *cmd,int react) {
    int horizon,baseline,baseMs,kinds[2]={FP_PULL,FP_PUSH},i,best=-1,bestMs=0,ms,outcome,mode,escapes,bestEscapes=0;
    int starvedKind=-1,starvedEscapes=0;
    vec3_t velocity,end,bestEnd;
    PistolChoose(self,runner);
    if(Melee(self,runner,seen,cmd)) {defender.over="melee";return;}
    Brace(self,cmd);
    // Laying: no shot, no throw this frame. The command starts with the weapon in hand, so after the last mine this also held
    // the empty trip mine through every move. bot_defenderMineAway 1 (default 0; 2026-12-25): only while it lays.
    if(defender.guardMoving && cmd->weapon==WP_TRIP_MINE &&
       (CvarFloat("bot_defenderMineAway",0)<=0 || (defender.job && strstr(defender.job,"mines"))))return;
    if(defender.weapon)cmd->weapon=HoldWeapon(self);
    if(!seen || !seen->visible) {
        // Out of sight: the continuous-visibility engage delay starts over
        // (with bot_aimEngageGraceMs, once the runner has been gone that long).
        if(trap->Cvar_VariableIntegerValue("bot_aimEngageGraceMs")<=0)defender.engageSince=0;
        Bot2_AimHumanReset(self->s.number,self->client->ps.viewangles);
        if(defender.weapon)PreTally(self,runner,PRE_UNSEEN);return;
    }
    if(!defender.chasing && !defender.guardMoving)Aim(self,seen->origin,cmd);
    mode=(int)CvarFloat("bot_defender",2);
    if(runner->health<=0 || runner->client->ps.fallingToDeath)return;
    if(defender.fireTime>=0 && !defender.outcomeDone) {Shoot(self,runner,seen,cmd);return;}   // one throw followed at a time
    if(mode!=1 && mode!=2) {if(!CarrierPull(self,runner,seen,cmd,react))Shoot(self,runner,seen,cmd);return;}
    {
        // Lethal throws only from bot_defenderThrowMin..bot_defenderThrowMax
        // (default 0..1000): throws from 400-600 u killed 50% in the laps
        // worlds, 10-22% from elsewhere (records/2026-09-29-defender-gaps.md).
        int lo=trap->Cvar_VariableIntegerValue("bot_defenderThrowMin"),hi=trap->Cvar_VariableIntegerValue("bot_defenderThrowMax");
        float d=Distance(self->client->ps.origin,seen->origin);
        if(d>=(hi>0?hi:1000) || d<lo) {Shoot(self,runner,seen,cmd);return;}
    }
    horizon=trap->Cvar_VariableIntegerValue("bot_defenderHorizonMs");horizon=horizon<=0?3000:(horizon>6000?6000:horizon);
    baseline=Sweep(runner,seen->origin,seen->velocity,NULL,horizon,end,&baseMs);
    if(baseline==SWEEP_LETHAL) {Shoot(self,runner,seen,cmd);return;}   // already on its way down
    for(i=0;i<2;i++) {
        int starved=0;
        if(!CanThrow(self,kinds[i])) {
            if(!Starved(self,kinds[i]))continue;
            starved=1;
        }
        ThrowVelocity(self->client->ps.origin,seen->origin,seen->velocity[2],self->client->ps.fd.forcePowerLevel[kinds[i]],
            CounterLevel(runner,kinds[i]==FP_PULL,seen->grounded),kinds[i]==FP_PULL,velocity);
        outcome=Sweep(runner,seen->origin,velocity,NULL,horizon,end,&ms);
        if(outcome!=SWEEP_LETHAL)continue;
        // Mode 1 throws on the passive flight and records the escapes; mode 2
        // throws only when no held air input reaches floor, so it needs only
        // zero or not: every count it keeps or prints is 0, and patience
        // below needs bestEscapes>0.
        escapes=Escapes(runner,seen->origin,velocity,horizon,mode==2);
        if(mode==2 && escapes)continue;
        if(starved) {starvedKind=kinds[i];starvedEscapes=escapes;continue;}
        if(best<0 || ms<bestMs) {best=kinds[i];bestMs=ms;bestEscapes=escapes;VectorCopy(end,bestEnd);}
    }
    if(best>=0 && bestEscapes>0 && !seen->grounded && trap->Cvar_VariableIntegerValue("bot_defenderPatience")) {
        // Patience: the runner as it will be two frames on (ballistic), thrown
        // then. Human kills came from throws in mid-gap; the first
        // lethal frame is at the gap's edge, where the runner steers back.
        vec3_t ahead,aheadV,v2,end2;int ms2,esc2;
        VectorMA(seen->origin,.05f,seen->velocity,ahead);ahead[2]-=.5f*800*.05f*.05f;
        VectorCopy(seen->velocity,aheadV);aheadV[2]-=800*.05f;
        ThrowVelocity(self->client->ps.origin,ahead,aheadV[2],self->client->ps.fd.forcePowerLevel[best],0,best==FP_PULL,v2);
        if(Distance(self->client->ps.origin,ahead)<DEFENDER_PULL_RANGE &&
           Sweep(runner,ahead,v2,NULL,horizon,end2,&ms2)==SWEEP_LETHAL && (esc2=Escapes(runner,ahead,v2,horizon,0))<bestEscapes) {
            defender.patienceHolds++;
            Shoot(self,runner,seen,cmd);return;
        }
    }
    if(best<0) {
        if(starvedKind>=0 && level.time>=defender.starvedNext) {
            playerState_t *ps=&self->client->ps;
            defender.starved++;defender.starvedNext=level.time+DEFENDER_STARVED_MS;
            DefenderPrint("[DEFENDER] STARVED level=%d kind=%s force=%d need=%d speed_active=%d escapes=%d distance=%.1f carrying=%d chasing=%d starved=%d\n",
                level.time,starvedKind==FP_PULL?"pull":"push",ps->fd.forcePower,
                forcePowerNeeded[ps->fd.forcePowerLevel[starvedKind]][starvedKind],!!(ps->fd.forcePowersActive&(1<<FP_SPEED)),
                starvedEscapes,Distance(ps->origin,seen->origin),
                !!runner->client->ps.powerups[self->client->sess.sessionTeam==TEAM_RED?PW_REDFLAG:PW_BLUEFLAG],defender.chasing,defender.starved);
        }
        if(!CarrierPull(self,runner,seen,cmd,react))Shoot(self,runner,seen,cmd);
        return;
    }
    Throw(self,runner,seen,cmd,best,"lethal",react,bestMs,bestEnd,baseline,bestEscapes,mode);
}

// ------------------------------------------------ the camper (milestone B)
//
// Camper_v2 (adddefender <team> camper; docs/movement/MILESTONE_B.md, B1): the
// runner's second offense, a guest mover like chase D. Each frame its goal is,
// first that applies:
//   carry   it holds the enemy flag: its own stand (a capture needs its own flag home);
//   retake  the enemy flag lies dropped on the graph (its runner died carrying):
//           touch it before the enemy returns it;
//   take    the enemy flag is home and its own runner is dead (bot_camperTake,
//           default 1): take it while the runner respawns far away, and
//           keep going for it until it is taken;
// otherwise it camps around the enemy stand (around the
// flagstand, with some drift based on what's going on), never past
// bot_camperLeash (default 1,000) from the stand:
//   fc      the enemy carrying its own flag is perceived within
//           bot_camperPressure (default 1,500): fight it, following it only
//           while it is inside the leash ("fight it but maybe not chase it");
//   fight   another enemy (base D, chase D) is perceived that close, and it
//           has bot_camperFightHealth (default 50) health and a stocked
//           weapon: stand and fight, inside the leash;
//   rearm   the same, but no stocked weapon: fetch one (the defenders' rearm),
//           else retreat;
//   retreat the same, but hurt: move to the spot around the stand farthest
//           from that enemy ("move away");
//   camp    no pressure: grab a weapon near the stand (the defenders' rearm,
//           home being the enemy stand), else stand on a spot 200-500 u from
//           the stand, the one nearest where it is.
// Spots are interior graph cells (four linked neighbours, no hazard seen at a
// refused one, no mover) on the stand's level. Fighting is Engage, with
// ChooseTarget preferring the enemy nearest its own carrier. CAMPER lines log
// each goal change.
enum {CAMP_POST,CAMP_TAKE,CAMP_RETAKE,CAMP_CARRY,CAMP_FC,CAMP_FIGHT,CAMP_RETREAT,CAMP_REARM};
static const char *camperGoalNames[8]={"camp","take","retake","carry","fc","fight","retreat","rearm"};
#define CAMP_LEVEL_Z 160.0f      // a spot within this height of the stand's floor
#define CAMP_RING_MIN 200.0f     // idle spots: off the stand itself
#define CAMP_RING_MAX 500.0f
#define CAMP_SPOT_MS 1000        // a chosen spot is re-chosen at most this often

// The enemy flag: lying dropped, or home on its stand (drawn only while home).
static gentity_t *EnemyFlag(gentity_t *self,qboolean dropped) {
    gentity_t *flag=NULL;
    while((flag=Bot2_NextFlag(self->client->sess.sessionTeam==TEAM_RED?TEAM_BLUE:TEAM_RED,flag))!=NULL) {
        if(!flag->inuse || !flag->r.contents)continue;
        if(dropped && (flag->flags&FL_DROPPED_ITEM))return flag;
        if(!dropped && !(flag->flags&FL_DROPPED_ITEM) && !(flag->s.eFlags&EF_NODRAW))return flag;
    }
    return NULL;
}

// The interior cell on the stand's level, between lo and hi from the stand,
// nearest `near`, or with `away` the one farthest from it (less a little for
// the walk there). 0 when there is none.
// bot_camperSpotClearance (default 0 off): also at least this many cells (32 u each) from the graph's edge
// (Graph_CellClearance). A camper standing still at a spot by a ledge in front of a base can be knocked into the pit
// by splash. When no cell in the ring is that clear, the ring's clearest cells are taken instead (the best score among
// them), so the clearance never leaves a camper with no spot where the ring has one.
static int CampSpot(const vec3_t stand,float lo,float hi,const vec3_t near,const float *away,vec3_t out) {
    int i,n=Graph_CellCount(),have=0,fallClear=-1,clear=(int)CvarFloat("bot_camperSpotClearance",0);float best=0,fallBest=0;
    vec3_t fall;
    for(i=0;i<n;i++) {
        const graphCell_t *c=Graph_Cell(i);vec3_t p;float d,score;int cl;
        if(c->flags || c->mover || c->link[0]<0 || c->link[1]<0 || c->link[2]<0 || c->link[3]<0)continue;
        if(fabsf(c->z-stand[2])>CAMP_LEVEL_Z)continue;
        VectorSet(p,c->ix*(float)GRAPH_GRID,c->iy*(float)GRAPH_GRID,c->z);
        d=Distance(p,stand);
        if(d<lo || d>hi)continue;
        score=away?Distance(p,near)*.5f-Distance(p,away):Distance(p,near);
        if(clear>0 && (cl=Graph_CellClearance(i))<clear) {
            if(!have && (cl>fallClear || (cl==fallClear && score<fallBest))) {fallClear=cl;fallBest=score;VectorCopy(p,fall);}
            continue;
        }
        if(!have || score<best) {best=score;VectorCopy(p,out);have=1;}
    }
    if(!have && fallClear>=0) {VectorCopy(fall,out);have=1;}
    return have;
}

// CampSpot for the camper's own goals: a search that finds nothing (no cell in the ring at all) waits CAMP_SPOT_MS
// before the next, instead of scanning the graph on every decision. A goal change clears the wait.
static int CampSearch(const vec3_t stand,float lo,float hi,const vec3_t near,const float *away,vec3_t out) {
    int have;
    if(level.time<defender.campRetry && defender.campRetry-level.time<=CAMP_SPOT_MS)return 0;   // (a later one is a past map's)
    have=CampSpot(stand,lo,hi,near,away,out);
    defender.campRetry=have?0:level.time+CAMP_SPOT_MS;
    return have;
}

int Bot2_CampSpot(const vec3_t stand,float lo,float hi,const vec3_t near,vec3_t out) {
    return CampSpot(stand,lo,hi,near,NULL,out);
}

// bot_defenderMedpack H (default 0 off): a defender under H health walks to a medpack near its home (or near itself),
// unless an enemy it can see is nearer to it. They took only guns and ammunition (ItemWanted), and one guarded its
// stand 20 s on 26 health and less with a medpack spot 300 u away (Kejim 2026-12-21). 1 while going.
#define DEFENDER_MED_GIVEUP_MS 8000
static int MedMove(int clientNum,gentity_t *self,gentity_t *runner,const defenderSeen_t *seen,usercmd_t *cmd) {
    playerState_t *ps=&self->client->ps;float limit=CvarFloat("bot_defenderMedpack",0),best=0;int i,pick=0;vec3_t to;
    if(limit<=0 || self->health>=limit || level.time<defender.medSkipUntil) {defender.medItem=0;return 0;}
    for(i=MAX_CLIENTS;i<level.num_entities;i++) {
        gentity_t *e=&g_entities[i];float d;
        if(!e->inuse || e->s.eType!=ET_ITEM || !e->item || e->item->giType!=IT_HEALTH || !e->r.contents || (e->s.eFlags&EF_NODRAW) || FallCharged(i))continue;
        if(!BG_CanItemBeGrabbed(level.gametype,&e->s,ps))continue;
        d=Distance(ps->origin,e->r.currentOrigin);
        if(Distance(Home(),e->r.currentOrigin)>DEFENDER_ITEM_HOME*.6f && d>DEFENDER_ITEM_NEAR)continue;
        if(fabsf(e->r.currentOrigin[2]-ps->origin[2])>250)continue;
        if(seen && seen->visible && runner->health>0 && Distance(seen->origin,e->r.currentOrigin)<d)continue;
        if(i==defender.medItem)d*=.6f;
        if(!pick || d<best) {pick=i;best=d;}
    }
    if(!pick) {defender.medItem=0;return 0;}
    if(pick!=defender.medItem) {
        defender.medItem=pick;defender.medSince=level.time;
        DefenderPrint("[DEFENDER] MEDPACK level=%d client=%d role=%s item=%d health=%d distance=%.0f\n",level.time,clientNum,
            roleNames[defender.role],pick,self->health,Distance(ps->origin,g_entities[pick].r.currentOrigin));
    } else if(cmd && level.time-defender.medSince>DEFENDER_MED_GIVEUP_MS) {
        defender.medSkipUntil=level.time+10000;defender.medItem=0;return 0;
    }
    if(!cmd)return 1;   // only which one, for BaseJob
    VectorCopy(g_entities[pick].r.currentOrigin,to);
    TouchMove(clientNum,self,cmd,&g_entities[pick],to,1,0);
    return 1;
}

// bot_baseOpening 1 (default 0; 2026-12-21; Team Energize at the start, then the trip mines), set by matchstart. 1: it waits for its
// teammates to buy Speed and energizes them all at once: when all
// in reach are under bot_defenderTeamForceBelow, or 500 ms after the first is, before that one runs out of reach. 2:
// mines before any gun (ItemWanted), laid on its spots. Over when they lie, the flag is taken or after 30 s.
#define OPENING_TE_REACH 480.0f    // energize at level 3 reaches 512
static int OpeningEnergize(int clientNum,gentity_t *self,usercmd_t *cmd) {
    playerState_t *ps=&self->client->ps;int i,near=0,need=0,leaving=0,lv=ps->fd.forcePowerLevel[FP_TEAM_FORCE],used=0;
    if(defender.opening!=1)return 0;
    for(i=0;i<level.maxclients;i++) {
        gentity_t *o=&g_entities[i];float d;
        if(o==self || !o->inuse || !o->client || o->health<=0 || !OnSameTeam(self,o))continue;
        d=Distance(o->client->ps.origin,ps->origin);
        if(d>512)continue;
        near++;
        if(o->client->ps.fd.forcePower<CvarFloat("bot_defenderTeamForceBelow",60)) {need++;if(d>OPENING_TE_REACH-60)leaving=1;}
    }
    if(need && !defender.openingNeed)defender.openingNeed=level.time;
    if(need && lv>0 && (ps->fd.forcePowersKnown&(1<<FP_TEAM_FORCE)) && (need==near || leaving || level.time-defender.openingNeed>=500) &&
       ps->fd.forcePowerDebounce[FP_TEAM_FORCE]<level.time && WP_ForcePowerUsable(self,FP_TEAM_FORCE)) {
        cmd->generic_cmd=GENCMD_FORCE_FORCEPOWEROTHER;used=1;
    }
    if(used || level.time-defender.releaseTime>2500 || lv<=0) {
        defender.opening=2;
        DefenderPrint("[DEFENDER] OPENING level=%d client=%d energize=%d near=%d need=%d ms=%d force=%d\n",level.time,clientNum,used,near,need,
            level.time-defender.releaseTime,ps->fd.forcePower);
    }
    return 1;
}
static void OpeningMines(int clientNum,gentity_t *self) {
    int i,covered=0;
    if(defender.opening!=2)return;
    for(i=0;i<defender.mineStand;i++)covered+=MineCovers(self,defender.mineSpots[i]);
    if(covered>=min(defender.mineStand,trap->Cvar_VariableIntegerValue("bot_defenderMines")) || !FlagHome(self) ||
       level.time-defender.releaseTime>30000) {
        defender.opening=0;defender.gunNext=1;
        DefenderPrint("[DEFENDER] OPENING level=%d client=%d over ms=%d mines=%d flag_home=%d\n",level.time,clientNum,level.time-defender.releaseTime,
            covered,FlagHome(self));
    }
}

// Walks to `to`, or holds when there; 1 when it moved.
static int CampMoveTo(int clientNum,gentity_t *self,usercmd_t *cmd,const vec3_t to) {
    if(Distance(self->client->ps.origin,to)<=DEFENDER_POST_REACHED)return 0;
    DefenderMove(clientNum,self,cmd,to);return 1;
}

// bot_keepMoving for the camper: camping or fighting by the enemy stand it steps to another spot every CAMP_DRIFT_MS at the latest, to
// its left and right by turns as seen from `from` (the enemy, or the stand).
#define CAMP_DRIFT_MS 900
#define CAMP_DRIFT_STEP 200.0f
static int CampDrift(int clientNum,gentity_t *self,usercmd_t *cmd,const float *from) {
    const float *at=self->client->ps.origin;int ms=CAMP_DRIFT_MS;
    if(self->client->ps.groundEntityNum!=ENTITYNUM_NONE && (!defender.campHave || level.time-defender.campTime>=ms ||
       (level.time-defender.campTime>=300 && Distance(at,defender.campSpot)<STAND_REACHED))) {
        side_t q={at,from==defender.enemyStand?NULL:from,defender.enemyStand,240,170,120,STAND_CLOSE,CAMP_RING_MIN,CAMP_RING_MAX,1};
        if(SideSpot(self,&q,defender.campSpot)) {defender.campHave=1;defender.campTime=level.time;}
    }
    if(!defender.campHave || level.time-defender.campTime>=ms) {
        vec3_t near;float dx=at[0]-from[0],dy=at[1]-from[1],len=max(1.0f,sqrtf(dx*dx+dy*dy)),side=defender.campSide?1.0f:-1.0f;
        VectorSet(near,at[0]-dy/len*side*CAMP_DRIFT_STEP,at[1]+dx/len*side*CAMP_DRIFT_STEP,at[2]);
        defender.campSide=!defender.campSide;defender.campTime=level.time;
        defender.campHave=CampSearch(defender.enemyStand,CAMP_RING_MIN,CAMP_RING_MAX,near,NULL,defender.campSpot);
    }
    return defender.campHave?CampMoveTo(clientNum,self,cmd,defender.campSpot):0;
}

// On the move round the enemy stand, or back into the ring when out of it; a spot beyond the ring is none to wait at. `stray` 1: also a
// new one when it is not getting there.
static int CampRing(int clientNum,gentity_t *self,usercmd_t *cmd,int stray) {
    const float *o=self->client->ps.origin;
    if(Bot2_KeepMoving() && Distance(o,defender.enemyStand)<=CAMP_RING_MAX+100)return CampDrift(clientNum,self,cmd,defender.enemyStand);
    if(!defender.campHave || Distance(defender.campSpot,defender.enemyStand)>CAMP_RING_MAX+50 ||
       (stray && level.time-defender.campTime>=CAMP_SPOT_MS && Distance(o,defender.campSpot)>DEFENDER_POST_REACHED)) {
        defender.campHave=CampSearch(defender.enemyStand,CAMP_RING_MIN,CAMP_RING_MAX,o,NULL,defender.campSpot);defender.campTime=level.time;
    }
    return defender.campHave?CampMoveTo(clientNum,self,cmd,defender.campSpot):0;
}

// Returns 1 when it moved this frame (no idle aim), 2 when it carries the flag (no shots), 3 when it took /kill
// (the frame ends: no Engage or protect on the dead body).
static int CamperMove(int clientNum,gentity_t *self,gentity_t *target,const defenderSeen_t *seen,usercmd_t *cmd,int react) {
    playerState_t *ps=&self->client->ps;gentity_t *dropped=EnemyFlag(self,qtrue),*home=EnemyFlag(self,qfalse),*mate=NULL;
    int goal,i,flagPw=self->client->sess.sessionTeam==TEAM_RED?PW_BLUEFLAG:PW_REDFLAG,ownPw=flagPw==PW_BLUEFLAG?PW_REDFLAG:PW_BLUEFLAG;
    const float *to,*known=Known(self,seen);float leash=CvarFloat("bot_camperLeash",1000);
    int pressed=defender.camperGoal>=CAMP_FC;float press=CvarFloat("bot_camperPressure",1500)*(pressed?JOB_EDGE:1);
    for(i=0;i<level.maxclients;i++) {
        gentity_t *ent=&g_entities[i];
        if(ent->inuse && ent->client && ent->client->pers.connected==CON_CONNECTED && Bot2_IsMovementOnly(i) &&
           ent->client->sess.sessionTeam==self->client->sess.sessionTeam)mate=ent;
    }
    if(known && (target->health<=0 || Distance(known,ps->origin)>=press))known=NULL;
    if(!known) {   // the target is far or unknown: whoever else presses it
        threat_t th=ThreatTo(self,ps->origin,target,seen,react);
        if((known=Known(self,th.seen))!=NULL && (th.ent->health<=0 || Distance(known,ps->origin)>=press))known=NULL;
        if(known) {target=th.ent;seen=th.seen;}
    }
    // A flag dropped off the graph (at the bottom of a pit) is no goal.
    if(dropped && Graph_CellCount()>0 && Graph_Nearest(dropped->r.currentOrigin,64,64)<0)dropped=NULL;
    // bot_defenderDropReach: the runner's whole test, hazard and graph path, not only a cell.
    if(dropped && CvarFloat("bot_defenderDropReach",1) && Bot2_DropOutOfReach(clientNum,dropped,
       self->client->sess.sessionTeam==TEAM_RED?TEAM_BLUE:TEAM_RED))dropped=NULL;
    if(ps->powerups[flagPw] && Bot2_SelfKillRequested(clientNum)>=0 && Bot2_SelfKillHonour(self,"camper")) {
        // A fresh teammate at the enemy stand asked for it (Bot2_RequestSelfKill): the flag returns there for its run.
        DefenderPrint("[DEFENDER] CAMPER_SK level=%d requester=%d health=%d force=%d stand_distance=%.0f\n",level.time,
            Bot2_SelfKillRequested(clientNum),self->health,ps->fd.forcePower,Distance(ps->origin,defender.stand));
        G_Kill(self);
        return 3;   // the frame ends
    }
    if(ps->powerups[flagPw]) {goal=CAMP_CARRY;to=defender.stand;}
    else if(dropped) {goal=CAMP_RETAKE;to=dropped->r.currentOrigin;}
    // A take, once started, runs until the flag is gone: the runner respawns within a second, far away.
    else if(home && (!mate || mate->health<=0 || defender.camperGoal==CAMP_TAKE) && CvarFloat("bot_camperTake",1)) {goal=CAMP_TAKE;to=home->r.currentOrigin;}
    else if(known && target->client->ps.powerups[ownPw]) {goal=CAMP_FC;to=known;}
    else if(known) {goal=self->health<CvarFloat("bot_camperFightHealth",50)+(defender.camperGoal==CAMP_RETREAT?15:0)?CAMP_RETREAT:Armed(self)?CAMP_FIGHT:CAMP_REARM;to=known;}
    else {goal=CAMP_POST;to=defender.enemyStand;}
    if(goal!=defender.camperGoal) {
        if(goal==CAMP_CARRY && defender.camperGoal==CAMP_TAKE)defender.takes++;
        if(goal==CAMP_CARRY && defender.camperGoal==CAMP_RETAKE)defender.retakes++;
        DefenderPrint("[DEFENDER] CAMPER level=%d goal=%s from=%s ms=%d x=%.0f y=%.0f z=%.0f to=%.0f,%.0f,%.0f distance=%.0f stand=%.0f health=%d armed=%d mate_alive=%d takes=%d retakes=%d\n",
            level.time,camperGoalNames[goal],defender.camperGoal>=0?camperGoalNames[defender.camperGoal]:"none",
            level.time-defender.camperGoalSince,ps->origin[0],ps->origin[1],ps->origin[2],to[0],to[1],to[2],Distance(ps->origin,to),
            Distance(ps->origin,defender.enemyStand),self->health,Armed(self),mate && mate->health>0,defender.takes,defender.retakes);
        defender.camperGoal=goal;defender.camperGoalSince=level.time;defender.campHave=0;defender.campRetry=0;
    }
    switch(goal) {
    case CAMP_POST:
        if(MedMove(clientNum,self,target,seen,cmd)) {defender.campHave=0;return 1;}
        if(trap->Cvar_VariableIntegerValue("bot_defenderRearm") && RearmPlan(clientNum,self,cmd,NULL)) {defender.campHave=0;return 1;}
        return CampRing(clientNum,self,cmd,1);
    case CAMP_FC:
        // Inside the leash it closes on the carrier's cell; outside, it holds the leash's edge nearest it.
        if(level.time-defender.campTime>=CAMP_SPOT_MS/2 || !defender.campHave) {
            int cell=Distance(known,defender.enemyStand)<leash?Graph_Nearest(known,128,128):-1;
            defender.campTime=level.time;
            if(cell>=0) {const graphCell_t *c=Graph_Cell(cell);VectorSet(defender.campSpot,c->ix*(float)GRAPH_GRID,c->iy*(float)GRAPH_GRID,c->z);defender.campHave=1;}
            else defender.campHave=CampSearch(defender.enemyStand,CAMP_RING_MIN,leash,known,NULL,defender.campSpot);
        }
        if(defender.campHave && Distance(known,defender.enemyStand)>=leash) {   // waiting at the leash's edge
            vec3_t spot;
            if(StandGoal(self,defender.campSpot,known,spot)) {DefenderMove(clientNum,self,cmd,spot);return 1;}
        }
        return defender.campHave?CampMoveTo(clientNum,self,cmd,defender.campSpot):0;
    case CAMP_FIGHT:
        if(Distance(ps->origin,defender.enemyStand)<=leash && FightMove(clientNum,self,seen,NULL,cmd))return 1;
        // An enemy only heard: it stays on the move around the stand as with nobody near.
        return CampRing(clientNum,self,cmd,0);
    case CAMP_REARM:
        if(trap->Cvar_VariableIntegerValue("bot_defenderRearm") && RearmPlan(clientNum,self,cmd,NULL))return 1;
        // fall through: no weapon to fetch, so it moves away
    case CAMP_RETREAT:
        if(MedMove(clientNum,self,target,seen,cmd)) {defender.campHave=0;return 1;}
        // Away from them already: on the move there, not standing on the spot.
        if(Bot2_KeepMoving() && defender.campHave && Distance(ps->origin,defender.campSpot)<=STAND_REACHED && Distance(ps->origin,defender.enemyStand)<=CAMP_RING_MAX+100)
            return CampDrift(clientNum,self,cmd,known?known:defender.enemyStand);
        if(!defender.campHave || level.time-defender.campTime>=CAMP_SPOT_MS) {
            defender.campHave=CampSearch(defender.enemyStand,CAMP_RING_MIN,leash,ps->origin,known,defender.campSpot);defender.campTime=level.time;
        }
        // On the move at a retreat spot far from the stand too.
        if(defender.campHave) {
            vec3_t spot;
            if(StandGoal(self,defender.campSpot,known,spot)) {DefenderMove(clientNum,self,cmd,spot);return 1;}
        }
        return defender.campHave?CampMoveTo(clientNum,self,cmd,defender.campSpot):0;
    }
    // A flag is touched by walking onto it: the planner arrives at a cell, not a point.
    if(goal!=CAMP_CARRY)TouchMove(clientNum,self,cmd,goal==CAMP_RETAKE?dropped:home,to,0,0);
    else DefenderMove(clientNum,self,cmd,to);
    MoveKeysOnly(cmd);
    return goal==CAMP_CARRY?2:1;
}

// Which job the base defender does this frame. A trip counts there and back, against when the enemy is at the stand; the one
// it is on is worth JOB_KEEP more and may run over by JOB_OVERRUN (all but the end of it in its first JOB_SETTLE_MS).
enum {BJ_GUARD,BJ_MINES,BJ_BLOCK,BJ_MEDPACK,BJ_REARM,BJ_COUNT};
static const char *baseJobNames[BJ_COUNT]={"guard","mines","block","medpack","rearm"};
#define JOB_KEEP 8.0f
#define JOB_OVERRUN .6f
#define JOB_SETTLE_MS 700
#define JOB_SPEED 400.0f
// A spot without its mine: with all of them down and mines left in hand, "mines" was the job and nothing was done.
static int MineToLay(gentity_t *self) {
    int i,covered=0,open=0;
    for(i=0;i<defender.mineSpotCount;i++) {
        if(!MineOn(self,i))continue;
        if(MineCovers(self,defender.mineSpots[i]))covered++;
        else if(level.time>=defender.mineSkipUntil[i])open=1;
    }
    return open && covered<trap->Cvar_VariableIntegerValue("bot_defenderMines");
}
static int JobFits(int job,float ms,int arrive) {
    if(job==defender.jobHeld)ms*=level.time-defender.jobSince<JOB_SETTLE_MS?JOB_OVERRUN*.5f:JOB_OVERRUN;
    return ms<arrive;
}
// An enemy on its way to the stand that is level with the chaser within PAST_MS, or already by: the time to turn and be at speed beside it
// (2026-12-27). The chaser was at a post 2,740 u out, and went after nobody further than 2,500 from the stand: one ran by at 55 u,
// and it took up the chase 1.4 s later from standing.
#define PAST_MS 700
#define PAST_KEEP_MS 1500
#define PAST_NEAR 1500.0f
static int ComesPast(gentity_t *self,const defenderSeen_t *seen) {
    float far,mine,closing;
    if(!seen || !seen->visible || Distance(self->client->ps.origin,seen->origin)>PAST_NEAR)return 0;
    far=Distance(seen->origin,defender.stand);mine=Distance(self->client->ps.origin,defender.stand);
    closing=(seen->velocity[0]*(defender.stand[0]-seen->origin[0])+seen->velocity[1]*(defender.stand[1]-seen->origin[1]))/max(far,1);
    if(closing<(defender.pursuing?100:250))return 0;
    return far-mine<closing*(defender.pursuing?PAST_KEEP_MS:PAST_MS)*.001f;
}
#define CHASE_DONE 96.0f   // units from where it last saw the thief
#define CHASE_STOOD_MS 700 // or standing this long under it, or with no way to it
static float BackMs(const float *from) {return max(0,Distance(from,defender.stand)-THREAT_ARRIVE)/JOB_SPEED*1000;}
// The mines are down and it has no gun (2026-12-27): the way to the
// nearest one, on Kejim the repeater, is walked at once, whatever the enemy's estimated arrival. The estimate for that trip was 3.8 s, it
// takes 2 s, and with a fast runner coming the base stayed at the stand with the pistol. Not with an enemy already MINE_FINISH from
// the stand, unless the gun is within GUN_NEXT_NEAR, nor to wait for one that is not there.
#define GUN_NEXT_NEAR 300.0f
static int GunNext(gentity_t *self,const float *known) {
    if(!defender.gunNext)return 0;
    if(Armed(self) || !FlagHome(self)) {defender.gunNext=0;return 0;}
    if(defender.rpItem<0 || defender.rpWaiting)return 0;
    return !known || Distance(known,defender.stand)>=MINE_FINISH ||
           Distance(self->client->ps.origin,g_entities[defender.rpItem].r.currentOrigin)<GUN_NEXT_NEAR;
}
static int BaseJob(int clientNum,gentity_t *self,const threat_t *th) {
    float value[BJ_COUNT]={10};const float *known=Known(self,th->seen);int i,gun,best=BJ_GUARD,arrive=ThreatMs(self,th->seen);
    if(!defender.jobFrame || level.time<defender.jobFrame || level.time-defender.jobFrame>250)defender.jobHeld=-1;   // back from a chase or a respawn
    defender.jobFrame=level.time;
    if(CvarFloat("bot_defenderBlock",1) && known && th->ent->health>0 && FlagHome(self) &&
       Distance(known,defender.stand)<CvarFloat("bot_defenderBlockRange",2500)*(defender.blocking?JOB_EDGE:1))value[BJ_BLOCK]=50;
    if((defender.minePress || MineToLay(self)) && MinesFirst(self,th->seen))value[BJ_MINES]=60;
    if(MedMove(clientNum,self,th->ent,th->seen,NULL)) {
        const float *at=g_entities[defender.medItem].r.currentOrigin;
        if(JobFits(BJ_MEDPACK,Distance(self->client->ps.origin,at)/JOB_SPEED*1000+BackMs(at),arrive))value[BJ_MEDPACK]=value[BJ_BLOCK]?45:58;   // a low defender does not leave an attacker for it
    }
    gun=trap->Cvar_VariableIntegerValue("bot_defenderRearm") && !(LastShots(self) && !Armed(self)) && RearmPlan(clientNum,self,NULL,NULL);
    if(gun &&
       // Without a gun and with the flag gone there is nothing to be back for: with a thief about, no trip fitted and it stood there unarmed.
       ((!Armed(self) && !FlagHome(self)) || JobFits(BJ_REARM,defender.rpUsableMs+BackMs(g_entities[defender.rpItem].r.currentOrigin),arrive)))value[BJ_REARM]=Armed(self)?40:55;
    if(GunNext(self,known) && gun)value[BJ_REARM]=59;   // above a block already begun, below a mine
    for(i=0;i<BJ_COUNT;i++) {
        if(i==defender.jobHeld && value[i]>0)value[i]+=JOB_KEEP;
        if(value[i]>value[best])best=i;
    }
    if(best!=defender.jobHeld) {defender.jobHeld=best;defender.jobSince=level.time;}
    return best;
}

static void DefenderCommand(int clientNum,int time,usercmd_t *cmd) {
    gentity_t *self=&g_entities[clientNum],*runner;const defenderSeen_t *seen;
    int react,strafe,slot=DefenderSlot(clientNum),chaseOn;threat_t th;
    memset(cmd,0,sizeof(*cmd));cmd->serverTime=time;cmd->weapon=self->client->ps.weapon;
    if(slot<0)return;
    defenderCur=&defenders[slot];defender.job="hold";defender.over=NULL;
    // A defender dead at the release is released at its respawn.
    if(defender.pendingRelease && defender.client==clientNum && self->health>0) {
        ReleaseOne(self,clientNum,slot,1,defender.releaseTime);
        if(!defender.armed)defender.pendingRelease=0;   // its post refused: as an alive defender's would be
    }
    if(defender.armed && defender.client==clientNum && defender.role!=DROLE_CAMPER)FlagBoxWatch(self);
    // bot_defenderKeepSequence: one KEEP_SEQUENCE line per guarded episode,
    // with the frames it covered, when the episode ends.
    {
        int guarded=SequenceGuard(clientNum);
        if(guarded) {
            if(!defender.keepActive) {defender.keepActive=1;defender.keepSince=level.time;defender.keepFrames=0;}
            defender.keepFrames++;
        } else if(defender.keepActive) {
            defender.keepActive=0;
            DefenderPrint("[DEFENDER] KEEP_SEQUENCE level=%d role=%s frames=%d\n",level.time,roleNames[defender.role],defender.keepFrames);
        }
    }
    cmd->angles[PITCH]=ANGLE2SHORT(self->client->ps.viewangles[PITCH])-self->client->ps.delta_angles[PITCH];
    cmd->angles[YAW]=ANGLE2SHORT(self->client->ps.viewangles[YAW])-self->client->ps.delta_angles[YAW];
    if(defender.armed && defender.client==clientNum && (runner=DefenderRunner(self))!=NULL) {
        // A corpse's sightings are not remembered.
        if(self->health>0) {
            int k;
            for(k=0;k<level.maxclients;k++)if(TargetCandidate(self,k))Remember(self,&g_entities[k]);
        }
        Shadow(self,runner);
        CarryLog(clientNum,self,runner);
    }
    if(self->health<=0) {
        if(defender.armed && defender.client==clientNum && !defender.dead) {
            defender.dead=1;
            DefenderPrint("[DEFENDER] DIED level=%d killer=%d mod=%d\n",level.time,self->client->lasthurt_client,self->client->lasthurt_mod);
            if(self->client->lasthurt_mod==MOD_FALLING && defender.rpItem>=0 && level.time-defender.rpSince<DEFENDER_FALL_CHARGE_MS) {
                defender.fallUntil[defender.rpItem]=level.time+(int)CvarFloat("bot_defenderFallChargeMs",60000);defender.fallCharges++;
                DefenderPrint("[DEFENDER] REARM level=%d role=%s done=fell item=%d charged=%d\n",level.time,roleNames[defender.role],
                    defender.rpItem,defender.fallCharges);
            }
        }
        // The camper's protect perception (Bot2_ProtectCommand) forgets each
        // life, as the runner's does through Bot2_ClearState.
        if((defender.role==DROLE_CAMPER || defender.role==DROLE_BASE) && defender.client==clientNum)Bot2_RunnerForceReset(clientNum);
        cmd->buttons=BUTTON_ATTACK;return;   // respawn
    }
    if(!defender.armed || defender.client!=clientNum)return;
    if(self->client->sess.sessionTeam!=defender.standTeam) {
        Stands(self);
        DefenderPrint("[DEFENDER] STANDS level=%d role=%s team=%d stand=%.1f,%.1f,%.1f enemy_stand=%.1f,%.1f,%.1f\n",level.time,
            roleNames[defender.role],defender.standTeam,defender.stand[0],defender.stand[1],defender.stand[2],
            defender.enemyStand[0],defender.enemyStand[1],defender.enemyStand[2]);
    }
    // The post is taken once, at the release: a killed defender respawns
    // where the game puts it and keeps throwing from there.
    if(self->client->ps.persistant[PERS_SPAWN_COUNT]!=defender.placedSpawn) {
        defender.placedSpawn=self->client->ps.persistant[PERS_SPAWN_COUNT];defender.dead=0;if(defender.role==DROLE_BASE)defender.returning=0;defender.opening=0;defender.medItem=0;defender.gunTripUntil=0;defender.gunNext=0;
        defender.spawnTime=level.time;defender.braceUntil=0;defender.mineSpot=-1;defender.minePress=0;defender.ambushPost=-1;
        defender.closeUntil=0;defender.closing=0;defender.tailing=0;defender.standUntil=0;defender.meeting=0;
        defender.rpItem=-1;defender.rpClaimItem=-1;defender.rpWaiting=0;
        // A defender's death does not pass through Bot2_Think's reset, and a
        // committed sequence from before it held the new objective through
        // bot_moveGuestFinish: the dead plan's run-up walked the respawned
        // defender straight into Kejim's pit every 8.9 s (falls3 build g).
        Move_Reset(self->s.number);
        GrantSpeed(self);
        // The new life starts with no sightings, engage delay or humanized view.
        {
            int k;
            for(k=0;k<MAX_CLIENTS;k++) {
                sightings_t *m=&sightings[slot][k];
                const defenderSeen_t *last=m->count?&m->seen[(m->next-1+DEFENDER_HISTORY)%DEFENDER_HISTORY]:NULL;
                if(last && last->time==level.time) {m->seen[0]=*last;m->next=m->count=1;}   // this frame's, kept
                else m->count=m->next=0;
            }
            defender.threat=0;
            defender.engageSince=defender.engageLast=0;memset(fought[slot],0,sizeof(fought[slot]));
            Bot2_AimHumanReset(self->s.number,self->client->ps.viewangles);
        }
        DefenderPrint("[DEFENDER] RESPAWN level=%d x=%.1f y=%.1f z=%.1f post=0 role=%s weapons=%d saber_offense=%d side=%d\n",level.time,
            self->client->ps.origin[0],self->client->ps.origin[1],self->client->ps.origin[2],roleNames[defender.role],
            self->client->ps.stats[STAT_WEAPONS],self->client->ps.fd.forcePowerLevel[FP_SABER_OFFENSE],self->client->ps.fd.forceSide);
    }
    ShotConfirm(self);
    if(OpeningEnergize(clientNum,self,cmd) && Job("opening_energize"))return;
    OpeningMines(clientNum,self);
    // A base or chase D holding the enemy flag runs it home (bot_defenderCarryHome,
    // default 1). It is never sought (the keep-out), but returning
    // the own flag where the enemy carrier died on its own stand touches the
    // enemy flag too, and a defender holding it then stood there for minutes
    // (records/2026-10-02-b3-stalls.md). The camper has its own carry goal.
    if(defender.role!=DROLE_CAMPER && CvarFloat("bot_defenderCarryHome",1) &&
       self->client->ps.powerups[self->client->sess.sessionTeam==TEAM_RED?PW_BLUEFLAG:PW_REDFLAG]) {
        if(!defender.carryingHome) {
            defender.carryingHome=1;defender.carriesHome++;
            DefenderPrint("[DEFENDER] CARRY_HOME level=%d role=%s x=%.0f y=%.0f z=%.0f stand_distance=%.0f carries=%d\n",level.time,
                roleNames[defender.role],self->client->ps.origin[0],self->client->ps.origin[1],self->client->ps.origin[2],
                Distance(self->client->ps.origin,defender.stand),defender.carriesHome);
        }
        Job("carry_home");DefenderMove(clientNum,self,cmd,defender.stand);
        MoveKeysOnly(cmd);
        return;
    }
    defender.carryingHome=0;
    runner=DefenderRunner(self);
    if(!runner)return;
    if(self->client->ps.persistant[PERS_HITS]>defender.damageHits) {
        defender.damageHits=self->client->ps.persistant[PERS_HITS];
        DefenderPrint("[DEFENDER] DAMAGE level=%d hits=%d runner_health=%d carrying=%d since_shot=%d\n",level.time,defender.damageHits,
            runner->health,!!runner->client->ps.powerups[self->client->sess.sessionTeam==TEAM_RED?PW_REDFLAG:PW_BLUEFLAG],
            level.time-defender.lastShot);
    }
    Follow(runner);
    react=trap->Cvar_VariableIntegerValue("bot_defenderReactMs");react=react<0?0:(react>1000?1000:react);
    seen=Perceived(react);
    if(defender.role==DROLE_CAMPER) {
        int moved=CamperMove(clientNum,self,runner,seen,cmd,react);
        Job(defender.camperGoal>=0?camperGoalNames[defender.camperGoal]:"camp");
        defender.guardMoving=moved!=0;
        if(moved==3)return;   // killed itself; no Engage or protect on the body
        if(moved!=2 && !ShootMinesNow(clientNum,self,seen,cmd))Engage(self,runner,seen,cmd,react);
        // bot_camperProtect (default 1: camper deaths 18.8 -> 15.5 a world at
        // unchanged captures, records/2026-10-02-b1-merge-and-testing.md; records/2026-10-02-camper-force.md):
        // the runner's protect decision for the camper (Bot2_ProtectCommand,
        // ai_bot2_objective.c), the rules of milestone A: reactive only
        // (a seen missile closing in, ranged damage taken, a seen enemy mine
        // in splash reach), activation only, never lowered, and only when the
        // frame's one generic_cmd is free - the movement's Speed purchase and
        // Engage's throw come first. Absorb stays off.
        if(CvarFloat("bot_camperProtect",1))Bot2_ProtectCommand(clientNum,cmd);
        return;
    }
    th=ThreatTo(self,defender.stand,runner,seen,react);
    strafe=trap->Cvar_VariableIntegerValue("bot_defenderStrafe");
    if(seen && seen->visible) {
        // The walking chaser takes every sighting; the strafing one holds its
        // goal until the sighting is far from it or the goal is reached.
        float retarget=(float)trap->Cvar_VariableIntegerValue("bot_defenderRetarget");
        if(retarget<=0)retarget=256;
        VectorCopy(seen->origin,defender.lastSeen);defender.knownTime=seen->time;
        if(defender.intercepting) {}   // chase D's goal is its intercept, not the sighting
        else if(!strafe || !defender.chaseSeenTime || !defender.chasing ||
           Distance(seen->origin,defender.chaseGoal)>=retarget ||
           Distance(self->client->ps.origin,defender.chaseGoal)<=DEFENDER_GOAL_REACHED) {
            if(defender.chasing && strafe && Distance(seen->origin,defender.chaseGoal)>1)defender.retargets++;
            VectorCopy(seen->origin,defender.chaseGoal);
        }
        defender.chaseSeenTime=seen->time;
    } else if(defender.role==DROLE_CHASE && CvarFloat("bot_chaserTail",0)>0 && runner->health>0 && Known(self,seen) &&
              runner->client->ps.powerups[self->client->sess.sessionTeam==TEAM_RED?PW_REDFLAG:PW_BLUEFLAG]) {
        // bot_chaserTail: a carrier within bot_defenderHearRange (1,500 u) is heard, through a floor too (2026-12-22:
        // sound tells a player where most people are on Kejim). Where to run only, never the aim.
        VectorCopy(seen->origin,defender.lastSeen);defender.knownTime=seen->time;
        if(!defender.chaseSeenTime)defender.chaseSeenTime=seen->time;
    }
    {
        // The theft (bot_defenderTheftKnown, default 1: unseen
        // pickups can be reacted to, since the HUD and console message communicate them):
        // the HUD's flag status leaves "home" and the console names the carrier,
        // who at that moment stands on the own stand. That is a sighting of where,
        // not of the carrier: positioning and the chase use it, the aim does not.
        // bot_chaserTheftAnyCarrier (default 0): the theft is known whoever the target is that frame. The check read
        // only the current target, and a theft by another enemy was missed when the target switched to the thief a
        // frame later: lastSeen stayed where the previous target was, the intercept had no route from there, and
        // the chaser waited at the enemy stand, while the thief ran the flag home.
        int home=FlagHome(self),ownPw=self->client->sess.sessionTeam==TEAM_RED?PW_REDFLAG:PW_BLUEFLAG,anyCarrier=0;
        if(CvarFloat("bot_chaserTheftAnyCarrier",0) && defender.theftWasHome && !home) {
            int k;
            for(k=0;k<level.maxclients;k++)
                if(g_entities[k].inuse && g_entities[k].client && g_entities[k].health>0 && g_entities[k].client->ps.powerups[ownPw] &&
                   !OnSameTeam(self,&g_entities[k]))anyCarrier=1;
        }
        if(defender.theftWasHome && !home && (runner->client->ps.powerups[ownPw] || anyCarrier) &&
           CvarFloat("bot_defenderTheftKnown",1)) {
            VectorCopy(defender.stand,defender.lastSeen);defender.knownTime=level.time;defender.intercepting=0;defender.interceptNext=0;
            defender.theftTime=level.time;defender.thiefNext=0;
            if(!defender.chaseSeenTime)defender.chaseSeenTime=level.time;
            // bot_defenderTheftGoal (default 1): an unseen theft also moves the chase goal to the
            // stand. Chase D replaces it with its intercept below; base and solo D walked to whatever goal an
            // earlier chase left (or the origin) until the next sighting.
            if(!(seen && seen->visible) && CvarFloat("bot_defenderTheftGoal",1))VectorCopy(defender.stand,defender.chaseGoal);
            DefenderPrint("[DEFENDER] THEFT level=%d role=%s carrier=%d seen=%d\n",level.time,roleNames[defender.role],runner->s.number,
                seen && seen->visible);
        }
        defender.theftWasHome=home;
    }
    // A base defender that has come to where it last saw the thief, with nobody there, is done
    // with that chase until it sees the thief again. It stood on the spot, up to 7 s, with the thief thousands of units off.
    if(defender.role==DROLE_BASE && defender.chasing && defender.chaseSeenTime && !(seen && seen->visible)) {
        const float *o=self->client->ps.origin;float dx=defender.chaseGoal[0]-o[0],dy=defender.chaseGoal[1]-o[1];
        // Seen last in the air over a drop, it stood 8 s on the floor below that point, or 15 s with no way to it.
        static int stoodSince[MAX_CLIENTS];
        const movement_t *mv=Move_State(clientNum);const playerState_t *ps=&self->client->ps;
        int flat=dx*dx+dy*dy<CHASE_DONE*CHASE_DONE;
        if(!Bot2_KeepMoving() || ps->groundEntityNum!=ENTITYNUM_WORLD || !(flat || (mv && mv->declineHold.active)) ||
           ps->velocity[0]*ps->velocity[0]+ps->velocity[1]*ps->velocity[1]>40*40)stoodSince[clientNum]=0;
        else if(!stoodSince[clientNum] || stoodSince[clientNum]>level.time)stoodSince[clientNum]=level.time;
        if((flat && fabsf(defender.chaseGoal[2]-o[2])<96) || (stoodSince[clientNum] && level.time-stoodSince[clientNum]>=CHASE_STOOD_MS)) {
            stoodSince[clientNum]=0;
            defender.chaseSeenTime=0;
            DefenderPrint("[DEFENDER] CHASE_DONE level=%d since_seen=%d\n",level.time,level.time-defender.knownTime);
        }
    }
    chaseOn=defender.chaseSeenTime && runner->client->ps.powerups[self->client->sess.sessionTeam==TEAM_RED?PW_REDFLAG:PW_BLUEFLAG];
    // Base D's leash keeps it home for a second attacker; against a lone
    // attacker there is none, so it chases.
    if(defender.role==DROLE_BASE && TeamCount(-1,runner->client->sess.sessionTeam)>1)
        chaseOn=chaseOn && Distance(defender.lastSeen,defender.stand)<BaseLeash(self)*(defender.chasing?JOB_EDGE:1);
    else if(defender.role==DROLE_SOLO)chaseOn=chaseOn && trap->Cvar_VariableIntegerValue("bot_defenderChase");
    {
        // bot_chaserPursue 1: chase D, with its flag home, strafes after a runner
        // known within bot_chaserPursueRange (default 2,500) of the own stand, so
        // it is close and at speed at the grab (it needs to be
        // strafing earlier so speeds are closer).
        const float *known=Known(self,th.seen);
        // Whatever the distance: also after one about to run past it or past it already (ComesPast).
        int pursue=!chaseOn && defender.role==DROLE_CHASE && CvarFloat("bot_chaserPursue",1) && th.ent->health>0 &&
                   known && FlagHome(self) && (Distance(known,defender.stand)<CvarFloat("bot_chaserPursueRange",2500)*(defender.pursuing?JOB_EDGE:1) ||
                                               ComesPast(self,th.seen)) &&
                   !ChaserGunNear(self);
        if(pursue) {
            if(!defender.pursuing || Distance(known,defender.chaseGoal)>=256 ||
               Distance(self->client->ps.origin,defender.chaseGoal)<=DEFENDER_GOAL_REACHED)VectorCopy(known,defender.chaseGoal);
            if(!defender.pursuing)DefenderPrint("[DEFENDER] PURSUE level=%d runner_to_stand=%.0f distance=%.0f seen=%d\n",level.time,
                Distance(known,defender.stand),Distance(known,self->client->ps.origin),th.seen->visible);
            if(!defender.chaseSeenTime)defender.chaseSeenTime=th.seen->time;
            chaseOn=1;
        }
        defender.pursuing=pursue;
    }
    if(!chaseOn)defender.intercepting=defender.leadUntil=defender.tailing=0;
    // bot_chaserIntercept (default 1: if it is ahead of the
    // enemy carrier it should try to intercept sooner rather than go to a fixed goal at the
    // flagstand): with bot_chaserGoal 1 too, chase D runs for the first cell
    // of the carrier's route home it reaches first, and for the stand when
    // there is none.
    if(chaseOn && !defender.pursuing && defender.role==DROLE_CHASE &&
       (!CvarFloat("bot_chaserGoal",1) || CvarFloat("bot_chaserIntercept",1)) && level.time>=defender.interceptNext) {
        vec3_t goal;float them=0,me=0,retarget=(float)trap->Cvar_VariableIntegerValue("bot_defenderRetarget");
        const defenderSeen_t *last=seen && seen->visible?seen:NULL;
        if(retarget<=0)retarget=256;
        defender.interceptNext=level.time+500;
        float age=CvarFloat("bot_chaserInterceptAge",1)?(level.time-defender.knownTime)/1000.0f:0;
        if(last || !defender.knownTime)age=0;   // in sight now: lastSeen is current
        float pace=last?sqrtf(last->velocity[0]*last->velocity[0]+last->velocity[1]*last->velocity[1]):0,keptThem=0,keptMe=0;vec3_t keptLead;
        int found=InterceptGoal(self,defender.lastSeen,pace,age,goal,&them,&me,defender.leadGoal);
        if((!found || Distance(goal,defender.lastSeen)>Distance(defender.chaseGoal,defender.lastSeen)-DEFENDER_PUSH_RETARGET) &&
           KeepIntercept(self,defender.lastSeen,pace,age,&keptThem,&keptMe,keptLead)) {
            if(!found || Distance(goal,defender.chaseGoal)>=retarget)
                DefenderPrint("[DEFENDER] INTERCEPT_KEEP level=%d carrier_ms=%d chaser_ms=%d instead=%.0f,%.0f,%.0f\n",level.time,
                    (int)(keptThem*1000),(int)(keptMe*1000),found?goal[0]:0,found?goal[1]:0,found?goal[2]:0);
            found=1;them=keptThem;me=keptMe;VectorCopy(defender.chaseGoal,goal);VectorCopy(keptLead,defender.leadGoal);
        }
        if(found && CarrierGone(goal,defender.lastSeen,(int)(them*1000))) {found=0;defender.interceptFound=0;}
        if(found)defender.interceptFound=level.time;
        if(!found && defender.intercepting && level.time-defender.interceptFound<INTERCEPT_LOST_MS) {}   // the next search may have it again
        else if(found) {
            defender.leadHave=1;defender.leadPass=level.time+(int)(them*1000);
            if(CvarFloat("bot_chaserInterceptPush",0)>0 && Distance(self->client->ps.origin,defender.chaseGoal)<DEFENDER_PUSH_NEAR)
                retarget=min(retarget,DEFENDER_PUSH_RETARGET);
            if(!defender.intercepting || Distance(goal,defender.chaseGoal)>=retarget) {
                VectorCopy(goal,defender.chaseGoal);
                DefenderPrint("[DEFENDER] INTERCEPT level=%d goal=%.0f,%.0f,%.0f carrier_ms=%d chaser_ms=%d distance=%.0f\n",level.time,
                    goal[0],goal[1],goal[2],(int)(them*1000),(int)(me*1000),Distance(self->client->ps.origin,goal));
            }
            defender.intercepting=1;
        } else if(defender.intercepting) {
            defender.intercepting=0;VectorCopy(defender.lastSeen,defender.chaseGoal);
            DefenderPrint("[DEFENDER] INTERCEPT level=%d none tail=%.0f,%.0f,%.0f\n",level.time,
                defender.lastSeen[0],defender.lastSeen[1],defender.lastSeen[2]);
        }
    }
    if(chaseOn && defender.role==DROLE_CHASE && CvarFloat("bot_chaserGoal",1)) {
        // bot_chaserGoal 1: chase D runs for where the
        // runner is going, the own stand before the grab and the runner's stand
        // with the flag, and treats the runner as secondary: shots and pulls
        // when in reach, no steering at it. The stands are always on the
        // graph; a goal on an airborne or ledged runner was the no-path tail
        // behind chase D's falls.
        if(defender.pursuing || !defender.intercepting) {
            vec3_t tail;
            const float *wait=defender.pursuing?defender.stand:defender.enemyStand;   // where it waits for the carrier
            if(!defender.pursuing && ((CvarFloat("bot_chaserTail",0)>0 && TailGoal(self,seen,tail)) || ThiefGoal(self,tail))) {
                // There already, as with the carrier circling its own stand: about, not on the spot (it stood 0.8 s at the blue stand). At twice
                // STAND_REACHED: a goal on the enemy flag is moved off it (FLAG_KEEPOUT), and it stood 2.6 s that far beside it.
                vec3_t about;
                if(Distance(self->client->ps.origin,tail)<(defender.standUntil>level.time?STAND_NEAR:STAND_REACHED*2) &&
                   StandGoal(self,tail,Known(self,seen),about)) {VectorCopy(about,tail);defender.standFrame=level.time;}
                VectorCopy(tail,defender.chaseGoal);
            }
            else if(StandGoal(self,wait,Known(self,th.seen),tail)) {VectorCopy(tail,defender.chaseGoal);defender.standFrame=level.time;}
            else if(defender.pursuing && FollowGoal(self,th.ent->s.number,Known(self,th.seen),tail))VectorCopy(tail,defender.chaseGoal);
            else if(defender.pursuing && MinedGoal(self,wait,tail))VectorCopy(tail,defender.chaseGoal);
            else VectorCopy(wait,defender.chaseGoal);
        }
        if(defender.pursuing)defender.intercepting=0;
    }
    if(chaseOn && defender.role==DROLE_CHASE && !defender.pursuing && level.time<defender.closeUntil)CloseGoal(self,runner,seen);
    else if(defender.closing) {
        defender.closing=0;
        DefenderPrint("[DEFENDER] CLOSE level=%d end\n",level.time);
    }
    // bot_chaserInterceptLead 1 (default 0): at the intercept (within DEFENDER_LEAD_NEAR) with the carrier due within
    // DEFENDER_LEAD_MS, run on along its way home, so that it passes a chaser already moving its way. Standing at the
    // point, the chaser started from 0 as a carrier at 425 u/s went by (Kejim, records/2026-12-22-key-flips.md).
    if(!chaseOn || defender.pursuing || defender.closing || !defender.intercepting)defender.leadUntil=0;
    else if(CvarFloat("bot_chaserInterceptLead",0)>0) {
        int due=defender.leadPass-level.time;
        if(defender.leadUntil && (level.time>=defender.leadUntil || Distance(self->client->ps.origin,defender.leadTo)<128))defender.leadUntil=0;
        else if(!defender.leadUntil && !defender.meeting && defender.leadHave && due<DEFENDER_LEAD_MS && due>-500 && CarrierComes(seen) &&
                Distance(self->client->ps.origin,defender.chaseGoal)<DEFENDER_LEAD_NEAR &&
                Distance(defender.chaseGoal,defender.leadGoal)>=DEFENDER_LEAD_MIN) {
            defender.leadUntil=defender.leadPass+DEFENDER_LEAD_MS;VectorCopy(defender.leadGoal,defender.leadTo);
            DefenderPrint("[DEFENDER] INTERCEPT_LEAD level=%d due_ms=%d to=%.0f,%.0f,%.0f\n",level.time,due,
                defender.leadTo[0],defender.leadTo[1],defender.leadTo[2]);
        }
    } else defender.leadUntil=0;
    {
        vec3_t meet;
        defender.meeting=chaseOn && defender.role==DROLE_CHASE && !defender.pursuing && MeetGoal(self,runner,seen,meet);
        if(defender.meeting) {defender.leadUntil=0;defender.standFrame=level.time;}
    }
    if(chaseOn) {
        vec3_t aim={1,0,0};
        Job(defender.meeting?"meet":defender.closing?"close":defender.pursuing?"pursue":defender.leadUntil?"intercept_lead":defender.intercepting?"intercept":"chase");
        if(!defender.chasing) {
            defender.chasing=1;
            if(defender.weapon) {
                char line[256]="";int k;
                for(k=0;k<PRE_REASONS;k++)Q_strcat(line,sizeof(line),va(" %s=%d",preNames[k],defender.pre[k]));
                DefenderPrint("[DEFENDER] PRESHOT level=%d%s\n",level.time,line);
                memset(defender.pre,0,sizeof(defender.pre));
            }
            defender.retargets=0;
            DefenderPrint("[DEFENDER] CHASE level=%d role=%s x=%.1f y=%.1f z=%.1f goal=%.1f,%.1f,%.1f strafe=%d\n",level.time,
                roleNames[defender.role],self->client->ps.origin[0],self->client->ps.origin[1],self->client->ps.origin[2],
                defender.chaseGoal[0],defender.chaseGoal[1],defender.chaseGoal[2],strafe);
        }
        // bot_chaserRearmChase 1 (L4): an unarmed chase D fetches a weapon
        // before it chases. A respawn keeps only the spawn loadout, rearming
        // waited for the chase to end, and carriers escaped 50-58% of grabs
        // with chase D unarmed against 11-23% armed.
        if(defender.role==DROLE_CHASE && CvarFloat("bot_chaserRearmChase",1) && trap->Cvar_VariableIntegerValue("bot_defenderRearm") &&
           !Armed(self) && !LastShots(self) && (RearmPlan(clientNum,self,cmd,defender.chaseGoal) ||
           // bot_chaserRearmAny (default 1): with nothing near the route, rearm anywhere
           // rather than chase unarmed (records/2026-10-02-b3-stalls.md).
           (CvarFloat("bot_chaserRearmAny",1) && RearmPlan(clientNum,self,cmd,NULL)))) {
            if(!defender.rearmChasing)DefenderPrint("[DEFENDER] REARM_CHASE level=%d role=%s item=%d\n",level.time,roleNames[defender.role],
                defender.rpItem);
            defender.rearmChasing=1;Job("rearm_chase");
        } else if(defender.pursuing && ChaserLow(self) && RearmPlan(clientNum,self,cmd,NULL)) {
            defender.rearmChasing=0;Job("rearm_rockets");
        } else {
            defender.rearmChasing=0;
            DefenderMove(clientNum,self,cmd,defender.meeting?defender.meetSpot:defender.leadUntil?defender.leadTo:defender.chaseGoal);
        }
        MoveKeysOnly(cmd);
    } else if(defender.chasing) {
        defender.chasing=0;
        DefenderPrint("[DEFENDER] CHASE_END level=%d role=%s x=%.1f y=%.1f z=%.1f retargets=%d\n",level.time,roleNames[defender.role],
            self->client->ps.origin[0],self->client->ps.origin[1],self->client->ps.origin[2],defender.retargets);
    }
    defender.guardMoving=0;
    if(trap->Cvar_VariableIntegerValue("bot_defenderReset") && !defender.chasing && Reset(self,runner))return;
    if(!defender.chasing) {
        // Rearm unless the role is busy: base D with the runner near the stand, chase D chasing.
        int busy=defender.role!=DROLE_CHASE && th.seen && th.seen->visible && Distance(th.seen->origin,defender.stand)<DEFENDER_GUARD_RANGE;
        int mines=MinesFirstOn() && MinesFirst(self,th.seen);
        if(MinesFirstOn() && !mines && defender.opening!=2)defender.mineSpot=-1;   // the walk's time limit does not run through a fight
        // Returning the dropped flag comes first for chase D; the block
        // outranks errands: base D gets into the runner's way rather than
        // tending mines or items.
        gentity_t *drop=EnemyFlag(self,qtrue);vec3_t step;
        if(drop && CaptureGrab(self,drop) && !SequenceGuard(clientNum)) {
            static int said[MAX_CLIENTS];
            if(said[clientNum]!=drop->s.number+drop->s.pos.trTime)
                trap->Print("[MINES] GRAB level=%d client=%d distance=%.0f\n",level.time,clientNum,Distance(self->client->ps.origin,drop->r.currentOrigin));
            said[clientNum]=drop->s.number+drop->s.pos.trTime;
            Job("cap_drop");TouchMove(clientNum,self,cmd,drop,drop->r.currentOrigin,0,1);defender.guardMoving=1;
        }
        else if(CaptureClear(self,seen) && CaptureStep(self,step) && Job("clear_mines")) {DefenderMove(clientNum,self,cmd,step);defender.guardMoving=1;}
        else if(ReturnFlag(clientNum,self,cmd) && Job("return_flag"))defender.guardMoving=1;
        else if(defender.opening==2 && LayMines(clientNum,self,th.ent,cmd) && Job("opening_mines"))defender.guardMoving=1;
        else if(MeetFc(clientNum,self,th.seen,cmd)) {
            defender.blocking=0;defender.mineSpot=-1;defender.jobHeld=-1;
            Job("to_carrier");defender.guardMoving=1;
        }
        else if(defender.role==DROLE_BASE) {
            int job=BaseJob(clientNum,self,&th),done=-1;
            if(job!=BJ_BLOCK)defender.blocking=0;
            if(job!=BJ_MINES)defender.mineSpot=-1;
            if(job==BJ_MINES)done=LayMines(clientNum,self,th.ent,cmd)?1:-1;
            else if(job==BJ_BLOCK)done=BlockMove(clientNum,self,th.ent,th.seen,cmd);
            else if(job==BJ_MEDPACK)done=MedMove(clientNum,self,th.ent,th.seen,cmd)?1:-1;
            else if(job==BJ_REARM)done=RearmPlan(clientNum,self,cmd,NULL)?1:-1;
            Job(done<0?"guard":baseJobNames[job]);
            defender.guardMoving=done<0?GuardMove(clientNum,self,th.ent,th.seen,cmd):done;
        }
        else if(MedMove(clientNum,self,th.ent,th.seen,cmd) && Job("medpack"))defender.guardMoving=1;
        else if(!busy && !(LastShots(self) && !Armed(self)) && trap->Cvar_VariableIntegerValue("bot_defenderRearm") && RearmPlan(clientNum,self,cmd,NULL) && Job("rearm"))defender.guardMoving=1;
        else if(LayMines(clientNum,self,th.ent,cmd) && Job("mines"))defender.guardMoving=1;
        else if(!(AmbushMove(clientNum,self,th.ent,th.seen,cmd) && Job("ambush")) && Job("guard") &&
                (defender.role!=DROLE_SOLO || trap->Cvar_VariableIntegerValue("bot_defenderGuard")))
            defender.guardMoving=GuardMove(clientNum,self,th.ent,th.seen,cmd);
    }
    if(ShootMinesNow(clientNum,self,seen,cmd))return;
    Engage(self,runner,seen,cmd,react);
}

void Svcmd_AddDefender_f(void) {
    char team[16];int i,freeSlot=0,chase=0,slot;const char *name;
    if(level.gametype!=GT_CTF || trap->Cvar_VariableIntegerValue("bot_movementOnly")!=2) {
        trap->Print("adddefender: create a CTF game and use addrunner first.\n");return;
    }
    trap->Argv(1,team,sizeof(team));
    if(trap->Argc()==3) {
        char role[16];trap->Argv(2,role,sizeof(role));
        chase=!Q_stricmp(role,"chase")?1:!Q_stricmp(role,"camper")?2:0;
        if(!chase) {trap->Print("Usage: adddefender red|blue [chase|camper]\n");return;}
    }
    if(trap->Argc()<2 || trap->Argc()>3 || (Q_stricmp(team,"red") && Q_stricmp(team,"blue"))) {trap->Print("Usage: adddefender red|blue [chase|camper]\n");return;}
    for(i=0;i<level.maxclients;i++)if(!g_entities[i].inuse)freeSlot++;
    if(!freeSlot) {trap->Print("adddefender: no free player slot.\n");return;}
    // The role's first name not already in the game: the first of a role added
    // is <Role>_v2, the second <Role>2_v2 (its position cvars bot_<role>2...).
    // Both taken: a third would share the second's name and so its state (DefenderSlot maps by name).
    {
        int first=0,second=0;
        for(i=0;i<level.maxclients;i++) {
            char other[MAX_NETNAME];
            if(!g_entities[i].inuse || !g_entities[i].client)continue;
            Q_strncpyz(other,g_entities[i].client->pers.netname,sizeof(other));Q_CleanStr(other);
            if(!Q_stricmp(other,slotNames[chase]))first=1;
            if(!Q_stricmp(other,slotNames[chase+3]))second=1;
        }
        if(first && second) {trap->Print("adddefender: %s and %s are both in the game.\n",slotNames[chase],slotNames[chase+3]);return;}
        slot=first?chase+3:chase;
        // A listen server's bots come and go by hand (playas, kick): the name with this team's posts first (PlayName).
        if(!trap->Cvar_VariableIntegerValue("dedicated")) {
            slot=(chase==2)==!Q_stricmp(team,"red")?chase+3:chase;
            if(slot>=3?second:first)slot=slot>=3?slot-3:slot+3;
        }
    }
    name=slotNames[slot];
    if(!G_GetBotInfoByName(name)) {trap->Print("adddefender: %s missing from scripts/kejim_defender.bot.\n",name);return;}
    trap->SendConsoleCommand(EXEC_APPEND,va("addbot %s 3 %s 0 %s\n",name,team,name));
    if(!trap->Cvar_VariableIntegerValue("dedicated"))joinArm[slot]=level.time;   // added in the middle of a match: plays at once
    DefenderPrint("[DEFENDER] Adding %s %s %s. Holds bot_%sPost from the corner start.\n",team,
        chase==2?"camper":chase?"chaser":"defender",name,slotPrefix[slot]);
}

// playas runner|base|chase|camper: the host of a listen server picks a role on the team they are on. The bot that holds
// it leaves, and a bot for a role nobody has takes the free place, up to four players on the team. Without a role: who
// has which. Unlike addrunner it changes no settings (no server demos) and opens no log.
static const char *playRoles[4]={"runner","base","chase","camper"};
// The two names of a role: the first of the pair is the one with this team's posts in the packaged Kejim settings
// (a camper stands at the other team's base, so Camper_v2 is blue's).
static const char *PlayName(int role,int team,int second) {
    int blue=(team==TEAM_BLUE)!=(second!=0);
    if(role==0)return blue?"Runner_v2":"Runner2_v2";
    if(role==3)return slotNames[blue?2:5];
    return slotNames[role-1+(blue?3:0)];
}
static int PlayClient(const char *name,int team) {   // the bot of that name, on that team (0 any), or -1
    int i;char other[MAX_NETNAME];
    for(i=0;i<level.maxclients;i++) {
        gentity_t *e=&g_entities[i];
        if(!e->inuse || !e->client || e->client->pers.connected==CON_DISCONNECTED || !(e->r.svFlags&SVF_BOT) ||
           (team && e->client->sess.sessionTeam!=team))continue;
        Q_strncpyz(other,e->client->pers.netname,sizeof(other));Q_CleanStr(other);
        if(!Q_stricmp(other,name))return i;
    }
    return -1;
}
void Svcmd_PlayAs_f(void) {
    int i,r,want=-1,host=-1,team,players=0,freeSlot=0,holder[4];char arg[16],text[256];
    trap->Argv(1,arg,sizeof(arg));
    for(r=0;r<4;r++)if(!Q_stricmp(arg,playRoles[r]))want=r;
    if(trap->Argc()>2 || (arg[0] && want<0)) {trap->Print("Usage: playas runner|base|chase|camper\n");return;}
    if(level.gametype!=GT_CTF || trap->Cvar_VariableIntegerValue("bot_movementOnly")!=2) {
        trap->Print("playas: needs a CTF game with the Bot2 bots (addrunner first).\n");return;
    }
    for(i=0;i<level.maxclients;i++) {
        gentity_t *e=&g_entities[i];
        if(!e->inuse || !e->client || e->client->pers.connected==CON_DISCONNECTED) {freeSlot++;continue;}
        if(host<0 && !(e->r.svFlags&SVF_BOT) && e->client->pers.localClient)host=i;
    }
    if(trap->Cvar_VariableIntegerValue("dedicated") || host<0) {trap->Print("playas: only for the host of a listen server.\n");return;}
    team=g_entities[host].client->sess.sessionTeam;
    if(team!=TEAM_RED && team!=TEAM_BLUE) {trap->Print("playas: join red or blue first.\n");return;}
    for(i=0;i<level.maxclients;i++) {
        gentity_t *e=&g_entities[i];
        if(e->inuse && e->client && e->client->pers.connected!=CON_DISCONNECTED && e->client->sess.sessionTeam==team)players++;
    }
    for(r=0;r<4;r++) {
        holder[r]=PlayClient(PlayName(r,team,0),team);
        if(holder[r]<0)holder[r]=PlayClient(PlayName(r,team,1),team);
    }
    if(want<0) {
        Com_sprintf(text,sizeof(text),"%s:",team==TEAM_RED?"Red":"Blue");
        for(r=0;r<4;r++)Q_strcat(text,sizeof(text),va(" %s %s%s",playRoles[r],holder[r]<0?"no bot":g_entities[holder[r]].client->pers.netname,r<3?"^7,":"^7."));
        trap->Print("%s\nUsage: playas runner|base|chase|camper\n",text);
        return;
    }
    Com_sprintf(text,sizeof(text),"You play %s for %s.",playRoles[want],team==TEAM_RED?"red":"blue");
    if(holder[want]>=0) {
        Q_strcat(text,sizeof(text),va(" %s^7 left.",g_entities[holder[want]].client->pers.netname));
        trap->SendConsoleCommand(EXEC_APPEND,va("clientkick %d\n",holder[want]));
        players--;freeSlot++;
    }
    for(r=0;r<4 && players<4 && freeSlot>0;r++) {
        const char *name=PlayName(r,team,0);int s;
        if(r==want || holder[r]>=0)continue;
        if(PlayClient(name,0)>=0)name=PlayName(r,team,1);
        if(PlayClient(name,0)>=0)continue;   // both of the role are on the other team
        if(!G_GetBotInfoByName(name)) {trap->Print("playas: %s is missing from the bot files.\n",name);continue;}
        trap->SendConsoleCommand(EXEC_APPEND,va("addbot %s 3 %s 0 %s\n",name,team==TEAM_RED?"red":"blue",name));
        for(s=0;s<DEFENDER_MAX;s++)if(!Q_stricmp(name,slotNames[s]))joinArm[s]=level.time;
        Q_strcat(text,sizeof(text),va(" %s (%s) joined.",name,playRoles[r]));
        players++;freeSlot--;
    }
    trap->Print("%s\n",text);
    trap->SendServerCommand(host,va("cp \"%s\"",text));
}

// defenderpost: place (or move) the defender at bot_defenderPost now, as the
// corner start's release does, in a world with no corner start: a laps world
// (tools/play_vs_runner.py --no-client) where the runner runs its route over
// and over. Localhost fixture only.
void Svcmd_DefenderPost_f(void) {
    Bot2_DefenderRelease();
}

// The tick log's view of a defender, chaser or camper (bot2_ticklog.c); reads only.
int Bot2_DefenderTick(int client,bot2_tickLayer_t *out) {
    int slot=DefenderSlot(client),k;const defenderState_t *d;const defenderSeen_t *last;
    if(slot<0)return 0;
    d=&defenders[slot];
    out->role=roleNames[d->role];
    if(!d->armed || d->client!=client) {out->job="idle";return 1;}
    out->job=g_entities[client].health<=0?"dead":d->job?d->job:"-";out->over=d->over?d->over:"-";
    VectorCopy(d->moveGoal,out->goal);
    out->item=d->medItem>0?d->medItem:d->rpItem>=0?d->rpItem:-1;
    out->target=d->target;
    for(k=0;k<Sights(slot,d->target)->count;k++) {   // the newest sighting that saw it
        last=&Sights(slot,d->target)->seen[(Sights(slot,d->target)->next-1-k+2*DEFENDER_HISTORY)%DEFENDER_HISTORY];
        if(last->visible) {out->seenAge=level.time-last->time;out->seen=out->seenAge<=Bot2_GameStepMsec();break;}
    }
    if(d->lastPreTime==level.time) {
        out->shot=preNames[d->lastPre];
        if(d->lastPre==PRE_WEAPON && d->lastWeap)out->shotWhy=d->lastWeap;
    }
    out->engageMs=d->engageSince?level.time-d->engageSince:-1;out->aimLeft=d->aimTime==level.time?d->aimLeft:-1;
    out->gun=d->weapon;out->mode=d->mode;
    return 1;
}
