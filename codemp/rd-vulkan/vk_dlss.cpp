#include "tr_local.h"
#include "vk_dlss.h"
#include "vk_dlss_ngx.h"
#include "vk_dlss_motion.h"
#include "vk_rt.h"

static bool featureReady;
static bool reportedEvaluation;

bool vk_dlss_active() {
	return featureReady;
}

bool vk_dlss_rr_running() {
	return featureReady && vk_dlss_ngx_is_rr();
}

bool vk_dlss_start() {
	// A graded map can switch the scene to FP16 during a swapchain restart.
	// Check both output storage and LDR input conversion before enabling DLSS.
	vk.dlss_format = VK_FORMAT_R16G16B16A16_SFLOAT;
	VkFormatProperties fp16, unorm;
	qvkGetPhysicalDeviceFormatProperties( vk.physical_device, vk.dlss_format, &fp16 );
	qvkGetPhysicalDeviceFormatProperties( vk.physical_device, VK_FORMAT_R8G8B8A8_UNORM, &unorm );
	const VkFormatFeatureFlags fp16Needed = VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT |
		VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT | VK_FORMAT_FEATURE_BLIT_SRC_BIT;
	const VkFormatFeatureFlags unormNeeded = VK_FORMAT_FEATURE_BLIT_DST_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT |
		VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
	if ( (fp16.optimalTilingFeatures & fp16Needed) != fp16Needed || (unorm.optimalTilingFeatures & unormNeeded) != unormNeeded ) {
		ri.Printf( PRINT_WARNING, "DLSS: required FP16 output or RGBA8 input conversion unsupported.\n" );
		return false;
	}
	// An FP16 scene is bounded to [0, 1] for NGX's LDR input by a blit into a UNORM image. With the default
	// overbright scale of 2 the displayed range is [0, 0.5], so RGBA8 leaves it 128 levels; 10-bit keeps 512.
	VkFormatProperties a2b10;
	qvkGetPhysicalDeviceFormatProperties( vk.physical_device, VK_FORMAT_A2B10G10R10_UNORM_PACK32, &a2b10 );
	vk.dlss_ldr_format = (a2b10.optimalTilingFeatures & unormNeeded) == unormNeeded ? VK_FORMAT_A2B10G10R10_UNORM_PACK32 : VK_FORMAT_R8G8B8A8_UNORM;
	if ( !vk_dlss_ngx_init() )
		return false;

	VkCommandBuffer cmd = vk_begin_command_buffer();
#ifdef USE_REVERSED_DEPTH
	const bool reversed = true;
#else
	const bool reversed = false;
#endif
	// r_rt with r_rtDlssRR: Ray Reconstruction, the RT passes' denoiser; without nvngx_dlssd.dll (or on a driver without
	// it) Super Resolution as before, and the RT passes keep their own filters
	featureReady = false;
	if ( vk_rt_dlss_rr_wanted() ) {
		featureReady = vk_dlss_ngx_create( cmd, glConfig.vidWidth, glConfig.vidHeight, vk.dlssWidth, vk.dlssHeight, reversed, true,
			vk_rt_rr_hdr_wanted() ? true : false );
		if ( !featureReady )
			ri.Printf( PRINT_WARNING, "DLSS Ray Reconstruction unavailable (nvngx_dlssd.dll missing or unsupported); Super Resolution instead\n" );
	}
	if ( !featureReady )
		featureReady = vk_dlss_ngx_create( cmd, glConfig.vidWidth, glConfig.vidHeight, vk.dlssWidth, vk.dlssHeight, reversed );
	vk_end_command_buffer( cmd, __func__ );
	if ( featureReady )
		ri.Printf( PRINT_ALL, "DLSS %s: %dx%d -> %dx%d, single-sample scene, pre-HUD\n", vk_dlss_ngx_is_rr() ? "Ray Reconstruction" : "Super Resolution",
			glConfig.vidWidth, glConfig.vidHeight, vk.dlssWidth, vk.dlssHeight );
	return featureReady;
}

qboolean vk_dlss_evaluate() {
	vkDlssInputs_t inputs = {};
	VkCommandBuffer cmd = vk.cmd->command_buffer;
	if ( !featureReady || !vk_dlss_motion_record( cmd, &inputs ) )
		return qfalse;
	const vkDlssImage_t color = { vk.dlss_ldr_image ? vk.dlss_ldr_image : vk.dlss_world_image,
		vk.dlss_ldr_image ? vk.dlss_ldr_view : vk.dlss_world_view,
		vk.dlss_ldr_image ? vk.dlss_ldr_format : vk.color_format, VK_IMAGE_ASPECT_COLOR_BIT,
		(uint32_t)glConfig.vidWidth, (uint32_t)glConfig.vidHeight };
	const vkDlssImage_t output = { vk.dlss_image, vk.dlss_image_view, vk.dlss_format, VK_IMAGE_ASPECT_COLOR_BIT,
		(uint32_t)vk.dlssWidth, (uint32_t)vk.dlssHeight };
	vkDlssGuides_t guides = {};
	const bool rr = vk_dlss_ngx_is_rr();
	if ( rr && !vk_rt_rr_guides( &guides ) ) {
		vk_dlss_motion_discard();	// (no guides yet this frame: bilinear for it)
		return qfalse;
	}
	if ( rr ) {
		Com_Memcpy( guides.worldToView, inputs.worldToView, sizeof( guides.worldToView ) );
		Com_Memcpy( guides.viewToClip, inputs.viewToClip, sizeof( guides.viewToClip ) );
	}
	const qboolean timed = vk_gputime_section_begin( rr ? "DLSS RR" : "DLSS SR" );
	const bool ok = vk_dlss_ngx_evaluate( cmd, color, inputs.depth, inputs.motion, output, inputs.jitterX,
		inputs.jitterY, inputs.reset, rr ? &guides : nullptr );
	if ( ok && rr && guides.hdr && vk_dlss_ngx_is_hdr() )	// (linear light out: the scene's tone curve, as without RR)
		vk_rt_rr_tone( cmd, vk.dlss_image, vk.dlss_image_view, (uint32_t)vk.dlssWidth, (uint32_t)vk.dlssHeight );
	vk_gputime_section_end( timed );
	if ( !ok ) {
		featureReady = false;
		vk_dlss_motion_discard();
		ri.Printf( PRINT_WARNING, "DLSS evaluation failed; reverting to bilinear presentation until vid_restart.\n" );
		return qfalse;
	}
	if ( !reportedEvaluation ) {
		ri.Printf( PRINT_ALL, "DLSS Super Resolution: NGX evaluated the main world view.\n" );
		reportedEvaluation = true;
	}
	return qtrue;
}

void vk_dlss_reset_inputs() {
	vk_dlss_motion_shutdown();
}

void vk_dlss_shutdown() {
	if ( vk.dlssWidth ) vk_wait_idle();
	vk_dlss_reset_inputs();
	vk_dlss_ngx_release();
	vk_dlss_ngx_shutdown();
	featureReady = false;
	reportedEvaluation = false;
}
