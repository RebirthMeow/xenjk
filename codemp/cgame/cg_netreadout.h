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
// cg_netreadout.h -- the net readout, a HUD line (cg_netreadout.c). Hooks: CG_NetReadout_Snapshot beside
// each CG_AddLagometerSnapshotInfo call in cg_snapshot.c, CG_NetReadout_Draw beside CG_DrawLagometer in cg_draw.c.
#pragma once
void CG_NetReadout_Snapshot( const snapshot_t *snap );	// NULL: a snapshot that never arrived
void CG_NetReadout_Draw( void );
const char *CG_NetTable( const char *key );	// a value from the server's net table (bg_nettable.h), "" when not announced
