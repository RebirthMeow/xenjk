// ==============================================================================
// bot2_present.c - a bot that decides every few server frames, shown moving on every one.
//
// With bot_decideMs a Bot2 bot runs one command per decision step (24 ms at 125 tick) and stands still on the frames
// between, so the snapshots, demos and spectators of a 125 tick server show it stall and jump (records/2026-12-21).
// Running the command in slices across the step instead moves the bot out of phase with its own hop forecasts
// (records/2026-12-11-kejim-master-check.md, builds c to f).
//
// bot_smoothShow 1 (default 0) leaves the simulation alone and changes only what the engine reads between game
// calls: the origin, velocity and view a snapshot carries go evenly from the previous step's end to this one's over the
// step's frames. The picture is a step less one frame (16 ms) behind the game's own state, reaching it on the step's last
// frame. The real state is put back before the game module runs again (Bot2_PresentEnd, from every engine call in
// g_main.c that can touch a client), so no game code, forecast or hit test sees a shown one. The net history records
// the shown place (Bot2_PresentAt), since a rewound shot is judged against what the shooter was sent.
// ==============================================================================

#include "g_local.h"
#include "ai_bot2.h"
#include "bot2_present.h"

#define PRESENT_JUMP 96.0f   // units in one step: farther is a teleport or a respawn, shown at once

typedef struct {
    int commandTime;
    vec3_t origin,velocity,angles;
} presentPose_t;
typedef struct {
    int known,stepFrame,spawnCount,teleportBit,shown;
    presentPose_t from,to,at;
} present_t;
static present_t present[MAX_CLIENTS];
typedef struct {
    int used;
    presentPose_t real;
    vec3_t posBase,aposBase;
} presentSaved_t;
static presentSaved_t saved[MAX_CLIENTS];

static void PoseRead(const playerState_t *ps,presentPose_t *p) {
    p->commandTime=ps->commandTime;
    VectorCopy(ps->origin,p->origin);VectorCopy(ps->velocity,p->velocity);VectorCopy(ps->viewangles,p->angles);
}
static void PoseWrite(playerState_t *ps,const presentPose_t *p) {
    ps->commandTime=p->commandTime;
    VectorCopy(p->origin,ps->origin);VectorCopy(p->velocity,ps->velocity);VectorCopy(p->angles,ps->viewangles);
}

// Once a game frame, after ClientEndFrame: where each bot is to be shown.
void Bot2_PresentUpdate(void) {
    int i,k,frames=trap->Cvar_VariableIntegerValue("bot_smoothShow")>0?Bot2_DecisionFrames():1;
    for(i=0;i<level.maxclients && i<MAX_CLIENTS;i++) {
        gentity_t *ent=&g_entities[i];present_t *p=&present[i];const playerState_t *ps;float f;
        p->shown=0;
        if(frames<=1 || !ent->inuse || !ent->client || !(ent->r.svFlags&SVF_BOT) ||
           ent->client->pers.connected!=CON_CONNECTED || ent->client->sess.sessionTeam==TEAM_SPECTATOR ||
           ent->health<=0 || level.intermissiontime) {p->known=0;continue;}
        ps=&ent->client->ps;
        if(!p->known || p->spawnCount!=ps->persistant[PERS_SPAWN_COUNT] || p->teleportBit!=(ps->eFlags&EF_TELEPORT_BIT)) {
            PoseRead(ps,&p->to);p->from=p->to;p->stepFrame=frames;p->known=1;
            p->spawnCount=ps->persistant[PERS_SPAWN_COUNT];p->teleportBit=ps->eFlags&EF_TELEPORT_BIT;
            continue;
        }
        if(ps->commandTime!=p->to.commandTime) {
            // From where the last frame showed it, so a step cut short or held over leaves no jump.
            p->from=p->stepFrame<frames?p->at:p->to;
            PoseRead(ps,&p->to);p->stepFrame=1;
            if(Distance(p->from.origin,p->to.origin)>PRESENT_JUMP)p->stepFrame=frames;
        } else if(p->stepFrame<frames)p->stepFrame++;
        if(p->stepFrame>=frames)continue;   // the step's last frame, and any held past it: the real state
        f=(float)p->stepFrame/frames;
        p->at.commandTime=p->from.commandTime+(int)((p->to.commandTime-p->from.commandTime)*f+.5f);
        for(k=0;k<3;k++) {
            p->at.origin[k]=p->from.origin[k]+(p->to.origin[k]-p->from.origin[k])*f;
            p->at.velocity[k]=p->from.velocity[k]+(p->to.velocity[k]-p->from.velocity[k])*f;
            p->at.angles[k]=AngleNormalize180(p->from.angles[k]+AngleSubtract(p->to.angles[k],p->from.angles[k])*f);
        }
        p->shown=1;
    }
}

qboolean Bot2_PresentAt(int clientNum,vec3_t origin,float *yaw) {
    if(clientNum<0 || clientNum>=MAX_CLIENTS || !present[clientNum].shown)return qfalse;
    VectorCopy(present[clientNum].at.origin,origin);*yaw=present[clientNum].at.angles[YAW];
    return qtrue;
}

// The end of a game frame: the shown poses go where the engine builds snapshots from.
void Bot2_PresentBegin(void) {
    int i;
    for(i=0;i<level.maxclients && i<MAX_CLIENTS;i++) {
        gentity_t *ent=&g_entities[i];presentSaved_t *s=&saved[i];int bot=i;
        s->used=0;
        if(!ent->inuse || !ent->client)continue;
        // A spectator following a bot carries a copy of its state (SpectatorClientEndFrame).
        if(ent->client->ps.pm_flags&PMF_FOLLOW)bot=ent->client->ps.clientNum;
        if(bot<0 || bot>=MAX_CLIENTS || !present[bot].shown)continue;
        s->used=bot==i?1:2;
        PoseRead(&ent->client->ps,&s->real);PoseWrite(&ent->client->ps,&present[bot].at);
        if(bot!=i)continue;
        VectorCopy(ent->s.pos.trBase,s->posBase);VectorCopy(ent->s.apos.trBase,s->aposBase);
        if(ent->s.pos.trType==TR_INTERPOLATE)VectorCopy(present[i].at.origin,ent->s.pos.trBase);
        ent->s.apos.trBase[YAW]=present[i].at.angles[YAW];
    }
}

void Bot2_PresentEnd(void) {
    int i;
    for(i=0;i<MAX_CLIENTS;i++)if(saved[i].used) {
        gentity_t *ent=&g_entities[i];
        if(ent->client) {
            PoseWrite(&ent->client->ps,&saved[i].real);
            if(saved[i].used==1) {VectorCopy(saved[i].posBase,ent->s.pos.trBase);VectorCopy(saved[i].aposBase,ent->s.apos.trBase);}
        }
        saved[i].used=0;
    }
}
