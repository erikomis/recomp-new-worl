/*
 * gta2_android_bink.c - GTA2 on Android (docs/android.md), stage 0: the
 * BinkBuffer calls GTA2 makes, for the build with no movie decoder.
 *
 * Android builds win32hle's bink.c without ffmpeg (Bink is stage 1). That
 * variant answers BinkOpen from the .bik's header and ends each movie after
 * two frames, with BinkCopyToBuffer drawing nothing; but its table has only
 * the calls of a game that draws the movie itself. GTA2 also imports
 * BinkSetIOSize and the BinkBuffer family (it has Bink put the picture on
 * its DirectDraw primary), which only the ffmpeg variant answers, so the
 * first movie ended the game: "unimplemented import _BinkSetIOSize@4".
 * The two GTA2-only calls, BinkOpenMiles and BinkGetSummary, are
 * gta2_main.c's.
 *
 * Here the BinkBuffer is real (the BINKBUFFER fields the game reads, and a
 * 32-bit buffer it can lock), as bink.c's ffmpeg variant makes it. With no
 * decoder no frame ever lands in it, so BinkBufferBlit has no picture to
 * put on the screen and leaves it as it is: the same choice as bink.c's
 * BinkCopyToBuffer, where the menu's picture stays where the movie would
 * play. BinkSetIOSize sizes the decoder's reads, and there is no decoder.
 * Registered by SDL_main before the game starts (gta2_android_main.c); no
 * other table has these names in this build.
 */
#include <stdint.h>
#include "win32hle.h"

/* Bink's BINKBUFFER leading fields, then ours. */
typedef struct {
    uint32_t Width, Height, WindowWidth, WindowHeight, SurfaceType, Buffer;
    int32_t BufferPitch;
    uint32_t ClientOffsetX, ClientOffsetY, ScreenWidth, ScreenHeight, ScreenDepth;
    uint32_t pad[48];
    int destx, desty;
} binkbuf_t;

static void k_SetIOSize(void) { RETV(1); }                  /* (size): void; no decoder to size */
/* BinkBufferSetDDPrimary(primary): the picture is for this DirectDraw primary.
 * GTA2 calls it before its buffer exists; with no picture ever blitted there
 * is nothing to route, so it says yes. */
static void k_BufferSetDDPrimary(void) { RET(1, 1); }
static void k_BufferOpen(void) {                            /* (hwnd, width, height, flags) */
    binkbuf_t *b = (binkbuf_t *)hle_alloc(sizeof *b);       /* zeroed; the game reads its fields */
    const uint8_t *px;
    int sw, sh, pitch, bpp;
    b->Width = b->WindowWidth = A32(1), b->Height = b->WindowHeight = A32(2);
    b->SurfaceType = 3;                                     /* BINKSURFACE32 */
    b->BufferPitch = (int32_t)(b->Width * 4);
    b->Buffer = hle_va(hle_alloc((b->Width * b->Height + 1) * 4u));
    if (hle_gdi_window_frame(&px, &sw, &sh, &pitch, &bpp, NULL))
        b->ScreenWidth = (uint32_t)sw, b->ScreenHeight = (uint32_t)sh, b->ScreenDepth = (uint32_t)bpp;
    RETP(b, 4);
}
static void k_BufferClose(void) {
    binkbuf_t *b = (binkbuf_t *)APTR(0);
    if (b) hle_free(hle_ptr(b->Buffer)), hle_free(b);
    RETV(1);
}
static void k_BufferLock(void) { RET(A32(0) != 0, 1); }     /* the buffer is always there to write */
static void k_BufferUnlock(void) { RET(A32(0) != 0, 1); }
static void k_BufferSetOffset(void) {                       /* (buf, x, y) */
    binkbuf_t *b = (binkbuf_t *)APTR(0);
    if (b) b->destx = (int)A32(1), b->desty = (int)A32(2);
    RET(b != 0, 3);
}
static void k_BufferCheckWinPos(void) { RETV(3); }          /* (buf, &x, &y): void; the offset stands */
static void k_BufferBlit(void) { RETV(3); }                 /* (buf, rects, n): void; no frame, see above */

const win32hle_shim gta2_android_bink[] = {
    { "_BinkSetIOSize@4", k_SetIOSize },
    { "_BinkBufferSetDDPrimary@4", k_BufferSetDDPrimary },
    { "_BinkBufferOpen@16", k_BufferOpen }, { "_BinkBufferClose@4", k_BufferClose },
    { "_BinkBufferLock@4", k_BufferLock }, { "_BinkBufferUnlock@4", k_BufferUnlock },
    { "_BinkBufferSetOffset@12", k_BufferSetOffset }, { "_BinkBufferCheckWinPos@12", k_BufferCheckWinPos },
    { "_BinkBufferBlit@12", k_BufferBlit },
    { 0, 0 } };
