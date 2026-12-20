// ==============================================================================
// ai_bot2_ffa.c - Bot2 FFA hunters (docs/movement/DESIGN-large-maps-2026-12-04.md
// section 5): Free For All bots that move like the runner and fight with rockets.
//
// A hunter is a bot named Hunter<n>_v2 (addffa, bot2_svcmds.c) in an FFA game.
// Each frame it:
//   - picks the nearest live opponent, kept until another is clearly nearer
//     (bot_ffaSwitch, default 0.6: the new one must be nearer than 0.6 x);
//   - moves toward the opponent's last grounded origin with the runner's
//     planner, searches and hops, as a movement guest (bot2_move.c MoveGuest:
//     nothing it sees is written to the shared graph). Every goal moved more
//     than 64 u resets movement, so the goal is held until the opponent is
//     bot_ffaRetarget (default 256) u from it or the hunter has reached it;
//   - targets only opponents in its own strongly connected graph component
//     (bot2_graph.c Graph_Component), and /kills out of a pocket component
//     (under bot_ffaPocketCells cells) that holds no opponent;
//   - passes over an opponent the planner finds no path to for FFA_UNREACH_MS
//     and, with none left, walks the map's deathmatch spawns in turn;
//   - in sight within bot_ffaStandoff, fights round the opponent near bot_ffaOrbit
//     with its own local mover (bot_ffaCombat), without the planner;
//   - shoots rockets at an opponent it can see, after bot_ffaReactMs (default
//     250) of sight, at the aim kernel's lead (bot2_aim.c) through the
//     humanized view, and never a shot whose burst would reach itself: neither
//     at the aimed point nor where the rocket, fired from the muzzle along the
//     view, would strike first, nor where it would meet an opponent's rocket
//     coming at it (RocketBurstNear);
//   - swims up after FFA_UNDER_MS with its head under water (FFASurface): the
//     graph has cells on the floors of pools, and hunters drowned walking them.
// The view is turned to aim with the movement's keys rotated to keep its wish
// direction (the defender's SetView): the move is unchanged, except that no
// aim turns a grounded run backwards or touches a committed hop sequence on
// the ground; such a frame keeps the movement's view and does not fire.
// The hunter knows where every opponent is (no search for unseen ones); it
// shoots only one it sees.
// ==============================================================================

#include "g_local.h"
#include "ai_main.h"
#include "ai_bot2.h"
#include "ai_bot2_ffa.h"
#include "bot2_move.h"
#include "bot2_aim.h"
#include "bot2_graph.h"

void G_Kill(gentity_t *ent);   // g_cmds.c: /kill

#define FFA_REACHED 96          // a held goal this close is reached; the next sighting replaces it
#define FFA_CLOSE 200           // within this the aim is exact (the defender's bot_aimDirectRange)
#define FFA_SELF_SPLASH 32      // margin past the splash radius a burst must keep from the shooter
#define FFA_ROCKET_SPEED 900    // g_weapon.c ROCKET_VELOCITY
#define FFA_ROCKET_SIZE 3       // g_weapon.c ROCKET_SIZE
#define FFA_ROCKET_REACH 8192   // a rocket's path is traced this far
#define FFA_INCOMING_MS 500     // an opponent's rocket bursting within this from now can catch a new rocket
#define FFA_UNDER_MS 4000       // head under water this long: swim up (drowning starts at 12000, g_active.c)
#define FFA_STUCK_MS 6000       // out of combat, no further than FFA_STUCK_RADIUS across from where it stood this long: stuck
#define FFA_STUCK_RADIUS 64
#define FFA_STUCK_KILLS 3       // the stuck strike that /kills
#define FFA_REPORT_MS 10000
#define FFA_UNREACH_MS 10000    // an opponent the planner found no path to is passed over this long
#define FFA_MAX_ROAM 64
#define FFA_ORBIT_STEP 40       // degrees round the circle a standoff goal leads the hunter
#define FFA_POCKET_MS 3000      // a hunter in a pocket component with no opponent in it /kills after this long

typedef struct {
    int target;                 // client number, -1 none
    int targetSince;
    vec3_t goal;int goalSet,goalTime;   // the held movement goal and when it was set
    int unreach[MAX_CLIENTS];   // level time until which an opponent counts as unreachable
    int roaming,roamIndex,roamNoPath,pocketSince;
    int circling,orbitSide,circles;vec3_t circleAt;   // the standoff circle and where the opponent stood when it was set
    // The combat mover (bot_ffaCombat): active, since when, the next side flip, the planner's rest until, the
    // last hop key, a slow spell's start, and tallies.
    int combat,combatSince,combatFlipAt,combatOffUntil,combatJumpHeld,combatSlowSince,combatSideFlips;
    int combatEnters,combatHazards,combatHops,combatHolds,combatHoldSince,combatMs,lastSeen;
    vec3_t lastGround;int groundSet;   // the target's last grounded origin
    int visibleSince;           // 0: not in sight
    int lastShot,shots,switches,retargets,held,blocked;
    int nearBurst,surfacing,surfaces;   // shots refused for the rocket's first strike; swimming up, and how often
    int surfaceSince;float surfaceZ;    // the present ascent: since when, and from what height
    vec3_t stuckAt;int stuckSince,stuckStrikes,stucks;   // FFAStuck: where the hunter stood, since when, strikes there
    int nextReport;
    int enterTime;              // the occupant this state is for (pers.enterTime)
} ffaState_t;
static ffaState_t ffa[MAX_CLIENTS];

static float CvarF(const char *name,float fallback) {
    char v[32];trap->Cvar_VariableStringBuffer(name,v,sizeof(v));
    return v[0]?(float)atof(v):fallback;
}

qboolean Bot2_FFAIs(int clientNum) {
    static char seen[MAX_CLIENTS][MAX_NETNAME];static qboolean hunter[MAX_CLIENTS];
    const char *raw;char name[MAX_NETNAME];
    // Only in addffa's play mode (bot_movementOnly 2), as the defenders: a stock FFA game keeps the stock AI.
    if(level.gametype!=GT_FFA || clientNum<0 || clientNum>=MAX_CLIENTS || !g_entities[clientNum].client ||
       !(g_entities[clientNum].r.svFlags&SVF_BOT) || trap->Cvar_VariableIntegerValue("bot_movementOnly")!=2)return qfalse;
    raw=g_entities[clientNum].client->pers.netname;
    if(seen[clientNum][0] && !strcmp(seen[clientNum],raw))return hunter[clientNum];
    Q_strncpyz(name,raw,sizeof(name));Q_CleanStr(name);
    // Exactly the names addffa adds (Hunter1_v2..Hunter8_v2), not any Hunter*_v2*.
    hunter[clientNum]=strlen(name)==10 && !Q_stricmpn(name,"Hunter",6) && name[6]>='1' && name[6]<='8' && !Q_stricmp(name+7,"_v2");
    Q_strncpyz(seen[clientNum],raw,sizeof(seen[clientNum]));
    return hunter[clientNum];
}

qboolean Bot2_FFANoDrops(void) {
    return level.gametype==GT_FFA && trap->Cvar_VariableIntegerValue("bot_ffaLoadout");
}

void Bot2_FFASpawnLoadout(gentity_t *ent) {
    playerState_t *ps;
    if(!Bot2_FFANoDrops() || !ent->client)return;
    ps=&ent->client->ps;
    ps->stats[STAT_WEAPONS]|=1<<WP_ROCKET_LAUNCHER;
    ps->ammo[AMMO_ROCKETS]=999;
    ps->weapon=WP_ROCKET_LAUNCHER;
}

static qboolean Opponent(gentity_t *self,int i) {
    gentity_t *o=&g_entities[i];
    if(i==self->s.number || !o->inuse || !o->client || o->client->pers.connected!=CON_CONNECTED)return qfalse;
    if(o->client->sess.sessionTeam==TEAM_SPECTATOR || o->client->tempSpectate>=level.time)return qfalse;
    if(o->health<=0 || o->client->ps.pm_type!=PM_NORMAL || (o->client->ps.pm_flags&PMF_FOLLOW))return qfalse;
    return qtrue;
}

static void Eye(gentity_t *e,vec3_t out) {VectorCopy(e->client->ps.origin,out);out[2]+=e->client->ps.viewheight;}

static qboolean InSight(gentity_t *self,gentity_t *o) {
    vec3_t eye,at;trace_t tr;
    Eye(self,eye);
    VectorCopy(o->client->ps.origin,at);
    trap->Trace(&tr,eye,NULL,NULL,at,self->s.number,MASK_SHOT,qfalse,0,0);
    if(tr.fraction>=1 || tr.entityNum==o->s.number)return qtrue;
    Eye(o,at);
    trap->Trace(&tr,eye,NULL,NULL,at,self->s.number,MASK_SHOT,qfalse,0,0);
    return tr.fraction>=1 || tr.entityNum==o->s.number;
}

// The graph component a client last stood in (Graph_Component), kept through
// airborne frames, whose root cell may be none; -1 unknown.
static int knownComp[MAX_CLIENTS],knownCompTime[MAX_CLIENTS],knownCompEnter[MAX_CLIENTS];
static int ClientComponent(int i) {
    gentity_t *e=&g_entities[i];int c;
    if(knownCompEnter[i]!=e->client->pers.enterTime) {knownCompEnter[i]=e->client->pers.enterTime;knownComp[i]=-1;knownCompTime[i]=0;}
    if(knownCompTime[i]==level.time)return knownComp[i];
    knownCompTime[i]=level.time;
    c=Graph_Component(Move_RootCell(e->client->ps.origin));
    if(c>=0 || e->health<=0)knownComp[i]=c;
    return knownComp[i];
}

static void ChooseTarget(gentity_t *self,ffaState_t *s) {
    int i,best=-1,mine=ClientComponent(self->s.number);float bestD=0,cur=-1,keep=CvarF("bot_ffaSwitch",0.6f);
    if(s->target>=0 && (!Opponent(self,s->target) || s->unreach[s->target]>level.time))s->target=-1;
    // An opponent outside this hunter's component cannot be reached, or could not reach back: the search for it
    // fails only after expanding the whole component.
    if(s->target>=0 && mine>=0 && ClientComponent(s->target)>=0 && ClientComponent(s->target)!=mine)s->target=-1;
    if(s->target>=0)cur=Distance(self->client->ps.origin,g_entities[s->target].client->ps.origin);
    for(i=0;i<level.maxclients;i++) {
        float d;
        if(!Opponent(self,i) || s->unreach[i]>level.time)continue;
        if(mine>=0 && ClientComponent(i)!=mine)continue;
        d=Distance(self->client->ps.origin,g_entities[i].client->ps.origin);
        if(best<0 || d<bestD) {best=i;bestD=d;}
    }
    if(best<0 || best==s->target)return;
    if(s->target>=0 && bestD>=cur*keep)return;
    if(s->target>=0)s->switches++;
    s->target=best;s->targetSince=level.time;s->goalSet=0;s->roaming=0;s->groundSet=0;s->visibleSince=0;
    Bot2_AimHumanReset(self->s.number,self->client->ps.viewangles);
    trap->Print("[FFA] TARGET level=%d client=%d target=%d distance=%.0f switches=%d\n",level.time,self->s.number,best,bestD,s->switches);
}

// The view at `view`, with the movement's keys rotated to keep its wish
// direction (bot2_defender.c SetView). Returns 1 when the frame keeps the
// movement's own view: a committed sequence on the ground, a backwards run or
// an aim more than 89 degrees off a grounded travel direction.
static int AimView(gentity_t *self,const vec3_t view,usercmd_t *cmd,int free) {
    int client=self->s.number,yaw=ANGLE2SHORT(view[YAW])-self->client->ps.delta_angles[YAW];
    int grounded=!free && Move_GroundedThisFrame(client);
    if(Move_SequenceActive(client) && grounded)return 1;
    if((cmd->forwardmove || cmd->rightmove) && grounded) {
        float wish=SHORT2ANGLE(cmd->angles[YAW])+atan2f(-(float)cmd->rightmove,(float)cmd->forwardmove)*180/(float)M_PI;
        float off=AngleNormalize180(SHORT2ANGLE((short)yaw)-wish);
        if(cmd->forwardmove<0 || off>89 || off<-89)return 1;
    }
    if(cmd->forwardmove || cmd->rightmove) {
        float d=SHORT2ANGLE((short)(yaw-cmd->angles[YAW]))*(float)M_PI/180,sn=sinf(d),c=cosf(d);
        float f=cmd->forwardmove,r=cmd->rightmove,nf=f*c-r*sn,nr=f*sn+r*c;
        float was=max(fabsf(f),fabsf(r)),now=max(fabsf(nf),fabsf(nr)),k=now>0?was/now:0;
        cmd->forwardmove=(signed char)floorf(Com_Clamp(-127,127,nf*k)+0.5f);
        cmd->rightmove=(signed char)floorf(Com_Clamp(-127,127,nr*k)+0.5f);
    }
    cmd->angles[PITCH]=ANGLE2SHORT(view[PITCH])-self->client->ps.delta_angles[PITCH];
    cmd->angles[YAW]=yaw;
    cmd->angles[ROLL]=0;
    return 0;
}

// Whether a rocket fired now along `view` would burst within `radius` + FFA_SELF_SPLASH of the shooter's box: the
// rocket leaves the muzzle (CalcMuzzlePoint, as WP_FireRocket) and bursts at the first thing its box meets; a muzzle
// inside a wall bursts there. The shooter is taken on its present velocity until the burst, at its nearest point.
// The aim's own check sees only the aimed point; a ledge, rail or pillar nearer the muzzle killed hunters with their
// own rockets (records/2026-12-04-ffa-milestone.md).
static int RocketBurstNear(gentity_t *self,const vec3_t view,float radius) {
    playerState_t *ps=&self->client->ps;vec3_t fwd,right,up,eye,muzzle,end,at,box;trace_t tr;
    vec3_t mins={-FFA_ROCKET_SIZE,-FFA_ROCKET_SIZE,-FFA_ROCKET_SIZE},maxs={FFA_ROCKET_SIZE,FFA_ROCKET_SIZE,FFA_ROCKET_SIZE};
    float t,u,d2,reach=radius+FFA_SELF_SPLASH;int axis,i;
    AngleVectors(view,fwd,right,up);
    CalcMuzzlePoint(self,fwd,right,up,muzzle);
    // A rocket is destroyed by splash (g_weapon.c WP_FireRocket: health 10, RocketDie) and then bursts where it is. An
    // opponent's rocket bursting near the shooter just after it fires catches the new rocket at the muzzle: in s20 every
    // own-rocket death on ffa17 was that, the new rocket 25-50 ms old and 30-50 u out when the other burst beside the
    // shooter. Each opponent rocket is traced to its burst within FFA_INCOMING_MS; the shot is held when the new rocket
    // would then be inside that burst's splash and within the reach of the shooter. Holding fire leaves the kill to
    // the rocket that was coming anyway.
    for(i=MAX_CLIENTS;i<level.num_entities;i++) {
        gentity_t *m=&g_entities[i];vec3_t at,end;float v,when;
        if(!m->inuse || m->s.eType!=ET_MISSILE || m->s.weapon!=WP_ROCKET_LAUNCHER || m->r.ownerNum==self->s.number)continue;
        v=VectorLength(m->s.pos.trDelta);
        if(v<1)continue;
        VectorMA(m->r.currentOrigin,FFA_INCOMING_MS/1000.0f,m->s.pos.trDelta,end);
        trap->Trace(&tr,m->r.currentOrigin,mins,maxs,end,m->r.ownerNum,MASK_SHOT,qfalse,0,0);
        if(tr.fraction>=1)continue;
        when=tr.fraction*FFA_INCOMING_MS/1000.0f;
        VectorMA(muzzle,FFA_ROCKET_SPEED*when,fwd,at);
        if(Distance(at,tr.endpos)<radius && Distance(at,ps->origin)<reach)return 1;
    }
    Eye(self,eye);
    trap->Trace(&tr,eye,mins,maxs,muzzle,self->s.number,MASK_SHOT,qfalse,0,0);
    if(tr.fraction>=1 && !tr.startsolid) {
        VectorMA(muzzle,FFA_ROCKET_REACH,fwd,end);
        trap->Trace(&tr,muzzle,mins,maxs,end,self->s.number,MASK_SHOT,qfalse,0,0);
        if(tr.fraction>=1 && !tr.startsolid)return 0;
    }
    // The shooter's nearest point to the burst on its straight path until then.
    t=Distance(muzzle,tr.endpos)/FFA_ROCKET_SPEED;
    VectorSubtract(tr.endpos,ps->origin,at);
    u=DotProduct(ps->velocity,ps->velocity);
    u=u>0?Com_Clamp(0,t,DotProduct(at,ps->velocity)/u):0;
    VectorMA(ps->origin,u,ps->velocity,box);
    for(d2=0,axis=0;axis<3;axis++) {
        float lo=box[axis]+self->r.mins[axis],hi=box[axis]+self->r.maxs[axis],v=tr.endpos[axis];
        float e=v<lo?lo-v:v>hi?v-hi:0;
        d2+=e*e;
    }
    return d2<reach*reach;
}

// Returns 1 when the aim's view was applied (AimView), else 0 (the command's view is untouched).
static int Shoot(gentity_t *self,ffaState_t *s,gentity_t *o,usercmd_t *cmd,int free) {
    playerState_t *ps=&self->client->ps;bot2_aimTarget_t t;bot2_aimSolution_t sol;bot2_aimHuman_t h;
    vec3_t eye,view,across;trace_t tr;float dist,along,angular,left,radius;int close,react;
    react=(int)CvarF("bot_ffaReactMs",250);
    Eye(self,eye);dist=Distance(eye,o->client->ps.origin);
    if(ps->weapon!=WP_ROCKET_LAUNCHER || ps->weaponstate==WEAPON_RAISING || ps->weaponstate==WEAPON_DROPPING ||
       ps->forceHandExtend!=HANDEXTEND_NONE || ps->ammo[AMMO_ROCKETS]<weaponData[WP_ROCKET_LAUNCHER].energyPerShot ||
       dist>CvarF("bot_ffaRange",3000) || level.time-s->visibleSince<react) {
        Bot2_AimHumanReset(self->s.number,ps->viewangles);return 0;
    }
    close=dist<FFA_CLOSE;
    VectorCopy(o->client->ps.origin,t.origin);VectorCopy(o->client->ps.velocity,t.velocity);
    VectorCopy(o->r.mins,t.mins);VectorCopy(o->r.maxs,t.maxs);
    t.grounded=o->client->ps.groundEntityNum!=ENTITYNUM_NONE;t.skip=o->s.number;
    if(!(Bot2_AimSolve(eye,WP_ROCKET_LAUNCHER,BOT2_AIM_PRIMARY,&t,&sol)&BOT2_AIM_OK)) {Bot2_AimHumanReset(self->s.number,ps->viewangles);return 0;}
    trap->Trace(&tr,eye,NULL,NULL,sol.point,self->s.number,MASK_SHOT,qfalse,0,0);
    if(tr.fraction<1 && tr.entityNum!=o->s.number && Distance(tr.endpos,sol.point)>64) {
        // A floor burst hidden behind a ledge: the same lead at the body.
        bot2_aimSolution_t direct;
        if((sol.flags&BOT2_AIM_SPLASH) && (Bot2_AimSolveDirect(eye,WP_ROCKET_LAUNCHER,BOT2_AIM_PRIMARY,&t,&direct)&BOT2_AIM_OK)) {
            trap->Trace(&tr,eye,NULL,NULL,direct.point,self->s.number,MASK_SHOT,qfalse,0,0);
            if(tr.fraction>=1 || tr.entityNum==o->s.number || Distance(tr.endpos,direct.point)<=64)sol=direct;
            else {s->blocked++;Bot2_AimHumanReset(self->s.number,ps->viewangles);return 0;}
        } else {s->blocked++;Bot2_AimHumanReset(self->s.number,ps->viewangles);return 0;}
    }
    VectorSubtract(t.origin,eye,across);VectorNormalize(across);along=DotProduct(t.velocity,across);
    VectorMA(t.velocity,-along,across,across);angular=VectorLength(across)/max(dist,1.0f)*180/(float)M_PI;
    h.lagMs=CvarF("bot_aimLagMs",300);h.turnRate=CvarF("bot_aimTurnRate",500);
    h.errorDeg=Bot2_AimHumanError(WP_ROCKET_LAUNCHER,BOT2_AIM_PRIMARY,angular,CvarF("bot_aimErrorScale",1));
    h.errorMs=CvarF("bot_aimErrorMs",200);
    if(close)h.lagMs=h.turnRate=h.errorDeg=h.errorMs=0;
    left=Bot2_AimHumanStep(self->s.number,sol.angles,&h,view);
    if(AimView(self,view,cmd,free)) {s->held++;Bot2_AimHumanReset(self->s.number,ps->viewangles);return 0;}
    radius=Bot2_AimSplashRadius(WP_ROCKET_LAUNCHER,BOT2_AIM_PRIMARY);
    if(ps->weaponTime>0 || left>CvarF("bot_aimFireDeg",3))return 1;
    if(radius>0 && Distance(ps->origin,sol.point)<radius+FFA_SELF_SPLASH)return 1;
    if(radius>0 && RocketBurstNear(self,view,radius)) {s->nearBurst++;return 1;}
    cmd->buttons|=BUTTON_ATTACK;
    s->lastShot=level.time;s->shots++;
    if(trap->Cvar_VariableIntegerValue("bot_ffaLog")&1)
        trap->Print("[FFA] FIRE level=%d client=%d target=%d distance=%.0f tof_ms=%d splash=%d shots=%d\n",level.time,self->s.number,
            o->s.number,dist,(int)(sol.tof*1000),!!(sol.flags&BOT2_AIM_SPLASH),s->shots);
    return 1;
}

// The map's deathmatch spawns, in entity order (at most FFA_MAX_ROAM).
static int RoamSpots(vec3_t *out) {
    gentity_t *e=NULL;int n=0;
    while(n<FFA_MAX_ROAM && (e=G_Find(e,FOFS(classname),"info_player_deathmatch"))!=NULL)VectorCopy(e->s.origin,out[n++]);
    return n;
}

// The planner searched since the goal was set and found no path.
static int NoPath(int clientNum,const ffaState_t *s) {
    const movement_t *m=Move_State(clientNum);
    return m && m->objectiveSet && m->path.time>s->goalTime && !m->path.count && m->path.replans>0;
}

// bot_ffaCombat (default 1): the combat mover. Each orbit point as a planner goal restarted the searches and built a
// whole-map guide, so four circling hunters cost 22-36 ms a 25 ms frame (records/2026-12-04-ffa-milestone.md). In
// sight within bot_ffaStandoff a hunter now moves itself: round the opponent toward a circle of bot_ffaOrbit (the
// heading leans in or out up to 45 degrees by how far off the circle it is), the side flipping at random every
// FFA_FLIP_MIN..FFA_FLIP_MAX ms and after FFA_COMBAT_SLOW_MS slow on the ground, hopping (bot_ffaCombatHop,
// default 1) when the floor under the landing holds. A heading whose floor ends within the stopping distance
// (Move_GuestHeadingHazard: drops, liquid, hurt) is not taken: the other side, then straight out, then in; with
// the velocity itself carrying over an edge (Move_GuestEdgeAhead 2) it runs back against it. With no heading it
// stands and fights for FFA_COMBAT_HOLD_MS, then the planner takes over for FFA_COMBAT_REST_MS. Out of sight
// FFA_COMBAT_LOST_MS, or bot_ffaStandoff + 200 u away, the planner chases again.
#define FFA_FLIP_MIN 700
#define FFA_FLIP_MAX 1800
#define FFA_COMBAT_SLOW_MS 600
#define FFA_COMBAT_LOST_MS 1000
#define FFA_COMBAT_HOLD_MS 1500
#define FFA_COMBAT_REST_MS 2000
#define FFA_HOP_AIR_S 0.6f      // a hop's time aloft, about (the landing whose floor must hold)

static int CombatMove(gentity_t *self,ffaState_t *s,gentity_t *o,usercmd_t *cmd) {
    playerState_t *ps=&self->client->ps;int client=self->s.number,k,grounded=ps->groundEntityNum!=ENTITYNUM_NONE;
    float dx=o->client->ps.origin[0]-ps->origin[0],dy=o->client->ps.origin[1]-ps->origin[1],d=sqrtf(dx*dx+dy*dy);
    float speed=sqrtf(ps->velocity[0]*ps->velocity[0]+ps->velocity[1]*ps->velocity[1]);
    float bearing=atan2f(dy,dx)*180/(float)M_PI,lean=Com_Clamp(-1,1,(d-CvarF("bot_ffaOrbit",500))/200),heading=0;
    if(!s->orbitSide)s->orbitSide=(client&1)?1:-1;
    if(level.time>=s->combatFlipAt) {s->orbitSide=-s->orbitSide;s->combatSideFlips++;s->combatFlipAt=level.time+Q_irand(FFA_FLIP_MIN,FFA_FLIP_MAX);}
    if(grounded && speed<80) {
        if(!s->combatSlowSince)s->combatSlowSince=level.time;
        else if(level.time-s->combatSlowSince>=FFA_COMBAT_SLOW_MS) {s->orbitSide=-s->orbitSide;s->combatSideFlips++;s->combatSlowSince=level.time;}
    } else s->combatSlowSince=0;
    if(grounded && speed>1 && Move_GuestEdgeAhead(client,bearing)==2) {
        heading=atan2f(-ps->velocity[1],-ps->velocity[0])*180/(float)M_PI;k=0;s->combatHazards++;
    } else for(k=0;k<4;k++) {
        if(k<2)heading=bearing-(k?-s->orbitSide:s->orbitSide)*(90-45*lean);
        else heading=k==2?bearing+180:bearing;
        if(!grounded || !Move_GuestHeadingHazard(client,heading))break;
        s->combatHazards++;
    }
    if(k==4) {
        // No heading is safe (a ledge or a narrow roof): stand and fight from here, for FFA_COMBAT_HOLD_MS.
        if(!s->combatHoldSince)s->combatHoldSince=level.time;
        else if(level.time-s->combatHoldSince>=FFA_COMBAT_HOLD_MS)return 0;
        s->combatHolds++;s->combatJumpHeld=0;
        cmd->angles[YAW]=ANGLE2SHORT(bearing)-ps->delta_angles[YAW];
        cmd->forwardmove=cmd->rightmove=cmd->upmove=0;
        return 1;
    }
    s->combatHoldSince=0;
    if(k==1)s->orbitSide=-s->orbitSide;   // the other side was clear: keep to it
    cmd->angles[YAW]=ANGLE2SHORT(heading)-ps->delta_angles[YAW];
    cmd->forwardmove=127;cmd->rightmove=0;cmd->upmove=0;
    if(grounded && !s->combatJumpHeld && speed>0.6f*ps->basespeed && CvarF("bot_ffaCombatHop",1)) {
        vec3_t land;
        VectorSet(land,ps->origin[0]+ps->velocity[0]*FFA_HOP_AIR_S,ps->origin[1]+ps->velocity[1]*FFA_HOP_AIR_S,ps->origin[2]);
        if(!Move_GuestReachAhead(client,land)) {cmd->upmove=127;s->combatHops++;}
    }
    s->combatJumpHeld=cmd->upmove>0;
    return 1;
}

static void CombatEnd(int clientNum,ffaState_t *s,const char *why) {
    s->combatMs+=level.time-s->combatSince;s->combat=0;s->goalSet=0;s->circling=0;
    trap->Print("[FFA] COMBAT_END level=%d client=%d why=%s ms=%d\n",level.time,clientNum,why,level.time-s->combatSince);
}

// bot_ffaBench (default 0): the repeatable chase bench (records/2026-12-04-ffa-milestone.md). Free play diverges
// between worlds (where hunters meet, how long they chase), so frame cost could not be compared. With it on, hunters
// neither target nor fire: hunter h walks a fixed tour of the deathmatch spawns in the largest graph component,
// starting at spot (3h mod n) and stepping by a stride coprime with n. It is teleported once, to its first spot; each
// leg from one spot to the next is a case, ended when the hunter is within FFA_REACHED of it, when the planner finds
// no path, or after bot_ffaBenchTimeout ms (default 30000), with an [FFABENCH] line. A hunter that dies is put back at
// the start of the leg it was on and runs it again. All hunters chase all the time, so a world's [FRAMECOST] is the
// cost of that many chasing hunters, on the same legs in every world.
#define FFA_BENCH_SPOTS FFA_MAX_ROAM
static struct { int step,teleported,since,enterTime,reached,failed;vec3_t from; } bench[MAX_CLIENTS];   // enterTime: the spawn count

// The spots of the component holding the most of them, in entity order.
static int BenchSpots(vec3_t *out) {
    static vec3_t spots[FFA_BENCH_SPOTS];static int count=-1,graphCells;
    vec3_t all[FFA_MAX_ROAM];int comp[FFA_MAX_ROAM],n,i,j,best=-1,bestN=0;
    if(count>=0 && graphCells==Graph_CellCount()) {memcpy(out,spots,sizeof(vec3_t)*count);return count;}
    n=RoamSpots(all);
    for(i=0;i<n;i++)comp[i]=Graph_Component(Move_RootCell(all[i]));
    for(i=0;i<n;i++) {
        int k=0;
        if(comp[i]<0)continue;
        for(j=0;j<n;j++)if(comp[j]==comp[i])k++;
        if(k>bestN) {bestN=k;best=comp[i];}
    }
    count=0;
    for(i=0;i<n;i++)if(best>=0 && comp[i]==best)VectorCopy(all[i],spots[count++]);
    graphCells=Graph_CellCount();
    trap->Print("[FFABENCH] SPOTS level=%d count=%d of=%d component=%d\n",level.time,count,n,best);
    memcpy(out,spots,sizeof(vec3_t)*count);
    return count;
}
static int Gcd(int a,int b) {while(b) {int t=a%b;a=b;b=t;}return a;}
static int BenchTourSpot(int client,int step,int n) {
    int stride=5;
    while(stride>1 && Gcd(stride,n)!=1)stride--;
    return (3*client+step*stride)%n;
}

static void BenchCommand(gentity_t *ent,ffaState_t *s,usercmd_t *cmd) {
    int client=ent->s.number,n,from,to;vec3_t spots[FFA_BENCH_SPOTS],goal;playerState_t *ps=&ent->client->ps;
    int timeout=(int)CvarF("bot_ffaBenchTimeout",30000);
    n=BenchSpots(spots);
    if(n<2)return;
    from=BenchTourSpot(client,bench[client].step,n);to=BenchTourSpot(client,bench[client].step+1,n);
    if(!bench[client].teleported || bench[client].enterTime!=ent->client->ps.persistant[PERS_SPAWN_COUNT]) {
        // The first life, or a respawn: back to the start of this leg.
        vec3_t angles={1000000,0,0};
        TeleportPlayer(ent,spots[from],angles);
        VectorClear(ps->velocity);
        Move_Reset(client);
        bench[client].teleported=1;bench[client].enterTime=ent->client->ps.persistant[PERS_SPAWN_COUNT];bench[client].since=level.time;
        VectorCopy(spots[from],bench[client].from);s->goalTime=level.time;
        trap->Print("[FFABENCH] START level=%d client=%d step=%d from=%d to=%d\n",level.time,client,bench[client].step,from,to);
        return;
    }
    VectorCopy(spots[to],goal);
    {
        const char *end=NULL;
        if(Distance(ps->origin,goal)<=FFA_REACHED)end="reached";
        else if(level.time-bench[client].since>=timeout)end="timeout";
        else if(s->goalSet && NoPath(client,s))end="no_path";
        if(end) {
            if(!strcmp(end,"reached"))bench[client].reached++;else bench[client].failed++;
            trap->Print("[FFABENCH] CASE level=%d client=%d step=%d from=%d to=%d end=%s ms=%d chord=%.0f reached=%d failed=%d\n",
                level.time,client,bench[client].step,from,to,end,level.time-bench[client].since,Distance(bench[client].from,goal),
                bench[client].reached,bench[client].failed);
            bench[client].step++;bench[client].since=level.time;VectorCopy(ps->origin,bench[client].from);
            to=BenchTourSpot(client,bench[client].step+1,n);VectorCopy(spots[to],goal);
            s->goalSet=0;
        }
    }
    if(!s->goalSet) {VectorCopy(goal,s->goal);s->goalSet=1;s->goalTime=level.time;}
    bot2_states[client].targetEntNum=-1;
    VectorCopy(s->goal,bot2_states[client].macroTargetOrigin);
    Bot2_ExecuteMovement(client,cmd,s->goal);
    Move_GuestRawCommand(client,cmd);
    cmd->buttons&=~(BUTTON_ATTACK|BUTTON_ALT_ATTACK|BUTTON_FORCEPOWER);
    if(cmd->generic_cmd!=GENCMD_FORCE_SPEED)cmd->generic_cmd=0;
    if(ps->stats[STAT_WEAPONS]&(1<<WP_ROCKET_LAUNCHER))cmd->weapon=WP_ROCKET_LAUNCHER;
}

static void FFACommand(int clientNum,int time,usercmd_t *cmd) {
    gentity_t *ent=&g_entities[clientNum],*o=NULL;playerState_t *ps=&ent->client->ps;ffaState_t *s=&ffa[clientNum];int axis,visible;
    float retarget=CvarF("bot_ffaRetarget",256);
    memset(cmd,0,sizeof(*cmd));cmd->serverTime=time;cmd->weapon=ps->weapon;
    for(axis=0;axis<3;axis++)cmd->angles[axis]=ANGLE2SHORT(ps->viewangles[axis])-ps->delta_angles[axis];
    if(ent->health<=0) {
        // Native respawn input; the next life starts with no target.
        Bot2_ClearState(clientNum);s->target=-1;s->goalSet=s->groundSet=s->visibleSince=s->pocketSince=0;
        cmd->buttons=BUTTON_ATTACK;return;
    }
    if(s->enterTime!=ent->client->pers.enterTime || !s->nextReport) {
        memset(s,0,sizeof(*s));s->target=-1;s->enterTime=ent->client->pers.enterTime;s->nextReport=level.time+FFA_REPORT_MS;
    }
    if(ps->stats[STAT_WEAPONS]&(1<<WP_ROCKET_LAUNCHER))cmd->weapon=WP_ROCKET_LAUNCHER;
    if(CvarF("bot_ffaBench",0)) {BenchCommand(ent,s,cmd);return;}
    ChooseTarget(ent,s);
    if(s->target>=0)s->pocketSince=0;   // isolation is timed only while alone, from the last target lost
    if(s->target<0 && s->combat)CombatEnd(clientNum,s,"no_target");
    if(s->target<0) {
        // No reachable opponent: walk the deathmatch spawns in turn, from a
        // different one per client.
        vec3_t spots[FFA_MAX_ROAM];int n=RoamSpots(spots),mine=ClientComponent(clientNum),k;
        // A pocket (bot_ffaPocketCells, default 256 cells) with no opponent in it: no way out on the graph. /kill
        // after FFA_POCKET_MS, as a human would.
        if(mine>=0 && Graph_ComponentSize(mine)<CvarF("bot_ffaPocketCells",256)) {
            if(!s->pocketSince)s->pocketSince=level.time;
            else if(level.time-s->pocketSince>=FFA_POCKET_MS) {
                trap->Print("[FFA] POCKET_KILL level=%d client=%d x=%.0f y=%.0f z=%.0f component=%d size=%d\n",level.time,clientNum,
                    ps->origin[0],ps->origin[1],ps->origin[2],mine,Graph_ComponentSize(mine));
                s->pocketSince=0;G_Kill(ent);return;
            }
        } else s->pocketSince=0;
        if(!n)return;
        if(!s->roaming) {s->roaming=1;s->roamIndex=clientNum%n;s->goalSet=0;}
        if(s->goalSet && (Distance(ps->origin,s->goal)<=FFA_REACHED || NoPath(clientNum,s))) {
            if(NoPath(clientNum,s))s->roamNoPath++;
            s->roamIndex=(s->roamIndex+1)%n;s->goalSet=0;
        }
        // The next spot in this hunter's component.
        for(k=0;!s->goalSet && k<n && (Distance(ps->origin,spots[s->roamIndex%n])<=2*FFA_REACHED ||
            (mine>=0 && Graph_Component(Move_RootCell(spots[s->roamIndex%n]))!=mine));k++)
            s->roamIndex=(s->roamIndex+1)%n;
        if(!s->goalSet && k==n)return;   // none: stand (the pocket rule above ends it)
        if(!s->goalSet) {
            VectorCopy(spots[s->roamIndex%n],s->goal);s->goalSet=1;s->goalTime=level.time;
            trap->Print("[FFA] ROAM level=%d client=%d spot=%d goal=%.0f,%.0f,%.0f no_path=%d\n",level.time,clientNum,s->roamIndex,
                s->goal[0],s->goal[1],s->goal[2],s->roamNoPath);
        }
        bot2_states[clientNum].targetEntNum=-1;
        VectorCopy(s->goal,bot2_states[clientNum].macroTargetOrigin);
        Bot2_ExecuteMovement(clientNum,cmd,s->goal);
        Move_GuestRawCommand(clientNum,cmd);
        cmd->buttons&=~(BUTTON_ATTACK|BUTTON_ALT_ATTACK|BUTTON_FORCEPOWER);
        if(cmd->generic_cmd!=GENCMD_FORCE_SPEED)cmd->generic_cmd=0;
        if(ps->stats[STAT_WEAPONS]&(1<<WP_ROCKET_LAUNCHER))cmd->weapon=WP_ROCKET_LAUNCHER;
        return;
    }
    o=&g_entities[s->target];
    if(s->goalSet && NoPath(clientNum,s)) {
        s->unreach[s->target]=level.time+FFA_UNREACH_MS;
        trap->Print("[FFA] UNREACHABLE level=%d client=%d target=%d distance=%.0f\n",level.time,clientNum,s->target,
            Distance(ps->origin,o->client->ps.origin));
        s->target=-1;s->goalSet=0;
        return;
    }
    if(o->client->ps.groundEntityNum!=ENTITYNUM_NONE || !s->groundSet) {VectorCopy(o->client->ps.origin,s->lastGround);s->groundSet=1;}
    visible=InSight(ent,o);
    if(visible)s->lastSeen=level.time;
    if(CvarF("bot_ffaCombat",1)) {
        float dx=o->client->ps.origin[0]-ps->origin[0],dy=o->client->ps.origin[1]-ps->origin[1],d2=sqrtf(dx*dx+dy*dy);
        float standoff=CvarF("bot_ffaStandoff",800);
        if(s->combat && !visible && level.time-s->lastSeen>=FFA_COMBAT_LOST_MS)CombatEnd(clientNum,s,"lost");
        else if(s->combat && d2>standoff+200)CombatEnd(clientNum,s,"far");
        else if(!s->combat && visible && d2<standoff && level.time>=s->combatOffUntil) {
            // The planner's path and its searches end here; the chase after combat starts them afresh.
            Move_Reset(clientNum);
            s->combat=1;s->combatSince=level.time;s->combatEnters++;s->goalSet=0;s->circling=0;s->combatSlowSince=0;s->combatHoldSince=0;
            s->combatFlipAt=level.time+Q_irand(FFA_FLIP_MIN,FFA_FLIP_MAX);
            trap->Print("[FFA] COMBAT level=%d client=%d target=%d distance=%.0f enters=%d\n",level.time,clientNum,s->target,d2,s->combatEnters);
        }
        if(s->combat && !CombatMove(ent,s,o,cmd)) {
            CombatEnd(clientNum,s,"no_heading");s->combatOffUntil=level.time+FFA_COMBAT_REST_MS;
            memset(cmd,0,sizeof(*cmd));cmd->serverTime=time;cmd->weapon=ps->weapon;
            for(axis=0;axis<3;axis++)cmd->angles[axis]=ANGLE2SHORT(ps->viewangles[axis])-ps->delta_angles[axis];
        }
        if(s->combat) {
            {
                int applied=0;
                Move_GuestRawCommand(clientNum,cmd);
                if(ps->stats[STAT_WEAPONS]&(1<<WP_ROCKET_LAUNCHER))cmd->weapon=WP_ROCKET_LAUNCHER;
                if(!visible)s->visibleSince=0;
                else {
                    if(!s->visibleSince)s->visibleSince=level.time;
                    if(CvarF("bot_ffaFire",1))applied=Shoot(ent,s,o,cmd,1);
                }
                // Not aiming this frame: the view stays where it was, the keys turned to keep the heading.
                if(!applied)AimView(ent,ps->viewangles,cmd,1);
                goto report;
            }
        }
    }
    {
        // bot_ffaCombat 0: in sight within bot_ffaStandoff (default 800 u), circle the opponent at bot_ffaOrbit (default 500 u)
        // instead of running into it, where no rocket can be fired. The goal is the graph cell
        // FFA_ORBIT_STEP degrees further round the circle, so the opponent stays within the 89 degrees of a
        // grounded travel direction the aim may turn to (AimView).
        float dx=ps->origin[0]-s->lastGround[0],dy=ps->origin[1]-s->lastGround[1],d2=sqrtf(dx*dx+dy*dy);
        int circle=visible && d2<CvarF("bot_ffaStandoff",800);
        if(circle && (!s->circling || !s->goalSet || Distance(s->lastGround,s->circleAt)>=retarget ||
                      Distance(ps->origin,s->goal)<=FFA_REACHED)) {
            float orbit=CvarF("bot_ffaOrbit",500),bearing=atan2f(dy,dx),a;vec3_t p;int cell,tries;
            const graphCell_t *c=NULL;
            if(!s->orbitSide)s->orbitSide=(clientNum&1)?1:-1;
            for(tries=0;tries<2 && !c;tries++) {
                a=bearing+s->orbitSide*FFA_ORBIT_STEP*(float)M_PI/180;
                p[0]=s->lastGround[0]+orbit*cosf(a);p[1]=s->lastGround[1]+orbit*sinf(a);p[2]=s->lastGround[2];
                cell=Graph_Nearest(p,192,128);
                if(cell>=0 && (ClientComponent(clientNum)<0 || Graph_Component(cell)==ClientComponent(clientNum)))c=Graph_Cell(cell);
                else s->orbitSide=-s->orbitSide;   // no floor that way: the other way round
            }
            if(c) {
                s->goal[0]=c->ix*(float)GRAPH_GRID;s->goal[1]=c->iy*(float)GRAPH_GRID;s->goal[2]=c->z;
                s->goalSet=1;s->goalTime=level.time;s->circling=1;s->circles++;VectorCopy(s->lastGround,s->circleAt);
            } else circle=0;
        } else if(circle && s->circling)circle=1;
        if(!circle) {
            if(s->circling) {s->circling=0;s->goalSet=0;}
            // bot_ffaRetargetFrac (default 0): a far target's goal held longer, by this share of the distance to it.
            // At 0.25 goal changes fell 344 -> 188 with no fall in the chase's cost (records/2026-12-04-ffa-milestone.md).
            float hold=max(retarget,CvarF("bot_ffaRetargetFrac",0)*Distance(ps->origin,s->lastGround));
            if(!s->goalSet || Distance(s->lastGround,s->goal)>=hold || Distance(ps->origin,s->goal)<=FFA_REACHED) {
                if(s->goalSet && Distance(s->lastGround,s->goal)>1)s->retargets++;
                VectorCopy(s->lastGround,s->goal);s->goalSet=1;s->goalTime=level.time;
            }
        }
    }
    bot2_states[clientNum].targetEntNum=s->target;
    VectorCopy(s->goal,bot2_states[clientNum].macroTargetOrigin);
    Bot2_ExecuteMovement(clientNum,cmd,s->goal);
    Move_GuestRawCommand(clientNum,cmd);
    cmd->buttons&=~(BUTTON_ATTACK|BUTTON_ALT_ATTACK|BUTTON_FORCEPOWER);
    if(cmd->generic_cmd!=GENCMD_FORCE_SPEED)cmd->generic_cmd=0;
    if(ps->stats[STAT_WEAPONS]&(1<<WP_ROCKET_LAUNCHER))cmd->weapon=WP_ROCKET_LAUNCHER;
    if(!visible)s->visibleSince=0;
    else {
        if(!s->visibleSince)s->visibleSince=level.time;
        if(CvarF("bot_ffaFire",1))Shoot(ent,s,o,cmd,0);
    }
report:
    if(level.time>=s->nextReport) {
        s->nextReport=level.time+FFA_REPORT_MS;
        if(s->target<0 || !o)return;
        trap->Print("[FFA] STATE level=%d client=%d x=%.0f y=%.0f z=%.0f speed=%.0f target=%d distance=%.0f visible=%d shots=%d "
            "switches=%d retargets=%d circles=%d held=%d blocked=%d near_burst=%d surfaces=%d stucks=%d combat=%d combat_ms=%d enters=%d flips=%d hazards=%d hops=%d holds=%d score=%d\n",
            level.time,clientNum,ps->origin[0],ps->origin[1],ps->origin[2],
            sqrtf(ps->velocity[0]*ps->velocity[0]+ps->velocity[1]*ps->velocity[1]),s->target,Distance(ps->origin,o->client->ps.origin),
            visible,s->shots,s->switches,s->retargets,s->circles,s->held,s->blocked,s->nearBurst,s->surfaces,s->stucks,s->combat,
            s->combatMs+(s->combat?level.time-s->combatSince:0),s->combatEnters,s->combatSideFlips,s->combatHazards,s->combatHops,s->combatHolds,
            ps->persistant[PERS_SCORE]);
    }
}

// After FFA_UNDER_MS with its head under water a hunter swims up until its head is out: the planner walks the floors
// of pools as ground, and in s16 (records/2026-12-04-ffa-milestone.md) five hunters drowned there. Each time up resets
// the air clock (g_active.c P_WorldEffects); the hunter sinks back to its path between breaths. An ascent that has
// not risen after 2 s prints [FFA] SINK with what pmove sees. Jump alone does not swim: PM_CmdScale leaves upmove out
// (bg_pmove.c), so with no forward or side key PM_WaterMove takes its no-input branch and sinks at -60 u/s (s17, s20
// SINK lines); the ascent adds the least forward key, which scales the climb to full swim speed.
static void FFASurface(gentity_t *ent,ffaState_t *s,usercmd_t *cmd) {
    playerState_t *ps=&ent->client->ps;
    int under=ent->health>0 && ent->waterlevel>=3 && ent->client->airOutTime-level.time<12000-FFA_UNDER_MS;
    if(under && !s->surfacing) {
        s->surfaces++;s->surfaceSince=level.time;s->surfaceZ=ps->origin[2];
        trap->Print("[FFA] SURFACE level=%d client=%d x=%.0f y=%.0f z=%.0f surfaces=%d\n",level.time,ent->s.number,
            ps->origin[0],ps->origin[1],ps->origin[2],s->surfaces);
    }
    s->surfacing=under || (s->surfacing && ent->health>0 && ent->waterlevel>=3);
    if(s->surfacing && s->surfaceSince && level.time-s->surfaceSince>=2000) {
        if(ps->origin[2]-s->surfaceZ<16)
            trap->Print("[FFA] SINK level=%d client=%d z=%.0f vz=%.0f speed=%d basespeed=%d pm_flags=0x%x pm_type=%d hand=%d legs=%d water=%d\n",
                level.time,ent->s.number,ps->origin[2],ps->velocity[2],ps->speed,ps->basespeed,ps->pm_flags,ps->pm_type,
                ps->forceHandExtend,ps->legsAnim,ent->waterlevel);
        s->surfaceSince=0;
    }
    if(s->surfacing) {
        cmd->upmove=127;
        if(!cmd->forwardmove && !cmd->rightmove)cmd->forwardmove=1;
    }
}

// A hunter that has not got further than FFA_STUCK_RADIUS across from where it stood for FFA_STUCK_MS is stuck: the
// walk can hold at a corridor refusal (bot2_move.c, the Kejim pit rule) while the replan returns the same path, and a
// hunter bobbing in a pool goes nowhere either. In s18a all four hunters stood like that for the last 400 of 600 s,
// two pairs each chasing the other. Combat counts too: in s20 two hunters 100 u apart, too close to fire, entered
// combat, found no heading and rested, over and over for 80 s. The first strike ends combat and passes over the
// target as unreachable (as NoPath does), the next moves on to the next roam spot, and the FFA_STUCK_KILLS-th /kills,
// as a human would.
static void FFAStuck(gentity_t *ent,ffaState_t *s) {
    playerState_t *ps=&ent->client->ps;float dx=ps->origin[0]-s->stuckAt[0],dy=ps->origin[1]-s->stuckAt[1];
    if(ent->health<=0 || !s->stuckSince || dx*dx+dy*dy>FFA_STUCK_RADIUS*FFA_STUCK_RADIUS) {
        VectorCopy(ps->origin,s->stuckAt);s->stuckSince=level.time;
        if(ent->health<=0 || dx*dx+dy*dy>FFA_STUCK_RADIUS*FFA_STUCK_RADIUS)s->stuckStrikes=0;
        return;
    }
    if(level.time-s->stuckSince<FFA_STUCK_MS)return;
    s->stuckSince=level.time;s->stuckStrikes++;s->stucks++;
    trap->Print("[FFA] STUCK level=%d client=%d x=%.0f y=%.0f z=%.0f target=%d roaming=%d strike=%d stucks=%d\n",level.time,ent->s.number,
        ps->origin[0],ps->origin[1],ps->origin[2],s->target,s->roaming,s->stuckStrikes,s->stucks);
    if(s->stuckStrikes>=FFA_STUCK_KILLS) {s->stuckStrikes=0;G_Kill(ent);return;}
    if(s->combat)CombatEnd(ent->s.number,s,"stuck");
    if(s->target>=0) {s->unreach[s->target]=level.time+FFA_UNREACH_MS;s->target=-1;}
    else if(s->roaming)s->roamIndex++;
    s->goalSet=0;
    Move_Reset(ent->s.number);
}

void Bot2_FFACommand(int clientNum,int time,usercmd_t *cmd) {
    FFACommand(clientNum,time,cmd);
    FFASurface(&g_entities[clientNum],&ffa[clientNum],cmd);
    if(!CvarF("bot_ffaBench",0))FFAStuck(&g_entities[clientNum],&ffa[clientNum]);
}

// A hunter's rocket bursting (g_missile.c G_MissileImpact, g_weapon.c RocketDie), with bot_ffaLog: how ("impact", or
// "shot" when a hit destroyed it), what it hit or what destroyed it, its age (a primary rocket lives 30000 ms,
// WP_FireRocket) and its distance from its owner. Says what killed a hunter with its own rocket.
void Bot2_FFARocketBurst(gentity_t *m,int other,const char *how) {
    gentity_t *owner;
    if(!m || m->s.weapon!=WP_ROCKET_LAUNCHER || m->r.ownerNum<0 || m->r.ownerNum>=MAX_CLIENTS)return;
    owner=&g_entities[m->r.ownerNum];
    if(!owner->client || !Bot2_FFAIs(m->r.ownerNum) || !(trap->Cvar_VariableIntegerValue("bot_ffaLog")&1))return;
    trap->Print("[FFA] BURST level=%d client=%d how=%s other=%d other_class=%s age_ms=%d owner_distance=%.0f\n",level.time,m->r.ownerNum,how,
        other,other>=0 && other<ENTITYNUM_MAX_NORMAL && g_entities[other].classname?g_entities[other].classname:"-",
        30000-(m->nextthink-level.time),Distance(m->r.currentOrigin,owner->client->ps.origin));
}
