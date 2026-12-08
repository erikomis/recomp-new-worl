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
