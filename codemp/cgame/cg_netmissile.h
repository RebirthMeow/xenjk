// cg_netmissile.h -- your own rocket drawn the moment you fire (cg_netmissile.c, netcode design Layer F). Hooks:
// CG_NetMissileInit in CG_Init, CG_NetMissileFired after each Pmove of the prediction loop, CG_NetMissileSeen at the
// top of CG_Missile, CG_NetMissileDraw after the packet entities are added, CG_NetMissileExploded on missile impact
// events in CG_EntityEvent.
#pragma once
void CG_NetMissileInit( void );
void CG_NetMissileFired( const playerState_t *ps, int oldEventSequence );
qboolean CG_NetMissileSeen( centity_t *cent );
void CG_NetMissileDraw( void );
int CG_NetMissileDelay( void );
void CG_NetMissileDelay_f( void );	// the server command nmd: our delay, as the server works it out
qboolean CG_NetMissileExploded( const entityState_t *es, const vec3_t position );
// other players' straight missiles in the present (cg_netMissileAhead): CG_NetMissileAhead after a missile's lerp
// position, CG_NetMissileAheadEvents before the packet entities, CG_NetMissileAheadNew after them
qboolean CG_NetMissileAhead( centity_t *cent );
void CG_NetMissileAheadEvents( void );
void CG_NetMissileAheadNew( void );
void CG_AddMissileCopy( centity_t *cent );	// cg_ents.c: effects and CG_Missile for a copy of an entity
