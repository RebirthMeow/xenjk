// NVIDIA NGX is an optional dependency. The stock renderer builds without the
// SDK and reports an unsupported mode through the same public entry points.
#include "tr_local.h"
#include "vk_dlss_ngx.h"

#ifdef XENJK_HAS_DLSS
#include <windows.h>
#include <nvsdk_ngx_helpers_vk.h>

namespace {
// XenJK's stable, locally generated NGX project GUID (custom engine).
constexpr char projectId[] = "58b14747-3487-407f-9ff6-180a4954be43";
constexpr char engineVersion[] = "1.0";
NVSDK_NGX_Parameter *params;
NVSDK_NGX_Handle *feature;
bool initialized;
bool instanceExtensionsReady;
bool deviceExtensionsReady;
wchar_t dataPath[MAX_OSPATH];

bool succeeded(const char *operation, NVSDK_NGX_Result result) {
	if (NVSDK_NGX_SUCCEED(result))
		return true;
	ri.Printf(PRINT_WARNING, "DLSS: %s failed (NGX 0x%08x)\n", operation, (unsigned)result);
	return false;
}

bool applicationPath() {
	char path[MAX_OSPATH];
	wchar_t wide[MAX_OSPATH];
	ri.Cvar_VariableStringBuffer("fs_homepath", path, sizeof(path));
	if (!path[0] || !MultiByteToWideChar(CP_UTF8, 0, path, -1, wide, MAX_OSPATH))
		return false;
	const DWORD length = GetFullPathNameW(wide, MAX_OSPATH, dataPath, nullptr);
	return length && length < MAX_OSPATH;
}

NVSDK_NGX_Resource_VK resource(const vkDlssImage_t &im, bool writable) {
	VkImageSubresourceRange range = { im.aspect, 0, 1, 0, 1 };
	return NVSDK_NGX_Create_ImageView_Resource_VK(im.view, im.image, range, im.format, im.width, im.height, writable);
}
} // namespace

void vk_dlss_ngx_extensions(VkPhysicalDevice pd, const VkExtensionProperties *available,
                            uint32_t count, std::vector<const char *> &enabled) {
	bool &ready = pd ? deviceExtensionsReady : instanceExtensionsReady;
	ready = false;
	if (ri.Cvar_VariableIntegerValue("r_renderScale") != 6 || (pd && !instanceExtensionsReady))
		return;
	if (!pd && !applicationPath()) {
		ri.Printf(PRINT_WARNING, "DLSS: cannot resolve the game home directory for NGX\n");
		return;
	}
	NVSDK_NGX_FeatureDiscoveryInfo info = {};
	info.SDKVersion = NVSDK_NGX_Version_API;
	info.FeatureID = NVSDK_NGX_Feature_SuperSampling;
	info.Identifier.IdentifierType = NVSDK_NGX_Application_Identifier_Type_Project_Id;
	info.Identifier.v.ProjectDesc = {projectId, NVSDK_NGX_ENGINE_TYPE_CUSTOM, engineVersion};
	info.ApplicationDataPath = dataPath;

	uint32_t requiredCount = 0;
	VkExtensionProperties *required = nullptr;
	NVSDK_NGX_Result rc = pd
		? NVSDK_NGX_VULKAN_GetFeatureDeviceExtensionRequirements(vk.instance, pd, &info, &requiredCount, &required)
		: NVSDK_NGX_VULKAN_GetFeatureInstanceExtensionRequirements(&info, &requiredCount, &required);
	if (!succeeded(pd ? "query device extensions" : "query instance extensions", rc))
		return;
	const size_t originalSize = enabled.size();
	for (uint32_t i = 0; i < requiredCount; ++i) {
		const char *name = required[i].extensionName;
		uint32_t j = 0;
		while (j < count && strcmp(name, available[j].extensionName) != 0)
			++j;
		if (j == count) {
			ri.Printf(PRINT_WARNING, "DLSS: missing Vulkan extension %s\n", name);
			enabled.resize(originalSize);
			return;
		}
		bool present = false;
		for (const char *ext : enabled)
			if (!strcmp(name, ext))
				present = true;
		if (!present)
			enabled.push_back(available[j].extensionName);
	}
	ready = true;
}

bool vk_dlss_ngx_init() {
	if (initialized)
		return true;
	if (!instanceExtensionsReady || !deviceExtensionsReady)
		return false;
	auto rc = NVSDK_NGX_VULKAN_Init_with_ProjectID(projectId, NVSDK_NGX_ENGINE_TYPE_CUSTOM, engineVersion, dataPath,
		vk.instance, vk.physical_device, vk.device, qvkGetInstanceProcAddr, qvkGetDeviceProcAddr);
	if (!succeeded("initialize", rc))
		return false;
	initialized = true;
	int available = 0;
	if (!succeeded("get capability parameters", NVSDK_NGX_VULKAN_GetCapabilityParameters(&params)) ||
	    !succeeded("query SR capability", NVSDK_NGX_Parameter_GetI(params, NVSDK_NGX_Parameter_SuperSampling_Available, &available)) ||
	    !available) {
		ri.Printf(PRINT_WARNING, "DLSS: Super Resolution unavailable on this device/driver\n");
		vk_dlss_ngx_shutdown();
		return false;
	}
	return true;
}

bool vk_dlss_ngx_create(VkCommandBuffer cmd, uint32_t inW, uint32_t inH,
                        uint32_t outW, uint32_t outH, bool depthInverted) {
	if (!initialized || feature || !inW || !inH || inW > outW || inH > outH)
		return false;
	NVSDK_NGX_DLSS_Create_Params desc = {};
	desc.Feature.InWidth = inW;
	desc.Feature.InHeight = inH;
	desc.Feature.InTargetWidth = outW;
	desc.Feature.InTargetHeight = outH;
	const float ratio = (float)inW / outW;
	desc.Feature.InPerfQualityValue = ratio >= 0.62f ? NVSDK_NGX_PerfQuality_Value_MaxQuality :
		ratio >= 0.54f ? NVSDK_NGX_PerfQuality_Value_Balanced :
		ratio >= 0.42f ? NVSDK_NGX_PerfQuality_Value_MaxPerf : NVSDK_NGX_PerfQuality_Value_UltraPerformance;
	desc.InFeatureCreateFlags = NVSDK_NGX_DLSS_Feature_Flags_MVLowRes |
		(depthInverted ? NVSDK_NGX_DLSS_Feature_Flags_DepthInverted : 0);
	if (!succeeded("create Super Resolution", NGX_VULKAN_CREATE_DLSS_EXT1(vk.device, cmd, 1, 1, &feature, params, &desc)))
		return false;
	ri.Printf(PRINT_ALL, "DLSS: NVIDIA NGX Super Resolution created, %ux%u -> %ux%u\n", inW, inH, outW, outH);
	return true;
}

bool vk_dlss_ngx_evaluate(VkCommandBuffer cmd, const vkDlssImage_t &color, const vkDlssImage_t &depth,
                          const vkDlssImage_t &motion, const vkDlssImage_t &output,
                          float jitterX, float jitterY, bool reset) {
	if (!feature)
		return false;
	auto src = resource(color, false);
	auto z = resource(depth, false);
	auto mv = resource(motion, false);
	auto dst = resource(output, true);
	NVSDK_NGX_VK_DLSS_Eval_Params eval = {};
	eval.Feature.pInColor = &src;
	eval.Feature.pInOutput = &dst;
	eval.pInDepth = &z;
	eval.pInMotionVectors = &mv;
	eval.InRenderSubrectDimensions = { color.width, color.height };
	eval.InJitterOffsetX = jitterX;
	eval.InJitterOffsetY = jitterY;
	eval.InMVScaleX = eval.InMVScaleY = 1.0f;
	eval.InReset = reset;
	return succeeded("evaluate", NGX_VULKAN_EVALUATE_DLSS_EXT(cmd, feature, params, &eval));
}

void vk_dlss_ngx_release() {
	if (feature)
		succeeded("release feature", NVSDK_NGX_VULKAN_ReleaseFeature(feature));
	feature = nullptr;
}

void vk_dlss_ngx_shutdown() {
	vk_dlss_ngx_release();
	if (params)
		succeeded("destroy parameters", NVSDK_NGX_VULKAN_DestroyParameters(params));
	params = nullptr;
	if (initialized)
		succeeded("shutdown", NVSDK_NGX_VULKAN_Shutdown1(vk.device));
	initialized = false;
}
#else
void vk_dlss_ngx_extensions(VkPhysicalDevice, const VkExtensionProperties *, uint32_t, std::vector<const char *> &) {}
bool vk_dlss_ngx_init() {
	ri.Printf(PRINT_WARNING, "DLSS: this renderer was built without the NVIDIA NGX SDK\n");
	return false;
}
bool vk_dlss_ngx_create(VkCommandBuffer, uint32_t, uint32_t, uint32_t, uint32_t, bool) { return false; }
bool vk_dlss_ngx_evaluate(VkCommandBuffer, const vkDlssImage_t &, const vkDlssImage_t &,
                          const vkDlssImage_t &, const vkDlssImage_t &, float, float, bool) { return false; }
void vk_dlss_ngx_release() {}
void vk_dlss_ngx_shutdown() {}
#endif
