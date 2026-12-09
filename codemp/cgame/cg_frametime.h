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
// cg_frametime.h -- the frame-time overlay (cg_frametime.c, UI-093). One hook: CG_FrameTime_Draw beside
// CG_NetReadout_Draw in cg_draw.c's CG_Draw2D. It samples its own clock, registers its own cvars and draws
// in its own corner, so it stays out of the HUD layout code.
#pragma once
void CG_FrameTime_Draw( void );
