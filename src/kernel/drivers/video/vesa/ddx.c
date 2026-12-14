/* Generic VESA display driver: the X.Org xf86-video-vesa 2.3.0 DDX and the
 * xorg-server 1.7.7 VBE module, compiled from their pristine sources
 * (third_party/xf86-video-vesa-2.3.0, third_party/xorg-server-headers),
 * plus the X server services they call. This file is the glue only: it holds
 * no VBE call and no register programming of its own. Every INT 10h request,
 * VGA port access and window write below comes from the upstream functions
 * included at the end. docs/design/vesa-ddx-port.md lists the mapping.
 *
 * One translation unit, freestanding, integer only; the same file is the
 * host model under tests/host/vesa_ddx_test.c.
 * SPDX-License-Identifier: MIT */
/* Server-service signatures are fixed by the upstream callers. */
#pragma clang diagnostic ignored "-Wunused-parameter"
#include "ddx.h"
#include "../xddx/include/xserver.h"
#define XDDX_ENTRIES VESA_DDX_ENTRIES

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wtautological-compare"
#pragma clang diagnostic ignored "-Wtype-limits"
#pragma clang diagnostic ignored "-Wpointer-sign"
#pragma clang diagnostic ignored "-Wmissing-field-initializers"
#pragma clang diagnostic ignored "-Wunused-but-set-variable"
#pragma clang diagnostic ignored "-Wimplicit-fallthrough"
#pragma clang diagnostic ignored "-Wmissing-braces"
#pragma clang diagnostic ignored "-Wmisleading-indentation"
#pragma clang diagnostic ignored "-Wpragma-pack"
#pragma clang diagnostic ignored "-Wcast-align"
#pragma clang diagnostic ignored "-Waddress-of-packed-member"
#define DEBUG_VERB 2 /* vesa.c defines it; vbeModes.c takes it from the server headers */
#include "../xddx/gen/vbe.h.inc"
#include "../xddx/gen/vbeModes.h.inc"
#include "../../../../../third_party/xf86-video-vesa-2.3.0/ciuki/gen/vesa.h.inc"
#include "../xddx/gen/vbe.c.inc"
#include "../xddx/gen/vbeModes.c.inc"
#undef DEBUG_VERB
#include "../../../../../third_party/xf86-video-vesa-2.3.0/ciuki/gen/vesa.c.inc"
#pragma clang diagnostic pop

#include "../xddx/server.inc"

/* ------------------------------------------------------------------------
 * Lifecycle: the server side of probe, PreInit, ScreenInit, mode switches,
 * VT switches and regeneration.
 * ------------------------------------------------------------------------ */
static bool xddx_pci_match(void)
{
    if (!xddx.pci_present) return false;
    for (const struct pci_id_match *m = VESA.supported_devices;
         m && (m->vendor_id || m->device_id || m->subvendor_id); m++)
        if ((m->vendor_id == PCI_MATCH_ANY || m->vendor_id == xddx.pci.vendor_id) &&
            (m->device_id == PCI_MATCH_ANY || m->device_id == xddx.pci.device_id) &&
            (xddx.pci.device_class & m->device_class_mask) == m->device_class) return true;
    return false;
}
static void xddx_destroy(int index)
{
    struct xddx_screen *s = &xddx.screens[index];
    xddx_real_free_owner(index);
    xddx_free_owner(index);
    memset(s, 0, sizeof(*s));
    xddx.table[index] = 0;
}
static bool xddx_config_same(const struct xddx_screen *s, const struct vesa_ddx_request *q)
{
    if (!s->used || s->bpp != q->bpp || s->linear != q->linear || s->timed != (q->crtc != 0)) return false;
    if ((s->timed || !s->linear) && (s->width != q->width || s->height != q->height)) return false;
    if (s->timed) for (unsigned i = 0; i < 59; i++) if (s->crtc[i] != q->crtc[i]) return false;
    return true;
}
static unsigned xddx_u16(const uint8_t *p) { return p[0] | (unsigned)p[1] << 8; }
/* Configure a screen and run the driver's probe and PreInit on it. */
static int xddx_create(int index, const struct vesa_ddx_request *q)
{
    struct xddx_screen *s = &xddx.screens[index];
    memset(s, 0, sizeof(*s));
    s->used = true; s->bpp = q->bpp; s->linear = q->linear; s->timed = q->crtc != 0;
    if (s->timed || !s->linear) { s->width = q->width; s->height = q->height; }
    s->scrn.scrnIndex = index;
    s->screen.myNum = index;
    s->entity.index = index;
    s->entity.location.type = xddx.pci_matched ? BUS_PCI : BUS_NONE;
    s->entities[0] = index;
    s->scrn.entityList = s->entities;
    s->conf.monitor = &s->monitor;
    s->scrn.confScreen = &s->conf;
    s->scrn.display = &s->disp;
    s->scrn.imageByteOrder = 0;
    /* Monitor section: no sync ranges are configured. Like upstream, the
     * PanelID branch or xf86ValidateModes supplies them. */
    if (s->timed) {
        /* The requested timing is the monitor's only mode (a Modeline). */
        memcpy(s->crtc, q->crtc, 59);
        DisplayModePtr m = &s->ddc_mode;
        m->type = M_T_DRIVER;
        m->HDisplay = q->width; m->VDisplay = q->height;
        m->HTotal = (int)xddx_u16(s->crtc); m->HSyncStart = (int)xddx_u16(s->crtc + 2); m->HSyncEnd = (int)xddx_u16(s->crtc + 4);
        m->VTotal = (int)xddx_u16(s->crtc + 6); m->VSyncStart = (int)xddx_u16(s->crtc + 8); m->VSyncEnd = (int)xddx_u16(s->crtc + 10);
        m->Flags = (s->crtc[12] & CRTC_NHSYNC ? V_NHSYNC : V_PHSYNC) | (s->crtc[12] & CRTC_NVSYNC ? V_NVSYNC : V_PVSYNC) |
                   (s->crtc[12] & CRTC_INTERLACE ? V_INTERLACE : 0) | (s->crtc[12] & CRTC_DBLSCAN ? V_DBLSCAN : 0);
        uint32_t hz = s->crtc[13] | (uint32_t)s->crtc[14] << 8 | (uint32_t)s->crtc[15] << 16 | (uint32_t)s->crtc[16] << 24;
        m->Clock = (int)(hz / 1000);
        if (m->HTotal <= 0 || m->VTotal <= 0 || !m->Clock) return -XDDX_EINVAL;
        s->monitor.Modes = s->monitor.Last = m;
    }
    if (s->timed || !s->linear) {
        /* Display subsection: Modes "WxH", Virtual W H. */
        char *end = xddx_decimal(s->name, q->width);
        *end++ = 'x';
        *xddx_decimal(end, q->height) = 0;
        s->names[0] = s->name;
        s->disp.modes = s->names;
        s->disp.virtualX = q->width; s->disp.virtualY = q->height;
    }
    xddx.table[index] = &s->scrn;
    xddx.creating = index;
    xddx.owner = index;
    xddx_trace(VESA_DDX_PROBE);
    Bool found;
    if (xddx.pci_matched) found = VESA.PciProbe(&VESA, index, &xddx.pci, 0);
    else {
        /* An adapter the PCI match table does not cover (no PCI display
         * function, or another display class): the entity is configured
         * without PCI data, which VESAMapVidMem supports. */
        found = xf86ConfigPciEntity(0, 0, index, 0, 0, 0, 0, 0, 0) != 0;
        if (found) VESAInitScrn(&s->scrn);
    }
    xddx.creating = -1;
    if (!found || !s->scrn.PreInit) return -XDDX_ENODEV;
    xddx_trace(VESA_DDX_PREINIT);
    xddx.preinits++;
    Bool ok = s->scrn.PreInit(&s->scrn, 0);
    VESAPtr pVesa = s->scrn.driverPrivate;
    if (pVesa && pVesa->vbeInfo) {
        xddx.vbe_version = pVesa->vbeInfo->VESAVersion;
        xddx.vram_bytes = (uint32_t)pVesa->vbeInfo->TotalMemory * 65536u;
    }
    if (xddx.error) return xddx.error;
    if (!ok || !s->scrn.modes) return -XDDX_EOPNOTSUPP;
    if (s->timed && xddx.sv.timing_allowed) {
        /* The CRTC blocks now carry the BIOS's own clock. The display
         * catalogue checks it against the monitor before any mode set. */
        DisplayModePtr p = s->scrn.modes;
        do {
            const VbeCRTCInfoBlock *block = ((VbeModeInfoData *)p->Private)->block;
            if (block && !xddx.sv.timing_allowed(xddx.sv.ctx, block->PixelClock, block->HorizontalTotal, block->VerticalTotal))
                return -XDDX_EOPNOTSUPP;
            p = p->next;
        } while (p != s->scrn.modes);
    }
    s->preinit = true;
    xddx.screen_count++;
    return 0;
}
static DisplayModePtr xddx_find(struct xddx_screen *s, unsigned number)
{
    DisplayModePtr p = s->scrn.modes;
    if (!p) return 0;
    do {
        if ((unsigned)(((VbeModeInfoData *)p->Private)->mode & 0x7ff) == number) return p;
        p = p->next;
    } while (p != s->scrn.modes);
    return 0;
}
/* The screen pixmap follows the mode (no virtual desktop larger than it). */
static void xddx_resize(struct xddx_screen *s, DisplayModePtr mode)
{
    s->scrn.virtualX = mode->HDisplay; s->scrn.virtualY = mode->VDisplay;
    s->scrn.displayWidth = mode->HDisplay;
    s->scrn.frameX0 = s->scrn.frameY0 = 0;
}
/* Resources of one server generation that upstream leaves to the server. */
static void xddx_generation_end(struct xddx_screen *s)
{
    VESAPtr pVesa = s->scrn.driverPrivate;
    int owner = xddx.owner;
    xddx.owner = (int)(s - xddx.screens);
    VESAUnmapVidMem(&s->scrn); /* no-op when VESACloseScreen already did */
    if (pVesa->state) xf86Int10FreePages(0, pVesa->state, pVesa->stateSize / 4096 + 1);
    pVesa->state = 0; pVesa->stateSize = 0; pVesa->statePage = 0;
    xfree(pVesa->pstate); pVesa->pstate = 0;
    xfree(pVesa->savedPal); pVesa->savedPal = 0;
    if (pVesa->pVbe) vbeFree(pVesa->pVbe);
    pVesa->pVbe = 0;
    pVesa->mapPhys = 0; pVesa->curBank = 0;
    s->initialized = s->away = false;
    s->load_palette = 0; s->dpms = 0; s->dga = 0; s->fb_bits = 0;
    s->shadow_update = 0; s->shadow_window = 0;
    xddx.owner = owner;
    xddx.current = -1;
}
static int xddx_close(struct xddx_screen *s)
{
    xddx_trace(VESA_DDX_CLOSESCREEN);
    if (s->screen.CloseScreen) (void)s->screen.CloseScreen(s->screen.myNum, &s->screen);
    xddx_generation_end(s);
    return xddx.error;
}
static int xddx_screen_init(struct xddx_screen *s, DisplayModePtr mode)
{
    int index = s->screen.myNum;
    s->scrn.pScreen = &s->screen;
    s->scrn.currentMode = mode;
    xddx_resize(s, mode);
    s->screen.CloseScreen = xddx_base_close;
    s->screen.CreateScreenResources = xddx_base_resources;
    s->screen.GetScreenPixmap = xddx_base_pixmap;
    s->scrn.EnableDisableFBAccess = xddx_base_access;
    s->scrn.vtSema = FALSE;
    xddx.current = index;
    xddx_trace(VESA_DDX_SCREENINIT);
    Bool ok = s->scrn.ScreenInit(index, &s->screen, 0, 0);
    if (ok && !xddx.error) ok = s->screen.CreateScreenResources(&s->screen);
    if (!ok || xddx.error) {
        /* A real server aborts here. Release the generation; the caller
         * restores a known mode through a fresh ScreenInit. */
        s->scrn.vtSema = FALSE;
        if (s->screen.CloseScreen != xddx_base_close) (void)s->screen.CloseScreen(index, &s->screen);
        xddx_generation_end(s);
        return xddx.error ? xddx.error : -XDDX_EIO;
    }
    s->initialized = true; s->away = false;
    /* dix/main.c: the server unblanks once the screens are initialized. */
    xddx_trace(VESA_DDX_SAVESCREEN);
    (void)s->screen.SaveScreen(&s->screen, SCREEN_SAVER_FORCER);
    return xddx.error;
}
static int xddx_report(struct xddx_screen *s, DisplayModePtr mode, struct vesa_ddx_result *out)
{
    VESAPtr pVesa = s->scrn.driverPrivate;
    VbeModeInfoData *data = (VbeModeInfoData *)mode->Private;
    int current = 0, number = data->mode & 0x7ff;
    if (!out) return 0;
    memset(out, 0, sizeof(*out));
    if (!VBEGetVBEMode(pVesa->pVbe, &current)) return xddx.error ? xddx.error : -XDDX_EIO;
    VbeModeInfoBlock *block = VBEGetModeInfo(pVesa->pVbe, number);
    if (!block) return xddx.error ? xddx.error : -XDDX_EIO;
    memcpy(out->info, pVesa->pVbe->memory, 256);
    VBEFreeModeInfo(block);
    out->current = (uint16_t)current;
    out->linear = pVesa->mapPhys != 0xa0000;
    out->dac_bits = xddx.dac_bits;
    if (data->block && data->block->HorizontalTotal && data->block->VerticalTotal) {
        unsigned long long total = (unsigned long long)data->block->HorizontalTotal * data->block->VerticalTotal;
        out->refresh_millihz = (uint32_t)(((unsigned long long)data->block->PixelClock * 1000 + total / 2) / total);
    }
    return 0;
}
static bool xddx_services_complete(const struct xddx_services *sv)
{
    return sv && sv->int10 && sv->real_alloc && sv->real_free && sv->real_view && sv->port_read &&
           sv->port_write && sv->map && sv->unmap && sv->alloc && sv->free && sv->mode_allowed;
}

int vesa_ddx_open(const struct xddx_services *sv, const struct vesa_ddx_pci *pci)
{
    if (xddx.open || !xddx_services_complete(sv)) return -XDDX_EINVAL;
    memset(&xddx, 0, sizeof(xddx));
    xddx.sv = *sv;
    xddx.current = xddx.creating = xddx.owner = -1;
    xddx.dac_bits = 6;
    if (pci && pci->present) {
        xddx.pci_present = true;
        xddx.pci = (struct pci_device){.vendor_id=pci->vendor, .device_id=pci->device, .device_class=pci->class24};
    }
    xf86Screens = xddx.table;
    serverGeneration = 1;
    xddx.pci_matched = xddx_pci_match();
    xddx.open = true;
    return 0;
}
void vesa_ddx_shutdown(void)
{
    if (!xddx.open) return;
    for (unsigned i = 0; i < XDDX_SCREENS; i++)
        if (xddx.screens[i].used) {
            if (xddx.screens[i].initialized || (int)i == xddx.current) {
                xddx.screens[i].scrn.vtSema = FALSE;
                xddx.error = 0;
                (void)xddx_close(&xddx.screens[i]);
            }
            xddx_destroy((int)i);
        }
    xddx_real_free_owner(-1);
    xddx_free_owner(-1);
    xddx.open = false;
}
int vesa_ddx_set_mode(const struct vesa_ddx_request *q, struct vesa_ddx_result *out)
{
    if (!xddx.open) return -XDDX_ENODEV;
    if (!q || q->mode >= 0x800 || !q->width || !q->height ||
        (q->bpp != 8 && q->bpp != 15 && q->bpp != 16 && q->bpp != 24 && q->bpp != 32)) return -XDDX_EINVAL;
    xddx.error = 0;
    int index = -1, spare = -1;
    for (unsigned i = 0; i < XDDX_SCREENS; i++) {
        if (xddx_config_same(&xddx.screens[i], q)) index = (int)i;
        else if ((int)i != xddx.current &&
                 (spare < 0 || !xddx.screens[i].used ||
                  (xddx.screens[spare].used && xddx.screens[i].stamp < xddx.screens[spare].stamp))) spare = (int)i;
    }
    if (index < 0) {
        if (spare < 0) return -XDDX_ENOMEM;
        if (xddx.screens[spare].used) xddx_destroy(spare);
        int e = xddx_create(spare, q);
        xddx.owner = -1;
        if (e) { xddx_destroy(spare); return e; }
        index = spare;
    }
    struct xddx_screen *s = &xddx.screens[index];
    s->stamp = ++xddx.stamp;
    DisplayModePtr mode = xddx_find(s, q->mode);
    if (!mode) return -XDDX_EOPNOTSUPP;
    if (!q->linear) {
        VbeModeInfoBlock *b = ((VbeModeInfoData *)mode->Private)->data;
        /* The broker maps one 64 KiB ISA window. Reject a BIOS extent
         * beyond that mapping before the upstream window arithmetic runs. */
        if (!b->WinGranularity || b->WinSize < b->WinGranularity || b->WinSize > 64)
            return -XDDX_EOPNOTSUPP;
    }
    xddx.owner = index;
    int e = 0;
    if (xddx.current >= 0 && xddx.current != index) {
        /* Another configuration: the server regenerates. */
        xddx.owner = xddx.current;
        e = xddx_close(&xddx.screens[xddx.current]);
        xddx.owner = index;
    }
    if (!e && !s->initialized) e = xddx_screen_init(s, mode);
    else if (!e && s->away) {
        s->scrn.currentMode = mode;
        xddx_resize(s, mode);
        xddx_trace(VESA_DDX_ENTERVT);
        if (!s->scrn.EnterVT(index, 0)) e = xddx.error ? xddx.error : -XDDX_EIO;
        else s->away = false;
    } else if (!e) {
        xddx_resize(s, mode);
        xddx_trace(VESA_DDX_SWITCHMODE);
        if (!s->scrn.SwitchMode(index, mode, 0)) e = xddx.error ? xddx.error : -XDDX_EIO;
        else {
            /* xf86SwitchMode: record the mode, then place the viewport. */
            s->scrn.currentMode = mode;
            xddx_trace(VESA_DDX_ADJUSTFRAME);
            s->scrn.AdjustFrame(index, s->scrn.frameX0, s->scrn.frameY0, 0);
        }
    }
    if (!e) e = xddx.error;
    if (!e) e = xddx_report(s, mode, out);
    xddx.owner = -1;
    return e;
}
int vesa_ddx_leave_vt(void)
{
    if (!xddx.open || xddx.current < 0) return -XDDX_ENODEV;
    struct xddx_screen *s = &xddx.screens[xddx.current];
    if (!s->initialized || s->away) return -XDDX_ENODEV;
    xddx.error = 0;
    xddx.owner = xddx.current;
    xddx_trace(VESA_DDX_LEAVEVT);
    s->scrn.LeaveVT(xddx.current, 0);
    s->scrn.vtSema = FALSE; /* xf86VTSwitch */
    s->away = true;
    xddx.owner = -1;
    return xddx.error;
}
/* fx-duke3dperf round 2: upstream VESALeaveVT is VESASaveRestore(MODE_RESTORE)
 * alone (vesa.c 1102-1105): 4F04h DL=02h and VBESetVBEMode of the saved
 * mode, a whole video BIOS mode set. VESAEnterVT needs nothing from it
 * (VESASetMode of currentMode and VESAAdjustFrame, vesa.c 1091-1099). */
int vesa_ddx_release(void)
{
    if (!xddx.open || xddx.current < 0) return -XDDX_ENODEV;
    struct xddx_screen *s = &xddx.screens[xddx.current];
    if (!s->initialized || s->away) return -XDDX_ENODEV;
    s->scrn.vtSema = FALSE; /* xf86VTSwitch: the server no longer owns the hardware */
    s->away = true;
    return 0;
}
int vesa_ddx_close_screen(void)
{
    if (!xddx.open || xddx.current < 0) return -XDDX_ENODEV;
    xddx.error = 0;
    xddx.owner = xddx.current;
    int e = xddx_close(&xddx.screens[xddx.current]);
    xddx.owner = -1;
    return e;
}
void vesa_ddx_forget(void)
{
    if (!xddx.open || xddx.current < 0) return;
    struct xddx_screen *s = &xddx.screens[xddx.current];
    xddx.error = 0;
    xddx.owner = xddx.current;
    s->scrn.vtSema = FALSE; /* VESACloseScreen then restores nothing */
    (void)xddx_close(s);
    xddx.owner = -1;
    xddx.dac_bits = 6;
}
static bool xddx_differs(const uint8_t *a, const uint8_t *b, uint32_t n)
{
    typedef uint32_t __attribute__((may_alias)) word;
    /* The frame is compared about thirty times a second: words where both
     * sides are aligned (page-aligned buffers, 256-byte blocks). */
    if (!(((uintptr_t)a | (uintptr_t)b) & 3u))
        for (; n >= 4; n -= 4, a += 4, b += 4) if (*(const word *)a != *(const word *)b) return true;
    while (n--) if (*a++ != *b++) return true;
    return false;
}
static struct xddx_screen *xddx_active(void)
{
    if (!xddx.open || xddx.current < 0) return 0;
    struct xddx_screen *s = &xddx.screens[xddx.current];
    return s->initialized && !s->away ? s : 0;
}
int vesa_ddx_dpms(unsigned level)
{
    struct xddx_screen *s = xddx_active();
    if (level > DPMSModeOff) return -XDDX_EINVAL;
    if (!s || !s->dpms) return -XDDX_ENODEV;
    xddx.error = 0;
    xddx.dpms_status = 0xffff;
    xddx_trace(VESA_DDX_DPMS);
    s->dpms(&s->scrn, (int)level, 0);
    if (xddx.error) return xddx.error;
    if ((xddx.dpms_status & 0xff) != 0x4f) return -XDDX_EOPNOTSUPP;
    return xddx.dpms_status >> 8 ? -XDDX_EIO : 0;
}
int vesa_ddx_blank(bool blank)
{
    struct xddx_screen *s = xddx_active();
    if (!s || !s->screen.SaveScreen) return -XDDX_ENODEV;
    xddx.error = 0;
    xddx_trace(VESA_DDX_SAVESCREEN);
    (void)s->screen.SaveScreen(&s->screen, blank ? SCREEN_SAVER_ON : SCREEN_SAVER_OFF);
    return xddx.error;
}
/* fx-hlplay round 4: the page flip of a present lease. Upstream
 * VESAAdjustFrame (xf86-video-vesa 2.3.0 vesa.c) is
 * VBESetDisplayStart(pVesa->pVbe, x, y, TRUE): VBE 4F07h with BL=80h, "Set
 * Display Start during Vertical Retrace" (VBE 3.0, function 07h). Like
 * upstream, a BIOS that answers other than 004Fh is not reported; only a
 * failed transport is. */
int vesa_ddx_adjust_frame(int x, int y)
{
    struct xddx_screen *s = xddx_active();
    if (x < 0 || y < 0 || x > 0xffff || y > 0xffff) return -XDDX_EINVAL;
    if (!s || !s->scrn.AdjustFrame || !xddx.open || xddx.current < 0) return -XDDX_ENODEV;
    xddx.error = 0;
    xddx.owner = xddx.current;
    xddx_trace(VESA_DDX_ADJUSTFRAME);
    s->scrn.AdjustFrame(xddx.current, x, y, 0);
    xddx.owner = -1;
    return xddx.error;
}
int vesa_ddx_palette(unsigned first, unsigned count, const uint8_t *bgr0, unsigned source_bits)
{
    struct xddx_screen *s = xddx_active();
    if (!bgr0 || !count || first > 255 || count > 256 - first || (source_bits != 6 && source_bits != 8)) return -XDDX_EINVAL;
    if (!s || !s->load_palette || s->scrn.bitsPerPixel != 8) return -XDDX_ENODEV;
    xddx.error = 0;
    xddx.owner = xddx.current;
    unsigned in = (1u << source_bits) - 1, to = (1u << s->palette_bits) - 1;
    for (unsigned i = 0; i < count; i++) {
        const uint8_t *c = bgr0 + i * 4;
        xddx.indices[i] = (int)(first + i);
        /* xf86cmap.c scales a colormap entry to the DAC's significant bits. */
        xddx.colors[first + i] = (LOCO){(unsigned short)((c[2] * to + in / 2) / in),
                                      (unsigned short)((c[1] * to + in / 2) / in),
                                      (unsigned short)((c[0] * to + in / 2) / in)};
    }
    xddx_trace(VESA_DDX_LOADPALETTE);
    s->load_palette(&s->scrn, (int)count, xddx.indices, xddx.colors, &s->visual);
    xddx.owner = -1;
    return xddx.error;
}
static int xddx_window_result(struct xddx_screen *s)
{
    /* A dual-window switch may set A and then fail on B. Neither cached
     * bank is a proof after failure; force both on the next update. */
    if (xddx.error) VESAGetRec(&s->scrn)->curBank = -1;
    return xddx.error;
}
int vesa_ddx_window_write(uint32_t offset, const void *data, uint32_t bytes)
{
    struct xddx_screen *s = xddx_active();
    if (!s || s->linear || !s->shadow_window) return -XDDX_ENODEV;
    VESAPtr v = VESAGetRec(&s->scrn);
    uint32_t capacity = (uint32_t)v->vbeInfo->TotalMemory * 65536u;
    if (offset > capacity || bytes > capacity - offset) return -XDDX_EINVAL;
    /* Keep the upstream bank cache across page flushes. Guest bank changes
     * address VM RAM; the broker admits no physical VBE 05h pass-through. */
    const uint8_t *src = data;
    xddx.error = 0;
    while (bytes && !xddx.error) {
        CARD32 size = 0;
        /* A VRAM byte address, independent of the client's logical pitch. */
        uint8_t *window = s->shadow_window(&s->screen, 0, offset, SHADOW_WINDOW_WRITE, &size, 0);
        if (xddx.error) break;
        if (!window || !size) return -XDDX_EIO;
        uint32_t n = bytes < size ? bytes : size;
        if (src) slowbcopy_tobus(src, window, (int)n);
        else for (uint32_t i = 0; i < n; i++) ((volatile uint8_t *)window)[i] = 0;
        offset += n; if (src) src += n; bytes -= n;
    }
    return xddx_window_result(s);
}
int vesa_ddx_window_park(void **mapped, uint32_t *bytes)
{
    struct xddx_screen *s = xddx_active();
    *mapped = 0; *bytes = 0;
    if (!s || s->linear || !s->shadow_window) return -XDDX_ENODEV;
    xddx.error = 0;
    CARD32 size = 0;
    void *window = s->shadow_window(&s->screen, 0, 0, SHADOW_WINDOW_WRITE, &size, 0);
    if (xddx.error) return xddx_window_result(s);
    if (!window || !size || size > 0x10000u) return -XDDX_EIO;
    *mapped = window; *bytes = size;
    return 0;
}
int vesa_ddx_shadow_write(uint32_t offset, const void *data, uint32_t bytes)
{
    struct xddx_screen *s = xddx_active();
    if (!s || !s->shadow_update || !s->shadow_window || !s->fb_bits || !s->fb_pitch) return -XDDX_ENODEV;
    if (!data || offset > s->fb_bytes || bytes > s->fb_bytes - offset) return -XDDX_EINVAL;
    xddx.error = 0;
    memcpy(s->fb_bits + offset, data, bytes);
    xddx.damage_offset = offset; xddx.damage_bytes = bytes;
    xddx_trace(VESA_DDX_SHADOWUPDATE);
    s->shadow_update(&s->screen, 0);
    return xddx_window_result(s);
}
int vesa_ddx_shadow_sync(const void *surface, uint32_t bytes, bool force, uint32_t *written)
{
    enum { BLOCK = 256 };
    struct xddx_screen *s = xddx_active();
    const uint8_t *now = surface;
    uint32_t done = 0;
    if (written) *written = 0;
    if (!s || !s->shadow_update || !s->shadow_window || !s->fb_bits || !s->fb_pitch) return -XDDX_ENODEV;
    if (!surface || bytes != s->fb_bytes) return -XDDX_EINVAL;
    xddx.error = 0;
    for (uint32_t at = 0; at < bytes && !xddx.error;) {
        uint32_t n = bytes - at < BLOCK ? bytes - at : BLOCK;
        if (!force && !xddx_differs(now + at, s->fb_bits + at, n)) { at += n; continue; }
        /* One span for a run of changed blocks: fewer window crossings. */
        uint32_t first = at;
        do {
            memcpy(s->fb_bits + at, now + at, n);
            at += n;
            n = bytes - at < BLOCK ? bytes - at : BLOCK;
        } while (at < bytes && (force || xddx_differs(now + at, s->fb_bits + at, n)));
        xddx.damage_offset = first; xddx.damage_bytes = at - first;
        xddx_trace(VESA_DDX_SHADOWUPDATE);
        s->shadow_update(&s->screen, 0);
        done += at - first;
    }
    if (written) *written = done;
    return xddx_window_result(s);
}
bool vesa_ddx_shadow_changed(const void *surface, uint32_t bytes)
{
    const struct xddx_screen *s = xddx_active();
    if (!s || !s->shadow_update || !s->fb_bits || !surface || bytes != s->fb_bytes) return true;
    return xddx_differs(surface, s->fb_bits, bytes);
}
void vesa_ddx_status(struct vesa_ddx_status *out)
{
    memset(out, 0, sizeof(*out));
    if (!xddx.open) return;
    const struct xddx_screen *s = xddx.current >= 0 ? &xddx.screens[xddx.current] : 0;
    out->state = !s || !s->initialized ? VESA_DDX_IDLE : s->away ? VESA_DDX_AWAY : VESA_DDX_ACTIVE;
    if (s && s->initialized && s->scrn.currentMode)
        out->mode = (uint16_t)(((VbeModeInfoData *)s->scrn.currentMode->Private)->mode & 0x7ff);
    out->vbe_version = xddx.vbe_version; out->vram_bytes = xddx.vram_bytes;
    out->panel_width = xddx.panel_width; out->panel_height = xddx.panel_height;
    out->pci_matched = xddx.pci_matched; out->edid = xddx.edid; out->dac_bits = xddx.dac_bits;
    memcpy(out->calls, xddx.calls, sizeof(out->calls));
    out->int10_calls = xddx.int10_calls; out->screens = xddx.screen_count; out->preinits = xddx.preinits;
}
unsigned vesa_ddx_trace(uint8_t *entries, unsigned max)
{
    unsigned n = xddx.trace_count < max ? xddx.trace_count : max;
    memcpy(entries, xddx.trace + (xddx.trace_count - n), n);
    return n;
}
void vesa_ddx_trace_reset(void) { xddx.trace_count = 0; }
