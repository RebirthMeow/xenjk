// Bot2 tick log (bot2_ticklog.c): with bot_tickLog 1, one CSV row for every command of every Bot2 bot - what it knew,
// what it decided and why, and the command it sent. Read with tools/bot_lookup.py.
#ifndef BOT2_TICKLOG_H
#define BOT2_TICKLOG_H

// What the layer above the movement decided this frame. Strings are literals.
typedef struct {
    const char *role,*job,*over;   // the errand, and what replaced its movement (brace, melee, throw), "-" none
    float goal[3];                 // where the errand sends the movement
    int item;                      // the item it is after, -1 none
    int target,seen,seenAge;       // the enemy it fights (-1 none), in its sight now, ms since it last saw it (-1 never)
    const char *shot,*shotWhy;     // the shot decision (fired, or what held it), a weapon refusal's sub-reason
    int engageMs,gun,mode;         // ms it has been engaged (-1 not), the weapon and mode chosen
    float aimLeft;                 // degrees between its view and the aim, -1 not aiming
} bot2_tickLayer_t;

// What the movement did this frame.
typedef struct {
    const char *plan,*stage,*event,*why;   // the committed hop's kind and stage; the last event this tick and its reason
    int planId,edge,braked,held,knock,pathLeft;
    float objective[3];
    int rawSet,rawF,rawR,rawU,rawYaw;      // the movement's own command, before the layer above changed it
} bot2_tickMove_t;

int  Bot2_TickLogOn(void);
void Bot2_TickLog(int client,const usercmd_t *cmd);
void Bot2_TickLogStop(void);
// One HURT line for a client's damage, from G_Damage: raw is the damage asked for, take and armor what it cost.
void Bot2_TickHurt(const gentity_t *targ,const gentity_t *attacker,int mod,int raw,int take,int armor);
int  Bot2_DefenderTick(int client,bot2_tickLayer_t *out);   // bot2_defender.c
void Bot2_RunnerTick(int client,bot2_tickLayer_t *out);     // ai_bot2_objective.c
void Bot2_PowerTick(int client,const char **absorb,const char **protect);   // why absorb and protect did or did not go up
void Move_Tick(int client,bot2_tickMove_t *out);            // bot2_move.c

#endif
