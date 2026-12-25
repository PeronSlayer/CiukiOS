/* Driver descriptor and lifecycle on shared xddx. SPDX-License-Identifier: MIT */
#include "config.h"
#undef malloc
#undef calloc
#undef realloc
#undef free
#include "xddx.h"
#include "cir.h"
#define _ALP_PRIVATE_
#include "alp.h"
#include "cirrus_port.h"
extern DriverRec CIRRUS;
static bool keep;
static bool laguna(unsigned device) { return device == 0xd0 || device == 0xd4 || device == 0xd5 || device == 0xd6; }
extern void ciuki_cirrus_laguna_info(ScrnInfoPtr, struct cirrus_info *);
extern int ciuki_cirrus_laguna_keep(ScrnInfoPtr);
int ciuki_cirrus_kept(void) { return keep; }
static bool writes_allowed(void) { return !xddx_current || !xddx_current->fault; }
/* Shared native I2C/DDC/EDID monitor modules (fx-xddxinteg; formerly the
 * XDDX_NATIVE_DDC build flag with a Cirrus-only monitor.c). */
static bool driver_i2c(void) { return true; }
static bool driver_ddc(void) { return true; }
/* Read-only check of the existing scanout. Registers retain the driver's
 * own SavedReg/ModeReg state (AlpSave/LgSave); only explicit modes execute
 * the mode-setting half of the upstream ModeInit. */
int ciuki_cirrus_keep(ScrnInfoPtr s)
{
    if (!keep) return 0;
    CirPtr c = CIRPTR(s);
    vgaHWPtr h = VGAHWPTR(s);
    if (!c || !h || !s->currentMode) return -1;
    if (laguna(c->Chipset)) return ciuki_cirrus_laguna_keep(s);
    unsigned sr7 = h->readSeq(h, 7), fmt = sr7 & 0x0e;
    unsigned bytes = (unsigned)s->bitsPerPixel / 8;
    unsigned pitch = ((unsigned)h->readCrtc(h, 0x13) |
        (unsigned)(h->readCrtc(h, 0x1b) & 0x10) << 4 |
        (unsigned)(h->readCrtc(h, 0x1b) & 0x40) << 3) * 8;
    unsigned width = ((unsigned)h->readCrtc(h, 1) + 1) * 8;
    unsigned overflow = h->readCrtc(h, 7);
    unsigned height = (unsigned)h->readCrtc(h, 0x12) | (overflow & 2) << 7 | (overflow & 0x40) << 3;
    height++;
    bool format = bytes == 1 ? fmt == 0 : bytes == 2 ? fmt == 2 || fmt == 6 : bytes == 3 ? fmt == 4 : fmt == 8;
    if (!(sr7 & 1) || !format || pitch != (unsigned)s->displayWidth * bytes ||
        width != (unsigned)s->currentMode->HDisplay || height != (unsigned)s->currentMode->VDisplay ||
        h->readCrtc(h, 0x0c) || h->readCrtc(h, 0x0d) || (h->readCrtc(h, 0x1b) & 0x0d) ||
        (h->readCrtc(h, 0x1d) & 0x80) || (c->UseMMIO && (h->readSeq(h, 0x17) & 0x44) != 0x44)) return -1;
    c->pitch = (int)pitch;
    s->vtSema = TRUE;
    return 1;
}
bool cirrus_port_device(uint16_t vendor, uint16_t device)
{
    if (vendor != 0x1013) return false;
    for (PciChipsets *p = CIRPciChipsets; p->PCIid != -1; p++)
        if (p->PCIid == device) return true;
    return false;
}
int cirrus_port_mode_valid(uint16_t device, const struct xddx_layout *l, const struct xddx_mode *m, unsigned kb)
{
    if (!cirrus_port_device(0x1013, device) || !l || !m ||
        !((l->bpp == 8 && l->depth == 8) || (l->bpp == 16 && (l->depth == 15 || l->depth == 16)) ||
          ((l->bpp == 24 || l->bpp == 32) && l->depth == 24)) ||
        l->pitch_pixels < m->width || l->pitch_pixels < 256 || l->pitch_pixels > 2048 ||
        m->height < 128 || m->height > 2048 || !m->width ||
        (kb && (uint64_t)l->pitch_pixels * (l->bpp / 8) * m->height + 1024 > (uint64_t)kb * 1024)) return -22;
    /* Upstream MaxClocks tables indexed by framebuffer storage, not depth. */
    static const int clocks[][4] = {{85500,50000,28500,0}, {135100,85500,85500,0},
        {200000,200000,135100,135100}, {80100,80100,80100,80100},
        {170000,135100,135100,85500}, {250000,170000,170000,135100}};
    unsigned table = device == 0xbc ? 2 : device < 0xa0 ? 3 :
        device == 0xd0 ? 4 : laguna(device) ? 5 : device == 0xac || device == 0xb8 ? 1 : 0;
    unsigned col = l->bpp == 8 ? 0 : l->bpp == 16 ? 1 : l->bpp == 24 ? 2 : 3;
    int limit = clocks[table][col];
    if (!limit) return -22;
    /* A non-catalogue size can be supplied by upstream EDID mode parsing.
     * PreInit and ValidMode decide its exact timings before ScreenInit. */
    if (!xddx_default_mode(m, 0, 1000000, 8192, 8192)) return 0;
    return xddx_default_mode(m, 12000, limit, 4096, 4096) ? 0 : -22;
}
static void generation_end(ScrnInfoPtr s, bool failed)
{
    CirPtr c = CIRPTR(s);
    if (!c) return;
    if (failed && c->AccelInfoRec) { XAADestroyInfoRec(c->AccelInfoRec); c->AccelInfoRec = NULL; }
    c->CursorInfoRec = NULL;
}
static int last_row(ScrnInfoPtr s) { return s->virtualY - 1; }
static bool kept(void) { return keep; }
static const char *const modules[] = {"cirrus_alpine", "cirrus_laguna", "ddc", NULL};
static const char *const *driver_modules(void) { return modules; }
static const struct xddx_wait waits[] = {
    {0x140, 32, true, 0, 0, 0}, {0x40, 32, true, 0, 0, 0},
    {0x400, 8, true, 0, 0, 0}, {0x404, 8, true, 255, 0, 0}
};
static const struct xddx_wait indexed_status = {XDDX_WAIT_PORT | 0x3cf, 8, true, 0, 0, 0};
static const struct xddx_wait *indexed_wait(unsigned long port, unsigned width)
{
    struct xddx *p = xddx_current;
    return p && width == 8 && port == 0x3cf && p->sv->port_in(p->sv->ctx, 0x3ce) == 0x31 ? &indexed_status : NULL;
}
/* The port's server hooks (xddx.h struct xddx_hooks; fx-xddxinteg round 5:
 * one X server for every port, so they are registered, not link-time). */
static const struct xddx_hooks hooks = {.driver_i2c = driver_i2c, .driver_ddc = driver_ddc,
    .driver_modules = driver_modules, .indexed_wait = indexed_wait, .writes_allowed = writes_allowed};
static const struct xddx_driver driver = {&CIRRUS, waits, sizeof(waits)/sizeof(*waits),
    cirrus_port_mode_valid, generation_end, last_row, kept, &hooks};
int cirrus_port_open(const struct xddx_pci *pci, const struct xddx_services *sv,
                     const struct xddx_option *o, unsigned n, struct xddx **out)
{ return xddx_open(&driver, pci, sv, o, n, out); }
int cirrus_port_enter(struct xddx *p, const struct xddx_layout *l, const struct xddx_mode *m)
{
    if (keep && p && p->current) { int e = xddx_close(p); if (e) return e; }
    keep = false;
    return xddx_enter(p, l, m);
}
int cirrus_port_attach(struct xddx *p, const struct xddx_layout *l, const struct xddx_mode *m)
{
    if (!p || p != xddx_current || !l || !m) return -22;
    if (p->current) { int e = xddx_close(p); if (e) return e; }
    keep = true;
    return xddx_enter(p, l, m);
}
void cirrus_port_info(const struct xddx *p, struct cirrus_info *out)
{
    *out = (struct cirrus_info){0};
    if (!p) return;
    out->state = p->state; out->chipset = p->pci.device; out->scanout_kept = keep;
    out->engine_timeouts = p->engine_timeouts; out->retrace_timeouts = p->retrace_timeouts;
    if (!p->current || !p->current->scrn) return;
    ScrnInfoPtr s = p->current->scrn;
    CirPtr c = CIRPTR(s);
    if (!c) return;
    out->video_ram_kb = (unsigned)s->videoRam;
    out->width = p->mode.width; out->height = p->mode.height;
    out->bpp = (unsigned)s->bitsPerPixel; out->depth = (unsigned)s->depth;
    out->pitch_bytes = (unsigned)s->displayWidth * out->bpp / 8;
    out->accel = c->AccelInfoRec != NULL; out->hw_cursor = c->CursorInfoRec != NULL;
    out->mmio = c->UseMMIO;
    if (laguna(c->Chipset)) ciuki_cirrus_laguna_info(s, out);
    else if (c->chip.alp) {
        AlpPtr a = ALPPTR(c);
        out->cursor_offset = a->HWCursorBits ? (unsigned)(a->HWCursorBits - (unsigned char *)c->FbBase) : 0;
        out->cursor_width = (unsigned)a->CursorWidth; out->cursor_height = (unsigned)a->CursorHeight;
        out->lcd_width = (unsigned)a->lcdWidth; out->lcd_height = (unsigned)a->lcdHeight;
    }
}
int cirrus_port_leave(struct xddx *p) { return xddx_leave(p); }
int cirrus_port_close(struct xddx *p) { return xddx_close(p); }
void cirrus_port_destroy(struct xddx *p) { xddx_destroy(p); keep = false; }
const char *cirrus_port_fault(const struct xddx *p) { return xddx_fault(p); }
void cirrus_port_fault_clear(struct xddx *p) { xddx_fault_clear(p); }
int cirrus_port_sync(struct xddx *p) { return xddx_sync(p); }
int cirrus_port_fill(struct xddx *p, int x, int y, int w, int h, uint32_t v) { return xddx_fill(p,x,y,w,h,v); }
int cirrus_port_copy(struct xddx *p, int sx, int sy, int dx, int dy, int w, int h) { return xddx_copy(p,sx,sy,dx,dy,w,h); }
int cirrus_port_pattern(struct xddx *p, int x, int y, int w, int h, const uint8_t b[8], uint32_t f, uint32_t v)
{ return xddx_pattern(p,x,y,w,h,b,f,v); }
int cirrus_port_cursor_image(struct xddx *p, const uint8_t s[512], const uint8_t m[512]) { return xddx_cursor_image(p,s,m); }
int cirrus_port_cursor_colors(struct xddx *p, uint32_t b, uint32_t f) { return xddx_cursor_colors(p,b,f); }
int cirrus_port_cursor_move(struct xddx *p, int x, int y) { return xddx_cursor_move(p,x,y); }
int cirrus_port_cursor_show(struct xddx *p, bool show) { return xddx_cursor_show(p,show); }
int cirrus_port_dpms(struct xddx *p, int m) { return xddx_dpms(p,m); }
int cirrus_port_palette(struct xddx *p, unsigned f, unsigned n, const uint8_t *v) { return xddx_palette(p,f,n,v); }

int cirrus_port_resident_rows(struct xddx *p, unsigned rows)
{ return xddx_resident_rows(p, rows); }
int cirrus_port_adjust_frame(struct xddx *p, unsigned row)
{ return xddx_adjust_frame(p, row); }
int cirrus_port_wait_vblank(struct xddx *p)
{ return xddx_wait_vblank(p); }
/* Address bits from the upstream AdjustFrame above. The fatal path cannot
 * call that entry point: it may poll retrace or move a cursor. Direct owner
 * services bypass the ordinary DDX fault latch and preserve unrelated bits. */
void cirrus_port_home(struct xddx *p)
{
    if (!p || !p->current || !p->sv) return;
    const struct xddx_services *sv = p->sv;
    uint16_t cr = (sv->port_in(sv->ctx, 0x3cc) & 1) ? 0x3d4 : 0x3b4;
    uint8_t previous = sv->port_in(sv->ctx, cr);
    sv->port_out(sv->ctx, cr, 0x0c); sv->port_out(sv->ctx, cr + 1, 0);
    sv->port_out(sv->ctx, cr, 0x0d); sv->port_out(sv->ctx, cr + 1, 0);
    sv->port_out(sv->ctx, cr, 0x1b);
    uint8_t value = sv->port_in(sv->ctx, cr + 1) & 0xf2;
    sv->port_out(sv->ctx, cr + 1, value);
    sv->port_out(sv->ctx, cr, 0x1d);
    value = sv->port_in(sv->ctx, cr + 1) & (laguna(p->pci.device) ? 0xe7 : 0x7f);
    sv->port_out(sv->ctx, cr + 1, value);
    sv->port_out(sv->ctx, cr, previous);
}
