/*
 * gta1_text.h - GTA1's HUD letters drawn anew in HD (gta1_text.m).
 */
#ifndef GTA1_TEXT_H
#define GTA1_TEXT_H
#include <stdint.h>

/* F10's HUD text: 0 the game's letters, 1 drawn anew in HD. */
void gta1_text_set(int on);
int gta1_text_on(void);
/* The HUD begins (main.c, at the top of sub_00483390): the glyphs recorded
 * from here on are this frame's. */
void gta1_text_begin(void);
/* This frame's glyphs over `page` (row 0's address in memory), w x h: their
 * count, 0 when off or none. Each one's cell: x, y its top left texel in the
 * frame, w x h texels, the columns cl on the left and cr on the right that
 * were not drawn (clipped). */
int gta1_text_count(const void *page, int w, int h);
void gta1_text_cell(int i, int *x, int *y, int *w, int *h, int *cl, int *cr);
/* The frame (an id<MTLTexture>, B5G6R5, the page as uploaded) with each
 * glyph's pixels put back as they were before it, the last drawn first. */
void gta1_text_unpaint(void *frame);
/* The glyphs drawn anew into `target` (an id<MTLTexture>, BGRA8), each into
 * out[4 * i ..]: x0, y0, x1, y1 of its whole cell in the target's pixels. */
int gta1_text_draw(void *cmdbuf, void *target, const float *out);
void gta1_text_report(void);

#endif
