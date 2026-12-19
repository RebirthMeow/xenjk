// Motion vectors and raw device depth for NVIDIA DLSS Super Resolution: camera motion for every pixel from the depth
// (the static world), then the moving Ghoul2 models redrawn over it with their own motion, from this frame's and the
// previous frame's bone palettes and placements.
#include "tr_local.h"
#include "vk_dlss_motion.h"
#include "vk_dlss.h"
#include "vk_cloth.h"
#include "vk_hair.h"
#include <cmath>
#include <unordered_map>
#include <vector>

VkShaderModule vk_create_dlss_motion_module( void );	// vk_shaders.cpp: shaders/glsl/dlss_motion.comp
VkShaderModule vk_create_dlss_objmotion_module( bool fragment );	// shaders/glsl/dlss_objmotion.vert/.frag

namespace {
struct MotionTarget {
    vkDlssImage_t image;
    VkDeviceMemory memory;
};
// the object pass: a colour pass over the velocity target, one descriptor set per command buffer's geometry buffer
// (the bone palettes are uploaded there)
struct ObjectPass {
    VkRenderPass renderPass;
    VkFramebuffer framebuffer;
    VkDescriptorSetLayout setLayout;
    VkDescriptorPool pool;
    VkDescriptorSet set[NUM_COMMAND_BUFFERS];
    VkBuffer setBuffer[NUM_COMMAND_BUFFERS];
    VkPipelineLayout layout;
    VkPipeline pipe;
    bool ready;
};
struct MotionResources {
    MotionTarget depth, velocity;
    VkDescriptorSetLayout setLayout;
    VkDescriptorPool pool;
    VkDescriptorSet set;
    VkPipelineLayout layout;
    VkPipeline pipe;
    VkSampler depthSampler;
    ObjectPass object;
    bool ready, failed, imageInitialized;
} res;
struct Camera {
    float view[16], proj[16];
    vec3_t origin, forward;
    float fov;
    int frame, time;
    world_t *world;
};
struct MotionPush {
    float clipToPrevClip[16];
    float jitter[2];
    float clearDepth, infiniteDepth;
};
struct History {
    Camera prev, current;
    MotionPush push;
    float rasterProj[16];	// the jittered projection the world pass draws with ([5] flipped, as Camera::proj)
    int scene;				// the main view's frameSceneNum
    bool valid, pending, recorded, reset;
    unsigned phase;
} history;

// r_dlssObjectMotion: the Ghoul2 models' own motion (1) or camera motion alone (0, the default: on the measured scenes the
// models' own vectors gave DLSS no measurable gain, docs/guide/dlss-super-resolution.md); 2 also prints what the object
// pass drew every 10 frames, 3 reads the velocity back every 10 frames and prints what the object pass changed (debug)
cvar_t *r_dlssObjectMotion;
void registerCvar() {
    if (!r_dlssObjectMotion)
        r_dlssObjectMotion = ri.Cvar_Get("r_dlssObjectMotion", "0", CVAR_ARCHIVE_ND,
            "DLSS Super Resolution: moving Ghoul2 models' own motion vectors (1; 2, 3 debug prints) or camera motion alone (0)");
}

// a Ghoul2 instance's (bone cache's) last two uploaded palettes and placements, by frame
struct BonePose {
    std::vector<float> palette;	// 12 floats a bone (3x4 rows), skeleton then hair chains
    float model[16];
    int frame = -1, scene = -1;
};
struct BoneHistory {
    BonePose pose[2];
    int current = 0;
};
std::unordered_map<const CBoneCache *, BoneHistory> bones;

// the least texture alpha of a hair fringe pixel that takes the hair's motion
const float kFringeAlpha = 0.25f;

struct ObjectPush {
    float rasterMvp[16], currentMvp[16], previousMvp[16];
    float depth[4];
    float coverage[4];	// per surface: the least alpha of a fringe pixel (above 1: none)
};

bool createTarget(MotionTarget &out, VkFormat format, const char *label, bool attachment = false) {
    VkFormatProperties caps;
    qvkGetPhysicalDeviceFormatProperties(vk.physical_device, format, &caps);
    VkFormatFeatureFlags required = VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
    if (attachment) required |= VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT;
    if ((caps.optimalTilingFeatures & required) != required) return false;
    VkImageCreateInfo desc = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    desc.imageType = VK_IMAGE_TYPE_2D;
    desc.format = format;
    desc.extent = {(uint32_t)glConfig.vidWidth, (uint32_t)glConfig.vidHeight, 1};
    desc.mipLevels = desc.arrayLayers = 1;
    desc.samples = VK_SAMPLE_COUNT_1_BIT;
    desc.tiling = VK_IMAGE_TILING_OPTIMAL;
    desc.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT | (attachment ? VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT : 0);
    if (qvkCreateImage(vk.device, &desc, nullptr, &out.image.image) != VK_SUCCESS) return false;
    VkMemoryRequirements req;
    qvkGetImageMemoryRequirements(vk.device, out.image.image, &req);
    VkMemoryAllocateInfo alloc = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    alloc.allocationSize = req.size;
    alloc.memoryTypeIndex = vk_find_memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (vk_vram_allocate_named(vk.device, &alloc, &out.memory, label) != VK_SUCCESS ||
        qvkBindImageMemory(vk.device, out.image.image, out.memory, 0) != VK_SUCCESS) return false;
    VkImageViewCreateInfo view = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    view.image = out.image.image;
    view.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view.format = format;
    view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    if (qvkCreateImageView(vk.device, &view, nullptr, &out.image.view) != VK_SUCCESS) return false;
    out.image.format = format;
    out.image.aspect = VK_IMAGE_ASPECT_COLOR_BIT;
    out.image.width = desc.extent.width;
    out.image.height = desc.extent.height;
    return true;
}

bool createResources() {
    if (!vk.storageR16f || !vk.depth.sampler_view || !vk.render_pass.main_reload.handle) return false;
    if (!createTarget(res.depth, VK_FORMAT_R32_SFLOAT, "DLSS raw depth") ||
        !createTarget(res.velocity, VK_FORMAT_R16G16_SFLOAT, "DLSS velocity", true)) return false;
    VkSamplerCreateInfo si = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    si.magFilter = si.minFilter = VK_FILTER_NEAREST;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    if (qvkCreateSampler(vk.device, &si, nullptr, &res.depthSampler) != VK_SUCCESS) return false;

    VkDescriptorSetLayoutBinding bindings[3] = {};
    for (unsigned i = 0; i < 3; ++i) {
        bindings[i].binding = i;
        bindings[i].descriptorType = i ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        bindings[i].descriptorCount = 1;
        bindings[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    }
    VkDescriptorSetLayoutCreateInfo sli = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    sli.bindingCount = 3;
    sli.pBindings = bindings;
    if (qvkCreateDescriptorSetLayout(vk.device, &sli, nullptr, &res.setLayout) != VK_SUCCESS) return false;
    VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 2}};
    VkDescriptorPoolCreateInfo dpi = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    dpi.maxSets = 1;
    dpi.poolSizeCount = 2;
    dpi.pPoolSizes = sizes;
    if (qvkCreateDescriptorPool(vk.device, &dpi, nullptr, &res.pool) != VK_SUCCESS) return false;
    VkDescriptorSetAllocateInfo sai = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    sai.descriptorPool = res.pool;
    sai.descriptorSetCount = 1;
    sai.pSetLayouts = &res.setLayout;
    if (qvkAllocateDescriptorSets(vk.device, &sai, &res.set) != VK_SUCCESS) return false;
    VkDescriptorImageInfo infos[] = {
        {res.depthSampler, vk.depth.sampler_view, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL},
        {VK_NULL_HANDLE, res.depth.image.view, VK_IMAGE_LAYOUT_GENERAL},
        {VK_NULL_HANDLE, res.velocity.image.view, VK_IMAGE_LAYOUT_GENERAL}
    };
    VkWriteDescriptorSet writes[3] = {};
    for (unsigned i = 0; i < 3; ++i) {
        writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[i].dstSet = res.set;
        writes[i].dstBinding = i;
        writes[i].descriptorType = bindings[i].descriptorType;
        writes[i].descriptorCount = 1;
        writes[i].pImageInfo = &infos[i];
    }
    qvkUpdateDescriptorSets(vk.device, 3, writes, 0, nullptr);
    VkPushConstantRange range = {VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(MotionPush)};
    VkPipelineLayoutCreateInfo li = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    li.pushConstantRangeCount = 1;
    li.pPushConstantRanges = &range;
    li.setLayoutCount = 1;
    li.pSetLayouts = &res.setLayout;
    if (qvkCreatePipelineLayout(vk.device, &li, nullptr, &res.layout) != VK_SUCCESS) return false;
    const VkShaderModule module = vk_create_dlss_motion_module();
    VkComputePipelineCreateInfo ci = {VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    ci.layout = res.layout;
    ci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    ci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    ci.stage.module = module;
    ci.stage.pName = "main";
    const VkResult result = qvkCreateComputePipelines(vk.device, VK_NULL_HANDLE, 1, &ci, nullptr, &res.pipe);
    qvkDestroyShaderModule(vk.device, module, nullptr);
    return result == VK_SUCCESS;
}

bool createObjectPass() {
    ObjectPass &o = res.object;
    VkPhysicalDeviceProperties props;
    qvkGetPhysicalDeviceProperties(vk.physical_device, &props);
    if (props.limits.maxPushConstantsSize < sizeof(ObjectPush) ||
        props.limits.maxUniformBufferRange < sizeof(vkUniformBones_t)) return false;
    VkAttachmentDescription attachment = {};
    attachment.format = VK_FORMAT_R16G16_SFLOAT;
    attachment.samples = VK_SAMPLE_COUNT_1_BIT;
    attachment.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;	// the camera motion the compute pass wrote
    attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    attachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    attachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    attachment.initialLayout = attachment.finalLayout = VK_IMAGE_LAYOUT_GENERAL;
    VkAttachmentReference ref = {0, VK_IMAGE_LAYOUT_GENERAL};
    VkSubpassDescription subpass = {};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = 1;
    subpass.pColorAttachments = &ref;
    VkRenderPassCreateInfo rpi = {VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    rpi.attachmentCount = 1;
    rpi.pAttachments = &attachment;
    rpi.subpassCount = 1;
    rpi.pSubpasses = &subpass;
    if (qvkCreateRenderPass(vk.device, &rpi, nullptr, &o.renderPass) != VK_SUCCESS) return false;
    VkFramebufferCreateInfo fbi = {VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    fbi.renderPass = o.renderPass;
    fbi.attachmentCount = 1;
    fbi.pAttachments = &res.velocity.image.view;
    fbi.width = res.velocity.image.width;
    fbi.height = res.velocity.image.height;
    fbi.layers = 1;
    if (qvkCreateFramebuffer(vk.device, &fbi, nullptr, &o.framebuffer) != VK_SUCCESS) return false;

    VkDescriptorSetLayoutBinding bindings[3] = {
        {0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr},
        {2, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr}
    };
    VkDescriptorSetLayoutCreateInfo sli = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    sli.bindingCount = 3;
    sli.pBindings = bindings;
    if (qvkCreateDescriptorSetLayout(vk.device, &sli, nullptr, &o.setLayout) != VK_SUCCESS) return false;
    VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, NUM_COMMAND_BUFFERS},
                                    {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 2 * NUM_COMMAND_BUFFERS}};
    VkDescriptorPoolCreateInfo dpi = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    dpi.maxSets = NUM_COMMAND_BUFFERS;
    dpi.poolSizeCount = 2;
    dpi.pPoolSizes = sizes;
    if (qvkCreateDescriptorPool(vk.device, &dpi, nullptr, &o.pool) != VK_SUCCESS) return false;
    VkDescriptorSetLayout layouts[NUM_COMMAND_BUFFERS];
    for (auto &l : layouts) l = o.setLayout;
    VkDescriptorSetAllocateInfo sai = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    sai.descriptorPool = o.pool;
    sai.descriptorSetCount = NUM_COMMAND_BUFFERS;
    sai.pSetLayouts = layouts;
    if (qvkAllocateDescriptorSets(vk.device, &sai, o.set) != VK_SUCCESS) return false;

    VkPushConstantRange range = {VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(ObjectPush)};
    VkPipelineLayoutCreateInfo li = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    const VkDescriptorSetLayout sets[2] = {o.setLayout, vk.set_layout_sampler};	// set 1: the surface's texture
    li.setLayoutCount = 2;
    li.pSetLayouts = sets;
    li.pushConstantRangeCount = 1;
    li.pPushConstantRanges = &range;
    if (qvkCreatePipelineLayout(vk.device, &li, nullptr, &o.layout) != VK_SUCCESS) return false;

    // the Ghoul2 VBO's interleaved vertex (R_PackMDXMLod), bound at its position, bone, weight and texcoord offsets
    const uint32_t stride = (uint32_t)get_mdxm_stride();
    VkVertexInputBindingDescription vb[4];
    for (uint32_t i = 0; i < 4; ++i) vb[i] = {i, stride, VK_VERTEX_INPUT_RATE_VERTEX};
    VkVertexInputAttributeDescription va[4] = {{0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0}, {1, 1, VK_FORMAT_R8G8B8A8_UINT, 0},
                                               {2, 2, VK_FORMAT_R8G8B8A8_UNORM, 0}, {3, 3, VK_FORMAT_R32G32_SFLOAT, 0}};
    VkPipelineVertexInputStateCreateInfo vi = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    vi.vertexBindingDescriptionCount = 4;
    vi.pVertexBindingDescriptions = vb;
    vi.vertexAttributeDescriptionCount = 4;
    vi.pVertexAttributeDescriptions = va;
    VkPipelineInputAssemblyStateCreateInfo ia = {VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    // the world pass's full-screen main view (vk_dlss_motion_begin_view) with DEPTH_RANGE_NORMAL
    VkViewport viewport = {0, 0, (float)fbi.width, (float)fbi.height, 0, 1};
    VkRect2D scissor = {{0, 0}, {fbi.width, fbi.height}};
    VkPipelineViewportStateCreateInfo vp = {VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = vp.scissorCount = 1;
    vp.pViewports = &viewport;
    vp.pScissors = &scissor;
    // both faces: the depth match, not culling, decides what is visible (two-sided hair cards, mirrored models)
    VkPipelineRasterizationStateCreateInfo rs = {VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.lineWidth = 1;
    VkPipelineMultisampleStateCreateInfo ms = {VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState blend = {};
    blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT;
    VkPipelineColorBlendStateCreateInfo cb = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cb.attachmentCount = 1;
    cb.pAttachments = &blend;
    const VkShaderModule vs = vk_create_dlss_objmotion_module(false), fs = vk_create_dlss_objmotion_module(true);
    VkPipelineShaderStageCreateInfo stages[2] = {};
    stages[0].sType = stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vs;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fs;
    stages[0].pName = stages[1].pName = "main";
    VkGraphicsPipelineCreateInfo pi = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    pi.stageCount = 2;
    pi.pStages = stages;
    pi.pVertexInputState = &vi;
    pi.pInputAssemblyState = &ia;
    pi.pViewportState = &vp;
    pi.pRasterizationState = &rs;
    pi.pMultisampleState = &ms;
    pi.pColorBlendState = &cb;
    pi.layout = o.layout;
    pi.renderPass = o.renderPass;
    const VkResult result = qvkCreateGraphicsPipelines(vk.device, VK_NULL_HANDLE, 1, &pi, nullptr, &o.pipe);
    qvkDestroyShaderModule(vk.device, vs, nullptr);
    qvkDestroyShaderModule(vk.device, fs, nullptr);
    return result == VK_SUCCESS;
}

void destroyObjectPass() {
    ObjectPass &o = res.object;
    if (vk.device) {
        if (o.pipe) qvkDestroyPipeline(vk.device, o.pipe, nullptr);
        if (o.layout) qvkDestroyPipelineLayout(vk.device, o.layout, nullptr);
        if (o.pool) qvkDestroyDescriptorPool(vk.device, o.pool, nullptr);
        if (o.setLayout) qvkDestroyDescriptorSetLayout(vk.device, o.setLayout, nullptr);
        if (o.framebuffer) qvkDestroyFramebuffer(vk.device, o.framebuffer, nullptr);
        if (o.renderPass) qvkDestroyRenderPass(vk.device, o.renderPass, nullptr);
    }
    o = {};
}

// this command buffer's set: the depth copy and both palettes in its geometry buffer
VkDescriptorSet objectSet() {
    ObjectPass &o = res.object;
    const int index = (int)(vk.cmd - vk.tess);
    if (o.setBuffer[index] != vk.cmd->vertex_buffer) {
        VkDescriptorImageInfo image = {VK_NULL_HANDLE, res.depth.image.view, VK_IMAGE_LAYOUT_GENERAL};
        VkDescriptorBufferInfo buffers[2] = {{vk.cmd->vertex_buffer, 0, sizeof(vkUniformBones_t)},
                                             {vk.cmd->vertex_buffer, 0, sizeof(vkUniformBones_t)}};
        VkWriteDescriptorSet writes[3] = {};
        for (unsigned i = 0; i < 3; ++i) {
            writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[i].dstSet = o.set[index];
            writes[i].dstBinding = i;
            writes[i].descriptorCount = 1;
            writes[i].descriptorType = i ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        }
        writes[0].pImageInfo = &image;
        writes[1].pBufferInfo = &buffers[0];
        writes[2].pBufferInfo = &buffers[1];
        qvkUpdateDescriptorSets(vk.device, 3, writes, 0, nullptr);
        o.setBuffer[index] = vk.cmd->vertex_buffer;
    }
    return o.set[index];
}

// projection * view * model for a camera and a world-from-model matrix (column-major), in doubles and relative to the
// current camera, so a model far from the map origin keeps its sub-pixel motion
void entityClip(const Camera &cam, const float *proj, const float *model, float *out) {
    const Camera &c = history.current;
    double mv[16] = {};
    for (int row = 0; row < 3; ++row) {
        for (int col = 0; col < 3; ++col)
            for (int k = 0; k < 3; ++k)
                mv[col * 4 + row] += (double)cam.view[k * 4 + row] * model[col * 4 + k];
        // eye = R (world - camera origin), both taken relative to the current camera
        for (int k = 0; k < 3; ++k)
            mv[12 + row] += (double)cam.view[k * 4 + row] *
                (((double)model[12 + k] - c.origin[k]) - ((double)cam.origin[k] - c.origin[k]));
    }
    mv[15] = 1;
    for (int col = 0; col < 4; ++col)
        for (int row = 0; row < 4; ++row) {
            double sum = 0;
            for (int k = 0; k < 4; ++k) sum += (double)proj[k * 4 + row] * mv[col * 4 + k];
            out[col * 4 + row] = (float)sum;
        }
}

// the moving Ghoul2 models' motion over the camera motion just written
void drawObjects(const drawSurf_t *surfs, int numSurfs) {
    if (!res.object.ready || !surfs || numSurfs <= 0 || history.reset || !r_dlssObjectMotion || !r_dlssObjectMotion->integer)
        return;
    const int frame = history.current.frame, scene = history.scene;
    VkCommandBuffer cmd = vk.cmd->command_buffer;
    bool begun = false;
    const CBoneCache *boundCache = nullptr;
    bool cacheUsable = false;
    VkDescriptorSet boundTexture = VK_NULL_HANDLE;
    float boundCoverage = 2.0f;	// as each model's full push leaves it
    int models = 0, draws = 0, skipped = 0;	// r_dlssObjectMotion 2: printed every 10 frames
    for (int i = 0; i < numSurfs; ++i) {
        if (*surfs[i].surface != SF_MDX) continue;
        int entityNum, cubemap;
        shader_t *shader;
        R_DecomposeSort(surfs[i].sort, &entityNum, &shader, &cubemap);
        if (entityNum == REFENTITYNUM_WORLD) continue;
        const trRefEntity_t &ent = backEnd.refdef.entities[entityNum];
        if (ent.e.reType != RT_MODEL || (ent.e.renderfx & (RF_DEPTHHACK | RF_FIRST_PERSON))) continue;
        // only surfaces that can have written the depth (a stage writing it); the depth match does the rest
        bool writesDepth = false;
        for (int s = 0; s < MAX_SHADER_STAGES && shader->stages[s] && !writesDepth; ++s)
            writesDepth = shader->stages[s]->active && (shader->stages[s]->stateBits & GLS_DEPTHMASK_TRUE);
        if (!writesDepth) continue;
        CRenderableSurface *surf = (CRenderableSurface *)surfs[i].surface;
        const mdxmVBOMesh_t *mesh = surf->vboMesh;
        if (!mesh || !mesh->vbo || !mesh->ibo || !surf->boneCache || surf->alternateTex) continue;	// gore: no history
        const mdxmSurface_t *data = (const mdxmSurface_t *)surf->surfaceData;
        // simulated cloth draws its own vertices, which have no previous positions here: camera motion
        if (RB_ClothVkIsSimSurface(surf->boneCache, data)) continue;

        if (surf->boneCache != boundCache) {
            boundCache = surf->boneCache;
            cacheUsable = false;
            auto it = bones.find(boundCache);
            if (it == bones.end()) { ++skipped; continue; }
            const BonePose &now = it->second.pose[it->second.current];
            const BonePose &before = it->second.pose[it->second.current ^ 1];
            // uploaded for this view and for the frame before; a jump (teleport, respawn) keeps camera motion
            vec3_t jump;
            VectorSubtract(&now.model[12], &before.model[12], jump);
            if (now.frame != frame || now.scene != scene || before.frame != frame - 1 ||
                now.palette.size() != before.palette.size() || now.palette.empty() || DotProduct(jump, jump) > 256.0f * 256.0f) {
                ++skipped;
                continue;
            }
            const size_t size = now.palette.size() * sizeof(float);
            uint32_t offsets[2];
            void *a = vk_reserve_uniform_range(size, sizeof(vkUniformBones_t), &offsets[0]);
            if (!a) continue;
            Com_Memcpy(a, now.palette.data(), size);
            void *b = vk_reserve_uniform_range(size, sizeof(vkUniformBones_t), &offsets[1]);
            if (!b) continue;
            Com_Memcpy(b, before.palette.data(), size);
            if (!begun) {
                VkRenderPassBeginInfo rb = {VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
                rb.renderPass = res.object.renderPass;
                rb.framebuffer = res.object.framebuffer;
                rb.renderArea.extent = {res.velocity.image.width, res.velocity.image.height};
                qvkCmdBeginRenderPass(cmd, &rb, VK_SUBPASS_CONTENTS_INLINE);
                qvkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, res.object.pipe);
                begun = true;
            }
            const VkDescriptorSet set = objectSet();
            qvkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, res.object.layout, 0, 1, &set, 2, offsets);
            ObjectPush push;
            entityClip(history.current, history.rasterProj, now.model, push.rasterMvp);
            entityClip(history.current, history.current.proj, now.model, push.currentMvp);
            entityClip(history.prev, history.prev.proj, before.model, push.previousMvp);
            push.depth[0] = history.current.proj[10];
            push.depth[1] = history.current.proj[14];
            push.depth[2] = 0.25f;		// world units
            push.depth[3] = 0.004f;		// of the distance
            push.coverage[0] = push.coverage[1] = push.coverage[2] = push.coverage[3] = 2.0f;
            qvkCmdPushConstants(cmd, res.object.layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                                0, sizeof(push), &push);
            cacheUsable = true;
            boundCoverage = 2.0f;
            ++models;
        }
        if (!cacheUsable) continue;
        // hair cards whose fringe the world pass blended without depth (r_charHairCoverage, RB_DrawMainSurfaces): the
        // pixels in front of the depth with real coverage are the hair's too
        const shaderStage_t *stage = shader->stages[0];
        const unsigned test = stage ? stage->stateBits & GLS_ATEST_BITS : 0;
        const image_t *image = stage ? stage->bundle[0].image[0] : nullptr;
        const bool fringe = r_charHairCoverage && r_charHairCoverage->integer && image && image->descriptor_set &&
            (stage->mat.mode & PBR_MATERIAL_HAIR) && (test == GLS_ATEST_GE_80 || test == GLS_ATEST_GE_C0);
        const VkDescriptorSet texture = fringe ? image->descriptor_set : tr.whiteImage->descriptor_set;
        if (texture != boundTexture) {
            qvkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, res.object.layout, 1, 1, &texture, 0, nullptr);
            boundTexture = texture;
        }
        const float coverage[4] = {fringe ? kFringeAlpha : 2.0f, 0, 0, 0};
        if (coverage[0] != boundCoverage) {
            qvkCmdPushConstants(cmd, res.object.layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                                offsetof(ObjectPush, coverage), sizeof(coverage), coverage);
            boundCoverage = coverage[0];
        }
        // hair chains draw from their substitute buffer (same layout, indices and offsets)
        const VBO_t *vbo = mesh->vbo;
        if (const VBO_t *hair = RB_HairVkSurfaceVBO(surf->boneCache, mesh, data->thisSurfaceIndex)) vbo = hair;
        const VkBuffer buffers[4] = {vbo->buffer, vbo->buffer, vbo->buffer, vbo->buffer};
        const VkDeviceSize offsets[4] = {vbo->offsets[0], vbo->offsets[10], vbo->offsets[11], vbo->offsets[2]};
        qvkCmdBindVertexBuffers(cmd, 0, 4, buffers, offsets);
        qvkCmdBindIndexBuffer(cmd, mesh->ibo->buffer, 0, VK_INDEX_TYPE_UINT32);
        qvkCmdDrawIndexed(cmd, mesh->numIndexes, 1, mesh->indexOffset, 0, 0);
        ++draws;
    }
    if (r_dlssObjectMotion->integer == 2 && frame % 10 == 0)
        ri.Printf(PRINT_ALL, "DLSS object motion: frame %d, %d models, %d draws, %d models kept camera motion\n",
                  frame, models, draws, skipped);
    if (begun) {
        qvkCmdEndRenderPass(cmd);
        vk.cmd->curr_index_buffer = VK_NULL_HANDLE;	// rebound by the next indexed draw
    }
}

VkImageMemoryBarrier barrier(VkImage image, VkImageAspectFlags aspect, VkImageLayout before, VkImageLayout after,
                             VkAccessFlags src, VkAccessFlags dst);

// r_dlssObjectMotion 3 (debug): every 10 frames, the velocity target before and after the object pass, read back the
// frame after: the moving pixels, and where the object pass changed the camera motion, by how much
struct Readback {
    VkBuffer buffer[2];
    VkDeviceMemory memory[2];
    void *mapped[2];
    int frame;	// copied at this frame, not yet read; -1 none
} readback = {{}, {}, {}, -1};

float half(uint16_t h) {
    const int e = (h >> 10) & 31, m = h & 1023;
    const float v = e ? std::ldexp(1.0f + m / 1024.0f, e - 15) : std::ldexp(m / 1024.0f, -14);
    return (h & 0x8000) ? -v : v;
}

bool debugWanted() {
    return r_dlssObjectMotion && r_dlssObjectMotion->integer == 3;
}

void debugReport() {
    if (!debugWanted() || readback.frame < 0 || readback.frame == history.current.frame) return;
    qvkDeviceWaitIdle(vk.device);	// the frame that copied it was submitted
    const uint32_t w = res.velocity.image.width, h = res.velocity.image.height;
    const uint16_t *a = (const uint16_t *)readback.mapped[0], *b = (const uint16_t *)readback.mapped[1];
    int count = 0, changed = 0, x0 = w, x1 = -1;
    double sx = 0, sy = 0, maxLen = 0, sumDiff = 0, maxDiff = 0, sumCamera = 0;
    for (uint32_t i = 0; i < w * h; ++i) {
        const float mx = half(b[i * 2]), my = half(b[i * 2 + 1]);
        const float cx = half(a[i * 2]), cy = half(a[i * 2 + 1]);
        const double len = std::sqrt((double)mx * mx + (double)my * my);
        const double diff = std::sqrt((double)(mx - cx) * (mx - cx) + (double)(my - cy) * (my - cy));
        if (b[i * 2] != a[i * 2] || b[i * 2 + 1] != a[i * 2 + 1]) {
            ++changed; sumDiff += diff; sumCamera += std::sqrt((double)cx * cx + (double)cy * cy);
            if (diff > maxDiff) maxDiff = diff;
        }
        if (len < 0.05) continue;
        ++count; sx += mx; sy += my;
        if (len > maxLen) maxLen = len;
        x0 = (std::min)(x0, (int)(i % w)); x1 = (std::max)(x1, (int)(i % w));
    }
    ri.Printf(PRINT_ALL, "DLSS velocity frame %d: %d pixels moving, mean (%.3f, %.3f), max %.3f px, x %d-%d; object pass changed %d "
              "pixels by mean %.4f max %.4f px (camera motion there %.4f px)\n", readback.frame, count, count ? sx / count : 0.0,
              count ? sy / count : 0.0, maxLen, x0, x1, changed, changed ? sumDiff / changed : 0.0, maxDiff,
              changed ? sumCamera / changed : 0.0);
    readback.frame = -1;
}

// slot 0 before the object pass, 1 after
void debugCopy(VkCommandBuffer cmd, int slot) {
    if (!debugWanted() || history.current.frame % 10) return;
    const uint32_t w = res.velocity.image.width, h = res.velocity.image.height;
    if (!readback.buffer[slot]) {
        VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bi.size = (VkDeviceSize)w * h * 4;
        bi.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        if (qvkCreateBuffer(vk.device, &bi, nullptr, &readback.buffer[slot]) != VK_SUCCESS) return;
        VkMemoryRequirements req;
        qvkGetBufferMemoryRequirements(vk.device, readback.buffer[slot], &req);
        VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        ai.allocationSize = req.size;
        ai.memoryTypeIndex = vk_find_memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        if (qvkAllocateMemory(vk.device, &ai, nullptr, &readback.memory[slot]) != VK_SUCCESS) return;
        qvkBindBufferMemory(vk.device, readback.buffer[slot], readback.memory[slot], 0);
        qvkMapMemory(vk.device, readback.memory[slot], 0, VK_WHOLE_SIZE, 0, &readback.mapped[slot]);
    }
    const VkAccessFlags all = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
        VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    VkImageMemoryBarrier toCopy = barrier(res.velocity.image.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_GENERAL,
                                          VK_IMAGE_LAYOUT_GENERAL, all, VK_ACCESS_TRANSFER_READ_BIT);
    qvkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toCopy);
    VkBufferImageCopy region = {};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {w, h, 1};
    qvkCmdCopyImageToBuffer(cmd, res.velocity.image.image, VK_IMAGE_LAYOUT_GENERAL, readback.buffer[slot], 1, &region);
    VkImageMemoryBarrier back = barrier(res.velocity.image.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_GENERAL,
                                        VK_IMAGE_LAYOUT_GENERAL, VK_ACCESS_TRANSFER_READ_BIT, all);
    qvkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &back);
    if (slot == 1) readback.frame = history.current.frame;
}

float halton(unsigned n, unsigned base) {
    float value = 0, factor = 1;
    while (n) {
        factor /= base;
        value += (n % base) * factor;
        n /= base;
    }
    return value;
}

void makeReprojection(const Camera &c, const Camera &p, float *out) {
    // Previous view * inverse current view. Work in camera-relative space so a
    // tiny motion in a distant map coordinate does not lose precision.
    float relative[16] = {};
    for (int row = 0; row < 3; ++row) {
        for (int col = 0; col < 3; ++col) {
            for (int k = 0; k < 3; ++k)
                relative[col * 4 + row] += p.view[k * 4 + row] * c.view[k * 4 + col];
        }
        for (int k = 0; k < 3; ++k)
            relative[12 + row] += p.view[k * 4 + row] * (c.origin[k] - p.origin[k]);
    }
    relative[15] = 1;
    // Inverse of the native perspective matrix, including off-center projection.
    float invProj[16] = {};
    invProj[0] = 1 / c.proj[0];
    invProj[5] = 1 / c.proj[5];
    invProj[12] = c.proj[8] / c.proj[0];
    invProj[13] = c.proj[9] / c.proj[5];
    invProj[14] = -1;
    invProj[11] = 1 / c.proj[14];
    invProj[15] = c.proj[10] / c.proj[14];
    float view[16];
    myGlMultMatrix(invProj, relative, view);
    myGlMultMatrix(view, p.proj, out);
}

VkImageMemoryBarrier barrier(VkImage image, VkImageAspectFlags aspect,
                             VkImageLayout before, VkImageLayout after,
                             VkAccessFlags src, VkAccessFlags dst) {
    VkImageMemoryBarrier b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.image = image;
    b.subresourceRange = {aspect, 0, 1, 0, 1};
    b.oldLayout = before;
    b.newLayout = after;
    b.srcAccessMask = src;
    b.dstAccessMask = dst;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    return b;
}
} // namespace

void vk_dlss_motion_begin_view() {
    viewParms_t &v = backEnd.viewParms;
    registerCvar();
    if (!vk_dlss_active() || vk.msaaActive || res.failed || !tr.world ||
        (backEnd.refdef.rdflags & (RDF_NOWORLDMODEL | RDF_SKYBOXPORTAL | RDF_HYPERSPACE)) ||
        backEnd.refdef.switchRenderPass || v.portalView != PV_NONE || v.targetCube || v.waterMirror ||
        R_IS_SHADOW_VIEW(v) || vk.renderPassIndex != RENDER_PASS_MAIN ||
        v.viewportX || v.viewportY || v.viewportWidth != glConfig.vidWidth || v.viewportHeight != glConfig.vidHeight ||
        !v.projectionMatrix[0] || !v.projectionMatrix[5] || !v.projectionMatrix[14] || v.projectionMatrix[11] != -1)
        return;
    if (!res.ready) {
        res.ready = createResources();
        if (res.ready) {
            res.object.ready = createObjectPass();
            if (!res.object.ready) {
                destroyObjectPass();
                ri.Printf(PRINT_WARNING, "DLSS object motion unavailable; moving models use camera motion.\n");
            }
        }
        if (!res.ready) {
            vk_dlss_motion_shutdown();
            res.failed = true;
            ri.Printf(PRINT_WARNING, "DLSS temporal input creation failed; skipping reconstruction.\n");
            return;
        }
    }
    Camera &c = history.current;
    c.world = tr.world;
    c.frame = v.frameCount;
    c.time = backEnd.refdef.time;
    c.fov = v.fovX;
    VectorCopy(v.ori.origin, c.origin);
    VectorCopy(v.ori.axis[0], c.forward);
    Com_Memcpy(c.view, v.world.modelViewMatrix, sizeof(c.view));
    Com_Memcpy(c.proj, v.projectionMatrix, sizeof(c.proj));
    c.proj[5] = -c.proj[5]; // matches both vk_get_mvp_transform and vk_scene_draw
    const Camera &p = history.prev;
    vec3_t delta;
    VectorSubtract(c.origin, p.origin, delta);
    history.reset = !history.valid || p.world != c.world || c.frame != p.frame + 1 ||
        c.time < p.time || c.time - p.time > 250 || DotProduct(delta, delta) > 512.0f * 512.0f ||
        DotProduct(c.forward, p.forward) < 0.5f || std::fabs(c.fov - p.fov) > 6.0f;
    if (history.reset) {
        history.phase = 0;
        Matrix16Identity(history.push.clipToPrevClip);
    } else {
        makeReprojection(c, p, history.push.clipToPrevClip);
    }
    const float ratio = (float)vk.dlssWidth / v.viewportWidth;
    const unsigned phases = (unsigned)Com_Clamp(8.0f, 128.0f, 8 * ratio * ratio + .5f);
    const unsigned index = history.phase++ % phases + 1;
    history.push.jitter[0] = halton(index, 2) - 0.5f;
    history.push.jitter[1] = halton(index, 3) - 0.5f;
    // Positive Vulkan viewport: gl_Position.xy += 2*jitterPixels/renderSize * clip.w.
    // Native perspective clip.w is -eye.z; both backends flip only projection[5].
    v.projectionMatrix[8] -= 2 * history.push.jitter[0] / v.viewportWidth;
    v.projectionMatrix[9] -= 2 * history.push.jitter[1] / v.viewportHeight;
    Com_Memcpy(history.rasterProj, v.projectionMatrix, sizeof(history.rasterProj));
    history.rasterProj[5] = -history.rasterProj[5];
    history.scene = v.frameSceneNum;
#ifdef USE_REVERSED_DEPTH
    history.push.clearDepth = 0;
#else
    history.push.clearDepth = 1;
#endif
    history.push.infiniteDepth = -c.proj[10];
    history.pending = true;
    history.recorded = false;
}

void vk_dlss_motion_capture_world(const drawSurf_t *surfs, int numSurfs) {
    if (!history.pending || history.current.frame != backEnd.viewParms.frameCount) return;
    history.pending = false;
    // Capture before post effects can discard/reuse the world's depth.
    vk_end_render_pass();
    VkCommandBuffer cmd = vk.cmd->command_buffer;
    const VkImageLayout attachment = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    const VkImageLayout readable = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
    const VkImageLayout general = VK_IMAGE_LAYOUT_GENERAL;
    const VkImageLayout oldOutput = res.imageInitialized ? general : VK_IMAGE_LAYOUT_UNDEFINED;
    const VkAccessFlags oldAccess = res.imageInitialized ? VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT : 0;
    const VkImageAspectFlags depthAspects = VK_IMAGE_ASPECT_DEPTH_BIT | (glConfig.stencilBits ? VK_IMAGE_ASPECT_STENCIL_BIT : 0);
    const VkPipelineStageFlags depthStages = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    VkImageMemoryBarrier before[] = {
        barrier(vk.depth.image, depthAspects, attachment, readable, VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT),
        barrier(res.depth.image.image, VK_IMAGE_ASPECT_COLOR_BIT, oldOutput, general, oldAccess, VK_ACCESS_SHADER_WRITE_BIT),
        barrier(res.velocity.image.image, VK_IMAGE_ASPECT_COLOR_BIT, oldOutput, general, oldAccess, VK_ACCESS_SHADER_WRITE_BIT)
    };
    qvkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                          0, 0, nullptr, 0, nullptr, 3, before);
    qvkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, res.pipe);
    qvkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, res.layout, 0, 1, &res.set, 0, nullptr);
    qvkCmdPushConstants(cmd, res.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(MotionPush), &history.push);
    qvkCmdDispatch(cmd, (res.depth.image.width + 7) / 8, (res.depth.image.height + 7) / 8, 1);
    // the depth copy is read by the object pass and NGX; the velocity is drawn over by the object pass, then read by NGX
    const VkAccessFlags colorAccess = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    VkImageMemoryBarrier after[] = {
        barrier(vk.depth.image, depthAspects, readable, attachment, VK_ACCESS_SHADER_READ_BIT,
                VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT),
        barrier(res.depth.image.image, VK_IMAGE_ASPECT_COLOR_BIT, general, general, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT),
        barrier(res.velocity.image.image, VK_IMAGE_ASPECT_COLOR_BIT, general, general, VK_ACCESS_SHADER_WRITE_BIT,
                VK_ACCESS_SHADER_READ_BIT | colorAccess)
    };
    qvkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, depthStages | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT |
                          VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                          0, 0, nullptr, 0, nullptr, 3, after);
    debugReport();
    debugCopy(cmd, 0);
    drawObjects(surfs, numSurfs);
    VkImageMemoryBarrier drawn = barrier(res.velocity.image.image, VK_IMAGE_ASPECT_COLOR_BIT, general, general,
                                         VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
    qvkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                          0, 0, nullptr, 0, nullptr, 1, &drawn);
    debugCopy(cmd, 1);
    res.imageInitialized = true;
    history.recorded = true;
    vk_begin_main_reload_render_pass();
    vk_restore_draw_state(qfalse);
}

bool vk_dlss_motion_record(VkCommandBuffer cmd, vkDlssInputs_t *out) {
    if (!out || cmd != vk.cmd->command_buffer || !history.recorded ||
        history.current.frame != backEnd.viewParms.frameCount) return false;
    out->depth = res.depth.image;
    out->motion = res.velocity.image;
    out->jitterX = history.push.jitter[0];
    out->jitterY = history.push.jitter[1];
    out->reset = history.reset;
    Com_Memcpy(out->worldToView, history.current.view, sizeof(out->worldToView));
    Com_Memcpy(out->viewToClip, history.current.proj, sizeof(out->viewToClip));
    history.prev = history.current;
    history.valid = true;
    history.recorded = false;
    return true;
}

bool vk_dlss_motion_projection(float out[16]) {
    if (!history.valid || history.prev.frame != backEnd.viewParms.frameCount) return false;
    Com_Memcpy(out, history.prev.proj, sizeof(history.prev.proj));
    out[5] = -out[5];	// (Camera::proj has [5] flipped)
    return true;
}

void vk_dlss_motion_discard() {
    history = {};
}

void vk_dlss_motion_shutdown() {
    destroyObjectPass();
    if (vk.device) {
        for (int i = 0; i < 2; ++i) {
            if (readback.buffer[i]) qvkDestroyBuffer(vk.device, readback.buffer[i], nullptr);
            if (readback.memory[i]) qvkFreeMemory(vk.device, readback.memory[i], nullptr);
        }
        if (res.pipe) qvkDestroyPipeline(vk.device, res.pipe, nullptr);
        if (res.layout) qvkDestroyPipelineLayout(vk.device, res.layout, nullptr);
        if (res.pool) qvkDestroyDescriptorPool(vk.device, res.pool, nullptr);
        if (res.setLayout) qvkDestroyDescriptorSetLayout(vk.device, res.setLayout, nullptr);
        if (res.depthSampler) qvkDestroySampler(vk.device, res.depthSampler, nullptr);
        MotionTarget *targets[] = {&res.depth, &res.velocity};
        for (auto *target : targets) {
            if (target->image.view) qvkDestroyImageView(vk.device, target->image.view, nullptr);
            if (target->image.image) qvkDestroyImage(vk.device, target->image.image, nullptr);
            if (target->memory) VK_FREE_MEMORY(vk.device, target->memory);
        }
    }
    res = {};
    readback = {{}, {}, {}, -1};
    vk_dlss_motion_discard();
}

float *vk_dlss_motion_bone_palette(const CBoneCache *bc, int count, const float model[16]) {
    registerCvar();
    if (!r_dlssObjectMotion->integer || !vk_dlss_active() || vk.msaaActive || res.failed || count <= 0 || !bc)
        return nullptr;
    const int frame = backEnd.viewParms.frameCount, scene = backEnd.viewParms.frameSceneNum;
    BoneHistory &h = bones[bc];
    // a new frame turns the last frame's pose into the previous one; another upload in the same frame replaces it
    if (h.pose[h.current].frame != frame)
        h.current ^= 1;
    BonePose &pose = h.pose[h.current];
    pose.frame = frame;
    pose.scene = scene;
    Com_Memcpy(pose.model, model, sizeof(pose.model));
    pose.palette.resize((size_t)count * 12);
    return pose.palette.data();
}

void R_DlssForgetBoneCache(const CBoneCache *bc) {
    bones.erase(bc);
}
