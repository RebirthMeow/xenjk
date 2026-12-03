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
bool vk_dlss_ngx_create(VkCommandBuffer cmd, uint32_t inW, uint32_t inH,
                        uint32_t outW, uint32_t outH, bool depthInverted);
bool vk_dlss_ngx_evaluate(VkCommandBuffer cmd, const vkDlssImage_t &color,
                          const vkDlssImage_t &depth, const vkDlssImage_t &motion,
                          const vkDlssImage_t &output, float jitterX, float jitterY, bool reset);
// Call after recorded NGX work has finished.
void vk_dlss_ngx_release();
void vk_dlss_ngx_shutdown();
