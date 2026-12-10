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
Scheduled pushes, starting with your own splash (netcode design, Layer G)

Today a push lands on the server at once. The pushed player's commands already on their way were made without it, so
the client's prediction is wrong for one ping and is corrected afterwards: a rocket jump at ping starts with a jerk.

Here the server does not apply the push at once. It tells the player "this push applies on your command at time T",
with T later than any command they can have sent (their latest command's time + ping + g_netPushMargin), and applies
it itself on that command. The client adds the same push to its prediction on the same command (cg_netpush.c,
bg_netpush.c), so the two agree and nothing is corrected. The cost is that the push reaches the shared world about
the player's ping later than today; for your own splash nobody else is affected by that.

  g_netPushSelf 1      schedule pushes from your own splash damage (default; 0: stock, applied at once)
  g_netPushMargin 48   ms added to the player's ping when choosing T, so the client hears of the push in time
  g_netPushCap 250     the most a push waits, ms of server time; after that it is applied on the next command
  g_netPushLab 1       (lab) one line per own-splash push: how long it waited and how high it carried the player
                       It also keeps the rocket launcher and rockets on every human, so it changes the game
                       while set. g_netPushLab 2 adds a line a second with the player's weapon and buttons.

Only clients that announce they can predict it (userinfo cg_netPush 1, set by an xenjk cgame) get scheduled pushes;
others, and bots, keep the stock push. A push is dropped if the player dies, respawns or teleports before it applies.
The server command is "npush <id> <T> <vx> <vy> <vz> <pmTime>" with the velocity as the float's bits in hex, so
both ends add exactly the same numbers.
=========================================================================
*/

#include "g_local.h"
#include "bg_netpush.h"
#include "g_netpush.h"
#include "g_nettable.h"

#define NP_PENDING	4

typedef struct {
	int		id, T, causedAt, spawnCount, teleportBit, pmTime;
	vec3_t	kvel;
} npPush_t;

typedef struct {
	int			lastId, count;
	npPush_t	push[NP_PENDING];
	// lab: the latest own-splash push, followed for 1.5 s
	int			labAt, labApplied, labLate, labDeferred;
	float		labZ0, labZMax;
} npClient_t;

static vmCvar_t		g_netPushSelf, g_netPushMargin, g_netPushCap, g_netPushLab;
static npClient_t	npClients[MAX_CLIENTS];

void G_NetPushInit( void ) {
	trap->Cvar_Register( &g_netPushSelf, "g_netPushSelf", "1", CVAR_ARCHIVE | CVAR_SERVERINFO );
	trap->Cvar_Register( &g_netPushMargin, "g_netPushMargin", "48", CVAR_ARCHIVE );
	trap->Cvar_Register( &g_netPushCap, "g_netPushCap", "250", CVAR_ARCHIVE );
	trap->Cvar_Register( &g_netPushLab, "g_netPushLab", "0", CVAR_NONE );
	memset( npClients, 0, sizeof( npClients ) );
}

// this feature's row of the net announcement table (bg_nettable.h)
void G_NetPushFrame( void ) {
	trap->Cvar_Update( &g_netPushSelf );
	G_NetTableSetInt( "ps", g_netPushSelf.integer ? 1 : 0 );
}

void G_NetPushClear( int clientNum ) {
	if ( clientNum >= 0 && clientNum < MAX_CLIENTS ) {
		memset( &npClients[clientNum], 0, sizeof( npClients[clientNum] ) );
	}
}

static qboolean Announced( gentity_t *ent ) {
	char userinfo[MAX_INFO_STRING];

	trap->GetUserinfo( ent->s.number, userinfo, sizeof( userinfo ) );
	return atoi( Info_ValueForKey( userinfo, "cg_netPush" ) ) == 1;
}

static void LabStart( gentity_t *ent, qboolean deferred ) {
	npClient_t *c = &npClients[ent->s.number];

	if ( !g_netPushLab.integer ) {
		return;
	}
	c->labAt = level.time;
	c->labApplied = deferred ? 0 : level.time;
	c->labLate = 0;
	c->labDeferred = deferred;
	c->labZ0 = c->labZMax = ent->client->ps.origin[2];
}

qboolean G_NetPushSelf( gentity_t *ent, const vec3_t kvel, int knockback ) {
	npClient_t	*c;
	npPush_t	*p;
	int			pmTime;
	gclient_t	*cl = ent->client;

	trap->Cvar_Update( &g_netPushSelf );
	trap->Cvar_Update( &g_netPushLab );
	if ( !cl || ent->s.number >= MAX_CLIENTS ) {
		return qfalse;
	}
	if ( !g_netPushSelf.integer || ( ent->r.svFlags & SVF_BOT ) || cl->pers.connected != CON_CONNECTED ||
			!Announced( ent ) ) {
		LabStart( ent, qfalse );
		return qfalse;
	}
	c = &npClients[ent->s.number];
	if ( c->count >= NP_PENDING ) {
		LabStart( ent, qfalse );
		return qfalse;	// full: push at once, as stock
	}
	trap->Cvar_Update( &g_netPushMargin );
	pmTime = Com_Clampi( 50, 200, knockback * 2 );		// G_Damage's knockback timer

	p = &c->push[c->count++];
	c->lastId = c->lastId % NETPUSH_MAX_ID + 1;
	p->id = c->lastId;
	p->T = cl->pers.cmd.serverTime + Q_max( 0, cl->ps.ping ) + Q_max( 0, g_netPushMargin.integer );
	p->causedAt = level.time;
	p->spawnCount = cl->ps.persistant[PERS_SPAWN_COUNT];
	p->teleportBit = cl->ps.eFlags & EF_TELEPORT_BIT;
	p->pmTime = pmTime;
	VectorCopy( kvel, p->kvel );
	trap->SendServerCommand( ent->s.number, va( "npush %i %i %08x %08x %08x %i", p->id, p->T, *(const unsigned int *)&kvel[0],
		*(const unsigned int *)&kvel[1], *(const unsigned int *)&kvel[2], pmTime ) );
	LabStart( ent, qtrue );
	return qtrue;
}

static void Remove( npClient_t *c, int i ) {
	c->count--;
	if ( i < c->count ) {
		memmove( &c->push[i], &c->push[i + 1], ( c->count - i ) * sizeof( c->push[0] ) );
	}
}

void G_NetPushThink( gentity_t *ent, usercmd_t *cmd ) {
	npClient_t		*c;
	playerState_t	*ps;
	int				i;

	if ( ent->s.number >= MAX_CLIENTS || !ent->client ) {
		return;
	}
	c = &npClients[ent->s.number];
	ps = &ent->client->ps;

	if ( g_netPushLab.integer && !( ent->r.svFlags & SVF_BOT ) ) {
		// lab: the test player always has the rocket launcher and rockets
		ps->stats[STAT_WEAPONS] |= 1 << WP_ROCKET_LAUNCHER;
		ps->ammo[AMMO_ROCKETS] = Q_max( ps->ammo[AMMO_ROCKETS], 10 );
	}
	if ( g_netPushLab.integer == 2 && !( ent->r.svFlags & SVF_BOT ) && level.time % 1000 < 25 && ps->commandTime != cmd->serverTime ) {
		trap->Print( "netpush state: client %i weapon %i weapons %x buttons %i pm_type %i pitch %.0f z %.0f\n", ent->s.number,
			ps->weapon, ps->stats[STAT_WEAPONS], cmd->buttons, ps->pm_type, ps->viewangles[PITCH],
			ps->origin[2] );
	}
	if ( c->labAt ) {
		c->labZMax = Q_max( c->labZMax, ps->origin[2] );
		if ( level.time - c->labAt >= 1500 ) {
			trap->Print( "netpush lab: client %i %s, waited %i ms%s, rise %.1f\n", ent->s.number,
				c->labDeferred ? "scheduled" : "at once", c->labApplied ? c->labApplied - c->labAt : -1,
				c->labLate == 1 ? " (late: past T)" : c->labLate == 2 ? " (capped)" : "", c->labZMax - c->labZ0 );
			c->labAt = 0;
		}
	}
	if ( !c->count ) {
		return;
	}
	trap->Cvar_Update( &g_netPushCap );
	for ( i = 0; i < c->count; ) {
		npPush_t *p = &c->push[i];

		if ( ps->stats[STAT_HEALTH] <= 0 || ps->pm_type == PM_DEAD || p->spawnCount != ps->persistant[PERS_SPAWN_COUNT] ||
				p->teleportBit != ( ps->eFlags & EF_TELEPORT_BIT ) ) {
			ps->persistant[PERS_NETPUSH] = p->id;	// dropped: the client drops it when its snapshot shows this
			Remove( c, i );
			continue;
		}
		if ( cmd->serverTime >= p->T || level.time - p->causedAt >= g_netPushCap.integer ) {
			if ( c->labAt && c->labDeferred && !c->labApplied ) {
				c->labApplied = level.time;
				c->labLate = cmd->serverTime < p->T ? 2 : ps->commandTime >= p->T ? 1 : 0;
			}
			BG_NetPushApply( ps, p->kvel, p->pmTime );
			ps->persistant[PERS_NETPUSH] = p->id;
			Remove( c, i );
			continue;
		}
		i++;
	}
}
