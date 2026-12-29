// The runner (offense) policy, called by Bot2_Think for a runner each game
// frame; fixtures never supply a per-leg destination.
#include "g_local.h"
#include "ai_main.h"
#include "ai_bot2.h"
#include "ai_bot2_internal.h"
#include "g_navmesh.h"
#include "bot2_move.h"
#include "bot2_graph.h"
#include "bot2_defender.h"
#include "bot2_ticklog.h"

// Why the carrier's (or camping runner's) gun, absorb and protect did or did not act this frame, for the tick log.
static struct {int shotTime,absorbTime,protectTime;const char *shot,*absorb,*protect;} runnerWhy[MAX_CLIENTS];
static void ShotWhy(int c,const char *why) {runnerWhy[c].shot=why;runnerWhy[c].shotTime=level.time;}
static void AbsorbWhy(int c,const char *why) {runnerWhy[c].absorb=why;runnerWhy[c].absorbTime=level.time;}
static void ProtectWhy(int c,const char *why) {runnerWhy[c].protect=why;runnerWhy[c].protectTime=level.time;}
void Bot2_PowerTick(int client,const char **absorb,const char **protect) {
    *absorb=runnerWhy[client].absorb && runnerWhy[client].absorbTime==level.time?runnerWhy[client].absorb:"-";
    *protect=runnerWhy[client].protect && runnerWhy[client].protectTime==level.time?runnerWhy[client].protect:"-";
}
#include "bot2_aim.h"
#include "bot2_movecost.h"

// Review batch-2 fixes: on by default; a cvar set to 0
// turns its fix off (records/2026-11-10-review-batch2.md).
static int FixOn(const char *name) {char v[16];trap->Cvar_VariableStringBuffer(name,v,sizeof(v));return !v[0] || atoi(v)!=0;}

// Each runner caches its flag checks for half a second; all runners share
// one query per tick. A dropped flag can remain active at the bottom of a death pit
// until its native return timer expires; it is not necessarily a usable goal.
static struct { int entity,time,checked,reachable; } dropChecks[MAX_CLIENTS][2];
static int dropQueryTime;

// A hurt volume or liquid where the flag lies, tested with `ent`'s hull: the hazard half of the runner's test.
static int DropHazard(gentity_t *ent,gentity_t *flag) {
    int count,i,entities[64],hazard=0;vec3_t mins,maxs;
    VectorAdd(flag->r.currentOrigin,ent->r.mins,mins);
    VectorAdd(flag->r.currentOrigin,ent->r.maxs,maxs);
    count=trap->EntitiesInBox(mins,maxs,entities,64);
    if(count==64)hazard=1;
    for(i=0;i<count;i++) {
        gentity_t *hit=&g_entities[entities[i]];
        if(hit->inuse && (hit->r.contents&CONTENTS_TRIGGER) && hit->classname &&
           !Q_stricmp(hit->classname,"trigger_hurt") &&
           trap->EntityContact(mins,maxs,(sharedEntity_t*)hit,qfalse))hazard=1;
    }
    if(trap->PointContents(flag->r.currentOrigin,ent->s.number)&(CONTENTS_LAVA|CONTENTS_SLIME))hazard=1;
    return hazard;
}

// 1 reachable, 0 not, -1 not answered yet for this flag (another caller had this tick's query): the runner reads
// -1 as no (Bot2_ReachableDrop, as before); chase D and the camper keep going (bot_defenderDropReach).
int Bot2_DropReach(int clientNum,gentity_t *flag,int team) {
    gentity_t *ent=&g_entities[clientNum];
    int slot=team==TEAM_RED?0:1,count,hazard=0,reachable=0;
    vec3_t points[256];
    if(dropChecks[clientNum][slot].checked && dropChecks[clientNum][slot].entity==flag->s.number &&
       level.time>=dropChecks[clientNum][slot].time && level.time-dropChecks[clientNum][slot].time<500)
        return dropChecks[clientNum][slot].reachable;
    // Across all runners, at most one path query and one bounded hazard
    // neighborhood per tick. A pending check stages at the stand meanwhile.
    // A check that expired keeps its last answer until its turn comes (a
    // denied one read as unreachable and flipped the goal for a frame).
    if(dropQueryTime==level.time)return dropChecks[clientNum][slot].checked &&
        dropChecks[clientNum][slot].entity==flag->s.number?dropChecks[clientNum][slot].reachable:-1;
    dropQueryTime=level.time;
    hazard=DropHazard(ent,flag);
    if(!hazard && Graph_CellCount()>0) {
        // The movement graph answers as the planner will: from the cell the
        // bot plans from to the objective's cell. A flag off every admitted
        // cell (a pit, a hurt volume) has none. No navmesh needed.
        static int cells[GRAPH_MAX_PATH],edges[GRAPH_MAX_PATH];
        int from=Move_RootCell(ent->client->ps.origin),to=Graph_Nearest(flag->r.currentOrigin,64,64);
        reachable=from>=0 && to>=0 && Graph_PathTable(from,to,cells,edges,GRAPH_MAX_PATH,NULL)>0;
    } else if(!hazard) {
        count=NavMesh_GetPath(clientNum,ent->client->ps.origin,flag->r.currentOrigin,&points[0][0],256);
        reachable=count>0 && count<256 && Distance(points[0],ent->client->ps.origin)<=128 &&
            Distance(points[count-1],flag->r.currentOrigin)<=64;
    }
    {
      if(!dropChecks[clientNum][slot].checked || dropChecks[clientNum][slot].entity!=flag->s.number ||
         reachable!=dropChecks[clientNum][slot].reachable)
        Bot2_PrintTelemetry(1,"[OBJECTIVE] dropped_flag entity=%d reachable=%d origin=%.1f,%.1f,%.1f level=%d\n",
            flag->s.number,reachable,flag->r.currentOrigin[0],flag->r.currentOrigin[1],flag->r.currentOrigin[2],level.time);
      dropChecks[clientNum][slot].reachable=reachable;
    }
    dropChecks[clientNum][slot].checked=1;dropChecks[clientNum][slot].entity=flag->s.number;dropChecks[clientNum][slot].time=level.time;
    return dropChecks[clientNum][slot].reachable;
}
qboolean Bot2_ReachableDrop(int clientNum,gentity_t *flag,int team) {return Bot2_DropReach(clientNum,flag,team)>0;}
// For chase D and the camper (bot_defenderDropReach): a flag out of reach is a property of where it
// lies, not of where the asker stands: at rest (a dropped flag bounces and falls first), and with no graph cell
// within 64 u or a hazard on it, as the fix reads. The runner's route test from the asker's own cell
// failed whenever chase D was in the air or off the graph (the second arm: 20 RETURN_SKIP a world, mostly flags on
// ordinary floor); the first arm also counted a pending query as no.
qboolean Bot2_DropOutOfReach(int clientNum,gentity_t *flag,int team) {
    (void)team;
    if(flag->s.pos.trType!=TR_STATIONARY)return qfalse;
    if(Graph_CellCount()>0 && Graph_Nearest(flag->r.currentOrigin,64,64)<0)return qtrue;
    return DropHazard(&g_entities[clientNum],flag);
}

static qboolean Available(gentity_t *flag) {
    // Picked-up items stay linked for native respawning/mover support.
    return flag && flag->r.linked && (flag->r.contents&CONTENTS_TRIGGER) && !(flag->s.eFlags&EF_NODRAW);
}

// The base flag of a team, cached (records/2026-10-03-perf-lossless.md): the runner looked it up four
// times a frame and the defenders up to eight, each a scan of every entity by classname. A team's stand flag is
// spawned once and never freed, so the first non-dropped match is always that entity; the cache holds its index,
// checks it on every use (in use, the classname, not a dropped copy) and scans again when it fails or when level
// time went back (a new map). A map with two base flags for a team is never cached: every call scans, as before.
gentity_t *Bot2_BaseFlag(int team) {
    static struct { int index,time,ambiguous; } cache[2];
    const char *name=team==TEAM_RED?"team_CTF_redflag":"team_CTF_blueflag";
    int t=team==TEAM_RED?0:1;gentity_t *flag=NULL,*first=NULL;int n=0;
    if(level.time<cache[t].time)cache[t].index=0,cache[t].ambiguous=0;
    cache[t].time=level.time;
    if(cache[t].index>0 && !cache[t].ambiguous) {
        gentity_t *e=&g_entities[cache[t].index];
        if(e->inuse && e->classname && !strcmp(e->classname,name) && !(e->flags&FL_DROPPED_ITEM))return e;
    }
    while((flag=G_Find(flag,FOFS(classname),name)))
        if(!(flag->flags&FL_DROPPED_ITEM)) {if(!first)first=flag;n++;}
    cache[t].index=first?first->s.number:0;cache[t].ambiguous=n>1;
    return first;
}

// A team's flag entities (its stand flag and any dropped copy), in entity order: the
// runner, the defenders and the keep-out box each found them by a classname scan of every entity, five or six times
// a frame for a base or chase D, about 30 scans a 4v4 frame. Collected again when the level time, the map, the
// entity count or bot2_entitySerial (any spawn or free, such as a carrier's dropped flag) changes, so what
// Bot2_NextFlag returns is what G_Find(flag,FOFS(classname),<team>flag) would.
unsigned int bot2_entitySerial;
static struct { int time,start,numEntities,count,built;unsigned int serial;int entity[8]; } flagList[2];
gentity_t *Bot2_NextFlag(int team,gentity_t *after) {
    int t=team==TEAM_RED?0:1,i,from=after?(int)(after-g_entities)+1:0;
    if(!flagList[t].built || flagList[t].time!=level.time || flagList[t].start!=level.startTime ||
       flagList[t].numEntities!=level.num_entities || flagList[t].serial!=bot2_entitySerial) {
        gentity_t *flag=NULL;
        flagList[t].count=0;flagList[t].built=1;
        while((flag=G_Find(flag,FOFS(classname),t?"team_CTF_blueflag":"team_CTF_redflag"))!=NULL) {
            if(flagList[t].count>=ARRAY_LEN(flagList[t].entity)) {flagList[t].built=0;break;}   // too many: scan each time
            flagList[t].entity[flagList[t].count++]=(int)(flag-g_entities);
        }
        flagList[t].time=level.time;flagList[t].start=level.startTime;flagList[t].numEntities=level.num_entities;
        flagList[t].serial=bot2_entitySerial;
        if(!flagList[t].built)return G_Find(after,FOFS(classname),t?"team_CTF_blueflag":"team_CTF_redflag");
    }
    for(i=0;i<flagList[t].count;i++)if(flagList[t].entity[i]>=from && g_entities[flagList[t].entity[i]].inuse)
        return &g_entities[flagList[t].entity[i]];
    return NULL;
}

static gentity_t *Flag(int team,qboolean dropped) {
    gentity_t *flag=NULL;
    if(!dropped)return Bot2_BaseFlag(team);
    while((flag=Bot2_NextFlag(team,flag)))
        if(!!(flag->flags&FL_DROPPED_ITEM)==!!dropped && (!dropped || Available(flag)))return flag;
    return NULL;
}

// Pressed-carrier melee (bot_carrierMelee): a
// movement-only runner under 20 u/s with a live
// opposing player within 48 units (bot_carrierMeleeRange) faces that player and swings the saber
// forward. Every Q3 distant stall was this standstill with a defender at
// 30 units; movement keeps its command whenever it actually moves, so only
// that dead time is spent. Prints one line per swing episode.
static int meleeSince[MAX_CLIENTS];

#define CARRIER_MELEE_STILL_MS 600
static float RunnerCvar(const char *name,float fallback);
static void CarrierMelee(int clientNum,usercmd_t *cmd) {
    int still;
    gentity_t *ent=&g_entities[clientNum],*best=NULL;playerState_t *ps=&ent->client->ps;
    float bestDistance=48,speed,yaw,pitch,horizontal;int i,team=ent->client->sess.sessionTeam,range;vec3_t delta;
    // bot_carrierMeleeRange (default 48): the one-defender pilot's body blocks
    // stop the runner 52-62 u from the defender, where its forecast refuses
    // the body (docs/movement/records/2026-09-27-one-defender.md).
    range=trap->Cvar_VariableIntegerValue("bot_carrierMeleeRange");
    if(range>0)bestDistance=(float)min(range,192);
    {   // bot_carrierMelee: unset is the production value, on; 0 off
        char value[16];
        trap->Cvar_VariableStringBuffer("bot_carrierMelee",value,sizeof(value));
        if(value[0] && !atoi(value)) {meleeSince[clientNum]=0;return;}
    }
    if(ps->weapon!=WP_SABER ||
       ps->groundEntityNum==ENTITYNUM_NONE) {meleeSince[clientNum]=0;return;}
    speed=sqrtf(ps->velocity[0]*ps->velocity[0]+ps->velocity[1]*ps->velocity[1]);
    if(speed>=20 || cmd->upmove) {meleeSince[clientNum]=0;return;}
    for(i=0;i<level.maxclients;i++) {
        gentity_t *other=&g_entities[i];float distance;
        if(i==clientNum || !other->inuse || !other->client || other->health<=0 ||
           other->client->pers.connected!=CON_CONNECTED ||
           other->client->sess.sessionTeam==team ||
           (other->client->sess.sessionTeam!=TEAM_RED && other->client->sess.sessionTeam!=TEAM_BLUE))continue;
        distance=Distance(ps->origin,other->r.currentOrigin);
        if(distance<bestDistance) {bestDistance=distance;best=other;}
    }
    if(!best) {meleeSince[clientNum]=0;return;}
    VectorSubtract(best->r.currentOrigin,ps->origin,delta);
    horizontal=sqrtf(delta[0]*delta[0]+delta[1]*delta[1]);
    yaw=atan2f(delta[1],delta[0])*180/M_PI;
    pitch=-atan2f(delta[2],max(1,horizontal))*180/M_PI;
    cmd->angles[YAW]=ANGLE2SHORT(yaw)-ps->delta_angles[YAW];
    cmd->angles[PITCH]=ANGLE2SHORT(pitch)-ps->delta_angles[PITCH];
    // Keep the native floor/hazard gate when turning a stopped runner toward
    // a defender. If the step is unsafe, it can still swing from its footing.
    // bot_carrierMeleeStill 1 (default 0): with the movement holding still (a knock left it without a route), swing from
    // where it stands for the first CARRIER_MELEE_STILL_MS. The step took it past the 20 u/s this starts under, so the
    // next frame braked and the one after stepped again: full forward and full back in turn (records/2026-12-22-key-flips.md).
    still=RunnerCvar("bot_carrierMeleeStill",0)>0 && !cmd->forwardmove && !cmd->rightmove &&
        (!meleeSince[clientNum] || level.time-meleeSince[clientNum]<CARRIER_MELEE_STILL_MS);
    cmd->forwardmove=!still && TraceFloorScore(ent,ps->origin,yaw,48,NULL)>=0?127:0;
    cmd->rightmove=0;cmd->upmove=0;
    cmd->buttons|=BUTTON_ATTACK;
    if(!meleeSince[clientNum]) {
        meleeSince[clientNum]=level.time;
        Bot2_PrintTelemetry(1,"[MELEE] swing client=%d level=%d target=%d distance=%.1f speed=%.1f wish=%d,%d owner=%s\n",
            clientNum,level.time,best->s.number,bestDistance,speed,cmd->forwardmove,cmd->rightmove,Bot2_MovementOwner(clientNum));
    }
}

// bot_runnerAbsorb (default 0; 1 the pit-exposure rule, 2 the approach rule): raises the
// runner's absorb (FP_ABSORB, level 3 from the loadout, kejim_runner.bot/.jkb)
// when a perceived enemy could throw it into a lethal fall or hurt volume at
// a pit edge (docs/movement/MILESTONE_A.md, step 1). Activation only: the
// policy never presses while absorb is already active, because a second press
// switches it off (ForceAbsorb, w_force.c); it ends on its own after 20 s, at
// Force 0, or when protect is raised. One generic_cmd per frame: a Speed
// purchase the movement already issued this frame (GENCMD_FORCE_SPEED) is
// never clobbered, since the route planner's Speed buy matters more than a
// press that can wait one frame.
//
// Perception. A threat is an enemy (any opposing, connected, live client, not
// only the fixture defenders) the runner can presently see (PVS plus an
// unobstructed trace to its hull centre, as the defenders' own Visible does
// from their side) or saw within RUNNER_ABSORB_MEMORY_MS, and that is within
// RUNNER_ABSORB_RANGE (ForceThrow's own radius, w_force.c). The runner cannot
// read an enemy's Force pool, so it keeps a soft per-threat estimate
// (runnerThreat_t): 50 at the start of a perceived life (100 granted, 50 spent
// on Speed, an assumed starting pool), -20 per perceived throw (the hand extends
// to HANDEXTEND_FORCEPUSH/FORCEPULL while seen; push and pull both cost 20 at
// every level, forcePowerNeeded in bg_pmove.c), regenerating at the server's
// g_forceRegenTime ms per point, capped at 100. A threat is "able" at an
// estimate >= 20. Bias: any doubt raises absorb, so
// exposure only needs one able threat, not proof every threat can throw.
//
// Exposure (cheap, conservative approximation; documented cost below). For
// each able threat, two hypothetical velocities are built with ForceThrow's
// own rule (bot2_defender.c ThrowVelocity): a pull toward the threat and a
// push away from it, both at level 3 (the runner does not know the threat's
// actual level, so it assumes the worst) and without a counter credit (the
// runner's own counter is a second decision, not assumed here). Each is swept
// forward from the runner's current origin under gravity alone, no air-control
// input (also pessimistic: a real recovery option would only ever escape a
// flight this approximation calls lethal, consistent with "any doubt raises
// absorb"), until it lands on a floor, touches a lethal trigger_hurt/lava/
// slime volume or reaches RUNNER_ABSORB_HORIZON_MS. This only checks the
// runner's present state, not every point along a committed flight (the step
// 1 plan's fuller ask); a committed-flight sweep is open follow-up work once
// uptime and refusals are measured. Cost: at most two 80-step trace sweeps per
// able threat, gated to once every RUNNER_ABSORB_EVAL_MS. Threat-model
// bookkeeping (RunnerPerceive, below: one visibility trace per enemy) runs on
// every frame the runner is alive on a team, whatever bot_runnerAbsorb and
// bot_runnerProtect say, whether or not this frame's generic_cmd is already
// claimed and through either policy's press cooldown, so a throw or respawn is
// not missed between evals and protect has last-seen positions with absorb
// off. That trace per enemy is paid with both powers off too, deliberately.
//
// Force pool (bot_runnerAbsorbReserve, default 10): raises only when Force is
// at least the 10-point activation cost plus the reserve, so a Speed purchase
// the route depends on is not starved by an absorb press; a refusal for Force
// logs ABSORB_SKIP.
#define RUNNER_ABSORB_RANGE 1024.0f      // ForceThrow's radius, w_force.c
#define RUNNER_ABSORB_MEMORY_MS 1000     // how long a last sighting still counts as a threat
#define RUNNER_ABSORB_EVAL_MS 150        // exposure re-check cadence
#define RUNNER_ABSORB_HORIZON_MS 2000    // sweep horizon for the exposure forecast
#define RUNNER_ABSORB_SKIP_LOG_MS 2000   // rate limit for ABSORB_SKIP
#define RUNNER_ABSORB_THROW_COST 20      // push/pull cost at every level, forcePowerNeeded
#define RUNNER_ABSORB_ABLE_FORCE 20      // minimum estimate to count a threat as able
#define RUNNER_ABSORB_LIFE_FORCE 50      // assumed Force at the start of a perceived life
#define RUNNER_ABSORB_OFF_FORCE 50       // mode 2: absorb is dropped once Force is over this
#define RUNNER_ABSORB_APPROACH 1500.0f   // mode 2: raised within this of the flag it is going for
#define RUNNER_ABSORB_PRESS_MS 300       // at most one absorb press this often
extern int forcePowerNeeded[NUM_FORCE_POWER_LEVELS][NUM_FORCE_POWERS];   // the power costs, bg_pmove.c
extern qboolean WP_ForcePowerUsable(gentity_t *self, forcePowers_t forcePower);   // w_force.c

typedef struct {
    int estimate;          // soft model of this client's Force, -1 until its first sighting
    int lastUpdate;         // last time estimate accounted for regen
    int lastSeenTime;       // last time this client was actually visible
    vec3_t lastSeenOrigin;  // its r.currentOrigin at lastSeenTime: a perceived position, not a live one
    int lastHandExtend;     // forceHandExtend at the last visible frame, to edge-detect a throw
    qboolean alive;         // perceived: set at a sighting, cleared by a seen death or a disconnect
} runnerThreat_t;
static runnerThreat_t runnerThreat[MAX_CLIENTS][MAX_CLIENTS];   // [runner][enemy]

typedef struct {
    int nextEval;
    qboolean exposed;
    int threats,able;
    int lastSkipLog;
    int lastPress;
} runnerAbsorbState_t;
static runnerAbsorbState_t runnerAbsorb[MAX_CLIENTS];

// Mirrors the defenders' own Visible (bot2_defender.c): PVS, then an
// unobstructed trace to the target's hull centre.
static qboolean RunnerCanSee(gentity_t *self,gentity_t *other) {
    vec3_t eye,center;trace_t tr;
    VectorCopy(self->client->ps.origin,eye);eye[2]+=self->client->ps.viewheight;
    VectorAdd(other->r.absmin,other->r.absmax,center);VectorScale(center,.5f,center);
    if(!trap->InPVS(eye,center))return qfalse;
    trap->Trace(&tr,eye,NULL,NULL,center,self->s.number,MASK_SHOT,qfalse,0,0);
    return tr.fraction>=1 || tr.entityNum==other->s.number;
}

// The log prefix for a Force decision or perception line: the runner's keep
// "[RUNNER] ", a guest using the same perception and protect decision (the
// camper, Bot2_ProtectCommand) prints "[DEFENDER] CAMPER_" so the runner's
// counts stay its own.
static const char *ForceLogTag(int clientNum) {
    return Bot2_IsMovementOnly(clientNum)?"[RUNNER] ":"[DEFENDER] CAMPER_";
}

// One [runner][enemy] slot back to "never seen": no estimate, not alive.
static void RunnerThreatClear(runnerThreat_t *t) {
    memset(t,0,sizeof(*t));t->estimate=-1;t->lastHandExtend=HANDEXTEND_NONE;
}

// Perception/Force-model update for every opposing client, each frame (from
// RunnerPerceive): cheap (one trace per enemy) so a throw's hand-extend edge
// or a respawn is not missed between the costlier exposure evaluations. Death
// comes from the kill feed (bot_runnerKillFeed, default 1:
// what the HUD and console tell a human may be used): alive goes false on any
// frame the enemy is at health <= 0, seen or not, and its last-seen position is
// forgotten (it respawns elsewhere); a new life starts at the first sighting
// after that. With 0, only a death seen counts, as before. A slot
// whose client is no longer a connected opponent (disconnect, spectator, team
// change) is cleared, so whoever takes that slot next starts unseen.
static void RunnerUpdateThreats(int clientNum,gentity_t *ent) {
    int i,team=ent->client->sess.sessionTeam,regen=trap->Cvar_VariableIntegerValue("g_forceRegenTime"),killFeed;
    if(regen<=0)regen=200;
    {char text[16];trap->Cvar_VariableStringBuffer("bot_runnerKillFeed",text,sizeof(text));killFeed=!text[0] || atoi(text)!=0;}
    for(i=0;i<level.maxclients;i++) {
        gentity_t *other=&g_entities[i];runnerThreat_t *t=&runnerThreat[clientNum][i];qboolean visible;
        if(i==clientNum)continue;
        if(!other->inuse || !other->client || other->client->pers.connected!=CON_CONNECTED ||
           (other->client->sess.sessionTeam!=TEAM_RED && other->client->sess.sessionTeam!=TEAM_BLUE) ||
           other->client->sess.sessionTeam==team) {RunnerThreatClear(t);continue;}
        // A dead enemy known from the kill feed needs no sight trace (same branch as before).
        visible=other->health<=0 && killFeed?qfalse:RunnerCanSee(ent,other);
        if(other->health<=0 && (visible || killFeed)) {
            if(t->alive && killFeed)t->lastSeenTime=0;
            t->alive=qfalse;continue;
        }
        if(!t->alive) {
            // First sighting of this life (a fresh connect, or a respawn since
            // it was last seen dead): an assumed pool, 100 granted less
            // 50 spent on Speed. Until it is seen it is not perceived alive.
            if(!visible)continue;
            t->estimate=RUNNER_ABSORB_LIFE_FORCE;t->alive=qtrue;t->lastUpdate=level.time;t->lastHandExtend=HANDEXTEND_NONE;
            trap->Print("%sTHREAT_FORCE level=%d client=%d est=%d event=respawn\n",ForceLogTag(clientNum),level.time,i,t->estimate);
        }
        if(level.time>t->lastUpdate) {
            // Whole points only, and the clock advances by what they cost: a
            // per-frame (level.time-lastUpdate)/regen is 25/200 = 0 every
            // frame, and the estimate never regenerated.
            int gained=(level.time-t->lastUpdate)/regen;
            if(t->estimate>=100)t->lastUpdate=level.time;
            else if(gained>0) {t->estimate=min(100,t->estimate+gained);t->lastUpdate+=gained*regen;}
        }
        if(visible) {
            t->lastSeenTime=level.time;VectorCopy(other->r.currentOrigin,t->lastSeenOrigin);
            if((other->client->ps.forceHandExtend==HANDEXTEND_FORCEPUSH || other->client->ps.forceHandExtend==HANDEXTEND_FORCEPULL) &&
               t->lastHandExtend!=other->client->ps.forceHandExtend) {
                t->estimate=max(0,t->estimate-RUNNER_ABSORB_THROW_COST);
                trap->Print("%sTHREAT_FORCE level=%d client=%d est=%d event=throw\n",ForceLogTag(clientNum),level.time,i,t->estimate);
            }
            t->lastHandExtend=other->client->ps.forceHandExtend;
        }
    }
}

// A lethal hurt volume at `origin` (trigger_hurt, lava or slime). Any active
// trigger_hurt that does damage at all (damage > 0, or -1 for an instant kill)
// counts, whatever its per-tick damage against current health: a thrown
// runner in a low-damage volume with no exit still dies there. Deliberately
// more conservative than ReachableDrop's stand test and the defenders' damage
// floor (bot2_defender.c HurtContact): any doubt raises absorb.
static qboolean RunnerHurtContact(gentity_t *ent,const vec3_t origin) {
    int list[MAX_GENTITIES],n,i;vec3_t mins,maxs;
    VectorAdd(origin,ent->r.mins,mins);VectorAdd(origin,ent->r.maxs,maxs);
    n=trap->EntitiesInBox(mins,maxs,list,MAX_GENTITIES);
    for(i=0;i<n;i++) {
        gentity_t *hit=&g_entities[list[i]];
        if(!hit->inuse || !hit->classname || Q_stricmp(hit->classname,"trigger_hurt") || (hit->flags&FL_INACTIVE))continue;
        if(hit->damage!=-1 && hit->damage<=0)continue;
        if(trap->EntityContact(mins,maxs,(sharedEntity_t*)hit,qfalse))return qtrue;
    }
    return !!(trap->PointContents(origin,ent->s.number)&(CONTENTS_LAVA|CONTENTS_SLIME));
}

// ForceThrow's velocity rule (bot2_defender.c ThrowVelocity), at level 3 and
// without a counter credit: the worst case the runner assumes of a threat it
// cannot see the level or counter state of.
static void RunnerThrowVelocity(const vec3_t threat,const vec3_t self,float selfVz,qboolean pull,vec3_t out) {
    vec3_t dir;float length,mod;
    if(pull)VectorSubtract(threat,self,dir);else VectorSubtract(self,threat,dir);
    length=VectorNormalize(dir);
    mod=256*FORCE_LEVEL_3;
    mod-=length*.7f;if(mod<16)mod=16;
    out[0]=dir[0]*mod;out[1]=dir[1]*mod;out[2]=dir[2]*mod;
    if((int)selfVz==0 && out[2]<128)out[2]=128;
}

// Would the given velocity, applied now, end in a lethal hurt volume before it
// lands or the horizon runs out? Gravity only, no air-control input: cheaper
// than Escapes (bot2_defender.c) and pessimistic, matching the rule that any
// doubt raises absorb.
static qboolean RunnerLethalAfterImpulse(gentity_t *ent,const vec3_t impulse,int horizonMs) {
    vec3_t pos,v,next;trace_t tr;int t;const float dt=.025f;float gravity=ent->client->ps.gravity;
    VectorCopy(ent->client->ps.origin,pos);VectorCopy(impulse,v);
    for(t=25;t<=horizonMs;t+=25) {
        v[2]-=gravity*dt;
        VectorMA(pos,dt,v,next);
        trap->Trace(&tr,pos,ent->r.mins,ent->r.maxs,next,ent->s.number,MASK_PLAYERSOLID,qfalse,0,0);
        if(tr.startsolid || tr.allsolid)return qfalse;
        VectorCopy(tr.endpos,pos);
        if(RunnerHurtContact(ent,pos))return qtrue;
        if(tr.fraction<1) {
            if(tr.plane.normal[2]>=.7f)return qfalse;
            {float d=DotProduct(v,tr.plane.normal);VectorMA(v,-1.001f*d,tr.plane.normal,v);}
        }
    }
    return qfalse;
}

// Exposure: any able, perceived threat in reach whose pull-toward or
// push-away would end lethally. *threats counts every perceived threat in
// reach (able or not), *able the ones the soft Force model allows a throw.
// Reads only the perceived model (RunnerUpdateThreats, this frame): a threat
// counts while its perceived life is alive and it was seen within
// RUNNER_ABSORB_MEMORY_MS, and the throw is aimed from where it was last
// seen (its live origin on a visible frame, since the model copies it
// then). A threat that died unseen stays a threat until its death or
// respawn is seen; team is public and read directly.
static qboolean RunnerExposed(gentity_t *ent,int *threats,int *able) {
    int i,team=ent->client->sess.sessionTeam,n=0,nAble=0;qboolean exposed=qfalse;
    for(i=0;i<level.maxclients;i++) {
        gentity_t *other=&g_entities[i];runnerThreat_t *t=&runnerThreat[ent->s.number][i];float distance;
        if(i==ent->s.number || !other->inuse || !other->client)continue;
        if(other->client->sess.sessionTeam!=TEAM_RED && other->client->sess.sessionTeam!=TEAM_BLUE)continue;
        if(other->client->sess.sessionTeam==team)continue;
        if(!t->alive || level.time-t->lastSeenTime>RUNNER_ABSORB_MEMORY_MS)continue;
        distance=Distance(ent->client->ps.origin,t->lastSeenOrigin);
        if(distance>RUNNER_ABSORB_RANGE)continue;
        n++;
        if(t->estimate<RUNNER_ABSORB_ABLE_FORCE)continue;
        nAble++;
        {
            vec3_t vel;
            RunnerThrowVelocity(t->lastSeenOrigin,ent->client->ps.origin,ent->client->ps.velocity[2],qtrue,vel);
            if(RunnerLethalAfterImpulse(ent,vel,RUNNER_ABSORB_HORIZON_MS))exposed=qtrue;
            RunnerThrowVelocity(t->lastSeenOrigin,ent->client->ps.origin,ent->client->ps.velocity[2],qfalse,vel);
            if(RunnerLethalAfterImpulse(ent,vel,RUNNER_ABSORB_HORIZON_MS))exposed=qtrue;
        }
    }
    *threats=n;*able=nAble;
    return exposed;
}

// Raises absorb (GENCMD_FORCE_ABSORB) when exposed, not already active and
// Force allows it. Presses nothing when the movement already claimed this
// frame's one generic_cmd for a Speed purchase; perception is not its job
// (RunnerPerceive runs first, every frame).
#define RUNNER_ABSORB_KEEP 40
static qboolean RunnerUnderFire(int clientNum);
static void RunnerAbsorbPolicy(int clientNum,gentity_t *ent,usercmd_t *cmd) {
    playerState_t *ps=&ent->client->ps;runnerAbsorbState_t *st=&runnerAbsorb[clientNum];int reserve,need,mode;
    {   // default 0: protect alone does better; absorb holds
        // the slot the two powers share (records/2026-10-02-runner-protect-v1.md)
        char value[16];
        trap->Cvar_VariableStringBuffer("bot_runnerAbsorb",value,sizeof(value));
        mode=value[0]?atoi(value):0;
    }
    if(mode!=1)st->exposed=0;   // the exposure test is mode 1's; a stale one would hold protect back
    AbsorbWhy(clientNum,!mode?"off":cmd->generic_cmd?"command_used":"-");
    if(!mode || cmd->generic_cmd)return;
    // One press per RUNNER_ABSORB_PRESS_MS: a press that cannot raise absorb
    // (at the bottom of a pit, say) was repeated every frame.
    if(level.time-st->lastPress<RUNNER_ABSORB_PRESS_MS) {AbsorbWhy(clientNum,"just_pressed");return;}
    // bot_runnerAbsorb 2: raise absorb on the approach,
    // within RUNNER_ABSORB_APPROACH of the flag it is going for, so it is up
    // when the carrier is pulled (95% of pulls land on the carrier,
    // absorb-20261002-a) - it lasts 20 s against a median 2.8 s carry - and
    // drop it once Force is over 50, the second Speed's price. Force does not
    // regenerate while any power is up, so past 50 comes mostly from absorbed
    // throws (a refund of 20 a pull).
    if(mode==2) {
        const gentity_t *goal=bot2_states[clientNum].targetEntNum>=0?&g_entities[bot2_states[clientNum].targetEntNum]:NULL;
        int carrying=ps->powerups[ent->client->sess.sessionTeam==TEAM_RED?PW_BLUEFLAG:PW_REDFLAG]!=0;
        if(ps->fd.forcePowersActive&(1<<FP_ABSORB)) {
            if(ps->fd.forcePower>RUNNER_ABSORB_OFF_FORCE && ps->forceAllowDeactivateTime<level.time) {
                cmd->generic_cmd=GENCMD_FORCE_ABSORB;st->lastPress=level.time;
                trap->Print("[RUNNER] ABSORB_OFF level=%d client=%d force=%d carrying=%d\n",level.time,clientNum,ps->fd.forcePower,carrying);
            }
            return;
        }
        if(carrying || !goal || !goal->inuse || Distance(ps->origin,goal->r.currentOrigin)>RUNNER_ABSORB_APPROACH ||
           ps->fd.forcePower<forcePowerNeeded[ps->fd.forcePowerLevel[FP_ABSORB]][FP_ABSORB])return;
        cmd->generic_cmd=GENCMD_FORCE_ABSORB;st->lastPress=level.time;
        trap->Print("[RUNNER] ABSORB level=%d client=%d reason=approach distance=%.0f force=%d\n",level.time,clientNum,
            Distance(ps->origin,goal->r.currentOrigin),ps->fd.forcePower);
        return;
    }
    // bot_runnerAbsorb 3: with the flag, up while an enemy able to throw was just seen within a throw's reach. A pull
    // stops a carrier mid-hop (677 u/s taken off on Kejim, dead 4 s later) and an absorbed one gives 20 Force back.
    // Not below RUNNER_ABSORB_KEEP: raised at the bare price of 10 it went out at once, again and again, and left
    // nothing for protect (Reze 2026-12-21, four times in 6 s). It may cost the second Speed, which modes 1 and 2 lost captures to (records/2026-10-02-runner-absorb-v1.md).
    if(mode==3) {
        int i,seen=-1;
        // Protect has the slot while it is up or the carrier is under fire: weapons kill it, pulls only set it up.
        if((ps->fd.forcePowersActive&((1<<FP_ABSORB)|(1<<FP_PROTECT))) || RunnerUnderFire(clientNum) || !ps->powerups[ent->client->sess.sessionTeam==TEAM_RED?PW_BLUEFLAG:PW_REDFLAG] ||
           ps->fd.forcePower<RUNNER_ABSORB_KEEP) {
            AbsorbWhy(clientNum,(ps->fd.forcePowersActive&(1<<FP_ABSORB))?"up":(ps->fd.forcePowersActive&(1<<FP_PROTECT))?"protect_up":
                !ps->powerups[ent->client->sess.sessionTeam==TEAM_RED?PW_BLUEFLAG:PW_REDFLAG]?"no_flag":RunnerUnderFire(clientNum)?"under_fire":"force");
            return;
        }
        for(i=0;i<level.maxclients && seen<0;i++) {
            const runnerThreat_t *t=&runnerThreat[clientNum][i];const gentity_t *o=&g_entities[i];
            if(i==clientNum || !o->inuse || !o->client || o->client->sess.sessionTeam==ent->client->sess.sessionTeam || o->client->sess.sessionTeam==TEAM_SPECTATOR)continue;
            if(t->alive && t->estimate>=RUNNER_ABSORB_ABLE_FORCE && level.time-t->lastSeenTime<=RUNNER_ABSORB_MEMORY_MS &&
               Distance(ps->origin,t->lastSeenOrigin)<=RUNNER_ABSORB_RANGE)seen=i;
        }
        if(seen<0) {AbsorbWhy(clientNum,"no_thrower_near");return;}
        AbsorbWhy(clientNum,"pressed");
        cmd->generic_cmd=GENCMD_FORCE_ABSORB;st->lastPress=level.time;
        trap->Print("[RUNNER] ABSORB level=%d client=%d reason=carrier threat=%d force=%d\n",level.time,clientNum,seen,ps->fd.forcePower);
        return;
    }
    if(level.time>=st->nextEval) {
        st->exposed=RunnerExposed(ent,&st->threats,&st->able);
        st->nextEval=level.time+RUNNER_ABSORB_EVAL_MS;
    }
    if(!st->exposed)return;
    if(ps->fd.forcePowersActive&(1<<FP_ABSORB)) {
        if(level.time-st->lastSkipLog>=RUNNER_ABSORB_SKIP_LOG_MS) {
            st->lastSkipLog=level.time;
            trap->Print("[RUNNER] ABSORB_SKIP level=%d client=%d reason=active threats=%d able=%d exposed=1 force=%d\n",
                level.time,clientNum,st->threats,st->able,ps->fd.forcePower);
        }
        return;
    }
    {   // unset is the documented default of 10, not 0
        char value[16];
        trap->Cvar_VariableStringBuffer("bot_runnerAbsorbReserve",value,sizeof(value));
        reserve=value[0]?atoi(value):10;if(reserve<0)reserve=0;
    }
    need=forcePowerNeeded[ps->fd.forcePowerLevel[FP_ABSORB]][FP_ABSORB]+reserve;
    if(ps->fd.forcePower<need) {
        if(level.time-st->lastSkipLog>=RUNNER_ABSORB_SKIP_LOG_MS) {
            st->lastSkipLog=level.time;
            trap->Print("[RUNNER] ABSORB_SKIP level=%d client=%d reason=force threats=%d able=%d exposed=1 force=%d need=%d\n",
                level.time,clientNum,st->threats,st->able,ps->fd.forcePower,need);
        }
        return;
    }
    // Speed first (laps, absorb-20261002-a: absorb up 34% of the time took
    // Speed while carrying from 95% to 70% and captures from 4.50 to 1.38).
    // Projected to when Speed runs out - absorb's activation and its drain
    // over that time; nothing regenerates while a power is up (w_force.c) -
    // Force must still cover the next Speed purchase; with Speed down it must
    // cover one now.
    if(ps->fd.forcePowerLevel[FP_SPEED]>0) {
        int left=0,projected,cost;
        cost=forcePowerNeeded[ps->fd.forcePowerLevel[FP_SPEED]][FP_SPEED];
        if((ps->fd.forcePowersActive&(1<<FP_SPEED)) && ps->fd.forcePowerDuration[FP_SPEED]>level.time)
            left=ps->fd.forcePowerDuration[FP_SPEED]-level.time;
        projected=ps->fd.forcePower-forcePowerNeeded[ps->fd.forcePowerLevel[FP_ABSORB]][FP_ABSORB]-left/600;
        if(projected<cost) {
            if(level.time-st->lastSkipLog>=RUNNER_ABSORB_SKIP_LOG_MS) {
                st->lastSkipLog=level.time;
                trap->Print("[RUNNER] ABSORB_SKIP level=%d client=%d reason=speed threats=%d able=%d exposed=1 force=%d projected=%d speed_cost=%d speed_left=%d\n",
                    level.time,clientNum,st->threats,st->able,ps->fd.forcePower,projected,cost,left);
            }
            return;
        }
    }
    cmd->generic_cmd=GENCMD_FORCE_ABSORB;st->lastPress=level.time;
    trap->Print("[RUNNER] ABSORB level=%d client=%d reason=pit_edge threats=%d able=%d exposed=1 force=%d\n",
        level.time,clientNum,st->threats,st->able,ps->fd.forcePower);
}

// bot_runnerProtect (default 1; Milestone A step 2): raises
// the runner's protect (FP_PROTECT, level 3 from the loadout) when it is under
// perceived fire and absorb's own exposure test (RunnerExposed, above) is not
// currently exposed - absorb always wins a pit, since a thrown runner it
// absorbs is unharmed but a protected one that gets pulled into a pit still
// falls. Activation only, the same discipline as absorb: never press while
// protect is already active (a second press switches it off, ForceProtect,
// w_force.c), at most one press every RUNNER_PROTECT_PRESS_MS, and never when
// this frame's one generic_cmd is already claimed (a Speed purchase or an
// absorb press issued first keeps priority; see RunnerAbsorbPolicy above).
// It ends on its own after 20 s, at Force 0, or when absorb is raised.
//
// Under fire (any one is enough):
//  - an incoming missile: an ET_MISSILE owned by an opposing client, within
//    RUNNER_PROTECT_MISSILE_RANGE, closing on the runner, that the runner can
//    presently see (RunnerCanSee, above; bot2_threat.c only hides young
//    missiles from movement searches and does not itself classify them as
//    threats to a client, so this is a small parallel check, not a reuse);
//  - recent damage: the runner's own health dropped in the last
//    RUNNER_PROTECT_DAMAGE_MS (RunnerUpdateDamage tracks this directly - there
//    is no ready-made hurt timestamp on gclient_t/playerState_t, only
//    lasthurt_client/lasthurt_mod, which name the attacker but not when) by a
//    ranged means of death (RunnerRangedMod: a gun or an explosive, read from
//    lasthurt_mod on the frame of the drop - the hit is what the runner
//    perceives, not the attacker's weapon now) from a connected opposing
//    client. If the runner saw that attacker within RUNNER_ABSORB_MEMORY_MS
//    (the threat model's own memory window, shared on purpose), where it last
//    saw it must be within RUNNER_PROTECT_DAMAGE_RANGE; if not, there is no
//    perceived position to gate on and the hit counts anyway (any doubt
//    raises);
//  - a seen trip mine (classname "laserTrap", the proximity and tripwire mines
//    both use it; bot2_defender.c LayMines/MineCovers) owned by an opposing
//    client, within its splash radius (LT_SPLASH_RAD, g_weapon.c) of the
//    runner, that the runner had line of sight to at some point while it was
//    in range (RunnerMineMark remembers this per mine, keyed on the entity
//    number plus the occupant's identity so a reused number starts unseen; a
//    mine behind the runner now still counts if it was seen approaching).
//
// Force pool: raises only at forcePowerNeeded[level][FP_PROTECT] (10 at level
// 3) or more, same as absorb's own activation cost, no extra reserve (the
// plan's Force budgeting is absorb's job; protect is the cheaper power and the
// rule here is simply "can it afford the press").
#define RUNNER_PROTECT_MISSILE_RANGE 600.0f   // fallback distance for a closing missile
#define RUNNER_PROTECT_DAMAGE_MS 300          // "recent" damage window
#define RUNNER_PROTECT_DAMAGE_RANGE 1200.0f   // a ranged shooter counts this close after a recent hit
#define RUNNER_PROTECT_MINE_RADIUS 256.0f     // LT_SPLASH_RAD, g_weapon.c
#define RUNNER_PROTECT_PRESS_MS 300           // at most one protect press this often
#define RUNNER_PROTECT_EVAL_MS 150            // under-fire re-check cadence
#define RUNNER_PROTECT_SKIP_LOG_MS 2000       // rate limit for PROTECT_SKIP
#define RUNNER_PROTECT_MINE_SLOTS 16          // tracked mine entities per runner, a small ring

typedef struct {
    int lastDamageTime;     // level.time of the last frame this client's health dropped
    int lastDamageAttacker; // ent->client->lasthurt_client at that frame
    int lastDamageMod;      // ent->client->lasthurt_mod at that frame (meansOfDeath_t)
    int lastHealth;         // health as of the previous frame, -1 until first seen (Bot2_RunnerForceReset)
} runnerDamage_t;
static runnerDamage_t runnerDamage[MAX_CLIENTS];

// One remembered mine: entity number plus its occupant's identity (see
// RunnerMineMark); entNum -1 is an empty slot.
typedef struct { int entNum,ownerNum,freetime; qboolean seen; } runnerMineSeen_t;
static runnerMineSeen_t runnerMineSeen[MAX_CLIENTS][RUNNER_PROTECT_MINE_SLOTS];
static int runnerMineSeenNext[MAX_CLIENTS];

typedef struct {
    int nextEval;
    qboolean underFire;
    int reason;         // 0 none, 1 missile, 2 damage, 3 mine (the reason logged)
    int lastSkipLog;
    int lastPress;
} runnerProtectState_t;
static runnerProtectState_t runnerProtect[MAX_CLIENTS];
static qboolean RunnerUnderFire(int clientNum) {return runnerProtect[clientNum].underFire;}

enum {PROTECT_REASON_NONE,PROTECT_REASON_MISSILE,PROTECT_REASON_DAMAGE,PROTECT_REASON_MINE};
static const char *protectReasonNames[]={"none","missile","damage","mine"};

// A ranged means of death (meansOfDeath_t, bg_public.h): a gun, a launcher,
// a sentry or an explosive (thrown, planted or splash). Not fire: saber,
// melee, stun baton, Force lightning, vehicles, world/trigger hazards, falls.
static qboolean RunnerRangedMod(int mod) {
    switch(mod) {
    case MOD_BRYAR_PISTOL:case MOD_BRYAR_PISTOL_ALT:case MOD_BLASTER:case MOD_TURBLAST:
    case MOD_DISRUPTOR:case MOD_DISRUPTOR_SPLASH:case MOD_DISRUPTOR_SNIPER:case MOD_BOWCASTER:
    case MOD_REPEATER:case MOD_REPEATER_ALT:case MOD_REPEATER_ALT_SPLASH:case MOD_DEMP2:case MOD_DEMP2_ALT:
    case MOD_FLECHETTE:case MOD_FLECHETTE_ALT_SPLASH:case MOD_ROCKET:case MOD_ROCKET_SPLASH:
    case MOD_ROCKET_HOMING:case MOD_ROCKET_HOMING_SPLASH:case MOD_THERMAL:case MOD_THERMAL_SPLASH:
    case MOD_TRIP_MINE_SPLASH:case MOD_TIMED_MINE_SPLASH:case MOD_DET_PACK_SPLASH:
    case MOD_CONC:case MOD_CONC_ALT:case MOD_SENTRY:
        return qtrue;
    default:
        return qfalse;
    }
}

// Missiles and mines are seen with RunnerCanSee (above), not a trace to a bare
// point: a trip mine (CreateLaserTrap, g_weapon.c), a detpack and a rocket are
// r.contents MASK_SHOT, so a MASK_SHOT trace to their origin stops on their own
// hull and only the tr.entityNum test accepts them (a point trace requiring
// fraction 1 never saw a mine: 0 mine presses in 810 campaigns).
// RunnerCanSee aims at the absmin/absmax centre, which for these symmetric
// hulls is r.currentOrigin, passing the runner itself; contents-0 bolts still
// pass on fraction 1.

// Tracks the runner's own health frame to frame; a drop is damage taken,
// whoever or whatever it came from. There is no per-hit timestamp kept
// anywhere upstream (lasthurt_client/lasthurt_mod name the attacker, not
// when; G_Damage's damage_blood/damage_armor accumulators are cleared by
// P_DamageFeedback in ClientEndFrame at the end of G_RunFrame, so a hit dealt
// inside the frame (missiles, splash, bots' guns) is already gone when the bot
// thinks, while a human's hitscan between frames is not - they cannot be read
// consistently from here), so health is the signal. Not damage, and skipped:
//  - overheal decay: ClientTimerActions (g_active.c) takes exactly 1 health a
//    second while health is above STAT_MAX_HEALTH and leaves lasthurt_* stale,
//    so a 1-point drop from above max is the timer, not a hit (it would re-blame
//    the last attacker every second). A real hit while overhealed drops more
//    than 1 (with a coincident tick, its damage plus 1) and still counts; only
//    a hit taking exactly 1 health from above max is lost, which no ranged hit
//    this policy cares about does short of a splash edge;
//  - a drop to health <= 0 (a death or self-kill frame): nothing to protect.
// Armor loss is not seen, but shields absorb only half (ARMOR_PROTECTION), so a
// ranged hit still drops health.
static void RunnerUpdateDamage(int clientNum,gentity_t *ent) {
    runnerDamage_t *d=&runnerDamage[clientNum];
    qboolean decay=d->lastHealth>ent->client->ps.stats[STAT_MAX_HEALTH] && d->lastHealth-ent->health==1;
    if(d->lastHealth>=0 && ent->health<d->lastHealth && ent->health>0 && !decay) {
        d->lastDamageTime=level.time;
        d->lastDamageAttacker=ent->client->lasthurt_client;
        d->lastDamageMod=ent->client->lasthurt_mod;
    }
    d->lastHealth=ent->health;
}

// A visible ET_MISSILE owned by an opposing client, within
// RUNNER_PROTECT_MISSILE_RANGE and heading within 60 degrees of the runner
// (not a miss-distance test: a near miss counts).
static qboolean RunnerIncomingMissile(gentity_t *ent) {
    int i,team=ent->client->sess.sessionTeam;
    for(i=MAX_CLIENTS;i<level.num_entities;i++) {
        gentity_t *m=&g_entities[i];vec3_t toRunner;float distance,closing,speed;
        gentity_t *owner;
        if(!m->inuse || m->s.eType!=ET_MISSILE || m->r.ownerNum<0 || m->r.ownerNum>=MAX_CLIENTS)continue;
        owner=&g_entities[m->r.ownerNum];
        if(!owner->client || owner->client->sess.sessionTeam==team ||
           (owner->client->sess.sessionTeam!=TEAM_RED && owner->client->sess.sessionTeam!=TEAM_BLUE))continue;
        VectorSubtract(ent->client->ps.origin,m->r.currentOrigin,toRunner);
        distance=VectorNormalize(toRunner);
        if(distance>RUNNER_PROTECT_MISSILE_RANGE)continue;
        speed=VectorLength(m->s.pos.trDelta);
        if(speed<=0)continue;
        closing=DotProduct(m->s.pos.trDelta,toRunner)/speed;
        if(closing<=0.5f)continue;   // moving away or mostly across, not toward
        if(!RunnerCanSee(ent,m))continue;
        return qtrue;
    }
    return qfalse;
}

// Recent ranged damage from an opposing client (see RunnerUpdateDamage for
// why health deltas are the signal). Reads the hit as perceived - its means
// of death, the attacker's (public) team and where the runner last saw the
// attacker - never the attacker's current weapon, health or origin. A
// shooter not seen within RUNNER_ABSORB_MEMORY_MS has no perceived position,
// so its hit counts without the distance test (any doubt raises).
static qboolean RunnerRecentDamage(gentity_t *ent) {
    runnerDamage_t *d=&runnerDamage[ent->s.number];gentity_t *attacker;runnerThreat_t *t;
    if(level.time-d->lastDamageTime>RUNNER_PROTECT_DAMAGE_MS)return qfalse;
    if(!RunnerRangedMod(d->lastDamageMod))return qfalse;
    if(d->lastDamageAttacker<0 || d->lastDamageAttacker>=MAX_CLIENTS || d->lastDamageAttacker==ent->s.number)return qfalse;
    attacker=&g_entities[d->lastDamageAttacker];
    if(!attacker->inuse || !attacker->client || attacker->client->pers.connected!=CON_CONNECTED)return qfalse;
    if(attacker->client->sess.sessionTeam==ent->client->sess.sessionTeam)return qfalse;
    t=&runnerThreat[ent->s.number][d->lastDamageAttacker];
    if(t->lastSeenTime<=0 || level.time-t->lastSeenTime>RUNNER_ABSORB_MEMORY_MS)return qtrue;
    return Distance(ent->client->ps.origin,t->lastSeenOrigin)<=RUNNER_PROTECT_DAMAGE_RANGE;
}

// Remembers whether the runner has ever had line of sight to this mine while
// scanning it; `visible` marks it seen now, the return is "ever seen". A slot
// is one mine, not one entity number: it matches the number plus the
// occupant's ownerNum and freetime (G_FreeEntity stamps freetime when the
// previous occupant is freed, so it is fixed for a mine's whole life and
// differs for the next one; s.pos.trTime is not fixed, a thrown mine restamps
// it when it sticks). RunnerMineThreat also forgets every slot whose entity
// is no longer that in-use laserTrap, so a freed mine's "seen" never passes to
// whatever reuses its number.
static qboolean RunnerMineMark(int clientNum,gentity_t *m,qboolean visible) {
    runnerMineSeen_t *slots=runnerMineSeen[clientNum];int i;
    for(i=0;i<RUNNER_PROTECT_MINE_SLOTS;i++) {
        if(slots[i].entNum==m->s.number && slots[i].ownerNum==m->r.ownerNum && slots[i].freetime==m->freetime) {
            if(visible)slots[i].seen=qtrue;
            return slots[i].seen;
        }
    }
    i=runnerMineSeenNext[clientNum];runnerMineSeenNext[clientNum]=(i+1)%RUNNER_PROTECT_MINE_SLOTS;
    slots[i].entNum=m->s.number;slots[i].ownerNum=m->r.ownerNum;slots[i].freetime=m->freetime;slots[i].seen=visible;
    return visible;
}

static qboolean RunnerMineSeenBefore(int clientNum,const gentity_t *m) {
    const runnerMineSeen_t *slots=runnerMineSeen[clientNum];int i;
    for(i=0;i<RUNNER_PROTECT_MINE_SLOTS;i++)
        if(slots[i].entNum==m->s.number && slots[i].ownerNum==m->r.ownerNum && slots[i].freetime==m->freetime)
            return slots[i].seen;
    return qfalse;
}

// A seen enemy trip mine within splash reach of the runner right now.
static qboolean RunnerMineThreat(gentity_t *ent) {
    gentity_t *m=NULL;int team=ent->client->sess.sessionTeam,i;qboolean found=qfalse;
    runnerMineSeen_t *slots=runnerMineSeen[ent->s.number];
    for(i=0;i<RUNNER_PROTECT_MINE_SLOTS;i++) {   // forget mines that are gone (RunnerMineMark)
        gentity_t *s;
        if(slots[i].entNum<MAX_CLIENTS || slots[i].entNum>=MAX_GENTITIES)continue;
        s=&g_entities[slots[i].entNum];
        if(!s->inuse || !s->classname || Q_stricmp(s->classname,"laserTrap") ||
           s->r.ownerNum!=slots[i].ownerNum || s->freetime!=slots[i].freetime) {slots[i].entNum=-1;slots[i].seen=qfalse;}
    }
    while((m=G_Find(m,FOFS(classname),"laserTrap"))!=NULL) {
        float distance;qboolean visible,seen;
        if(!m->inuse || m->r.ownerNum<0 || m->r.ownerNum>=MAX_CLIENTS)continue;
        // A teammate's too for a carrier under friendly fire: bringing the flag in it runs into them, and Protect takes two thirds of it.
        if(g_entities[m->r.ownerNum].client && g_entities[m->r.ownerNum].client->sess.sessionTeam==team &&
           !(g_friendlyFire.integer && m->r.ownerNum!=ent->s.number && (ent->client->ps.powerups[PW_REDFLAG] || ent->client->ps.powerups[PW_BLUEFLAG])))continue;
        distance=Distance(ent->client->ps.origin,m->r.currentOrigin);
        visible=distance<=RUNNER_ABSORB_RANGE && RunnerCanSee(ent,m);
        // An unseen mine with no slot has nothing to remember; marking every
        // mine on the map let distant ones evict seen ones past 16.
        seen=visible?RunnerMineMark(ent->s.number,m,qtrue):RunnerMineSeenBefore(ent->s.number,m);
        if(seen && distance<=RUNNER_PROTECT_MINE_RADIUS)found=qtrue;
    }
    return found;
}

// Raises protect (GENCMD_FORCE_PROTECT) when under fire, absorb is neither
// active nor exposed, and Force allows it. Presses nothing when the frame's
// one generic_cmd is already claimed; its damage and threat inputs come from
// RunnerPerceive, which runs first every frame.
// The decision itself, for any client whose perception (RunnerPerceive) runs
// first: the runner here, the camper through Bot2_ProtectCommand. Every input
// is that client's own row of the per-client state.
static void ProtectDecide(int clientNum,gentity_t *ent,usercmd_t *cmd,int mode) {
    playerState_t *ps=&ent->client->ps;runnerProtectState_t *st=&runnerProtect[clientNum];
    runnerAbsorbState_t *absorbSt=&runnerAbsorb[clientNum];int need,fix;const char *tag=ForceLogTag(clientNum);
    ProtectWhy(clientNum,!mode?"off":cmd->generic_cmd?"command_used":"-");
    if(!mode || cmd->generic_cmd)return;
    // One press per RUNNER_PROTECT_PRESS_MS: see RunnerAbsorbPolicy's own note.
    if(level.time-st->lastPress<RUNNER_PROTECT_PRESS_MS) {ProtectWhy(clientNum,"just_pressed");return;}
    if(level.time>=st->nextEval) {
        if(RunnerIncomingMissile(ent))st->reason=PROTECT_REASON_MISSILE;
        else if(RunnerRecentDamage(ent))st->reason=PROTECT_REASON_DAMAGE;
        else if(RunnerMineThreat(ent))st->reason=PROTECT_REASON_MINE;
        else st->reason=PROTECT_REASON_NONE;
        st->underFire=st->reason!=PROTECT_REASON_NONE;
        st->nextEval=level.time+RUNNER_PROTECT_EVAL_MS;
    }
    if(!st->underFire) {ProtectWhy(clientNum,"not_under_fire");return;}
    // bot_protectFixBA11: a client without protect neither presses nor logs a skip.
    fix=FixOn("bot_protectFixBA11");
    if(fix && !(ps->fd.forcePowersKnown&(1<<FP_PROTECT))) {ProtectWhy(clientNum,"not_known");return;}
    if(ps->fd.forcePowersActive&(1<<FP_PROTECT)) {ProtectWhy(clientNum,"up");return;}   // already up; a press now would turn it off
    // bot_runnerAbsorb 3: under fire protect replaces absorb (ForceProtect stops it).
    if((ps->fd.forcePowersActive&(1<<FP_ABSORB)) && trap->Cvar_VariableIntegerValue("bot_runnerAbsorb")!=3) {
        ProtectWhy(clientNum,"absorb");
        if(level.time-st->lastSkipLog>=RUNNER_PROTECT_SKIP_LOG_MS) {
            st->lastSkipLog=level.time;
            trap->Print("%sPROTECT_SKIP level=%d client=%d reason=absorb force=%d health=%d\n",
                tag,level.time,clientNum,ps->fd.forcePower,ent->health);
        }
        return;
    }
    // Absorb wins a genuine pit exposure even if bot_runnerAbsorb would not
    // itself press this frame (Force, press-rate, mode 2's own rules): the
    // shared exposure test (RunnerExposed, RunnerAbsorbPolicy above) is only
    // evaluated there, so this reads its last cached result. Only absorb
    // mode 1 keeps it (the default is 0); with absorb off or on mode 2 it is
    // clear, so protect is free to raise on its own perceived fire.
    if(absorbSt->exposed) {
        ProtectWhy(clientNum,"absorb");
        if(level.time-st->lastSkipLog>=RUNNER_PROTECT_SKIP_LOG_MS) {
            st->lastSkipLog=level.time;
            trap->Print("%sPROTECT_SKIP level=%d client=%d reason=absorb force=%d health=%d\n",
                tag,level.time,clientNum,ps->fd.forcePower,ent->health);
        }
        return;
    }
    need=forcePowerNeeded[ps->fd.forcePowerLevel[FP_PROTECT]][FP_PROTECT];
    // bot_protectKeep N (default 0): not below N Force. Raised at its bare price of 10 it left nothing to run on and went out in the
    // same frame: a quarter of all presses (Kejim 2026-12-24; records/2026-12-24-protect-keep.md). A hit costs it a quarter
    // of the damage and it uses 3.3 a second, so 20 leaves it one rocket or 3 s.
    need=max(need,trap->Cvar_VariableIntegerValue("bot_protectKeep"));
    if(ps->fd.forcePower<need) {
        ProtectWhy(clientNum,"force");
        if(level.time-st->lastSkipLog>=RUNNER_PROTECT_SKIP_LOG_MS) {
            st->lastSkipLog=level.time;
            trap->Print("%sPROTECT_SKIP level=%d client=%d reason=force force=%d health=%d need=%d\n",
                tag,level.time,clientNum,ps->fd.forcePower,ent->health,need);
        }
        return;
    }
    // a press the game would refuse now (hand extended, debounce) keeps the slot and logs a skip.
    if(fix && !WP_ForcePowerUsable(ent,FP_PROTECT)) {
        ProtectWhy(clientNum,"unusable");
        if(level.time-st->lastSkipLog>=RUNNER_PROTECT_SKIP_LOG_MS) {
            st->lastSkipLog=level.time;
            trap->Print("%sPROTECT_SKIP level=%d client=%d reason=unusable force=%d health=%d\n",
                tag,level.time,clientNum,ps->fd.forcePower,ent->health);
        }
        return;
    }
    ProtectWhy(clientNum,"pressed");cmd->generic_cmd=GENCMD_FORCE_PROTECT;st->lastPress=level.time;
    trap->Print("%sPROTECT level=%d client=%d reason=%s force=%d health=%d\n",
        tag,level.time,clientNum,protectReasonNames[st->reason],ps->fd.forcePower,ent->health);
}

// The runner's one per-frame perception step (threat model and its own
// damage), called once from Bot2_MovementOnlyCommand on every frame the runner
// is alive on a team, before and independent of both power policies: their
// modes, a claimed generic_cmd and their press cooldowns gate presses only,
// never what the runner perceives.
static void RunnerPerceive(int clientNum,gentity_t *ent) {
    RunnerUpdateThreats(clientNum,ent);
    RunnerUpdateDamage(clientNum,ent);
}

static void RunnerProtectPolicy(int clientNum,gentity_t *ent,usercmd_t *cmd) {
    char value[16];int mode;
    // default 1: captures 4.31 -> 6.44 and weapon deaths
    // 33 -> 21 a world with absorb off (records/2026-10-02-runner-protect-v1.md)
    trap->Cvar_VariableStringBuffer("bot_runnerProtect",value,sizeof(value));
    mode=value[0]?atoi(value):1;
    ProtectDecide(clientNum,ent,cmd,mode);
}

// The runner's protect decision for another live client on a team (the
// camper, bot_camperProtect, bot2_defender.c; records/2026-10-02-camper-force.md):
// its own perception first (threat model, own damage, seen mines), then the
// same reactive press, after whatever the caller already put in the frame's
// one generic_cmd (a Speed purchase, a throw). Every piece of state is that
// client's own row, cleared by Bot2_RunnerForceReset when it dies. Its lines
// print as [DEFENDER] CAMPER_PROTECT / CAMPER_PROTECT_SKIP / CAMPER_THREAT_FORCE.
void Bot2_ProtectCommand(int clientNum,usercmd_t *cmd) {
    gentity_t *ent=&g_entities[clientNum];int team;
    if(clientNum<0 || clientNum>=MAX_CLIENTS || !ent->client || ent->health<=0)return;
    team=ent->client->sess.sessionTeam;
    if(team!=TEAM_RED && team!=TEAM_BLUE)return;
    RunnerPerceive(clientNum,ent);
    ProtectDecide(clientNum,ent,cmd,1);
}

// Clears this client's absorb/protect state, its damage tracker (lastHealth
// -1), its mine memory and its row of the threat model (every enemy unseen,
// estimate -1). Called from Bot2_ClearState, so it runs at bot setup, map
// load, fixture resets and on every frame the runner is dead: a runner that
// dies forgets what it believed of each enemy's Force and re-estimates each
// at RUNNER_ABSORB_LIFE_FORCE on its next sighting. Other runners' slots for
// this client are left alone (clearing them would hand those runners
// knowledge of this client's reset); RunnerUpdateThreats clears them when
// this client stops being a connected opponent.
void Bot2_RunnerForceReset(int clientNum) {
    int i;
    if(clientNum<0 || clientNum>=MAX_CLIENTS)return;
    for(i=0;i<MAX_CLIENTS;i++)RunnerThreatClear(&runnerThreat[clientNum][i]);
    memset(&runnerAbsorb[clientNum],0,sizeof(runnerAbsorb[clientNum]));
    memset(&runnerProtect[clientNum],0,sizeof(runnerProtect[clientNum]));
    memset(&runnerDamage[clientNum],0,sizeof(runnerDamage[clientNum]));
    runnerDamage[clientNum].lastDamageAttacker=-1;runnerDamage[clientNum].lastHealth=-1;
    for(i=0;i<RUNNER_PROTECT_MINE_SLOTS;i++) {memset(&runnerMineSeen[clientNum][i],0,sizeof(runnerMineSeen_t));runnerMineSeen[clientNum][i].entNum=-1;}
    runnerMineSeenNext[clientNum]=0;
}

void G_Kill(gentity_t *ent);   // g_cmds.c: the /kill self-kill (MOD_SUICIDE)

// Declared goal chain (bot_goalChain "x y z;x y z;..."), a movement test
// fixture: the runner's objective is each point in turn, advancing when it
// stands within reach of it, and the native CTF objective once the chain is
// done. A point on an item is that item's pickup; the chain restarts at the
// fixture's release (bot_corner_start). Empty, the policy is unchanged.
#define GOAL_CHAIN_MAX 16
#define GOAL_CHAIN_REACH 40.0f
#define GOAL_CHAIN_REACH_Z 72.0f
static struct {char text[512];int count;vec3_t point[GOAL_CHAIN_MAX];} goalChain;
static int goalChainIndex[MAX_CLIENTS];

static int GoalChainCount(void) {
    char text[512],*p;int n=0;
    trap->Cvar_VariableStringBuffer("bot_goalChain",text,sizeof(text));
    if(strcmp(text,goalChain.text)) {
        Q_strncpyz(goalChain.text,text,sizeof(goalChain.text));
        for(p=text;*p && n<GOAL_CHAIN_MAX;) {
            vec3_t v;
            if(sscanf(p,"%f %f %f",&v[0],&v[1],&v[2])==3) {VectorCopy(v,goalChain.point[n]);n++;}
            p=strchr(p,';');if(!p)break;p++;
        }
        goalChain.count=n;
        memset(goalChainIndex,0,sizeof(goalChainIndex));
    }
    return goalChain.count;
}

void Bot2_GoalChainReset(int clientNum) {
    if(clientNum<0 || clientNum>=MAX_CLIENTS || !GoalChainCount())return;
    goalChainIndex[clientNum]=0;
    trap->Print("[GOALCHAIN] client=%d level=%d event=start points=%d\n",clientNum,level.time,goalChain.count);
}

// The chain's current point, or NULL when there is none or it is done.
static const float *GoalChainPoint(int clientNum,const playerState_t *ps) {
    int count=GoalChainCount();
    while(goalChainIndex[clientNum]<count) {
        const float *p=goalChain.point[goalChainIndex[clientNum]];
        float dx=ps->origin[0]-p[0],dy=ps->origin[1]-p[1];
        if(dx*dx+dy*dy>GOAL_CHAIN_REACH*GOAL_CHAIN_REACH || fabsf(ps->origin[2]-p[2])>GOAL_CHAIN_REACH_Z)return p;
        goalChainIndex[clientNum]++;
        trap->Print("[GOALCHAIN] client=%d level=%d event=reached index=%d of=%d x=%.1f y=%.1f z=%.1f speed=%.1f\n",
            clientNum,level.time,goalChainIndex[clientNum]-1,count,ps->origin[0],ps->origin[1],ps->origin[2],
            sqrtf(ps->velocity[0]*ps->velocity[0]+ps->velocity[1]*ps->velocity[1]));
    }
    return NULL;
}

// A cvar's value, or `fallback` when it is unset.
static float RunnerCvar(const char *name,float fallback) {
    char text[32];
    trap->Cvar_VariableStringBuffer(name,text,sizeof(text));
    return text[0]?(float)atof(text):fallback;
}

// Self-kill requests (Bot2_RequestSelfKill): who asked, and when.
static struct {int requester,time;} skRequest[MAX_CLIENTS];
void Bot2_RequestSelfKill(int carrier,int requester) {
    if(carrier<0 || carrier>=MAX_CLIENTS)return;
    skRequest[carrier].requester=requester;skRequest[carrier].time=level.time;
}
int Bot2_SelfKillRequested(int carrier) {
    if(carrier<0 || carrier>=MAX_CLIENTS || !skRequest[carrier].time || level.time-skRequest[carrier].time>1000)return -1;
    return skRequest[carrier].requester;
}

// bot_carrierSkHomeMs (default 5000; 0 off): a carrier declines a self-kill request while a
// capture is possible (its own flag on its stand) and its route home is shorter than this many ms: the requester's
// rule (RunnerCamp) reads only health and Force, which late in any carry are low, so a carrier a few seconds from a
// capture killed itself and the flag went back for a full carry. In a standoff (own flag away) the request stands,
// as designed. The route is the shared graph's cost (as RouteMs in bot2_defender.c), else 250 u/s; checked at most
// every 500 ms a carrier. SK_DECLINE logs a decline, at most every 2 s a carrier (as SK_REQUEST).
static struct {int time,declined,routeMs,logged;} skHonour[MAX_CLIENTS];
qboolean Bot2_SelfKillHonour(gentity_t *carrier,const char *role) {
    int n=carrier->s.number,team=carrier->client->sess.sessionTeam;
    int guard=(int)RunnerCvar("bot_carrierSkHomeMs",5000);gentity_t *own;
    if(guard<=0 || n<0 || n>=MAX_CLIENTS)return qtrue;
    if(!skHonour[n].time || level.time<skHonour[n].time || level.time-skHonour[n].time>=500) {
        own=Bot2_BaseFlag(team==TEAM_RED?TEAM_RED:TEAM_BLUE);
        skHonour[n].time=level.time;skHonour[n].declined=0;skHonour[n].routeMs=-1;
        if(own && !(own->s.eFlags&EF_NODRAW)) {   // the own flag is home: reaching the stand captures
            static int cells[GRAPH_MAX_PATH],edges[GRAPH_MAX_PATH];
            const float *stand=VectorLength(own->s.origin)>0?own->s.origin:own->r.currentOrigin;
            int a=Graph_Nearest(carrier->client->ps.origin,96,96),b=Graph_Nearest(stand,96,96),cost;
            skHonour[n].routeMs=a>=0 && b>=0 && Graph_PathTable(a,b,cells,edges,GRAPH_MAX_PATH,&cost)>0?cost:
                (int)(Distance(carrier->client->ps.origin,stand)/250.0f*1000.0f);
            skHonour[n].declined=skHonour[n].routeMs<guard;
        }
    }
    if(skHonour[n].declined && (level.time>=skHonour[n].logged || skHonour[n].logged-level.time>2000)) {
        skHonour[n].logged=level.time+2000;
        trap->Print("[RUNNER] SK_DECLINE level=%d client=%d role=%s requester=%d route_ms=%d guard_ms=%d health=%d force=%d\n",
            level.time,n,role,Bot2_SelfKillRequested(n),skHonour[n].routeMs,guard,carrier->health,carrier->client->ps.fd.forcePower);
    }
    return !skHonour[n].declined;
}

// bot_runnerCampWork (default 0 off): what a runner camping the enemy stand does while it waits, instead of standing
// there: it heals when low, arms itself, and fights near the stand without leaving it. In order:
//   medpack   health under bot_runnerCampMedHealth (50): the nearest medpack on its spot within
//             bot_runnerCampItemRange (1,500) of the stand;
//   repeater  no repeater: the nearest repeater on its spot within that range;
//   fight     at its camp spot: shoots the enemy carrier (the fc goal no longer runs at it: it stays at the camp spot),
//             else an enemy defender-layer bot seen within bot_runnerCampFightRange (900) of the stand, with the
//             repeater's primary (else the blaster, else the pistol; none: no shots), aimed by the shared human aim
//             kernel (bot2_aim.c, the defenders' settings) after a bot_runnerCampEngageMs (400) acquisition.
// RUNNER_WORK lines log changes of what it does; RUNNER_WORK_FIRE a shot every 2 s at most.
static struct {int work,since,target,acquired,fireLog,shots;} campWork[MAX_CLIENTS];
static gentity_t *CampItem(const vec3_t stand,const vec3_t near,float range,int type,int tag) {
    gentity_t *best=NULL;float bestD=0;int i;
    for(i=MAX_CLIENTS;i<level.num_entities;i++) {
        gentity_t *e=&g_entities[i];float d;
        if(!e->inuse || !e->item || e->s.eType!=ET_ITEM || (e->s.eFlags&EF_NODRAW) || !e->r.contents)continue;
        if(e->item->giType!=type || (tag>=0 && e->item->giTag!=tag))continue;
        if(Distance(e->r.currentOrigin,stand)>range)continue;
        d=Distance(e->r.currentOrigin,near);
        if(!best || d<bestD) {best=e;bestD=d;}
    }
    return best;
}
static int CampGun(const playerState_t *ps) {
    static const int order[3]={WP_REPEATER,WP_BLASTER,WP_BRYAR_PISTOL};int i;
    for(i=0;i<3;i++)
        if((ps->stats[STAT_WEAPONS]&(1<<order[i])) && ps->ammo[weaponData[order[i]].ammoIndex]>=weaponData[order[i]].energyPerShot)return order[i];
    return WP_NONE;
}
// bot_carrierFight: the camping runner fights as a carrier does (CarrierFight: its guns, splash and rocket rules, its pick of the enemy).
static int campFights[MAX_CLIENTS];
static void CarrierFight(int clientNum,gentity_t *ent,usercmd_t *cmd);
static void CampFire(int clientNum,gentity_t *ent,gentity_t *target,usercmd_t *cmd) {
    playerState_t *ps=&ent->client->ps;bot2_aimTarget_t t;bot2_aimSolution_t sol;bot2_aimHuman_t h;trace_t tr;
    vec3_t eye,across,view;float along,dist,angular,left;int gun=CampGun(ps);
    ShotWhy(clientNum,"weapon");
    if(gun==WP_NONE)return;
    ShotWhy(clientNum,"no_solution");
    cmd->weapon=gun;
    if(campWork[clientNum].target!=target->s.number) {
        campWork[clientNum].target=target->s.number;campWork[clientNum].acquired=level.time;Bot2_AimHumanReset(clientNum,ps->viewangles);
    }
    VectorCopy(ps->origin,eye);eye[2]+=ps->viewheight;
    VectorCopy(target->client->ps.origin,t.origin);VectorCopy(target->client->ps.velocity,t.velocity);
    VectorCopy(target->r.mins,t.mins);VectorCopy(target->r.maxs,t.maxs);
    t.grounded=target->client->ps.groundEntityNum!=ENTITYNUM_NONE;t.skip=target->s.number;
    if(!(Bot2_AimHumanPoint(eye,gun,BOT2_AIM_PRIMARY,&t,&sol)&BOT2_AIM_OK))return;
    dist=Distance(eye,t.origin);
    VectorSubtract(t.origin,eye,across);VectorNormalize(across);along=DotProduct(t.velocity,across);
    VectorMA(t.velocity,-along,across,across);angular=VectorLength(across)/(dist>1?dist:1)*180/M_PI;
    h.lagMs=RunnerCvar("bot_aimLagMs",300);h.turnRate=RunnerCvar("bot_aimTurnRate",500);
    h.errorDeg=Bot2_AimHumanError(gun,BOT2_AIM_PRIMARY,angular,RunnerCvar("bot_aimErrorScale",1));h.errorMs=RunnerCvar("bot_aimErrorMs",200);
    left=Bot2_AimHumanStep(clientNum,sol.angles,&h,view);
    ShotWhy(clientNum,ps->weapon!=gun?"weapon":left>4?"align":"engage");
    cmd->angles[PITCH]=ANGLE2SHORT(view[PITCH])-ps->delta_angles[PITCH];
    cmd->angles[YAW]=ANGLE2SHORT(view[YAW])-ps->delta_angles[YAW];cmd->angles[ROLL]=0;
    if(level.time-campWork[clientNum].acquired<RunnerCvar("bot_runnerCampEngageMs",400) || left>4 || ps->weapon!=gun)return;
    ShotWhy(clientNum,"blocked");trap->Trace(&tr,eye,NULL,NULL,sol.point,clientNum,MASK_SHOT,qfalse,0,0);
    if(tr.fraction<1 && tr.entityNum!=target->s.number)return;
    if(Bot2_TeamHold(ent,target,eye,gun,BOT2_AIM_PRIMARY,&sol,view)) {ShotWhy(clientNum,"mate");return;}
    ShotWhy(clientNum,"fired");cmd->buttons|=BUTTON_ATTACK;campWork[clientNum].shots++;
    if(level.time>=campWork[clientNum].fireLog) {
        campWork[clientNum].fireLog=level.time+2000;
        trap->Print("[RUNNER] RUNNER_WORK_FIRE level=%d client=%d target=%d carrier=%d weapon=%d dist=%.0f shots=%d health=%d\n",level.time,clientNum,
            target->s.number,target->client->ps.powerups[PW_REDFLAG] || target->client->ps.powerups[PW_BLUEFLAG],gun,dist,campWork[clientNum].shots,ent->health);
    }
}
static const char *campWorkName[MAX_CLIENTS];   // the current work, for the tick log
static void CampWorkLog(int clientNum,int work,const char *name,gentity_t *ent,const vec3_t to,int other) {
    if(work==campWork[clientNum].work && campWork[clientNum].since)return;
    trap->Print("[RUNNER] RUNNER_WORK level=%d client=%d work=%s ms=%d health=%d other=%d x=%.0f y=%.0f to=%.0f,%.0f,%.0f\n",level.time,clientNum,name,
        campWork[clientNum].since?level.time-campWork[clientNum].since:0,ent->health,other,ent->client->ps.origin[0],ent->client->ps.origin[1],to[0],to[1],to[2]);
    campWork[clientNum].work=work;campWork[clientNum].since=level.time;campWorkName[clientNum]=name;
}

// bot_runnerCamp (default 1): a runner whose teammate carries
// the enemy flag "should go to enemy base, camp around the flagstand, and if the
// enemy carrier comes around it should try to kill them OR if their FC is low
// health it should stay ready to re-grab in case the enemy returns or even ask
// for sk to start their own run if like force etc is in a good shape". Goals:
//   fc    the enemy carrying its own flag, perceived (seen, or within
//         bot_defenderHearRange) within bot_runnerCampLeash (default 1,000) of
//         the enemy stand: run at it; the carrier melee swings once it is near;
//   camp  else a spot 200-500 u from the enemy stand nearest where it is
//         (Bot2_CampSpot), standing there: a teammate carrier's death or /kill
//         returns the flag to that stand, and the runner's fetch takes it.
// And while camping within 600 u of the stand with health 80+ and Force 75+, it
// asks a teammate carrier with health under bot_runnerCampSkHealth (40), or
// Force under 20 without Speed, to /kill (Bot2_RequestSelfKill); the runner and
// the camper honour it while carrying. RUNNER_CAMP lines log goal changes.
static struct {int goal,since,spotTime,have,skNext,retry;vec3_t spot;} runnerCamp[MAX_CLIENTS];
static qboolean RunnerCamp(int clientNum,gentity_t *ent,gentity_t *enemyFlag,usercmd_t *cmd) {
    playerState_t *ps=&ent->client->ps;int team=ent->client->sess.sessionTeam,i,goal=0;
    int ownPw=team==TEAM_RED?PW_REDFLAG:PW_BLUEFLAG,enemyPw=team==TEAM_RED?PW_BLUEFLAG:PW_REDFLAG;
    gentity_t *mate=NULL,*fc=NULL,*item=NULL,*foe=NULL;vec3_t stand,to;float leash=RunnerCvar("bot_runnerCampLeash",1000);
    int work=(int)RunnerCvar("bot_runnerCampWork",0),roam=Bot2_KeepMoving();
    if(!RunnerCvar("bot_runnerCamp",1) || !enemyFlag)return qfalse;
    VectorCopy(VectorLength(enemyFlag->s.origin)>0?enemyFlag->s.origin:enemyFlag->r.currentOrigin,stand);
    for(i=0;i<level.maxclients;i++) {
        gentity_t *o=&g_entities[i];
        if(i==clientNum || !o->inuse || !o->client || o->client->pers.connected!=CON_CONNECTED || o->health<=0)continue;
        if(o->client->sess.sessionTeam==team && o->client->ps.powerups[enemyPw])mate=o;
        else if(o->client->sess.sessionTeam!=team && o->client->ps.powerups[ownPw] && Distance(o->client->ps.origin,stand)<leash &&
                (RunnerCanSee(ent,o) || Distance(o->client->ps.origin,ps->origin)<RunnerCvar("bot_defenderHearRange",1500)))fc=o;
    }
    if(fc && !work) {
        int cell=Graph_Nearest(fc->client->ps.origin,128,128);goal=1;
        if(cell>=0) {const graphCell_t *c=Graph_Cell(cell);VectorSet(to,c->ix*(float)GRAPH_GRID,c->iy*(float)GRAPH_GRID,c->z);}
        else VectorCopy(fc->client->ps.origin,to);
    } else {
        // bot_keepMoving: from spot to spot round the stand, a third of the way at a time, not standing on one.
        if(roam && runnerCamp[clientNum].have && Distance(ps->origin,runnerCamp[clientNum].spot)<=64) {
            float dx=ps->origin[0]-stand[0],dy=ps->origin[1]-stand[1],d=max(1,sqrtf(dx*dx+dy*dy));vec3_t next;
            VectorSet(next,stand[0]+350*(-.5f*dx-.866f*dy)/d,stand[1]+350*(.866f*dx-.5f*dy)/d,stand[2]);
            runnerCamp[clientNum].have=Bot2_CampSpot(stand,200,500,next,runnerCamp[clientNum].spot);runnerCamp[clientNum].spotTime=level.time;
            runnerCamp[clientNum].retry=runnerCamp[clientNum].have?0:level.time+1000;
        // A search that found no spot (it holds the stand) waits a second before the next one.
        } else if((!runnerCamp[clientNum].have && (level.time>=runnerCamp[clientNum].retry || runnerCamp[clientNum].retry-level.time>1000)) || (!roam && runnerCamp[clientNum].have && level.time-runnerCamp[clientNum].spotTime>=1000 && Distance(ps->origin,runnerCamp[clientNum].spot)>48) ||
                  (roam && runnerCamp[clientNum].have && level.time-runnerCamp[clientNum].spotTime>=4000)) {
            runnerCamp[clientNum].have=Bot2_CampSpot(stand,200,500,ps->origin,runnerCamp[clientNum].spot);runnerCamp[clientNum].spotTime=level.time;
            runnerCamp[clientNum].retry=runnerCamp[clientNum].have?0:level.time+1000;
        }
        VectorCopy(runnerCamp[clientNum].have?runnerCamp[clientNum].spot:stand,to);
    }
    if(goal!=runnerCamp[clientNum].goal || !runnerCamp[clientNum].since) {
        trap->Print("[RUNNER] RUNNER_CAMP level=%d client=%d goal=%s from=%s ms=%d x=%.0f y=%.0f z=%.0f to=%.0f,%.0f,%.0f stand=%.0f\n",level.time,clientNum,
            goal?"fc":"camp",runnerCamp[clientNum].since?(runnerCamp[clientNum].goal?"fc":"camp"):"none",
            runnerCamp[clientNum].since?level.time-runnerCamp[clientNum].since:0,ps->origin[0],ps->origin[1],ps->origin[2],to[0],to[1],to[2],
            Distance(ps->origin,stand));
        runnerCamp[clientNum].goal=goal;runnerCamp[clientNum].since=level.time;
    }
    if(!goal && mate && Distance(ps->origin,stand)<600 && ent->health>=80 && ps->fd.forcePower>=75 &&
       (mate->health<RunnerCvar("bot_runnerCampSkHealth",40) ||
        (mate->client->ps.fd.forcePower<20 && !(mate->client->ps.fd.forcePowersActive&(1<<FP_SPEED))))) {
        Bot2_RequestSelfKill(mate->s.number,clientNum);
        if(level.time>=runnerCamp[clientNum].skNext) {
            runnerCamp[clientNum].skNext=level.time+2000;
            trap->Print("[RUNNER] SK_REQUEST level=%d client=%d carrier=%d carrier_health=%d carrier_force=%d health=%d force=%d stand=%.0f\n",
                level.time,clientNum,mate->s.number,mate->health,mate->client->ps.fd.forcePower,ent->health,ps->fd.forcePower,Distance(ps->origin,stand));
        }
    }
    if(work) {
        float range=RunnerCvar("bot_runnerCampItemRange",1500);
        if(ent->health<RunnerCvar("bot_runnerCampMedHealth",50) && (item=CampItem(stand,ps->origin,range,IT_HEALTH,-1))!=NULL)
            CampWorkLog(clientNum,1,"medpack",ent,item->r.currentOrigin,item->s.number);
        else if(!(ps->stats[STAT_WEAPONS]&(1<<WP_REPEATER)) && (item=CampItem(stand,ps->origin,range,IT_WEAPON,WP_REPEATER))!=NULL)
            CampWorkLog(clientNum,2,"repeater",ent,item->r.currentOrigin,item->s.number);
        if(item)VectorCopy(item->r.currentOrigin,to);
        else if(fc) {foe=fc;CampWorkLog(clientNum,3,"fight_fc",ent,to,fc->s.number);}
        else {
            for(i=0;i<level.maxclients;i++) {
                gentity_t *o=&g_entities[i];
                if(!o->inuse || !o->client || o->client->pers.connected!=CON_CONNECTED || o->health<=0 || o->client->sess.sessionTeam==team ||
                   o->client->sess.sessionTeam==TEAM_SPECTATOR || !Bot2_DefenderIs(i))continue;
                if(Distance(o->client->ps.origin,stand)>RunnerCvar("bot_runnerCampFightRange",900) || !RunnerCanSee(ent,o))continue;
                if(!foe || Distance(o->client->ps.origin,ps->origin)<Distance(foe->client->ps.origin,ps->origin))foe=o;
            }
            if(foe)CampWorkLog(clientNum,4,"fight_defender",ent,to,foe->s.number);
            else CampWorkLog(clientNum,0,"camp",ent,to,-1);
        }
    }
    bot2_states[clientNum].macroState=MACRO_CAMP_REGEN;bot2_states[clientNum].targetEntNum=item?item->s.number:-1;
    VectorCopy(to,bot2_states[clientNum].macroTargetOrigin);
    if(goal || item || Distance(ps->origin,to)>48)Bot2_ExecuteMovement(clientNum,cmd,bot2_states[clientNum].macroTargetOrigin);
    cmd->buttons&=~(BUTTON_ATTACK|BUTTON_ALT_ATTACK|BUTTON_FORCEPOWER);
    if(cmd->generic_cmd!=GENCMD_FORCE_SPEED)cmd->generic_cmd=0;
    RunnerAbsorbPolicy(clientNum,ent,cmd);
    RunnerProtectPolicy(clientNum,ent,cmd);
    CarrierMelee(clientNum,cmd);
    if(foe && RunnerCvar("bot_carrierFight",0)>0) {campFights[clientNum]=level.time;CarrierFight(clientNum,ent,cmd);}
    else if(foe && !item && Distance(ps->origin,to)<=48 && !(cmd->buttons&BUTTON_ATTACK))CampFire(clientNum,ent,foe,cmd);
    else if(work)campWork[clientNum].target=-1;
    return qtrue;
}

// The flag carrier looks after itself (2026-12-21: a runner stood on its stand for 20 s with 2 health and a
// rocket launcher it never fired; records/2026-12-21-carrier-survival.md).
//
// bot_carrierFight 1 (default 0): shoots the nearest enemy it sees within CARRIER_FIRE_RANGE with the best gun it has
// picked up (the pistol only while it evades). Only on the ground with no hop committed: a hop's view is its steering. The view turns only while the
// gun is about to be ready and the keys turn with it, so the run goes on; between shots the movement has its view back.
//
// bot_carrierEvade 1 (default 0): with the own flag away there is nothing to run to, so it keeps away from the enemies
// it knows of instead of standing on the stand: a spot on the stand's level, far from them and out of their sight, not
// through them, with room to every ledge; a new one when it gets there or is found. Low on health it takes a medpack,
// with only the pistol a gun, unless an enemy is nearer to it. With no enemy known it walks, and buys no Speed.
#define CARRIER_FIRE_RANGE 1500.0f
#define CARRIER_ROCKET_MIN 240.0f      // the rocket's own splash is 160
#define CARRIER_KNOWN_MS 5000          // an enemy seen this long ago is still avoided
#define CARRIER_HEAR 700.0f            // an enemy this near is known without being seen
#define CARRIER_TAKEN 600.0f           // an enemy this near its spot, and nearer to it than the carrier, spoils it
#define CARRIER_ROAM 1800.0f           // from the own stand
#define CARRIER_LEVEL_Z 200.0f         // above or below it
#define CARRIER_CLEAR 3                // cells (32 u) from any ledge
#define CARRIER_PICKS 6
#define CARRIER_PASS 450.0f
static struct {int target,acquired,viewTime,gunTime,fireLog,shots,fired,blockLog;} carrierFight[MAX_CLIENTS];
static struct {int active,have,pickTime,item,log;vec3_t spot;} carrierEvade[MAX_CLIENTS];
static int carrierSwitch[MAX_CLIENTS],carrierSelf[MAX_CLIENTS];
static int CarrierHasGun(const playerState_t *ps,int w) {
    return (ps->stats[STAT_WEAPONS]&(1<<w)) && ps->ammo[weaponData[w].ammoIndex]>=weaponData[w].energyPerShot;
}
static int CarrierGun(const playerState_t *ps,float dist) {
    if(dist>=CARRIER_ROCKET_MIN && CarrierHasGun(ps,WP_ROCKET_LAUNCHER))return WP_ROCKET_LAUNCHER;
    if(dist<500 && CarrierHasGun(ps,WP_FLECHETTE))return WP_FLECHETTE;
    if(CarrierHasGun(ps,WP_REPEATER))return WP_REPEATER;
    if(CarrierHasGun(ps,WP_BLASTER))return WP_BLASTER;
    if(CarrierHasGun(ps,WP_FLECHETTE))return WP_FLECHETTE;
    return WP_BRYAR_PISTOL;   // what everyone spawns with
}
// bot_carrierFight 2: also the splash modes (rocket, repeater alt, flechette alt), chosen by the defenders' own
// expected damage a second (Bot2_WeaponRate) and, as their gate does, only at a target on the floor when the shot
// lands. A defender takes a burst that reaches itself when the knock ends on floor (KnockSafe); the carrier takes none:
// the burst must stay CARRIER_SPLASH_MARGIN outside its radius of the carrier until it arrives, wherever the arc
// first hits something. Otherwise the primary of a gun it has.
#define CARRIER_SPLASH_MARGIN 64.0f
static int CarrierStocked(const playerState_t *ps,int w,int mode) {
    return (ps->stats[STAT_WEAPONS]&(1<<w)) && ps->ammo[weaponData[w].ammoIndex]>=(mode==BOT2_AIM_ALT?weaponData[w].altEnergyPerShot:weaponData[w].energyPerShot);
}
static int CarrierBurstSafe(gentity_t *ent,const vec3_t eye,int w,int mode,const bot2_aimTarget_t *t,const bot2_aimSolution_t *sol,const float *view) {
    static const vec3_t mins={-6,-6,-6},maxs={6,6,6};   // the ball is 3; the rest is the muzzle beside the eye
    const playerState_t *ps=&ent->client->ps;float keep=Bot2_AimSplashRadius(w,mode)+CARRIER_SPLASH_MARGIN,g=(sol->flags&BOT2_AIM_LOB)?g_gravity.value:0,time=max(sol->tof,.01f);
    vec3_t v,from,to,burst,me;trace_t tr;int i;
    // The path that reaches the point in the solved time, followed to the first thing it hits.
    for(i=0;i<3;i++)v[i]=(sol->point[i]-eye[i])/time;
    v[2]+=.5f*g*time;
    // At the trigger: along the view as it is, a few degrees off the solution. On a ramp that is enough to clip it
    // close by (12 of 34 health lost on Kejim 2026-12-21, one of 4 self hits in 4 worlds).
    if(view) {vec3_t fwd;float launch=VectorLength(v);AngleVectors(view,fwd,NULL,NULL);VectorScale(fwd,launch,v);}
    VectorCopy(eye,from);VectorCopy(sol->point,burst);
    for(i=1;i<=8;i++) {
        float s=time*i/8;
        VectorMA(eye,s,v,to);to[2]-=.5f*g*s*s;
        trap->Trace(&tr,from,mins,maxs,to,ent->s.number,MASK_SHOT,qfalse,0,0);
        if(tr.fraction<1) {VectorCopy(tr.endpos,burst);break;}
        VectorCopy(to,from);
    }
    if(Distance(burst,sol->point)>96 && Distance(burst,t->origin)>96)return 0;   // it hits something on the way
    if(Distance(t->origin,ps->origin)<keep)return 0;
    for(i=0;i<=4;i++) {
        VectorMA(ps->origin,time*i/4,ps->velocity,me);
        if(ps->groundEntityNum!=ENTITYNUM_NONE)me[2]=ps->origin[2];
        if(Distance(me,burst)<keep || Distance(me,sol->point)<keep)return 0;
    }
    return 1;
}
#define CARRIER_SWITCH_HOLD_MS 1500
// bot_carrierRocketRules 1 (default 0): the defenders' rocket rules (bot_aimRocketReach, bot_aimAirRocket) for a fighting carrier.
static int CarrierAirShot(const playerState_t *ps,int w,const bot2_aimTarget_t *t,const bot2_aimSolution_t *sol) {
    return w==WP_ROCKET_LAUNCHER && ps->weapon==w && RunnerCvar("bot_carrierRocketRules",0)>0 && Bot2_AirShot(t,w,sol);
}
static int CarrierChoose(int clientNum,gentity_t *ent,const vec3_t eye,const bot2_aimTarget_t *t,int *mode) {
    static const int splash[3][2]={{WP_ROCKET_LAUNCHER,BOT2_AIM_PRIMARY},{WP_REPEATER,BOT2_AIM_ALT},{WP_FLECHETTE,BOT2_AIM_ALT}};
    static const int bolts[3]={WP_REPEATER,WP_BLASTER,WP_FLECHETTE};
    const playerState_t *ps=&ent->client->ps;float dist=Distance(eye,t->origin),speed=sqrtf(t->velocity[0]*t->velocity[0]+t->velocity[1]*t->velocity[1]),best=0,late=0;
    int i,gun=WP_NONE,lateGun=WP_NONE,lateMode=0,bolt=WP_NONE,hold=level.time-carrierSwitch[clientNum]<CARRIER_SWITCH_HOLD_MS?ps->weapon:WP_NONE,inHand=0;
    for(i=0;i<3;i++) {
        int w=splash[i][0],m=splash[i][1];float score;bot2_aimSolution_t sol;
        if(!CarrierStocked(ps,w,m) || (w==WP_FLECHETTE && dist>RunnerCvar("bot_defenderFlechetteMax",250)))continue;
        if(!(Bot2_AimSolve(eye,w,m,t,&sol)&BOT2_AIM_OK) || (sol.flags&BOT2_AIM_RANGE) || !CarrierBurstSafe(ent,eye,w,m,t,&sol,NULL))continue;
        if(CarrierAirShot(ps,w,t,&sol)) {*mode=m;return w;}
        if(w==WP_ROCKET_LAUNCHER && RunnerCvar("bot_carrierRocketRules",0)>0 && !Bot2_RocketReach(ps->origin,t,&sol))continue;
        score=Bot2_WeaponRate(w,m,speed,&sol)+.01f;
        if(w==ps->weapon)score*=1.5f;
        if(w==hold) {score+=1000;inHand=1;}
        if(sol.flags&BOT2_AIM_SYNC) {if(score>best) {best=score;gun=w;*mode=m;}}
        else if(score>late) {late=score;lateGun=w;lateMode=m;}
    }
    for(i=0;i<3;i++)if(CarrierStocked(ps,bolts[i],BOT2_AIM_PRIMARY) && (bolt==WP_NONE || bolts[i]==ps->weapon || (bolts[i]==WP_FLECHETTE && dist<300 && bolt!=ps->weapon)))bolt=bolts[i];
    if(gun!=WP_NONE && (gun==hold || !(bolt==hold && bolt!=WP_NONE)))return gun;
    if(bolt!=WP_NONE && !(inHand && lateGun==hold && bolt!=hold)) {*mode=BOT2_AIM_PRIMARY;return bolt;}
    if(lateGun!=WP_NONE) {*mode=lateMode;return lateGun;}   // nothing but the rocket: at a target in the air too
    *mode=BOT2_AIM_PRIMARY;return WP_BRYAR_PISTOL;
}
// The keys turn with the view, so the walk keeps its world direction.
// bot_carrierEdgeFirst R (default 0): within R units of a jump or drop of its route the carrier neither aims nor turns to block. Both put
// the search for that jump off, and at its takeoff the walk has stopped: it stood there while it aimed, up to 2 s (Kejim
// 2026-12-24; records/2026-12-24-edge-hesitation.md). When the search finds nothing, it aims until the next.
static int CarrierEdgeFirst(int clientNum) {
    float reach=RunnerCvar("bot_carrierEdgeFirst",0);
    return reach>0 && Move_EdgeWaits(clientNum,reach);
}
static void CarrierLook(const playerState_t *ps,usercmd_t *cmd,const vec3_t view) {
    int yaw=ANGLE2SHORT(view[YAW])-ps->delta_angles[YAW];
    if(cmd->forwardmove || cmd->rightmove) {
        float d=SHORT2ANGLE((short)(yaw-cmd->angles[YAW]))*(float)M_PI/180,s=sinf(d),c=cosf(d),f=cmd->forwardmove,r=cmd->rightmove;
        float nf=f*c-r*s,nr=f*s+r*c,was=max(fabsf(f),fabsf(r)),now=max(fabsf(nf),fabsf(nr)),k=now>0?was/now:0;
        cmd->forwardmove=(signed char)floorf(Com_Clamp(-127,127,nf*k)+.5f);cmd->rightmove=(signed char)floorf(Com_Clamp(-127,127,nr*k)+.5f);
    }
    cmd->angles[YAW]=yaw;cmd->angles[PITCH]=ANGLE2SHORT(view[PITCH])-ps->delta_angles[PITCH];cmd->angles[ROLL]=0;
}
// bot_carrierSaberBack 1 (default 0): a carrier hit by shots a saber blocks, and not shooting its own gun, takes the saber out. It
// comes out at once when no gun is left to shoot (it kept the empty one in hand), and for CARRIER_BLOCK_MS after a hit by a
// shot a saber blocks, unless its own gun fired in the last CARRIER_SHOOTING_MS. A saber blocks what comes from the front half:
// on a walk the view turns toward the enemy, at most CARRIER_BLOCK_TURN from the way it runs, so it runs as fast.
#define CARRIER_BLOCK_MS 1500
#define CARRIER_SHOOTING_MS 1000
#define CARRIER_BLOCK_TURN 80.0f
static int CarrierBlockable(int mod) {
    return mod==MOD_FLECHETTE || mod==MOD_REPEATER || mod==MOD_BLASTER || mod==MOD_BRYAR_PISTOL || mod==MOD_BRYAR_PISTOL_ALT || mod==MOD_BOWCASTER;
}
static int CarrierShot(int clientNum) {
    const runnerDamage_t *d=&runnerDamage[clientNum];
    return d->lastDamageTime && level.time-d->lastDamageTime<CARRIER_BLOCK_MS && CarrierBlockable(d->lastDamageMod);
}
static int CarrierSaberBack(int clientNum,const playerState_t *ps) {
    return RunnerCvar("bot_carrierSaberBack",0)>0 && (ps->stats[STAT_WEAPONS]&(1<<WP_SABER)) && CarrierShot(clientNum) &&
        level.time-carrierFight[clientNum].fired>CARRIER_SHOOTING_MS;
}
static void CarrierBlock(int clientNum,gentity_t *ent,const gentity_t *foe,usercmd_t *cmd) {
    playerState_t *ps=&ent->client->ps;vec3_t eye,to,want,view;bot2_aimHuman_t h;
    cmd->weapon=WP_SABER;
    if(ps->weapon!=WP_SABER && level.time>=carrierFight[clientNum].blockLog) {
        carrierFight[clientNum].blockLog=level.time+1000;
        trap->Print("[RUNNER] CARRIER_SABER level=%d client=%d from=%d shot=%d mod=%d health=%d\n",level.time,clientNum,ps->weapon,CarrierShot(clientNum),
            runnerDamage[clientNum].lastDamageMod,ent->health);
    }
    if(!foe || !CarrierShot(clientNum) || (cmd->buttons&BUTTON_ATTACK) || Move_SequenceActive(clientNum) || !Move_GroundedThisFrame(clientNum) || cmd->upmove>0 || CarrierEdgeFirst(clientNum))return;
    VectorCopy(ps->origin,eye);eye[2]+=ps->viewheight;
    VectorSubtract(foe->client->ps.origin,eye,to);vectoangles(to,want);want[PITCH]=AngleNormalize180(want[PITCH]);want[ROLL]=0;
    if(cmd->forwardmove || cmd->rightmove) {
        float wish=SHORT2ANGLE((short)(cmd->angles[YAW]+ps->delta_angles[YAW]))-atan2f(cmd->rightmove,cmd->forwardmove)*180/(float)M_PI;
        want[YAW]=AngleNormalize180(wish+Com_Clamp(-CARRIER_BLOCK_TURN,CARRIER_BLOCK_TURN,AngleNormalize180(want[YAW]-wish)));
    }
    memset(&h,0,sizeof(h));h.lagMs=120;h.turnRate=RunnerCvar("bot_aimTurnRate",500);
    if(level.time-carrierFight[clientNum].viewTime>100)Bot2_AimHumanReset(clientNum,ps->viewangles);
    carrierFight[clientNum].viewTime=level.time;
    Bot2_AimHumanStep(clientNum,want,&h,view);
    CarrierLook(ps,cmd,view);
    Move_HoldSearch(clientNum);
}
static void CarrierFight(int clientNum,gentity_t *ent,usercmd_t *cmd) {
    int airShot;playerState_t *ps=&ent->client->ps;gentity_t *foe=NULL;bot2_aimTarget_t t;bot2_aimSolution_t sol;bot2_aimHuman_t h;trace_t tr;
    vec3_t eye,across,view;float best=CARRIER_FIRE_RANGE,along,angular,left,d,k;int i,gun,mode=BOT2_AIM_PRIMARY,level2=RunnerCvar("bot_carrierFight",0)>=2;
    if(RunnerCvar("bot_carrierFight",0)<=0)return;
    if(runnerDamage[clientNum].lastDamageAttacker==clientNum && runnerDamage[clientNum].lastDamageTime>carrierSelf[clientNum]) {
        carrierSelf[clientNum]=runnerDamage[clientNum].lastDamageTime;
        trap->Print("[RUNNER] CARRIER_SELFHIT level=%d client=%d mod=%d health=%d\n",level.time,clientNum,runnerDamage[clientNum].lastDamageMod,ent->health);
    }
    if(cmd->buttons&BUTTON_ATTACK) {ShotWhy(clientNum,"saber");return;}   // the pressed carrier's saber swing
    for(i=0;i<level.maxclients;i++) {
        gentity_t *o=&g_entities[i];const runnerThreat_t *seen=&runnerThreat[clientNum][i];
        if(i==clientNum || !o->inuse || !o->client || o->health<=0 || o->client->sess.sessionTeam==ent->client->sess.sessionTeam)continue;
        if(!seen->alive || seen->lastSeenTime!=level.time)continue;   // in sight this frame (RunnerUpdateThreats)
        d=Distance(ps->origin,o->client->ps.origin);
        if(i==carrierFight[clientNum].target)d*=.7f;
        if(d<best) {best=d;foe=o;}
    }
    if(!foe) {
        // Out of sight for a while: the saber again, which blocks.
        if(CarrierSaberBack(clientNum,ps))CarrierBlock(clientNum,ent,NULL,cmd);
        else if(ps->weapon!=WP_SABER && level.time-carrierFight[clientNum].gunTime>2000 && (ps->stats[STAT_WEAPONS]&(1<<WP_SABER)))cmd->weapon=WP_SABER;
        else cmd->weapon=ps->weapon;
        carrierFight[clientNum].target=-1;ShotWhy(clientNum,"unseen");return;
    }
    VectorCopy(ps->origin,eye);eye[2]+=ps->viewheight;
    VectorCopy(foe->client->ps.origin,t.origin);VectorCopy(foe->client->ps.velocity,t.velocity);
    VectorCopy(foe->r.mins,t.mins);VectorCopy(foe->r.maxs,t.maxs);
    t.grounded=foe->client->ps.groundEntityNum!=ENTITYNUM_NONE;t.skip=foe->s.number;
    gun=level2?CarrierChoose(clientNum,ent,eye,&t,&mode):CarrierGun(ps,Distance(ps->origin,foe->client->ps.origin));
    // The pistol is not worth the turn on a run home, nor the saber's blocking.
    if(gun==WP_BRYAR_PISTOL && ((!carrierEvade[clientNum].active && campFights[clientNum]!=level.time) || !CarrierHasGun(ps,gun))) {
        if(RunnerCvar("bot_carrierSaberBack",0)>0 && (ps->stats[STAT_WEAPONS]&(1<<WP_SABER)))CarrierBlock(clientNum,ent,foe,cmd);
        ShotWhy(clientNum,"no_gun");return;
    }
    if(CarrierSaberBack(clientNum,ps)) {CarrierBlock(clientNum,ent,foe,cmd);ShotWhy(clientNum,"block");return;}
    if(ps->weapon!=gun && ps->weaponstate!=WEAPON_DROPPING && ps->weaponstate!=WEAPON_RAISING)carrierSwitch[clientNum]=level.time;
    cmd->weapon=gun;carrierFight[clientNum].gunTime=level.time;
    if(carrierFight[clientNum].target!=foe->s.number) {carrierFight[clientNum].target=foe->s.number;carrierFight[clientNum].acquired=level.time;}
    if(level.time-carrierFight[clientNum].acquired<RunnerCvar("bot_carrierEngageMs",300) || ps->weapon!=gun || ps->weaponTime>250) {
        ShotWhy(clientNum,ps->weapon!=gun?"weapon":ps->weaponTime>250?"refire":"engage");return;
    }
    if(Move_SequenceActive(clientNum) || !Move_GroundedThisFrame(clientNum) || cmd->upmove>0 || CarrierEdgeFirst(clientNum)) {ShotWhy(clientNum,"moving");return;}
    if(!(Bot2_AimSolve(eye,gun,mode,&t,&sol)&BOT2_AIM_OK)) {ShotWhy(clientNum,"no_solution");return;}
    airShot=CarrierAirShot(ps,gun,&t,&sol);
    if(!airShot) {
        bot2_aimTarget_t guess;bot2_aimSolution_t off;   // bot_aimMisjudge, as a defender's
        if(Bot2_AimMisjudge(clientNum,eye,gun,mode,&t,&guess) &&
           (Bot2_AimSolve(eye,gun,mode,&guess,&off)&BOT2_AIM_OK) && !(off.flags&BOT2_AIM_RANGE)) {t=guess;sol=off;}
    }
    ShotWhy(clientNum,"blocked");
    // An arc is not a straight line to its point: CarrierBurstSafe followed it.
    if(sol.flags&BOT2_AIM_LOB)VectorCopy(sol.point,tr.endpos);
    else trap->Trace(&tr,eye,NULL,NULL,sol.point,clientNum,MASK_SHOT,qfalse,0,0);
    if(!(sol.flags&BOT2_AIM_LOB) && tr.fraction<1 && tr.entityNum!=foe->s.number && Distance(tr.endpos,sol.point)>64) {
        // The floor under it is hidden: at the body.
        if(!(Bot2_AimSolveDirect(eye,gun,BOT2_AIM_PRIMARY,&t,&sol)&BOT2_AIM_OK))return;
        trap->Trace(&tr,eye,NULL,NULL,sol.point,clientNum,MASK_SHOT,qfalse,0,0);
        if(tr.fraction<1 && tr.entityNum!=foe->s.number && Distance(tr.endpos,sol.point)>64)return;
    }
    ShotWhy(clientNum,"self");
    if(gun==WP_ROCKET_LAUNCHER && Distance(tr.endpos,ps->origin)<CARRIER_ROCKET_MIN*.75f)return;
    // The solution fired is the one checked, the body instead of a hidden floor included.
    if(level2 && Bot2_AimSplashRadius(gun,mode)>0 && !CarrierBurstSafe(ent,eye,gun,mode,&t,&sol,NULL))return;
    VectorSubtract(t.origin,eye,across);k=VectorNormalize(across);along=DotProduct(t.velocity,across);
    VectorMA(t.velocity,-along,across,across);angular=VectorLength(across)/max(k,1)*180/M_PI;
    h.lagMs=RunnerCvar("bot_carrierAimLagMs",120);h.turnRate=RunnerCvar("bot_aimTurnRate",500);
    h.errorDeg=Bot2_AimHumanError(gun,mode,angular,RunnerCvar("bot_aimErrorScale",1));h.errorMs=RunnerCvar("bot_aimErrorMs",200);
    if(airShot)h.lagMs=h.turnRate=h.errorDeg=h.errorMs=0;   // as a defender's: the jump itself is hard enough to forecast
    if(level.time-carrierFight[clientNum].viewTime>100)Bot2_AimHumanReset(clientNum,ps->viewangles);
    carrierFight[clientNum].viewTime=level.time;
    Bot2_AimLow(clientNum,eye,gun,mode,&sol);
    left=Bot2_AimHumanStep(clientNum,sol.angles,&h,view);
    CarrierLook(ps,cmd,view);
    Move_HoldSearch(clientNum);
    ShotWhy(clientNum,ps->weaponTime>0 || ps->weaponstate!=WEAPON_READY?"refire":"align");
    if(left>(mode==BOT2_AIM_ALT?3:5) || ps->weaponTime>0 || ps->weaponstate!=WEAPON_READY)return;
    if(level2 && Bot2_AimSplashRadius(gun,mode)>0 && !CarrierBurstSafe(ent,eye,gun,mode,&t,&sol,view)) {ShotWhy(clientNum,"self");return;}
    if(Bot2_TeamHold(ent,foe,eye,gun,mode,&sol,view)) {ShotWhy(clientNum,"mate");return;}
    ShotWhy(clientNum,"fired");
    cmd->buttons|=mode==BOT2_AIM_ALT?BUTTON_ALT_ATTACK:BUTTON_ATTACK;carrierFight[clientNum].shots++;carrierFight[clientNum].fired=level.time;
    if(level.time>=carrierFight[clientNum].fireLog) {
        carrierFight[clientNum].fireLog=level.time+500;
        trap->Print("[RUNNER] CARRIER_FIRE level=%d client=%d target=%d weapon=%d mode=%d dist=%.0f shots=%d health=%d\n",level.time,clientNum,
            foe->s.number,gun,mode,Distance(ps->origin,foe->client->ps.origin),carrierFight[clientNum].shots,ent->health);
    }
}

// The enemies the carrier knows of: where, and how many. *nearest the distance to the nearest in sight.
static int CarrierKnown(int clientNum,gentity_t *ent,vec3_t *at,float *nearest) {
    int i,n=0;*nearest=1e9f;
    for(i=0;i<level.maxclients;i++) {
        const gentity_t *o=&g_entities[i];const runnerThreat_t *t=&runnerThreat[clientNum][i];float d;
        if(i==clientNum || !o->inuse || !o->client || o->health<=0 || o->client->sess.sessionTeam==ent->client->sess.sessionTeam ||
           o->client->sess.sessionTeam==TEAM_SPECTATOR)continue;
        d=Distance(ent->client->ps.origin,o->client->ps.origin);
        if(d<=CARRIER_HEAR)VectorCopy(o->client->ps.origin,at[n]);
        else if(t->alive && t->lastSeenTime && level.time-t->lastSeenTime<=CARRIER_KNOWN_MS)VectorCopy(t->lastSeenOrigin,at[n]);
        else continue;
        if(d<=CARRIER_HEAR || t->lastSeenTime==level.time)*nearest=min(*nearest,d);
        n++;
    }
    return n;
}
static qboolean CarrierSpot(gentity_t *ent,const vec3_t stand,vec3_t *foes,int foeCount,vec3_t out) {
    static int cells[GRAPH_MAX_PATH],edges[GRAPH_MAX_PATH];
    int pick[CARRIER_PICKS],count=0,i,j,k,n=Graph_CellCount(),from=Graph_Nearest(ent->client->ps.origin,96,96),cost;float score[CARRIER_PICKS];
    const float *me=ent->client->ps.origin;vec3_t lo,hi;int mined=Bot2_TeamMineBox(ent->s.number,lo,hi);
    // bot_carrierMeetBase W (default 0; 2026-12-29: a carrier running circles wants 50 Force, and it is its job to come back for
    // it): low on Force, a spot loses W for every unit from the base defender who can energize it.
    float toBase=ent->client->ps.fd.forcePower<50?RunnerCvar("bot_carrierMeetBase",0):0;vec3_t helper;
    if(toBase>0 && !Bot2_EnergizerAt(ent->s.number,helper))toBase=0;
    if(from<0)return qfalse;
    for(i=Q_irand(0,6);i<n;i+=7) {
        const graphCell_t *c=Graph_Cell(i);vec3_t p;float d,v=0,near=1500;
        if(c->flags || c->mover || fabsf(c->z-stand[2])>CARRIER_LEVEL_Z)continue;
        VectorSet(p,c->ix*(float)GRAPH_GRID,c->iy*(float)GRAPH_GRID,c->z);
        d=Distance(p,me);
        if(d<400 || d>1500 || Distance(p,stand)>CARRIER_ROAM || Graph_CellClearance(i)<CARRIER_CLEAR)continue;
        if(mined && p[0]>=lo[0] && p[0]<=hi[0] && p[1]>=lo[1] && p[1]<=hi[1] && fabsf(p[2]-lo[2])<256)continue;   // friendly fire: its team's mines
        for(j=0;j<foeCount;j++) {
            vec3_t toFoe,toSpot;float foe;
            near=min(near,Distance(p,foes[j]));
            VectorSubtract(foes[j],me,toFoe);VectorSubtract(p,me,toSpot);foe=VectorNormalize(toFoe);VectorNormalize(toSpot);
            if(foe<1200 && DotProduct(toFoe,toSpot)>.5f)v-=900;   // the way there leads at it
        }
        v+=near-.3f*Distance(p,stand)-.2f*d+Q_flrand(0,200);
        if(toBase>0)v-=toBase*Distance(p,helper);
        for(j=count<CARRIER_PICKS?count:CARRIER_PICKS-1;j>=0 && (j>=count || v>score[j]);j--)
            if(j+1<CARRIER_PICKS && j<count) {score[j+1]=score[j];pick[j+1]=pick[j];}
        if(++j<CARRIER_PICKS) {score[j]=v;pick[j]=i;if(count<CARRIER_PICKS)count++;}
    }
    for(i=0;i<count;i++) {
        const graphCell_t *c=Graph_Cell(pick[i]);vec3_t eye;trace_t tr;
        VectorSet(eye,c->ix*(float)GRAPH_GRID,c->iy*(float)GRAPH_GRID,c->z+24);
        if(Bot2_TeamMineNear(ent,eye)<BOT2_MINE_BLAST)score[i]-=g_friendlyFire.integer?3000:600;   // the enemy who sets it off throws the carrier about, with friendly fire hurts it
        for(j=0;j<foeCount;j++) {trap->Trace(&tr,foes[j],NULL,NULL,eye,ENTITYNUM_NONE,MASK_SOLID,qfalse,0,0);if(tr.fraction<1)score[i]+=400;}
    }
    // The route there counts as much as the spot: one that comes nearer an enemy than CARRIER_PASS is the last resort.
    for(i=0,k=-1;i<count;i++) {
        int steps=Graph_Path(from,pick[i],cells,edges,GRAPH_MAX_PATH,&cost),q;float pass=1e9f;
        if(steps<=0 || cost>=10000)continue;
        for(q=0;q<steps;q++) {
            const graphCell_t *c=Graph_Cell(cells[q]);vec3_t p;
            VectorSet(p,c->ix*(float)GRAPH_GRID,c->iy*(float)GRAPH_GRID,c->z);
            for(j=0;j<foeCount;j++)if(Distance(p,foes[j])<Distance(me,foes[j])-32)pass=min(pass,Distance(p,foes[j]));
        }
        if(pass<CARRIER_PASS)score[i]-=2000-pass;
        if(k<0 || score[i]>score[k])k=i;
    }
    if(k<0)return qfalse;
    {const graphCell_t *c=Graph_Cell(pick[k]);VectorSet(out,c->ix*(float)GRAPH_GRID,c->iy*(float)GRAPH_GRID,c->z);}
    return qtrue;
}
static gentity_t *CarrierItem(gentity_t *ent,const vec3_t stand,vec3_t *foes,int foeCount,int *want) {
    static const int guns[3]={WP_ROCKET_LAUNCHER,WP_REPEATER,WP_FLECHETTE};
    gentity_t *item=NULL;int i,j;float d;
    if(ent->health<RunnerCvar("bot_carrierMedHealth",70)) {item=CampItem(stand,ent->client->ps.origin,CARRIER_ROAM,IT_HEALTH,-1);*want=1;}
    if((!item || fabsf(item->r.currentOrigin[2]-stand[2])>CARRIER_LEVEL_Z) && CarrierGun(&ent->client->ps,400)==WP_BRYAR_PISTOL) {
        item=NULL;*want=2;
        for(i=0;i<3 && !item;i++) {
            // A gun it already has cannot be taken again (BG_CanItemBeGrabbed): it wants the ammunition for that one.
            // It stood 20 s on the repeater with an empty repeater in hand.
            if(ent->client->ps.stats[STAT_WEAPONS]&(1<<guns[i]))
                item=CampItem(stand,ent->client->ps.origin,CARRIER_ROAM,IT_AMMO,weaponData[guns[i]].ammoIndex);
            else item=CampItem(stand,ent->client->ps.origin,CARRIER_ROAM,IT_WEAPON,guns[i]);
            if(item && fabsf(item->r.currentOrigin[2]-stand[2])>CARRIER_LEVEL_Z)item=NULL;
        }
    }
    if(!item || fabsf(item->r.currentOrigin[2]-stand[2])>CARRIER_LEVEL_Z ||
       !BG_CanItemBeGrabbed(level.gametype,&item->s,&ent->client->ps))return NULL;
    // The one it is already going for is given up only when an enemy is clearly nearer to it.
    d=Distance(item->r.currentOrigin,ent->client->ps.origin);
    if(carrierEvade[ent->s.number].item==item->s.number)d*=.6f;
    for(j=0;j<foeCount;j++)if(Distance(item->r.currentOrigin,foes[j])<max(300,d))return NULL;
    return item;
}
// bot_itemErrands for the flag carrier: the movement arrives at a cell, not at the item. A carrier wanting a dropped golan stood 9 s with its
// route done and the gun 54 u away, neither touching it nor moving on. The last steps are walked straight, and an item still not
// taken after CARRIER_TOUCH_MS beside it is left alone for CARRIER_LEAVE_MS.
#define CARRIER_TOUCH_NEAR 100.0f
#define CARRIER_TOUCH_MS 2000
#define CARRIER_LEAVE_MS 10000
static struct {int left,leftUntil;} carrierTouch[MAX_CLIENTS];
static int CarrierLeaves(int clientNum,const gentity_t *ent,const gentity_t *item) {
    if(!Bot2_ItemErrands())return 0;
    if(carrierTouch[clientNum].leftUntil>level.time+CARRIER_LEAVE_MS)carrierTouch[clientNum].leftUntil=0;   // another map
    if(carrierTouch[clientNum].left==item->s.number && level.time<carrierTouch[clientNum].leftUntil)return 1;
    if(Distance(ent->client->ps.origin,item->r.currentOrigin)>=CARRIER_TOUCH_NEAR)return 0;
    if(Bot2_BesideItem(clientNum,item->s.number,1,500)<CARRIER_TOUCH_MS)return 0;
    carrierTouch[clientNum].left=item->s.number;carrierTouch[clientNum].leftUntil=level.time+CARRIER_LEAVE_MS;
    trap->Print("[RUNNER] CARRIER_LEAVES level=%d client=%d item=%d distance=%.0f\n",level.time,clientNum,item->s.number,Distance(ent->client->ps.origin,item->r.currentOrigin));
    return 1;
}
static int CarrierTouch(int clientNum,gentity_t *ent,const gentity_t *item,usercmd_t *cmd) {
    playerState_t *ps=&ent->client->ps;vec3_t mins,to,dir,angles;trace_t tr;
    if(!Bot2_ItemErrands() || ps->groundEntityNum==ENTITYNUM_NONE || Move_SequenceActive(clientNum) ||
       Distance(ps->origin,item->r.currentOrigin)>=CARRIER_TOUCH_NEAR || Move_GuestReachAhead(clientNum,item->r.currentOrigin))return 0;
    VectorCopy(ent->r.mins,mins);mins[2]+=STEPSIZE;
    VectorCopy(item->r.currentOrigin,to);to[2]=ps->origin[2];
    trap->Trace(&tr,ps->origin,mins,ent->r.maxs,to,clientNum,MASK_PLAYERSOLID,qfalse,0,0);
    if(tr.startsolid || tr.allsolid || tr.fraction<1)return 0;
    VectorSubtract(to,ps->origin,dir);vectoangles(dir,angles);
    cmd->angles[YAW]=ANGLE2SHORT(angles[YAW])-ps->delta_angles[YAW];cmd->angles[PITCH]=ANGLE2SHORT(0)-ps->delta_angles[PITCH];
    cmd->forwardmove=127;cmd->rightmove=cmd->upmove=0;
    return 1;
}
// Friendly fire: its own team's mines round the stand it is to capture at (bot2_defender.c, "capturing through the team's own mines").
// It waits outside them, at most CAPTURE_WAIT_MS, for an enemy to run into them or for them to be shot, by the base or by itself. With
// an enemy on it, or the health for them, it runs in: the base takes the flag from there if it dies.
#define CAPTURE_WAIT_MS 4000
#define CAPTURE_WAIT_LOW_MS 9000     // with the mines the death of it and no base free to take the flag
// What one, two and three mines take from a carrier that runs in (125 to 171 seen for three), and the share left of it with Protect up (.33
// over 153 hits) and the Force to hold it.
static const int captureCost[4]={0,65,125,170};
#define CAPTURE_PROTECT .4f
#define CAPTURE_FORCE 40
#define CAPTURE_PRESSED 700.0f
static struct {int since,last,said,in;} captureWait[MAX_CLIENTS];
static int CaptureWait(int clientNum,gentity_t *ent) {
    gentity_t *carrier;vec3_t stand,foes[MAX_CLIENTS];float nearest;int lure,known,mines,cost,why=0;const playerState_t *ps=&ent->client->ps;
    if(!(mines=Bot2_CaptureMined(ent,1000,&carrier,stand)) || carrier!=ent)return 0;
    cost=captureCost[min(mines,3)];
    if((ps->fd.forcePowersKnown&(1<<FP_PROTECT)) && ps->fd.forcePower>=CAPTURE_FORCE)cost=(int)(cost*CAPTURE_PROTECT);
    if(level.time-captureWait[clientNum].last>3000 || level.time<captureWait[clientNum].last)captureWait[clientNum].since=level.time;
    captureWait[clientNum].last=level.time;
    lure=Bot2_MinesLure(ent,ent,stand);
    known=CarrierKnown(clientNum,ent,foes,&nearest);
    {
        int health=ent->health+ps->stats[STAT_ARMOR],dies=health<=cost && !Bot2_CaptureBaseFree(ent,stand);
        if(level.time<captureWait[clientNum].in && level.time>captureWait[clientNum].in-1500)why=captureWait[clientNum].said%8-1;   // going in: seen through
        else if(level.time-captureWait[clientNum].since>(dies?CAPTURE_WAIT_LOW_MS:CAPTURE_WAIT_MS))why=1;
        else if(!lure && health>cost+20)why=2;
        else if(!lure && known && nearest<CAPTURE_PRESSED && !dies)why=3;
        if(why && level.time>=captureWait[clientNum].in)captureWait[clientNum].in=level.time+1500;
    }
    if(captureWait[clientNum].said!=why+1+lure*8) {
        captureWait[clientNum].said=why+1+lure*8;
        trap->Print("[MINES] CARRIER level=%d client=%d %s lure=%d health=%d armor=%d mines=%d cost=%d nearest=%.0f to_stand=%.0f\n",level.time,clientNum,
            why==1?"in_waited":why==2?"in_health":why==3?"in_pressed":"wait",lure,ent->health,ps->stats[STAT_ARMOR],mines,cost,nearest<1e8f?nearest:-1,Distance(ps->origin,stand));
    }
    return !why;
}
static void CaptureShoot(int clientNum,gentity_t *ent,usercmd_t *cmd) {
    gentity_t *carrier;vec3_t stand,view;int w,m,fire;
    if((cmd->buttons&(BUTTON_ATTACK|BUTTON_ALT_ATTACK)) || carrierFight[clientNum].target>=0 || Move_SequenceActive(clientNum) || !Move_GroundedThisFrame(clientNum) || cmd->upmove>0 ||
       !Bot2_CaptureMined(ent,1000,&carrier,stand) || carrier!=ent || Bot2_CaptureRaced(ent,ent,stand) || !Bot2_ShootMines(ent,view,&w,&m,&fire))return;
    cmd->forwardmove=cmd->rightmove=0;   // it stands for the shot
    cmd->weapon=w;CarrierLook(&ent->client->ps,cmd,view);Move_HoldSearch(clientNum);carrierFight[clientNum].gunTime=level.time;
    if(fire)cmd->buttons|=m==BOT2_AIM_ALT?BUTTON_ALT_ATTACK:BUTTON_ATTACK;
}
static int InBox(const float *p,const float *lo,const float *hi) {
    return p[0]>=lo[0] && p[0]<=hi[0] && p[1]>=lo[1] && p[1]<=hi[1] && p[2]>=lo[2] && p[2]<=hi[2];
}
static qboolean CarrierEvade(int clientNum,gentity_t *ent,gentity_t *home,usercmd_t *cmd) {
    vec3_t lo,hi;
    playerState_t *ps=&ent->client->ps;vec3_t foes[MAX_CLIENTS],stand,to;float nearest;int i,count,want=0,renew;gentity_t *item;
    if(RunnerCvar("bot_carrierEvade",0)<=0 || !home || Graph_CellCount()<=0)return qfalse;
    VectorCopy(VectorLength(home->s.origin)>0?home->s.origin:home->r.currentOrigin,stand);
    // Still on the way home: run on. It starts here once near the stand's level and reach.
    if(!carrierEvade[clientNum].active && (Distance(ps->origin,stand)>1000 || fabsf(ps->origin[2]-stand[2])>CARRIER_LEVEL_Z))return qfalse;
    count=CarrierKnown(clientNum,ent,foes,&nearest);
    item=CarrierItem(ent,stand,foes,count,&want);
    if(item && CarrierLeaves(clientNum,ent,item))item=NULL;
    if(!carrierEvade[clientNum].active)
        trap->Print("[RUNNER] CARRIER_EVADE level=%d client=%d start known=%d health=%d\n",level.time,clientNum,count,ent->health);
    renew=!carrierEvade[clientNum].active || !carrierEvade[clientNum].have || Distance(ps->origin,carrierEvade[clientNum].spot)<80 ||
        level.time-carrierEvade[clientNum].pickTime>8000;
    // Otherwise it keeps its spot: chosen again every second under an enemy's eyes, it went back and forth between two.
    for(i=0;i<count && !renew && level.time-carrierEvade[clientNum].pickTime>800;i++) {
        float d=Distance(foes[i],carrierEvade[clientNum].spot);
        renew=d<CARRIER_TAKEN && d<Distance(ps->origin,carrierEvade[clientNum].spot);
    }
    // Its team's mines went down round the spot since (2026-12-28: a carrier died there): another one at once.
    if(Bot2_TeamMineBox(clientNum,lo,hi)) {
        const float *s=carrierEvade[clientNum].spot;
        if(item && InBox(item->r.currentOrigin,lo,hi))item=NULL;
        if(!renew && InBox(s,lo,hi)) {
            renew=1;
            if(level.time-carrierEvade[clientNum].pickTime>=250)trap->Print("[RUNNER] CARRIER_MINED level=%d client=%d spot=%.0f,%.0f,%.0f distance=%.0f\n",level.time,clientNum,s[0],s[1],s[2],Distance(s,ps->origin));
        }
    }
    // Not mid-hop: an objective change waits for the landing anyway.
    if(renew && !item && !Move_SequenceActive(clientNum) && level.time-carrierEvade[clientNum].pickTime>=250) {
        carrierEvade[clientNum].have=CarrierSpot(ent,stand,foes,count,carrierEvade[clientNum].spot);carrierEvade[clientNum].pickTime=level.time;
        trap->Print("[RUNNER] CARRIER_SPOT level=%d client=%d have=%d known=%d nearest=%.0f x=%.0f y=%.0f z=%.0f to=%.0f,%.0f,%.0f\n",level.time,clientNum,
            carrierEvade[clientNum].have,count,nearest<1e8f?nearest:-1,ps->origin[0],ps->origin[1],ps->origin[2],
            carrierEvade[clientNum].spot[0],carrierEvade[clientNum].spot[1],carrierEvade[clientNum].spot[2]);
    }
    carrierEvade[clientNum].active=1;
    if(item && carrierEvade[clientNum].item!=item->s.number)
        trap->Print("[RUNNER] CARRIER_ITEM level=%d client=%d want=%s item=%d health=%d\n",level.time,clientNum,want==1?"medpack":"gun",item->s.number,ent->health);
    carrierEvade[clientNum].item=item?item->s.number:-1;
    if(!item && !carrierEvade[clientNum].have)return qfalse;
    VectorCopy(item?item->r.currentOrigin:carrierEvade[clientNum].spot,to);
    bot2_states[clientNum].targetEntNum=item?item->s.number:-1;
    VectorCopy(to,bot2_states[clientNum].macroTargetOrigin);
    if(!count)Move_HoldSearch(clientNum);
    if(!item || !CarrierTouch(clientNum,ent,item,cmd))Bot2_ExecuteMovement(clientNum,cmd,bot2_states[clientNum].macroTargetOrigin);
    cmd->buttons&=~(BUTTON_ATTACK|BUTTON_ALT_ATTACK|BUTTON_FORCEPOWER);
    if(cmd->generic_cmd!=GENCMD_FORCE_SPEED || !count)cmd->generic_cmd=0;
    RunnerAbsorbPolicy(clientNum,ent,cmd);
    RunnerProtectPolicy(clientNum,ent,cmd);
    CarrierMelee(clientNum,cmd);
    CarrierFight(clientNum,ent,cmd);
    CaptureShoot(clientNum,ent,cmd);
    return qtrue;
}

// bot_carrierExitVary (default 0 off): a runner that has just taken the enemy flag first heads for a via cell chosen at
// random among the ways out (Graph_ExitVia: 500-1,000 u from where it took the flag, a route at most
// bot_carrierExitSlack (default 0.35) dearer than the direct one, one candidate per eighth of the compass), then home.
// The planner's cheapest route is the same on every carry, so nearly every carry left the base by the same door.
// The via is dropped when reached (within
// 96 u), after bot_carrierExitMs (default 6,000), or when the bot no longer carries.
// bot_carrierExitClean U (default 0; 150 used): no way out whose route home comes back that much nearer to the stand. 28% of
// the carriers that reached theirs turned round there and went back in: a ledge with no jump on from it (Kejim
// 2026-12-23: a runner stayed a long time in the enemy base).
// bot_carrierExitOn 1 (default 0): the via is also dropped once the way home from here goes through it anyway, within
// CARRIER_ON_NEAR of it. The hops are planned to the goal, and one that flies past the via was no hop to it: a carrier walked the
// whole ramp out of Kejim's red base with Speed on (2026-12-24); past the mines it can jump.
#define CARRIER_ON_NEAR 640.0f
static struct {int carrying,cell,until,since,onNext;vec3_t point;} carrierExit[MAX_CLIENTS];
static int CarrierOnWay(int clientNum,const playerState_t *ps,const gentity_t *home) {
    static int cells[GRAPH_MAX_PATH],edges[GRAPH_MAX_PATH];const float *v=carrierExit[clientNum].point;float along=0;int i,n,from,to,cost;vec3_t prev;
    if(RunnerCvar("bot_carrierExitOn",0)<=0 || level.time<carrierExit[clientNum].onNext || ps->groundEntityNum==ENTITYNUM_NONE || Distance(ps->origin,v)>CARRIER_ON_NEAR)return 0;
    carrierExit[clientNum].onNext=level.time+150;
    from=Graph_Nearest(ps->origin,96,96);to=Graph_Nearest(home->r.currentOrigin,96,96);
    if(from<0 || to<0)return 0;
    n=Graph_PathTable(from,to,cells,edges,GRAPH_MAX_PATH,&cost);VectorCopy(ps->origin,prev);
    for(i=0;i<n && along<CARRIER_ON_NEAR*1.5f;i++) {
        const graphCell_t *c=Graph_Cell(cells[i]);vec3_t p;
        VectorSet(p,c->ix*(float)GRAPH_GRID,c->iy*(float)GRAPH_GRID,c->z);along+=Distance(prev,p);VectorCopy(p,prev);
        if((p[0]-v[0])*(p[0]-v[0])+(p[1]-v[1])*(p[1]-v[1])<96*96 && fabsf(p[2]-v[2])<72) {
            trap->Print("[RUNNER] CARRIER_EXIT_ON level=%d client=%d distance=%.0f\n",level.time,clientNum,Distance(ps->origin,v));
            return 1;
        }
    }
    return 0;
}
static const float *CarrierExitPoint(int clientNum,const playerState_t *ps,const gentity_t *home) {
    if(!RunnerCvar("bot_carrierExitVary",0) || !home) {carrierExit[clientNum].carrying=0;carrierExit[clientNum].cell=-1;return NULL;}
    if(!carrierExit[clientNum].carrying) {carrierExit[clientNum].carrying=1;carrierExit[clientNum].since=level.time;carrierExit[clientNum].cell=-2;}
    // Tried each decision for the carry's first second: the home route table may still be building.
    if(carrierExit[clientNum].cell==-2) {
        int from=Graph_Nearest(ps->origin,96,96),to=Graph_Nearest(home->r.currentOrigin,96,96),bins=0,cell,who;graphDanger_t foes;
        // The Speed it will have: what is left, or a fresh one it has the Force for.
        int speedMs=(ps->fd.forcePowersActive&(1<<FP_SPEED))?max(0,ps->fd.forcePowerDuration[FP_SPEED]-level.time):0;
        if(ps->fd.forcePower>=50)speedMs=max(speedMs,10000);
        foes.count=Bot2_CarrierDanger(clientNum,foes.a,foes.b,GRAPH_MAX_DANGER,&foes.weight,&who);
        cell=from>=0 && to>=0?Graph_ExitVia(from,to,RunnerCvar("bot_carrierExitSlack",0.35f),500,1000,8,(int)RunnerCvar("bot_carrierExitClean",0),speedMs,Q_irand(0,1023),&bins,&foes):-1;
        if(cell>=0) {
            const graphCell_t *c=Graph_Cell(cell);
            VectorSet(carrierExit[clientNum].point,c->ix*(float)GRAPH_GRID,c->iy*(float)GRAPH_GRID,c->z);
            carrierExit[clientNum].cell=cell;carrierExit[clientNum].until=level.time+(int)RunnerCvar("bot_carrierExitMs",6000);
        } else if(cell==-1 && level.time-carrierExit[clientNum].since<1000)return NULL;   // the home table is still building
        else carrierExit[clientNum].cell=-1;
        trap->Print("[RUNNER] CARRIER_EXIT level=%d client=%d via=%d bins=%d x=%.0f y=%.0f z=%.0f\n",level.time,clientNum,cell,bins,
            cell>=0?carrierExit[clientNum].point[0]:0,cell>=0?carrierExit[clientNum].point[1]:0,cell>=0?carrierExit[clientNum].point[2]:0);
    }
    if(carrierExit[clientNum].cell<0)return NULL;
    // A way out an enemy ahead stands on is no way out.
    if(level.time>=carrierExit[clientNum].until || Move_DangerAt(clientNum,carrierExit[clientNum].point)>=.5f || CarrierOnWay(clientNum,ps,home) ||
       ((ps->origin[0]-carrierExit[clientNum].point[0])*(ps->origin[0]-carrierExit[clientNum].point[0])+
        (ps->origin[1]-carrierExit[clientNum].point[1])*(ps->origin[1]-carrierExit[clientNum].point[1])<96*96 && fabsf(ps->origin[2]-carrierExit[clientNum].point[2])<72)) {
        carrierExit[clientNum].cell=-1;return NULL;
    }
    return carrierExit[clientNum].point;
}

// The enemies ahead of a flag carrier on its way home (DangerSync, bot2_move.c): each it knows of (CarrierKnown's rule) within
// AVOID_FAR and nearer its home than it is, from where it is to where it runs in AVOID_LEAD s. Not those at its own stand, which
// every way home ends at, nor once it is home itself. bot_carrierAvoid (default 0 off, no gain measured at 1 or 4: records/2026-12-28-carrier-avoid.md): how many times its own time a step near
// one costs more.
#define AVOID_FAR 1800.0f
#define AVOID_HOME 700.0f
#define AVOID_LEAD 1.2f
#define AVOID_LEAD_MAX 500.0f
int Bot2_CarrierDanger(int clientNum,vec3_t *a,vec3_t *b,int max,float *weight,int *who) {
    const gentity_t *ent=&g_entities[clientNum];const playerState_t *ps;const gentity_t *home;const float *stand;int i,n=0,team;float mine;
    *who=0;
    if(!ent->inuse || !ent->client || ent->health<=0)return 0;
    ps=&ent->client->ps;team=ent->client->sess.sessionTeam;
    if((team!=TEAM_RED && team!=TEAM_BLUE) || !ps->powerups[team==TEAM_RED?PW_BLUEFLAG:PW_REDFLAG] || carrierEvade[clientNum].active)return 0;
    if((*weight=RunnerCvar("bot_carrierAvoid",0))<=0 || !(home=Flag(team,qfalse)))return 0;
    stand=VectorLength(home->s.origin)>0?home->s.origin:home->r.currentOrigin;mine=Distance(ps->origin,stand);
    if(mine<AVOID_HOME)return 0;
    for(i=0;i<level.maxclients && n<max;i++) {
        const gentity_t *o=&g_entities[i];const runnerThreat_t *t=&runnerThreat[clientNum][i];const float *at;float d,theirs,run;int live;
        if(i==clientNum || !o->inuse || !o->client || o->health<=0 || o->client->sess.sessionTeam==team || o->client->sess.sessionTeam==TEAM_SPECTATOR)continue;
        live=Distance(ps->origin,o->client->ps.origin)<=CARRIER_HEAR || (t->alive && t->lastSeenTime<=level.time && level.time-t->lastSeenTime<=100);
        if(live)at=o->client->ps.origin;
        else if(t->alive && t->lastSeenTime && t->lastSeenTime<=level.time && level.time-t->lastSeenTime<=CARRIER_KNOWN_MS)at=t->lastSeenOrigin;
        else continue;
        d=Distance(ps->origin,at);theirs=Distance(at,stand);
        if(d>AVOID_FAR || theirs<AVOID_HOME || theirs>mine-100)continue;
        VectorCopy(at,a[n]);VectorCopy(at,b[n]);
        if(live) {
            run=sqrtf(o->client->ps.velocity[0]*o->client->ps.velocity[0]+o->client->ps.velocity[1]*o->client->ps.velocity[1]);
            run=run>1?min(AVOID_LEAD,AVOID_LEAD_MAX/run):0;
            b[n][0]+=o->client->ps.velocity[0]*run;b[n][1]+=o->client->ps.velocity[1]*run;
        }
        *who|=1<<i;n++;
    }
    return n;
}

void Bot2_MovementOnlyCommand(int clientNum,int time,usercmd_t *cmd) {
    gentity_t *ent=&g_entities[clientNum],*goal=NULL,*home,*enemy,*droppedHome,*droppedEnemy;
    playerState_t *ps=&ent->client->ps;
    int team=ent->client->sess.sessionTeam,axis,lost=0,wait=0;
    memset(cmd,0,sizeof(*cmd));cmd->serverTime=time;cmd->weapon=ps->weapon;
    for(axis=0;axis<3;axis++)cmd->angles[axis]=ANGLE2SHORT(ps->viewangles[axis])-ps->delta_angles[axis];
    if(ent->health<=0) {
        // Native respawn input, without changing the native death delay.
        Bot2_ClearState(clientNum);cmd->buttons=BUTTON_ATTACK;return;
    }
    if(team!=TEAM_RED && team!=TEAM_BLUE)return;
    RunnerPerceive(clientNum,ent);   // every live frame on a team, before either power policy
    home=Flag(team,qfalse);enemy=Flag(team==TEAM_RED?TEAM_BLUE:TEAM_RED,qfalse);
    droppedHome=Flag(team,qtrue);droppedEnemy=Flag(team==TEAM_RED?TEAM_BLUE:TEAM_RED,qtrue);
    if(droppedHome && !Bot2_ReachableDrop(clientNum,droppedHome,team))droppedHome=NULL;
    if(droppedEnemy && !Bot2_ReachableDrop(clientNum,droppedEnemy,team==TEAM_RED?TEAM_BLUE:TEAM_RED))
        {droppedEnemy=enemy;lost=1;} // Stage at its stand; never alter the native return.
    bot2_states[clientNum].role=ROLE_OFFENSE;
    if(!ps->powerups[team==TEAM_RED?PW_BLUEFLAG:PW_REDFLAG])carrierExit[clientNum].carrying=0;
    if(!ps->powerups[team==TEAM_RED?PW_BLUEFLAG:PW_REDFLAG] || (Available(home) && !(wait=CaptureWait(clientNum,ent))) || droppedHome)carrierEvade[clientNum].active=0;
    {
        const float *point=GoalChainPoint(clientNum,ps);
        if(point) {
            bot2_states[clientNum].macroState=MACRO_FETCH_FLAG;bot2_states[clientNum].targetEntNum=-1;
            VectorCopy(point,bot2_states[clientNum].macroTargetOrigin);
            Bot2_ExecuteMovement(clientNum,cmd,bot2_states[clientNum].macroTargetOrigin);
            cmd->buttons&=~(BUTTON_ATTACK|BUTTON_ALT_ATTACK|BUTTON_FORCEPOWER);
            if(cmd->generic_cmd!=GENCMD_FORCE_SPEED)cmd->generic_cmd=0;
            RunnerAbsorbPolicy(clientNum,ent,cmd);
            RunnerProtectPolicy(clientNum,ent,cmd);
            return;
        }
    }
    if(ps->powerups[team==TEAM_RED?PW_BLUEFLAG:PW_REDFLAG]) {
        // A fresh teammate camping the enemy stand asked for a /kill (RunnerCamp): the flag returns there for its run.
        if(Bot2_SelfKillRequested(clientNum)>=0 && Bot2_SelfKillHonour(ent,"runner")) {
            trap->Print("[RUNNER] SK_HONOUR level=%d client=%d requester=%d health=%d force=%d\n",level.time,clientNum,
                Bot2_SelfKillRequested(clientNum),ent->health,ps->fd.forcePower);
            G_Kill(ent);return;
        }
        goal=droppedHome?droppedHome:home;
        bot2_states[clientNum].macroState=MACRO_RETURN_FLAG;
        if(!droppedHome && (wait || !Available(home)) && CarrierEvade(clientNum,ent,home,cmd))return;
        {
            const float *via=droppedHome?NULL:CarrierExitPoint(clientNum,ps,home);
            if(via) {
                bot2_states[clientNum].targetEntNum=goal->s.number;
                VectorCopy(via,bot2_states[clientNum].macroTargetOrigin);
                Bot2_ExecuteMovement(clientNum,cmd,bot2_states[clientNum].macroTargetOrigin);
                cmd->buttons&=~(BUTTON_ATTACK|BUTTON_ALT_ATTACK|BUTTON_FORCEPOWER);
                if(cmd->generic_cmd!=GENCMD_FORCE_SPEED)cmd->generic_cmd=0;
                RunnerAbsorbPolicy(clientNum,ent,cmd);
                RunnerProtectPolicy(clientNum,ent,cmd);
                CarrierMelee(clientNum,cmd);
                CarrierFight(clientNum,ent,cmd);
                return;
            }
        }
    } else if(lost && Bot2_KeepMoving() && enemy && Distance(ps->origin,VectorLength(enemy->s.origin)>0?enemy->s.origin:enemy->r.currentOrigin)<900 &&
              RunnerCamp(clientNum,ent,enemy,cmd)) {
        // The enemy flag lies where nobody can get it (the pit). It stood on the empty stand with its
        // saber until the flag came back, 15 s at a time, and was shot down there; now it camps the stand as with a mate carrying.
        return;
    } else if(droppedEnemy || Available(enemy)) {
        goal=droppedEnemy?droppedEnemy:enemy;
        bot2_states[clientNum].macroState=MACRO_FETCH_FLAG;
    } else if(droppedHome) {
        goal=droppedHome;bot2_states[clientNum].macroState=MACRO_CHASE_THIEF;
    } else {
        // A teammate carrying the enemy flag leaves no pickup available: camp the enemy stand (RunnerCamp).
        if(RunnerCamp(clientNum,ent,enemy,cmd))return;
        bot2_states[clientNum].macroState=MACRO_CAMP_REGEN;
    }
    bot2_states[clientNum].targetEntNum=goal?goal->s.number:-1;
    VectorCopy(goal?goal->r.currentOrigin:ps->origin,bot2_states[clientNum].macroTargetOrigin);
    if(!goal)return;
    Bot2_ExecuteMovement(clientNum,cmd,bot2_states[clientNum].macroTargetOrigin);
    // Movement owns Speed activation/deactivation, including resource waits.
    cmd->buttons&=~(BUTTON_ATTACK|BUTTON_ALT_ATTACK|BUTTON_FORCEPOWER);
    if(cmd->generic_cmd!=GENCMD_FORCE_SPEED)cmd->generic_cmd=0;
    RunnerAbsorbPolicy(clientNum,ent,cmd);
    RunnerProtectPolicy(clientNum,ent,cmd);
    CarrierMelee(clientNum,cmd);
    if(ps->powerups[team==TEAM_RED?PW_BLUEFLAG:PW_REDFLAG]) {CarrierFight(clientNum,ent,cmd);CaptureShoot(clientNum,ent,cmd);}
}

// The tick log's view of a runner (bot2_ticklog.c); reads only.
void Bot2_RunnerTick(int client,bot2_tickLayer_t *out) {
    const bot2_state_t *s=&bot2_states[client];const gentity_t *ent=&g_entities[client];
    int carrying=ent->client->ps.powerups[PW_REDFLAG] || ent->client->ps.powerups[PW_BLUEFLAG];
    out->role="runner";
    if(ent->health<=0)out->job="dead";
    else switch(s->macroState) {
    case MACRO_FETCH_FLAG:out->job="fetch_flag";break;
    case MACRO_RETURN_FLAG:out->job=carrierEvade[client].active?"evade":"carry_home";break;
    case MACRO_CHASE_THIEF:out->job="own_flag";break;
    case MACRO_CAMP_REGEN:out->job="camp";if(campWork[client].since && campWorkName[client])out->over=campWorkName[client];break;
    }
    VectorCopy(s->macroTargetOrigin,out->goal);out->item=s->targetEntNum;
    if(carrying) {out->target=carrierFight[client].target;if(out->target<0 || out->target>=MAX_CLIENTS || !carrierFight[client].acquired)out->target=-1;}
    else if(s->macroState==MACRO_CAMP_REGEN && campWork[client].acquired)out->target=campWork[client].target;
    if(runnerWhy[client].shot && runnerWhy[client].shotTime==level.time)out->shot=runnerWhy[client].shot;
    out->gun=ent->client->ps.weapon;
}
