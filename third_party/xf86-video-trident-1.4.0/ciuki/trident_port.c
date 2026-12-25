/* Driver descriptor and lifecycle bookkeeping, no chip programming. SPDX-License-Identifier: MIT */
#include "config.h"
#undef malloc
#undef calloc
#undef realloc
#undef free
#include "xddx.h"
#include "trident.h"
#include "trident_regs.h"
#include "trident_port.h"
extern DriverRec TRIDENT;
static bool driver_i2c(void) { return true; } /* shared xddx/i2c.c capability */
static bool driver_ddc(void) { return true; } /* shared xddx/ddc.c: native DDC2 (fx-xddxinteg) */

static bool device_valid(uint16_t id)
{
    switch (id) {
    case 0x9880: case 0x9540: case 0x8400: case 0x8420: case 0x8500: case 0x8520:
    case 0x8600: case 0x8620: case 0x9910: case 0x8820: case 0x2100: case 0x2200: return true;
    default: return false;
    }
}
int trident_port_mode_valid(uint16_t id, const struct xddx_layout *l, const struct xddx_mode *m, unsigned kb)
{
    if (!device_valid(id) || !l || !m) return -22;
    if (!((l->bpp == 8 && l->depth == 8) || (l->bpp == 16 && (l->depth == 15 || l->depth == 16)) ||
          ((l->bpp == 24 || l->bpp == 32) && l->depth == 24))) return -22;
    unsigned bytes = l->bpp / 8;
    if (l->pitch_pixels < 256 || l->pitch_pixels > 4096 || m->width > l->pitch_pixels ||
        m->height < 128 || m->height > 2047 || ((l->pitch_pixels * bytes) & 7)) return -22;
    if (kb && (kb < 4 || (uint64_t)l->pitch_pixels * bytes * m->height > (uint64_t)kb * 1024 - 4096)) return -22;
    return xddx_default_mode(m, 12000, l->bpp == 32 ? 115000 : 230000, 4096, 2048) ? 0 : -22;
}
static void generation_end(ScrnInfoPtr scrn, bool failed)
{
    TRIDENTPtr t = TRIDENTPTR(scrn);
    if (!t) return;
    if (failed) {
        xddx_free(t->EXADriverPtr); t->EXADriverPtr = NULL;
        if (t->AccelInfoRec) XAADestroyInfoRec(t->AccelInfoRec);
        if (t->CursorInfoRec) xf86DestroyCursorInfoRec(t->CursorInfoRec);
        xddx_free(t->DGAModes);
        xddx_free(t->ShadowPtr);
    }
    t->AccelInfoRec = NULL; t->CursorInfoRec = NULL;
    t->DGAModes = NULL; t->ShadowPtr = NULL;
    for (unsigned i = 0; i < 2; i++) { xddx_free(t->XAAScanlineColorExpandBuffers[i]); t->XAAScanlineColorExpandBuffers[i] = NULL; }
    for (unsigned i = 0; i < 1; i++) { xddx_free(t->XAAImageScanlineBuffer[i]); t->XAAImageScanlineBuffer[i] = NULL; }
    if (t->DDC) xf86DestroyI2CBusRec(t->DDC, TRUE, TRUE);
    t->DDC = NULL;
    xddx_free(t->adaptor); t->adaptor = NULL;
    /* The driver frees its cursor record in CloseScreen; don't free it twice. */
    xddx_screen(scrn)->cursor = NULL;
}
static int last_row(ScrnInfoPtr scrn) { return scrn->virtualY - 1; }
static const struct xddx_wait waits[] = {
    {0x2120,32,true,0,0,0}, {0x2120,8,true,0,0,0},
    {0x2164,32,true,0,0,0},
    {0x3da,8,false,0,8,0}, {0x3ba,8,false,0,8,0},
    {XDDX_WAIT_PORT|0x3da,8,false,0,8,0}, {XDDX_WAIT_PORT|0x3ba,8,false,0,8,0},
};
static const char *const modules[] = {"ddc", NULL};
static const char *const *driver_modules(void) { return modules; }
/* The port's server hooks (xddx.h struct xddx_hooks; fx-xddxinteg round 5:
 * one X server for every port, so they are registered, not link-time). */
static const struct xddx_hooks hooks = {.driver_i2c = driver_i2c, .driver_ddc = driver_ddc,
    .driver_modules = driver_modules};
static const struct xddx_driver driver = {&TRIDENT, waits, sizeof(waits)/sizeof(*waits),
    trident_port_mode_valid, generation_end, last_row, NULL, &hooks};
int trident_port_open(const struct xddx_pci *pci, const struct xddx_services *sv,
    const struct xddx_option *options, unsigned count, struct xddx **out)
{
    if (!out || (count && !options)) return -22;
    if (!pci || pci->vendor != 0x1023 || !device_valid(pci->device)) return -19;
    for (unsigned i=0; i<count; i++) if (!xf86NameCmp(options[i].name, "AccelMethod") &&
        options[i].value && !xf86NameCmp(options[i].value, "EXA") &&
        (pci->device == 0x9910 || pci->device == 0x8820)) return -95;
    return xddx_open(&driver, pci, sv, options, count, out);
}
void trident_port_destroy(struct xddx *p) { xddx_destroy(p); }
const char *trident_port_fault(const struct xddx *p) { return xddx_fault(p); }
void trident_port_fault_clear(struct xddx *p) { xddx_fault_clear(p); }
int trident_port_enter(struct xddx *p, const struct xddx_layout *l, const struct xddx_mode *m) { return xddx_enter(p, l, m); }
int trident_port_leave(struct xddx *p) { return xddx_leave(p); }
int trident_port_close(struct xddx *p) { return xddx_close(p); }
int trident_port_sync(struct xddx *p) { return xddx_sync(p); }
int trident_port_restore2d(struct xddx *p)
{
    if (!p || p != xddx_current || p->state != XDDX_ACTIVE || !p->current ||
        !p->current->open || !p->current->scrn || !p->current->scrn->driverPrivate)
        return -22;
    TRIDENTPtr t = TRIDENTPTR(p->current->scrn);
    if ((p->pci.device != 0x8500 && p->pci.device != 0x9910) ||
        !p->current->xaa || p->current->exa || t->AccelInfoRec != p->current->xaa ||
        !t->InitializeAccelerator) return -95;
    if (p->fault || p->engine_timeouts) return -5;
    xddx_wait_begin();
    /* The original initializer restores 2D pitch, bases and engine mode.
     * Invoke its own clipping hook as well, keeping its software cache
     * consistent. No outer stop/sync/DRI-close reentry. */
    t->InitializeAccelerator(p->current->scrn);
    if (p->current->xaa->DisableClipping)
        p->current->xaa->DisableClipping(p->current->scrn);
    return p->fault || p->engine_timeouts ? -5 : 0;
}
int trident_port_fill(struct xddx *p, int x, int y, int w, int h, uint32_t pixel) { return xddx_fill(p, x, y, w, h, pixel); }
int trident_port_copy(struct xddx *p, int sx, int sy, int dx, int dy, int w, int h) { return xddx_copy(p, sx, sy, dx, dy, w, h); }
int trident_port_pattern(struct xddx *p, int x, int y, int w, int h, const uint8_t pattern[8], uint32_t fg, uint32_t bg) { return xddx_pattern(p, x, y, w, h, pattern, fg, bg); }
int trident_port_expand(struct xddx *p, int x, int y, int w, int h, const uint8_t *bits, unsigned stride, uint32_t fg, uint32_t bg) { return xddx_expand(p, x, y, w, h, bits, stride, fg, bg); }
int trident_port_image(struct xddx *p, int x, int y, int w, int h, const void *rows, unsigned stride, int rop) { return xddx_image(p, x, y, w, h, rows, stride, rop); }
int trident_port_cursor_image(struct xddx *p, const uint8_t source[64 * 8], const uint8_t mask[64 * 8]) { return xddx_cursor_image(p, source, mask); }
int trident_port_cursor_colors(struct xddx *p, uint32_t bg, uint32_t fg) { return xddx_cursor_colors(p, bg, fg); }
int trident_port_cursor_move(struct xddx *p, int x, int y) { return xddx_cursor_move(p, x, y); }
int trident_port_cursor_show(struct xddx *p, bool show) { return xddx_cursor_show(p, show); }
int trident_port_dpms(struct xddx *p, int mode) { return xddx_dpms(p, mode); }
int trident_port_blank(struct xddx *p, bool blank) { return xddx_blank(p, blank); }
int trident_port_palette(struct xddx *p, unsigned first, unsigned count, const uint8_t *rgb) { return xddx_palette(p, first, count, rgb); }
void trident_port_info(const struct xddx *p, struct trident_info *out)
{
    if (!out) return;
    unsigned char *raw = (unsigned char *)out;
    for (size_t i = 0; i < sizeof(*out); i++) raw[i] = 0;
    if (!p) return;
    out->state = p->state; out->chipset = p->pci.device;
    out->engine_timeouts = p->engine_timeouts; out->retrace_timeouts = p->retrace_timeouts;
    out->messages = p->messages;
    const struct xddx_screen *s = p->current;
    if (!s || !s->scrn || !s->scrn->driverPrivate) return;
    TRIDENTPtr t = TRIDENTPTR(s->scrn);
    out->video_ram_kb = s->scrn->videoRam;
    out->width = p->mode.width; out->height = p->mode.height;
    out->bpp = s->layout.bpp; out->depth = s->layout.depth;
    out->pitch_bytes = s->scrn->displayWidth * (s->layout.bpp/8);
    out->cursor_offset = t->CursorOffset;
    out->panel = t->lcdActive;
    out->panel_width = t->panelWidth; out->panel_height = t->panelHeight;
    if (!s->open) return;
    out->accel = s->xaa != NULL || s->exa != NULL; out->hw_cursor = s->cursor != NULL && !(t->MUX && s->layout.bpp == 8);
    if (out->hw_cursor && t->FbBase) out->cursor_image = (const volatile unsigned char *)t->FbBase + t->CursorOffset;
    out->solid_fill = s->exa || (s->xaa && s->xaa->SetupForSolidFill && s->xaa->SubsequentSolidFillRect);
    out->pattern_fill = s->xaa && s->xaa->SetupForMono8x8PatternFill && s->xaa->SubsequentMono8x8PatternFillRect;
}

int trident_port_resident_rows(struct xddx *p, unsigned rows)
{ return xddx_resident_rows(p, rows); }
int trident_port_adjust_frame(struct xddx *p, unsigned row)
{ return xddx_adjust_frame(p, row); }
int trident_port_wait_vblank(struct xddx *p)
{ return xddx_wait_vblank(p); }
/* Address bits from the upstream AdjustFrame above. The fatal path cannot
 * call that entry point: it may poll retrace or move a cursor. Direct owner
 * services bypass the ordinary DDX fault latch and preserve unrelated bits. */
void trident_port_home(struct xddx *p)
{
    if (!p || !p->current || !p->sv) return;
    const struct xddx_services *sv = p->sv;
    uint16_t cr = (sv->port_in(sv->ctx, 0x3cc) & 1) ? 0x3d4 : 0x3b4;
    uint8_t previous = sv->port_in(sv->ctx, cr);
    sv->port_out(sv->ctx, cr, 0x0c); sv->port_out(sv->ctx, cr + 1, 0);
    sv->port_out(sv->ctx, cr, 0x0d); sv->port_out(sv->ctx, cr + 1, 0);
    sv->port_out(sv->ctx, cr, CRTCModuleTest);
    uint8_t value = sv->port_in(sv->ctx, cr + 1) & 0xdf;
    sv->port_out(sv->ctx, cr + 1, value);
    sv->port_out(sv->ctx, cr, CRTHiOrd);
    value = sv->port_in(sv->ctx, cr + 1) & 0xf8;
    sv->port_out(sv->ctx, cr + 1, value);
    sv->port_out(sv->ctx, cr, previous);
}
