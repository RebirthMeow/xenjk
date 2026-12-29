// ==============================================================================
// bot2_ticklog.c - the Bot2 tick log (bot_tickLog, default 0).
//
// The 4 Hz play log and the console's event lines left the frames between them to be guessed at from video: what a
// bot was doing, why it did not shoot, and whether the movement or the layer above it wrote the keys. This is one
// row a command (24 ms apart at 125 tick with bot_decideMs 25), state before the command as the play log's, in
// bot2-play/<time>-ticks.csv, written through the engine's buffered file. Diagnostic only: nothing reads it back.
// ==============================================================================

#include "g_local.h"
#include "ai_main.h"
#include "ai_bot2.h"
#include "ai_bot2_internal.h"
#include "bot2_defender.h"
#include "bot2_ticklog.h"
#include "bot2_view.h"

extern char *modNames[];   // g_combat.c
static fileHandle_t tickFile;
static int tickRefused;

int Bot2_TickLogOn(void) {return trap->Cvar_VariableIntegerValue("bot_tickLog")!=0;}

void Bot2_TickLogStop(void) {
    if(tickFile)trap->FS_Close(tickFile);
    tickFile=0;tickRefused=0;
}

static int TickOpen(void) {
    static const char header[]="t,client,team,role,job,over,goal_x,goal_y,goal_z,item,target,target_dist,target_hp,target_flag,target_powers,seen,seen_age,"
        "near,near_dist,shot,shot_why,engage_ms,aim_left,gun,mode,x,y,z,vx,vy,vz,speed,yaw,pitch,ground,hp,armor,force,powers,speed_ms,"
        "weapon,ammo,wstate,wtime,hand,flag,own_flag,enemy_flag,obj_x,obj_y,obj_z,plan,plan_id,stage,edge,event,why,braked,held,knock,path_left,"
        "mf,mr,mu,myaw,f,r,u,buttons,generic,cyaw,cpitch,cweapon,absorb,protect,vyaw,vpitch,view_gap,look\n";
    char path[MAX_QPATH];qtime_t now;
    if(tickFile)return 1;
    if(tickRefused)return 0;
    trap->RealTime(&now);
    Com_sprintf(path,sizeof(path),"bot2-play/%04d%02d%02d-%02d%02d%02d-%d-ticks.csv",now.tm_year+1900,now.tm_mon+1,now.tm_mday,
        now.tm_hour,now.tm_min,now.tm_sec,level.time);
    trap->FS_Open(path,&tickFile,FS_WRITE);
    if(!tickFile) {tickRefused=1;trap->Print("[TICKLOG] could not open %s\n",path);return 0;}
    trap->FS_Write(header,(int)strlen(header),tickFile);
    trap->Print("[TICKLOG] %s\n",path);
    return 1;
}

void Bot2_TickLog(int client,const usercmd_t *cmd) {
    gentity_t *ent,*target=NULL;playerState_t *ps;bot2_tickLayer_t l;bot2_tickMove_t m;char row[1400],flags[16];const char *absorb,*protect,*look;float shownYaw,shownPitch,viewGap;
    int i,near=-1,own,enemy;float nearDist=0,rel=0;
    if(client<0 || client>=MAX_CLIENTS || !Bot2_TickLogOn() || !TickOpen())return;
    ent=&g_entities[client];ps=&ent->client->ps;
    memset(&l,0,sizeof(l));memset(&m,0,sizeof(m));
    l.role=l.job=l.over=l.shot=l.shotWhy="-";l.item=l.target=l.seenAge=l.engageMs=-1;l.aimLeft=-1;
    m.plan=m.stage=m.event=m.why="-";
    if(!Bot2_DefenderTick(client,&l))Bot2_RunnerTick(client,&l);
    Move_Tick(client,&m);Bot2_PowerTick(client,&absorb,&protect);Bot2_ViewTick(client,&shownYaw,&shownPitch,&viewGap,&look);
    if(!m.rawSet) {m.rawF=cmd->forwardmove;m.rawR=cmd->rightmove;m.rawU=cmd->upmove;m.rawYaw=cmd->angles[YAW];}
    for(i=0;i<level.maxclients;i++) {
        gentity_t *o=&g_entities[i];float d;
        if(i==client || !o->inuse || !o->client || o->health<=0 || o->client->pers.connected!=CON_CONNECTED ||
           o->client->sess.sessionTeam==TEAM_SPECTATOR || OnSameTeam(ent,o))continue;
        d=Distance(ps->origin,o->client->ps.origin);
        if(near<0 || d<nearDist) {near=i;nearDist=d;}
    }
    if(l.target>=0 && l.target<MAX_CLIENTS && g_entities[l.target].client) {
        target=&g_entities[l.target];rel=Distance(ps->origin,target->client->ps.origin);
    }
    trap->GetConfigstring(CS_FLAGSTATUS,flags,sizeof(flags));
    own=ent->client->sess.sessionTeam==TEAM_RED?0:1;enemy=1-own;
    Com_sprintf(row,sizeof(row),"%d,%d,%d,%s,%s,%s,%.0f,%.0f,%.0f,%d,%d,%.0f,%d,%d,%d,%d,%d,%d,%.0f,%s,%s,%d,%.1f,%d,%d,"
        "%.1f,%.1f,%.1f,%.1f,%.1f,%.1f,%.0f,%.1f,%.1f,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,",
        level.time,client,ent->client->sess.sessionTeam,l.role,l.job,l.over,l.goal[0],l.goal[1],l.goal[2],l.item,l.target,rel,
        target?target->health:0,target?!!(target->client->ps.powerups[PW_REDFLAG] || target->client->ps.powerups[PW_BLUEFLAG]):0,
        target?target->client->ps.fd.forcePowersActive:0,l.seen,l.seenAge,near,nearDist,l.shot,l.shotWhy,l.engageMs,l.aimLeft,l.gun,l.mode,
        ps->origin[0],ps->origin[1],ps->origin[2],ps->velocity[0],ps->velocity[1],ps->velocity[2],
        sqrtf(ps->velocity[0]*ps->velocity[0]+ps->velocity[1]*ps->velocity[1]),ps->viewangles[YAW],ps->viewangles[PITCH],
        ps->groundEntityNum==ENTITYNUM_NONE?-1:ps->groundEntityNum,ent->health,ps->stats[STAT_ARMOR],ps->fd.forcePower,ps->fd.forcePowersActive,
        (ps->fd.forcePowersActive&(1<<FP_SPEED))?ps->fd.forcePowerDuration[FP_SPEED]-level.time:0,
        ps->weapon,ps->weapon>WP_NONE && ps->weapon<WP_NUM_WEAPONS?ps->ammo[weaponData[ps->weapon].ammoIndex]:0,ps->weaponstate,ps->weaponTime,
        ps->forceHandExtend,!!(ps->powerups[PW_REDFLAG] || ps->powerups[PW_BLUEFLAG]),flags[0]?flags[own]-'0':-1,flags[0]?flags[enemy]-'0':-1);
    trap->FS_Write(row,(int)strlen(row),tickFile);
    Com_sprintf(row,sizeof(row),"%.0f,%.0f,%.0f,%s,%d,%s,%d,%s,%s,%d,%d,%d,%d,%d,%d,%d,%.1f,%d,%d,%d,%d,%d,%.1f,%.1f,%d,%s,%s,%.1f,%.1f,%.1f,%s\n",
        m.objective[0],m.objective[1],m.objective[2],m.plan,m.planId,m.stage,m.edge,m.event,m.why,m.braked,m.held,m.knock,m.pathLeft,
        m.rawF,m.rawR,m.rawU,AngleNormalize180(SHORT2ANGLE(m.rawYaw+ps->delta_angles[YAW])),
        cmd->forwardmove,cmd->rightmove,cmd->upmove,cmd->buttons,cmd->generic_cmd,
        AngleNormalize180(SHORT2ANGLE(cmd->angles[YAW]+ps->delta_angles[YAW])),AngleNormalize180(SHORT2ANGLE(cmd->angles[PITCH]+ps->delta_angles[PITCH])),cmd->weapon,absorb,protect,shownYaw,shownPitch,viewGap,look);
    trap->FS_Write(row,(int)strlen(row),tickFile);
}

void Bot2_TickHurt(const gentity_t *targ,const gentity_t *attacker,int mod,int raw,int take,int armor) {
    if(!targ->client || targ->s.number>=MAX_CLIENTS || (take<=0 && armor<=0) || !Bot2_TickLogOn())return;
    trap->Print("[HURT] level=%d client=%d by=%d mod=%s raw=%d take=%d armor=%d health=%d powers=%d\n",level.time,targ->s.number,
        attacker && attacker->client?attacker->s.number:-1,mod>=0 && mod<MOD_MAX?modNames[mod]:"?",raw,take,armor,targ->health,targ->client->ps.fd.forcePowersActive);
}
