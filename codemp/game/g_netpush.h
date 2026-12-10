// g_netpush.h -- scheduled pushes (g_netpush.c, netcode design Layer G). Hooks: G_NetPushInit in G_InitGame,
// G_NetPushClear in ClientDisconnect, G_NetPushSelf in G_Damage's knockback, G_NetPushThink before the player's Pmove.
#pragma once
void G_NetPushInit( void );
void G_NetPushClear( int clientNum );
void G_NetPushFrame( void );
// your own splash: schedules the push and returns true, or returns false for the stock push at once
qboolean G_NetPushSelf( gentity_t *ent, const vec3_t kvel, int knockback );
void G_NetPushThink( gentity_t *ent, usercmd_t *cmd );
