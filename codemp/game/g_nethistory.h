// g_nethistory.h -- position and pose history for lag compensation (g_nethistory.c, NET-133). Hooks: G_NetHistoryInit
// in G_InitGame, G_NetHistoryFrame at the end of G_RunFrame, G_NetHistoryClear in ClientDisconnect.
#pragma once
void G_NetHistoryInit( void );
void G_NetHistoryFrame( void );
void G_NetHistoryClear( int clientNum );

// Where a player was at a past time, for a rewind (g_netrewind.c): the origin and yaw lerped between the two frames
// around time, the box and the bones of the earlier one (posed at time, they give the pose then). Never crosses a
// respawn or a teleport: time is moved up to the first frame after one, and to the oldest frame kept. False when the
// player has no history. A frame recorded without a pose (no engine bone call, or too many bones) gives its box
// with pose NULL and poseBytes 0.
// viewer: the client whose shot or missile is being judged, or -1. With g_netRewindDrawn 1 and a viewer whose client
// draws other players pushed forward (cg_smoothClients), the origin is where that client drew the player at time.
typedef struct {
	int			time;			// the time used, after those limits
	vec3_t		origin, mins, maxs;
	float		yaw;
	const void	*pose;
	int			poseBytes;
	int			flags;			// 2: a guess (the player's commands had stopped)
} nhAt_t;
qboolean G_NetHistoryAt( int clientNum, int time, int viewer, nhAt_t *out );
qboolean G_NetHistoryOn( void );
