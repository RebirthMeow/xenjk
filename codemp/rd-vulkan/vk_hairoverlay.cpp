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

HAIR AFTER THE UPSCALE (r_hairAfterUpscale)

With DLSS (Super Resolution or Ray Reconstruction) the frame is single-sample: MSAA is off whenever DLSS runs, and the
upscaler is left to rebuild the characters' alpha-tested hair from one sample a pixel at the input's size, which it
smears or breaks into specks. This draws that hair again after DLSS, at the output's size, into a target of its own
with 4x MSAA (alpha to coverage working again: the one-pixel coverage ramp of r_ext_alpha_to_coverage), and puts the
resolve over DLSS's output. The pattern is the water's character mirror's (tr_watermirror.cpp): its own sample count,
characters only, the world's depth first, a premultiplied target with the coverage in alpha, a resolve.

	1. vk_hair_overlay_begin: the pass begins on the 4x target (colour cleared to 0), and its depth is written from the
	   frame's depth extract (hair_overlay_depth.frag: the farthest of the 2 x 2 input texels, pushed back by a little,
	   so the hair meets neither the lower-resolution copy of itself nor the input's jitter), so what is in front of the
	   hair at the input's size (her head, the world) still hides it.
	2. RB_HairAfterUpscale (tr_backend.cpp) draws the main view's hair surfaces (the fringe pass's choice) with the
	   unjittered projection at the output's size; alpha-to-one writes a covered sample's alpha as 1.
	3. The pass resolves; vk_hair_overlay_composite puts it over DLSS's output (hair_overlay_composite.comp).

Only the characters' screen rectangle is drawn (RB_HairAfterUpscale: each hair-carrying entity's box), in tiles of half
the output's size each way, so the target, the depth prime and the composite scale with the characters, not the screen.

The pre-upscale frame keeps its hair, so the upscaler still sees a body there (and Ray Reconstruction its guides).
Not handled: translucent surfaces in front of the hair (mist, a blade's glow) end up under the strands; the scene's
colour grade (the pass is skipped when a grade runs: vk_scene_grade_on); the frame's bloom over the hair.

=============================================================================
*/

#include "tr_local.h"

extern "C" {
extern const unsigned char hair_overlay_depth_vert_spv[];
extern const unsigned int hair_overlay_depth_vert_spv_size;
extern const unsigned char hair_overlay_depth_frag_spv[];
extern const unsigned int hair_overlay_depth_frag_spv_size;
extern const unsigned char hair_overlay_composite_comp_spv[];
extern const unsigned int hair_overlay_composite_comp_spv_size;
}

#define HAIR_OVERLAY_FORMAT		VK_FORMAT_R16G16B16A16_SFLOAT

static VkShaderModule HO_Module( const unsigned char *code, unsigned int size )
{
	VkShaderModuleCreateInfo info;
	VkShaderModule m = VK_NULL_HANDLE;

	Com_Memset( &info, 0, sizeof( info ) );
	info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
	info.codeSize = size;
	info.pCode = (const uint32_t *)code;
	if ( qvkCreateShaderModule( vk.device, &info, NULL, &m ) != VK_SUCCESS )
		return VK_NULL_HANDLE;
	return m;
}

static qboolean HO_Image( VkFormat format, VkImageUsageFlags usage, VkImageAspectFlags aspect, int samples,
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
	desc.extent.width = vk.hairOverlay.width;
	desc.extent.height = vk.hairOverlay.height;
	desc.extent.depth = 1;
	desc.mipLevels = 1;
	desc.arrayLayers = 1;
	desc.samples = (VkSampleCountFlagBits)samples;
	desc.tiling = VK_IMAGE_TILING_OPTIMAL;
	desc.usage = usage;
	desc.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
	desc.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	if ( qvkCreateImage( vk.device, &desc, NULL, image ) != VK_SUCCESS )
		return qfalse;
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
	vdesc.subresourceRange.levelCount = 1;
	vdesc.subresourceRange.layerCount = 1;
	return qvkCreateImageView( vk.device, &vdesc, NULL, view ) == VK_SUCCESS ? qtrue : qfalse;
}

// the images and framebuffer at the output's size (made again when it changes)
static void HO_DestroyImages( void )
{
	if ( vk.hairOverlay.framebuffer )
		qvkDestroyFramebuffer( vk.device, vk.hairOverlay.framebuffer, NULL );
	VkImageView *views[3] = { &vk.hairOverlay.msView, &vk.hairOverlay.depthView, &vk.hairOverlay.view };
	VkImage *images[3] = { &vk.hairOverlay.msImage, &vk.hairOverlay.depthImage, &vk.hairOverlay.image };
	VkDeviceMemory *mems[3] = { &vk.hairOverlay.msMemory, &vk.hairOverlay.depthMemory, &vk.hairOverlay.memory };
	for ( int i = 0; i < 3; i++ ) {
		if ( *views[i] )
			qvkDestroyImageView( vk.device, *views[i], NULL );
		if ( *images[i] )
			qvkDestroyImage( vk.device, *images[i], NULL );
		if ( *mems[i] )
			VK_FREE_MEMORY( vk.device, *mems[i] );
		*views[i] = VK_NULL_HANDLE;
		*images[i] = VK_NULL_HANDLE;
		*mems[i] = VK_NULL_HANDLE;
	}
	vk.hairOverlay.framebuffer = VK_NULL_HANDLE;
	vk.hairOverlay.width = vk.hairOverlay.height = 0;
	vk.hairOverlay.outWidth = vk.hairOverlay.outHeight = 0;
}

// the render pass, its depth pipeline, the composite and their sets: once (the formats and sample count are fixed, so the
// pipelines drawn in it stay compatible when the images are made again)
static qboolean HO_CreateFixed( void )
{
	VkAttachmentDescription att[3];
	VkAttachmentReference colorRef, depthRef, resolveRef;
	VkSubpassDescription subpass;
	VkSubpassDependency deps[2];
	VkRenderPassCreateInfo rp;

	int samples = 1;
	while ( samples * 2 <= 4 && ( vkMaxSamples & ( samples * 2 ) ) )
		samples *= 2;
	if ( samples < 2 )
		return qfalse;
	vk.hairOverlay.samples = samples;

	Com_Memset( att, 0, sizeof( att ) );
	att[0].format = HAIR_OVERLAY_FORMAT;
	att[0].samples = (VkSampleCountFlagBits)samples;
	att[0].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
	att[0].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
	att[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
	att[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
	att[0].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	att[0].finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
	att[1] = att[0];
	att[1].format = vk.depth_format;
	att[1].loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;	// (written whole by the depth pipeline first)
	att[1].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
	att[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
	att[2] = att[0];
	att[2].samples = VK_SAMPLE_COUNT_1_BIT;
	att[2].loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
	att[2].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
	att[2].finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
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
	subpass.pResolveAttachments = &resolveRef;
	subpass.pDepthStencilAttachment = &depthRef;
	// the last tile's composite read the resolve, and its pass wrote the same attachments; the composite reads this
	// one's after the pass
	Com_Memset( deps, 0, sizeof( deps ) );
	deps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
	deps[0].dstSubpass = 0;
	deps[0].srcStageMask = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT
		| VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
	deps[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
	deps[0].srcAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT
		| VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
	deps[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT
		| VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
	deps[1].srcSubpass = 0;
	deps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
	deps[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
	deps[1].dstStageMask = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
	deps[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
	deps[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
	Com_Memset( &rp, 0, sizeof( rp ) );
	rp.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
	rp.attachmentCount = 3;
	rp.pAttachments = att;
	rp.subpassCount = 1;
	rp.pSubpasses = &subpass;
	rp.dependencyCount = 2;
	rp.pDependencies = deps;
	if ( qvkCreateRenderPass( vk.device, &rp, NULL, &vk.hairOverlay.render_pass ) != VK_SUCCESS )
		return qfalse;
	vk_gputime_register_pass( vk.hairOverlay.render_pass, "hair after upscale" );
	VK_SET_OBJECT_NAME( vk.hairOverlay.render_pass, "render pass - hair after upscale", VK_DEBUG_REPORT_OBJECT_TYPE_RENDER_PASS_EXT );

	VkSamplerCreateInfo sampler;
	Com_Memset( &sampler, 0, sizeof( sampler ) );
	sampler.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
	sampler.magFilter = sampler.minFilter = VK_FILTER_NEAREST;
	sampler.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
	sampler.addressModeU = sampler.addressModeV = sampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
	if ( qvkCreateSampler( vk.device, &sampler, NULL, &vk.hairOverlay.sampler ) != VK_SUCCESS )
		return qfalse;

	// sets: the depth pipeline's (0 the depth extract), the composite's (0 DLSS's output, 1 the resolve); one per frame slot
	VkDescriptorSetLayoutBinding b[2];
	VkDescriptorSetLayoutCreateInfo sl;
	Com_Memset( b, 0, sizeof( b ) );
	b[0].binding = 0;
	b[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
	b[0].descriptorCount = 1;
	b[0].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
	Com_Memset( &sl, 0, sizeof( sl ) );
	sl.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
	sl.bindingCount = 1;
	sl.pBindings = b;
	if ( qvkCreateDescriptorSetLayout( vk.device, &sl, NULL, &vk.hairOverlay.depthSetLayout ) != VK_SUCCESS )
		return qfalse;
	b[0].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
	b[0].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
	b[1].binding = 1;
	b[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
	b[1].descriptorCount = 1;
	b[1].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
	sl.bindingCount = 2;
	if ( qvkCreateDescriptorSetLayout( vk.device, &sl, NULL, &vk.hairOverlay.compSetLayout ) != VK_SUCCESS )
		return qfalse;
	VkDescriptorPoolSize ps[2] = { { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2 * NUM_COMMAND_BUFFERS }, { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, NUM_COMMAND_BUFFERS } };
	VkDescriptorPoolCreateInfo pi;
	Com_Memset( &pi, 0, sizeof( pi ) );
	pi.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
	pi.maxSets = 2 * NUM_COMMAND_BUFFERS;
	pi.poolSizeCount = 2;
	pi.pPoolSizes = ps;
	if ( qvkCreateDescriptorPool( vk.device, &pi, NULL, &vk.hairOverlay.pool ) != VK_SUCCESS )
		return qfalse;
	for ( int f = 0; f < NUM_COMMAND_BUFFERS; f++ ) {
		VkDescriptorSetAllocateInfo a;
		Com_Memset( &a, 0, sizeof( a ) );
		a.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
		a.descriptorPool = vk.hairOverlay.pool;
		a.descriptorSetCount = 1;
		a.pSetLayouts = &vk.hairOverlay.depthSetLayout;
		if ( qvkAllocateDescriptorSets( vk.device, &a, &vk.hairOverlay.depthSet[f] ) != VK_SUCCESS )
			return qfalse;
		a.pSetLayouts = &vk.hairOverlay.compSetLayout;
		if ( qvkAllocateDescriptorSets( vk.device, &a, &vk.hairOverlay.compSet[f] ) != VK_SUCCESS )
			return qfalse;
	}

	// the depth pipeline: one triangle, gl_FragDepth always written, no colour
	VkPushConstantRange pr = { VK_SHADER_STAGE_FRAGMENT_BIT, 0, 32 };
	VkPipelineLayoutCreateInfo pl;
	Com_Memset( &pl, 0, sizeof( pl ) );
	pl.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
	pl.setLayoutCount = 1;
	pl.pSetLayouts = &vk.hairOverlay.depthSetLayout;
	pl.pushConstantRangeCount = 1;
	pl.pPushConstantRanges = &pr;
	if ( qvkCreatePipelineLayout( vk.device, &pl, NULL, &vk.hairOverlay.depthLayout ) != VK_SUCCESS )
		return qfalse;
	pr.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
	pr.size = 32;
	pl.pSetLayouts = &vk.hairOverlay.compSetLayout;
	if ( qvkCreatePipelineLayout( vk.device, &pl, NULL, &vk.hairOverlay.compLayout ) != VK_SUCCESS )
		return qfalse;

	const VkShaderModule vs = HO_Module( hair_overlay_depth_vert_spv, hair_overlay_depth_vert_spv_size );
	const VkShaderModule fs = HO_Module( hair_overlay_depth_frag_spv, hair_overlay_depth_frag_spv_size );
	const VkShaderModule cs = HO_Module( hair_overlay_composite_comp_spv, hair_overlay_composite_comp_spv_size );
	qboolean ok = ( vs && fs && cs ) ? qtrue : qfalse;
	if ( ok ) {
		VkPipelineShaderStageCreateInfo st[2];
		Com_Memset( st, 0, sizeof( st ) );
		st[0].sType = st[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
		st[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
		st[0].module = vs;
		st[0].pName = "main";
		st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
		st[1].module = fs;
		st[1].pName = "main";
		VkPipelineVertexInputStateCreateInfo vi;
		Com_Memset( &vi, 0, sizeof( vi ) );
		vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
		VkPipelineInputAssemblyStateCreateInfo ia;
		Com_Memset( &ia, 0, sizeof( ia ) );
		ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
		ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
		VkPipelineViewportStateCreateInfo vp;
		Com_Memset( &vp, 0, sizeof( vp ) );
		vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
		vp.viewportCount = vp.scissorCount = 1;
		VkPipelineRasterizationStateCreateInfo rs;
		Com_Memset( &rs, 0, sizeof( rs ) );
		rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
		rs.polygonMode = VK_POLYGON_MODE_FILL;
		rs.cullMode = VK_CULL_MODE_NONE;
		rs.frontFace = VK_FRONT_FACE_CLOCKWISE;
		rs.lineWidth = 1.0f;
		VkPipelineMultisampleStateCreateInfo ms;
		Com_Memset( &ms, 0, sizeof( ms ) );
		ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
		ms.rasterizationSamples = (VkSampleCountFlagBits)samples;
		VkPipelineDepthStencilStateCreateInfo ds;
		Com_Memset( &ds, 0, sizeof( ds ) );
		ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
		ds.depthTestEnable = VK_TRUE;
		ds.depthWriteEnable = VK_TRUE;
		ds.depthCompareOp = VK_COMPARE_OP_ALWAYS;
		VkPipelineColorBlendAttachmentState cba;
		Com_Memset( &cba, 0, sizeof( cba ) );
		cba.colorWriteMask = 0;
		VkPipelineColorBlendStateCreateInfo cb;
		Com_Memset( &cb, 0, sizeof( cb ) );
		cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
		cb.attachmentCount = 1;
		cb.pAttachments = &cba;
		const VkDynamicState dyn[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
		VkPipelineDynamicStateCreateInfo dy;
		Com_Memset( &dy, 0, sizeof( dy ) );
		dy.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
		dy.dynamicStateCount = 2;
		dy.pDynamicStates = dyn;
		VkGraphicsPipelineCreateInfo gp;
		Com_Memset( &gp, 0, sizeof( gp ) );
		gp.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
		gp.stageCount = 2;
		gp.pStages = st;
		gp.pVertexInputState = &vi;
		gp.pInputAssemblyState = &ia;
		gp.pViewportState = &vp;
		gp.pRasterizationState = &rs;
		gp.pMultisampleState = &ms;
		gp.pDepthStencilState = &ds;
		gp.pColorBlendState = &cb;
		gp.pDynamicState = &dy;
		gp.layout = vk.hairOverlay.depthLayout;
		gp.renderPass = vk.hairOverlay.render_pass;
		ok = qvkCreateGraphicsPipelines( vk.device, VK_NULL_HANDLE, 1, &gp, NULL, &vk.hairOverlay.depthPipe ) == VK_SUCCESS ? qtrue : qfalse;

		VkComputePipelineCreateInfo cp;
		Com_Memset( &cp, 0, sizeof( cp ) );
		cp.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
		cp.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
		cp.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
		cp.stage.module = cs;
		cp.stage.pName = "main";
		cp.layout = vk.hairOverlay.compLayout;
		if ( ok )
			ok = qvkCreateComputePipelines( vk.device, VK_NULL_HANDLE, 1, &cp, NULL, &vk.hairOverlay.compPipe ) == VK_SUCCESS ? qtrue : qfalse;
	}
	if ( vs )
		qvkDestroyShaderModule( vk.device, vs, NULL );
	if ( fs )
		qvkDestroyShaderModule( vk.device, fs, NULL );
	if ( cs )
		qvkDestroyShaderModule( vk.device, cs, NULL );
	return ok;
}

qboolean vk_hair_overlay_ensure( int width, int height )
{
	if ( vk.hairOverlay.failed || width <= 0 || height <= 0 )
		return qfalse;
	if ( !vk.hairOverlay.render_pass && !HO_CreateFixed() ) {
		ri.Printf( PRINT_WARNING, "r_hairAfterUpscale: its pass could not be made; off until vid_restart\n" );
		vk_destroy_hair_overlay();
		vk.hairOverlay.failed = qtrue;
		return qfalse;
	}
	if ( vk.hairOverlay.framebuffer && vk.hairOverlay.outWidth == width && vk.hairOverlay.outHeight == height )
		return qtrue;
	vk_wait_idle();
	HO_DestroyImages();
	// the target is a tile of half the output's size each way: the characters' rectangle is drawn in up to 2 x 2 of
	// them (RB_HairAfterUpscale), so a full-screen close-up costs a few more draws, not four times the memory
	vk.hairOverlay.outWidth = width;
	vk.hairOverlay.outHeight = height;
	width = ( width + 1 ) / 2;
	height = ( height + 1 ) / 2;
	vk.hairOverlay.width = width;
	vk.hairOverlay.height = height;
	const int s = vk.hairOverlay.samples;
	if ( !HO_Image( HAIR_OVERLAY_FORMAT, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT, VK_IMAGE_ASPECT_COLOR_BIT, s,
			&vk.hairOverlay.msImage, &vk.hairOverlay.msMemory, &vk.hairOverlay.msView, "hair after upscale samples" )
		|| !HO_Image( vk.depth_format, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, VK_IMAGE_ASPECT_DEPTH_BIT, s,
			&vk.hairOverlay.depthImage, &vk.hairOverlay.depthMemory, &vk.hairOverlay.depthView, "hair after upscale depth" )
		|| !HO_Image( HAIR_OVERLAY_FORMAT, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT, 1,
			&vk.hairOverlay.image, &vk.hairOverlay.memory, &vk.hairOverlay.view, "hair after upscale" ) ) {
		HO_DestroyImages();
		vk_destroy_hair_overlay();
		vk.hairOverlay.failed = qtrue;
		return qfalse;
	}
	VkImageView views[3] = { vk.hairOverlay.msView, vk.hairOverlay.depthView, vk.hairOverlay.view };
	VkFramebufferCreateInfo fb;
	Com_Memset( &fb, 0, sizeof( fb ) );
	fb.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
	fb.renderPass = vk.hairOverlay.render_pass;
	fb.attachmentCount = 3;
	fb.pAttachments = views;
	fb.width = width;
	fb.height = height;
	fb.layers = 1;
	VK_CHECK( qvkCreateFramebuffer( vk.device, &fb, NULL, &vk.hairOverlay.framebuffer ) );
	ri.Printf( PRINT_ALL, "r_hairAfterUpscale: %i x %i tiles for %i x %i, %i samples\n", width, height,
		vk.hairOverlay.outWidth, vk.hairOverlay.outHeight, s );
	return qtrue;
}

// this frame slot's sets (the depth extract; DLSS's output and the resolve), written once before the tiles: a set may
// not be written again once a command buffer has bound it
void vk_hair_overlay_sets( void )
{
	const int f = vk.cmd_index;
	VkDescriptorImageInfo ii[3] = { { vk.hairOverlay.sampler, vk.depth.extract.image_view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL },
		{ VK_NULL_HANDLE, vk.dlss_image_view, VK_IMAGE_LAYOUT_GENERAL },
		{ vk.hairOverlay.sampler, vk.hairOverlay.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL } };
	VkWriteDescriptorSet wr[3];
	Com_Memset( wr, 0, sizeof( wr ) );
	for ( int i = 0; i < 3; i++ ) {
		wr[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		wr[i].dstSet = i ? vk.hairOverlay.compSet[f] : vk.hairOverlay.depthSet[f];
		wr[i].dstBinding = i ? i - 1 : 0;
		wr[i].descriptorCount = 1;
		wr[i].descriptorType = i == 1 ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
		wr[i].pImageInfo = &ii[i];
	}
	qvkUpdateDescriptorSets( vk.device, 3, wr, 0, NULL );
}

// the pass begun on one tile of the output: x, y, w, h in output pixels (w, h at most the target's); the views keep the
// output's size and get_viewport_rect shifts them by the tile's origin (vk.renderPassIndex RENDER_PASS_HAIR_OVERLAY: the
// pipelines' samples); its depth written from the frame's (projection: the one the hair is drawn with, column-major)
void vk_hair_overlay_begin( const float *projection, int x, int y, int w, int h )
{
	VkCommandBuffer cb = vk.cmd->command_buffer;
	const int f = vk.cmd_index;

	VkClearValue clear[3];
	Com_Memset( clear, 0, sizeof( clear ) );
	clear[1].depthStencil.depth = 1.0f;
	VkRenderPassBeginInfo info;
	Com_Memset( &info, 0, sizeof( info ) );
	info.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
	info.renderPass = vk.hairOverlay.render_pass;
	info.framebuffer = vk.hairOverlay.framebuffer;
	w = MIN( w, vk.hairOverlay.width );
	h = MIN( h, vk.hairOverlay.height );
	vk.hairOverlay.originX = x;
	vk.hairOverlay.originY = y;
	vk.hairOverlay.tileW = w;
	vk.hairOverlay.tileH = h;
	info.renderArea.extent.width = w;
	info.renderArea.extent.height = h;
	info.clearValueCount = 3;
	info.pClearValues = clear;
	vk.renderPassIndex = RENDER_PASS_HAIR_OVERLAY;
	vk.renderWidth = vk.hairOverlay.outWidth;
	vk.renderHeight = vk.hairOverlay.outHeight;
	vk.renderScaleX = (float)vk.hairOverlay.outWidth / glConfig.vidWidth;
	vk.renderScaleY = (float)vk.hairOverlay.outHeight / glConfig.vidHeight;
	vk_world.dirty_depth_attachment = 0;
	vk_gputime_pass_begin( vk.hairOverlay.render_pass );
	qvkCmdBeginRenderPass( cb, &info, VK_SUBPASS_CONTENTS_INLINE );

	VkViewport v = { 0.0f, 0.0f, (float)w, (float)h, 0.0f, 1.0f };
	VkRect2D sc = { { 0, 0 }, { (uint32_t)w, (uint32_t)h } };
	qvkCmdSetViewport( cb, 0, 1, &v );
	qvkCmdSetScissor( cb, 0, 1, &sc );
	qvkCmdBindPipeline( cb, VK_PIPELINE_BIND_POINT_GRAPHICS, vk.hairOverlay.depthPipe );
	qvkCmdBindDescriptorSets( cb, VK_PIPELINE_BIND_POINT_GRAPHICS, vk.hairOverlay.depthLayout, 0, 1, &vk.hairOverlay.depthSet[f], 0, NULL );
	const float push[8] = { (float)glConfig.vidWidth / vk.hairOverlay.outWidth, (float)glConfig.vidHeight / vk.hairOverlay.outHeight,
		projection[10], projection[14], MAX( r_hairAfterUpscaleBias->value, 0.0f ), 0.005f, (float)x, (float)y };
	qvkCmdPushConstants( cb, vk.hairOverlay.depthLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof( push ), push );
	qvkCmdDraw( cb, 3, 1, 0, 0 );
	vk.cmd->last_pipeline = VK_NULL_HANDLE;
	vk.cmd->depth_range = DEPTH_RANGE_COUNT;	// (the draws set their own viewport and scissor again)
}

// after the pass: the tile's resolve over DLSS's output (vk.dlss_image, in GENERAL: vk_dlss_finish_world's)
void vk_hair_overlay_composite( void )
{
	VkCommandBuffer cb = vk.cmd->command_buffer;
	const int f = vk.cmd_index;

	VkMemoryBarrier mb;
	Com_Memset( &mb, 0, sizeof( mb ) );
	mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
	mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
	mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
	qvkCmdPipelineBarrier( cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0, NULL, 0, NULL );
	const int x = vk.hairOverlay.originX, y = vk.hairOverlay.originY;
	const int w = MIN( vk.hairOverlay.tileW, (int)vk.dlssWidth - x ), h = MIN( vk.hairOverlay.tileH, (int)vk.dlssHeight - y );
	if ( w <= 0 || h <= 0 )
		return;
	const int push[8] = { x, y, w, h, r_hairAfterUpscale->integer == 2 ? 1 : 0, 0, 0, 0 };
	qvkCmdBindPipeline( cb, VK_PIPELINE_BIND_POINT_COMPUTE, vk.hairOverlay.compPipe );
	qvkCmdBindDescriptorSets( cb, VK_PIPELINE_BIND_POINT_COMPUTE, vk.hairOverlay.compLayout, 0, 1, &vk.hairOverlay.compSet[f], 0, NULL );
	qvkCmdPushConstants( cb, vk.hairOverlay.compLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof( push ), push );
	qvkCmdDispatch( cb, ( w + 7 ) / 8, ( h + 7 ) / 8, 1 );
	mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
	mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT;
	qvkCmdPipelineBarrier( cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &mb, 0, NULL, 0, NULL );
}

void vk_destroy_hair_overlay( void )
{
	if ( !vk.device )
		return;
	HO_DestroyImages();
	if ( vk.hairOverlay.depthPipe )
		qvkDestroyPipeline( vk.device, vk.hairOverlay.depthPipe, NULL );
	if ( vk.hairOverlay.compPipe )
		qvkDestroyPipeline( vk.device, vk.hairOverlay.compPipe, NULL );
	if ( vk.hairOverlay.depthLayout )
		qvkDestroyPipelineLayout( vk.device, vk.hairOverlay.depthLayout, NULL );
	if ( vk.hairOverlay.compLayout )
		qvkDestroyPipelineLayout( vk.device, vk.hairOverlay.compLayout, NULL );
	if ( vk.hairOverlay.pool )
		qvkDestroyDescriptorPool( vk.device, vk.hairOverlay.pool, NULL );
	if ( vk.hairOverlay.depthSetLayout )
		qvkDestroyDescriptorSetLayout( vk.device, vk.hairOverlay.depthSetLayout, NULL );
	if ( vk.hairOverlay.compSetLayout )
		qvkDestroyDescriptorSetLayout( vk.device, vk.hairOverlay.compSetLayout, NULL );
	if ( vk.hairOverlay.sampler )
		qvkDestroySampler( vk.device, vk.hairOverlay.sampler, NULL );
	if ( vk.hairOverlay.render_pass ) {
		vk_gputime_unregister_pass( vk.hairOverlay.render_pass );
		qvkDestroyRenderPass( vk.device, vk.hairOverlay.render_pass, NULL );
	}
	Com_Memset( &vk.hairOverlay, 0, sizeof( vk.hairOverlay ) );
}
