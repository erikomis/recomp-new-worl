/*
 * d3d_vk.h - GTA2 on Android (docs/android.md), stage 2: Direct3D's drawing
 * on the GPU through Vulkan (d3d_vulkan.c), win32hle's d3d_metal.m on the
 * Mac. The names the shared C reads keep their Mac names (hle_metal_*,
 * gta2_hle_extensions.h); what only the Mac's .m files use gets a
 * Vulkan-typed hle_vk_* name here.
 */
#ifndef GTA2_D3D_VK_H
#define GTA2_D3D_VK_H
#include "vkh.h"

/* d3d_gpu.h's renderer on Vulkan: 0, and hle_d3d_gpu is it, with the ddraw
 * hooks set ("[vk] drawing on <device> (Vulkan a.b.c)"); or -1, with
 * "[vk] <step> failed (<why>): software rendering", everything it made gone
 * (vkh_shutdown), and d3d.c's software rasteriser drawing. Steps: loader,
 * instance, device (vkh_init), shaders (modules and pipelines), textures
 * (the blank textures bound when a draw has none). */
int hle_d3d_vulkan_enable(void);

/* The device (hle_metal_device): NULL unless hle_d3d_vulkan_enable succeeded. */
const vkh_dev_t *hle_vk_device(void);

#endif
