/* The Mach64 DDX as an instance of the shared X server service layer
 * (src/kernel/drivers/video/xddx). SPDX-License-Identifier: MIT
 *
 * Only what is specific to xf86-video-mach64 6.9.7: the driver record, the
 * status registers its wait loops poll, the limits its PreInit and ValidMode
 * set, the records its CloseScreen leaves to the server, the DRI coexistence
 * restore and its state report. Register programming here is limited to
 * m64_port_dri_sync, which runs the upstream ATIMach64Sync NeedDRISync
 * sequence with upstream macros and the driver's own NewHW values. */
#include "config.h"
#undef malloc
#undef calloc
#undef realloc
#undef free
#include "xddx.h"
/* vgaHW.h (through xddx.h) and atiregs.h both name the VGA DAC ports, with
 * the same values; the driver itself never includes vgaHW.h. */
#undef VGA_DAC_MASK
#undef VGA_DAC_DATA
#include "ati.h"
#include "atichip.h"
#include "atimach64io.h"
#include "atimach64accel.h"
#include "m64_port.h"

#define EINVAL_ 22
#define EIO_ 5

extern DriverRec MACH64;

int m64_port_mode_valid(uint16_t device, const struct xddx_layout *l, const struct xddx_mode *m, unsigned vram_kb)
{
    (void)device;
    if (!l || !m) return -EINVAL_;
    unsigned bytes = (l->bpp + 7) / 8;
    if ((l->bpp != 8 && l->bpp != 16 && l->bpp != 24 && l->bpp != 32) ||
        (l->depth != 8 && l->depth != 15 && l->depth != 16 && l->depth != 24) ||
        (l->depth == 8) != (l->bpp == 8) || ((l->depth == 15 || l->depth == 16) && l->bpp != 16) ||
        (l->depth == 24 && l->bpp < 24)) return -EINVAL_;
    /* ATIPreInit: minPitch 16 (pitchInc), maxPitch the 10-bit CRTC_PITCH in
     * 8-pixel units (8184; one third at 24 bpp), pitchInc 64 bytes for the
     * 264VT-B and later (atipreinit.c "SGRAM & WRAM ... multiples of 64
     * bytes"); maxHeight ATIMach64MaxY + 1 = 16384, CRTC_V_TOTAL 11 bits. */
    unsigned max_pitch = l->bpp == 24 ? 8184 / 3 : 8184;
    if (l->pitch_pixels < 16 || l->pitch_pixels > max_pitch || m->width > l->pitch_pixels) return -EINVAL_;
    if ((bytes * l->pitch_pixels) & 63) return -EINVAL_;
    if (vram_kb && (uint64_t)l->pitch_pixels * bytes * m->height > (uint64_t)vram_kb * 1024) return -EINVAL_;
    /* ATIClockRange: 8..(ClockDescriptor maximum) MHz; the integrated clock
     * of the Rage Pro / LT Pro / Mobility generation stops at 230 MHz.
     * ATIValidMode: CRTC_H_TOTAL 9 bits in 8-pixel units, CRTC_V_TOTAL 11. */
    return xddx_default_mode(m, 8000, 230000, 4096, 2048) ? 0 : -EINVAL_;
}

/* What the server frees at the end of a generation, and the driver's
 * pointers to records the server freed. ATICloseScreen destroys its XAA and
 * cursor records and the colour-expansion scanline itself; a failed
 * ScreenInit may leave them to the server. */
static void generation_end(ScrnInfoPtr scrn, bool failed_start)
{
    ATIPtr pATI = ATIPTR(scrn);
    struct xddx_screen *s = xddx_screen(scrn);
    if (!pATI) return;
    if (failed_start) {
        if (pATI->pXAAInfo) { XAADestroyInfoRec(pATI->pXAAInfo); pATI->pXAAInfo = NULL; }
        xfree(pATI->ExpansionBitmapScanlinePtr[1]);
        pATI->ExpansionBitmapScanlinePtr[0] = pATI->ExpansionBitmapScanlinePtr[1] = NULL;
        if (s && s->cursor == pATI->pCursorInfo) pATI->pCursorInfo = NULL; /* the server's */
    } else if (s) {
        s->cursor = NULL; /* ATICloseScreen: xf86DestroyCursorInfoRec already ran */
    }
}
static int last_row(ScrnInfoPtr scrn) { return ATIPTR(scrn)->NewHW.sc_bottom; }
/* ATIMach64PollEngineStatus (atimach64io.c), the body of every
 * ATIMach64WaitForFIFO / ATIMach64WaitForIdle loop: FIFO_STAT then GUI_STAT
 * on chips before the 264VT-B, GUI_STAT alone afterwards, both read through
 * MMIO block 0 (BAR2 page + 400h). Values that end the loops: an empty FIFO
 * without FIFO_ERR, and GUI_ACTIVE clear with 16 free GUI_FIFO entries. */
static const struct xddx_wait waits[] = {
    {0x400 + 0x310, 32, true, 0x00000000u, 0, 1}, /* FIFO_STAT */
    {0x400 + 0x338, 32, true, 0x00100000u, 0, 1}, /* GUI_STAT */
};
static const struct xddx_driver driver = {
    &MACH64, waits, sizeof(waits) / sizeof(*waits), m64_port_mode_valid, generation_end, last_row
};
int m64_port_open(const struct xddx_pci *pci, const struct xddx_services *sv,
                  const struct xddx_option *options, unsigned count, struct xddx **out)
{
    if (!pci) return -EINVAL_;
    return xddx_open(&driver, pci, sv, options, count, out);
}
void m64_port_destroy(struct xddx *p) { xddx_destroy(p); }
const char *m64_port_fault(const struct xddx *p) { return xddx_fault(p); }
void m64_port_fault_clear(struct xddx *p) { xddx_fault_clear(p); }
int m64_port_enter(struct xddx *p, const struct xddx_layout *l, const struct xddx_mode *m) { return xddx_enter(p, l, m); }
int m64_port_leave(struct xddx *p) { return xddx_leave(p); }
int m64_port_close(struct xddx *p) { return xddx_close(p); }
int m64_port_sync(struct xddx *p) { return xddx_sync(p); }
int m64_port_fill(struct xddx *p, int x, int y, int w, int h, uint32_t pixel) { return xddx_fill(p, x, y, w, h, pixel); }
int m64_port_copy(struct xddx *p, int sx, int sy, int dx, int dy, int w, int h) { return xddx_copy(p, sx, sy, dx, dy, w, h); }
int m64_port_pattern(struct xddx *p, int x, int y, int w, int h, const uint8_t pattern[8], uint32_t fg, uint32_t bg) { return xddx_pattern(p, x, y, w, h, pattern, fg, bg); }
int m64_port_expand(struct xddx *p, int x, int y, int w, int h, const uint8_t *bits, unsigned stride, uint32_t fg, uint32_t bg) { return xddx_expand(p, x, y, w, h, bits, stride, fg, bg); }
int m64_port_image(struct xddx *p, int x, int y, int w, int h, const void *rows, unsigned stride, int rop) { return xddx_image(p, x, y, w, h, rows, stride, rop); }
int m64_port_cursor_image(struct xddx *p, const uint8_t source[64 * 8], const uint8_t mask[64 * 8]) { return xddx_cursor_image(p, source, mask); }
int m64_port_cursor_colors(struct xddx *p, uint32_t bg, uint32_t fg) { return xddx_cursor_colors(p, bg, fg); }
int m64_port_cursor_move(struct xddx *p, int x, int y) { return xddx_cursor_move(p, x, y); }
int m64_port_cursor_show(struct xddx *p, bool show) { return xddx_cursor_show(p, show); }
int m64_port_dpms(struct xddx *p, int mode) { return xddx_dpms(p, mode); }
int m64_port_blank(struct xddx *p, bool blank) { return xddx_blank(p, blank); }
int m64_port_palette(struct xddx *p, unsigned first, unsigned count, const uint8_t *rgb) { return xddx_palette(p, first, count, rgb); }

static uint64_t dri_syncs;
int m64_port_dri_sync(struct xddx *p)
{
    struct xddx_screen *s = p && p == xddx_current ? p->current : NULL;
    if (!s || p->state != XDDX_ACTIVE || !s->scrn) return -EINVAL_;
    if (p->fault) return p->fault[0] == 'e' ? -110 : -EIO_;
    ScrnInfoPtr pScreenInfo = s->scrn;
    ATIPtr pATI = ATIPTR(pScreenInfo);
    if (!pATI || !pATI->OptionAccel || !pATI->pXAAInfo) return 0;
    ATIHWPtr pATIHW = &pATI->NewHW;
    CARD32 offset;
    /* atimach64accel.c ATIMach64Sync, NeedDRISync branch, in its order. */
    if (pATI->OptionMMIOCache) {
        UncacheRegister(SRC_CNTL); UncacheRegister(SCALE_3D_CNTL); UncacheRegister(HOST_CNTL);
        UncacheRegister(PAT_CNTL); UncacheRegister(SC_LEFT_RIGHT); UncacheRegister(SC_TOP_BOTTOM);
        UncacheRegister(DP_BKGD_CLR); UncacheRegister(DP_FRGD_CLR); UncacheRegister(DP_PIX_WIDTH);
        UncacheRegister(DP_MIX); UncacheRegister(CLR_CMP_CNTL); UncacheRegister(TEX_SIZE_PITCH);
    }
    /* ATIDRIWaitForIdle after a successful DRM_MACH64_IDLE (the caller's):
     * force the FIFO counters to be re-read. */
    pATI->EngineIsBusy = TRUE;
    ATIMach64PollEngineStatus(pATI);
    outr(BUS_CNTL, pATIHW->bus_cntl);
    outf(SRC_CNTL, pATIHW->src_cntl);
    outf(DST_CNTL, pATIHW->dst_cntl);
    outf(PAT_CNTL, pATIHW->pat_cntl);
    outf(HOST_CNTL, pATIHW->host_cntl);
    outf(DST_OFF_PITCH, pATIHW->dst_off_pitch);
    outf(SRC_OFF_PITCH, pATIHW->src_off_pitch);
    outf(DP_SRC, pATIHW->dp_src);
    outf(DP_MIX, pATIHW->dp_mix);
    outf(DP_FRGD_CLR, pATIHW->dp_frgd_clr);
    outf(DP_WRITE_MASK, pATIHW->dp_write_mask);
    outf(DP_PIX_WIDTH, pATIHW->dp_pix_width);
    outf(CLR_CMP_CNTL, pATIHW->clr_cmp_cntl);
    offset = TEX_LEVEL(pATIHW->tex_size_pitch);
    ATIMach64WaitForFIFO(pATI, 6);
    outf(ALPHA_TST_CNTL, 0);
    outf(Z_CNTL, 0);
    outf(SCALE_3D_CNTL, pATIHW->scale_3d_cntl);
    outf(TEX_0_OFF + offset, pATIHW->tex_offset);
    outf(TEX_SIZE_PITCH, pATIHW->tex_size_pitch);
    outf(TEX_CNTL, pATIHW->tex_cntl);
    ATIMach64WaitForFIFO(pATI, 2);
    /* SetWord(v, 1) | SetWord(w, 0), spelt without upstream's signed
     * (CARD16)(-1) << 16 word mask (undefined behaviour in C). */
    outf(SC_LEFT_RIGHT, (CARD32)pATIHW->sc_right << 16 | pATIHW->sc_left);
    outf(SC_TOP_BOTTOM, (CARD32)pATIHW->sc_bottom << 16 | pATIHW->sc_top);
    if (pATI->OptionMMIOCache) {
        CacheRegister(SRC_CNTL); CacheRegister(SCALE_3D_CNTL); CacheRegister(HOST_CNTL);
        CacheRegister(PAT_CNTL); CacheRegister(SC_LEFT_RIGHT); CacheRegister(SC_TOP_BOTTOM);
        CacheRegister(DP_BKGD_CLR); CacheRegister(DP_FRGD_CLR); CacheRegister(DP_PIX_WIDTH);
        CacheRegister(DP_MIX); CacheRegister(CLR_CMP_CNTL); CacheRegister(TEX_SIZE_PITCH);
    }
    ATIMach64WaitForIdle(pATI);
    /* The XAA context the scissor cache of ATIMach64Sync's callers assume. */
    pATI->sc_left_right = (CARD32)pATIHW->sc_right << 16 | pATIHW->sc_left;
    pATI->sc_top_bottom = (CARD32)pATIHW->sc_bottom << 16 | pATIHW->sc_top;
    pATI->sc_left = pATIHW->sc_left; pATI->sc_right = pATIHW->sc_right;
    pATI->sc_top = pATIHW->sc_top; pATI->sc_bottom = pATIHW->sc_bottom;
    dri_syncs++;
    return p->fault ? (p->fault[0] == 'e' ? -110 : -EIO_) : 0;
}

void m64_port_info(const struct xddx *p, struct m64_info *out)
{
    if (!out) return;
    unsigned char *raw = (unsigned char *)out;
    for (size_t i = 0; i < sizeof(*out); i++) raw[i] = 0;
    out->panel_id = -1;
    if (!p) return;
    out->state = p->state;
    out->chipset = p->pci.device;
    out->engine_timeouts = p->engine_timeouts;
    out->retrace_timeouts = p->retrace_timeouts;
    out->messages = p->messages;
    out->dri_syncs = dri_syncs;
    const struct xddx_screen *s = p->current;
    if (!s || !s->scrn || !s->scrn->driverPrivate) return;
    ATIPtr pATI = ATIPTR(s->scrn);
    out->chip = pATI->Chip;
    out->video_ram_kb = (unsigned)pATI->VideoRAM;
    out->panel_id = pATI->LCDPanelID;
    out->panel_width = (unsigned)pATI->LCDHorizontal;
    out->panel_height = (unsigned)pATI->LCDVertical;
    out->panel_clock_khz = (unsigned)pATI->LCDClock;
    out->panel_display = pATI->OptionPanelDisplay && pATI->LCDPanelID >= 0;
    out->crt_display = pATI->OptionCRTDisplay;
    out->mmio_cache = pATI->OptionMMIOCache;
    out->cursor_offset = pATI->CursorOffset;
    out->linear_base = (uint32_t)pATI->LinearBase;
    out->linear_size = (uint32_t)pATI->LinearSize;
    out->cpio_base = (uint32_t)pATI->CPIOBase;
    out->bpp = s->layout.bpp; out->depth = s->layout.depth;
    out->pitch_bytes = (unsigned)s->scrn->displayWidth * ((s->layout.bpp + 7) / 8);
    out->scissor_bottom = pATI->NewHW.sc_bottom;
    if (p->state == XDDX_ACTIVE && s->scrn->currentMode) {
        out->width = p->mode.width; out->height = p->mode.height; out->refresh = p->mode.refresh;
        out->clock_khz = (unsigned)s->scrn->currentMode->Clock;
    }
    if (!s->open) return;
    out->accel = s->xaa != NULL;
    out->solid_fill = s->xaa && s->xaa->SetupForSolidFill && s->xaa->SubsequentSolidFillRect;
    out->copy = s->xaa && s->xaa->SetupForScreenToScreenCopy && s->xaa->SubsequentScreenToScreenCopy;
    out->pattern_fill = s->xaa && s->xaa->SetupForMono8x8PatternFill && s->xaa->SubsequentMono8x8PatternFillRect;
    out->color_expand = s->xaa && ((s->xaa->SetupForCPUToScreenColorExpandFill && s->xaa->SubsequentCPUToScreenColorExpandFill) ||
        (s->xaa->SetupForScanlineCPUToScreenColorExpandFill && s->xaa->SubsequentColorExpandScanline &&
         !(s->xaa->ScanlineCPUToScreenColorExpandFillFlags & TRIPLE_BITS_24BPP)));
    out->image_write = s->xaa && s->xaa->SetupForImageWrite && s->xaa->SubsequentImageWriteRect;
    out->hw_cursor = s->cursor != NULL;
}
