// g_netjournal.h -- the input journal (g_netjournal.c, MS-090): everything that reaches the game from outside, in
// arrival order, with a hash of every player after each frame.
#pragma once
void G_NetJournalInit( int levelTime, int seed );
void G_NetJournalShutdown( void );
void G_NetJournalFrameStart( int levelTime );
void G_NetJournalFrameEnd( void );
void G_NetJournalUsercmd( int clientNum, const usercmd_t *cmd );
void G_NetJournalConnect( int clientNum, qboolean firstTime, qboolean isBot );
void G_NetJournalUserinfo( int clientNum );
void G_NetJournalClient( int type, int clientNum );		// 'B' begin, 'D' disconnect
void G_NetJournalCommand( int clientNum );				// the current Argv; -1 for the server console
