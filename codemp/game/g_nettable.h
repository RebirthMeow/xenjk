// g_nettable.h -- the net announcement table, CS_NET_TABLE (g_nettable.c, Layer J). Hooks: G_NetTableInit in
// G_InitGame, G_NetTableFrame at the end of G_RunFrame, after the features' frames.
#pragma once
void G_NetTableInit( void );
void G_NetTableFrame( void );

// A feature publishes its own rows each frame (keys in bg_nettable.h); the table is written once a second when a value
// changed. A build without the feature never calls this, so it never announces it.
void G_NetTableSet( const char *key, const char *value );
void G_NetTableSetInt( const char *key, int value );
