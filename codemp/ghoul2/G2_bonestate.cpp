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
G2API_BoneState (NET-133): a copy of what poses each bone of a Ghoul2 instance, so the game can keep a history of a
player's pose and later test a hit against the skeleton as it was.

Per bone it copies boneInfo_t from boneNumber up to lastTime: the bone number, the angle override matrix and the
animation and blend fields. Those are everything the skeleton build reads to pose a bone at a given time; the ragdoll
and IK fields after them are left alone.

  restore 0 (save):    writes into buf; returns the bytes used, or minus the bytes needed when size is too small.
  restore 1 (restore): sets the instance from buf; returns 1, or 0 when buf does not fit the instance.

A restore never shrinks a bone list: an entry past the saved count is switched off (bone number -1, as removing a bone
does), so saving the present first and restoring it afterwards gives every saved byte back. A restore makes the next
skeleton build recompute. Layout: int models; per model, int bones and then that many G2_BONESTATE_SIZE blocks.

Self-contained on purpose: it needs only the Ghoul2 headers, so any renderer with Ghoul2 can compile it.
*/

#include "../rd-common/tr_common.h"
#include "ghoul2/G2.h"
#include "ghoul2/g2_local.h"
#include <stddef.h>

#define G2_BONESTATE_SIZE ( (int)offsetof( boneInfo_t, lastTime ) )

int G2API_BoneState( CGhoul2Info_v &ghoul2, void *buf, int size, int restore )
{
	byte	*p = (byte *)buf;
	int		models = ghoul2.size();
	int		i, x, n, off;

	if ( !restore ) {
		int need = 4;
		for ( i = 0; i < models; i++ ) {
			need += 4 + (int)ghoul2[i].mBlist.size() * G2_BONESTATE_SIZE;
		}
		if ( need > size ) {
			return -need;
		}
		memcpy( p, &models, 4 );
		p += 4;
		for ( i = 0; i < models; i++ ) {
			n = (int)ghoul2[i].mBlist.size();
			memcpy( p, &n, 4 );
			p += 4;
			for ( x = 0; x < n; x++ ) {
				memcpy( p, &ghoul2[i].mBlist[x], G2_BONESTATE_SIZE );
				p += G2_BONESTATE_SIZE;
			}
		}
		return need;
	}

	// check the whole buffer before touching the instance
	if ( size < 4 ) {
		return 0;
	}
	memcpy( &n, p, 4 );
	if ( n != models ) {
		return 0;
	}
	off = 4;
	for ( i = 0; i < models; i++ ) {
		if ( off + 4 > size ) {
			return 0;
		}
		memcpy( &n, p + off, 4 );
		if ( n < 0 || n > 1024 ) {
			return 0;
		}
		off += 4 + n * G2_BONESTATE_SIZE;
		if ( off > size ) {
			return 0;
		}
	}

	p += 4;
	for ( i = 0; i < models; i++ ) {
		memcpy( &n, p, 4 );
		p += 4;
		if ( (int)ghoul2[i].mBlist.size() < n ) {
			ghoul2[i].mBlist.resize( n );
		}
		for ( x = 0; x < n; x++ ) {
			memcpy( &ghoul2[i].mBlist[x], p, G2_BONESTATE_SIZE );
			p += G2_BONESTATE_SIZE;
		}
		for ( ; x < (int)ghoul2[i].mBlist.size(); x++ ) {
			ghoul2[i].mBlist[x].boneNumber = -1;
			ghoul2[i].mBlist[x].flags = 0;
		}
		ghoul2[i].mSkelFrameNum = -1;
	}
	return 1;
}
