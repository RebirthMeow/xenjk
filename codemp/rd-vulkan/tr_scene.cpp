/*
===========================================================================
Copyright (C) 1999 - 2005, Id Software, Inc.
Copyright (C) 2000 - 2013, Raven Software, Inc.
Copyright (C) 2001 - 2013, Activision, Inc.
Copyright (C) 2013 - 2015, OpenJK contributors

This file is part of the OpenJK source code.

OpenJK is free software; you can redistribute it and/or modify it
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

#include "tr_local.h"
#include "vk_rt.h"

#include "ghoul2/G2.h"
#include "ghoul2/g2_local.h"
#include "qcommon/matcomp.h"
#include "qcommon/disablewarnings.h"

static	int			r_firstSceneDrawSurf;
#ifdef USE_PMLIGHT
static int			r_firstSceneLitSurf;
#endif

int					r_numdlights;
static	int			r_firstSceneDlight;

static	int			r_numentities;
static	int			r_firstSceneEntity;

static	int			r_numpolys;
static	int			r_firstScenePoly;

static	int			r_numpolyverts;

int					skyboxportal;
int					drawskyboxportal;
//static int	r_frameCount;	// incremented every frame
/*
====================
R_InitNextFrame

====================
*/
void R_InitNextFrame( void ) {
	backEndData->commands.used = 0;
	backEndData->numSunCascadeCmds = 0;
	backEndData->numCharShadowCmds = 0;
	backEndData->waterMirrorCmd = NULL;

	r_firstSceneDrawSurf = 0;
#ifdef USE_PMLIGHT
	r_firstSceneLitSurf = 0;
#endif

	r_numdlights = 0;
	r_firstSceneDlight = 0;

	r_numentities = 0;
	r_firstSceneEntity = 0;

	r_numpolys = 0;
	r_firstScenePoly = 0;

	r_numpolyverts = 0;

	//r_frameCount++;
}

/*
====================
RE_ClearScene

====================
*/
void RE_ClearScene( void ) {
	r_firstSceneDlight = r_numdlights;
	r_firstSceneEntity = r_numentities;
	r_firstScenePoly = r_numpolys;
}

/*
===========================================================================

DISCRETE POLYS

===========================================================================
*/

/*
=====================
R_AddPolygonSurfaces

Adds all the scene's polys into this view's drawsurf list
=====================
*/
void R_AddPolygonSurfaces( const trRefdef_t *refdef ) {
	uint32_t	i;
	shader_t	*sh;
	srfPoly_t	*poly;

	for ( i = 0, poly = tr.refdef.polys; i < tr.refdef.numPolys ; i++, poly++ ) {
		sh = R_GetShaderByHandle( poly->hShader );
		R_AddDrawSurf( (surfaceType_t *)poly, REFENTITYNUM_WORLD, sh, poly->fogIndex, 0 );
	}
}

/*
=====================
RE_AddPolyToScene

=====================
*/
void RE_AddPolyToScene( qhandle_t hShader, int numVerts, const polyVert_t *verts, int numPolys ) {
	srfPoly_t		*poly;
	int				i, j;
	int				fogIndex;
	const fog_t		*fog;
	vec3_t			bounds[2];

	if ( !tr.registered ) {
		return;
	}

	if ( !hShader ) {
		ri.Printf( PRINT_ALL, S_COLOR_YELLOW  "WARNING: RE_AddPolyToScene: NULL poly shader\n");
		return;
	}

	for ( j = 0; j < numPolys; j++ ) {
		if ( r_numpolyverts + numVerts >= max_polyverts || r_numpolys >= max_polys ) {
      /*
      NOTE TTimo this was initially a PRINT_WARNING
      but it happens a lot with high fighting scenes and particles
      since we don't plan on changing the const and making for room for those effects
      simply cut this message to developer only
      */
			ri.Printf( PRINT_DEVELOPER, S_COLOR_YELLOW  "WARNING: RE_AddPolyToScene: r_max_polys or r_max_polyverts reached\n");
			return;
		}

		poly = &backEndData->polys[r_numpolys];
		poly->surfaceType = SF_POLY;
		poly->hShader = hShader;
		poly->numVerts = numVerts;
		poly->verts = &backEndData->polyVerts[r_numpolyverts];

		memcpy( poly->verts, &verts[numVerts*j], numVerts * sizeof( *verts ) );

		// done.
		r_numpolys++;
		r_numpolyverts += numVerts;

		// if no world is loaded
		if ( tr.world == NULL ) {
			fogIndex = 0;
		}
		// see if it is in a fog volume
		else if ( tr.world->numfogs == 1 ) {
			fogIndex = 0;
		} else {
			// find which fog volume the poly is in
			VectorCopy( poly->verts[0].xyz, bounds[0] );
			VectorCopy( poly->verts[0].xyz, bounds[1] );
			for ( i = 1 ; i < poly->numVerts ; i++ ) {
				AddPointToBounds( poly->verts[i].xyz, bounds[0], bounds[1] );
			}
			for ( fogIndex = 1 ; fogIndex < tr.world->numfogs ; fogIndex++ ) {
				fog = &tr.world->fogs[fogIndex];
				if ( bounds[1][0] >= fog->bounds[0][0]
					&& bounds[1][1] >= fog->bounds[0][1]
					&& bounds[1][2] >= fog->bounds[0][2]
					&& bounds[0][0] <= fog->bounds[1][0]
					&& bounds[0][1] <= fog->bounds[1][1]
					&& bounds[0][2] <= fog->bounds[1][2] ) {
					break;
				}
			}
			if ( fogIndex == tr.world->numfogs ) {
				fogIndex = 0;
			}
		}
		poly->fogIndex = fogIndex;
	}
}

//=================================================================================

/*
=====================
RE_AddRefEntityToScene

=====================
*/
void RE_AddRefEntityToScene( const refEntity_t *ent ) {
	if ( !tr.registered ) {
		return;
	}

	if ( r_numentities >= MAX_REFENTITIES ) {
		ri.Printf(PRINT_DEVELOPER, "RE_AddRefEntityToScene: Dropping refEntity, reached MAX_REFENTITIES\n");
		return;
	}

	/*if ( Q_isnan(ent->origin[0]) || Q_isnan(ent->origin[1]) || Q_isnan(ent->origin[2]) ) {
		static qboolean firstTime = qtrue;
		if (firstTime) {
			firstTime = qfalse;
			ri.Printf( PRINT_WARNING, "RE_AddRefEntityToScene passed a refEntity which has an origin with a NaN component\n");
		}
		return;
	}*/

	assert(!ent || ent->renderfx >= 0);

	if (ent->reType == RT_ENT_CHAIN)
	{ //minirefents must die.
		return;
	}

#ifdef _DEBUG
	if (ent->reType == RT_MODEL)
	{
		//assert(ent->hModel || ent->ghoul2 || ent->customShader);
	}
#endif

	// not adding these flags yet
	// if ( (int)ent->reType < 0 || ent->reType >= RT_MAX_SP_REF_ENTITY_TYPE || ent->reType == RT_MAX_MP_REF_ENTITY_TYPE ) {

	if ( (int)ent->reType < 0 || ent->reType >= RT_MAX_REF_ENTITY_TYPE ) {
		Com_Error( ERR_DROP, "RE_AddRefEntityToScene: bad reType %i", ent->reType );
	}

	backEndData->entities[r_numentities].e = *ent;
	backEndData->entities[r_numentities].lightingCalculated = qfalse;
	backEndData->entities[r_numentities].sceneLit = qfalse;
	backEndData->entities[r_numentities].selfShadow = 0;

	if (ent->ghoul2)
	{
		CGhoul2Info_v	&ghoul2 = *((CGhoul2Info_v *)ent->ghoul2);

		if (!ghoul2[0].mModel)
		{
			ri.Printf( PRINT_ALL, "Your ghoul2 instance has no model!\n");
		}
	}

	r_numentities++;
}

/************************************************************************************************
 * RE_AddMiniRefEntityToScene                                                                   *
 *    Adds a mini ref ent to the scene.  If the input parameter is null, it signifies the end   *
 *    of the chain.  Otherwise, if there is a valid chain parent, it will be added to that.     *
 *    If there is no parent, it will be added as a regular ref ent.                             *
 *                                                                                              *
 * Input                                                                                        *
 *    ent: the mini ref ent to be added                                                         *
 *                                                                                              *
 * Output / Return                                                                              *
 *    none                                                                                      *
 *                                                                                              *
 ************************************************************************************************/
void RE_AddMiniRefEntityToScene( const miniRefEntity_t *ent )
{
#if 0
	refEntity_t		*parent;
#endif

	if ( !tr.registered )
	{
		return;
	}
	if (!ent)
	{
		return;
	}

	refEntity_t		tempEnt;

	memcpy(&tempEnt, ent, sizeof(*ent));
	memset(((char *)&tempEnt)+sizeof(*ent), 0, sizeof(tempEnt) - sizeof(*ent));
	RE_AddRefEntityToScene(&tempEnt);
}

/*
=====================
RE_AddDynamicLightToScene

=====================
*/
static void RE_AddDynamicLightToScene( const vec3_t org, float intensity, float r, float g, float b, int additive ) {
	dlight_t	*dl;

	if ( !tr.registered ) {
		return;
	}
	//if ( r_numdlights >= MAX_DLIGHTS ) {
	if (r_numdlights >= ARRAY_LEN(backEndData->dlights)) {
		return;
	}
	if ( intensity <= 0 ) {
		return;
	}
#ifdef USE_PMLIGHT
	{
		r *= r_dlightIntensity->value;
		g *= r_dlightIntensity->value;
		b *= r_dlightIntensity->value;
		intensity *= r_dlightScale->value;
	}
#endif

	if (r_dlightSaturation->value != 1.0)
	{
		float luminance = LUMA(r, g, b);
		r = LERP(luminance, r, r_dlightSaturation->value);
		g = LERP(luminance, g, r_dlightSaturation->value);
		b = LERP(luminance, b, r_dlightSaturation->value);
	}

	dl = &backEndData->dlights[r_numdlights++];
	VectorCopy (org, dl->origin);
	dl->radius = intensity;
	dl->color[0] = r;
	dl->color[1] = g;
	dl->color[2] = b;
	dl->additive = additive;
	dl->linear = qfalse;
	dl->size = 0.0f;
}

/*
=====================
RE_AddLinearLightToScene
=====================
*/
void RE_AddLinearLightToScene( const vec3_t start, const vec3_t end, float intensity, float r, float g, float b ) {
	dlight_t	*dl;
	if (VectorCompare(start, end)) {
		RE_AddDynamicLightToScene(start, intensity, r, g, b, 0);
		return;
	}
	if (!tr.registered) {
		return;
	}
	if (r_numdlights >= ARRAY_LEN(backEndData->dlights)) {
		return;
	}
	if (intensity <= 0) {
		return;
	}
#ifdef USE_PMLIGHT
	{
		r *= r_dlightIntensity->value;
		g *= r_dlightIntensity->value;
		b *= r_dlightIntensity->value;
		intensity *= r_dlightScale->value;
	}
#endif

	if (r_dlightSaturation->value != 1.0)
	{
		float luminance = LUMA(r, g, b);
		r = LERP(luminance, r, r_dlightSaturation->value);
		g = LERP(luminance, g, r_dlightSaturation->value);
		b = LERP(luminance, b, r_dlightSaturation->value);
	}

	dl = &backEndData->dlights[r_numdlights++];
	VectorCopy(start, dl->origin);
	VectorCopy(end, dl->origin2);
	dl->radius = intensity;
	dl->color[0] = r;
	dl->color[1] = g;
	dl->color[2] = b;
	dl->additive = 0;
	dl->linear = qtrue;
}

/*
=====================
RE_AddLightToScene

=====================
*/
void RE_AddLightToScene( const vec3_t org, float intensity, float r, float g, float b ) {
	RE_AddDynamicLightToScene( org, intensity, r, g, b, qfalse );
}

/*
=====================
RE_AddAdditiveLightToScene

=====================
*/
void RE_AddAdditiveLightToScene( const vec3_t org, float intensity, float r, float g, float b ) {
	RE_AddDynamicLightToScene( org, intensity, r, g, b, qtrue );
}

void RE_BeginScene( const refdef_t *fd ) {
	static	int		lastTime = 0;

	memcpy(tr.refdef.text, fd->text, sizeof(tr.refdef.text));

	tr.refdef.x = fd->x;
	tr.refdef.y = fd->y;
	tr.refdef.width = fd->width;
	tr.refdef.height = fd->height;
	tr.refdef.fov_x = fd->fov_x;
	tr.refdef.fov_y = fd->fov_y;

	VectorCopy(fd->vieworg, tr.refdef.vieworg);
	VectorCopy(fd->viewaxis[0], tr.refdef.viewaxis[0]);
	VectorCopy(fd->viewaxis[1], tr.refdef.viewaxis[1]);
	VectorCopy(fd->viewaxis[2], tr.refdef.viewaxis[2]);

	tr.refdef.time = fd->time;
	// the scene's clock, kept for the back end (r_fixG2SceneTime); a stage scene poses at its own time, as
	// the front end does (R_AddGhoulSurfaces)
	tr.refdef.g2Time = G2API_GetTime( R_IS_STAGE( fd->rdflags ) ? ( fd->time | G2_TIME_EXACT ) : fd->time );
	tr.refdef.frametime = fd->time - lastTime;

	if (fd->rdflags & RDF_SKYBOXPORTAL)
	{
		skyboxportal = 1;
	}
	else
	{
		// pasted this from SP
		// cdr - only change last time for the real render, not the portal
		lastTime = fd->time;
	}

	if (fd->rdflags & RDF_DRAWSKYBOX)
	{
		drawskyboxportal = 1;
	}
	else
	{
		drawskyboxportal = 0;
	}

	if (tr.refdef.frametime > 500)
	{
		tr.refdef.frametime = 500;
	}
	else if (tr.refdef.frametime < 0)
	{
		tr.refdef.frametime = 0;
	}
	tr.refdef.rdflags = fd->rdflags;

	// copy the areamask data over and note if it has changed, which
	// will force a reset of the visible leafs even if the view hasn't moved
	tr.refdef.areamaskModified = qfalse;
	if (!(tr.refdef.rdflags & RDF_NOWORLDMODEL)) {
		int		areaDiff;
		int		i;

		// compare the area bits
		areaDiff = 0;
		for (i = 0; i < MAX_MAP_AREA_BYTES / sizeof(int); i++) {
			areaDiff |= ((int*)tr.refdef.areamask)[i] ^ ((int*)fd->areamask)[i];
			((int*)tr.refdef.areamask)[i] = ((int*)fd->areamask)[i];
		}

		if (areaDiff) {
			// a door just opened or something
			tr.refdef.areamaskModified = qtrue;
		}
	}


	// derived info

	tr.refdef.floatTime = tr.refdef.time * 0.001f;

	// sun values as rend2 sets them (rend2 also needs r_depthPrepass, which rd-vulkan does not have); the shading
	// is on for r_sunlightMode when a q3gl2_sun was read with r_sunShadows (tr.sunShadows) or r_forceSun, where
	// rend2 renders its sun shadow cascades
	if ( !( tr.refdef.rdflags & RDF_NOWORLDMODEL ) )
		R_SceneCycle();	// the render scene's day/night cycle: its sun and look values by the clock (vk_scene.cpp)
	VectorCopy( tr.sunDirection, tr.refdef.sunDir );
	tr.refdef.sunDir[3] = 0.0f;
	R_SceneSunDir( tr.refdef.sunDir );	// r_sceneMoonLight: at night from the render scene's moon (vk_scene.cpp)
	tr.refdef.sunCol[3] = (float)r_sunShadowDebug->integer;	// shaders: cascade debug view
	tr.refdef.sunAmbCol[3] = 1.0f;
	if ( tr.refdef.rdflags & RDF_NOWORLDMODEL ) {
		tr.refdef.colorScale = 1.0f;
		VectorSet( tr.refdef.sunCol, 0, 0, 0 );
		VectorSet( tr.refdef.sunAmbCol, 0, 0, 0 );
		VectorSet( tr.refdef.charSunLinear, 0, 0, 0 );
	}
	else {
		tr.refdef.colorScale = r_forceSun->integer ? r_forceSunMapLightScale->value : tr.mapLightScale;

		if ( r_sunlightMode->integer == 1 ) {
			VectorSet( tr.refdef.sunCol, 1.0f, 1.0f, 1.0f );
			const float amb = r_forceSun->integer ? r_forceSunAmbientScale->value : tr.sunShadowScale;
			VectorSet( tr.refdef.sunAmbCol, amb, amb, amb );
		}
		else {
			const float scale = powf( 2.0f, (float)( r_mapOverBrightBits->integer - tr.overbrightBits - 8 ) );
			if ( r_forceSun->integer ) {
				VectorScale( tr.sunLight, scale * r_forceSunLightScale->value, tr.refdef.sunCol );
				VectorScale( tr.sunLight, scale * r_forceSunAmbientScale->value, tr.refdef.sunAmbCol );
			}
			else {
				VectorScale( tr.sunLight, scale, tr.refdef.sunCol );
				VectorScale( tr.sunLight, scale * tr.sunShadowScale, tr.refdef.sunAmbCol );
			}
		}

		if ( r_sunlightMode->integer && ( r_forceSun->integer || tr.sunShadows ) )
			tr.refdef.sunDir[3] = (float)r_sunlightMode->integer;
		// r_sceneCharSun: models get the render scene's sun as the scene shows it (vk_scene.cpp)
		// (and r_charLinear 3's linear form for the characters the scene lights, charSunLinear)
		vec3_t charSun;
		if ( R_SceneCharSun( charSun, tr.refdef.charSunLinear ) )
			VectorCopy( charSun, tr.refdef.sunCol );
		else
			VectorCopy( tr.refdef.sunCol, tr.refdef.charSunLinear );
	}
	tr.refdef.sunAmbCol[3] = tr.refdef.colorScale;	// shaders read the world colour scale here

	tr.refdef.numDrawSurfs = r_firstSceneDrawSurf;
	tr.refdef.drawSurfs = backEndData->drawSurfs;

#ifdef USE_PMLIGHT
	tr.refdef.numLitSurfs = r_firstSceneLitSurf;
	tr.refdef.litSurfs = backEndData->litSurfs;
#endif

	tr.refdef.num_entities = r_numentities - r_firstSceneEntity;
	tr.refdef.entities = &backEndData->entities[r_firstSceneEntity];

	tr.refdef.num_dlights = r_numdlights - r_firstSceneDlight;
	tr.refdef.dlights = &backEndData->dlights[r_firstSceneDlight];

	// Add the decals here because decals add polys and we need to ensure
	// that the polys are added before the the renderer is prepared
	if (!(tr.refdef.rdflags & RDF_NOWORLDMODEL))
	{
		R_AddDecals();
	}

	tr.refdef.numPolys = r_numpolys - r_firstScenePoly;
	tr.refdef.polys = &backEndData->polys[r_firstScenePoly];

	// turn off dynamic lighting globally by clearing all the
	// dlights if it needs to be disabled or if vertex lighting is enabled
	// xenjk (rd-vanilla parity): r_vertexLight no longer turns dynamic lights off
	if (r_dynamiclight->integer == 0) {
		tr.refdef.num_dlights = 0;
	}
	// r_rtLights: the main world scene's lights are ray traced (vk_rt.cpp ReSTIR DI) instead
	if ( !( tr.refdef.rdflags & ( RDF_NOWORLDMODEL | RDF_SKYBOXPORTAL ) )
		&& vk_rt_take_lights( tr.refdef.dlights, tr.refdef.num_dlights, tr.refdef.entities, tr.refdef.num_entities ) ) {
		tr.refdef.num_dlights = 0;
	}

	// a single frame may have multiple scenes draw inside it --
	// a 3D game view, 3D status bar renderings, 3D menus, etc.
	// They need to be distinguished by the light flare code, because
	// the visibility state for a given surface may be different in
	// each scene / view.
	tr.frameSceneNum++;
	tr.sceneCount++;
}

void RE_EndScene( void ) {
	// the next scene rendered in this frame will tack on after this one
	r_firstSceneDrawSurf = tr.refdef.numDrawSurfs;
#ifdef USE_PMLIGHT
	r_firstSceneLitSurf = tr.refdef.numLitSurfs;
#endif
	r_firstSceneEntity = r_numentities;
	r_firstSceneDlight = r_numdlights;
	r_firstScenePoly = r_numpolys;
}
/*
@@@@@@@@@@@@@@@@@@@@@
RE_RenderScene

Draw a 3D view into a part of the window, then return
to 2D drawing.

Rendering a scene may require multiple views to be rendered
to handle mirrors,
@@@@@@@@@@@@@@@@@@@@@
*/
void RE_RenderWorldEffects( void );
void RE_RenderAutoMap( void );

// r_rtTestLight "x y z radius r g b" (renderer test fixture, docs/renderer-raytracing.md 11.8): a dynamic light added to
// every world view, as cgame's are (raster and trace alike), circling its point at r_rtTestLightOrbit units by
// r_rtTestLightStep degrees a frame (counted in frames, not time: a capture repeats; 0 holds it where it is), its
// angle reset by r_rtTestLightAngle (degrees, each change). Empty: none
static void R_AddTestLight( void )
{
	static cvar_t *light, *orbit, *step, *angle0;
	static float angle;
	static int lastFrame = -1, angleMod = -1;
	if ( !light ) {
		light = ri.Cvar_Get( "r_rtTestLight", "", CVAR_TEMP, "Renderer test fixture: \"x y z radius r g b\", a dynamic light in every world view (the showcase's moving light); empty: none" );
		orbit = ri.Cvar_Get( "r_rtTestLightOrbit", "0", CVAR_TEMP, "r_rtTestLight: the circle's radius (units) it moves on round its point" );
		step = ri.Cvar_Get( "r_rtTestLightStep", "0", CVAR_TEMP, "r_rtTestLight: degrees it moves a frame (0: held where it is)" );
		angle0 = ri.Cvar_Get( "r_rtTestLightAngle", "0", CVAR_TEMP, "r_rtTestLight: its angle on the circle (degrees), set at each change" );
	}
	if ( !light->string[0] )
		return;
	float v[7];
	if ( sscanf( light->string, "%f %f %f %f %f %f %f", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6] ) != 7 )
		return;
	if ( angleMod != angle0->modificationCount ) {
		angleMod = angle0->modificationCount;
		angle = angle0->value;
	}
	if ( lastFrame != tr.frameCount ) {	// (once a frame, whatever the views)
		if ( lastFrame >= 0 )
			angle = fmodf( angle + step->value, 360.0f );
		lastFrame = tr.frameCount;
	}
	const float r = orbit->value, a = DEG2RAD( angle );
	const vec3_t org = { v[0] + r * cosf( a ), v[1] + r * sinf( a ), v[2] };
	RE_AddDynamicLightToScene( org, v[3], v[4], v[5], v[6], qfalse );
}

// r_rtTestSaber "x y z length colour": a lit saber blade standing at a point in every world view, as cgame draws one
// (CG_DoSaber: its glow entity and the dynamic light at its middle, radius 1.4 x its length), swung round its hilt by
// r_rtTestLightStep's degrees a frame (r_rtTestSaberPitch up from level); r_rtTestSaberFlicker 1 adds cgame's flicker
// of the light's radius and the glow's. The showcase's saber case (docs/renderer-raytracing.md 11.10)
static void R_AddTestSaber( void )
{
	static cvar_t *saberCv, *pitchCv, *flickerCv, *stepCv;
	static float angle;
	static int lastFrame = -1;
	static char shaderColour[32];
	static qhandle_t glow;
	if ( !saberCv ) {
		saberCv = ri.Cvar_Get( "r_rtTestSaber", "", CVAR_TEMP, "Renderer test fixture: \"x y z length colour\" (blue, red, green, yellow, orange, purple), a lit saber blade in every world view swung by r_rtTestLightStep; empty: none" );
		pitchCv = ri.Cvar_Get( "r_rtTestSaberPitch", "60", CVAR_TEMP, "r_rtTestSaber: the blade's angle up from level (degrees)" );
		flickerCv = ri.Cvar_Get( "r_rtTestSaberFlicker", "0", CVAR_TEMP, "r_rtTestSaber: 1 cgame's flicker of its light's radius and its glow's" );
		stepCv = ri.Cvar_Get( "r_rtTestLightStep", "0", CVAR_TEMP, "r_rtTestLight: degrees it moves a frame (0: held where it is)" );
	}
	if ( !saberCv->string[0] )
		return;
	float v[4];
	char colour[32];
	if ( sscanf( saberCv->string, "%f %f %f %f %31s", &v[0], &v[1], &v[2], &v[3], colour ) != 5 || v[3] <= 1.0f )
		return;
	static const struct { const char *name; float rgb[3]; } colours[] = {	// (cgame's CG_RGBForSaberColor)
		{ "red", { 1.0f, 0.2f, 0.2f } }, { "orange", { 1.0f, 0.5f, 0.1f } }, { "yellow", { 1.0f, 1.0f, 0.2f } },
		{ "green", { 0.2f, 1.0f, 0.2f } }, { "blue", { 0.2f, 0.4f, 1.0f } }, { "purple", { 0.9f, 0.2f, 1.0f } } };
	int c = 4;
	for ( int i = 0; i < (int)ARRAY_LEN( colours ); i++ )
		if ( !Q_stricmp( colour, colours[i].name ) )
			c = i;
	if ( Q_stricmp( shaderColour, colours[c].name ) ) {
		Q_strncpyz( shaderColour, colours[c].name, sizeof( shaderColour ) );
		glow = RE_RegisterShader( va( "gfx/effects/sabers/%s_glow", colours[c].name ) );
	}
	if ( lastFrame != tr.frameCount ) {
		if ( lastFrame >= 0 )
			angle = fmodf( angle + stepCv->value, 360.0f );
		lastFrame = tr.frameCount;
	}
	const qboolean flicker = flickerCv->integer ? qtrue : qfalse;
	const float len = v[3], yaw = DEG2RAD( angle ), pitch = DEG2RAD( pitchCv->value );
	const vec3_t org = { v[0], v[1], v[2] };
	const vec3_t dir = { cosf( pitch ) * cosf( yaw ), cosf( pitch ) * sinf( yaw ), sinf( pitch ) };
	vec3_t mid;
	VectorMA( org, len * 0.5f, dir, mid );
	const float *rgb = colours[c].rgb;
	RE_AddDynamicLightToScene( mid, len * 1.4f + ( flicker ? Q_flrand( 0.0f, 3.0f ) : 1.5f ), rgb[0], rgb[1], rgb[2], qfalse );
	refEntity_t e;
	Com_Memset( &e, 0, sizeof( e ) );
	e.reType = RT_SABER_GLOW;
	e.saberLength = len;
	const float radius = 2.8f;	// (cgame: its blade's radius less 7.5%, flickering by as much)
	e.radius = flicker ? radius * ( 1.0f + Q_flrand( -0.075f, 0.075f ) ) : radius;
	VectorCopy( org, e.origin );
	VectorCopy( dir, e.axis[0] );
	e.customShader = glow;
	e.shaderRGBA[0] = e.shaderRGBA[1] = e.shaderRGBA[2] = e.shaderRGBA[3] = 0xff;
	RE_AddRefEntityToScene( &e );
}

// r_rtTestCandles "x y z x y z ...": up to 16 small flame lights (the waterfall garden's floating lanterns and candles,
// docs/renderer-raytracing.md 11.19), each "r_rtTestCandleLight" ("radius r g b"); their radius flickers by a few
// percent (summed sines and a jitter, each its own phase, on the view's game time in fiftieths of a second: a capture
// under fixedtime repeats), inside RT_SameLight's 15 % so the trace's light-change tracking (11.8) does not re-arm round
// them every frame. A flame over a drifting render scene instance (maps/<map>.xdrf: a toro nagashi) rides it. A map
// sets them in its .xenv (look values: the waterfall garden's)
cvar_t *r_rtTestCandles, *r_rtTestCandleLight, *r_rtTestCandleFlicker;
cvar_t *r_rtTestFireflies, *r_rtTestFireflyLight, *r_rtTestFireflyShader, *r_rtTestFireflySize;

void R_RegisterSceneTestLights( void )
{
	r_rtTestCandles = ri.Cvar_Get( "r_rtTestCandles", "", CVAR_TEMP, "Render scene: \"x y z x y z ...\" up to 16 small flickering flame lights (r_rtTestCandleLight) in every world view; empty: none. A look value (.xenv: the waterfall garden's floating lanterns)" );
	r_rtTestCandleLight = ri.Cvar_Get( "r_rtTestCandleLight", "64 1 0.5 0.16", CVAR_TEMP, "r_rtTestCandles: each light's \"radius r g b\". A look value (.xenv)" );
	r_rtTestCandleFlicker = ri.Cvar_Get( "r_rtTestCandleFlicker", "0.1", CVAR_TEMP, "r_rtTestCandles: how far the radius flickers (share; keep under 0.15, RT_SameLight's tolerance)" );
	r_rtTestFireflies = ri.Cvar_Get( "r_rtTestFireflies", "", CVAR_TEMP, "Render scene: \"x y z sx sy sz count [lights]\". Centre, half sizes, up to 12 fireflies. Supplying a light budget enables swarms of up to 96, with at most 12 dynamic lights. A look value (.xenv)" );
	r_rtTestFireflyLight = ri.Cvar_Get( "r_rtTestFireflyLight", "30 0.6 1 0.25", CVAR_TEMP, "r_rtTestFireflies: each one's light, \"radius r g b\" at full glow. A look value (.xenv)" );
	r_rtTestFireflyShader = ri.Cvar_Get( "r_rtTestFireflyShader", "wf6/firefly", CVAR_TEMP, "r_rtTestFireflies: the glow sprite's shader (an additive one; empty: no sprite). A look value (.xenv)" );
	r_rtTestFireflySize = ri.Cvar_Get( "r_rtTestFireflySize", "1.6", CVAR_TEMP, "r_rtTestFireflies: the glow sprite's radius (units)" );
}

static void R_AddTestCandles( int timeMs )
{
	if ( !r_rtTestCandles || !Scene_Env( r_rtTestCandles )->string[0] )
		return;
	const int frame = timeMs / 20;	// (fiftieths of a second)
	float l[4];
	if ( sscanf( Scene_Env( r_rtTestCandleLight )->string, "%f %f %f %f", &l[0], &l[1], &l[2], &l[3] ) != 4 )
		return;
	const float amp = Com_Clamp( 0.0f, 0.14f, r_rtTestCandleFlicker->value );
	const char *s = Scene_Env( r_rtTestCandles )->string;
	for ( int i = 0; i < 16; i++ ) {
		vec3_t org;
		int n = 0;
		if ( sscanf( s, "%f %f %f%n", &org[0], &org[1], &org[2], &n ) != 3 )
			break;
		s += n;
		R_SceneDriftPoint( org, 8.0f, timeMs, org );
		const float t = (float)frame, p = 2.39996f * (float)( i + 1 );	// (the golden angle: phases apart)
		const unsigned h = (unsigned)( frame / 3 ) * 2654435761u ^ (unsigned)( i + 1 ) * 40503u;	// a step every 3 frames
		const float jitter = (float)( ( h >> 8 ) & 0xff ) / 255.0f - 0.5f;
		const float f = 0.45f * sinf( 0.21f * t + p ) + 0.3f * sinf( 0.53f * t + 2.1f * p ) + 0.25f * 2.0f * jitter;
		RE_AddDynamicLightToScene( org, l[0] * ( 1.0f + amp * f ), l[1], l[2], l[3], qfalse );
	}
}

// A light budget opts into small groups with independent flash periods. Keep
// the same insects lit across frames so RT light history can track them.
static void R_AddTestFireflies( int timeMs, const vec3_t eye )
{
	static qhandle_t sprite;
	static char spriteName[MAX_QPATH] = { -1, 0 };
	if ( !r_rtTestFireflies || !Scene_Env( r_rtTestFireflies )->string[0] )
		return;
	const char *shader = Scene_Env( r_rtTestFireflyShader )->string;
	if ( strcmp( spriteName, shader ) ) {	// (the map's environment may name another: registered again on a change)
		Q_strncpyz( spriteName, shader, sizeof( spriteName ) );
		sprite = shader[0] ? RE_RegisterShader( shader ) : 0;
	}
	float b[6], l[4];
	int count, lights = 12;
	const int fields = sscanf( Scene_Env( r_rtTestFireflies )->string, "%f %f %f %f %f %f %d %d", &b[0], &b[1], &b[2], &b[3], &b[4], &b[5], &count, &lights );
	if ( fields < 7 ||
		 sscanf( Scene_Env( r_rtTestFireflyLight )->string, "%f %f %f %f", &l[0], &l[1], &l[2], &l[3] ) != 4 )
		return;
	const bool swarm = fields == 8;
	count = Com_Clamp( 0, swarm ? 96 : 12, count );
	lights = Com_Clamp( 0, 12, lights );
	const float t = swarm ? timeMs * 0.001f : (float)( timeMs / 20 ) * 0.02f;
	for ( int i = 0; i < count; i++ ) {
		const float p = 2.39996f * (float)( i + 1 );
		// a smooth wander: two sines a axis at unrelated rates
		vec3_t org = {
			b[0] + b[3] * ( 0.65f * sinf( 0.23f * t + p ) + 0.35f * sinf( 0.61f * t + 1.7f * p ) ),
			b[1] + b[4] * ( 0.65f * sinf( 0.19f * t + 2.3f * p ) + 0.35f * sinf( 0.53f * t + 0.6f * p ) ),
			b[2] + b[5] * ( 0.6f * sinf( 0.31f * t + 0.9f * p ) + 0.4f * sinf( 0.83f * t + 2.9f * p ) ) };
		// a slow pulse: dark for part of each cycle, its own period
		const float cyc = 2.2f + 0.37f * (float)( i % 5 );
		const float ph = fmodf( t / cyc + 0.13f * p, 1.0f );
		float glow = ph < 0.55f ? sinf( ph / 0.55f * (float)M_PI ) : 0.0f;
		float size = r_rtTestFireflySize->value, tint = 1.0f;
		if ( swarm ) {
			const float group = 2.39996f * (float)( i % 23 + 1 );
			const float wing = t * ( 0.86f + 0.24f * cosf( p ) ) + p;
			org[0] = b[0] + b[3] * ( 0.78f*sinf( group ) + 0.16f*sinf( 0.21f*t + p ) + 0.06f*cosf( wing ) );
			org[1] = b[1] + b[4] * ( 0.78f*cosf( 2.31f*group ) + 0.16f*cosf( 0.32f*t + p ) + 0.06f*sinf( wing ) );
			org[2] = b[2] + b[5] * ( 0.48f*sinf( 1.7f*group ) + 0.34f*sinf( 0.63f*t + p ) + 0.18f*sinf( 1.67f*wing ) );
			glow = ph < 0.64f ? sinf( ph * (float)M_PI / 0.64f ) : 0;
			if ( i % 3 == 1 && ph > 0.69f && ph < 0.91f )
				glow = 0.6f * sinf( ( ph - 0.69f ) * (float)M_PI / 0.22f );
			tint = 0.99f + 0.15f*cosf( 2.2f*p );
			// Keep the core legible at the far bank. Fade before it can fill the view.
			const float distance = Distance( org, eye );
			size *= ( 2.3f + 0.006f*MIN( distance, 900.0f ) ) * ( 0.83f + 0.17f*glow + 0.16f*sinf( p ) );
			glow *= Com_Clamp( 0, 1, ( distance - 12 ) / 26 );
		}
		if ( glow < 0.03f )
			continue;
		if ( i < lights )
			RE_AddDynamicLightToScene( org, l[0] * ( 0.55f + 0.45f * glow ), l[1] * glow, l[2] * glow * tint, l[3] * glow, qfalse );
		if ( sprite ) {
			refEntity_t e;
			Com_Memset( &e, 0, sizeof( e ) );
			e.reType = RT_SPRITE;
			VectorCopy( org, e.origin );
			e.radius = size;
			e.customShader = sprite;
			e.shaderRGBA[0] = (byte)( 255.0f * glow * Com_Clamp( 0.0f, 1.0f, l[1] ) );
			e.shaderRGBA[1] = (byte)( 255.0f * glow * Com_Clamp( 0.0f, 1.0f, l[2] * tint ) );
			e.shaderRGBA[2] = (byte)( 255.0f * glow * Com_Clamp( 0.0f, 1.0f, l[3] ) );
			e.shaderRGBA[3] = 0xff;
			RE_AddRefEntityToScene( &e );
		}
	}
}

void RE_RenderScene( const refdef_t *fd ) {
	renderCommand_t	lastRenderCommand;
	viewParms_t		parms;
	int				startTime;
	
	if (!tr.registered) {
		return;
	}

	if (r_norefresh->integer) {
		return;
	}

	// r_stageCovers: a menu's stage covers the screen, so the world under it is not drawn (its entities are dropped
	// with it, as a drawn scene's are); the stage then opens the frame's multisampled pass, as in the main menu
	if ( R_IS_STAGE( fd->rdflags ) ) {
		tr.stageFrame = tr.frameCount;
	} else if ( !( fd->rdflags & RDF_NOWORLDMODEL ) && r_stageCovers->integer && tr.stageFrame && tr.stageFrame >= tr.frameCount - 1 ) {
		RE_ClearScene();
		return;
	}

	startTime = ri.Milliseconds() * ri.Cvar_VariableValue("timescale");
	const double tCpu = vk_cputime_active() ? R_SunProfNow() : 0.0;	// r_cpuTimes

	if (!tr.world && !(fd->rdflags & RDF_NOWORLDMODEL)) {
		Com_Error(ERR_DROP, "R_RenderScene: NULL worldmodel");
	}
	if ( !( fd->rdflags & RDF_NOWORLDMODEL ) ) {
		R_MeshJobsLevelLoad( qfalse );	// the map runs: player models registered from now on build on the mesh worker
	}

	R_AddSceneRig( fd, r_firstSceneEntity, r_numentities );	// tr_rig.cpp
	if ( !( fd->rdflags & RDF_NOWORLDMODEL ) ) {
		R_AddTestLight();	// r_rtTestLight: the showcase's moving light
		R_AddTestSaber();	// r_rtTestSaber: its saber
		R_AddTestCandles( fd->time );	// r_rtTestCandles: the waterfall garden's floating lanterns
		R_AddTestFireflies( fd->time, fd->vieworg );	// r_rtTestFireflies
	}

	RE_BeginScene( fd );

	// setup view parms for the initial view
	//
	// set up viewport
	// The refdef takes 0-at-the-top y coordinates, so
	// convert to GL's 0-at-the-bottom space
	//
	memset(&parms, 0, sizeof(parms));
	parms.viewportX = tr.refdef.x;
	parms.viewportY = glConfig.vidHeight - (tr.refdef.y + tr.refdef.height);
	parms.viewportWidth = tr.refdef.width;
	parms.viewportHeight = tr.refdef.height;

	parms.scissorX = parms.viewportX;
	parms.scissorY = parms.viewportY;
	parms.scissorWidth = parms.viewportWidth;
	parms.scissorHeight = parms.viewportHeight;

	parms.portalView = PV_NONE;

#ifdef USE_PMLIGHT
	parms.dlights = tr.refdef.dlights;
	parms.num_dlights = tr.refdef.num_dlights;
#endif

	parms.zNear = r_znear->value;

	parms.fovX = tr.refdef.fov_x;
	parms.fovY = tr.refdef.fov_y;

	VectorCopy(fd->vieworg, parms.ori.origin);
	VectorCopy(fd->viewaxis[0], parms.ori.axis[0]);
	VectorCopy(fd->viewaxis[1], parms.ori.axis[1]);
	VectorCopy(fd->viewaxis[2], parms.ori.axis[2]);

	VectorCopy(fd->vieworg, parms.pvsOrigin);

	lastRenderCommand = (renderCommand_t)tr.lastRenderCommand;
	tr.drawSurfCmd = NULL;
	tr.numDrawSurfCmds = 0;

	// sun shadow cascades: matrices before the main view (its refdef carries them), draw lists after it
	const qboolean sunCascades = R_SetupSunShadowCascades();
	// character shadows: the same, into the atlas layer of the cascades' image
	const qboolean charShadows = R_SetupCharShadows( sunCascades );
	// character self-shadows: their own tiles in the same atlas layer, after the character shadow tiles
	const qboolean selfShadows = R_SetupCharSelfShadows();

	{
		const double t0 = r_sunShadowInfo->integer >= 2 ? R_SunProfNow() : 0.0;
		R_RenderView(&parms);
		if ( t0 > 0.0 )
			R_SunProfAdd( SUNPROF_MAIN_VIEW, R_SunProfNow() - t0 );
	}
	{	// r_sceneWaterChars: the characters near the water, mirrored in it (tr_watermirror.cpp)
		const viewParms_t eye = tr.viewParms;
		R_RenderWaterMirror( &eye );
	}
	if (tr.needScreenMap)
	{
		if (lastRenderCommand == RC_DRAW_BUFFER) {
			// duplicate all views, including portals
			drawSurfsCommand_t *cmd, *src = NULL;
			int i;

			for (i = 0; i < tr.numDrawSurfCmds; i++)
			{
				cmd = (drawSurfsCommand_t*)R_GetCommandBuffer(sizeof(*cmd));
				src = tr.drawSurfCmd + i;
				*cmd = *src;
			}

			if (src)
			{
				// first drawsurface
				tr.drawSurfCmd[0].refdef.needScreenMap = qtrue;
				// last drawsurface
				src->refdef.switchRenderPass = qtrue;
			}
		}

		tr.needScreenMap = 0;
	}

	if ( sunCascades )
		R_RenderSunShadowCascades();
	if ( charShadows || selfShadows )
		R_RenderCharShadows();

	// the next scene rendered in this frame will tack on after this one
	RE_EndScene();

	tr.frontEndMsec += ri.Milliseconds()*ri.Cvar_VariableValue( "timescale" ) - startTime;
	if ( tCpu > 0.0 )
		vk_cputime_add( VK_CPUT_FE, R_SunProfNow() - tCpu );

	RE_RenderWorldEffects();

#ifdef RDF_AUTOMAP
	if ( tr.refdef.rdflags & RDF_AUTOMAP )
	{
		RE_RenderAutoMap();
	}
#endif
}

#if 0 //rwwFIXMEFIXME: Disable this before release!!!!!! I am just trying to find a crash bug.
int R_GetRNumEntities(void)
{
	return r_numentities;
}

void R_SetRNumEntities(int num)
{
	r_numentities = num;
}
#endif
