/* Shared vgaHWInit: upstream computation, bounded stack records.
 * SPDX-License-Identifier: MIT */
#if __STDC_HOSTED__
#include <string.h>
#else
#include <ciuki/kernel.h>
#endif
#define XDDX_SAVAGE_PORT 1
#include "include/xserver.h"
#define VGAHWPTR(s) ((s)->vga)
#define vgaHWGetHWRec(s) ((s)->vga!=NULL)
#define BIT_PLANE 3
#define WHITE_VALUE 63
#define BLACK_VALUE 0
#define OVERSCAN 17
#define OVERSCAN_VALUE 0
#define KGA_FIX_OVERSCAN 1
#define KGA_ENABLE_ON_ZERO 2
#define KGA_BE_TOT_DEC 4
#define xf86GetFlipPixels() FALSE
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wsign-compare"
#include "../../../../../third_party/xorg-server-headers/ciuki/vga_mode.inc"
#pragma GCC diagnostic pop
void xddx_vga_mode(const struct xddx_crtc_mode *mode,unsigned bpp,unsigned pitch,struct xddx_vga *out)
{
    vgaHWRec h={0};
    ScrnInfoRec screen={.vga=&h,.depth=bpp==32?24:(int)bpp,.bitsPerPixel=(int)bpp,
        .displayWidth=(int)(pitch/(bpp/8))};
    DisplayModeRec m=*mode;
    (void)vgaHWInit(&screen,&m);*out=h.ModeReg;
}
