/*
===========================================================================
Copyright (C) 2026, xenjk contributors

This file is part of xenjk, an OpenJK derivative.

This program is free software; you can redistribute it and/or modify it
under the terms of the GNU General Public License version 2 as
published by the Free Software Foundation.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, see <http://www.gnu.org/licenses/>.
===========================================================================
*/

/*
=========================================================================
Scheduled pushes, the client's half (netcode design, Layer G; the server's half is g_netpush.c)

The server sends "npush <id> <T> <vx> <vy> <vz> <pmTime>" when it schedules a push on this player for their command
at time T. Prediction adds the same push on the same command (the one where commandTime < T <= serverTime), on every
replay, until the snapshot prediction starts from shows the server has applied it (ps->persistant[PERS_NETPUSH]).

  cg_netPush 1      (userinfo) tells the server this client predicts scheduled pushes; 0 keeps the stock push
  cg_netPushLab 1   (lab) prints, for each push, how far ahead of the client's latest command T was when it arrived
  cg_netPushLab 2   (lab) also prints each snapshot that disagrees with what prediction made for the same command
=========================================================================
*/

#include "cg_local.h"
#include "game/bg_netpush.h"
#include "cg_netpush.h"

#define NP_PENDING	8

typedef struct {
	int		id, T, pmTime;
	vec3_t	kvel;
} npPush_t;

static vmCvar_t	cg_netPush, cg_netPushLab;
static npPush_t	npPush[NP_PENDING];
static int		npCount;
static int		npFrame = -1, npUpdated = -1, npLastT;

void CG_NetPushInit( void ) {
	trap->Cvar_Register( &cg_netPush, "cg_netPush", "1", CVAR_USERINFO | CVAR_ARCHIVE );
	trap->Cvar_Register( &cg_netPushLab, "cg_netPushLab", "0", CVAR_NONE );
	npCount = 0;
}

static float FloatFromHex( const char *s ) {
	unsigned int	bits = (unsigned int)strtoul( s, NULL, 16 );
	float			f;

	memcpy( &f, &bits, sizeof( f ) );
	return f;
}

void CG_NetPush_f( void ) {
	npPush_t	*p;
	usercmd_t	latest;

	if ( trap->Cmd_Argc() < 7 ) {
		return;
	}
	if ( npCount >= NP_PENDING ) {
		memmove( &npPush[0], &npPush[1], ( NP_PENDING - 1 ) * sizeof( npPush[0] ) );	// the oldest is long applied
		npCount--;
	}
	p = &npPush[npCount++];
	p->id = atoi( CG_Argv( 1 ) );
	p->T = atoi( CG_Argv( 2 ) );
	p->kvel[0] = FloatFromHex( CG_Argv( 3 ) );
	p->kvel[1] = FloatFromHex( CG_Argv( 4 ) );
	p->kvel[2] = FloatFromHex( CG_Argv( 5 ) );
	p->pmTime = atoi( CG_Argv( 6 ) );
	npLastT = p->T;

	trap->Cvar_Update( &cg_netPushLab );
	if ( cg_netPushLab.integer ) {
		trap->GetUserCmd( trap->GetCurrentCmdNumber(), &latest );
		trap->Print( "netpush recv %i: T %i, lead %i ms over the latest command\n", p->id, p->T, p->T - latest.serverTime );
	}
}

// lab (cg_netPushLab 2): what prediction produced for each command time, to compare with the snapshot later
typedef struct {
	int		commandTime, pmFlags, pmTime, groundEntityNum;
	vec3_t	origin, velocity;
} npPredicted_t;

static npPredicted_t	npRing[512];

static void LabCompare( const playerState_t *ps ) {
	if ( cg.time != npFrame ) {
		// the first call of a prediction run: ps is the snapshot state prediction starts from
		const npPredicted_t *r = &npRing[ps->commandTime & 511];

		npFrame = cg.time;
		if ( r->commandTime == ps->commandTime && ( !VectorCompare( r->origin, ps->origin ) ||
				!VectorCompare( r->velocity, ps->velocity ) ) ) {
			trap->Print( "netpush cmp: cmd %i (last T %i, %+i) dz %.2f dvz %.2f vz snap %.1f pred %.1f vxy snap %.1f %.1f "
				"pred %.1f %.1f pm_time %i/%i flags %x/%x ground %i/%i marker %i pending %i\n", ps->commandTime, npLastT,
				ps->commandTime - npLastT, ps->origin[2] - r->origin[2], ps->velocity[2] - r->velocity[2], ps->velocity[2],
				r->velocity[2], ps->velocity[0], ps->velocity[1], r->velocity[0], r->velocity[1], ps->pm_time, r->pmTime,
				ps->pm_flags, r->pmFlags, ps->groundEntityNum, r->groundEntityNum, ps->persistant[PERS_NETPUSH], npCount );
		}
	} else {
		// the state after the previous command of this run
		npPredicted_t *r = &npRing[ps->commandTime & 511];

		r->commandTime = ps->commandTime;
		r->pmFlags = ps->pm_flags;
		r->pmTime = ps->pm_time;
		r->groundEntityNum = ps->groundEntityNum;
		VectorCopy( ps->origin, r->origin );
		VectorCopy( ps->velocity, r->velocity );
	}
}

void CG_NetPushPredict( playerState_t *ps, const usercmd_t *cmd ) {
	int i;

	if ( cg.time != npUpdated ) {
		npUpdated = cg.time;
		trap->Cvar_Update( &cg_netPushLab );
	}
	if ( cg_netPushLab.integer >= 2 ) {
		LabCompare( ps );
	}

	for ( i = 0; i < npCount; ) {
		npPush_t *p = &npPush[i];

		if ( BG_NetPushDone( ps, p->id ) ) {
			// the state prediction starts from already holds it (or the server dropped it)
			npCount--;
			memmove( &npPush[i], &npPush[i + 1], ( npCount - i ) * sizeof( npPush[0] ) );
			continue;
		}
		if ( ps->commandTime < p->T && p->T <= cmd->serverTime ) {
			BG_NetPushApply( ps, p->kvel, p->pmTime );
		}
		i++;
	}
}
