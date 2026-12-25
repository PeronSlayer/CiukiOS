/* The 3dfx DDX as an instance of the shared X server service layer
 * (src/kernel/drivers/video/xddx). SPDX-License-Identifier: MIT
 *
 * Only what is specific to xf86-video-tdfx 1.5.0: the driver record, the
 * status registers its wait loops poll, the limits its PreInit and ValidMode
 * set, the records its CloseScreen leaves to the server, the CiukiOS video
 * memory layout and kept firmware scanout (../PATCHES.md items 4 and 5), the
 * command FIFO hand-over and its state report. No register is programmed
 * here: the hooks below only choose which upstream code runs and read the
 * running display registers through the driver's own readLong. */
#include "config.h"
#undef malloc
#undef calloc
#undef realloc
#undef free
#include "xddx.h"
#include "tdfx.h"
#include "tdfx_port.h"

#define EINVAL_ 22
#define EIO_ 5
#define ETIMEDOUT_ 110

extern DriverRec TDFX;

void tdfx_port_layout(uint32_t vram_bytes, struct tdfx_layout *out)
{
    uint32_t top = vram_bytes & ~0xfffu;
    out->top = top;
    out->cursor = top >= 4096u ? top - 4096u : 0;
    out->fifo = out->cursor >= TDFX_PORT_FIFO_BYTES ? out->cursor - TDFX_PORT_FIFO_BYTES : 0;
}

/* TDFXPreInit MaxClocks (XSERVER_LIBPCIACCESS) for the board the PCI id
 * alone identifies; the Voodoo3 3000's 350 MHz needs its subdevice id, so a
 * Voodoo3 is checked against the 2000 / unknown-board value here. */
static int max_clock(uint16_t device)
{
    switch (device) {
    case PCI_CHIP_BANSHEE: return 270000;
    case PCI_CHIP_VELOCITY: case PCI_CHIP_VOODOO3: return 300000;
    case PCI_CHIP_VOODOO4: case PCI_CHIP_VOODOO5: return 350000;
    default: return 0;
    }
}
int tdfx_port_mode_valid(uint16_t device, const struct xddx_layout *l, const struct xddx_mode *m, unsigned vram_kb)
{
    int clock = max_clock(device);
    if (!l || !m || !clock) return -EINVAL_;
    /* xf86SetDepthBpp(Support24bppFb | Support32bppFb | SupportConvert32to24)
     * and TDFXPreInit's "case 8: case 16: case 24". */
    if (!((l->depth == 8 && l->bpp == 8) || (l->depth == 16 && l->bpp == 16) ||
          (l->depth == 24 && (l->bpp == 24 || l->bpp == 32)))) return -EINVAL_;
    unsigned bytes = l->bpp / 8;
    /* xf86ValidateModes(..., minPitch 320, maxPitch 2048, pitchInc 16 * bpp,
     * minHeight 200, maxHeight 2047, ...); TDFXValidMode: 2048 x 1536 at most,
     * a clock-doubled mode (Clock > TDFX2XCUTOFF) needs a width multiple of 16. */
    if (l->pitch_pixels < 320 || l->pitch_pixels > 2048 || (l->pitch_pixels & 15) || m->width > l->pitch_pixels ||
        m->width > 2048 || m->height > 1536 || m->height < 200 || m->height > 2047 || (m->width & 7)) return -EINVAL_;
    /* The frame must end below the command FIFO (PATCHES.md item 4). */
    if (vram_kb) {
        struct tdfx_layout lay;
        tdfx_port_layout(vram_kb * 1024u, &lay);
        if ((uint64_t)l->pitch_pixels * bytes * m->height > lay.fifo) return -EINVAL_;
    }
    /* clockRanges 12 MHz .. MaxClock; CRTC: horizontal total 9 bits of
     * character clocks (+5), vertical total 11 bits (+2), TDFXSetMode. */
    if (!xddx_default_mode(m, 12000, clock, 4128, 2049)) return -EINVAL_;
    return 0;
}

/* ---- PATCHES.md item 4: the CiukiOS video memory layout ---- */
Bool ciuki_tdfx_layout(ScrnInfoPtr pScrn)
{
    TDFXPtr t = TDFXPTR(pScrn);
    struct tdfx_layout lay;
    tdfx_port_layout((uint32_t)pScrn->videoRam * 1024u, &lay);
    uint64_t frame = (uint64_t)pScrn->virtualY * (uint32_t)t->stride;
    if (t->fifoSize != (int)TDFX_PORT_FIFO_BYTES || !lay.fifo || frame > lay.fifo) {
        xf86DrvMsg(pScrn->scrnIndex, X_ERROR, "CiukiOS layout: frame %u bytes does not fit below the FIFO at 0x%x\n",
                   (unsigned)frame, (unsigned)lay.fifo);
        return FALSE;
    }
    t->fbOffset = 0;
    t->cursorOffset = (int)lay.cursor;
    t->fifoOffset = (int)lay.fifo;
    /* allocateMemory's DRI-disabled branch (no X DRI in this port). */
    t->texOffset = (int)((frame + 0xfffu) & ~(uint64_t)0xfffu);
    t->texSize = -1;
    t->backOffset = pScrn->videoRam * 1024;
    t->depthOffset = -1;
    xf86DrvMsg(pScrn->scrnIndex, X_INFO, "CiukiOS layout: frame 0x0, FIFO 0x%x, cursor 0x%x\n",
               (unsigned)lay.fifo, (unsigned)lay.cursor);
    return TRUE;
}

/* ---- PATCHES.md item 5: firmware scanout kept ---- */
static bool keep;
static unsigned kept_loads;
static const char *keep_refusal;
int ciuki_tdfx_scanout_kept(void) { return keep; }
static bool kept_hook(void) { return keep; }
/* TDFXModeInit while kept: ModeReg takes the running display registers
 * (so that the driver's later read-modify-writes of VIDPROCCFG, such as the
 * cursor enable, keep the firmware's bits), after checking that the running
 * desktop is the frame PreInit validated: video processor and desktop on,
 * linear, start address fbOffset, the driver's pixel format, stride and
 * screen size. */
int ciuki_tdfx_keep_scanout(ScrnInfoPtr pScrn)
{
    if (!keep) return 0;
    TDFXPtr t = TDFXPTR(pScrn);
    DisplayModePtr m = pScrn->currentMode;
    uint32_t vidcfg = (uint32_t)t->readLong(t, VIDPROCCFG);
    uint32_t stride = (uint32_t)t->readLong(t, VIDDESKTOPOVERLAYSTRIDE);
    uint32_t start = (uint32_t)t->readLong(t, VIDDESKTOPSTARTADDR);
    uint32_t size = (uint32_t)t->readLong(t, VIDSCREENSIZE);
    bool half = vidcfg & SST_HALF_MODE;
    uint32_t expect = m ? (uint32_t)m->HDisplay | (uint32_t)m->VDisplay << (half ? 13 : 12) : 0;
    keep_refusal = NULL;
    if (!(vidcfg & SST_VIDEO_PROCESSOR_EN) || !(vidcfg & SST_DESKTOP_EN)) keep_refusal = "desktop_off";
    else if (vidcfg & (1u << 24)) keep_refusal = "desktop_tiled"; /* SST_DESKTOP_TILED_EN, h3defs.h */
    /* TDFXInitVideo's overlay reset (tdfx_video.c TDFXResetVideoOverlay)
     * clears VIDPROCCFGMASK in the running vidProcCfg at ScreenInit; a
     * firmware mode using any of those bits (interlace, overlay, ...) would
     * change, so it is not kept. */
    else if (vidcfg & 0xa2e3eb6cu) keep_refusal = "overlay_bits";
    else if (((vidcfg >> SST_DESKTOP_PIXEL_FORMAT_SHIFT) & 7u) != (uint32_t)(t->cpp - 1)) keep_refusal = "pixel_format";
    else if ((start & 0xffffffu) != (uint32_t)t->fbOffset) keep_refusal = "start_address";
    else if ((stride & 0x3fffu) != (uint32_t)t->stride) keep_refusal = "stride";
    else if (!m || (size & 0xffffffu) != expect) keep_refusal = "screen_size";
    if (keep_refusal) {
        xf86DrvMsg(pScrn->scrnIndex, X_ERROR, "CiukiOS kept scanout refused (%s): vidProcCfg 0x%x stride 0x%x start 0x%x size 0x%x\n",
                   keep_refusal, (unsigned)vidcfg, (unsigned)stride, (unsigned)start, (unsigned)size);
        /* ScreenInit fails without LeaveVT (vtSema stays FALSE): the command
         * FIFO its TDFXInitFifo installed is shut down here, as TDFXLeaveVT
         * would, so that no enabled FIFO outlives the refused start. */
        if (t->sync != TDFXSync) {
            t->sync(pScrn);
            TDFXShutdownFifo(xf86ScrnToScreen(pScrn));
        }
        return -1;
    }
    TDFXRegPtr r = &t->ModeReg;
    r->vidcfg = vidcfg;
    r->stride = stride;
    r->startaddr = start;
    r->screensize = size;
    r->vidpll = (uint32_t)t->readLong(t, PLLCTRL0);
    r->dacmode = (uint32_t)t->readLong(t, DACMODE);
    r->vgainit0 = (uint32_t)t->readLong(t, VGAINIT0);
    r->cursloc = (uint32_t)t->cursorOffset;
    kept_loads++;
    return 1;
}

/* What the server frees at the end of a generation, and the driver's
 * pointers to records the server freed. TDFXCloseScreen destroys its XAA
 * record, scanline buffers, DGA modes and Xv adaptors itself; a failed
 * ScreenInit may leave them to the server. The cursor record is the
 * server's (xddx generation_end). */
static void generation_end(ScrnInfoPtr scrn, bool failed_start)
{
    TDFXPtr t = TDFXPTR(scrn);
    if (!t) return;
    if (failed_start) {
        if (t->AccelInfoRec) { XAADestroyInfoRec(t->AccelInfoRec); t->AccelInfoRec = NULL; }
        for (unsigned i = 0; i < 2; i++) { xddx_free(t->scanlineColorExpandBuffers[i]); t->scanlineColorExpandBuffers[i] = NULL; }
        xddx_free(t->DGAModes); t->DGAModes = NULL;
        xddx_free(t->overlayAdaptor); t->overlayAdaptor = NULL;
        xddx_free(t->textureAdaptor); t->textureAdaptor = NULL;
    }
    t->CursorInfoRec = NULL;
}
/* The rows the presenter's frame occupies (XAA's screen clip for CiukiOS). */
static int last_row(ScrnInfoPtr scrn) { return scrn->virtualY - 1; }

/* The FIFO read pointer that ends TDFXMakeSpace's and GetReadPtr's loops:
 * the driver's own write pointer (an empty FIFO). */
static uint32_t fifo_read_answer(void)
{
    struct xddx_screen *s = xddx_current ? xddx_current->current : NULL;
    TDFXPtr t = s && s->scrn ? TDFXPTR(s->scrn) : NULL;
    if (!t || !t->FbBase || !t->fifoPtr) return 0;
    return (uint32_t)((const volatile unsigned char *)t->fifoPtr - (const unsigned char *)t->FbBase);
}
/* Status register 0 (TDFXSync, TDFXMakeRoomNoProp, TDFXSyncFifo: SST_BUSY
 * clear, 31 free PCI FIFO entries in bits 4:0) and the command FIFO 0 read
 * pointer (GetReadPtr, TDFXMakeSpace, TDFXSyncFifo). TDFXSyncFifo alternates
 * between them: one wait group. */
static const struct xddx_wait waits[] = {
    {STATUS, 32, true, 0x0000001fu, 0, 1},
    {SST_FIFO_RDPTRL0, 32, true, 0, 0, 1},
};
/* xddx.h port hook (wait_answer): the read pointer's answer is computed. */
static uint32_t wait_answer(const struct xddx_wait *w)
{
    return w == &waits[1] ? fifo_read_answer() : w->done;
}
/* xddx.h port hook (driver_modules). PreInit fails without the "ddc" module
 * (TDFXPreInit); its EDID readers find no monitor (xddx), so the default
 * mode list applies. */
static const char *const modules[] = {"ddc", NULL};
static const char *const *driver_modules(void) { return modules; }
/* The port's server hooks (xddx.h struct xddx_hooks; fx-xddxinteg round 5:
 * one X server for every port, so they are registered, not link-time). */
static const struct xddx_hooks hooks = {.wait_answer = wait_answer, .driver_modules = driver_modules};
static const struct xddx_driver driver = {
    &TDFX, waits, sizeof(waits) / sizeof(*waits), tdfx_port_mode_valid, generation_end, last_row, kept_hook, &hooks
};
int tdfx_port_open(const struct xddx_pci *pci, uint16_t subvendor, uint16_t subdevice, const struct xddx_services *sv,
                   const struct xddx_option *options, unsigned count, struct xddx **out)
{
    if (!pci || !out) return -EINVAL_;
    int e = xddx_open(&driver, pci, sv, options, count, out);
    /* tdfx_device_match names the Voodoo3 2000 and 3000 by subdevice; the
     * PROBE_DETECT match above does not depend on it. */
    if (!e) xddx_subsystem(*out, subvendor, subdevice);
    return e;
}
void tdfx_port_destroy(struct xddx *p) { xddx_destroy(p); keep = false; keep_refusal = NULL; }
const char *tdfx_port_fault(const struct xddx *p) { return xddx_fault(p); }
void tdfx_port_fault_clear(struct xddx *p) { xddx_fault_clear(p); }
int tdfx_port_enter(struct xddx *p, const struct xddx_layout *l, const struct xddx_mode *m)
{
    if (!p || p != xddx_current || !l || !m) return -EINVAL_;
    if (keep && p->current) {
        /* The kept screen's SavedReg is the firmware state and its ModeReg
         * the running registers: an explicit mode starts from a fresh
         * ScreenInit, whose SavedReg is the firmware state again. */
        int e = xddx_close(p);
        if (e) return e;
    }
    keep = false;
    return xddx_enter(p, l, m);
}
int tdfx_port_attach(struct xddx *p, const struct xddx_layout *l, const struct xddx_mode *m)
{
    if (!p || p != xddx_current || !l || !m) return -EINVAL_;
    if (p->current) {
        int e = xddx_close(p); /* LeaveVT as the closing screen was entered */
        if (e) return e;
    }
    keep = true;
    keep_refusal = NULL;
    int e = xddx_enter(p, l, m);
    if (e && !(p->current && p->current->open)) keep = false;
    return e;
}
int tdfx_port_leave(struct xddx *p) { return xddx_leave(p); }
int tdfx_port_close(struct xddx *p) { return xddx_close(p); }
int tdfx_port_resident_rows(struct xddx *p,unsigned rows) { return xddx_resident_rows(p,rows); }
int tdfx_port_adjust_frame(struct xddx *p,unsigned row)
{
    /* Attach keeps mode/PLL programming disabled. This explicit admitted
     * page flip invokes only upstream AdjustFrame's start-address write. */
    bool saved=keep;keep=false;
    int e=xddx_adjust_frame(p,row);
    keep=saved;return e;
}
int tdfx_port_wait_vblank(struct xddx *p) { return xddx_wait_vblank(p); }
int tdfx_port_sync(struct xddx *p) { return xddx_sync(p); }
int tdfx_port_fill(struct xddx *p, int x, int y, int w, int h, uint32_t pixel) { return xddx_fill(p, x, y, w, h, pixel); }
int tdfx_port_copy(struct xddx *p, int sx, int sy, int dx, int dy, int w, int h) { return xddx_copy(p, sx, sy, dx, dy, w, h); }
int tdfx_port_pattern(struct xddx *p, int x, int y, int w, int h, const uint8_t pattern[8], uint32_t fg, uint32_t bg) { return xddx_pattern(p, x, y, w, h, pattern, fg, bg); }
int tdfx_port_expand(struct xddx *p, int x, int y, int w, int h, const uint8_t *bits, unsigned stride, uint32_t fg, uint32_t bg) { return xddx_expand(p, x, y, w, h, bits, stride, fg, bg); }
int tdfx_port_cursor_image(struct xddx *p, const uint8_t source[64 * 8], const uint8_t mask[64 * 8]) { return xddx_cursor_image(p, source, mask); }
int tdfx_port_cursor_colors(struct xddx *p, uint32_t bg, uint32_t fg) { return xddx_cursor_colors(p, bg, fg); }
int tdfx_port_cursor_move(struct xddx *p, int x, int y) { return xddx_cursor_move(p, x, y); }
int tdfx_port_cursor_show(struct xddx *p, bool show) { return xddx_cursor_show(p, show); }
int tdfx_port_dpms(struct xddx *p, int mode) { return xddx_dpms(p, mode); }
int tdfx_port_blank(struct xddx *p, bool blank) { return xddx_blank(p, blank); }
int tdfx_port_palette(struct xddx *p, unsigned first, unsigned count, const uint8_t *rgb) { return xddx_palette(p, first, count, rgb); }

/* ---- command FIFO hand-over ---- */
static uint64_t releases, reclaims;
static struct xddx_screen *active(struct xddx *p)
{
    struct xddx_screen *s = p && p == xddx_current ? p->current : NULL;
    return s && p->state == XDDX_ACTIVE && s->open && s->scrn && s->scrn->driverPrivate ? s : NULL;
}
static int outcome(const struct xddx *p) { return p->fault ? (p->fault[0] == 'e' ? -ETIMEDOUT_ : -EIO_) : 0; }
int tdfx_port_fifo_release(struct xddx *p)
{
    struct xddx_screen *s = active(p);
    if (!s) return -EINVAL_;
    if (p->fault) return outcome(p);
    TDFXPtr t = TDFXPTR(s->scrn);
    if (t->sync == TDFXSync) return 0; /* already direct */
    xddx_wait_begin();
    /* TDFXLeaveVT's FIFO steps: drain, then TDFXShutdownFifo. */
    t->sync(s->scrn);
    if (p->fault) return outcome(p);
    TDFXShutdownFifo(&s->screen);
    if (s->xaa) s->xaa->NeedToSync = FALSE;
    releases++;
    return outcome(p);
}
int tdfx_port_fifo_reclaim(struct xddx *p)
{
    struct xddx_screen *s = active(p);
    if (!s) return -EINVAL_;
    if (p->fault) return outcome(p);
    TDFXPtr t = TDFXPTR(s->scrn);
    if (t->sync != TDFXSync) return 0; /* already the driver's */
    xddx_wait_begin();
    /* TDFXEnterVT's FIFO step. */
    TDFXInitFifo(&s->screen);
    reclaims++;
    return outcome(p);
}

/* The upstream ResetFifo waits two seconds with each reset asserted.
 * A stopped/reversed platform timer cannot leave a permanent spin here. */
static int reset_wait_error;
static const struct xddx_services *reset_services;
static uint32_t reset_read(void *ctx, uint32_t reg, unsigned width)
{
    if (reset_wait_error) return 0;
    uint32_t v = reset_services->reg_read(ctx, reg, width);
    if (v == UINT32_MAX && (reg == MISCINIT0 || reg == MISCINIT1 || reg == STATUS || reg == SST_FIFO_RDPTRL0)) {
        reset_wait_error = -EIO_;
        if (xddx_current) xddx_current->fault = "engine_reset_read_failed";
        return 0;
    }
    return v;
}
static void reset_write(void *ctx, uint32_t reg, unsigned width, uint32_t v)
{
    if (!reset_wait_error) reset_services->reg_write(ctx, reg, width, v);
}
int ciuki_tdfx_reset_wait(void)
{
    if (reset_wait_error) return reset_wait_error;
    struct xddx *p = xddx_current;
    if (!p || !p->sv || !p->sv->now_us || !p->sv->delay_us) return reset_wait_error = -EIO_;
    uint64_t start = p->sv->now_us(p->sv->ctx), previous = start;
    for (unsigned n = 0; n < 4000; n++) {
        p->sv->delay_us(p->sv->ctx, 1000);
        uint64_t now = p->sv->now_us(p->sv->ctx);
        if (now < previous) return reset_wait_error = -ETIMEDOUT_;
        if (now - start >= 2000000u) return 0;
        previous = now;
    }
    return reset_wait_error = -ETIMEDOUT_;
}
/* Readable context only: command and launch registers are never replayed. */
static const uint32_t engine_registers[] = {
        0x100008, 0x10000c, 0x100010, 0x100014, 0x100018, 0x10001c,
        0x100020, 0x100024, 0x100028, 0x10002c, 0x100030, 0x100034,
        0x100038, 0x10003c, 0x100040, 0x100044, 0x100048, 0x10004c,
        0x100050, 0x100054, 0x100058, 0x10005c, 0x100060, 0x100064,
        0x100068, 0x10006c
};
int tdfx_port_engine_context(struct xddx *p, struct tdfx_engine_context *out)
{
    if (!active(p) || !out || !p->sv || !p->sv->reg_read) return -EINVAL_;
    struct tdfx_engine_context c;
    c.misc0 = p->sv->reg_read(p->sv->ctx, MISCINIT0, 32);
    if (c.misc0 == UINT32_MAX) return -EIO_;
    for (unsigned i = 0; i < sizeof(engine_registers)/sizeof(*engine_registers); i++) {
        c.registers[i] = p->sv->reg_read(p->sv->ctx, engine_registers[i], 32);
        /* Any bit pattern is a legal colour/ROP; use STATUS for bus loss. */
    }
    if (p->sv->reg_read(p->sv->ctx, STATUS, 32) == UINT32_MAX) return -EIO_;
    *out = c;
    return 0;
}
int tdfx_port_reset_fifo(struct xddx *p) { return tdfx_port_reset_fifo_to(p, NULL); }
int tdfx_port_reset_fifo_to(struct xddx *p, const struct tdfx_engine_context *checkpoint)
{
    struct xddx_screen *s = active(p);
    if (!s || p->fault_hold || !p->sv || !p->sv->reg_read || !p->sv->reg_write ||
        !p->sv->now_us || !p->sv->delay_us) return -EINVAL_;
    struct tdfx_engine_context current;
    if (!checkpoint) {
        int e = tdfx_port_engine_context(p, &current);
        if (e) return e;
        checkpoint = &current;
    }
    const char *old_fault = p->fault;
    p->fault = NULL;
    reset_wait_error = 0;
    reset_services = p->sv;
    struct xddx_services guarded = *p->sv;
    guarded.reg_read = reset_read;
    guarded.reg_write = reset_write;
    p->sv = &guarded;
    xddx_wait_begin();
    extern void ciuki_tdfx_reset_fifo(ScrnInfoPtr);
    ciuki_tdfx_reset_fifo(s->scrn);
    int e = reset_wait_error ? reset_wait_error : outcome(p);
    if (!e) {
        /* A Mesa loan changed t->sync to TDFXSync. ResetFifo's internal
         * InstallFifo does not change it back. Use the complete upstream
         * EnterVT FIFO entry point to restore both hardware and dispatch. */
        TDFXInitFifo(&s->screen);
        TDFXPtr t = TDFXPTR(s->scrn);
        t->sync(s->scrn);
        e = outcome(p);
    }
    p->sv = reset_services;
    reset_services = NULL;
    /* Raw platform reads, never xddx's synthetic timeout answers, prove
     * that the old writer stopped before registers or memory are reused. */
    TDFXPtr reset_t = TDFXPTR(s->scrn);
    uintptr_t expected_read = (uintptr_t)reset_t->fifoPtr - (uintptr_t)reset_t->FbBase;
    for (unsigned i = 0; !e && i < 3; i++) {
        uint32_t status = p->sv->reg_read(p->sv->ctx, STATUS, 32);
        uint32_t depth = p->sv->reg_read(p->sv->ctx, SST_FIFO_DEPTH0, 32);
        uint32_t read_a = p->sv->reg_read(p->sv->ctx, SST_FIFO_RDPTRL0, 32);
        uint32_t read_b = p->sv->reg_read(p->sv->ctx, SST_FIFO_RDPTRL0, 32);
        if (status == UINT32_MAX || (status & SST_BUSY) || depth || read_a != read_b ||
            expected_read > UINT32_MAX || read_a != expected_read) e = -EIO_;
    }
    if (!e) {
        for (unsigned i = 0; i <= sizeof(engine_registers)/sizeof(*engine_registers); i++) {
            /* A reset does not exempt restored state from PCI FIFO room. */
            uint64_t start = p->sv->now_us(p->sv->ctx), previous = start;
            unsigned polls = 0;
            for (;;) {
                uint32_t status = p->sv->reg_read(p->sv->ctx, STATUS, 32);
                if (status == UINT32_MAX) { e = -EIO_; break; }
                if (status & 31u) break;
                uint64_t now = p->sv->now_us(p->sv->ctx);
                if (now < previous || now - start > 200000u || ++polls >= 1000000u) { e = -ETIMEDOUT_; break; }
                previous = now;
            }
            if (e) break;
            p->sv->reg_write(p->sv->ctx, i ? engine_registers[i-1] : MISCINIT0, 32,
                            i ? checkpoint->registers[i-1] : checkpoint->misc0);
        }
        for (unsigned i = 0; !e && i <= sizeof(engine_registers)/sizeof(*engine_registers); i++)
            if (p->sv->reg_read(p->sv->ctx, i ? engine_registers[i-1] : MISCINIT0, 32) !=
                (i ? checkpoint->registers[i-1] : checkpoint->misc0)) { e = -EIO_; break; }
    }
    if (e) p->fault = old_fault ? old_fault : "engine_reset_failed";
    else {
        TDFXPtr t = TDFXPTR(s->scrn);
        t->PciCnt = p->sv->reg_read(p->sv->ctx, STATUS, 32) & 31;
        t->prevBlitDest.x1 = t->prevBlitDest.y1 = t->prevBlitDest.x2 = t->prevBlitDest.y2 = 0;
        if (s->xaa) s->xaa->NeedToSync = FALSE;
    }
    return e;
}

void tdfx_port_info(const struct xddx *p, struct tdfx_info *out)
{
    if (!out) return;
    unsigned char *raw = (unsigned char *)out;
    for (size_t i = 0; i < sizeof(*out); i++) raw[i] = 0;
    out->scanout_kept = keep;
    out->kept_loads = kept_loads;
    out->keep_refusal = keep_refusal;
    out->fifo_releases = releases;
    out->fifo_reclaims = reclaims;
    if (!p) return;
    out->state = p->state;
    out->chipset = p->pci.device;
    out->engine_timeouts = p->engine_timeouts;
    out->retrace_timeouts = p->retrace_timeouts;
    out->messages = p->messages;
    out->config_writes = p->config_writes;
    const struct xddx_screen *s = p->current;
    if (!s || !s->scrn || !s->scrn->driverPrivate) return;
    TDFXPtr t = TDFXPTR(s->scrn);
    out->chip_type = t->ChipType;
    out->video_ram_kb = (unsigned)s->scrn->videoRam;
    out->max_clock_khz = (unsigned)t->MaxClock;
    out->primary = t->Primary;
    out->bpp = s->layout.bpp; out->depth = s->layout.depth;
    out->pitch_bytes = (unsigned)t->stride;
    out->fb_offset = (uint32_t)t->fbOffset;
    out->cursor_offset = (uint32_t)t->cursorOffset;
    out->fifo_offset = (uint32_t)t->fifoOffset;
    out->fifo_size = (uint32_t)t->fifoSize;
    out->vidcfg = t->ModeReg.vidcfg;
    out->startaddr = t->ModeReg.startaddr;
    if (p->state == XDDX_ACTIVE && s->scrn->currentMode) {
        out->width = p->mode.width; out->height = p->mode.height; out->refresh = p->mode.refresh;
        out->clock_khz = (unsigned)s->scrn->currentMode->Clock;
    }
    if (!s->open) return;
    out->accel = s->xaa != NULL;
    out->hw_cursor = s->cursor != NULL;
    out->fifo_installed = t->sync != TDFXSync;
}
