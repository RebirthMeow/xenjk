/*
===========================================================================
Ray-traced lighting (r_rt, latched; default 0): the foundation. docs/renderer-raytracing.md describes the whole.

With r_rt 0, or a device without VK_KHR_ray_query / VK_KHR_acceleration_structure, nothing here is created and the
renderer runs exactly as before: no extension, feature, buffer usage, pipeline or pass changes.

With r_rt 1:
	device		VK_KHR_acceleration_structure, VK_KHR_ray_query, VK_KHR_deferred_host_operations and Vulkan 1.2's
				bufferDeviceAddress (vk_rt_device_setup, from vk_instance.cpp's GPU-driven feature chain)
	geometry	one vertex format for every source (28 bytes: position, normal and tangent snorm8x4, uv; the render
				scene's own), triangles as uint indices, each BLAS geometry described by an RtGeom record
				(shaders/glsl/rt/rt_common.glsl) the ray query passes read by device address
	BLASes		built at load in batches, compacted, suballocated from 256 MB arenas (a few allocations for thousands
				of structures): the BSP world (bmodel 0, one geometry per shader), each inline brush model, each
				render-scene mesh at r_rtSceneLod (one geometry per part; blends, decals, water left out)
	TLAS		rebuilt every frame on the GPU from one instance buffer: the scene's placements (static, uploaded at
				load) then this frame's world, brush-model entities and characters (copied from a host ring)
	passes		compute shaders with ray queries (no RT pipelines, no SBT). r_rtDebug 1..5 presents camera rays
				instead of the frame (hit normal, instance, geometry, distance, source)

The ray query code follows NVIDIA's Quake II RTX (GPL-2; src/refresh/vkpt) in shape (one TLAS of instance masks over
static and dynamic BLASes, geometry records read in the hit code) but is written for this renderer.
===========================================================================
*/

#include "tr_local.h"
#include "vk_rt.h"
#include "vk_cloth.h"
#include "vk_hair.h"
#include "vk_dlss.h"
#include "vk_dlss_ngx.h"
#include <algorithm>
#include <unordered_map>
#include <array>

extern "C" {
extern const unsigned char rt_debug_comp_spv[];
extern const unsigned int rt_debug_comp_spv_size;
extern const unsigned char rt_skin_comp_spv[];
extern const unsigned int rt_skin_comp_spv_size;
extern const unsigned char rt_sun_comp_spv[];
extern const unsigned int rt_sun_comp_spv_size;
extern const unsigned char rt_sun_temporal_comp_spv[];
extern const unsigned int rt_sun_temporal_comp_spv_size;
extern const unsigned char rt_sun_filter_comp_spv[];
extern const unsigned int rt_sun_filter_comp_spv_size;
extern const unsigned char rt_gview_comp_spv[];
extern const unsigned int rt_gview_comp_spv_size;
extern const unsigned char rt_rrguide_comp_spv[];
extern const unsigned int rt_rrguide_comp_spv_size;
extern const unsigned char rt_restir_temporal_comp_spv[];
extern const unsigned int rt_restir_temporal_comp_spv_size;
extern const unsigned char rt_restir_spatial_comp_spv[];
extern const unsigned int rt_restir_spatial_comp_spv_size;
extern const unsigned char rt_lights_composite_comp_spv[];
extern const unsigned int rt_lights_composite_comp_spv_size;
extern const unsigned char rt_gi_comp_spv[];
extern const unsigned int rt_gi_comp_spv_size;
extern const unsigned char rt_gi_resolve_comp_spv[];
extern const unsigned int rt_gi_resolve_comp_spv_size;
extern const unsigned char rt_gi_filter_comp_spv[];
extern const unsigned int rt_gi_filter_comp_spv_size;
extern const unsigned char rt_reflect_comp_spv[];
extern const unsigned int rt_reflect_comp_spv_size;
extern const unsigned char rt_reference_comp_spv[];
extern const unsigned int rt_reference_comp_spv_size;
extern const unsigned char rt_shade_comp_spv[];
extern const unsigned int rt_shade_comp_spv_size;
extern const unsigned char rt_shade_refract_comp_spv[];	// (r_rtRefract: rt_shade.comp with RT_REFRACT, bound where the map has thick glass)
extern const unsigned int rt_shade_refract_comp_spv_size;
extern const unsigned char rt_shade_paths_comp_spv[];	// (r_rtShadeSparse: the half-size paths pass and the full-size rest, rt_shade.comp)
extern const unsigned int rt_shade_paths_comp_spv_size;
extern const unsigned char rt_shade_paths_refract_comp_spv[];
extern const unsigned int rt_shade_paths_refract_comp_spv_size;
extern const unsigned char rt_shade_prim_comp_spv[];
extern const unsigned int rt_shade_prim_comp_spv_size;
extern const unsigned char rt_shade_prim_refract_comp_spv[];
extern const unsigned int rt_shade_prim_refract_comp_spv_size;
extern const unsigned char rt_shade_temporal_comp_spv[];
extern const unsigned int rt_shade_temporal_comp_spv_size;
extern const unsigned char rt_shade_filter_comp_spv[];
extern const unsigned int rt_shade_filter_comp_spv_size;
extern const unsigned char rt_rr_tone_comp_spv[];
extern const unsigned int rt_rr_tone_comp_spv_size;
extern const unsigned char rt_shade_composite_comp_spv[];
extern const unsigned int rt_shade_composite_comp_spv_size;
extern const unsigned char rt_di_temporal_comp_spv[];
extern const unsigned int rt_di_temporal_comp_spv_size;
extern const unsigned char rt_di_spatial_comp_spv[];
extern const unsigned int rt_di_spatial_comp_spv_size;
extern const unsigned char rt_cache_resolve_comp_spv[];
extern const unsigned int rt_cache_resolve_comp_spv_size;
extern const unsigned char rt_emis_build_comp_spv[];
extern const unsigned int rt_emis_build_comp_spv_size;
extern const unsigned char rt_emis_scan_comp_spv[];
extern const unsigned int rt_emis_scan_comp_spv_size;
extern const unsigned char scene_ssr_rt_comp_spv[];
extern const unsigned int scene_ssr_rt_comp_spv_size;
}

#define RT_ARENA_BYTES		( (VkDeviceSize)256 << 20 )
#define RT_MAX_DYNAMIC		4096		// world, brush models and characters a frame
#define RT_GEOM_BYTES		48

#define RT_MAX_DYN_GEOMS	8192		// characters' geometry records a frame
#define RT_MAX_IMAGES		8192		// the textures: world [0, 2048), scene [2048, 7680) (albedo and ORM), characters [7680, 8192)
#define RT_IMG_BASE_WORLD	0u
#define RT_IMG_BASE_SCENE	2048u
#define RT_IMG_BASE_CHAR	7680u
#define RT_IMG_END_CHAR		8192u
#define RT_BONES_BYTES		( 256 * 48 )	// vkUniformBones_t (shaders/glsl/global.h)

#define RT_GEOM_IMAGE		8u
#define RT_GEOM_ALPHA		1u
#define RT_GEOM_TWOSIDED	2u
#define RT_GEOM_SKY			4u		// a sky surface: a hit on it is a miss (the ray left the map)
#define RT_GEOM_GLASS		0x1000u	// r_rtGlass: a render scene blend (glass): shadow rays take its colour (rtTransmit)
#define RT_GEOM_DETAIL		0x4000u	// r_rtDetail: a render scene material's tiled detail layer (vk_rt_scene_detail; rt_bsdf.glsl)
#define RT_GEOM_THICK		0x2000u	// r_rtRefract: thick glass (a closed blend surface, RT_ThickGlass): rays refract through it
#define RT_GEOM_ATEST_SHIFT	4u		// bits 4..7: the alpha test (RT_ATEST_*)
#define RT_ATEST_GT_0		1u
#define RT_ATEST_LT_80		2u
#define RT_ATEST_GE_80		3u
#define RT_ATEST_GE_C0		4u
#define RT_GEOM_SRC_SHIFT	8u
#define RT_SRC_WORLD		0u
#define RT_SRC_SCENE		1u
#define RT_SRC_CHAR			2u
#define RT_MASK_WORLD		0x01u
#define RT_MASK_SCENE		0x02u
#define RT_MASK_CHAR		0x04u
#define RT_MASK_GLASS		0x08u	// r_rtGlass: the scene's glass (rt_trace.glsl rtTransmit only)
#define RT_MASK_REFRACT		0x10u	// r_rtRefract: the scene's thick glass (rt_trace.glsl rtGlassHit only)
#define RT_MASK_SKY			0x20u	// the world's sky surfaces, a BLAS of their own: closest-hit rays see them (a miss), the
									// visibility rays leave them out and stop at their first hit (rt_trace.glsl rtUnblocked)
#define RT_THICK_MIN		4.0f	// r_rtRefract: thick glass is at least this many units across its smallest extent

// rt_common.glsl RtGeom; orm: a scene material's ORM image slot (0 none), emis: its emissive light (half floats r g, b)
typedef struct { uint32_t vtx[2], idx[2], material, flags, image, orm, emis[2], pad[2]; } rtGeom_t;

typedef struct {
	VkBuffer		buf;
	VkDeviceMemory	mem;
	VkDeviceSize	size;
	VkDeviceAddress	addr;
	void			*ptr;		// host-visible ones: mapped
} rtBuffer_t;

typedef struct { VkImage image; VkDeviceMemory mem; VkImageView view; } rtImage_t;
typedef struct { float pos[4], color[4], axis[4]; } rtLight_t;	// rt_restir.glsl RtLight
#define RT_MAX_CHANGES	32	// rt_pass.glsl RtFrame change[]
#define RT_CHANGE_FRAMES	12	// a change sphere stays this many frames (the histories' window)
#define RT_SABER_SKIP	6.0f	// a saber light starts this far up the blade (units)
#define RT_MAX_LIGHTS		64
#define RT_CACHE_ENTRIES	262144u		// rt_gi_cache.glsl RT_CACHE_SIZE
#define RT_PASS_BINDINGS	40			// the screen passes' set 1 (rt_pass.glsl and the passes' own; 34..37 rt_emissive.glsl; 38 the scene's haze light; 39 RR's specular hit distance)
#define RT_MAX_EMIS_TRIS	65536u		// emissive triangles sampled as lights (more: the rest are only hit)

typedef struct {
	VkAccelerationStructureKHR	as;
	VkDeviceAddress				addr;
	uint32_t					firstGeom;		// its records' first (the instances' custom index)
	uint32_t					numGeoms;
} rtBlas_t;

// one geometry of a BLAS being built
typedef struct {
	VkDeviceAddress	vtx, idx;
	uint32_t		maxVertex, numTris;
	qboolean		opaque;
} rtBuildGeom_t;

static cvar_t *r_rt;
static cvar_t *r_rtDebug;
static cvar_t *r_rtReference;
static cvar_t *r_rtReferenceBounces;
static cvar_t *r_rtProbeGrid;
static cvar_t *r_rtSceneLod;
static cvar_t *r_rtCharacters;
static cvar_t *r_rtCharLodBias;
static cvar_t *r_rtSun;
static cvar_t *r_rtSunRadius;
static cvar_t *r_rtSunBlend;
static cvar_t *r_rtSunFilter;
static cvar_t *r_rtDlssRR;
static cvar_t *r_rtDlssRRTransparency;
static cvar_t *r_rtDlssRRGuides;
static cvar_t *r_rtLights;
static cvar_t *r_rtLightScale;
static cvar_t *r_rtSceneLights;
static cvar_t *r_rtSaberReach;
static cvar_t *r_rtGI;
static cvar_t *r_rtReflect;
static cvar_t *r_rtReflectRough;
static cvar_t *r_rtTestLights;
static cvar_t *r_rtGIClamp;
static cvar_t *r_rtGIScale;
static cvar_t *r_rtGIReach;
static cvar_t *r_rtShade;
static cvar_t *r_rtShadeBounces;
static cvar_t *r_rtAccum;
#define RT_SHADE_BINDINGS	19		// r_rtShade's set 2 (rt_shade_io.glsl)
static cvar_t *r_rtShadeDI;
static cvar_t *r_rtShadeCache;
static cvar_t *r_rtShadeFirefly;
static cvar_t *r_rtShadePSR;
cvar_t *r_rtShadeSparse;	// (also a scene environment's look value: vk_scene.cpp Scene_LoadEnv)
static cvar_t *r_rtShadeChecker;
static cvar_t *r_rtShadeEarly;
static cvar_t *r_rtGlass;
static cvar_t *r_rtRefract;
static cvar_t *r_rtNormalMaps;
static cvar_t *r_rtDetail;
static cvar_t *r_rtSceneShadows;
static cvar_t *r_rtSceneShadowGap;
static cvar_t *r_rtWaterReflect;
static cvar_t *r_rtShadeFilter;
static cvar_t *r_rtShadeClamp;
static cvar_t *r_rtShadeFilterSigma;
static struct {
	qboolean		deviceOn;		// the device has the extensions and features on
	qboolean		ready;			// entry points and pipelines made
	VkPhysicalDeviceAccelerationStructurePropertiesKHR asProps;

	PFN_vkGetBufferDeviceAddress						getBufferDeviceAddress;
	PFN_vkCreateAccelerationStructureKHR				createAS;
	PFN_vkDestroyAccelerationStructureKHR				destroyAS;
	PFN_vkGetAccelerationStructureBuildSizesKHR			buildSizes;
	PFN_vkCmdBuildAccelerationStructuresKHR				cmdBuild;
	PFN_vkGetAccelerationStructureDeviceAddressKHR		asAddress;
	PFN_vkCmdWriteAccelerationStructuresPropertiesKHR	cmdWriteProps;
	PFN_vkCmdCopyAccelerationStructureKHR				cmdCopy;
	PFN_vkCreateQueryPool								createQueryPool;
	PFN_vkDestroyQueryPool								destroyQueryPool;
	PFN_vkGetQueryPoolResults							getQueryResults;
	PFN_vkCmdResetQueryPool								cmdResetQueryPool;
	PFN_vkCmdFillBuffer									cmdFillBuffer;

	// static structures' storage: 256 MB buffers, bump-allocated, freed with their owner (world or scene)
	std::vector<rtBuffer_t>	arenas[2];		// 0 world, 1 scene
	VkDeviceSize			arenaUsed[2];

	// geometry
	rtBuffer_t				worldVerts, worldIndices;
	std::vector<rtGeom_t>	geoms[2];		// world's, scene's records (the scene's follow the world's on the GPU)
	std::vector<rtBlas_t>	blas[2];		// world: [0] bmodel 0, [i] bmodel i, [skyBlas] the sky; scene: per mesh (as = 0: none)
	int						skyBlas;		// the world's sky surfaces' BLAS (RT_MASK_SKY), past the brush models' (0: none)
	std::vector<int>		bmodelOfModel;	// tr.models index -> bmodel index (-1 none)
	rtBuffer_t				geomBuf;		// both record lists, then RT_MAX_DYN_GEOMS a frame's characters' records
	uint32_t				numStaticGeoms;	// world's and scene's
	uint32_t				geomVersion;	// bumped when geomBuf changes
	rtBuffer_t				geomHost[NUM_COMMAND_BUFFERS];	// the frame's dynamic records, copied after the static ones
	std::vector<rtGeom_t>	dynGeoms;

	// the alpha-tested textures (binding 3): image_t of each slot, and the view last written to each frame slot's set
	image_t					*images[RT_MAX_IMAGES];
	std::unordered_map<const image_t *, uint32_t> charImageSlot;
	uint32_t				numCharImages;
	std::vector<VkImageView> writtenView[NUM_COMMAND_BUFFERS];
	VkDeviceAddress			sceneVtxAddr, sceneIdxAddr;

	// TLAS: the scene's instances first (static), then the frame's dynamic ones
	std::vector<VkAccelerationStructureInstanceKHR> sceneInst;
	uint32_t				numStatic;		// scene instances uploaded
	rtBuffer_t				instBuf;		// device: static + RT_MAX_DYNAMIC
	rtBuffer_t				instHost[NUM_COMMAND_BUFFERS];	// the dynamic part, per slot
	uint32_t				instCap;
	rtBuffer_t				tlasBuf, tlasScratch;
	VkAccelerationStructureKHR tlas;
	qboolean				staticUploaded;

	// this frame's main view
	qboolean				haveView;
	vec3_t					viewOrigin, viewAxis[3];
	float					tanX, tanY;
	uint32_t				numDynamic;
	VkAccelerationStructureInstanceKHR dyn[RT_MAX_DYNAMIC];

	// passes
	VkDescriptorSetLayout	setLayout;
	VkPipelineLayout		pipeLayout;
	VkPipeline				debugPipe;
	VkDescriptorSetLayout	skinSetLayout;
	VkPipelineLayout		skinLayout;
	VkPipeline				skinPipe;
	VkDescriptorSet			skinSet[NUM_COMMAND_BUFFERS];
	VkBuffer				skinSetBuffer[NUM_COMMAND_BUFFERS];	// the frame slot's geometry buffer its set holds
	uint64_t				frame;			// vk_rt_end_frame calls
	VkDescriptorPool		pool;
	VkDescriptorSet			set[NUM_COMMAND_BUFFERS];
	uint32_t				setVersion[NUM_COMMAND_BUFFERS];
	VkImage					outImage;
	VkDeviceMemory			outMem;
	VkImageView				outView;
	uint32_t				outW, outH;
	VkSampler				sampler;

	// this frame's acceleration structures (built once a frame: by the screen passes, else by vk_rt_end_frame)
	qboolean				tlasReady;
	uint64_t				preparedFrame;	// rt.frame whose set 0 is written (written once: a bound set is not rewritten)

	// the screen passes (vk_rt_screen_passes): set 1, half-size images
	VkDescriptorSetLayout	passSetLayout;
	VkPipelineLayout		passLayout;
	VkPipeline				sunPipe, sunTemporalPipe, sunFilterPipe, gviewPipe, rrGuidePipe;
	VkPipeline				restirTemporalPipe, restirSpatialPipe, lightsCompositePipe;
	VkPipeline				giPipe, giResolvePipe, giFilterPipe;
	VkPipeline				reflectPipe;	// r_rtReflectRough: rt_reflect.comp
	uint32_t				waterFrame;		// r_rtWaterReflect: the frame (rt.frame + 1) whose early passes readied its pass, its push
	float					waterPush[4];
	VkPipeline				refPipe;		// r_rtReference: rt_reference.comp
	rtImage_t				refAccum;		// its mean (full size, rgba32f)
	uint32_t				refW, refH, refPaths;
	vec3_t					refEye, refAxis[3];
	int						refMod;
	VkPipeline				ssrPipe;		// r_rtReflect: the render scene's reflection pass, ray traced
	VkPipelineLayout		ssrLayout;
	VkDescriptorSetLayout	ssrFor;			// the scene's set layout it was made with
	rtImage_t				giRaw, giHist[2], giOut;	// r_rtGI (half size)
	rtBuffer_t				cacheKeys, cacheAccum, cacheValue;	// r_rtGI's hash grid
	qboolean				giFresh;
	VkDescriptorSet			passSet[NUM_COMMAND_BUFFERS];
	rtImage_t				gNormal, gAlbedo, sunRaw, sunHist[2], mask;
	rtImage_t				rrDiffuse, rrSpecular, rrNormal, rrColor;	// r_rtDlssRR's guides (the input's size), made when it runs
	rtImage_t				rrHitDist;	// r_rtDlssRRGuides 1: the specular ray's world-space hit distance (R32F)
	qboolean				rrBeforeWritten;	// r_rtDlssRRTransparency: this frame's light before the blended passes in sDiffTmp
	uint32_t				rrW, rrH;
	// r_rtLights: the view's dynamic lights (vk_rt_take_lights), their reservoirs and the composite
	std::vector<rtLight_t>	lights;
	std::vector<rtLight_t>	prevLights, prevScaled;	// last frame's (as taken; as the passes lit them: RT_LightChanges)
	float					changes[RT_MAX_CHANGES + 1][4];	// this frame's (RT_LightChanges: [0] the head)
	std::vector<std::pair<std::array<float, 4>, int>>	activeChanges;	// spheres and their frames left
	uint64_t				changeFrame;	// the frame they are for (the early and the usual call alike)
	rtBuffer_t				lightBuf[NUM_COMMAND_BUFFERS];
	rtImage_t				resv[2], lightOut, composite;
	uint32_t				compW, compH;
	qboolean				lightsFresh, compFresh;
	qboolean				rrFresh, rrWritten;		// rrWritten: this frame's guides were made
	uint32_t				gW, gH;
	qboolean				gFresh;			// made since the last pass: to GENERAL, no history
	rtBuffer_t				frameUbo[NUM_COMMAND_BUFFERS];
	VkSampler				nearest;
	uint32_t				histIndex;		// sunHist[] last written
	qboolean				prevValid;
	// r_rtShadeEarly: the screen passes run inside the main pass, after its depth prepass (vk_rt_shade_early); the
	// composite left for scene.frag (draw binding 43) rather than blitted over the finished frame
	qboolean				earlyMode;		// the passes running now are the early ones
	qboolean				earlyRan;		// they ran this frame (vk_rt_screen_passes' usual call then returns)
	qboolean				earlyRR;		// with Ray Reconstruction: the usual call makes RR's input from the frame (RT_RRFromFrame)
	qboolean				earlyShaded;	// r_rtShade's composite was written by them
	qboolean				earlyLast;		// last frame's ran (its sun went to the mask alone: scene.frag keeps the cascades)
	qboolean				viewTaken;		// vk_rt_capture_view ran for the early passes (the frame's later call returns)
	float					prevViewProj[16];
	vec3_t					prevEye, prevFwd;
	qboolean				passesRan;		// this frame (r_rtDebug 6..9 show them)
	int						sceneLightKind;	// what this frame's composite left in the render scene's bounce image (vk_rt_scene_light_kind)
	VkDescriptorSet			maskSet;		// the sun mask for the lit shaders (gen_frag, VK_DESC_RT_SUN)
	qboolean				maskSun;		// this frame's mask holds a traced sun (the next frame's lit shaders read it)
	qboolean				maskSunPrev;
	float					maskViewProj[16];	// the camera it was traced from
	vec3_t					maskEye, maskFwd;
	int						sceneLightKindPrev;
	// r_rtShade (vk_rt_screen_passes): the full-resolution traced shading, its set 2 and images (rt_shade_io.glsl)
	VkDescriptorSetLayout	shadeSetLayout;
	VkPipelineLayout		shadeLayout;
	VkPipeline				shadePathsPipe, shadePathsRefractPipe, shadePrimPipe, shadePrimRefractPipe;	// r_rtShadeSparse
	VkPipeline				shadePipe, shadeRefractPipe, shadeTemporalPipe, shadeFilterPipe, shadeCompositePipe, diTemporalPipe, diSpatialPipe, cacheResolvePipe;
	int						cacheUser;		// what the hash grid's cells hold: 1 r_rtGI's irradiance, 2 r_rtShade's outgoing light (cleared on a change)
	VkDescriptorSet			shadeSet[NUM_COMMAND_BUFFERS];
	VkDescriptorSetLayout	rrToneSetLayout;	// r_rtShade with HDR Ray Reconstruction: its output tone mapped (rt_rr_tone.comp)
	VkPipelineLayout		rrToneLayout;
	VkDescriptorSet			rrToneSet[NUM_COMMAND_BUFFERS];
	VkPipeline				rrTonePipe;
	qboolean				rrHdrWritten;	// this frame's rrColor written (linear light, RR's HDR input)
	qboolean				rrHitDistWritten;	// this frame's rrHitDist written (rt_shade.comp; rt_rrguide.comp does not)
	rtImage_t				sGeo[2], sDiffAlb, sSpecAlb, sEmis, sDiffRaw, sSpecRaw, sDiffHist[2], sSpecHist[2], sDiffOut, sSpecOut, sBase, sResv[2], sMom[2], sDiffTmp, sSpecTmp;
	rtImage_t				sPathD, sPathS, sPathG;	// r_rtShadeSparse: half size
	rtImage_t				sAccumStub;		// 1 x 1 rgba32f: binding 33 without r_rtAccum / r_rtReference (the composite declares it)
	uint32_t				shadeW, shadeH, shadeCur;
	qboolean				shadeFresh, shadePrevValid;
	// emissive triangles as lights (rt_emissive.glsl): the list the CPU makes at the scene's load (global geometry, primitive,
	// TLAS instance), the instances' transforms, and per instance / geometry the first light index; rt_emis_build.comp
	// turns them into world-space triangles with their power and the power's CDF (rt.emisDirty: once after the load)
	std::vector<uint32_t>	emisList;		// 4 a triangle: geometry, primitive, instance, 0
	std::vector<float>		emisXform;		// 12 an instance (the scene's placements)
	std::vector<uint32_t>	emisInstFirst;	// a scene instance's first triangle (~0: none emissive)
	uint32_t				numGlassInst;	// r_rtGlass: the glass placements (the last of rt.sceneInst)
	uint32_t				numThickInst;	// r_rtRefract: the thick glass placements (after the glass)
	uint32_t				numSabers;	// rt.lights' first ones: the sabers' blades (vk_rt_take_lights)
	uint32_t				sceneGeomBase, sceneMeshes;	// the scene's first record (after the world's) and its mesh count (drifts: vk_rt_capture_view)
	std::vector<uint32_t>	emisGeomOff;	// a static geometry's first triangle within its mesh's emissive ones (~0: not emissive)
	rtBuffer_t				emisSrc, emisTris, emisCdf, emisMap, emisNone;	// (emisMap: the aux list; emisNone: zeros, bound without any)
	uint32_t				numEmisTris;
	qboolean				emisDirty;
	VkPipeline				emisBuildPipe, emisScanPipe;
	char					dumpName[64];	// rt_dumpAccum: the next frame's accumulation image to a file
	rtBuffer_t				dumpBuf;
	qboolean				dumpPending;	// dumpBuf holds a copy recorded last frame
	char					geoDumpName[64];	// rt_dumpGeo: the next shaded frame's primary surfaces to a file
	rtBuffer_t				geoDumpBuf;
	qboolean				geoDumpPending;
	uint32_t				geoDumpW, geoDumpH;
} rt;

// characters: buffer device addresses by handle; a Ghoul2 LOD's VBO -> its model and LOD (both cleared with each map)
typedef struct { const mdxmData_t *glm; int lod, numLods; } rtLodOf_t;
static std::unordered_map<VkBuffer, VkDeviceAddress> rtBufferAddr;
static std::unordered_map<const VBO_t *, rtLodOf_t> rtLodOf;

/* ------------------------------------------------------------------ device */

static PFN_vkGetPhysicalDeviceFeatures2 rtGetFeatures2;
static VkPhysicalDeviceAccelerationStructureFeaturesKHR rtAsFeatures;
static VkPhysicalDeviceRayQueryFeaturesKHR rtRqFeatures;

static qboolean RT_HasExt( const VkExtensionProperties *available, uint32_t count, const char *name )
{
	for ( uint32_t i = 0; i < count; i++ )
		if ( !strcmp( available[i].extensionName, name ) )
			return qtrue;
	return qfalse;
}

// registered before the device is made, so a latched change (r_rt 1; vid_restart) applies to it
static void RT_RegisterLatched( void )
{
	r_rt = ri.Cvar_Get( "r_rt", "0", CVAR_ARCHIVE | CVAR_LATCH, "Ray-traced lighting (a looks mode; needs a GPU with ray queries): 0 off (the raster renderer, unchanged), 1 on. "
		"Builds acceleration structures for the world, brush models, render scenes and characters. See docs/renderer-raytracing.md" );
}

void vk_rt_device_skipped( const char *why )
{
	rt.deviceOn = qfalse;
	RT_RegisterLatched();
	if ( r_rt->integer > 0 )
		ri.Printf( PRINT_WARNING, "r_rt: %s; off (the raster renderer)\n", why );
}

qboolean vk_rt_device_setup( VkPhysicalDevice pd, PFN_vkGetPhysicalDeviceFeatures2 getFeatures2, const VkExtensionProperties *available,
	uint32_t count, const char **extList, uint32_t *extCount, VkDeviceCreateInfo *desc, VkPhysicalDeviceVulkan12Features *f12 )
{
	rt.deviceOn = qfalse;
	RT_RegisterLatched();
	if ( r_rt->integer <= 0 )
		return qfalse;
	if ( !RT_HasExt( available, count, VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME ) || !RT_HasExt( available, count, VK_KHR_RAY_QUERY_EXTENSION_NAME )
		|| !RT_HasExt( available, count, VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME ) ) {
		ri.Printf( PRINT_WARNING, "r_rt: this device has no ray queries (VK_KHR_ray_query, VK_KHR_acceleration_structure); off\n" );
		return qfalse;
	}
	VkPhysicalDeviceFeatures2 f2;
	VkPhysicalDeviceVulkan12Features q12;
	Com_Memset( &f2, 0, sizeof( f2 ) );
	Com_Memset( &q12, 0, sizeof( q12 ) );
	Com_Memset( &rtAsFeatures, 0, sizeof( rtAsFeatures ) );
	Com_Memset( &rtRqFeatures, 0, sizeof( rtRqFeatures ) );
	f2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
	q12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
	rtAsFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR;
	rtRqFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR;
	f2.pNext = &q12;
	q12.pNext = &rtAsFeatures;
	rtAsFeatures.pNext = &rtRqFeatures;
	getFeatures2( pd, &f2 );
	if ( !q12.bufferDeviceAddress || !rtAsFeatures.accelerationStructure || !rtRqFeatures.rayQuery || !q12.descriptorBindingPartiallyBound
		|| !q12.descriptorBindingVariableDescriptorCount ) {
		ri.Printf( PRINT_WARNING, "r_rt: the device lacks a ray query feature (bufferDeviceAddress %d, accelerationStructure %d, rayQuery %d); off\n",
			q12.bufferDeviceAddress, rtAsFeatures.accelerationStructure, rtRqFeatures.rayQuery );
		return qfalse;
	}
	Com_Memset( &rtAsFeatures, 0, sizeof( rtAsFeatures ) );
	Com_Memset( &rtRqFeatures, 0, sizeof( rtRqFeatures ) );
	rtAsFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR;
	rtAsFeatures.accelerationStructure = VK_TRUE;
	rtRqFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR;
	rtRqFeatures.rayQuery = VK_TRUE;
	rtAsFeatures.pNext = &rtRqFeatures;
	const void **tail = (const void **)&desc->pNext;
	while ( *tail )
		tail = (const void **)&( (VkBaseOutStructure *)*tail )->pNext;
	*tail = &rtAsFeatures;
	f12->bufferDeviceAddress = VK_TRUE;
	f12->descriptorBindingPartiallyBound = VK_TRUE;
	f12->descriptorBindingVariableDescriptorCount = VK_TRUE;
	extList[( *extCount )++] = VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME;
	extList[( *extCount )++] = VK_KHR_RAY_QUERY_EXTENSION_NAME;
	extList[( *extCount )++] = VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME;
	desc->enabledExtensionCount = *extCount;
	rtGetFeatures2 = getFeatures2;
	rt.deviceOn = qtrue;
	ri.Printf( PRINT_ALL, "r_rt: ray queries on (VK_KHR_acceleration_structure, VK_KHR_ray_query)\n" );
	return qtrue;
}

qboolean vk_rt_enabled( void )
{
	return ( rt.deviceOn && rt.ready ) ? qtrue : qfalse;
}

VkBufferUsageFlags vk_rt_geometry_usage( void )
{
	return rt.deviceOn ? ( VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR
		| VK_BUFFER_USAGE_STORAGE_BUFFER_BIT ) : 0;
}

void vk_rt_chain_alloc_flags( VkMemoryAllocateInfo *alloc, VkBufferUsageFlags usage )
{
	static VkMemoryAllocateFlagsInfo flags;	// (read during the allocation call that follows)
	if ( !( usage & VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT ) )
		return;
	Com_Memset( &flags, 0, sizeof( flags ) );
	flags.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO;
	flags.flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT;
	flags.pNext = alloc->pNext;
	alloc->pNext = &flags;
}

/* ------------------------------------------------------------------ buffers */

static qboolean RT_CreateBuffer( rtBuffer_t *b, VkDeviceSize size, VkBufferUsageFlags usage, qboolean host, const char *name )
{
	Com_Memset( b, 0, sizeof( *b ) );
	size = MAX( size, (VkDeviceSize)256 );
	usage |= VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
	VkBufferCreateInfo desc;
	Com_Memset( &desc, 0, sizeof( desc ) );
	desc.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
	desc.size = size;
	desc.usage = usage;
	desc.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
	if ( qvkCreateBuffer( vk.device, &desc, NULL, &b->buf ) != VK_SUCCESS )
		return qfalse;
	VkMemoryRequirements req;
	qvkGetBufferMemoryRequirements( vk.device, b->buf, &req );
	VkMemoryAllocateInfo alloc;
	Com_Memset( &alloc, 0, sizeof( alloc ) );
	alloc.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
	alloc.allocationSize = req.size;
	alloc.memoryTypeIndex = vk_find_memory_type( req.memoryTypeBits, host ? ( VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT )
		: VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT );
	vk_rt_chain_alloc_flags( &alloc, usage );
	if ( vk_vram_allocate_named( vk.device, &alloc, &b->mem, name ) != VK_SUCCESS ) {
		qvkDestroyBuffer( vk.device, b->buf, NULL );
		b->buf = VK_NULL_HANDLE;
		return qfalse;
	}
	qvkBindBufferMemory( vk.device, b->buf, b->mem, 0 );
	VkBufferDeviceAddressInfo ai;
	Com_Memset( &ai, 0, sizeof( ai ) );
	ai.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO;
	ai.buffer = b->buf;
	b->addr = rt.getBufferDeviceAddress( vk.device, &ai );
	b->size = size;
	if ( host )
		qvkMapMemory( vk.device, b->mem, 0, VK_WHOLE_SIZE, 0, &b->ptr );
	return qtrue;
}

static void RT_DestroyBuffer( rtBuffer_t *b )
{
	if ( b->ptr )
		qvkUnmapMemory( vk.device, b->mem );
	if ( b->buf )
		qvkDestroyBuffer( vk.device, b->buf, NULL );
	if ( b->mem )
		qvkFreeMemory( vk.device, b->mem, NULL );
	Com_Memset( b, 0, sizeof( *b ) );
}

static VkDeviceAddress RT_BufferAddress( VkBuffer buf )
{
	VkBufferDeviceAddressInfo ai;
	Com_Memset( &ai, 0, sizeof( ai ) );
	ai.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO;
	ai.buffer = buf;
	return rt.getBufferDeviceAddress( vk.device, &ai );
}

// a device-local buffer with `data`, through a host-visible copy (load time: waits)
static qboolean RT_StaticBuffer( rtBuffer_t *b, const void *data, VkDeviceSize size, VkBufferUsageFlags usage, const char *name )
{
	if ( !RT_CreateBuffer( b, size, usage | VK_BUFFER_USAGE_TRANSFER_DST_BIT, qfalse, name ) )
		return qfalse;
	rtBuffer_t staging;
	if ( !RT_CreateBuffer( &staging, size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, qtrue, "rt staging" ) )
		return qfalse;
	memcpy( staging.ptr, data, (size_t)size );
	VkCommandBuffer cmd = vk_begin_command_buffer();
	VkBufferCopy region = { 0, 0, size };
	qvkCmdCopyBuffer( cmd, staging.buf, b->buf, 1, &region );
	vk_end_command_buffer( cmd, __func__ );
	RT_DestroyBuffer( &staging );
	return qtrue;
}

// storage for a static structure from the owner's arenas (`align` a power of two)
static qboolean RT_ArenaAlloc( int owner, VkDeviceSize size, VkBuffer *buf, VkDeviceSize *offset )
{
	const VkDeviceSize align = 256;
	VkDeviceSize at = ( rt.arenaUsed[owner] + align - 1 ) & ~( align - 1 );
	if ( rt.arenas[owner].empty() || at + size > rt.arenas[owner].back().size ) {
		rtBuffer_t a;
		if ( !RT_CreateBuffer( &a, MAX( RT_ARENA_BYTES, size ), VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR, qfalse, "rt blas arena" ) )
			return qfalse;
		rt.arenas[owner].push_back( a );
		at = 0;
	}
	*buf = rt.arenas[owner].back().buf;
	*offset = at;
	rt.arenaUsed[owner] = at + size;
	return qtrue;
}

static void RT_FreeOwner( int owner )
{
	for ( size_t i = 0; i < rt.blas[owner].size(); i++ )
		if ( rt.blas[owner][i].as )
			rt.destroyAS( vk.device, rt.blas[owner][i].as, NULL );
	rt.blas[owner].clear();
	for ( size_t i = 0; i < rt.arenas[owner].size(); i++ )
		RT_DestroyBuffer( &rt.arenas[owner][i] );
	rt.arenas[owner].clear();
	rt.arenaUsed[owner] = 0;
	rt.geoms[owner].clear();
}

/* ------------------------------------------------------------------ BLAS builds */

typedef struct {
	int								owner;
	std::vector<rtBuildGeom_t>		geoms;
	uint32_t						slot;		// rt.blas[owner] index the result goes to
} rtBuildJob_t;

// builds each job's BLAS (prefer fast trace, compaction allowed), compacts it into the owner's arena; batches of
// limited scratch and temporary storage, each submitted and waited (load time)
static void RT_BuildBlases( std::vector<rtBuildJob_t> &jobs )
{
	if ( jobs.empty() )
		return;
	const VkDeviceSize scratchAlign = MAX( (VkDeviceSize)rt.asProps.minAccelerationStructureScratchOffsetAlignment, (VkDeviceSize)256 );
	const VkDeviceSize maxTemp = (VkDeviceSize)256 << 20, maxScratch = (VkDeviceSize)128 << 20;
	const uint32_t maxBatch = 512;

	VkQueryPoolCreateInfo qp;
	Com_Memset( &qp, 0, sizeof( qp ) );
	qp.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
	qp.queryType = VK_QUERY_TYPE_ACCELERATION_STRUCTURE_COMPACTED_SIZE_KHR;
	qp.queryCount = maxBatch;
	VkQueryPool query = VK_NULL_HANDLE;
	rt.createQueryPool( vk.device, &qp, NULL, &query );

	size_t next = 0;
	uint64_t totalBuilt = 0, totalCompact = 0;
	while ( next < jobs.size() ) {
		// size this batch
		struct pending_t {
			size_t job; VkAccelerationStructureKHR as; VkDeviceSize tempOfs, size, scratchOfs, scratch;
			std::vector<VkAccelerationStructureGeometryKHR> g; std::vector<VkAccelerationStructureBuildRangeInfoKHR> r;
		};
		std::vector<pending_t> batch;
		VkDeviceSize tempUsed = 0, scratchUsed = 0;
		while ( next < jobs.size() && batch.size() < maxBatch ) {
			const rtBuildJob_t &j = jobs[next];
			pending_t p;
			p.job = next;
			p.as = VK_NULL_HANDLE;
			std::vector<uint32_t> counts;
			for ( size_t k = 0; k < j.geoms.size(); k++ ) {
				const rtBuildGeom_t &bg = j.geoms[k];
				VkAccelerationStructureGeometryKHR g;
				Com_Memset( &g, 0, sizeof( g ) );
				g.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
				g.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
				g.flags = bg.opaque ? VK_GEOMETRY_OPAQUE_BIT_KHR : VK_GEOMETRY_NO_DUPLICATE_ANY_HIT_INVOCATION_BIT_KHR;
				g.geometry.triangles.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR;
				g.geometry.triangles.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT;
				g.geometry.triangles.vertexData.deviceAddress = bg.vtx;
				g.geometry.triangles.vertexStride = 28;
				g.geometry.triangles.maxVertex = bg.maxVertex;
				g.geometry.triangles.indexType = VK_INDEX_TYPE_UINT32;
				g.geometry.triangles.indexData.deviceAddress = bg.idx;
				p.g.push_back( g );
				VkAccelerationStructureBuildRangeInfoKHR r = { bg.numTris, 0, 0, 0 };
				p.r.push_back( r );
				counts.push_back( bg.numTris );
			}
			VkAccelerationStructureBuildGeometryInfoKHR info;
			Com_Memset( &info, 0, sizeof( info ) );
			info.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
			info.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
			info.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR | VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_COMPACTION_BIT_KHR;
			info.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
			info.geometryCount = (uint32_t)p.g.size();
			info.pGeometries = p.g.data();
			VkAccelerationStructureBuildSizesInfoKHR sz;
			Com_Memset( &sz, 0, sizeof( sz ) );
			sz.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR;
			rt.buildSizes( vk.device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &info, counts.data(), &sz );
			p.size = ( sz.accelerationStructureSize + 255 ) & ~(VkDeviceSize)255;
			p.scratch = ( sz.buildScratchSize + scratchAlign - 1 ) & ~( scratchAlign - 1 );
			if ( !batch.empty() && ( tempUsed + p.size > maxTemp || scratchUsed + p.scratch > maxScratch ) )
				break;
			p.tempOfs = tempUsed;
			p.scratchOfs = scratchUsed;
			tempUsed += p.size;
			scratchUsed += p.scratch;
			batch.push_back( p );
			next++;
		}

		rtBuffer_t temp, scratch;
		if ( !RT_CreateBuffer( &temp, tempUsed, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR, qfalse, "rt blas build" )
			|| !RT_CreateBuffer( &scratch, scratchUsed + scratchAlign, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, qfalse, "rt blas scratch" ) ) {
			ri.Printf( PRINT_WARNING, "r_rt: out of memory building %d BLASes\n", (int)batch.size() );
			RT_DestroyBuffer( &temp );
			break;
		}
		const VkDeviceAddress scratchBase = ( scratch.addr + scratchAlign - 1 ) & ~( scratchAlign - 1 );

		VkCommandBuffer cmd = vk_begin_command_buffer();
		rt.cmdResetQueryPool( cmd, query, 0, maxBatch );
		std::vector<VkAccelerationStructureKHR> built;
		for ( size_t b = 0; b < batch.size(); b++ ) {
			pending_t &p = batch[b];
			VkAccelerationStructureCreateInfoKHR ci;
			Com_Memset( &ci, 0, sizeof( ci ) );
			ci.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR;
			ci.buffer = temp.buf;
			ci.offset = p.tempOfs;
			ci.size = p.size;
			ci.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
			rt.createAS( vk.device, &ci, NULL, &p.as );
			VkAccelerationStructureBuildGeometryInfoKHR info;
			Com_Memset( &info, 0, sizeof( info ) );
			info.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
			info.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
			info.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR | VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_COMPACTION_BIT_KHR;
			info.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
			info.dstAccelerationStructure = p.as;
			info.geometryCount = (uint32_t)p.g.size();
			info.pGeometries = p.g.data();
			info.scratchData.deviceAddress = scratchBase + p.scratchOfs;
			const VkAccelerationStructureBuildRangeInfoKHR *ranges = p.r.data();
			rt.cmdBuild( cmd, 1, &info, &ranges );
			built.push_back( p.as );
		}
		VkMemoryBarrier mb;
		Com_Memset( &mb, 0, sizeof( mb ) );
		mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
		mb.srcAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
		mb.dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR;
		qvkCmdPipelineBarrier( cmd, VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR, VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
			0, 1, &mb, 0, NULL, 0, NULL );
		rt.cmdWriteProps( cmd, (uint32_t)built.size(), built.data(), VK_QUERY_TYPE_ACCELERATION_STRUCTURE_COMPACTED_SIZE_KHR, query, 0 );
		vk_end_command_buffer( cmd, "rt blas build" );

		std::vector<VkDeviceSize> compact( batch.size(), 0 );
		rt.getQueryResults( vk.device, query, 0, (uint32_t)batch.size(), compact.size() * sizeof( VkDeviceSize ), compact.data(),
			sizeof( VkDeviceSize ), VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT );

		cmd = vk_begin_command_buffer();
		for ( size_t b = 0; b < batch.size(); b++ ) {
			pending_t &p = batch[b];
			const rtBuildJob_t &j = jobs[p.job];
			rtBlas_t &dst = rt.blas[j.owner][j.slot];
			VkBuffer buf;
			VkDeviceSize ofs;
			const VkDeviceSize size = compact[b] ? compact[b] : p.size;
			if ( !RT_ArenaAlloc( j.owner, size, &buf, &ofs ) )
				continue;
			VkAccelerationStructureCreateInfoKHR ci;
			Com_Memset( &ci, 0, sizeof( ci ) );
			ci.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR;
			ci.buffer = buf;
			ci.offset = ofs;
			ci.size = size;
			ci.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
			if ( rt.createAS( vk.device, &ci, NULL, &dst.as ) != VK_SUCCESS ) {
				dst.as = VK_NULL_HANDLE;
				continue;
			}
			VkCopyAccelerationStructureInfoKHR cp;
			Com_Memset( &cp, 0, sizeof( cp ) );
			cp.sType = VK_STRUCTURE_TYPE_COPY_ACCELERATION_STRUCTURE_INFO_KHR;
			cp.src = p.as;
			cp.dst = dst.as;
			cp.mode = compact[b] ? VK_COPY_ACCELERATION_STRUCTURE_MODE_COMPACT_KHR : VK_COPY_ACCELERATION_STRUCTURE_MODE_CLONE_KHR;
			rt.cmdCopy( cmd, &cp );
			totalBuilt += p.size;
			totalCompact += size;
		}
		vk_end_command_buffer( cmd, "rt blas compact" );

		for ( size_t b = 0; b < batch.size(); b++ ) {
			rt.destroyAS( vk.device, batch[b].as, NULL );
			const rtBuildJob_t &j = jobs[batch[b].job];
			rtBlas_t &dst = rt.blas[j.owner][j.slot];
			if ( dst.as ) {
				VkAccelerationStructureDeviceAddressInfoKHR ai;
				Com_Memset( &ai, 0, sizeof( ai ) );
				ai.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR;
				ai.accelerationStructure = dst.as;
				dst.addr = rt.asAddress( vk.device, &ai );
			}
		}
		RT_DestroyBuffer( &temp );
		RT_DestroyBuffer( &scratch );
	}
	if ( query )
		rt.destroyQueryPool( vk.device, query, NULL );
	ri.Printf( PRINT_ALL, "r_rt: %d BLASes, %.1f MB built, %.1f MB compacted\n", (int)jobs.size(), totalBuilt / 1048576.0, totalCompact / 1048576.0 );
}

/* ------------------------------------------------------------------ geometry records */

static void RT_UploadGeoms( void )
{
	qvkDeviceWaitIdle( vk.device );
	RT_DestroyBuffer( &rt.geomBuf );
	std::vector<rtGeom_t> all( rt.geoms[0] );
	all.insert( all.end(), rt.geoms[1].begin(), rt.geoms[1].end() );
	// the scene's records were numbered from 0: their BLASes' custom index moves by the world's count (applied when
	// the instances are written). The characters' records of each frame follow (RT_MAX_DYN_GEOMS, copied per frame)
	rt.numStaticGeoms = (uint32_t)all.size();
	rtGeom_t zero;
	Com_Memset( &zero, 0, sizeof( zero ) );
	all.resize( all.size() + RT_MAX_DYN_GEOMS, zero );
	RT_StaticBuffer( &rt.geomBuf, all.data(), (VkDeviceSize)all.size() * sizeof( rtGeom_t ), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "rt geometry records" );
	rt.geomVersion++;
}

/* ------------------------------------------------------------------ the BSP world */

typedef struct { float pos[3]; int8_t nrm[4], tan[4]; float uv[2]; } rtVertex_t;

static int8_t RT_Snorm( float v )
{
	v = Com_Clamp( -1.0f, 1.0f, v );
	return (int8_t)( v * 127.0f + ( v >= 0.0f ? 0.5f : -0.5f ) );
}

// a stage's alpha test as RT_ATEST_* (0: none)
static uint32_t RT_AlphaTest( unsigned stateBits )
{
	switch ( stateBits & GLS_ATEST_BITS ) {
	case GLS_ATEST_GT_0: return RT_ATEST_GT_0;
	case GLS_ATEST_LT_80: return RT_ATEST_LT_80;
	case GLS_ATEST_GE_80: return RT_ATEST_GE_80;
	case GLS_ATEST_GE_C0: return RT_ATEST_GE_C0;
	default: return 0;
	}
}

// whether a world surface is traced, and its geometry flags (sky; an alpha test and its texture)
static qboolean RT_SurfaceWanted( const msurface_t *surf, uint32_t *flags, image_t **image )
{
	const shader_t *sh = surf->shader;
	*flags = 0;
	*image = NULL;
	if ( !sh )
		return qfalse;
	if ( sh->isSky || ( sh->surfaceFlags & SURF_SKY ) ) {	// kept, so rays stop where the map ends
		*flags = RT_GEOM_SKY;
		return qtrue;
	}
	if ( ( sh->surfaceFlags & SURF_NODRAW ) || sh->polygonOffset )
		return qfalse;
	if ( sh->sort > SS_OPAQUE && sh->sort >= SS_BLEND0 )	// translucent
		return qfalse;
	if ( !sh->stages[0] )
		return qfalse;
	const uint32_t test = RT_AlphaTest( sh->stages[0]->stateBits );
	if ( test ) {
		*image = sh->stages[0]->bundle[0].image[0];
		if ( *image )
			*flags = RT_GEOM_ALPHA | ( test << RT_GEOM_ATEST_SHIFT );
	} else if ( ( sh->stages[0]->stateBits & ( GLS_SRCBLEND_BITS | GLS_DSTBLEND_BITS ) ) && sh->sort > SS_OPAQUE )
		return qfalse;
	else {
		// the G-buffer's albedo: the first stage's texture that is not the lightmap
		for ( int i = 0; i < 2 && !*image; i++ ) {
			const shaderStage_t *st = sh->stages[i];
			if ( !st )
				break;
			for ( int b = 0; b < 2 && !*image; b++ )
				if ( !st->bundle[b].isLightmap && st->bundle[b].image[0] && st->bundle[b].image[0] != tr.whiteImage )
					*image = st->bundle[b].image[0];
		}
	}
	return qtrue;
}

// a surface's triangles appended to the world's arrays (positions in its own space)
static void RT_AppendSurface( const msurface_t *surf, std::vector<rtVertex_t> &verts, std::vector<uint32_t> &idx, uint32_t base )
{
	const surfaceType_t type = *surf->data;
	if ( type == SF_FACE ) {
		const srfSurfaceFace_t *f = (const srfSurfaceFace_t *)surf->data;
		const int *ind = (const int *)( (const byte *)f + f->ofsIndices );
		const uint32_t v0 = (uint32_t)verts.size() - base;
		for ( int i = 0; i < f->numPoints; i++ ) {
			rtVertex_t v;
			Com_Memset( &v, 0, sizeof( v ) );
			VectorCopy( f->points[i], v.pos );
			v.nrm[0] = RT_Snorm( f->plane.normal[0] );
			v.nrm[1] = RT_Snorm( f->plane.normal[1] );
			v.nrm[2] = RT_Snorm( f->plane.normal[2] );
			v.uv[0] = f->points[i][3];
			v.uv[1] = f->points[i][4];
			verts.push_back( v );
		}
		for ( int i = 0; i < f->numIndices; i++ )
			idx.push_back( v0 + (uint32_t)ind[i] );
	} else if ( type == SF_GRID ) {
		const srfGridMesh_t *g = (const srfGridMesh_t *)surf->data;
		const uint32_t v0 = (uint32_t)verts.size() - base;
		for ( int i = 0; i < g->width * g->height; i++ ) {
			const srfVert_t *s = &g->verts[i];
			rtVertex_t v;
			Com_Memset( &v, 0, sizeof( v ) );
			VectorCopy( s->xyz, v.pos );
			v.nrm[0] = RT_Snorm( s->normal[0] );
			v.nrm[1] = RT_Snorm( s->normal[1] );
			v.nrm[2] = RT_Snorm( s->normal[2] );
			v.uv[0] = s->st[0];
			v.uv[1] = s->st[1];
			verts.push_back( v );
		}
		for ( int y = 0; y < g->height - 1; y++ )
			for ( int x = 0; x < g->width - 1; x++ ) {
				const uint32_t a = v0 + y * g->width + x, b = a + 1, c = a + g->width, d = c + 1;
				idx.push_back( a ); idx.push_back( c ); idx.push_back( b );
				idx.push_back( b ); idx.push_back( c ); idx.push_back( d );
			}
	} else if ( type == SF_TRIANGLES ) {
		const srfTriangles_t *t = (const srfTriangles_t *)surf->data;
		const uint32_t v0 = (uint32_t)verts.size() - base;
		for ( int i = 0; i < t->numVerts; i++ ) {
			const srfVert_t *s = &t->verts[i];
			rtVertex_t v;
			Com_Memset( &v, 0, sizeof( v ) );
			VectorCopy( s->xyz, v.pos );
			v.nrm[0] = RT_Snorm( s->normal[0] );
			v.nrm[1] = RT_Snorm( s->normal[1] );
			v.nrm[2] = RT_Snorm( s->normal[2] );
			v.uv[0] = s->st[0];
			v.uv[1] = s->st[1];
			verts.push_back( v );
		}
		for ( int i = 0; i < t->numIndexes; i++ )
			idx.push_back( v0 + (uint32_t)t->indexes[i] );
	}
}

void vk_rt_world_free( void )
{
	if ( !rt.ready )
		return;
	qvkDeviceWaitIdle( vk.device );
	RT_FreeOwner( 0 );
	RT_DestroyBuffer( &rt.worldVerts );
	RT_DestroyBuffer( &rt.worldIndices );
	rt.bmodelOfModel.clear();
	for ( uint32_t i = RT_IMG_BASE_WORLD; i < RT_IMG_BASE_SCENE; i++ )
		rt.images[i] = NULL;
}

void vk_rt_world_load( void )
{
	if ( !rt.ready || !tr.world )
		return;
	vk_rt_world_free();
	const double t0 = R_SunProfNow();

	// the brush models: tr.models of type MOD_BRUSH (bmodel 0 is the world)
	int numBmodels = 0;
	rt.bmodelOfModel.assign( tr.numModels, -1 );
	for ( int i = 0; i < tr.numModels; i++ ) {
		const model_t *m = tr.models[i];
		if ( m && m->type == MOD_BRUSH && m->data.bmodel ) {
			const int b = (int)( m->data.bmodel - tr.world->bmodels );
			rt.bmodelOfModel[i] = b;
			numBmodels = MAX( numBmodels, b + 1 );
		}
	}
	if ( numBmodels <= 0 )
		return;

	// gather each brush model's wanted surfaces, grouped by shader: one geometry per (bmodel, shader)
	std::vector<rtVertex_t> verts;
	std::vector<uint32_t> idx;
	struct span_t { uint32_t vtx, idx, numIdx, maxV; const shader_t *sh; uint32_t flags; image_t *image; };
	// (spans[numBmodels]: the world's sky surfaces, moved out of bmodel 0 into a BLAS of their own, RT_MASK_SKY)
	std::vector<std::vector<span_t>> spans( numBmodels + 1 );
	for ( int b = 0; b < numBmodels; b++ ) {
		const bmodel_t *bm = &tr.world->bmodels[b];
		std::vector<const msurface_t *> list;
		for ( int s = 0; s < bm->numSurfaces; s++ ) {
			uint32_t flags;
			image_t *image;
			if ( RT_SurfaceWanted( &bm->firstSurface[s], &flags, &image ) )
				list.push_back( &bm->firstSurface[s] );
		}
		std::stable_sort( list.begin(), list.end(), []( const msurface_t *a, const msurface_t *c ) { return a->shader->index < c->shader->index; } );
		for ( size_t k = 0; k < list.size(); ) {
			span_t sp;
			sp.sh = list[k]->shader;
			RT_SurfaceWanted( list[k], &sp.flags, &sp.image );
			sp.vtx = (uint32_t)verts.size();
			sp.idx = (uint32_t)idx.size();
			while ( k < list.size() && list[k]->shader == sp.sh ) {
				RT_AppendSurface( list[k], verts, idx, sp.vtx );
				k++;
			}
			sp.numIdx = (uint32_t)idx.size() - sp.idx;
			sp.maxV = (uint32_t)verts.size() - sp.vtx;
			if ( sp.numIdx >= 3 && sp.maxV )
				spans[b].push_back( sp );
		}
	}
	if ( verts.empty() || idx.empty() )
		return;
	{
		std::vector<span_t> keep;
		for ( const span_t &sp : spans[0] )
			( ( sp.flags & RT_GEOM_SKY ) ? spans[numBmodels] : keep ).push_back( sp );
		spans[0].swap( keep );
	}
	const VkBufferUsageFlags use = VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
	if ( !RT_StaticBuffer( &rt.worldVerts, verts.data(), (VkDeviceSize)verts.size() * sizeof( rtVertex_t ), use, "rt world vertices" )
		|| !RT_StaticBuffer( &rt.worldIndices, idx.data(), (VkDeviceSize)idx.size() * 4, use, "rt world indices" ) ) {
		ri.Printf( PRINT_WARNING, "r_rt: could not upload the world's geometry\n" );
		return;
	}
	rt.blas[0].assign( numBmodels + 1, rtBlas_t() );
	Com_Memset( rt.blas[0].data(), 0, sizeof( rtBlas_t ) * ( numBmodels + 1 ) );
	rt.skyBlas = numBmodels;
	// the world's alpha-tested textures (binding 3 from RT_IMG_BASE_WORLD); past the range they trace opaque
	for ( uint32_t i = RT_IMG_BASE_WORLD; i < RT_IMG_BASE_SCENE; i++ )
		rt.images[i] = NULL;
	std::unordered_map<const image_t *, uint32_t> worldSlots;
	rt.charImageSlot.clear();	// (a new map: the models' images and buffers may be gone)
	rtBufferAddr.clear();
	rtLodOf.clear();
	rt.numCharImages = 0;
	for ( uint32_t i = RT_IMG_BASE_CHAR; i < RT_IMG_END_CHAR; i++ )
		rt.images[i] = NULL;
	std::vector<rtBuildJob_t> jobs;
	for ( int b = 0; b <= numBmodels; b++ ) {
		if ( spans[b].empty() )
			continue;
		rtBuildJob_t j;
		j.owner = 0;
		j.slot = b;
		rt.blas[0][b].firstGeom = (uint32_t)rt.geoms[0].size();
		rt.blas[0][b].numGeoms = (uint32_t)spans[b].size();
		for ( size_t k = 0; k < spans[b].size(); k++ ) {
			const span_t &sp = spans[b][k];
			rtBuildGeom_t g;
			g.vtx = rt.worldVerts.addr + (VkDeviceAddress)sp.vtx * sizeof( rtVertex_t );
			g.idx = rt.worldIndices.addr + (VkDeviceAddress)sp.idx * 4;
			g.maxVertex = sp.maxV - 1;
			g.numTris = sp.numIdx / 3;
			uint32_t flags = sp.flags;
			uint32_t slot = 0;
			image_t *img = sp.image;
			if ( img ) {	// its alpha test's and the G-buffer's albedo
				auto it = worldSlots.find( img );
				if ( it != worldSlots.end() )
					slot = it->second;
				else if ( worldSlots.size() < RT_IMG_BASE_SCENE - RT_IMG_BASE_WORLD ) {
					slot = RT_IMG_BASE_WORLD + (uint32_t)worldSlots.size();
					worldSlots[img] = slot;
					rt.images[slot] = img;
				} else {
					flags &= ~( RT_GEOM_ALPHA | ( 15u << RT_GEOM_ATEST_SHIFT ) );
					img = NULL;	// (past the range: opaque, grey)
				}
				if ( img )
					flags |= RT_GEOM_IMAGE;
			}
			g.opaque = ( flags & RT_GEOM_ALPHA ) ? qfalse : qtrue;
			j.geoms.push_back( g );
			rtGeom_t r;
			Com_Memset( &r, 0, sizeof( r ) );
			r.vtx[0] = (uint32_t)g.vtx; r.vtx[1] = (uint32_t)( g.vtx >> 32 );
			r.idx[0] = (uint32_t)g.idx; r.idx[1] = (uint32_t)( g.idx >> 32 );
			r.material = (uint32_t)sp.sh->index;
			r.image = slot;
			r.flags = flags | ( sp.sh->cullType == CT_TWO_SIDED ? RT_GEOM_TWOSIDED : 0u ) | ( RT_SRC_WORLD << RT_GEOM_SRC_SHIFT );
			rt.geoms[0].push_back( r );
		}
		jobs.push_back( j );
	}
	RT_BuildBlases( jobs );
	RT_UploadGeoms();
	ri.Printf( PRINT_ALL, "r_rt: world %d brush models, %d vertices, %d triangles, %d geometries, %d alpha-tested textures, %.0f ms\n", numBmodels,
		(int)verts.size(), (int)idx.size() / 3, (int)rt.geoms[0].size(), (int)worldSlots.size(), R_SunProfNow() - t0 );
}

/* ------------------------------------------------------------------ the render scene */

void vk_rt_scene_free( void )
{
	if ( !rt.ready )
		return;
	qvkDeviceWaitIdle( vk.device );
	RT_FreeOwner( 1 );
	rt.sceneInst.clear();
	rt.sceneMeshes = 0;
	rt.numStatic = 0;
	rt.emisList.clear();
	rt.emisXform.clear();
	rt.emisInstFirst.clear();
	rt.numGlassInst = 0;
	rt.numThickInst = 0;
	rt.emisGeomOff.clear();
	RT_DestroyBuffer( &rt.emisSrc );
	RT_DestroyBuffer( &rt.emisTris );
	RT_DestroyBuffer( &rt.emisCdf );
	RT_DestroyBuffer( &rt.emisMap );
	rt.numEmisTris = 0;
	rt.emisDirty = qfalse;
	rt.staticUploaded = qfalse;
	for ( uint32_t i = RT_IMG_BASE_SCENE; i < RT_IMG_BASE_CHAR; i++ )
		rt.images[i] = NULL;
}

// scene file records (vk_scene_local.h): repeated here so this file needs no scene internals
typedef struct { float center[3], radius; uint32_t firstLod, numLods, pad[2]; } rtScnMesh_t;
typedef struct { uint32_t firstPart, numParts; float screen; uint32_t pad; } rtScnLod_t;
typedef struct { uint32_t firstIndex, numIndices; int32_t vertexOffset; uint32_t material; } rtScnPart_t;

// r_rtRefract: is a blend part thick glass, a body rays refract through (a sphere, a lens, a block), rather than a pane?
// A closed surface (every edge, its ends matched by position, shared by exactly two triangles; degenerate ones left out)
// at least RT_THICK_MIN units across its smallest extent: a flat pane fails the extent, an open or one-sided mesh the
// closure. vtx: the scene's vertices (28 bytes each, the position first)
static qboolean RT_ThickGlass( const byte *vtx, const uint32_t *indices, const rtScnPart_t &pt )
{
	if ( !vtx || pt.numIndices < 12 || pt.numIndices > 3 * 262144 )
		return qfalse;
	vec3_t lo = { 1e30f, 1e30f, 1e30f }, hi = { -1e30f, -1e30f, -1e30f };
	std::unordered_map<uint64_t, uint32_t> ids;	// a position (quantised to 1/64 unit) -> its id
	std::unordered_map<uint64_t, uint32_t> edges;	// an edge's two ids -> the triangles sharing it
	auto idOf = [&]( uint32_t k ) -> uint32_t {
		const float *v = (const float *)( vtx + (size_t)( (int64_t)pt.vertexOffset + k ) * 28 );
		for ( int a = 0; a < 3; a++ ) {
			lo[a] = MIN( lo[a], v[a] );
			hi[a] = MAX( hi[a], v[a] );
		}
		const uint64_t key = ( (uint64_t)( (int64_t)floorf( v[0] * 64.0f + 0.5f ) & 0x1fffff ) << 42 )
			| ( (uint64_t)( (int64_t)floorf( v[1] * 64.0f + 0.5f ) & 0x1fffff ) << 21 ) | (uint64_t)( (int64_t)floorf( v[2] * 64.0f + 0.5f ) & 0x1fffff );
		auto it = ids.find( key );
		if ( it != ids.end() )
			return it->second;
		const uint32_t id = (uint32_t)ids.size();
		ids[key] = id;
		return id;
	};
	for ( uint32_t t = 0; t + 2 < pt.numIndices; t += 3 ) {
		const uint32_t a = idOf( indices[pt.firstIndex + t] ), b = idOf( indices[pt.firstIndex + t + 1] ), c = idOf( indices[pt.firstIndex + t + 2] );
		if ( a == b || b == c || a == c )
			continue;
		const uint32_t e[3][2] = { { a, b }, { b, c }, { c, a } };
		for ( int k = 0; k < 3; k++ )
			edges[( (uint64_t)MIN( e[k][0], e[k][1] ) << 32 ) | MAX( e[k][0], e[k][1] )]++;
	}
	if ( edges.empty() || MIN( hi[0] - lo[0], MIN( hi[1] - lo[1], hi[2] - lo[2] ) ) < RT_THICK_MIN )
		return qfalse;
	for ( const auto &e : edges )
		if ( e.second != 2 )
			return qfalse;
	return qtrue;
}
typedef struct { float m[12]; uint32_t mesh; float nearDist; uint32_t slot; float hide; } rtScnInstance_t;

static uint16_t RT_Half( float f )
{
	union { float f; uint32_t u; } v;
	v.f = f;
	const uint32_t sign = ( v.u >> 16 ) & 0x8000u;
	const int32_t e = (int32_t)( ( v.u >> 23 ) & 0xff ) - 127 + 15;
	if ( e <= 0 )
		return (uint16_t)sign;
	if ( e >= 31 )
		return (uint16_t)( sign | 0x7bffu );
	return (uint16_t)( sign | ( (uint32_t)e << 10 ) | ( ( v.u >> 13 ) & 0x3ffu ) );
}

// r_rtDetail (vk_scene.cpp, once it has read the scene's maps/<map>.xdet, after vk_rt_scene_load): each opaque scene
// geometry's detail layer (version 1: its image; tiles per UV unit, normal strength, roughness range, colour strength)
// into its record (RT_GEOM_DETAIL: rt_bsdf.glsl), its image in a free scene slot after the rest
void vk_rt_scene_detail( struct image_s *const *detail, const float *parm, uint32_t numMats )
{
	if ( !rt.ready || !r_rtDetail || !r_rtDetail->integer || !detail || !parm || rt.geoms[1].empty() )
		return;
	std::unordered_map<const image_t *, uint32_t> slots;
	uint32_t next = RT_IMG_BASE_CHAR;
	for ( uint32_t i = RT_IMG_BASE_SCENE; i < RT_IMG_BASE_CHAR; i++ ) {
		if ( rt.images[i] )
			slots[rt.images[i]] = i;
		else if ( next == RT_IMG_BASE_CHAR )
			next = i;
	}
	uint32_t numGeoms = 0, numImages = 0;
	for ( rtGeom_t &r : rt.geoms[1] ) {
		const uint32_t m = r.material & 0xffffu;
		if ( m >= numMats || ( ( r.flags >> RT_GEOM_SRC_SHIFT ) & 15u ) != RT_SRC_SCENE || ( r.flags & RT_GEOM_GLASS ) || !r.orm )
			continue;
		image_t *img = detail[m];
		const float *p = parm + m * 4;
		if ( !img || img == tr.whiteImage || p[0] <= 0.0f )
			continue;
		uint32_t k;
		auto it = slots.find( img );
		if ( it != slots.end() )
			k = it->second;
		else {
			while ( next < RT_IMG_BASE_CHAR && rt.images[next] )
				next++;
			if ( next >= RT_IMG_BASE_CHAR )
				continue;	// (the table is full: this one keeps its bake alone)
			k = next++;
			rt.images[k] = img;
			slots[img] = k;
			numImages++;
		}
		r.flags |= RT_GEOM_DETAIL;
		r.pad[0] = k | ( (uint32_t)RT_Half( p[0] ) << 16 );
		r.pad[1] = (uint32_t)RT_Half( p[1] ) | ( (uint32_t)RT_Half( p[2] ) << 16 );
		r.material = m | ( (uint32_t)RT_Half( p[3] ) << 16 );
		numGeoms++;
	}
	if ( !numGeoms )
		return;
	RT_UploadGeoms();
	ri.Printf( PRINT_ALL, "r_rt: scene %u geometries with detail layers (%u more textures)\n", numGeoms, numImages );
}

void vk_rt_scene_load( const xscnMeshRt *s )
{
	if ( !rt.ready )
		return;
	vk_rt_scene_free();
	for ( uint32_t i = RT_IMG_BASE_SCENE; i < RT_IMG_BASE_CHAR; i++ )
		rt.images[i] = NULL;
	if ( !s->vertexBuf || !s->indexBuf || !s->numMeshes ) {
		ri.Printf( PRINT_WARNING, "r_rt: the render scene's geometry is not resident (streamed?): not ray traced\n" );
		return;
	}
	const double t0 = R_SunProfNow();
	rt.sceneVtxAddr = RT_BufferAddress( s->vertexBuf );
	rt.sceneIdxAddr = RT_BufferAddress( s->indexBuf );
	const rtScnMesh_t *meshes = (const rtScnMesh_t *)s->meshes;
	const rtScnLod_t *lods = (const rtScnLod_t *)s->lods;
	const rtScnPart_t *parts = (const rtScnPart_t *)s->parts;
	const rtScnInstance_t *inst = (const rtScnInstance_t *)s->inst;

	// rt.blas[1]: each mesh's opaque, cutout and emissive parts, then (numMeshes + m) its glass (r_rtGlass: its blends,
	// for shadow rays alone), then (2 numMeshes + m) its thick glass (r_rtRefract: closed blend bodies rays refract through)
	const qboolean glassOn = r_rtGlass->integer ? qtrue : qfalse;
	const qboolean refractOn = r_rtRefract->integer ? qtrue : qfalse;
	rt.blas[1].assign( s->numMeshes * 3, rtBlas_t() );
	Com_Memset( rt.blas[1].data(), 0, sizeof( rtBlas_t ) * s->numMeshes * 3 );
	uint32_t numGlass = 0, numThick = 0;
	std::vector<rtBuildJob_t> jobs;
	uint64_t tris = 0;
	std::unordered_map<const image_t *, uint32_t> slots;	// the albedo and ORM images (binding 3 from RT_IMG_BASE_SCENE)
	uint32_t numGlow = 0;	// (the emissive geometries: their count and mean brightest channel, printed)
	std::vector<uint32_t> geomTris;	// each of rt.geoms[1]'s triangle count
	double glowSum = 0.0;
	auto slotOf = [&]( image_t *img ) -> uint32_t {
		if ( !img )
			return 0u;
		auto it = slots.find( img );
		if ( it != slots.end() )
			return it->second;
		if ( slots.size() >= RT_IMG_BASE_CHAR - RT_IMG_BASE_SCENE )
			return 0u;
		const uint32_t k = RT_IMG_BASE_SCENE + (uint32_t)slots.size();
		slots[img] = k;
		rt.images[k] = img;
		return k;
	};
	for ( uint32_t m = 0; m < s->numMeshes; m++ ) {
		if ( !meshes[m].numLods )
			continue;
		const uint32_t lod = meshes[m].firstLod + (uint32_t)MIN( MAX( r_rtSceneLod->integer, 0 ), (int)meshes[m].numLods - 1 );
		rtBuildJob_t j;
		j.owner = 1;
		j.slot = m;
		const uint32_t first = (uint32_t)rt.geoms[1].size();
		for ( uint32_t p = lods[lod].firstPart; p < lods[lod].firstPart + lods[lod].numParts; p++ ) {
			const rtScnPart_t &pt = parts[p];
			const uint32_t kind = s->partKind[p];	// SCENE_KIND_*: 0 opaque, 1 cutout, 3 emissive kept
			if ( pt.numIndices < 3 || !( kind == 0 || kind == 1 || kind == 3 ) )
				continue;
			uint32_t maxV = 0;
			for ( uint32_t k = 0; k < pt.numIndices; k++ )
				maxV = MAX( maxV, s->indices[pt.firstIndex + k] );
			rtBuildGeom_t g;
			g.vtx = rt.sceneVtxAddr + (VkDeviceAddress)( (int64_t)pt.vertexOffset * 28 );
			g.idx = rt.sceneIdxAddr + (VkDeviceAddress)pt.firstIndex * 4;
			g.maxVertex = maxV;
			g.numTris = pt.numIndices / 3;
			uint32_t flags = kind == 1 ? RT_GEOM_TWOSIDED : 0u, slot = 0;
			image_t *albedo = ( s->matAlbedo && pt.material < s->numMats ) ? s->matAlbedo[pt.material] : NULL;
			if ( albedo ) {	// the G-buffer's albedo; a cutout's alpha test (at 0.5, as scene.frag)
				slot = slotOf( albedo );
				if ( slot )
					flags |= RT_GEOM_IMAGE | ( kind == 1 ? RT_GEOM_ALPHA | ( RT_ATEST_GE_80 << RT_GEOM_ATEST_SHIFT ) : 0u );
			}
			g.opaque = ( flags & RT_GEOM_ALPHA ) ? qfalse : qtrue;
			j.geoms.push_back( g );
			tris += g.numTris;
			rtGeom_t r;
			Com_Memset( &r, 0, sizeof( r ) );
			r.vtx[0] = (uint32_t)g.vtx; r.vtx[1] = (uint32_t)( g.vtx >> 32 );
			r.idx[0] = (uint32_t)g.idx; r.idx[1] = (uint32_t)( g.idx >> 32 );
			r.material = pt.material;
			r.image = slot;
			r.flags = flags | ( RT_SRC_SCENE << RT_GEOM_SRC_SHIFT );
			if ( pt.material < s->numMats ) {	// the material as the rays shade it (rt_material.glsl)
				r.orm = s->matOrm ? slotOf( s->matOrm[pt.material] ) : 0u;
				const float *e = s->matEmissive ? s->matEmissive + pt.material * 4 : NULL;
				if ( e && ( e[0] > 0.0f || e[1] > 0.0f || e[2] > 0.0f ) ) {
					numGlow++;
					glowSum += MAX( e[0], MAX( e[1], e[2] ) );
					r.emis[0] = (uint32_t)RT_Half( e[0] ) | ( (uint32_t)RT_Half( e[1] ) << 16 );
					r.emis[1] = (uint32_t)RT_Half( e[2] );
				}
			}
			rt.geoms[1].push_back( r );
			geomTris.resize( rt.geoms[1].size(), 0 );
			geomTris[rt.geoms[1].size() - 1] = g.numTris;
		}
		if ( !j.geoms.empty() ) {
			rt.blas[1][m].firstGeom = first;
			rt.blas[1][m].numGeoms = (uint32_t)j.geoms.size();
			jobs.push_back( j );
		}
		// r_rtGlass: the mesh's blends (glass; not water, decals) as a geometry of their own, non-opaque: shadow rays
		// multiply their texture's colour in by its alpha (rt_trace.glsl rtTransmit); no other ray sees them
		rtBuildJob_t jg;
		jg.owner = 1;
		jg.slot = s->numMeshes + m;
		const uint32_t firstGlass = (uint32_t)rt.geoms[1].size();
		// (r_rtRefract: a part that is thick glass goes to its own BLAS below, not here)
		std::vector<uint8_t> thick( lods[lod].numParts, 0 );
		for ( uint32_t p = lods[lod].firstPart; refractOn && p < lods[lod].firstPart + lods[lod].numParts; p++ )
			if ( parts[p].numIndices >= 3 && s->partKind[p] == 2u )
				thick[p - lods[lod].firstPart] = RT_ThickGlass( (const byte *)s->vertices, s->indices, parts[p] ) ? 1 : 0;
		for ( uint32_t p = lods[lod].firstPart; glassOn && p < lods[lod].firstPart + lods[lod].numParts; p++ ) {
			const rtScnPart_t &pt = parts[p];
			if ( pt.numIndices < 3 || s->partKind[p] != 2u || thick[p - lods[lod].firstPart] )	// (SCENE_KIND_BLEND: plain blends; holograms and screens come as none)
				continue;
			image_t *albedo = ( s->matAlbedo && pt.material < s->numMats ) ? s->matAlbedo[pt.material] : NULL;
			const uint32_t slot = albedo ? slotOf( albedo ) : 0u;
			if ( !slot )
				continue;
			uint32_t maxV = 0;
			for ( uint32_t k = 0; k < pt.numIndices; k++ )
				maxV = MAX( maxV, s->indices[pt.firstIndex + k] );
			rtBuildGeom_t g;
			g.vtx = rt.sceneVtxAddr + (VkDeviceAddress)( (int64_t)pt.vertexOffset * 28 );
			g.idx = rt.sceneIdxAddr + (VkDeviceAddress)pt.firstIndex * 4;
			g.maxVertex = maxV;
			g.numTris = pt.numIndices / 3;
			g.opaque = qfalse;
			jg.geoms.push_back( g );
			rtGeom_t r;
			Com_Memset( &r, 0, sizeof( r ) );
			r.vtx[0] = (uint32_t)g.vtx; r.vtx[1] = (uint32_t)( g.vtx >> 32 );
			r.idx[0] = (uint32_t)g.idx; r.idx[1] = (uint32_t)( g.idx >> 32 );
			r.material = pt.material;
			r.image = slot;
			r.flags = RT_GEOM_IMAGE | RT_GEOM_GLASS | RT_GEOM_TWOSIDED | ( RT_SRC_SCENE << RT_GEOM_SRC_SHIFT );
			const float *tn = s->matTint && pt.material < s->numMats ? s->matTint + pt.material * 4 : NULL;	// (pad: its tint)
			r.pad[0] = tn ? (uint32_t)RT_Half( tn[0] ) | ( (uint32_t)RT_Half( tn[1] ) << 16 ) : 0x3c003c00u;
			r.pad[1] = tn ? (uint32_t)RT_Half( tn[2] ) | ( (uint32_t)RT_Half( tn[3] ) << 16 ) : 0x3c003c00u;
			rt.geoms[1].push_back( r );
			geomTris.resize( rt.geoms[1].size(), 0 );
			geomTris[rt.geoms[1].size() - 1] = g.numTris;
		}
		if ( !jg.geoms.empty() ) {
			rt.blas[1][s->numMeshes + m].firstGeom = firstGlass;
			rt.blas[1][s->numMeshes + m].numGeoms = (uint32_t)jg.geoms.size();
			jobs.push_back( jg );
			numGlass++;
		}
		// r_rtRefract: the mesh's thick glass, opaque to its own query (rt_trace.glsl rtGlassHit), its colour as the glass's
		rtBuildJob_t jt;
		jt.owner = 1;
		jt.slot = 2 * s->numMeshes + m;
		const uint32_t firstThick = (uint32_t)rt.geoms[1].size();
		for ( uint32_t p = lods[lod].firstPart; p < lods[lod].firstPart + lods[lod].numParts; p++ ) {
			if ( !thick[p - lods[lod].firstPart] )
				continue;
			const rtScnPart_t &pt = parts[p];
			image_t *albedo = ( s->matAlbedo && pt.material < s->numMats ) ? s->matAlbedo[pt.material] : NULL;
			const uint32_t slot = albedo ? slotOf( albedo ) : 0u;
			uint32_t maxV = 0;
			for ( uint32_t k = 0; k < pt.numIndices; k++ )
				maxV = MAX( maxV, s->indices[pt.firstIndex + k] );
			rtBuildGeom_t g;
			g.vtx = rt.sceneVtxAddr + (VkDeviceAddress)( (int64_t)pt.vertexOffset * 28 );
			g.idx = rt.sceneIdxAddr + (VkDeviceAddress)pt.firstIndex * 4;
			g.maxVertex = maxV;
			g.numTris = pt.numIndices / 3;
			g.opaque = qtrue;
			jt.geoms.push_back( g );
			rtGeom_t r;
			Com_Memset( &r, 0, sizeof( r ) );
			r.vtx[0] = (uint32_t)g.vtx; r.vtx[1] = (uint32_t)( g.vtx >> 32 );
			r.idx[0] = (uint32_t)g.idx; r.idx[1] = (uint32_t)( g.idx >> 32 );
			r.material = pt.material;
			r.image = slot;
			r.flags = ( slot ? RT_GEOM_IMAGE : 0u ) | RT_GEOM_GLASS | RT_GEOM_THICK | RT_GEOM_TWOSIDED | ( RT_SRC_SCENE << RT_GEOM_SRC_SHIFT );
			const float *tn = s->matTint && pt.material < s->numMats ? s->matTint + pt.material * 4 : NULL;
			r.pad[0] = tn ? (uint32_t)RT_Half( tn[0] ) | ( (uint32_t)RT_Half( tn[1] ) << 16 ) : 0x3c003c00u;
			r.pad[1] = tn ? (uint32_t)RT_Half( tn[2] ) | ( (uint32_t)RT_Half( tn[3] ) << 16 ) : 0x3c003c00u;
			rt.geoms[1].push_back( r );
			geomTris.resize( rt.geoms[1].size(), 0 );
			geomTris[rt.geoms[1].size() - 1] = g.numTris;
		}
		if ( !jt.geoms.empty() ) {
			rt.blas[1][2 * s->numMeshes + m].firstGeom = firstThick;
			rt.blas[1][2 * s->numMeshes + m].numGeoms = (uint32_t)jt.geoms.size();
			jobs.push_back( jt );
			numThick++;
		}
	}
	// r_rtNormalMaps (map load): each scene geometry's normal map in its record's orm, high 16 bits (rt_bsdf.glsl
	// RT_HIT_NORMALMAP: the primary hit's shading normal, as scene.frag's), given slots after every albedo and ORM so a
	// full table drops normal maps, not colours
	uint32_t numNormal = 0;
	if ( r_rtNormalMaps && r_rtNormalMaps->integer && s->matNormal ) {
		for ( rtGeom_t &r : rt.geoms[1] ) {
			if ( r.material >= s->numMats || ( ( r.flags >> RT_GEOM_SRC_SHIFT ) & 15u ) != RT_SRC_SCENE || ( r.flags & RT_GEOM_GLASS ) )
				continue;
			const uint32_t k = slotOf( s->matNormal[r.material] );
			if ( k && k < 0x10000u ) {
				r.orm = ( r.orm & 0xffffu ) | ( k << 16 );
				numNormal++;
			}
		}
	}
	RT_BuildBlases( jobs );
	RT_UploadGeoms();

	// the placements (far proxies left out: their full meshes are placed too; drifting ones, maps/<map>.xdrf, are placed
	// each frame where they are, vk_rt_capture_view)
	const uint32_t geomBase = (uint32_t)rt.geoms[0].size();
	rt.sceneGeomBase = geomBase;
	rt.sceneMeshes = s->numMeshes;
	for ( uint32_t i = 0; i < s->numInst; i++ ) {
		const rtScnInstance_t &in = inst[i];
		if ( in.mesh >= s->numMeshes || !rt.blas[1][in.mesh].as || in.nearDist > 0.0f || R_SceneDrifting( i ) )
			continue;
		VkAccelerationStructureInstanceKHR vi;
		Com_Memset( &vi, 0, sizeof( vi ) );
		memcpy( vi.transform.matrix, in.m, sizeof( vi.transform.matrix ) );
		vi.instanceCustomIndex = ( geomBase + rt.blas[1][in.mesh].firstGeom ) & 0xffffff;
		vi.mask = RT_MASK_SCENE;
		vi.flags = VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR;
		vi.accelerationStructureReference = rt.blas[1][in.mesh].addr;
		rt.sceneInst.push_back( vi );
	}
	auto jobsTris = [&]( uint32_t m, uint32_t k ) -> uint32_t { return geomTris[rt.blas[1][m].firstGeom + k]; };
	// the emissive triangles (rt_emissive.glsl): each placement of an emissive geometry's triangles, in the order of the
	// placements, their meshes' geometries and primitives
	{
		std::vector<uint32_t> meshTris( s->numMeshes, 0 );	// a mesh's emissive triangles
		rt.emisGeomOff.assign( rt.geoms[0].size() + rt.geoms[1].size(), ~0u );
		for ( uint32_t m = 0; m < s->numMeshes; m++ ) {
			const rtBlas_t &b = rt.blas[1][m];
			if ( !b.as )
				continue;
			for ( uint32_t k = 0; k < b.numGeoms; k++ ) {
				const rtGeom_t &g = rt.geoms[1][b.firstGeom + k];
				if ( !g.emis[0] && !g.emis[1] )
					continue;
				rt.emisGeomOff[geomBase + b.firstGeom + k] = meshTris[m];
				meshTris[m] += jobsTris( m, k );
			}
		}
		rt.emisInstFirst.assign( rt.sceneInst.size(), ~0u );
		uint32_t ti = 0;
		for ( uint32_t i = 0; i < s->numInst; i++ ) {
			const rtScnInstance_t &in = inst[i];
			if ( in.mesh >= s->numMeshes || !rt.blas[1][in.mesh].as || in.nearDist > 0.0f || R_SceneDrifting( i ) )
				continue;
			const uint32_t tlasIndex = ti++;
			if ( !meshTris[in.mesh] || rt.emisList.size() / 4 + meshTris[in.mesh] > RT_MAX_EMIS_TRIS )
				continue;
			const uint32_t xf = (uint32_t)( rt.emisXform.size() / 12 );
			rt.emisXform.insert( rt.emisXform.end(), in.m, in.m + 12 );
			rt.emisInstFirst[tlasIndex] = (uint32_t)( rt.emisList.size() / 4 );
			const rtBlas_t &b = rt.blas[1][in.mesh];
			for ( uint32_t k = 0; k < b.numGeoms; k++ ) {
				const uint32_t gg = geomBase + b.firstGeom + k;
				if ( rt.emisGeomOff[gg] == ~0u )
					continue;
				const uint32_t n = jobsTris( in.mesh, k );
				for ( uint32_t t = 0; t < n; t++ ) {
					rt.emisList.push_back( gg );
					rt.emisList.push_back( t );
					rt.emisList.push_back( xf );
					rt.emisList.push_back( tlasIndex );
				}
			}
		}
		rt.numEmisTris = (uint32_t)( rt.emisList.size() / 4 );
		rt.emisDirty = rt.numEmisTris ? qtrue : qfalse;
		ri.Printf( PRINT_ALL, "r_rt: scene %u emissive triangles sampled as lights\n", rt.numEmisTris );
	}
	// r_rtGlass: the glass placements after every other scene placement (a scene placement's TLAS index is its order
	// among them: the emissive lights' lookup, rt_emissive.glsl, stays as it was)
	rt.numGlassInst = 0;
	for ( uint32_t i = 0; numGlass && i < s->numInst; i++ ) {
		const rtScnInstance_t &in = inst[i];
		if ( in.mesh >= s->numMeshes || !rt.blas[1][s->numMeshes + in.mesh].as || in.nearDist > 0.0f || R_SceneDrifting( i ) )
			continue;
		const rtBlas_t &b = rt.blas[1][s->numMeshes + in.mesh];
		VkAccelerationStructureInstanceKHR vi;
		Com_Memset( &vi, 0, sizeof( vi ) );
		memcpy( vi.transform.matrix, in.m, sizeof( vi.transform.matrix ) );
		vi.instanceCustomIndex = ( geomBase + b.firstGeom ) & 0xffffff;
		vi.mask = RT_MASK_GLASS;
		vi.flags = VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR;
		vi.accelerationStructureReference = b.addr;
		rt.sceneInst.push_back( vi );
		rt.numGlassInst++;
	}
	if ( rt.numGlassInst )
		ri.Printf( PRINT_ALL, "r_rt: scene %u glass placements (%u meshes) for shadow rays\n", rt.numGlassInst, numGlass );
	// r_rtRefract: the thick glass placements last (with r_rtGlass shadow rays take their colour too: in its mask as well)
	rt.numThickInst = 0;
	for ( uint32_t i = 0; numThick && i < s->numInst; i++ ) {
		const rtScnInstance_t &in = inst[i];
		if ( in.mesh >= s->numMeshes || !rt.blas[1][2 * s->numMeshes + in.mesh].as || in.nearDist > 0.0f || R_SceneDrifting( i ) )
			continue;
		const rtBlas_t &b = rt.blas[1][2 * s->numMeshes + in.mesh];
		VkAccelerationStructureInstanceKHR vi;
		Com_Memset( &vi, 0, sizeof( vi ) );
		memcpy( vi.transform.matrix, in.m, sizeof( vi.transform.matrix ) );
		vi.instanceCustomIndex = ( geomBase + b.firstGeom ) & 0xffffff;
		vi.mask = RT_MASK_REFRACT | ( glassOn ? RT_MASK_GLASS : 0u );
		vi.flags = VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR;
		vi.accelerationStructureReference = b.addr;
		rt.sceneInst.push_back( vi );
		rt.numThickInst++;
		if ( glassOn )
			rt.numGlassInst++;
	}
	if ( rt.numThickInst )
		ri.Printf( PRINT_ALL, "r_rt: scene %u thick glass placements (%u meshes) refract\n", rt.numThickInst, numThick );
	rt.staticUploaded = qfalse;
	ri.Printf( PRINT_ALL, "r_rt: scene %u emissive geometries (mean light %.3g), %u with normal maps\n", numGlow, numGlow ? glowSum / numGlow : 0.0, numNormal );
	ri.Printf( PRINT_ALL, "r_rt: scene %d meshes in BLASes (LOD %d), %llu triangles, %d placements, %d textures, %.0f ms\n", (int)jobs.size(),
		r_rtSceneLod->integer, (unsigned long long)tris, (int)rt.sceneInst.size(), (int)slots.size(), R_SunProfNow() - t0 );
}

/* ------------------------------------------------------------------ the TLAS */

static void RT_FreeTlas( void )
{
	if ( rt.tlas )
		rt.destroyAS( vk.device, rt.tlas, NULL );
	rt.tlas = VK_NULL_HANDLE;
	RT_DestroyBuffer( &rt.tlasBuf );
	RT_DestroyBuffer( &rt.tlasScratch );
	RT_DestroyBuffer( &rt.instBuf );
	for ( int f = 0; f < NUM_COMMAND_BUFFERS; f++ )
		RT_DestroyBuffer( &rt.instHost[f] );
	rt.instCap = 0;
	for ( int f = 0; f < NUM_COMMAND_BUFFERS; f++ )
		rt.setVersion[f] = 0;
}

// the TLAS's storage for `cap` instances (device idle: load time or the first frame after one)
static qboolean RT_EnsureTlas( uint32_t cap )
{
	if ( rt.tlas && rt.instCap >= cap )
		return qtrue;
	qvkDeviceWaitIdle( vk.device );
	RT_FreeTlas();
	if ( !RT_CreateBuffer( &rt.instBuf, (VkDeviceSize)cap * sizeof( VkAccelerationStructureInstanceKHR ),
			VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR | VK_BUFFER_USAGE_TRANSFER_DST_BIT, qfalse, "rt instances" ) )
		return qfalse;
	for ( int f = 0; f < NUM_COMMAND_BUFFERS; f++ )
		if ( !RT_CreateBuffer( &rt.instHost[f], (VkDeviceSize)RT_MAX_DYNAMIC * sizeof( VkAccelerationStructureInstanceKHR ),
				VK_BUFFER_USAGE_TRANSFER_SRC_BIT, qtrue, "rt dynamic instances" ) )
			return qfalse;
	VkAccelerationStructureGeometryKHR g;
	Com_Memset( &g, 0, sizeof( g ) );
	g.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
	g.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
	g.geometry.instances.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR;
	g.geometry.instances.data.deviceAddress = rt.instBuf.addr;
	VkAccelerationStructureBuildGeometryInfoKHR info;
	Com_Memset( &info, 0, sizeof( info ) );
	info.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
	info.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;
	info.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
	info.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
	info.geometryCount = 1;
	info.pGeometries = &g;
	VkAccelerationStructureBuildSizesInfoKHR sz;
	Com_Memset( &sz, 0, sizeof( sz ) );
	sz.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR;
	rt.buildSizes( vk.device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &info, &cap, &sz );
	const VkDeviceSize scratchAlign = MAX( (VkDeviceSize)rt.asProps.minAccelerationStructureScratchOffsetAlignment, (VkDeviceSize)256 );
	if ( !RT_CreateBuffer( &rt.tlasBuf, sz.accelerationStructureSize, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR, qfalse, "rt tlas" )
		|| !RT_CreateBuffer( &rt.tlasScratch, sz.buildScratchSize + scratchAlign, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, qfalse, "rt tlas scratch" ) )
		return qfalse;
	VkAccelerationStructureCreateInfoKHR ci;
	Com_Memset( &ci, 0, sizeof( ci ) );
	ci.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR;
	ci.buffer = rt.tlasBuf.buf;
	ci.size = sz.accelerationStructureSize;
	ci.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;
	if ( rt.createAS( vk.device, &ci, NULL, &rt.tlas ) != VK_SUCCESS ) {
		rt.tlas = VK_NULL_HANDLE;
		return qfalse;
	}
	rt.instCap = cap;
	rt.staticUploaded = qfalse;
	return qtrue;
}

static void RT_AddDynamic( const rtBlas_t &b, const float *m12, uint32_t mask, uint32_t geomBase )
{
	if ( !b.as || rt.numDynamic >= RT_MAX_DYNAMIC )
		return;
	VkAccelerationStructureInstanceKHR &vi = rt.dyn[rt.numDynamic++];
	Com_Memset( &vi, 0, sizeof( vi ) );
	memcpy( vi.transform.matrix, m12, sizeof( vi.transform.matrix ) );
	vi.instanceCustomIndex = ( geomBase + b.firstGeom ) & 0xffffff;
	vi.mask = mask;
	vi.flags = VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR;
	vi.accelerationStructureReference = b.addr;
}

/* ------------------------------------------------------------------ characters (Ghoul2) */

// A character's surfaces are skinned each frame by a compute pass (rt_skin.comp: the vertex shaders' skinning, from the
// model's VBO and the bone palette the view uploaded) into its own vertex buffer, in model space and at the model's LOD
// vertex numbering, so its IBO's indices apply unchanged. One BLAS per bone cache (one geometry per drawn surface),
// built when its surface list changes and updated (refit) otherwise; its TLAS instance carries the entity's placement.

typedef struct {
	VkDeviceAddress	src, ibo;		// the surface's VBO (hair chains: their own) and its model's IBO
	uint32_t		first, count;	// the surface's vertex range (LOD numbering)
	uint32_t		lodVerts;		// the LOD's vertex count (the skinned buffer's size)
	uint32_t		indexOffset, numIndexes;
	uint32_t		flags, image;	// RT_GEOM_* and an alpha test's texture slot
	uint32_t		ofs[6];			// the model VBO's attributes (vbo->offsets 0, 5, 2, 10, 11, 8; hair chains' buffers share them)
} rtCharSurf_t;

typedef struct {
	const CBoneCache	*bc;
	uint32_t			palette;	// offset in the frame's geometry buffer
	float				m[12];		// the entity's placement
	std::vector<rtCharSurf_t> surfs;
} rtCharDraw_t;

typedef struct {
	rtBuffer_t			vtx;		// skinned vertices (28 bytes), the LOD's numbering
	uint32_t			vtxCap;
	rtBuffer_t			asBuf;
	VkAccelerationStructureKHR as;
	VkDeviceAddress		addr;
	VkDeviceSize		asSize, updateScratch;
	std::vector<uint64_t> sig;		// the surfaces it was built from (a different list: rebuilt, not updated)
	uint64_t			lastFrame;
} rtChar_t;

static std::unordered_map<const CBoneCache *, rtChar_t *> rtChars;
static std::vector<std::pair<uint64_t, rtChar_t *>> rtCharGarbage;	// destroyed once the frame given is done
static std::vector<rtCharDraw_t> rtCharDraws;		// this frame's (the main view's)
static rtBuffer_t rtCharScratch[NUM_COMMAND_BUFFERS];

static VkDeviceAddress RT_CachedAddress( VkBuffer buf )
{
	auto it = rtBufferAddr.find( buf );
	if ( it != rtBufferAddr.end() )
		return it->second;
	const VkDeviceAddress a = RT_BufferAddress( buf );
	rtBufferAddr[buf] = a;
	return a;
}

static void RT_DestroyChar( rtChar_t *c )
{
	if ( c->as )
		rt.destroyAS( vk.device, c->as, NULL );
	RT_DestroyBuffer( &c->asBuf );
	RT_DestroyBuffer( &c->vtx );
	delete c;
}

static void RT_RetireChar( rtChar_t *c )
{
	rtCharGarbage.push_back( std::make_pair( rt.frame + NUM_COMMAND_BUFFERS + 1, c ) );
}

void vk_rt_forget_bone_cache( const CBoneCache *bc )
{
	auto it = rtChars.find( bc );
	if ( it == rtChars.end() )
		return;
	RT_RetireChar( it->second );
	rtChars.erase( it );
}

static void RT_FreeChars( void )	// (device idle)
{
	for ( auto &it : rtChars )
		RT_DestroyChar( it.second );
	rtChars.clear();
	for ( auto &g : rtCharGarbage )
		RT_DestroyChar( g.second );
	rtCharGarbage.clear();
	rtCharDraws.clear();
	rtBufferAddr.clear();
	rtLodOf.clear();
	for ( int f = 0; f < NUM_COMMAND_BUFFERS; f++ )
		RT_DestroyBuffer( &rtCharScratch[f] );
}

// a character texture's slot (RT_IMG_BASE_CHAR on; 0 when the range is full: traced opaque)
static uint32_t RT_CharImageSlot( image_t *image )
{
	auto it = rt.charImageSlot.find( image );
	if ( it != rt.charImageSlot.end() )
		return it->second;
	if ( RT_IMG_BASE_CHAR + rt.numCharImages >= RT_IMG_END_CHAR )
		return 0;
	const uint32_t slot = RT_IMG_BASE_CHAR + rt.numCharImages++;
	rt.charImageSlot[image] = slot;
	rt.images[slot] = image;
	return slot;
}

// a Ghoul2 LOD's VBO -> its model and LOD (r_rtCharLodBias: the coarser LOD's mesh for the same surface)

static const rtLodOf_t *RT_LodOf( const VBO_t *vbo )
{
	auto it = rtLodOf.find( vbo );
	if ( it == rtLodOf.end() ) {	// (models load in the background: scanned again for each VBO not known yet)
		for ( int i = 0; i < tr.numModels; i++ ) {
			const model_t *m = tr.models[i];
			if ( !m || m->type != MOD_MDXM || !m->data.glm || !m->data.glm->vboModels )
				continue;
			for ( int l = 0; l < m->numLods; l++ )
				if ( m->data.glm->vboModels[l].vbo ) {
					rtLodOf_t e = { m->data.glm, l, m->numLods };
					rtLodOf[m->data.glm->vboModels[l].vbo] = e;
				}
		}
		it = rtLodOf.find( vbo );
		if ( it == rtLodOf.end() )
			return NULL;
	}
	return &it->second;
}

// the view's Ghoul2 surfaces (as vk_dlss_motion.cpp's drawObjects picks them): grouped by bone cache
static void RT_CaptureCharacters( const drawSurf_t *surfs, int numSurfs )
{
	rtCharDraws.clear();
	if ( !rt.skinPipe || !r_rtCharacters->integer )
		return;
	const int stride = get_mdxm_stride();
	std::unordered_map<const CBoneCache *, size_t> index;
	for ( int i = 0; i < numSurfs; i++ ) {
		if ( *surfs[i].surface != SF_MDX )
			continue;
		int entityNum, cubemap;
		shader_t *shader;
		R_DecomposeSort( surfs[i].sort, &entityNum, &shader, &cubemap );
		if ( entityNum == REFENTITYNUM_WORLD )
			continue;
		const trRefEntity_t &ent = backEnd.refdef.entities[entityNum];
		if ( ent.e.reType != RT_MODEL || ( ent.e.renderfx & ( RF_DEPTHHACK | RF_FIRST_PERSON ) ) )
			continue;
		// surfaces that write depth: the opaque and alpha-tested ones (blends and fringes cast nothing)
		const shaderStage_t *stage = shader->stages[0];
		if ( !stage || !( stage->stateBits & GLS_DEPTHMASK_TRUE ) )
			continue;
		CRenderableSurface *surf = (CRenderableSurface *)surfs[i].surface;
		const mdxmVBOMesh_t *mesh = surf->vboMesh;
		if ( !mesh || !mesh->vbo || !mesh->ibo || !surf->boneCache || surf->alternateTex || mesh->numIndexes < 3 )
			continue;
		const mdxmSurface_t *data = (const mdxmSurface_t *)surf->surfaceData;
		if ( RB_ClothVkIsSimSurface( surf->boneCache, data ) )	// simulated cloth: its own vertices (not traced yet)
			continue;
		if ( r_rtCharLodBias->integer > 0 ) {	// the same surface at a coarser LOD (bone refs are baked per vertex: same palette)
			const rtLodOf_t *lo = RT_LodOf( mesh->vbo );
			if ( lo ) {
				const int lod = MIN( lo->lod + r_rtCharLodBias->integer, lo->numLods - 1 );
				const mdxmVBOModel_t &vm = lo->glm->vboModels[lod];
				if ( lod != lo->lod && vm.vboMeshes && vm.vbo && data->thisSurfaceIndex < vm.numVBOMeshes ) {
					const mdxmVBOMesh_t *coarse = &vm.vboMeshes[data->thisSurfaceIndex];
					if ( coarse->numIndexes < 3 || !coarse->vbo || !coarse->ibo )
						continue;	// (the surface is gone at that LOD)
					mesh = coarse;
				}
			}
		}
		const uint32_t palette = R_G2BonePaletteOffset( surf->boneCache );
		if ( palette == ~0U )
			continue;
		const VBO_t *vbo = mesh->vbo;
		if ( const VBO_t *hair = RB_HairVkSurfaceVBO( surf->boneCache, mesh, data->thisSurfaceIndex ) )
			vbo = hair;
		size_t d;
		auto it = index.find( surf->boneCache );
		if ( it == index.end() ) {
			d = rtCharDraws.size();
			index[surf->boneCache] = d;
			rtCharDraw_t cd;
			cd.bc = surf->boneCache;
			cd.palette = palette;
			const refEntity_t &e = ent.e;
			const float m[12] = { e.axis[0][0], e.axis[1][0], e.axis[2][0], e.origin[0],
								  e.axis[0][1], e.axis[1][1], e.axis[2][1], e.origin[1],
								  e.axis[0][2], e.axis[1][2], e.axis[2][2], e.origin[2] };
			memcpy( cd.m, m, sizeof( m ) );
			rtCharDraws.push_back( cd );
		} else
			d = it->second;
		rtCharSurf_t cs;
		cs.src = RT_CachedAddress( vbo->buffer );
		cs.ibo = RT_CachedAddress( mesh->ibo->buffer );
		cs.first = (uint32_t)mesh->minIndex;
		cs.count = (uint32_t)( mesh->maxIndex - mesh->minIndex + 1 );
		cs.lodVerts = (uint32_t)( mesh->vbo->size / stride );
		cs.indexOffset = (uint32_t)mesh->indexOffset;
		cs.numIndexes = (uint32_t)mesh->numIndexes;
		cs.ofs[0] = mesh->vbo->offsets[0];
		cs.ofs[1] = mesh->vbo->offsets[5];
		cs.ofs[2] = mesh->vbo->offsets[2];
		cs.ofs[3] = mesh->vbo->offsets[10];
		cs.ofs[4] = mesh->vbo->offsets[11];
		cs.ofs[5] = mesh->vbo->offsets[8];
		cs.flags = RT_SRC_CHAR << RT_GEOM_SRC_SHIFT;
		cs.image = 0;
		const uint32_t test = RT_AlphaTest( stage->stateBits );
		if ( stage->bundle[0].image[0] ) {	// the G-buffer's albedo; an alpha test's
			cs.image = RT_CharImageSlot( stage->bundle[0].image[0] );
			if ( cs.image )
				cs.flags |= RT_GEOM_IMAGE | ( test ? RT_GEOM_ALPHA | ( test << RT_GEOM_ATEST_SHIFT ) : 0u );
		}
		if ( shader->cullType == CT_TWO_SIDED )
			cs.flags |= RT_GEOM_TWOSIDED;
		if ( cs.first + cs.count > cs.lodVerts )
			continue;
		rtCharDraws[d].surfs.push_back( cs );
	}
}

// the frame's characters: skinned, their BLASes built or updated, their instances and geometry records added
static void RT_DrawCharacters( VkCommandBuffer cmd )
{
	// retire what nothing in flight uses any more; characters unseen for a while
	for ( size_t i = 0; i < rtCharGarbage.size(); ) {
		if ( rtCharGarbage[i].first <= rt.frame ) {
			RT_DestroyChar( rtCharGarbage[i].second );
			rtCharGarbage[i] = rtCharGarbage.back();
			rtCharGarbage.pop_back();
		} else
			i++;
	}
	for ( auto it = rtChars.begin(); it != rtChars.end(); ) {
		if ( it->second->lastFrame + 120 < rt.frame ) {
			RT_RetireChar( it->second );
			it = rtChars.erase( it );
		} else
			++it;
	}
	if ( rtCharDraws.empty() )
		return;

	const int f = vk.cmd_index;
	if ( rt.skinSetBuffer[f] != vk.cmd->vertex_buffer ) {	// (the geometry buffer is remade when it grows)
		VkDescriptorBufferInfo bi = { vk.cmd->vertex_buffer, 0, RT_BONES_BYTES };
		VkWriteDescriptorSet w;
		Com_Memset( &w, 0, sizeof( w ) );
		w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		w.dstSet = rt.skinSet[f];
		w.descriptorCount = 1;
		w.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
		w.pBufferInfo = &bi;
		qvkUpdateDescriptorSets( vk.device, 1, &w, 0, NULL );
		rt.skinSetBuffer[f] = vk.cmd->vertex_buffer;
	}

	// earlier frames' builds and ray queries done with the skinned buffers
	VkMemoryBarrier mb;
	Com_Memset( &mb, 0, sizeof( mb ) );
	mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
	mb.srcAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
	mb.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
	qvkCmdPipelineBarrier( cmd, VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
		VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0, NULL, 0, NULL );

	const qboolean timed = vk_gputime_section_begin( "rt skin" );
	qvkCmdBindPipeline( cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rt.skinPipe );
	const int stride = get_mdxm_stride();
	std::vector<rtChar_t *> chars( rtCharDraws.size(), (rtChar_t *)NULL );
	for ( size_t d = 0; d < rtCharDraws.size(); d++ ) {
		const rtCharDraw_t &cd = rtCharDraws[d];
		rtChar_t *&c = rtChars[cd.bc];
		if ( !c ) {
			c = new rtChar_t();
			c->vtxCap = 0;
			c->as = VK_NULL_HANDLE;
			c->addr = 0;
			c->asSize = c->updateScratch = 0;
		}
		uint32_t need = 0;
		for ( const rtCharSurf_t &s : cd.surfs )
			need = MAX( need, s.lodVerts );
		if ( need > c->vtxCap ) {	// (a buffer a frame in flight may still read: retired with a copy of nothing else)
			if ( c->vtx.buf ) {
				rtChar_t *old = new rtChar_t();
				old->vtx = c->vtx;
				old->asBuf = c->asBuf;
				old->as = c->as;
				RT_RetireChar( old );
				Com_Memset( &c->vtx, 0, sizeof( c->vtx ) );
				Com_Memset( &c->asBuf, 0, sizeof( c->asBuf ) );
				c->as = VK_NULL_HANDLE;
				c->sig.clear();
			}
			if ( !RT_CreateBuffer( &c->vtx, (VkDeviceSize)need * 28, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT
					| VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR, qfalse, "rt character vertices" ) ) {
				c->vtxCap = 0;
				continue;
			}
			c->vtxCap = need;
		}
		c->lastFrame = rt.frame;
		chars[d] = c;
		uint32_t dynOfs = cd.palette;
		qvkCmdBindDescriptorSets( cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rt.skinLayout, 0, 1, &rt.skinSet[f], 1, &dynOfs );
		for ( const rtCharSurf_t &s : cd.surfs ) {
			struct { uint32_t src[2], dst[2], first, count, stride, pad; uint32_t ofs[8]; } push;	// (rt_skin.comp)
			Com_Memset( &push, 0, sizeof( push ) );
			push.src[0] = (uint32_t)s.src; push.src[1] = (uint32_t)( s.src >> 32 );
			push.dst[0] = (uint32_t)c->vtx.addr; push.dst[1] = (uint32_t)( c->vtx.addr >> 32 );
			push.first = s.first;
			push.count = s.count;
			push.stride = (uint32_t)stride;
			memcpy( push.ofs, s.ofs, sizeof( s.ofs ) );	// position, normal, uv, bone refs, weights, tangent (bytes in a vertex)
			qvkCmdPushConstants( cmd, rt.skinLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof( push ), &push );
			qvkCmdDispatch( cmd, ( s.count + 63 ) / 64, 1, 1 );
		}
	}
	mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
	mb.dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR | VK_ACCESS_SHADER_READ_BIT;
	qvkCmdPipelineBarrier( cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR
		| VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0, NULL, 0, NULL );
	vk_gputime_section_end( timed );

	// the BLASes: built (a new or changed surface list) or updated
	const qboolean timedB = vk_gputime_section_begin( "rt char blas" );
	const VkDeviceSize scratchAlign = MAX( (VkDeviceSize)rt.asProps.minAccelerationStructureScratchOffsetAlignment, (VkDeviceSize)256 );
	struct build_t { size_t d; qboolean update; VkDeviceSize scratchOfs; };
	std::vector<build_t> builds;
	std::vector<std::vector<VkAccelerationStructureGeometryKHR>> geoms( rtCharDraws.size() );
	std::vector<std::vector<VkAccelerationStructureBuildRangeInfoKHR>> ranges( rtCharDraws.size() );
	VkDeviceSize scratchUsed = 0;
	for ( size_t d = 0; d < rtCharDraws.size(); d++ ) {
		rtChar_t *c = chars[d];
		if ( !c )
			continue;
		const rtCharDraw_t &cd = rtCharDraws[d];
		std::vector<uint64_t> sig;
		std::vector<uint32_t> counts;
		for ( const rtCharSurf_t &s : cd.surfs ) {
			VkAccelerationStructureGeometryKHR g;
			Com_Memset( &g, 0, sizeof( g ) );
			g.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
			g.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
			g.flags = ( s.flags & RT_GEOM_ALPHA ) ? VK_GEOMETRY_NO_DUPLICATE_ANY_HIT_INVOCATION_BIT_KHR : VK_GEOMETRY_OPAQUE_BIT_KHR;
			g.geometry.triangles.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR;
			g.geometry.triangles.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT;
			g.geometry.triangles.vertexData.deviceAddress = c->vtx.addr;
			g.geometry.triangles.vertexStride = 28;
			g.geometry.triangles.maxVertex = c->vtxCap - 1;
			g.geometry.triangles.indexType = VK_INDEX_TYPE_UINT32;
			g.geometry.triangles.indexData.deviceAddress = s.ibo + (VkDeviceAddress)s.indexOffset * 4;
			geoms[d].push_back( g );
			VkAccelerationStructureBuildRangeInfoKHR r = { s.numIndexes / 3, 0, 0, 0 };
			ranges[d].push_back( r );
			counts.push_back( s.numIndexes / 3 );
			sig.push_back( g.geometry.triangles.indexData.deviceAddress ^ ( (uint64_t)s.numIndexes << 40 ) ^ ( (uint64_t)s.flags << 56 ) );
		}
		sig.push_back( c->vtx.addr );
		build_t b;
		b.d = d;
		b.update = ( c->as && sig == c->sig ) ? qtrue : qfalse;
		VkAccelerationStructureBuildGeometryInfoKHR info;
		Com_Memset( &info, 0, sizeof( info ) );
		info.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
		info.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
		info.flags = VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR | VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR;
		info.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
		info.geometryCount = (uint32_t)geoms[d].size();
		info.pGeometries = geoms[d].data();
		VkDeviceSize scratch;
		if ( b.update )
			scratch = c->updateScratch;
		else {
			VkAccelerationStructureBuildSizesInfoKHR sz;
			Com_Memset( &sz, 0, sizeof( sz ) );
			sz.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR;
			rt.buildSizes( vk.device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &info, counts.data(), &sz );
			if ( !c->as || sz.accelerationStructureSize > c->asSize ) {
				if ( c->as ) {	// (the old one may be in flight)
					rtChar_t *old = new rtChar_t();
					old->asBuf = c->asBuf;
					old->as = c->as;
					RT_RetireChar( old );
					Com_Memset( &c->asBuf, 0, sizeof( c->asBuf ) );
					c->as = VK_NULL_HANDLE;
				}
				const VkDeviceSize size = sz.accelerationStructureSize + sz.accelerationStructureSize / 4;	// (room to grow)
				if ( !RT_CreateBuffer( &c->asBuf, size, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR, qfalse, "rt character blas" ) )
					continue;
				VkAccelerationStructureCreateInfoKHR ci;
				Com_Memset( &ci, 0, sizeof( ci ) );
				ci.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR;
				ci.buffer = c->asBuf.buf;
				ci.size = size;
				ci.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
				if ( rt.createAS( vk.device, &ci, NULL, &c->as ) != VK_SUCCESS ) {
					c->as = VK_NULL_HANDLE;
					continue;
				}
				VkAccelerationStructureDeviceAddressInfoKHR ai;
				Com_Memset( &ai, 0, sizeof( ai ) );
				ai.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR;
				ai.accelerationStructure = c->as;
				c->addr = rt.asAddress( vk.device, &ai );
				c->asSize = size;
			}
			c->updateScratch = ( sz.updateScratchSize + scratchAlign - 1 ) & ~( scratchAlign - 1 );
			scratch = ( sz.buildScratchSize + scratchAlign - 1 ) & ~( scratchAlign - 1 );
			c->sig = sig;
		}
		b.scratchOfs = scratchUsed;
		scratchUsed += scratch;
		builds.push_back( b );
	}
	if ( !builds.empty() ) {
		rtBuffer_t &sb = rtCharScratch[f];
		if ( sb.size < scratchUsed + scratchAlign ) {	// (this slot's previous frame is done: its fence was waited)
			RT_DestroyBuffer( &sb );
			RT_CreateBuffer( &sb, scratchUsed + scratchAlign + ( (VkDeviceSize)4 << 20 ), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, qfalse, "rt character scratch" );
		}
		if ( sb.buf ) {
			const VkDeviceAddress base = ( sb.addr + scratchAlign - 1 ) & ~( scratchAlign - 1 );
			std::vector<VkAccelerationStructureBuildGeometryInfoKHR> infos;
			std::vector<const VkAccelerationStructureBuildRangeInfoKHR *> rangePtrs;
			for ( const build_t &b : builds ) {
				rtChar_t *c = chars[b.d];
				VkAccelerationStructureBuildGeometryInfoKHR info;
				Com_Memset( &info, 0, sizeof( info ) );
				info.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
				info.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
				info.flags = VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR | VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR;
				info.mode = b.update ? VK_BUILD_ACCELERATION_STRUCTURE_MODE_UPDATE_KHR : VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
				info.srcAccelerationStructure = b.update ? c->as : VK_NULL_HANDLE;
				info.dstAccelerationStructure = c->as;
				info.geometryCount = (uint32_t)geoms[b.d].size();
				info.pGeometries = geoms[b.d].data();
				info.scratchData.deviceAddress = base + b.scratchOfs;
				infos.push_back( info );
				rangePtrs.push_back( ranges[b.d].data() );
			}
			rt.cmdBuild( cmd, (uint32_t)infos.size(), infos.data(), rangePtrs.data() );
			mb.srcAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
			mb.dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR;
			qvkCmdPipelineBarrier( cmd, VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR, VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR
				| VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0, NULL, 0, NULL );

			// instances and geometry records
			for ( const build_t &b : builds ) {
				rtChar_t *c = chars[b.d];
				const rtCharDraw_t &cd = rtCharDraws[b.d];
				if ( rt.dynGeoms.size() + cd.surfs.size() > RT_MAX_DYN_GEOMS || rt.numDynamic >= RT_MAX_DYNAMIC )
					break;
				rtBlas_t bl;
				bl.as = c->as;
				bl.addr = c->addr;
				bl.firstGeom = (uint32_t)rt.dynGeoms.size();
				bl.numGeoms = (uint32_t)cd.surfs.size();
				for ( const rtCharSurf_t &s : cd.surfs ) {
					rtGeom_t r;
					Com_Memset( &r, 0, sizeof( r ) );
					const VkDeviceAddress idx = s.ibo + (VkDeviceAddress)s.indexOffset * 4;
					r.vtx[0] = (uint32_t)c->vtx.addr; r.vtx[1] = (uint32_t)( c->vtx.addr >> 32 );
					r.idx[0] = (uint32_t)idx; r.idx[1] = (uint32_t)( idx >> 32 );
					r.flags = s.flags;
					r.image = s.image;
					rt.dynGeoms.push_back( r );
				}
				RT_AddDynamic( bl, cd.m, RT_MASK_CHAR, rt.numStaticGeoms );
			}
		}
	}
	vk_gputime_section_end( timedB );
}

void vk_rt_capture_view( const drawSurf_t *surfs, int numSurfs )
{
	if ( !rt.ready || rt.viewTaken )	// (taken for the early passes: vk_rt_shade_early)
		return;
	rt.haveView = qtrue;
	VectorCopy( backEnd.viewParms.ori.origin, rt.viewOrigin );
	VectorCopy( backEnd.viewParms.ori.axis[0], rt.viewAxis[0] );
	VectorCopy( backEnd.viewParms.ori.axis[1], rt.viewAxis[1] );
	VectorCopy( backEnd.viewParms.ori.axis[2], rt.viewAxis[2] );
	rt.tanX = tanf( DEG2RAD( backEnd.viewParms.fovX ) * 0.5f );
	rt.tanY = tanf( DEG2RAD( backEnd.viewParms.fovY ) * 0.5f );

	// the world (identity) and this view's brush-model entities
	rt.numDynamic = 0;
	static const float identity[12] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0 };
	if ( !rt.blas[0].empty() )
		RT_AddDynamic( rt.blas[0][0], identity, RT_MASK_WORLD, 0 );
	if ( rt.skyBlas > 0 && rt.skyBlas < (int)rt.blas[0].size() )
		RT_AddDynamic( rt.blas[0][rt.skyBlas], identity, RT_MASK_SKY, 0 );
	for ( int i = 0; i < backEnd.refdef.num_entities; i++ ) {
		const refEntity_t *e = &backEnd.refdef.entities[i].e;
		if ( e->reType != RT_MODEL || e->hModel <= 0 || e->hModel >= (int)rt.bmodelOfModel.size() )
			continue;
		const int b = rt.bmodelOfModel[e->hModel];
		if ( b <= 0 || b >= (int)rt.blas[0].size() )
			continue;
		const float m[12] = { e->axis[0][0], e->axis[1][0], e->axis[2][0], e->origin[0],
							  e->axis[0][1], e->axis[1][1], e->axis[2][1], e->origin[1],
							  e->axis[0][2], e->axis[1][2], e->axis[2][2], e->origin[2] };
		RT_AddDynamic( rt.blas[0][b], m, RT_MASK_WORLD, 0 );
	}
	// the render scene's drifting instances (maps/<map>.xdrf) where they are now, on the clock the raster's instance
	// buffer and their lights use (the view's game time); not sampled as lights (rt_emissive.glsl: past the static ones)
	const int numDrift = R_SceneDriftCount();
	for ( int k = 0; k < numDrift && rt.sceneMeshes && rt.blas[1].size() >= (size_t)rt.sceneMeshes * 3u; k++ ) {
		uint32_t inst, mesh;
		float m[12];
		if ( !R_SceneDriftAt( k, backEnd.refdef.time, &inst, &mesh, m ) || mesh >= rt.sceneMeshes )
			continue;
		RT_AddDynamic( rt.blas[1][mesh], m, RT_MASK_SCENE, rt.sceneGeomBase );
		RT_AddDynamic( rt.blas[1][rt.sceneMeshes + mesh], m, RT_MASK_GLASS, rt.sceneGeomBase );
		RT_AddDynamic( rt.blas[1][2 * rt.sceneMeshes + mesh], m, RT_MASK_REFRACT | ( r_rtGlass->integer ? RT_MASK_GLASS : 0u ), rt.sceneGeomBase );
	}
	RT_CaptureCharacters( surfs, numSurfs );
}

// records the TLAS build for this frame (outside a render pass); qfalse when there is nothing to trace
static qboolean RT_BuildTlas( VkCommandBuffer cmd )
{
	const uint32_t numStatic = (uint32_t)rt.sceneInst.size();
	if ( !RT_EnsureTlas( numStatic + RT_MAX_DYNAMIC ) )
		return qfalse;
	if ( !rt.staticUploaded ) {
		// the static part, once (through instHost slots as staging is too small: a one-off buffer)
		if ( numStatic ) {
			rtBuffer_t staging;
			if ( !RT_CreateBuffer( &staging, (VkDeviceSize)numStatic * sizeof( VkAccelerationStructureInstanceKHR ), VK_BUFFER_USAGE_TRANSFER_SRC_BIT, qtrue, "rt instance staging" ) )
				return qfalse;
			memcpy( staging.ptr, rt.sceneInst.data(), (size_t)numStatic * sizeof( VkAccelerationStructureInstanceKHR ) );
			VkCommandBuffer c = vk_begin_command_buffer();
			VkBufferCopy region = { 0, 0, (VkDeviceSize)numStatic * sizeof( VkAccelerationStructureInstanceKHR ) };
			qvkCmdCopyBuffer( c, staging.buf, rt.instBuf.buf, 1, &region );
			vk_end_command_buffer( c, "rt static instances" );
			RT_DestroyBuffer( &staging );
		}
		rt.numStatic = numStatic;
		rt.staticUploaded = qtrue;
	}
	const uint32_t numDyn = rt.numDynamic;
	const uint32_t total = rt.numStatic + numDyn;
	if ( !total )
		return qfalse;

	// earlier frames' ray queries and builds done before this frame's copy and build
	VkMemoryBarrier mb;
	Com_Memset( &mb, 0, sizeof( mb ) );
	mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
	mb.srcAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR | VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR | VK_ACCESS_SHADER_READ_BIT;
	mb.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
	qvkCmdPipelineBarrier( cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
		VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR, 0, 1, &mb, 0, NULL, 0, NULL );
	if ( numDyn ) {
		rtBuffer_t &host = rt.instHost[vk.cmd_index];
		memcpy( host.ptr, rt.dyn, (size_t)numDyn * sizeof( VkAccelerationStructureInstanceKHR ) );
		VkBufferCopy region = { 0, (VkDeviceSize)rt.numStatic * sizeof( VkAccelerationStructureInstanceKHR ), (VkDeviceSize)numDyn * sizeof( VkAccelerationStructureInstanceKHR ) };
		qvkCmdCopyBuffer( cmd, host.buf, rt.instBuf.buf, 1, &region );
	}
	if ( !rt.dynGeoms.empty() && rt.geomBuf.buf ) {	// the characters' records, after the static ones
		rtBuffer_t &host = rt.geomHost[vk.cmd_index];
		if ( !host.buf && !RT_CreateBuffer( &host, (VkDeviceSize)RT_MAX_DYN_GEOMS * sizeof( rtGeom_t ), VK_BUFFER_USAGE_TRANSFER_SRC_BIT, qtrue, "rt dynamic records" ) )
			return qfalse;
		memcpy( host.ptr, rt.dynGeoms.data(), rt.dynGeoms.size() * sizeof( rtGeom_t ) );
		VkBufferCopy region = { 0, (VkDeviceSize)rt.numStaticGeoms * sizeof( rtGeom_t ), (VkDeviceSize)rt.dynGeoms.size() * sizeof( rtGeom_t ) };
		qvkCmdCopyBuffer( cmd, host.buf, rt.geomBuf.buf, 1, &region );
	}
	mb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
	mb.dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR | VK_ACCESS_SHADER_READ_BIT;
	qvkCmdPipelineBarrier( cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
		0, 1, &mb, 0, NULL, 0, NULL );

	VkAccelerationStructureGeometryKHR g;
	Com_Memset( &g, 0, sizeof( g ) );
	g.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
	g.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
	g.geometry.instances.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR;
	g.geometry.instances.data.deviceAddress = rt.instBuf.addr;
	VkAccelerationStructureBuildGeometryInfoKHR info;
	Com_Memset( &info, 0, sizeof( info ) );
	info.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
	info.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;
	info.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
	info.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
	info.dstAccelerationStructure = rt.tlas;
	info.geometryCount = 1;
	info.pGeometries = &g;
	const VkDeviceSize scratchAlign = MAX( (VkDeviceSize)rt.asProps.minAccelerationStructureScratchOffsetAlignment, (VkDeviceSize)256 );
	info.scratchData.deviceAddress = ( rt.tlasScratch.addr + scratchAlign - 1 ) & ~( scratchAlign - 1 );
	VkAccelerationStructureBuildRangeInfoKHR range = { total, 0, 0, 0 };
	const VkAccelerationStructureBuildRangeInfoKHR *ranges = &range;
	rt.cmdBuild( cmd, 1, &info, &ranges );

	mb.srcAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
	mb.dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR;
	qvkCmdPipelineBarrier( cmd, VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0, NULL, 0, NULL );
	return qtrue;
}

/* ------------------------------------------------------------------ passes */

static void RT_DestroyOutput( void )
{
	if ( rt.outView )
		qvkDestroyImageView( vk.device, rt.outView, NULL );
	if ( rt.outImage )
		qvkDestroyImage( vk.device, rt.outImage, NULL );
	if ( rt.outMem )
		qvkFreeMemory( vk.device, rt.outMem, NULL );
	rt.outView = VK_NULL_HANDLE;
	rt.outImage = VK_NULL_HANDLE;
	rt.outMem = VK_NULL_HANDLE;
	rt.outW = rt.outH = 0;
	for ( int f = 0; f < NUM_COMMAND_BUFFERS; f++ )
		rt.setVersion[f] = 0;
}

static qboolean RT_EnsureOutput( uint32_t w, uint32_t h )
{
	if ( rt.outImage && rt.outW == w && rt.outH == h )
		return qtrue;
	qvkDeviceWaitIdle( vk.device );
	RT_DestroyOutput();
	VkImageCreateInfo desc;
	Com_Memset( &desc, 0, sizeof( desc ) );
	desc.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
	desc.imageType = VK_IMAGE_TYPE_2D;
	desc.format = VK_FORMAT_R8G8B8A8_UNORM;
	desc.extent.width = w;
	desc.extent.height = h;
	desc.extent.depth = 1;
	desc.mipLevels = 1;
	desc.arrayLayers = 1;
	desc.samples = VK_SAMPLE_COUNT_1_BIT;
	desc.tiling = VK_IMAGE_TILING_OPTIMAL;
	desc.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;	// blitted over the frame
	desc.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	if ( qvkCreateImage( vk.device, &desc, NULL, &rt.outImage ) != VK_SUCCESS )
		return qfalse;
	VkMemoryRequirements req;
	qvkGetImageMemoryRequirements( vk.device, rt.outImage, &req );
	VkMemoryAllocateInfo alloc;
	Com_Memset( &alloc, 0, sizeof( alloc ) );
	alloc.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
	alloc.allocationSize = req.size;
	alloc.memoryTypeIndex = vk_find_memory_type( req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT );
	if ( vk_vram_allocate_named( vk.device, &alloc, &rt.outMem, "rt debug output" ) != VK_SUCCESS )
		return qfalse;
	qvkBindImageMemory( vk.device, rt.outImage, rt.outMem, 0 );
	VkImageViewCreateInfo vd;
	Com_Memset( &vd, 0, sizeof( vd ) );
	vd.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
	vd.image = rt.outImage;
	vd.viewType = VK_IMAGE_VIEW_TYPE_2D;
	vd.format = VK_FORMAT_R8G8B8A8_UNORM;
	vd.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	vd.subresourceRange.levelCount = 1;
	vd.subresourceRange.layerCount = 1;
	qvkCreateImageView( vk.device, &vd, NULL, &rt.outView );
	rt.outW = w;
	rt.outH = h;
	return qtrue;
}

static void RT_WriteSet( int f )
{
	VkWriteDescriptorSetAccelerationStructureKHR wa;
	Com_Memset( &wa, 0, sizeof( wa ) );
	wa.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR;
	wa.accelerationStructureCount = 1;
	wa.pAccelerationStructures = &rt.tlas;
	VkDescriptorBufferInfo bi = { rt.geomBuf.buf, 0, VK_WHOLE_SIZE };
	VkDescriptorImageInfo ii = { VK_NULL_HANDLE, rt.outView, VK_IMAGE_LAYOUT_GENERAL };
	VkWriteDescriptorSet w[3];
	Com_Memset( w, 0, sizeof( w ) );
	for ( int i = 0; i < 3; i++ ) {
		w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		w[i].dstSet = rt.set[f];
		w[i].dstBinding = i;
		w[i].descriptorCount = 1;
	}
	w[0].descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
	w[0].pNext = &wa;
	w[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
	w[1].pBufferInfo = &bi;
	w[2].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
	w[2].pImageInfo = &ii;
	qvkUpdateDescriptorSets( vk.device, 3, w, 0, NULL );
	rt.setVersion[f] = rt.geomVersion * 4096u + rt.instCap + rt.outW;
}

// the alpha-tested textures into the frame slot's set (binding 3): the slots whose view changed since this set last had
// them (streamed textures change views; an image not made yet stands in white)
static void RT_WriteImages( int f )
{
	std::vector<VkImageView> &written = rt.writtenView[f];
	if ( written.size() != RT_MAX_IMAGES )
		written.assign( RT_MAX_IMAGES, VK_NULL_HANDLE );
	std::vector<VkDescriptorImageInfo> infos;
	std::vector<uint32_t> slots;
	infos.reserve( 64 );
	for ( uint32_t i = 0; i < RT_MAX_IMAGES; i++ ) {
		const image_t *img = rt.images[i];
		if ( !img && written[i] == VK_NULL_HANDLE )
			continue;
		VkImageView view = ( img && img->view ) ? img->view : ( tr.whiteImage ? tr.whiteImage->view : VK_NULL_HANDLE );
		if ( !view || view == written[i] )
			continue;
		VkDescriptorImageInfo ii = { rt.sampler, view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
		infos.push_back( ii );
		slots.push_back( i );
		written[i] = view;
	}
	if ( infos.empty() )
		return;
	std::vector<VkWriteDescriptorSet> w( infos.size() );
	for ( size_t k = 0; k < infos.size(); k++ ) {
		Com_Memset( &w[k], 0, sizeof( w[k] ) );
		w[k].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		w[k].dstSet = rt.set[f];
		w[k].dstBinding = 3;
		w[k].dstArrayElement = slots[k];
		w[k].descriptorCount = 1;
		w[k].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
		w[k].pImageInfo = &infos[k];
	}
	qvkUpdateDescriptorSets( vk.device, (uint32_t)w.size(), w.data(), 0, NULL );
}

static void RT_ImageBarrier( VkCommandBuffer cmd, VkImage image, VkImageLayout from, VkImageLayout to, VkAccessFlags src, VkAccessFlags dst,
	VkPipelineStageFlags srcStage, VkPipelineStageFlags dstStage )
{
	VkImageMemoryBarrier b;
	Com_Memset( &b, 0, sizeof( b ) );
	b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
	b.srcAccessMask = src;
	b.dstAccessMask = dst;
	b.oldLayout = from;
	b.newLayout = to;
	b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	b.image = image;
	b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	b.subresourceRange.levelCount = 1;
	b.subresourceRange.layerCount = 1;
	qvkCmdPipelineBarrier( cmd, srcStage, dstStage, 0, 0, NULL, 0, NULL, 1, &b );
}

// the frame's characters and TLAS, once a frame (the main view's capture, rt.haveView, starts one); qtrue once built
static qboolean RT_FrameBuild( VkCommandBuffer cmd )
{
	if ( !rt.haveView )
		return rt.tlasReady;
	rt.haveView = qfalse;
	rt.frame++;
	rt.dynGeoms.clear();
	RT_DrawCharacters( cmd );
	const qboolean timed = vk_gputime_section_begin( "rt tlas" );
	rt.tlasReady = RT_BuildTlas( cmd );
	vk_gputime_section_end( timed );
	return rt.tlasReady;
}

// set 0 for this frame, written once before its first use (the output image, the textures)
static qboolean RT_PrepareSet( int f )
{
	if ( rt.preparedFrame == rt.frame )
		return qtrue;
	if ( !RT_EnsureOutput( glConfig.vidWidth, glConfig.vidHeight ) )
		return qfalse;
	if ( rt.setVersion[f] != rt.geomVersion * 4096u + rt.instCap + rt.outW )
		RT_WriteSet( f );
	RT_WriteImages( f );
	rt.preparedFrame = rt.frame;
	return qtrue;
}

static void RT_DestroySsr( void )
{
	if ( rt.ssrPipe )
		qvkDestroyPipeline( vk.device, rt.ssrPipe, NULL );
	if ( rt.ssrLayout )
		qvkDestroyPipelineLayout( vk.device, rt.ssrLayout, NULL );
	rt.ssrPipe = VK_NULL_HANDLE;
	rt.ssrLayout = VK_NULL_HANDLE;
	rt.ssrFor = VK_NULL_HANDLE;
}

qboolean vk_rt_reflect_wanted( void )
{
	return ( rt.ready && r_rtReflect && r_rtReflect->integer ) ? qtrue : qfalse;
}

qboolean vk_rt_water_reflect( void )
{
	return ( vk_rt_reflect_wanted() && r_rtWaterReflect && r_rtWaterReflect->integer && r_rtShade && r_rtShade->integer
		&& r_rtShadeEarly && r_rtShadeEarly->integer && rt.reflectPipe ) ? qtrue : qfalse;
}

// r_rtWaterReflect: after the scene's reflection pass (in the capture, after this frame's early passes): the water's
// texels traced again, the hits shaded (rt_reflect.comp's water mode) over the pass's look-up of the frame
void vk_rt_water_pass( VkCommandBuffer cmd )
{
	if ( rt.waterFrame != rt.frame + 1u || !rt.reflectPipe || !rt.passSet[vk.cmd_index] )
		return;
	rt.waterFrame = 0;
	const int f = vk.cmd_index;
	const qboolean timed = vk_gputime_section_begin( "rt water" );
	VkMemoryBarrier mb;
	Com_Memset( &mb, 0, sizeof( mb ) );
	mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
	mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
	mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
	qvkCmdPipelineBarrier( cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0, NULL, 0, NULL );
	const VkDescriptorSet sets[2] = { rt.set[f], rt.passSet[f] };
	qvkCmdBindDescriptorSets( cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rt.passLayout, 0, 2, sets, 0, NULL );
	qvkCmdPushConstants( cmd, rt.passLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof( rt.waterPush ), rt.waterPush );
	qvkCmdBindPipeline( cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rt.reflectPipe );
	qvkCmdDispatch( cmd, ( MAX( glConfig.vidWidth / 2, 1 ) + 7 ) / 8, ( MAX( glConfig.vidHeight / 2, 1 ) + 7 ) / 8, 1 );
	vk_gputime_section_end( timed );
}

float vk_rt_reflect_glossy( void )
{
	if ( !vk_rt_reflect_wanted() || !rt.reflectPipe || !r_rtReflectRough || r_rtReflectRough->value <= 0.0f )
		return 0.0f;
	return Com_Clamp( 0.05f, 1.0f, r_rtReflectRough->value );
}

// r_rtReflect: this frame's TLAS and set 0 now, before the scene's reflection pass (vk_rt_ssr_bind)
void vk_rt_frame_prepare( VkCommandBuffer cmd )
{
	if ( vk_rt_reflect_wanted() && ( rt.haveView || rt.tlasReady ) && RT_FrameBuild( cmd ) )
		RT_PrepareSet( vk.cmd_index );
}

// r_rtReflect: the render scene's reflection pass (vk_scene_post.cpp) with its rays traced: this frame's TLAS built
// now (ahead of vk_rt_screen_passes, which then finds it built), set 0 written, and scene_ssr.comp's RT_TRACE variant
// bound with the scene's set as set 0 and this one as set 1; qfalse leaves the scene's own pass to bind
qboolean vk_rt_ssr_bind( VkCommandBuffer cmd, VkDescriptorSetLayout ssrSetLayout, VkDescriptorSet ssrSet, int32_t depthChannel )
{
	if ( !vk_rt_reflect_wanted() || ( !rt.haveView && !rt.tlasReady ) )
		return qfalse;
	const int f = vk.cmd_index;
	if ( !RT_FrameBuild( cmd ) || !RT_PrepareSet( f ) )
		return qfalse;
	if ( rt.ssrFor != ssrSetLayout )
		RT_DestroySsr();
	if ( !rt.ssrPipe ) {
		const VkDescriptorSetLayout sets[2] = { ssrSetLayout, rt.setLayout };
		VkPipelineLayoutCreateInfo pl;
		Com_Memset( &pl, 0, sizeof( pl ) );
		pl.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
		pl.setLayoutCount = 2;
		pl.pSetLayouts = sets;
		if ( qvkCreatePipelineLayout( vk.device, &pl, NULL, &rt.ssrLayout ) != VK_SUCCESS ) {
			rt.ssrLayout = VK_NULL_HANDLE;
			return qfalse;
		}
		VkShaderModuleCreateInfo sm;
		VkShaderModule module = VK_NULL_HANDLE;
		Com_Memset( &sm, 0, sizeof( sm ) );
		sm.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
		sm.codeSize = scene_ssr_rt_comp_spv_size;
		sm.pCode = (const uint32_t *)scene_ssr_rt_comp_spv;
		if ( qvkCreateShaderModule( vk.device, &sm, NULL, &module ) == VK_SUCCESS ) {
			VkSpecializationMapEntry entry = { 0, 0, sizeof( int32_t ) };
			VkSpecializationInfo spec = { 1, &entry, sizeof( depthChannel ), &depthChannel };
			VkComputePipelineCreateInfo ci;
			Com_Memset( &ci, 0, sizeof( ci ) );
			ci.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
			ci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
			ci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
			ci.stage.module = module;
			ci.stage.pName = "main";
			ci.stage.pSpecializationInfo = &spec;
			ci.layout = rt.ssrLayout;
			if ( qvkCreateComputePipelines( vk.device, VK_NULL_HANDLE, 1, &ci, NULL, &rt.ssrPipe ) != VK_SUCCESS )
				rt.ssrPipe = VK_NULL_HANDLE;
			qvkDestroyShaderModule( vk.device, module, NULL );
		}
		if ( !rt.ssrPipe ) {
			ri.Printf( PRINT_WARNING, "r_rtReflect: the traced reflection pass could not be made; the marched one stays\n" );
			RT_DestroySsr();
			r_rtReflect->integer = 0;
			return qfalse;
		}
		rt.ssrFor = ssrSetLayout;
	}
	const VkDescriptorSet sets[2] = { ssrSet, rt.set[f] };
	qvkCmdBindPipeline( cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rt.ssrPipe );
	qvkCmdBindDescriptorSets( cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rt.ssrLayout, 0, 2, sets, 0, NULL );
	return qtrue;
}

qboolean vk_rt_end_frame( void )
{
	if ( !rt.ready )
		return qfalse;
	VkCommandBuffer cmd = vk.cmd->command_buffer;
	const qboolean traced = RT_FrameBuild( cmd );
	const qboolean passes = rt.passesRan;
	rt.tlasReady = qfalse;
	rt.passesRan = qfalse;
	rt.maskSunPrev = rt.maskSun;	// (the next frame's lit shaders read this frame's traced sun)
	rt.maskSun = qfalse;
	rt.earlyLast = rt.earlyRan;
	rt.earlyRan = rt.viewTaken = rt.earlyRR = qfalse;
	if ( !traced || !r_rtDebug->integer )
		return qfalse;
	const int f = vk.cmd_index;
	if ( !RT_PrepareSet( f ) )
		return qfalse;
	const qboolean gview = r_rtDebug->integer >= 6 ? qtrue : qfalse;
	if ( gview && !passes )
		return qfalse;

	const qboolean timedDbg = vk_gputime_section_begin( "rt debug" );
	RT_ImageBarrier( cmd, rt.outImage, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_SHADER_WRITE_BIT,
		VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT );
	if ( gview ) {	// the screen passes' images (rt_gview.comp)
		const uint32_t push[4] = { (uint32_t)r_rtDebug->integer, rt.outW, rt.outH, 0 };
		const VkDescriptorSet sets[2] = { rt.set[f], rt.passSet[f] };
		qvkCmdBindPipeline( cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rt.gviewPipe );
		qvkCmdBindDescriptorSets( cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rt.passLayout, 0, 2, sets, 0, NULL );
		qvkCmdPushConstants( cmd, rt.passLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof( push ), push );
		qvkCmdDispatch( cmd, ( rt.outW + 7 ) / 8, ( rt.outH + 7 ) / 8, 1 );
	} else {
	struct { float origin[4], fwd[4], right[4], up[4]; uint32_t size[4]; } push;
	Com_Memset( &push, 0, sizeof( push ) );
	VectorCopy( rt.viewOrigin, push.origin );
	push.origin[3] = (float)r_rtDebug->integer;
	VectorCopy( rt.viewAxis[0], push.fwd );
	VectorScale( rt.viewAxis[1], -rt.tanX, push.right );	// axis[1] is left
	VectorScale( rt.viewAxis[2], rt.tanY, push.up );
	push.size[0] = rt.outW;
	push.size[1] = rt.outH;
	qvkCmdBindPipeline( cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rt.debugPipe );
	qvkCmdBindDescriptorSets( cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rt.pipeLayout, 0, 1, &rt.set[f], 0, NULL );
	qvkCmdPushConstants( cmd, rt.pipeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof( push ), &push );
	qvkCmdDispatch( cmd, ( rt.outW + 7 ) / 8, ( rt.outH + 7 ) / 8, 1 );
	}
	// over the frame's colour image, so the presented frame, captures and screenshots all show it
	RT_ImageBarrier( cmd, rt.outImage, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
		VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT );
	RT_ImageBarrier( cmd, vk.color_image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
		VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
		VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT );
	VkImageBlit blit;
	Com_Memset( &blit, 0, sizeof( blit ) );
	blit.srcSubresource.aspectMask = blit.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	blit.srcSubresource.layerCount = blit.dstSubresource.layerCount = 1;
	blit.srcOffsets[1].x = blit.dstOffsets[1].x = (int32_t)rt.outW;
	blit.srcOffsets[1].y = blit.dstOffsets[1].y = (int32_t)rt.outH;
	blit.srcOffsets[1].z = blit.dstOffsets[1].z = 1;
	qvkCmdBlitImage( cmd, rt.outImage, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, vk.color_image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_NEAREST );
	RT_ImageBarrier( cmd, vk.color_image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT,
		VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT );
	vk_gputime_section_end( timedDbg );
	return qtrue;
}

/* ------------------------------------------------------------------ screen passes */

qboolean vk_rt_sun_wanted( void )
{
	return ( rt.ready && r_rtSun && r_rtSun->integer ) ? qtrue : qfalse;
}

qboolean vk_rt_wants_depth( void )
{
	return ( rt.ready && ( ( r_rtSun && r_rtSun->integer ) || ( r_rtDebug && r_rtDebug->integer >= 6 ) || vk_dlss_rr_running()
		|| ( r_rtLights && r_rtLights->integer ) || ( r_rtGI && r_rtGI->integer ) ) ) ? qtrue : qfalse;
}

static qboolean RT_CreateImage( rtImage_t *im, uint32_t w, uint32_t h, VkFormat format, const char *name )
{
	Com_Memset( im, 0, sizeof( *im ) );
	VkImageCreateInfo desc;
	Com_Memset( &desc, 0, sizeof( desc ) );
	desc.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
	desc.imageType = VK_IMAGE_TYPE_2D;
	desc.format = format;
	desc.extent.width = w;
	desc.extent.height = h;
	desc.extent.depth = 1;
	desc.mipLevels = 1;
	desc.arrayLayers = 1;
	desc.samples = VK_SAMPLE_COUNT_1_BIT;
	desc.tiling = VK_IMAGE_TILING_OPTIMAL;
	// transfers too: the composite is blitted over the frame, the sun mask takes a copy of the scene's occlusion, the
	// geometry and accumulation dumps copy to buffers
	desc.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
	desc.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	if ( qvkCreateImage( vk.device, &desc, NULL, &im->image ) != VK_SUCCESS )
		return qfalse;
	VkMemoryRequirements req;
	qvkGetImageMemoryRequirements( vk.device, im->image, &req );
	VkMemoryAllocateInfo alloc;
	Com_Memset( &alloc, 0, sizeof( alloc ) );
	alloc.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
	alloc.allocationSize = req.size;
	alloc.memoryTypeIndex = vk_find_memory_type( req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT );
	if ( vk_vram_allocate_named( vk.device, &alloc, &im->mem, name ) != VK_SUCCESS )
		return qfalse;
	qvkBindImageMemory( vk.device, im->image, im->mem, 0 );
	VkImageViewCreateInfo vd;
	Com_Memset( &vd, 0, sizeof( vd ) );
	vd.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
	vd.image = im->image;
	vd.viewType = VK_IMAGE_VIEW_TYPE_2D;
	vd.format = format;
	vd.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	vd.subresourceRange.levelCount = 1;
	vd.subresourceRange.layerCount = 1;
	return qvkCreateImageView( vk.device, &vd, NULL, &im->view ) == VK_SUCCESS ? qtrue : qfalse;
}

static void RT_DestroyImage( rtImage_t *im )
{
	if ( im->view )
		qvkDestroyImageView( vk.device, im->view, NULL );
	if ( im->image )
		qvkDestroyImage( vk.device, im->image, NULL );
	if ( im->mem )
		qvkFreeMemory( vk.device, im->mem, NULL );
	Com_Memset( im, 0, sizeof( *im ) );
}

static void RT_DestroyScreen( void )
{
	RT_DestroyImage( &rt.gNormal );
	RT_DestroyImage( &rt.gAlbedo );
	RT_DestroyImage( &rt.sunRaw );
	RT_DestroyImage( &rt.sunHist[0] );
	RT_DestroyImage( &rt.sunHist[1] );
	RT_DestroyImage( &rt.mask );
	rt.gW = rt.gH = 0;
	rt.prevValid = qfalse;
}

static qboolean RT_EnsureScreen( uint32_t w, uint32_t h )
{
	if ( rt.gNormal.image && rt.gW == w && rt.gH == h )
		return qtrue;
	qvkDeviceWaitIdle( vk.device );
	RT_DestroyScreen();
	if ( !RT_CreateImage( &rt.gNormal, w, h, VK_FORMAT_R16G16B16A16_SFLOAT, "rt gbuffer normal" )
		|| !RT_CreateImage( &rt.gAlbedo, w, h, VK_FORMAT_R8G8B8A8_UNORM, "rt gbuffer albedo" )
		|| !RT_CreateImage( &rt.sunRaw, w, h, VK_FORMAT_R16G16B16A16_SFLOAT, "rt sun ray" )
		|| !RT_CreateImage( &rt.sunHist[0], w, h, VK_FORMAT_R16G16B16A16_SFLOAT, "rt sun history 0" )
		|| !RT_CreateImage( &rt.sunHist[1], w, h, VK_FORMAT_R16G16B16A16_SFLOAT, "rt sun history 1" )
		|| !RT_CreateImage( &rt.mask, w, h, VK_FORMAT_R16G16B16A16_SFLOAT, "rt sun mask" ) ) {
		RT_DestroyScreen();
		return qfalse;
	}
	rt.gW = w;
	rt.gH = h;
	rt.gFresh = qtrue;
	rt.maskSun = rt.maskSunPrev = qfalse;
	if ( rt.maskSet && rt.nearest ) {
		VkDescriptorImageInfo info = { rt.nearest, rt.mask.view, VK_IMAGE_LAYOUT_GENERAL };
		VkWriteDescriptorSet wr;
		Com_Memset( &wr, 0, sizeof( wr ) );
		wr.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		wr.dstSet = rt.maskSet;
		wr.dstBinding = 0;
		wr.descriptorCount = 1;
		wr.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
		wr.pImageInfo = &info;
		qvkUpdateDescriptorSets( vk.device, 1, &wr, 0, NULL );
		vk_record_descriptor_writes( 1, &wr );	// (the material push set reads its image info back)
	}
	return qtrue;
}

VkDescriptorSet vk_rt_sun_descriptor( void )
{
	return ( rt.ready && rt.maskSet && rt.mask.image ) ? rt.maskSet : VK_NULL_HANDLE;
}

// the main world view only (no portal, a world drawn), while last frame traced the sun into the mask
void vk_rt_gen_sun( const trRefdef_t *refdef, const viewParms_t *viewParms, float *rtSun, float *prevViewProj, float *prevEye, float *prevFwd )
{
	Com_Memset( rtSun, 0, sizeof( float ) * 4 );
	if ( !rt.ready || !rt.maskSunPrev || !rt.maskSet || !r_rtSun || !r_rtSun->integer || ( refdef->rdflags & RDF_NOWORLDMODEL )
		|| viewParms->portalView != PV_NONE )
		return;
	rtSun[0] = 1.0f;
	Com_Memcpy( prevViewProj, rt.maskViewProj, sizeof( float ) * 16 );
	VectorCopy( rt.maskEye, prevEye );
	VectorCopy( rt.maskFwd, prevFwd );
}

// Ray Reconstruction's input as linear light (NGX's HDR flag), decided when it is made: r_rtShade's (registered here too:
// vk_dlss_start runs before vk_rt_init); changing r_rtShade later keeps it till vid_restart
qboolean vk_rt_rr_hdr_wanted( void )
{
	if ( !rt.deviceOn )
		return qfalse;
	r_rtShade = ri.Cvar_Get( "r_rtShade", "1", CVAR_ARCHIVE, "" );
	return r_rtShade->integer ? qtrue : qfalse;
}

// (vk_dlss_start runs before vk_rt_init: the device's ray queries decide, the cvar registered here too)
qboolean vk_rt_dlss_rr_wanted( void )
{
	if ( !rt.deviceOn )
		return qfalse;
	r_rtDlssRR = ri.Cvar_Get( "r_rtDlssRR", "1", CVAR_LATCH | CVAR_ARCHIVE, "r_rt with DLSS (r_renderScale 6): DLSS Ray Reconstruction "
		"denoises the ray-traced signals and upscales (needs nvngx_dlssd.dll beside nvngx_dlss.dll; without it Super Resolution and the RT "
		"passes' own filters): 0 off, 1 on" );	// (registered here first: vk_dlss_start runs before vk_rt_init)
	return r_rtDlssRR->integer ? qtrue : qfalse;
}

static void RT_DestroyGuides( void )
{
	RT_DestroyImage( &rt.rrDiffuse );
	RT_DestroyImage( &rt.rrSpecular );
	RT_DestroyImage( &rt.rrNormal );
	RT_DestroyImage( &rt.rrColor );
	RT_DestroyImage( &rt.rrHitDist );
	rt.rrW = rt.rrH = 0;
}

static qboolean RT_EnsureGuides( uint32_t w, uint32_t h )
{
	if ( rt.rrDiffuse.image && rt.rrW == w && rt.rrH == h )
		return qtrue;
	qvkDeviceWaitIdle( vk.device );
	RT_DestroyGuides();
	if ( !RT_CreateImage( &rt.rrDiffuse, w, h, VK_FORMAT_R8G8B8A8_UNORM, "rt dlss rr diffuse albedo" )
		|| !RT_CreateImage( &rt.rrSpecular, w, h, VK_FORMAT_R8G8B8A8_UNORM, "rt dlss rr specular albedo" )
		|| !RT_CreateImage( &rt.rrNormal, w, h, VK_FORMAT_R16G16B16A16_SFLOAT, "rt dlss rr normals" )
		|| !RT_CreateImage( &rt.rrColor, w, h, VK_FORMAT_R16G16B16A16_SFLOAT, "rt dlss rr hdr colour" )
		|| !RT_CreateImage( &rt.rrHitDist, w, h, VK_FORMAT_R32_SFLOAT, "rt dlss rr specular hit distance" ) ) {
		RT_DestroyGuides();
		return qfalse;
	}
	rt.rrW = w;
	rt.rrH = h;
	rt.rrFresh = qtrue;
	return qtrue;
}

// HDR Ray Reconstruction's output (linear light, rt_shade_composite.comp's) put through the scene's tone curve in place,
// as the composite does without it (the image in GENERAL, NGX's writes done)
void vk_rt_rr_tone( VkCommandBuffer cmd, VkImage image, VkImageView view, uint32_t w, uint32_t h )
{
	const int f = vk.cmd_index;
	if ( !rt.rrTonePipe || !rt.rrToneSet[f] )
		return;
	VkDescriptorImageInfo ii = { VK_NULL_HANDLE, view, VK_IMAGE_LAYOUT_GENERAL };
	VkWriteDescriptorSet wr;
	Com_Memset( &wr, 0, sizeof( wr ) );
	wr.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
	wr.dstSet = rt.rrToneSet[f];
	wr.dstBinding = 0;
	wr.descriptorCount = 1;
	wr.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
	wr.pImageInfo = &ii;
	qvkUpdateDescriptorSets( vk.device, 1, &wr, 0, NULL );
	VkMemoryBarrier mb;
	Com_Memset( &mb, 0, sizeof( mb ) );
	mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
	mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
	mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
	qvkCmdPipelineBarrier( cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0, NULL, 0, NULL );
	float tone[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	vk_scene_rt_tone( tone );
	qvkCmdBindPipeline( cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rt.rrTonePipe );
	qvkCmdBindDescriptorSets( cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rt.rrToneLayout, 0, 1, &rt.rrToneSet[f], 0, NULL );
	qvkCmdPushConstants( cmd, rt.rrToneLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof( tone ), tone );
	qvkCmdDispatch( cmd, ( w + 7 ) / 8, ( h + 7 ) / 8, 1 );
	mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
	mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT;
	qvkCmdPipelineBarrier( cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &mb, 0, NULL, 0, NULL );
}

qboolean vk_rt_rr_guides( vkDlssGuides_t *g )
{
	if ( !rt.rrWritten )
		return qfalse;
	const rtImage_t *im[3] = { &rt.rrDiffuse, &rt.rrSpecular, &rt.rrNormal };
	vkDlssImage_t *out[3] = { &g->diffuseAlbedo, &g->specularAlbedo, &g->normalRoughness };
	const VkFormat fmt[3] = { VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R16G16B16A16_SFLOAT };
	for ( int i = 0; i < 3; i++ ) {
		out[i]->image = im[i]->image;
		out[i]->view = im[i]->view;
		out[i]->format = fmt[i];
		out[i]->aspect = VK_IMAGE_ASPECT_COLOR_BIT;
		out[i]->width = rt.rrW;
		out[i]->height = rt.rrH;
	}
	g->hdr = rt.rrHdrWritten ? true : false;	// r_rtShade: its linear light, the frame's other pixels taken back through the tone curve
	g->hdrColor.image = rt.rrColor.image;
	g->hdrColor.view = rt.rrColor.view;
	g->hdrColor.format = VK_FORMAT_R16G16B16A16_SFLOAT;
	g->hdrColor.aspect = VK_IMAGE_ASPECT_COLOR_BIT;
	g->hdrColor.width = rt.rrW;
	g->hdrColor.height = rt.rrH;
	g->haveBeforeTransparency = rt.rrBeforeWritten ? true : false;
	g->hdrBeforeTransparency = g->hdrColor;
	g->hdrBeforeTransparency.image = rt.sDiffTmp.image;
	g->hdrBeforeTransparency.view = rt.sDiffTmp.view;
	// r_rtDlssRRGuides 1: the specular hit distance (with the camera's matrices, vk_dlss.cpp), so RR can move reflections
	// with what they show; written by rt_shade.comp's dense pass (the one RR runs)
	g->haveSpecularHitDistance = ( r_rtDlssRRGuides->integer & 1 ) && rt.rrHitDist.image && rt.rrHitDistWritten;
	g->specularHitDistance.image = rt.rrHitDist.image;
	g->specularHitDistance.view = rt.rrHitDist.view;
	g->specularHitDistance.format = VK_FORMAT_R32_SFLOAT;
	g->specularHitDistance.aspect = VK_IMAGE_ASPECT_COLOR_BIT;
	g->specularHitDistance.width = rt.rrW;
	g->specularHitDistance.height = rt.rrH;
	return qtrue;
}

// r_rtLights: the main world view's dynamic lights (tr_scene.cpp RE_RenderScene), sabers as segments: a saber's glow
// (RT_SABER_GLOW) takes over the point light cgame adds at its middle. qtrue: traced here, so the raster leaves them out
// r_rtShadeSparse: -1 (the default) the scene decides (its maps/<map>.xenv's r_rtShadeSparse line; none: off), 0 or 1 forced
static qboolean vk_rt_shade_sparse_wanted( void )
{
	if ( r_rtShadeSparse->integer >= 0 )
		return r_rtShadeSparse->integer ? qtrue : qfalse;
	const char *env = Scene_EnvValue( r_rtShadeSparse );
	return ( env && atoi( env ) > 0 ) ? qtrue : qfalse;
}

qboolean vk_rt_take_lights( const dlight_t *dl, int numDlights, const trRefEntity_t *ents, int numEnts )
{
	if ( !rt.ready || !r_rtLights || !r_rtLights->integer || !rt.restirTemporalPipe || !rt.restirSpatialPipe || !rt.lightsCompositePipe )
		return qfalse;
	rt.lights.clear();
	rt.numSabers = 0;
	std::vector<char> used( MAX( numDlights, 0 ), 0 );
	for ( int i = 0; i < numEnts && rt.lights.size() < RT_MAX_LIGHTS; i++ ) {
		const refEntity_t *e = &ents[i].e;
		if ( e->reType != RT_SABER_GLOW || e->saberLength <= 0.0f )
			continue;
		vec3_t mid;
		VectorMA( e->origin, e->saberLength * 0.5f, e->axis[0], mid );
		int best = -1;
		float bestD = 24.0f * 24.0f;
		for ( int k = 0; k < numDlights; k++ ) {
			vec3_t d;
			VectorSubtract( dl[k].origin, mid, d );
			if ( !used[k] && DotProduct( d, d ) < bestD ) {
				bestD = DotProduct( d, d );
				best = k;
			}
		}
		rtLight_t l;
		Com_Memset( &l, 0, sizeof( l ) );
		// the blade from a few units past the emitter (the segment started inside the hand, and rays toward that end hit
		// the wielder's own body: the character went dark in its own light)
		const float skip = MIN( RT_SABER_SKIP, e->saberLength * 0.25f );
		VectorMA( e->origin, skip, e->axis[0], l.pos );
		VectorScale( e->axis[0], e->saberLength - skip, l.axis );
		l.axis[3] = 1.0f;	// (a segment; past 1: its dlight's radius, the reach a render scene gives it as the raster does)
		// r_rtSaberReach: a blade's light reaches this many blade lengths, with a soft falloff (color.w 2: the q3 falloff's
		// flat full-strength core washed walls an even yellow); the blade's colour: its dlight's (cgame's, by the blade's
		// colour; the glow entity's own RGBA is white, its tint in the texture), else the glow's
		const float reach = e->saberLength * MAX( r_rtSaberReach->value, 0.5f );
		if ( best >= 0 ) {
			used[best] = 1;
			l.axis[3] = MAX( dl[best].radius, 1.01f );
		}
		l.pos[3] = reach;
		for ( int c = 0; c < 3; c++ )
			l.color[c] = best >= 0 ? dl[best].color[c] : e->shaderRGBA[c] / 255.0f;
		l.color[3] = 2.0f;
		rt.lights.push_back( l );
		rt.numSabers++;
	}
	for ( int k = 0; k < numDlights && rt.lights.size() < RT_MAX_LIGHTS; k++ ) {
		if ( used[k] || dl[k].radius <= 0.0f )
			continue;
		rtLight_t l;
		Com_Memset( &l, 0, sizeof( l ) );
		VectorCopy( dl[k].origin, l.pos );
		l.pos[3] = dl[k].radius;
		VectorCopy( dl[k].color, l.color );
		if ( dl[k].linear ) {	// a linear dlight: origin to origin2
			VectorSubtract( dl[k].origin2, dl[k].origin, l.axis );
			l.axis[3] = 1.0f;
		}
		rt.lights.push_back( l );
	}
	// r_rtTestLights "N x y z [orbit radius] [reach] [period s] [bob] [power 0.25]": N coloured point lights orbiting a point, a showcase
	// of moving traced lights and their shadows with no game code (the world view's time, so they stop when it does)
	int n = 0;
	float c[3] = { 0.0f, 0.0f, 0.0f }, orbit = 120.0f, reach = 400.0f, period = 6.0f, bob = 40.0f, power = 0.25f;
	if ( r_rtTestLights && r_rtTestLights->string[0]
		&& sscanf( r_rtTestLights->string, "%d %f %f %f %f %f %f %f %f", &n, &c[0], &c[1], &c[2], &orbit, &reach, &period, &bob, &power ) >= 4 ) {
		const float t = (float)tr.refdef.time * 0.001f;
		for ( int i = 0; i < n && rt.lights.size() < RT_MAX_LIGHTS; i++ ) {
			rtLight_t l;
			Com_Memset( &l, 0, sizeof( l ) );
			const float a = 2.0f * (float)M_PI * ( t / MAX( period, 0.1f ) + (float)i / (float)n );
			l.pos[0] = c[0] + orbit * cosf( a );
			l.pos[1] = c[1] + orbit * sinf( a );
			l.pos[2] = c[2] + bob * sinf( a * 2.0f + (float)i );
			l.pos[3] = reach;
			const float h = (float)i / (float)MAX( n, 1 );	// hues round the wheel
			for ( int k = 0; k < 3; k++ )
				l.color[k] = MAX( power, 0.0f ) * ( 0.5f + 0.5f * cosf( 2.0f * (float)M_PI * ( h + (float)k / 3.0f ) ) );
			rt.lights.push_back( l );
		}
	}
	return qtrue;
}

static void RT_DestroyLights( void )
{
	RT_DestroyImage( &rt.resv[0] );
	RT_DestroyImage( &rt.resv[1] );
	RT_DestroyImage( &rt.lightOut );
	RT_DestroyImage( &rt.composite );
	RT_DestroyImage( &rt.refAccum );
	rt.compW = rt.compH = 0;
	rt.refW = rt.refH = 0;
}

static qboolean RT_EnsureLights( uint32_t w, uint32_t h, uint32_t fw, uint32_t fh )
{
	if ( rt.lightOut.image && rt.compW == fw && rt.compH == fh )
		return qtrue;
	qvkDeviceWaitIdle( vk.device );
	RT_DestroyLights();
	if ( !RT_CreateImage( &rt.resv[0], w, h, VK_FORMAT_R32G32B32A32_SFLOAT, "rt lights reservoirs 0" )
		|| !RT_CreateImage( &rt.resv[1], w, h, VK_FORMAT_R32G32B32A32_SFLOAT, "rt lights reservoirs 1" )
		|| !RT_CreateImage( &rt.lightOut, w, h, VK_FORMAT_R16G16B16A16_SFLOAT, "rt lights irradiance" )
		|| !RT_CreateImage( &rt.composite, fw, fh, VK_FORMAT_R16G16B16A16_SFLOAT, "rt lights composite" ) ) {
		RT_DestroyLights();
		return qfalse;
	}
	rt.compW = fw;
	rt.compH = fh;
	rt.lightsFresh = qtrue;
	return qtrue;
}

// std140, rt_pass.glsl RtFrame
typedef struct {
	float		eye[4], fwd[4], right[4], up[4], sunDir[4], prevEye[4], prevFwd[4];
	float		prevViewProj[16];
	uint32_t	size[4];
	float		opts[4];
	float		sunCol[4], gi[4];
	float		skyAmb[4], groundAmb[4];	// r_rtGI on a render scene: the misses' light (after exposure)
	float		grid[4];		// r_rtLights on a render scene: its light grid (origin, cell size), its dimensions,
	int32_t		gridDims[4];
	float		sceneL[4];		// x its lights' count (0: none traced), y their scale (after exposure), z tubes keep their shape
	float		haze[11][4];	// r_rtShade's composite: the main view's haze (vk_scene_rt_haze; [7][3] 0 none); [8], [9] the wet ground;
								// [10] x the detail layers' strength, y, z the scene lights' shadow rays (r_rtSceneShadows)
	float		changeHead[4];	// the dynamic lights changed since last frame (RT_LightChanges): x how many spheres, y 1 too many (all);
								// z 1: the scene has glass placements (r_rtGlass: rt_trace.glsl rtTransmit); w 1: thick glass (r_rtRefract)
	float		change[RT_MAX_CHANGES][4];	// each: a centre and radius where a light appeared, went, moved or changed
} rtFrameUbo_t;

static void RT_DestroyGI( void )
{
	RT_DestroyImage( &rt.giRaw );
	RT_DestroyImage( &rt.giHist[0] );
	RT_DestroyImage( &rt.giHist[1] );
	RT_DestroyImage( &rt.giOut );
	RT_DestroyBuffer( &rt.cacheKeys );
	RT_DestroyBuffer( &rt.cacheAccum );
	RT_DestroyBuffer( &rt.cacheValue );
}

static qboolean RT_EnsureGI( uint32_t w, uint32_t h )
{
	if ( rt.giRaw.image && rt.gW == w && rt.gH == h && rt.cacheKeys.buf )
		return qtrue;
	qvkDeviceWaitIdle( vk.device );
	RT_DestroyGI();
	const VkBufferUsageFlags use = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
	if ( !RT_CreateImage( &rt.giRaw, w, h, VK_FORMAT_R16G16B16A16_SFLOAT, "rt gi rays" )
		|| !RT_CreateImage( &rt.giHist[0], w, h, VK_FORMAT_R16G16B16A16_SFLOAT, "rt gi history 0" )
		|| !RT_CreateImage( &rt.giHist[1], w, h, VK_FORMAT_R16G16B16A16_SFLOAT, "rt gi history 1" )
		|| !RT_CreateImage( &rt.giOut, w, h, VK_FORMAT_R16G16B16A16_SFLOAT, "rt gi filtered" )
		|| !RT_CreateBuffer( &rt.cacheKeys, RT_CACHE_ENTRIES * 4, use, qfalse, "rt gi cache keys" )
		|| !RT_CreateBuffer( &rt.cacheAccum, RT_CACHE_ENTRIES * 16, use, qfalse, "rt gi cache sums" )
		|| !RT_CreateBuffer( &rt.cacheValue, RT_CACHE_ENTRIES * 16, use, qfalse, "rt gi cache values" ) ) {
		RT_DestroyGI();
		return qfalse;
	}
	rt.giFresh = qtrue;
	return qtrue;
}

// r_rtShade: its images, full input resolution (rt_shade_io.glsl)
static void RT_DestroyShade( void )
{
	rtImage_t *im[25] = { &rt.sGeo[0], &rt.sGeo[1], &rt.sDiffAlb, &rt.sSpecAlb, &rt.sEmis, &rt.sDiffRaw, &rt.sSpecRaw, &rt.sDiffHist[0],
		&rt.sDiffHist[1], &rt.sSpecHist[0], &rt.sSpecHist[1], &rt.sDiffOut, &rt.sSpecOut, &rt.sBase, &rt.sResv[0], &rt.sResv[1],
		&rt.sMom[0], &rt.sMom[1], &rt.sDiffTmp, &rt.sSpecTmp, &rt.sPathD, &rt.sPathS, &rt.sPathG, &rt.sAccumStub, NULL };
	for ( int i = 0; im[i]; i++ )
		RT_DestroyImage( im[i] );
	rt.shadeW = rt.shadeH = 0;
	rt.shadePrevValid = qfalse;
}

static qboolean RT_EnsureShade( uint32_t w, uint32_t h )
{
	if ( rt.sGeo[0].image && rt.shadeW == w && rt.shadeH == h )
		return qtrue;
	qvkDeviceWaitIdle( vk.device );
	RT_DestroyShade();
	rtImage_t *im[25] = { &rt.sGeo[0], &rt.sGeo[1], &rt.sDiffAlb, &rt.sSpecAlb, &rt.sEmis, &rt.sDiffRaw, &rt.sSpecRaw, &rt.sDiffHist[0],
		&rt.sDiffHist[1], &rt.sSpecHist[0], &rt.sSpecHist[1], &rt.sDiffOut, &rt.sSpecOut, &rt.sBase, &rt.sResv[0], &rt.sResv[1],
		&rt.sMom[0], &rt.sMom[1], &rt.sDiffTmp, &rt.sSpecTmp, &rt.sPathD, &rt.sPathS, &rt.sPathG, &rt.sAccumStub, NULL };
	for ( int i = 0; im[i]; i++ ) {
		const qboolean half = ( im[i] == &rt.sPathD || im[i] == &rt.sPathS || im[i] == &rt.sPathG ) ? qtrue : qfalse;	// (r_rtShadeSparse's)
		const qboolean stub = ( im[i] == &rt.sAccumStub ) ? qtrue : qfalse;
		if ( !RT_CreateImage( im[i], stub ? 1 : half ? ( w + 1 ) / 2 : w, stub ? 1 : half ? ( h + 1 ) / 2 : h, stub ? VK_FORMAT_R32G32B32A32_SFLOAT
			: ( im[i] == &rt.sResv[0] || im[i] == &rt.sResv[1] ) ? VK_FORMAT_R32G32B32A32_UINT : VK_FORMAT_R16G16B16A16_SFLOAT, "rt shade" ) ) {
			RT_DestroyShade();
			return qfalse;
		}
	}
	rt.shadeW = w;
	rt.shadeH = h;
	rt.shadeFresh = qtrue;
	return qtrue;
}

// rt_dumpAccum NAME: the reference's / r_rtAccum's mean (rgba32f, after the exposure) to NAME.pfm in the home's game
// folder at the next frame (a float image for docs/renderer-raytracing.md's measures: linear light, not the 8-bit capture)
static void RT_DumpAccum_f( void )
{
	if ( ri.Cmd_Argc() < 2 ) {
		ri.Printf( PRINT_ALL, "usage: rt_dumpAccum <name> (the r_rtReference / r_rtAccum image to <name>.pfm)\n" );
		return;
	}
	Q_strncpyz( rt.dumpName, ri.Cmd_Argv( 1 ), sizeof( rt.dumpName ) );
}

// a copy recorded last frame: wait for it and write the file (PFM, RGB float, bottom row first)
static void RT_FinishDump( void )
{
	if ( !rt.dumpPending )
		return;
	rt.dumpPending = qfalse;
	qvkDeviceWaitIdle( vk.device );
	const uint32_t w = rt.refW, h = rt.refH;
	char header[64];
	const int hl = Com_sprintf( header, sizeof( header ), "PF\n%u %u\n-1.0\n", w, h );
	const size_t bytes = (size_t)hl + (size_t)w * h * 12;
	std::vector<byte> buf( bytes );
	byte *out = buf.data();
	Com_Memcpy( out, header, hl );
	const float *src = (const float *)rt.dumpBuf.ptr;
	float *dst = (float *)( out + hl );
	for ( uint32_t y = 0; y < h; y++ ) {
		const float *row = src + (size_t)( h - 1 - y ) * w * 4;
		for ( uint32_t x = 0; x < w; x++ ) {
			const float a = row[x * 4 + 3];
			for ( int c = 0; c < 3; c++ )	// (a pixel nothing traced: -1)
				*dst++ = a > 0.0f ? row[x * 4 + c] : -1.0f;
		}
	}
	ri.FS_WriteFile( va( "%s.pfm", rt.dumpName ), out, (int)bytes );
	ri.Printf( PRINT_ALL, "rt_dumpAccum: wrote %s.pfm (%ux%u, %u frames)\n", rt.dumpName, w, h, rt.refPaths );
	rt.dumpName[0] = 0;
	RT_DestroyBuffer( &rt.dumpBuf );
}

// rt_dumpGeo NAME: r_rtShade's primary surfaces of the next shaded frame to NAME.pfm (r view depth, g roughness, b 1
// traced; -1 where nothing was traced), to compare what the early and late passes trace
static void RT_DumpGeo_f( void )
{
	if ( ri.Cmd_Argc() < 2 ) {
		ri.Printf( PRINT_ALL, "usage: rt_dumpGeo <name>\n" );
		return;
	}
	Q_strncpyz( rt.geoDumpName, ri.Cmd_Argv( 1 ), sizeof( rt.geoDumpName ) );
}

static float RT_HalfToFloat( uint16_t h )
{
	const uint32_t s = ( h >> 15 ) & 1u, e = ( h >> 10 ) & 31u, m = h & 1023u;
	float v;
	if ( e == 0 )
		v = ldexpf( (float)m, -24 );
	else if ( e == 31 )
		v = m ? 0.0f : 65504.0f;
	else
		v = ldexpf( (float)( m | 1024u ), (int)e - 25 );
	return s ? -v : v;
}

static void RT_FinishGeoDump( void )
{
	if ( !rt.geoDumpPending )
		return;
	rt.geoDumpPending = qfalse;
	qvkDeviceWaitIdle( vk.device );
	const uint32_t w = rt.geoDumpW, h = rt.geoDumpH;
	char header[64];
	const int hl = Com_sprintf( header, sizeof( header ), "PF\n%u %u\n-1.0\n", w, h );
	std::vector<byte> buf( (size_t)hl + (size_t)w * h * 12 );
	Com_Memcpy( buf.data(), header, hl );
	const uint16_t *src = (const uint16_t *)rt.geoDumpBuf.ptr;
	float *dst = (float *)( buf.data() + hl );
	uint32_t traced = 0;
	for ( uint32_t y = 0; y < h; y++ ) {
		const uint16_t *row = src + (size_t)( h - 1 - y ) * w * 4;
		for ( uint32_t x = 0; x < w; x++ ) {
			const float z = RT_HalfToFloat( row[x * 4 + 2] );
			const bool t = z > 0.0f;
			traced += t ? 1u : 0u;
			*dst++ = t ? z : -1.0f;
			*dst++ = t ? RT_HalfToFloat( row[x * 4 + 3] ) : -1.0f;
			*dst++ = t ? 1.0f : -1.0f;
		}
	}
	ri.FS_WriteFile( va( "%s.pfm", rt.geoDumpName ), buf.data(), (int)buf.size() );
	ri.Printf( PRINT_ALL, "rt_dumpGeo: wrote %s.pfm (%ux%u, %u traced)\n", rt.geoDumpName, w, h, traced );
	rt.geoDumpName[0] = 0;
	RT_DestroyBuffer( &rt.geoDumpBuf );
}

int vk_rt_scene_light_kind( void )
{
	return rt.ready ? rt.sceneLightKind : 0;
}

// r_rtShade's passes (inside the composite's slot, set 1 written): the shading, without Ray Reconstruction its temporal
// and spatial filters, the composite into rt.composite (the caller blits it over the frame); accum: r_rtAccum's mode
static void RT_ShadePasses( VkCommandBuffer cmd, int f, qboolean rr, int accum, qboolean accumFresh )
{
	const uint32_t cur = rt.shadeCur ^ 1u, prev = rt.shadeCur;
	VkDescriptorImageInfo ii[12];
	const VkImageView views[12] = { rt.sGeo[cur].view, rt.sGeo[prev].view, rt.sDiffAlb.view, rt.sSpecAlb.view, rt.sEmis.view, rt.sDiffRaw.view,
		rt.sSpecRaw.view, rt.sDiffHist[cur].view, rt.sDiffHist[prev].view, rt.sSpecHist[cur].view, rt.sSpecHist[prev].view, rt.sDiffOut.view };
	for ( int i = 0; i < 12; i++ ) {
		ii[i].sampler = VK_NULL_HANDLE;
		ii[i].imageView = views[i];
		ii[i].imageLayout = VK_IMAGE_LAYOUT_GENERAL;
	}
	VkDescriptorImageInfo extra[12] = { { VK_NULL_HANDLE, rt.sSpecOut.view, VK_IMAGE_LAYOUT_GENERAL }, { VK_NULL_HANDLE, rt.sBase.view, VK_IMAGE_LAYOUT_GENERAL },
		{ VK_NULL_HANDLE, rt.sResv[cur].view, VK_IMAGE_LAYOUT_GENERAL }, { VK_NULL_HANDLE, rt.sResv[prev].view, VK_IMAGE_LAYOUT_GENERAL },
		{ VK_NULL_HANDLE, rt.sMom[cur].view, VK_IMAGE_LAYOUT_GENERAL }, { VK_NULL_HANDLE, rt.sMom[prev].view, VK_IMAGE_LAYOUT_GENERAL },
		{ VK_NULL_HANDLE, rt.sDiffTmp.view, VK_IMAGE_LAYOUT_GENERAL }, { VK_NULL_HANDLE, rt.sSpecTmp.view, VK_IMAGE_LAYOUT_GENERAL },
		{ VK_NULL_HANDLE, rt.rrColor.view ? rt.rrColor.view : rt.sDiffTmp.view, VK_IMAGE_LAYOUT_GENERAL },
		{ VK_NULL_HANDLE, rt.sPathD.view, VK_IMAGE_LAYOUT_GENERAL }, { VK_NULL_HANDLE, rt.sPathS.view, VK_IMAGE_LAYOUT_GENERAL },
		{ VK_NULL_HANDLE, rt.sPathG.view, VK_IMAGE_LAYOUT_GENERAL } };
	// binding: first image info (-1 - k: extra[k]), count
	const int first[RT_SHADE_BINDINGS] = { 0, 2, 3, 4, 5, 6, 7, 9, 11, -1, -2, -3, -5, -7, -8, -9, -10, -11, -12 },
		count[RT_SHADE_BINDINGS] = { 2, 1, 1, 1, 1, 1, 2, 2, 1, 1, 1, 2, 2, 1, 1, 1, 1, 1, 1 };
	VkWriteDescriptorSet wr[RT_SHADE_BINDINGS];
	Com_Memset( wr, 0, sizeof( wr ) );
	for ( int b = 0; b < RT_SHADE_BINDINGS; b++ ) {
		wr[b].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		wr[b].dstSet = rt.shadeSet[f];
		wr[b].dstBinding = b;
		wr[b].descriptorCount = count[b];
		wr[b].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
		wr[b].pImageInfo = first[b] >= 0 ? &ii[first[b]] : &extra[-1 - first[b]];
	}
	qvkUpdateDescriptorSets( vk.device, RT_SHADE_BINDINGS, wr, 0, NULL );
	if ( rt.shadeFresh ) {
		rtImage_t *im[25] = { &rt.sGeo[0], &rt.sGeo[1], &rt.sDiffAlb, &rt.sSpecAlb, &rt.sEmis, &rt.sDiffRaw, &rt.sSpecRaw, &rt.sDiffHist[0],
			&rt.sDiffHist[1], &rt.sSpecHist[0], &rt.sSpecHist[1], &rt.sDiffOut, &rt.sSpecOut, &rt.sBase, &rt.sResv[0], &rt.sResv[1],
			&rt.sMom[0], &rt.sMom[1], &rt.sDiffTmp, &rt.sSpecTmp, &rt.sPathD, &rt.sPathS, &rt.sPathG, &rt.sAccumStub, NULL };
		for ( int i = 0; im[i]; i++ )
			RT_ImageBarrier( cmd, im[i]->image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, 0, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT,
				VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT );
		rt.shadeFresh = qfalse;
		rt.shadePrevValid = qfalse;
	}
	if ( accumFresh )
		RT_ImageBarrier( cmd, rt.refAccum.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, 0, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT,
			VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT );
	VkMemoryBarrier mb;
	Com_Memset( &mb, 0, sizeof( mb ) );
	mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
	mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
	mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
	const VkDescriptorSet sets[3] = { rt.set[f], rt.passSet[f], rt.shadeSet[f] };
	qvkCmdBindDescriptorSets( cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rt.shadeLayout, 0, 3, sets, 0, NULL );
	float tone[3];
	vk_scene_rt_tone( tone );
	const qboolean di = ( r_rtShadeDI->integer && rt.diTemporalPipe && rt.diSpatialPipe ) ? qtrue : qfalse;
	const qboolean cache = r_rtShadeCache->integer ? qtrue : qfalse;
	// r_rtShadeSparse (our denoiser, not r_rtAccum's measures): the paths of a pixel in each 2 x 2 first (half size), then the
	// rest of every pixel, the paths' light gathered from them; ReSTIR DI's new picks tested by turns (rt_di_temporal.comp)
	const qboolean sparse = ( vk_rt_shade_sparse_wanted() && !rr && !vk_dlss_rr_running() && !accum && rt.shadePathsPipe && rt.shadePrimPipe && rt.sPathG.image ) ? qtrue : qfalse;
	const float push[8] = { (float)MAX( r_rtShadeBounces->integer, 1 ), ( ( rr || vk_dlss_rr_running() ) ? 1.0f : 0.0f ) + ( di ? 2.0f : 0.0f ) + ( cache ? 4.0f : 0.0f )
		+ ( r_rtShadePSR->integer ? 8.0f : 0.0f ) + ( r_rtShadeChecker->integer ? 16.0f : 0.0f ) + ( sparse ? 32.0f : 0.0f )
		+ ( ( r_rtDlssRRGuides->integer & 2 ) ? 64.0f : 0.0f ),
		rt.shadePrevValid ? 1.0f : 0.0f, (float)( ( rr ? 1 : 0 ) + 4 * accum + ( rt.earlyMode ? 32 : 0 ) ), tone[0], tone[1], tone[2], (float)rt.refPaths };
	qvkCmdPushConstants( cmd, rt.shadeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof( push ), push );
	const uint32_t gx = ( glConfig.vidWidth + 7 ) / 8, gy = ( glConfig.vidHeight + 7 ) / 8;
	const qboolean timed = vk_gputime_section_begin( "rt shade" );
	if ( cache ) {	// the radiance cache: last frame's sums into its cells
		qvkCmdBindPipeline( cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rt.cacheResolvePipe );
		qvkCmdDispatch( cmd, RT_CACHE_ENTRIES / 64, 1, 1 );
		qvkCmdPipelineBarrier( cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0, NULL, 0, NULL );
	}
	// (r_rtRefract: the variant that follows the eye's rays and the paths through thick glass only where the map has some:
	// its code, never run, cost Kabuki 1.8 ms of the shade pass's 7.4 in the one pipeline, build j1)
	if ( sparse ) {
		const qboolean glass = ( rt.numThickInst && rt.shadePathsRefractPipe && rt.shadePrimRefractPipe ) ? qtrue : qfalse;
		qvkCmdBindPipeline( cmd, VK_PIPELINE_BIND_POINT_COMPUTE, glass ? rt.shadePathsRefractPipe : rt.shadePathsPipe );
		qvkCmdDispatch( cmd, ( ( glConfig.vidWidth + 1 ) / 2 + 7 ) / 8, ( ( glConfig.vidHeight + 1 ) / 2 + 7 ) / 8, 1 );
		vk_gputime_section_end( timed );
		const qboolean timedP = vk_gputime_section_begin( "rt shade primary" );
		qvkCmdPipelineBarrier( cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0, NULL, 0, NULL );
		qvkCmdBindPipeline( cmd, VK_PIPELINE_BIND_POINT_COMPUTE, glass ? rt.shadePrimRefractPipe : rt.shadePrimPipe );
		qvkCmdDispatch( cmd, gx, gy, 1 );
		vk_gputime_section_end( timedP );
	} else {
		qvkCmdBindPipeline( cmd, VK_PIPELINE_BIND_POINT_COMPUTE, ( rt.numThickInst && rt.shadeRefractPipe ) ? rt.shadeRefractPipe : rt.shadePipe );
		qvkCmdDispatch( cmd, gx, gy, 1 );
		vk_gputime_section_end( timed );
	}
	if ( di ) {	// ReSTIR DI: the lights' light added to the shading's
		const qboolean timedD = vk_gputime_section_begin( "rt shade di" );
		qvkCmdPipelineBarrier( cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0, NULL, 0, NULL );
		qvkCmdBindPipeline( cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rt.diTemporalPipe );
		qvkCmdDispatch( cmd, gx, gy, 1 );
		qvkCmdPipelineBarrier( cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0, NULL, 0, NULL );
		qvkCmdBindPipeline( cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rt.diSpatialPipe );
		qvkCmdDispatch( cmd, gx, gy, 1 );
		vk_gputime_section_end( timedD );
	}
	if ( !rr ) {
		const qboolean timedT = vk_gputime_section_begin( "rt shade temporal" );
		qvkCmdPipelineBarrier( cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0, NULL, 0, NULL );
		const int iters = (int)Com_Clamp( 0.0f, 6.0f, (float)r_rtShadeFilter->integer );
		const float t0[4] = { 0.0f, ( ( iters & 1 ) ? 1.0f : 0.0f ) + 4.0f * floorf( Com_Clamp( 0.0f, 16.0f, r_rtShadeClamp->value ) * 4.0f + 0.5f ), MAX( r_rtShadeFirefly->value, 0.0f ), MAX( r_rtShadeFilterSigma->value, 0.1f ) };
		qvkCmdPushConstants( cmd, rt.shadeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 32, sizeof( t0 ), t0 );
		qvkCmdBindPipeline( cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rt.shadeTemporalPipe );
		qvkCmdDispatch( cmd, gx, gy, 1 );
		vk_gputime_section_end( timedT );
		const qboolean timedF = vk_gputime_section_begin( "rt shade filter" );
		qvkCmdPipelineBarrier( cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0, NULL, 0, NULL );
		qvkCmdBindPipeline( cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rt.shadeFilterPipe );
		for ( int i = 0; i < iters; i++ ) {	// the a-trous iterations, steps 1, 2, 4 .. (the last into sDiffOut/sSpecOut)
			const float it[4] = { (float)( 1 << i ), (float)( ( ( ( iters - i ) & 1 ) ? 1 : 0 ) + ( i == 0 ? 2 : 0 ) ), t0[2], t0[3] };
			if ( i )
				qvkCmdPipelineBarrier( cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0, NULL, 0, NULL );
			qvkCmdPushConstants( cmd, rt.shadeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 32, sizeof( it ), it );
			qvkCmdDispatch( cmd, gx, gy, 1 );
		}
		vk_gputime_section_end( timedF );
	}
	const qboolean timedC = vk_gputime_section_begin( "rt shade composite" );
	qvkCmdPipelineBarrier( cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0, NULL, 0, NULL );
	qvkCmdBindPipeline( cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rt.shadeCompositePipe );
	qvkCmdDispatch( cmd, gx, gy, 1 );
	vk_gputime_section_end( timedC );
	qvkCmdPipelineBarrier( cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0, NULL, 0, NULL );
	rt.rrHdrWritten = ( rr && rt.rrColor.image ) ? qtrue : qfalse;	// (the composite wrote RR's linear input)
	if ( accum )
		rt.refPaths++;
	if ( rt.geoDumpName[0] && !rt.geoDumpPending ) {	// rt_dumpGeo: this frame's primary surfaces to a host buffer (written next frame)
		const VkDeviceSize bytes = (VkDeviceSize)rt.shadeW * rt.shadeH * 8;
		if ( rt.geoDumpBuf.size < bytes ) {
			RT_DestroyBuffer( &rt.geoDumpBuf );
			RT_CreateBuffer( &rt.geoDumpBuf, bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, qtrue, "rt geo dump" );
		}
		if ( rt.geoDumpBuf.ptr ) {
			RT_ImageBarrier( cmd, rt.sGeo[cur].image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL, VK_ACCESS_SHADER_WRITE_BIT,
				VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT );
			VkBufferImageCopy region;
			Com_Memset( &region, 0, sizeof( region ) );
			region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
			region.imageSubresource.layerCount = 1;
			region.imageExtent.width = rt.shadeW;
			region.imageExtent.height = rt.shadeH;
			region.imageExtent.depth = 1;
			qvkCmdCopyImageToBuffer( cmd, rt.sGeo[cur].image, VK_IMAGE_LAYOUT_GENERAL, rt.geoDumpBuf.buf, 1, &region );
			RT_ImageBarrier( cmd, rt.sGeo[cur].image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL, VK_ACCESS_TRANSFER_READ_BIT,
				VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT );
			rt.geoDumpW = rt.shadeW;
			rt.geoDumpH = rt.shadeH;
			rt.geoDumpPending = qtrue;
		}
	}
	rt.shadeCur = cur;
	rt.shadePrevValid = qtrue;
}

// a light as the passes see it, the same as another's (unchanged since last frame)
static qboolean RT_SameLight( const rtLight_t &a, const rtLight_t &b )
{
	for ( int k = 0; k < 3; k++ ) {
		if ( fabsf( a.pos[k] - b.pos[k] ) > 0.25f || fabsf( a.axis[k] - b.axis[k] ) > 0.25f
			|| fabsf( a.color[k] - b.color[k] ) > 0.02f * MAX( fabsf( b.color[k] ), 1e-3f ) )
			return qfalse;
	}
	// (the reach and a saber's dlight radius within 15%: cgame flickers a saber's light radius a few units every frame and
	// an effect's by up to 15%, which is not a change the histories need cut for; the gate in rt_shade_temporal.comp
	// still follows what the flicker does to the light)
	const qboolean kind = ( ( a.axis[3] > 1.0f ) == ( b.axis[3] > 1.0f ) && ( a.axis[3] > 0.5f ) == ( b.axis[3] > 0.5f ) ) ? qtrue : qfalse;
	return fabsf( a.pos[3] - b.pos[3] ) <= 0.15f * MAX( b.pos[3], 1.0f ) && kind
		&& fabsf( a.axis[3] - b.axis[3] ) <= 0.15f * MAX( b.axis[3], 1.0f ) && a.color[3] == b.color[3] ? qtrue : qfalse;
}

// where the dynamic lights changed lately: a sphere for each light with no unchanged match last frame (it appeared,
// moved or changed) and for each of last frame's with none now (it went), twice its reach round it (a segment's middle
// and half its length more: the radiance cache's cut, as its bounce light goes past its reach; DI's and the denoiser's
// within half of it, the light's own reach: the denoiser over all of it settled a saber switched on a third faster but
// added a fifth to the grain round a swinging one), kept RT_CHANGE_FRAMES frames (overlapping ones merged: a moving
// light's path). ReSTIR DI's
// history, the denoiser's and the radiance cache's are kept short inside them: what they hold there was lit by a light
// that is not so any more (without: a light switched on took 30 frames to reach its light, and longer in the bounce).
// Lights compared as taken (cur), before the exposure scales their colour; the spheres from the reach they are lit
// with (scaled). Once a frame: rt.changes holds them for the frame's calls
static void RT_LightChanges( const rtLight_t *cur, const rtLight_t *scaled, uint32_t n, rtFrameUbo_t *u )
{
	if ( rt.changeFrame != rt.frame ) {
		rt.changeFrame = rt.frame;
		for ( size_t i = 0; i < rt.activeChanges.size(); ) {
			if ( --rt.activeChanges[i].second <= 0 ) {
				rt.activeChanges[i] = rt.activeChanges.back();
				rt.activeChanges.pop_back();
			} else
				i++;
		}
		auto add = [&]( const rtLight_t &l ) {
			const float half = 0.5f * sqrtf( l.axis[0] * l.axis[0] + l.axis[1] * l.axis[1] + l.axis[2] * l.axis[2] );
			std::array<float, 4> c = { l.pos[0] + 0.5f * l.axis[0], l.pos[1] + 0.5f * l.axis[1], l.pos[2] + 0.5f * l.axis[2],
				2.0f * MAX( l.pos[3], 1.0f ) + half };	// (twice the reach: its bounce light reaches past it)
			for ( auto &a : rt.activeChanges ) {	// merged into one it overlaps much: the sphere round both
				vec3_t d = { c[0] - a.first[0], c[1] - a.first[1], c[2] - a.first[2] };
				const float dist = VectorLength( d );
				if ( dist > 0.5f * MIN( c[3], a.first[3] ) )
					continue;
				if ( dist + c[3] > a.first[3] ) {
					const float r = 0.5f * ( dist + c[3] + a.first[3] );
					if ( dist > 1e-3f ) {
						const float t = ( r - a.first[3] ) / dist;
						for ( int k = 0; k < 3; k++ )
							a.first[k] += d[k] * t;
					}
					a.first[3] = r;
				}
				a.second = RT_CHANGE_FRAMES;
				return;
			}
			rt.activeChanges.push_back( std::make_pair( c, (int)RT_CHANGE_FRAMES ) );
		};
		const size_t np = rt.prevLights.size();
		std::vector<char> matched( np, 0 );
		for ( uint32_t i = 0; i < n; i++ ) {
			qboolean found = qfalse;
			for ( size_t j = 0; j < np && !found; j++ )
				if ( !matched[j] && RT_SameLight( cur[i], rt.prevLights[j] ) ) {
					matched[j] = 1;
					found = qtrue;
				}
			if ( !found )
				add( scaled[i] );
		}
		for ( size_t j = 0; j < np; j++ )
			if ( !matched[j] )
				add( rt.prevScaled[j] );
		const size_t count = MIN( rt.activeChanges.size(), (size_t)RT_MAX_CHANGES );
		for ( size_t i = 0; i < count; i++ )
			Com_Memcpy( rt.changes[1 + i], rt.activeChanges[i].first.data(), sizeof( float ) * 4 );
		rt.changes[0][0] = (float)count;
		rt.changes[0][1] = rt.activeChanges.size() > RT_MAX_CHANGES ? 1.0f : 0.0f;
		rt.changes[0][2] = rt.changes[0][3] = 0.0f;
		rt.prevLights.assign( cur, cur + n );
		rt.prevScaled.assign( scaled, scaled + n );
	}
	Com_Memcpy( u->changeHead, rt.changes[0], sizeof( u->changeHead ) );
	Com_Memcpy( u->change, rt.changes[1], sizeof( u->change ) );
	u->changeHead[2] = rt.numGlassInst ? 1.0f : 0.0f;
	u->changeHead[3] = rt.numThickInst ? 1.0f : 0.0f;
}

// r_rtShadeEarly with Ray Reconstruction (the usual call after the frame): the finished frame, its blended passes (glass,
// water, effects) drawn over the traced light the lit pass took, back to light as RR's input (the composite's +64). Without
// it RR's input was the traced light alone and every blended surface over a traced pixel was lost
static void RT_RRFromFrame( void )
{
	VkCommandBuffer cmd = vk.cmd->command_buffer;
	const int f = vk.cmd_index;
	if ( !rt.shadeSet[f] || !rt.rrColor.image || !rt.shadeCompositePipe )
		return;
	VkMemoryBarrier mb;
	Com_Memset( &mb, 0, sizeof( mb ) );
	mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
	mb.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
	mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
	qvkCmdPipelineBarrier( cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
		VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0, NULL, 0, NULL );
	const VkDescriptorSet sets[3] = { rt.set[f], rt.passSet[f], rt.shadeSet[f] };
	qvkCmdBindDescriptorSets( cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rt.shadeLayout, 0, 3, sets, 0, NULL );
	float tone[3];
	vk_scene_rt_tone( tone );
	// r_rtDlssRRTransparency: the traced light before the blends kept beside it (sDiffTmp: our own filter's scratch, idle
	// under RR; the same size as the input), for RR's ColorBeforeTransparency
	const qboolean before = ( r_rtDlssRRTransparency && r_rtDlssRRTransparency->integer && rt.sDiffTmp.image
		&& rt.shadeW == rt.rrW && rt.shadeH == rt.rrH ) ? qtrue : qfalse;
	// (opts.y: 1 RR, + 64 r_rtDlssRRGuides 2: the raster's pixels' guides, the composite writes the characters')
	const float push[8] = { 1.0f, 1.0f + ( ( r_rtDlssRRGuides->integer & 2 ) ? 64.0f : 0.0f ), before ? 1.0f : 0.0f, 1.0f + 64.0f, tone[0], tone[1], tone[2], 0.0f };
	qvkCmdPushConstants( cmd, rt.shadeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof( push ), push );
	qvkCmdBindPipeline( cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rt.shadeCompositePipe );
	qvkCmdDispatch( cmd, ( glConfig.vidWidth + 7 ) / 8, ( glConfig.vidHeight + 7 ) / 8, 1 );
	mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
	mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT;
	qvkCmdPipelineBarrier( cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &mb, 0, NULL, 0, NULL );
	rt.rrHdrWritten = qtrue;
	rt.rrBeforeWritten = before;
}

void vk_rt_screen_passes( void )
{
	rt.rrBeforeWritten = qfalse;	// (RT_RRFromFrame sets it again)
	if ( rt.earlyRan && !rt.earlyMode ) {	// (they ran inside the main pass: vk_rt_shade_early)
		if ( rt.earlyRR )
			RT_RRFromFrame();
		return;
	}
	rt.rrWritten = qfalse;
	rt.rrHdrWritten = qfalse;	// (each input is this frame's or none: r_rtShade turned off left the last HDR frame marked)
	rt.rrHitDistWritten = qfalse;
	rt.sceneLightKind = 0;
	RT_FinishDump();
	RT_FinishGeoDump();
	if ( !vk_rt_wants_depth() || !rt.sunPipe || !vk.depth.extract.image_view )
		return;
	if ( !rt.haveView && !rt.tlasReady )	// (not the main world view)
		return;
	VkCommandBuffer cmd = vk.cmd->command_buffer;
	const int f = vk.cmd_index;
	if ( !RT_FrameBuild( cmd ) || !RT_PrepareSet( f ) )
		return;
	const uint32_t w = MAX( glConfig.vidWidth / 2, 1 ), h = MAX( glConfig.vidHeight / 2, 1 );
	if ( !RT_EnsureScreen( w, h ) || !rt.frameUbo[f].ptr )
		return;

	// the output: the render scene's occlusion image when its capture traced (scene.frag reads the sun from its b next
	// frame), else the pass's own
	VkImage outImage = rt.mask.image;
	VkImageView outView = rt.mask.view;
	float sunDir[4] = { 0.0f, 0.0f, 1.0f, 0.0f }, sunCol[4] = { 1.0f, 1.0f, 1.0f, 0.0f };
	qboolean scene = vk_scene_rt_target( &outImage, &outView, sunDir, sunCol );
	if ( scene && rt.earlyMode ) {	// (before the capture: its occlusion image is rewritten after this; the sun in the mask alone)
		outImage = rt.mask.image;
		outView = rt.mask.view;
	}
	if ( !scene ) {
		outImage = rt.mask.image;
		outView = rt.mask.view;
		if ( VectorLength( tr.sunLight ) > 0.0f ) {	// a BSP map's q3gl2_sun / sky sun
			VectorCopy( tr.sunDirection, sunDir );
			VectorCopy( tr.sunLight, sunCol );
			sunDir[3] = 1.0f;
		} else
			sunDir[3] = 0.0f;
	}
	// r_rtGI and r_rtLights on a render scene: the traced diffuse light goes to scene.frag in linear light (its bounce
	// image, read next frame as the sun is), in the scene's own units: its sun, sky and ground ambient and its dynamic
	// lights' power, all after the exposure (the cache's fixed point holds about 0..16), the image back before it
	VkImage sceneLightImage = VK_NULL_HANDLE;
	VkImageView sceneLightView = VK_NULL_HANDLE;
	float skyAmb[4] = { 0.0f, 0.0f, 0.0f, 0.0f }, groundAmb[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	float exposure = 1.0f, dlPower = 1.0f, dlReach = 1.0f;
	const qboolean sceneLight = ( scene && vk_scene_rt_light( &sceneLightImage, &sceneLightView, skyAmb, groundAmb, &exposure, &dlPower, &dlReach ) )
		? qtrue : qfalse;
	// the scene's haze for r_rtShade's composite (binding 38 and the constants' haze; r_rtShade needs it)
	float hazeVals[11][4];
	VkImageView hazeView = VK_NULL_HANDLE;
	VkSampler hazeSampler = VK_NULL_HANDLE;
	const qboolean hazeOk = ( sceneLight && vk_scene_rt_haze( hazeVals, &hazeView, &hazeSampler ) ) ? qtrue : qfalse;
	if ( sceneLight ) {
		VectorScale( sunCol, exposure, sunCol );
		VectorScale( skyAmb, exposure, skyAmb );
		VectorScale( groundAmb, exposure, groundAmb );
	} else {	// a BSP map: its lightmaps hold the sun and the sky (and their bounce); the bounce takes the dynamic lights alone
		const float m = MAX( MAX( sunCol[0], sunCol[1] ), MAX( sunCol[2], 1e-4f ) );
		VectorScale( sunCol, 1.0f / m, sunCol );
	}
	const float sceneHasSun = sunDir[3];	// (the bounce's hits keep the sun with r_rtSun 0: that cvar is the shadows')
	if ( !r_rtSun->integer )
		sunDir[3] = 0.0f;

	// the frame's constants
	float proj[16], viewProj[16];
	Com_Memcpy( proj, backEnd.viewParms.projectionMatrix, sizeof( proj ) );
	proj[5] = -proj[5];
	myGlMultMatrix( backEnd.viewParms.world.modelViewMatrix, proj, viewProj );
	rtFrameUbo_t *u = (rtFrameUbo_t *)rt.frameUbo[f].ptr;
	Com_Memset( u, 0, sizeof( *u ) );
	VectorCopy( rt.viewOrigin, u->eye );
	u->eye[3] = (float)( rt.frame & 0xffffff );
	VectorCopy( rt.viewAxis[0], u->fwd );
	u->fwd[3] = rt.tanX;
	VectorScale( rt.viewAxis[1], -1.0f, u->right );	// (axis[1] is left)
	u->right[3] = rt.tanY;
	VectorCopy( rt.viewAxis[2], u->up );
	u->up[3] = tanf( DEG2RAD( Com_Clamp( 0.0f, 5.0f, r_rtSunRadius->value ) ) );
	VectorNormalize2( sunDir, u->sunDir );
	u->sunDir[3] = sunDir[3] > 0.5f ? 1.0f : 0.0f;
	VectorCopy( rt.prevEye, u->prevEye );
	u->prevEye[3] = ( rt.prevValid && !rt.gFresh ) ? 1.0f : 0.0f;
	VectorCopy( rt.prevFwd, u->prevFwd );
	Com_Memcpy( u->prevViewProj, rt.prevViewProj, sizeof( u->prevViewProj ) );
	u->size[0] = w;
	u->size[1] = h;
	u->size[2] = glConfig.vidWidth;
	u->size[3] = glConfig.vidHeight;
	// with Ray Reconstruction the raw rays go to the frame (it denoises them, guided by the G-buffer)
	const qboolean rr = vk_dlss_rr_running() && RT_EnsureGuides( glConfig.vidWidth, glConfig.vidHeight ) ? qtrue : qfalse;
	// r_rtLights on a render scene: its own lights are candidates too (their records and light grid; a placeholder buffer
	// stands in for each without them)
	VkBuffer sceneBufs[5];
	uint32_t numSceneLights = 0;
	float sceneLightScale = 1.0f, sceneTubes = 0.0f;
	const qboolean sceneLights = ( sceneLight && r_rtLights->integer && r_rtSceneLights->integer && rt.restirTemporalPipe
		&& vk_scene_rt_lights( sceneBufs, u->grid, u->gridDims, &numSceneLights, &sceneLightScale, &sceneTubes ) ) ? qtrue : qfalse;
	if ( sceneLights ) {
		u->sceneL[0] = (float)numSceneLights;
		u->sceneL[1] = sceneLightScale * exposure;
		u->sceneL[2] = sceneTubes;
	} else {
		for ( int i = 0; i < 5; i++ )
			sceneBufs[i] = rt.lightBuf[f].buf;
	}
	// r_rtLights: this view's lights (taken by the front end), their buffer and images
	const qboolean lights = ( r_rtLights->integer && ( !rt.lights.empty() || sceneLights ) && rt.restirTemporalPipe && rt.lightBuf[f].ptr
		&& RT_EnsureLights( w, h, glConfig.vidWidth, glConfig.vidHeight ) ) ? qtrue : qfalse;
	if ( r_rtDebug->integer == 10 && ( rt.frame & 63 ) == 0 )
	{
		ri.Printf( PRINT_ALL, "r_rtLights: %d lights (%s), eye %.0f %.0f %.0f\n", (int)rt.lights.size(), lights ? "traced" : "not traced",
			rt.viewOrigin[0], rt.viewOrigin[1], rt.viewOrigin[2] );
		for ( size_t i = 0; i < rt.lights.size() && i < 4; i++ ) {
			const rtLight_t &l = rt.lights[i];
			ri.Printf( PRINT_ALL, "  light %d: at %.0f %.0f %.0f radius %.0f colour %.2f %.2f %.2f segment %.0f %.0f %.0f\n", (int)i, l.pos[0], l.pos[1],
				l.pos[2], l.pos[3], l.color[0], l.color[1], l.color[2], l.axis[0], l.axis[1], l.axis[2] );
		}
	}
	if ( lights ) {
		const uint32_t n = (uint32_t)MIN( rt.lights.size(), (size_t)RT_MAX_LIGHTS );
		uint32_t head[4] = { n, MIN( rt.numSabers, n ), 0, 0 };	// (y: the sabers, first: rt_reflect.comp's blades)
		Com_Memcpy( rt.lightBuf[f].ptr, head, sizeof( head ) );
		rtLight_t *dst = (rtLight_t *)( (byte *)rt.lightBuf[f].ptr + 16 );
		Com_Memcpy( dst, rt.lights.data(), n * sizeof( rtLight_t ) );
		if ( sceneLight ) {	// as scene.frag lights a dlight: linear colour x r_sceneDlights, its falloff (color.w 1), its reach
			for ( uint32_t i = 0; i < n; i++ ) {
				for ( int k = 0; k < 3; k++ )
					dst[i].color[k] = powf( Com_Clamp( 0.0f, 1.0f, dst[i].color[k] ), 2.2f ) * dlPower * exposure;
				dst[i].color[3] = 1.0f;
				if ( dst[i].axis[3] < 0.5f )
					dst[i].pos[3] *= dlReach;
				else if ( dst[i].axis[3] > 1.0f )	// a saber: its dlight's radius x r_sceneDlightReach, as scene.frag lit it
					dst[i].pos[3] = MAX( dst[i].axis[3] * dlReach, 1.0f );
				if ( i < rt.numSabers )	// r_sceneSaberLight: its strength and its core's white
					Scene_SaberLightColor( dst[i].color );
			}
		}
		RT_LightChanges( rt.lights.data(), dst, n, u );
	} else
		RT_LightChanges( NULL, NULL, 0, u );
	// r_rtGI: a bounce ray a half-size texel, the hash grid
	// (r_rtShade's radiance cache is r_rtGI's hash grid: its buffers and bindings with either)
	const qboolean shadeEarly = ( r_rtShade->integer && sceneLight && rt.shadePipe ) ? qtrue : qfalse;
	const qboolean giOn = ( ( r_rtGI->integer || shadeEarly ) && rt.giPipe && rt.giResolvePipe && rt.giFilterPipe && rt.lightBuf[f].ptr
		&& RT_EnsureGI( w, h ) ) ? qtrue : qfalse;
	if ( giOn && rt.cacheUser != ( shadeEarly ? 2 : 1 ) ) {
		rt.cacheUser = shadeEarly ? 2 : 1;
		rt.giFresh = qtrue;	// (cleared below)
	}
	// r_rtShade: the full-resolution traced shading in place of the half-size passes' light (a render scene's)
	const qboolean shadeWanted = ( shadeEarly && giOn && hazeOk && rt.shadeTemporalPipe && rt.shadeFilterPipe && rt.shadeCompositePipe
		&& rt.cacheResolvePipe && rt.shadeSet[f] && rt.lightBuf[f].ptr ) ? qtrue : qfalse;
	const qboolean composite = ( ( lights || giOn || shadeWanted ) && RT_EnsureLights( w, h, glConfig.vidWidth, glConfig.vidHeight ) ) ? qtrue : qfalse;
	const qboolean shadeOn = ( shadeWanted && composite && RT_EnsureShade( glConfig.vidWidth, glConfig.vidHeight )
		&& RT_EnsureGuides( glConfig.vidWidth, glConfig.vidHeight ) ) ? qtrue : qfalse;
	if ( rt.earlyMode && !shadeOn )	// (vk_rt_shade_early: the frame's usual call does it all)
		return;
	if ( composite && !lights ) {	// (the bounce reads the light list too: empty)
		const uint32_t head[4] = { 0, 0, 0, 0 };
		Com_Memcpy( rt.lightBuf[f].ptr, head, sizeof( head ) );
	}
	VectorCopy( sunCol, u->sunCol );
	u->gi[0] = MAX( r_rtGIReach->value, 64.0f );
	u->gi[1] = 4.0f;	// the hash grid's finest cells (units; about 1/48 of the distance from the eye past 192 units)
	u->gi[2] = sceneLight ? 1.0f : 0.0f;	// 1: the scene's units (the sun and sky at the hits and misses, diffuse / pi)
	u->gi[3] = sceneHasSun > 0.5f ? 1.0f : 0.0f;	// the scene has a sun (r_rtSun 0 leaves it to the bounce)
	VectorCopy( skyAmb, u->skyAmb );
	VectorCopy( groundAmb, u->groundAmb );
	// (+4: the scene's own lights traced, scene.frag leaves their diffuse to the bounce image)
	const int sceneKind = ( composite && sceneLight && !shadeOn ) ? ( giOn ? 1 : 2 ) + ( ( lights && sceneLights ) ? 4 : 0 ) : 0;
	u->opts[0] = scene ? 1.0f : 0.0f;
	u->opts[1] = rr ? 1.0f : Com_Clamp( 0.02f, 1.0f, r_rtSunBlend->value );
	u->opts[2] = 12.0f;
	u->opts[3] = ( r_rtSunFilter->integer && !rr ) ? 1.0f : 0.0f;

	// set 1
	const uint32_t cur = rt.histIndex ^ 1u, prev = rt.histIndex;
	VkDescriptorImageInfo ii[7];
	ii[0].sampler = rt.nearest;
	ii[0].imageView = vk.depth.extract.image_view;
	ii[0].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
	const VkImageView views[6] = { rt.gNormal.view, rt.gAlbedo.view, rt.sunRaw.view, rt.sunHist[cur].view, rt.sunHist[prev].view, outView };
	for ( int i = 0; i < 6; i++ ) {
		ii[i + 1].sampler = VK_NULL_HANDLE;
		ii[i + 1].imageView = views[i];
		ii[i + 1].imageLayout = VK_IMAGE_LAYOUT_GENERAL;
	}
	VkDescriptorBufferInfo bi = { rt.frameUbo[f].buf, 0, sizeof( rtFrameUbo_t ) };
	VkDescriptorImageInfo gi[4];
	const VkImageView guideViews[4] = { rt.rrDiffuse.view, rt.rrSpecular.view, rt.rrNormal.view, rt.rrHitDist.view };
	for ( int i = 0; i < 4; i++ ) {
		gi[i].sampler = VK_NULL_HANDLE;
		gi[i].imageView = guideViews[i];
		gi[i].imageLayout = VK_IMAGE_LAYOUT_GENERAL;
	}
	// (8..10: the guides, only rt_rrguide.comp reads them; 11..16 r_rtLights', only its passes)
	VkWriteDescriptorSet wr[RT_PASS_BINDINGS + 8];
	uint32_t numWrites = 8;
	Com_Memset( wr, 0, sizeof( wr ) );
	if ( rr || shadeOn ) {	// (rt_shade.comp writes them itself)
		for ( uint32_t i = 8; i < 12; i++ ) {	// (the fourth: binding 39, the hit distance)
			wr[numWrites].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
			wr[numWrites].dstSet = rt.passSet[f];
			wr[numWrites].dstBinding = i < 11 ? i : 39;
			wr[numWrites].descriptorCount = 1;
			wr[numWrites].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
			wr[numWrites].pImageInfo = &gi[i - 8];
			numWrites++;
		}
	}
	VkDescriptorBufferInfo lb = { rt.lightBuf[f].buf, 0, VK_WHOLE_SIZE };
	VkDescriptorImageInfo li[5];
	if ( composite ) {
		const VkImageView lv[5] = { rt.resv[cur].view, rt.resv[prev].view, rt.lightOut.view, vk.color_image_view, rt.composite.view };
		for ( int i = 0; i < 5; i++ ) {
			li[i].sampler = i == 3 ? rt.nearest : VK_NULL_HANDLE;
			li[i].imageView = lv[i];
			li[i].imageLayout = i == 3 ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_GENERAL;
		}
		for ( uint32_t i = 11; i < 17; i++ ) {
			VkWriteDescriptorSet &w0 = wr[numWrites++];
			w0.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
			w0.dstSet = rt.passSet[f];
			w0.dstBinding = i;
			w0.descriptorCount = 1;
			w0.descriptorType = i == 11 ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER : i == 15 ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
			if ( i == 11 )
				w0.pBufferInfo = &lb;
			else
				w0.pImageInfo = &li[i - 12];
		}
	} else {	// (rt_gview.comp reads 14 and 20: the mask stands in)
		li[2].sampler = VK_NULL_HANDLE;
		li[2].imageView = rt.mask.view;
		li[2].imageLayout = VK_IMAGE_LAYOUT_GENERAL;
		for ( uint32_t b = 14; b <= 20; b += 6 ) {
			VkWriteDescriptorSet &w0 = wr[numWrites++];
			w0.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
			w0.dstSet = rt.passSet[f];
			w0.dstBinding = b;
			w0.descriptorCount = 1;
			w0.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
			w0.pImageInfo = &li[2];
		}
	}
	// 17..23: r_rtGI's (the composite reads 20: the lights' irradiance stands in without it)
	VkDescriptorImageInfo gii[4];
	VkDescriptorBufferInfo gbi[3] = { { rt.cacheKeys.buf, 0, VK_WHOLE_SIZE }, { rt.cacheAccum.buf, 0, VK_WHOLE_SIZE }, { rt.cacheValue.buf, 0, VK_WHOLE_SIZE } };
	if ( giOn || composite ) {
		const VkImageView gv[4] = { rt.giRaw.view, rt.giHist[cur].view, rt.giHist[prev].view, rt.giOut.view };
		for ( int i = 0; i < 4; i++ ) {
			gii[i].sampler = VK_NULL_HANDLE;
			gii[i].imageView = giOn ? gv[i] : rt.lightOut.view;
			gii[i].imageLayout = VK_IMAGE_LAYOUT_GENERAL;
		}
		for ( uint32_t i = giOn ? 17 : 20; i < ( giOn ? 24u : 21u ); i++ ) {
			VkWriteDescriptorSet &w0 = wr[numWrites++];
			w0.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
			w0.dstSet = rt.passSet[f];
			w0.dstBinding = i;
			w0.descriptorCount = 1;
			w0.descriptorType = i >= 21 ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
			if ( i >= 21 )
				w0.pBufferInfo = &gbi[i - 21];
			else
				w0.pImageInfo = &gii[i - 17];
		}
	}
	// 25..29: the render scene's lights (every pass that reads the light list declares them)
	VkDescriptorBufferInfo sbi[5];
	for ( int i = 0; i < 5; i++ ) {
		sbi[i].buffer = sceneBufs[i];
		sbi[i].offset = 0;
		sbi[i].range = VK_WHOLE_SIZE;
		VkWriteDescriptorSet &w0 = wr[numWrites++];
		w0.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		w0.dstSet = rt.passSet[f];
		w0.dstBinding = 25 + i;
		w0.descriptorCount = 1;
		w0.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
		w0.pBufferInfo = &sbi[i];
	}
	// 30..32: r_rtReflectRough's (rt_reflect.comp) the render scene's reflection images and last frame's occlusion image
	VkImageView reflCur = VK_NULL_HANDLE, reflPrev = VK_NULL_HANDLE, aoPrev = VK_NULL_HANDLE;
	float emissiveScale = 1.0f;
	// (it reads the light list and the bounce cache: with r_rtGI and the composite's bindings written)
	const qboolean reflectOn = ( sceneLight && composite && giOn && vk_rt_reflect_glossy() > 0.0f && rt.reflectPipe
		&& vk_scene_rt_reflect( &reflCur, &reflPrev, &aoPrev, &emissiveScale ) ) ? qtrue : qfalse;
	// r_rtWaterReflect: r_rtShade's (early) passes run before this frame's capture: the water's pass then runs after the
	// scene's reflection pass in it (vk_rt_water_pass), with its images (this frame's reflection and occlusion images,
	// last frame's reflection) in the same bindings, written now
	VkImageView waterCur = VK_NULL_HANDLE, waterPrev = VK_NULL_HANDLE, waterAo = VK_NULL_HANDLE;
	float waterBand[2] = { 0.0f, 0.0f };
	const qboolean waterOn = ( !reflectOn && shadeOn && rt.earlyMode && rt.reflectPipe && vk_rt_water_reflect()
		&& vk_scene_rt_water( &waterCur, &waterPrev, &waterAo, waterBand ) ) ? qtrue : qfalse;
	rt.waterFrame = 0;
	if ( waterOn ) {
		rt.waterFrame = rt.frame + 1u;
		rt.waterPush[0] = waterBand[0];
		rt.waterPush[1] = 1.0f / exposure;
		rt.waterPush[2] = rt.prevValid ? 3.0f : 2.0f;	// (2 the water's mode, 3 with last frame's image valid)
		rt.waterPush[3] = waterBand[1];
	}
	VkDescriptorImageInfo rfi[3];
	if ( reflectOn || waterOn ) {
		const VkImageView rv[3] = { reflectOn ? reflCur : waterCur, reflectOn ? reflPrev : waterPrev, reflectOn ? aoPrev : waterAo };
		for ( int i = 0; i < 3; i++ ) {
			rfi[i].sampler = VK_NULL_HANDLE;
			rfi[i].imageView = rv[i];
			rfi[i].imageLayout = VK_IMAGE_LAYOUT_GENERAL;
			VkWriteDescriptorSet &w0 = wr[numWrites++];
			w0.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
			w0.dstSet = rt.passSet[f];
			w0.dstBinding = 30 + i;
			w0.descriptorCount = 1;
			w0.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
			w0.pImageInfo = &rfi[i];
		}
	}
	// 33: r_rtReference's mean (rt_reference.comp, over the composite: a render scene's), restarted when the view moves
	qboolean refOn = ( r_rtReference->integer && sceneLight && composite && rt.refPipe ) ? qtrue : qfalse;
	// r_rtAccum: r_rtShade's frames averaged in the same image (not with the reference on)
	const int shadeAccum = ( shadeOn && !refOn ) ? (int)Com_Clamp( 0.0f, 3.0f, (float)r_rtAccum->integer ) : 0;
	qboolean accumOn = ( refOn || shadeAccum ) ? qtrue : qfalse;
	qboolean refFresh = qfalse;
	VkDescriptorImageInfo rai;
	if ( accumOn && ( !rt.refAccum.image || rt.refW != (uint32_t)glConfig.vidWidth || rt.refH != (uint32_t)glConfig.vidHeight ) ) {
		if ( rt.refAccum.image ) {	// (a frame in flight may still read the old one)
			qvkDeviceWaitIdle( vk.device );
			RT_DestroyImage( &rt.refAccum );
		}
		rt.refW = rt.refH = 0;
		if ( RT_CreateImage( &rt.refAccum, glConfig.vidWidth, glConfig.vidHeight, VK_FORMAT_R32G32B32A32_SFLOAT, "rt reference" ) ) {
			rt.refW = glConfig.vidWidth;
			rt.refH = glConfig.vidHeight;
			refFresh = qtrue;
		} else {
			RT_DestroyImage( &rt.refAccum );
			refOn = accumOn = qfalse;
		}
	}
	if ( accumOn ) {
		const int mod = r_rtReference->modificationCount + r_rtReferenceBounces->modificationCount + r_rtAccum->modificationCount + r_rtProbeGrid->modificationCount
			+ r_rtShade->modificationCount + r_rtShadeBounces->modificationCount + r_rtShadeDI->modificationCount + r_rtShadeCache->modificationCount + r_rtShadePSR->modificationCount + r_rtShadeChecker->modificationCount;
		if ( refFresh || rt.refMod != mod || ( r_rtReference->integer != 3 && ( !VectorCompare( rt.refEye, rt.viewOrigin )
			|| !VectorCompare( rt.refAxis[0], rt.viewAxis[0] ) || !VectorCompare( rt.refAxis[1], rt.viewAxis[1] )
			|| !VectorCompare( rt.refAxis[2], rt.viewAxis[2] ) ) ) )
			rt.refPaths = 0;
		rt.refMod = mod;
		VectorCopy( rt.viewOrigin, rt.refEye );
		for ( int i = 0; i < 3; i++ )
			VectorCopy( rt.viewAxis[i], rt.refAxis[i] );
		rai.sampler = VK_NULL_HANDLE;
		rai.imageView = rt.refAccum.view;
		rai.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
		VkWriteDescriptorSet &w0 = wr[numWrites++];
		w0.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		w0.dstSet = rt.passSet[f];
		w0.dstBinding = 33;
		w0.descriptorCount = 1;
		w0.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
		w0.pImageInfo = &rai;
	} else if ( shadeOn && rt.sAccumStub.view ) {	// (rt_shade_composite.comp declares 33 though it reads it only accumulating)
		rai.sampler = VK_NULL_HANDLE;
		rai.imageView = rt.sAccumStub.view;
		rai.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
		VkWriteDescriptorSet &w0 = wr[numWrites++];
		w0.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		w0.dstSet = rt.passSet[f];
		w0.dstBinding = 33;
		w0.descriptorCount = 1;
		w0.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
		w0.pImageInfo = &rai;
	}
	// 34..37: the emissive triangles (rt_emissive.glsl): made after a scene's load (built below), else zeros
	if ( rt.emisDirty && rt.numEmisTris && !rt.emisTris.buf && rt.emisBuildPipe && rt.emisScanPipe ) {
		const uint32_t n = rt.numEmisTris, ni = (uint32_t)rt.emisInstFirst.size(), ng = (uint32_t)rt.emisGeomOff.size();
		std::vector<uint32_t> src( 4 + n * 4 );
		src[0] = n; src[1] = ni; src[2] = ng; src[3] = ni + ng;
		Com_Memcpy( src.data() + 4, rt.emisList.data(), n * 16 );
		std::vector<uint32_t> aux( ni + ng + rt.emisXform.size() );
		Com_Memcpy( aux.data(), rt.emisInstFirst.data(), ni * 4 );
		Com_Memcpy( aux.data() + ni, rt.emisGeomOff.data(), ng * 4 );
		Com_Memcpy( aux.data() + ni + ng, rt.emisXform.data(), rt.emisXform.size() * 4 );
		if ( !RT_StaticBuffer( &rt.emisSrc, src.data(), src.size() * 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "rt emissive list" )
			|| !RT_StaticBuffer( &rt.emisMap, aux.data(), aux.size() * 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "rt emissive aux" )
			|| !RT_CreateBuffer( &rt.emisTris, (VkDeviceSize)n * 64, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, qfalse, "rt emissive triangles" )
			|| !RT_CreateBuffer( &rt.emisCdf, 16 + (VkDeviceSize)n * 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, qfalse, "rt emissive cdf" ) ) {
			RT_DestroyBuffer( &rt.emisSrc );
			RT_DestroyBuffer( &rt.emisMap );
			RT_DestroyBuffer( &rt.emisTris );
			RT_DestroyBuffer( &rt.emisCdf );
			rt.emisDirty = qfalse;
		}
	}
	const qboolean emisReady = ( rt.emisTris.buf && rt.emisCdf.buf && rt.emisSrc.buf && rt.emisMap.buf ) ? qtrue : qfalse;
	VkDescriptorBufferInfo ebi[4];
	{
		const VkBuffer eb[4] = { emisReady ? rt.emisSrc.buf : rt.emisNone.buf, emisReady ? rt.emisMap.buf : rt.emisNone.buf,
			emisReady ? rt.emisTris.buf : rt.emisNone.buf, emisReady ? rt.emisCdf.buf : rt.emisNone.buf };
		for ( int i = 0; i < 4; i++ ) {
			ebi[i].buffer = eb[i];
			ebi[i].offset = 0;
			ebi[i].range = VK_WHOLE_SIZE;
			VkWriteDescriptorSet &w0 = wr[numWrites++];
			w0.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
			w0.dstSet = rt.passSet[f];
			w0.dstBinding = 34 + i;
			w0.descriptorCount = 1;
			w0.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
			w0.pBufferInfo = &ebi[i];
		}
	}
	// the emissive materials' light at the rays' hits (rt_material.glsl), after the exposure as the rest
	u->sceneL[3] = sceneLight ? emissiveScale * exposure : 0.0f;
	// 38: the scene's haze light volume, and its haze in the constants, for r_rtShade's composite (scene.frag's throughHaze)
	VkDescriptorImageInfo hzi;
	{
		if ( hazeOk ) {
			Com_Memcpy( u->haze, hazeVals, sizeof( u->haze ) );
			hzi.sampler = hazeSampler;
			hzi.imageView = hazeView;
			hzi.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
			VkWriteDescriptorSet &w0 = wr[numWrites++];
			w0.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
			w0.dstSet = rt.passSet[f];
			w0.dstBinding = 38;
			w0.descriptorCount = 1;
			w0.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
			w0.pImageInfo = &hzi;
		} else
			Com_Memset( u->haze, 0, sizeof( u->haze ) );
		// the scene lights' shadow rays (rt_restir.glsl rtLightEnd): r_rtSceneShadows' rule, r_rtSceneShadowGap
		u->haze[10][1] = (float)r_rtSceneShadows->integer;
		u->haze[10][2] = MAX( r_rtSceneShadowGap->value, 0.0f );
	}
	// 24: the render scene's bounce image (the composite writes the traced diffuse light there), else the composite's
	// own image stands in (not written)
	VkDescriptorImageInfo sli;
	if ( composite ) {
		sli.sampler = VK_NULL_HANDLE;
		sli.imageView = sceneKind ? sceneLightView : rt.lightOut.view;
		sli.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
		VkWriteDescriptorSet &w0 = wr[numWrites++];
		w0.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		w0.dstSet = rt.passSet[f];
		w0.dstBinding = 24;
		w0.descriptorCount = 1;
		w0.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
		w0.pImageInfo = &sli;
	}
	for ( int i = 0; i < 8; i++ ) {
		wr[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		wr[i].dstSet = rt.passSet[f];
		wr[i].dstBinding = i;
		wr[i].descriptorCount = 1;
		wr[i].descriptorType = i == 0 ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : i == 7 ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
		if ( i == 7 )
			wr[i].pBufferInfo = &bi;
		else
			wr[i].pImageInfo = &ii[i];
	}
	qvkUpdateDescriptorSets( vk.device, numWrites, wr, 0, NULL );

	// the images to GENERAL when new (the mask and the scene's occlusion image already are); the depth extract, the TLAS
	// and the scene's trace (its occlusion image) before the rays
	if ( giOn && rt.giFresh ) {
		const VkImage imgs[4] = { rt.giRaw.image, rt.giHist[0].image, rt.giHist[1].image, rt.giOut.image };
		for ( int i = 0; i < 4; i++ )
			RT_ImageBarrier( cmd, imgs[i], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, 0, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT,
				VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT );
		rt.cmdFillBuffer( cmd, rt.cacheKeys.buf, 0, VK_WHOLE_SIZE, 0 );
		rt.cmdFillBuffer( cmd, rt.cacheAccum.buf, 0, VK_WHOLE_SIZE, 0 );
		rt.cmdFillBuffer( cmd, rt.cacheValue.buf, 0, VK_WHOLE_SIZE, 0 );
		VkMemoryBarrier fb;
		Com_Memset( &fb, 0, sizeof( fb ) );
		fb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
		fb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
		fb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
		qvkCmdPipelineBarrier( cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &fb, 0, NULL, 0, NULL );
		rt.giFresh = qfalse;
	}
	if ( composite && rt.lightsFresh ) {
		const VkImage imgs[4] = { rt.resv[0].image, rt.resv[1].image, rt.lightOut.image, rt.composite.image };
		for ( int i = 0; i < 4; i++ )
			RT_ImageBarrier( cmd, imgs[i], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, 0, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT,
				VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT );
		rt.lightsFresh = qfalse;
	}
	if ( ( rr || shadeOn ) && rt.rrFresh ) {
		const VkImage imgs[5] = { rt.rrDiffuse.image, rt.rrSpecular.image, rt.rrNormal.image, rt.rrColor.image, rt.rrHitDist.image };
		for ( int i = 0; i < 5; i++ )
			RT_ImageBarrier( cmd, imgs[i], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, 0, VK_ACCESS_SHADER_WRITE_BIT,
				VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT );
		rt.rrFresh = qfalse;
	}
	if ( rt.gFresh ) {
		const VkImage imgs[6] = { rt.gNormal.image, rt.gAlbedo.image, rt.sunRaw.image, rt.sunHist[0].image, rt.sunHist[1].image, rt.mask.image };
		for ( int i = 0; i < 6; i++ )
			RT_ImageBarrier( cmd, imgs[i], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, 0, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT,
				VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT );
	}
	VkMemoryBarrier mb;
	Com_Memset( &mb, 0, sizeof( mb ) );
	mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
	mb.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
	mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR;
	qvkCmdPipelineBarrier( cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
		VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0, NULL, 0, NULL );

	const VkDescriptorSet sets[2] = { rt.set[f], rt.passSet[f] };
	const uint32_t gx = ( w + 7 ) / 8, gy = ( h + 7 ) / 8;
	mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
	mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
	if ( emisReady && rt.emisDirty ) {	// the emissive triangles' records and CDF, once
		qvkCmdBindDescriptorSets( cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rt.passLayout, 0, 2, sets, 0, NULL );
		qvkCmdBindPipeline( cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rt.emisBuildPipe );
		qvkCmdDispatch( cmd, ( rt.numEmisTris + 63 ) / 64, 1, 1 );
		qvkCmdPipelineBarrier( cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0, NULL, 0, NULL );
		qvkCmdBindPipeline( cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rt.emisScanPipe );
		qvkCmdDispatch( cmd, 1, 1, 1 );
		qvkCmdPipelineBarrier( cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0, NULL, 0, NULL );
		rt.emisDirty = qfalse;
	}

	const qboolean timed = vk_gputime_section_begin( "rt sun" );
	qvkCmdBindDescriptorSets( cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rt.passLayout, 0, 2, sets, 0, NULL );
	qvkCmdBindPipeline( cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rt.sunPipe );
	qvkCmdDispatch( cmd, gx, gy, 1 );
	vk_gputime_section_end( timed );

	const qboolean timedF = vk_gputime_section_begin( "rt sun filter" );
	qvkCmdPipelineBarrier( cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0, NULL, 0, NULL );
	qvkCmdBindPipeline( cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rt.sunTemporalPipe );
	qvkCmdDispatch( cmd, gx, gy, 1 );
	qvkCmdPipelineBarrier( cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0, NULL, 0, NULL );
	qvkCmdBindPipeline( cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rt.sunFilterPipe );
	qvkCmdDispatch( cmd, gx, gy, 1 );
	if ( scene && rt.maskSet && !rt.earlyMode ) {	// (the render scene's occlusion image got the sun: the lit shaders' copy in the mask)
		RT_ImageBarrier( cmd, outImage, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
			VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT );
		RT_ImageBarrier( cmd, rt.mask.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL, VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
			VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT );
		VkImageCopy ic;
		Com_Memset( &ic, 0, sizeof( ic ) );
		ic.srcSubresource.aspectMask = ic.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
		ic.srcSubresource.layerCount = ic.dstSubresource.layerCount = 1;
		ic.extent.width = w;
		ic.extent.height = h;
		ic.extent.depth = 1;
		qvkCmdCopyImage( cmd, outImage, VK_IMAGE_LAYOUT_GENERAL, rt.mask.image, VK_IMAGE_LAYOUT_GENERAL, 1, &ic );
		RT_ImageBarrier( cmd, rt.mask.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL, VK_ACCESS_TRANSFER_WRITE_BIT,
			VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
			VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT );
		RT_ImageBarrier( cmd, outImage, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL, VK_ACCESS_TRANSFER_READ_BIT,
			VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
			VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT );
	}
	vk_gputime_section_end( timedF );
	if ( lights && !shadeOn ) {	// ReSTIR DI: candidates and last frame's reservoirs, the neighbours' and the shading
		const qboolean timedL = vk_gputime_section_begin( "rt lights" );
		qvkCmdPipelineBarrier( cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0, NULL, 0, NULL );
		qvkCmdBindPipeline( cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rt.restirTemporalPipe );
		qvkCmdDispatch( cmd, gx, gy, 1 );
		qvkCmdPipelineBarrier( cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0, NULL, 0, NULL );
		qvkCmdBindPipeline( cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rt.restirSpatialPipe );
		qvkCmdDispatch( cmd, gx, gy, 1 );
		vk_gputime_section_end( timedL );
	}
	if ( giOn && !shadeOn ) {	// the bounce: the cache's resolve, the rays, settled and filtered
		const qboolean timedG = vk_gputime_section_begin( "rt gi" );
		qvkCmdPipelineBarrier( cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0, NULL, 0, NULL );
		qvkCmdBindPipeline( cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rt.giResolvePipe );
		qvkCmdDispatch( cmd, RT_CACHE_ENTRIES / 64, 1, 1 );
		qvkCmdPipelineBarrier( cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0, NULL, 0, NULL );
		qvkCmdBindPipeline( cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rt.giPipe );
		qvkCmdDispatch( cmd, gx, gy, 1 );
		for ( uint32_t mode = 0; mode < 2; mode++ ) {
			const uint32_t push[4] = { mode, (uint32_t)( Com_Clamp( 0.0f, 10.0f, r_rtGIClamp->value ) * 100.0f + 0.5f ), 0, 0 };
			qvkCmdPipelineBarrier( cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0, NULL, 0, NULL );
			qvkCmdPushConstants( cmd, rt.passLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof( push ), push );
			qvkCmdBindPipeline( cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rt.giFilterPipe );
			qvkCmdDispatch( cmd, gx, gy, 1 );
		}
		vk_gputime_section_end( timedG );
	}
	if ( reflectOn && !shadeOn ) {	// r_rtReflectRough: the glossy surfaces' reflections into the scene's reflection image
		const qboolean timedR = vk_gputime_section_begin( "rt reflect" );
		qvkCmdPipelineBarrier( cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0, NULL, 0, NULL );
		const float push[4] = { vk_rt_reflect_glossy(), 1.0f / exposure, rt.prevValid ? 1.0f : 0.0f, 0.0f };
		qvkCmdPushConstants( cmd, rt.passLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof( push ), push );
		qvkCmdBindPipeline( cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rt.reflectPipe );
		qvkCmdDispatch( cmd, gx, gy, 1 );
		vk_gputime_section_end( timedR );
	}
	if ( composite ) {	// albedo x the traced light, added over the frame
		const qboolean timedL = shadeOn ? qfalse : vk_gputime_section_begin( "rt composite" );	// (r_rtShade times its own passes)
		qvkCmdPipelineBarrier( cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0, NULL, 0, NULL );
		// x the lights' irradiance to light (diffuse / pi in the scene's units; on a BSP map x pi, as gen_frag scales its
		// lights: the q3 dlight's colour is the irradiance / pi), y the bounce's (x pi on a BSP map likewise: its hits are
		// lit by the same lights), z the render scene's bounce image written (1 the ambient's stand-in, 2 the lights
		// alone), w back to before the exposure
		const float push[4] = { lights ? MAX( r_rtLightScale->value, 0.0f ) * ( sceneLight ? 1.0f / (float)M_PI : (float)M_PI ) : 0.0f,
			giOn ? MAX( r_rtGIScale->value, 0.0f ) * ( sceneLight ? 1.0f : (float)M_PI ) : 0.0f, (float)sceneKind, 1.0f / exposure };
		if ( shadeOn ) {
			RT_ShadePasses( cmd, f, rr, shadeAccum, refFresh );
			if ( rt.earlyMode ) {
				rt.earlyShaded = qtrue;
				rt.earlyRR = rr;
			}
		}
		else {
			qvkCmdPushConstants( cmd, rt.passLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof( push ), push );
			qvkCmdBindPipeline( cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rt.lightsCompositePipe );
			qvkCmdDispatch( cmd, ( glConfig.vidWidth + 7 ) / 8, ( glConfig.vidHeight + 7 ) / 8, 1 );
		}
		if ( refOn ) {	// r_rtReference: its mean in the composite's place
			const qboolean timedRef = vk_gputime_section_begin( "rt reference" );
			qvkCmdBindDescriptorSets( cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rt.passLayout, 0, 2, sets, 0, NULL );
			if ( refFresh )
				RT_ImageBarrier( cmd, rt.refAccum.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, 0, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT,
					VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT );
			qvkCmdPipelineBarrier( cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0, NULL, 0, NULL );
			float tone[3];
			vk_scene_rt_tone( tone );
			const int bounces = (int)Com_Clamp( 1.0f, 16.0f, (float)r_rtReferenceBounces->integer );
			float rp[8] = { tone[0] + ( r_rtReference->integer == 2 ? 10.0f : 0.0f ) + 100.0f * bounces, tone[1], tone[2], (float)rt.refPaths, 0, 0, 0, 0 };
			if ( r_rtReference->integer == 3 ) {	// the probe bake (rt_reference.comp probeMain): r_rtProbeGrid
				float g[7] = { 0, 0, 0, 32, 1, 1, 1 };
				sscanf( r_rtProbeGrid->string, "%f %f %f %f %f %f %f", &g[0], &g[1], &g[2], &g[3], &g[4], &g[5], &g[6] );
				const int nx = (int)Com_Clamp( 1, 255, g[4] ), ny = (int)Com_Clamp( 1, 255, g[5] ), nz = (int)Com_Clamp( 1, 255, g[6] );
				rp[0] = -(float)bounces;
				rp[1] = 1.0f / MAX( exposure, 1e-6f );
				rp[2] = (float)( nx + 256 * ny + 65536 * nz );
				rp[4] = g[0]; rp[5] = g[1]; rp[6] = g[2]; rp[7] = MAX( g[3], 1.0f );
				if ( ( rt.refPaths & 63 ) == 0 && (size_t)nx * ny * nz * 8 > (size_t)rt.refW * rt.refH )
					ri.Printf( PRINT_WARNING, "r_rtProbeGrid: %i points need %i texels, the image has %u\n", nx * ny * nz, nx * ny * nz * 8, rt.refW * rt.refH );
			}
			qvkCmdPushConstants( cmd, rt.passLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof( rp ), rp );
			qvkCmdBindPipeline( cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rt.refPipe );
			qvkCmdDispatch( cmd, ( glConfig.vidWidth + 7 ) / 8, ( glConfig.vidHeight + 7 ) / 8, 1 );
			rt.refPaths++;
			if ( ( rt.refPaths & 255 ) == 0 )
				ri.Printf( PRINT_ALL, "r_rtReference: %u paths a pixel\n", rt.refPaths );
			vk_gputime_section_end( timedRef );
		}
		if ( accumOn && rt.dumpName[0] && !rt.dumpPending ) {	// rt_dumpAccum: the mean to a host buffer (written next frame)
			const VkDeviceSize bytes = (VkDeviceSize)rt.refW * rt.refH * 16;
			if ( rt.dumpBuf.size < bytes ) {
				RT_DestroyBuffer( &rt.dumpBuf );
				RT_CreateBuffer( &rt.dumpBuf, bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, qtrue, "rt accum dump" );
			}
			if ( rt.dumpBuf.ptr ) {
				RT_ImageBarrier( cmd, rt.refAccum.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL, VK_ACCESS_SHADER_WRITE_BIT,
					VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT );
				VkBufferImageCopy region;
				Com_Memset( &region, 0, sizeof( region ) );
				region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
				region.imageSubresource.layerCount = 1;
				region.imageExtent.width = rt.refW;
				region.imageExtent.height = rt.refH;
				region.imageExtent.depth = 1;
				qvkCmdCopyImageToBuffer( cmd, rt.refAccum.image, VK_IMAGE_LAYOUT_GENERAL, rt.dumpBuf.buf, 1, &region );
				RT_ImageBarrier( cmd, rt.refAccum.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL, VK_ACCESS_TRANSFER_READ_BIT,
					VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT );
				rt.dumpPending = qtrue;
			}
		}
		// the composite over the frame's colour image (as r_rtDebug's view); composed early, scene.frag takes it instead
		if ( rt.earlyMode && rt.earlyShaded ) {
			qvkCmdPipelineBarrier( cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 1, &mb, 0, NULL, 0, NULL );
			vk_gputime_section_end( timedL );
		} else {
		RT_ImageBarrier( cmd, vk.color_image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
			VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
			VK_PIPELINE_STAGE_TRANSFER_BIT );
		RT_ImageBarrier( cmd, rt.composite.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_SHADER_WRITE_BIT,
			VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT );
		VkImageBlit blit;
		Com_Memset( &blit, 0, sizeof( blit ) );
		blit.srcSubresource.aspectMask = blit.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
		blit.srcSubresource.layerCount = blit.dstSubresource.layerCount = 1;
		blit.srcOffsets[1].x = blit.dstOffsets[1].x = glConfig.vidWidth;
		blit.srcOffsets[1].y = blit.dstOffsets[1].y = glConfig.vidHeight;
		blit.srcOffsets[1].z = blit.dstOffsets[1].z = 1;
		qvkCmdBlitImage( cmd, rt.composite.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, vk.color_image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_NEAREST );
		RT_ImageBarrier( cmd, rt.composite.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL, VK_ACCESS_TRANSFER_READ_BIT,
			VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT );
		RT_ImageBarrier( cmd, vk.color_image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT,
			VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
			VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT );
		vk_gputime_section_end( timedL );
		}
	}
	if ( rr && shadeOn ) {	// (rt_shade.comp wrote the guides, the hit distance too)
		rt.rrWritten = qtrue;
		rt.rrHitDistWritten = qtrue;
	}
	else if ( rr ) {	// Ray Reconstruction's guides (read by NGX after the frame's lit pass)
		qvkCmdBindDescriptorSets( cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rt.passLayout, 0, 2, sets, 0, NULL );
		qvkCmdBindPipeline( cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rt.rrGuidePipe );
		qvkCmdDispatch( cmd, ( glConfig.vidWidth + 7 ) / 8, ( glConfig.vidHeight + 7 ) / 8, 1 );
		rt.rrWritten = qtrue;
	}
	// for the next frame's fragments (scene.frag) and r_rtDebug's view
	qvkCmdPipelineBarrier( cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
		0, 1, &mb, 0, NULL, 0, NULL );

	Com_Memcpy( rt.prevViewProj, viewProj, sizeof( viewProj ) );
	VectorCopy( rt.viewOrigin, rt.prevEye );
	VectorCopy( rt.viewAxis[0], rt.prevFwd );
	rt.prevValid = qtrue;
	rt.gFresh = qfalse;
	rt.histIndex = cur;
	rt.sceneLightKind = sceneKind;
	rt.maskSun = ( u->sunDir[3] > 0.5f && rt.maskSet ) ? qtrue : qfalse;	// (vk_rt_end_frame hands it to the next frame)
	Com_Memcpy( rt.maskViewProj, viewProj, sizeof( viewProj ) );
	VectorCopy( rt.viewOrigin, rt.maskEye );
	VectorCopy( rt.viewAxis[0], rt.maskFwd );
	rt.passesRan = qtrue;
}

// r_rtShadeEarly: the composite image the render scene's draw sets take at a slot's start (binding 43), null when the
// early passes are off
VkImageView vk_rt_shade_view( void )
{
	return ( rt.ready && r_rtShade->integer && r_rtShadeEarly->integer && rt.composite.view ) ? rt.composite.view : VK_NULL_HANDLE;
}

// last frame's early passes put the traced sun in the mask alone (the render scene's occlusion image has none of it)
// the render scene's capture (vk_scene_post.cpp): the screen passes still to run this frame, which write its occlusion
// image (the sun's filter, with r_rtSun 0 too); after r_rtShadeEarly's passes they do not run again (the mask alone)
qboolean vk_rt_passes_after_capture( void )
{
	return ( vk_rt_wants_depth() && !rt.earlyRan ) ? qtrue : qfalse;
}

qboolean vk_rt_early_last( void )
{
	return rt.earlyLast;
}

// r_rtShadeEarly (RB_DrawSurfs, inside the main render pass after the depth prepass, the main world view): this frame's
// TLAS and r_rtShade's passes now, from the prepass's depth (depthReady: RB_CharOcclusion took the extract), the
// composite left for the lit pass (scene.frag takes it on the opaque world: vk_scene_rt_shade_on), so the blended
// passes draw over the traced light; the pass resumed in main_reload. qtrue when it ended and resumed the pass. With
// Ray Reconstruction the lit pass takes the raw light and RR's input is the finished frame (RT_RRFromFrame). Off (the
// usual call after the frame) with r_rtReference, r_rtAccum and r_rtDebug (the caller checks the main world view)
qboolean vk_rt_shade_early( const drawSurf_t *surfs, int numSurfs, qboolean depthReady )
{
	rt.earlyShaded = qfalse;
	if ( !rt.ready || rt.earlyRan || rt.viewTaken || !r_rtShadeEarly->integer || !r_rtShade->integer
		|| r_rtReference->integer || r_rtAccum->integer || r_rtDebug->integer || !vk_rt_wants_depth() || !rt.sunPipe
		|| !vk.render_pass.main_reload.handle || !vk.mainPassKeeps || vk.renderPassIndex != RENDER_PASS_MAIN
		|| !vk.depth.extract.enabled || !vk.depth.extract.image_view
		|| !vk_scene_rt_shade_ready( rt.composite.view ) )
		return qfalse;
	vk_rt_capture_view( surfs, numSurfs );
	rt.viewTaken = qtrue;
	vk_gputime_split( "main rt end" );
	vk_end_render_pass();
	if ( !depthReady ) {
		vk_gputime_next_label( "rt depth extract" );
		vk_depth_extract( glConfig.vidWidth, glConfig.vidHeight );
	}
	const VkImageView view = rt.composite.view;
	rt.earlyMode = qtrue;
	vk_scene_rt_early( qtrue );
	vk_rt_screen_passes();
	vk_scene_rt_early( qfalse );
	rt.earlyMode = qfalse;
	const qboolean on = ( rt.earlyShaded && rt.composite.view == view ) ? qtrue : qfalse;
	if ( rt.earlyShaded ) {
		rt.earlyRan = qtrue;	// (the passes ran: not again after the frame)
		if ( on )	// (a composite made anew is not in the bound draw sets: the raster's light this frame)
			vk_scene_rt_shade_on( qtrue );
	}
	static int lastOn = -1;	// (the console notes each change: the early passes in use or not)
	if ( lastOn != (int)on ) {
		ri.Printf( PRINT_DEVELOPER, "r_rtShadeEarly: the lit pass %s the traced light\n", on ? "takes" : "does not take" );
		lastOn = (int)on;
	}
	vk_gputime_next_label( "main reload" );
	vk_begin_main_reload_render_pass();
	vk_restore_draw_state( qfalse );
	return qtrue;
}

/* ------------------------------------------------------------------ init */

#define RT_DEVICE_FN( var, name ) rt.var = (decltype( rt.var ))qvkGetDeviceProcAddr( vk.device, name )

static VkPipeline RT_ComputePipeline( const unsigned char *spv, unsigned int size, VkPipelineLayout layout )
{
	VkShaderModuleCreateInfo sm;
	VkShaderModule module = VK_NULL_HANDLE;
	Com_Memset( &sm, 0, sizeof( sm ) );
	sm.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
	sm.codeSize = size;
	sm.pCode = (const uint32_t *)spv;
	if ( qvkCreateShaderModule( vk.device, &sm, NULL, &module ) != VK_SUCCESS )
		return VK_NULL_HANDLE;
	VkComputePipelineCreateInfo ci;
	Com_Memset( &ci, 0, sizeof( ci ) );
	ci.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
	ci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
	ci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
	ci.stage.module = module;
	ci.stage.pName = "main";
	ci.layout = layout;
	VkPipeline pipe = VK_NULL_HANDLE;
	if ( qvkCreateComputePipelines( vk.device, VK_NULL_HANDLE, 1, &ci, NULL, &pipe ) != VK_SUCCESS )
		pipe = VK_NULL_HANDLE;
	qvkDestroyShaderModule( vk.device, module, NULL );
	return pipe;
}

void vk_rt_init( void )
{
	r_rt = ri.Cvar_Get( "r_rt", "0", CVAR_ARCHIVE | CVAR_LATCH, "Ray-traced lighting (a looks mode; needs a GPU with ray queries): 0 off (the raster renderer, unchanged), 1 on. "
		"Builds acceleration structures for the world, brush models, render scenes and characters. See docs/renderer-raytracing.md" );
	r_rtCharacters = ri.Cvar_Get( "r_rtCharacters", "1", CVAR_ARCHIVE, "r_rt: trace the view's Ghoul2 characters (skinned each frame by a compute pass into a "
		"refitted BLAS): 0 off, 1 on" );
	r_rtCharLodBias = ri.Cvar_Get( "r_rtCharLodBias", "1", CVAR_ARCHIVE, "r_rt: the traced characters' LOD, coarser than the drawn one by this many "
		"(clamped to the model's last)" );
	r_rtDebug = ri.Cvar_Get( "r_rtDebug", "0", CVAR_CHEAT, "r_rt: present camera rays through the acceleration structures instead of the frame: 1 hit normal, 2 instance, "
		"3 geometry, 4 distance, 5 source (red world, green scene, blue characters); the screen passes' half-size images: 6 the G-buffer's normal, "
		"7 its albedo, 8 this frame's sun rays, 9 the settled, filtered sun (what the render scene reads), 10 r_rtLights' irradiance, 11 r_rtGI's bounce light" );
	r_rtSun = ri.Cvar_Get( "r_rtSun", "1", CVAR_ARCHIVE, "r_rt: ray-traced sun shadows (a ray a half-size texel toward a random point of the sun's disk, "
		"settled over frames and filtered by the penumbra's width), in place of the render scene's cascades and contact shadow: 0 off, 1 on" );
	r_rtSunRadius = ri.Cvar_Get( "r_rtSunRadius", "0.4", CVAR_ARCHIVE, "r_rtSun: the sun disk's angular radius in degrees (the real sun's is 0.27): wider "
		"softens the penumbrae further from their casters" );
	r_rtSunBlend = ri.Cvar_Get( "r_rtSunBlend", "0.1", CVAR_ARCHIVE, "r_rtSun: a new frame's least share of the settled visibility (lower: smoother, "
		"slower to follow moving shadows)" );
	r_rtSunFilter = ri.Cvar_Get( "r_rtSunFilter", "1", CVAR_ARCHIVE, "r_rtSun: the spatial filter sized by the penumbra (blocker distance): 0 off, 1 on" );
	r_rtDlssRR = ri.Cvar_Get( "r_rtDlssRR", "1", CVAR_ARCHIVE | CVAR_LATCH, NULL );	// (vk_rt_dlss_rr_wanted registered it)
	r_rtDlssRRTransparency = ri.Cvar_Get( "r_rtDlssRRTransparency", "0", CVAR_ARCHIVE_ND, "r_rtShade with Ray Reconstruction: "
		"1 gives RR the traced light before the blended passes (glass, water, effects) beside the finished frame (NGX's "
		"ColorBefore/AfterTransparency, marked research-only in the SDK). Off by default: no difference measured at the "
		"glass bay (docs/renderer-raytracing.md 11.13)" );
	r_rtDlssRRGuides = ri.Cvar_Get( "r_rtDlssRRGuides", "3", CVAR_ARCHIVE_ND, "r_rtShade with Ray Reconstruction, its guides "
		"beyond the traced surfaces' albedos and normals (a sum): 1 the specular ray's hit distance with the camera's matrices "
		"(RR moves reflections with what they show); 2 the pixels the trace leaves to the raster: characters take their "
		"shown colour as the diffuse albedo and a normal from the depth, the sky NVIDIA's defaults (albedo 0.5); 0 neither "
		"(before p9: hit distance not given, those pixels' guides blank)" );
	r_rtLights = ri.Cvar_Get( "r_rtLights", "1", CVAR_ARCHIVE, "r_rt: the view's dynamic lights (cgame's, sabers as segments along their blades) "
		"ray traced with ReSTIR DI (shadowed, a light sample a half-size texel) and added over the frame, in place of the raster's: 0 off, 1 on" );
	r_rtSceneLights = ri.Cvar_Get( "r_rtSceneLights", "1", CVAR_ARCHIVE, "r_rtLights on a render scene: its own lights are traced too (ReSTIR DI candidates from the light grid, shadow rays in place of their shadow maps; lit at the bounce's hits); tubes, interior-volume and signal lights stay rastered" );
	r_rtLightScale = ri.Cvar_Get( "r_rtLightScale", "1", CVAR_ARCHIVE, "r_rtLights: the traced lights' brightness, a multiple of the raster's dlight scale" );
	r_rtReflect = ri.Cvar_Get( "r_rtReflect", "1", CVAR_ARCHIVE, "r_rt: the render scene's reflections (r_sceneSsr's pass) traced through the "
		"scene instead of marched through the frame: a hit the frame shows takes its light there, one it does not show (off "
		"screen, behind something) and a miss take the area's reflection capture or the sky. 0: marched" );
	r_rtReference = ri.Cvar_Get( "r_rtReference", "0", CVAR_TEMP | CVAR_CHEAT, "r_rt on a render scene: show a reference path trace "
		"(rt_reference.comp: a jittered path a pixel a frame, averaged while the camera holds still, r_rtReferenceBounces hits through the "
		"materials, the sun and a light a hit with shadow rays, emissive surfaces as light) through the scene's exposure and tone curve, "
		"to measure the raster and r_rt 1 against: 1 on, 2 its hit mask (white traced, black the frame's sky), 3 the probe bake (r_rtProbeGrid; rt_dumpAccum writes it). Restarts when the view moves (not 3)" );
	r_rtProbeGrid = ri.Cvar_Get( "r_rtProbeGrid", "-480 -320 -64 32 31 26 15", CVAR_TEMP | CVAR_CHEAT, "r_rtReference 3 (the probe bake for the raster's r_scenePle, tools/levelport/xple_bake.py): the grid's first point x y z, its spacing and its points along x y z (up to 255 each; eight texels of the screen-sized image a point)" );
	r_rtReferenceBounces = ri.Cvar_Get( "r_rtReferenceBounces", "6", CVAR_TEMP | CVAR_CHEAT, "r_rtReference: the surface hits a path "
		"takes light at (1: direct light only, 2: one bounce, ...), Russian roulette past the second" );
	r_rtReflectRough = ri.Cvar_Get( "r_rtReflectRough", "0.6", CVAR_ARCHIVE, "r_rtReflect: every render scene surface smoother "
		"than this roughness (its material's) takes a traced reflection (rt_reflect.comp: GGX sampled, a ray a half-size texel; "
		"hits shaded from their material, the sun, a traced light and the bounce cache; a mirror sharp, a metal tinted by its "
		"colour), fading out toward it; misses keep the scene's probes or sky. 0: only the wet ground and water" );
	r_rtTestLights = ri.Cvar_Get( "r_rtTestLights", "", CVAR_TEMP | CVAR_CHEAT, "r_rtLights test: \"N x y z [orbit radius] [reach] "
		"[period s] [bob] [power]\" adds N coloured point lights orbiting the point (units), traced with shadows as the game's dynamic lights "
		"(a showcase of moving lights); empty: none" );
	r_rtGI = ri.Cvar_Get( "r_rtGI", "1", CVAR_ARCHIVE, "r_rt: diffuse bounce light (a cosine ray a half-size texel; at its hit the sun and one "
		"dynamic light with shadow rays, and a world-space hash grid cache for further bounces), settled, filtered and added over the frame: 0 off, 1 on" );
	r_rtGIScale = ri.Cvar_Get( "r_rtGIScale", "1", CVAR_ARCHIVE, "r_rtGI: the bounce light's brightness, 1 physical (on a render scene it stands in for the scene's ambient light; on a BSP map it is the dynamic lights' bounce over the lightmaps)" );
	r_rtGIClamp = ri.Cvar_Get( "r_rtGIClamp", "0", CVAR_ARCHIVE, "r_rtGI's history clip (a variance clip in the manner of A-SVGF's adaptive history): "
		"the history is clipped to this frame's raw 3x3 samples' mean +- this many deviations, so changed light replaces it at once; 0: plain "
		"accumulation (the default: one ray a texel leaves sparse light's neighbourhoods all dark, and the clip then darkens and speckles it)" );
	r_rtGIReach = ri.Cvar_Get( "r_rtGIReach", "1024", CVAR_ARCHIVE, "r_rtGI: the bounce rays' length in game units" );
	r_rtSaberReach = ri.Cvar_Get( "r_rtSaberReach", "3", CVAR_ARCHIVE, "r_rtLights: a saber blade's light reaches this many blade lengths from the blade "
		"(the raster's point light at its middle reaches 1.4)" );
	r_rtSceneLod = ri.Cvar_Get( "r_rtSceneLod", "0", CVAR_ARCHIVE | CVAR_LATCH, "r_rt: the render scene's LOD its meshes' BLASes are built from (0 the finest; clamped per mesh)" );
	r_rtShade = ri.Cvar_Get( "r_rtShade", "1", CVAR_ARCHIVE, "r_rt on a render scene: trace the shading of every scene pixel at full resolution "
		"(rt_shade.comp: the surface's direct light, a diffuse and a specular ray each starting a path, the reference's material model), "
		"denoised by Ray Reconstruction (r_rtDlssRR, with DLSS: r_renderScale 6) or, without RR, its own filters, in place of the "
		"half-size bounce, lights and reflection passes: 0 off (the half-size passes), 1 on (the default; nothing changes at r_rt 0)" );
	r_rtShadeBounces = ri.Cvar_Get( "r_rtShadeBounces", "2", CVAR_ARCHIVE, "r_rtShade: the surface hits a path from a pixel's surface takes "
		"light at (1: one bounce)" );
	r_rtShadeDI = ri.Cvar_Get( "r_rtShadeDI", "1", CVAR_ARCHIVE, "r_rtShade: the lights (emissive triangles, the scene's and the dynamic "
		"ones) by ReSTIR DI (8 candidates a pixel, last frame's reservoir and 4 neighbours', one shadow ray) instead of one sample of each kind: 0 off, 1 on" );
	r_rtShadeCache = ri.Cvar_Get( "r_rtShadeCache", "1", CVAR_ARCHIVE, "r_rtShade: the world radiance cache (rt_cache.glsl, SHaRC-like): a "
		"path's later hits take the cached light of their cell, which the paths keep feeding, so every further bounce builds up over frames: 0 off, 1 on" );
	r_rtGlass = ri.Cvar_Get( "r_rtGlass", "0", CVAR_ARCHIVE, "r_rt on a render scene: its glass (blended materials, "
		"not water, decals, holograms or screens) in the trace for shadow rays alone, which take the first pane's colour by its "
		"opacity (a red pane's light comes through red; nothing else sees it: the raster draws the glass); read when a map "
		"loads. Off by default: about 1 ms of the shade pass on Kabuki for little to see there" );
	r_rtNormalMaps = ri.Cvar_Get( "r_rtNormalMaps", "1", CVAR_ARCHIVE_ND, "r_rt on a render scene: its materials' normal maps "
		"bend the traced shading normal at the eye's surface (and in r_rtReference) as the raster's lit pass does: a wet "
		"road's bumps and streaks; read when a map loads (0: the traced surfaces smooth, as before)" );
	r_rtDetail = ri.Cvar_Get( "r_rtDetail", "1", CVAR_ARCHIVE_ND, "r_rt on a render scene: its multilayered materials' main "
		"layer tiled over their bakes (maps/<map>.xdet version 1) at the eye's surface, as the raster's lit pass does (its "
		"brightness, roughness and bumps: a wet road's grain and glints), by r_sceneDetail; read when a map loads" );
	r_rtSceneShadows = ri.Cvar_Get( "r_rtSceneShadows", "1", CVAR_ARCHIVE_ND, "r_rtSceneLights: the shadow rays of the scene's "
		"lights the raster leaves unshadowed (CP2077's fill lights, often inside their lamp or sign): 0 none, as the raster; "
		"1 halfway to the light (what stands near the lit surface still shadows it); 2 the full way" );
	r_rtSceneShadowGap = ri.Cvar_Get( "r_rtSceneShadowGap", "9.375", CVAR_ARCHIVE_ND, "r_rtSceneLights: how far short of a "
		"shadowing scene light its shadow rays end (units; its own fixture casts nothing, as the raster's shadow maps' near plane)" );
	r_rtWaterReflect = ri.Cvar_Get( "r_rtWaterReflect", "1", CVAR_ARCHIVE_ND, "r_rtShade on a render scene: its water's "
		"reflection traced with every hit shaded (what is off screen, the characters too), in place of the scene's pass's "
		"look-up of the frame; the raster's character mirror on the water (r_sceneWaterChars) stands down. Needs r_rtReflect" );
	r_rtRefract = ri.Cvar_Get( "r_rtRefract", "1", CVAR_ARCHIVE, "r_rt on a render scene: its thick glass (a closed blend "
		"surface at least 4 units across: a sphere, a lens, a block; not panes) refracts the rays through it (n 1.5, Fresnel, its "
		"colour; the eye's rays too, so what lies behind is seen bent through it; the raster still draws the glass's surface "
		"over it); read when a map loads. 0: rays pass through it unbent" );
	r_rtShadeEarly = ri.Cvar_Get( "r_rtShadeEarly", "1", CVAR_ARCHIVE, "r_rtShade: the traced light is made "
		"after the main pass's depth prepass and the lit pass takes it on the opaque world (scene.frag skips its own shading "
		"there), so particles, glass and the blended passes draw over it (with Ray Reconstruction the raw light, and RR's input "
		"the finished frame); 0 composed over the finished frame instead (blended surfaces over traced pixels are lost)" );
	r_rtShadeChecker = ri.Cvar_Get( "r_rtShadeChecker", "1", CVAR_ARCHIVE, "r_rtShade: a rough dielectric pixel traces its diffuse "
		"and specular paths on alternate frames in a checkerboard (half their cost; the denoiser fills the other): 0 off, 1 on" );
	r_rtShadeSparse = ri.Cvar_Get( "r_rtShadeSparse", "-1", CVAR_ARCHIVE, "r_rtShade with our denoiser (not Ray Reconstruction): "
		"the paths (the bounce light and the reflections' paths) traced for one pixel of each 2 x 2, the four in turn, and each "
		"pixel's taken from the traced pixels round it on its surface; its surface, albedos and direct light stay per pixel "
		"(about a quarter of the paths' cost); and ReSTIR DI's new picks tested for visibility "
		"in a checkerboard by turns: 0 every pixel's own paths and tests, 1 sparse, -1 the scene decides (its maps/<map>.xenv's "
		"r_rtShadeSparse line, checked scene by scene: rt_waterfall's 1; none: 0)" );
	r_rtShadePSR = ri.Cvar_Get( "r_rtShadePSR", "1", CVAR_ARCHIVE, "r_rtShade without Ray Reconstruction: a mirror's pixel takes the "
		"surface it reflects (primary surface replacement, up to 3 mirrors deep), so its reflection is denoised as that surface: 0 off, 1 on" );
	r_rtShadeFirefly = ri.Cvar_Get( "r_rtShadeFirefly", "8", CVAR_ARCHIVE, "r_rtShade's denoiser: a pixel's raw light limited to this many times "
		"its history's and neighbourhood's (a firefly's spike; 0 off)" );
	r_rtShadeFilter = ri.Cvar_Get( "r_rtShadeFilter", "5", CVAR_ARCHIVE, "r_rtShade's denoiser: the a-trous filter's iterations (steps 1, 2, 4 ..; "
		"0 the temporal settling alone, 5 reaches 31 texels)" );
	r_rtShadeClamp = ri.Cvar_Get( "r_rtShadeClamp", "2", CVAR_ARCHIVE, "r_rtShade's denoiser: the history clamped to a fast mean (no smear "
		"when the light changes), the box this many times the fast mean's noise wide (narrow: quicker to follow a change, but "
		"darker where rare paths carry the light); 0 off" );
	r_rtShadeFilterSigma = ri.Cvar_Get( "r_rtShadeFilterSigma", "4", CVAR_ARCHIVE, "r_rtShade's denoiser: the a-trous filter's luminance "
		"tolerance in standard deviations (larger: smoother, less detail kept)" );
	r_rtAccum = ri.Cvar_Get( "r_rtAccum", "0", CVAR_TEMP | CVAR_CHEAT, "r_rtShade measure: average its frames while the camera holds still "
		"(the r_rtReference image; rt_dumpAccum writes it): 1 the raw frames, 2 the filtered, 3 this frame alone; 0 off" );
	ri.Cmd_AddCommand( "rt_dumpGeo", RT_DumpGeo_f, "write r_rtShade's primary surfaces (view depth, roughness; -1 untraced) of the next shaded frame to <name>.pfm" );
	ri.Cmd_AddCommand( "rt_dumpAccum", RT_DumpAccum_f, "write the r_rtReference / r_rtAccum mean (linear, after exposure) to <name>.pfm" );
	if ( !rt.deviceOn || rt.ready )
		return;
	rt.getBufferDeviceAddress = (PFN_vkGetBufferDeviceAddress)qvkGetDeviceProcAddr( vk.device, "vkGetBufferDeviceAddress" );
	RT_DEVICE_FN( createAS, "vkCreateAccelerationStructureKHR" );
	RT_DEVICE_FN( destroyAS, "vkDestroyAccelerationStructureKHR" );
	RT_DEVICE_FN( buildSizes, "vkGetAccelerationStructureBuildSizesKHR" );
	RT_DEVICE_FN( cmdBuild, "vkCmdBuildAccelerationStructuresKHR" );
	RT_DEVICE_FN( asAddress, "vkGetAccelerationStructureDeviceAddressKHR" );
	RT_DEVICE_FN( cmdWriteProps, "vkCmdWriteAccelerationStructuresPropertiesKHR" );
	RT_DEVICE_FN( cmdCopy, "vkCmdCopyAccelerationStructureKHR" );
	RT_DEVICE_FN( createQueryPool, "vkCreateQueryPool" );
	RT_DEVICE_FN( destroyQueryPool, "vkDestroyQueryPool" );
	RT_DEVICE_FN( getQueryResults, "vkGetQueryPoolResults" );
	RT_DEVICE_FN( cmdResetQueryPool, "vkCmdResetQueryPool" );
	RT_DEVICE_FN( cmdFillBuffer, "vkCmdFillBuffer" );
	if ( !rt.getBufferDeviceAddress || !rt.createAS || !rt.destroyAS || !rt.buildSizes || !rt.cmdBuild || !rt.asAddress || !rt.cmdWriteProps
		|| !rt.cmdCopy || !rt.createQueryPool || !rt.getQueryResults || !rt.cmdResetQueryPool ) {
		ri.Printf( PRINT_WARNING, "r_rt: missing ray tracing entry points; off\n" );
		rt.deviceOn = qfalse;
		return;
	}
	{
		PFN_vkGetPhysicalDeviceProperties2 getProps2 = (PFN_vkGetPhysicalDeviceProperties2)qvkGetInstanceProcAddr( vk.instance, "vkGetPhysicalDeviceProperties2" );
		VkPhysicalDeviceProperties2 p2;
		Com_Memset( &p2, 0, sizeof( p2 ) );
		Com_Memset( &rt.asProps, 0, sizeof( rt.asProps ) );
		p2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
		rt.asProps.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR;
		p2.pNext = &rt.asProps;
		if ( getProps2 )
			getProps2( vk.physical_device, &p2 );
	}

	// the passes' set: 0 the TLAS, 1 the geometry records, 2 the output image, 3 the alpha-tested textures (partly bound)
	{
		VkDescriptorSetLayoutBinding b[4];
		Com_Memset( b, 0, sizeof( b ) );
		const VkDescriptorType types[4] = { VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
			VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER };
		for ( int i = 0; i < 4; i++ ) {
			b[i].binding = i;
			b[i].descriptorType = types[i];
			b[i].descriptorCount = i == 3 ? RT_MAX_IMAGES : 1;
			b[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
		}
		const VkDescriptorBindingFlags bindFlags[4] = { 0, 0, 0, VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT };
		VkDescriptorSetLayoutBindingFlagsCreateInfo lf;
		Com_Memset( &lf, 0, sizeof( lf ) );
		lf.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO;
		lf.bindingCount = 4;
		lf.pBindingFlags = bindFlags;
		VkDescriptorSetLayoutCreateInfo ld;
		Com_Memset( &ld, 0, sizeof( ld ) );
		ld.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
		ld.pNext = &lf;
		ld.bindingCount = 4;
		ld.pBindings = b;
		qvkCreateDescriptorSetLayout( vk.device, &ld, NULL, &rt.setLayout );
		VkPushConstantRange range = { VK_SHADER_STAGE_COMPUTE_BIT, 0, 128 };
		VkPipelineLayoutCreateInfo pl;
		Com_Memset( &pl, 0, sizeof( pl ) );
		pl.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
		pl.setLayoutCount = 1;
		pl.pSetLayouts = &rt.setLayout;
		pl.pushConstantRangeCount = 1;
		pl.pPushConstantRanges = &range;
		qvkCreatePipelineLayout( vk.device, &pl, NULL, &rt.pipeLayout );

		// (sets 0, the skinning's and the screen passes' set 1, a frame slot each)
		VkDescriptorPoolSize sizes[6] = { { VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, NUM_COMMAND_BUFFERS }, { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, NUM_COMMAND_BUFFERS * 14 },
			{ VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, NUM_COMMAND_BUFFERS * ( 31 + 25 ) }, { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, ( RT_MAX_IMAGES + 3 ) * NUM_COMMAND_BUFFERS + 1 },
			{ VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, NUM_COMMAND_BUFFERS }, { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, NUM_COMMAND_BUFFERS } };
		VkDescriptorPoolCreateInfo pd;
		Com_Memset( &pd, 0, sizeof( pd ) );
		pd.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
		pd.maxSets = NUM_COMMAND_BUFFERS * 5 + 1;	// (+1 the sun mask's sampler set; r_rtShade's set 2, its RR tone set)
		pd.poolSizeCount = 6;
		pd.pPoolSizes = sizes;
		qvkCreateDescriptorPool( vk.device, &pd, NULL, &rt.pool );
		{	// the sun mask as the lit shaders bind a texture (written with the mask, RT_EnsureScreen)
			VkDescriptorSetAllocateInfo ma;
			Com_Memset( &ma, 0, sizeof( ma ) );
			ma.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
			ma.descriptorPool = rt.pool;
			ma.descriptorSetCount = 1;
			ma.pSetLayouts = &vk.set_layout_sampler;
			if ( qvkAllocateDescriptorSets( vk.device, &ma, &rt.maskSet ) != VK_SUCCESS )
				rt.maskSet = VK_NULL_HANDLE;
		}
		VkDescriptorSetLayout layouts[NUM_COMMAND_BUFFERS];
		for ( int f = 0; f < NUM_COMMAND_BUFFERS; f++ )
			layouts[f] = rt.setLayout;
		VkDescriptorSetAllocateInfo a;
		Com_Memset( &a, 0, sizeof( a ) );
		a.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
		a.descriptorPool = rt.pool;
		a.descriptorSetCount = NUM_COMMAND_BUFFERS;
		a.pSetLayouts = layouts;
		qvkAllocateDescriptorSets( vk.device, &a, rt.set );

		// Ghoul2 skinning: binding 0 the frame's geometry buffer as the bone palette (a dynamic offset a character)
		VkDescriptorSetLayoutBinding sb;
		Com_Memset( &sb, 0, sizeof( sb ) );
		sb.binding = 0;
		sb.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
		sb.descriptorCount = 1;
		sb.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
		VkDescriptorSetLayoutCreateInfo sl;
		Com_Memset( &sl, 0, sizeof( sl ) );
		sl.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
		sl.bindingCount = 1;
		sl.pBindings = &sb;
		qvkCreateDescriptorSetLayout( vk.device, &sl, NULL, &rt.skinSetLayout );
		VkPushConstantRange sr = { VK_SHADER_STAGE_COMPUTE_BIT, 0, 64 };
		pl.pSetLayouts = &rt.skinSetLayout;
		pl.pPushConstantRanges = &sr;
		qvkCreatePipelineLayout( vk.device, &pl, NULL, &rt.skinLayout );
		for ( int f = 0; f < NUM_COMMAND_BUFFERS; f++ ) {
			layouts[f] = rt.skinSetLayout;
			rt.skinSetBuffer[f] = VK_NULL_HANDLE;
		}
		qvkAllocateDescriptorSets( vk.device, &a, rt.skinSet );

		// the screen passes' set 1 (rt_pass.glsl): 0 the depth extract, 1..6 the half-size images, 7 the frame's constants
		VkDescriptorSetLayoutBinding pb[RT_PASS_BINDINGS];
		Com_Memset( pb, 0, sizeof( pb ) );
		for ( int i = 0; i < RT_PASS_BINDINGS; i++ ) {
			pb[i].binding = i;
			pb[i].descriptorType = ( i == 0 || i == 15 || i == 38 ) ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : i == 7 ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER
				: ( i == 11 || ( i >= 21 && i <= 29 && i != 24 ) || ( i >= 34 && i <= 37 ) ) ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
			pb[i].descriptorCount = 1;
			pb[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
		}
		sl.bindingCount = RT_PASS_BINDINGS;	// (34..37 the emissive triangles, rt_emissive.glsl; 8..10: Ray Reconstruction's guides; 11..16 r_rtLights' and the composite; 17..23 r_rtGI's; 24 the render scene's bounce image; 25..29 its lights; 30..32 its reflection images, rt_reflect.comp; 33 r_rtReference's mean)
		sl.pBindings = pb;
		qvkCreateDescriptorSetLayout( vk.device, &sl, NULL, &rt.passSetLayout );
		const VkDescriptorSetLayout passLayouts[2] = { rt.setLayout, rt.passSetLayout };
		VkPushConstantRange pr = { VK_SHADER_STAGE_COMPUTE_BIT, 0, 32 };	// (32: r_rtReference 3's grid; the rest push 16)
		pl.setLayoutCount = 2;
		pl.pSetLayouts = passLayouts;
		pl.pPushConstantRanges = &pr;
		qvkCreatePipelineLayout( vk.device, &pl, NULL, &rt.passLayout );
		for ( int f = 0; f < NUM_COMMAND_BUFFERS; f++ )
			layouts[f] = rt.passSetLayout;
		qvkAllocateDescriptorSets( vk.device, &a, rt.passSet );
		{	// r_rtShade's set 2 (rt_shade_io.glsl): its images, the pairs ([0] this frame's, [1] last frame's) as arrays of 2
			VkDescriptorSetLayoutBinding shb[RT_SHADE_BINDINGS];
			Com_Memset( shb, 0, sizeof( shb ) );
			for ( int i = 0; i < RT_SHADE_BINDINGS; i++ ) {
				shb[i].binding = i;
				shb[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
				shb[i].descriptorCount = ( i == 0 || i == 6 || i == 7 || i == 11 || i == 12 ) ? 2 : 1;
				shb[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
			}
			sl.bindingCount = RT_SHADE_BINDINGS;
			sl.pBindings = shb;
			qvkCreateDescriptorSetLayout( vk.device, &sl, NULL, &rt.shadeSetLayout );
			const VkDescriptorSetLayout shadeLayouts[3] = { rt.setLayout, rt.passSetLayout, rt.shadeSetLayout };
			VkPushConstantRange spr = { VK_SHADER_STAGE_COMPUTE_BIT, 0, 48 };
			pl.setLayoutCount = 3;
			pl.pSetLayouts = shadeLayouts;
			pl.pPushConstantRanges = &spr;
			qvkCreatePipelineLayout( vk.device, &pl, NULL, &rt.shadeLayout );
			for ( int f = 0; f < NUM_COMMAND_BUFFERS; f++ )
				layouts[f] = rt.shadeSetLayout;
			if ( qvkAllocateDescriptorSets( vk.device, &a, rt.shadeSet ) != VK_SUCCESS )
				Com_Memset( rt.shadeSet, 0, sizeof( rt.shadeSet ) );
			// the RR output's tone pass: one storage image (the DLSS output), the tone in a push constant
			VkDescriptorSetLayoutBinding tb;
			Com_Memset( &tb, 0, sizeof( tb ) );
			tb.binding = 0;
			tb.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
			tb.descriptorCount = 1;
			tb.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
			sl.bindingCount = 1;
			sl.pBindings = &tb;
			qvkCreateDescriptorSetLayout( vk.device, &sl, NULL, &rt.rrToneSetLayout );
			VkPushConstantRange tpr = { VK_SHADER_STAGE_COMPUTE_BIT, 0, 16 };
			pl.setLayoutCount = 1;
			pl.pSetLayouts = &rt.rrToneSetLayout;
			pl.pPushConstantRanges = &tpr;
			qvkCreatePipelineLayout( vk.device, &pl, NULL, &rt.rrToneLayout );
			for ( int f = 0; f < NUM_COMMAND_BUFFERS; f++ )
				layouts[f] = rt.rrToneSetLayout;
			if ( qvkAllocateDescriptorSets( vk.device, &a, rt.rrToneSet ) != VK_SUCCESS )
				Com_Memset( rt.rrToneSet, 0, sizeof( rt.rrToneSet ) );
		}
		for ( int f = 0; f < NUM_COMMAND_BUFFERS; f++ ) {
			RT_CreateBuffer( &rt.frameUbo[f], sizeof( rtFrameUbo_t ), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, qtrue, "rt frame constants" );
			RT_CreateBuffer( &rt.lightBuf[f], 16 + RT_MAX_LIGHTS * sizeof( rtLight_t ), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, qtrue, "rt lights" );
		}
	}
	rt.debugPipe = RT_ComputePipeline( rt_debug_comp_spv, rt_debug_comp_spv_size, rt.pipeLayout );
	rt.skinPipe = RT_ComputePipeline( rt_skin_comp_spv, rt_skin_comp_spv_size, rt.skinLayout );
	rt.sunPipe = RT_ComputePipeline( rt_sun_comp_spv, rt_sun_comp_spv_size, rt.passLayout );
	rt.sunTemporalPipe = RT_ComputePipeline( rt_sun_temporal_comp_spv, rt_sun_temporal_comp_spv_size, rt.passLayout );
	rt.sunFilterPipe = RT_ComputePipeline( rt_sun_filter_comp_spv, rt_sun_filter_comp_spv_size, rt.passLayout );
	rt.gviewPipe = RT_ComputePipeline( rt_gview_comp_spv, rt_gview_comp_spv_size, rt.passLayout );
	rt.rrGuidePipe = RT_ComputePipeline( rt_rrguide_comp_spv, rt_rrguide_comp_spv_size, rt.passLayout );
	rt.restirTemporalPipe = RT_ComputePipeline( rt_restir_temporal_comp_spv, rt_restir_temporal_comp_spv_size, rt.passLayout );
	rt.restirSpatialPipe = RT_ComputePipeline( rt_restir_spatial_comp_spv, rt_restir_spatial_comp_spv_size, rt.passLayout );
	rt.lightsCompositePipe = RT_ComputePipeline( rt_lights_composite_comp_spv, rt_lights_composite_comp_spv_size, rt.passLayout );
	rt.giPipe = RT_ComputePipeline( rt_gi_comp_spv, rt_gi_comp_spv_size, rt.passLayout );
	rt.giResolvePipe = RT_ComputePipeline( rt_gi_resolve_comp_spv, rt_gi_resolve_comp_spv_size, rt.passLayout );
	rt.giFilterPipe = RT_ComputePipeline( rt_gi_filter_comp_spv, rt_gi_filter_comp_spv_size, rt.passLayout );
	rt.reflectPipe = RT_ComputePipeline( rt_reflect_comp_spv, rt_reflect_comp_spv_size, rt.passLayout );
	rt.refPipe = RT_ComputePipeline( rt_reference_comp_spv, rt_reference_comp_spv_size, rt.passLayout );
	rt.emisBuildPipe = RT_ComputePipeline( rt_emis_build_comp_spv, rt_emis_build_comp_spv_size, rt.passLayout );
	rt.emisScanPipe = RT_ComputePipeline( rt_emis_scan_comp_spv, rt_emis_scan_comp_spv_size, rt.passLayout );
	{
		static const uint32_t zeros[16] = { 0 };
		RT_StaticBuffer( &rt.emisNone, zeros, sizeof( zeros ), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "rt emissive none" );
	}
	if ( rt.shadeLayout ) {
		rt.shadePipe = RT_ComputePipeline( rt_shade_comp_spv, rt_shade_comp_spv_size, rt.shadeLayout );
		rt.shadeRefractPipe = RT_ComputePipeline( rt_shade_refract_comp_spv, rt_shade_refract_comp_spv_size, rt.shadeLayout );
		rt.shadePathsPipe = RT_ComputePipeline( rt_shade_paths_comp_spv, rt_shade_paths_comp_spv_size, rt.shadeLayout );
		rt.shadePathsRefractPipe = RT_ComputePipeline( rt_shade_paths_refract_comp_spv, rt_shade_paths_refract_comp_spv_size, rt.shadeLayout );
		rt.shadePrimPipe = RT_ComputePipeline( rt_shade_prim_comp_spv, rt_shade_prim_comp_spv_size, rt.shadeLayout );
		rt.shadePrimRefractPipe = RT_ComputePipeline( rt_shade_prim_refract_comp_spv, rt_shade_prim_refract_comp_spv_size, rt.shadeLayout );
		rt.shadeTemporalPipe = RT_ComputePipeline( rt_shade_temporal_comp_spv, rt_shade_temporal_comp_spv_size, rt.shadeLayout );
		rt.shadeFilterPipe = RT_ComputePipeline( rt_shade_filter_comp_spv, rt_shade_filter_comp_spv_size, rt.shadeLayout );
		rt.shadeCompositePipe = RT_ComputePipeline( rt_shade_composite_comp_spv, rt_shade_composite_comp_spv_size, rt.shadeLayout );
		if ( rt.rrToneLayout )
			rt.rrTonePipe = RT_ComputePipeline( rt_rr_tone_comp_spv, rt_rr_tone_comp_spv_size, rt.rrToneLayout );
		rt.diTemporalPipe = RT_ComputePipeline( rt_di_temporal_comp_spv, rt_di_temporal_comp_spv_size, rt.shadeLayout );
		rt.diSpatialPipe = RT_ComputePipeline( rt_di_spatial_comp_spv, rt_di_spatial_comp_spv_size, rt.shadeLayout );
		rt.cacheResolvePipe = RT_ComputePipeline( rt_cache_resolve_comp_spv, rt_cache_resolve_comp_spv_size, rt.shadeLayout );
		if ( !rt.shadePipe || !rt.shadeTemporalPipe || !rt.shadeFilterPipe || !rt.shadeCompositePipe )
			ri.Printf( PRINT_WARNING, "r_rt: could not create the r_rtShade passes; off\n" );
	}
	if ( !rt.restirTemporalPipe || !rt.restirSpatialPipe || !rt.lightsCompositePipe )
		ri.Printf( PRINT_WARNING, "r_rt: could not create the ReSTIR passes; r_rtLights off\n" );
	if ( !rt.sunPipe || !rt.sunTemporalPipe || !rt.sunFilterPipe || !rt.gviewPipe || !rt.passSet[0] ) {
		ri.Printf( PRINT_WARNING, "r_rt: could not create the screen passes; r_rtSun off\n" );
		rt.sunPipe = VK_NULL_HANDLE;	// (the others are destroyed at shutdown)
	}
	{
		VkSamplerCreateInfo sd;	// the alpha tests' (textures repeat; the finest level: a ray has no footprint yet)
		Com_Memset( &sd, 0, sizeof( sd ) );
		sd.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
		sd.magFilter = sd.minFilter = VK_FILTER_LINEAR;
		sd.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
		sd.addressModeU = sd.addressModeV = sd.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
		sd.maxLod = 16.0f;
		qvkCreateSampler( vk.device, &sd, NULL, &rt.sampler );
		// the depth extract's (texel fetches)
		sd.magFilter = sd.minFilter = VK_FILTER_NEAREST;
		sd.addressModeU = sd.addressModeV = sd.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
		sd.maxLod = 0.0f;
		qvkCreateSampler( vk.device, &sd, NULL, &rt.nearest );
	}
	if ( !rt.debugPipe || !rt.skinPipe || !rt.pool || !rt.set[0] || !rt.skinSet[0] ) {
		ri.Printf( PRINT_WARNING, "r_rt: could not create the ray query passes; off\n" );
		rt.deviceOn = qfalse;
		return;
	}
	rt.ready = qtrue;
	ri.Printf( PRINT_ALL, "r_rt: ready (max scratch alignment %u)\n", rt.asProps.minAccelerationStructureScratchOffsetAlignment );
}

void vk_rt_shutdown( void )
{
	ri.Cmd_RemoveCommand( "rt_dumpAccum" );
	ri.Cmd_RemoveCommand( "rt_dumpGeo" );
	if ( !rt.ready ) {
		rt.deviceOn = qfalse;
		return;
	}
	qvkDeviceWaitIdle( vk.device );
	RT_FreeOwner( 0 );
	RT_FreeOwner( 1 );
	RT_DestroyBuffer( &rt.worldVerts );
	RT_DestroyBuffer( &rt.worldIndices );
	RT_DestroyBuffer( &rt.geomBuf );
	RT_FreeTlas();
	RT_DestroyOutput();
	RT_DestroyScreen();
	RT_DestroyGuides();
	RT_DestroyLights();
	RT_DestroyGI();
	RT_DestroySsr();
	RT_DestroyShade();
	RT_DestroyBuffer( &rt.dumpBuf );
	RT_DestroyBuffer( &rt.geoDumpBuf );
	RT_DestroyBuffer( &rt.emisNone );
	rt.dumpPending = rt.geoDumpPending = qfalse;
	rt.lights.clear();
	RT_FreeChars();
	for ( int f = 0; f < NUM_COMMAND_BUFFERS; f++ ) {
		RT_DestroyBuffer( &rt.geomHost[f] );
		rt.writtenView[f].clear();
		rt.skinSet[f] = VK_NULL_HANDLE;
		rt.skinSetBuffer[f] = VK_NULL_HANDLE;
	}
	Com_Memset( rt.images, 0, sizeof( rt.images ) );
	rt.charImageSlot.clear();
	rt.numCharImages = 0;
	rt.dynGeoms.clear();
	if ( rt.skinPipe )
		qvkDestroyPipeline( vk.device, rt.skinPipe, NULL );
	if ( rt.skinLayout )
		qvkDestroyPipelineLayout( vk.device, rt.skinLayout, NULL );
	if ( rt.skinSetLayout )
		qvkDestroyDescriptorSetLayout( vk.device, rt.skinSetLayout, NULL );
	rt.skinPipe = VK_NULL_HANDLE;
	rt.skinLayout = VK_NULL_HANDLE;
	rt.skinSetLayout = VK_NULL_HANDLE;
	{
		VkPipeline *pipes[28] = { &rt.shadePathsPipe, &rt.shadePathsRefractPipe, &rt.shadePrimPipe, &rt.shadePrimRefractPipe, &rt.shadeRefractPipe, &rt.rrTonePipe, &rt.cacheResolvePipe, &rt.diTemporalPipe, &rt.diSpatialPipe, &rt.emisBuildPipe, &rt.emisScanPipe, &rt.sunPipe, &rt.sunTemporalPipe, &rt.sunFilterPipe, &rt.gviewPipe, &rt.rrGuidePipe,
			&rt.restirTemporalPipe, &rt.restirSpatialPipe, &rt.lightsCompositePipe, &rt.giPipe, &rt.giResolvePipe, &rt.giFilterPipe, &rt.reflectPipe, &rt.refPipe,
			&rt.shadePipe, &rt.shadeTemporalPipe, &rt.shadeFilterPipe, &rt.shadeCompositePipe };
		for ( int i = 0; i < 28; i++ ) {
			if ( *pipes[i] )
				qvkDestroyPipeline( vk.device, *pipes[i], NULL );
			*pipes[i] = VK_NULL_HANDLE;
		}
		if ( rt.passLayout )
			qvkDestroyPipelineLayout( vk.device, rt.passLayout, NULL );
		if ( rt.passSetLayout )
			qvkDestroyDescriptorSetLayout( vk.device, rt.passSetLayout, NULL );
		if ( rt.shadeLayout )
			qvkDestroyPipelineLayout( vk.device, rt.shadeLayout, NULL );
		if ( rt.shadeSetLayout )
			qvkDestroyDescriptorSetLayout( vk.device, rt.shadeSetLayout, NULL );
		rt.shadeLayout = VK_NULL_HANDLE;
		rt.shadeSetLayout = VK_NULL_HANDLE;
		if ( rt.rrToneLayout )
			qvkDestroyPipelineLayout( vk.device, rt.rrToneLayout, NULL );
		if ( rt.rrToneSetLayout )
			qvkDestroyDescriptorSetLayout( vk.device, rt.rrToneSetLayout, NULL );
		rt.rrToneLayout = VK_NULL_HANDLE;
		rt.rrToneSetLayout = VK_NULL_HANDLE;
		Com_Memset( rt.rrToneSet, 0, sizeof( rt.rrToneSet ) );
		Com_Memset( rt.shadeSet, 0, sizeof( rt.shadeSet ) );
		if ( rt.nearest )
			qvkDestroySampler( vk.device, rt.nearest, NULL );
		rt.passLayout = VK_NULL_HANDLE;
		rt.passSetLayout = VK_NULL_HANDLE;
		rt.nearest = VK_NULL_HANDLE;
		for ( int f = 0; f < NUM_COMMAND_BUFFERS; f++ ) {
			RT_DestroyBuffer( &rt.frameUbo[f] );
			RT_DestroyBuffer( &rt.lightBuf[f] );
			rt.passSet[f] = VK_NULL_HANDLE;
		}
	}
	if ( rt.debugPipe )
		qvkDestroyPipeline( vk.device, rt.debugPipe, NULL );
	if ( rt.pipeLayout )
		qvkDestroyPipelineLayout( vk.device, rt.pipeLayout, NULL );
	if ( rt.setLayout )
		qvkDestroyDescriptorSetLayout( vk.device, rt.setLayout, NULL );
	if ( rt.pool )
		qvkDestroyDescriptorPool( vk.device, rt.pool, NULL );
	if ( rt.sampler )
		qvkDestroySampler( vk.device, rt.sampler, NULL );
	rt.sceneInst.clear();
	rt.bmodelOfModel.clear();
	rt.debugPipe = VK_NULL_HANDLE;
	rt.pipeLayout = VK_NULL_HANDLE;
	rt.setLayout = VK_NULL_HANDLE;
	rt.pool = VK_NULL_HANDLE;
	rt.sampler = VK_NULL_HANDLE;
	for ( int f = 0; f < NUM_COMMAND_BUFFERS; f++ )
		rt.set[f] = VK_NULL_HANDLE;
	rt.ready = qfalse;
	rt.deviceOn = qfalse;
}
