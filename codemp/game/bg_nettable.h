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

/*
=========================================================================
The net announcement table (netcode design, Layer J)

One configstring, CS_NET_TABLE, holds every net rule a server runs and its
caps as an info string. It is the one place a client, a demo player or a
server browser looks: a configstring is recorded in demos, so a demo
replays with the rules it was recorded under, and a stock client never
reads it.

The game module (g_nettable.c) writes it once a second, and only when
something changed. The stock rows (fps, physics, gravity, smoothing) it
reads from their cvars; every other row is published by the feature that
owns it (G_NetTableSet), so a server announces exactly the rules its
build runs: setting a cvar a build does not have announces nothing. "v" is
the table's version; a reader needs it, and ignores keys it does not know.

Keys (value: the cvar's value):
  v      table version, 1
  fps    sv_fps                 server frames a second
  pmf    pmove_float            1: player velocity kept unrounded
  pmx    pmove_fixed            1: fixed-step player physics
  pmms   pmove_msec             its step, ms
  grav   g_gravity
  hist   g_netHistory           1: pose history recorded (lag compensation)
  rw     g_netRewind            1: hitscan judged against what the shooter saw (g_netRewind 2; 1 only counts)
  rwms   g_netRewindMs          the most a shot is rewound, ms
  rwd    g_netRewindDrawn       1: rewound to the drawn place, not the server's
  rwf    g_netRewindForce       the most a Force power's target pick is rewound, ms; 0: not rewound
  mc     g_netMissileCredit     1: missiles credited part of the shooter's delay
  mcf    g_netMissileFloor      ms of delay never credited
  mcc    g_netMissileCap        the most credited, ms
  mcw    g_netMissileWeapons    which weapons it covers
  sps    g_netSpreadSeed        1: spread drawn from a seed the client knows
  smc    g_smoothClients        1: other players pushed ahead between snapshots
  ps     g_netPushSelf          1: your own splash push predicted, then applied when you see it
  bud    g_netBudget            1: commands run no faster than game time (no warping after a stall)

Some features also set serverinfo keys; those stay until every reader
has moved here. The slot, 33, is free in stock and in base_enhanced (which
uses 26 and 34).
=========================================================================
*/

#pragma once

#define NETTABLE_VERSION	1

typedef struct {
	const char	*key;
	const char	*cvar;
	const char	*label;		// the net readout's word for it
} netTableEntry_t;

static const netTableEntry_t netTable[] = {
	{ "fps",	"sv_fps",				"fps" },
	{ "pmf",	"pmove_float",			"float" },
	{ "pmx",	"pmove_fixed",			"fixed" },
	{ "pmms",	"pmove_msec",			"step" },
	{ "grav",	"g_gravity",			"gravity" },
	{ "hist",	"g_netHistory",			"history" },
	{ "rw",		"g_netRewind",			"rewind" },
	{ "rwms",	"g_netRewindMs",		"rewind ms" },
	{ "rwd",	"g_netRewindDrawn",		"rewind drawn" },
	{ "rwf",	"g_netRewindForce",		"force rewind ms" },
	{ "mc",		"g_netMissileCredit",	"missile credit" },
	{ "mcf",	"g_netMissileFloor",	"credit floor" },
	{ "mcc",	"g_netMissileCap",		"credit cap" },
	{ "mcw",	"g_netMissileWeapons",	"credit weapons" },
	{ "sps",	"g_netSpreadSeed",		"seeded spread" },
	{ "smc",	"g_smoothClients",		"smooth clients" },
	{ "ps",		"g_netPushSelf",		"own push" },
	{ "bud",	"g_netBudget",			"command budget" },
};

#define NETTABLE_COUNT	( (int)( sizeof( netTable ) / sizeof( netTable[0] ) ) )
