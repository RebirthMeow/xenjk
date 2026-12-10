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
Server kinds (cl_compat)

The client reads what the server says about itself and adapts to it, client side only:

- base_enhanced (serverinfo gamename): when its feature list (configstring 25) offers lag compensation ("unlg"),
  the client asks for it the way that mod's own client does: an 'u' in the userinfo key nm_flags. Only the 'u' is
  added or removed; anything else a player put in nm_flags is kept.
- pmove_fixed 1 (systeminfo, any mod): the server moves players in steps of pmove_msec and rounds every command's
  time up to a step, so a command between two steps would make the next one a duplicate it drops. The input clock
  then runs at the server's step, on the step grid (CL_CmdClockPeriod, CL_CmdClockFixed).

cl_compat 0 turns all of it off. cl_compatServer (read only) says what was found and done; the net readout shows it.
=========================================================================
*/

#include "client.h"

cvar_t			*cl_compat;
static cvar_t	*cl_compatServer;
static qboolean	compatAddedU;		// the 'u' in nm_flags is ours: take it out again when not wanted
static int		compatFixedMsec;	// the server's pmove_msec when it runs pmove_fixed, else 0

static const char *CL_CompatConfigString( int index ) {
	if ( index < 0 || index >= MAX_CONFIGSTRINGS || !cl.gameState.stringOffsets[index] ) {
		return "";
	}
	return cl.gameState.stringData + cl.gameState.stringOffsets[index];
}

static qboolean CL_CompatHasToken( const char *list, const char *token ) {
	const size_t	n = strlen( token );
	const char		*p = list;

	while ( ( p = strstr( p, token ) ) != NULL ) {
		if ( ( p == list || p[-1] == ' ' ) && ( p[n] == ' ' || !p[n] ) ) {
			return qtrue;
		}
		p += n;
	}
	return qfalse;
}

static void CL_CompatSetUnlagged( qboolean want ) {
	cvar_t	*flags = Cvar_Get( "nm_flags", "", CVAR_USERINFO );
	char	value[MAX_CVAR_VALUE_STRING];
	char	*u;

	Q_strncpyz( value, flags->string, sizeof( value ) );
	u = strchr( value, 'u' );
	if ( want && !u ) {
		Q_strcat( value, sizeof( value ), "u" );
		Cvar_Set( "nm_flags", value );
		compatAddedU = qtrue;
	} else if ( !want && u && compatAddedU ) {
		memmove( u, u + 1, strlen( u ) );
		Cvar_Set( "nm_flags", value );
		compatAddedU = qfalse;
	}
}

int CL_CmdClockFixed( void ) {
	return ( cl_compat && cl_compat->integer ) ? compatFixedMsec : 0;
}

void CL_CompatUpdate( void ) {
	const char	*serverInfo = CL_CompatConfigString( CS_SERVERINFO );
	const char	*systemInfo = CL_CompatConfigString( CS_SYSTEMINFO );
	char		gamename[64], summary[MAX_CVAR_VALUE_STRING];
	qboolean	enhanced, unlagged = qfalse;
	int			msec;

	if ( !cl_compat ) {
		return;
	}
	if ( clc.demoplaying || cls.state < CA_CONNECTED || !cl_compat->integer ) {
		compatFixedMsec = 0;
		CL_CompatSetUnlagged( qfalse );
		Cvar_Set2( "cl_compatServer", "", 0, qtrue );
		return;
	}
	Q_strncpyz( gamename, Info_ValueForKey( serverInfo, "gamename" ), sizeof( gamename ) );
	enhanced = Q_stricmp( gamename, "base_enhanced" ) ? qfalse : qtrue;
	if ( enhanced ) {
		unlagged = CL_CompatHasToken( CL_CompatConfigString( CL_COMPAT_FEATURE_CS ), "unlg" );	// its CS_SERVERFEATURELIST
	}
	CL_CompatSetUnlagged( unlagged );

	compatFixedMsec = 0;
	if ( atoi( Info_ValueForKey( systemInfo, "pmove_fixed" ) ) ) {
		msec = atoi( Info_ValueForKey( systemInfo, "pmove_msec" ) );
		compatFixedMsec = msec < 1 ? 8 : msec > 50 ? 50 : msec;	// the widest server clamp seen (base_enhanced 3..50)
	}

	Com_sprintf( summary, sizeof( summary ), "%s%s%s: %s%s",
		gamename[0] ? gamename : "unnamed server",
		enhanced ? " " : "", enhanced ? Info_ValueForKey( serverInfo, "gameversion" ) : "",
		enhanced ? ( unlagged ? "lag comp asked for, " : "no lag comp offered, " ) : "",
		compatFixedMsec ? va( "fixed steps: commands every %i ms on its grid", compatFixedMsec )
			: CL_CmdClockPeriod() ? va( "commands every %i ms", CL_CmdClockPeriod() ) : "a command per frame" );
	if ( strcmp( summary, cl_compatServer->string ) ) {
		Cvar_Set2( "cl_compatServer", summary, 0, qtrue );
		Com_Printf( "server kind: %s\n", summary );
	}
}

void CL_CompatDisconnect( void ) {
	compatFixedMsec = 0;
	if ( cl_compat ) {
		CL_CompatSetUnlagged( qfalse );
		Cvar_Set2( "cl_compatServer", "", 0, qtrue );
	}
}

void CL_CompatInit( void ) {
	cl_compat = Cvar_Get( "cl_compat", "1", CVAR_ARCHIVE_ND, "Adapt to the server's kind, client side: ask base_enhanced "
		"for its lag compensation when it offers it (nm_flags u), and run the input clock at the server's step when it "
		"uses pmove_fixed. cl_compatServer says what was found. 0 = off" );
	cl_compatServer = Cvar_Get( "cl_compatServer", "", CVAR_ROM, "What cl_compat found about this "
		"server and what the client does on it (read only)" );
}
