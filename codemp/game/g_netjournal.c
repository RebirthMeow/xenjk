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
Input journal (MS-090, netcode design Layer 0)

g_netJournal 1 writes everything that reaches the game from outside, in the order it arrives, so that a match can be
replayed with a rule on and off: every usercmd (humans' as they arrive between frames, bots' inside the frame), every
connect, userinfo change, begin and disconnect, every client command and server console command, the start of each
frame with its level.time, the random seed, and the server and system info. After each frame it writes a hash of
every player's state, so a replay can show the first frame and player that differ.

Recording only, and off by default. The replay that proves it is not built yet: until then the journal is a record,
not a proven replay.

File: netjournal/<map>_<seed>_<time>.njl in the game's home folder. Little-endian, "NJL1", then records:
  u8 type, u16 payload bytes, payload
  'I' init        int levelTime, int seed, then the serverinfo and systeminfo strings, each NUL-terminated; before
                  the first frame that has them (the engine sets them after the map's settling frames)
  'F' frame       int levelTime
  'C' usercmd     u8 client, usercmd_t fields: int serverTime, int angles[3], int buttons, u8 weapon, forcesel,
                  invensel, generic_cmd, s8 forwardmove, rightmove, upmove
  'K' connect     u8 client, u8 firstTime, u8 isBot, userinfo (NUL-terminated)
  'U' userinfo    u8 client, userinfo
  'B' begin       u8 client
  'D' disconnect  u8 client
  'T' command     u8 client (255: the server console), u8 argc, the arguments, each NUL-terminated
  'H' frame hash  int levelTime, then per player in game: u8 client, u32 hash

tools/netjournal.py reads it.

Portable: no Bot2 or other xenjk dependency; one-line hooks in G_InitGame, G_ShutdownGame, G_RunFrame, ClientThink,
ClientConnect, ClientUserinfoChanged, ClientBegin, ClientDisconnect, ClientCommand and ConsoleCommand.
=========================================================================
*/

#include "g_local.h"
#include "g_netjournal.h"

#define NJ_BUFFER	65536

static vmCvar_t		g_netJournal;
static fileHandle_t	njFile;
static byte			njBuf[NJ_BUFFER];
static int			njUsed;
static int			njBytes;
static int			njStartTime, njSeed;
static qboolean		njInfoWritten;

static void Flush( void ) {
	if ( njFile && njUsed ) {
		trap->FS_Write( njBuf, njUsed, njFile );
		njBytes += njUsed;
	}
	njUsed = 0;
}

static void Put( int type, const void *a, int na, const void *b, int nb ) {
	int		len = na + nb;
	byte	head[3];

	if ( !njFile ) {
		return;
	}
	if ( len > 0xffff ) {
		len = 0xffff;
		nb = len - na;
	}
	if ( njUsed + 3 + len > NJ_BUFFER ) {
		Flush();
	}
	head[0] = (byte)type;
	head[1] = (byte)( len & 0xff );
	head[2] = (byte)( len >> 8 );
	memcpy( njBuf + njUsed, head, 3 );
	njUsed += 3;
	if ( na > 0 ) {
		memcpy( njBuf + njUsed, a, na );
		njUsed += na;
	}
	if ( nb > 0 ) {
		memcpy( njBuf + njUsed, b, nb );
		njUsed += nb;
	}
}

static void PutClientString( int type, int clientNum, const char *s ) {
	byte c = (byte)clientNum;
	Put( type, &c, 1, s, (int)strlen( s ) + 1 );
}

void G_NetJournalInit( int levelTime, int seed ) {
	char	name[MAX_QPATH], mapname[MAX_QPATH];
	int		n;
	qtime_t	t;

	trap->Cvar_Register( &g_netJournal, "g_netJournal", "0", CVAR_ARCHIVE );
	njFile = 0;
	njUsed = njBytes = 0;
	njStartTime = levelTime;
	njSeed = seed;
	njInfoWritten = qfalse;
	if ( !g_netJournal.integer ) {
		return;
	}
	trap->Cvar_VariableStringBuffer( "mapname", mapname, sizeof( mapname ) );
	for ( n = 0; mapname[n]; n++ ) {
		if ( mapname[n] == '/' || mapname[n] == '\\' ) {
			mapname[n] = '_';
		}
	}
	trap->RealTime( &t );
	Com_sprintf( name, sizeof( name ), "netjournal/%s_%i_%04i%02i%02i-%02i%02i%02i.njl", mapname, seed,
		1900 + t.tm_year, t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec );
	if ( trap->FS_Open( name, &njFile, FS_WRITE ) < 0 || !njFile ) {
		njFile = 0;
		trap->Print( "netjournal: could not open %s\n", name );
		return;
	}
	trap->FS_Write( "NJL1", 4, njFile );
	trap->Print( "netjournal: writing %s\n", name );
}

void G_NetJournalShutdown( void ) {
	if ( njFile ) {
		Flush();
		trap->FS_Close( njFile );
		trap->Print( "netjournal: closed, %i bytes\n", njBytes + 4 );
	}
	njFile = 0;
}

void G_NetJournalFrameStart( int levelTime ) {
	if ( njFile && !njInfoWritten ) {
		// the engine sets the server and system info after the map's settling frames, so this goes before the first
		// frame that has them
		static char	info[2 * MAX_INFO_STRING + 8];
		int			n = 8, s;

		memcpy( info, &njStartTime, 4 );
		memcpy( info + 4, &njSeed, 4 );
		trap->GetConfigstring( CS_SERVERINFO, info + n, MAX_INFO_STRING );
		if ( !info[n] && levelTime - njStartTime < 5000 ) {
			Put( 'F', &levelTime, 4, NULL, 0 );
			return;
		}
		n += (int)strlen( info + n ) + 1;
		trap->GetConfigstring( CS_SYSTEMINFO, info + n, MAX_INFO_STRING );
		s = (int)strlen( info + n ) + 1;
		Put( 'I', info, n + s, NULL, 0 );
		njInfoWritten = qtrue;
	}
	Put( 'F', &levelTime, 4, NULL, 0 );
}

static unsigned Fnv( unsigned h, const void *p, int n ) {
	const byte *b = (const byte *)p;
	while ( n-- > 0 ) {
		h = ( h ^ *b++ ) * 16777619u;
	}
	return h;
}

void G_NetJournalFrameEnd( void ) {
	byte		out[4 + MAX_CLIENTS * 5];
	int			i, n = 4;
	gentity_t	*ent;

	if ( !njFile ) {
		return;
	}
	memcpy( out, &level.time, 4 );
	for ( i = 0, ent = g_entities; i < level.maxclients; i++, ent++ ) {
		playerState_t	*ps;
		unsigned		h = 2166136261u;

		if ( !ent->inuse || !ent->client || ent->client->pers.connected != CON_CONNECTED ) {
			continue;
		}
		ps = &ent->client->ps;
		h = Fnv( h, &ps->commandTime, sizeof( ps->commandTime ) );
		h = Fnv( h, ps->origin, sizeof( ps->origin ) );
		h = Fnv( h, ps->velocity, sizeof( ps->velocity ) );
		h = Fnv( h, ps->viewangles, sizeof( ps->viewangles ) );
		h = Fnv( h, &ps->legsAnim, sizeof( ps->legsAnim ) );
		h = Fnv( h, &ps->torsoAnim, sizeof( ps->torsoAnim ) );
		h = Fnv( h, &ps->weapon, sizeof( ps->weapon ) );
		h = Fnv( h, &ps->stats[STAT_HEALTH], sizeof( int ) );
		h = Fnv( h, &ps->eFlags, sizeof( ps->eFlags ) );
		h = Fnv( h, &ps->pm_flags, sizeof( ps->pm_flags ) );
		h = Fnv( h, &ps->persistant[PERS_SCORE], sizeof( int ) );
		out[n++] = (byte)i;
		memcpy( out + n, &h, 4 );
		n += 4;
	}
	Put( 'H', out, n, NULL, 0 );
	Flush();
}

void G_NetJournalUsercmd( int clientNum, const usercmd_t *cmd ) {
	byte	out[1 + 24 + 7];
	int		n = 0;

	if ( !njFile || !cmd ) {
		return;
	}
	out[n++] = (byte)clientNum;
	memcpy( out + n, &cmd->serverTime, 4 );			n += 4;
	memcpy( out + n, cmd->angles, 12 );				n += 12;
	memcpy( out + n, &cmd->buttons, 4 );			n += 4;
	out[n++] = cmd->weapon;
	out[n++] = cmd->forcesel;
	out[n++] = cmd->invensel;
	out[n++] = cmd->generic_cmd;
	out[n++] = (byte)cmd->forwardmove;
	out[n++] = (byte)cmd->rightmove;
	out[n++] = (byte)cmd->upmove;
	Put( 'C', out, n, NULL, 0 );
}

void G_NetJournalConnect( int clientNum, qboolean firstTime, qboolean isBot ) {
	char	userinfo[MAX_INFO_STRING];
	byte	head[3];

	if ( !njFile ) {
		return;
	}
	trap->GetUserinfo( clientNum, userinfo, sizeof( userinfo ) );
	head[0] = (byte)clientNum;
	head[1] = (byte)( firstTime != qfalse );
	head[2] = (byte)( isBot != qfalse );
	Put( 'K', head, 3, userinfo, (int)strlen( userinfo ) + 1 );
}

void G_NetJournalUserinfo( int clientNum ) {
	char userinfo[MAX_INFO_STRING];

	if ( !njFile ) {
		return;
	}
	trap->GetUserinfo( clientNum, userinfo, sizeof( userinfo ) );
	PutClientString( 'U', clientNum, userinfo );
}

void G_NetJournalClient( int type, int clientNum ) {
	byte c = (byte)clientNum;
	Put( type, &c, 1, NULL, 0 );
}

void G_NetJournalCommand( int clientNum ) {
	char	args[2048], arg[MAX_TOKEN_CHARS];
	int		i, argc, n = 2;

	if ( !njFile ) {
		return;
	}
	argc = Q_min( trap->Argc(), 255 );
	args[0] = (byte)( clientNum < 0 ? 255 : clientNum );
	args[1] = (byte)argc;
	for ( i = 0; i < argc; i++ ) {
		int len;
		trap->Argv( i, arg, sizeof( arg ) );
		len = (int)strlen( arg ) + 1;
		if ( n + len > (int)sizeof( args ) ) {
			break;
		}
		memcpy( args + n, arg, len );
		n += len;
	}
	Put( 'T', args, n, NULL, 0 );
}
