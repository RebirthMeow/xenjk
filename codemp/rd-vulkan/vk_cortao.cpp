/*
===========================================================================
r_ssao 3: CORTAO (Circular Occluder Ray-Traced Ambient Occlusion) in place of the world pass's GTAO.

CORTAO is Daniel Isheden's screen-space AO (reference implementation v1.0.3, MIT licence: the notice is in
shaders/glsl/rt/cortao/LICENSE.txt, beside the unmodified CORTAO*.h headers). Its three compute passes run where
ssao.frag's extract draw would (vk_ssao_extract, the world pass only; the character pass r_charAO stays GTAO):

	prepass:	the SSAO depth extract (linear view depth) -> a packed R32_UINT buffer of linear depth + a 10-bit
				spheremap normal, with its mips (normals are reconstructed from the depth: this path has no normal
				buffer), at the AO target's size (r_ssao_halfRes)
	main:		r_cortaoSamples (8 or 16) occluder samples, 16 rays through CORTAO's 32x32x24 occluder lookup table
	filter:		CORTAO's sparse 2x2 filter, written straight into the SSAO target (rgba8: AO in rgb, 1 in a) with the
				AO response (r_ssao_intensity as an exponent, r_ssao_character on character pixels)

The existing bilateral blur (r_ssao_blurRadius) and ssao_blend.frag then run unchanged. With DLSS the noise pattern
moves every frame (CORTAO expects a temporal filter after it); without it the pattern is fixed.

Everything here is created on first use and destroyed with the attachments (vk_destroy_attachments).
===========================================================================
*/

#include "tr_local.h"

#ifdef USE_VK_SSAO

extern "C" {
extern const unsigned char rt_cortao_prepass_comp_spv[];
extern const unsigned int rt_cortao_prepass_comp_spv_size;
extern const unsigned char rt_cortao_main_comp_spv[];
extern const unsigned int rt_cortao_main_comp_spv_size;
extern const unsigned char rt_cortao_main8_comp_spv[];
extern const unsigned int rt_cortao_main8_comp_spv_size;
extern const unsigned char rt_cortao_filter_comp_spv[];
extern const unsigned int rt_cortao_filter_comp_spv_size;
extern const unsigned char rt_cortao_lut[];
extern const unsigned int rt_cortao_lut_size;
}

#define CORTAO_MAX_MIPS		8
#define CORTAO_LUT_W		32
#define CORTAO_LUT_H		32
#define CORTAO_LUT_D		24

enum { CO_PREPASS, CO_MAIN16, CO_MAIN8, CO_FILTER, CO_PIPES };

typedef struct { uint32_t packedResolution; float depthScale, depthOffset; uint32_t randomSeed, mipCount, pad[3]; } coPrepassParams_t;
typedef struct {
	uint32_t packedResolution, randomSeed; float normalBias, radius;
	float unproject[4], project[4];
	float maxApparentCircleRadiusCoefficient, mipBias, inverseMaxSlopeCompensation, backfaceThreshold;
	float backfaceBoost; uint32_t pad[3];
} coMainParams_t;
typedef struct { uint32_t packedResolution; float depthSensitivity, normalSensitivity; uint32_t pad; } coFilterParams_t;

static struct {
	qboolean		failed;			// creation failed once: r_ssao 3 falls back to GTAO until the next vid_restart
	uint32_t		width, height, mips;
	VkImage			packed, ao, lut;
	VkDeviceMemory	packedMem, aoMem, lutMem;
	VkImageView		packedView, packedMip[CORTAO_MAX_MIPS], aoView, lutView;
	VkBuffer		staging;
	VkDeviceMemory	stagingMem;
	qboolean		lutReady;
	VkSampler		border, clamp, linear;
	VkDescriptorSetLayout setLayout[3];
	VkPipelineLayout pipeLayout[3];
	VkPipeline		pipe[CO_PIPES];
	VkDescriptorPool pool;
	VkDescriptorSet	set[3];
	VkImageView		boundDepth, boundTarget;	// the views the sets were written with (recreated with the attachments)
	uint32_t		frame;
} co;

static qboolean Co_Image( VkImageType type, VkFormat format, uint32_t w, uint32_t h, uint32_t d, uint32_t mips, VkImageUsageFlags usage,
	VkImage *image, VkDeviceMemory *mem, const char *name )
{
	VkImageCreateInfo desc;
	Com_Memset( &desc, 0, sizeof( desc ) );
	desc.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
	desc.imageType = type;
	desc.format = format;
	desc.extent.width = w;
	desc.extent.height = h;
	desc.extent.depth = d;
	desc.mipLevels = mips;
	desc.arrayLayers = 1;
	desc.samples = VK_SAMPLE_COUNT_1_BIT;
	desc.tiling = VK_IMAGE_TILING_OPTIMAL;
	desc.usage = usage;
	desc.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
	desc.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	if ( qvkCreateImage( vk.device, &desc, NULL, image ) != VK_SUCCESS )
		return qfalse;
	VkMemoryRequirements req;
	qvkGetImageMemoryRequirements( vk.device, *image, &req );
	VkMemoryAllocateInfo alloc;
	Com_Memset( &alloc, 0, sizeof( alloc ) );
	alloc.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
	alloc.allocationSize = req.size;
	alloc.memoryTypeIndex = vk_find_memory_type( req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT );
	if ( vk_vram_allocate_named( vk.device, &alloc, mem, name ) != VK_SUCCESS )
		return qfalse;
	qvkBindImageMemory( vk.device, *image, *mem, 0 );
	return qtrue;
}

static VkImageView Co_View( VkImage image, VkImageViewType type, VkFormat format, uint32_t baseMip, uint32_t mips )
{
	VkImageViewCreateInfo desc;
	VkImageView view = VK_NULL_HANDLE;
	Com_Memset( &desc, 0, sizeof( desc ) );
	desc.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
	desc.image = image;
	desc.viewType = type;
	desc.format = format;
	desc.components.r = desc.components.g = desc.components.b = desc.components.a = VK_COMPONENT_SWIZZLE_IDENTITY;
	desc.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	desc.subresourceRange.baseMipLevel = baseMip;
	desc.subresourceRange.levelCount = mips;
	desc.subresourceRange.layerCount = 1;
	qvkCreateImageView( vk.device, &desc, NULL, &view );
	return view;
}

static VkSampler Co_Sampler( VkFilter filter, VkSamplerAddressMode mode )
{
	VkSamplerCreateInfo desc;
	VkSampler s = VK_NULL_HANDLE;
	Com_Memset( &desc, 0, sizeof( desc ) );
	desc.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
	desc.magFilter = desc.minFilter = filter;
	desc.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
	desc.addressModeU = desc.addressModeV = desc.addressModeW = mode;
	desc.borderColor = VK_BORDER_COLOR_INT_TRANSPARENT_BLACK;	// packed data: 0 = empty
	desc.maxLod = 16.0f;
	qvkCreateSampler( vk.device, &desc, NULL, &s );
	return s;
}

static VkDescriptorSetLayout Co_SetLayout( const VkDescriptorType *types, const uint32_t *counts, int n )
{
	VkDescriptorSetLayoutBinding b[8];
	for ( int i = 0; i < n; i++ ) {
		Com_Memset( &b[i], 0, sizeof( b[i] ) );
		b[i].binding = i;
		b[i].descriptorType = types[i];
		b[i].descriptorCount = counts ? counts[i] : 1;
		b[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
	}
	VkDescriptorSetLayoutCreateInfo desc;
	Com_Memset( &desc, 0, sizeof( desc ) );
	desc.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
	desc.bindingCount = n;
	desc.pBindings = b;
	VkDescriptorSetLayout l = VK_NULL_HANDLE;
	qvkCreateDescriptorSetLayout( vk.device, &desc, NULL, &l );
	return l;
}

static VkPipeline Co_Pipeline( const unsigned char *code, unsigned int size, VkPipelineLayout layout )
{
	VkShaderModuleCreateInfo sm;
	VkShaderModule module = VK_NULL_HANDLE;
	Com_Memset( &sm, 0, sizeof( sm ) );
	sm.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
	sm.codeSize = size;
	sm.pCode = (const uint32_t *)code;
	if ( qvkCreateShaderModule( vk.device, &sm, NULL, &module ) != VK_SUCCESS )
		return VK_NULL_HANDLE;
	VkComputePipelineCreateInfo info;
	Com_Memset( &info, 0, sizeof( info ) );
	info.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
	info.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
	info.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
	info.stage.module = module;
	info.stage.pName = "main";
	info.layout = layout;
	VkPipeline p = VK_NULL_HANDLE;
	qvkCreateComputePipelines( vk.device, VK_NULL_HANDLE, 1, &info, NULL, &p );
	qvkDestroyShaderModule( vk.device, module, NULL );
	return p;
}

static VkPipelineLayout Co_PipeLayout( VkDescriptorSetLayout set, uint32_t pushBytes )
{
	VkPushConstantRange range;
	range.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
	range.offset = 0;
	range.size = pushBytes;
	VkPipelineLayoutCreateInfo desc;
	Com_Memset( &desc, 0, sizeof( desc ) );
	desc.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
	desc.setLayoutCount = 1;
	desc.pSetLayouts = &set;
	desc.pushConstantRangeCount = 1;
	desc.pPushConstantRanges = &range;
	VkPipelineLayout l = VK_NULL_HANDLE;
	qvkCreatePipelineLayout( vk.device, &desc, NULL, &l );
	return l;
}

void vk_cortao_destroy( void )
{
	if ( !vk.device )
		return;
	for ( int i = 0; i < CO_PIPES; i++ )
		if ( co.pipe[i] )
			qvkDestroyPipeline( vk.device, co.pipe[i], NULL );
	for ( int i = 0; i < 3; i++ ) {
		if ( co.pipeLayout[i] )
			qvkDestroyPipelineLayout( vk.device, co.pipeLayout[i], NULL );
		if ( co.setLayout[i] )
			qvkDestroyDescriptorSetLayout( vk.device, co.setLayout[i], NULL );
	}
	if ( co.pool )
		qvkDestroyDescriptorPool( vk.device, co.pool, NULL );
	if ( co.border )
		qvkDestroySampler( vk.device, co.border, NULL );
	if ( co.clamp )
		qvkDestroySampler( vk.device, co.clamp, NULL );
	if ( co.linear )
		qvkDestroySampler( vk.device, co.linear, NULL );
	for ( uint32_t i = 0; i < CORTAO_MAX_MIPS; i++ )
		if ( co.packedMip[i] )
			qvkDestroyImageView( vk.device, co.packedMip[i], NULL );
	VkImageView views[3] = { co.packedView, co.aoView, co.lutView };
	VkImage images[3] = { co.packed, co.ao, co.lut };
	VkDeviceMemory mems[3] = { co.packedMem, co.aoMem, co.lutMem };
	for ( int i = 0; i < 3; i++ ) {
		if ( views[i] )
			qvkDestroyImageView( vk.device, views[i], NULL );
		if ( images[i] )
			qvkDestroyImage( vk.device, images[i], NULL );
		if ( mems[i] )
			qvkFreeMemory( vk.device, mems[i], NULL );
	}
	if ( co.staging )
		qvkDestroyBuffer( vk.device, co.staging, NULL );
	if ( co.stagingMem )
		qvkFreeMemory( vk.device, co.stagingMem, NULL );
	Com_Memset( &co, 0, sizeof( co ) );
}

static qboolean Co_Create( void )
{
	co.width = vk.ssao.width;
	co.height = vk.ssao.height;
	// mips down to about 64 texels on the short side (CORTAO's advice), at most 8
	co.mips = 1;
	while ( co.mips < CORTAO_MAX_MIPS && ( MIN( co.width, co.height ) >> co.mips ) >= 64 )
		co.mips++;

	if ( !Co_Image( VK_IMAGE_TYPE_2D, VK_FORMAT_R32_UINT, co.width, co.height, 1, co.mips, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
			&co.packed, &co.packedMem, "cortao packed" )
		|| !Co_Image( VK_IMAGE_TYPE_2D, VK_FORMAT_R8_UNORM, co.width, co.height, 1, 1, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
			&co.ao, &co.aoMem, "cortao ao" )
		|| !Co_Image( VK_IMAGE_TYPE_3D, VK_FORMAT_R16_UINT, CORTAO_LUT_W, CORTAO_LUT_H, CORTAO_LUT_D, 1, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
			&co.lut, &co.lutMem, "cortao lut" ) )
		return qfalse;
	co.packedView = Co_View( co.packed, VK_IMAGE_VIEW_TYPE_2D, VK_FORMAT_R32_UINT, 0, co.mips );
	for ( uint32_t i = 0; i < CORTAO_MAX_MIPS; i++ )	// unused storage slots point at the last mip (never written)
		co.packedMip[i] = Co_View( co.packed, VK_IMAGE_VIEW_TYPE_2D, VK_FORMAT_R32_UINT, MIN( i, co.mips - 1 ), 1 );
	co.aoView = Co_View( co.ao, VK_IMAGE_VIEW_TYPE_2D, VK_FORMAT_R8_UNORM, 0, 1 );
	co.lutView = Co_View( co.lut, VK_IMAGE_VIEW_TYPE_3D, VK_FORMAT_R16_UINT, 0, 1 );

	// the lookup table's staging copy (copied into the image in the first frame's command buffer)
	{
		VkBufferCreateInfo desc;
		Com_Memset( &desc, 0, sizeof( desc ) );
		desc.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
		desc.size = rt_cortao_lut_size;
		desc.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
		desc.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
		if ( qvkCreateBuffer( vk.device, &desc, NULL, &co.staging ) != VK_SUCCESS )
			return qfalse;
		VkMemoryRequirements req;
		qvkGetBufferMemoryRequirements( vk.device, co.staging, &req );
		VkMemoryAllocateInfo alloc;
		Com_Memset( &alloc, 0, sizeof( alloc ) );
		alloc.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
		alloc.allocationSize = req.size;
		alloc.memoryTypeIndex = vk_find_memory_type( req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT );
		if ( vk_vram_allocate_named( vk.device, &alloc, &co.stagingMem, "cortao staging" ) != VK_SUCCESS )
			return qfalse;
		qvkBindBufferMemory( vk.device, co.staging, co.stagingMem, 0 );
		void *p;
		if ( qvkMapMemory( vk.device, co.stagingMem, 0, VK_WHOLE_SIZE, 0, &p ) != VK_SUCCESS )
			return qfalse;
		memcpy( p, rt_cortao_lut, rt_cortao_lut_size );
		qvkUnmapMemory( vk.device, co.stagingMem );
	}

	co.border = Co_Sampler( VK_FILTER_NEAREST, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER );
	co.clamp = Co_Sampler( VK_FILTER_NEAREST, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE );

	{
		const VkDescriptorType pre[2] = { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE };
		const uint32_t preCount[2] = { 1, CORTAO_MAX_MIPS };
		const VkDescriptorType main[3] = { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE };
		const VkDescriptorType filt[4] = { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
			VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE };
		co.setLayout[0] = Co_SetLayout( pre, preCount, 2 );
		co.setLayout[1] = Co_SetLayout( main, NULL, 3 );
		co.setLayout[2] = Co_SetLayout( filt, NULL, 4 );
		co.pipeLayout[0] = Co_PipeLayout( co.setLayout[0], sizeof( coPrepassParams_t ) + 32 );
		co.pipeLayout[1] = Co_PipeLayout( co.setLayout[1], sizeof( coMainParams_t ) );
		co.pipeLayout[2] = Co_PipeLayout( co.setLayout[2], sizeof( coFilterParams_t ) + 16 );
	}
	co.pipe[CO_PREPASS] = Co_Pipeline( rt_cortao_prepass_comp_spv, rt_cortao_prepass_comp_spv_size, co.pipeLayout[0] );
	co.pipe[CO_MAIN16] = Co_Pipeline( rt_cortao_main_comp_spv, rt_cortao_main_comp_spv_size, co.pipeLayout[1] );
	co.pipe[CO_MAIN8] = Co_Pipeline( rt_cortao_main8_comp_spv, rt_cortao_main8_comp_spv_size, co.pipeLayout[1] );
	co.pipe[CO_FILTER] = Co_Pipeline( rt_cortao_filter_comp_spv, rt_cortao_filter_comp_spv_size, co.pipeLayout[2] );
	for ( int i = 0; i < CO_PIPES; i++ )
		if ( !co.pipe[i] )
			return qfalse;

	{
		VkDescriptorPoolSize sizes[2];
		sizes[0].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
		sizes[0].descriptorCount = 8;
		sizes[1].type = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
		sizes[1].descriptorCount = CORTAO_MAX_MIPS + 2;
		VkDescriptorPoolCreateInfo desc;
		Com_Memset( &desc, 0, sizeof( desc ) );
		desc.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
		desc.maxSets = 3;
		desc.poolSizeCount = 2;
		desc.pPoolSizes = sizes;
		if ( qvkCreateDescriptorPool( vk.device, &desc, NULL, &co.pool ) != VK_SUCCESS )
			return qfalse;
		VkDescriptorSetAllocateInfo a;
		Com_Memset( &a, 0, sizeof( a ) );
		a.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
		a.descriptorPool = co.pool;
		a.descriptorSetCount = 3;
		a.pSetLayouts = co.setLayout;
		if ( qvkAllocateDescriptorSets( vk.device, &a, co.set ) != VK_SUCCESS )
			return qfalse;
	}
	return qtrue;
}

static void Co_WriteSets( VkImageView depthView, VkImageView targetView )
{
	VkDescriptorImageInfo depth = { co.clamp, depthView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
	VkDescriptorImageInfo packedRead = { co.border, co.packedView, VK_IMAGE_LAYOUT_GENERAL };
	VkDescriptorImageInfo lut = { co.clamp, co.lutView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
	VkDescriptorImageInfo aoStore = { VK_NULL_HANDLE, co.aoView, VK_IMAGE_LAYOUT_GENERAL };
	VkDescriptorImageInfo aoRead = { co.border, co.aoView, VK_IMAGE_LAYOUT_GENERAL };
	VkDescriptorImageInfo target = { VK_NULL_HANDLE, targetView, VK_IMAGE_LAYOUT_GENERAL };
	VkDescriptorImageInfo mips[CORTAO_MAX_MIPS];
	for ( int i = 0; i < CORTAO_MAX_MIPS; i++ ) {
		mips[i].sampler = VK_NULL_HANDLE;
		mips[i].imageView = co.packedMip[i];
		mips[i].imageLayout = VK_IMAGE_LAYOUT_GENERAL;
	}
	struct { VkDescriptorSet set; uint32_t binding, count; VkDescriptorType type; const VkDescriptorImageInfo *info; } w[] = {
		{ co.set[0], 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &depth },
		{ co.set[0], 1, CORTAO_MAX_MIPS, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, mips },
		{ co.set[1], 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &packedRead },
		{ co.set[1], 1, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &lut },
		{ co.set[1], 2, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &aoStore },
		{ co.set[2], 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &packedRead },
		{ co.set[2], 1, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &aoRead },
		{ co.set[2], 2, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &depth },
		{ co.set[2], 3, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &target },
	};
	VkWriteDescriptorSet writes[ARRAY_LEN( w )];
	for ( int i = 0; i < (int)ARRAY_LEN( w ); i++ ) {
		Com_Memset( &writes[i], 0, sizeof( writes[i] ) );
		writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		writes[i].dstSet = w[i].set;
		writes[i].dstBinding = w[i].binding;
		writes[i].descriptorCount = w[i].count;
		writes[i].descriptorType = w[i].type;
		writes[i].pImageInfo = w[i].info;
	}
	qvkUpdateDescriptorSets( vk.device, ARRAY_LEN( w ), writes, 0, NULL );
	co.boundDepth = depthView;
	co.boundTarget = targetView;
}

static void Co_Barrier( VkCommandBuffer cmd, VkImage image, uint32_t mips, VkImageLayout from, VkImageLayout to,
	VkAccessFlags srcAccess, VkAccessFlags dstAccess, VkPipelineStageFlags srcStage, VkPipelineStageFlags dstStage )
{
	VkImageMemoryBarrier b;
	Com_Memset( &b, 0, sizeof( b ) );
	b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
	b.srcAccessMask = srcAccess;
	b.dstAccessMask = dstAccess;
	b.oldLayout = from;
	b.newLayout = to;
	b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	b.image = image;
	b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	b.subresourceRange.levelCount = mips;
	b.subresourceRange.layerCount = 1;
	qvkCmdPipelineBarrier( cmd, srcStage, dstStage, 0, 0, NULL, 0, NULL, 1, &b );
}

// the world pass's AO into vk.ssao.extract (outside any render pass). Returns qfalse when CORTAO can't run (the
// caller draws GTAO instead).
qboolean vk_cortao_extract( void )
{
	if ( co.failed || !vk.depth.extract.image_view || !vk.ssao.extract.image_view )
		return qfalse;
	if ( co.width != vk.ssao.width || co.height != vk.ssao.height || !co.pool ) {
		vk_cortao_destroy();
		if ( !Co_Create() ) {
			ri.Printf( PRINT_WARNING, "r_ssao 3: CORTAO could not be created; GTAO is drawn instead\n" );
			vk_cortao_destroy();
			co.failed = qtrue;
			return qfalse;
		}
	}
	if ( co.boundDepth != vk.depth.extract.image_view || co.boundTarget != vk.ssao.extract.image_view )
		Co_WriteSets( vk.depth.extract.image_view, vk.ssao.extract.image_view );

	VkCommandBuffer cmd = vk.cmd->command_buffer;
	const qboolean timed = vk_gputime_section_begin( "cortao" );

	if ( !co.lutReady ) {
		Co_Barrier( cmd, co.lut, 1, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
			VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT );
		VkBufferImageCopy region;
		Com_Memset( &region, 0, sizeof( region ) );
		region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
		region.imageSubresource.layerCount = 1;
		region.imageExtent.width = CORTAO_LUT_W;
		region.imageExtent.height = CORTAO_LUT_H;
		region.imageExtent.depth = CORTAO_LUT_D;
		qvkCmdCopyBufferToImage( cmd, co.staging, co.lut, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region );
		Co_Barrier( cmd, co.lut, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT,
			VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT );
		co.lutReady = qtrue;
	}

	// the depth extract was written by a render pass (its final layout: shader read); the packed and AO images are
	// rewritten whole every frame; the SSAO target goes to GENERAL for the filter's stores
	Co_Barrier( cmd, co.packed, co.mips, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, 0, VK_ACCESS_SHADER_WRITE_BIT,
		VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT );
	{
		VkMemoryBarrier mb;
		Com_Memset( &mb, 0, sizeof( mb ) );
		mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
		mb.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
		mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
		qvkCmdPipelineBarrier( cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0, NULL, 0, NULL );
	}

	const float *proj = backEnd.viewParms.projectionMatrix;
	const float p0 = proj[0] != 0.0f ? proj[0] : 1.0f, p5 = proj[5] != 0.0f ? proj[5] : 1.0f;
	const float invX = 1.0f / p0, invY = 1.0f / p5;
	const uint32_t packedRes = co.width | ( co.height << 16 );
	const uint32_t seed = vk.dlssWidth ? (uint32_t)( co.frame++ * 2654435761u ) : 0x9E3779B9u;
	const float extractW = (float)glConfig.vidWidth / (float)co.width, extractH = (float)glConfig.vidHeight / (float)co.height;

	// prepass
	{
		struct { coPrepassParams_t p; float unproject[4], depthScale[4]; } push;
		Com_Memset( &push, 0, sizeof( push ) );
		push.p.packedResolution = packedRes;
		push.p.depthScale = 1.0f;		// the extract is linear already (the shader's orthographic linearisation)
		push.p.depthOffset = 0.0f;
		push.p.randomSeed = seed;
		push.p.mipCount = co.mips;
		push.unproject[0] = 2.0f * invX;
		push.unproject[1] = 2.0f * invY;
		push.unproject[2] = -invX;
		push.unproject[3] = -invY;
		push.depthScale[0] = extractW;
		push.depthScale[1] = extractH;
		push.depthScale[2] = 1.0f / (float)co.width;
		push.depthScale[3] = 1.0f / (float)co.height;
		qvkCmdBindPipeline( cmd, VK_PIPELINE_BIND_POINT_COMPUTE, co.pipe[CO_PREPASS] );
		qvkCmdBindDescriptorSets( cmd, VK_PIPELINE_BIND_POINT_COMPUTE, co.pipeLayout[0], 0, 1, &co.set[0], 0, NULL );
		qvkCmdPushConstants( cmd, co.pipeLayout[0], VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof( push ), &push );
		qvkCmdDispatch( cmd, ( co.width + 7 ) / 8, ( co.height + 7 ) / 8, 1 );
	}
	Co_Barrier( cmd, co.packed, co.mips, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
		VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT );
	Co_Barrier( cmd, co.ao, 1, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, 0, VK_ACCESS_SHADER_WRITE_BIT,
		VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT );

	// main pass (CORTAO::populateMainPassParameters, flipY false: the extract's eye space has y down the screen, as
	// ssao.frag reconstructs it; no off-centre projection)
	{
		const float maxRatio = Com_Clamp( 0.02f, 0.5f, r_cortaoScreenRadius->value );
		coMainParams_t push;
		Com_Memset( &push, 0, sizeof( push ) );
		push.packedResolution = packedRes;
		push.randomSeed = seed;
		push.normalBias = invX / (float)co.width * 1.41421356f;
		push.radius = MAX( r_cortaoRadius->value, 0.1f );
		push.unproject[0] = 2.0f * invX;
		push.unproject[1] = 2.0f * invY;
		push.unproject[2] = -invX;
		push.unproject[3] = -invY;
		push.project[0] = 0.5f * p0;
		push.project[1] = 0.5f * p5;
		push.project[2] = -0.5f;
		push.project[3] = -0.5f;
		const float maxApparent = fabsf( invY ) * maxRatio * 2.0f;
		push.maxApparentCircleRadiusCoefficient = maxApparent / sqrtf( maxApparent * maxApparent + 1.0f );
		push.mipBias = log2f( fabsf( p5 ) * (float)co.height * 0.5f ) - 4.0f;
		push.inverseMaxSlopeCompensation = 1.0f / 4.0f;
		push.backfaceThreshold = 0.5f;
		push.backfaceBoost = 0.0f;
		qvkCmdBindPipeline( cmd, VK_PIPELINE_BIND_POINT_COMPUTE, co.pipe[r_cortaoSamples->integer >= 12 ? CO_MAIN16 : CO_MAIN8] );
		qvkCmdBindDescriptorSets( cmd, VK_PIPELINE_BIND_POINT_COMPUTE, co.pipeLayout[1], 0, 1, &co.set[1], 0, NULL );
		qvkCmdPushConstants( cmd, co.pipeLayout[1], VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof( push ), &push );
		qvkCmdDispatch( cmd, ( co.width + 15 ) / 16, ( co.height + 15 ) / 16, 1 );
	}
	Co_Barrier( cmd, co.ao, 1, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
		VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT );
	Co_Barrier( cmd, vk.ssao.extract.image, 1, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL, VK_ACCESS_SHADER_READ_BIT,
		VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT );

	// filter into the SSAO target
	{
		struct { coFilterParams_t p; float response[4]; } push;
		Com_Memset( &push, 0, sizeof( push ) );
		push.p.packedResolution = packedRes;
		push.p.depthSensitivity = 512.0f;
		push.p.normalSensitivity = 128.0f;
		push.response[0] = MAX( r_ssao_intensity->value, 0.0f );
		push.response[1] = Com_Clamp( 0.0f, 1.0f, r_ssao_character->value );
		push.response[2] = extractW;
		push.response[3] = extractH;
		qvkCmdBindPipeline( cmd, VK_PIPELINE_BIND_POINT_COMPUTE, co.pipe[CO_FILTER] );
		qvkCmdBindDescriptorSets( cmd, VK_PIPELINE_BIND_POINT_COMPUTE, co.pipeLayout[2], 0, 1, &co.set[2], 0, NULL );
		qvkCmdPushConstants( cmd, co.pipeLayout[2], VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof( push ), &push );
		qvkCmdDispatch( cmd, ( co.width + 15 ) / 16, ( co.height + 15 ) / 16, 1 );
	}
	Co_Barrier( cmd, vk.ssao.extract.image, 1, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_SHADER_WRITE_BIT,
		VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT );

	vk_gputime_section_end( timed );
	return qtrue;
}

#endif // USE_VK_SSAO
