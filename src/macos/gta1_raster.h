/*
 * gta1_raster.h - GTA1's fills as spans (gta1_raster.c), drawn on the GPU
 * (gta1_gpu.m).
 */
#ifndef GTA1_RASTER_H
#define GTA1_RASTER_H
#include <stddef.h>
#include <stdint.h>

/* A row (or a column) of a fill. Pixel k of n, from (x, y) one step right
 * (or down) each, shows the texel at
 *
 *   u = bl + k * al + hi32(a0 + k * a),  v = bh + k * ah + hi32(b0 + k * b)
 *
 * (bytes, so mod 256) in the 64 KB page, through the shade table (its
 * colour at (lut & 0xFFFF00FF) | texel << 8): the fills' add/adc pairs
 * summed in closed form, so every pixel can be found on its own. Texel 0 is
 * left out unless `opaque`; `blend` mixes the colour with the pixel under it
 * through the table at `tab` (sub_00499B39). */
typedef struct {
    int32_t x, y;
    uint32_t n;
    uint8_t vertical, opaque, blend, bl, bh, al, ah;
    uint32_t a0, a, b0, b, page, lut, tab;
} span_t;

/* gta1_gpu.m: the city's spans, in the order the game draws them. */
int gta1_gpu_wanted(void);
void gta1_gpu_spans(const span_t *s, size_t n, int fresh);
void gta1_gpu_missed(void);
#endif
