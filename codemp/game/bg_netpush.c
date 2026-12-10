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

// bg_netpush.c -- the part of a scheduled push both ends run the same way (see bg_netpush.h, g_netpush.c,
// cg_netpush.c).

#include "qcommon/q_shared.h"
#include "bg_public.h"
#include "bg_netpush.h"

void BG_NetPushApply( playerState_t *ps, const vec3_t kvel, int pmTime ) {
	VectorAdd( ps->velocity, kvel, ps->velocity );
	// G_Damage's timer, so the player's own keys cannot cancel the push at once
	if ( !ps->pm_time ) {
		ps->pm_time = pmTime;
		ps->pm_flags |= PMF_TIME_KNOCKBACK;
	}
}

qboolean BG_NetPushDone( const playerState_t *ps, int id ) {
	int done = ps->persistant[PERS_NETPUSH];	// 0, or an id 1..NETPUSH_MAX_ID (sent as a short)
	int d = ( done - id + NETPUSH_MAX_ID ) % NETPUSH_MAX_ID;	// how far done is past id, around the circle

	return done > 0 && id > 0 && d < NETPUSH_MAX_ID / 2;
}
