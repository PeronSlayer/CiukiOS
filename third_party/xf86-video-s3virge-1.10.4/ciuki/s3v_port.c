/* The S3 ViRGE DDX as an instance of the shared X server service layer
 * (src/kernel/drivers/video/xddx). SPDX-License-Identifier: MIT
 *
 * Only what is specific to xf86-video-s3virge 1.10.4: the driver record, the
 * status registers its wait loops poll, the limits its PreInit and ValidMode
 * set, the records its ScreenInit leaves to the server, and its state
 * report. No register programming. */
#include "xddx.h"
#include "s3v.h"
#include "s3v_port.h"

#define EINVAL_ 22
#define EIO_ 5
#define EOPNOTSUPP_ 95

extern DriverRec S3VIRGE;

int s3v_port_mode_valid(uint16_t device, const struct xddx_layout *l, const struct xddx_mode *m, unsigned vram_kb)
{
    if (!l || !m) return -EINVAL_;
    unsigned bytes = (l->bpp + 7) / 8;
    if ((l->bpp != 8 && l->bpp != 16 && l->bpp != 24 && l->bpp != 32) ||
        (l->depth != 8 && l->depth != 15 && l->depth != 16 && l->depth != 24) ||
        (l->depth == 8) != (l->bpp == 8) || ((l->depth == 15 || l->depth == 16) && l->bpp != 16) ||
        (l->depth == 24 && l->bpp < 24)) return -EINVAL_;
    /* S3VPreInit: xf86ValidateModes pitch 256..2048, height <= 2048; the
     * depth-24 virtual width clamp; S3VValidMode's 4095-byte line. */
    if (l->pitch_pixels < 256 || l->pitch_pixels > 2048 || m->width > l->pitch_pixels) return -EINVAL_;
    if (l->depth == 24 && bytes * l->pitch_pixels > 4095) return -EINVAL_;
    /* S3VModeInit programs the scanline offset in 8-byte units (CR13/CR51). */
    if ((bytes * l->pitch_pixels) & 7) return -EINVAL_;
    if (bytes * m->width > 4095 || m->height > 2048) return -EINVAL_;
    if (vram_kb && (uint64_t)l->pitch_pixels * bytes * m->height > (uint64_t)vram_kb * 1024) return -EINVAL_;
    /* clockRanges 10..270 MHz (440 on the VX); maxHValue/maxVValue 2048. */
    return xddx_default_mode(m, 10000, device == 0x883d ? 440000 : 270000, 2048, 2048) ? 0 : -EINVAL_;
}

/* What xf86xv would free at the end of a generation, and the driver's
 * pointers to records the server freed. S3VCloseScreen frees its XAA record
 * and DGA modes itself; a failed ScreenInit does not. */
static void generation_end(ScrnInfoPtr scrn, bool failed_start)
{
    S3VPtr ps3v = S3VPTR(scrn);
    if (failed_start) {
        if (ps3v->AccelInfoRec) { XAADestroyInfoRec(ps3v->AccelInfoRec); ps3v->AccelInfoRec = NULL; }
        xfree(ps3v->DGAModes); ps3v->DGAModes = NULL;
    }
    ps3v->CursorInfoRec = NULL; /* freed by the server */
    xfree(ps3v->adaptor); ps3v->adaptor = NULL;
    xfree(ps3v->portPrivate); ps3v->portPrivate = NULL;
    VGAHWPTR(scrn)->Base = NULL; /* S3VUnmapMem skips it once the VT is left */
    ps3v->PrimaryVidMapped = FALSE;
}
static int last_row(ScrnInfoPtr scrn) { return S3VPTR(scrn)->ScissB; }
/* s3v_macros.h / regs3v.h wait loops: SUBSYS_STAT_REG (S3VWaitFifoMain,
 * S3VWaitFifoGX2, WAITIDLE, WaitIdleEmpty, WaitQueue, WaitIdle: the value
 * that ends each is 2000F000h), ADV_FUNC_CNTR (S3VWaitCmdGX2: 16 << 6), and
 * VGA input status 1 through the MMIO VGA window (VerticalRetraceWait). */
static const struct xddx_wait waits[] = {
    {0x8504, 32, true, 0x2000f000u, 0, 0},
    {0x850c, 32, true, 16u << 6, 0, 0},
    {0x83da, 8, false, 0, 0x08, 0},
    {0x83ba, 8, false, 0, 0x08, 0},
};
static const struct xddx_driver driver = {
    &S3VIRGE, waits, sizeof(waits) / sizeof(*waits), s3v_port_mode_valid, generation_end, last_row,
    NULL /* scanout_kept: ViRGE programs its shell mode (xddx.md amendment 2026-11-20) */,
    NULL /* hooks: every server hook keeps its default (xddx.h struct xddx_hooks) */
};
int s3v_port_open(const struct xddx_pci *pci, const struct xddx_services *sv,
                  const struct xddx_option *options, unsigned count, struct xddx **out)
{
    if (!pci) return -EINVAL_;
    struct xddx_pci with = *pci;
    with.bar[0] = pci->bar0;
    with.bar_bytes[0] = 0x4000000; /* 64 MiB: 16 MiB linear + new MMIO, both endians */
    return xddx_open(&driver, &with, sv, options, count, out);
}
void s3v_port_destroy(struct xddx *p) { xddx_destroy(p); }
const char *s3v_port_fault(const struct xddx *p) { return xddx_fault(p); }
void s3v_port_fault_clear(struct xddx *p) { xddx_fault_clear(p); }
int s3v_port_enter(struct xddx *p, const struct xddx_layout *l, const struct xddx_mode *m) { return xddx_enter(p, l, m); }
int s3v_port_leave(struct xddx *p) { return xddx_leave(p); }
int s3v_port_close(struct xddx *p) { return xddx_close(p); }
int s3v_port_sync(struct xddx *p) { return xddx_sync(p); }
int s3v_port_restore2d(struct xddx *p)
{
    if (!p || p != xddx_current || p->state != XDDX_ACTIVE || !p->current ||
        !p->current->open || !p->current->scrn || !p->current->scrn->driverPrivate)
        return -EINVAL_;
    if (p->pci.device != 0x5631 || !p->current->xaa || p->current->exa ||
        S3VPTR(p->current->scrn)->AccelInfoRec != p->current->xaa) return -95;
    if (p->fault || p->engine_timeouts) return -5;
    xddx_wait_begin();
    /* The original normal reset restores stride, bases, clipping and mono
     * pattern state. It is not used as a DMA retirement proof. */
    S3VGEReset(p->current->scrn, 0, __LINE__, __FILE__);
    if (p->fault || p->engine_timeouts) return -5;
    /* S3VEngineReset's software base cache must match the reset registers.
     * A prior tall 2D blit may have selected a nonzero 2048-row window. */
    S3VPTR(p->current->scrn)->SrcBaseY = 0;
    S3VPTR(p->current->scrn)->DestBaseY = 0;
    return 0;
}
/* Once a seed changed VRAM a later refusal is a failed submitted operation,
 * never permission to replay the rectangle through a software fallback. */
static int seeded_error(struct xddx *p,int e)
{
    if(e == -EINVAL_ || e == -EOPNOTSUPP_) {
        if(!p->fault)p->fault="seeded_fill_refused";
        return -EIO_;
    }
    return e;
}
int s3v_port_fill(struct xddx *p, int x, int y, int w, int h, uint32_t pixel)
{
    int e=xddx_fill(p,x,y,w,h,pixel);
    if(e != -EOPNOTSUPP_)return e;
    struct xddx_screen *s=p ? p->current : NULL;
    if(!s || !s->scrn || !s->scrn->driverPrivate || !s->xaa ||
       !S3_TRIO_3D_SERIES(S3VPTR(s->scrn)->Chipset) ||
       !s->xaa->SetupForImageWrite || !s->xaa->SubsequentImageWriteRect ||
       !s->xaa->SetupForScreenToScreenCopy || !s->xaa->SubsequentScreenToScreenCopy ||
       (s->xaa->ImageWriteFlags & GXCOPY_ONLY) ||
       (s->layout.bpp != 8 && s->layout.bpp != 16 && s->layout.bpp != 24))return e;
    /* S3VAccelInit deliberately withholds Trio3D solid fills and declares
     * ImageWrite NO_GXCOPY and ROP_NEEDS_SOURCE. GXand with zero then
     * GXxor with the color establish one native pixel while both consuming
     * a source; no CPU framebuffer mapping is needed. Each
     * image is one dword-padded native pixel, independent of rectangle area.
     * xddx_fill already validated the complete positive, admitted rectangle. */
    uint32_t zero=0,native=pixel & (s->layout.bpp == 8 ? 0xffu : s->layout.bpp == 16 ? 0xffffu : 0xffffffu);
    e=xddx_image(p,x,y,1,1,&zero,sizeof(zero),GXand);
    if(e)return e;
    e=xddx_image(p,x,y,1,1,&native,sizeof(native),GXxor);
    if(e)return seeded_error(p,e);
    /* Grow a completed prefix with disjoint source/destination rectangles;
     * the synchronized upstream copy completes before the next prefix use.
     * Each addition stays <= the validated width/height, avoiding overflow. */
    for(int done=1;done<w;) {
        int n=done < w-done ? done : w-done;
        e=xddx_copy(p,x,y,x+done,y,n,1);
        if(e)return seeded_error(p,e);
        done+=n;
    }
    for(int done=1;done<h;) {
        int n=done < h-done ? done : h-done;
        e=xddx_copy(p,x,y,x,y+done,w,n);
        if(e)return seeded_error(p,e);
        done+=n;
    }
    return 0;
}
int s3v_port_copy(struct xddx *p, int sx, int sy, int dx, int dy, int w, int h) { return xddx_copy(p, sx, sy, dx, dy, w, h); }
int s3v_port_pattern(struct xddx *p, int x, int y, int w, int h, const uint8_t pattern[8], uint32_t fg, uint32_t bg) { return xddx_pattern(p, x, y, w, h, pattern, fg, bg); }
int s3v_port_expand(struct xddx *p, int x, int y, int w, int h, const uint8_t *bits, unsigned stride, uint32_t fg, uint32_t bg) { return xddx_expand(p, x, y, w, h, bits, stride, fg, bg); }
int s3v_port_image(struct xddx *p, int x, int y, int w, int h, const void *rows, unsigned stride, int rop) { return xddx_image(p, x, y, w, h, rows, stride, rop); }
int s3v_port_cursor_image(struct xddx *p, const uint8_t source[64 * 8], const uint8_t mask[64 * 8]) { return xddx_cursor_image(p, source, mask); }
int s3v_port_cursor_colors(struct xddx *p, uint32_t bg, uint32_t fg) { return xddx_cursor_colors(p, bg, fg); }
int s3v_port_cursor_move(struct xddx *p, int x, int y) { return xddx_cursor_move(p, x, y); }
int s3v_port_cursor_show(struct xddx *p, bool show) { return xddx_cursor_show(p, show); }
int s3v_port_dpms(struct xddx *p, int mode) { return xddx_dpms(p, mode); }
int s3v_port_blank(struct xddx *p, bool blank) { return xddx_blank(p, blank); }
int s3v_port_palette(struct xddx *p, unsigned first, unsigned count, const uint8_t *rgb) { return xddx_palette(p, first, count, rgb); }
void s3v_port_info(const struct xddx *p, struct s3v_info *out)
{
    if (!out) return;
    unsigned char *raw = (unsigned char *)out;
    for (size_t i = 0; i < sizeof(*out); i++) raw[i] = 0;
    if (!p) return;
    out->state = p->state;
    out->chipset = p->pci.device;
    out->engine_timeouts = p->engine_timeouts;
    out->retrace_timeouts = p->retrace_timeouts;
    out->messages = p->messages;
    const struct xddx_screen *s = p->current;
    if (!s || !s->scrn || !s->scrn->driverPrivate) return;
    S3VPtr ps3v = S3VPTR(s->scrn);
    out->video_ram_kb = (unsigned)ps3v->videoRamKbytes;
    out->bpp = s->layout.bpp; out->depth = s->layout.depth;
    out->pitch_bytes = (unsigned)s->scrn->displayWidth * ((s->layout.bpp + 7) / 8);
    out->cursor_offset = ps3v->FBCursorOffset;
    out->streams = ps3v->NeedSTREAMS != 0;
    if (p->state == XDDX_ACTIVE && s->scrn->currentMode) {
        out->width = p->mode.width; out->height = p->mode.height; out->refresh = p->mode.refresh;
        out->clock_khz = (unsigned)s->scrn->currentMode->Clock;
    }
    if (!s->open) return;
    out->accel = s->xaa != NULL;
    out->solid_fill = s->xaa && s->xaa->SetupForSolidFill && s->xaa->SubsequentSolidFillRect;
    out->pattern_fill = s->xaa && s->xaa->SetupForMono8x8PatternFill && s->xaa->SubsequentMono8x8PatternFillRect;
    out->color_expand = s->xaa && s->xaa->SetupForCPUToScreenColorExpandFill && s->xaa->SubsequentCPUToScreenColorExpandFill;
    out->image_write = s->xaa && s->xaa->SetupForImageWrite && s->xaa->SubsequentImageWriteRect;
    out->hw_cursor = s->cursor != NULL;
    out->scissor_bottom = (unsigned)ps3v->ScissB;
}

int s3v_port_resident_rows(struct xddx *p, unsigned rows)
{ return xddx_resident_rows(p, rows); }
int s3v_port_adjust_frame(struct xddx *p, unsigned row)
{ return xddx_adjust_frame(p, row); }
int s3v_port_wait_vblank(struct xddx *p)
{ return xddx_wait_vblank(p); }
/* Address bits from the upstream AdjustFrame above. The fatal path cannot
 * call that entry point: it may poll retrace or move a cursor. Direct owner
 * services bypass the ordinary DDX fault latch and preserve unrelated bits. */
void s3v_port_home(struct xddx *p)
{
    if (!p || !p->current || !p->sv) return;
    const struct xddx_services *sv = p->sv;
    uint16_t cr = (sv->port_in(sv->ctx, 0x3cc) & 1) ? 0x3d4 : 0x3b4;
    uint8_t previous = sv->port_in(sv->ctx, cr);
    sv->port_out(sv->ctx, cr, 0x0c); sv->port_out(sv->ctx, cr + 1, 0);
    sv->port_out(sv->ctx, cr, 0x0d); sv->port_out(sv->ctx, cr + 1, 0);
    sv->port_out(sv->ctx, cr, 0x69); sv->port_out(sv->ctx, cr + 1, 0);
    S3VPtr r = S3VPTR(p->current->scrn);
    if (r && r->STREAMSRunning && !S3_ViRGE_GX2_SERIES(r->Chipset) && !S3_ViRGE_MX_SERIES(r->Chipset))
        sv->reg_write(sv->ctx, PSTREAM_FBADDR0_REG, 32, 0);
    sv->port_out(sv->ctx, cr, previous);
}
