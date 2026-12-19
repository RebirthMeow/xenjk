/*
===========================================================================
Ray-traced lighting (r_rt): the shared interface of vk_rt*.cpp. See vk_rt.cpp's header and docs/renderer-raytracing.md.
===========================================================================
*/
#pragma once

#include <vector>

// device creation (vk_instance.cpp): with r_rt 1 and a device that has them, the acceleration structure, ray query and
// deferred host operations extensions and their features are appended to the device's create info, and Vulkan 1.2's
// bufferDeviceAddress is set in `f12`. Called only on the GPU-driven path (features12 chained). Returns whether RT is on.
qboolean	vk_rt_device_setup( VkPhysicalDevice pd, PFN_vkGetPhysicalDeviceFeatures2 getFeatures2,
				const VkExtensionProperties *available, uint32_t count, const char **extList, uint32_t *extCount,
				VkDeviceCreateInfo *desc, VkPhysicalDeviceVulkan12Features *f12 );

// device creation without the GPU-driven path: with r_rt 1, a warning naming why the raster renderer runs
void		vk_rt_device_skipped( const char *why );

qboolean	vk_rt_enabled( void );		// the device was created with ray queries (r_rt 1 at start)
void		vk_rt_init( void );			// after the device: entry points, properties, pipelines
void		vk_rt_shutdown( void );		// before the device goes

// buffers the RT passes read by device address (scene vertices and indices, model VBOs and IBOs): their extra usage and
// allocation flags (none without r_rt)
VkBufferUsageFlags vk_rt_geometry_usage( void );
void		vk_rt_chain_alloc_flags( VkMemoryAllocateInfo *alloc, VkBufferUsageFlags usage );

// the world (tr_bsp.cpp, after RE_LoadWorldMap_Actual) and the render scene (vk_scene.cpp R_SceneLoad)
void		vk_rt_world_load( void );
void		vk_rt_world_free( void );
struct xscnMeshRt { const void *meshes, *lods, *parts, *inst; const uint32_t *indices; uint32_t numMeshes, numInst;
	const uint32_t *partKind; VkBuffer vertexBuf, indexBuf;
	struct image_s *const *matAlbedo; uint32_t numMats;	// (matAlbedo: each material's albedo, a cutout's alpha)
	struct image_s *const *matOrm;	// each material's ORM image (NULL: none; rough 1, metal 0)
	struct image_s *const *matNormal;	// each material's normal map (NULL: none; r_rtNormalMaps)
	const float *matEmissive;		// 4 a material: its emissive (linear rgb, the scene's units before r_sceneEmissive; 0 none)
	const float *matTint;			// 4 a material: the tint scene.frag multiplies its albedo and alpha by (sRGB; glass: r_rtGlass)
	const void *vertices; };		// the vertices (28 bytes each, the position first; r_rtRefract's thick glass test)
void		vk_rt_scene_load( const xscnMeshRt *s );
// r_rtDetail: the scene's detail layers once its .xdet is read (version 1: each material's image, NULL or white none; 4
// floats a material: tiles per UV unit, normal strength, roughness range, colour strength)
void		vk_rt_scene_detail( struct image_s *const *detail, const float *parm, uint32_t numMats );
void		vk_rt_scene_free( void );

// the main world view (tr_backend.cpp): its camera and its brush-model and character instances this frame (`surfs`: the
// view's draw surfaces, the characters' Ghoul2 surfaces among them)
void		vk_rt_capture_view( const struct drawSurf_s *surfs, int numSurfs );
// a Ghoul2 bone cache going (tr_ghoul2.cpp RemoveBoneCache): its BLAS is released once no frame in flight uses it
void		vk_rt_forget_bone_cache( const class CBoneCache *bc );
// (tr_ghoul2.cpp) the bone palette the current view uploaded for `bc`: its offset in the frame's geometry buffer, ~0U none
uint32_t	R_G2BonePaletteOffset( const class CBoneCache *bc );
// vk_end_frame, outside any render pass: the TLAS and the RT passes; r_rtDebug's view is copied over the frame's
// colour image (qtrue when it was)
qboolean	vk_rt_end_frame( void );

// r_rtSun: the traced sun replaces the render scene's cascades and contact shadow (scene.frag rtSunAt)
qboolean	vk_rt_sun_wanted( void );
// the main view's depth extract is wanted for the screen passes (tr_backend.cpp takes one when nothing else did)
qboolean	vk_rt_wants_depth( void );
// after the main view's resolve and the render scene's capture (tr_backend.cpp), with this frame's depth extract: the
// TLAS (once a frame), the thin G-buffer and the sun's rays
void		vk_rt_screen_passes( void );
// r_rtShadeEarly: r_rtShade's passes inside the main pass after its depth prepass (RB_DrawSurfs), the composite for
// scene.frag (draw binding 43: vk_rt_shade_view at a slot's start); qtrue when it ended and resumed the pass
qboolean	vk_rt_shade_early( const struct drawSurf_s *surfs, int numSurfs, qboolean depthReady );
VkImageView	vk_rt_shade_view( void );
// last frame's early passes left the render scene's occlusion image without the traced sun
qboolean	vk_rt_early_last( void );
qboolean	vk_rt_passes_after_capture( void );	// the screen passes run after the scene's capture this frame (not early)
// r_rtDlssRR: DLSS (r_renderScale 6) is to create Ray Reconstruction (vk_dlss.cpp); its guides at the input's size, made
// by this frame's screen passes (qfalse: none yet)
qboolean	vk_rt_dlss_rr_wanted( void );
qboolean	vk_rt_rr_guides( struct vkDlssGuides_t *guides );
qboolean	vk_rt_rr_hdr_wanted( void );
void		vk_rt_rr_tone( VkCommandBuffer cmd, VkImage image, VkImageView view, uint32_t w, uint32_t h );
// r_rtLights (tr_scene.cpp, the main world scene): its dynamic lights and entities (sabers); qtrue when they are traced,
// so the raster leaves them out
qboolean	vk_rt_take_lights( const struct dlight_s *dl, int numDlights, const struct trRefEntity_s *ents, int numEnts );
// (vk_scene_post.cpp) when this frame's scene capture traced: its occlusion image and the scene's sun direction
qboolean	vk_scene_rt_target( VkImage *image, VkImageView *view, float *sunDir, float *sunCol );
// (vk_scene_post.cpp) the same frame's bounce image (rt_lights_composite.comp writes the traced diffuse light there) and
// the scene's light units
const char	*Scene_EnvValue( const cvar_t *cv );	// (vk_scene.cpp: the scene environment's own value for a look cvar, or NULL)
void		Scene_SaberLightColor( float *c );	// (vk_scene.cpp: r_sceneSaberLight on a saber's linear colour)
qboolean	vk_scene_rt_light( VkImage *image, VkImageView *view, float *skyAmb, float *groundAmb, float *exposure, float *dlPower, float *dlReach );
// what last frame's traced pass left in the render scene's bounce image for scene.frag: 0 nothing, 1 the traced diffuse
// light (bounce, sky and lights: the ambient's stand-in), 2 the traced lights alone (added to the ambient)
int			vk_rt_scene_light_kind( void );
// r_rtSun for the lit shaders (gen_frag: BSP surfaces with a sun, characters): the mask's descriptor set (NULL: none),
// and the camera's constants (rtSun.x 1 when last frame's traced sun is there to read for this view)
VkDescriptorSet	vk_rt_sun_descriptor( void );
void		vk_rt_gen_sun( const struct trRefdef_s *refdef, const struct viewParms_s *viewParms, float *rtSun, float *prevViewProj,
				float *prevEye, float *prevFwd );
// (vk_scene_post.cpp) the render scene's lights for r_rtLights: its light records, grid cells, cell lists, boxes and this
// slot's fades, the grid, the count, r_sceneLightScale and whether tubes keep their shape
qboolean	vk_scene_rt_lights( VkBuffer bufs[5], float grid[4], int32_t dims[4], uint32_t *count, float *lightScale, float *tubes );
qboolean	vk_rt_reflect_wanted( void );	// r_rtReflect: the scene's reflection pass traced
// r_rtReflectRough: the roughness under which every render scene surface takes rt_reflect.comp's traced reflection (0:
// none); scene.frag takes it through r_sceneSsrGlossy's path, the scene's own glossy trace is left out
float		vk_rt_reflect_glossy( void );
// (vk_scene_post.cpp) this frame's reflection images (written: the scene's pass left its wet and water texels there),
// last frame's, and last frame's occlusion image (its a: the hits' share); r_sceneEmissive's scale before exposure
qboolean	vk_scene_rt_reflect( VkImageView *cur, VkImageView *prev, VkImageView *aoPrev, float *emissiveScale );
void		vk_scene_rt_tone( float *tone );	// r_rtReference: the tone curve, r_sceneToneAdjust's gain and gamma
void		vk_rt_frame_prepare( VkCommandBuffer cmd );
qboolean	vk_rt_ssr_bind( VkCommandBuffer cmd, VkDescriptorSetLayout ssrSetLayout, VkDescriptorSet ssrSet, int32_t depthChannel );
// r_rtWaterReflect: r_rtShade's traced reflection on the render scene's water (rt_reflect.comp's water mode, characters
// in it), so the raster's character mirror on the water (r_sceneWaterChars) stands down
qboolean	vk_rt_water_reflect( void );
// (vk_scene_post.cpp) before r_rtShadeEarly's passes: the reflection and occlusion images this frame's capture will
// write, last frame's reflection image and the water's band (its lowest and highest z); qfalse with no water
qboolean	vk_scene_rt_water( VkImageView *cur, VkImageView *prev, VkImageView *aoCur, float band[2] );
// (vk_scene_post.cpp, after the scene's traced reflection pass) the water's texels traced again with the hits shaded
void		vk_rt_water_pass( VkCommandBuffer cmd );
