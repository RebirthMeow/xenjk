// g_netmissile.h -- missile flight credited to the shooter (g_netmissile.c, netcode design Layer F). Hooks:
// G_NetMissileInit in G_InitGame, G_NetMissileLaunch at the end of CreateMissile, G_NetMissileFrame in G_RunFrame,
// and in G_RunMissile: G_NetMissileFirstMove before the trajectory is read, G_NetMissileCatchUp in place of its trace
// (the stock trace runs when it returns false), then G_NetMissileLabHit (return when it is true). The thermal
// detonator, made without CreateMissile, calls G_NetMissileLaunch itself.
#pragma once
void G_NetMissileInit( void );
void G_NetMissileLaunch( gentity_t *missile, gentity_t *owner );
void G_NetMissileFrame( void );
void G_NetMissileFirstMove( gentity_t *ent );
qboolean G_NetMissileCatchUp( gentity_t *ent, trace_t *tr, const vec3_t origin, int passent, int g2Flags, int lod );
qboolean G_NetMissileLabHit( gentity_t *ent, trace_t *tr );
void G_NetMissileStepLab( gentity_t *ent, const trace_t *tr, int stage );	// lab 4: one line per step
int G_NetCreditMost( int ping );	// the most credited at this ping: missiles and the hitscan rewind
int G_NetCreditStart( int cmdTime, int ping );	// when a credited shot starts (level.time: not credited)
void G_NetMissileBlockLab( gentity_t *ent, gentity_t *other );	// (lab) the saber block's facing, then and now
void G_NetSpreadStart( gentity_t *ent );	// FireWeapon: a fire's random draws from the seeded sequence (g_netSpreadSeed)
float G_NetSpread( float lo, float hi );	// in place of Q_flrand in the fire code
int G_NetMissileBounceTime( gentity_t *ent );	// G_BounceMissile: when a credited first move hit, else -1
