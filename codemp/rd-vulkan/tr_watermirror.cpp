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
=============================================================================

CHARACTERS MIRRORED IN THE WATER (r_sceneWaterChars)

The render scene's water reflects what the screen holds (scene_ssr.comp), and characters are left out of that on
purpose (scene_capture.comp: their last-frame silhouette trailed behind a turning view). This draws them as a real
mirror instead: after the eye view, the Ghoul2 models near the water (the nearest few, standing within reach of its
plane) are drawn from the eye mirrored in the plane, PV_MIRROR (culling flipped, first-person models out, the player's
own body in, the near plane cut along the water so a wading body's legs stay under it). The view is cropped to the
window's rectangle their reflections can fall in (R_WaterMirrorRect), and drawn over the top left of a fixed square
target (r_sceneWaterCharsSize, r_sceneWaterCharsSamples, cleared to alpha 0) at up to r_sceneWaterCharsScale texels
per pixel of it, so a figure gets the target's texels however small it is on screen, and a resized window keeps it.
The samples are resolved into a mipmapped image (vk_water_mirror_mips). First, with r_sceneWaterCharsOcclude, the
world's opaque depth from the mirrored eye (the view culled with the frame's scene views: vk_scene_draw_water_chars),
so a figure behind a wall or a ship does not mirror past it.

vk_begin_frame draws it before any pass of the frame, after the shadow tiles; the same frame's water (scene.frag
charMirrorAt, draw set binding 35) reads it at its own pixel nudged by the ripples as the water bends a reflected ray:
by twice its tilt times the distance to what it meets (the nearest caster's; r_sceneWaterCharsRipple), so the
reflection meets a wading figure's legs and breaks up further out; its levels soften it with that distance
(r_sceneWaterCharsSoft) and where the nudge changes fast. The target is premultiplied, alpha the coverage: an additive
surface (a saber's blades, mirrored with the caster holding them) adds light and covers nothing (vk_pipelines.cpp
keeps its alpha). r_sceneWaterChars 2 shows the target alone on the water, 3 its alpha.

The plane is one per frame: the largest flat water below the eye (R_SceneWaterPlane); water at other heights shows
none. The casters are bounded (WATER_MIRROR_*).

=============================================================================
*/

#include "tr_local.h"
#include "vk_rt.h"

#define WATER_MIRROR_MAX		8		// the nearest casters
#define WATER_MIRROR_REACH		4096.0f	// from the eye, across the water
#define WATER_MIRROR_ABOVE		640.0f	// a caster's origin over the plane at most (a jump off the bank still mirrors)
#define WATER_MIRROR_BELOW		64.0f	// and under it (wading, swimming)
#define WATER_MIRROR_BLADE		160.0f	// a saber blade's base from its wielder's origin at most

// m (column-major, as the view's matrices) times v
static void WM_Transform( const float *m, const float *v, float *out )
{
	for ( int r = 0; r < 4; r++ )
		out[r] = m[r] * v[0] + m[4 + r] * v[1] + m[8 + r] * v[2] + m[12 + r] * v[3];
}

/*
================
R_WaterMirrorRect

The window's rectangle (pixels from the top left, as gl_FragCoord) holding the casters' reflections in the plane z = h
as the eye sees them: each one's box (head room over its origin, its feet under it; wider with a blade) mirrored in the
plane and projected; the whole view where a corner lies behind the eye. False when nothing of it is on screen
================
*/
static qboolean R_WaterMirrorRect( const viewParms_t *eye, const float h, const int *ents, const qboolean *armed, const int n,
	float rect[4] )
{
	const float vx = (float)eye->viewportX, vw = (float)eye->viewportWidth, vh = (float)eye->viewportHeight;
	const float top = (float)( glConfig.vidHeight - ( eye->viewportY + eye->viewportHeight ) );
	float lo[2] = { 1e9f, 1e9f }, hi[2] = { -1e9f, -1e9f };
	qboolean whole = qfalse;

	for ( int i = 0; i < n && !whole; i++ ) {
		const float *o = tr.refdef.entities[ents[i]].e.origin;
		const float r = armed[i] ? 112.0f : 64.0f;
		for ( int c = 0; c < 8; c++ ) {
			float p[4], v[4], q[4];
			p[0] = o[0] + ( ( c & 1 ) ? r : -r );
			p[1] = o[1] + ( ( c & 2 ) ? r : -r );
			p[2] = 2.0f * h - ( o[2] + ( ( c & 4 ) ? 112.0f : -48.0f ) );
			p[3] = 1.0f;
			WM_Transform( eye->world.modelViewMatrix, p, v );
			WM_Transform( eye->projectionMatrix, v, q );
			if ( q[3] < 1.0f ) {
				whole = qtrue;
				break;
			}
			const float x = vx + ( q[0] / q[3] * 0.5f + 0.5f ) * vw, y = top + ( 0.5f - q[1] / q[3] * 0.5f ) * vh;
			lo[0] = MIN( lo[0], x ); hi[0] = MAX( hi[0], x );
			lo[1] = MIN( lo[1], y ); hi[1] = MAX( hi[1], y );
		}
	}
	if ( whole ) {
		lo[0] = vx; hi[0] = vx + vw;
		lo[1] = top; hi[1] = top + vh;
	}
	rect[0] = floorf( MAX( lo[0] - 4.0f, vx ) );
	rect[1] = floorf( MAX( lo[1] - 4.0f, top ) );
	rect[2] = ceilf( MIN( hi[0] + 4.0f, vx + vw ) );
	rect[3] = ceilf( MIN( hi[1] + 4.0f, top + vh ) );
	return ( rect[2] - rect[0] >= 2.0f && rect[3] - rect[1] >= 2.0f ) ? qtrue : qfalse;
}

/*
================
R_WaterMirrorFrustum

The cropped mirror view's culling planes from its matrices (its sides, Gribb and Hartmann), and the water for the near
one: what lies under the plane (past the wading depth) is not in the mirror
================
*/
static void R_WaterMirrorFrustum( viewParms_t *vp, const float h )
{
	float c[16];
	for ( int col = 0; col < 4; col++ )
		WM_Transform( vp->projectionMatrix, &vp->world.modelViewMatrix[col * 4], &c[col * 4] );
	for ( int i = 0; i < 4; i++ ) {
		const int row = i >> 1;
		const float s = ( i & 1 ) ? -1.0f : 1.0f;
		vec3_t nrm;
		nrm[0] = c[3] + s * c[row];
		nrm[1] = c[7] + s * c[4 + row];
		nrm[2] = c[11] + s * c[8 + row];
		const float d = c[15] + s * c[12 + row];
		const float len = VectorLength( nrm );
		if ( len <= 0.0f )
			continue;
		VectorScale( nrm, 1.0f / len, vp->frustum[i].normal );
		vp->frustum[i].dist = -d / len;
		vp->frustum[i].type = PLANE_NON_AXIAL;
		SetPlaneSignbits( &vp->frustum[i] );
	}
	VectorSet( vp->frustum[4].normal, 0.0f, 0.0f, 1.0f );
	vp->frustum[4].dist = h - WATER_MIRROR_BELOW;
	vp->frustum[4].type = PLANE_NON_AXIAL;
	SetPlaneSignbits( &vp->frustum[4] );
}

/*
================
R_RenderWaterMirror

After the eye view (RE_RenderScene): the mirrored view and its draw surfaces, routed to backEndData->waterMirrorCmd
================
*/
void R_RenderWaterMirror( const viewParms_t *eye )
{
	int		ents[WATER_MIRROR_MAX];
	float	dist[WATER_MIRROR_MAX];
	int		n = 0, i, k;
	float	h;

	// r_sceneWaterScene: the render scene mirrored too, over the whole view (the characters with it where r_sceneWaterChars)
	const qboolean charsOn = ( r_sceneWaterChars && r_sceneWaterChars->value > 0.0f && r_drawentities->integer ) ? qtrue : qfalse;
	const qboolean sceneOn = ( r_sceneWaterScene && vk_scene_water_scene_ready() && Scene_Env( r_sceneWaterScene )->integer ) ? qtrue : qfalse;
	if ( ( !charsOn && !sceneOn ) || !vk.waterMirror.framebuffer
		|| vk_rt_water_reflect() )	// (r_rtWaterReflect: the traced water holds the characters and the scene)
		return;
	if ( !tr.world || ( tr.refdef.rdflags & ( RDF_NOWORLDMODEL | RDF_SKYBOXPORTAL ) ) || eye->portalView != PV_NONE || !eye->sceneView
		|| eye->targetCube != nullptr || backEndData->waterMirrorCmd )	// (one a frame: the first eye view's)
		return;
	if ( !R_SceneWaterPlane( eye->ori.origin, &h ) || eye->ori.origin[2] <= h + 1.0f )
		return;

	// (the characters, and their blades, with the scene's mirror too: the screen's reflection under it is covered)
	for ( i = 0; i < tr.refdef.num_entities && ( charsOn || ( sceneOn && r_drawentities->integer ) ); i++ ) {
		const trRefEntity_t *ent = &tr.refdef.entities[i];
		float d;

		if ( ent->e.reType != RT_MODEL || !ent->e.ghoul2 || ( ent->e.renderfx & RF_FIRST_PERSON ) )
			continue;
		if ( ent->e.origin[2] - h > WATER_MIRROR_ABOVE || ent->e.origin[2] - h < -WATER_MIRROR_BELOW )
			continue;
		d = Distance( ent->e.origin, eye->ori.origin );
		if ( d > WATER_MIRROR_REACH )
			continue;
		for ( k = n; k > 0 && dist[k - 1] > d; k-- ) {
			if ( k < WATER_MIRROR_MAX ) {
				ents[k] = ents[k - 1];
				dist[k] = dist[k - 1];
			}
		}
		if ( k < WATER_MIRROR_MAX ) {
			ents[k] = i;
			dist[k] = d;
			if ( n < WATER_MIRROR_MAX )
				n++;
		}
	}
	if ( !n && !sceneOn )
		return;

	// the eye mirrored in the plane z = h: every axis's z negated (a left-handed view: PV_MIRROR flips the culling),
	// the near plane cut along the water (R_SetupProjectionZ's oblique clip: what lies under it is not drawn)
	viewParms_t parms = *eye;
	parms.ori.origin[2] = 2.0f * h - eye->ori.origin[2];
	for ( k = 0; k < 3; k++ )
		parms.ori.axis[k][2] = -eye->ori.axis[k][2];
	parms.portalView = PV_MIRROR;
	VectorSet( parms.portalPlane.normal, 0.0f, 0.0f, 1.0f );
	parms.portalPlane.dist = h;
	parms.portalPlane.type = PLANE_Z;
	SetPlaneSignbits( &parms.portalPlane );
	parms.waterMirror = sceneOn ? 2 : 1;
	parms.sceneView = 0;
	parms.sunCascade = 0;
	parms.charShadow = 0;
	parms.selfShadowSlot = 0;
#ifdef USE_PMLIGHT
	parms.num_dlights = 0;	// (the lit surfaces' pass is the main view's)
#endif

	// their saber blades (cgame's glow and core: entities of their own) within reach of one of them
	int blades[MAX_REFENTITIES > 64 ? 64 : MAX_REFENTITIES], numBlades = 0;
	qboolean armed[WATER_MIRROR_MAX];
	Com_Memset( armed, 0, sizeof( armed ) );
	for ( i = 0; i < tr.refdef.num_entities && numBlades < (int)ARRAY_LEN( blades ); i++ ) {
		const trRefEntity_t *ent = &tr.refdef.entities[i];

		if ( ent->e.reType != RT_SABER_GLOW && ent->e.reType != RT_LINE )
			continue;
		for ( k = 0; k < n; k++ ) {
			if ( DistanceSquared( ent->e.origin, tr.refdef.entities[ents[k]].e.origin ) < WATER_MIRROR_BLADE * WATER_MIRROR_BLADE ) {
				blades[numBlades++] = i;
				armed[k] = qtrue;
				break;
			}
		}
	}

	// where their reflections can fall on the screen: each caster's box (wider with a blade) mirrored in the plane, seen
	// from the eye (the mirrored eye sees a point where the eye sees its mirror image); the mirror view is cropped to
	// that rectangle and drawn over the target's used part, so a figure gets the target's texels however small it is
	float rect[4];
	if ( sceneOn ) {	// (the scene's reflection can fall anywhere on the water: the whole view, at r_sceneWaterSceneScale)
		rect[0] = (float)eye->viewportX;
		rect[1] = (float)( glConfig.vidHeight - ( eye->viewportY + eye->viewportHeight ) );
		rect[2] = rect[0] + (float)eye->viewportWidth;
		rect[3] = rect[1] + (float)eye->viewportHeight;
	} else if ( !R_WaterMirrorRect( eye, h, ents, armed, n, rect ) )
		return;
	const float scale = sceneOn ? Com_Clamp( 0.125f, 2.0f, r_sceneWaterSceneScale->value ) : Com_Clamp( 0.25f, 4.0f, r_sceneWaterCharsScale->value );
	const int usedW = (int)Com_Clamp( 16.0f, (float)vk.waterMirror.width, ceilf( ( rect[2] - rect[0] ) * scale ) );
	const int usedH = (int)Com_Clamp( 16.0f, (float)vk.waterMirror.height, ceilf( ( rect[3] - rect[1] ) * scale ) );
	// (get_viewport_rect counts viewportY from the target's bottom: the used part at its top left)
	parms.viewportX = 0;
	parms.viewportY = vk.waterMirror.height - usedH;
	parms.viewportWidth = usedW;
	parms.viewportHeight = usedH;
	parms.scissorX = 0;
	parms.scissorY = parms.viewportY;
	parms.scissorWidth = usedW;
	parms.scissorHeight = usedH;

	tr.viewCount++;
	tr.viewParms = parms;
	tr.viewParms.frameSceneNum = tr.frameSceneNum;
	tr.viewParms.frameCount = tr.frameCount;
	R_RotateForViewer( &tr.ori, &tr.viewParms );
	R_SetupProjection( &tr.viewParms, r_zproj->value, qtrue );
	{	// cropped to the rectangle: x' = (x - c) / s in the eye's normalised device space (y up), before the oblique clip
		// (R_SetupProjectionZ takes the frustum's corners from these rows); row 3 is (0, 0, -1, 0)
		// (rect: window pixels from the top left, as gl_FragCoord; the eye's viewport counts y from the bottom)
		const float W = (float)eye->viewportWidth, H = (float)eye->viewportHeight;
		const float top = (float)( glConfig.vidHeight - ( eye->viewportY + eye->viewportHeight ) );
		const float x0 = 2.0f * ( rect[0] - eye->viewportX ) / W - 1.0f, x1 = 2.0f * ( rect[2] - eye->viewportX ) / W - 1.0f;
		const float y0 = 1.0f - 2.0f * ( rect[3] - top ) / H, y1 = 1.0f - 2.0f * ( rect[1] - top ) / H;
		const float cx = 0.5f * ( x0 + x1 ), sx = 0.5f * ( x1 - x0 ), cy = 0.5f * ( y0 + y1 ), sy = 0.5f * ( y1 - y0 );
		float *m = tr.viewParms.projectionMatrix;
		m[0] /= sx; m[4] /= sx; m[8] = ( m[8] + cx ) / sx; m[12] /= sx;
		m[1] /= sy; m[5] /= sy; m[9] = ( m[9] + cy ) / sy; m[13] /= sy;
	}
	R_SetupProjectionZ( &tr.viewParms );
	R_WaterMirrorFrustum( &tr.viewParms, h );
	// how far along the mirrored eye's view its farthest caster's box reaches (with a blade's): what lies past that
	// hides none of them (R_SceneAddView's far plane for the world's depth)
	tr.viewParms.waterMirrorReach = 0.0f;
	for ( i = 0; i < n && !sceneOn; i++ ) {	// (the scene's mirror: all of it, no far cut)
		vec3_t o;
		VectorSubtract( tr.refdef.entities[ents[i]].e.origin, tr.viewParms.ori.origin, o );
		tr.viewParms.waterMirrorReach = MAX( tr.viewParms.waterMirrorReach, DotProduct( o, tr.viewParms.ori.axis[0] ) + ( armed[i] ? 224.0f : 160.0f ) );
	}
	// the draws flip the clip's y by negating [5] alone (get_mvp_transform, Scene_DrawView: exact for a view centred
	// vertically, [9] 0); the crop's vertical offset in [9] is flipped here to match (the frustum and the oblique clip
	// above took the matrix as it is)
	tr.viewParms.projectionMatrix[9] = -tr.viewParms.projectionMatrix[9];
	tr.viewParms.sceneView = R_SceneAddView( &tr.viewParms );	// (r_sceneWaterCharsOcclude: the world's depth, vk_scene.cpp)

	const int firstDrawSurf = tr.refdef.numDrawSurfs;
	for ( i = 0; i < n; i++ )
		R_AddEntitySurface( &tr.refdef, &tr.refdef.entities[ents[i]], ents[i] );
	for ( i = 0; i < numBlades; i++ )
		R_AddEntitySurface( &tr.refdef, &tr.refdef.entities[blades[i]], blades[i] );
	int numDrawSurfs = tr.refdef.numDrawSurfs;
	if ( numDrawSurfs > MAX_DRAWSURFS )
		numDrawSurfs = MAX_DRAWSURFS;
	if ( r_sceneWaterChars->integer == 4 ) {	// (4: its alpha, and this frame's crop printed)
		ri.Printf( PRINT_ALL, "water chars: plane %.1f eye %.0f %.0f %.0f rect %.0f %.0f %.0f %.0f used %i %i casters %i scene view %i\n", h,
			eye->ori.origin[0], eye->ori.origin[1], eye->ori.origin[2], rect[0], rect[1], rect[2], rect[3], usedW, usedH, n,
			tr.viewParms.sceneView );
		for ( i = 0; i < n; i++ ) {
			const float *o = tr.refdef.entities[ents[i]].e.origin;
			ri.Printf( PRINT_ALL, "  caster %i: %.0f %.0f %.0f%s\n", ents[i], o[0], o[1], o[2], armed[i] ? " armed" : "" );
		}
	}
	backEndData->waterMirrorZ = h;
	backEndData->waterMirrorScene = ( sceneOn && tr.viewParms.sceneView ) ? qtrue : qfalse;
	Vector4Copy( rect, backEndData->waterMirrorRect );
	backEndData->waterMirrorUsed[0] = usedW;
	backEndData->waterMirrorUsed[1] = usedH;
	for ( i = 0; i < 8; i++ ) {
		const float *o = i < n ? tr.refdef.entities[ents[i]].e.origin : NULL;
		backEndData->waterMirrorCasters[i][0] = o ? o[0] : 1e9f;
		backEndData->waterMirrorCasters[i][1] = o ? o[1] : 1e9f;
		backEndData->waterMirrorCasters[i][2] = o ? o[2] : 0.0f;
		backEndData->waterMirrorCasters[i][3] = 0.0f;
	}
	R_SortDrawSurfs( tr.refdef.drawSurfs + firstDrawSurf, numDrawSurfs - firstDrawSurf );
}

/*
=============================================================================

The target: a fixed square (r_sceneWaterCharsSize) the cropped mirror view is drawn over the top left of, colour (the
main view's format) and depth at r_sceneWaterCharsSamples, resolved into a mipmapped image the water samples (its
levels soften the figure where the ripples' shift changes fast: scene.frag charMirrorAt); lives with the device
(vk_create_sun_shadow's), so a resized window keeps it

=============================================================================
*/

static void vk_water_mirror_image( VkFormat format, VkImageUsageFlags usage, VkImageAspectFlags aspect, int samples, int levels,
	VkImage *image, VkDeviceMemory *memory, VkImageView *view, const char *name )
{
	VkImageCreateInfo desc;
	VkMemoryRequirements reqs;
	VkMemoryAllocateInfo alloc;
	VkImageViewCreateInfo vdesc;

	Com_Memset( &desc, 0, sizeof( desc ) );
	desc.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
	desc.imageType = VK_IMAGE_TYPE_2D;
	desc.format = format;
	desc.extent.width = vk.waterMirror.width;
	desc.extent.height = vk.waterMirror.height;
	desc.extent.depth = 1;
	desc.mipLevels = levels;
	desc.arrayLayers = 1;
	desc.samples = (VkSampleCountFlagBits)samples;
	desc.tiling = VK_IMAGE_TILING_OPTIMAL;
	desc.usage = usage;
	desc.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
	desc.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	VK_CHECK( qvkCreateImage( vk.device, &desc, NULL, image ) );

	qvkGetImageMemoryRequirements( vk.device, *image, &reqs );
	Com_Memset( &alloc, 0, sizeof( alloc ) );
	alloc.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
	alloc.allocationSize = reqs.size;
	alloc.memoryTypeIndex = vk_find_memory_type( reqs.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT );
	VK_ALLOCATE_MEMORY_CHECK( vk.device, &alloc, memory, name );
	VK_CHECK( qvkBindImageMemory( vk.device, *image, *memory, 0 ) );
	VK_SET_OBJECT_NAME( *image, name, VK_DEBUG_REPORT_OBJECT_TYPE_IMAGE_EXT );

	Com_Memset( &vdesc, 0, sizeof( vdesc ) );
	vdesc.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
	vdesc.image = *image;
	vdesc.viewType = VK_IMAGE_VIEW_TYPE_2D;
	vdesc.format = format;
	vdesc.components.r = vdesc.components.g = vdesc.components.b = vdesc.components.a = VK_COMPONENT_SWIZZLE_IDENTITY;
	vdesc.subresourceRange.aspectMask = aspect;
	vdesc.subresourceRange.levelCount = levels;
	vdesc.subresourceRange.layerCount = 1;
	VK_CHECK( qvkCreateImageView( vk.device, &vdesc, NULL, view ) );
}

// a view of the resolved image's level 0 alone (the render pass's attachment)
static VkImageView vk_water_mirror_level0( void )
{
	VkImageViewCreateInfo vdesc;
	VkImageView view;

	Com_Memset( &vdesc, 0, sizeof( vdesc ) );
	vdesc.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
	vdesc.image = vk.waterMirror.image;
	vdesc.viewType = VK_IMAGE_VIEW_TYPE_2D;
	vdesc.format = vk.color_format;
	vdesc.components.r = vdesc.components.g = vdesc.components.b = vdesc.components.a = VK_COMPONENT_SWIZZLE_IDENTITY;
	vdesc.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	vdesc.subresourceRange.levelCount = 1;
	vdesc.subresourceRange.layerCount = 1;
	VK_CHECK( qvkCreateImageView( vk.device, &vdesc, NULL, &view ) );
	return view;
}

// the resolved image's levels from `first` on, from one layout to another (levels: their count; 0 to the last)
static void vk_water_mirror_barrier( VkCommandBuffer cb, int first, int levels, VkImageLayout from, VkImageLayout to,
	VkAccessFlags srcAccess, VkAccessFlags dstAccess, VkPipelineStageFlags srcStage, VkPipelineStageFlags dstStage )
{
	VkImageMemoryBarrier b;

	Com_Memset( &b, 0, sizeof( b ) );
	b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
	b.srcAccessMask = srcAccess;
	b.dstAccessMask = dstAccess;
	b.oldLayout = from;
	b.newLayout = to;
	b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	b.image = vk.waterMirror.image;
	b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	b.subresourceRange.baseMipLevel = first;
	b.subresourceRange.levelCount = levels ? levels : vk.waterMirror.levels - first;
	b.subresourceRange.layerCount = 1;
	qvkCmdPipelineBarrier( cb, srcStage, dstStage, 0, 0, NULL, 0, NULL, 1, &b );
}

void vk_create_water_mirror( void )
{
	VkAttachmentDescription att[3];
	VkAttachmentReference colorRef, depthRef, resolveRef;
	VkSubpassDescription subpass;
	VkSubpassDependency deps[2];
	VkRenderPassCreateInfo rp;
	VkFramebufferCreateInfo fb;
	VkSamplerCreateInfo sampler;
	VkImageView views[3];
	VkFormatProperties props;

	Com_Memset( &vk.waterMirror, 0, sizeof( vk.waterMirror ) );
	const int side = (int)Com_Clamp( 256.0f, 4096.0f, r_sceneWaterCharsSize ? r_sceneWaterCharsSize->value : 1536.0f );
	vk.waterMirror.width = vk.waterMirror.height = side;
	int samples = 1;
	const int want = r_sceneWaterCharsSamples ? r_sceneWaterCharsSamples->integer : 4;
	while ( samples * 2 <= MIN( want, 8 ) && ( vkMaxSamples & ( samples * 2 ) ) )
		samples *= 2;
	vk.waterMirror.samples = samples;
	// mipmaps when the format blits with a linear filter (else level 0 alone)
	qvkGetPhysicalDeviceFormatProperties( vk.physical_device, vk.color_format, &props );
	const VkFormatFeatureFlags need = VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
	vk.waterMirror.levels = ( props.optimalTilingFeatures & need ) == need ? 7 : 1;

	vk_water_mirror_image( vk.color_format, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT
		| VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT, 1, vk.waterMirror.levels,
		&vk.waterMirror.image, &vk.waterMirror.memory, &vk.waterMirror.view, "water chars" );
	vk.waterMirror.level0View = vk_water_mirror_level0();
	if ( samples > 1 )
		vk_water_mirror_image( vk.color_format, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT,
			VK_IMAGE_ASPECT_COLOR_BIT, samples, 1, &vk.waterMirror.msImage, &vk.waterMirror.msMemory, &vk.waterMirror.msView, "water chars samples" );
	vk_water_mirror_image( vk.depth_format, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, VK_IMAGE_ASPECT_DEPTH_BIT, samples, 1,
		&vk.waterMirror.depthImage, &vk.waterMirror.depthMemory, &vk.waterMirror.depthView, "water chars depth" );

	// 0 the colour (the samples, or level 0 itself at one), 1 the depth, 2 level 0 resolved from the samples
	const VkImageLayout after = vk.waterMirror.levels > 1 ? VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
	Com_Memset( att, 0, sizeof( att ) );
	att[0].format = vk.color_format;
	att[0].samples = (VkSampleCountFlagBits)samples;
	att[0].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
	att[0].storeOp = samples > 1 ? VK_ATTACHMENT_STORE_OP_DONT_CARE : VK_ATTACHMENT_STORE_OP_STORE;
	att[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
	att[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
	att[0].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	att[0].finalLayout = samples > 1 ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : after;
	att[1] = att[0];
	att[1].format = vk.depth_format;
	att[1].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
	att[1].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
	att[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
	att[2] = att[0];
	att[2].samples = VK_SAMPLE_COUNT_1_BIT;
	att[2].loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
	att[2].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
	att[2].finalLayout = after;
	colorRef.attachment = 0;
	colorRef.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
	depthRef.attachment = 1;
	depthRef.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
	resolveRef.attachment = 2;
	resolveRef.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
	Com_Memset( &subpass, 0, sizeof( subpass ) );
	subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
	subpass.colorAttachmentCount = 1;
	subpass.pColorAttachments = &colorRef;
	subpass.pResolveAttachments = samples > 1 ? &resolveRef : NULL;
	subpass.pDepthStencilAttachment = &depthRef;
	// last frame's water read it before this frame's characters are drawn; they are drawn (and mipmapped) before this
	// frame's reads
	Com_Memset( deps, 0, sizeof( deps ) );
	deps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
	deps[0].dstSubpass = 0;
	deps[0].srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT;
	deps[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
	deps[0].srcAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT;
	deps[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT
		| VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
	deps[1].srcSubpass = 0;
	deps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
	deps[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
	deps[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT;
	deps[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
	deps[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT;
	Com_Memset( &rp, 0, sizeof( rp ) );
	rp.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
	rp.attachmentCount = samples > 1 ? 3 : 2;
	rp.pAttachments = att;
	rp.subpassCount = 1;
	rp.pSubpasses = &subpass;
	rp.dependencyCount = 2;
	rp.pDependencies = deps;
	VK_CHECK( qvkCreateRenderPass( vk.device, &rp, NULL, &vk.waterMirror.render_pass ) );
	vk_gputime_register_pass( vk.waterMirror.render_pass, "water chars" );
	VK_SET_OBJECT_NAME( vk.waterMirror.render_pass, "render pass - water chars", VK_DEBUG_REPORT_OBJECT_TYPE_RENDER_PASS_EXT );

	views[0] = samples > 1 ? vk.waterMirror.msView : vk.waterMirror.level0View;
	views[1] = vk.waterMirror.depthView;
	views[2] = vk.waterMirror.level0View;
	Com_Memset( &fb, 0, sizeof( fb ) );
	fb.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
	fb.renderPass = vk.waterMirror.render_pass;
	fb.attachmentCount = rp.attachmentCount;
	fb.pAttachments = views;
	fb.width = vk.waterMirror.width;
	fb.height = vk.waterMirror.height;
	fb.layers = 1;
	VK_CHECK( qvkCreateFramebuffer( vk.device, &fb, NULL, &vk.waterMirror.framebuffer ) );

	Com_Memset( &sampler, 0, sizeof( sampler ) );
	sampler.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
	sampler.magFilter = VK_FILTER_LINEAR;
	sampler.minFilter = VK_FILTER_LINEAR;
	sampler.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
	sampler.addressModeU = sampler.addressModeV = sampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
	sampler.maxLod = (float)( vk.waterMirror.levels - 1 );
	VK_CHECK( qvkCreateSampler( vk.device, &sampler, NULL, &vk.waterMirror.sampler ) );

	// every level cleared and shader-readable before the first frame (the scene's sets bind it from their creation)
	{
		VkCommandBuffer cb = vk_begin_command_buffer();
		VkClearColorValue zero;
		VkImageSubresourceRange range;

		Com_Memset( &zero, 0, sizeof( zero ) );
		Com_Memset( &range, 0, sizeof( range ) );
		range.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
		range.levelCount = vk.waterMirror.levels;
		range.layerCount = 1;
		vk_water_mirror_barrier( cb, 0, 0, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
			VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT );
		qvkCmdClearColorImage( cb, vk.waterMirror.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &zero, 1, &range );
		vk_water_mirror_barrier( cb, 0, 0, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
			VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT );
		vk_end_command_buffer( cb, __func__ );
	}
	ri.Printf( PRINT_ALL, "water chars: %i x %i, %i samples, %i levels\n", vk.waterMirror.width, vk.waterMirror.height, samples,
		vk.waterMirror.levels );
}

void vk_destroy_water_mirror( void )
{
	if ( vk.waterMirror.sampler )
		qvkDestroySampler( vk.device, vk.waterMirror.sampler, NULL );
	if ( vk.waterMirror.framebuffer )
		qvkDestroyFramebuffer( vk.device, vk.waterMirror.framebuffer, NULL );
	if ( vk.waterMirror.render_pass ) {
		vk_gputime_unregister_pass( vk.waterMirror.render_pass );
		qvkDestroyRenderPass( vk.device, vk.waterMirror.render_pass, NULL );
	}
	if ( vk.waterMirror.level0View )
		qvkDestroyImageView( vk.device, vk.waterMirror.level0View, NULL );
	if ( vk.waterMirror.view )
		qvkDestroyImageView( vk.device, vk.waterMirror.view, NULL );
	if ( vk.waterMirror.image )
		qvkDestroyImage( vk.device, vk.waterMirror.image, NULL );
	if ( vk.waterMirror.memory )
		VK_FREE_MEMORY( vk.device, vk.waterMirror.memory );
	if ( vk.waterMirror.msView )
		qvkDestroyImageView( vk.device, vk.waterMirror.msView, NULL );
	if ( vk.waterMirror.msImage )
		qvkDestroyImage( vk.device, vk.waterMirror.msImage, NULL );
	if ( vk.waterMirror.msMemory )
		VK_FREE_MEMORY( vk.device, vk.waterMirror.msMemory );
	if ( vk.waterMirror.depthView )
		qvkDestroyImageView( vk.device, vk.waterMirror.depthView, NULL );
	if ( vk.waterMirror.depthImage )
		qvkDestroyImage( vk.device, vk.waterMirror.depthImage, NULL );
	if ( vk.waterMirror.depthMemory )
		VK_FREE_MEMORY( vk.device, vk.waterMirror.depthMemory );
	Com_Memset( &vk.waterMirror, 0, sizeof( vk.waterMirror ) );
}

// RENDER_PASS_WATER_MIRROR pipelines (r_sceneWaterCharsSamples, this render pass); the view's viewport is the target's
// used part (R_RenderWaterMirror), in the target's own texels
void vk_begin_water_mirror_render_pass( void )
{
	vk.renderPassIndex = RENDER_PASS_WATER_MIRROR;
	vk.renderWidth = vk.waterMirror.width;
	vk.renderHeight = vk.waterMirror.height;
	vk.renderScaleX = 1.0f;
	vk.renderScaleY = 1.0f;
	// (the clear and the resolve over the used part only, from the top left, in steps of 64 texels so each level's
	// used texels, rounded up, lie in what was cleared: the rest keeps what it held and is never sampled)
	const uint32_t w = MIN( ( (uint32_t)MAX( backEndData->waterMirrorUsed[0], 1 ) + 63u ) & ~63u, vk.waterMirror.width );
	const uint32_t h = MIN( ( (uint32_t)MAX( backEndData->waterMirrorUsed[1], 1 ) + 63u ) & ~63u, vk.waterMirror.height );
	VkClearValue clear[3];
	Com_Memset( clear, 0, sizeof( clear ) );
#ifndef USE_REVERSED_DEPTH
	clear[1].depthStencil.depth = 1.0f;
#endif
	VkRenderPassBeginInfo info;
	Com_Memset( &info, 0, sizeof( info ) );
	info.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
	info.renderPass = vk.waterMirror.render_pass;
	info.framebuffer = vk.waterMirror.framebuffer;
	info.renderArea.extent.width = w;
	info.renderArea.extent.height = h;
	info.clearValueCount = vk.waterMirror.samples > 1 ? 3 : 2;
	info.pClearValues = clear;
	vk_world.dirty_depth_attachment = 0;
	vk_gputime_pass_begin( vk.waterMirror.render_pass );
	qvkCmdBeginRenderPass( vk.cmd->command_buffer, &info, VK_SUBPASS_CONTENTS_INLINE );
}

// after the pass: level 0 (a transfer source) halved into each level below it, then every level shader-readable; the
// used part only, rounded up at each level (its last texels may take a little of the cleared part past it)
void vk_water_mirror_mips( int usedW, int usedH )
{
	VkCommandBuffer cb = vk.cmd->command_buffer;

	for ( int k = 1; k < vk.waterMirror.levels; k++ ) {
		const int lw = MAX( vk.waterMirror.width >> ( k - 1 ), 1 ), lh = MAX( vk.waterMirror.height >> ( k - 1 ), 1 );
		const int sw = MIN( MAX( ( usedW + ( 1 << ( k - 1 ) ) - 1 ) >> ( k - 1 ), 1 ), lw );
		const int sh = MIN( MAX( ( usedH + ( 1 << ( k - 1 ) ) - 1 ) >> ( k - 1 ), 1 ), lh );
		const int dw = MAX( ( sw + 1 ) >> 1, 1 ), dh = MAX( ( sh + 1 ) >> 1, 1 );
		VkImageBlit blit;

		vk_water_mirror_barrier( cb, k, 1, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
			VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT );
		Com_Memset( &blit, 0, sizeof( blit ) );
		blit.srcSubresource.aspectMask = blit.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
		blit.srcSubresource.mipLevel = k - 1;
		blit.dstSubresource.mipLevel = k;
		blit.srcSubresource.layerCount = blit.dstSubresource.layerCount = 1;
		blit.srcOffsets[1].x = MIN( dw * 2, lw );
		blit.srcOffsets[1].y = MIN( dh * 2, lh );
		blit.srcOffsets[1].z = 1;
		blit.dstOffsets[1].x = dw;
		blit.dstOffsets[1].y = dh;
		blit.dstOffsets[1].z = 1;
		qvkCmdBlitImage( cb, vk.waterMirror.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, vk.waterMirror.image,
			VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR );
		vk_water_mirror_barrier( cb, k, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
			VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT );
	}
	if ( vk.waterMirror.levels > 1 )
		vk_water_mirror_barrier( cb, 0, 0, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
			VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
			VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT );
}
