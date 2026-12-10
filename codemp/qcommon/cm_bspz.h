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

// xenjk: BSPZ map files (cm_bspz.cpp, qcommon/bspz_codec.h, tools/levelport/bspz)
#pragma once

#include <cstdint>

// the buffer is a BSPZ container (its first four bytes)
bool CM_BspzIs( const void *data, int len );

// decodes a BSPZ container into a new Z_Malloc'd buffer (TAG_BSP_DISKIMAGE, `pad` spare bytes after the file) holding
// the original map file; sets its length and the map checksum the container records (verified: the decoded bytes
// match their stored hashes). Com_Error( ERR_DROP ) if it is damaged or this build cannot decode it.
void *CM_BspzDecode( const char *name, const void *data, int len, int *outLen, uint32_t *checksum, int pad = 0 );
