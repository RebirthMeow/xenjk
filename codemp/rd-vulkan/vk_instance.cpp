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

#include <string.h>
#include <stdlib.h>

#include "tr_local.h"
#include "vk_dlss_ngx.h"
#include "vk_rt.h"
#include "rd-common/tr_public.h"

unsigned char s_intensitytable[256];
unsigned char s_gammatable[256];
unsigned char s_gammatable_linear[256];

// Vulkan API functions used by the renderer.
PFN_vkGetInstanceProcAddr						qvkGetInstanceProcAddr;

PFN_vkCreateInstance							qvkCreateInstance;
PFN_vkEnumerateInstanceExtensionProperties		qvkEnumerateInstanceExtensionProperties;

PFN_vkCreateDevice								qvkCreateDevice;
PFN_vkDestroyInstance							qvkDestroyInstance;
PFN_vkEnumerateDeviceExtensionProperties		qvkEnumerateDeviceExtensionProperties;
PFN_vkEnumeratePhysicalDevices					qvkEnumeratePhysicalDevices;
PFN_vkGetDeviceProcAddr							qvkGetDeviceProcAddr;
PFN_vkGetPhysicalDeviceFeatures					qvkGetPhysicalDeviceFeatures;
PFN_vkGetPhysicalDeviceFormatProperties			qvkGetPhysicalDeviceFormatProperties;
PFN_vkGetPhysicalDeviceMemoryProperties			qvkGetPhysicalDeviceMemoryProperties;
PFN_vkGetPhysicalDeviceProperties				qvkGetPhysicalDeviceProperties;
PFN_vkGetPhysicalDeviceQueueFamilyProperties	qvkGetPhysicalDeviceQueueFamilyProperties;


PFN_vkDestroySurfaceKHR							qvkDestroySurfaceKHR;
PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR	qvkGetPhysicalDeviceSurfaceCapabilitiesKHR;
PFN_vkGetPhysicalDeviceSurfaceFormatsKHR		qvkGetPhysicalDeviceSurfaceFormatsKHR;
PFN_vkGetPhysicalDeviceSurfacePresentModesKHR	qvkGetPhysicalDeviceSurfacePresentModesKHR;
PFN_vkGetPhysicalDeviceSurfaceSupportKHR		qvkGetPhysicalDeviceSurfaceSupportKHR;

#ifdef USE_VK_VALIDATION
	#ifdef USE_DEBUG_REPORT
		PFN_vkCreateDebugReportCallbackEXT		qvkCreateDebugReportCallbackEXT;
		PFN_vkDestroyDebugReportCallbackEXT		qvkDestroyDebugReportCallbackEXT;
	#endif
	#ifdef USE_DEBUG_UTILS
		PFN_vkCreateDebugUtilsMessengerEXT		qvkCreateDebugUtilsMessengerEXT;
		PFN_vkDestroyDebugUtilsMessengerEXT		qvkDestroyDebugUtilsMessengerEXT;
	#endif
#endif

PFN_vkAllocateCommandBuffers					qvkAllocateCommandBuffers;
PFN_vkAllocateDescriptorSets					qvkAllocateDescriptorSets;
PFN_vkAllocateMemory							qvkAllocateMemory;
PFN_vkBeginCommandBuffer						qvkBeginCommandBuffer;
PFN_vkBindBufferMemory							qvkBindBufferMemory;
PFN_vkBindImageMemory							qvkBindImageMemory;
PFN_vkCmdBeginRenderPass						qvkCmdBeginRenderPass;
PFN_vkCmdBindDescriptorSets						qvkCmdBindDescriptorSets;
PFN_vkCmdBindIndexBuffer						qvkCmdBindIndexBuffer;
PFN_vkCmdBindPipeline							qvkCmdBindPipeline;
PFN_vkCmdBindVertexBuffers						qvkCmdBindVertexBuffers;
PFN_vkCmdBlitImage								qvkCmdBlitImage;
PFN_vkCmdClearAttachments						qvkCmdClearAttachments;
PFN_vkCmdCopyBuffer								qvkCmdCopyBuffer;
PFN_vkCmdCopyBufferToImage						qvkCmdCopyBufferToImage;
PFN_vkCmdCopyImage								qvkCmdCopyImage;
PFN_vkCmdCopyImageToBuffer                      qvkCmdCopyImageToBuffer;
PFN_vkCmdDraw									qvkCmdDraw;
PFN_vkCmdDrawIndexed							qvkCmdDrawIndexed;
PFN_vkCmdEndRenderPass							qvkCmdEndRenderPass;
PFN_vkCmdPipelineBarrier						qvkCmdPipelineBarrier;
PFN_vkCmdPushConstants							qvkCmdPushConstants;
PFN_vkCmdSetDepthBias							qvkCmdSetDepthBias;
PFN_vkCmdSetScissor								qvkCmdSetScissor;
PFN_vkCmdSetViewport							qvkCmdSetViewport;
PFN_vkCreateBuffer								qvkCreateBuffer;
PFN_vkCreateCommandPool							qvkCreateCommandPool;
PFN_vkCreateDescriptorPool						qvkCreateDescriptorPool;
PFN_vkCreateDescriptorSetLayout					qvkCreateDescriptorSetLayout;
PFN_vkCreateFence								qvkCreateFence;
PFN_vkCreateFramebuffer							qvkCreateFramebuffer;
PFN_vkCreateGraphicsPipelines					qvkCreateGraphicsPipelines;
PFN_vkCreateImage								qvkCreateImage;
PFN_vkCreateImageView							qvkCreateImageView;
PFN_vkCreatePipelineLayout						qvkCreatePipelineLayout;
PFN_vkCreatePipelineCache						qvkCreatePipelineCache;
PFN_vkGetPipelineCacheData						qvkGetPipelineCacheData;
PFN_vkCreateRenderPass							qvkCreateRenderPass;
PFN_vkCreateSampler								qvkCreateSampler;
PFN_vkCreateSemaphore							qvkCreateSemaphore;
PFN_vkCreateShaderModule						qvkCreateShaderModule;
PFN_vkDestroyBuffer								qvkDestroyBuffer;
PFN_vkDestroyCommandPool						qvkDestroyCommandPool;
PFN_vkDestroyDescriptorPool						qvkDestroyDescriptorPool;
PFN_vkDestroyDescriptorSetLayout				qvkDestroyDescriptorSetLayout;
PFN_vkDestroyPipelineCache						qvkDestroyPipelineCache;
PFN_vkDestroyDevice								qvkDestroyDevice;
PFN_vkDestroyFence								qvkDestroyFence;
PFN_vkDestroyFramebuffer						qvkDestroyFramebuffer;
PFN_vkDestroyImage								qvkDestroyImage;
PFN_vkDestroyImageView							qvkDestroyImageView;
PFN_vkDestroyPipeline							qvkDestroyPipeline;
PFN_vkDestroyPipelineLayout						qvkDestroyPipelineLayout;
PFN_vkDestroyRenderPass							qvkDestroyRenderPass;
PFN_vkDestroySampler							qvkDestroySampler;
PFN_vkDestroySemaphore							qvkDestroySemaphore;
PFN_vkDestroyShaderModule						qvkDestroyShaderModule;
PFN_vkDeviceWaitIdle							qvkDeviceWaitIdle;
PFN_vkEndCommandBuffer							qvkEndCommandBuffer;
PFN_vkResetCommandBuffer						qvkResetCommandBuffer;
PFN_vkFreeCommandBuffers						qvkFreeCommandBuffers;
PFN_vkFreeDescriptorSets						qvkFreeDescriptorSets;
PFN_vkFreeMemory								qvkFreeMemory;
PFN_vkGetBufferMemoryRequirements				qvkGetBufferMemoryRequirements;
PFN_vkGetDeviceQueue							qvkGetDeviceQueue;
PFN_vkGetImageMemoryRequirements				qvkGetImageMemoryRequirements;
PFN_vkGetImageSubresourceLayout					qvkGetImageSubresourceLayout;
PFN_vkInvalidateMappedMemoryRanges				qvkInvalidateMappedMemoryRanges;
PFN_vkMapMemory									qvkMapMemory;
PFN_vkUnmapMemory                               qvkUnmapMemory;
PFN_vkQueueSubmit								qvkQueueSubmit;
PFN_vkQueueWaitIdle								qvkQueueWaitIdle;
PFN_vkResetDescriptorPool						qvkResetDescriptorPool;
PFN_vkResetFences								qvkResetFences;
PFN_vkUpdateDescriptorSets						qvkUpdateDescriptorSets;
PFN_vkCmdPushDescriptorSetKHR					qvkCmdPushDescriptorSetKHR;
PFN_vkWaitForFences								qvkWaitForFences;
PFN_vkAcquireNextImageKHR						qvkAcquireNextImageKHR;
PFN_vkCreateSwapchainKHR						qvkCreateSwapchainKHR;
PFN_vkDestroySwapchainKHR						qvkDestroySwapchainKHR;
PFN_vkGetSwapchainImagesKHR						qvkGetSwapchainImagesKHR;
PFN_vkQueuePresentKHR							qvkQueuePresentKHR;

PFN_vkGetBufferMemoryRequirements2KHR			qvkGetBufferMemoryRequirements2KHR;
PFN_vkGetImageMemoryRequirements2KHR			qvkGetImageMemoryRequirements2KHR;

PFN_vkDebugMarkerSetObjectNameEXT				qvkDebugMarkerSetObjectNameEXT;

PFN_vkCmdClearColorImage						qvkCmdClearColorImage;

#ifdef USE_VK_IMGUI
PFN_vkFlushMappedMemoryRanges					qvkFlushMappedMemoryRanges;
PFN_vkResetCommandPool							qvkResetCommandPool;
#endif

PFN_vkCmdDrawIndexedIndirect					qvkCmdDrawIndexedIndirect;
PFN_vkCmdDrawIndexedIndirectCount				qvkCmdDrawIndexedIndirectCount;
PFN_vkCmdDrawIndirect							qvkCmdDrawIndirect;
PFN_vkCmdDispatch								qvkCmdDispatch;
PFN_vkCreateComputePipelines					qvkCreateComputePipelines;

static char *Q_stradd( char *dst, const char *src )
{
    char c;
    while ((c = *src++) != '\0')
        *dst++ = c;
    *dst = '\0';
    return dst;
}

static qboolean vk_used_instance_extension( const char *ext )
{
    const char *u;

    // allow all VK_*_surface extensions
    u = strrchr(ext, '_');
    if (u && Q_stricmp(u + 1, "surface") == 0)
        return qtrue;

	if ( Q_stricmp( ext, VK_KHR_DISPLAY_EXTENSION_NAME ) == 0 )
		return qtrue; // needed for KMSDRM instances/devices?

    if (Q_stricmp(ext, VK_KHR_SWAPCHAIN_EXTENSION_NAME) == 0)
        return qtrue;

#ifdef USE_VK_VALIDATION
	#ifdef USE_DEBUG_REPORT
		if (Q_stricmp(ext, VK_EXT_DEBUG_REPORT_EXTENSION_NAME) == 0)
			return qtrue;
	#endif
	#ifdef USE_DEBUG_UTILS
		if (Q_stricmp(ext, VK_EXT_DEBUG_UTILS_EXTENSION_NAME) == 0)
			return qtrue;
	#endif
#endif

    if (Q_stricmp(ext, VK_EXT_DEBUG_UTILS_EXTENSION_NAME) == 0)
        return qtrue;

	if ( Q_stricmp( ext, VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME ) == 0 )
		return qtrue;

	if ( Q_stricmp( ext, VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME ) == 0 )
		return qtrue;

    return qfalse;

}

static void vk_create_instance( void )
{
#ifdef USE_VK_VALIDATION
    const char *validation_layer_name_lunarg = "VK_LAYER_LUNARG_standard_validation";
    const char *validation_layer_name_khronos = "VK_LAYER_KHRONOS_validation"; // causes lower fps?
#endif
    VkResult result;
    VkApplicationInfo appInfo;
    VkInstanceCreateInfo desc;
	VkInstanceCreateFlags flags;
    VkExtensionProperties *extension_properties;
    uint32_t i, n, len, count, extension_count;
    const char **extension_names, *end;
	char *str;

	vk_debug("----- Create Instance -----\n");

    appInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    appInfo.pNext = NULL;
    appInfo.pApplicationName = "EternalJK";
    appInfo.applicationVersion = VK_MAKE_VERSION(1, 0, 0);
    appInfo.pEngineName = "Quake3";
    appInfo.engineVersion = VK_MAKE_VERSION(1, 0, 0);
#ifdef _DEBUG
	appInfo.apiVersion = VK_API_VERSION_1_1;
#else
	appInfo.apiVersion = VK_API_VERSION_1_0;
	{
		// Vulkan 1.2 where the loader has it: render scenes' GPU-driven draws use its core features (vk_create_device)
		PFN_vkEnumerateInstanceVersion enumerateVersion = (PFN_vkEnumerateInstanceVersion)qvkGetInstanceProcAddr( NULL, "vkEnumerateInstanceVersion" );
		uint32_t version = VK_API_VERSION_1_0;
		if ( enumerateVersion && enumerateVersion( &version ) == VK_SUCCESS && version >= VK_API_VERSION_1_2 )
			appInfo.apiVersion = VK_API_VERSION_1_2;
	}
#endif
	vk.instanceApiVersion = appInfo.apiVersion;
	flags = 0;
    count = 0;
    extension_count = 0;

    VK_CHECK(qvkEnumerateInstanceExtensionProperties(NULL, &count, NULL));
    assert(count > 0);

    extension_properties = (VkExtensionProperties*)malloc(sizeof(VkExtensionProperties) * count);
    extension_names = (const char**)malloc(sizeof(char*) * (count));

    VK_CHECK(qvkEnumerateInstanceExtensionProperties(NULL, &count, extension_properties));

	// fill vk.instance_extensions_string
	str = vk.instance_extensions_string; *str = '\0';
	end = &vk.instance_extensions_string[sizeof(vk.instance_extensions_string) - 1];

    for (i = 0; i < count; i++) {
        const char *ext = extension_properties[i].extensionName;

		// add the device extension to vk.instance_extensions_string
		{
			if (i != 0) {
				if (str + 1 >= end)
					continue;
				str = Q_stradd(str, " ");
			}
			len = (uint32_t)strlen(ext);
			if (str + len >= end)
				continue;
			str = Q_stradd(str, ext);
		}

        if (!vk_used_instance_extension(ext)) {
            continue;
        }

		// search for duplicates
        for (n = 0; n < extension_count; n++) {
            if (Q_stricmp(ext, extension_names[n]) == 0) {
                break;
            }
        }

        if (n != extension_count) {
            continue;
        }

        extension_names[extension_count++] = ext;

		if ( Q_stricmp( ext, VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME ) == 0 ) {
			flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
		}

		ri.Printf(PRINT_DEVELOPER, "instance extension: %s\n", ext);
    }

    std::vector<const char *> enabledExtensions(extension_names, extension_names + extension_count);
    vk_dlss_ngx_extensions(VK_NULL_HANDLE, extension_properties, count, enabledExtensions);
    // create instance
    desc.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    desc.pNext = NULL;
    desc.flags = flags;
    desc.pApplicationInfo = &appInfo;
    desc.enabledExtensionCount = (uint32_t)enabledExtensions.size();
    desc.ppEnabledExtensionNames = enabledExtensions.data();

#ifdef USE_VK_VALIDATION
    desc.enabledLayerCount = 1;
    desc.ppEnabledLayerNames = &validation_layer_name_lunarg;

#ifdef USE_DEBUG_UTILS
	VkDebugUtilsMessengerCreateInfoEXT debug_utils_create_info;
	Com_Memset( &debug_utils_create_info, 0, sizeof(VkDebugUtilsMessengerCreateInfoEXT) );
	vk_create_debug_utils( debug_utils_create_info );

	desc.pNext = &debug_utils_create_info;
#endif

    result = qvkCreateInstance(&desc, NULL, &vk.instance);

    if (result == VK_ERROR_LAYER_NOT_PRESENT) {

        desc.enabledLayerCount = 1;
        desc.ppEnabledLayerNames = &validation_layer_name_khronos;

        result = qvkCreateInstance(&desc, NULL, &vk.instance);

        if (result == VK_ERROR_LAYER_NOT_PRESENT) {

            vk_debug("...validation layer is not available\n");

            // try without validation layer
            desc.enabledLayerCount = 0;
            desc.ppEnabledLayerNames = NULL;
#ifdef USE_DEBUG_UTILS
			desc.pNext = NULL;
#endif

            result = qvkCreateInstance(&desc, NULL, &vk.instance);
        }
    }
#else
    desc.enabledLayerCount = 0;
    desc.ppEnabledLayerNames = NULL;

    result = qvkCreateInstance(&desc, NULL, &vk.instance);
#endif

	// hotfix: reintroduce duplicate instance creation. 
	// mysterious x64-linux configuration causing a crash after vid_restart.
	result = qvkCreateInstance(&desc, NULL, &vk.instance);

    switch (result) {
        case VK_SUCCESS:
            vk_debug("--- Vulkan create instance success! ---\n\n"); break;
        case VK_ERROR_INCOMPATIBLE_DRIVER:
            vk_debug("The requested version of Vulkan is not supported by the driver.\n"); break;
        case VK_ERROR_EXTENSION_NOT_PRESENT:
            vk_debug("Cannot find a specified extension library.\n"); break;
        default:
            vk_debug("%d, returned by qvkCreateInstance.\n", result); break;
    }

    free((void*)extension_names);
    free(extension_properties);
}

// a loaded render scene with a colour grade asks for range past white (vk_scene.cpp, r_sceneHdr): r_hdr 0's 8-bit
// target then becomes r_hdr 2's float one; r_hdr's other values are kept
static qboolean vk_sceneRange;

static VkFormat get_hdr_format( VkFormat base_format )
{
    if ( vk_sceneRange && r_hdr->integer == 0 )
        return VK_FORMAT_R16G16B16A16_SFLOAT;
    switch (r_hdr->integer) {
        case -1: 
            return VK_FORMAT_B4G4R4A4_UNORM_PACK16;
        case 1: 
            return VK_FORMAT_R16G16B16A16_UNORM;
        case 2:	// range past white: a render scene's colour grade gets its highlights back (vk_scene.cpp)
            return VK_FORMAT_R16G16B16A16_SFLOAT;
        default: 
            return base_format;
    }
}

static VkFormat get_depth_format( VkPhysicalDevice physical_device ) {
    VkFormatProperties props;
    VkFormat formats[2];
    uint32_t i;

    if ( glConfig.stencilBits > 0 ) {
        formats[0] = glConfig.depthBits == 16 ? VK_FORMAT_D16_UNORM_S8_UINT : VK_FORMAT_D24_UNORM_S8_UINT;
        formats[1] = VK_FORMAT_D32_SFLOAT_S8_UINT;
    }
    else {
        formats[0] = glConfig.depthBits == 16 ? VK_FORMAT_D16_UNORM : VK_FORMAT_X8_D24_UNORM_PACK32;
        formats[1] = VK_FORMAT_D32_SFLOAT;
    }

    for (i = 0; i < ARRAY_LEN(formats); i++) {
        qvkGetPhysicalDeviceFormatProperties(physical_device, formats[i], &props);
        if ((props.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) != 0) {
            return formats[i];
        }
    }

    ri.Error(ERR_FATAL, "get_depth_format: failed to find depth attachment format");
    return VK_FORMAT_UNDEFINED; // never get here
}

static qboolean vk_blit_enabled( VkPhysicalDevice physical_device, const VkFormat srcFormat, const VkFormat dstFormat )
{
    VkFormatProperties formatProps;

    qvkGetPhysicalDeviceFormatProperties(physical_device, srcFormat, &formatProps);
	if ((formatProps.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_SRC_BIT) == 0) {
		return qfalse;
	}

    qvkGetPhysicalDeviceFormatProperties(physical_device, dstFormat, &formatProps);
	if ((formatProps.linearTilingFeatures & VK_FORMAT_FEATURE_BLIT_DST_BIT) == 0) {
		return qfalse;
	}

	return qtrue;
}

typedef struct {
	int bits;
	VkFormat rgb;
	VkFormat bgr;
} present_format_t;

static const present_format_t present_formats[] = {
	//{12, VK_FORMAT_B4G4R4A4_UNORM_PACK16, VK_FORMAT_R4G4B4A4_UNORM_PACK16},
	//{15, VK_FORMAT_B5G5R5A1_UNORM_PACK16, VK_FORMAT_R5G5B5A1_UNORM_PACK16},
	{16, VK_FORMAT_B5G6R5_UNORM_PACK16, VK_FORMAT_R5G6B5_UNORM_PACK16},
	{24, VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM},
	{30, VK_FORMAT_A2B10G10R10_UNORM_PACK32, VK_FORMAT_A2R10G10B10_UNORM_PACK32},
	//{32, VK_FORMAT_B10G11R11_UFLOAT_PACK32, VK_FORMAT_B10G11R11_UFLOAT_PACK32}
};

static void get_present_format( int present_bits, VkFormat *bgr, VkFormat *rgb ) {
	const present_format_t *pf, *sel;
	int i;

	sel = NULL;
	pf = present_formats;
	for (i = 0; i < ARRAY_LEN(present_formats); i++, pf++) {
		if (pf->bits <= present_bits) {
			sel = pf;
		}
	}
	if (!sel) {
		*bgr = VK_FORMAT_B8G8R8A8_UNORM;
		*rgb = VK_FORMAT_R8G8B8A8_UNORM;
	}
	else {
		*bgr = sel->bgr;
		*rgb = sel->rgb;
	}
}

qboolean vk_select_surface_format( VkPhysicalDevice physical_device, VkSurfaceKHR surface )
{
	VkFormat base_bgr, base_rgb;
	VkFormat ext_bgr, ext_rgb;
    VkSurfaceFormatKHR *candidates;
    uint32_t format_count;
    VkResult result;

    result = qvkGetPhysicalDeviceSurfaceFormatsKHR(physical_device, surface, &format_count, NULL);
    if (result < 0) {
        ri.Printf(PRINT_ERROR, "vkGetPhysicalDeviceSurfaceFormatsKHR returned error %i\n", result);
        return qfalse;
    }
 
    if (format_count == 0) {
        ri.Printf(PRINT_ERROR, "...no surface formats found\n");
        return qfalse;
    }

    candidates = (VkSurfaceFormatKHR*)malloc(format_count * sizeof(VkSurfaceFormatKHR));

    VK_CHECK(qvkGetPhysicalDeviceSurfaceFormatsKHR(physical_device, surface, &format_count, candidates));

	get_present_format(24, &base_bgr, &base_rgb);
	get_present_format(r_presentBits->integer, &ext_bgr, &ext_rgb);

	if (format_count == 1 && candidates[0].format == VK_FORMAT_UNDEFINED) {
		// special case that means we can choose any format
		vk.base_format.format = base_bgr;
		vk.base_format.colorSpace = VK_COLORSPACE_SRGB_NONLINEAR_KHR;
		vk.present_format.format = ext_bgr;
		vk.present_format.colorSpace = VK_COLORSPACE_SRGB_NONLINEAR_KHR;
	}
	else {
		uint32_t i;
		for (i = 0; i < format_count; i++) {
			if ((candidates[i].format == base_bgr || candidates[i].format == base_rgb) && candidates[i].colorSpace == VK_COLORSPACE_SRGB_NONLINEAR_KHR) {
				vk.base_format = candidates[i];
				break;
			}
		}
		if (i == format_count) {
			vk.base_format = candidates[0];
		}
		for (i = 0; i < format_count; i++) {
			if ((candidates[i].format == ext_bgr || candidates[i].format == ext_rgb) && candidates[i].colorSpace == VK_COLORSPACE_SRGB_NONLINEAR_KHR) {
				vk.present_format = candidates[i];
				break;
			}
		}
		if (i == format_count) {
			vk.present_format = vk.base_format;
		}
	}

    free(candidates);

    return qtrue;
}

// at map load, before a render scene builds its pipelines: rebuilds the swapchain and attachments when the colour
// target's format changes
void vk_set_scene_range( qboolean on )
{
    if ( vk_sceneRange == on )
        return;
    vk_sceneRange = on;
    if ( vk.device && get_hdr_format( vk.base_format.format ) != vk.color_format ) {
#ifdef USE_UPLOAD_QUEUE
        // the map's textures queued so far: the restart resets the staging command buffer they are recorded in
        vk_flush_staging_buffer( qfalse );
#endif
        vk_restart_swapchain( __func__ );
    }
}

 void vk_setup_surface_formats( VkPhysicalDevice physical_device )
{
    vk.color_format		= get_hdr_format(vk.base_format.format);
    vk.depth_format		= get_depth_format(physical_device);
    vk.bloom_format		= vk.base_format.format;
    vk.ssao_format		= VK_FORMAT_R8G8B8A8_UNORM;	// r: AO; g, b, a: r_charContactShadows' light masks
    vk.dglow_format		= vk.base_format.format;
    vk.capture_format	= VK_FORMAT_R8G8B8A8_UNORM;
    vk.blitEnabled		= vk_blit_enabled(physical_device, vk.color_format, vk.capture_format);

    if (!vk.blitEnabled)
        vk.capture_format = vk.color_format;
}

static qboolean vk_create_device( VkPhysicalDevice physical_device, int device_index ) {

#ifdef _DEBUG
	VkPhysicalDeviceTimelineSemaphoreFeatures timeline_semaphore;
	VkPhysicalDeviceVulkanMemoryModelFeatures memory_model;
	VkPhysicalDeviceBufferDeviceAddressFeatures devaddr_features;
	VkPhysicalDevice8BitStorageFeatures storage_8bit_features;
#endif

	ri.Printf(PRINT_ALL, "selected physical device: %i\n\n", device_index);

	// select surface format
	if (!vk_select_surface_format(physical_device, vk.surface)) {
		return qfalse;
	}

	vk_setup_surface_formats(physical_device);

	// select queue family
	{
		VkQueueFamilyProperties* queue_families;
		uint32_t queue_family_count;
		uint32_t i;

		qvkGetPhysicalDeviceQueueFamilyProperties(physical_device, &queue_family_count, NULL);
		queue_families = (VkQueueFamilyProperties*)malloc(queue_family_count * sizeof(VkQueueFamilyProperties));
		qvkGetPhysicalDeviceQueueFamilyProperties(physical_device, &queue_family_count, queue_families);

		// select queue family with presentation and graphics support
		vk.queue_family_index = ~0U;
		for (i = 0; i < queue_family_count; i++) {
			VkBool32 presentation_supported;
			VK_CHECK(qvkGetPhysicalDeviceSurfaceSupportKHR(physical_device, i, vk.surface, &presentation_supported));

			if (presentation_supported && (queue_families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0) {
				vk.queue_family_index = i;
				break;
			}
		}

		free(queue_families);

		if (vk.queue_family_index == ~0U) {
			ri.Printf(PRINT_ERROR, "...failed to find graphics queue family\n");

			return qfalse;
		}
	}

	// create VkDevice
	{
		char *str;
		const char *device_extension_list[24];
		uint32_t device_extension_count;
		const char *ext, *end;
		const float priority = 1.0;
		std::vector<VkExtensionProperties> extension_properties;
		VkDeviceQueueCreateInfo queue_desc, queue_descs[2];
		VkPhysicalDeviceFeatures device_features;
		VkPhysicalDeviceFeatures features;
		VkDeviceCreateInfo device_desc;
		VkResult result;
		qboolean swapchainSupported = qfalse;
		qboolean dedicatedAllocation = qfalse;
		qboolean memoryRequirements2 = qfalse;
		qboolean debugMarker = qfalse;
		qboolean toolingInfo = qfalse;
		qboolean postDepthCoverage = qfalse;
		qboolean executableProperties = qfalse;
		VkPhysicalDevicePipelineExecutablePropertiesFeaturesKHR executable_features;
		qboolean fragmentShadingRate = qfalse;
		VkPhysicalDeviceFragmentShadingRateFeaturesKHR shading_rate_features;
		qboolean presentId = qfalse;
		qboolean presentWait = qfalse;
		VkPhysicalDevicePresentIdFeaturesKHR present_id_features;
		VkPhysicalDevicePresentWaitFeaturesKHR present_wait_features;
		VkPhysicalDeviceVulkan11Features features11;
		VkPhysicalDeviceVulkan12Features features12;
#ifdef _DEBUG
		qboolean timelineSemaphore = qfalse;
		qboolean memoryModel = qfalse;
		qboolean devAddrFeat = qfalse;
		qboolean storage8bit = qfalse;
		const void** pNextPtr;
#endif
		qboolean pushDescriptor = qfalse;
		uint32_t i, len, count = 0;

		VK_CHECK(qvkEnumerateDeviceExtensionProperties(physical_device, NULL, &count, NULL));
		extension_properties.resize(count);
		VK_CHECK(qvkEnumerateDeviceExtensionProperties(physical_device, NULL, &count, extension_properties.data()));

		// fill glConfig.extensions_string
		str = vk.device_extensions_string; *str = '\0';
		end = &vk.device_extensions_string[sizeof(vk.device_extensions_string) - 1];
		glConfig.extensions_string = (const char*)vk.device_extensions_string;

		for (i = 0; i < count; i++) {
			ext = extension_properties[i].extensionName;
			if ( strcmp( ext, VK_KHR_SWAPCHAIN_EXTENSION_NAME ) == 0 ) {
				swapchainSupported = qtrue;
			}
			else if (strcmp( ext, VK_KHR_DEDICATED_ALLOCATION_EXTENSION_NAME ) == 0 ) {
				dedicatedAllocation = qtrue;
			}
			else if (strcmp( ext, VK_KHR_GET_MEMORY_REQUIREMENTS_2_EXTENSION_NAME ) == 0 ) {
				memoryRequirements2 = qtrue;
			}
			else if (strcmp( ext, VK_EXT_DEBUG_MARKER_EXTENSION_NAME ) == 0 ) {
				debugMarker = qtrue; 
			}
			else if ( strcmp( ext, VK_KHR_PRESENT_ID_EXTENSION_NAME ) == 0 ) {
				presentId = qtrue;
			}
			else if ( strcmp( ext, VK_KHR_PRESENT_WAIT_EXTENSION_NAME ) == 0 ) {
				presentWait = qtrue;
			}
			else if ( strcmp( ext, VK_EXT_TOOLING_INFO_EXTENSION_NAME ) == 0 ) {
				toolingInfo = qtrue;
			}
			else if ( strcmp( ext, VK_EXT_POST_DEPTH_COVERAGE_EXTENSION_NAME ) == 0 ) {
				postDepthCoverage = qtrue;
			}
			else if ( strcmp( ext, VK_KHR_FRAGMENT_SHADING_RATE_EXTENSION_NAME ) == 0 ) {
				fragmentShadingRate = qtrue;
			}
			else if ( strcmp( ext, VK_KHR_PIPELINE_EXECUTABLE_PROPERTIES_EXTENSION_NAME ) == 0 ) {
				executableProperties = qtrue;
			} else if ( strcmp( ext, VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME ) == 0 ) {
				pushDescriptor = qtrue;
#ifdef _DEBUG
			} else if ( strcmp( ext, VK_KHR_TIMELINE_SEMAPHORE_EXTENSION_NAME ) == 0 ) {
				timelineSemaphore = qtrue;
			} else if ( strcmp( ext, VK_KHR_VULKAN_MEMORY_MODEL_EXTENSION_NAME ) == 0 ) {
				memoryModel = qtrue;
			} else if ( strcmp( ext, VK_KHR_BUFFER_DEVICE_ADDRESS_EXTENSION_NAME ) == 0 ) {
				devAddrFeat = qtrue;
			} else if ( strcmp( ext, VK_KHR_8BIT_STORAGE_EXTENSION_NAME ) == 0 ) {
				storage8bit = qtrue;
#endif
			}

			// add this device extension to glConfig
			if (i != 0) {
				if (str + 1 >= end)
					continue;
				str = Q_stradd(str, " ");
			}
			len = (uint32_t)strlen(ext);
			if (str + len >= end)
				continue;
			str = Q_stradd(str, ext);
		}

		device_extension_count = 0;

		if (!swapchainSupported) {
			ri.Printf(PRINT_ERROR, "...required device extension is not available: %s\n", VK_KHR_SWAPCHAIN_EXTENSION_NAME);
			return qfalse;
		}

		if (!memoryRequirements2)
			dedicatedAllocation = qfalse;
		else
			vk.dedicatedAllocation = dedicatedAllocation;

#ifndef USE_DEDICATED_ALLOCATION
		vk.dedicatedAllocation = qfalse;
#endif

		device_extension_list[device_extension_count++] = VK_KHR_SWAPCHAIN_EXTENSION_NAME;

		if (vk.dedicatedAllocation) {
			device_extension_list[device_extension_count++] = VK_KHR_DEDICATED_ALLOCATION_EXTENSION_NAME;
			device_extension_list[device_extension_count++] = VK_KHR_GET_MEMORY_REQUIREMENTS_2_EXTENSION_NAME;
		}

		if (debugMarker) {
			device_extension_list[device_extension_count++] = VK_EXT_DEBUG_MARKER_EXTENSION_NAME;
			vk.debugMarkers = qtrue;
		}

		if ( toolingInfo )
			device_extension_list[device_extension_count++] = VK_EXT_TOOLING_INFO_EXTENSION_NAME;

		// render scenes' r_sceneTerrainVb: the lit pass records a fragment's samples that passed the depth test
		vk.postDepthCoverage = postDepthCoverage;
		if ( postDepthCoverage )
			device_extension_list[device_extension_count++] = VK_EXT_POST_DEPTH_COVERAGE_EXTENSION_NAME;

		// the material maps are one pushed set (without it the lit shaders' 7 sets cannot be bound: the
		// renderer then runs the fast light path, as it did before on devices binding fewer than 22 sets)
		vk.materialPushSet = pushDescriptor;
		if ( pushDescriptor )
			device_extension_list[device_extension_count++] = VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME;

		// VK_KHR_present_wait (r_presentWait): wait until an earlier frame reached the screen before the next frame
		// reads input. Enabled only when the device reports both features.
		vk.presentWaitAvailable = qfalse;
		if ( presentId && presentWait ) {
			PFN_vkGetPhysicalDeviceFeatures2KHR getFeatures2 = (PFN_vkGetPhysicalDeviceFeatures2KHR)qvkGetInstanceProcAddr( vk.instance, "vkGetPhysicalDeviceFeatures2KHR" );
			if ( getFeatures2 ) {
				VkPhysicalDeviceFeatures2 f2;
				Com_Memset( &f2, 0, sizeof( f2 ) );
				Com_Memset( &present_id_features, 0, sizeof( present_id_features ) );
				Com_Memset( &present_wait_features, 0, sizeof( present_wait_features ) );
				f2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
				f2.pNext = &present_id_features;
				present_id_features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_FEATURES_KHR;
				present_id_features.pNext = &present_wait_features;
				present_wait_features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_WAIT_FEATURES_KHR;
				getFeatures2( physical_device, &f2 );
				if ( present_id_features.presentId && present_wait_features.presentWait ) {
					device_extension_list[device_extension_count++] = VK_KHR_PRESENT_ID_EXTENSION_NAME;
					device_extension_list[device_extension_count++] = VK_KHR_PRESENT_WAIT_EXTENSION_NAME;
					vk.presentWaitAvailable = qtrue;
				}
			}
		}
		ri.Printf( PRINT_ALL, "VK_KHR_present_wait: %s\n", vk.presentWaitAvailable ? "available" : "not available" );

#ifdef _DEBUG
		if ( timelineSemaphore ) {
			device_extension_list[ device_extension_count++ ] = VK_KHR_TIMELINE_SEMAPHORE_EXTENSION_NAME;
		}

		if ( memoryModel ) {
			device_extension_list[ device_extension_count++ ] = VK_KHR_VULKAN_MEMORY_MODEL_EXTENSION_NAME;
		}
		if ( devAddrFeat ) {
			device_extension_list[ device_extension_count++ ] = VK_KHR_BUFFER_DEVICE_ADDRESS_EXTENSION_NAME;
		}
		if ( storage8bit ) {
			device_extension_list[ device_extension_count++ ] = VK_KHR_8BIT_STORAGE_EXTENSION_NAME;
		}
#endif // _DEBUG

		qvkGetPhysicalDeviceFeatures(physical_device, &device_features);

		if (device_features.fillModeNonSolid == VK_FALSE) {
			ri.Printf(PRINT_ERROR, "...fillModeNonSolid feature is not supported\n");
			return qfalse;
		}

		queue_desc.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
		queue_desc.pNext = NULL;
		queue_desc.flags = 0;
		queue_desc.queueFamilyIndex = vk.queue_family_index;
		queue_desc.queueCount = 1;
		queue_desc.pQueuePriorities = &priority;

		// a compute-only family besides it (async compute: a render scene's reflections beside the frame's post passes)
		vk.compute_family_index = ~0U;
		{
			uint32_t n = 0;
			qvkGetPhysicalDeviceQueueFamilyProperties( physical_device, &n, NULL );
			VkQueueFamilyProperties *qf = (VkQueueFamilyProperties *)malloc( n * sizeof( VkQueueFamilyProperties ) );
			qvkGetPhysicalDeviceQueueFamilyProperties( physical_device, &n, qf );
			for ( uint32_t q = 0; q < n; q++ )
				if ( ( qf[q].queueFlags & VK_QUEUE_COMPUTE_BIT ) && !( qf[q].queueFlags & VK_QUEUE_GRAPHICS_BIT ) && qf[q].queueCount > 0 ) {
					vk.compute_family_index = q;
					break;
				}
			free( qf );
		}
		queue_descs[0] = queue_desc;
		queue_descs[1] = queue_desc;
		queue_descs[1].queueFamilyIndex = vk.compute_family_index;

		Com_Memset(&features, 0, sizeof(features));
		features.fillModeNonSolid = VK_TRUE;

		// sun shadow cascades need depth clamp (casters beyond the cascade's depth range)
		vk.sunShadow.depthClamp = device_features.depthClamp ? qtrue : qfalse;
		if ( vk.sunShadow.depthClamp )
			features.depthClamp = VK_TRUE;

		// r_g2SampleShading: per-sample shading of alpha-tested character surfaces (hair strands thinner than a pixel)
		vk.sampleRateShading = device_features.sampleRateShading ? qtrue : qfalse;
		if ( vk.sampleRateShading )
			features.sampleRateShading = VK_TRUE;
		// r_hairAfterUpscale: its hair pass writes alpha 1 for each covered sample, so the resolve holds the coverage
		vk.alphaToOne = device_features.alphaToOne ? qtrue : qfalse;
		if ( vk.alphaToOne )
			features.alphaToOne = VK_TRUE;

#ifdef _DEBUG
		if ( device_features.shaderInt64 ) {
			features.shaderInt64 = VK_TRUE;
		}
#endif
		if (device_features.wideLines) { // needed for RB_SurfaceAxis
			features.wideLines = VK_TRUE;
			//vk.wideLines = qtrue;
		}

		if (device_features.shaderStorageImageMultisample) {
			features.shaderStorageImageMultisample = VK_TRUE;
			vk.shaderStorageImageMultisample = qtrue;
		}

		if ( device_features.fragmentStoresAndAtomics && device_features.vertexPipelineStoresAndAtomics ) {
			features.vertexPipelineStoresAndAtomics = VK_TRUE;
			features.fragmentStoresAndAtomics = VK_TRUE;
			vk.fragmentStores = qtrue;
		}

		// render scenes' r_sceneInvocations (bench): the lit pass's shader invocations
		vk.pipelineStatistics = device_features.pipelineStatisticsQuery ? qtrue : qfalse;
		if ( vk.pipelineStatistics )
			features.pipelineStatisticsQuery = VK_TRUE;

		// render scenes' reflections keep their depth in an r16f storage image (else they read the rgba16f history's)
		vk.storageR16f = qfalse;
		if ( device_features.shaderStorageImageExtendedFormats ) {
			VkFormatProperties fp;
			qvkGetPhysicalDeviceFormatProperties( physical_device, VK_FORMAT_R16_SFLOAT, &fp );
			if ( fp.optimalTilingFeatures & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT ) {
				features.shaderStorageImageExtendedFormats = VK_TRUE;
				vk.storageR16f = qtrue;
			}
		}

		if(device_features.multiDrawIndirect) {
			features.multiDrawIndirect = VK_TRUE;
		}
		vk.multiDrawIndirect = device_features.multiDrawIndirect ? qtrue : qfalse;

		// render scenes (vk_scene.cpp) index each command's instances from its first instance
		vk.drawIndirectFirstInstance = device_features.drawIndirectFirstInstance ? qtrue : qfalse;
		if ( vk.drawIndirectFirstInstance )
			features.drawIndirectFirstInstance = VK_TRUE;

#ifdef USE_VK_PBR
		if ( device_features.geometryShader )
			features.geometryShader = VK_TRUE;
#endif
		if (r_ext_texture_filter_anisotropic->integer && device_features.samplerAnisotropy) {
			features.samplerAnisotropy = VK_TRUE;
			vk.samplerAnisotropy = qtrue;
		}

		device_desc.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
		device_desc.pNext = NULL;
		device_desc.flags = 0;
		device_desc.queueCreateInfoCount = vk.compute_family_index != ~0U ? 2 : 1;
		device_desc.pQueueCreateInfos = queue_descs;
		device_desc.enabledLayerCount = 0;
		device_desc.ppEnabledLayerNames = NULL;
		device_desc.enabledExtensionCount = device_extension_count;
		device_desc.ppEnabledExtensionNames = device_extension_list;
		device_desc.pEnabledFeatures = &features;

#ifdef _DEBUG
		pNextPtr = (const void **)&device_desc.pNext;

		if ( timelineSemaphore ) {
			*pNextPtr = &timeline_semaphore;
			timeline_semaphore.pNext = NULL;
			timeline_semaphore.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES;
			timeline_semaphore.timelineSemaphore = VK_TRUE;
			pNextPtr = (const void **)&timeline_semaphore.pNext;
		}
		if ( memoryModel ) {
			*pNextPtr = &memory_model;
			memory_model.pNext = NULL;
			memory_model.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_MEMORY_MODEL_FEATURES;
			memory_model.vulkanMemoryModel = VK_TRUE;
			memory_model.vulkanMemoryModelAvailabilityVisibilityChains = VK_FALSE;
			memory_model.vulkanMemoryModelDeviceScope = VK_TRUE;
			pNextPtr = (const void **)&memory_model.pNext;
		}
		if ( devAddrFeat ) {
			*pNextPtr = &devaddr_features;
			devaddr_features.pNext = NULL;
			devaddr_features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES;
			devaddr_features.bufferDeviceAddress = VK_TRUE;
			devaddr_features.bufferDeviceAddressCaptureReplay = VK_FALSE;
			devaddr_features.bufferDeviceAddressMultiDevice = VK_FALSE;
			pNextPtr = (const void **)&devaddr_features.pNext;
		}
		if ( storage8bit ) {
			*pNextPtr = &storage_8bit_features;
			storage_8bit_features.pNext = NULL;
			storage_8bit_features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_8BIT_STORAGE_FEATURES;
			storage_8bit_features.storageBuffer8BitAccess = VK_TRUE;
			storage_8bit_features.storagePushConstant8 = VK_FALSE;
			storage_8bit_features.uniformAndStorageBuffer8BitAccess = VK_TRUE;
			pNextPtr = (const void **)&storage_8bit_features.pNext;
		}
#endif

		// render scenes' GPU-driven draws (vk_scene.cpp): Vulkan 1.2's draw counts from a buffer, draw parameters and
		// descriptor indexing (every scene image in one array). Not with the debug build's own 1.2 feature structs.
		vk.gpuDriven = qfalse;
		vk.subgroupOps = qfalse;
		const char *rtSkip = "a debug build (no Vulkan 1.2 feature structs)";	// (r_rt 1 told why it stays off)
#ifndef _DEBUG
		{
			rtSkip = "Vulkan 1.2 is not available (instance or device)";
			VkPhysicalDeviceProperties props;
			qvkGetPhysicalDeviceProperties( physical_device, &props );
			PFN_vkGetPhysicalDeviceFeatures2 getFeatures2 = (PFN_vkGetPhysicalDeviceFeatures2)qvkGetInstanceProcAddr( vk.instance, "vkGetPhysicalDeviceFeatures2" );
			PFN_vkGetPhysicalDeviceProperties2 getProperties2 = (PFN_vkGetPhysicalDeviceProperties2)qvkGetInstanceProcAddr( vk.instance, "vkGetPhysicalDeviceProperties2" );
			if ( vk.instanceApiVersion >= VK_API_VERSION_1_2 && props.apiVersion >= VK_API_VERSION_1_2 && getFeatures2 && getProperties2 ) {
				VkPhysicalDeviceFeatures2 f2;
				Com_Memset( &f2, 0, sizeof( f2 ) );
				Com_Memset( &features11, 0, sizeof( features11 ) );
				Com_Memset( &features12, 0, sizeof( features12 ) );
				f2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
				f2.pNext = &features11;
				features11.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES;
				features11.pNext = &features12;
				features12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
				getFeatures2( physical_device, &f2 );
				const qboolean have = ( features11.shaderDrawParameters && features12.drawIndirectCount && features12.runtimeDescriptorArray
					&& features12.shaderSampledImageArrayNonUniformIndexing && device_features.multiDrawIndirect
					&& device_features.shaderStorageBufferArrayDynamicIndexing ) ? qtrue : qfalse;	// (scene_compact.comp's buffer arrays)
				rtSkip = "the device lacks the GPU-driven draws' features (draw parameters, draw indirect count, descriptor indexing)";

				VkPhysicalDeviceSubgroupProperties sg;
				VkPhysicalDeviceProperties2 p2;
				Com_Memset( &sg, 0, sizeof( sg ) );
				Com_Memset( &p2, 0, sizeof( p2 ) );
				sg.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES;
				p2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
				p2.pNext = &sg;
				getProperties2( physical_device, &p2 );
				const VkSubgroupFeatureFlags ops = VK_SUBGROUP_FEATURE_BASIC_BIT | VK_SUBGROUP_FEATURE_VOTE_BIT | VK_SUBGROUP_FEATURE_BALLOT_BIT | VK_SUBGROUP_FEATURE_ARITHMETIC_BIT;
				const VkShaderStageFlags stages = VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT;
				vk.subgroupOps = ( ( sg.supportedOperations & ops ) == ops && ( sg.supportedStages & stages ) == stages ) ? qtrue : qfalse;
				vk.subgroupSize = sg.subgroupSize;

				if ( have ) {
					Com_Memset( &features11, 0, sizeof( features11 ) );
					Com_Memset( &features12, 0, sizeof( features12 ) );
					features11.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES;
					features11.pNext = &features12;
					features11.shaderDrawParameters = VK_TRUE;
					features12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
					features12.drawIndirectCount = VK_TRUE;
					features12.runtimeDescriptorArray = VK_TRUE;
					features12.shaderSampledImageArrayNonUniformIndexing = VK_TRUE;
					features.shaderStorageBufferArrayDynamicIndexing = VK_TRUE;
					const void **tail = (const void **)&device_desc.pNext;
					while ( *tail )
						tail = (const void **)&( (VkBaseOutStructure *)*tail )->pNext;
					*tail = &features11;
					vk.gpuDriven = qtrue;
					// r_rt (latched): acceleration structures and ray queries, with buffer device addresses
					vk_rt_device_setup( physical_device, getFeatures2, extension_properties.data(), count, device_extension_list,
						&device_extension_count, &device_desc, &features12 );
				}

				// render scenes' coarse shading of far surfaces (r_sceneVrs): a rate per triangle, written by the
				// GPU-driven scene.vert, which replaces the pipeline's 1 x 1 in the lit pass
				vk.shadingRate = qfalse;
				if ( vk.gpuDriven && fragmentShadingRate ) {
					Com_Memset( &f2, 0, sizeof( f2 ) );
					Com_Memset( &shading_rate_features, 0, sizeof( shading_rate_features ) );
					f2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
					f2.pNext = &shading_rate_features;
					shading_rate_features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADING_RATE_FEATURES_KHR;
					getFeatures2( physical_device, &f2 );
					if ( shading_rate_features.pipelineFragmentShadingRate && shading_rate_features.primitiveFragmentShadingRate ) {
						Com_Memset( &shading_rate_features, 0, sizeof( shading_rate_features ) );
						shading_rate_features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADING_RATE_FEATURES_KHR;
						shading_rate_features.pipelineFragmentShadingRate = VK_TRUE;
						shading_rate_features.primitiveFragmentShadingRate = VK_TRUE;
						device_extension_list[device_extension_count++] = VK_KHR_FRAGMENT_SHADING_RATE_EXTENSION_NAME;
						device_desc.enabledExtensionCount = device_extension_count;
						const void **tail = (const void **)&device_desc.pNext;
						while ( *tail )
							tail = (const void **)&( (VkBaseOutStructure *)*tail )->pNext;
						*tail = &shading_rate_features;
						vk.shadingRate = qtrue;
					}
				}
			}
		}
#endif
		if ( !vk.gpuDriven )	// (vk_rt_device_setup is called only on the GPU-driven path)
			vk_rt_device_skipped( rtSkip );
		// the driver's statistics of a pipeline (registers, occupancy: r_sceneShaderStats prints the render scene's); only
		// when asked for (set before the renderer starts)
		vk.pipelineStats = qfalse;
		if ( executableProperties && ri.Cvar_VariableIntegerValue( "r_sceneShaderStats" ) ) {
			Com_Memset( &executable_features, 0, sizeof( executable_features ) );
			executable_features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_EXECUTABLE_PROPERTIES_FEATURES_KHR;
			executable_features.pipelineExecutableInfo = VK_TRUE;
			device_extension_list[device_extension_count++] = VK_KHR_PIPELINE_EXECUTABLE_PROPERTIES_EXTENSION_NAME;
			device_desc.enabledExtensionCount = device_extension_count;
			const void **tail = (const void **)&device_desc.pNext;
			while ( *tail )
				tail = (const void **)&( (VkBaseOutStructure *)*tail )->pNext;
			*tail = &executable_features;
			vk.pipelineStats = qtrue;
		}
		ri.Printf( PRINT_ALL, "GPU-driven render scenes: %s; subgroup operations: %s; primitive shading rates: %s\n", vk.gpuDriven ? "available" : "not available",
			vk.subgroupOps ? "available" : "not available", vk.shadingRate ? "available" : "not available" );

		if ( vk.presentWaitAvailable ) {
			const void **tail = (const void **)&device_desc.pNext;
			while ( *tail )
				tail = (const void **)&( (VkBaseOutStructure *)*tail )->pNext;
			present_id_features.pNext = &present_wait_features;
			present_wait_features.pNext = NULL;
			present_id_features.presentId = VK_TRUE;
			present_wait_features.presentWait = VK_TRUE;
			*tail = &present_id_features;
		}

		std::vector<const char *> enabledExtensions(device_extension_list, device_extension_list + device_extension_count);
		vk_dlss_ngx_extensions(physical_device, extension_properties.data(), count, enabledExtensions);
		device_desc.enabledExtensionCount = (uint32_t)enabledExtensions.size();
		device_desc.ppEnabledExtensionNames = enabledExtensions.data();
		result = qvkCreateDevice(physical_device, &device_desc, NULL, &vk.device);
		if (result < 0) {
			ri.Printf(PRINT_ERROR, "vkCreateDevice returned %s\n", vk_result_string(result));
			return qfalse;
		}
	}

	return qtrue;
}

#define INIT_INSTANCE_FUNCTION(func) \
	q##func = (PFN_ ## func)qvkGetInstanceProcAddr(vk.instance, #func); \
	if (q##func == NULL) {											\
		ri.Error(ERR_FATAL, "Failed to find entrypoint %s", #func);	\
	}

#define INIT_INSTANCE_FUNCTION_EXT(func) \
	q##func = (PFN_ ## func)qvkGetInstanceProcAddr(vk.instance, #func);


#define INIT_DEVICE_FUNCTION(func) \
	q##func = (PFN_ ## func) qvkGetDeviceProcAddr(vk.device, #func);\
	if (q##func == NULL) {											\
		ri.Error(ERR_FATAL, "Failed to find entrypoint %s", #func);	\
	}

#define INIT_DEVICE_FUNCTION_EXT(func) \
	q##func = (PFN_ ## func) qvkGetDeviceProcAddr(vk.device, #func);

void vk_init_library( void )
{
	VkPhysicalDeviceProperties props;
	VkPhysicalDevice *physical_devices;
	uint32_t device_count;
	int device_index, i;
	VkResult res;
#ifdef _WIN32
	qboolean deviceCountRetried = qfalse;
__initStart:
#endif

	Com_Memset(&vk, 0, sizeof(vk));

	qvkGetInstanceProcAddr = (PFN_vkGetInstanceProcAddr)ri.VK_GetInstanceProcAddress();
	if (qvkGetInstanceProcAddr == NULL)
		vk_debug("Failed to find entrypoint vkGetInstanceProcAddr\n");

	//
	// Get functions that do not depend on VkInstance (vk.instance == nullptr at this point).
	//
	INIT_INSTANCE_FUNCTION(vkCreateInstance)
	INIT_INSTANCE_FUNCTION(vkEnumerateInstanceExtensionProperties)

	//
	// Get instance level functions.
	//
	vk_create_instance();

	INIT_INSTANCE_FUNCTION(vkCreateDevice)
	INIT_INSTANCE_FUNCTION(vkDestroyInstance)
	INIT_INSTANCE_FUNCTION(vkEnumerateDeviceExtensionProperties)
	INIT_INSTANCE_FUNCTION(vkEnumeratePhysicalDevices)
	INIT_INSTANCE_FUNCTION(vkGetDeviceProcAddr)
	INIT_INSTANCE_FUNCTION(vkGetPhysicalDeviceFeatures)
	INIT_INSTANCE_FUNCTION(vkGetPhysicalDeviceFormatProperties)
	INIT_INSTANCE_FUNCTION(vkGetPhysicalDeviceMemoryProperties)
	INIT_INSTANCE_FUNCTION(vkGetPhysicalDeviceProperties)
	INIT_INSTANCE_FUNCTION(vkGetPhysicalDeviceQueueFamilyProperties)
	INIT_INSTANCE_FUNCTION(vkDestroySurfaceKHR)
	INIT_INSTANCE_FUNCTION(vkGetPhysicalDeviceSurfaceCapabilitiesKHR)
	INIT_INSTANCE_FUNCTION(vkGetPhysicalDeviceSurfaceFormatsKHR)
	INIT_INSTANCE_FUNCTION(vkGetPhysicalDeviceSurfacePresentModesKHR)
	INIT_INSTANCE_FUNCTION(vkGetPhysicalDeviceSurfaceSupportKHR)

#ifdef USE_VK_VALIDATION
	#ifdef USE_DEBUG_REPORT
		INIT_INSTANCE_FUNCTION_EXT(vkCreateDebugReportCallbackEXT)
		INIT_INSTANCE_FUNCTION_EXT(vkDestroyDebugReportCallbackEXT)
	#endif
	#ifdef USE_DEBUG_UTILS
		INIT_INSTANCE_FUNCTION_EXT(vkCreateDebugUtilsMessengerEXT)
		INIT_INSTANCE_FUNCTION_EXT(vkDestroyDebugUtilsMessengerEXT)
	#endif

	vk_create_debug_callback();
#endif

	// create surface
#if defined(USE_JK2) || defined(USE_OPENJK)	// should backport (void**) to EJK
	if (!ri.VK_createSurfaceImpl(vk.instance, (void**)&vk.surface)) 
#else
	if (!ri.VK_createSurfaceImpl(vk.instance, &vk.surface)) 
#endif
	{
		ri.Error(ERR_FATAL, "Error creating Vulkan surface");
		return;
	}

	res = qvkEnumeratePhysicalDevices(vk.instance, &device_count, NULL);
	if (device_count == 0) {
#ifdef _WIN32
		if (!deviceCountRetried) {
			// May be a conflict between VK_LAYER_AMD_swichable_graphics and VK_LAYER_NV_optimus on laptops with AMD + Nvidia GPUs:
			// https://stackoverflow.com/questions/68109171/vkenumeratephysicaldevices-not-finding-all-gpus/68631366#68631366
			ri.Printf(PRINT_WARNING, "Vulkan: No physical devices found. Retrying with AMD_SWITCHABLE_GRAPHICS disabled.\n");

			// Clear instance with a subset of vk_shutdown
			qvkDestroySurfaceKHR(vk.instance, vk.surface, NULL);
#ifdef USE_VK_VALIDATION
	#ifdef USE_DEBUG_REPORT
			if (qvkDestroyDebugReportCallbackEXT && vk.debug_callback)
				qvkDestroyDebugReportCallbackEXT(vk.instance, vk.debug_callback, NULL);
	#endif
	#ifdef USE_DEBUG_UTILS
			if (qvkDestroyDebugUtilsMessengerEXT && vk.debug_utils_messenger)
				qvkDestroyDebugUtilsMessengerEXT(vk.instance, vk.debug_utils_messenger, NULL);
	#endif
#endif
			qvkDestroyInstance(vk.instance, NULL);
			vk_deinit_library();

			// Disable the AMD layer and try again.
			SetEnvironmentVariable("DISABLE_LAYER_AMD_SWITCHABLE_GRAPHICS_1", "1");
			deviceCountRetried = qtrue;
			goto __initStart;
		}
#endif
		ri.Error(ERR_FATAL, "Vulkan: no physical devices found");
		return;
	}
	else if (res < 0) {
		ri.Error(ERR_FATAL, "vkEnumeratePhysicalDevices returned %s", vk_result_string(res));
		return;
	}

	physical_devices = (VkPhysicalDevice*)malloc(device_count * sizeof(VkPhysicalDevice));
	VK_CHECK(qvkEnumeratePhysicalDevices(vk.instance, &device_count, physical_devices));

	// initial physical device index
	device_index = r_device->integer;

	ri.Printf(PRINT_ALL, "\n\n----- Available physical devices -----\n");
	for (i = 0; i < device_count; i++) {
		qvkGetPhysicalDeviceProperties(physical_devices[i], &props);
		ri.Printf(PRINT_ALL, " %i: %s\n", i, renderer_name(&props));
		if (device_index == -1 && props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) {
			device_index = i;
		}
		else if (device_index == -2 && props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU) {
			device_index = i;
		}
	}


	vk.physical_device = VK_NULL_HANDLE;
	for (i = 0; i < device_count; i++, device_index++) {
		if (device_index >= device_count || device_index < 0) {
			device_index = 0;
		}
		if (vk_create_device(physical_devices[device_index], device_index)) {
			vk.physical_device = physical_devices[device_index];
			break;
		}
	}

	free(physical_devices);

	if (vk.physical_device == VK_NULL_HANDLE) {
		ri.Error(ERR_FATAL, "Vulkan: unable to find any suitable physical device");
		return;
	}

	//
	// Get device level functions.
	//
	INIT_DEVICE_FUNCTION(vkAllocateCommandBuffers)
	INIT_DEVICE_FUNCTION(vkAllocateDescriptorSets)
	INIT_DEVICE_FUNCTION(vkAllocateMemory)
	INIT_DEVICE_FUNCTION(vkBeginCommandBuffer)
	INIT_DEVICE_FUNCTION(vkBindBufferMemory)
	INIT_DEVICE_FUNCTION(vkBindImageMemory)
	INIT_DEVICE_FUNCTION(vkCmdBeginRenderPass)
	INIT_DEVICE_FUNCTION(vkCmdBindDescriptorSets)
	INIT_DEVICE_FUNCTION(vkCmdBindIndexBuffer)
	INIT_DEVICE_FUNCTION(vkCmdBindPipeline)
	INIT_DEVICE_FUNCTION(vkCmdBindVertexBuffers)
	INIT_DEVICE_FUNCTION(vkCmdBlitImage)
	INIT_DEVICE_FUNCTION(vkCmdClearAttachments)
	INIT_DEVICE_FUNCTION(vkCmdCopyBuffer)
	INIT_DEVICE_FUNCTION(vkCmdCopyBufferToImage)
	INIT_DEVICE_FUNCTION(vkCmdCopyImage)
	INIT_DEVICE_FUNCTION(vkCmdCopyImageToBuffer)
	INIT_DEVICE_FUNCTION(vkCmdDraw)
	INIT_DEVICE_FUNCTION(vkCmdDrawIndexed)
	INIT_DEVICE_FUNCTION(vkCmdEndRenderPass)
	//INIT_DEVICE_FUNCTION(vkCmdNextSubpass)
	INIT_DEVICE_FUNCTION(vkCmdPipelineBarrier)
	INIT_DEVICE_FUNCTION(vkCmdPushConstants)
	INIT_DEVICE_FUNCTION(vkCmdSetDepthBias)
	INIT_DEVICE_FUNCTION(vkCmdSetScissor)
	INIT_DEVICE_FUNCTION(vkCmdSetViewport)
	INIT_DEVICE_FUNCTION(vkCreateBuffer)
	INIT_DEVICE_FUNCTION(vkCreateCommandPool)
	INIT_DEVICE_FUNCTION(vkCreateDescriptorPool)
	INIT_DEVICE_FUNCTION(vkCreateDescriptorSetLayout)
	INIT_DEVICE_FUNCTION(vkCreateFence)
	INIT_DEVICE_FUNCTION(vkCreateFramebuffer)
	INIT_DEVICE_FUNCTION(vkCreateGraphicsPipelines)
	INIT_DEVICE_FUNCTION(vkCreateImage)
	INIT_DEVICE_FUNCTION(vkCreateImageView)
	INIT_DEVICE_FUNCTION(vkCreatePipelineCache)
	INIT_DEVICE_FUNCTION(vkGetPipelineCacheData)
	INIT_DEVICE_FUNCTION(vkCreatePipelineLayout)
	INIT_DEVICE_FUNCTION(vkCreateRenderPass)
	INIT_DEVICE_FUNCTION(vkCreateSampler)
	INIT_DEVICE_FUNCTION(vkCreateSemaphore)
	INIT_DEVICE_FUNCTION(vkCreateShaderModule)
	INIT_DEVICE_FUNCTION(vkDestroyBuffer)
	INIT_DEVICE_FUNCTION(vkDestroyCommandPool)
	INIT_DEVICE_FUNCTION(vkDestroyDescriptorPool)
	INIT_DEVICE_FUNCTION(vkDestroyDescriptorSetLayout)
	INIT_DEVICE_FUNCTION(vkDestroyDevice)
	INIT_DEVICE_FUNCTION(vkDestroyFence)
	INIT_DEVICE_FUNCTION(vkDestroyFramebuffer)
	INIT_DEVICE_FUNCTION(vkDestroyImage)
	INIT_DEVICE_FUNCTION(vkDestroyImageView)
	INIT_DEVICE_FUNCTION(vkDestroyPipeline)
	INIT_DEVICE_FUNCTION(vkDestroyPipelineCache)
	INIT_DEVICE_FUNCTION(vkDestroyPipelineLayout)
	INIT_DEVICE_FUNCTION(vkDestroyRenderPass)
	INIT_DEVICE_FUNCTION(vkDestroySampler)
	INIT_DEVICE_FUNCTION(vkDestroySemaphore)
	INIT_DEVICE_FUNCTION(vkDestroyShaderModule)
	INIT_DEVICE_FUNCTION(vkDeviceWaitIdle)
	INIT_DEVICE_FUNCTION(vkEndCommandBuffer)
	//INIT_DEVICE_FUNCTION(vkFlushMappedMemoryRanges)
	INIT_DEVICE_FUNCTION(vkFreeCommandBuffers)
	INIT_DEVICE_FUNCTION(vkFreeDescriptorSets)
	INIT_DEVICE_FUNCTION(vkFreeMemory)
	INIT_DEVICE_FUNCTION(vkGetBufferMemoryRequirements)
	INIT_DEVICE_FUNCTION(vkGetDeviceQueue)
	INIT_DEVICE_FUNCTION(vkGetImageMemoryRequirements)
	INIT_DEVICE_FUNCTION(vkGetImageSubresourceLayout)
	INIT_DEVICE_FUNCTION(vkInvalidateMappedMemoryRanges)
	INIT_DEVICE_FUNCTION(vkMapMemory)
	INIT_DEVICE_FUNCTION(vkQueueSubmit)
	INIT_DEVICE_FUNCTION(vkQueueWaitIdle)
	INIT_DEVICE_FUNCTION(vkResetCommandBuffer)
	INIT_DEVICE_FUNCTION(vkResetDescriptorPool)
	INIT_DEVICE_FUNCTION(vkResetFences)
	INIT_DEVICE_FUNCTION(vkUnmapMemory)
	INIT_DEVICE_FUNCTION(vkUpdateDescriptorSets)
	INIT_DEVICE_FUNCTION(vkWaitForFences)
	INIT_DEVICE_FUNCTION(vkAcquireNextImageKHR)
	INIT_DEVICE_FUNCTION(vkCreateSwapchainKHR)
	INIT_DEVICE_FUNCTION(vkDestroySwapchainKHR)
	INIT_DEVICE_FUNCTION(vkGetSwapchainImagesKHR)
	INIT_DEVICE_FUNCTION(vkQueuePresentKHR)

	if (vk.dedicatedAllocation) {
		INIT_DEVICE_FUNCTION_EXT(vkGetBufferMemoryRequirements2KHR);
		INIT_DEVICE_FUNCTION_EXT(vkGetImageMemoryRequirements2KHR);
		if (!qvkGetBufferMemoryRequirements2KHR || !qvkGetImageMemoryRequirements2KHR) {
			vk.dedicatedAllocation = qfalse;
		}
	}

	if (vk.debugMarkers) {
		INIT_DEVICE_FUNCTION_EXT(vkDebugMarkerSetObjectNameEXT)
	}

	INIT_DEVICE_FUNCTION_EXT(vkCmdClearColorImage)
	if ( vk.materialPushSet ) {
		INIT_DEVICE_FUNCTION_EXT(vkCmdPushDescriptorSetKHR)
		if ( !qvkCmdPushDescriptorSetKHR )
			vk.materialPushSet = qfalse;
	}

	INIT_DEVICE_FUNCTION(vkCmdDrawIndirect)
	INIT_DEVICE_FUNCTION(vkCmdDrawIndexedIndirect)
	if ( vk.gpuDriven ) {
		INIT_DEVICE_FUNCTION_EXT(vkCmdDrawIndexedIndirectCount)
		if ( !qvkCmdDrawIndexedIndirectCount )
			vk.gpuDriven = qfalse;
	}
	INIT_DEVICE_FUNCTION(vkCmdDispatch)
	INIT_DEVICE_FUNCTION(vkCreateComputePipelines)

#ifdef USE_VK_IMGUI
	INIT_DEVICE_FUNCTION(vkFlushMappedMemoryRanges)
	INIT_DEVICE_FUNCTION(vkResetCommandPool)
#endif

	vk_vram_hook();	// every allocation through the ledger from here on
}

#undef INIT_INSTANCE_FUNCTION
#undef INIT_INSTANCE_FUNCTION_EXT
#undef INIT_DEVICE_FUNCTION
#undef INIT_DEVICE_FUNCTION_EXT

void vk_deinit_library( void )
{
	qvkCreateInstance = NULL;
	qvkEnumerateInstanceExtensionProperties = NULL;

	qvkCreateDevice = NULL;
	qvkDestroyInstance = NULL;
	qvkEnumerateDeviceExtensionProperties = NULL;
	qvkEnumeratePhysicalDevices = NULL;
	qvkGetDeviceProcAddr = NULL;
	qvkGetPhysicalDeviceFeatures = NULL;
	qvkGetPhysicalDeviceFormatProperties = NULL;
	qvkGetPhysicalDeviceMemoryProperties = NULL;
	qvkGetPhysicalDeviceProperties = NULL;
	qvkGetPhysicalDeviceQueueFamilyProperties = NULL;
	qvkDestroySurfaceKHR = NULL;
	qvkGetPhysicalDeviceSurfaceCapabilitiesKHR = NULL;
	qvkGetPhysicalDeviceSurfaceFormatsKHR = NULL;
	qvkGetPhysicalDeviceSurfacePresentModesKHR = NULL;
	qvkGetPhysicalDeviceSurfaceSupportKHR = NULL;
#ifdef USE_VK_VALIDATION
	#ifdef USE_DEBUG_REPORT
		qvkCreateDebugReportCallbackEXT = NULL;
		qvkDestroyDebugReportCallbackEXT = NULL;
	#endif
	#ifdef USE_DEBUG_UTILS
		qvkCreateDebugUtilsMessengerEXT = NULL;
		qvkDestroyDebugUtilsMessengerEXT = NULL;
	#endif
#endif
	qvkAllocateCommandBuffers = NULL;
	qvkAllocateDescriptorSets = NULL;
	qvkAllocateMemory = NULL;
	qvkBeginCommandBuffer = NULL;
	qvkBindBufferMemory = NULL;
	qvkBindImageMemory = NULL;
	qvkCmdBeginRenderPass = NULL;
	qvkCmdBindDescriptorSets = NULL;
	qvkCmdBindIndexBuffer = NULL;
	qvkCmdBindPipeline = NULL;
	qvkCmdBindVertexBuffers = NULL;
	qvkCmdBlitImage = NULL;
	qvkCmdClearAttachments = NULL;
	qvkCmdCopyBuffer = NULL;
	qvkCmdCopyBufferToImage = NULL;
	qvkCmdCopyImageToBuffer = NULL;
	qvkCmdCopyImage = NULL;
	qvkCmdDraw = NULL;
	qvkCmdDrawIndexed = NULL;
	qvkCmdEndRenderPass = NULL;
	//qvkCmdNextSubpass = NULL;
	qvkCmdPipelineBarrier = NULL;
	qvkCmdPushConstants = NULL;
	qvkCmdSetDepthBias = NULL;
	qvkCmdSetScissor = NULL;
	qvkCmdSetViewport = NULL;
	qvkCreateBuffer = NULL;
	qvkCreateCommandPool = NULL;
	qvkCreateDescriptorPool = NULL;
	qvkCreateDescriptorSetLayout = NULL;
	qvkCreateFence = NULL;
	qvkCreateFramebuffer = NULL;
	qvkCreateGraphicsPipelines = NULL;
	qvkCreateImage = NULL;
	qvkCreateImageView = NULL;
	qvkCreatePipelineCache = NULL;
	qvkGetPipelineCacheData = NULL;
	qvkCreatePipelineLayout = NULL;
	qvkCreateRenderPass = NULL;
	qvkCreateSampler = NULL;
	qvkCreateSemaphore = NULL;
	qvkCreateShaderModule = NULL;
	qvkDestroyBuffer = NULL;
	qvkDestroyCommandPool = NULL;
	qvkDestroyDescriptorPool = NULL;
	qvkDestroyDescriptorSetLayout = NULL;
	qvkDestroyDevice = NULL;
	qvkDestroyFence = NULL;
	qvkDestroyFramebuffer = NULL;
	qvkDestroyImage = NULL;
	qvkDestroyImageView = NULL;
	qvkDestroyPipeline = NULL;
	qvkDestroyPipelineCache = NULL;
	qvkDestroyPipelineLayout = NULL;
	qvkDestroyRenderPass = NULL;
	qvkDestroySampler = NULL;
	qvkDestroySemaphore = NULL;
	qvkDestroyShaderModule = NULL;
	qvkDeviceWaitIdle = NULL;
	qvkEndCommandBuffer = NULL;
	//qvkFlushMappedMemoryRanges = NULL;
	qvkFreeCommandBuffers = NULL;
	qvkFreeDescriptorSets = NULL;
	qvkFreeMemory = NULL;
	qvkGetBufferMemoryRequirements = NULL;
	qvkGetDeviceQueue = NULL;
	qvkGetImageMemoryRequirements = NULL;
	qvkGetImageSubresourceLayout = NULL;
	qvkInvalidateMappedMemoryRanges = NULL;
	qvkMapMemory = NULL;
	qvkQueueSubmit = NULL;
	qvkQueueWaitIdle = NULL;
	qvkResetCommandBuffer = NULL;
	qvkResetDescriptorPool = NULL;
	qvkResetFences = NULL;
	qvkUnmapMemory = NULL;
	qvkUpdateDescriptorSets = NULL;
	qvkCmdPushDescriptorSetKHR = NULL;
	qvkWaitForFences = NULL;
	qvkAcquireNextImageKHR = NULL;
	qvkCreateSwapchainKHR = NULL;
	qvkDestroySwapchainKHR = NULL;
	qvkGetSwapchainImagesKHR = NULL;
	qvkQueuePresentKHR = NULL;

	qvkGetBufferMemoryRequirements2KHR = NULL;
	qvkGetImageMemoryRequirements2KHR = NULL;

	qvkDebugMarkerSetObjectNameEXT = NULL;

	qvkCmdClearColorImage = NULL;

#ifdef USE_VK_IMGUI
	qvkFlushMappedMemoryRanges = NULL;
	qvkResetCommandPool = NULL;
#endif

	qvkCmdDrawIndirect = NULL;
	qvkCmdDrawIndexedIndirect = NULL;
	qvkCmdDrawIndexedIndirectCount = NULL;
	qvkCmdDispatch = NULL;
	qvkCreateComputePipelines = NULL;
}

#define FORMAT_DEPTH(format, r_bits, g_bits, b_bits) case(VK_FORMAT_##format): *r = r_bits; *b = b_bits; *g = g_bits; return qtrue;
qboolean vk_surface_format_color_depth( VkFormat format, int *r, int *g, int *b ) {
	switch (format) {
		// Common formats from https://vulkan.gpuinfo.org/listsurfaceformats.php
		FORMAT_DEPTH(B8G8R8A8_UNORM, 255, 255, 255)
		FORMAT_DEPTH(B8G8R8A8_SRGB, 255, 255, 255)
		FORMAT_DEPTH(A2B10G10R10_UNORM_PACK32, 1023, 1023, 1023)
		FORMAT_DEPTH(R8G8B8A8_UNORM, 255, 255, 255)
		FORMAT_DEPTH(R8G8B8A8_SRGB, 255, 255, 255)
		FORMAT_DEPTH(A2R10G10B10_UNORM_PACK32, 1023, 1023, 1023)
		FORMAT_DEPTH(R5G6B5_UNORM_PACK16, 31, 63, 31)
		FORMAT_DEPTH(R8G8B8A8_SNORM, 255, 255, 255)
		FORMAT_DEPTH(A8B8G8R8_UNORM_PACK32, 255, 255, 255)
		FORMAT_DEPTH(A8B8G8R8_SNORM_PACK32, 255, 255, 255)
		FORMAT_DEPTH(A8B8G8R8_SRGB_PACK32, 255, 255, 255)
		FORMAT_DEPTH(R16G16B16A16_UNORM, 65535, 65535, 65535)
		FORMAT_DEPTH(R16G16B16A16_SNORM, 65535, 65535, 65535)
		FORMAT_DEPTH(B5G6R5_UNORM_PACK16, 31, 63, 31)
		FORMAT_DEPTH(B8G8R8A8_SNORM, 255, 255, 255)
		FORMAT_DEPTH(R4G4B4A4_UNORM_PACK16, 15, 15, 15)
		FORMAT_DEPTH(B4G4R4A4_UNORM_PACK16, 15, 15, 15)
		FORMAT_DEPTH(A1R5G5B5_UNORM_PACK16, 31, 31, 31)
		FORMAT_DEPTH(R5G5B5A1_UNORM_PACK16, 31, 31, 31)
		FORMAT_DEPTH(B5G5R5A1_UNORM_PACK16, 31, 31, 31)
		default:
			*r = 255; *g = 255; *b = 255; return qfalse;
	}
}
