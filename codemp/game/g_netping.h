// g_netping.h -- a true ping for lag compensation (g_netping.c). Hooks: G_NetPingInit in G_InitGame,
// G_NetPingFrame at the start of G_RunFrame,
// G_NetPingCommand in ClientThink, G_NetPingClear in ClientDisconnect.
#pragma once
void G_NetPingInit( void );
void G_NetPingFrame( void );
void G_NetPingCommand( gentity_t *ent, const usercmd_t *cmd );
void G_NetPingClear( int clientNum );

// a human's true ping, ms: how old their commands are on arrival, to the millisecond, less one server frame, averaged
// over the last 64. The stock ping until 8 commands have been seen. The missile credit and the hitscan rewind use it.
int G_NetPing( const gclient_t *cl );
