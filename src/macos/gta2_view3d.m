/*
 * gta2_view3d.m - GTA2 in 3D (--3d): the option and its hooks. See
 * gta2_view3d.h. Only the switch is here; the hooks' bodies come with the
 * later tasks.
 */
#include <stdio.h>
#include <stdlib.h>
#include "win32hle.h"
#include "gta2_hle_extensions.h"
#include "gta2_view3d.h"
#include "gta2_view3d_map.h"

#define GAME_VA 0x005EB4FCu                  /* nonzero in a game */

int g_gta2_3d_want;

void gta_menu_save(void);

int gta2_view3d_on(void) {
    if (!g_gta2_3d_want) return 0;
    if (getenv("GTA2_SOFTWARE_D3D") || !hle_metal_device()) {
        static int said;
        if (!said) said = 1, fprintf(stderr, "[3d] the software renderer has no 3D view; shown in 2D\n");
        return 0;
    }
    return MEM32(GAME_VA) != 0;
}

void gta2_view3d_toggle(void) {
    g_gta2_3d_want = !g_gta2_3d_want;
    fprintf(stderr, "[3d] %s\n", g_gta2_3d_want ? "on" : "off");
    gta_menu_save();
}

void gta2_view3d_draw_begin(void) { if (!gta2_view3d_on()) return; }
void gta2_view3d_draw_end(void) { if (!gta2_view3d_on()) return; }
void gta2_view3d_sprite(uint32_t spr) { (void)spr; if (!gta2_view3d_on()) return; }
int gta2_view3d_skip_arrows(void) { if (!gta2_view3d_on()) return 0; return 0; }

/* The map the game keeps in memory, [[0x662C08]]: sub_004653C0 (recomp_0011.c, "mov eax, [esi+0x40008]" at
 * 0x004653D6) reads the column words through a POINTER at +0x40008, and (0x004653FA, "mov ecx, [esi+0x4000c]")
 * the 12-byte blocks through a POINTER at +0x4000C: block n is at [+0x4000C] + 12*n. sub_004646A0 stores both
 * (0x0046476F and 0x00464818). The lookup is base[y*256+x] (sub_0042A830: (y<<8)+x, in dwords), then the
 * column's height (byte 0) and offset (byte 1): z >= height or z < offset is air, else the block number is the
 * word at colwords[i + 1 + z - offset]. The pointers are guest addresses; the host address is the guest's
 * through MEM32, as everywhere in this file. Nothing here is copied: v3d_dmap_t looks at the live map. */
int v3d_dmap_from_guest(uint32_t dmap_va, v3d_dmap_t *out) {
    if (!dmap_va || !out) return -1;
    uint32_t cw = MEM32(dmap_va + 0x40008), bl = MEM32(dmap_va + 0x4000C);
    if (!cw || !bl) return -1;
    out->base = (const uint32_t *)(const void *)&MEM32(dmap_va);
    out->ncol = MEM32(dmap_va + 0x40000);
    out->nblocks = MEM32(dmap_va + 0x40004);
    out->colwords = (const uint32_t *)(const void *)&MEM32(cw);
    out->blocks = (const uint8_t *)(const void *)&MEM32(bl);
    out->owned = NULL;
    return 0;
}
