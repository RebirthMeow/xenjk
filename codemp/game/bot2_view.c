// ==============================================================================
// bot2_view.c - the human view (bot_viewHuman, default 0).
//
// A Bot2 bot's view was whatever its last writer wanted: the walk steers by turning 360 deg/s one way and back, the
// aim takes the view and hands it back between shots, and its error is redrawn every command. Against 12 Kejim pug
// demos that is 46-177 changes of direction of 5 degrees or more a minute (people 0-5) and 4-18 turns of 90 degrees
// within one command (people none); records/2026-12-22-human-view.md.
//
// The movement and the aim keep the view they ask for: it is in the playerState while they run and while Pmove runs
// their command, so the bot moves exactly as it would have. The hop searches prepared ahead need that to the last
// bit: a first version sent keys turned to the new view, a quarter degree off at most, and every one was refused.
// After Pmove the playerState gets the view of a hand on a mouse, a spring that follows the asked one; shots, throws,
// the demo and everyone else see that. A shot, a throw or a mine waits until it is there.
// ==============================================================================

#include "g_local.h"
#include "ai_main.h"
#include "ai_bot2.h"
#include "ai_bot2_internal.h"
#include "bot2_aim.h"
#include "bot2_defender.h"
#include "bot2_move.h"
#include "bot2_ticklog.h"
#include "bot2_view.h"

#define VIEW_STEP 0.004f          // s, the spring's own step
// Measured on 20 minutes to an hour each of three players as chase on Kejim: a 60-120 degree flick peaks
// at 580-680 deg/s (a tenth of them at 960-1190) in about 200 ms, one past 120 at 880-1080 (1340-1600) in about 240.
#define VIEW_MOVE_RATE 18.0f      // 1/s, the spring following the movement: a 90 degree turn peaks near 600 deg/s
#define VIEW_AIM_RATE 30.0f       // 1/s, at a target
#define VIEW_ERROR_RATE 12.0f     // 1/s, the aim's error, which the aim redraws every command
#define VIEW_CAP 1600.0f          // deg/s
#define VIEW_PACE 0.25f           // how much one turn's quickness differs from the next (log scale)
#define VIEW_FOLLOW 400.0f        // deg/s: a faster change of the wanted view is a new target, not one to match speed with
#define VIEW_REST 2.5f            // degrees: a resting hand stays until the path is VIEW_WAKE off
#define VIEW_WAKE 5.0f
#define VIEW_PITCH 13.0f          // degrees down while running (people's median is 10-18)
// In a hop chasers swing the view 28-35 degrees (median; a quarter of their hops 51-58 or more); all of the strafe's swing is 46 and 62.
#define VIEW_SWAY 0.5f            // the share of the strafe's own view swing about its way that shows
#define VIEW_GAZE_MS 1500         // keeps looking at the target this long after it last aimed at it
#define VIEW_HOLD_MS 250          // bot_aimFromView: stays on the target when the movement takes the view this briefly
#define VIEW_THROW_MS 300         // a throw waits at most this long for the view

typedef struct {
    int active,time,rest,had,aimedTime,gazing,throwCmd,throwTime;
    float asked[2],was[2];        // PITCH, YAW: the view the movement and the aim work with, and the one before it
    float pace;                   // this turn's quickness
    int turns,dir,turned;         // dir: the legs' direction as Pmove left it, when AfterPmove replaced it
    float pos[2],vel[2],want[2];  // the hand, without the aim's error
    float err[2],errVel[2];
    float sent[2],kept[2],gap;
    float throwAt[2];
    const char *look;
} humanView_t;
static humanView_t views[MAX_CLIENTS];

static float Cvar(const char *name,float fallback) {
    char text[32];
    trap->Cvar_VariableStringBuffer(name,text,sizeof(text));
    return text[0]?(float)atof(text):fallback;
}

// A critically damped spring to `want`, which itself moves at `rate`.
static void Spring(float *pos,float *vel,float want,float rate,float omega,float dt) {
    int i,n=max(1,(int)(dt/VIEW_STEP+.5f));float h=dt/n;
    want-=rate*dt;   // where it was at the start of the step
    for(i=0;i<n;i++) {
        want+=rate*h;
        *vel+=h*(omega*omega*AngleNormalize180(want-*pos)+2*omega*(rate-*vel));
        *vel=Com_Clamp(-VIEW_CAP,VIEW_CAP,*vel);
        *pos=AngleNormalize180(*pos+h**vel);
    }
}

static void Sync(humanView_t *v,const vec3_t view) {
    int a;
    for(a=0;a<2;a++) {v->asked[a]=v->pos[a]=v->want[a]=v->sent[a]=view[a];v->vel[a]=v->err[a]=v->errVel[a]=0;}
    v->rest=v->had=v->gazing=v->turned=0;v->throwCmd=0;v->active=1;
}

void Bot2_ViewBegin(int client) {
    humanView_t *v=&views[client];playerState_t *ps=&g_entities[client].client->ps;
    if(!trap->Cvar_VariableIntegerValue("bot_viewHuman") || g_entities[client].health<=0) {v->active=0;return;}
    // A spawn, a teleport or an animation that holds the view: start from what it is.
    if(!v->active || level.time-v->time>200 || fabsf(AngleDelta(ps->viewangles[YAW],v->sent[YAW]))>1 ||
       fabsf(AngleDelta(ps->viewangles[PITCH],v->sent[PITCH]))>1)Sync(v,ps->viewangles);
    v->kept[PITCH]=ps->viewangles[PITCH];v->kept[YAW]=ps->viewangles[YAW];
    ps->viewangles[PITCH]=v->asked[PITCH];ps->viewangles[YAW]=v->asked[YAW];
    if(v->turned)ps->movementDir=v->dir;
    v->turned=0;
}

// The Pmove boundary: a hop's search runs from the view the command was made from, and its commit writes that hop's
// first command over the one sent (Reissue in bot2_move.c). Pmove then runs the asked command as it is.
void Bot2_ViewBeforeSearch(gentity_t *ent) {
    humanView_t *v=&views[ent->s.number];
    if(!v->active || v->time!=level.time)return;
    ent->client->ps.viewangles[PITCH]=v->was[PITCH];ent->client->ps.viewangles[YAW]=v->was[YAW];
}

void Bot2_ViewBeforePmove(gentity_t *ent,const usercmd_t *cmd) {
    humanView_t *v=&views[ent->s.number];int a;
    if(!v->active || v->time!=level.time)return;
    for(a=0;a<2;a++)v->asked[a]=AngleNormalize180(SHORT2ANGLE((short)(cmd->angles[a]+ent->client->ps.delta_angles[a])));
}

// After Pmove, before its events fire: from here the bot looks where the hand is.
void Bot2_ViewAfterPmove(gentity_t *ent,const usercmd_t *cmd) {
    humanView_t *v=&views[ent->s.number];playerState_t *ps=&ent->client->ps;
    if(!v->active || v->time!=level.time)return;
    // Pmove turned it itself (a wall run, a knockdown): that is the view.
    if(fabsf(AngleDelta(ps->viewangles[YAW],v->asked[YAW]))>1 || fabsf(AngleDelta(ps->viewangles[PITCH],v->asked[PITCH]))>1) {v->active=0;return;}
    ps->viewangles[PITCH]=v->sent[PITCH];ps->viewangles[YAW]=v->sent[YAW];
    // The legs are drawn turned from the view: eighths of a turn, counted to the left (PM_SetMovementDir).
    if(cmd->forwardmove || cmd->rightmove) {
        float wish=v->asked[YAW]-atan2f(cmd->rightmove,cmd->forwardmove)*180/(float)M_PI;
        v->dir=ps->movementDir;v->turned=1;
        ps->movementDir=((int)floorf(AngleNormalize180(wish-v->sent[YAW])/45+.5f)+8)&7;
    }
}

void Bot2_ViewEnd(int client,usercmd_t *cmd) {
    humanView_t *v=&views[client];gentity_t *self=&g_entities[client],*foe=NULL;playerState_t *ps=&self->client->ps;
    bot2_tickLayer_t l;vec3_t center,error;float raw[2],dt,rate[2]={0,0},omega=VIEW_MOVE_RATE,left,wish=0,dist=0,speed;
    int a,aimed,moving,keys;bot2_tickMove_t m;
    if(!v->active)return;
    ps->viewangles[PITCH]=v->kept[PITCH];ps->viewangles[YAW]=v->kept[YAW];
    if(self->health<=0) {v->active=0;return;}
    dt=Com_Clamp(.001f,.1f,(level.time-v->time)*.001f);v->time=level.time;
    for(a=0;a<2;a++)raw[a]=AngleNormalize180(SHORT2ANGLE((short)(cmd->angles[a]+ps->delta_angles[a])));
    v->was[PITCH]=v->asked[PITCH];v->was[YAW]=v->asked[YAW];v->asked[PITCH]=raw[PITCH];v->asked[YAW]=raw[YAW];
    memset(&l,0,sizeof(l));l.target=-1;
    if(!Bot2_DefenderTick(client,&l)) {Bot2_RunnerTick(client,&l);l.seen=l.target>=0;}
    if(l.target>=0 && l.target<level.maxclients && g_entities[l.target].client && g_entities[l.target].health>0)foe=&g_entities[l.target];
    if(foe)dist=Distance(ps->origin,foe->client->ps.origin);
    keys=cmd->forwardmove || cmd->rightmove;memset(&m,0,sizeof(m));Move_Tick(client,&m);
    if(keys)wish=raw[YAW]-atan2f(cmd->rightmove,cmd->forwardmove)*180/(float)M_PI;
    speed=sqrtf(ps->velocity[0]*ps->velocity[0]+ps->velocity[1]*ps->velocity[1]);

    // What it looks at: the aim's own point, the target between shots, a throw's, or where it is going.
    VectorClear(error);VectorClear(center);
    aimed=Bot2_AimHumanCenter(client,center,error) && fabsf(AngleDelta(center[YAW]+error[YAW],raw[YAW]))<.1f &&
        fabsf(AngleDelta(center[PITCH]+error[PITCH],raw[PITCH]))<.1f;
    moving=!aimed && fabsf(raw[PITCH])<.02f;
    if(cmd->generic_cmd==GENCMD_FORCE_PULL || cmd->generic_cmd==GENCMD_FORCE_THROW) {
        v->throwCmd=cmd->generic_cmd;v->throwTime=level.time;v->throwAt[PITCH]=raw[PITCH];v->throwAt[YAW]=raw[YAW];cmd->generic_cmd=0;
    }
    if(aimed) {v->aimedTime=level.time;v->look="aim";omega=VIEW_AIM_RATE;}
    else if(v->throwCmd) {center[PITCH]=v->throwAt[PITCH];center[YAW]=v->throwAt[YAW];moving=0;v->look="throw";omega=VIEW_AIM_RATE;}
    else {
        int gaze=0;
        // bot_aimFromView: a landing or a run-up takes the view for a few commands. The look went after it, up to 100 degrees,
        // and the aim began again from there; people stay on the target.
        int hold=foe && l.seen && v->aimedTime && level.time-v->aimedTime<VIEW_HOLD_MS && ps->weapon!=WP_SABER && ps->weapon!=WP_MELEE &&
            ps->weapon!=WP_TRIP_MINE && trap->Cvar_VariableIntegerValue("bot_aimFromView");
        if((moving || hold) && foe && l.seen && dist<1500 && v->aimedTime && level.time-v->aimedTime<VIEW_GAZE_MS) {
            // Between shots people keep the target in view and run with the side keys; not with their back to the way.
            vec3_t to,at;
            VectorSubtract(foe->client->ps.origin,ps->origin,to);vectoangles(to,at);
            if(hold || !keys || fabsf(AngleDelta(at[YAW],wish))<(v->gazing?85:70)) {gaze=1;center[PITCH]=AngleNormalize180(at[PITCH]);center[YAW]=at[YAW];}
        }
        v->gazing=gaze;
        if(gaze) {moving=0;v->look="target";omega=.5f*(VIEW_MOVE_RATE+VIEW_AIM_RATE);}
        else {
            center[PITCH]=raw[PITCH];center[YAW]=raw[YAW];v->look=moving?"path":"idle";
            if(moving) {
                // The walk steers, and the strafe swings, by turning the view about its way; a person looks along the
                // way and lets the side keys do it. Knocked back or braking it keeps looking where it was.
                float way=atan2f(ps->velocity[1],ps->velocity[0])*180/(float)M_PI;
                if(m.knock || (speed>150 && keys && fabsf(AngleDelta(way,wish))>110))center[YAW]=v->want[YAW];
                else if(speed<=150 && v->turns && fabsf(AngleDelta(raw[YAW],v->want[YAW]))<60)center[YAW]=v->want[YAW];   // shuffling about
                else if(speed>150)center[YAW]=AngleNormalize180(way+VIEW_SWAY*Com_Clamp(-60,60,AngleDelta(raw[YAW],way)));
                center[PITCH]=VIEW_PITCH+3*sinf(level.time*.0007f+client*1.7f)+2*sinf(level.time*.0019f+client*2.9f);
            }
        }
    }
    if(v->had && !moving)for(a=0;a<2;a++) {
        rate[a]=AngleDelta(center[a],v->want[a])/dt;
        if(fabsf(rate[a])>VIEW_FOLLOW)rate[a]=0;
    }
    v->had=!moving;
    // A new turn: some are lazy, some snap.
    if(!v->pace || fabsf(AngleDelta(center[YAW],v->want[YAW]))>15 || fabsf(AngleDelta(center[PITCH],v->want[PITCH]))>15) {
        unsigned int h=(unsigned int)(level.time*2654435761u)^((unsigned int)client*40503u+(unsigned int)v->turns++*2246822519u);
        h^=h>>15;h*=2246822519u;h^=h>>13;
        v->pace=expf(VIEW_PACE*2*((h&0xffff)/32768.0f-1)*.87f);   // evenly spread over +-1.73 deviations
    }
    omega*=aimed?max(1,v->pace):v->pace;   // nobody is lazy about a shot
    for(a=0;a<2;a++)v->want[a]=center[a];
    left=max(fabsf(AngleDelta(center[YAW],v->pos[YAW])),fabsf(AngleDelta(center[PITCH],v->pos[PITCH])));
    if(!moving)v->rest=0;
    else if(v->rest)v->rest=left<VIEW_WAKE;
    else v->rest=left<VIEW_REST && fabsf(v->vel[YAW])<20 && fabsf(v->vel[PITCH])<20;
    for(a=0;a<2;a++) {
        if(v->rest)v->vel[a]=0;
        else Spring(&v->pos[a],&v->vel[a],center[a],rate[a],omega,dt);
        Spring(&v->err[a],&v->errVel[a],aimed?error[a]:0,0,VIEW_ERROR_RATE,dt);
    }
    v->pos[PITCH]=Com_Clamp(-85,85,v->pos[PITCH]);
    v->sent[PITCH]=Com_Clamp(-87,87,v->pos[PITCH]+v->err[PITCH]);v->sent[YAW]=AngleNormalize180(v->pos[YAW]+v->err[YAW]);
    left=max(fabsf(AngleDelta(center[YAW],v->pos[YAW])),fabsf(AngleDelta(center[PITCH],v->pos[PITCH])));

    // The trigger waits for the hand.
    if(v->throwCmd) {
        int power=v->throwCmd==GENCMD_FORCE_PULL?FP_PULL:FP_PUSH;
        if(left<(ps->fd.forcePowerLevel[power]>=FORCE_LEVEL_3?50:12) && !cmd->generic_cmd) {cmd->generic_cmd=v->throwCmd;v->throwCmd=0;}
        else if(level.time-v->throwTime>=VIEW_THROW_MS)v->throwCmd=0;
    }
    {
        float near=ps->weapon==WP_SABER || ps->weapon==WP_MELEE?30:ps->weapon==WP_TRIP_MINE?8:Cvar("bot_viewFireDeg",6);
        if(aimed && foe && dist>1)near=max(near,atan2f(12,dist)*180/(float)M_PI);   // the body's half width
        if(aimed && Bot2_DefenderAimExact(client)) {   // fires on the point itself
            near=1.5f;
            if(left<=near) {v->sent[PITCH]=Com_Clamp(-87,87,center[PITCH]);v->sent[YAW]=AngleNormalize180(center[YAW]);}
        }
        if(left>near || (aimed && !Bot2_AimInBand(client,v->sent[PITCH],.5f))) {
            if(ps->weaponstate!=WEAPON_CHARGING && ps->weaponstate!=WEAPON_CHARGING_ALT)cmd->buttons&=~(BUTTON_ATTACK|BUTTON_ALT_ATTACK);
            else cmd->buttons|=ps->weaponstate==WEAPON_CHARGING?BUTTON_ATTACK:BUTTON_ALT_ATTACK;   // a release would fire it
        }
    }
    v->gap=left;
}

int Bot2_ViewHand(int client,vec3_t view) {
    const humanView_t *v=&views[client];
    if(!v->active || level.time-v->time>200)return 0;
    view[PITCH]=v->pos[PITCH];view[YAW]=v->pos[YAW];view[ROLL]=0;
    return 1;
}

void Bot2_ViewTick(int client,float *yaw,float *pitch,float *gap,const char **look) {
    const humanView_t *v=&views[client];
    *yaw=v->active?v->sent[YAW]:0;*pitch=v->active?v->sent[PITCH]:0;*gap=v->active?v->gap:-1;*look=v->active && v->look?v->look:"-";
}
