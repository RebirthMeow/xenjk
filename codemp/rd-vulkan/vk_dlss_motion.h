#pragma once

#include "vk_dlss_ngx.h"

struct vkDlssInputs_t {
    vkDlssImage_t depth, motion;
    float jitterX, jitterY;
    bool reset;
    // the frame's camera, unjittered (column-major, applied as M * v: the same floats as NGX's row-major, left-multiplied
    // matrices): world to view, and view to clip with Vulkan's flipped y (Ray Reconstruction's specular hit distance)
    float worldToView[16], viewToClip[16];
};

class CBoneCache;

// Main, full-screen world view only. Jitter is applied to the backend view copy.
void vk_dlss_motion_begin_view();
// After the world pass: camera motion for every pixel, then the moving Ghoul2 models' own motion over it
void vk_dlss_motion_capture_world(const drawSurf_t *surfs, int numSurfs);
bool vk_dlss_motion_record(VkCommandBuffer cmd, vkDlssInputs_t *out);
// this frame's main view projection before the jitter (as viewParms_t's, column-major), once its motion was recorded
bool vk_dlss_motion_projection(float out[16]);
void vk_dlss_motion_discard();
void vk_dlss_motion_shutdown();

// RB_TransformBones: while DLSS object motion is on, a CPU buffer of 'count' 3x4 bone matrices for the palette being
// uploaded for this frame (written there, then copied to the uniform buffer), kept as the next frame's previous pose;
// NULL otherwise. model: the entity's world-from-model matrix (column-major, as R_RotateForEntity's modelMatrix).
float *vk_dlss_motion_bone_palette(const CBoneCache *bc, int count, const float model[16]);
// a Ghoul2 instance's bone cache is going away
void R_DlssForgetBoneCache(const CBoneCache *bc);
