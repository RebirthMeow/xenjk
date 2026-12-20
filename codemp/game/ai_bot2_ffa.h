// ==============================================================================
// ai_bot2_ffa.h - Bot2 FFA hunters (ai_bot2_ffa.c).
// ==============================================================================
#ifndef __AI_BOT2_FFA_H__
#define __AI_BOT2_FFA_H__

// A Bot2 FFA hunter: a bot named Hunter<n>_v2 in a Free For All game.
qboolean Bot2_FFAIs(int clientNum);
// The hunter's one command per game frame (ai_bot2.c, Bot2_Think).
void Bot2_FFACommand(int clientNum, int time, usercmd_t *cmd);
// bot_ffaLoadout 1 (FFA only): every player spawns with the rocket launcher
// and 999 rockets (g_client.c, ClientSpawn), and a death drops nothing
// (g_combat.c, TossClientItems).
void Bot2_FFASpawnLoadout(gentity_t *ent);
qboolean Bot2_FFANoDrops(void);
void Bot2_FFARocketBurst(gentity_t *missile, int other, const char *how);

#endif
