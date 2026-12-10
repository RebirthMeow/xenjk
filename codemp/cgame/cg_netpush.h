// cg_netpush.h -- scheduled pushes, the client's half (cg_netpush.c). Hooks: CG_NetPushInit in CG_Init, "npush" in
// the server command table, CG_NetPushPredict before each Pmove of the prediction loop.
#pragma once
void CG_NetPushInit( void );
void CG_NetPush_f( void );
void CG_NetPushPredict( playerState_t *ps, const usercmd_t *cmd );
