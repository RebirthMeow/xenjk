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

#include "tr_local.h"
#include "vk_dlss.h"
#include "vk_cloth.h"
#include "vk_rt.h"

void vk_create_sync_primitives( void )
{
    uint32_t i;
    VkFenceCreateInfo fence_desc;
    VkSemaphoreCreateInfo desc;

    desc.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    desc.pNext = NULL;
    desc.flags = 0;

#ifdef USE_UPLOAD_QUEUE
	VK_CHECK( qvkCreateSemaphore( vk.device, &desc, NULL, &vk.image_uploaded2 ) );
#endif

	// all commands submitted
    for ( i = 0; i < NUM_COMMAND_BUFFERS; i++ )
    {
        desc.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        desc.pNext = NULL;
        desc.flags = 0;

        // swapchain image acquired
        VK_CHECK( qvkCreateSemaphore( vk.device, &desc, NULL, &vk.tess[i].image_acquired ) );
#ifdef USE_UPLOAD_QUEUE
		// second semaphore to synchronize additional tasks (e.g. image upload)
		VK_CHECK( qvkCreateSemaphore( vk.device, &desc, NULL, &vk.tess[i].rendering_finished2 ) );
#endif
        fence_desc.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        fence_desc.pNext = NULL;
		//fence_desc.flags = VK_FENCE_CREATE_SIGNALED_BIT; // so it can be used to start rendering
		fence_desc.flags = 0; // non-signalled state
        VK_CHECK( qvkCreateFence( vk.device, &fence_desc, NULL, &vk.tess[i].rendering_finished_fence ) );

        vk_debug("Created sync primitives \n");
		//vk.tess[i].waitForFence = qtrue;
        vk.tess[i].waitForFence = qfalse;

        VK_SET_OBJECT_NAME( vk.tess[i].image_acquired, va("image_acquired semaphore %i", i), VK_DEBUG_REPORT_OBJECT_TYPE_SEMAPHORE_EXT );  
#ifdef USE_UPLOAD_QUEUE
		VK_SET_OBJECT_NAME( vk.tess[i].rendering_finished2, va( "rendering_finished2 semaphore %i", i ), VK_DEBUG_REPORT_OBJECT_TYPE_SEMAPHORE_EXT );
#endif
        VK_SET_OBJECT_NAME( vk.tess[i].rendering_finished_fence, "rendering_finished fence", VK_DEBUG_REPORT_OBJECT_TYPE_FENCE_EXT );
    }

	fence_desc.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
	fence_desc.pNext = NULL;
	fence_desc.flags = 0;

#ifdef USE_UPLOAD_QUEUE
	VK_CHECK( qvkCreateFence( vk.device, &fence_desc, NULL, &vk.aux_fence ) );
	VK_SET_OBJECT_NAME( vk.aux_fence, "aux fence", VK_DEBUG_REPORT_OBJECT_TYPE_FENCE_EXT );

	vk.rendering_finished = VK_NULL_HANDLE;
	vk.image_uploaded = VK_NULL_HANDLE;
	vk.aux_fence_wait = qfalse;
#endif
}

void vk_destroy_sync_primitives( void )
{
    uint32_t i;

    vk_debug("Destroy Sempahore and Fence\n");

#ifdef USE_UPLOAD_QUEUE
	qvkDestroySemaphore( vk.device, vk.image_uploaded2, NULL );
#endif

    for (i = 0; i < NUM_COMMAND_BUFFERS; i++) {
        qvkDestroySemaphore(vk.device, vk.tess[i].image_acquired, NULL);
#ifdef USE_UPLOAD_QUEUE
		qvkDestroySemaphore( vk.device, vk.tess[i].rendering_finished2, NULL );
#endif
        qvkDestroyFence(vk.device, vk.tess[i].rendering_finished_fence, NULL);
        vk.tess[i].waitForFence = qfalse;
        vk.tess[i].swapchain_image_acquired = qfalse;
    } 

#ifdef USE_UPLOAD_QUEUE
	qvkDestroyFence( vk.device, vk.aux_fence, NULL );

	vk.rendering_finished = VK_NULL_HANDLE;
	vk.image_uploaded = VK_NULL_HANDLE;
#endif
}

void vk_create_framebuffers()
{
    vk_debug("Create vk.framebuffers \n");

    VkImageView attachments[3];
    VkFramebufferCreateInfo desc;
    uint32_t i;
    
    desc.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    desc.pNext = NULL;
    desc.flags = 0;
    desc.pAttachments = attachments;
    desc.layers = 1;
    
    for (i = 0; i < vk.swapchain_image_count; i++)
    {
        desc.renderPass = vk.render_pass.main.handle;
        desc.attachmentCount = 2;
   
        if (i == 0) {
            desc.width = glConfig.vidWidth;
            desc.height = glConfig.vidHeight;
            attachments[0] = vk.color_image_view;
            attachments[1] = vk.depth.image_view;

            if (vk.msaaActive) {
                desc.attachmentCount = 3;
                attachments[2] = vk.msaa_image_view;
            }

            VK_CHECK(qvkCreateFramebuffer(vk.device, &desc, NULL, &vk.framebuffers.main[i]));
            VK_SET_OBJECT_NAME(vk.framebuffers.main[i], "framebuffer - main", VK_DEBUG_REPORT_OBJECT_TYPE_FRAMEBUFFER_EXT);

            if (vk.msaaActive) {
                // post 1x: resolved color + 1x depth
                desc.renderPass = vk.render_pass.post1x.handle;
                desc.attachmentCount = 2;
                attachments[0] = vk.color_image_view;
                attachments[1] = vk.post1x_depth_image_view;
                VK_CHECK(qvkCreateFramebuffer(vk.device, &desc, NULL, &vk.framebuffers.post1x));
                VK_SET_OBJECT_NAME(vk.framebuffers.post1x, "framebuffer - post 1x", VK_DEBUG_REPORT_OBJECT_TYPE_FRAMEBUFFER_EXT);
            }
        }
        else {
            vk.framebuffers.main[i] = vk.framebuffers.main[0];
        }

        // gamma correction
        desc.renderPass = vk.render_pass.gamma.handle;
        desc.attachmentCount = 1;
        desc.width = gls.windowWidth;
        desc.height = gls.windowHeight;
        attachments[0] = vk.swapchain_image_views[i];
        VK_CHECK(qvkCreateFramebuffer(vk.device, &desc, NULL, &vk.framebuffers.gamma[i]));
        VK_SET_OBJECT_NAME(vk.framebuffers.gamma[i], "framebuffer - gamma-correction", VK_DEBUG_REPORT_OBJECT_TYPE_FRAMEBUFFER_EXT);
    }

    vk_debug("Created vk.framebuffers with fbo off\n");

    // screenmap
    desc.renderPass = vk.render_pass.screenmap.handle;
    desc.attachmentCount = 2;
    desc.width = vk.screenMapWidth;
    desc.height = vk.screenMapHeight;

    // set color and depth attachment
    attachments[0] = vk.screenMap.color_image_view;
    attachments[1] = vk.screenMap.depth_image_view;

    if ((VkSampleCountFlagBits)vk.screenMapSamples > VK_SAMPLE_COUNT_1_BIT)
    {
        desc.attachmentCount = 3;
        attachments[2] = vk.screenMap.color_image_view_msaa;
    }

    VK_CHECK(qvkCreateFramebuffer(vk.device, &desc, NULL, &vk.framebuffers.screenmap));
    VK_SET_OBJECT_NAME(vk.framebuffers.screenmap, "framebuffer - screenmap", VK_DEBUG_REPORT_OBJECT_TYPE_FRAMEBUFFER_EXT);

#ifdef USE_VK_PBR
    // depth extract
    if ( vk.depth.extract.enabled )
    {
		// depth extract
		desc.renderPass = vk.depth.extract.render_pass.handle;
		desc.attachmentCount = 1;
		desc.width = glConfig.vidWidth;
		desc.height = glConfig.vidHeight;
		attachments[0] = vk.depth.extract.image_view;

	    VK_CHECK( qvkCreateFramebuffer( vk.device, &desc, NULL, &vk.depth.extract.framebuffer ) );
	    VK_SET_OBJECT_NAME( vk.depth.extract.framebuffer, "framebuffer - depth extract", VK_DEBUG_REPORT_OBJECT_TYPE_FRAMEBUFFER_EXT );
    }
#endif

#ifdef VK_CUBEMAP
    if ( vk.cubemapActive )
    {
        // cubemap
        desc.renderPass = vk.render_pass.cubemap.handle;
        desc.attachmentCount = 2;
        desc.width = REF_CUBEMAP_SIZE;
        desc.height = REF_CUBEMAP_SIZE;
        
        attachments[1] = vk.cubeMap.depth_image_view;

        for ( int j = 0; j < 6; j++  ) 
        {
            attachments[0] = vk.cubeMap.color_image_view[j+1];

            VK_CHECK( qvkCreateFramebuffer( vk.device, &desc, NULL, &vk.framebuffers.cubemap[j] ) );
            VK_SET_OBJECT_NAME( vk.framebuffers.cubemap[j], va( "framebuffer - cubemap face %d", j ), VK_DEBUG_REPORT_OBJECT_TYPE_FRAMEBUFFER_EXT );
        } 
    }
#endif


    if ( vk.fsr_image )
    {
        attachments[0] = vk.fsr_image_view;
        desc.renderPass = vk.render_pass.fsr.handle;
        desc.attachmentCount = 1;
        desc.width = vk.fsrWidth;
        desc.height = vk.fsrHeight;
        VK_CHECK( qvkCreateFramebuffer( vk.device, &desc, NULL, &vk.framebuffers.fsr ) );
        VK_SET_OBJECT_NAME( vk.framebuffers.fsr, "framebuffer - FSR EASU", VK_DEBUG_REPORT_OBJECT_TYPE_FRAMEBUFFER_EXT );
    }

    if ( vk.capture.image != VK_NULL_HANDLE )
    {
        attachments[0] = vk.capture.image_view;

        desc.renderPass = vk.render_pass.capture.handle;
        desc.pAttachments = attachments;
        desc.attachmentCount = 1;
        desc.width = vk_capture_width();
        desc.height = vk_capture_height();

        VK_CHECK(qvkCreateFramebuffer(vk.device, &desc, NULL, &vk.framebuffers.capture));
        VK_SET_OBJECT_NAME(vk.framebuffers.capture, "framebuffer - capture", VK_DEBUG_REPORT_OBJECT_TYPE_FRAMEBUFFER_EXT);
    }

    if( vk.dglowActive )
    {
        uint32_t width = gls.captureWidth;
        uint32_t height = gls.captureHeight;

        desc.renderPass = vk.render_pass.dglow.extract.handle;
        desc.width = width;
        desc.height = height;

        desc.attachmentCount = 2;
        attachments[0] = vk.dglow_image_view[0];
        attachments[1] = vk.depth.image_view;

        if ( vk.msaaActive ) {
            desc.attachmentCount = 3;
            attachments[2] = vk.dglow_msaa_image_view;
        }

        VK_CHECK( qvkCreateFramebuffer( vk.device, &desc, NULL, &vk.framebuffers.dglow.extract ) );
        VK_SET_OBJECT_NAME( vk.framebuffers.dglow.extract, "framebuffer - dglow extract", VK_DEBUG_REPORT_OBJECT_TYPE_FRAMEBUFFER_EXT );

        for ( i = 0; i < ARRAY_LEN( vk.framebuffers.dglow.blur ); i += 2 )
        {
            vk_dglow_blur_size( i, &width, &height );

            desc.renderPass = vk.render_pass.dglow.blur[i].handle;
            desc.width = width;
            desc.height = height;    
            desc.attachmentCount = 1;

            attachments[0] = vk.dglow_image_view[i + 0 + 1];
            VK_CHECK( qvkCreateFramebuffer( vk.device, &desc, NULL, &vk.framebuffers.dglow.blur[i + 0] ) );

            attachments[0] = vk.dglow_image_view[i + 1 + 1];
            VK_CHECK( qvkCreateFramebuffer( vk.device, &desc, NULL, &vk.framebuffers.dglow.blur[i + 1] ) );

            VK_SET_OBJECT_NAME( vk.framebuffers.dglow.blur[i + 0], va( "framebuffer - dglow blur %i", i + 0 ), VK_DEBUG_REPORT_OBJECT_TYPE_FRAMEBUFFER_EXT );
            VK_SET_OBJECT_NAME( vk.framebuffers.dglow.blur[i + 1], va( "framebuffer - dglow blur %i", i + 1 ), VK_DEBUG_REPORT_OBJECT_TYPE_FRAMEBUFFER_EXT );
        }
    }

    if ( vk.bloomActive )
    {
        uint32_t width = gls.captureWidth;
        uint32_t height = gls.captureHeight;

        // bloom color extraction
        desc.renderPass = vk.render_pass.bloom.extract.handle;
        desc.width = width;
        desc.height = height;

        desc.attachmentCount = 1;
        attachments[0] = vk.bloom_image_view[0];

        VK_CHECK( qvkCreateFramebuffer( vk.device, &desc, NULL, &vk.framebuffers.bloom.extract ) );

        VK_SET_OBJECT_NAME( vk.framebuffers.bloom.extract, "framebuffer - bloom extraction", VK_DEBUG_REPORT_OBJECT_TYPE_FRAMEBUFFER_EXT );

        for ( i = 0; i < ARRAY_LEN(vk.framebuffers.bloom.blur); i += 2 )
        {
            width /= 2;
            height /= 2;

            desc.renderPass = vk.render_pass.bloom.blur[i].handle;
            desc.width = width;
            desc.height = height;    
            desc.attachmentCount = 1;

            attachments[0] = vk.bloom_image_view[i + 0 + 1];
            VK_CHECK( qvkCreateFramebuffer( vk.device, &desc, NULL, &vk.framebuffers.bloom.blur[i + 0] ) );

            attachments[0] = vk.bloom_image_view[i + 1 + 1];
            VK_CHECK( qvkCreateFramebuffer( vk.device, &desc, NULL, &vk.framebuffers.bloom.blur[i + 1] ) );

            VK_SET_OBJECT_NAME( vk.framebuffers.bloom.blur[i + 0], va( "framebuffer - bloom blur %i", i + 0 ), VK_DEBUG_REPORT_OBJECT_TYPE_FRAMEBUFFER_EXT );
            VK_SET_OBJECT_NAME( vk.framebuffers.bloom.blur[i + 1], va( "framebuffer - bloom blur %i", i + 1 ), VK_DEBUG_REPORT_OBJECT_TYPE_FRAMEBUFFER_EXT );
        }
    }

#ifdef VK_PBR_BRDFLUT
    if ( vk.cubemapActive )
    {
        desc.renderPass = vk.render_pass.brdflut.handle;
        desc.width = desc.height = 512;  
        desc.attachmentCount = 1;

        attachments[0] = vk.brdflut_image_view;

        VK_CHECK( qvkCreateFramebuffer( vk.device, &desc, NULL, &vk.framebuffers.brdflut ) );
        VK_SET_OBJECT_NAME( vk.framebuffers.brdflut, va( "framebuffer - brdf LUT" ), VK_DEBUG_REPORT_OBJECT_TYPE_FRAMEBUFFER_EXT );
    }
#endif

#ifdef USE_VK_SSAO
    // SSAO
    if ( vk.ssaoActive ) 
    {
        // extract
		desc.renderPass = vk.render_pass.ssao.extract.handle;
		desc.attachmentCount = 1;
        desc.width = vk.ssao.width;
        desc.height = vk.ssao.height;
		attachments[0] = vk.ssao.extract.image_view;
		VK_CHECK( qvkCreateFramebuffer( vk.device, &desc, NULL, &vk.framebuffers.ssao.extract ) );
		VK_SET_OBJECT_NAME( vk.framebuffers.ssao.extract, "framebuffer - ssao", VK_DEBUG_REPORT_OBJECT_TYPE_FRAMEBUFFER_EXT );

        // blur
		desc.renderPass = vk.render_pass.ssao.blur.handle;
		attachments[0] = vk.ssao.blur.image_view;
		VK_CHECK( qvkCreateFramebuffer( vk.device, &desc, NULL, &vk.framebuffers.ssao.blur ) );
		VK_SET_OBJECT_NAME( vk.framebuffers.ssao.blur, "framebuffer - ssao blur", VK_DEBUG_REPORT_OBJECT_TYPE_FRAMEBUFFER_EXT );
    }
#endif
}

static void vk_destroy_framebuffer( VkFramebuffer *framebuffer )
{
    if ( framebuffer && *framebuffer != VK_NULL_HANDLE ) {
        qvkDestroyFramebuffer( vk.device, *framebuffer, NULL );
        *framebuffer = VK_NULL_HANDLE;
    }
}

void vk_destroy_framebuffers( void )
{
    uint32_t i;

    vk_debug("Destroy vk.framebuffers\n");

    for ( i = 0; i < vk.swapchain_image_count; i++ ) {
        if ( vk.framebuffers.main[i] != VK_NULL_HANDLE ) {
            if ( !vk.fboActive || i == 0 )
                vk_destroy_framebuffer( &vk.framebuffers.main[i] );
            else
                vk.framebuffers.main[i] = VK_NULL_HANDLE;
        }

        vk_destroy_framebuffer( &vk.framebuffers.gamma[i] );
    }

    vk_destroy_framebuffer( &vk.framebuffers.screenmap );
    vk_destroy_framebuffer( &vk.framebuffers.post1x );
    vk_destroy_framebuffer( &vk.framebuffers.fsr );
    vk_destroy_framebuffer( &vk.framebuffers.capture );
    vk_destroy_framebuffer( &vk.framebuffers.bloom.extract );
    vk_destroy_framebuffer( &vk.framebuffers.dglow.extract );

    for ( i = 0; i < ARRAY_LEN( vk.framebuffers.bloom.blur ); i++ )
        vk_destroy_framebuffer( &vk.framebuffers.bloom.blur[i] );

    for ( i = 0; i < ARRAY_LEN( vk.framebuffers.dglow.blur ); i++ )
        vk_destroy_framebuffer( &vk.framebuffers.dglow.blur[i] );

#ifdef USE_VK_PBR
    vk_destroy_framebuffer( &vk.depth.extract.framebuffer );

#ifdef VK_PBR_BRDFLUT
    vk_destroy_framebuffer( &vk.framebuffers.brdflut );
#endif

#ifdef VK_CUBEMAP
    for ( i = 0; i < ARRAY_LEN( vk.framebuffers.cubemap ); i++ )
        vk_destroy_framebuffer( &vk.framebuffers.cubemap[i] );
#endif

#ifdef USE_VK_SSAO
    if ( vk.ssaoActive ) {
        vk_destroy_framebuffer( &vk.framebuffers.ssao.extract );
        vk_destroy_framebuffer( &vk.framebuffers.ssao.blur );
    }
#endif
#endif
}

static qboolean vk_find_screenmap_drawsurfs( void )
{
    const void* curCmd = &backEndData->commands.cmds;
    const drawBufferCommand_t* db_cmd;
    const drawSurfsCommand_t* ds_cmd;

    for (;; ) {
        curCmd = PADP(curCmd, sizeof(void*));
        switch (*(const int*)curCmd) {
        case RC_DRAW_BUFFER:
            db_cmd = (const drawBufferCommand_t*)curCmd;
            curCmd = (const void*)(db_cmd + 1);
            break;
        case RC_DRAW_SURFS:
            ds_cmd = (const drawSurfsCommand_t*)curCmd;
            return ds_cmd->refdef.needScreenMap;
        default:
            return qfalse;
        }
    }
}

#ifdef VK_PBR_BRDFLUT
void vk_create_brfdlut( void )
{
    if ( !vk.cubemapActive ) 
    {
        vk.brdflut_image_descriptor = tr.whiteImage->descriptor_set;
        return;
    }

    VkRenderPassBeginInfo   begin_info;
    VkClearValue            clear_values[1];
    VkCommandBuffer         command_buffer;
    VkViewport              viewport{};
    VkRect2D                scissor_rect{};
    uint32_t                size;

    command_buffer = vk_begin_command_buffer();
    size = 512;
    
    begin_info.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    begin_info.pNext = NULL;
    begin_info.renderPass = vk.render_pass.brdflut.handle;
    begin_info.framebuffer = vk.framebuffers.brdflut;
    begin_info.renderArea.offset.x = 0;
    begin_info.renderArea.offset.y = 0;
    begin_info.renderArea.extent.width = size;
    begin_info.renderArea.extent.height = size;

    Com_Memset( clear_values, 0, sizeof( clear_values ) );
    clear_values[0].color.float32[3] = 1.0f;

    begin_info.clearValueCount = 1;
    begin_info.pClearValues = clear_values;
	
    Com_Memset( &viewport, 0, sizeof( viewport ) );
    viewport.width = viewport.height = (float)size;
    viewport.minDepth = 0.0f;
    viewport.maxDepth = 1.0f;

    Com_Memset( &scissor_rect, 0, sizeof( scissor_rect ) );
    scissor_rect.extent.width = scissor_rect.extent.height = size;

    qvkCmdBeginRenderPass( command_buffer, &begin_info, VK_SUBPASS_CONTENTS_INLINE );
    qvkCmdSetScissor( command_buffer, 0, 1, &scissor_rect );
    qvkCmdSetViewport( command_buffer, 0, 1, &viewport ); 
    qvkCmdBindPipeline( command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, vk.brdflut_pipeline );
    qvkCmdBindDescriptorSets( command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, vk.pipeline_layout_brdflut, 0, 1, &vk.brdflut_image_descriptor, 0, NULL );
    qvkCmdDraw( command_buffer, 4, 1, 0, 0 );	
    qvkCmdEndRenderPass( command_buffer );

    vk_end_command_buffer( command_buffer, __func__ );
}
#endif

void vk_begin_frame( void )
{
	VkCommandBufferBeginInfo begin_info;
	VkResult res;

	if ( vk.frame_count++ ) // might happen during stereo rendering
		return;

	vk.dlssFrameReady = qfalse;
	vk_material_push_invalidate();	// a new frame's command buffer may reuse a handle

#ifdef USE_UPLOAD_QUEUE
	vk_flush_staging_buffer( qtrue );
#endif
#ifdef VK_COMPUTE_NORMALMAP
	vk_dispatch_compute_normalmaps();
#endif
	vk.cmd = &vk.tess[ vk.cmd_index ];

	if ( vk.cmd->waitForFence ) {
		vk.cmd->waitForFence = qfalse;
		const double tWait = vk_cputime_active() ? R_SunProfNow() : 0.0;
		res = qvkWaitForFences( vk.device, 1, &vk.cmd->rendering_finished_fence, VK_FALSE, 1e10 );
		if ( tWait > 0.0 )
			vk_cputime_add( VK_CPUT_FENCE, R_SunProfNow() - tWait );
		if ( res != VK_SUCCESS ) {
			if ( res == VK_ERROR_DEVICE_LOST ) {
				// silently discard previous command buffer
				ri.Printf( PRINT_WARNING, "Vulkan: %s returned %s", "vkWaitForFences", vk_result_string( res ) );
			}
			else {
				ri.Error( ERR_FATAL, "Vulkan: %s returned %s", "vkWaitForFences", vk_result_string( res ) );
			}
		}
		VK_CHECK( qvkResetFences( vk.device, 1, &vk.cmd->rendering_finished_fence ) );
    }

	// this slot's previous frame is complete: hand its video capture to the client
	vk_video_begin_frame();
	R_PortraitBeginFrame();	// a picker still captured in this slot's last frame

	if ( !ri.VK_IsMinimized() && !vk.cmd->swapchain_image_acquired && backEnd.viewParms.targetCube == NULL ) {
		qboolean retry = qfalse;
_retry:
		const double tAcquire = vk_cputime_active() ? R_SunProfNow() : 0.0;
        res = qvkAcquireNextImageKHR( vk.device, vk.swapchain, 1 * 1000000000ULL, vk.cmd->image_acquired, VK_NULL_HANDLE, &vk.cmd->swapchain_image_index );
		if ( tAcquire > 0.0 )
			vk_cputime_add( VK_CPUT_ACQUIRE, R_SunProfNow() - tAcquire );
		// when running via RDP: "Application has already acquired the maximum number of images (0x2)"
		// probably caused by "device lost" errors
		if ( res < 0 ) {
			if ( res == VK_ERROR_OUT_OF_DATE_KHR && retry == qfalse ) {
				// swapchain re-creation needed
				retry = qtrue;
				vk_restart_swapchain( __func__ );
				goto _retry;
			} else {
				ri.Error( ERR_FATAL, "vkAcquireNextImageKHR returned %s", vk_result_string( res ) );
			}
		}
        vk.cmd->swapchain_image_acquired = qtrue;
	}
    
    begin_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin_info.pNext = VK_NULL_HANDLE;
    begin_info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    begin_info.pInheritanceInfo = VK_NULL_HANDLE;

    VK_CHECK( qvkBeginCommandBuffer( vk.cmd->command_buffer, &begin_info ) );
    vk_gputime_begin_frame();

	vk.cmd->swapchain_first_use = qfalse;
	vk.cmd->acquire_waited = qfalse;
	if ( vk.swapchain_images_inited[ vk.cmd->swapchain_image_index ] == qfalse ) {
		// perform initial swapchain image layout transition
		vk.swapchain_images_inited[ vk.cmd->swapchain_image_index ] = qtrue;
		vk.cmd->swapchain_first_use = qtrue;	// (a split frame submits it early: Scene_SplitFrame waits for the acquire then)
		vk_record_image_layout_transition( vk.cmd->command_buffer, vk.swapchain_images[ vk.cmd->swapchain_image_index ],
			VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, vk.initSwapchainLayout,
			VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0 );
	}

	// Ensure visibility of geometry buffers writes.
	//record_buffer_memory_barrier( vk.cmd->command_buffer, vk.cmd->vertex_buffer, vk.geometry_buffer_size, VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_VERTEX_INPUT_BIT, VK_ACCESS_HOST_WRITE_BIT, VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT );

#if 0
	// add explicit layout transition dependency
	if ( vk.fboActive ) {
		record_image_layout_transition( vk.cmd->command_buffer, vk.color_image, VK_IMAGE_ASPECT_COLOR_BIT,
			VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 0, 0 );
	} else {
		record_image_layout_transition( vk.cmd->command_buffer, vk.swapchain_images[ vk.swapchain_image_index ], VK_IMAGE_ASPECT_COLOR_BIT,
			VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, 0, 0 );
	}
#endif

#ifdef USE_VK_STATS
    if (vk.cmd->vertex_buffer_offset > vk.stats.vertex_buffer_max) {
        vk.stats.vertex_buffer_max = vk.cmd->vertex_buffer_offset;
    }

    if (vk.stats.push_size > vk.stats.push_size_max) {
        vk.stats.push_size_max = vk.stats.push_size;
    }
#endif

    vk.cmd->last_pipeline = VK_NULL_HANDLE;

    backEnd.screenMapDone = qfalse;

	// dynamic vertex buffer layout 
    vk.cmd->vertex_buffer_offset = 0;
    { vkSecTimer_t t( VK_SEC_CLOTH ); R_ClothVkBeginFrame(); }
    { vkSecTimer_t t( VK_SEC_SCENEBEGIN ); R_SceneVkBeginFrame(); }	// render scene culling, before the first render pass
    { vkSecTimer_t t( VK_SEC_TEXSTREAM ); R_StreamVkBeginFrame(); }	// streamed textures' copies and swaps, before any draw
    vk.cmd->indirect_buffer_offset = 0;
    Com_Memset( vk.cmd->buf_offset, 0, sizeof( vk.cmd->buf_offset ) );
    Com_Memset( vk.cmd->vbo_offset, 0, sizeof( vk.cmd->vbo_offset ) );
    vk.cmd->curr_index_buffer = VK_NULL_HANDLE;
    vk.cmd->curr_index_offset = 0;
    vk.cmd->num_indexes = 0;

    Com_Memset(&vk.cmd->descriptor_set, 0, sizeof(vk.cmd->descriptor_set));
    vk.cmd->descriptor_set.start = ~0U;
    //vk.cmd->descriptor_set.end = 0;

    Com_Memset(&vk.cmd->scissor_rect, 0, sizeof(vk.cmd->scissor_rect));

    // sun shadow cascades and character shadow tiles are drawn before any scene pass begins
    if ( backEndData->numSunCascadeCmds || backEndData->numCharShadowCmds )
        {
            const double tSec = vk_cputime_active() ? R_SunProfNow() : 0.0;	// r_cpuTimes
            RB_RenderSunShadowCascades();
            if ( tSec > 0.0 )
                vk_cputime_section( VK_SEC_CASCADES, R_SunProfNow() - tSec );
        }
    RB_RenderWaterMirror();	// r_sceneWaterChars: the characters mirrored in the water, after the shadows they read
    vk_scene_haze();	// the render scene's light in the haze, after the cascades it reads

    if (vk_find_screenmap_drawsurfs()) {
        vk_begin_screenmap_render_pass();
    }
    else {
        vk_begin_main_render_pass();
    }

#ifdef USE_VK_STATS
    // other stats
    vk.stats.push_size = 0;
#endif
}

void vk_release_indirect_buffers( void )
{
    uint32_t i;

    for (i = 0; i < NUM_COMMAND_BUFFERS; i++) {
        VK_DESTROY_BUFFER(vk.device, vk.tess[i].indirect_buffer);
        vk.tess[i].indirect_buffer = VK_NULL_HANDLE;
    }

    VK_FREE_MEMORY(vk.device, vk.indirect_buffer_memory);
    vk.indirect_buffer_memory = VK_NULL_HANDLE;
}

void vk_release_geometry_buffers( void )
{
    uint32_t i;

    for (i = 0; i < NUM_COMMAND_BUFFERS; i++) {
        VK_DESTROY_BUFFER(vk.device, vk.tess[i].vertex_buffer);
        vk.tess[i].vertex_buffer = VK_NULL_HANDLE;
    }

    VK_FREE_MEMORY(vk.device, vk.geometry_buffer_memory);
    vk.geometry_buffer_memory = VK_NULL_HANDLE;
}

static void vk_resize_geometry_buffer( void )
{
    uint32_t i;

    vk_end_render_pass();

    VK_CHECK(qvkEndCommandBuffer(vk.cmd->command_buffer));
    
    //VK_CHECK(qvkResetCommandBuffer(vk.cmd->command_buffer, (VkCommandBufferResetFlagBits)1));
    //VK_CHECK(qvkResetCommandBuffer(vk.cmd->command_buffer, 0);

    vk_wait_idle();

    vk_release_geometry_buffers();

    vk_create_vertex_buffer(vk.geometry_buffer_size_new);

    for (i = 0; i < NUM_COMMAND_BUFFERS; i++)
        vk_update_uniform_descriptor(vk.tess[i].uniform_descriptor, vk.tess[i].vertex_buffer);

    ri.Printf(PRINT_DEVELOPER, "...geometry buffer resized to %iK\n", (int)(vk.geometry_buffer_size / 1024));
}

void vk_wait_idle( void )
{
    vk_upload_flush();	// recorded uploads are part of "idle"
    VK_CHECK(qvkDeviceWaitIdle(vk.device));
}

void vk_queue_wait_idle( void )
{
	VK_CHECK( qvkQueueWaitIdle( vk.queue ) );
}

void vk_release_resources( void ) {
    uint32_t i, j;

    vk_wait_idle();
    vk_dlss_reset_inputs();

    for (i = 0; i < vk_world.num_image_chunks; i++)
        VK_FREE_MEMORY(vk.device, vk_world.image_chunks[i].memory);

    vk_clean_staging_buffer();

    if (vk.staging_buffer.handle != VK_NULL_HANDLE)
        VK_DESTROY_BUFFER(vk.device, vk.staging_buffer.handle);

    if (vk.staging_buffer.memory != VK_NULL_HANDLE)
        VK_FREE_MEMORY(vk.device, vk.staging_buffer.memory);

#ifdef USE_VBO_SS
    vk_clean_surface_sprites();
#endif
#ifdef USE_VK_LIGHTGRID
	vk_clean_lightgrid();
#endif
#ifdef USE_VBO
	vk_release_vbo();
	vk_release_model_vbo();
#endif
    // vk_destroy_samplers();

    vk_pipeline_async_shutdown();	// its jobs name the slots freed and reused below

    for (i = vk.pipelines_world_base; i < vk.pipelines_count; i++) {
        for (j = 0; j < RENDER_PASS_COUNT; j++) {
            if (vk.pipelines[i].handle[j] != VK_NULL_HANDLE) {
                qvkDestroyPipeline(vk.device, vk.pipelines[i].handle[j], NULL);
                vk.pipelines[i].handle[j] = VK_NULL_HANDLE;
                vk.pipeline_create_count--;
            }
        }
        Com_Memset(&vk.pipelines[i], 0, sizeof(vk.pipelines[0]));
    }
    vk.pipelines_count = vk.pipelines_world_base;

    VK_CHECK(qvkResetDescriptorPool(vk.device, vk.descriptor_pool, 0));
    vk_destroy_image_pools();	// the textures' overflow sets, with the rest
#ifdef VK_CUBEMAP
    vk.cubeMap.empty_blend_descriptor = VK_NULL_HANDLE;	// allocated again on its next use
    vk.cubeMap.stage_blend_descriptor = VK_NULL_HANDLE;
#endif

    if (vk_world.num_image_chunks > 1) {
        // if we allocated more than 2 image chunks - use doubled default size
        vk.image_chunk_size = (IMAGE_CHUNK_SIZE * 2);
    }
    else if (vk_world.num_image_chunks == 1) {
        // back to the default once a map's images would fit one default chunk with room to spare, so a large map
        // does not leave every later map on 64 MB chunks (RND-542)
        if (vk_world.image_chunks[0].used < (IMAGE_CHUNK_SIZE - (IMAGE_CHUNK_SIZE / 10))) {
            vk.image_chunk_size = IMAGE_CHUNK_SIZE;
        }
    }

    Com_Memset(&vk_world, 0, sizeof(vk_world));

    // Reset geometry buffers offsets
    for ( i = 0; i < NUM_COMMAND_BUFFERS; i++ ) {
        vk.tess[i].vertex_buffer_offset = 0;
        vk.tess[i].indirect_buffer_offset = 0;
    }

    Com_Memset(vk.cmd->buf_offset, 0, sizeof(vk.cmd->buf_offset));
    Com_Memset(vk.cmd->vbo_offset, 0, sizeof(vk.cmd->vbo_offset));

    Com_Memset( &vk.stats, 0, sizeof( vk.stats ) );
}

// Called with the world complete and its pass ended, before drawing HUD or menus.
void vk_dlss_finish_world( void ) {
    vk.dlssFrameReady = qfalse;
    if ( !vk.dlss_image )
        return;

    const VkCommandBuffer cmd = vk.cmd->command_buffer;
    // A whole-image dependency is needed: the consuming compute shader reads
    // neighbours, whereas the scene render pass only synchronizes by region.
    const qboolean timed = vk_gputime_section_begin( "DLSS world snapshot" );
    VkImageMemoryBarrier barrier[3]{};
    const uint32_t barrierCount = vk.dlss_ldr_image ? 3 : 2;
    barrier[0].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    barrier[0].srcQueueFamilyIndex = barrier[0].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier[0].subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    barrier[0].image = vk.color_image;
    barrier[0].oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    barrier[0].newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    barrier[0].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    barrier[0].dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    barrier[1] = barrier[0];
    barrier[1].image = vk.dlss_world_image;
    barrier[1].newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier[1].srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
    barrier[1].dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    if ( vk.dlss_ldr_image ) {
        barrier[2] = barrier[1];
        barrier[2].image = vk.dlss_ldr_image;
        barrier[2].oldLayout = VK_IMAGE_LAYOUT_GENERAL;
    }
    qvkCmdPipelineBarrier( cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
        0, 0, NULL, 0, NULL, barrierCount, barrier );

    VkImageCopy region{};
    region.srcSubresource = region.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    region.extent = { (uint32_t)glConfig.vidWidth, (uint32_t)glConfig.vidHeight, 1 };
    qvkCmdCopyImage( cmd, vk.color_image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        vk.dlss_world_image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region );
    if ( vk.dlss_ldr_image ) {
        // A format-converting blit bounds the NGX LDR input without touching
        // the original FP16 scene or its exact pre-HUD comparison snapshot.
        VkImageBlit blit{};
        blit.srcSubresource = blit.dstSubresource = region.srcSubresource;
        blit.srcOffsets[1] = blit.dstOffsets[1] = { glConfig.vidWidth, glConfig.vidHeight, 1 };
        qvkCmdBlitImage( cmd, vk.color_image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            vk.dlss_ldr_image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_NEAREST );
    }

    barrier[0].oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    barrier[0].newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    barrier[0].srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    barrier[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT;
    barrier[1].oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier[1].newLayout = vk.dlss_ldr_image ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_GENERAL;
    barrier[1].srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    if ( vk.dlss_ldr_image ) {
        barrier[2] = barrier[1];
        barrier[2].image = vk.dlss_ldr_image;
        barrier[2].newLayout = VK_IMAGE_LAYOUT_GENERAL;
    }
    qvkCmdPipelineBarrier( cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
        0, 0, NULL, 0, NULL, barrierCount, barrier );
    vk_record_image_layout_transition( cmd, vk.dlss_image, VK_IMAGE_ASPECT_COLOR_BIT,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL, 0, 0 );
    vk_gputime_section_end( timed );

    vk.dlssFrameReady = vk_dlss_evaluate();
    // r_hairAfterUpscale: the characters' hair again at the output's size, 4x MSAA, over DLSS's output (still GENERAL;
    // RB_HairAfterUpscale composites each tile it draws)
    if ( vk.dlssFrameReady )
        RB_HairAfterUpscale();
    if ( !vk.dlss_ldr_image ) {
        vk_record_image_layout_transition( cmd, vk.dlss_world_image, VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 0, 0 );
    }
    vk_record_image_layout_transition( cmd, vk.dlss_image, VK_IMAGE_ASPECT_COLOR_BIT,
        VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 0, 0 );
}

// Bloom and other scene passes retain the render dimensions. Screenshots and
// movies in upscaling modes use the reconstructed image, excluding letterbox bars.
uint32_t vk_capture_width( void ) {
    if ( vk.dlssWidth ) return vk.dlssWidth;
    return vk.fsrWidth ? vk.fsrWidth : gls.captureWidth;
}

uint32_t vk_capture_height( void ) {
    if ( vk.dlssHeight ) return vk.dlssHeight;
    return vk.fsrHeight ? vk.fsrHeight : gls.captureHeight;
}

void vk_end_frame( void )
{
 #ifdef USE_UPLOAD_QUEUE
	VkSemaphore waits[3], signals[2];
    uint32_t wait_count, signal_count;
	VkPipelineStageFlags wait_dst_stage_mask[3] = {VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT};
#else
	const VkPipelineStageFlags wait_dst_stage_mask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
#endif
    VkSubmitInfo submit_info;


    if ( vk.frame_count == 0 )
        return;

    vk.frame_count = 0;
    tr.ss.groups_count = 0;

    if ( vk.geometry_buffer_size_new )
    {
        vk_resize_geometry_buffer();
		// issue: one frame may be lost during video recording
		// solution: re-record all commands again? (might be complicated though)
        return;
    }


    {
        vk.cmd->last_pipeline = VK_NULL_HANDLE; // do not restore clobbered descriptors in vk_bloom()

        if ( vk.bloomActive )
            vk_bloom();

        const bool present = !ri.VK_IsMinimized() && backEnd.viewParms.targetCube == NULL;
        const bool capture = backEnd.screenshotMask && vk.capture.image;
        VkDescriptorSet outputSource = vk.color_descriptor;
        if ( vk.fsrWidth && (present || capture) ) {
            vk_end_render_pass();
            vk_begin_render_pass( vk.render_pass.fsr.handle, vk.framebuffers.fsr, qfalse, vk.fsrWidth, vk.fsrHeight );
            qvkCmdBindPipeline( vk.cmd->command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, vk.fsr_easu_pipeline );
            qvkCmdBindDescriptorSets( vk.cmd->command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, vk.pipeline_layout_post_process, 0, 1, &vk.color_descriptor, 0, NULL );
            qvkCmdDraw( vk.cmd->command_buffer, 4, 1, 0, 0 );
            outputSource = vk.fsr_descriptor;
        }

        const bool composite = vk.dlss_image != VK_NULL_HANDLE;
        VkDescriptorSet outputSets[3] = { outputSource, outputSource, outputSource };
        if ( vk.dlssFrameReady ) {
            outputSets[1] = vk.dlss_world_descriptor;
            outputSets[2] = vk.dlss_descriptor;
        }
        // Without an evaluated world all three inputs are identical. Menus and
        // failed/unsupported views therefore present the ordinary bilinear frame.
        const VkPipelineLayout outputLayout = composite ? vk.pipeline_layout_blend : vk.pipeline_layout_post_process;
        const uint32_t outputSetCount = composite ? 3 : 1;

        // r_rt: the frame's TLAS (and r_rtDebug's view, over the colour image) at the first pass boundary below
        bool rtDone = !vk_rt_enabled();
        auto rtStep = [&]() {
            if ( !rtDone ) {
                rtDone = true;
                vk_rt_end_frame();
            }
        };

        if ( capture )
        {
            vk_end_render_pass();
            rtStep();

            // render to capture FBO
            vk_begin_render_pass(vk.render_pass.capture.handle, vk.framebuffers.capture, qfalse, vk_capture_width(), vk_capture_height());
            qvkCmdBindPipeline(vk.cmd->command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, vk.capture_pipeline);
            qvkCmdBindDescriptorSets(vk.cmd->command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, outputLayout, 0, outputSetCount, outputSets, 0, NULL);

            qvkCmdDraw(vk.cmd->command_buffer, 4, 1, 0, 0);
        }

        if ( present ) {
            vk_end_render_pass();
            rtStep();

            vk.renderWidth = gls.windowWidth;
            vk.renderHeight = gls.windowHeight;
            vk.renderScaleX = vk.renderScaleY = 1.0;

            vk_begin_render_pass( vk.render_pass.gamma.handle, vk.framebuffers.gamma[vk.cmd->swapchain_image_index], qfalse, vk.renderWidth, vk.renderHeight );
            qvkCmdBindPipeline( vk.cmd->command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, vk.gamma_pipeline );
            qvkCmdBindDescriptorSets( vk.cmd->command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, outputLayout, 0, outputSetCount, outputSets, 0, NULL );

            qvkCmdDraw( vk.cmd->command_buffer, 4, 1, 0, 0 );
            
        }
    }

    vk_end_render_pass();

    // video capture: copy this frame into the slot's readback buffer; it is encoded once the fence has signalled
    if ( ( backEnd.screenshotMask & SCREENSHOT_AVI ) && vk_video_record() )
        backEnd.screenshotMask &= ~SCREENSHOT_AVI;

    vk_gputime_end_frame();
    VK_CHECK( qvkEndCommandBuffer( vk.cmd->command_buffer ) );

    // Queue submission and synchronization
    submit_info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submit_info.pNext = NULL;
    submit_info.commandBufferCount = 1;
    submit_info.pCommandBuffers = &vk.cmd->command_buffer;

    wait_count = 0;
    signal_count = 0;
    Com_Memset( signals, NULL, sizeof(signals) );
    Com_Memset( waits, NULL, sizeof(waits) );

#ifdef VK_CUBEMAP
    if ( backEnd.viewParms.targetCube != NULL )
    {
        if ( vk.image_uploaded != VK_NULL_HANDLE )
        {
            waits[wait_count++] = vk.image_uploaded;
            vk.image_uploaded = VK_NULL_HANDLE;
        }
    } else 
#endif
    if ( !ri.VK_IsMinimized() ) 
    {
#ifdef VK_CUBEMAP
        if ( vk.cmd->swapchain_image_acquired )
#endif
        {
            signals[signal_count++] = vk.swapchain_rendering_finished[ vk.cmd->swapchain_image_index ];
        }
        if ( !vk.cmd->acquire_waited )	// (a render scene's split submit waited for it already: a semaphore is waited once)
            waits[wait_count++] = vk.cmd->image_acquired;

#ifdef USE_UPLOAD_QUEUE
		if ( vk.image_uploaded != VK_NULL_HANDLE ) 
        {
			waits[wait_count++] = vk.image_uploaded;
			signals[signal_count++] = vk.cmd->rendering_finished2;
			vk.rendering_finished = vk.cmd->rendering_finished2;
			vk.image_uploaded = VK_NULL_HANDLE;
		} 
        else if ( vk.rendering_finished != VK_NULL_HANDLE ) 
        {
			waits[wait_count++] = vk.rendering_finished;
            signals[signal_count++] = vk.cmd->rendering_finished2;
			vk.rendering_finished = vk.cmd->rendering_finished2;
		}
#endif
    }

#ifdef USE_UPLOAD_QUEUE
	{
		// a render scene's reflections on the compute queue that no earlier submit of this frame waited for
		VkSemaphore s = vk_scene_take_wait();
		if ( s != VK_NULL_HANDLE ) {
			wait_dst_stage_mask[wait_count] = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
			waits[wait_count++] = s;
		}
	}
#endif
	submit_info.waitSemaphoreCount      = wait_count;
	submit_info.pWaitSemaphores         = &waits[0];
	submit_info.pWaitDstStageMask       = &wait_dst_stage_mask[0];
	submit_info.signalSemaphoreCount    = signal_count;
    submit_info.pSignalSemaphores       = &signals[0];

    vk_upload_flush();	// this frame's buffer uploads (vk_upload.cpp), ahead of its draws
    R_XenUISubmit();	// xenui's layers (tr_xenui.cpp), ahead of the frame that draws them

    const double tSubmit = vk_cputime_active() ? R_SunProfNow() : 0.0;
    VK_CHECK( qvkQueueSubmit( vk.queue, 1, &submit_info, vk.cmd->rendering_finished_fence ) );
    if ( tSubmit > 0.0 )
        vk_cputime_add( VK_CPUT_SUBMIT, R_SunProfNow() - tSubmit );
    vk.cmd->waitForFence = qtrue;

    // presentation may take undefined time to complete, we can't measure it in a reliable way
    backEnd.pc.msec = ri.Milliseconds() - backEnd.pc.msec;

    vk.renderPassIndex = RENDER_PASS_MAIN;
}

void vk_present_frame( void )
{
	VkPresentInfoKHR present_info;
	VkResult res;

#ifdef VK_CUBEMAP
    if ( backEnd.viewParms.targetCube != nullptr )
        return;
#endif

	if ( ri.VK_IsMinimized() || !vk.cmd->swapchain_image_acquired )
		return;

	if ( !vk.cmd->waitForFence ) {
		// nothing has been submitted this frame due to geometry buffer overflow?
		return;
	}

	present_info.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
	present_info.pNext = NULL;
	present_info.waitSemaphoreCount = 1;
	present_info.pWaitSemaphores = &vk.swapchain_rendering_finished[ vk.cmd->swapchain_image_index ];
	present_info.swapchainCount = 1;
	present_info.pSwapchains = &vk.swapchain;
	present_info.pImageIndices = &vk.cmd->swapchain_image_index;
	present_info.pResults = NULL;

	VkPresentIdKHR present_id;
	uint64_t present_id_value = 0;
	if ( vk.presentWaitAvailable ) {
		present_id_value = ++vk.presentId;
		present_id.sType = VK_STRUCTURE_TYPE_PRESENT_ID_KHR;
		present_id.pNext = NULL;
		present_id.swapchainCount = 1;
		present_id.pPresentIds = &present_id_value;
		present_info.pNext = &present_id;
	}

    vk.cmd->swapchain_image_acquired = qfalse;

	const double tPresent = vk_cputime_active() ? R_SunProfNow() : 0.0;
	res = qvkQueuePresentKHR( vk.queue, &present_info );
	if ( tPresent > 0.0 )
		vk_cputime_add( VK_CPUT_PRESENT, R_SunProfNow() - tPresent );
	switch ( res ) {
		case VK_SUCCESS:
			break;
		case VK_SUBOPTIMAL_KHR:
		case VK_ERROR_OUT_OF_DATE_KHR:
			// swapchain re-creation needed
			vk_restart_swapchain( __func__ );
			break;
		case VK_ERROR_DEVICE_LOST:
			// we can ignore that
			ri.Printf( PRINT_DEVELOPER, "vkQueuePresentKHR: device lost\n" );
			break;
		default:
			// or we don't
			ri.Error( ERR_FATAL, "vkQueuePresentKHR returned %s", vk_result_string( res ) );
	}

	// r_presentWait: wait until frame N-(r_presentWait-1) is on the screen (VK_KHR_present_wait), so no queue of
	// finished frames forms in presentation; bounded at 50 ms so a lost or skipped present cannot stall the client
	if ( vk.presentWaitAvailable && r_presentWait->integer > 0 && res == VK_SUCCESS ) {
		if ( !vk.waitForPresent )
			vk.waitForPresent = (PFN_vkWaitForPresentKHR)qvkGetDeviceProcAddr( vk.device, "vkWaitForPresentKHR" );
		const uint64_t target = present_id_value - (uint64_t)( r_presentWait->integer - 1 );
		if ( vk.waitForPresent && target > 0 )
			vk.waitForPresent( vk.device, vk.swapchain, target, 50ULL * 1000000ULL );
	}

	// pickup next command buffer for rendering
	vk.cmd_index++;
	vk.cmd_index %= NUM_COMMAND_BUFFERS;
	vk.cmd = &vk.tess[ vk.cmd_index ];

	// Bound the frames still queued on the GPU before the engine reads input for the next frame. vk_begin_frame
	// waits on frame N-NUM_COMMAND_BUFFERS only after the next frame's input was sampled, so a GPU-bound client
	// shows each mouse move that many frames late. 0 waits for the frame just presented, 1 for the one before.
	// The fence is left signaled (not reset); vk_begin_frame waits on it again, returns at once and resets it.
	if ( r_maxFrameLatency->integer < NUM_COMMAND_BUFFERS ) {
		const int latency = r_maxFrameLatency->integer < 0 ? 0 : r_maxFrameLatency->integer;
		vk_tess_t *waitFrame = &vk.tess[ ( vk.cmd_index + NUM_COMMAND_BUFFERS - 1 - latency ) % NUM_COMMAND_BUFFERS ];
		if ( waitFrame->waitForFence ) {
			const double tLatency = vk_cputime_active() ? R_SunProfNow() : 0.0;
			res = qvkWaitForFences( vk.device, 1, &waitFrame->rendering_finished_fence, VK_FALSE, 1e10 );
			if ( tLatency > 0.0 )
				vk_cputime_add( VK_CPUT_LATENCY, R_SunProfNow() - tLatency );
			if ( res != VK_SUCCESS && res != VK_ERROR_DEVICE_LOST ) {
				ri.Error( ERR_FATAL, "Vulkan: %s returned %s", "vkWaitForFences", vk_result_string( res ) );
			}
		}
	}
}

static qboolean is_bgr( VkFormat format ) {
    switch (format) {
    case VK_FORMAT_B8G8R8A8_UNORM:
    case VK_FORMAT_B8G8R8A8_SNORM:
    case VK_FORMAT_B8G8R8A8_UINT:
    case VK_FORMAT_B8G8R8A8_SINT:
    case VK_FORMAT_B8G8R8A8_SRGB:
    case VK_FORMAT_B4G4R4A4_UNORM_PACK16:
        return qtrue;
    default:
        return qfalse;
    }
}

/*
=============
vk_convert_capture_pixels

Capture-format rows (top-down, rowPitch apart) to the bottom-up RGB rows the video and screenshot code expects.
=============
*/
// a half float to 0..255, clamped (r_hdr 2's colour target when it cannot be blitted to the capture format)
static byte vk_half_to_byte( uint16_t h )
{
    const int exponent = ( h >> 10 ) & 31, mantissa = h & 1023;
    float f;
    if ( h & 0x8000 )
        return 0;
    if ( exponent == 31 )
        return 255;
    f = exponent ? ldexpf( 1.0f + mantissa / 1024.0f, exponent - 15 ) : ldexpf( mantissa / 1024.0f, -14 );
    return f >= 1.0f ? 255 : (byte)( f * 255.0f + 0.5f );
}

void vk_convert_capture_pixels( const byte *data, uint32_t rowPitch, uint32_t width, uint32_t height, byte *buffer )
{
    byte *buffer_ptr;
    uint32_t pixel_width;
    uint32_t i, n;
    const qboolean half = vk.capture_format == VK_FORMAT_R16G16B16A16_SFLOAT ? qtrue : qfalse;

    switch (vk.capture_format) {
        case VK_FORMAT_B4G4R4A4_UNORM_PACK16: pixel_width = 2; break;
        case VK_FORMAT_R16G16B16A16_UNORM: pixel_width = 8; break;
        case VK_FORMAT_R16G16B16A16_SFLOAT: pixel_width = 8; break;
        default: pixel_width = 4; break;
    }

    buffer_ptr = buffer + width * (height - 1) * 3;
    for (i = 0; i < height; i++) {
        switch (pixel_width) {
        case 2: {
            uint16_t* src = (uint16_t*)data;
            for (n = 0; n < width; n++) {
                buffer_ptr[n * 3 + 0] = ((src[n] >> 12) & 0xF) << 4;
                buffer_ptr[n * 3 + 1] = ((src[n] >> 8) & 0xF) << 4;
                buffer_ptr[n * 3 + 2] = ((src[n] >> 4) & 0xF) << 4;
            }
        } break;

        case 4: {
            for (n = 0; n < width; n++) {
                Com_Memcpy(&buffer_ptr[n * 3], &data[n * 4], 3);
                //buffer_ptr[n*3+0] = data[n*4+0];
                //buffer_ptr[n*3+1] = data[n*4+1];
                //buffer_ptr[n*3+2] = data[n*4+2];
            }
        } break;

        case 8: {
            const uint16_t* src = (uint16_t*)data;
            if ( half ) {
                for (n = 0; n < width * 3; n++)
                    buffer_ptr[n] = vk_half_to_byte( src[n / 3 * 4 + n % 3] );
                break;
            }
            for (n = 0; n < width; n++) {
                buffer_ptr[n * 3 + 0] = src[n * 4 + 0] >> 8;
                buffer_ptr[n * 3 + 1] = src[n * 4 + 1] >> 8;
                buffer_ptr[n * 3 + 2] = src[n * 4 + 2] >> 8;
            }
        } break;
        }
        buffer_ptr -= width * 3;
        data += rowPitch;
    }

    if (is_bgr(vk.capture_format)) {
        buffer_ptr = buffer;
        for (i = 0; i < width * height; i++) {
            byte tmp = buffer_ptr[0];
            buffer_ptr[0] = buffer_ptr[2];
            buffer_ptr[2] = tmp;
            buffer_ptr += 3;
        }
    }
}

void vk_read_pixels( byte *buffer, uint32_t width, uint32_t height )
{
    VkCommandBuffer command_buffer;
    VkDeviceMemory memory;
    VkMemoryRequirements memory_requirements;
    VkMemoryPropertyFlags memory_reqs;
    VkMemoryPropertyFlags memory_flags;
    VkMemoryAllocateInfo alloc_info;
    VkImageSubresource subresource;
    VkSubresourceLayout layout;
    VkImageCreateInfo desc;
    VkImage srcImage;
    VkImageLayout srcImageLayout;
    VkImage dstImage;
    byte *data;
    qboolean invalidate_ptr;

    VK_CHECK(qvkWaitForFences(vk.device, 1, &vk.cmd->rendering_finished_fence, VK_FALSE, 1e12));

    {
        // Clients without GetCaptureSize size their movie for the renderer input.
        // Read that complete image instead of the top-left region of the reconstructed output.
        // (DLAA: the reconstruction is the input's size, so the capture buffer is right)
        const bool legacyMovieSize = (vk.fsrWidth || vk.dlssWidth) && width == (uint32_t)glConfig.vidWidth && height == (uint32_t)glConfig.vidHeight
            && !(vk.dlssWidth == glConfig.vidWidth && vk.dlssHeight == glConfig.vidHeight);
        if (vk.capture.image && !legacyMovieSize) {
            // dedicated capture buffer
            srcImageLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            srcImage = vk.capture.image;
        }
        else {
            srcImageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            srcImage = vk.color_image;
        }
    }

    Com_Memset(&desc, 0, sizeof(desc));

    // Create image in host visible memory to serve as a destination for framebuffer pixels.
    desc.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    desc.pNext = NULL;
    desc.flags = 0;
    desc.imageType = VK_IMAGE_TYPE_2D;
    desc.format = vk.capture_format;
    desc.extent.width = width;
    desc.extent.height = height;
    desc.extent.depth = 1;
    desc.mipLevels = 1;
    desc.arrayLayers = 1;
    desc.samples = VK_SAMPLE_COUNT_1_BIT;
    desc.tiling = VK_IMAGE_TILING_LINEAR;
    desc.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    desc.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    desc.queueFamilyIndexCount = 0;
    desc.pQueueFamilyIndices = NULL;
    desc.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    VK_CHECK(qvkCreateImage(vk.device, &desc, NULL, &dstImage));

    qvkGetImageMemoryRequirements(vk.device, dstImage, &memory_requirements);

    alloc_info.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    alloc_info.pNext = NULL;
    alloc_info.allocationSize = memory_requirements.size;

    // host_cached bit is desirable for fast reads
    memory_reqs = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
    alloc_info.memoryTypeIndex = vk_find_memory_type_lazy(memory_requirements.memoryTypeBits, memory_reqs, &memory_flags);
    if (alloc_info.memoryTypeIndex == ~0) {
        // try less explicit flags, without host_coherent
        memory_reqs = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
        alloc_info.memoryTypeIndex = vk_find_memory_type_lazy(memory_requirements.memoryTypeBits, memory_reqs, &memory_flags);
        if (alloc_info.memoryTypeIndex == ~0U) {
            // slowest case
            memory_reqs = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
            alloc_info.memoryTypeIndex = vk_find_memory_type_lazy(memory_requirements.memoryTypeBits, memory_reqs, &memory_flags);
            if (alloc_info.memoryTypeIndex == ~0U) {
                ri.Error(ERR_FATAL, "%s(): failed to find matching memory type for image capture", __func__);
            }
        }
    }

    if (memory_flags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) {
        invalidate_ptr = qfalse;
    }
    else {
        // according to specification - must be performed if host_coherent is not set
        invalidate_ptr = qtrue;
    }

    VK_ALLOCATE_MEMORY_CHECK(vk.device, &alloc_info, &memory, "read pixels");
    VK_CHECK( qvkBindImageMemory( vk.device, dstImage, memory, 0 ) );

    command_buffer = vk_begin_command_buffer();

    if (srcImageLayout != VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL) {
        vk_record_image_layout_transition( command_buffer, srcImage, VK_IMAGE_ASPECT_COLOR_BIT,
            srcImageLayout,
            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            0, 0);
    }

    vk_record_image_layout_transition( command_buffer, dstImage, VK_IMAGE_ASPECT_COLOR_BIT,
        VK_IMAGE_LAYOUT_UNDEFINED,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, 0 );

    // end_command_buffer( command_buffer );

    // command_buffer = begin_command_buffer();

    if (vk.blitEnabled) {
        VkImageBlit region;

        region.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        region.srcSubresource.mipLevel = 0;
        region.srcSubresource.baseArrayLayer = 0;
        region.srcSubresource.layerCount = 1;
        region.srcOffsets[0].x = 0;
        region.srcOffsets[0].y = 0;
        region.srcOffsets[0].z = 0;
        region.srcOffsets[1].x = width;
        region.srcOffsets[1].y = height;
        region.srcOffsets[1].z = 1;
        region.dstSubresource = region.srcSubresource;
        region.dstOffsets[0] = region.srcOffsets[0];
        region.dstOffsets[1] = region.srcOffsets[1];

        qvkCmdBlitImage(command_buffer, srcImage, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dstImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region, VK_FILTER_NEAREST);

    }
    else {
        VkImageCopy region;

        region.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        region.srcSubresource.mipLevel = 0;
        region.srcSubresource.baseArrayLayer = 0;
        region.srcSubresource.layerCount = 1;
        region.srcOffset.x = 0;
        region.srcOffset.y = 0;
        region.srcOffset.z = 0;
        region.dstSubresource = region.srcSubresource;
        region.dstOffset = region.srcOffset;
        region.extent.width = width;
        region.extent.height = height;
        region.extent.depth = 1;

        qvkCmdCopyImage(command_buffer, srcImage, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dstImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    }

    vk_end_command_buffer( command_buffer, __func__ );

    // Copy data from destination image to memory buffer.
    subresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    subresource.mipLevel = 0;
    subresource.arrayLayer = 0;

    qvkGetImageSubresourceLayout(vk.device, dstImage, &subresource, &layout);

    VK_CHECK(qvkMapMemory(vk.device, memory, 0, VK_WHOLE_SIZE, 0, (void**)&data));

    if (invalidate_ptr)
    {
        VkMappedMemoryRange range;
        range.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
        range.pNext = NULL;
        range.memory = memory;
        range.size = VK_WHOLE_SIZE;
        range.offset = 0;
        qvkInvalidateMappedMemoryRanges(vk.device, 1, &range);
    }

    data += layout.offset;

    vk_convert_capture_pixels( data, layout.rowPitch, width, height, buffer );

    qvkDestroyImage( vk.device, dstImage, VK_NULL_HANDLE );
    VK_FREE_MEMORY( vk.device, memory );

    // restore previous layout
    if ( srcImageLayout != VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL ) {
        command_buffer = vk_begin_command_buffer();

        vk_record_image_layout_transition( command_buffer, srcImage, VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            srcImageLayout, 0, 0 );

        vk_end_command_buffer( command_buffer, "restore layout" );
    }
}
