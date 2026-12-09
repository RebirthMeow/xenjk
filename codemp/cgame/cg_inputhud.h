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
// cg_inputhud.h -- the input overlay (cg_inputhud.c, UI-097). Hooks: CG_InputHud_Draw beside CG_NetReadout_Draw in
// cg_draw.c, CG_InputHud_OnEntityEvent beside the other observers at the top of CG_EntityEvent in cg_event.c.
#pragma once
void CG_InputHud_Draw( void );
void CG_InputHud_OnEntityEvent( const centity_t *cent, int event );
