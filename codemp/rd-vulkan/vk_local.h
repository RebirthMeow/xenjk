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

// Sunny: known issues/notes that I havent really looked into yet 
/*
	known issues:
-	broken capturebuffer on stopvideo avi recording
-	no surfacesprites with vbo enabled

	notes:
-	optimizations for worldeffects
-	optimizations for surfacesprites
-	glow & distortion?
-	using USE_REVERSED_DEPTH results in missing decals
-	SSAA enabled: console font scaling. need to change clientgame files. which is not an option rn
-	look into empty descriptorset bindings: descriptorBindingPartiallyBound / VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT
-	default tr.projectionShadowShader->sort results in artifacts with saber & shadow sort.

	sources:
-	https://github.com/eternalcodes/EternalJK
-	https://github.com/ec-/Quake3e
-	https://github.com/kennyalive/Quake-III-Arena-Kenny-Edition
-	https://github.com/suijingfeng/vkQuake3
*/

#pragma once

//#define VK_NO_PROTOTYPES
#include "vulkan/vulkan.h"

#if defined (_DEBUG)
#if defined (_WIN32)
#define USE_VK_VALIDATION
//#define USE_VK_OBJECT_TRACKER
#define USE_DEBUG_REPORT
//#define USE_DEBUG_UTILS
#endif
#endif

typedef float mat4_t[16];
typedef float mat3x4_t[12];
typedef unsigned int uvec4_t[4];

#define BUFFER_OFFSET(i) ((char *)NULL + (i))

#ifndef MAX
#define MAX(x,y) ((x)>(y)?(x):(y))
#endif

#ifndef MIN
#define MIN(x,y) ((x)<(y)?(x):(y))
#endif

#ifndef CLAMP
#define CLAMP(a,b,c) MIN(MAX((a),(b)),(c))
#endif

//#define USE_REVERSED_DEPTH
#define USE_UPLOAD_QUEUE

//#define USE_VANILLA_SHADOWFINISH
#define USE_VK_STATS

#define	REFRACTION_EXTRACT_SCALE		2
#define NUM_COMMAND_BUFFERS				2
#define VK_NUM_BLUR_PASSES				4
#define VK_IMAGE_POOLS_MAX				32		// overflow descriptor pools (vk_alloc_descriptor_set), VK_IMAGE_POOL_SETS each
#define VK_IMAGE_POOL_SETS				4096
#define VK_STENCIL_AO_MASK				0x80	// stencil bit for character pixels (stencil shadows use the low bits)

#define MAX_SWAPCHAIN_IMAGES			8
#define MIN_SWAPCHAIN_IMAGES_IMM		3
#define MIN_SWAPCHAIN_IMAGES_FIFO		3
#define MIN_SWAPCHAIN_IMAGES_FIFO_0		4
#define MIN_SWAPCHAIN_IMAGES_MAILBOX	3

#define MAX_VK_SAMPLERS					32
#define MAX_VK_PIPELINES				((1024 + 128)*2)
#ifndef _DEBUG
#define USE_DEDICATED_ALLOCATION
#endif
// 4 main (including post1x depth), 3 screenmap, 2 cubemap, dglow MSAA, refraction, upscaler output and DLSS world snapshot,
// capture, 2 depth extracts, BRDF LUT and 2 SSAO images, plus the bloom and dglow chains.
#define MAX_ATTACHMENTS_IN_POOL			( 20 + 2 * ( 1 + 2 * VK_NUM_BLUR_PASSES ) )

#define GLOBAL_SHADER_C
#include "shaders/glsl/global.h"

//#define MIN_IMAGE_ALIGN				( 128 * 1024 )

#define VERTEX_BUFFER_SIZE				( 4 * 1024 * 1024 )		/* by default */
#define VERTEX_BUFFER_SIZE_HI			( 8 * 1024 * 1024 )

#define STAGING_BUFFER_SIZE				( 2 * 1024 * 1024 )		/* by default */
#define STAGING_BUFFER_SIZE_HI			( 24 * 1024 * 1024 )	/* enough for max.texture size upload with all mip levels at */

#define VERTEX_CHUNK_SIZE				( 768 * 1024)

#define XYZ_SIZE						( 4 * VERTEX_CHUNK_SIZE )
#define COLOR_SIZE						( 1 * VERTEX_CHUNK_SIZE )
#define ST0_SIZE						( 2 * VERTEX_CHUNK_SIZE )
#define ST1_SIZE						( 2 * VERTEX_CHUNK_SIZE )

#define XYZ_OFFSET						0
#define COLOR_OFFSET					( XYZ_OFFSET + XYZ_SIZE )
#define ST0_OFFSET						( COLOR_OFFSET + COLOR_SIZE )
#define ST1_OFFSET						( ST0_OFFSET + ST0_SIZE )

#define IMAGE_CHUNK_SIZE				( 32 * 1024 * 1024 )
#define MAX_IMAGE_CHUNKS				1024	// xenjk: was 256; past the VRAM budget chunks are smaller (vk_image.cpp)
#define IMAGE_CHUNK_OVER_BUDGET		( 16 * 1024 * 1024 )	// xenjk: the least a chunk past the budget takes

#define TESS_XYZ						( 1 )
#define TESS_RGBA0 						( 2 )
#define TESS_RGBA1 						( 4 )
#define TESS_RGBA2 						( 8 )
#define TESS_ST0   						( 16 )
#define TESS_ST1   						( 32 )
#define TESS_ST2   						( 64 )
#define TESS_NNN   						( 128 )
#define TESS_VPOS  						( 256 )	// uniform with eyePos
#define TESS_ENV   						( 512 )	// mark shader stage with environment mapping

#ifdef USE_VK_PBR
#define TESS_TANGENT   					( 1024 )
#define TESS_LIGHTDIR   				( 2048 ) 

#define PBR_HAS_NORMALMAP				( 1 )
#define PBR_HAS_PHYSICALMAP				( 2 )
#define PBR_HAS_SPECULARMAP				( 4 )
#define PBR_HAS_DELUXEMAP				( 8 )
#define PBR_HAS_PARALLAX				( 16 )
#define PBR_HAS_DETAILNORMAL			( 32 )	// detailNormalMap (r_pbrMaterials 1)
#define PBR_HAS_MATERIALMASK			( 64 )	// materialMask (16)
#define PBR_HAS_DETAILMAP				( 128 )	// detailMap (32)
#define PBR_HAS_EMISSIVE				( 256 )	// emissiveMap (64)
#define PBR_HAS_TINT					( 512 )	// tintMask (128)
#define PBR_HAS_LAYERS					( 1024 )	// layer + layerMask (512)

#define PBR_MAX_LAYERS					4
#define PBR_LAYER_MAX_SIZE				1024	// layer arrays: every layer resampled to the largest, at most this

// stage material features (r_pbrMaterials bits 2, 4, 8, 256; toon r_toon): gen_frag's material_mode, any combination
#define PBR_MATERIAL_NONE				0
#define PBR_MATERIAL_SUBSURFACE			1
#define PBR_MATERIAL_HAIR				2
#define PBR_MATERIAL_SHEEN				4
#define PBR_MATERIAL_EYE				8
#define PBR_MATERIAL_TOON				16		// toon / cel shading (r_toon, not an r_pbrMaterials bit)
#define PBR_MATERIAL_FMA_BODY			32		// FMA Mobile character_shader (exclusive material model)
#define PBR_MATERIAL_FMA_FACE			64		// FMA Mobile Face SDF (exclusive material model)

// roughnessEncoding <perceptual|alpha|metalpow>: how a stage's roughness maps store roughness (gen_frag
// roughness_encoding); the shaders work in perceptual roughness r with GGX alpha = r^2
#define PBR_ROUGHNESS_PERCEPTUAL		0		// stored = r (default; UE, glTF)
#define PBR_ROUGHNESS_ALPHA				1		// stored = alpha = r^2
#define PBR_ROUGHNESS_METALPOW			2		// stored = r^(2 - metal)

// r_pbrMaterials bits
#define PBR_FEATURE_DETAILNORMAL		1
#define PBR_FEATURE_SUBSURFACE			2
#define PBR_FEATURE_HAIR				4
#define PBR_FEATURE_SHEEN				8
#define PBR_FEATURE_MASK				16
#define PBR_FEATURE_DETAILMAP			32
#define PBR_FEATURE_EMISSIVE			64
#define PBR_FEATURE_TINT				128
#define PBR_FEATURE_EYE					256
#define PBR_FEATURE_LAYERS				512

#define PHYS_NONE						( 1 )
#define PHYS_RMO						( 2 )
#define PHYS_RMOS   					( 4 )
#define PHYS_MOXR   					( 8 )
#define PHYS_MOSR   					( 16 )
#define PHYS_ORM  						( 32 )	
#define PHYS_ORMS   					( 64 )	
#define PHYS_NORMAL   					( 128 )	
#define PHYS_NORMALHEIGHT				( 256 )	
#define PHYS_SPECGLOSS					( 512 )	

#define LIGHTDEF_USE_LIGHTMAP			0x0001
#define LIGHTDEF_USE_LIGHT_VECTOR		0x0002
#define LIGHTDEF_USE_LIGHT_VERTEX		0x0004
#define LIGHTDEF_LIGHTTYPE_MASK			LIGHTDEF_USE_LIGHTMAP | LIGHTDEF_USE_LIGHT_VECTOR | LIGHTDEF_USE_LIGHT_VERTEX

#define BUFFER_OFFSET(i)				((char *)NULL + (i))

#define ByteToFloat(a)					((float)(a) * 1.0f/255.0f)
#define FloatToByte(a)					(byte)((a) * 255.0f)

#define RGBtosRGB(a)					(((a) < 0.0031308f) ? (12.92f * (a)) : (1.055f * pow((a), 0.41666f) - 0.055f))
#define sRGBtoRGB(a)					(((a) <= 0.04045f)  ? ((a) / 12.92f) : (pow((((a) + 0.055f) / 1.055f), 2.4)) )
#endif

typedef struct textureMapType_s {
	uint32_t			type;
	const char			*suffix;
	VkComponentMapping	swizzle;
} textureMapType_t;

const textureMapType_t textureMapTypes[] = {
	{ NULL,					"",			{ VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY, } },
#ifdef USE_VK_PBR
	{ PHYS_RMO,				"_rmo",		{ VK_COMPONENT_SWIZZLE_B, VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G, VK_COMPONENT_SWIZZLE_ONE,	} },
	{ PHYS_RMOS,			"_rmos",	{ VK_COMPONENT_SWIZZLE_B, VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G, VK_COMPONENT_SWIZZLE_A, } },
	{ PHYS_MOXR,			"_moxr",	{ VK_COMPONENT_SWIZZLE_G, VK_COMPONENT_SWIZZLE_A, VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_ONE } },
	{ PHYS_MOSR,			"_mosr",	{ VK_COMPONENT_SWIZZLE_G, VK_COMPONENT_SWIZZLE_A, VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_B } },
	{ PHYS_ORM,				"_orm",		{ VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY } },
	{ PHYS_ORMS,			"_orms",	{ VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY } },
	{ PHYS_NORMAL,			"_n",		{ VK_COMPONENT_SWIZZLE_A, VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_R } },
	{ PHYS_NORMALHEIGHT,	"_nh",		{ VK_COMPONENT_SWIZZLE_A, VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_R } },
#endif
};

// extra math
#define DotProduct4( a , b )			((a)[0]*(b)[0] + (a)[1]*(b)[1] + (a)[2]*(b)[2] + (a)[3]*(b)[3])
#define VectorScale4( a , b , c )		((c)[0]=(a)[0]*(b),(c)[1]=(a)[1]*(b),(c)[2]=(a)[2]*(b),(c)[3]=(a)[3]*(b))
#define Vector4Set( v, x, y, z, w )		((v)[0]=(x),(v)[1]=(y),(v)[2]=(z),v[3]=(w))
#define Vector4Copy( a, b )				((b)[0]=(a)[0],(b)[1]=(a)[1],(b)[2]=(a)[2],(b)[3]=(a)[3])
#define LERP( a, b, w )					((a)*(1.0f-(w))+(b)*(w))
#define LUMA( r, g, b )					(0.2126f*(r)+0.7152f*(g)+0.0722f*(b))
#define EPSILON 1e-6f
#ifndef SGN
#define SGN( x )						(((x) >= 0) ? !!(x) : -1)
#endif

// shaders
#define GLS_SRCBLEND_ZERO						0x00000001
#define GLS_SRCBLEND_ONE						0x00000002
#define GLS_SRCBLEND_DST_COLOR					0x00000003
#define GLS_SRCBLEND_ONE_MINUS_DST_COLOR		0x00000004
#define GLS_SRCBLEND_SRC_ALPHA					0x00000005
#define GLS_SRCBLEND_ONE_MINUS_SRC_ALPHA		0x00000006
#define GLS_SRCBLEND_DST_ALPHA					0x00000007
#define GLS_SRCBLEND_ONE_MINUS_DST_ALPHA		0x00000008
#define GLS_SRCBLEND_ALPHA_SATURATE				0x00000009
#define	GLS_SRCBLEND_BITS		    			0x0000000f

#define GLS_DSTBLEND_ZERO						0x00000010
#define GLS_DSTBLEND_ONE						0x00000020
#define GLS_DSTBLEND_SRC_COLOR					0x00000030
#define GLS_DSTBLEND_ONE_MINUS_SRC_COLOR		0x00000040
#define GLS_DSTBLEND_SRC_ALPHA					0x00000050
#define GLS_DSTBLEND_ONE_MINUS_SRC_ALPHA		0x00000060
#define GLS_DSTBLEND_DST_ALPHA					0x00000070
#define GLS_DSTBLEND_ONE_MINUS_DST_ALPHA		0x00000080
#define	GLS_DSTBLEND_BITS					    0x000000f0

#define GLS_BLEND_BITS							( GLS_SRCBLEND_BITS | GLS_DSTBLEND_BITS )

#define GLS_DEPTHMASK_TRUE						0x00000100

#define GLS_POLYMODE_LINE						0x00001000

#define GLS_DEPTHTEST_DISABLE					0x00010000
#define GLS_DEPTHFUNC_EQUAL						0x00020000

#define GLS_ATEST_GT_0							0x10000000
#define GLS_ATEST_LT_80							0x20000000
#define GLS_ATEST_GE_80							0x40000000
#define GLS_ATEST_GE_C0							0x80000000
#define	GLS_ATEST_BITS					    	0xF0000000

#define GLS_DEFAULT								GLS_DEPTHMASK_TRUE

#ifndef GL_REPEAT
#define GL_REPEAT				0x2901
#endif
#ifndef GL_CLAMP
#define GL_CLAMP				0x2900
#endif

typedef enum {
	TYPE_COLOR_WHITE,
	TYPE_COLOR_GREEN,
	TYPE_COLOR_RED,
#ifdef USE_VK_LIGHTGRID
	TYPE_LIGHTGRID_DEBUG,
#endif
	TYPE_FOG_ONLY,
	TYPE_DOT,
	TYPE_REFRACTION,

	TYPE_SINGLE_TEXTURE_LIGHTING,
	TYPE_SINGLE_TEXTURE_LIGHTING_LINEAR,

	TYPE_SINGLE_TEXTURE_DF,
	TYPE_SINGLE_TEXTURE_IDENTITY,

	TYPE_GENERIC_BEGIN,
	TYPE_SINGLE_TEXTURE = TYPE_GENERIC_BEGIN,
	TYPE_SINGLE_TEXTURE_ENV,

	TYPE_MULTI_TEXTURE_MUL2,
	TYPE_MULTI_TEXTURE_MUL2_ENV,
	TYPE_MULTI_TEXTURE_ADD2_IDENTITY,
	TYPE_MULTI_TEXTURE_ADD2_IDENTITY_ENV,
	TYPE_MULTI_TEXTURE_ADD2,
	TYPE_MULTI_TEXTURE_ADD2_ENV,

	TYPE_MULTI_TEXTURE_MUL3,
	TYPE_MULTI_TEXTURE_MUL3_ENV,
	TYPE_MULTI_TEXTURE_ADD3_IDENTITY,
	TYPE_MULTI_TEXTURE_ADD3_IDENTITY_ENV,
	TYPE_MULTI_TEXTURE_ADD3,
	TYPE_MULTI_TEXTURE_ADD3_ENV,

	TYPE_BLEND2_ADD,
	TYPE_BLEND2_ADD_ENV,
	TYPE_BLEND2_MUL,
	TYPE_BLEND2_MUL_ENV,
	TYPE_BLEND2_ALPHA,
	TYPE_BLEND2_ALPHA_ENV,
	TYPE_BLEND2_ONE_MINUS_ALPHA,
	TYPE_BLEND2_ONE_MINUS_ALPHA_ENV,
	TYPE_BLEND2_MIX_ALPHA,
	TYPE_BLEND2_MIX_ALPHA_ENV,
	TYPE_BLEND2_MIX_ONE_MINUS_ALPHA,
	TYPE_BLEND2_MIX_ONE_MINUS_ALPHA_ENV,

	TYPE_BLEND2_DST_COLOR_SRC_ALPHA,
	TYPE_BLEND2_DST_COLOR_SRC_ALPHA_ENV,

	TYPE_BLEND3_ADD,
	TYPE_BLEND3_ADD_ENV,
	TYPE_BLEND3_MUL,
	TYPE_BLEND3_MUL_ENV,
	TYPE_BLEND3_ALPHA,
	TYPE_BLEND3_ALPHA_ENV,
	TYPE_BLEND3_ONE_MINUS_ALPHA,
	TYPE_BLEND3_ONE_MINUS_ALPHA_ENV,
	TYPE_BLEND3_MIX_ALPHA,
	TYPE_BLEND3_MIX_ALPHA_ENV,
	TYPE_BLEND3_MIX_ONE_MINUS_ALPHA,
	TYPE_BLEND3_MIX_ONE_MINUS_ALPHA_ENV,

	TYPE_BLEND3_DST_COLOR_SRC_ALPHA,
	TYPE_BLEND3_DST_COLOR_SRC_ALPHA_ENV,

	TYPE_GENERIC_END = TYPE_BLEND3_MIX_ONE_MINUS_ALPHA_ENV

} Vk_Shader_Type;

// used with cg_shadows == 2
typedef enum {
	SHADOW_DISABLED,
	SHADOW_EDGES,
	SHADOW_FS_QUAD,
} Vk_Shadow_Phase;

typedef enum {
	TRIANGLE_LIST = 0,
	TRIANGLE_STRIP,
	LINE_LIST,
	POINT_LIST
} Vk_Primitive_Topology;

// Instance
extern PFN_vkGetInstanceProcAddr						qvkGetInstanceProcAddr;
extern PFN_vkCreateInstance							    qvkCreateInstance;
extern PFN_vkEnumerateInstanceExtensionProperties		qvkEnumerateInstanceExtensionProperties;
extern PFN_vkCreateDevice								qvkCreateDevice;
extern PFN_vkDestroyInstance							qvkDestroyInstance;
extern PFN_vkEnumerateDeviceExtensionProperties	    	qvkEnumerateDeviceExtensionProperties;
extern PFN_vkEnumeratePhysicalDevices					qvkEnumeratePhysicalDevices;
extern PFN_vkGetDeviceProcAddr							qvkGetDeviceProcAddr;
extern PFN_vkGetPhysicalDeviceFeatures					qvkGetPhysicalDeviceFeatures;
extern PFN_vkGetPhysicalDeviceFormatProperties			qvkGetPhysicalDeviceFormatProperties;
extern PFN_vkGetPhysicalDeviceMemoryProperties			qvkGetPhysicalDeviceMemoryProperties;
extern PFN_vkGetPhysicalDeviceProperties				qvkGetPhysicalDeviceProperties;
extern PFN_vkGetPhysicalDeviceQueueFamilyProperties	    qvkGetPhysicalDeviceQueueFamilyProperties;
extern PFN_vkDestroySurfaceKHR							qvkDestroySurfaceKHR;
extern PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR	qvkGetPhysicalDeviceSurfaceCapabilitiesKHR;
extern PFN_vkGetPhysicalDeviceSurfaceFormatsKHR		    qvkGetPhysicalDeviceSurfaceFormatsKHR;
extern PFN_vkGetPhysicalDeviceSurfacePresentModesKHR	qvkGetPhysicalDeviceSurfacePresentModesKHR;
extern PFN_vkGetPhysicalDeviceSurfaceSupportKHR		    qvkGetPhysicalDeviceSurfaceSupportKHR;
#ifdef USE_VK_VALIDATION
	#ifdef USE_DEBUG_REPORT
		extern PFN_vkCreateDebugReportCallbackEXT				qvkCreateDebugReportCallbackEXT;
		extern PFN_vkDestroyDebugReportCallbackEXT				qvkDestroyDebugReportCallbackEXT;
	#endif
	#ifdef USE_DEBUG_UTILS
		extern PFN_vkCreateDebugUtilsMessengerEXT				qvkCreateDebugUtilsMessengerEXT;
		extern PFN_vkDestroyDebugUtilsMessengerEXT				qvkDestroyDebugUtilsMessengerEXT;
	#endif
#endif
extern PFN_vkAllocateCommandBuffers					    qvkAllocateCommandBuffers;
extern PFN_vkAllocateDescriptorSets					    qvkAllocateDescriptorSets;
extern PFN_vkAllocateMemory							    qvkAllocateMemory;
extern PFN_vkBeginCommandBuffer					    	qvkBeginCommandBuffer;
extern PFN_vkBindBufferMemory							qvkBindBufferMemory;
extern PFN_vkBindImageMemory							qvkBindImageMemory;
extern PFN_vkCmdBeginRenderPass					    	qvkCmdBeginRenderPass;
extern PFN_vkCmdBindDescriptorSets						qvkCmdBindDescriptorSets;
extern PFN_vkCmdBindIndexBuffer					    	qvkCmdBindIndexBuffer;
extern PFN_vkCmdBindPipeline							qvkCmdBindPipeline;
extern PFN_vkCmdBindVertexBuffers						qvkCmdBindVertexBuffers;
extern PFN_vkCmdBlitImage								qvkCmdBlitImage;
extern PFN_vkCmdClearAttachments						qvkCmdClearAttachments;
extern PFN_vkCmdCopyBuffer								qvkCmdCopyBuffer;
extern PFN_vkCmdCopyBufferToImage						qvkCmdCopyBufferToImage;
extern PFN_vkCmdCopyImage								qvkCmdCopyImage;
extern PFN_vkCmdCopyImageToBuffer                       qvkCmdCopyImageToBuffer;
extern PFN_vkCmdDraw									qvkCmdDraw;
extern PFN_vkCmdDrawIndexed						    	qvkCmdDrawIndexed;
extern PFN_vkCmdEndRenderPass							qvkCmdEndRenderPass;
extern PFN_vkCmdPipelineBarrier					    	qvkCmdPipelineBarrier;
extern PFN_vkCmdPushConstants							qvkCmdPushConstants;
extern PFN_vkCmdSetDepthBias							qvkCmdSetDepthBias;
extern PFN_vkCmdSetScissor								qvkCmdSetScissor;
extern PFN_vkCmdSetViewport						    	qvkCmdSetViewport;
extern PFN_vkCreateBuffer								qvkCreateBuffer;
extern PFN_vkCreateCommandPool							qvkCreateCommandPool;
extern PFN_vkCreateDescriptorPool						qvkCreateDescriptorPool;
extern PFN_vkCreateDescriptorSetLayout					qvkCreateDescriptorSetLayout;
extern PFN_vkCreateFence								qvkCreateFence;
extern PFN_vkCreateFramebuffer							qvkCreateFramebuffer;
extern PFN_vkCreateGraphicsPipelines					qvkCreateGraphicsPipelines;
extern PFN_vkCreateImage								qvkCreateImage;
extern PFN_vkCreateImageView							qvkCreateImageView;
extern PFN_vkCreatePipelineLayout						qvkCreatePipelineLayout;
extern PFN_vkCreatePipelineCache						qvkCreatePipelineCache;
extern PFN_vkGetPipelineCacheData						qvkGetPipelineCacheData;
extern PFN_vkCreateRenderPass							qvkCreateRenderPass;
extern PFN_vkCreateSampler								qvkCreateSampler;
extern PFN_vkCreateSemaphore							qvkCreateSemaphore;
extern PFN_vkCreateShaderModule				    		qvkCreateShaderModule;
extern PFN_vkDestroyBuffer								qvkDestroyBuffer;
extern PFN_vkDestroyCommandPool					    	qvkDestroyCommandPool;
extern PFN_vkDestroyDescriptorPool						qvkDestroyDescriptorPool;
extern PFN_vkDestroyDescriptorSetLayout			    	qvkDestroyDescriptorSetLayout;
extern PFN_vkDestroyPipelineCache						qvkDestroyPipelineCache;
extern PFN_vkDestroyDevice								qvkDestroyDevice;
extern PFN_vkDestroyFence								qvkDestroyFence;
extern PFN_vkDestroyFramebuffer					    	qvkDestroyFramebuffer;
extern PFN_vkDestroyImage								qvkDestroyImage;
extern PFN_vkDestroyImageView							qvkDestroyImageView;
extern PFN_vkDestroyPipeline							qvkDestroyPipeline;
extern PFN_vkDestroyPipelineLayout						qvkDestroyPipelineLayout;
extern PFN_vkDestroyRenderPass							qvkDestroyRenderPass;
extern PFN_vkDestroySampler						    	qvkDestroySampler;
extern PFN_vkDestroySemaphore							qvkDestroySemaphore;
extern PFN_vkDestroyShaderModule						qvkDestroyShaderModule;
extern PFN_vkDeviceWaitIdle						    	qvkDeviceWaitIdle;
extern PFN_vkEndCommandBuffer							qvkEndCommandBuffer;
extern PFN_vkResetCommandBuffer							qvkResetCommandBuffer;
extern PFN_vkFreeCommandBuffers					    	qvkFreeCommandBuffers;
extern PFN_vkFreeDescriptorSets					    	qvkFreeDescriptorSets;
extern PFN_vkFreeMemory							    	qvkFreeMemory;
extern PFN_vkGetBufferMemoryRequirements				qvkGetBufferMemoryRequirements;
extern PFN_vkGetDeviceQueue						    	qvkGetDeviceQueue;
extern PFN_vkGetImageMemoryRequirements			    	qvkGetImageMemoryRequirements;
extern PFN_vkGetImageSubresourceLayout					qvkGetImageSubresourceLayout;
extern PFN_vkInvalidateMappedMemoryRanges				qvkInvalidateMappedMemoryRanges;
extern PFN_vkMapMemory									qvkMapMemory;
extern PFN_vkUnmapMemory                                qvkUnmapMemory;
extern PFN_vkQueueSubmit								qvkQueueSubmit;
extern PFN_vkQueueWaitIdle								qvkQueueWaitIdle;
extern PFN_vkResetDescriptorPool						qvkResetDescriptorPool;
extern PFN_vkResetFences								qvkResetFences;
extern PFN_vkUpdateDescriptorSets						qvkUpdateDescriptorSets;
extern PFN_vkCmdPushDescriptorSetKHR					qvkCmdPushDescriptorSetKHR;	// VK_KHR_push_descriptor
// every descriptor write passes through vk_record_descriptor_writes, which keeps each one-image set's
// image info, so the material set can be pushed from the sets the C side still tracks per slot
void vk_record_descriptor_writes( uint32_t count, const VkWriteDescriptorSet *writes );
#define qvkUpdateDescriptorSets( dev, n, w, c, cp ) ( vk_record_descriptor_writes( (n), (w) ), qvkUpdateDescriptorSets( (dev), (n), (w), (c), (cp) ) )
void vk_bind_main_descriptor_sets( VkPipelineLayout layout, const VkDescriptorSet *current, uint32_t start, uint32_t end,
	uint32_t offsetCount, const uint32_t *offsets, qboolean force );
void vk_restore_main_descriptor_sets( void );
extern PFN_vkWaitForFences								qvkWaitForFences;
extern PFN_vkAcquireNextImageKHR						qvkAcquireNextImageKHR;
extern PFN_vkCreateSwapchainKHR				    		qvkCreateSwapchainKHR;
extern PFN_vkDestroySwapchainKHR						qvkDestroySwapchainKHR;
extern PFN_vkGetSwapchainImagesKHR						qvkGetSwapchainImagesKHR;
extern PFN_vkQueuePresentKHR							qvkQueuePresentKHR;

extern PFN_vkGetBufferMemoryRequirements2KHR			qvkGetBufferMemoryRequirements2KHR;
extern PFN_vkGetImageMemoryRequirements2KHR				qvkGetImageMemoryRequirements2KHR;

extern PFN_vkDebugMarkerSetObjectNameEXT				qvkDebugMarkerSetObjectNameEXT;

extern PFN_vkCmdClearColorImage							qvkCmdClearColorImage;

void Matrix16Identity( mat4_t out );
void Matrix16Copy( const mat4_t in, mat4_t out );

#ifdef USE_VK_IMGUI
extern PFN_vkFlushMappedMemoryRanges					qvkFlushMappedMemoryRanges;
extern PFN_vkResetCommandPool							qvkResetCommandPool;
#endif

extern PFN_vkCmdDrawIndirect						qvkCmdDrawIndirect;
extern PFN_vkCmdDrawIndexedIndirect						qvkCmdDrawIndexedIndirect;
extern PFN_vkCmdDrawIndexedIndirectCount				qvkCmdDrawIndexedIndirectCount;
extern PFN_vkCmdDispatch								qvkCmdDispatch;
extern PFN_vkCreateComputePipelines						qvkCreateComputePipelines;

typedef union floatint_u
{
	int32_t		i;
	uint32_t	u;
	float		f;
	byte		b[4];
} floatint_t;

typedef struct vk_storage_buffer_s {
	VkBuffer			buffer;
	byte				*buffer_ptr;
	VkDeviceMemory		memory;
	VkDescriptorSet		descriptor;
} vk_storage_buffer_t;

typedef enum {
	DEPTH_RANGE_NORMAL, // [0..1]
	DEPTH_RANGE_ZERO, // [0..0]
	DEPTH_RANGE_ONE, // [1..1]
	DEPTH_RANGE_WEAPON, // [0..0.3]
	DEPTH_RANGE_COUNT
} Vk_Depth_Range;

typedef enum {
	RENDER_PASS_MAIN = 0,
	RENDER_PASS_SCREENMAP,
	RENDER_PASS_POST_BLEND,
	RENDER_PASS_DGLOW,
	RENDER_PASS_CUBEMAP,
	RENDER_PASS_REFRACTION,
	RENDER_PASS_POST_1X,		// with MSAA: everything after the main view's single resolve (post composites, HUD) at 1x
	RENDER_PASS_SUN_SHADOW,		// sun shadow cascade layers: depth only, 1 sample, depth clamp, flipped culling
	RENDER_PASS_DEPTH_PREPASS,	// r_depthPrepass: opaque world depth inside the main render pass, no colour writes
	RENDER_PASS_CHAR_OCCLUDER,	// r_charOccHair: alpha-tested character stages' linear depth into the depth extract (MIN)
	RENDER_PASS_CHAR_HAIRMAP,	// r_charSelfShadowHairMap: the nearest character's hair, optical depth and its moments
	RENDER_PASS_WATER_MIRROR,	// r_sceneWaterChars: the characters mirrored in the water (tr_watermirror.cpp), r_sceneWaterCharsSamples
	RENDER_PASS_HAIR_OVERLAY,	// r_hairAfterUpscale: the characters' hair after DLSS, at the output's size, 4x MSAA (vk_hairoverlay.cpp)
	RENDER_PASS_COUNT
} renderPass_t;

typedef struct {
	uint32_t				state_bits; // GLS_XXX flags
	cullType_t				face_culling;// cullType_t

	qboolean				polygon_offset;
	qboolean				mirror;
	qboolean				vbo_ghoul2;
	qboolean				vbo_mdv;

	Vk_Shader_Type			shader_type;	
	Vk_Shadow_Phase			shadow_phase;
	Vk_Primitive_Topology	primitives;
	uint32_t				surface_sprite_flags;

	int fog_stage; // off, fog-in / fog-out
	int line_width;
	int abs_light;
	int allow_discard;

	int						vk_light_flags;

#ifdef USE_VK_PBR
	uint32_t				vk_pbr_flags;
#endif
	int						color_scale_x1000;	// unlit output colour scale x1000 (0 = 1.0): rend2's colorScale on unlit stages and the sky
	int						ao_mask;			// main pass, Ghoul2 surfaces: set stencil bit VK_STENCIL_AO_MASK (r_ssao_character)
#ifdef USE_VK_PBR
	int						material_mode;		// PBR_MATERIAL_* bits (gen_frag spec constant 22)
	int						layer_count;		// layered material layers (gen_frag spec constant 27)
	int						roughness_encoding;	// roughnessEncoding: PBR_ROUGHNESS_* (gen_frag spec constant 30)
#endif
	int						stage_sample_shading;	// r_stageSampleShading: a stage's Ghoul2 surface, shaded at every sample
	int						hair_fringe;			// composite only the samples below the solid hair cutoff
	int						clamp_white;		// the stage's geometry again, colour MIN white: clips a float target's blend past white
} Vk_Pipeline_Def;

typedef struct VK_Pipeline {
	Vk_Pipeline_Def def;
	VkPipeline		handle[RENDER_PASS_COUNT];
} VK_Pipeline_t;

// this structure must be in sync with shader uniforms!
typedef struct {
	float	mvp[16];
} pushConst;

struct vkRenderPassDef_t {
	VkAttachmentDescription attachments[3];
	struct {
		VkAttachmentReference	color;
		VkAttachmentReference	depth;
		VkAttachmentReference	resolve;
	} attachment_ref;
	VkSubpassDescription	subpass;
	uint32_t				subpass_count;
	VkSubpassDependency		dependencies[2];
	uint32_t				attachmentCount;
	uint32_t				dependencyCount;
};

struct vkRenderPass_t {
	const char			*name;
	vkRenderPassDef_t	def;
	VkRenderPass		handle;
};

typedef struct vkUniform_s {
	// light/env/material parameters:
	vec4_t eyePos;
	vec4_t lightPos;
	vec4_t lightColor; // rgb + 1/(r*r)
	vec4_t lightVector;

	// fog parameters:
	union {
		struct {
			vec4_t fogDistanceVector;
			vec4_t fogDepthVector;
			vec4_t fogEyeT;
			vec4_t fogColor;
		} fog;

		struct {
			vktcMod_t tcMod;
			vktcGen_t tcGen;
		} refraction;
	};
} vkUniform_t;

typedef struct {
	VkSamplerAddressMode address_mode; // clamp/repeat texture addressing mode

	int gl_mag_filter; // GL_XXX mag filter
	int gl_min_filter; // GL_XXX min filter

	qboolean max_lod_1_0; // fixed 1.0 lod
	qboolean noAnisotropy;
} Vk_Sampler_Def;

struct ImageChunk_t {
	VkDeviceMemory memory;
	uint32_t used;
	uint32_t size;
	uint32_t items;
	qboolean system;	// xenjk: in system memory (the device had no room); chosen only when the device still has none
};

struct Image_Upload_Data  {
	byte *buffer;
	int buffer_size;
	int mip_levels;
	int base_level_width;
	int base_level_height;
};

extern int vkSamples;
extern int vkMaxSamples;

extern unsigned char s_intensitytable[256];
extern unsigned char s_gammatable[256];
extern unsigned char s_gammatable_linear[256];

// Vk_World contains vulkan resources/state requested by the game code.
// It is reinitialized on a map change.
typedef struct {
	// memory allocations.
	int				num_image_chunks;
	ImageChunk_t	image_chunks[MAX_IMAGE_CHUNKS];

	// This flag is used to decide whether framebuffer's depth attachment should be cleared
	// with vmCmdClearAttachment (dirty_depth_attachment != 0), or it have just been
	// cleared by render pass instance clear op (dirty_depth_attachment == 0).
	int dirty_depth_attachment;

	// MVP
	float modelview_transform[16]  QALIGN(16);
} Vk_World;

typedef struct vk_tess_s {
	VkCommandBuffer		command_buffer;

	VkSemaphore			image_acquired;
	uint32_t			swapchain_image_index;
	qboolean			swapchain_image_acquired;
	qboolean			swapchain_first_use;	// this frame's first command buffer moves its swapchain image out of UNDEFINED
	qboolean			acquire_waited;			// a render scene's split submit (that buffer) already waited on image_acquired
#ifdef USE_UPLOAD_QUEUE
	VkSemaphore			rendering_finished2;
#endif
	VkFence				rendering_finished_fence;
	qboolean			waitForFence;
	
	VkBuffer			vertex_buffer;
	byte				*vertex_buffer_ptr; // pointer to mapped vertex buffer
	VkDeviceSize		vertex_buffer_offset; // moved to uint32_t in q3e:63d6d7402d78254bebe28035006fe600f645c8de

	VkBuffer			indirect_buffer;
	byte				*indirect_buffer_ptr; // pointer to mapped indirect buffer
	VkDeviceSize		indirect_buffer_offset;

	VkDescriptorSet		uniform_descriptor;

	VkDeviceSize		buf_offset[12];	// 10 is ok, bones & weights are ghoul2 vbo only anyway
	VkDeviceSize		vbo_offset[12];

	VkBuffer			curr_index_buffer;
	uint32_t			curr_index_offset;

	struct {
		uint32_t		start, end;
		VkDescriptorSet	current[VK_DESC_COUNT];			// 0:uniform, 1:color0, 2:color1, 3:color2, 4:fog, 5:brdf lut, 6:normal, 7:physical, 8:prefilterd envmap, !9:irradiance envmap
		uint32_t		offset[VK_DESC_UNIFORM_COUNT];	// 0:data, 1: camera, 2:light 3: entity, 4:ghoul2, 5:global
	} descriptor_set;
	
	uint32_t			num_indexes; // value from most recent vk_bind_index() call
	VkPipeline			last_pipeline;
	Vk_Depth_Range		depth_range;
	VkRect2D			scissor_rect;

	uint32_t			camera_ubo_offset;
	uint32_t			light_ubo_offset;
	uint32_t			entity_ubo_offset[REFENTITYNUM_WORLD + 1];
	uint32_t			bones_ubo_offset;
	uint32_t			fogs_ubo_offset;
} vk_tess_t;

// Vk_Instance contains engine-specific vulkan resources that persist entire renderer lifetime.
// This structure is initialized/deinitialized by vk_initialize/vk_shutdown functions correspondingly.
typedef struct {
	VkInstance			instance;
	VkPhysicalDevice	physical_device;
	VkSurfaceKHR		surface;
	VkSurfaceFormatKHR	base_format;
	VkSurfaceFormatKHR	present_format;

	// to prevent changes to rd-common, move these here
	char			renderer_string[MAX_STRING_CHARS];
	char			vendor_string[MAX_STRING_CHARS];
	char			version_string[MAX_STRING_CHARS];
	char			device_extensions_string[MAX_STRING_CHARS];
	char			instance_extensions_string[MAX_STRING_CHARS];

#ifdef USE_VK_VALIDATION
	#ifdef USE_DEBUG_REPORT
		VkDebugReportCallbackEXT debug_callback;
	#endif
	#ifdef USE_DEBUG_UTILS
		VkDebugUtilsMessengerEXT debug_utils_messenger;
	#endif
#endif

	uint32_t		queue_family_index;
	VkDevice		device;
	VkQueue			queue;
	uint32_t		compute_family_index;	// a compute-only queue family (async compute: a render scene's reflections), else ~0
	VkQueue			compute_queue;

	VkPhysicalDeviceMemoryProperties devMemProperties;

	VkSwapchainKHR	swapchain;
	uint32_t		swapchain_image_count;
	//uint32_t		swapchain_image_index;
	VkImage			swapchain_images[MAX_SWAPCHAIN_IMAGES];
	qboolean		swapchain_images_inited[MAX_SWAPCHAIN_IMAGES];
	VkImageView		swapchain_image_views[MAX_SWAPCHAIN_IMAGES];
	VkSemaphore		swapchain_rendering_finished[MAX_SWAPCHAIN_IMAGES];

	// sun shadow cascades (vk_sunshadow.cpp): layers 0..2; layer 3 is the character shadow atlas
	struct {
		VkImage			image;
		VkDeviceMemory	memory;
		VkImageView		array_view;
		VkImageView		layer_view[4];
		VkFramebuffer	framebuffer[4];
		VkRenderPass	render_pass;
		VkSampler		sampler;
		VkDescriptorSet	descriptor;
		int				size;
		qboolean		depthClamp;		// device feature, required for the cascades
		// r_sunShadowFarCache: the far cascade's static casters (the world, a render scene) kept in a layer of their
		// own and copied back while its view stays put (RB_RenderSunShadowCascades)
		// (r_sunShadowMidCache: the middle cascade too, the same way; the cache image's layer 0 the far one's, 1 the middle's)
		VkImage			cache;
		VkDeviceMemory	cacheMemory;
		uint32_t		cacheLayers;	// 2 when r_sunShadowMidCache was set as the cascades were made, else 1
		qboolean		prevLayers;		// r_sunShadowStep was set as the cascades were made: layers 4..6 hold the previous step's
		VkRenderPass	load_pass;		// as render_pass, loading the layer (the restored static casters)
		qboolean		cacheValid[2];
		float			cacheMvp[2][16];
		uint32_t		cacheKey[2];
	} sunShadow;

	// r_charSelfShadowHairMap (vk_sunshadow.cpp): the first self-shadow tile's hair as seen by its light, one colour
	// image at half the tile's size: r = optical depth, g, b = its first two moments in depth (u), a = nearest hair (MIN)
	struct {
		VkImage			image;
		VkDeviceMemory	memory;
		VkImageView		view;
		VkFramebuffer	framebuffer;
		VkRenderPass	render_pass;
		VkSampler		sampler;
		VkDescriptorSet	descriptor;
		VkFormat		format;
		int				size;
	} hairMap;

	// r_sceneWaterChars (tr_watermirror.cpp): the characters mirrored in the water, a fixed square the mirror view is cropped
	// onto (r_sceneWaterCharsSize): its samples (msImage, depth) resolved into image, whose levels the water samples
	struct {
		VkImage			image, depthImage, msImage;
		VkDeviceMemory	memory, depthMemory, msMemory;
		VkImageView		view, depthView, msView, level0View;	// view: every level (sampled); level0View: the pass's
		VkFramebuffer	framebuffer;
		VkRenderPass	render_pass;
		VkSampler		sampler;
		int				width, height, samples, levels;
	} waterMirror;

	// r_hairAfterUpscale (vk_hairoverlay.cpp): the characters' hair drawn again after DLSS, at the output's size, into
	// its own 4x MSAA colour and depth (the depth from the frame's first), resolved and put over DLSS's output
	struct {
		VkImage			msImage, depthImage, image;
		VkDeviceMemory	msMemory, depthMemory, memory;
		VkImageView		msView, depthView, view;
		VkFramebuffer	framebuffer;
		VkRenderPass	render_pass;
		VkSampler		sampler;
		VkDescriptorPool	pool;
		VkDescriptorSetLayout	depthSetLayout, compSetLayout;
		VkDescriptorSet	depthSet[NUM_COMMAND_BUFFERS], compSet[NUM_COMMAND_BUFFERS];
		VkPipelineLayout	depthLayout, compLayout;
		VkPipeline		depthPipe, compPipe;
		int				width, height, samples;	// width, height: the target (a tile, half the output's size each way)
		int				outWidth, outHeight;	// the output's size the tile was sized for
		int				originX, originY;		// the tile being drawn: its origin and size in output pixels
		int				tileW, tileH;
		qboolean		failed;
	} hairOverlay;
	qboolean		alphaToOne;		// device feature: r_hairAfterUpscale's pass writes a covered sample's alpha as 1

	// VK_KHR_present_wait (r_presentWait)
	qboolean		presentWaitAvailable;
	qboolean		materialPushSet;		// VK_KHR_push_descriptor on: the material maps are one pushed set
	VkDescriptorSetLayout	set_layout_material;
	uint64_t		presentId;			// last id given to vkQueuePresentKHR
	PFN_vkWaitForPresentKHR	waitForPresent;

	VkDeviceMemory	image_memory[MAX_ATTACHMENTS_IN_POOL];
	uint32_t		image_memory_count;

	VkCommandPool	command_pool;
#ifdef USE_UPLOAD_QUEUE
	VkCommandBuffer	staging_command_buffer;
#endif

	VkDescriptorSet	color_descriptor;
	VkDescriptorSet fsr_descriptor;
	VkImage         fsr_image;
	VkImageView     fsr_image_view;
	int             fsrWidth, fsrHeight;
	int             dlssWidth, dlssHeight;
	VkImage         dlss_image, dlss_world_image, dlss_ldr_image;
	VkImageView     dlss_image_view, dlss_world_view, dlss_ldr_view;
	VkDescriptorSet dlss_descriptor, dlss_world_descriptor;
	VkFormat        dlss_format;
	VkFormat        dlss_ldr_format;	// NGX's bounded input for an FP16 scene: A2B10G10R10 where blits support it, else RGBA8
	qboolean        dlssFrameReady;
	VkDescriptorSet bloom_image_descriptor[1 + VK_NUM_BLUR_PASSES * 2];
	VkDescriptorSet dglow_image_descriptor[1 + VK_NUM_BLUR_PASSES * 2];
	
	struct {
		VkImage				image;
		VkImageView			image_view;

#ifdef USE_VK_PBR
		VkImageView			sampler_view;
		VkDescriptorSet		sampler_descriptor;
		VkImageView			stencil_view;			// stencil aspect: the character mark read by depth extract
		VkDescriptorSet		stencil_descriptor;

		struct {
			qboolean			enabled;

			VkImage				image;
			VkImageView			image_view;
			VkDescriptorSet		descriptor;
			VkPipeline			pipeline;
			VkPipelineLayout	pipeline_layout;
			vkRenderPass_t		render_pass;
			VkFramebuffer		framebuffer;
			VkShaderModule		depth_extract_fs[2];
			// r_charOccHalfDepth: a copy at the character occlusion pass's half size (nearest texel of each 2x2), which
			// its extract and blurs read instead (vk_depth_extract_half)
			VkImage				halfImage;
			VkImageView			halfView;
			VkDescriptorSet		halfDescriptor;
			uint32_t			halfWidth, halfHeight;
		} extract;
#endif
	} depth;


	VkImage			msaa_image;
	VkImageView		msaa_image_view;

	// MSAA only: 1x depth for RENDER_PASS_POST_1X (HUD and later views after the main view's resolve)
	VkImage			post1x_depth_image;
	VkImageView		post1x_depth_image_view;

	VkImage			color_image;
	VkImageView		color_image_view;
	
	VkImage			refraction_extract_image;
	VkImageView		refraction_extract_image_view;
	VkImage			sceneRefract_image;			// r_sceneWaterRefract: the opaque frame under the water, half size (vk_scene_water_refract)
	VkImageView		sceneRefract_image_view;
	VkDescriptorSet	refraction_extract_descriptor;

	VkImage			bloom_image[1 + VK_NUM_BLUR_PASSES * 2];
	VkImageView		bloom_image_view[1 + VK_NUM_BLUR_PASSES * 2];

	VkImage			dglow_image[1 + VK_NUM_BLUR_PASSES * 2];
	VkImageView		dglow_image_view[1 + VK_NUM_BLUR_PASSES * 2];
	VkImage			dglow_msaa_image;
	VkImageView		dglow_msaa_image_view;

#ifdef VK_PBR_BRDFLUT
	VkImage			brdflut_image;
	VkImageView		brdflut_image_view;
	VkDescriptorSet brdflut_image_descriptor;
#endif

	// screenmap
	struct {
		VkImage			depth_image;
		VkImageView		depth_image_view;

		VkImage			color_image_msaa;
		VkImageView		color_image_view_msaa;

		VkDescriptorSet color_descriptor;
		VkImage			color_image;
		VkImageView		color_image_view;
	} screenMap;

	// cubemap
	struct {
		VkImage			depth_image;
		VkImageView		depth_image_view;

		VkDescriptorSet color_descriptor;
		VkImage			color_image;
		VkImageView		color_image_view[7];

		VkDescriptorSet	empty_blend_descriptor;	// VK_DESC_PBR_CUBEMAP without probes: the empty cubemap in every slot
		VkDescriptorSet	stage_blend_descriptor;	// the same for RDF_STAGE scenes: the stage cubemap
	} cubeMap;

#ifdef USE_VK_SSAO
	struct {
		struct {
			VkImage			image;
			VkImageView		image_view;
			VkDescriptorSet descriptor;
			VkPipeline		pipeline;
			VkPipelineLayout pipeline_layout;
		} extract;

		struct {
			VkImage			image;
			VkImageView		image_view;
			VkDescriptorSet descriptor;
			VkPipeline		pipeline;
			VkPipelineLayout pipeline_layout;
		} blur;

		struct {
			VkPipeline		pipeline;
		} blend;

		uint32_t		width;		// AO target size (half the screen with r_ssao_halfRes)
		uint32_t		height;
	} ssao;
#endif

	// render passes
	struct {
		struct {
			VkSubpassDependency shader_to_color;
			VkSubpassDependency color_to_shader; 
			VkSubpassDependency present_final; 
			VkSubpassDependency external_to_color;
			VkSubpassDependency color_to_external;
		} subpass_deps;

		vkRenderPass_t main;
		vkRenderPass_t main_reload;	// r_charAO / r_charContactShadows: the main pass again after the prepass's occlusion (load)
		vkRenderPass_t char_occluder;	// r_charOccHair: the depth extract image loaded, alpha-tested character depth MIN-blended
		vkRenderPass_t main_keep;	// the main pass storing its MSAA colour for main_reload
		vkRenderPass_t post1x;		// MSAA only: color_image (load) + 1x depth (clear)
		vkRenderPass_t gamma;
		vkRenderPass_t fsr;
		vkRenderPass_t screenmap;
		vkRenderPass_t capture;
#ifdef VK_PBR_BRDFLUT
		vkRenderPass_t brdflut;
#endif
		
		vkRenderPass_t cubemap;

		struct {
			vkRenderPass_t blend;
		} postfx;

		struct {
			vkRenderPass_t extract;
		} refraction;

		struct {
			vkRenderPass_t blur[VK_NUM_BLUR_PASSES * 2];
			vkRenderPass_t extract;
			vkRenderPass_t blend;
		} bloom;

		struct {
			vkRenderPass_t blur[VK_NUM_BLUR_PASSES * 2];
			vkRenderPass_t extract;
			vkRenderPass_t blend;
		} dglow;

#ifdef USE_VK_SSAO
		struct {
			vkRenderPass_t blur;
			vkRenderPass_t extract;
		} ssao;
#endif
	} render_pass;

	struct {
		VkImage		image;
		VkImageView image_view;
	} capture;


	// framebuffers
	struct {
		VkFramebuffer main[MAX_SWAPCHAIN_IMAGES];
		VkFramebuffer post1x;
		VkFramebuffer gamma[MAX_SWAPCHAIN_IMAGES];
		VkFramebuffer fsr;
		VkFramebuffer screenmap;
		VkFramebuffer capture;
#ifdef VK_PBR_BRDFLUT
		VkFramebuffer brdflut;
#endif

		VkFramebuffer cubemap[6];

		struct {
			VkFramebuffer blur[VK_NUM_BLUR_PASSES * 2];
			VkFramebuffer extract;
		} bloom;

		struct {
			VkFramebuffer blur[VK_NUM_BLUR_PASSES * 2];
			VkFramebuffer extract;
		} dglow;

#ifdef USE_VK_SSAO
		struct {
			VkFramebuffer blur;
			VkFramebuffer extract;
		} ssao;
#endif
	} framebuffers;

#ifdef USE_UPLOAD_QUEUE
	VkSemaphore rendering_finished;	// reference to vk.cmd->rendering_finished2
	VkSemaphore image_uploaded2;
	VkSemaphore image_uploaded;		// reference to vk.image_uploaded2
#endif

	vk_tess_t tess[NUM_COMMAND_BUFFERS], *cmd;
	int cmd_index;

	vk_storage_buffer_t storage;

	uint32_t uniform_item_size;
	uint32_t uniform_alignment;
	uint32_t storage_alignment;

	uint32_t uniform_camera_item_size;
	uint32_t uniform_global_item_size;
	uint32_t uniform_light_item_size;
	uint32_t uniform_entity_item_size;
	uint32_t uniform_fogs_item_size;

	uint32_t ghoul2_vbo_stride;
	uint32_t mdv_vbo_stride;

#ifdef USE_VK_LIGHTGRID
	struct {
		vec3_t					origin;
		vec3_t					size;
		int						bounds[3];
		uint32_t				numSamples;

		vk_storage_buffer_t		ssbo;
		VkShaderModule			shader_fs;
		VkShaderModule			shader_vs;
		uint32_t				pipeline[LIGHTGRID_DEBUG_MODE_COUNT]; // index 0 is unused
		VkPipelineLayout		pipeline_layout;
	} lightgrid;
#endif

	struct {
		VkBuffer		vertex_buffer;
		VkDeviceMemory	buffer_memory;
	} vbo;

#ifdef USE_VBO_SS
	vk_storage_buffer_t surface_sprites_ssbo[MAX_SUB_BSP + 1];
	uint32_t			surface_sprites_ssbo_item_size;
#endif

	// statistics
	struct {
		VkDeviceSize	vertex_buffer_max;
		uint32_t		push_size;
		uint32_t		push_size_max;
	} stats;

	// host visible memory that holds vertex, index and uniform data
	VkDeviceMemory		geometry_buffer_memory;
	VkDeviceSize		geometry_buffer_size;
	VkDeviceSize		geometry_buffer_size_new;

	// host visible memory that holds indirect drawdata
	VkDeviceMemory		indirect_buffer_memory;
	VkDeviceSize		indirect_buffer_size;
	VkDeviceSize		indirect_buffer_size_new;

	VkDescriptorPool		descriptor_pool;
	VkDescriptorPool		image_pools[VK_IMAGE_POOLS_MAX];	// overflow once descriptor_pool is full (vk_alloc_descriptor_set)
	uint32_t				num_image_pools;
	VkDescriptorSetLayout	set_layout_sampler;		// combined image sampler
	VkDescriptorSetLayout	set_layout_cubemap;		// VK_CUBEMAP_BLEND_PROBES combined image samplers (reflection probes)
	VkDescriptorSetLayout	set_layout_uniform;		// dynamic uniform buffer
	VkDescriptorSetLayout	set_layout_storage;		// feedback buffer
	VkDescriptorSetLayout	set_layout_storage_static;

#ifdef VK_COMPUTE_NORMALMAP
	VkDescriptorSetLayout	set_layout_compute_normalmap;
	VkPipelineLayout		pipeline_layout_compute_normalmap;
	VkPipeline				compute_normalmap_pipeline;
#endif

	// pipeline(s)
	VkPipelineLayout pipeline_layout;				// default shaders
	VkPipelineLayout pipeline_layout_storage;		// flare test shader layout
#ifdef USE_VBO_SS
	VkPipelineLayout pipeline_layout_surface_sprite;// surface sprites
#endif
	VkPipelineLayout pipeline_layout_post_process;	// post-processing
	VkPipelineLayout pipeline_layout_blend;			// post-processing
	VkPipelineLayout pipeline_layout_smoke;			// r_smoke: depth extract + cell atlas, fragment push constants
#ifdef VK_PBR_BRDFLUT
	VkPipelineLayout pipeline_layout_brdflut;
#endif

	VkPipeline gamma_pipeline;
	VkPipeline fsr_easu_pipeline;
	VkPipeline bloom_extract_pipeline;
	VkPipeline bloom_blur_pipeline[VK_NUM_BLUR_PASSES * 2]; // horizontal & vertical pairs
	VkPipeline bloom_blend_pipeline;
	VkPipeline capture_pipeline;
	VkPipeline dglow_blur_pipeline[VK_NUM_BLUR_PASSES * 2]; // horizontal & vertical pairs
	VkPipeline dglow_blend_pipeline;
	// the same blends at 1x in RENDER_PASS_POST_1X (MSAA only)
	VkPipeline bloom_blend_pipeline_1x;
	VkPipeline dglow_blend_pipeline_1x;
	VkPipeline ssao_blend_pipeline_1x;
	VkPipeline smoke_pipeline_1x;					// r_smoke (vk_smoke.cpp)
#ifdef VK_PBR_BRDFLUT
	VkPipeline brdflut_pipeline;
#endif

	VkPipeline refraction_capture_pipeline;

	// Standard pipeline(s)
	struct  {
		uint32_t skybox_pipeline;
		uint32_t worldeffect_pipeline[2];

		// dim 0: 0 - front side, 1 - back size
		// dim 1: 0 - normal view, 1 - mirror view
		uint32_t shadow_volume_pipelines[2][2];
		uint32_t shadow_finish_pipeline;

		// dim 0 is based on fogPass_t: 0 - corresponds to FP_EQUAL, 1 - corresponds to FP_LE.
		// dim 1 is directly a cullType_t enum value.
		// dim 2 is a polygon offset value (0 - off, 1 - on).
		uint32_t fog_pipelines[3][2][3][2];

#ifdef USE_PMLIGHT
		// cullType[3], polygonOffset[2], fogStage[2], absLight[2]
		uint32_t dlight_pipelines_x[3][2][2][2];
		uint32_t dlight1_pipelines_x[3][2][2][2];
#endif

		// debug-visualization pipelines
		uint32_t tris_debug_pipeline;
		uint32_t tris_mirror_debug_pipeline;
		uint32_t tris_debug_green_pipeline;
		uint32_t tris_mirror_debug_green_pipeline;
		uint32_t tris_debug_red_pipeline;
		uint32_t tris_mirror_debug_red_pipeline;

		uint32_t normals_debug_pipeline;
		uint32_t surface_debug_pipeline_solid;
		uint32_t surface_debug_pipeline_outline;
		uint32_t images_debug_pipeline;
		uint32_t surface_beam_pipeline;
		uint32_t surface_axis_pipeline;
		uint32_t dot_pipeline;
	} std_pipeline;

	VK_Pipeline_t	pipelines[MAX_VK_PIPELINES];
	VkPipelineCache pipelineCache;

	uint32_t	pipelines_count;
	int			debugViews;		// the stage pipelines were built with the debug views (gen_frag debug_views)
	uint32_t	pipelines_world_base;
	int32_t		pipeline_create_count;

	
	// shader modules.
	struct {
		// vbo 0: cpu or vbo world, 1: vbo ghoul2, 2: vbo mdv

		struct {	
			VkShaderModule gen[3][2][4][3][2][2][2]; // vbo[0,1], pbr[0,1], tx[0,1,2], cl[0,1] env0[0,1] fog[0,1]
			VkShaderModule light[2]; // fog[0,1]
			VkShaderModule gen0_ident;
			VkShaderModule fog[3][2];	// vbo[0,1,2], fog mode[0,1]
		}	vert;

		struct {
			VkShaderModule gen0_ident;
			VkShaderModule gen0_df;
			VkShaderModule gen[2][4][3][2][2]; // pbr[0,1], tx[0,1,2] cl[0,1] fog[0,1]
			VkShaderModule light[2][2]; // linear[0,1] fog[0,1]
			VkShaderModule fog[2];	// vbo[0,1,2], fog mode[0,1]
		}	frag;

		VkShaderModule surface_sprite_fs[2];
		VkShaderModule surface_sprite_vs[2];

		VkShaderModule dot_fs;
		VkShaderModule dot_vs;

		VkShaderModule gamma_fs;
		VkShaderModule fsr_easu_fs;
		VkShaderModule fsr_rcas_fs;
		VkShaderModule dlss_composite_fs;
		VkShaderModule gamma_vs;

		VkShaderModule color_vs;
		VkShaderModule color_fs;

		VkShaderModule bloom_fs;
		VkShaderModule blur_fs;
		VkShaderModule blend_fs;
#ifdef VK_PBR_BRDFLUT
		VkShaderModule brdflut_fs;
#endif
		VkShaderModule filtercube_vs;
		VkShaderModule filtercube_gm;
		VkShaderModule irradiancecube_fs;
		VkShaderModule prefilterenvmap_fs;
		VkShaderModule refraction_vs[3];
		VkShaderModule refraction_fs;

		VkShaderModule normalmap;

		VkShaderModule smoke_fs;

#ifdef USE_VK_SSAO
		VkShaderModule ssao_fs;
		VkShaderModule ssao_blur_fs;
		VkShaderModule ssao_blend_fs;
#endif
	} shaders;

	uint32_t frame_count;
	qboolean shaderStorageImageMultisample;
	qboolean samplerAnisotropy;
	qboolean fragmentStores;
	qboolean dedicatedAllocation;
	qboolean debugMarkers;
	qboolean wideLines;
	qboolean clearAttachment;		// requires VK_IMAGE_USAGE_TRANSFER_DST_BIT
	qboolean fboActive;
	qboolean blitEnabled;

	qboolean vboWorldActive;
	qboolean vboGhoul2Active;
	qboolean vboMdvActive;

	qboolean normalMappingActive;
	qboolean specularMappingActive;

	qboolean useFastLight;
#ifdef VK_DLIGHT_GPU
	qboolean useGPUDLight;
#endif

	float maxAnisotropy;
	float maxLod;

	VkFormat depth_format;
	VkFormat color_format;
	VkFormat bloom_format;
	VkFormat capture_format;
	VkFormat compressed_format;
	VkFormat ssao_format;
	VkFormat dglow_format;		// glow blur chain: 8-bit (the extract target keeps color_format)

	VkImageLayout initSwapchainLayout;

	qboolean active;
	qboolean msaaActive;
	qboolean bloomActive;
	qboolean dglowActive;
#ifdef VK_CUBEMAP
	qboolean cubemapActive;
#endif
	qboolean refractionActive;
	qboolean ssaoActive;
	qboolean ssaoCharMask;		// characters mark the stencil so SSAO keeps only r_ssao_character of its AO there
	qboolean sampleRateShading;	// device feature: r_g2SampleShading shades alpha-tested character surfaces per sample
	qboolean multiDrawIndirect;	// device feature: one indirect call draws many commands (render scenes)
	qboolean drawIndirectFirstInstance;	// device feature: indirect commands with a first instance (render scenes)
	qboolean gpuDriven;			// Vulkan 1.2: draw counts from a buffer, draw parameters, descriptor indexing (render
								// scenes' GPU-driven draws, r_sceneGpuDriven)
	qboolean subgroupOps;		// subgroup basic, vote, ballot and arithmetic in fragment and compute shaders
	qboolean postDepthCoverage;	// VK_EXT_post_depth_coverage (render scenes' r_sceneTerrainVb)
	qboolean shadingRate;		// VK_KHR_fragment_shading_rate's pipeline and primitive rates (render scenes' r_sceneVrs)
	uint32_t instanceApiVersion;
	uint32_t subgroupSize;
	qboolean storageR16f;		// r16f storage images (shaderStorageImageExtendedFormats and the format's support)
	qboolean colorStorage;		// the resolved colour image is a storage image too (vk_scene_color_storage: the grade in place)
	qboolean pipelineStatistics;	// pipelineStatisticsQuery enabled (r_sceneInvocations)
	qboolean pipelineStats;		// VK_KHR_pipeline_executable_properties: the driver's statistics of a pipeline (r_sceneShaderStats)
	qboolean ssaoHalfDepth;		// r_charOccHalfDepth: the occlusion pass binds the extract's half-size copy
	qboolean ssaoCharOccMask;	// r_charOccMask: the occlusion pass computes only near marked (negative-depth) pixels

	qboolean	offscreenRender;
	qboolean	windowAdjusted;
	int			blitX0;
	int			blitY0;
	int			blitFilter;

	// Fog mode
	// 1: legacy fog
	// 2: legacy "hardware" fog + stage collapsing
	// 3: legacy fog + stage collapsing
	uint32_t	hw_fog;

	uint32_t screenMapWidth;
	uint32_t screenMapHeight;
	uint32_t screenMapSamples;

	int		ctmu;	// current texture index

	uint32_t renderWidth;
	uint32_t renderHeight;

	float	renderScaleX;
	float	renderScaleY;
	float	yscale2D;
	float	xscale2D;

	renderPass_t renderPassIndex;
	qboolean mainPassKeeps;	// the open main pass stores its MSAA colour, so RB_CharOcclusion may end and reload it

	uint32_t image_chunk_size;
	uint32_t maxBoundDescriptorSets;
	
#ifdef USE_UPLOAD_QUEUE
	VkFence aux_fence;
	qboolean aux_fence_wait;
#endif

	struct staging_buffer_s {
		VkBuffer handle;
		VkDeviceMemory memory;
		VkDeviceSize size;
		byte *ptr; // pointer to mapped staging buffer
#ifdef USE_UPLOAD_QUEUE
		VkDeviceSize offset;
#endif
	} staging_buffer;

	struct samplers_s {
		int count;
		Vk_Sampler_Def def[MAX_VK_SAMPLERS];
		VkSampler handle[MAX_VK_SAMPLERS];
		int filter_min;
		int filter_max;
	} samplers;

	struct defaults_t {
		VkDeviceSize staging_size;
		VkDeviceSize geometry_size;
	} defaults;

	char driverNote[200];

	struct {
		VkDescriptorSet *descriptor;
		uint32_t descriptor_size;
	} debug;

} Vk_Instance;

extern Vk_Instance	vk;				// shouldn't be cleared during ref re-init
extern Vk_World		vk_world;		// this data is cleared during ref re-init

// ...
qboolean	vk_surface_format_color_depth( VkFormat format, int* r, int* g, int* b );
void		vk_set_clearcolor( void );
void		vk_create_window( void );
void		vk_initialize( void );
void		vk_shutdown( void );
void		vk_init_library( void );
void		vk_deinit_library( void );
void		get_viewport( VkViewport *viewport, Vk_Depth_Range depth_range );
void		get_viewport_rect( VkRect2D *r );
void		get_scissor_rect( VkRect2D *r );
void		myGlMultMatrix( const float *a, const float *b, float *out );
qboolean	vk_select_surface_format( VkPhysicalDevice physical_device, VkSurfaceKHR surface );
void		vk_setup_surface_formats( VkPhysicalDevice physical_device );
void		vk_set_scene_range( qboolean on );
qboolean	R_CanMinimize( void );

// pipeline
void		vk_create_pipelines(void);
void		vk_alloc_persistent_pipelines( void );
void		vk_create_descriptor_layout( void );
void		vk_create_pipeline_layout( void );
void		vk_destroy_pipelines( qboolean reset );
void		vk_drop_stage_pipelines( void );
void		vk_update_post_process_pipelines( void );

// swapchain
void		vk_restart_swapchain( const char *funcname );
void		vk_destroy_swapchain( void );
void		vk_create_swapchain( VkPhysicalDevice physical_device, VkDevice device,
	VkSurfaceKHR surface, VkSurfaceFormatKHR surface_format, VkSwapchainKHR *swapchain);

// frame
void		vk_begin_frame( void );
void		vk_end_frame( void );
void		vk_present_frame( void );
void		vk_create_framebuffers( void );
void		vk_destroy_framebuffers( void );
void		vk_create_sync_primitives( void );
void		vk_destroy_sync_primitives( void );
void		vk_release_geometry_buffers( void );
void		vk_release_indirect_buffers( void );
void		vk_wait_idle( void );
void		vk_queue_wait_idle( void );
void		vk_release_resources( void );
void		vk_read_pixels( byte *buffer, uint32_t width, uint32_t height );
uint32_t	vk_capture_width( void );
uint32_t	vk_capture_height( void );
void		vk_convert_capture_pixels( const byte *data, uint32_t rowPitch, uint32_t width, uint32_t height, byte *buffer );

// deferred video capture (vk_video.cpp); only with a client that flushes before it frees its buffers
extern qboolean vk_video_client_flushes;
qboolean	vk_video_record( void );
void		vk_video_begin_frame( void );
void		vk_video_flush( void );
void		vk_video_capture_size( int *width, int *height );
void		vk_video_shutdown( void );

// vbo
void		vk_release_vbo( void );
void		vk_release_model_vbo( void );
qboolean	vk_alloc_vbo( const char *name, const byte *vbo_data, int vbo_size );
void		VBO_PrepareQueues( void );
void		VBO_RenderIBOItems( void );
void		VBO_ClearQueue( void );

int			get_mdv_stride( void );
int			get_mdxm_stride( void );

// shader
void		vk_create_shader_modules( void );
void		vk_destroy_shader_modules( void );

// command
VkCommandBuffer vk_begin_command_buffer( void );
void		vk_end_command_buffer( VkCommandBuffer command_buffer, const char *location );

// vk_upload.cpp: buffer copies that do not wait for the GPU
qboolean	vk_upload_buffer( VkBuffer dst, VkDeviceSize dstOffset, const void *data, VkDeviceSize size );
void		vk_upload_flush( void );	// before any submission that may read the buffers
void		vk_upload_finish( void );	// before destroying a buffer an upload may write
void		vk_upload_shutdown( void );
void		vk_upload_info( void );

// vk_pipeline_async.cpp: pipelines compiled on a worker ahead of their first bind; the settings a build reads are
// captured on the main thread (vk_pipeline_settings) when a job is queued, never read from the cvars on the worker
typedef struct {
	float	deluxeSpecular, offsetUnits, offsetFactor, charOccHairAlpha;
	int		alphaToCoverage, parallaxMapping, parallaxFast, deluxeMapping, g2SampleShading, g2SampleCoverage, charShadowCull;
} vkPipelineSettings_t;
vkPipelineSettings_t	vk_pipeline_settings( void );
VkPipeline	vk_build_pipeline_ex( const Vk_Pipeline_Def *def, renderPass_t renderPassIndex, const vkPipelineSettings_t *settings );
VkPipeline	vk_build_pipeline( const Vk_Pipeline_Def *def, renderPass_t renderPassIndex );
void		vk_pipeline_defer( qboolean defer );	// vk_find_pipeline_ext( use ) requests instead of compiling
qboolean	vk_pipeline_deferring( void );
void		vk_pipeline_request( uint32_t index, renderPass_t pass );
qboolean	vk_pipeline_inflight( uint32_t index, renderPass_t pass );
void		vk_pipeline_adopt( void );				// once a frame: finished ones into their slots
qboolean	vk_pipeline_take( uint32_t index, renderPass_t pass );
void		vk_pipeline_async_shutdown( void );
void		vk_pipeline_async_info( void );
void		vk_create_command_pool( void );
void		vk_create_command_buffer( void );
void vk_record_image_layout_transition( VkCommandBuffer cmdBuf, VkImage image, 
	VkImageAspectFlags image_aspect_flags, 
	VkImageLayout old_layout, VkImageLayout new_layout, uint32_t src_stage_override, uint32_t dst_stage_override );


// memory
uint32_t	vk_find_memory_type( uint32_t memory_type_bits, VkMemoryPropertyFlags properties );
uint32_t	vk_find_memory_type_lazy( uint32_t memory_type_bits, VkMemoryPropertyFlags properties, VkMemoryPropertyFlags *outprops );

// attachment
void		vk_dlss_finish_world( void );
qboolean	vk_dlss_evaluate( void );
void		vk_create_attachments( void );
void		vk_destroy_attachments( void );
void		vk_update_attachment_descriptors( void );
void		vk_clear_color_attachments( const vec4_t color );
void		vk_clear_depthstencil_attachments( qboolean clear_stencil );

// shade geometry
void		vk_set_2d( void );
void		vk_set_depthrange( const Vk_Depth_Range depthRange );


pushConst	*vk_get_push_constant();

void		vk_update_mvp( const float *m );
extern qboolean vk_frame_light_effect;

void		vk_create_render_passes( void );
void		vk_destroy_render_passes( void );
void		vk_select_texture( const int index );
uint32_t	vk_tess_index( uint32_t numIndexes, const void *src );
#ifdef USE_VBO
void		vk_draw_indexed( uint32_t indexCount, uint32_t firstIndex );
#endif
void		vk_bind_index_buffer( VkBuffer buffer, uint32_t offset, VkIndexType type = VK_INDEX_TYPE_UINT32 );
void		vk_bind_index( void );
void		vk_bind_index_ext( const int numIndexes, const uint32_t *indexes );
void		vk_bind_pipeline( uint32_t pipeline );
void		vk_set_viewport_scissor( uint32_t width, uint32_t height );
void		vk_update_depth_range( Vk_Depth_Range depth_range );
void		vk_draw_geometry( Vk_Depth_Range depth_range, qboolean indexed );
void		vk_draw_dot( uint32_t storage_offset );
void vk_material_push_invalidate( void );
void		vk_bind_geometry( uint32_t flags );
void		vk_bind_geometry_buffer( void );
void		vk_bind_lighting( int stage, int bundle );
void		vk_reset_descriptor( int index);
void		vk_update_uniform_descriptor( VkDescriptorSet descriptor, VkBuffer buffer );
void		vk_create_storage_buffer( vk_storage_buffer_t *out, uint32_t size, const char *name );
void		vk_create_storage_buffer( vk_storage_buffer_t *out, uint32_t size, const void *data, const char *name );
void		vk_update_descriptor_offset( int index, uint32_t offset );
void		vk_init_descriptors( void );
void		vk_create_vertex_buffer( VkDeviceSize size );
void		vk_create_indirect_buffer( VkDeviceSize size );
VkBuffer	vk_get_vertex_buffer( void );
void		vk_update_descriptor( int tmu, VkDescriptorSet curDesSet );
uint32_t	vk_find_pipeline_ext( uint32_t base, const Vk_Pipeline_Def *def, qboolean use );
VkPipeline	vk_gen_pipeline( uint32_t index );
void		vk_begin_render_pass( VkRenderPass renderPass, VkFramebuffer frameBuffer, qboolean clearValues, uint32_t width, uint32_t height );
void		vk_end_render_pass( void );
void		vk_gputime_register_pass( VkRenderPass handle, const char *name );
void		vk_gputime_begin_frame( void );
void		vk_gputime_end_frame( void );
void		vk_gputime_pass_begin( VkRenderPass handle );
void		vk_gputime_pass_end( void );
void		vk_gputime_unregister_pass( VkRenderPass handle );
void		vk_gputime_next_label( const char *name );
void		vk_gputime_split( const char *name );
const char	*vk_gputime_open_name( void );
qboolean	vk_gputime_section_begin( const char *name );
void		vk_gputime_section_end( qboolean opened );
// r_cpuTimes: CPU milliseconds per frame in the renderer's parts and waits (VKCPU lines)
enum { VK_CPUT_FE, VK_CPUT_BE, VK_CPUT_FENCE, VK_CPUT_ACQUIRE, VK_CPUT_SUBMIT, VK_CPUT_PRESENT, VK_CPUT_LATENCY, VK_CPUT_COUNT };
qboolean	vk_cputime_active( void );
void		vk_cputime_add( int slot, double ms );
void		vk_cputime_end_frame( void );
// r_cpuTimes: each walk of a draw-surface list (RB_RenderDrawSurfList), its build and its command issue (VKWALK lines)
enum { VK_WALK_LIT, VK_WALK_PREPASS, VK_WALK_CASCADE, VK_WALK_CHARTILE, VK_WALK_HAIRMAP, VK_WALK_CHAROCC, VK_WALK_GLOW,
	VK_WALK_REFRACTION, VK_WALK_POST1X, VK_WALK_OTHER, VK_WALK_COUNT };
void		vk_cputime_walk( int slot, double buildMs, double issueMs, int surfs );
// r_cpuTimes: backend sections (VKSEC lines): each render command kind, and parts inside the draw command (nested)
enum { VK_SEC_2D, VK_SEC_DRAWSURFS, VK_SEC_DRAWBUFFER, VK_SEC_SWAP, VK_SEC_WORLDFX, VK_SEC_OTHERCMD, VK_SEC_CASCADES,
	VK_SEC_BEGINVIEW, VK_SEC_CHAROCC, VK_SEC_SUNFLARES, VK_SEC_DLIGHTS, VK_SEC_RESOLVE, VK_SEC_UNIFORMS, VK_SEC_G2CONST,
	VK_SEC_G2XFORM, VK_SEC_BEGINFRAME, VK_SEC_CLOTH, VK_SEC_SCENEBEGIN, VK_SEC_SCENESTREAM, VK_SEC_SCENEFACES, VK_SEC_SCENECULL,
	VK_SEC_TEXSTREAM, VK_SEC_SCENEPRE, VK_SEC_SCENEROTATE, VK_SEC_SCENECULLREC, VK_SEC_SCENEPACK, VK_SEC_SCENEDRAW,
	VK_SEC_SCENEHAZE, VK_SEC_SCENEDECALS, VK_SEC_SCENEOCC, VK_SEC_SCENECAPTURE, VK_SEC_SCENEGRADE, VK_SEC_SCENETVT, VK_SEC_COUNT };
void		vk_cputime_section( int slot, double ms );
double		R_SunProfNow( void );
// a section timed for its scope (r_cpuTimes only)
struct vkSecTimer_t {
	int slot; double t0;
	vkSecTimer_t( int s ) : slot( s ), t0( vk_cputime_active() ? R_SunProfNow() : 0.0 ) {}
	~vkSecTimer_t() { if ( t0 > 0.0 ) vk_cputime_section( slot, R_SunProfNow() - t0 ); }
};
void		vk_gputime_shutdown( void );
void		vk_begin_screenmap_render_pass( void );
void		vk_begin_main_render_pass( void );
void		vk_get_pipeline_def( uint32_t pipeline, Vk_Pipeline_Def *def );
void		*vk_reserve_uniform( size_t size, uint32_t *offset );
void		*vk_reserve_uniform_range( size_t size, size_t range, uint32_t *offset );
uint32_t	vk_append_uniform( const void *uniform, size_t size, uint32_t min_offset );
uint32_t	vk_push_uniform( const vkUniform_t *uniform );
VkDrawIndirectCommand			*vk_reserve_draw_indirect( uint32_t count, uint32_t *offset );
VkDrawIndexedIndirectCommand	*vk_reserve_draw_indexed_indirect( uint32_t count, uint32_t *offset );

// image process
void		R_SetColorMappings( void );
void		R_LightScaleTexture( byte *in, int inwidth, int inheight, qboolean only_gamma );
void		ResampleTexture( unsigned *in, int inwidth, int inheight, unsigned *out, int outwidth, int outheight );
void		R_BlendOverTexture( unsigned char *data, const uint32_t pixelCount, const uint32_t l );
void		R_MipMap( byte *out, byte *in, int width, int height );
void		R_MipMap2( unsigned* const out, unsigned* const in, int inWidth, int inHeight );

// image
void		vk_texture_mode( const char *string, const qboolean init );
void		R_LoadHDRImage( const char* filename, byte** data, int* width, int* height );
void		vk_destroy_samplers( void );
VkSampler	vk_find_sampler( const Vk_Sampler_Def *def );
void		vk_delete_textures( void );
#if 0
void		vk_record_buffer_memory_barrier( VkCommandBuffer cb, VkBuffer buffer, 
	VkDeviceSize size, VkDeviceSize offset, VkPipelineStageFlags src_stages, VkPipelineStageFlags dst_stages, 
	VkAccessFlags src_access, VkAccessFlags dst_access );
#endif

// depth
void		vk_depth_extract( uint32_t width, uint32_t height );
void		vk_depth_extract_ex( uint32_t width, uint32_t height, qboolean charMask );

// post-processing
void		vk_begin_post_blend_render_pass( VkRenderPass renderpass, qboolean clearValues );
void		vk_begin_post1x_render_pass( void );

// sun shadow cascades
void		vk_create_sun_shadow( void );
void		vk_destroy_sun_shadow( void );
void		vk_alloc_sun_shadow_descriptor( void );
void		vk_begin_sun_shadow_render_pass( int layer );
void		vk_begin_sun_shadow_render_pass_load( int layer );
void		vk_sun_shadow_cache_copy( int layer, qboolean store );
qboolean	vk_sun_shadow_kept( int layer );
void		vk_sun_shadow_cache_reset( void );
float		vk_scene_shadow_far( void );
qboolean	vk_scene_sun_smooth( const vec3_t frameDir, vec3_t out );
void		vk_sun_shadow_attach( int layer );
qboolean	vk_scene_view_skipped( int sceneView );
qboolean	R_SceneCharSun( vec3_t col, vec3_t colLinear );
void		R_SceneSunDir( vec4_t sunDir );
void		R_SceneCycle( void );	// the render scene's day/night cycle, each world scene before its sun is read
uint32_t	vk_scene_shadow_key( void );
void		vk_begin_hair_map_render_pass( void );
void		vk_create_water_mirror( void );	// tr_watermirror.cpp
qboolean	vk_hair_overlay_ensure( int width, int height );	// vk_hairoverlay.cpp (r_hairAfterUpscale)
void		vk_hair_overlay_sets( void );
void		vk_hair_overlay_begin( const float *projection, int x, int y, int w, int h );
void		vk_hair_overlay_composite( void );
void		vk_destroy_hair_overlay( void );
qboolean	RB_HairAfterUpscale( void );	// tr_backend.cpp: the hair pass, after DLSS (vk_dlss_finish_world)
qboolean	vk_scene_grade_on( void );	// vk_scene_post.cpp: the scene's colour grade runs on the main view
void		vk_destroy_water_mirror( void );
void		vk_begin_water_mirror_render_pass( void );
void		vk_water_mirror_mips( int usedW, int usedH );
void		vk_scene_draw_water_chars( void );	// vk_scene.cpp
qboolean	vk_depth_extract_half( void );
void		vk_restore_draw_state( qboolean rebindPipeline );

// bloom
void		vk_begin_bloom_extract_render_pass( void );
void		vk_begin_bloom_blur_render_pass( uint32_t index );
qboolean	vk_bloom( void );

// refraction
void		vk_refraction_extract( void );
void		vk_begin_post_refraction_extract_render_pass( void );
void		vk_begin_main_reload_render_pass( void );
void		vk_begin_char_occluder_render_pass( void );

// dynamic glow
void		vk_begin_dglow_extract_render_pass( void );
void		vk_begin_dglow_blur_render_pass( uint32_t index );
qboolean	vk_begin_dglow_blur( void );
void		vk_dglow_blur_passes( void );
void		vk_dglow_blend_1x( void );
void		vk_dglow_blur_size( uint32_t index, uint32_t *width, uint32_t *height );

// cubemap
#ifdef VK_CUBEMAP
void		vk_begin_cubemap_render_pass( void );
void		vk_create_cubemap_prefilter( void );
void		vk_destroy_cubemap_prefilter( void );
void		vk_create_cubemap_blend_descriptors( void );
VkDescriptorSet vk_cubemap_empty_blend_descriptor( void );
VkDescriptorSet vk_cubemap_stage_blend_descriptor( void );
void			vk_fill_cube( struct image_s *image, float grey );
#endif

#ifdef VK_PBR_BRDFLUT
void		vk_create_brfdlut( void );
#endif

// info
const char	*vk_format_string( VkFormat format );
const char	*vk_result_string( VkResult code );
const char	*vk_shadertype_string( Vk_Shader_Type code );
const char	*renderer_name( const VkPhysicalDeviceProperties *props );
void		vk_get_vulkan_properties( VkPhysicalDeviceProperties *props );
void		vk_info_f( void );
void		GfxInfo_f( void );

#ifdef USE_VK_SSAO
// SSAO
void		vk_ssao_extract_blur( void );
void		vk_ssao_extract_blur_mode( qboolean charPass, const int *charRect );
void		vk_ssao_blend( void );
qboolean	vk_cortao_extract( void );	// r_ssao 3 (vk_cortao.cpp)
void		vk_cortao_destroy( void );
#endif

// render scenes (vk_scene.cpp, docs/levelport-scene.md)
enum { SCENE_PASS_DEPTH, SCENE_PASS_OPAQUE, SCENE_PASS_BLEND, SCENE_PASS_GLOW, SCENE_PASS_SHADOW };
void		R_SceneRegister( void );
void		R_SceneShutdown( void );
void		R_SceneLoad( const char *bspName );
void		R_SceneFree( void );
// the render scene's drifting instances (maps/<map>.xdrf, vk_scene_cp77.cpp: the waterfall garden's toro nagashi): their
// count, drift k's instance, mesh and matrix at a game time (ms), whether instance i drifts, and a point carried by the
// drift whose origin lies within nearDist across of it (qfalse: none; out = p)
int			R_SceneDriftCount( void );
qboolean	R_SceneDriftAt( int k, int timeMs, uint32_t *inst, uint32_t *mesh, float out[12] );
qboolean	R_SceneDrifting( uint32_t inst );
qboolean	R_SceneDriftPoint( const vec3_t p, float nearDist, int timeMs, vec3_t out );
int			R_SceneAddView( struct viewParms_s *vp );
void		R_SceneVkBeginFrame( void );
void		vk_scene_haze( void );
qboolean	vk_scene_capture_wanted( void );
void		vk_scene_samplers_changed( void );
qboolean	vk_scene_color_storage( void );
qboolean	vk_scene_splits_main( void );
qboolean	vk_scene_rt_haze( float out[11][4], VkImageView *view, VkSampler *sampler );
qboolean	vk_scene_rt_shade_slot( VkImageView view );
qboolean	vk_scene_rt_shade_ready( VkImageView view );
void		vk_scene_rt_early( qboolean on );
void		vk_scene_rt_shade_on( qboolean on );
VkSemaphore	vk_scene_take_wait( void );
void		vk_scene_draw( int pass );
qboolean	vk_scene_tree_casters( void );
void		vk_scene_draw_trees( void );
void		vk_scene_capture( qboolean haveDepthExtract );
qboolean	vk_scene_occlusion( void );
void		vk_scene_char_bed( void );
void		vk_scene_water_refract( void );
void		vk_scene_char_bed_descriptors( void );
qboolean	vk_scene_decals( void );
void		vk_scene_grade( void );
qboolean	vk_frame_alpha_flag( int renderPassIndex );
void		vk_scene_frame_light( float *fl );
int			vk_scene_frame_tone( void );
void		vk_blend_push( qboolean beforeGrade );
qboolean	R_SceneLightPoint( const vec3_t P, vec3_t ambient, vec3_t directed, vec3_t lightDir );
qboolean	R_SceneCharToneOn( void );
qboolean	R_SceneWaterNear( const vec3_t P );
void		R_SceneCharTone( float tone[4], float sky[4], float ground[4] );
void		R_SceneMirrorRegister( const struct model_s *mod );	// an MD3 loaded: its water-mirror proxy, if it has one
void		R_SceneMirrorReset( void );

// r_smoke (vk_smoke.cpp)
void		R_SmokeRegister( void );
void		R_SmokeShutdown( void );
qboolean	vk_smoke_wanted( void );
void		vk_smoke_draw( void );

// debug
void		vk_set_object_name( uint64_t obj, const char *objName, VkDebugReportObjectTypeEXT objType );
#define		VK_SET_OBJECT_NAME( obj, objName, objType) vk_set_object_name( (uint64_t)( obj ), ( objName ), ( objType ) );

#define VK_CHECK( function_call ) { \
	VkResult result = function_call; \
	if ( result < 0 ) \
		vk_debug( "Vulkan: error %s returned by %s \n", vk_result_string( result ), #function_call ); \
}

void		vk_debug( const char *msg, ... );
VkDescriptorSet vk_alloc_descriptor_set( VkDescriptorSetLayout layout, const char *what );
void		vk_destroy_image_pools( void );
void		R_DebugGraphics( void );

#ifdef USE_VK_VALIDATION
	void	vk_create_debug_callback( void );

#ifdef USE_DEBUG_UTILS
	void	vk_create_debug_utils( VkDebugUtilsMessengerCreateInfoEXT &desc );
#endif
#endif

#ifdef USE_VK_OBJECT_TRACKER
	void		vk_dump_tracked_objects( void );

	void		vk_create_tracked_buffer( VkDevice device, const VkBufferCreateInfo* createInfo, VkBuffer* outBuffer, const char* debugName, const char* file, int line, const char* function );
	void		vk_destroy_tracked_buffer( VkDevice device, VkBuffer buffer );

	VkResult	vk_allocate_tracked_memory( VkDevice device, const VkMemoryAllocateInfo* allocInfo, VkDeviceMemory* outMemory, const char* debugName, const char* file, int line, const char* function );
	void		vk_allocate_tracked_memory_checked( VkDevice device, const VkMemoryAllocateInfo* allocInfo, VkDeviceMemory* outMemory, const char* debugName, const char* file, int line, const char* function );
	void		vk_free_tracked_memory( VkDevice device, VkDeviceMemory memory );
	
	#define VK_CREATE_BUFFER( device, info, outBuffer, name )				vk_create_tracked_buffer( device, info, outBuffer, name, __FILE__, __LINE__, __func__ )
	#define	VK_DESTROY_BUFFER( device, buffer )								vk_destroy_tracked_buffer( device, buffer )

	#define	VK_ALLOCATE_MEMORY( device, info, outMemory, name )				vk_allocate_tracked_memory( device, info, outMemory, name, __FILE__, __LINE__, __func__ )
	#define	VK_ALLOCATE_MEMORY_CHECK( device, info, outMemory, name )		vk_allocate_tracked_memory_checked( device, info, outMemory, name, __FILE__, __LINE__, __func__ )

	#define	VK_FREE_MEMORY( device, memory )								vk_free_tracked_memory( device, memory )
#else
	#define VK_CREATE_BUFFER(device, info, outBuffer, name)				VK_CHECK( qvkCreateBuffer( device, info, NULL, outBuffer ) )
	#define VK_DESTROY_BUFFER(device, buffer)							qvkDestroyBuffer( device, buffer, NULL )
	#define VK_ALLOCATE_MEMORY(device, info, outMemory, name)			vk_vram_allocate_named( device, info, outMemory, name )
	#define VK_ALLOCATE_MEMORY_CHECK(device, info, outMemory, name)		VK_CHECK( vk_vram_allocate_named( device, info, outMemory, name ) )
	#define VK_FREE_MEMORY(device, memory)								qvkFreeMemory( device, memory, NULL )
#endif // USE_VK_OBJECT_TRACKER

// vk_vram.cpp: the device memory ledger (each allocation counted by kind) and the one VRAM budget
void			vk_vram_hook( void );
const char		*vk_vram_set_tag( const char *kind );
VkResult		vk_vram_allocate_named( VkDevice device, const VkMemoryAllocateInfo *info, VkDeviceMemory *out, const char *kind );
VkDeviceSize	vk_vram_budget( VkDeviceSize *usage );
VkDeviceSize	vk_vram_free( void );
VkDeviceSize	vk_vram_reserve( void );
VkDeviceSize	vk_vram_admit( void );
int				vk_vram_fit( int width, int height, int skip, int maxSkip, VkDeviceSize ( *bytes )( int skip, const void *ctx ), const void *ctx );
void			vk_vram_degraded( const char *name, int fromW, int fromH, int toW, int toH );
void			vk_vram_spilled( VkDeviceSize bytes );
uint32_t		vk_vram_memory_type( uint32_t typeBits, VkDeviceSize size );
void			vk_vram_map_start( void );
uint32_t		vk_vram_system_type( uint32_t typeBits );
void			vk_vram_info_f( void );
