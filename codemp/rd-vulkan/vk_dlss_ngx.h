// Optional Vulkan backend for NVIDIA DLSS Super Resolution.
#pragma once

#include "vulkan/vulkan.h"
#include <vector>

struct vkDlssImage_t {
	VkImage image;
	VkImageView view;
	VkFormat format;
	VkImageAspectFlags aspect;
	uint32_t width, height;
};

// Query before instance/device creation. All extension names in enabled remain
// valid until the caller releases its array of enumerated properties.
void vk_dlss_ngx_extensions(VkPhysicalDevice physicalDevice, const VkExtensionProperties *available,
                            uint32_t count, std::vector<const char *> &enabled);
bool vk_dlss_ngx_init();
// DLSS Ray Reconstruction (r_rt, NVSDK_NGX_Feature_RayReconstruction in nvngx_dlssd.dll): the denoiser and upscaler in
// one, guided by the G-buffer at the input's size. Available once vk_dlss_ngx_init has run and the driver found the DLL.
struct vkDlssGuides_t {
	vkDlssImage_t diffuseAlbedo, specularAlbedo, normalRoughness;	// (roughness in the normals' w: the packed mode)
	vkDlssImage_t hdrColor;	// the input as linear light (r_rtShade), used when hdr and the feature was made HDR
	bool hdr;
	// r_rtDlssRRTransparency: the traced light before the blended passes (glass, water, effects) drew over it, beside the
	// finished frame's (hdrColor) as NGX's ColorBefore/AfterTransparency, so RR can tell a pane's layer from the surface
	vkDlssImage_t hdrBeforeTransparency;
	bool haveBeforeTransparency;
	// the specular ray's world-space hit distance (R32F; 65504 for the sky and misses), with the camera's matrices (NGX:
	// row-major, left-multiplied; vk_dlss.cpp fills them from the motion pass's camera)
	vkDlssImage_t specularHitDistance;
	bool haveSpecularHitDistance;
	float worldToView[16], viewToClip[16];
};
bool vk_dlss_ngx_rr_available();
// rayReconstruction: create Ray Reconstruction (false when unavailable: the caller falls back to Super Resolution)
bool vk_dlss_ngx_create(VkCommandBuffer cmd, uint32_t inW, uint32_t inH,
                        uint32_t outW, uint32_t outH, bool depthInverted, bool rayReconstruction = false, bool hdr = false);
// the feature takes linear light (NGX's HDR flag; Ray Reconstruction made with hdr)
bool vk_dlss_ngx_is_hdr();
bool vk_dlss_ngx_is_rr();
// guides: Ray Reconstruction's (required with it, ignored by Super Resolution)
bool vk_dlss_ngx_evaluate(VkCommandBuffer cmd, const vkDlssImage_t &color,
                          const vkDlssImage_t &depth, const vkDlssImage_t &motion,
                          const vkDlssImage_t &output, float jitterX, float jitterY, bool reset,
                          const vkDlssGuides_t *guides = nullptr);
// Call after recorded NGX work has finished.
void vk_dlss_ngx_release();
void vk_dlss_ngx_shutdown();
