// g_nethistory.h -- position and pose history for lag compensation (g_nethistory.c, NET-133). Hooks: G_NetHistoryInit
// in G_InitGame, G_NetHistoryFrame at the end of G_RunFrame, G_NetHistoryClear in ClientDisconnect.
#pragma once
void G_NetHistoryInit( void );
void G_NetHistoryFrame( void );
void G_NetHistoryClear( int clientNum );
