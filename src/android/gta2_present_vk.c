/*
 * gta2_present_vk.c - GTA2 on Android (docs/android.md), stage 2: the host's
 * wiring of the Vulkan renderer, the counterpart of the Mac's
 * gta2_present_hle.m. gta2_main.c (shared with the Mac) starts Direct3D on
 * the GPU by its Mac name, hle_d3d_metal_enable, unless GTA2_SOFTWARE_D3D is
 * set; here that is Vulkan (d3d_vulkan.c). Frames come down to memory and
 * SDL's renderer shows them ("[present] frames through memory"); presenting
 * them from the GPU, and choosing the window's API for it, come later in
 * stage 2.
 */
#include "d3d_gpu.h"
#include "d3d_vk.h"

/* 0 and Vulkan draws, or -1 and the software rasteriser does (d3d_vulkan.c says why). */
int hle_d3d_metal_enable(void) { return hle_d3d_vulkan_enable(); }
