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
Net readout

cg_netReadout 1 draws one line above the lagometer, refreshed every second
of real time:

  ping 12  snaps 40/40  late 0  lost 0  held 0

  ping   mean ping the server reported in the snapshots of that second
  snaps  snapshots received in that second / the server's sv_fps
  late   snapshots that came more than 1.5 server frames after the one
         before, with nothing lost between: the server skipped one (a split
         snapshot's tail) or its frame ran late. Server times, so
         a slow client frame does not count
  lost   snapshots that never arrived (the lagometer's red)
  held   snapshots the server held back for the client's rate (the
         lagometer's yellow)
  backlog  shown only when the server's command budget (g_netBudget,
         Layer H) held this player's commands: the most command time,
         ms, it held in that second

A second line above it shows the engine's cl_compatServer when it has one: the server's kind and what the client
does on it (cl_compat), such as "base_enhanced 25w32a: lag comp asked for, commands every 8 ms".

cg_netReadout 2 also prints the line to the console once a second, with
the local time, so a capture can be lined up with other logs.

Jitter is not shown: the cgame sees a snapshot only at its next frame, so
an arrival time here is a frame time.

A second line shows the rules the server announces in its net table
(CS_NET_TABLE, bg_nettable.h, Layer J): each rule that is on, with its
value when that is not 1, e.g. "rules: fps 125  float  gravity 750
history  rewind  rewind ms 125". A server without the table shows
"rules: not announced". cg_netReadout 2 prints the line whenever it
changes.
=========================================================================
*/

#include "cg_local.h"
#include "cg_netreadout.h"
#include "../game/bg_nettable.h"

#define NR_WINDOW_MSEC	1000

static vmCvar_t cg_netReadout;
static qboolean nrRegistered;

static struct {
	int		windowStart;		// trap->Milliseconds
	int		lastServerTime;
	qboolean	lostSinceLast;
	int		count, pingSum, late, lost, held, backlog;
	char		line[96];
	char		rules[256], rulesFrom[MAX_INFO_STRING];
} nr;

// a value from the net table, "" when the server does not announce it (or has no table: no "v")
const char *CG_NetTable( const char *key ) {
	const char *info = CG_ConfigString( CS_NET_TABLE );

	return Info_ValueForKey( info, "v" )[0] ? Info_ValueForKey( info, key ) : "";
}

static void NR_Rules( void ) {
	const char	*info = CG_ConfigString( CS_NET_TABLE );
	int			i;

	if ( !strcmp( info, nr.rulesFrom ) && nr.rules[0] ) {
		return;
	}
	Q_strncpyz( nr.rulesFrom, info, sizeof( nr.rulesFrom ) );
	if ( !Info_ValueForKey( info, "v" )[0] ) {
		Q_strncpyz( nr.rules, "rules: not announced", sizeof( nr.rules ) );
	} else {
		Q_strncpyz( nr.rules, "rules:", sizeof( nr.rules ) );
		for ( i = 0; i < NETTABLE_COUNT; i++ ) {
			const char *v = Info_ValueForKey( info, netTable[i].key );

			if ( !v[0] || !strcmp( v, "0" ) ) {
				continue;
			}
			Q_strcat( nr.rules, sizeof( nr.rules ), !strcmp( v, "1" ) ? va( "  %s", netTable[i].label )
				: va( "  %s %s", netTable[i].label, v ) );
		}
	}
	if ( cg_netReadout.integer == 2 ) {
		trap->Print( "netreadout %s\n", nr.rules );
	}
}

static int NR_ServerFps( void ) {
	int fps = atoi( Info_ValueForKey( CG_ConfigString( CS_SERVERINFO ), "sv_fps" ) );
	return fps > 0 ? fps : 20;
}

static void NR_Roll( int now ) {
	int		fps = NR_ServerFps();
	int		ping = nr.count ? nr.pingSum / nr.count : 0;
	int		secs = now - nr.windowStart;
	int		snaps = secs > 0 ? ( nr.count * 1000 + secs / 2 ) / secs : nr.count;

	Com_sprintf( nr.line, sizeof( nr.line ), "ping %i  snaps %i/%i  late %s%i^7  lost %s%i^7  held %i%s",
		ping, snaps, fps, nr.late ? "^3" : "", nr.late, nr.lost ? "^1" : "", nr.lost, nr.held,
		nr.backlog ? va( "  backlog ^3%i^7", nr.backlog ) : "" );
	if ( cg_netReadout.integer == 2 ) {
		qtime_t	t;
		trap->RealTime( &t );
		trap->Print( "netreadout %02i:%02i:%02i %s\n", t.tm_hour, t.tm_min, t.tm_sec, nr.line );
	}
	nr.windowStart = now;
	nr.count = nr.pingSum = nr.late = nr.lost = nr.held = nr.backlog = 0;
}

void CG_NetReadout_Snapshot( const snapshot_t *snap ) {
	if ( !nrRegistered || !cg_netReadout.integer ) {
		return;
	}
	if ( !snap ) {
		nr.lost++;
		nr.lostSinceLast = qtrue;
		return;
	}
	nr.count++;
	nr.pingSum += snap->ping;
	if ( snap->snapFlags & SNAPFLAG_RATE_DELAYED ) {
		nr.held++;
	}
	if ( snap->ps.stats[STAT_NETBACKLOG] > nr.backlog ) {
		nr.backlog = snap->ps.stats[STAT_NETBACKLOG];	// the most the server's command budget held this second
	}
	if ( nr.lastServerTime && !nr.lostSinceLast ) {
		int gap = snap->serverTime - nr.lastServerTime;
		int frame = 1000 / NR_ServerFps();
		if ( gap * 2 > frame * 3 && gap < 1000 ) {	// over 1.5 frames; a second or more is a map change or pause
			nr.late++;
		}
	}
	nr.lastServerTime = snap->serverTime;
	nr.lostSinceLast = qfalse;
}

void CG_NetReadout_Draw( void ) {
	int now, w;

	if ( !nrRegistered ) {
		trap->Cvar_Register( &cg_netReadout, "cg_netReadout", "0", CVAR_ARCHIVE );
		nrRegistered = qtrue;
	}
	trap->Cvar_Update( &cg_netReadout );
	if ( !cg_netReadout.integer ) {
		nr.windowStart = 0;
		nr.lastServerTime = 0;
		return;
	}
	now = trap->Milliseconds();
	if ( !nr.windowStart ) {
		nr.windowStart = now;
		nr.count = nr.pingSum = nr.late = nr.lost = nr.held = nr.backlog = 0;
		Q_strncpyz( nr.line, "net readout: measuring", sizeof( nr.line ) );
	} else if ( now - nr.windowStart >= NR_WINDOW_MSEC ) {
		NR_Roll( now );
	}
	w = CG_HudStringWidth( nr.line, SMALLCHAR_WIDTH );
	CG_DrawStringExt( 635 - w, 480 - 144 - SMALLCHAR_HEIGHT - 2, nr.line, colorTable[CT_WHITE], qfalse, qtrue,
		SMALLCHAR_WIDTH, SMALLCHAR_HEIGHT, 0 );
	NR_Rules();
	w = CG_HudStringWidth( nr.rules, SMALLCHAR_WIDTH );
	CG_DrawStringExt( 635 - w, 480 - 144 - 2 * SMALLCHAR_HEIGHT - 4, nr.rules, colorTable[CT_WHITE], qfalse, qtrue,
		SMALLCHAR_WIDTH, SMALLCHAR_HEIGHT, 0 );
	{	// the server's kind (the engine's cl_compat; empty on an engine without it), above the rules line
		char kind[MAX_CVAR_VALUE_STRING];

		trap->Cvar_VariableStringBuffer( "cl_compatServer", kind, sizeof( kind ) );
		if ( kind[0] ) {
			w = CG_HudStringWidth( kind, SMALLCHAR_WIDTH );
			CG_DrawStringExt( 635 - w, 480 - 144 - 3 * ( SMALLCHAR_HEIGHT + 2 ), kind, colorTable[CT_WHITE], qfalse,
				qtrue, SMALLCHAR_WIDTH, SMALLCHAR_HEIGHT, 0 );
		}
	}
}
