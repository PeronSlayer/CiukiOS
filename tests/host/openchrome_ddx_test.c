/* OpenChrome's actual EXA H2/H6 callbacks and PCI flush on a register model.
 * This exercises upstream sequences, not runtime-owner admission.
 * SPDX-License-Identifier: MIT */
#include "config.h"
#undef malloc
#undef calloc
#undef realloc
#undef free
#include "via_driver.h"
#include "xddx.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static ScrnInfoRec scrn;
static ScreenRec screen;
static VIARec via;
static CARD32 command[256];
static struct { uint32_t reg, value; } trace[256];
static unsigned writes, reads;
static int h6;
static const unsigned char aperture[4096];
static struct xddx port;
struct xddx *xddx_current=&port;
void xddx_wait_begin(void) {}
static uint64_t now(void *ctx) { (void)ctx;static uint64_t n;return ++n; }
static int physical_read(void *ctx,uint64_t at,unsigned width,uint32_t *value)
{ (void)ctx;*value=xddx_mmio_read(aperture,(unsigned long)at,width);return 0; }
static int physical_write(void *ctx,uint64_t at,unsigned width,uint32_t value)
{ (void)ctx;xddx_mmio_write((void *)aperture,(unsigned long)at,width,value);return 0; }
static const struct xddx_services services={.now_us=now,.physical_read=physical_read,.physical_write=physical_write};
static const struct xddx_driver driver={0};

extern void viaFlushPCI(ViaCommandBuffer *);
static ScrnInfoPtr screens[MAXSCREENS];
ScrnInfoPtr *xf86Screens = screens;
unsigned long exaGetPixmapOffset(PixmapPtr p) { (void)p; return 0x1000; }
unsigned long exaGetPixmapPitch(PixmapPtr p) { return (unsigned long)p->devKind; }
void xf86DrvMsg(int i, MessageType t, const char *f, ...) { (void)i; (void)t; (void)f; }
void ErrorF(const char *f, ...) { (void)f; }
CARD32 xddx_mmio_read(const void *base, unsigned long offset, unsigned width)
{
    assert(base == aperture && offset == 0x400 && width == 32);
    reads++;
    return 0x20000; /* idle, virtual queue empty (VIA_REG_STATUS) */
}
void xddx_mmio_write(void *base, unsigned long offset, unsigned width, CARD32 value)
{
    assert(base == aperture && width == 32 && offset < sizeof(aperture));
    assert(writes < sizeof(trace) / sizeof(trace[0]));
    trace[writes].reg = (uint32_t)offset;
    trace[writes++].value = value;
}
static void reset(unsigned bpp, PixmapPtr pix)
{
    memset(&via, 0, sizeof(via));
    memset(&scrn, 0, sizeof(scrn));
    memset(pix, 0, sizeof(*pix));
    memset(&port,0,sizeof(port));port.sv=&services;port.driver=&driver;port.state=XDDX_ACTIVE;
    xf86Screens[0] = &scrn;
    scrn.driverPrivate = &via;
    scrn.pScreen = &screen;
    via.Chipset = h6 ? VIA_VX800 : VIA_CLE266;
    via.MapBase = (unsigned char *)aperture;
    via.cb.pScrn = &scrn;
    via.cb.buf = command;
    via.cb.bufSize = sizeof(command) / sizeof(command[0]);
    via.cb.flushFunc = viaFlushPCI;
    pix->drawable.pScreen = &screen;
    pix->drawable.bitsPerPixel = (unsigned char)bpp;
    pix->drawable.depth = (unsigned char)(bpp == 32 ? 24 : bpp);
    pix->devKind = 640 * (int)bpp / 8;
    writes = reads = 0;
}
static void eq(unsigned i, uint32_t reg, uint32_t value)
{
    assert(i < writes && trace[i].reg == reg && trace[i].value == value);
}
static Bool prepare_solid(PixmapPtr p, int alu, Pixel mask, Pixel fg)
{
    return h6 ? viaExaPrepareSolid_H6(p, alu, mask, fg) : viaExaPrepareSolid_H2(p, alu, mask, fg);
}
static void solid(PixmapPtr p, int x1, int y1, int x2, int y2)
{
    if (h6) viaExaSolid_H6(p, x1, y1, x2, y2);
    else viaExaSolid_H2(p, x1, y1, x2, y2);
}
static Bool prepare_copy(PixmapPtr src, PixmapPtr dst, int xd, int yd, int alu, Pixel mask)
{
    return h6 ? viaExaPrepareCopy_H6(src, dst, xd, yd, alu, mask) : viaExaPrepareCopy_H2(src, dst, xd, yd, alu, mask);
}
static void copy_rect(PixmapPtr p, int sx, int sy, int dx, int dy, int w, int h)
{
    if (h6) viaExaCopy_H6(p, sx, sy, dx, dy, w, h);
    else viaExaCopy_H2(p, sx, sy, dx, dy, w, h);
}
static void fill(unsigned bpp)
{
    PixmapRec pix;
    reset(bpp, &pix);
    if (bpp == 32) {
        /* Preserve the release's refusal of a depth-24 Solid: its Prepare
         * uses drawable.depth whereas PrepareCopy uses bitsPerPixel. */
        assert(!prepare_solid(&pix, GXcopy, 0xffffffffu, 0x123456));
        assert(!writes && !via.cb.pos);
        return;
    }
    assert(prepare_solid(&pix, GXcopy, 0xffffffffu, 0x1234));
    solid(&pix, 2, 3, 12, 8);
    assert(writes == 8 && reads && via.cb.pos == 0);
    eq(0, h6 ? 0x48 : 0x2c, 0); /* transparency off */
    eq(1, 0x04, bpp == 16 ? 0x100 : 0);
    eq(2, h6 ? 0x14 : 0x34, 0x200); /* destination in units of eight bytes */
    eq(3, h6 ? 0x08 : 0x38, (h6 ? 0 : 0x80000000u) | ((uint32_t)pix.devKind / 8u << 16));
    eq(4, h6 ? 0x10 : 0x0c, 0x00030002);
    eq(5, h6 ? 0x0c : 0x10, 0x00040009);
    eq(6, h6 ? 0x58 : 0x18, 0x1234);
    eq(7, 0x00, 0xf0002001); /* pattern-copy ROP, fixed color, BLT */
}
static void copy_sequence(unsigned bpp, int reverse)
{
    /* Unlike a fill, a copy emits nine writes: key, mode, src/dst base,
     * pitches, src/dst position, dimensions, command. */
    PixmapRec pix;
    reset(bpp, &pix);
    assert(prepare_copy(&pix, &pix, reverse ? -1 : 1, reverse ? -1 : 1,
                               GXcopy, 0xffffffffu));
    copy_rect(&pix, 2, 3, 12, 13, 10, 5);
    assert(writes == 9 && reads && via.cb.pos == 0);
    eq(0, h6 ? 0x48 : 0x2c, 0);
    eq(1, 0x04, bpp == 32 ? 0x300 : bpp == 16 ? 0x100 : 0);
    eq(2, h6 ? 0x1c : 0x30, 0x200);
    eq(3, h6 ? 0x14 : 0x34, 0x200);
    uint32_t pitch = (uint32_t)pix.devKind / 8u;
    eq(4, h6 ? 0x08 : 0x38, (h6 ? 0 : 0x80000000u) | pitch << 16 | pitch);
    eq(5, h6 ? 0x18 : 0x08, reverse ? 0x0007000b : 0x00030002);
    eq(6, h6 ? 0x10 : 0x0c, reverse ? 0x00110015 : 0x000d000c);
    eq(7, h6 ? 0x0c : 0x10, 0x00040009);
    eq(8, 0x00, 0xcc000001u | (reverse ? 0xc000u : 0));
}
static void refusals(void)
{
    PixmapRec pix, other;
    reset(16, &pix);
    pix.devKind++;
    assert(!prepare_solid(&pix, GXcopy, 0xffff, 0x12));
    assert(!writes && !via.cb.pos);
    reset(16, &pix);
    other = pix;
    other.drawable.bitsPerPixel = 32;
    assert(!prepare_copy(&other, &pix, 1, 1, GXcopy, 0xffff));
    assert(!writes && !via.cb.pos);
    reset(8, &pix);
    assert(!prepare_solid(&pix, GXcopy, 0x7f, 0x12));
    assert(!writes && !via.cb.pos);
}
static void portable_copy(void)
{
    PixmapRec pix;
    reset(16, &pix);
    vidCopyFunc f = viaVidCopyInit("host", &screen);
    unsigned char src[48], dst[96], expected[96];
    for (unsigned i = 0; i < sizeof(src); i++) src[i] = (unsigned char)(i + 1);
    memset(dst, 0xa5, sizeof(dst));
    memset(expected, 0xa5, sizeof(expected));
    /* Four Y rows of eight bytes, then four chroma rows of four. */
    for (unsigned y = 0; y < 4; y++) memcpy(expected + y * 16, src + y * 8, 8);
    for (unsigned y = 0; y < 4; y++) memcpy(expected + 64 + y * 8, src + 32 + y * 4, 4);
    f(dst, src, 16, 8, 4, 0);
    assert(memcmp(dst, expected, sizeof(dst)) == 0);
    memset(dst, 0, sizeof(dst));
    f(dst, src, 8, 8, 4, 0);
    assert(memcmp(dst, src, 48) == 0);
}
static void marker_destination(void)
{
    PixmapRec pix;
    reset(32,&pix);
    via.markerOffset=0x180000;
    via.agpDMA=TRUE;
    const CARD32 old[]={0,7,0x7ffffffe,0x7fffffff};
    for(unsigned n=0;n<sizeof(old)/sizeof(*old);n++) {
        via.curMarker=old[n];writes=reads=0;
        CARD32 want=(old[n]+1)&0x7fffffffu;
        int marker=h6?viaAccelMarkSync_H6(&screen):viaAccelMarkSync_H2(&screen);
        assert((CARD32)marker==want && writes==8 && reads);
        eq(0,h6?0x48:0x2c,0);eq(1,0x04,0x300);
        eq(2,h6?0x14:0x34,(h6?want:via.markerOffset)>>3);
        eq(3,h6?0x08:0x38,h6?0:0x80000000u);
        eq(4,h6?0x10:0x0c,0);eq(5,h6?0x0c:0x10,0);
        eq(6,h6?0x58:0x18,want);eq(7,0x00,0xf0002001u);
        /* Qualify the actual destination, rather than writing markerBuf
         * from the fixture's clock. H6 addresses curMarker rounded down
         * to eight bytes, never this BO. This is negative evidence; no
         * AGP completion or corrected hardware sequence is claimed. */
        if(h6)assert((trace[2].value<<3)!=via.markerOffset);
        else assert((trace[2].value<<3)==via.markerOffset);
        assert(!port.fault);
    }
    via.agpDMA=FALSE;writes=0;
    if(h6)(void)viaAccelMarkSync_H6(&screen);else(void)viaAccelMarkSync_H2(&screen);
    assert(!writes && !via.cb.pos);
}
int main(void)
{
    for (h6 = 0; h6 < 2; h6++) {
        fill(8); fill(16); fill(32);
        for (unsigned bpp = 8; bpp <= 32; bpp *= 2) {
            copy_sequence(bpp, 0); copy_sequence(bpp, 1);
        }
        refusals();
        marker_destination();
    }
    portable_copy();
    puts("OpenChrome upstream EXA H2/H6 register sequences and portable copy: PASS");
    puts("OpenChrome original AGP marker stream: H2 targets marker BO; H6 targets rounded marker value across wrap -- H6 AGP qualification REFUSED");
    return 0;
}
