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
#include "aticrtc.h"
#include "atimach64.h"
#include "atimach64io.h"
#include "atimach64accel.h"
#include "m64_port.h"

#define EINVAL_ 22
#define EIO_ 5

extern DriverRec MACH64;

static int chip_class(uint16_t device);
int m64_port_mode_valid(uint16_t device, const struct xddx_layout *l, const struct xddx_mode *m, unsigned vram_kb)
{
    int chip = chip_class(device);
    if (!l || !m || chip < 0) return -EINVAL_;
    unsigned bytes = (l->bpp + 7) / 8;
    if ((l->bpp != 8 && l->bpp != 16 && l->bpp != 24 && l->bpp != 32) ||
        (l->depth != 8 && l->depth != 15 && l->depth != 16 && l->depth != 24) ||
        (l->depth == 8) != (l->bpp == 8) || ((l->depth == 15 || l->depth == 16) && l->bpp != 16) ||
        (l->depth == 24 && l->bpp < 24)) return -EINVAL_;
    /* ATIPreInit: the 88800GX/CX support depth 8 only (NoDepth24Support). */
    if (chip < ATI_CHIP_264CT && l->depth != 8) return -EINVAL_;
    /* minPitch 8 pixels (16 on the 88800s), maxPitch minPitch * the 10-bit
     * CRTC_PITCH (one third at 24 bpp, XModifier); pitchInc 64 bytes for the
     * 264VT-B and later (atipreinit.c "SGRAM & WRAM ... multiples of 64
     * bytes"; on the 264CT/ET/VT it depends on the memory type PreInit reads,
     * so only the CRTC's 8-pixel unit is required here and the programmed
     * pitch is checked after entry); maxHeight ATIMach64MaxY + 1 = 16384,
     * CRTC_V_TOTAL 11 bits. */
    unsigned min_pitch = chip < ATI_CHIP_264CT ? 16 : 8;
    unsigned max_pitch = min_pitch * 1023 / (l->bpp == 24 ? 3 : 1);
    if (l->pitch_pixels < min_pitch || l->pitch_pixels > max_pitch || m->width > l->pitch_pixels) return -EINVAL_;
    if (l->pitch_pixels % min_pitch) return -EINVAL_;
    if (chip >= ATI_CHIP_264VTB && ((bytes * l->pitch_pixels) & 63)) return -EINVAL_;
    if (vram_kb && (uint64_t)l->pitch_pixels * bytes * m->height > (uint64_t)vram_kb * 1024) return -EINVAL_;
    /* ATIClockRange: 8..(ClockDescriptor maximum) MHz; the integrated clock
     * of the Rage Pro / LT Pro / Mobility generation stops at 230 MHz
     * (DefaultmaxClock; the 88800 and 264CT/ET lower, applied by PreInit).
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
/* ---- firmware scanout kept (PATCHES.md item 13) ---- */
static bool keep;
static unsigned kept_loads;
int ciuki_m64_scanout_kept(void);
Bool ciuki_m64_keep_scanout(ATIPtr, ATIHWPtr);
int ciuki_m64_scanout_kept(void) { return keep; }
static bool kept_hook(void) { return keep; }
/* ATIModeSet while kept: the hardware cursor registers and the GUI engine
 * reset of ATIMach64Set's accelerator-CRTC section, then ATIMach64Set itself
 * with that section skipped (crtc is not ATI_CRTC_MACH64), which loads the
 * draw engine. Nothing of the CRTC, PLL, LCD, DSP or DAC is written: the
 * firmware's (NewHW on entry) or the saved engine state (OldHW on leave). */
Bool ciuki_m64_keep_scanout(ATIPtr pATI, ATIHWPtr pATIHW)
{
    if (!keep) return FALSE;
    outr(CUR_CLR0, pATIHW->cur_clr0);
    outr(CUR_CLR1, pATIHW->cur_clr1);
    outr(CUR_OFFSET, pATIHW->cur_offset);
    outr(CUR_HORZ_VERT_POSN, pATIHW->cur_horz_vert_posn);
    outr(CUR_HORZ_VERT_OFF, pATIHW->cur_horz_vert_off);
    outr(GEN_TEST_CNTL, pATIHW->gen_test_cntl | GEN_GUI_EN);
    outr(GEN_TEST_CNTL, pATIHW->gen_test_cntl);
    outr(GEN_TEST_CNTL, pATIHW->gen_test_cntl | GEN_GUI_EN);
    int crtc = pATIHW->crtc;
    pATIHW->crtc = ATI_CRTC_VGA;
    ATIMach64Set(pATI, pATIHW);
    pATIHW->crtc = crtc;
    /* ATIModeSet: reset hardware cursor caching */
    pATI->CursorXOffset = pATI->CursorYOffset = (CARD16)(-1);
    kept_loads++;
    return TRUE;
}

static const struct xddx_driver driver = {
    &MACH64, waits, sizeof(waits) / sizeof(*waits), m64_port_mode_valid, generation_end, last_row, kept_hook,
    NULL /* hooks: every server hook keeps its default (xddx.h struct xddx_hooks) */
};
int m64_port_open(const struct xddx_pci *pci, const struct xddx_services *sv,
                  const struct xddx_option *options, unsigned count, struct xddx **out)
{
    if (!pci) return -EINVAL_;
    return xddx_open(&driver, pci, sv, options, count, out);
}
void m64_port_destroy(struct xddx *p) { xddx_destroy(p); keep = false; }
const char *m64_port_fault(const struct xddx *p) { return xddx_fault(p); }
void m64_port_fault_clear(struct xddx *p) { xddx_fault_clear(p); }
int m64_port_enter(struct xddx *p, const struct xddx_layout *l, const struct xddx_mode *m)
{
    if (!p || p != xddx_current || !l || !m) return -EINVAL_;
    if (keep && p->current) {
        /* The kept screen's NewHW is the firmware's state (EnterVT does not
         * recalculate it): an explicit mode starts from a fresh ScreenInit,
         * whose OldHW is the firmware state again. */
        int e = xddx_close(p);
        if (e) return e;
    }
    keep = false;
    return xddx_enter(p, l, m);
}
int m64_port_attach(struct xddx *p, const struct xddx_layout *l, const struct xddx_mode *m)
{
    if (!p || p != xddx_current || !l || !m) return -EINVAL_;
    if (p->current) {
        int e = xddx_close(p); /* LeaveVT as the closing screen was entered */
        if (e) return e;
    }
    keep = true;
    int e = xddx_enter(p, l, m);
    if (e && !(p->current && p->current->open)) keep = false;
    return e;
}

/* Mach64PciChipsets (atimach64probe.c), in its order; the host gate compares
 * this table with the upstream one. */
static const struct { uint16_t device; uint8_t chip; } chipsets[] = {
    {0x4758, ATI_CHIP_88800GX}, {0x4358, ATI_CHIP_88800CX}, {0x4354, ATI_CHIP_264CT}, {0x4554, ATI_CHIP_264ET},
    {0x5654, ATI_CHIP_264VT}, {0x4754, ATI_CHIP_264GT}, {0x5655, ATI_CHIP_264VT3}, {0x4755, ATI_CHIP_264GTDVD},
    {0x4c47, ATI_CHIP_264LT}, {0x5656, ATI_CHIP_264VT4}, {0x4756, ATI_CHIP_264GT2C}, {0x4757, ATI_CHIP_264GT2C},
    {0x4759, ATI_CHIP_264GT2C}, {0x475a, ATI_CHIP_264GT2C}, {0x4742, ATI_CHIP_264GTPRO}, {0x4744, ATI_CHIP_264GTPRO},
    {0x4749, ATI_CHIP_264GTPRO}, {0x4750, ATI_CHIP_264GTPRO}, {0x4751, ATI_CHIP_264GTPRO}, {0x4c42, ATI_CHIP_264LTPRO},
    {0x4c44, ATI_CHIP_264LTPRO}, {0x4c49, ATI_CHIP_264LTPRO}, {0x4c50, ATI_CHIP_264LTPRO}, {0x4c51, ATI_CHIP_264LTPRO},
    {0x474c, ATI_CHIP_264XL}, {0x474d, ATI_CHIP_264XL}, {0x474e, ATI_CHIP_264XL}, {0x474f, ATI_CHIP_264XL},
    {0x4752, ATI_CHIP_264XL}, {0x4753, ATI_CHIP_264XL}, {0x4c4d, ATI_CHIP_MOBILITY}, {0x4c4e, ATI_CHIP_MOBILITY},
    {0x4c52, ATI_CHIP_MOBILITY}, {0x4c53, ATI_CHIP_MOBILITY},
};
/* atichip.h NewToOldChipID, spelt with balanced parentheses (the upstream
 * macro has one too few and is unused there). */
static unsigned old_id(unsigned id)
{ return SetBits(GetBits(id, CFG_CHIP_TYPE0) - 'A', CHIP_CODE_0) | SetBits(GetBits(id, CFG_CHIP_TYPE1) - 'A', CHIP_CODE_1); }
static int chip_class(uint16_t device)
{
    for (unsigned i = 0; i < sizeof(chipsets) / sizeof(*chipsets); i++)
        if (chipsets[i].device == device) return chipsets[i].chip;
    return -1;
}
int m64_port_chip(uint16_t device, uint32_t config_chip_id)
{
    int chip = chip_class(device);
    if (chip < 0) return -1;
    unsigned type = GetBits(config_chip_id, CFG_CHIP_TYPE), version = GetBits(config_chip_id, CFG_CHIP_VERSION);
    /* ATIMach64ChipID: the old (Mach32-style) encoding names the same chip. */
    if (type == old_id(device)) type = device;
    if (type == device) {
        if (device == NewChipID('G', 'X')) {
            unsigned rev = GetBits(config_chip_id, CFG_CHIP_REV);
            return rev == 0 ? ATI_CHIP_88800GXC : rev == 1 ? ATI_CHIP_88800GXD : rev == 2 ? ATI_CHIP_88800GXE :
                rev == 3 ? ATI_CHIP_88800GXF : ATI_CHIP_88800GX;
        }
        if (device == NewChipID('V', 'T')) return version ? ATI_CHIP_264VTB : ATI_CHIP_264VT;
        if (device == NewChipID('G', 'T')) return version ? ATI_CHIP_264GTB : ATI_CHIP_264GT;
        return chip;
    }
    /* "Some early GT's are detected as VT's" */
    if (device == NewChipID('G', 'T') && (type == NewChipID('V', 'T') || type == old_id(NewChipID('V', 'T'))))
        return ATI_CHIP_264GT;
    return -1;
}
unsigned m64_port_video_ram_kb(int chip, uint32_t mem_cntl)
{
    static const unsigned sizes[] = {512, 1024, 2 * 1024, 4 * 1024, 6 * 1024, 8 * 1024, 12 * 1024, 16 * 1024};
    if (chip < ATI_CHIP_264VTB) return sizes[GetBits(mem_cntl, CTL_MEM_SIZE)];
    unsigned v = GetBits(mem_cntl, CTL_MEM_SIZEB);
    return v < 8 ? (v + 1) * 512 : v < 12 ? (v - 3) * 1024 : (v - 7) * 2048;
}
/* fx-e500cursor: the CursorOffset ATIPreInit chooses (atipreinit.c
 * 1783-1852, little-endian build): VideoRAM from MEM_CNTL (lines 806-825,
 * never the firmware's VBE total), LinearSize from CONFIG_CNTL (1788-1808),
 * AcceleratorVideoRAM = LinearSize less the 2 KiB MMIO tail when the
 * registers are in the linear aperture (no auxiliary BAR2 aperture,
 * atiprobe.c 216-247) or the chip predates the 264VT-B (1829-1836), then
 * ServerVideoRAM = min(VideoRAM, AcceleratorVideoRAM) - 1 KiB (1838-1851).
 * 0: ATIPreInit finds no linear aperture and fails ("Linear aperture not
 * available", 1924-1929), so there is no cursor image. */
uint32_t m64_port_cursor_offset(int chip, uint32_t mem_cntl, uint32_t config_cntl, bool mmio_in_linear)
{
    if (chip < 0) return 0;
    int video_ram = (int)m64_port_video_ram_kb(chip, mem_cntl);
    uint32_t linear_base = GetBits(config_cntl, CFG_MEM_AP_LOC) << 22, linear_size = 0;
    if ((config_cntl & CFG_MEM_AP_SIZE) != CFG_MEM_AP_SIZE) {
        linear_size = GetBits(config_cntl, CFG_MEM_AP_SIZE) << 22;
        if (linear_base && !linear_size)
            linear_size = (chip <= ATI_CHIP_88800GXD && video_ram < 4096) ? 4u * 1024 * 1024 : 8u * 1024 * 1024;
    }
    if (!linear_base || !linear_size) return 0;
    int accelerator = (int)(linear_size >> 10);
    if (mmio_in_linear || chip < ATI_CHIP_264VTB) accelerator -= 2;
    int server = video_ram;
    if (server > accelerator) server = accelerator;
    server--;
    return server > 0 ? (uint32_t)server << 10 : 0;
}
bool m64_port_chip_dri(int chip) { return chip >= ATI_CHIP_264GTPRO && chip <= ATI_CHIP_MOBILITY; }
bool m64_port_chip_early(int chip) { return chip < ATI_CHIP_264VTB; }
unsigned m64_port_chip_dac_bits(int chip) { return chip >= ATI_CHIP_264CT ? 8 : 6; }
int m64_port_chip_panel_io(int chip)
{
    return chip == ATI_CHIP_264LT ? 1 :
           chip == ATI_CHIP_264LTPRO || chip == ATI_CHIP_264XL || chip == ATI_CHIP_MOBILITY ? 2 : 0;
}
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
    out->scanout_kept = keep;
    out->kept_loads = kept_loads;
    out->bios_bytes = p->bios_bytes;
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
    out->cursor_image = pATI->pCursorImage;
    out->linear_base = (uint32_t)pATI->LinearBase;
    out->linear_size = (uint32_t)pATI->LinearSize;
    out->cpio_base = (uint32_t)pATI->CPIOBase;
    out->ref_clock_khz = (unsigned)(pATI->refclk / 1000); /* BIOS clock table or ReferenceClock default */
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

int m64_port_resident_rows(struct xddx *p,unsigned rows)
{
    if(rows>ATIMach64MaxY+1u)return -EINVAL_;
    int e=xddx_resident_rows(p,rows);if(e)return e;
    ATIPtr a=ATIPTR(p->current->scrn);
    unsigned bottom=rows?rows-1u:p->mode.height-1u;
    if(a->NewHW.sc_bottom!=bottom) {
        /* A kept firmware mode may have a visible-only scissor. Keep the
         * DDX's authoritative context and its write cache consistent so
         * both ordinary XAA draws and a DRI hand-back use admitted rows. */
        a->NewHW.sc_bottom=bottom;e=m64_port_dri_sync(p);
    }
    return e;
}
int m64_port_adjust_frame(struct xddx *p,unsigned row){return xddx_adjust_frame(p,row);}
int m64_port_wait_vblank(struct xddx *p){return xddx_wait_vblank(p);}
