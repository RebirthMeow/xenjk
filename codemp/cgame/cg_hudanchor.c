/*
===========================================================================
Copyright (C) 2026, xenjk contributors

This file is part of the OpenJK source code.

OpenJK is free software; you can redistribute it and/or modify it
under the terms of the GNU General Public License version 2 as
published by the Free Software Foundation.
===========================================================================
*/

// cg_hudanchor.c -- xenjk: HUD anchoring on wide windows. See cg_hudanchor.h.
//
// cgame owns a copy of the engine's import table (cg_main.c GetModuleAPI, cg_syscalls.c for the legacy path), so the
// picture, string and scene calls can be filtered here before anything captures them (cgDC.drawStretchPic). A pushed
// anchor maps a 640x480 point p to dst + (p - src) * k on each axis:
//   x: left 0 -> L, centre 320 -> 320, right 640 -> R; L and R are the screen edges, or the edges of a centred
//      cg_hudMaxAspect region when the window is wider than that;
//   y: top 0 -> 0, centre 240 -> 240, bottom 480 -> 480;
//   kx = coef * s, ky = s, with coef = (640*H)/(480*W) (at most 1) under cg_hudAspect and s = cg_hudScale.
// So a region keeps its 4:3 shape, holds to its edge, and grows with cg_hudScale about that edge. Strings get the
// renderer's STYLE_ASPECT, which narrows glyphs by the same coef, and their scale times s.

#include "cg_local.h"
#include "cg_hudanchor.h"
#include "qcommon/qfiles.h"	// STYLE_ASPECT
#include "ui/ui_shared.h"	// HUD menus

typedef struct hudAnchor_s {
	qboolean	identity;	// draws exactly as without an anchor
	qboolean	aspect;		// strings get STYLE_ASPECT
	float		kx, ky, s;
	float		srcX, dstX, srcY, dstY;
} hudAnchor_t;

#define MAX_HUD_ANCHORS 16

static hudAnchor_t	anchors[MAX_HUD_ANCHORS];
static int			numAnchors;
static int			overflowAnchors;	// pushes past the stack, so pops still match

static void	(*raw_DrawStretchPic)( float x, float y, float w, float h, float s1, float t1, float s2, float t2, qhandle_t hShader );
static void	(*raw_DrawRotatePic)( float x, float y, float w, float h, float s1, float t1, float s2, float t2, float a1, qhandle_t hShader );
static void	(*raw_DrawRotatePic2)( float x, float y, float w, float h, float s1, float t1, float s2, float t2, float a1, qhandle_t hShader );
static void	(*raw_Font_DrawString)( int ox, int oy, const char *text, const float *rgba, const int setIndex, int iCharLimit, const float scale );
static void	(*raw_RenderScene)( const refdef_t *fd );

float CG_HudAspectCoef( void ) {
	float coef;

	if ( !cg_hudAspect.integer || cgs.glconfig.vidWidth <= 0 || cgs.glconfig.vidHeight <= 0 )
		return 1.0f;
	coef = ( (float)SCREEN_WIDTH * cgs.glconfig.vidHeight ) / ( (float)SCREEN_HEIGHT * cgs.glconfig.vidWidth );
	return coef < 1.0f ? coef : 1.0f;
}

static float HudA_Scale( void ) {
	return Com_Clamp( 0.5f, 2.0f, cg_hudScale.value );
}

static void HudA_Make( hudAnchor_t *a, int ax, int ay, float s ) {
	const float	coef = CG_HudAspectCoef();
	float		half = SCREEN_WIDTH * 0.5f;

	if ( cg_hudMaxAspect.value > 0.0f && cgs.glconfig.vidWidth > 0 && cgs.glconfig.vidHeight > 0 ) {
		const float win = (float)cgs.glconfig.vidWidth / cgs.glconfig.vidHeight;
		if ( win > cg_hudMaxAspect.value )
			half *= cg_hudMaxAspect.value / win;
	}

	a->s = s;
	a->kx = coef * s;
	a->ky = s;
	a->aspect = (qboolean)( coef < 1.0f );

	switch ( ax ) {
	case HUDA_LEFT:		a->srcX = 0.0f;				a->dstX = SCREEN_WIDTH * 0.5f - half;	break;
	default:
	case HUDA_CENTER:	a->srcX = a->dstX = SCREEN_WIDTH * 0.5f;							break;
	case HUDA_RIGHT:	a->srcX = SCREEN_WIDTH;		a->dstX = SCREEN_WIDTH * 0.5f + half;	break;
	}
	switch ( ay ) {
	case HUDA_TOP:		a->srcY = a->dstY = 0.0f;					break;
	default:
	case HUDA_CENTER:	a->srcY = a->dstY = SCREEN_HEIGHT * 0.5f;	break;
	case HUDA_BOTTOM:	a->srcY = a->dstY = SCREEN_HEIGHT;			break;
	}
	a->identity = (qboolean)( a->kx == 1.0f && a->ky == 1.0f && a->srcX == a->dstX && a->srcY == a->dstY );
}

static void HudA_PushMade( int ax, int ay, float s ) {
	if ( numAnchors >= MAX_HUD_ANCHORS ) {
		overflowAnchors++;
		return;
	}
	HudA_Make( &anchors[numAnchors], ax, ay, s );
	numAnchors++;
}

void CG_HudAnchorPush( int ax, int ay ) {
	HudA_PushMade( ax, ay, HudA_Scale() );
}

void CG_HudAnchorPushFixed( int ax, int ay ) {
	HudA_PushMade( ax, ay, 1.0f );
}

void CG_HudAnchorPushRect( float x, float y, float w, float h ) {
	const float	cx = x + w * 0.5f, cy = y + h * 0.5f;
	// the outer quarters hold to their edge: a centred HUD row (XenHud's four numbers) is wider than a third
	const int	ax = cx < SCREEN_WIDTH * 0.25f ? HUDA_LEFT : cx > SCREEN_WIDTH * 0.75f ? HUDA_RIGHT : HUDA_CENTER;
	const int	ay = cy < SCREEN_HEIGHT * 0.5f ? HUDA_TOP : HUDA_BOTTOM;

	CG_HudAnchorPush( ax, ay );
}

// a HUD menu item by where it sits (each item, not the menu: a HUD pack may put a "lefthud" item in the centre);
// the menu's own rect when the item is missing
void CG_HudAnchorPushItem( menuDef_t *menu, const char *itemName ) {
	itemDef_t *item = ( menu && itemName ) ? Menu_FindItemByName( menu, itemName ) : NULL;

	if ( item )
		CG_HudAnchorPushRect( item->window.rect.x, item->window.rect.y, item->window.rect.w, item->window.rect.h );
	else if ( menu )
		CG_HudAnchorPushRect( menu->window.rect.x, menu->window.rect.y, menu->window.rect.w, menu->window.rect.h );
	else
		CG_HudAnchorPush( HUDA_CENTER, HUDA_BOTTOM );
}

void CG_HudAnchorPop( void ) {
	if ( overflowAnchors > 0 )
		overflowAnchors--;
	else if ( numAnchors > 0 )
		numAnchors--;
}

void CG_HudAnchorReset( void ) {
	numAnchors = overflowAnchors = 0;
}

static const hudAnchor_t *HudA_Top( void ) {
	if ( numAnchors <= 0 || anchors[numAnchors - 1].identity )
		return NULL;
	return &anchors[numAnchors - 1];
}

qboolean CG_HudAnchorAspectActive( void ) {
	return (qboolean)( numAnchors > 0 && anchors[numAnchors - 1].aspect );
}

qboolean CG_HudTextAspect( void ) {
	return (qboolean)( cg_hudCharAspect.integer && !CG_HudAnchorAspectActive() );
}

static QINLINE void HudA_Apply( const hudAnchor_t *a, float *x, float *y, float *w, float *h ) {
	*x = a->dstX + ( *x - a->srcX ) * a->kx;
	*y = a->dstY + ( *y - a->srcY ) * a->ky;
	if ( w )
		*w *= a->kx;
	if ( h )
		*h *= a->ky;
}

void CG_HudAnchorRect( float *x, float *y, float *w, float *h ) {
	const hudAnchor_t *a = HudA_Top();

	if ( a )
		HudA_Apply( a, x, y, w, h );
}

static void HUD_DrawStretchPic( float x, float y, float w, float h, float s1, float t1, float s2, float t2, qhandle_t hShader ) {
	const hudAnchor_t *a = HudA_Top();

	if ( a )
		HudA_Apply( a, &x, &y, &w, &h );
	raw_DrawStretchPic( x, y, w, h, s1, t1, s2, t2, hShader );
}

static void HUD_DrawRotatePic( float x, float y, float w, float h, float s1, float t1, float s2, float t2, float a1, qhandle_t hShader ) {
	const hudAnchor_t *a = HudA_Top();

	if ( a )
		HudA_Apply( a, &x, &y, &w, &h );
	raw_DrawRotatePic( x, y, w, h, s1, t1, s2, t2, a1, hShader );
}

static void HUD_DrawRotatePic2( float x, float y, float w, float h, float s1, float t1, float s2, float t2, float a1, qhandle_t hShader ) {
	const hudAnchor_t *a = HudA_Top();

	if ( a )
		HudA_Apply( a, &x, &y, &w, &h );
	raw_DrawRotatePic2( x, y, w, h, s1, t1, s2, t2, a1, hShader );
}

static void HUD_Font_DrawString( int ox, int oy, const char *text, const float *rgba, const int setIndex, int iCharLimit, const float scale ) {
	const hudAnchor_t *a = HudA_Top();
	float x, y;

	if ( !a ) {
		raw_Font_DrawString( ox, oy, text, rgba, setIndex, iCharLimit, scale );
		return;
	}
	x = ox;
	y = oy;
	HudA_Apply( a, &x, &y, NULL, NULL );
	if ( iCharLimit > 0 )	// the renderer reads it as a width in drawn units
		iCharLimit = (int)( iCharLimit * a->kx + 0.5f );
	raw_Font_DrawString( (int)floorf( x + 0.5f ), (int)floorf( y + 0.5f ), text, rgba,
		a->aspect ? ( setIndex | (int)STYLE_ASPECT ) : setIndex, iCharLimit, scale * a->s );
}

// 3D views inside an anchored region (heads, flags, item models): refdef is in window pixels
static void HUD_RenderScene( const refdef_t *fd ) {
	const hudAnchor_t *a = HudA_Top();
	refdef_t r;
	float x, y, w, h;

	if ( !a || cgs.screenXScale <= 0.0f || cgs.screenYScale <= 0.0f ) {
		raw_RenderScene( fd );
		return;
	}
	r = *fd;
	x = r.x / cgs.screenXScale;
	y = r.y / cgs.screenYScale;
	w = r.width / cgs.screenXScale;
	h = r.height / cgs.screenYScale;
	HudA_Apply( a, &x, &y, &w, &h );
	r.x = (int)floorf( x * cgs.screenXScale + 0.5f );
	r.y = (int)floorf( y * cgs.screenYScale + 0.5f );
	r.width = (int)floorf( w * cgs.screenXScale + 0.5f );
	r.height = (int)floorf( h * cgs.screenYScale + 0.5f );
	if ( r.width < 1 )	// (a tiny view scaled down rounds to nothing)
		r.width = 1;
	if ( r.height < 1 )
		r.height = 1;
	raw_RenderScene( &r );
}

// binocular and Disruptor masks: drawn at their 4:3 shape in the centre with opaque black sides, so the correction
// never shows more of the world than a 4:3 screen (cg_hudAspect; UI-041)
void CG_HudPillarboxBegin( void ) {
	CG_HudAnchorPushFixed( HUDA_CENTER, HUDA_CENTER );
}

void CG_HudPillarboxEnd( void ) {
	static const vec4_t black = { 0.0f, 0.0f, 0.0f, 1.0f };
	const float side = SCREEN_WIDTH * 0.5f * ( 1.0f - CG_HudAspectCoef() );

	CG_HudAnchorPop();
	if ( side <= 0.0f )
		return;
	trap->R_SetColor( black );
	raw_DrawStretchPic( 0.0f, 0.0f, side, SCREEN_HEIGHT, 0, 0, 0, 0, cgs.media.whiteShader );
	raw_DrawStretchPic( SCREEN_WIDTH - side, 0.0f, side, SCREEN_HEIGHT, 0, 0, 0, 0, cgs.media.whiteShader );
	trap->R_SetColor( NULL );
}

void CG_HudAnchor_HookImports( cgameImport_t *imp ) {
	raw_DrawStretchPic = imp->R_DrawStretchPic;
	raw_DrawRotatePic = imp->R_DrawRotatePic;
	raw_DrawRotatePic2 = imp->R_DrawRotatePic2;
	raw_Font_DrawString = imp->R_Font_DrawString;
	raw_RenderScene = imp->R_RenderScene;

	imp->R_DrawStretchPic = HUD_DrawStretchPic;
	imp->R_DrawRotatePic = HUD_DrawRotatePic;
	imp->R_DrawRotatePic2 = HUD_DrawRotatePic2;
	imp->R_Font_DrawString = HUD_Font_DrawString;
	imp->R_RenderScene = HUD_RenderScene;
	numAnchors = overflowAnchors = 0;
}
