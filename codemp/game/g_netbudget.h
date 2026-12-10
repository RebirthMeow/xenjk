// g_netbudget.h -- the command budget (netcode design, Layer H): a human's movement commands are
// queued and run no faster than game time allows, so a connection that stalls and then bursts cannot move its player
// across a room in one server frame. Off unless g_netBudget is set. Hooks: G_NetBudgetInit in G_InitGame,
// G_NetBudgetThink for each command the engine hands the game, G_NetBudgetFrame at the top of G_RunClient.
#pragma once
void G_NetBudgetInit( void );
void G_NetBudgetTable( void );
// a command arrived from the engine for this client: qtrue when the budget took it (queued, and run if allowed);
// qfalse when the rule does not apply and the caller runs it the stock way (ClientThink)
qboolean G_NetBudgetThink( int clientNum );
// once per server frame for each client: runs what the frame's new credit allows, and the lab's per-frame figures
void G_NetBudgetFrame( gentity_t *ent );
// qtrue while commands wait in this client's queue (the forced-update path must not jump past them)
qboolean G_NetBudgetHolding( const gentity_t *ent );
