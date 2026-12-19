#pragma once

bool vk_dlss_start();
bool vk_dlss_active();
// r_rtDlssRR: the feature running is Ray Reconstruction (the RT passes hand it their raw signals and its guides)
bool vk_dlss_rr_running();
void vk_dlss_reset_inputs();
void vk_dlss_shutdown();
