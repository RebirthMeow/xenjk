/*
===========================================================================
Copyright (C) 2026 xenjk contributors

This file is part of the xenjk source code.

xenjk is free software; you can redistribute it and/or modify it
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

// g_nettable.c -- writes the net announcement table, CS_NET_TABLE (Layer J; the keys are in bg_nettable.h)

#include "g_local.h"
#include "bg_nettable.h"
#include "g_nettable.h"

#define NT_PERIOD	1000	// level ms between writes
#define NT_ROWS		32

// rows every build has: read from these cvars by the table itself
static const struct { const char *key, *cvar; } ntStock[] = {
	{ "fps", "sv_fps" }, { "pmf", "pmove_float" }, { "pmx", "pmove_fixed" }, { "pmms", "pmove_msec" },
	{ "grav", "g_gravity" }, { "smc", "g_smoothClients" },
};

// rows a feature publishes for itself (G_NetTableSet), so the table never announces a rule this build does not run
static struct {
	char	key[8], value[16];
} ntRows[NT_ROWS];
static int	ntRowCount;

static int	ntNextWrite;
static char	ntLast[MAX_INFO_STRING];

void G_NetTableSet( const char *key, const char *value ) {
	int i;

	for ( i = 0; i < ntRowCount; i++ ) {
		if ( !strcmp( ntRows[i].key, key ) ) {
			break;
		}
	}
	if ( i == ntRowCount ) {
		if ( ntRowCount == NT_ROWS ) {
			return;
		}
		Q_strncpyz( ntRows[i].key, key, sizeof( ntRows[i].key ) );
		ntRowCount++;
	}
	Q_strncpyz( ntRows[i].value, value, sizeof( ntRows[i].value ) );
}

void G_NetTableSetInt( const char *key, int value ) {
	G_NetTableSet( key, va( "%i", value ) );
}

static void NT_Write( void ) {
	char	info[MAX_INFO_STRING], value[MAX_CVAR_VALUE_STRING];
	int		i;

	info[0] = '\0';
	Info_SetValueForKey( info, "v", va( "%i", NETTABLE_VERSION ) );
	for ( i = 0; i < (int)ARRAY_LEN( ntStock ); i++ ) {
		trap->Cvar_VariableStringBuffer( ntStock[i].cvar, value, sizeof( value ) );
		if ( value[0] ) {
			Info_SetValueForKey( info, ntStock[i].key, value );
		}
	}
	for ( i = 0; i < ntRowCount; i++ ) {
		Info_SetValueForKey( info, ntRows[i].key, ntRows[i].value );
	}
	if ( strcmp( info, ntLast ) ) {
		Q_strncpyz( ntLast, info, sizeof( ntLast ) );
		trap->SetConfigstring( CS_NET_TABLE, info );
	}
}

void G_NetTableInit( void ) {
	ntLast[0] = '\0';
	ntRowCount = 0;
	ntNextWrite = 0;
}

void G_NetTableFrame( void ) {
	if ( level.time >= ntNextWrite ) {
		ntNextWrite = level.time + NT_PERIOD;
		NT_Write();
	}
}
