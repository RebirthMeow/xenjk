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
===========================================================================
xenjk: BSPZ map files. A map's file (a main map or a sub-BSP) may be a BSPZ container instead of the BSP: its planes,
brush sides and brushes coded by prediction (bspz_codec.h), 1,565 MB -> 173 MB for Beauclair. CM_LoadMap decodes it
here to the original file, byte for byte, on all cores, and takes the map checksum the container records (the decoded
bytes are checked against stored hashes first, so it is the checksum hashing them would give). FS_ReadFile decodes a
.bsp the same way, for a renderer that re-reads the world (vid_restart) or loads a sub-BSP.

This file is built without fused multiply-adds (CMake: -ffp-contract=off for GCC/Clang; MSVC's /fp:precise does not
fuse): the predictions must round exactly as the encoder's did.
===========================================================================
*/

#include "cm_bspz.h"

#include "qcommon/q_shared.h"
#include "qcommon/qcommon.h"

#include <cstring>
#include <thread>

#ifdef XENJK_ZSTD_LINKED
#include "bspz_codec.h"
#endif

bool CM_BspzIs( const void *data, int len )
{
	return len >= 12 && !memcmp( data, "BSPZ", 4 );
}

void *CM_BspzDecode( const char *name, const void *data, int len, int *outLen, uint32_t *checksum, int pad )
{
#ifdef XENJK_ZSTD_LINKED
	bspz::Info info;
	char err[256];

	if ( !bspz::readInfo( (const uint8_t *)data, (size_t)len, info, err, sizeof( err ) ) ) {
		Com_Error( ERR_DROP, "CM_LoadMap: %s: %s", name, err );
	}
	if ( pad < 0 || pad > 64 ) {
		pad = 0;
	}
	void *out = Z_Malloc( (int)info.total + pad, TAG_BSP_DISKIMAGE, qfalse );
	int threads = (int)std::thread::hardware_concurrency();
	threads = threads < 1 ? 1 : threads > 32 ? 32 : threads;
	if ( !bspz::decode( (const uint8_t *)data, (size_t)len, (uint8_t *)out, info.total, threads, err, sizeof( err ) ) ) {
		Z_Free( out );
		Com_Error( ERR_DROP, "CM_LoadMap: %s: %s", name, err );
	}
	*outLen = (int)info.total;
	*checksum = info.checksum;
	return out;
#else
	Com_Error( ERR_DROP, "CM_LoadMap: %s is a BSPZ map, which this build cannot decode (built without zstd)", name );
	return NULL;
#endif
}
