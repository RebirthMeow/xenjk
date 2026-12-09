/*
===========================================================================
Copyright (C) 2026, xenjk contributors

This file is part of the OpenJK source code.

OpenJK is free software; you can redistribute it and/or modify it
under the terms of the GNU General Public License version 2 as
published by the Free Software Foundation.
===========================================================================
*/

// cg_hudanchor.h -- xenjk: HUD anchoring on wide windows (cg_hudAspect, cg_hudScale, cg_hudMaxAspect)
//
// The HUD is laid out on a 640x480 virtual screen that the renderer stretches over the window. A region of it can be
// pinned to a screen edge or the centre: while an anchor is pushed, every picture, rotated picture, string and 3D
// view cgame draws is moved toward that anchor and drawn at its 4:3 shape (and cg_hudScale). With nothing pushed,
// drawing goes straight to the engine, exactly as before.

#pragma once

#include "cg_public.h"

#define HUDA_LEFT	0	// also HUDA_TOP
#define HUDA_CENTER	1
#define HUDA_RIGHT	2	// also HUDA_BOTTOM
#define HUDA_TOP	0
#define HUDA_BOTTOM	2

void		CG_HudAnchor_HookImports( cgameImport_t *imp );

void		CG_HudAnchorPush( int ax, int ay );				// cg_hudAspect and cg_hudScale
void		CG_HudAnchorPushFixed( int ax, int ay );		// cg_hudAspect only: masks, scoreboard (no cg_hudScale)
void		CG_HudAnchorPushRect( float x, float y, float w, float h );	// left/centre/right by the rect's centre (outer quarters, middle half), top/bottom by halves
struct menuDef_s;
void		CG_HudAnchorPushItem( struct menuDef_s *menu, const char *itemName );	// by a HUD menu item's rect, else the menu's
void		CG_HudAnchorPop( void );
void		CG_HudAnchorReset( void );					// once a frame, before the 2D layer

void		CG_HudPillarboxBegin( void );				// zoom masks at 4:3 ...
void		CG_HudPillarboxEnd( void );					// ... with black sides

qboolean	CG_HudAnchorAspectActive( void );	// the anchor on top draws at the 4:3 shape (callers must not narrow again)
qboolean	CG_HudTextAspect( void );			// cg_hudCharAspect applies (on, and no aspect anchor does it already)
float		CG_HudAspectCoef( void );			// (640*H)/(480*W) under cg_hudAspect, at most 1; else 1
void		CG_HudAnchorRect( float *x, float *y, float *w, float *h );	// the current transform of a 640x480 rect
