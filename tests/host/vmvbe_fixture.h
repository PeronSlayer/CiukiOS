/* Firmware data model, not vendored BIOS code. Oracle VBox-7.2 at
 * a6196b10ba0443c571be8333d08a077c3e665bb5, BIOS/vbetables-gen.c,
 * vbe.c/vberom.asm and DevVGA.cpp:vgaR3AdjustModeInfo. 32 MiB VRAM,
 * no custom modes or height reduction. See docs/validation/fx-vmvbe.md.
 * SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdint.h>
#include <string.h>
static const struct { unsigned id, width, height, bpp; } vbox_modes[] = {
    {0x100,640,400,8}, {0x101,640,480,8}, {0x102,800,600,4},
    {0x103,800,600,8}, {0x104,1024,768,4}, {0x105,1024,768,8},
    {0x106,1280,1024,4}, {0x107,1280,1024,8},
    {0x10d,320,200,15}, {0x10e,320,200,16}, {0x10f,320,200,24},
    {0x110,640,480,15}, {0x111,640,480,16}, {0x112,640,480,24},
    {0x113,800,600,15}, {0x114,800,600,16}, {0x115,800,600,24},
    {0x116,1024,768,15}, {0x117,1024,768,16}, {0x118,1024,768,24},
    {0x119,1280,1024,15}, {0x11a,1280,1024,16}, {0x11b,1280,1024,24},
    {0x140,320,200,32}, {0x141,640,400,32}, {0x142,640,480,32},
    {0x143,800,600,32}, {0x144,1024,768,32}, {0x145,1280,1024,32},
    {0x146,320,200,8}, {0x147,1600,1200,32},
    {0x148,1152,864,8}, {0x149,1152,864,15}, {0x14a,1152,864,16},
    {0x14b,1152,864,24}, {0x14c,1152,864,32}
};
/* 36 BIOS modes: three planar and 33 packed modes in Ciuki's DOS inventory.
 * These are source-derived records, not a byte capture from a VM run. */
static void vbox_put16(uint8_t *p, unsigned v) { p[0]=(uint8_t)v; p[1]=(uint8_t)(v>>8); }
static void vbox_mode_info(unsigned id, uint8_t p[256])
{
    unsigned n;
    for (n=0; n<sizeof(vbox_modes)/sizeof(vbox_modes[0]); n++) if (vbox_modes[n].id==id) break;
    assert(n<sizeof(vbox_modes)/sizeof(vbox_modes[0]));
    unsigned bpp=vbox_modes[n].bpp, planes=bpp==4 ? 4 : 1;
    unsigned pitch=bpp==4 ? (vbox_modes[n].width+7)/8 : vbox_modes[n].width*((bpp+7)/8);
    memset(p,0,256);
    vbox_put16(p,bpp==4 ? 0x1f : 0x9b); p[2]=7;
    vbox_put16(p+4,64); vbox_put16(p+6,64); vbox_put16(p+8,0xa000);
    /* WinFuncPtr is runtime ROM code; its offset is immaterial here. */
    vbox_put16(p+12,0x1234); vbox_put16(p+14,0xc000);
    vbox_put16(p+16,pitch); vbox_put16(p+18,vbox_modes[n].width); vbox_put16(p+20,vbox_modes[n].height);
    p[22]=8; p[23]=16; p[24]=(uint8_t)planes; p[25]=(uint8_t)bpp;
    p[26]=1; p[27]=bpp==4 ? 3 : bpp==8 ? 4 : 6;
    unsigned pages=(32u<<20)/(vbox_modes[n].height*pitch*planes)-1;
    p[29]=p[53]=(uint8_t)(pages>255 ? 255 : pages);
    if (bpp>8) {
        p[31]=bpp<24 ? 5 : 8; p[32]=bpp==15 ? 10 : bpp==16 ? 11 : 16;
        p[33]=bpp==15 ? 5 : bpp==16 ? 6 : 8; p[34]=bpp<24 ? 5 : 8;
        p[35]=bpp<24 ? 5 : 8; p[37]=bpp==15 ? 1 : bpp==32 ? 8 : 0;
        p[38]=bpp==15 ? 15 : bpp==32 ? 24 : 0; p[39]=bpp==32 ? 2 : 0;
    }
    if (bpp>4) p[43]=0xe0; /* representative PCI BAR, supplied at runtime */
    vbox_put16(p+50,pitch); memcpy(p+54,p+31,8);
}
