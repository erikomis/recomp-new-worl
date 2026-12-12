/* gta_menu.c's GTA1 picture items (Bloom, HUD size, filter and text, Gamma), chosen as the
 * F10 popup would choose them, saved to the ini and read back. The host is
 * stubbed: the popup hands the items and the callback to the test, and the
 * program's path puts gta-macos.ini in a temporary folder. */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <math.h>
#include <SDL2/SDL.h>
#include "win32hle.h"
#include "remaster.h"

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #c); failures++; } } while (0)

remaster_t g_rm;
int (*hle_screen_key_hook)(int, int);
static char g_path[1024], g_ini[1100];
int hle_exe_path(char *out, size_t n) { snprintf(out, n, "%s", g_path); return 1; }
int hle_screen_scale(const char *name) { (void)name; return 1; }
void hle_screen_fullscreen(int on) { (void)on; }
const char *hle_screen_settings(int *bars, int *full) { if (bars) *bars = 0; if (full) *full = 0; return "sharp"; }
static const hle_menu_item_t *g_items;
static int g_n;
static void (*g_chosen)(int);
void hle_screen_menu(const hle_menu_item_t *items, int n, void (*chosen)(int)) { g_items = items, g_n = n, g_chosen = chosen; }
void mixer_mute(int m) { (void)m; }
extern int g_gta2_3d_want;                         /* gta_menu.c's */
SDL_Keymod SDL_GetModState(void) { return KMOD_NONE; }

void gta_menu_start(void), gta_menu_open(void), gta_menu_start_gta2(void);
float gta_menu_bloom(void), gta_menu_gamma(void);
int gta_menu_hud(void), gta_menu_hud_smooth(void), gta_menu_hud_text(void);
void gta_menu_set_bloom(float), gta_menu_set_gamma(float), gta_menu_set_hud(int), gta_menu_set_hud_smooth(int);
void gta_menu_set_hud_text(int);
int gta_menu_gta2_water3d(void);
void gta_menu_gta2_toggle_water3d(void);
int gta_menu_gta2_marks3d(void);
void gta_menu_gta2_toggle_marks3d(void);
const char *gta_menu_gta2_marks3d_dir(char *buf, size_t n);
int gta_menu_gta2_radar(void);
void gta_menu_gta2_toggle_radar(void);

static const hle_menu_item_t *item(const char *label) {
    for (int i = 0; i < g_n; i++) if (!strcmp(g_items[i].label, label)) return &g_items[i];
    return NULL;
}
/* The one sub-item ticked, -1 for none, -2 for more than one. */
static int ticked(const char *label) {
    const hle_menu_item_t *m = item(label);
    int t = -1;
    for (int k = 0; m && k < m->nsub; k++) if (m->sub[k].checked) t = t == -1 ? k : -2;
    return t;
}
static void choose(const char *label, int k) {
    const hle_menu_item_t *m = item(label);
    CHECK(m && k < m->nsub);
    if (m && k < m->nsub) g_chosen(m->sub[k].id);
}
static void ini_is(const char *text) {
    FILE *f = fopen(g_ini, "w");
    if (f) fputs(text, f), fclose(f);
}
/* The ini as it is now, into buf ("" with none). */
static const char *ini_now(char *buf, size_t n) {
    FILE *f = fopen(g_ini, "r");
    size_t k = f ? fread(buf, 1, n - 1, f) : 0;
    if (f) fclose(f);
    buf[k] = 0;
    return buf;
}

int main(void) {
    const char *tmp = getenv("TMPDIR");
    char base[900];
    snprintf(base, sizeof base, "%s/gta_menu_test.XXXXXX", tmp && *tmp ? tmp : "/tmp");
    char *d = mkdtemp(base);
    if (!d) { perror("mkdtemp"); return 1; }
    snprintf(g_path, sizeof g_path, "%s/gta1", d);
    snprintf(g_ini, sizeof g_ini, "%s/gta-macos.ini", d);

    /* Bloom: the picture's with no ini; each item saved and read back */
    gta_menu_start();
    CHECK(gta_menu_bloom() == -1);
    gta_menu_open();
    CHECK(item("Bloom") && item("Bloom")->nsub == 5 && ticked("Bloom") == 0);
    const float bloom[5] = { -1, 0, 0.25f, 0.5f, 1.0f };
    for (int k = 4; k >= 0; k--) {
        choose("Bloom", k);
        CHECK(gta_menu_bloom() == bloom[k] && ticked("Bloom") == k);
        gta_menu_set_bloom(1.5f);
        gta_menu_start();
        CHECK(gta_menu_bloom() == bloom[k]);
    }
    gta_menu_set_bloom(0.7f), g_chosen(0);             /* --bloom's 0.7: saved as a number */
    gta_menu_set_bloom(-1), gta_menu_start();
    CHECK(fabsf(gta_menu_bloom() - 0.7f) < 0.005f);
    gta_menu_open();
    CHECK(ticked("Bloom") == -1);
    ini_is("[present]\nbloom=9\n");
    gta_menu_set_bloom(-1), gta_menu_start();
    CHECK(gta_menu_bloom() == -1);                     /* out of range: left as it was */
    ini_is("[present]\nbloom=Strong\n");
    gta_menu_start();
    CHECK(gta_menu_bloom() == 1.0f);

    /* HUD size: original with no ini; each item saved and read back */
    remove(g_ini);
    gta_menu_set_hud(1), gta_menu_start();
    gta_menu_open();
    CHECK(item("HUD size") && item("HUD size")->nsub == 5 && ticked("HUD size") == 0);
    const int hud[5] = { 1, 0, 2, 3, 4 };
    for (int k = 4; k >= 0; k--) {
        choose("HUD size", k);
        CHECK(gta_menu_hud() == hud[k] && ticked("HUD size") == k);
        gta_menu_set_hud(3), gta_menu_start();
        CHECK(gta_menu_hud() == hud[k]);
    }
    ini_is("[present]\nhud=Auto\n");
    gta_menu_set_hud(1), gta_menu_start();
    CHECK(gta_menu_hud() == 0);
    ini_is("[present]\nhud=7\n");
    gta_menu_set_hud(1), gta_menu_start();
    CHECK(gta_menu_hud() == 1);                        /* not an item: left as it was */

    /* HUD filter: sharp with no ini; smooth chosen, saved and read back */
    remove(g_ini);
    gta_menu_set_hud_smooth(0), gta_menu_start();
    gta_menu_open();
    CHECK(item("HUD filter") && item("HUD filter")->nsub == 2 && ticked("HUD filter") == 0);
    for (int k = 1; k >= 0; k--) {
        choose("HUD filter", k);
        CHECK(gta_menu_hud_smooth() == k && ticked("HUD filter") == k);
        gta_menu_set_hud_smooth(!k), gta_menu_start();
        CHECK(gta_menu_hud_smooth() == k);
    }

    /* HUD text: the game's letters with no ini; HD chosen, saved and read back */
    remove(g_ini);
    gta_menu_set_hud_text(0), gta_menu_start();
    gta_menu_open();
    CHECK(item("HUD text") && item("HUD text")->nsub == 2 && ticked("HUD text") == 0);
    for (int k = 1; k >= 0; k--) {
        choose("HUD text", k);
        CHECK(gta_menu_hud_text() == k && ticked("HUD text") == k);
        gta_menu_set_hud_text(!k), gta_menu_start();
        CHECK(gta_menu_hud_text() == k);
    }
    ini_is("[present]\nhudtext=HD\n");
    gta_menu_set_hud_text(0), gta_menu_start();
    CHECK(gta_menu_hud_text() == 1);
    ini_is("[present]\nhudtext=big\n");
    gta_menu_set_hud_text(1), gta_menu_start();
    CHECK(gta_menu_hud_text() == 0);                   /* not "hd": the game's letters */

    /* Gamma: 1.0 with no ini; each item saved and read back */
    remove(g_ini);
    gta_menu_set_gamma(1), gta_menu_start();
    gta_menu_open();
    CHECK(item("Gamma") && item("Gamma")->nsub == 5 && ticked("Gamma") == 0);
    const float gamma[5] = { 1.0f, 1.2f, 1.4f, 1.6f, 0.8f };
    for (int k = 4; k >= 0; k--) {
        choose("Gamma", k);
        CHECK(gta_menu_gamma() == gamma[k] && ticked("Gamma") == k);
        gta_menu_set_gamma(2.5f), gta_menu_start();
        CHECK(fabsf(gta_menu_gamma() - gamma[k]) < 0.005f);
    }
    gta_menu_set_gamma(2.2f), g_chosen(0);             /* --gamma's 2.2: kept as a number */
    gta_menu_set_gamma(1), gta_menu_start();
    CHECK(fabsf(gta_menu_gamma() - 2.2f) < 0.005f);
    gta_menu_open();
    CHECK(ticked("Gamma") == -1);
    ini_is("[present]\ngamma=9\n");
    gta_menu_set_gamma(1), gta_menu_start();
    CHECK(gta_menu_gamma() == 1.0f);                   /* out of range: left as it was */

    /* GTA2 in 3D: the GTA2 menu has "3D view" Off/On; On is saved as [game] mode3d=on and read back; GTA1 has none */
    remove(g_ini);
    g_gta2_3d_want = 0;
    gta_menu_start(), gta_menu_open();
    CHECK(!item("3D view"));                           /* GTA1's menu */
    CHECK(!item("3D water"));
    CHECK(!item("3D markers"));
    CHECK(!item("Radar"));
    CHECK(gta_menu_gta2_radar() == 0);                 /* not GTA2: no radar */
    gta_menu_start_gta2();
    snprintf(g_ini, sizeof g_ini, "%s/gta2-macos.ini", d);
    remove(g_ini);
    gta_menu_open();
    CHECK(item("3D view") && item("3D view")->nsub == 2 && ticked("3D view") == 0);
    choose("3D view", 1);
    CHECK(g_gta2_3d_want == 1 && ticked("3D view") == 1);
    ini_is("[game]\nmode3d=on\n");
    g_gta2_3d_want = 0, gta_menu_start_gta2();
    CHECK(g_gta2_3d_want == 1);                        /* read back from the ini */
    choose("3D view", 0);
    CHECK(g_gta2_3d_want == 0);
    g_gta2_3d_want = 1, gta_menu_start_gta2();
    CHECK(g_gta2_3d_want == 0);                        /* mode3d=off */
    remove(g_ini);

    /* GTA2 in 3D's water: "3D water" GTA III / Tiles, GTA III ticked with no ini; Tiles saved as [game] water3d=tiles and
     * read back as the game starts again; a bad value is GTA III; the key script's toggle flips it and saves */
    gta_menu_start_gta2(), gta_menu_open();
    CHECK(gta_menu_gta2_water3d() == 1);
    CHECK(item("3D water") && item("3D water")->nsub == 2 && ticked("3D water") == 0);
    CHECK(item("3D water") && !strcmp(item("3D water")->sub[0].label, "GTA III") && !strcmp(item("3D water")->sub[1].label, "Tiles"));
    choose("3D water", 1);
    CHECK(gta_menu_gta2_water3d() == 0 && ticked("3D water") == 1);
    char saved[4096];
    CHECK(strstr(ini_now(saved, sizeof saved), "water3d=tiles\n") != NULL);
    choose("3D water", 0);                             /* back to GTA III in memory and in the ini */
    CHECK(gta_menu_gta2_water3d() == 1 && ticked("3D water") == 0);
    ini_is(saved), gta_menu_start_gta2();
    CHECK(gta_menu_gta2_water3d() == 0);               /* water3d=tiles read back */
    ini_is("[game]\nwater3d=sea\n"), gta_menu_start_gta2();
    CHECK(gta_menu_gta2_water3d() == 1);               /* not gta3 or tiles: GTA III, said */
    gta_menu_gta2_toggle_water3d();
    CHECK(gta_menu_gta2_water3d() == 0 && strstr(ini_now(saved, sizeof saved), "water3d=tiles\n") != NULL);
    gta_menu_gta2_toggle_water3d();
    CHECK(gta_menu_gta2_water3d() == 1 && strstr(ini_now(saved, sizeof saved), "water3d=gta3\n") != NULL);
    remove(g_ini);

    /* GTA2 in 3D's markers: "3D markers" GTA III models / Simple, right after "3D objects", GTA III ticked with no ini;
     * Simple saved as [game] marks3d=simple and read back; a bad value is GTA III; the key script's toggle flips it and
     * saves; the folder gta3-marks beside the ini, or [game] marks3d_dir (relative to the ini's folder, or absolute) */
    gta_menu_start_gta2(), gta_menu_open();
    CHECK(gta_menu_gta2_marks3d() == 1);
    CHECK(item("3D markers") && item("3D markers")->nsub == 2 && ticked("3D markers") == 0);
    CHECK(item("3D markers") && !strcmp(item("3D markers")->sub[0].label, "GTA III models")
          && !strcmp(item("3D markers")->sub[1].label, "Simple"));
    CHECK(item("3D objects") && item("3D markers") == item("3D objects") + 1);
    choose("3D markers", 1);
    CHECK(gta_menu_gta2_marks3d() == 0 && ticked("3D markers") == 1);
    CHECK(strstr(ini_now(saved, sizeof saved), "marks3d=simple\n") != NULL);
    choose("3D markers", 0);
    CHECK(gta_menu_gta2_marks3d() == 1 && ticked("3D markers") == 0);
    ini_is(saved), gta_menu_start_gta2();
    CHECK(gta_menu_gta2_marks3d() == 0);               /* marks3d=simple read back */
    ini_is("[game]\nmarks3d=fancy\n"), gta_menu_start_gta2();
    CHECK(gta_menu_gta2_marks3d() == 1);               /* not gta3 or simple: GTA III, said */
    gta_menu_gta2_toggle_marks3d();
    CHECK(gta_menu_gta2_marks3d() == 0 && strstr(ini_now(saved, sizeof saved), "marks3d=simple\n") != NULL);
    gta_menu_gta2_toggle_marks3d();
    CHECK(gta_menu_gta2_marks3d() == 1 && strstr(ini_now(saved, sizeof saved), "marks3d=gta3\n") != NULL);
    {   char want[1200], got[1200];
        snprintf(want, sizeof want, "%s/gta3-marks", d);
        CHECK(gta_menu_gta2_marks3d_dir(got, sizeof got) && !strcmp(got, want));
        ini_is("[game]\nmarks3d_dir=cache/m\n"), gta_menu_start_gta2();
        snprintf(want, sizeof want, "%s/cache/m", d);
        CHECK(gta_menu_gta2_marks3d_dir(got, sizeof got) && !strcmp(got, want));
        ini_is("[game]\nmarks3d_dir=/tmp/m\n"), gta_menu_start_gta2();
        CHECK(gta_menu_gta2_marks3d_dir(got, sizeof got) && !strcmp(got, "/tmp/m")); }
    remove(g_ini);

    /* GTA2 in 3D's radar: "Radar" GTA III / Off, right after "3D markers", GTA III ticked with no ini; Off saved as
     * [game] radar=off and read back; a bad value is GTA III; the key script's toggle flips it and saves */
    gta_menu_start_gta2(), gta_menu_open();
    CHECK(gta_menu_gta2_radar() == 1);
    CHECK(item("Radar") && item("Radar")->nsub == 2 && ticked("Radar") == 0);
    CHECK(item("Radar") && !strcmp(item("Radar")->sub[0].label, "GTA III") && !strcmp(item("Radar")->sub[1].label, "Off"));
    CHECK(item("3D markers") && item("Radar") == item("3D markers") + 1);
    choose("Radar", 1);
    CHECK(gta_menu_gta2_radar() == 0 && ticked("Radar") == 1);
    CHECK(strstr(ini_now(saved, sizeof saved), "radar=off\n") != NULL);
    choose("Radar", 0);
    CHECK(gta_menu_gta2_radar() == 1 && ticked("Radar") == 0);
    CHECK(strstr(ini_now(saved, sizeof saved), "radar=gta3\n") != NULL);
    ini_is("[game]\nradar=off\n"), gta_menu_start_gta2();
    CHECK(gta_menu_gta2_radar() == 0);                 /* radar=off read back */
    ini_is("[game]\nradar=round\n"), gta_menu_start_gta2();
    CHECK(gta_menu_gta2_radar() == 1);                 /* not gta3 or off: GTA III, said */
    gta_menu_gta2_toggle_radar();
    CHECK(gta_menu_gta2_radar() == 0 && strstr(ini_now(saved, sizeof saved), "radar=off\n") != NULL);
    gta_menu_gta2_toggle_radar();
    CHECK(gta_menu_gta2_radar() == 1 && strstr(ini_now(saved, sizeof saved), "radar=gta3\n") != NULL);
    remove(g_ini);

    remove(g_ini);
    rmdir(d);
    if (failures) { fprintf(stderr, "%d failures\n", failures); return 1; }
    printf("gta_menu: Bloom, HUD size, HUD filter, HUD text, Gamma, GTA2 3D view, 3D water, 3D markers and Radar chosen, saved and read back\n");
    return 0;
}
