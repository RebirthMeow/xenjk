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

// g_netping.c -- a true ping for lag compensation (2026-12-09).
//
// The stock ping (ps.ping, the scoreboard's) is counted in whole server frames: the server stamps when it sent an
// update and when the client's acknowledgement came with its frame clock (svs.time), so each sample is a whole number
// of frames, and the shown ping is the average of 32. At sv_fps 30 it sticks at 33, 66 and 99; at sv_fps 40 at 25,
// 50, 75 and 100. A credit worked out from it is off by up to a frame, and differently on each frame rate.
//
// This is Unlagged's true ping (g_truePing; Ratmod keeps the same as realPing): for every command a human sends, how
// old it is when it arrives, to the millisecond, less one server frame (the update the client draws behind):
//
//   level.previousTime + (milliseconds since this server frame began) - cmd.serverTime
//
// averaged over the last NP_SAMPLES commands. It reads like a ping (about the round trip) but follows the real
// connection, whatever the server's frame rate. The missile credit and the hitscan rewind use it (G_NetPing).
// The scoreboard keeps the stock ping.

#include "g_local.h"
#include "g_netping.h"

#define NP_SAMPLES	64
#define NP_STALE	1000	// no command for this long: the samples are dropped (a new connection, a long stall)

typedef struct {
	int		sample[NP_SAMPLES];
	int		count, next, total;
	int		lastCmd;		// level.time of the last sample
} npClient_t;

static npClient_t	np[MAX_CLIENTS];
static int			npFrameStart;	// trap->Milliseconds() when this server frame began

void G_NetPingInit( void ) {
	memset( np, 0, sizeof( np ) );
	npFrameStart = trap->Milliseconds();
}

void G_NetPingFrame( void ) {
	npFrameStart = trap->Milliseconds();
}

void G_NetPingClear( int clientNum ) {
	if ( clientNum >= 0 && clientNum < MAX_CLIENTS ) {
		memset( &np[clientNum], 0, sizeof( np[clientNum] ) );
	}
}

void G_NetPingCommand( gentity_t *ent, const usercmd_t *cmd ) {
	npClient_t	*p;
	int			s;

	if ( !ent || !ent->client || ent->s.number < 0 || ent->s.number >= MAX_CLIENTS || ( ent->r.svFlags & SVF_BOT ) ||
			!cmd ) {
		return;
	}
	p = &np[ent->s.number];
	if ( p->count && ( level.time < p->lastCmd || level.time - p->lastCmd > NP_STALE ) ) {	// a restart, or a stall
		G_NetPingClear( ent->s.number );
	}
	s = level.previousTime + ( trap->Milliseconds() - npFrameStart ) - cmd->serverTime;
	if ( s < 0 || s > 999 ) {
		return;		// outside the stock command window (a time jump, a restart): not a ping
	}
	if ( p->count == NP_SAMPLES ) {
		p->total -= p->sample[p->next];
	} else {
		p->count++;
	}
	p->sample[p->next] = s;
	p->total += s;
	p->next = ( p->next + 1 ) % NP_SAMPLES;
	p->lastCmd = level.time;
}

int G_NetPing( const gclient_t *cl ) {
	const int	n = cl ? (int)( cl - level.clients ) : -1;

	if ( n < 0 || n >= MAX_CLIENTS ) {
		return 0;
	}
	if ( np[n].count < 8 ) {
		return cl->ps.ping;		// too few samples yet: the stock ping
	}
	return ( np[n].total + np[n].count / 2 ) / np[n].count;
}
