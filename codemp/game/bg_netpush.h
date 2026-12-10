// bg_netpush.h -- scheduled pushes (netcode design, Layer G), shared by the game module and cgame.
//
// A push the server schedules is applied, on both ends, on the first command whose time reaches the scheduled time T:
// the command where ps->commandTime < T <= cmd->serverTime. The server marks each push it has applied (or dropped)
// in ps->persistant[PERS_NETPUSH] with the push's id, so a client never applies a push its snapshot already holds.
#pragma once

#define PERS_NETPUSH		15			// the last scheduled push applied or dropped (ids 1..32767, then wrap)
#define NETPUSH_MAX_ID		32767

// the push's velocity and its knockback timer, as G_Damage applies them
void BG_NetPushApply( playerState_t *ps, const vec3_t kvel, int pmTime );
// true when push id is at or before the one ps marks as applied (ids wrap)
qboolean BG_NetPushDone( const playerState_t *ps, int id );
