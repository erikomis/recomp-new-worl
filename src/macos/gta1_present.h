#ifndef GTA1_PRESENT_H
#define GTA1_PRESENT_H

/* GTA1's frames drawn on the GPU with GTA2's presenter (gta2_metal_present.m):
 * picture presets, FXAA, a .cube LUT and the scaler, all optional. With all
 * of them off the presenter is screen.c's own path, untouched. */

/* After hle_screen_open: the presenter on SDL's Metal device. 0, or -1 when
 * SDL does not render with Metal (the effects then stay off). */
int gta1_present_start(void);
/* 0 Classic (the original picture), 1 Enhanced, 2 Remastered. */
void gta1_present_preset(int preset);
/* 0 off, 1 FXAA. */
void gta1_present_aa(int mode);
/* 0 off (screen.c's scaling), 1 Lanczos, 2 MetalFX when enlarging. Returns the mode set. */
int gta1_present_scaler(int mode);
/* A .cube 3D LUT at strength 0..1. 0, or -1 (refused, with the reason printed). */
int gta1_present_lut(const char *path, float strength);
int gta1_present_preset_of(const char *name);    /* -1 if none */
int gta1_present_scaler_of(const char *name);    /* -1 if none */
void gta1_present_report(void);

#endif
