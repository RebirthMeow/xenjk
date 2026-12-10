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
The command budget (netcode design, Layer H)

Stock, a player's commands run the moment they arrive, and the only limit is that a command's time lies within
1,000 ms behind and 200 ms ahead of the server. A connection that stalls and then delivers a burst moves its player
the whole stall's distance in one server frame, and nobody can hit that.

With g_netBudget 1, each human's commands go through a queue:

- Credit, in ms of command time, grows with game time (level.time) at g_netBudgetRate (1.10 by default) and is
  capped at g_netBudgetBurst (100 ms). It grows while the queue is empty, up to the cap, so a hiccup shorter than the
  burst is replayed in full at once.
- The command at the head of the queue runs while there is credit. Its cost is the time it actually moved the player
  (its serverTime less ps.commandTime), taken after it runs, so credit can go below zero and a command longer than
  the whole burst (a client hitch, a release from the chunk hold) still runs once enough credit has come back. A
  command with no movement input, from a player moving at 80 u/s or less, costs nothing.
- Whole commands wait. No command's serverTime is ever rewritten, so the client's prediction of each command still
  matches and the time a shot was fired at (rewind, missile credit) is the client's own.
- When the queued command time (the newest queued serverTime less ps.commandTime) is more than g_netBudgetBacklog
  server frames (4), the oldest is dropped: ps.commandTime moves forward over it and that movement is never run.
  Button presses, a jump (upmove) and a one-shot generic command from the dropped commands are carried into the next
  command that runs, so a lost stall loses distance, never a press.
- The stock window (ClientThink_real) stays as the outer bound. The backlog, and any time a drop moves ps.commandTime
  to, use a command's time capped at 200 ms ahead, as that window takes it.

Exempt: bots, spectators, the listen server's own client (ip "localhost"), the first 3 seconds after a client enters,
intermission, and g_synchronousClients. Anything still queued when a client becomes exempt runs at once.

Metered on game time on purpose: level.time advances once per server frame, so credit arrives in steps of one frame
(25 ms at sv_fps 40), which a 100 ms burst absorbs; game time is what lets the input journal replay a match with the
rule on and off.

The queued command time is sent to the player in ps.stats[STAT_NETBACKLOG] (ms), for the net readout.

Written from the netcode design's description of ET: Legacy's anti-warp, not from its code.

  g_netBudgetLog 1     a line a second per human: commands run, held, dropped (and their ms), the peak backlog, the
                       largest move between two server frames. Works with the rule off too, for the off arm.
  g_netBudgetLog 2     also one line per frame per human with that frame's move
=========================================================================
*/

#include "g_local.h"
#include "g_netbudget.h"
#include "g_netjournal.h"
#include "g_nettable.h"
#include "bot2_probe.h"

#define NB_QUEUE		256			// commands; the backlog limit keeps the queue far shorter than this
#define NB_GRACE_MSEC	3000		// after entering the game
#define NB_STILL_SPEED	80.0f		// u/s: slower than this and with no movement input, a command costs nothing

typedef struct {
	usercmd_t	q[NB_QUEUE];
	int			head, count;
	float		credit;				// ms of command time
	int			creditTime;			// level.time credit was last added at
	int			enterTime;			// the pers.enterTime this state belongs to
	// carried from dropped commands into the next one that runs
	int			carryButtons;
	qboolean	carryJump;
	byte		carryGeneric;
	// the lab's figures
	int			ran, held, dropped, droppedMs, peakBacklog;
	float		maxMove;
	vec3_t		lastOrigin;
	int			lastTeleport;		// EF_TELEPORT_BIT as last seen
	qboolean	haveOrigin;
	int			logSecond;
} nbClient_t;

static nbClient_t nb[MAX_CLIENTS];

void G_NetBudgetInit( void ) {
	memset( nb, 0, sizeof( nb ) );
}

// this feature's row of the net announcement table (bg_nettable.h)
void G_NetBudgetTable( void ) {
	G_NetTableSetInt( "bud", g_netBudget.integer ? 1 : 0 );
}

static int FrameMsec( void ) {
	const int fps = trap->Cvar_VariableIntegerValue( "sv_fps" );

	return fps > 0 ? Q_max( 1, 1000 / fps ) : 50;
}

static void Reset( nbClient_t *c, const gclient_t *cl ) {
	c->head = c->count = 0;
	c->credit = Q_max( 0, g_netBudgetBurst.integer );
	c->creditTime = level.time;
	c->enterTime = cl->pers.enterTime;
	c->carryButtons = 0;
	c->carryJump = qfalse;
	c->carryGeneric = 0;
}

static nbClient_t *State( const gentity_t *ent ) {
	nbClient_t *c = &nb[ent - g_entities];

	if ( c->enterTime != ent->client->pers.enterTime || level.time < c->creditTime ) {
		Reset( c, ent->client );	// a new entry (connect, map restart) or a clock that went back
	}
	return c;
}

// does the rule apply to this client now
static qboolean Applies( const gentity_t *ent ) {
	const gclient_t *cl = ent->client;

	if ( !g_netBudget.integer || g_synchronousClients.integer || level.intermissiontime ) {
		return qfalse;
	}
	if ( ent - g_entities >= MAX_CLIENTS || !cl || cl->pers.connected != CON_CONNECTED ) {
		return qfalse;
	}
	if ( ( ent->r.svFlags & SVF_BOT ) || cl->pers.localClient ) {
		return qfalse;
	}
	if ( cl->sess.sessionTeam == TEAM_SPECTATOR || cl->sess.spectatorState != SPECTATOR_NOT ) {
		return qfalse;
	}
	return level.time - cl->pers.enterTime >= NB_GRACE_MSEC ? qtrue : qfalse;
}

static usercmd_t *Head( nbClient_t *c ) {
	return &c->q[c->head];
}

static usercmd_t *Newest( nbClient_t *c ) {
	return &c->q[( c->head + c->count - 1 ) % NB_QUEUE];
}

// a command's time as the stock window (ClientThink_real) will take it: never more than 200 ms ahead. The backlog and
// any time the budget moves ps.commandTime to stay inside it, so a command stamped far ahead cannot carry the player
// past the window by being dropped
static int When( const usercmd_t *cmd ) {
	return Q_min( cmd->serverTime, level.time + 200 );
}

static void Pop( nbClient_t *c ) {
	c->head = ( c->head + 1 ) % NB_QUEUE;
	c->count--;
}

// the edges a dropped command would have made, against the command before it
static void Carry( nbClient_t *c, const usercmd_t *before, const usercmd_t *cmd ) {
	c->carryButtons |= cmd->buttons & ~before->buttons;
	if ( cmd->upmove > 0 && before->upmove <= 0 ) {
		c->carryJump = qtrue;
	}
	if ( cmd->generic_cmd ) {
		c->carryGeneric = cmd->generic_cmd;
	}
}

// drop the head command: ps.commandTime moves over it, its movement is not run
static void Drop( gentity_t *ent, nbClient_t *c, usercmd_t *before ) {
	gclient_t	*cl = ent->client;
	usercmd_t	*cmd = Head( c );

	Carry( c, before, cmd );
	*before = *cmd;
	if ( When( cmd ) > cl->ps.commandTime ) {
		c->droppedMs += When( cmd ) - cl->ps.commandTime;
		cl->ps.commandTime = When( cmd );
	}
	c->dropped++;
	Pop( c );
}

// run one command the way ClientThink does for a human
static void Run( gentity_t *ent, nbClient_t *c, usercmd_t *cmd ) {
	gclient_t *cl = ent->client;

	if ( c->carryButtons || c->carryJump || c->carryGeneric ) {
		cmd->buttons |= c->carryButtons;
		if ( c->carryJump && cmd->upmove == 0 ) {
			cmd->upmove = 127;
		}
		if ( !cmd->generic_cmd ) {
			cmd->generic_cmd = c->carryGeneric;
		}
		c->carryButtons = 0;
		c->carryJump = qfalse;
		c->carryGeneric = 0;
	}
	cl->pers.cmd = *cmd;
	G_TickLatchForceButtons( cl, &cl->pers.cmd );	// tick: Force taps inside a frame (g_tick.c), as the command runs
	ClientThink_real( ent );
	c->ran++;
}

static qboolean Still( const gentity_t *ent, const usercmd_t *cmd ) {
	return !cmd->forwardmove && !cmd->rightmove && !cmd->upmove &&
		VectorLengthSquared( ent->client->ps.velocity ) <= NB_STILL_SPEED * NB_STILL_SPEED;
}

static void Drain( gentity_t *ent, nbClient_t *c ) {
	gclient_t	*cl = ent->client;
	usercmd_t	before;
	int			limit, backlog;

	if ( level.time > c->creditTime ) {
		c->credit += ( level.time - c->creditTime ) * g_netBudgetRate.value;
		c->creditTime = level.time;
	}
	if ( c->credit > g_netBudgetBurst.value ) {
		c->credit = g_netBudgetBurst.value;
	}
	if ( !c->count ) {
		return;
	}
	// movement time beyond the backlog limit is dropped, oldest first
	limit = Q_max( 1, g_netBudgetBacklog.integer ) * FrameMsec();
	before = cl->pers.cmd;
	while ( c->count > 1 && When( Newest( c ) ) - cl->ps.commandTime > limit &&
		When( Head( c ) ) <= When( Newest( c ) ) - limit ) {
		Drop( ent, c, &before );
	}
	if ( c->count && When( Newest( c ) ) - cl->ps.commandTime > limit ) {
		// the head command spans the limit: drop the part of it before the limit
		const int to = When( Newest( c ) ) - limit;

		c->droppedMs += to - cl->ps.commandTime;
		cl->ps.commandTime = to;
	}
	// run while there is credit
	while ( c->count && c->credit > 0 ) {
		usercmd_t	cmd = *Head( c );
		const int	start = cl->ps.commandTime;
		const qboolean still = Still( ent, &cmd );

		Pop( c );
		Run( ent, c, &cmd );
		if ( !still && cl->ps.commandTime > start ) {
			c->credit -= cl->ps.commandTime - start;
		}
	}
	backlog = c->count ? When( Newest( c ) ) - cl->ps.commandTime : 0;
	c->peakBacklog = Q_max( c->peakBacklog, backlog );
}

static void SetBacklogStat( gentity_t *ent, const nbClient_t *c ) {
	const int backlog = c->count ? When( &c->q[( c->head + c->count - 1 ) % NB_QUEUE] ) - ent->client->ps.commandTime : 0;

	ent->client->ps.stats[STAT_NETBACKLOG] = Com_Clampi( 0, 32767, backlog );
}

// a queued client that is no longer metered: everything waiting runs now
static void Flush( gentity_t *ent, nbClient_t *c ) {
	while ( c->count ) {
		usercmd_t cmd = *Head( c );

		Pop( c );
		Run( ent, c, &cmd );
	}
	ent->client->ps.stats[STAT_NETBACKLOG] = 0;
}

qboolean G_NetBudgetThink( int clientNum ) {
	gentity_t	*ent = g_entities + clientNum;
	nbClient_t	*c;
	usercmd_t	cmd;

	if ( clientNum < 0 || clientNum >= MAX_CLIENTS || !ent->client ) {
		return qfalse;
	}
	c = State( ent );
	if ( !Applies( ent ) ) {
		if ( c->count ) {
			Flush( ent, c );
		}
		return qfalse;
	}
	// what ClientThink does as a command arrives
	trap->GetUsercmd( clientNum, &cmd );
	ent->client->lastCmdTime = level.time;
	G_NetJournalUsercmd( clientNum, &cmd );
	Bot2_ProbeGenCmdArrive( ent, &cmd );
	if ( c->count == NB_QUEUE ) {
		usercmd_t before = ent->client->pers.cmd;

		Drop( ent, c, &before );	// cannot happen within the backlog limit, short of 1 ms commands
	}
	c->q[( c->head + c->count ) % NB_QUEUE] = cmd;
	c->count++;
	Drain( ent, c );
	if ( c->count ) {
		c->held++;	// this command had to wait
	}
	SetBacklogStat( ent, c );
	return qtrue;
}

qboolean G_NetBudgetHolding( const gentity_t *ent ) {
	const int n = ent - g_entities;

	return n >= 0 && n < MAX_CLIENTS && nb[n].count > 0 ? qtrue : qfalse;
}

static void Lab( gentity_t *ent, nbClient_t *c ) {
	const gclient_t	*cl = ent->client;
	const int		tele = cl->ps.eFlags & EF_TELEPORT_BIT;
	float			move = 0;

	if ( !g_netBudgetLog.integer || ( ent->r.svFlags & SVF_BOT ) || cl->pers.connected != CON_CONNECTED ) {
		c->haveOrigin = qfalse;
		return;
	}
	if ( c->haveOrigin && tele == c->lastTeleport && cl->ps.stats[STAT_HEALTH] > 0 ) {
		move = Distance( cl->ps.origin, c->lastOrigin );
		c->maxMove = Q_max( c->maxMove, move );
		if ( g_netBudgetLog.integer >= 2 ) {
			trap->Print( "netbudget frame: client %i t %i move %.2f backlog %i credit %.0f\n", (int)( ent - g_entities ),
				level.time, move, cl->ps.stats[STAT_NETBACKLOG], c->credit );
		}
	}
	VectorCopy( cl->ps.origin, c->lastOrigin );
	c->lastTeleport = tele;
	c->haveOrigin = qtrue;
	if ( level.time / 1000 != c->logSecond ) {
		c->logSecond = level.time / 1000;
		trap->Print( "netbudget: client %i t %i on %i ran %i held %i dropped %i (%i ms) peak backlog %i max move %.1f\n",
			(int)( ent - g_entities ), level.time, Applies( ent ), c->ran, c->held, c->dropped, c->droppedMs,
			c->peakBacklog, c->maxMove );
		c->ran = c->held = c->dropped = c->droppedMs = c->peakBacklog = 0;
		c->maxMove = 0;
	}
}

void G_NetBudgetFrame( gentity_t *ent ) {
	nbClient_t *c;

	if ( ent - g_entities >= MAX_CLIENTS || !ent->client ) {
		return;
	}
	c = State( ent );
	if ( c->count ) {
		if ( Applies( ent ) ) {
			Drain( ent, c );
		} else {
			Flush( ent, c );
		}
		SetBacklogStat( ent, c );
	} else if ( Applies( ent ) ) {
		Drain( ent, c );	// credit grows while the queue is empty
	}
	Lab( ent, c );
}
