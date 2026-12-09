/*
===========================================================================
Copyright (C) 2026, xenjk contributors

This file is part of the OpenJK source code.

OpenJK is free software; you can redistribute it and/or modify it
under the terms of the GNU General Public License version 2 as
published by the Free Software Foundation.
===========================================================================
*/

// ui_aspect.c -- xenjk: the stock menus at 4:3 on wide windows (ui_menuAspect), and the menu cursor in window pixels
// (ui_cursorSpeed; UI-012..014).
//
// The UI module owns a copy of the engine's import table (GetModuleAPI, ui_syscalls.c for the legacy path), so the
// picture, string and scene calls can be filtered before ui_shared captures them. While the menus paint
// (UI_MenuAspectBegin/End around Menu_PaintAll), a 640x480 point x maps to 320 + (x - 320) * coef, with
// coef = (640*H)/(480*W) (at most 1): the menus draw in a centred 4:3 area. A picture covering the whole 640x480
// screen (a menu background) is drawn at 4:3 too, with black sides, out of a game; in a game it still fills the
// window. y is unchanged. The cursor is kept as a float in window pixels;
// the stock 640x480 cursor is derived from it through the inverse of that map, so hit tests match what is drawn, and
// xenui (RmlUi), which draws through its own renderer interface, gets the window pixels themselves.

#include "ui_local.h"
#include "qcommon/qfiles.h"	// STYLE_ASPECT

static void	(*raw_DrawStretchPic)( float x, float y, float w, float h, float s1, float t1, float s2, float t2, qhandle_t hShader );
static void	(*raw_Font_DrawString)( int ox, int oy, const char *text, const float *rgba, const int setIndex, int iCharLimit, const float scale );
static void	(*raw_RenderScene)( const refdef_t *fd );

static qboolean	menuAspectOn;		// between UI_MenuAspectBegin and End
static qboolean	menuPillarbox;		// and out of a game: whole-screen pictures at 4:3 too, black sides
static float	menuCoef = 1.0f;	// the coef while on

// the menu cursor in window pixels
static qboolean	cursorStarted;
static float	cursorPx, cursorPy;
static int		cursorLastX = -1, cursorLastY = -1;	// the 640x480 cursor last derived: anything else set it

static float UI_WindowCoef( void ) {
	const glconfig_t *gl = &uiInfo.uiDC.glconfig;
	float coef;

	if ( gl->vidWidth <= 0 || gl->vidHeight <= 0 )
		return 1.0f;
	coef = ( (float)SCREEN_WIDTH * gl->vidHeight ) / ( (float)SCREEN_HEIGHT * gl->vidWidth );
	return coef < 1.0f ? coef : 1.0f;
}

// the coef the menus are drawn with: 1 when ui_menuAspect is off or the window is 4:3 or narrower
float UI_MenuAspectCoef( void ) {
	return ui_menuAspect.integer ? UI_WindowCoef() : 1.0f;
}

// where the menus draw a 640x480 x (ui_menuAspect), for whole-screen model views that place a figure themselves
float UI_MenuAspectX( float x ) {
	return SCREEN_WIDTH * 0.5f + ( x - SCREEN_WIDTH * 0.5f ) * UI_MenuAspectCoef();
}

// Out of a game the menus' whole-screen pictures are backdrops, drawn at 4:3 with black sides (their edge glows were
// made to sit under the stock side frames; owner, 2026-12-09). In a game they are overlays on the world and still
// fill the window, as does the player screen's backdrop; a whole-window 3D view (its stage) is never narrowed.
void UI_MenuAspectBegin( void ) {
	static const vec4_t black = { 0.0f, 0.0f, 0.0f, 1.0f };
	uiClientState_t cs;

	menuCoef = UI_MenuAspectCoef();
	menuAspectOn = (qboolean)( menuCoef < 1.0f );
	menuPillarbox = qfalse;
	if ( menuAspectOn ) {
		trap->GetClientState( &cs );
		menuPillarbox = (qboolean)( cs.connState < CA_CONNECTED );
	}
	if ( menuPillarbox ) {
		const float side = SCREEN_WIDTH * 0.5f * ( 1.0f - menuCoef );
		trap->R_SetColor( black );
		raw_DrawStretchPic( 0, 0, side, SCREEN_HEIGHT, 0, 0, 0, 0, uiInfo.uiDC.whiteShader );
		raw_DrawStretchPic( SCREEN_WIDTH - side, 0, side, SCREEN_HEIGHT, 0, 0, 0, 0, uiInfo.uiDC.whiteShader );
		trap->R_SetColor( NULL );
	}
}

void UI_MenuAspectEnd( void ) {
	menuAspectOn = qfalse;
	menuPillarbox = qfalse;
}

static QINLINE qboolean UI_FullScreenRect( float x, float y, float w, float h ) {
	return (qboolean)( x <= 0.0f && y <= 0.0f && x + w >= SCREEN_WIDTH && y + h >= SCREEN_HEIGHT );
}

static QINLINE float UI_MapX( float x ) {
	return SCREEN_WIDTH * 0.5f + ( x - SCREEN_WIDTH * 0.5f ) * menuCoef;
}

static void UIA_DrawStretchPic( float x, float y, float w, float h, float s1, float t1, float s2, float t2, qhandle_t hShader ) {
	if ( menuAspectOn && ( menuPillarbox || !UI_FullScreenRect( x, y, w, h ) ) ) {
		x = UI_MapX( x );
		w *= menuCoef;
	}
	raw_DrawStretchPic( x, y, w, h, s1, t1, s2, t2, hShader );
}

static void UIA_Font_DrawString( int ox, int oy, const char *text, const float *rgba, const int setIndex, int iCharLimit, const float scale ) {
	if ( !menuAspectOn ) {
		raw_Font_DrawString( ox, oy, text, rgba, setIndex, iCharLimit, scale );
		return;
	}
	if ( iCharLimit > 0 )	// the renderer reads it as a width in drawn units
		iCharLimit = (int)( iCharLimit * menuCoef + 0.5f );
	raw_Font_DrawString( (int)floorf( UI_MapX( ox ) + 0.5f ), oy, text, rgba, setIndex | (int)STYLE_ASPECT, iCharLimit, scale );
}

// model views (refdef in window pixels): narrowed about the window's centre, the vertical field of view kept
static void UIA_RenderScene( const refdef_t *fd ) {
	refdef_t r;
	float cx, w, sx, sy;

	if ( !menuAspectOn || fd->width <= 0 || fd->height <= 0 ) {
		raw_RenderScene( fd );
		return;
	}
	// a whole-window view (the player screen's stage) stays whole, like a backdrop; the picker places its figure
	// through UI_MenuAspectX. The picker insets its view by one 640x480 unit a side, so the test allows two.
	sx = 2.0f * uiInfo.uiDC.xscale;
	sy = 2.0f * uiInfo.uiDC.yscale;
	if ( fd->x <= sx && fd->y <= sy && fd->x + fd->width >= uiInfo.uiDC.glconfig.vidWidth - sx
		&& fd->y + fd->height >= uiInfo.uiDC.glconfig.vidHeight - sy ) {
		raw_RenderScene( fd );
		return;
	}
	r = *fd;
	cx = uiInfo.uiDC.glconfig.vidWidth * 0.5f;
	w = r.width * menuCoef;
	r.x = (int)floorf( cx + ( r.x - cx ) * menuCoef + 0.5f );
	r.width = (int)floorf( w + 0.5f );
	if ( r.width < 1 )
		r.width = 1;
	r.fov_x = atan2f( (float)r.width, r.height / tanf( r.fov_y * (float)M_PI / 360.0f ) ) * ( 360.0f / (float)M_PI );
	raw_RenderScene( &r );
}

void UI_Aspect_HookImports( uiImport_t *imp ) {
	raw_DrawStretchPic = imp->R_DrawStretchPic;
	raw_Font_DrawString = imp->R_Font_DrawString;
	raw_RenderScene = imp->R_RenderScene;

	imp->R_DrawStretchPic = UIA_DrawStretchPic;
	imp->R_Font_DrawString = UIA_Font_DrawString;
	imp->R_RenderScene = UIA_RenderScene;
}

/*
==================
The cursor
==================
*/

// window pixels -> the stock 640x480 cursor, through the menus' map
static void UI_CursorDerive( void ) {
	const glconfig_t *gl = &uiInfo.uiDC.glconfig;
	const float coef = UI_MenuAspectCoef();
	float vx, vy;

	vx = cursorPx * SCREEN_WIDTH / gl->vidWidth;
	vy = cursorPy * SCREEN_HEIGHT / gl->vidHeight;
	vx = SCREEN_WIDTH * 0.5f + ( vx - SCREEN_WIDTH * 0.5f ) / coef;
	// the sides outside the 4:3 area map past 0 and 640: they stay one unit out, so they never hover or click an item
	// that touches the area's edge (UI_CursorSync compares with the same value)
	uiInfo.uiDC.cursorx = Com_Clampi( -1, SCREEN_WIDTH + 1, (int)floorf( Com_Clamp( -2.0f, SCREEN_WIDTH + 2.0f, vx ) + 0.5f ) );
	uiInfo.uiDC.cursory = (int)floorf( Com_Clamp( 0.0f, SCREEN_HEIGHT, vy ) + 0.5f );
	cursorLastX = uiInfo.uiDC.cursorx;
	cursorLastY = uiInfo.uiDC.cursory;
}

// the window position of a 640x480 cursor that something else set (ui_player.c's scripted cursor, a menu warp)
static void UI_CursorFollowStock( void ) {
	const glconfig_t *gl = &uiInfo.uiDC.glconfig;
	const float vx = SCREEN_WIDTH * 0.5f + ( uiInfo.uiDC.cursorx - SCREEN_WIDTH * 0.5f ) * UI_MenuAspectCoef();

	cursorPx = vx * gl->vidWidth / SCREEN_WIDTH;
	cursorPy = (float)uiInfo.uiDC.cursory * gl->vidHeight / SCREEN_HEIGHT;
	cursorLastX = uiInfo.uiDC.cursorx;
	cursorLastY = uiInfo.uiDC.cursory;
}

static void UI_CursorStart( void ) {
	const glconfig_t *gl = &uiInfo.uiDC.glconfig;

	if ( cursorStarted || gl->vidWidth <= 0 || gl->vidHeight <= 0 )
		return;
	cursorStarted = qtrue;
	cursorPx = gl->vidWidth * 0.5f;	// the first menu opens with the cursor in the middle, not the top left corner
	cursorPy = gl->vidHeight * 0.5f;
	UI_CursorDerive();
}

// start the cursor, and follow the stock cursor if something else moved it; qfalse before the window is known
static qboolean UI_CursorSync( void ) {
	const glconfig_t *gl = &uiInfo.uiDC.glconfig;

	if ( gl->vidWidth <= 0 || gl->vidHeight <= 0 )
		return qfalse;
	UI_CursorStart();
	if ( uiInfo.uiDC.cursorx != cursorLastX || uiInfo.uiDC.cursory != cursorLastY )
		UI_CursorFollowStock();
	return qtrue;
}

// raw mouse counts: one count moves the cursor H/480 window pixels across and down (the stock vertical speed;
// across it was W/640, so 2.67 times as fast on 32:9), times ui_cursorSpeed
void UI_CursorMove( int dx, int dy ) {
	const glconfig_t *gl = &uiInfo.uiDC.glconfig;
	float k;

	if ( !UI_CursorSync() ) {
		uiInfo.uiDC.cursorx = Com_Clampi( 0, SCREEN_WIDTH, uiInfo.uiDC.cursorx + dx );
		uiInfo.uiDC.cursory = Com_Clampi( 0, SCREEN_HEIGHT, uiInfo.uiDC.cursory + dy );
		return;
	}

	k = ( gl->vidHeight / (float)SCREEN_HEIGHT ) * Com_Clamp( 0.1f, 10.0f, ui_cursorSpeed.value );
	cursorPx = Com_Clamp( 0.0f, gl->vidWidth - 1.0f, cursorPx + dx * k );
	cursorPy = Com_Clamp( 0.0f, gl->vidHeight - 1.0f, cursorPy + dy * k );
	UI_CursorDerive();
}

// the cursor in window pixels, for xenui
int UI_CursorPixelX( void ) {
	if ( !UI_CursorSync() )
		return uiInfo.uiDC.cursorx;
	return (int)cursorPx;
}

int UI_CursorPixelY( void ) {
	if ( !UI_CursorSync() )
		return uiInfo.uiDC.cursory;
	return (int)cursorPy;
}

// the cursor art (40x40) at the window position, at its own shape on any window
void UI_CursorDraw( qhandle_t shader ) {
	const glconfig_t *gl = &uiInfo.uiDC.glconfig;
	float x, y;

	if ( !UI_CursorSync() ) {
		raw_DrawStretchPic( uiInfo.uiDC.cursorx, uiInfo.uiDC.cursory, 40.0f, 40.0f, 0, 0, 1, 1, shader );
		return;
	}
	x = cursorPx * SCREEN_WIDTH / gl->vidWidth;
	y = cursorPy * SCREEN_HEIGHT / gl->vidHeight;
	raw_DrawStretchPic( x, y, 40.0f * UI_WindowCoef(), 40.0f, 0, 0, 1, 1, shader );
}
