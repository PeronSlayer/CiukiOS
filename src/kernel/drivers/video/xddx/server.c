/* The X server's role around a DDX driver, shared by every DDX port.
 * SPDX-License-Identifier: MIT
 *
 * Calls the entry points a driver registered (ScrnInfoRec, XAAInfoRec,
 * DGAFunctionRec, xf86CursorInfoRec, DPMS, LoadPalette) in the order the X
 * server calls them. The server routine each sequence follows is named
 * beside it (xorg-server 1.7.7). It contains no register programming and
 * nothing specific to one driver: that comes through struct xddx_driver. */
#include "xddx.h"
#include "xddx_drm.h"
#include "xddx_dri.h"
#include "dri2.h"
#include "xddx_xvmc.h"
extern bool xddx_xvmc_busy(ScreenPtr) __attribute__((weak));
extern bool xddx_xvmc_transition_busy(ScreenPtr) __attribute__((weak));
extern int xddx_xvmc_unbind(ScreenPtr) __attribute__((weak));
#include "xddx_events.h"
#include "xf86Crtc.h"
#include "shadowfb.h"
#include <string.h>
#include <limits.h>
#include "xddx_objects.h"
extern void xddx_events_release(unsigned long) __attribute__((weak));
#include "resource.h"
#include "xddx_legacy.h"
#include "xddx_protocol.h"

#define EINVAL_ 22
#define ENODEV_ 19
#define ENOMEM_ 12
#define EBUSY_ 16
#define EIO_ 5
#define EOPNOTSUPP_ 95
#define ETIMEDOUT_ 110

struct defmode { const char *name; int clock, h[4], v[4], flags; };
static const struct defmode defmodes[] = {
#include "defmodes.inc"
};
#define NDEFMODES (sizeof(defmodes) / sizeof(*defmodes))

static int refresh_of(int clock, int htotal, int vtotal, int flags)
{
    /* xf86ModeVRefresh, in millihertz without intermediate rounding or FPU.
     * Halving a default mode's clock and both totals doubles this ratio;
     * the doublescan factor is still needed to preserve its refresh rate. */
    if (htotal <= 0 || vtotal <= 0) return 0;
    long long numerator = (long long)clock * 1000000;
    long long denominator = (long long)htotal * vtotal;
    if (flags & V_INTERLACE) numerator *= 2;
    if (flags & V_DBLSCAN) denominator *= 2;
    return (int)(numerator / denominator);
}
/* Is there a default mode of this size (and refresh, when given) inside the
 * clock and timing limits a driver's PreInit sets? */
bool xddx_default_mode(const struct xddx_mode *m, int min_clock, int max_clock, int max_htotal, int max_vtotal)
{
    for (unsigned i = 0; i < NDEFMODES; i++) {
        const struct defmode *d = &defmodes[i];
        if (d->h[0] != (int)m->width || d->v[0] != (int)m->height || d->clock < min_clock || d->clock > max_clock ||
            d->h[3] > max_htotal || d->v[3] > max_vtotal) continue;
        if (!m->refresh || (refresh_of(d->clock, d->h[3], d->v[3], 0) + 500) / 1000 == (int)m->refresh) return true;
    }
    return false;
}
/* xf86 InitOutput probing (common/xf86Init.c, xf86pciBus.c
 * xf86PciProbeDev): a driver without a legacy Probe offers a pci_id_match
 * table and a PciProbe entry point. PROBE_DETECT matches only; otherwise the
 * one PCI entity (index 0) is handed to PciProbe, which allocates the
 * ScrnInfoRec through xf86ConfigPciEntity. */
static Bool driver_probe(struct xddx *p, int flags)
{
    DriverPtr d = p->driver->driver;
    /* common/xf86Init.c 509-530 xf86CallDriverProbe (1.7.7): a driver with
     * PciProbe is probed through its id table first; its legacy Probe runs
     * only when it has no PciProbe or that found no screen (fx-chromeh6
     * part 3: xf86-video-modesetting 0.9.0 has both, and its Probe refuses
     * PROBE_DETECT). Drivers with only one of them are unchanged. */
    if (!d->supported_devices || !d->PciProbe) return d->Probe ? d->Probe(d, flags) : FALSE;
    for (const struct pci_id_match *m = d->supported_devices; m->vendor_id || m->device_id; m++) {
        if ((m->vendor_id != PCI_MATCH_ANY && m->vendor_id != p->dev.vendor_id) ||
            (m->device_id != PCI_MATCH_ANY && m->device_id != p->dev.device_id) ||
            /* pciaccess pci_device_match: subsystem ids too (fx-gap61 tdfxddx);
             * unknown ones match only PCI_MATCH_ANY. */
            (m->subvendor_id != PCI_MATCH_ANY && (!p->subsystem_valid || m->subvendor_id != p->dev.subvendor_id)) ||
            (m->subdevice_id != PCI_MATCH_ANY && (!p->subsystem_valid || m->subdevice_id != p->dev.subdevice_id)) ||
            ((p->dev.device_class ^ m->device_class) & m->device_class_mask)) continue;
        if (flags & PROBE_DETECT) return TRUE;
        if (d->PciProbe(d, 0, &p->dev, m->match_data)) return TRUE;
        break;
    }
    return d->Probe ? d->Probe(d, flags) : FALSE;
}
static int result(struct xddx *p)
{
    if (!p->fault) return 0;
    return p->fault[0] == 'e' ? -ETIMEDOUT_ : -EIO_; /* engine_timeout */
}

/* The monitor section's mode list: the server's default modes
 * (xf86DefModeSet.c), typed M_T_DEFAULT. */
static DisplayModePtr mode_pool(void)
{
    bool individual=xddx_individual_modes();
    DisplayModePtr pool = individual ? NULL : xnfcalloc(sizeof(DisplayModeRec),NDEFMODES), previous = NULL;
    if(!individual && !pool) return NULL;
    for (unsigned i = 0; i < NDEFMODES; i++) {
        const struct defmode *d = &defmodes[i];
        DisplayModePtr m = individual ? xnfcalloc(sizeof(DisplayModeRec),1) : &pool[i];
        if (!m) return NULL;
        if(individual) {
            size_t len = strlen(d->name) + 1;
            m->name = xalloc(len);
            if (!m->name) return NULL;
            memcpy(m->name, d->name, len);
        } else m->name=(char *)d->name;
        m->status = MODE_OK;
        m->type = M_T_DEFAULT;
        m->Clock = d->clock;
        m->HDisplay = d->h[0]; m->HSyncStart = d->h[1]; m->HSyncEnd = d->h[2]; m->HTotal = d->h[3];
        m->VDisplay = d->v[0]; m->VSyncStart = d->v[1]; m->VSyncEnd = d->v[2]; m->VTotal = d->v[3];
        m->Flags = d->flags;
        m->prev = previous;
        if (previous) previous->next=m; else pool=m;
        previous=m;
    }
    return pool;
}
static int mode_refresh(struct xddx *p, DisplayModePtr m)
{
    /* The checked profile follows X's scan factors. Existing legacy ports
     * retain their qualified request matching and register sequences. */
    return refresh_of(m->Clock, m->HTotal, m->VTotal, p->sv->physical_read ? m->Flags : 0);
}
static DisplayModePtr find_mode(struct xddx *p, ScrnInfoPtr scrn, const struct xddx_mode *want)
{
    DisplayModePtr best = NULL, m = scrn->modes;
    int64_t target = (int64_t)(want->refresh ? want->refresh : 60) * 1000, distance = 0;
    if (!m) return NULL;
    do {
        if (m->HDisplay == (int)want->width && m->VDisplay == (int)want->height) {
            int64_t r = mode_refresh(p, m);
            int64_t d = r > target ? r - target : target - r;
            if (want->refresh && (r + 500) / 1000 != want->refresh) { m = m->next; continue; }
            /* No request: 60 Hz, else the lowest rate above it. */
            if (!want->refresh && r < target - 500) d += 1000000;
            /* fx-ddxintel: a monitor's actual timing wins over the default
             * table at the same requested (rounded) rate, even if the
             * default's frequency is a few millihertz closer to the integer. */
            int64_t rb = best ? mode_refresh(p, best) : 0;
            int rank = ((r + 500) / 1000 == target / 1000 && (m->type & M_T_DRIVER)) ? 1 : 0;
            int best_rank = best && (rb + 500) / 1000 == target / 1000 && (best->type & M_T_DRIVER) ? 1 : 0;
            /* fx-ddxriva: a native scan and a generated doublescan alias can
             * describe the same integer-Hz request. Prefer the native scan,
             * keeping small doublescan-only modes available. */
            bool same_rate = p->sv->physical_read && best && (r + 500) / 1000 == (rb + 500) / 1000;
            bool prefer_native = same_rate && ((m->Flags ^ best->Flags) & V_DBLSCAN);
            if (!best || rank > best_rank ||
                (rank == best_rank && (prefer_native ? !(m->Flags & V_DBLSCAN) : d < distance))) {
                best = m; distance = d;
            }
        }
        m = m->next;
    } while (m && m != scrn->modes);
    return best;
}
/* Discard a configuration that does not own the hardware: a server
 * restart with another configuration. */
static void discard_configuration(struct xddx *p, struct xddx_screen *s)
{
    unsigned index = (unsigned)(s - p->screens);
    xddx_screen_dispose(s->scrn);
    xddx_i2c_forget((int)index);
    xddx_free_owner(index + 1);
    xddx_forget_screen((int)index);
    unsigned char *raw = (unsigned char *)s;
    for (size_t i = 0; i < sizeof(*s); i++) raw[i] = 0;
    s->device.chipID = s->device.chipRev = -1;
}
static struct xddx_screen *screen_for(struct xddx *p, const struct xddx_layout *l)
{
    struct xddx_screen *spare = NULL, *oldest = NULL;
    for (unsigned i = 0; i < XDDX_MAX_SCREENS; i++) {
        struct xddx_screen *s = &p->screens[i];
        if (s->used && s->layout.bpp == l->bpp && s->layout.depth == l->depth && s->layout.pitch_pixels == l->pitch_pixels) {
            s->last_use = ++p->clock;
            p->alloc_owner = i + 1;
            return s;
        }
        if (!s->used) { if (!spare) spare = s; }
        else if (s != p->current && (!oldest || s->last_use < oldest->last_use)) oldest = s;
    }
    if (xddx_single_configuration()) {
        /* fx-intelops round 4 (xddx.h single_configuration): every other
         * configuration goes first; one that still owns the hardware (the
         * current screen) refuses the new layout. */
        for (unsigned i = 0; i < XDDX_MAX_SCREENS; i++) {
            struct xddx_screen *s = &p->screens[i];
            if (!s->used) continue;
            if (s == p->current) return NULL;
            discard_configuration(p, s);
            if (!spare || s < spare) spare = s;
        }
    } else if (!spare && oldest) {
        discard_configuration(p, oldest);
        spare = oldest;
    }
    if (!spare) return NULL;
    spare->used = true;
    spare->layout = *l;
    spare->last_use = ++p->clock;
    p->alloc_owner = (unsigned long)(spare - p->screens) + 1;
    /* xf86 InitOutput: the driver's Probe allocates and fills the ScrnInfoRec. */
    spare->device.videoRam = (int)xddx_driver_vram_kb();
    if (!driver_probe(p, 0) || !spare->scrn) {
        xddx_free_owner(p->alloc_owner);
        xddx_forget_screen((int)(spare - p->screens));
        spare->used = false; spare->scrn = NULL;
        return NULL;
    }
    return spare;
}

/* xf86cmap.c CMapRefreshColors + CMapReinstallMap with unit gamma: the ramp
 * a TrueColor screen loads, or the client palette of a PseudoColor screen. */
static void load_palette(struct xddx *p, struct xddx_screen *s)
{
    ScrnInfoPtr scrn = s->scrn;
    if (!s->load_palette) return;
    int count, max_value = (1 << s->palette_bits) - 1;
    if (scrn->depth > 8) {
        int reds = (int)(scrn->mask.red >> scrn->offset.red), greens = (int)(scrn->mask.green >> scrn->offset.green);
        int blues = (int)(scrn->mask.blue >> scrn->offset.blue);
        count = s->visual.ColormapEntries;
        if (count > 256) count = 256;
        LOCO *ramp = p->ramp;
        for (int i = 0; i < count; i++) {
            if (scrn->depth > 16) { /* CMapColormapUseMax */
                ramp[i].red = (unsigned short)(i <= reds ? i * max_value / reds : 0);
                ramp[i].green = (unsigned short)(i <= greens ? i * max_value / greens : 0);
                ramp[i].blue = (unsigned short)(i <= blues ? i * max_value / blues : 0);
            } else {
                ramp[i].red = (unsigned short)(((i >> scrn->offset.red) & reds) * max_value / reds);
                ramp[i].green = (unsigned short)(((i >> scrn->offset.green) & greens) * max_value / greens);
                ramp[i].blue = (unsigned short)(((i >> scrn->offset.blue) & blues) * max_value / blues);
            }
            p->indices[i] = i;
        }
        s->load_palette(scrn, count, p->indices, ramp, &s->visual);
        return;
    }
    if (!p->palette_valid) return;
    for (count = 0; count < 256; count++) p->indices[count] = count;
    s->load_palette(scrn, 256, p->indices, p->palette, &s->visual);
}
/* The firmware's scanout is kept (xddx_driver.scanout_kept): its DAC and
 * blanking state belong to the firmware, not to the server's colormap. */
static bool kept(const struct xddx *p) { return p->driver->scanout_kept && p->driver->scanout_kept(); }
/* fx-chromerec Part 10 (review r7 finding 6b): the step xddx_enter runs
 * after a successful EnterVT, for a retaining owner that published the
 * screen through a verified-return recovery and programmed the mode again
 * with EnterVT's register head (chrome_port_vt_reenter): CMapEnterVT's
 * colormap (xf86cmap.c) and xf86VTSwitch's SaveScreen, skipped when the
 * scanout was kept, as in xddx_enter. */
int xddx_vt_colormap(struct xddx *p)
{
    if (!p || p != xddx_current || !p->current || !p->current->open) return -EINVAL_;
    struct xddx_screen *s = p->current;
    if (p->state != XDDX_ACTIVE || p->recovering || p->fault || p->fault_hold || p->event_dispatch ||
        p->framebuffer_owner || p->mapping_callbacks) return -EBUSY_;
    if (kept(p)) return 0;
    load_palette(p, s); /* CMapEnterVT */
    s->screen.SaveScreen(&s->screen, SCREEN_SAVER_FORCER); /* xf86VTSwitch */
    return result(p);
}
/* fx-ddxintel: after an engine timeout, a port that releases only on its
 * kernel owner's stop proof (xddx_release_ready) never synchronizes the
 * timed-out engine again. Other ports keep re-checking it (their checked
 * profile retains resources while the engine stays busy). */
__attribute__((weak)) bool xddx_driver_timeout_proof(void)
{ bool (*h)(void) = XDDX_HOOK(driver_timeout_proof); return h ? h() : false; }
/* The checked profile (fx-ddxriva physical reads; a KMS or native BO
 * DRM provider): a latched fault is kept until the owner's proof, a failed
 * start keeps its VT obligation. A DRI1 legacy provider (xddx_drm_ops
 * legacy, fx-intelops round 4) keeps the legacy profile: its DDX drives
 * the engine itself, as without a DRM provider. */
static bool checked_drm(const struct xddx *p) { return p->sv->drm && !p->sv->drm->legacy; }
static bool checked_profile(const struct xddx *p) { return p->sv->physical_read || checked_drm(p); }
static bool engine_lost(const struct xddx *p)
{ return p->engine_timeouts>p->recovered_timeouts && xddx_driver_timeout_proof(); }
static void quiesce(struct xddx *p, struct xddx_screen *s)
{
    /* XAALeaveVT / XAA's SwitchMode wrapper: sync a busy engine;
     * xf86CursorSwitchMode / xf86CursorLeaveVT: hide the hardware cursor. */
    if (s->xaa && s->xaa->Sync) {
        s->xaa->Sync(s->scrn);
        if (!p->sv->physical_read || !p->fault) s->xaa->NeedToSync = FALSE;
    }
    if (s->exa) { exaMarkSync(&s->screen); exaWaitSync(&s->screen); }
    /* Physical profile: a fault leaves the deferred sync/cursor state set. */
    if (checked_profile(p) && p->fault) return;
    if (s->cursor && p->cursor_shown) {
        s->cursor->HideCursor(s->scrn);
        if (!p->sv->physical_read || !p->fault) p->cursor_shown = false;
    }
}
static void release_maps(struct xddx *p)
{
    /* What the exiting X server process would have unmapped. */
    ++p->mapping_callbacks;
    for (unsigned i = 0; i < 32; i++) if (p->maps[i].address) {
        p->sv->unmap(p->sv->ctx, p->maps[i].kind, p->maps[i].address, p->maps[i].bytes);
        p->maps[i].address = NULL;
    }
    if (p->vga_map) { p->sv->unmap(p->sv->ctx, XDDX_MAP_VGA, p->vga_map, (uint32_t)p->vga_bytes); p->vga_map = NULL; }
    if (p->fb_map) { p->sv->unmap(p->sv->ctx, XDDX_MAP_FRAMEBUFFER, p->fb_map, (uint32_t)p->fb_bytes); p->fb_map = NULL; }
    if (p->reg_map) { p->sv->unmap(p->sv->ctx, XDDX_MAP_REGISTERS, p->reg_map, (uint32_t)p->reg_bytes); p->reg_map = NULL; }
    p->vga_bytes = p->fb_bytes = p->reg_bytes = 0;
    --p->mapping_callbacks;
}
/* What the server (xf86Cursor) frees at the end of a generation; the driver
 * hook drops its own stale pointers and anything its ScreenInit left. */
static void generation_end(struct xddx *p, struct xddx_screen *s, bool failed_start)
{
    if (xddx_events_release) xddx_events_release((unsigned long)(s - p->screens) + 1);
    if (p->driver->generation_end) p->driver->generation_end(s->scrn, failed_start);
    xddx_fbman_fini(s);
    (void)xf86GARTCloseScreen(s->scrn->scrnIndex); /* fx-ddxintel AGP ledger */
    xf86_cursors_fini(&s->screen);
    if (s->cursor) xf86DestroyCursorInfoRec(s->cursor);
    xfree(s->cursor_bits);
    xddx_cursor_record_free(s); /* fx-svga round 2: UseHWCursor's record */
    xddx_ramdac_free(s); /* xf86CursorCloseScreen: FreeCursor(CurrentCursor) */
    xddx_objects_screen_fini(&s->screen);
    s->cursor = NULL; s->cursor_bits = NULL; s->adaptor_count = 0;
    xfree(s->adaptors); s->adaptors = NULL;
    s->shadow_pre = s->shadow_post = NULL;
}
static int close_screen(struct xddx *p, struct xddx_screen *s)
{
    extern bool xddx_glx_screen_busy(ScreenPtr) __attribute__((weak));
    if (xddx_glx_screen_busy && xddx_glx_screen_busy(&s->screen)) return -16;
    if (p->event_dispatch) return -EBUSY_;
    if (s->dri1_vt_retained) return -EBUSY_;
    if (xddx_exa_access_active(&s->screen)) return -EBUSY_;
    if (xddx_xvmc_busy && xddx_xvmc_busy(&s->screen)) return -EBUSY_;
    if (!s->open && !s->failed_start) return 0;
    if (xddx_dri2_busy(&s->screen)) return -EBUSY_;
    if (p->historical_dri_backend && (!p->historical_dri_drain ||
        p->historical_dri_drain(p->historical_dri_backend))) return -EBUSY_;
    if (s->failed_start) {
        /* The owner's stop proof first (fx-ddxintel); then the checked
         * profile's driver restores the snapshot ScreenInit may have left
         * before it wrapped CloseScreen (fx-ddxriva), or a legacy port
         * leaves the VT as a failed server start does (fx-ddxintel). */
        if (!xddx_release_ready(s->scrn)) return -EBUSY_;
        xddx_resources_release((unsigned long)s->scrn->scrnIndex + 1);
        if (xddx_resources_pending((unsigned long)s->scrn->scrnIndex + 1)) return -EBUSY_;
        if (checked_profile(p)) {
            int e = xddx_driver_abort_start(s->scrn);
            if (e || p->fault) return e ? e : result(p);
        } else if (s->scrn->vtSema) s->scrn->LeaveVT(s->scrn->scrnIndex, 0);
        s->scrn->vtSema = FALSE;
        /* The failed generation ends: nothing it registered stays (fx-svga
         * round 2, as xddx_enter's unretained failure). */
        xddx_extensions_close();
    } else {
        /* fx-ddxintel: a port that needs its owner's stop proof after an
         * engine timeout never synchronizes the timed-out engine again. */
        if (p->state == XDDX_ACTIVE && !engine_lost(p) && !p->recovery_failed && !p->retiring_failed) quiesce(p, s);
        /* Checked owners must retain the old screen and its mapping ledger
         * until the engine drained. Legacy drivers may reset in CloseScreen. */
        if (checked_profile(p) && p->fault) return result(p);
        if (!xddx_release_ready(s->scrn)) return -EBUSY_;
        xddx_resources_release((unsigned long)s->scrn->scrnIndex + 1);
        if (xddx_resources_pending((unsigned long)s->scrn->scrnIndex + 1)) return -EBUSY_;
        /* dix main(): CloseDownExtensions, then CloseScreen at server reset
         * (fx-svga round 2). Drivers restore the saved mode only while the
         * screen still owns the VT (vtSema). */
        xddx_extensions_close();
        xddx_dri2_invalidate(&s->screen);
        /* xf86CursorCloseScreen (ramdac/xf86Cursor.c:122-134) runs first. */
        if (s->ramdac && s->ramdac->is_up && s->scrn->vtSema && s->cursor) {
            s->cursor->HideCursor(s->scrn); s->ramdac->is_up = false; p->cursor_shown = false;
        }
        s->screen.CloseScreen(s->scrn->scrnIndex, &s->screen);
        if (checked_profile(p) && p->fault) return result(p);
    }
    if (p->historical_dri_backend && (!p->historical_dri_detach ||
        p->historical_dri_detach(p->historical_dri_backend))) return -EBUSY_;
    if (xddx_xvmc_unbind && xddx_xvmc_unbind(&s->screen)) return -EBUSY_;
    release_maps(p);
    generation_end(p, s, s->failed_start);
    s->xaa = NULL; s->exa = NULL; s->dpms = NULL; s->load_palette = NULL; s->dga = NULL; s->dga_modes = NULL; s->dga_count = 0;
    s->open = false;
    s->failed_start = false;
    p->current = NULL;
    p->state = XDDX_CLOSED;
    serverGeneration++;
    return 0;
}

int xddx_open(const struct xddx_driver *driver, const struct xddx_pci *pci, const struct xddx_services *sv,
              const struct xddx_option *options, unsigned count, struct xddx **out)
{
    if (!driver || !driver->driver || !driver->mode_valid || !driver->last_row || !pci || !sv || !out || !sv->map ||
        !sv->unmap || !sv->reg_read || !sv->reg_write || !sv->port_in || !sv->port_out || !sv->delay_us ||
        !sv->now_us || !sv->alloc || !sv->free || (count && !options) ||
        (!!sv->physical_read != !!sv->physical_write) || pci->domain || pci->dev>31 || pci->func>7) return -EINVAL_;
    if (xddx_current) return -EBUSY_; /* drivers keep per-process statics */
    struct xddx *p = sv->alloc(sv->ctx, sizeof(*p));
    if (!p) return -ENOMEM_;
    unsigned char *raw = (unsigned char *)p;
    for (size_t i = 0; i < sizeof(*p); i++) raw[i] = 0;
    p->driver = driver; p->entity_chipset = pci->device;
    p->sv = sv; p->pci = *pci; p->options = options; p->option_count = count;
    p->dev.vendor_id = pci->vendor; p->dev.device_id = pci->device; p->dev.revision = pci->revision;
    p->dev.domain=pci->domain; p->dev.bus=pci->bus; p->dev.dev=pci->dev; p->dev.func=pci->func;
    p->dev.device_class = 0x030000;
    p->pci.bar[0] = pci->bar0;
    for (unsigned i = 0; i < 6; i++) {
        p->dev.regions[i].base_addr = p->pci.bar[i];
        p->dev.regions[i].size = pci->bar_bytes[i];
    }
    for (unsigned i = 0; i < XDDX_MAX_SCREENS; i++) {
        p->screens[i].device.chipID = -1;
        p->screens[i].device.chipRev = -1;
    }
    xddx_current = p;
    InitRegions();
    xddx_reset_server();
    /* PROBE_DETECT: match the PCI id against the driver's table, allocate nothing. */
    if (!driver_probe(p, PROBE_DETECT)) {
        xddx_current = NULL;
        sv->free(sv->ctx, p, sizeof(*p));
        return -ENODEV_;
    }
    /* xorg-server 1.7.7 xf86Config.c ModuleDefaults 102-120 with
     * xf86LoadModules (InitOutput, before any driver's PreInit): the dri
     * module is loaded by default. Its setup registers the XFree86-DRI
     * extension module and gives libdrm the server's information; a server
     * without a DRM provider fails the load (dri_ext.c), as a server
     * without a DRM device has no drmAvailable(). fx-intelops round 6. */
    (void)xddx_dri_module_load(NULL, NULL);
    *out = p;
    return 0;
}
enum xddx_state xddx_state(const struct xddx *p) { return p ? p->state : XDDX_CLOSED; }
int xddx_destroy(struct xddx *p)
{
    if (p && (p->framebuffer_owner || p->scanout_owner || p->mapping_callbacks)) return -EBUSY_;
    if (!p) return 0;
    if (p != xddx_current) return -EINVAL_;
    if (p->event_dispatch) return -EBUSY_;
    if (xddx_resources_busy() || xddx_legacy_busy() || xddx_extensions_busy()) return -EBUSY_;
    int e = xddx_close(p);
    /* A screen that could not be closed keeps the port, its mappings and
     * outstanding resources for a retry (fx-ddxriva checked profile,
     * fx-ddxintel release proof). */
    if (p->current) return e ? e : -EBUSY_;
    for (unsigned i = 0; i < XDDX_MAX_SCREENS; i++)
        if (p->screens[i].xvmc) return -EBUSY_;
    if (p->historical_dri_backend && (!p->historical_dri_detach ||
        p->historical_dri_detach(p->historical_dri_backend))) return -EBUSY_;
    if (e && checked_profile(p)) return e;
    release_maps(p);
    /* fx-ddxintel: AGP allocations still bound/retained refuse destruction. */
    for (unsigned i = 0; i < XDDX_MAX_SCREENS; i++)
        if (p->screens[i].used && !xf86GARTCloseScreen((int)i)) return -EIO_;
    for(unsigned i=0;i<XDDX_MAX_SCREENS;i++)
        if(p->screens[i].scrn) xddx_screen_dispose(p->screens[i].scrn);
    for (unsigned i = 0; i < XDDX_MAX_SCREENS; i++)
        xddx_objects_screen_fini(&p->screens[i].screen);
    e = xddx_drm_fini(p);
    if (e) return e;
    xddx_events_release(~0ul);
    DeleteCallbackList(&FlushCallback);
    xddx_objects_reset();
    xddx_i2c_forget(-1);
    xddx_free_all();
    xddx_reset_server();
    xddx_current = NULL;
    p->sv->free(p->sv->ctx, p, sizeof(*p));
    return 0;
}
void xddx_subsystem(struct xddx *p, uint16_t subvendor, uint16_t subdevice)
{
    if (!p) return;
    p->dev.subvendor_id = subvendor; p->dev.subdevice_id = subdevice;
    p->subsystem_valid = true;
}
int xddx_close(struct xddx *p)
{
    if (p && (p->framebuffer_owner || p->scanout_owner || p->mapping_callbacks)) return -EBUSY_;
    if (!p || p != xddx_current) return -EINVAL_;
    if (p->event_dispatch) return -EBUSY_;
    if (xddx_resources_busy() || xddx_legacy_busy() || xddx_extensions_busy()) return -EBUSY_;
    xddx_wait_begin();
    if (!checked_drm(p)) p->fault = NULL;
    if (p->current) {
        int e = close_screen(p, p->current);
        if (e) return e;
    }
    return result(p);
}

/* This is the common native DRI1 lifetime boundary, not a chip-specific
 * replacement for EnterVT/LeaveVT. Providers must retain all client state
 * on failure and issue no new hardware authority. */
static int dri1_vt(struct xddx *p, unsigned event)
{
    if (!p->current || !p->current->dri1_live || !p->sv->dri1_vt) return 0;
    int e=p->sv->dri1_vt(p->sv->drm_ctx,event);
    if (!e && event==XDDX_DRI1_LEAVE_PREPARE) p->current->dri1_vt_retained=true;
    if (!e && (event==XDDX_DRI1_LEAVE_ABORT || event==XDDX_DRI1_ENTER_COMMIT))
        p->current->dri1_vt_retained=false;
    return e;
}
int xddx_enter(struct xddx *p, const struct xddx_layout *l, const struct xddx_mode *want)
{
    if (!p || p != xddx_current || !l || !want) return -EINVAL_;
    if (p->event_dispatch || p->framebuffer_owner || p->scanout_owner || p->mapping_callbacks || p->vt_switch_disabled) return -EBUSY_;
    if (p->current && xddx_xvmc_transition_busy &&
        xddx_xvmc_transition_busy(&p->current->screen)) return -EBUSY_;
    if (p->state == XDDX_BORROWED_3D) return -EBUSY_;
    if (p->current && p->current->dri1_vt_retained) {
        if (p->fault) return result(p);
        if (p->state!=XDDX_AWAY) return -EBUSY_;
    }
    if (p->driver->mode_valid(p->pci.device, l, want, 0)) return -EINVAL_;
    xddx_wait_begin();
    if (!checked_drm(p)) p->fault = NULL;
    if (p->current && p->current->failed_start) {
        int e = close_screen(p, p->current);
        if (e) return e;
    }
    /* The screen that owns the hardware is closed first: only then may its
     * slot be reused, and only then may another PreInit touch the chip. */
    if (p->current && (p->current->layout.bpp != l->bpp || p->current->layout.depth != l->depth ||
                       p->current->layout.pitch_pixels != l->pitch_pixels)) {
        int e = close_screen(p, p->current);
        if (e) return e;
    }
    /* A retained failed start (not released above) still owns the chip. */
    if (p->current && p->current->failed_start) return -EBUSY_;
    /* The request, for CRTC initial configuration during PreInit (crtc.c);
     * p->mode keeps describing the programmed mode until this one succeeds. */
    p->requested = *want;
    struct xddx_screen *s = screen_for(p, l);
    if (!s) return -ENOMEM_;
    ScrnInfoPtr scrn = s->scrn;
    if (!s->preinit) {
        if (p->current) return -EBUSY_;
        s->pool = mode_pool();
        if (!s->pool) return -ENOMEM_;
        s->monitor.Modes = s->pool;
        s->monitor.Last = s->pool;
        while (s->monitor.Last->next) s->monitor.Last=s->monitor.Last->next;
        s->conf.monitor = &s->monitor;
        s->conf.device = &s->device;
        s->conf.defaultdepth = (int)l->depth;
        s->conf.defaultfbbpp = (int)l->bpp;
        s->display.depth = (int)l->depth;
        s->display.fbbpp = (int)l->bpp;
        /* The Display subsection's Virtual line: the layout's pitch for
         * every port that sizes its screen by it; none for a port whose
         * driver computes displayWidth from the mode's width (fx-r300 c25,
         * xddx_virtual_from_mode: ATI KMS, radeon_kms.c:803-805), whose
         * screen is then the mode's size (crtc.c xf86InitialConfiguration). */
        s->display.virtualX = xddx_virtual_from_mode() ? 0 : (int)l->pitch_pixels;
        s->display.virtualY = 0;
        s->display.defaultVisual = -1;
        /* The Display subsection's Modes line, when the port gives one
         * (xddx.h xddx_display_modes; NULL for every earlier port). */
        s->display.modes = xddx_display_modes(l, want);
        scrn->monitor = &s->monitor;
        if (!scrn->PreInit(scrn, 0)) {
            /* A configuration whose PreInit failed is not kept. */
            if (!xf86GARTCloseScreen(scrn->scrnIndex)) return -EIO_;
            release_maps(p);
            int e = p->fault ? result(p) : -ENODEV_;
            int index = scrn->scrnIndex; /* scrn is one of the blocks freed next */
            xddx_screen_dispose(scrn);
            xddx_i2c_forget(index);
            xddx_free_owner((unsigned long)index + 1);
            xddx_forget_screen(index);
            unsigned char *raw = (unsigned char *)s;
            for (size_t i = 0; i < sizeof(*s); i++) raw[i] = 0;
            s->device.chipID = s->device.chipRev = -1;
            return e;
        }
        /* The multi-aperture profile retains the persistent mappings that
         * drivers such as NV03 create in PreInit for later VT operations. */
        if (!checked_profile(p)) release_maps(p);
        s->preinit = true;
    }
    DisplayModePtr m = find_mode(p, scrn, want);
    if (!m) return -EINVAL_;
    int index = scrn->scrnIndex;
    if (!s->open) {
        scrn->currentMode = m;
        scrn->frameX0 = scrn->frameY0 = 0;
        scrn->frameX1 = m->HDisplay - 1; scrn->frameY1 = m->VDisplay - 1;
        scrn->vtSema = FALSE;
        /* xf86Init.c InitOutput hooks the ScrnInfoRec into the screen's
         * privates (XF86SCRNINFO, used by MGA); set before ScreenInit so a
         * failed allocation touches no hardware. */
        if (!dixSetPrivate(&s->screen.devPrivates, xf86ScreenKey, scrn)) return -ENOMEM_;
        /* dix/main.c 204-216: InitOutput (the screens' ScreenInit), then
         * InitExtensions (the loaded modules' extensions, xserver.c), then
         * each screen's CreateScreenResources. */
        Bool screen_ok = scrn->ScreenInit(index, &s->screen, 0, NULL);
        if (screen_ok) xddx_init_extensions();
        if (!screen_ok ||
            (s->screen.CreateScreenResources && !s->screen.CreateScreenResources(&s->screen))) {
            if (checked_profile(p)) {
                /* Do not attempt LeaveVT with a latched access fault or
                 * forget its VT obligation. No native drawing is admitted. */
                s->failed_start = true;
                p->current = s;
                p->state = XDDX_CLOSED;
                return p->fault ? result(p) : -EIO_;
            }
            /* Undo what a failed server start leaves: the mode (if it was
             * written), the driver's records, the mappings. */
            if (!xddx_release_ready(scrn)) {
                p->current = s; s->failed_start = true;
                return -EBUSY_;
            }
            if (scrn->vtSema) { scrn->LeaveVT(index, 0); scrn->vtSema = FALSE; }
            xddx_extensions_close(); /* the generation ends: nothing it registered stays */
            release_maps(p);
            generation_end(p, s, true);
            s->xaa = NULL; s->exa = NULL; s->dga = NULL; s->dpms = NULL; s->load_palette = NULL;
            return p->fault ? result(p) : -EIO_;
        }
        p->current = s;
        s->open = true;
        p->state = XDDX_ACTIVE;
        if (!kept(p)) {
            load_palette(p, s); /* CMapInstallColormap of the default map */
            /* dix main(): dixSaveScreens(SCREEN_SAVER_FORCER) ends the
             * blanking a driver's ScreenInit may leave in place. */
            s->screen.SaveScreen(&s->screen, SCREEN_SAVER_FORCER);
        }
    } else if (p->state == XDDX_AWAY) {
        /* xf86VTSwitch, entering. */
        int prepared=dri1_vt(p,XDDX_DRI1_ENTER_PREPARE);
        if (prepared) return prepared;
        if (p->dri1_return_deferred) {
            int lock=xddx_dri1_return_lock(p);
            if (lock) return lock;
        }
        scrn->currentMode = m;
        scrn->frameX0 = scrn->frameY0 = 0;
        scrn->frameX1 = m->HDisplay - 1; scrn->frameY1 = m->VDisplay - 1;
        if (!scrn->EnterVT(index, 0)) {
            (void)dri1_vt(p,XDDX_DRI1_ENTER_ABORT);
            if (s->dri1_vt_retained && !p->fault) p->fault="dri1_vt_restore_failed";
            return p->fault ? result(p) : -EIO_;
        }
        scrn->vtSema = TRUE;
        p->state = XDDX_ACTIVE;
        if (!kept(p)) {
            load_palette(p, s); /* CMapEnterVT */
            s->screen.SaveScreen(&s->screen, SCREEN_SAVER_FORCER); /* xf86VTSwitch */
        }
        int restored=p->fault ? result(p) :
            dri1_vt(p,p->dri1_return_deferred ? XDDX_DRI1_ENTER_VERIFY : XDDX_DRI1_ENTER_COMMIT);
        if (restored) {
            (void)dri1_vt(p,XDDX_DRI1_ENTER_ABORT);
            if (s->dri1_vt_retained && !p->fault) p->fault="dri1_vt_commit_failed";
            return restored;
        }
    } else if (m != scrn->currentMode) {
        /* xf86SwitchMode. */
        quiesce(p, s);
        if (checked_profile(p) && p->fault) return result(p);
        xddx_dri2_invalidate(&s->screen);
        if (!scrn->SwitchMode(index, m, 0)) return p->fault ? result(p) : -EIO_;
        scrn->currentMode = m;
        scrn->frameX0 = scrn->frameY0 = 0;
        scrn->frameX1 = m->HDisplay - 1; scrn->frameY1 = m->VDisplay - 1;
        scrn->AdjustFrame(index, 0, 0, 0);
        load_palette(p, s); /* CMAP_RELOAD_ON_MODE_SWITCH */
    }
    p->mode.width = (unsigned)m->HDisplay; p->mode.height = (unsigned)m->VDisplay;
    p->mode.refresh = (unsigned)((mode_refresh(p, m) + 500) / 1000);
    return result(p);
}
int xddx_leave(struct xddx *p)
{
    if (p && (p->framebuffer_owner || p->scanout_owner || p->mapping_callbacks)) return -EBUSY_;
    if (!p || p != xddx_current) return -EINVAL_;
    if (p->event_dispatch) return -EBUSY_;
    if (p->vt_switch_disabled) return -EBUSY_;
    if (p->current && xddx_xvmc_transition_busy &&
        xddx_xvmc_transition_busy(&p->current->screen)) return -EBUSY_;
    xddx_wait_begin();
    if (p->state != XDDX_ACTIVE || !p->current)
        return p->state == XDDX_AWAY ? dri1_vt(p,XDDX_DRI1_LEAVE_COMMIT) : -EINVAL_;
    struct xddx_screen *s = p->current;
    if (xddx_exa_access_active(&s->screen)) return -EBUSY_;
    if (checked_profile(p) && p->fault) return result(p);
    int authority=p->sv->dri1_authorize ? p->sv->dri1_authorize(p->sv->ctx) : 0;
    if (authority) return authority;
    /* fx-recland: the DRI wakeup reference is the lent master's (VIA,
     * services->dri1_authorize). Since fx-vialand the X server's own DRI1
     * masters (i810, Radeon UMS, SiS) have a DRI screen private too; their
     * lock stays with the request boundary (xddx_request_begin/end). */
    int lock=p->sv->dri1_authorize ? xddx_dri1_lent_resume(p) : 0;
    if (lock) return lock;
    int prepared=dri1_vt(p,XDDX_DRI1_LEAVE_PREPARE);
    if (prepared) return prepared;
    if (!checked_drm(p)) p->fault = NULL;
    if (!engine_lost(p)) quiesce(p, s);
    if (checked_profile(p) && p->fault) {
        /* Quiesce itself failed after admission closed. Keep every client
         * excluded; clearing the generic fault is not a stop certificate. */
        return result(p);
    }
    if (!xddx_release_ready(s->scrn)) {
        if (!p->fault) (void)dri1_vt(p,XDDX_DRI1_LEAVE_ABORT);
        return -EBUSY_;
    }
    if (XDDX_HOOK(vt_ready) && !XDDX_HOOK(vt_ready)(s->scrn)) {
        if (!p->fault) (void)dri1_vt(p,XDDX_DRI1_LEAVE_ABORT);
        return -EBUSY_;
    }
    if (p->sv->vt_snapshot) {
        int e=p->sv->vt_snapshot(p->sv->ctx);
        if (e) {
            if (!p->fault) (void)dri1_vt(p,XDDX_DRI1_LEAVE_ABORT);
            return e;
        }
    }
    /* xf86VTSwitch, leaving. As in the X server the mappings stay: the driver
     * touches none of them until the next EnterVT. fx-r300 c22 (design
     * f7-family-radeon-r300.md 21.35): so do the DRI2 drawables and their
     * buffers. X.Org 1.7.7's dri2.c has no VT hook (DRI2 clients keep their
     * buffers across a VT switch; xf86VTSwitch only calls LeaveVT), and the
     * buffers are pixmaps whose objects the KMS module keeps; while the VT
     * is away every DRI2 entry point refuses (ready(): vtSema and master).
     * Close and mode changes still cancel them (DRI2CloseScreen,
     * xddx_enter's SwitchMode and close_screen paths). */
    /* A fault LeaveVT itself latches (a failed DropMaster) keeps the screen
     * ACTIVE/vtSema: ownership was not handed back. A non-physical port's
     * earlier quiesce fault (a failed EXA marker) stays the reported error
     * while a completed LeaveVT still leaves the VT, as before
     * (tests/host/mga_ddx_test.c scenario; f7-family-radeon-r300.md 21.21).
     * LeaveVT runs on its own fault record (21.22): the earlier fault is
     * held, still excluding the hardware, so LeaveVT's own failure is seen
     * after a quiesce fault too; the first fault stays the reported one. */
    const char *earlier = p->fault;
    p->fault_hold = earlier; p->fault = NULL;
    s->scrn->LeaveVT(s->scrn->scrnIndex, 0);
    const char *own = p->fault;
    p->fault = earlier ? earlier : own; p->fault_hold = NULL;
    if (own) return result(p);
    s->scrn->vtSema = FALSE;
    s->resident_rows = 0;
    p->state = XDDX_AWAY;
    int parked=dri1_vt(p,XDDX_DRI1_LEAVE_COMMIT);
    return parked ? parked : result(p);
}

const char *xddx_fault(const struct xddx *p) { return p ? p->fault : "closed"; }
void xddx_fault_clear(struct xddx *p)
{
    /* A failed retained-client transition owns more than a generic access
     * fault: its original device callbacks/snapshots must be restored by a
     * qualified owner. Keep its failure across ordinary fault clearing. */
    if (p && !p->recovering && !p->recovery_failed &&
        (!p->current || !p->current->dri1_vt_retained)) p->fault = NULL;
}

int xddx_recover(struct xddx *p,bool verified_vt_return)
{
    if (!p || p!=xddx_current || !p->current || !p->current->open) return -EINVAL_;
    struct xddx_screen *s=p->current;
    if (p->recovering || p->framebuffer_owner || p->mapping_callbacks || p->event_dispatch ||
        (p->state!=XDDX_ACTIVE && p->state!=XDDX_BORROWED_3D &&
         !(verified_vt_return && p->state==XDDX_AWAY)) || (!s->scrn->vtSema && !verified_vt_return) ||
        xddx_exa_access_active(&s->screen) ||
        (xddx_xvmc_transition_busy && xddx_xvmc_transition_busy(&s->screen))) return -EBUSY_;
    if (!XDDX_HOOK(recover_init) || !XDDX_HOOK(recover_test) || !XDDX_HOOK(recover_commit))
        return -EOPNOTSUPP_;
    /* A provider's prepare closes every client entry, including calls that
     * can sleep before publishing a file. No hardware work before it succeeds.
     * An interrupted LeaveVT may already own the same retained exclusion. */
    int e=xddx_dri1_recover_lock(p);
    if (e) return e;
    e=p->sv->dri1_vt ? p->sv->dri1_vt(p->sv->drm_ctx,XDDX_DRI1_RECOVER_PREPARE) : 0;
    if (e) {
        if (!s->dri1_vt_retained) {
            const char *fault=p->fault;p->fault=NULL;
            (void)xddx_dri1_recover_unlock(p);p->fault=fault;
        }
        return e;
    }
    enum xddx_state previous_state=p->state;
    Bool previous_vt=s->scrn->vtSema;
    if (!p->recovery_fault) p->recovery_fault=p->fault;
    p->recovering=true;
    /* Only the common DOS broker's verified return may lend the retained
     * VT to its own recovery calls. Admission remains closed throughout. */
    p->state=XDDX_ACTIVE;
    if (verified_vt_return) s->scrn->vtSema=TRUE;
    p->recovery_failed=true;
    p->fault=NULL;
    xddx_wait_begin();
    if (p->sv->dri1_vt) e=p->sv->dri1_vt(p->sv->drm_ctx,XDDX_DRI1_RECOVER_STOP);
    if (!e && !p->fault) e=XDDX_HOOK(recover_init)(s->scrn);
    if (!e && !p->fault && p->sv->dri1_vt)
        e=p->sv->dri1_vt(p->sv->drm_ctx,XDDX_DRI1_RECOVER_START);
    if (!e && !p->fault) e=XDDX_HOOK(recover_test)(s->scrn);
    if (!e && !p->fault && p->sv->dri1_vt)
        e=p->sv->dri1_vt(p->sv->drm_ctx,XDDX_DRI1_RECOVER_VERIFY);
    if (!e && !p->fault) e=XDDX_HOOK(recover_commit)(s->scrn);
    if (p->fault && !e) e=result(p);
    if (!e) e=xddx_dri1_recover_unlock_ready(p);
    if (!e && p->sv->dri1_vt && !p->dri1_return_deferred)
        e=p->sv->dri1_vt(p->sv->drm_ctx,XDDX_DRI1_RECOVER_COMMIT);
    if (e) {
        if (p->sv->dri1_vt) (void)p->sv->dri1_vt(p->sv->drm_ctx,XDDX_DRI1_RECOVER_ABORT);
        /* Admission is closed by the provider's lost/paused state. The
         * server lock must not survive ABORT, including a failed DOS return. */
        const char *fault=p->fault;p->fault=NULL;
        xddx_dri1_recover_abort_unlock(p);p->fault=fault;
        if (!p->fault) p->fault=p->recovery_fault ? p->recovery_fault : "xddx_recovery_failed";
        p->recovering=false;
        p->state=previous_state;s->scrn->vtSema=previous_vt;
        return e;
    }
    /* Positive certificate: device tests and the provider's final DMA/IRQ
     * obligations all passed. Native publication below never yields. */
    /* No callback or yield lies between the preflight, COMMIT and unlock.
     * The original void DRIUnlock consumes the already checked references. */
    int unlocked=p->dri1_return_deferred ? 0 : xddx_dri1_recover_unlock(p);
    if (p->dri1_return_deferred) p->dri1_return_recovery=true;
    s->exa_sync_failed=false;
    s->dri1_vt_retained=p->dri1_return_deferred;
    p->fault=unlocked ? "xddx_recover_unlock_failed" : NULL;
    p->fault_hold=NULL;
    p->recovery_fault=NULL;
    p->recovery_failed=false;
    p->recovered_timeouts=p->engine_timeouts;
    p->recovering=false;
    p->state=XDDX_ACTIVE;
    return 0;
}

/* ---- 2D ---- */
static struct xddx_screen *engine(struct xddx *p, int x, int y, int w, int h, int *error)
{
    if (p && (p->framebuffer_owner || p->mapping_callbacks)) { *error = -EBUSY_; return NULL; }
    struct xddx_screen *s = p && p == xddx_current ? p->current : NULL;
    if (!s || p->state != XDDX_ACTIVE) { *error = -EINVAL_; return NULL; }
    if (s->exa && s->exa_sync_failed && !p->fault) p->fault = "xddx_exa_sync_failed";
    if (p->fault) { *error = result(p); return NULL; }
    xddx_wait_begin();
    if (!s->xaa && !s->exa) { *error = -EOPNOTSUPP_; return NULL; }
    if (s->exa && !xddx_exa_pixmap_valid(&s->screen.pixmap)) { *error = -EINVAL_; return NULL; }
    /* XAA clips every primitive to the screen before the driver sees it. */
    if (w <= 0 || h <= 0 || x < 0 || y < 0 || x > s->scrn->displayWidth - w ||
        y > (s->resident_rows ? (int)s->resident_rows : s->exa ? s->screen.pixmap.drawable.height : p->driver->last_row(s->scrn) + 1) - h) { *error = -EINVAL_; return NULL; }
    return s;
}
static int finish(struct xddx *p, struct xddx_screen *s)
{
    /* The CiukiOS 2D entry points are synchronous: XAA's deferred sync
     * (SET_SYNC_FLAG, then Sync before the next framebuffer access) runs now. */
    if (s->exa) { exaMarkSync(&s->screen); exaWaitSync(&s->screen); }
    else { s->xaa->Sync(s->scrn); s->xaa->NeedToSync = FALSE; }
    return result(p);
}
int xddx_sync(struct xddx *p)
{
    if (p && (p->framebuffer_owner || p->mapping_callbacks)) return -EBUSY_;
    struct xddx_screen *s = p && p == xddx_current ? p->current : NULL;
    if (!s || p->state != XDDX_ACTIVE) return -EINVAL_;
    xddx_wait_begin();
    if (!s->xaa && !s->exa) return 0;
    if (p->fault) return result(p);
    return finish(p, s);
}
int xddx_handoff_3d(struct xddx *p)
{
    if (p && (p->framebuffer_owner || p->scanout_owner || p->mapping_callbacks)) return -EBUSY_;
    if (!p || p != xddx_current || !p->current) return -EINVAL_;
    if (p->event_dispatch) return -EBUSY_;
    if (p->state != XDDX_ACTIVE) return -EBUSY_;
    struct xddx_screen *s = p->current;
    if (xddx_exa_access_active(&s->screen)) return -EBUSY_;
    if (!xddx_3d_supported() || !p->sv->gpu_quiesce) return -EOPNOTSUPP_;
    if (s->exa) {
        if (!s->exa->WaitMarker || !XDDX_HOOK(idle_2d) || !XDDX_HOOK(resume_2d))
            return -EOPNOTSUPP_;
    } else if (!s->xaa || !s->xaa->Sync) return -EOPNOTSUPP_;
    if (p->engine_timeouts>p->recovered_timeouts) return -EIO_;
    int e = xddx_sync(p);
    if (e) return e;
    xddx_dri2_invalidate(&s->screen);
    if (s->exa) {
        /* A completed fence may precede later work on another GPU engine.
         * Keep ACTIVE until the port proves the full idle postcondition. */
        e = xddx_idle_2d(s->scrn);
        if (e || p->fault) return e ? e : result(p);
        if (p->engine_timeouts>p->recovered_timeouts || s->exa_sync_failed) return -EIO_;
    }
    s->resident_rows = 0;
    p->state = XDDX_BORROWED_3D;
    return 0;
}
int xddx_handback_2d(struct xddx *p)
{
    if (p && (p->framebuffer_owner || p->mapping_callbacks)) return -EBUSY_;
    if (!p || p != xddx_current || !p->current) return -EINVAL_;
    if (p->state != XDDX_BORROWED_3D) return -EBUSY_;
    if (!xddx_3d_supported() || !p->sv->gpu_quiesce) return -EOPNOTSUPP_;
    /* No read, write or synthetic wait before the owner proves all GPU
     * users stopped. On refusal the exact borrowed state is retained. */
    int e = p->sv->gpu_quiesce(p->sv->ctx);
    if (e) return e;
    if (p->engine_timeouts>p->recovered_timeouts || p->fault) return -EIO_;
    xddx_wait_begin();
    e = xddx_resume_2d(p->current->scrn);
    if (e || p->fault) return e ? e : result(p);
    p->state = XDDX_ACTIVE;
    return 0;
}
/* The pinned root pixmap may use the checked physical-service mapping
 * table instead of the legacy fb_map slot. Admit only the exact mapped
 * tail behind its actual pixel pointer, as the framebuffer manager does. */
static uint64_t resident_frame_bytes(const struct xddx *p,const struct xddx_screen *s)
{
    uintptr_t bits=(uintptr_t)s->screen.pixmap.devPrivate.ptr;
    if (!bits) return 0;
    if (!p->sv->physical_read) {
        uintptr_t base=(uintptr_t)p->fb_map;
        return base && bits>=base && bits-base<p->fb_bytes ? p->fb_bytes-(bits-base) : 0;
    }
    for (unsigned i=0;i<32;i++) {
        uintptr_t base=(uintptr_t)p->maps[i].address;
        if (base && p->maps[i].kind==XDDX_MAP_FRAMEBUFFER && bits>=base && bits-base<p->maps[i].bytes)
            return p->maps[i].bytes-(bits-base);
    }
    return 0;
}
int xddx_resident_rows(struct xddx *p, unsigned rows)
{
    struct xddx_screen *s = p && p == xddx_current ? p->current : NULL;
    if (!s || p->state != XDDX_ACTIVE) return -EINVAL_;
    if (!rows) { s->resident_rows = 0; return 0; }
    if (p->fault) return result(p);
    uint64_t pitch = (uint64_t)(unsigned)s->scrn->displayWidth * (s->layout.bpp / 8);
    bool bo = s->exa && (s->exa->flags & EXA_HANDLES_PIXMAPS);
    if ((!s->xaa && !s->exa) || rows < p->mode.height || rows > 65535 || !pitch ||
        (!bo && pitch * rows > resident_frame_bytes(p,s))) return -EOPNOTSUPP_;
    /* A BO-managed EXA screen is a separate allocation. Extending its
     * header would claim storage the BO never owns. Linear EXA alone can
     * address the owner's pinned tail, through an independent local header
     * in fill/copy below, never by resizing DIX's root pixmap. */
    if (s->exa && (rows > (unsigned)s->exa->maxY ||
        (bo ? rows > s->screen.pixmap.drawable.height || !xddx_exa_pixmap_valid(&s->screen.pixmap) :
              pitch * rows > s->exa->memorySize))) return -EOPNOTSUPP_;
    s->resident_rows = rows;
    return 0;
}
int xddx_adjust_frame(struct xddx *p, unsigned row)
{
    struct xddx_screen *s = p && p == xddx_current ? p->current : NULL;
    if (!s || p->state != XDDX_ACTIVE || !s->scrn->AdjustFrame) return -EOPNOTSUPP_;
    if (row && (!s->resident_rows || (uint64_t)row + p->mode.height > s->resident_rows)) return -EINVAL_;
    int e = xddx_sync(p);
    if (e) return e;
    xddx_wait_begin();
    /* A resident page changes the scanout allocation, while Ciuki cursor
     * coordinates remain relative to the same visible desktop. The DDX
     * may rewrite frameX/Y during AdjustFrame (Mach64 does); retain its
     * original logical viewport for cursor and VT/mode callbacks. */
    int x0=s->scrn->frameX0,x1=s->scrn->frameX1;
    int y0=s->scrn->frameY0,y1=s->scrn->frameY1;
    s->scrn->frameX0 = 0; s->scrn->frameX1 = (int)p->mode.width - 1;
    s->scrn->frameY0 = (int)row; s->scrn->frameY1 = (int)(row + p->mode.height) - 1;
    s->scrn->AdjustFrame(s->scrn->scrnIndex, 0, (int)row, 0);
    s->scrn->frameX0=x0; s->scrn->frameX1=x1;
    s->scrn->frameY0=y0; s->scrn->frameY1=y1;
    return result(p);
}
int xddx_wait_vblank(struct xddx *p)
{
    if (!p || p != xddx_current || !p->current || p->state != XDDX_ACTIVE) return -EINVAL_;
    if (p->fault) return result(p);
    uint8_t misc = p->sv->port_in(p->sv->ctx, 0x3cc);
    if (misc == 255) return -EIO_;
    uint16_t status = (misc & 1) ? 0x3da : 0x3ba;
    uint64_t start = p->sv->now_us(p->sv->ctx), last = start;
    unsigned stalled = 0;
    for (unsigned phase = 0; phase < 2; phase++) for (;;) {
        uint8_t v = p->sv->port_in(p->sv->ctx, status);
        if (v == 255) return -EIO_;
        if (((v & 8) != 0) != (phase == 0)) break;
        uint64_t now = p->sv->now_us(p->sv->ctx);
        if (now - start >= 80000 || (now <= last && ++stalled >= 4096)) {
            p->retrace_timeouts++; return -ETIMEDOUT_;
        }
        if (now > last) { last = now; stalled = 0; }
        p->sv->delay_us(p->sv->ctx, 5);
    }
    return 0;
}
int xddx_fill(struct xddx *p, int x, int y, int w, int h, uint32_t pixel)
{
    int e = 0;
    struct xddx_screen *s = engine(p, x, y, w, h, &e);
    if (!s) return e;
    if (s->exa) {
        PixmapRec resident;
        PixmapPtr pixmap = &s->screen.pixmap;
        if (s->resident_rows && !(s->exa->flags & EXA_HANDLES_PIXMAPS)) {
            resident = *pixmap; resident.drawable.height = s->resident_rows; pixmap = &resident;
        }
        if (x > s->exa->maxX - w + 1 || y > s->exa->maxY - h + 1 ||
            !s->exa->PrepareSolid(pixmap, GXcopy, ~0u, pixel)) return p->fault ? result(p) : -EOPNOTSUPP_;
        s->exa->Solid(pixmap, x, y, x+w, y+h); s->exa->DoneSolid(pixmap);
        return finish(p, s);
    }
    /* A driver may withhold solid fills on some chips while its DGA FillRect
     * still calls the hook. */
    if (!s->xaa->SetupForSolidFill || !s->xaa->SubsequentSolidFillRect) return -EOPNOTSUPP_;
    if (s->dga && s->dga->FillRect) s->dga->FillRect(s->scrn, x, y, w, h, pixel);
    else {
        s->xaa->SetupForSolidFill(s->scrn,(int)pixel,GXcopy,~0u);
        if (p->fault) return result(p);
        s->xaa->SubsequentSolidFillRect(s->scrn,x,y,w,h);
        SET_SYNC_FLAG(s->xaa);
    }
    return finish(p, s);
}
int xddx_copy(struct xddx *p, int sx, int sy, int dx, int dy, int w, int h)
{
    int e = 0;
    struct xddx_screen *s = engine(p, dx, dy, w, h, &e);
    if (!s) return e;
    if (!engine(p, sx, sy, w, h, &e)) return e;
    if (s->exa) {
        PixmapRec resident;
        PixmapPtr pixmap = &s->screen.pixmap;
        if (s->resident_rows && !(s->exa->flags & EXA_HANDLES_PIXMAPS)) {
            resident = *pixmap; resident.drawable.height = s->resident_rows; pixmap = &resident;
        }
        int xdir = sx < dx ? -1 : 1, ydir = sy < dy ? -1 : 1;
        if (s->exa->flags & EXA_TWO_BITBLT_DIRECTIONS) xdir = ydir = sy < dy || (sy == dy && sx < dx) ? -1 : 1;
        if (sx > s->exa->maxX-w+1 || dx > s->exa->maxX-w+1 || sy > s->exa->maxY-h+1 || dy > s->exa->maxY-h+1 ||
            !s->exa->PrepareCopy(pixmap, pixmap, xdir, ydir, GXcopy, ~0u)) return p->fault ? result(p) : -EOPNOTSUPP_;
        s->exa->Copy(pixmap, sx, sy, dx, dy, w, h); s->exa->DoneCopy(pixmap);
        return finish(p, s);
    }
    if (!s->xaa->SetupForScreenToScreenCopy || !s->xaa->SubsequentScreenToScreenCopy) return -EOPNOTSUPP_;
    /* XAA xaaCpyArea.c: a left-to-right-only engine needs rightmost-first
     * nonoverlapping stripes for a same-row rightward copy. DGA helpers
     * alone do not enforce the XAA restriction (Cirrus Laguna). */
    if ((s->xaa->ScreenToScreenCopyFlags & ONLY_LEFT_TO_RIGHT_BITBLT) && sy == dy && sx < dx) {
        int stripe = dx - sx < 16 ? dx - sx : 16;
        int full = w / stripe, extra = w % stripe;
        s->xaa->SetupForScreenToScreenCopy(s->scrn, 1, 1, GXcopy, ~0u, -1);
        if (p->fault) return result(p);
        if (extra) s->xaa->SubsequentScreenToScreenCopy(s->scrn, sx + full * stripe, sy,
                                                       dx + full * stripe, dy, extra, h);
        for (int i = full - 1; i >= 0 && !p->fault; i--)
            s->xaa->SubsequentScreenToScreenCopy(s->scrn, sx + i * stripe, sy, dx + i * stripe, dy, stripe, h);
        return finish(p, s);
    }
    if (s->dga && s->dga->BlitRect) s->dga->BlitRect(s->scrn, sx, sy, w, h, dx, dy);
    else {
        s->xaa->SetupForScreenToScreenCopy(s->scrn,dx>sx?-1:1,dy>sy?-1:1,GXcopy,~0u,-1);
        if (p->fault) return result(p);
        s->xaa->SubsequentScreenToScreenCopy(s->scrn,sx,sy,dx,dy,w,h);
        SET_SYNC_FLAG(s->xaa);
    }
    return finish(p, s);
}
/* xaaCpyArea.c: XAADoBitBlt selects xdir and ydir independently for
 * overlapping drawables; XAAScreenToScreenBitBlt dispatches a single box.
 * DGA's BlitRect may choose different directions and is not CopyArea. */
int xddx_copy_area(struct xddx *p, int sx, int sy, int dx, int dy, int w, int h)
{
    int e = 0;
    struct xddx_screen *s = engine(p, dx, dy, w, h, &e);
    if (!s) return e;
    if (!engine(p, sx, sy, w, h, &e)) return e;
    XAAInfoRecPtr a = s->xaa;
    int xdir = sx < dx ? -1 : 1, ydir = sy < dy ? -1 : 1;
    if (!a->SetupForScreenToScreenCopy || !a->SubsequentScreenToScreenCopy ||
        ((a->CopyAreaFlags & ONLY_TWO_BITBLT_DIRECTIONS) && xdir != ydir) ||
        ((a->CopyAreaFlags & ONLY_LEFT_TO_RIGHT_BITBLT) && xdir != 1)) return -EOPNOTSUPP_;
    a->SetupForScreenToScreenCopy(s->scrn, xdir, ydir, GXcopy, ~0u, -1);
    if (p->fault) return result(p);
    a->SubsequentScreenToScreenCopy(s->scrn, sx, sy, dx, dy, w, h);
    SET_SYNC_FLAG(a);
    return finish(p, s);
}
int xddx_pattern(struct xddx *p, int x, int y, int w, int h, const uint8_t pat[8], uint32_t fg, uint32_t bg)
{
    int e = 0;
    struct xddx_screen *s = engine(p, x, y, w, h, &e);
    if (!s) return e;
    if (!pat) return -EINVAL_;
    if (!s->xaa || !s->xaa->SetupForMono8x8PatternFill || !s->xaa->SubsequentMono8x8PatternFillRect) return -EOPNOTSUPP_;
    /* XAAFillMono8x8PatternRectsScreenOrigin with HARDWARE_PATTERN_PROGRAMMED_BITS
     * | HARDWARE_PATTERN_SCREEN_ORIGIN and a pattern anchored at the screen
     * origin: row 0 in the low byte, no rotation; the leftmost pixel in each
     * byte's most significant bit with BIT_ORDER_IN_BYTE_MSBFIRST (ViRGE),
     * in its least significant bit without it (Mach64 on little-endian). */
    uint8_t rows[8];
    for (unsigned i = 0; i < 8; i++) {
        uint8_t v = pat[i];
        if (!(s->xaa->Mono8x8PatternFillFlags & BIT_ORDER_IN_BYTE_MSBFIRST)) { /* leftmost pixel in bit 0 */
            v = (uint8_t)((v & 0x55) << 1 | (v >> 1 & 0x55));
            v = (uint8_t)((v & 0x33) << 2 | (v >> 2 & 0x33));
            v = (uint8_t)(v << 4 | v >> 4);
        }
        rows[i] = v;
    }
    int pattern0 = (int)((uint32_t)rows[0] | (uint32_t)rows[1] << 8 | (uint32_t)rows[2] << 16 | (uint32_t)rows[3] << 24);
    int pattern1 = (int)((uint32_t)rows[4] | (uint32_t)rows[5] << 8 | (uint32_t)rows[6] << 16 | (uint32_t)rows[7] << 24);
    if (!(s->xaa->Mono8x8PatternFillFlags & HARDWARE_PATTERN_PROGRAMMED_BITS)) {
        if (!(s->xaa->Mono8x8PatternFillFlags & HARDWARE_PATTERN_SCREEN_ORIGIN)) return -EOPNOTSUPP_;
        /* XAAWriteMono8x8PatternToCache: the driver takes pixel coordinates
         * in reserved framebuffer storage. Drain before rewriting it. */
        e = xddx_sync(p);
        if (e) return e;
        e = xddx_fbman_pattern(s, rows, &pattern0, &pattern1);
        if (e) return e;
    }
    s->xaa->SetupForMono8x8PatternFill(s->scrn, pattern0, pattern1, (int)fg, (int)bg, GXcopy, ~0u);
    if (p->fault) return result(p);
    /* xaa/xaaFillRect.c XAAFillMono8x8PatternRectsScreenOrigin: with
     * HARDWARE_PATTERN_PROGRAMMED_ORIGIN the Subsequent call gets the
     * pattern origin, (-xorigin) & 7 and (-yorigin) & 7, which is 0 for a
     * screen-anchored pattern (xf86-video-tdfx); otherwise the bits again. */
    bool origin = s->xaa->Mono8x8PatternFillFlags & HARDWARE_PATTERN_PROGRAMMED_ORIGIN;
    s->xaa->SubsequentMono8x8PatternFillRect(s->scrn, origin ? 0 : pattern0, origin ? 0 : pattern1, x, y, w, h);
    SET_SYNC_FLAG(s->xaa);
    return finish(p, s);
}
/* XAA's CPU-to-screen transfer for a driver without CPU_TRANSFER_BASE_FIXED:
 * consecutive dwords at increasing addresses of the transfer range, wrapping
 * to its base (XAAMoveDWORDS over a wrapping range). */
static void transfer(struct xddx *p, struct xddx_screen *s, unsigned char *base, int range, const uint8_t *rows,
                     unsigned stride, unsigned row_bytes, int h)
{
    unsigned at = 0, limit = (unsigned)range & ~3u;
    unsigned dwords = (row_bytes + 3) / 4;
    for (int y = 0; y < h; y++) {
        const uint8_t *row = rows + (size_t)y * stride;
        for (unsigned i = 0; i < dwords; i++) {
            uint32_t v = 0;
            for (unsigned b = 0; b < 4; b++) if (i * 4 + b < row_bytes) v |= (uint32_t)row[i * 4 + b] << (8 * b);
            MMIO_OUT32(base, at, v);
            if (p->fault) return;
            at += 4;
            if (at >= limit) at = 0;
        }
    }
    (void)s;
}
/* Device staging is shared by monochrome and packed-pixel scanlines. */
static bool device_buffer(struct xddx *p, unsigned char *buffer, unsigned bytes)
{
    uintptr_t address=(uintptr_t)buffer,first=(uintptr_t)p->reg_map;
    if (first && address>=first && bytes<=p->reg_bytes && address-first<=p->reg_bytes-bytes) return true;
    if (p->sv->physical_write) for (unsigned i=0;i<32;i++) {
        first=(uintptr_t)p->maps[i].address;
        if(first && p->maps[i].kind==XDDX_MAP_REGISTERS && bytes<=p->maps[i].bytes &&
           address>=first && address-first<=p->maps[i].bytes-bytes) return true;
    }
    return false;
}
/* XAA's scanline variant (xaa/xaaBitmap.c XAAWriteBitmapScanlineColorExpand,
 * opaque, skipleft 0): one padded scanline at a time into the driver's
 * buffer, then SubsequentColorExpandScanline. Input bits are MSB first; a
 * driver without BIT_ORDER_IN_BYTE_MSBFIRST takes the leftmost pixel in each
 * byte's least significant bit. TRIPLE_BITS_24BPP layouts are not offered. */
static int expand_scanlines(struct xddx *p, struct xddx_screen *s, int x, int y, int w, int h, const uint8_t *bits,
                            unsigned stride, uint32_t fg, uint32_t bg)
{
    XAAInfoRecPtr xaa = s->xaa;
    unsigned flags = xaa->ScanlineCPUToScreenColorExpandFillFlags;
    unsigned bytes = (unsigned)(w + 7) / 8, padded = (bytes + 3) & ~3u;
    if (flags & TRIPLE_BITS_24BPP) return -EOPNOTSUPP_;
    xaa->SetupForScanlineCPUToScreenColorExpandFill(s->scrn, (int)fg, (int)bg, GXcopy, ~0u);
    if (p->fault) return result(p);
    xaa->SubsequentScanlineCPUToScreenColorExpandFill(s->scrn, x, y, w, h, 0);
    if (p->fault) return result(p);
    for (int row = 0; row < h; row++) {
        /* The driver may rotate buffer[0] in SubsequentColorExpandScanline
         * (i810 scratch-ring staging), as XAA re-reads it for each row. */
        unsigned char *buffer = xaa->ScanlineColorExpandBuffers[0];
        if (!buffer) return -EIO_;
        /* A register-window staging buffer takes checked dword transfers
         * in both aperture profiles (NV03/MGA); RAM scratch takes bytes. */
        bool device = device_buffer(p, buffer, padded);
        const uint8_t *in = bits + (size_t)row * stride;
        uint32_t word=0;
        for (unsigned i = 0; i < padded; i++) {
            uint8_t v = i < bytes ? in[i] : 0;
            if (i + 1 == bytes && (w & 7)) v &= (uint8_t)(0xff00u >> (w & 7)); /* no stray bits past w */
            if (!(flags & BIT_ORDER_IN_BYTE_MSBFIRST)) {
                v = (uint8_t)((v & 0x55) << 1 | (v >> 1 & 0x55));
                v = (uint8_t)((v & 0x33) << 2 | (v >> 2 & 0x33));
                v = (uint8_t)(v << 4 | v >> 4);
            }
            if(device) {
                word|=(uint32_t)v<<(8*(i&3));
                if((i&3)==3){MMIO_OUT32(buffer,i-3,word);word=0;}
                if (p->fault) return result(p);
            } else buffer[i] = v;
        }
        xaa->SubsequentColorExpandScanline(s->scrn, 0);
        if (p->fault) break;
    }
    SET_SYNC_FLAG(xaa);
    return finish(p, s);
}
int xddx_expand(struct xddx *p, int x, int y, int w, int h, const uint8_t *bits, unsigned stride, uint32_t fg, uint32_t bg)
{
    int e = 0;
    struct xddx_screen *s = engine(p, x, y, w, h, &e);
    if (!s) return e;
    if (!bits || stride < (unsigned)(w + 7) / 8) return -EINVAL_;
    if (!s->xaa) return -EOPNOTSUPP_;
    if ((!s->xaa->SetupForCPUToScreenColorExpandFill || !s->xaa->SubsequentCPUToScreenColorExpandFill) &&
        s->xaa->SetupForScanlineCPUToScreenColorExpandFill && s->xaa->SubsequentScanlineCPUToScreenColorExpandFill &&
        s->xaa->SubsequentColorExpandScanline && s->xaa->NumScanlineColorExpandBuffers > 0 &&
        s->xaa->ScanlineColorExpandBuffers && s->xaa->ScanlineColorExpandBuffers[0])
        return expand_scanlines(p, s, x, y, w, h, bits, stride, fg, bg);
    if (!s->xaa || !s->xaa->SetupForCPUToScreenColorExpandFill || !s->xaa->SubsequentCPUToScreenColorExpandFill) return -EOPNOTSUPP_;
    /* XAAWriteBitmapColorExpand, opaque (the driver sets NO_TRANSPARENCY). */
    s->xaa->SetupForCPUToScreenColorExpandFill(s->scrn, (int)fg, (int)bg, GXcopy, ~0u);
    if (p->fault) return result(p);
    s->xaa->SubsequentCPUToScreenColorExpandFill(s->scrn, x, y, w, h, 0);
    if (p->fault) return result(p);
    transfer(p, s, s->xaa->ColorExpandBase, s->xaa->ColorExpandRange, bits, stride, (unsigned)(w + 7) / 8, h);
    SET_SYNC_FLAG(s->xaa);
    return finish(p, s);
}
/* XAAWritePixmapScanline: packed native pixels, dword-padded staging and
 * rotating buffers. The driver, not the server, owns any FIFO/ILOAD chunks. */
static int image_scanlines(struct xddx *p, struct xddx_screen *s, int x, int y, int w, int h,
                           const uint8_t *rows, unsigned stride, unsigned bytes, int rop)
{
    XAAInfoRecPtr a = s->xaa;
    if (!a->SetupForScanlineImageWrite || !a->SubsequentScanlineImageWriteRect ||
        !a->SubsequentImageWriteScanline || a->NumScanlineImageWriteBuffers <= 0 ||
        !a->ScanlineImageWriteBuffers || !a->ScanlineImageWriteBuffers[0] ||
        ((a->ScanlineImageWriteFlags & NO_GXCOPY) && rop == GXcopy) ||
        ((a->ScanlineImageWriteFlags & GXCOPY_ONLY) && rop != GXcopy)) return -EOPNOTSUPP_;
    unsigned padded = (bytes + 3) & ~3u;
    a->SetupForScanlineImageWrite(s->scrn, rop, ~0u, -1, (int)s->layout.bpp, s->scrn->depth);
    if (p->fault) return result(p);
    a->SubsequentScanlineImageWriteRect(s->scrn, x, y, w, h, 0);
    if (p->fault) return result(p);
    int buffer_no = 0;
    for (int row = 0; row < h; row++) {
        unsigned char *buffer = a->ScanlineImageWriteBuffers[buffer_no];
        if (!buffer) return -EIO_;
        const uint8_t *in = rows + (size_t)row * stride;
        bool device = device_buffer(p, buffer, padded);
        for (unsigned i = 0; i < padded; i += 4) {
            uint32_t word = 0;
            for (unsigned b = 0; b < 4; b++) if (i+b < bytes) word |= (uint32_t)in[i+b] << (8*b);
            if (device) MMIO_OUT32(buffer, i, word);
            else for (unsigned b = 0; b < 4; b++) buffer[i+b] = (uint8_t)(word >> (8*b));
            if (p->fault) return result(p);
        }
        a->SubsequentImageWriteScanline(s->scrn, buffer_no);
        if (p->fault) return result(p);
        if (++buffer_no >= a->NumScanlineImageWriteBuffers) buffer_no = 0;
    }
    SET_SYNC_FLAG(a);
    return finish(p, s);
}
int xddx_image(struct xddx *p, int x, int y, int w, int h, const void *rows, unsigned stride, int rop)
{
    int e = 0;
    struct xddx_screen *s = engine(p, x, y, w, h, &e);
    if (!s) return e;
    unsigned bytes = (unsigned)w * (s->layout.bpp / 8);
    uint64_t span = (uint64_t)(h - 1) * stride + bytes;
    if (!rows || stride < bytes || rop < GXclear || rop > GXset ||
        span > SIZE_MAX || (span && (uintptr_t)rows > UINTPTR_MAX - (size_t)(span - 1))) return -EINVAL_;
    if (s->exa) {
        /* exa_accel.c:exaDoPutImage only accelerates GXcopy with a solid
         * planemask; this native interface always supplies the full mask. */
        if (stride > INT_MAX) return -EINVAL_;
        if (rop != GXcopy || !s->exa->UploadToScreen) return -EOPNOTSUPP_;
        Bool ok = s->exa->UploadToScreen(&s->screen.pixmap, x, y, w, h,
                                       (char *)rows, (int)stride);
        if (p->fault) return result(p);
        if (!ok) return -EOPNOTSUPP_;
        return finish(p, s);
    }
    if (!s->xaa) return -EOPNOTSUPP_;
    if (!s->xaa->SetupForImageWrite || !s->xaa->SubsequentImageWriteRect)
        return image_scanlines(p, s, x, y, w, h, rows, stride, bytes, rop);
    if (((s->xaa->ImageWriteFlags & NO_GXCOPY) && rop == GXcopy) ||
        ((s->xaa->ImageWriteFlags & GXCOPY_ONLY) && rop != GXcopy)) return -EOPNOTSUPP_;
    /* XAAWritePixmap. */
    s->xaa->SetupForImageWrite(s->scrn, rop, ~0u, -1, (int)s->layout.bpp, s->scrn->depth);
    if (p->fault) return result(p);
    s->xaa->SubsequentImageWriteRect(s->scrn, x, y, w, h, 0);
    if (p->fault) return result(p);
    transfer(p, s, s->xaa->ImageWriteBase, s->xaa->ImageWriteRange, rows, stride, bytes, h);
    SET_SYNC_FLAG(s->xaa);
    return finish(p, s);
}

/* ---- hardware cursor (ramdac/xf86HWCurs.c) ---- */
static struct xddx_screen *cursor(struct xddx *p, int *error)
{
    if (p && (p->framebuffer_owner || p->mapping_callbacks)) { *error = -EBUSY_; return NULL; }
    struct xddx_screen *s = p && p == xddx_current ? p->current : NULL;
    if (!s || p->state != XDDX_ACTIVE) { *error = -EINVAL_; return NULL; }
    if (!s->cursor) { *error = -EOPNOTSUPP_; return NULL; }
    /* Some drivers retain an independent cursor after an engine fault.
     * Drivers opting into full hardware exclusion must also block the CPU
     * upload to cursor VRAM, which bypasses the MMIO wrappers. */
    if (p->fault && xddx_driver_halt_on_fault()) { *error = result(p); return NULL; }
    return s;
}
static uint32_t reverse_bits(uint32_t v)
{
    v = ((v & 0x55555555u) << 1) | ((v >> 1) & 0x55555555u);
    v = ((v & 0x33333333u) << 2) | ((v >> 2) & 0x33333333u);
    v = ((v & 0x0f0f0f0fu) << 4) | ((v >> 4) & 0x0f0f0f0fu);
    return v; /* REVERSE_BIT_ORDER: bits within each byte */
}
/* xf86HWCurs.c's RealizeCursor (xorg-server 1.7.7) into s->cursor_bits. */
static int realize_cursor(struct xddx *p, struct xddx_screen *s, const uint8_t *source, const uint8_t *mask)
{
    xf86CursorInfoPtr info = s->cursor;
    if (!source || !mask || (info->MaxWidth != 64 && info->MaxWidth != 32) ||
        info->MaxHeight != info->MaxWidth) return -EINVAL_;
    bool interleave1 = info->Flags & HARDWARE_CURSOR_SOURCE_MASK_INTERLEAVE_1;
    bool interleave32 = info->Flags & HARDWARE_CURSOR_SOURCE_MASK_INTERLEAVE_32;
    bool interleave64 = info->Flags & HARDWARE_CURSOR_SOURCE_MASK_INTERLEAVE_64;
    /* xf86InitHardwareCursor (ramdac/xf86HWCurs.c:90-105, 1.7.7): a cursor
     * without INTERLEAVE_* flags, e.g. HARDWARE_CURSOR_SOURCE_MASK_NOT_INTERLEAVED
     * (xf86-video-vmware vmwarecurs.c, fx-svga round 2), is realized by
     * RealizeCursorInterleave0: the whole first plane, then the second. */
    bool interleave0 = !(info->Flags & (HARDWARE_CURSOR_SOURCE_MASK_INTERLEAVE_1 |
        HARDWARE_CURSOR_SOURCE_MASK_INTERLEAVE_8 | HARDWARE_CURSOR_SOURCE_MASK_INTERLEAVE_16 |
        HARDWARE_CURSOR_SOURCE_MASK_INTERLEAVE_32 | HARDWARE_CURSOR_SOURCE_MASK_INTERLEAVE_64));
    if (!interleave0 && !interleave1 && !interleave32 && !interleave64 &&
        !(info->Flags & HARDWARE_CURSOR_SOURCE_MASK_INTERLEAVE_16)) return -EOPNOTSUPP_;
    /* RealizeCursorInterleave0 for a 64x64 cursor: two 32-bit scanline units
     * per row, source plane then mask plane (swapped on request). */
    enum { WORDS = 128 };
    unsigned words = (unsigned)info->MaxWidth * (unsigned)info->MaxHeight / 32;
    uint32_t *planes = p->planes;
    uint32_t *dst_s = planes, *dst_m = planes + WORDS;
    if (info->Flags & HARDWARE_CURSOR_SWAP_SOURCE_AND_MASK) { uint32_t *t = dst_s; dst_s = dst_m; dst_m = t; }
    for (unsigned i = 0; i < words; i++) {
        unsigned row_words = (unsigned)info->MaxWidth / 32;
        unsigned at = (i / row_words) * 8 + (i % row_words) * 4;
        uint32_t sw = (uint32_t)source[at] | (uint32_t)source[at + 1] << 8 | (uint32_t)source[at + 2] << 16 | (uint32_t)source[at + 3] << 24;
        uint32_t mw = (uint32_t)mask[at] | (uint32_t)mask[at + 1] << 8 | (uint32_t)mask[at + 2] << 16 | (uint32_t)mask[at + 3] << 24;
        dst_s[i] = (info->Flags & HARDWARE_CURSOR_AND_SOURCE_WITH_MASK) ? sw & mw : sw;
        dst_m[i] = mw;
    }
    if (info->Flags & HARDWARE_CURSOR_NIBBLE_SWAPPED) return -EOPNOTSUPP_;
    if (info->Flags & HARDWARE_CURSOR_INVERT_MASK) for (unsigned i = 0; i < words; i++) dst_m[i] = ~dst_m[i];
    if (info->Flags & HARDWARE_CURSOR_BIT_ORDER_MSBFIRST)
        for (unsigned i = 0; i < words; i++) { dst_s[i] = reverse_bits(dst_s[i]); dst_m[i] = reverse_bits(dst_m[i]); }
    if (!s->cursor_bits && !(s->cursor_bits = xcalloc(1, 1024))) return -ENOMEM_;
    unsigned char *out = s->cursor_bits;
    if (interleave0) {
        for (unsigned i = 0; i < words; i++) for (unsigned b = 0; b < 4; b++) {
            out[i * 4 + b] = (unsigned char)(planes[i] >> (8 * b));
            out[(words + i) * 4 + b] = (unsigned char)(planes[WORDS + i] >> (8 * b));
        }
    } else if (interleave1) {
        /* RealizeCursorInterleave1: bit k of the first plane's byte to bit
         * 2k, of the second plane's byte to bit 2k + 1, two output bytes per
         * plane byte (xf86-video-mach64 atimach64cursor.c). */
        for (unsigned i = 0; i < 4 * words; i++) {
            unsigned a = planes[i / 4] >> (8 * (i & 3)) & 0xffu, b = planes[WORDS + i / 4] >> (8 * (i & 3)) & 0xffu;
            unsigned v = 0;
            for (unsigned k = 0; k < 8; k++) v |= (a >> k & 1u) << (2 * k) | (b >> k & 1u) << (2 * k + 1);
            out[i * 2] = (unsigned char)v; out[i * 2 + 1] = (unsigned char)(v >> 8);
        }
    } else if (interleave32) {
        /* RealizeCursorInterleave32: one 32-bit unit of each plane in turn. */
        for (unsigned i = 0; i < words; i++) {
            for (unsigned b = 0; b < 4; b++) {
                out[i * 8 + b] = (unsigned char)(planes[i] >> (8 * b));
                out[i * 8 + 4 + b] = (unsigned char)(planes[WORDS + i] >> (8 * b));
            }
        }
    } else if (interleave64) {
        /* RealizeCursorInterleave64 (ramdac/xf86HWCurs.c, xorg-server 1.7.7):
         * two 32-bit words of the first plane, then two of the second, i.e.
         * one 64-pixel row of each plane in turn (xf86-video-tdfx
         * tdfx_hwcurs.c, HARDWARE_CURSOR_SOURCE_MASK_INTERLEAVE_64). */
        if (info->MaxWidth != 64) return -EOPNOTSUPP_;
        for (unsigned o = 0; o < 2 * words; o++) { /* output word o: group o / 4 */
            unsigned row = o >> 2, k = o & 3;
            uint32_t w = k < 2 ? planes[2 * row + k] : planes[WORDS + 2 * row + (k - 2)];
            for (unsigned b = 0; b < 4; b++) out[o * 4 + b] = (unsigned char)(w >> (8 * b));
        }
    } else
    /* RealizeCursorInterleave16: 16-bit units, first plane then second. */
    for (unsigned i = 0; i < 2 * words; i++) { /* 16-bit unit i of each plane */
        uint32_t a = planes[i / 2], b = planes[WORDS + i / 2];
        unsigned shift = (i & 1) * 16;
        out[i * 4] = (unsigned char)(a >> shift); out[i * 4 + 1] = (unsigned char)(a >> (shift + 8));
        out[i * 4 + 2] = (unsigned char)(b >> shift); out[i * 4 + 3] = (unsigned char)(b >> (shift + 8));
    }
    return 0;
}
int xddx_cursor_image(struct xddx *p, const uint8_t source[64 * 8], const uint8_t mask[64 * 8])
{
    int e = 0;
    struct xddx_screen *s = cursor(p, &e);
    if (!s) return e;
    const char *prior_fault = p->fault;
    xddx_wait_begin();
    xf86CursorInfoPtr info = s->cursor;
    if ((e = realize_cursor(p, s, source, mask))) return e;
    unsigned char *out = s->cursor_bits;
    /* xf86SetCursor: hide (no HARDWARE_CURSOR_UPDATE_UNHIDDEN), load, show. */
    bool shown = p->cursor_shown;
    if (!(info->Flags & HARDWARE_CURSOR_UPDATE_UNHIDDEN)) info->HideCursor(s->scrn);
    info->LoadCursorImage(s->scrn, out);
    /* Some cursor loaders submit through the 2D engine (Laguna). Report
     * a new timeout instead of treating the synthesized status as success.
     * Existing faults still permit independent cursor-register operations. */
    if (p->fault && !prior_fault) return result(p);
    if (shown) info->ShowCursor(s->scrn);
    else if (info->Flags & HARDWARE_CURSOR_UPDATE_UNHIDDEN) info->HideCursor(s->scrn);
    return p->sv->physical_read ? result(p) : 0;
}
int xddx_cursor_use(struct xddx *p, unsigned hot_x, unsigned hot_y)
{
    int e = 0;
    struct xddx_screen *s = cursor(p, &e);
    if (!s) return e;
    if (hot_x >= (unsigned)s->cursor->MaxWidth || hot_y >= (unsigned)s->cursor->MaxHeight) return -EINVAL_;
    /* xf86CursorSetCursor: a declined cursor is drawn in software; a
     * forced hardware cursor (xf86ForceHWCursor) is not offered to the
     * driver (ramdac/xf86Cursor.c:337, xorg-server 1.7.7). */
    if (s->ramdac && s->ramdac->force_count && s->scrn->vtSema) return 0;
    return xddx_cursor_decide(s, hot_x, hot_y) ? -EOPNOTSUPP_ : 0;
}
int xddx_cursor_argb(struct xddx *p, unsigned width, unsigned height, unsigned hot_x, unsigned hot_y,
                     const uint32_t *argb)
{
    int e = 0;
    struct xddx_screen *s = cursor(p, &e);
    if (!s) return e;
    if (!argb || !width || !height || width > 0x7fff || height > 0x7fff || hot_x >= width || hot_y >= height)
        return -EINVAL_;
    const char *prior_fault = p->fault;
    bool shown = p->cursor_shown;
    e = xddx_cursor_load_argb(s, width, height, hot_x, hot_y, argb,
                              s->ramdac && s->ramdac->force_count && s->scrn->vtSema);
    if (e) return -EOPNOTSUPP_; /* declined (software cursor) or no ARGB cursors */
    if (p->fault && !prior_fault) return result(p);
    /* xf86SetCursor then shows it; here visibility stays the caller's. */
    if (shown) s->cursor->ShowCursor(s->scrn);
    else if (s->cursor->Flags & HARDWARE_CURSOR_UPDATE_UNHIDDEN) s->cursor->HideCursor(s->scrn);
    return p->sv->physical_read ? result(p) : 0; /* as the other cursor calls */
}
int xddx_cursor_colors(struct xddx *p, uint32_t bg, uint32_t fg)
{
    int e = 0;
    struct xddx_screen *s = cursor(p, &e);
    if (!s) return e;
    s->cursor->SetCursorColors(s->scrn, (int)bg, (int)fg); /* xf86RecolorCursor */
    return p->sv->physical_read ? result(p) : 0;
}
int xddx_cursor_move(struct xddx *p, int x, int y)
{
    if (p && (p->framebuffer_owner || p->mapping_callbacks)) return -EBUSY_;
    if (p) { p->cursor_x = x; p->cursor_y = y; }
    int e = 0;
    struct xddx_screen *s = cursor(p, &e);
    if (!s) return e;
    /* xf86CursorMoveCursor (ramdac/xf86Cursor.c:378-397, 1.7.7): with a
     * current platform cursor the record follows; the platform's sprite
     * moves a software cursor, the hardware only one that is up. */
    struct xddx_ramdac *r = s->ramdac;
    if (r && r->current) {
        r->x = x; r->y = y;
        if (r->sw_cursor || !r->is_up) return 0;
    }
    /* xf86MoveCursor: relative to the viewport. */
    s->cursor->SetCursorPosition(s->scrn, x - s->scrn->frameX0, y - s->scrn->frameY0);
    return p->sv->physical_read ? result(p) : 0;
}
int xddx_cursor_show(struct xddx *p, bool show)
{
    int e = 0;
    struct xddx_screen *s = cursor(p, &e);
    if (!s) return e;
    if (show) s->cursor->ShowCursor(s->scrn); else s->cursor->HideCursor(s->scrn);
    if (!p->sv->physical_read || !p->fault) p->cursor_shown = show;
    return p->sv->physical_read ? result(p) : 0;
}

/* ---- xf86Cursor.c's screen record for the platform sprite (ramdac,
 * xorg-server 1.7.7; f7-family-radeon-r300 21.22) ---- */
static struct xddx_ramdac *ramdac(struct xddx_screen *s)
{
    if (!s->ramdac && (s->ramdac = xcalloc(1, sizeof(*s->ramdac))))
        s->ramdac->sw_cursor = true; /* xf86InitCursor: SWCursor = TRUE */
    return s->ramdac;
}
void xddx_ramdac_free(struct xddx_screen *s)
{
    if (!s->ramdac) return;
    xfree(s->ramdac->argb);
    xfree(s->ramdac);
    s->ramdac = NULL;
}
/* misprite's SetCursor: the platform draws CurrentCursor while it is a
 * software cursor (and removes it for NullCursor or the hardware). */
static void sprite(struct xddx *p, struct xddx_ramdac *r, bool software)
{
    r->sw_cursor = software;
    bool shown = r->current && software;
    if (shown == r->sprite_shown) return;
    r->sprite_shown = shown;
    if (p->sv->sprite) p->sv->sprite(p->sv->ctx, shown);
}
/* xf86SetCursor (ramdac/xf86HWCurs.c:113-155): realize, hide unless
 * UPDATE_UNHIDDEN, load, recolour (not an ARGB image), position, show.
 * transparent: xf86SetTransparentCursor (:157-176), the NullCursor
 * realization. Nonzero: the image could not be realized; nothing shown. */
static int ramdac_show(struct xddx *p, struct xddx_screen *s, struct xddx_ramdac *r, bool transparent)
{
    xf86CursorInfoPtr info = s->cursor;
    bool argb = !transparent && r->has_argb && xddx_ramdac_argb(s, r, false) == 1;
    if (!argb) {
        static const uint8_t none[64 * 8];
        int e = transparent ? realize_cursor(p, s, none, none) :
            r->has_mono ? realize_cursor(p, s, r->source, r->mask) : -EOPNOTSUPP_;
        if (e) return e;
        if (!(info->Flags & HARDWARE_CURSOR_UPDATE_UNHIDDEN)) info->HideCursor(s->scrn);
        info->LoadCursorImage(s->scrn, s->cursor_bits);
    } else (void)xddx_ramdac_argb(s, r, true);
    if (transparent) { info->ShowCursor(s->scrn); return 0; }
    if (!r->has_argb) info->SetCursorColors(s->scrn, (int)r->bg, (int)r->fg);
    info->SetCursorPosition(s->scrn, r->x - s->scrn->frameX0, r->y - s->scrn->frameY0);
    info->ShowCursor(s->scrn);
    return 0;
}
/* xf86CursorSetCursor (ramdac/xf86Cursor.c:296-374) with CurrentCursor. */
static int ramdac_set(struct xddx *p, struct xddx_screen *s, struct xddx_ramdac *r)
{
    xf86CursorInfoPtr info = s->cursor;
    if (r->current && xddx_ramdac_decide(s, r) == 1 && !ramdac_show(p, s, r, false)) {
        sprite(p, r, false); /* the software sprite is removed */
        r->is_up = true;
        p->cursor_shown = true;
        return result(p);
    }
    if (r->is_up) {
        /* Remove the hardware cursor, or make it transparent. */
        if (info->Flags & HARDWARE_CURSOR_SHOW_TRANSPARENT) (void)ramdac_show(p, s, r, true);
        else { info->HideCursor(s->scrn); r->is_up = false; p->cursor_shown = false; }
    }
    sprite(p, r, true);
    return p->fault ? result(p) : -EOPNOTSUPP_;
}
int xddx_cursor_set(struct xddx *p, const struct xddx_cursor_def *d, int x, int y)
{
    int e = 0;
    struct xddx_screen *s = cursor(p, &e);
    if (!s) return e;
    struct xddx_ramdac *r = ramdac(s);
    if (!r) return -ENOMEM_;
    xddx_wait_begin();
    if (!d) { /* NullCursor: the sprite removes a software cursor itself */
        if (!r->sw_cursor && r->is_up) { s->cursor->HideCursor(s->scrn); r->is_up = false; p->cursor_shown = false; }
        r->current = false;
        sprite(p, r, r->sw_cursor);
        return result(p);
    }
    bool mono = d->source && d->mask, argb = d->argb != NULL;
    if ((!mono && !argb) || !d->width || !d->height || d->hot_x >= d->width || d->hot_y >= d->height ||
        (mono && (d->width > 64 || d->height > 64)) ||
        (argb && (d->width > XDDX_RAMDAC_ARGB_MAX || d->height > XDDX_RAMDAC_ARGB_MAX))) return -EINVAL_;
    uint32_t *copy = NULL;
    if (argb) {
        if (!(copy = xalloc(d->width * d->height * sizeof(*copy)))) return -ENOMEM_;
        memcpy(copy, d->argb, d->width * d->height * sizeof(*copy));
    }
    /* pCurs->refcnt++, FreeCursor(CurrentCursor): the new copy replaces it. */
    xfree(r->argb);
    r->argb = copy; r->has_argb = argb; r->has_mono = mono;
    if (mono) { memcpy(r->source, d->source, sizeof(r->source)); memcpy(r->mask, d->mask, sizeof(r->mask)); }
    r->width = d->width; r->height = d->height; r->hot_x = d->hot_x; r->hot_y = d->hot_y;
    r->bg = d->bg; r->fg = d->fg; r->x = x; r->y = y;
    r->current = true;
    return ramdac_set(p, s, r);
}
bool xddx_cursor_software(const struct xddx *p)
{
    const struct xddx_screen *s = p && p == xddx_current ? p->current : NULL;
    return s && s->ramdac && s->ramdac->current && s->ramdac->sw_cursor;
}
/* ramdac/xf86Cursor.c:405-435 (xorg-server 1.7.7), for the screen's
 * platform sprite. ATI 6.14.6 calls it from its DRI1 TransitionTo3d/To2d
 * callbacks (radeon_dri.c:2218-2219, 2259-2260). A screen without
 * xf86InitCursor has no record upstream; ATI checks info->cursor first. */
void xf86ForceHWCursor(ScreenPtr screen, Bool on)
{
    struct xddx *p = xddx_current;
    if (!p || !screen || screen->myNum < 0 || screen->myNum >= (int)XDDX_MAX_SCREENS) return;
    struct xddx_screen *s = &p->screens[screen->myNum];
    if (&s->screen != screen || !s->scrn || !s->cursor) return;
    struct xddx_ramdac *r = ramdac(s);
    if (!r) { if (!p->fault) p->fault = "cursor_force_record"; return; }
    if (on) {
        if (r->force_count++ == 0) {
            if (r->sw_cursor && r->current) { r->hw_forced = true; (void)ramdac_set(p, s, r); }
            else r->hw_forced = false;
        }
    } else if (--r->force_count == 0) {
        if (r->hw_forced && r->current) (void)ramdac_set(p, s, r);
    }
}

/* ---- damage (shadowfb/shadow.c) ---- */
static int damage(struct xddx *p, int x, int y, int w, int h, bool after)
{
    if (p && (p->framebuffer_owner || p->mapping_callbacks)) return -EBUSY_;
    struct xddx_screen *s = p && p == xddx_current ? p->current : NULL;
    if (!s || p->state != XDDX_ACTIVE) return -EINVAL_;
    if (!s->shadow_pre && !s->shadow_post) return -EOPNOTSUPP_;
    if (p->fault) return result(p);
    /* ShadowFB hands a driver boxes already clipped to the screen (TRIM_BOX). */
    if (w <= 0 || h <= 0 || x < 0 || y < 0 || x > s->screen.width - w || y > s->screen.height - h) return -EINVAL_;
    xddx_wait_begin();
    BoxRec box = {(short)x, (short)y, (short)(x + w), (short)(y + h)};
    RefreshAreaFuncPtr call = after ? s->shadow_post : s->shadow_pre;
    if (call) call(s->scrn, 1, &box);
    return result(p);
}
int xddx_damage_begin(struct xddx *p, int x, int y, int w, int h) { return damage(p, x, y, w, h, false); }
int xddx_damage_end(struct xddx *p, int x, int y, int w, int h) { return damage(p, x, y, w, h, true); }

/* ---- DPMS, blanking, palette ---- */
int xddx_dpms(struct xddx *p, int mode)
{
    if (p && (p->framebuffer_owner || p->mapping_callbacks)) return -EBUSY_;
    struct xddx_screen *s = p && p == xddx_current ? p->current : NULL;
    if (!s || p->state != XDDX_ACTIVE || mode < DPMSModeOn || mode > DPMSModeOff) return -EINVAL_;
    if (!s->dpms) return -EOPNOTSUPP_;
    s->dpms(s->scrn, mode, 0); /* DPMSSet */
    return result(p);
}
int xddx_blank(struct xddx *p, bool blank)
{
    if (p && (p->framebuffer_owner || p->mapping_callbacks)) return -EBUSY_;
    struct xddx_screen *s = p && p == xddx_current ? p->current : NULL;
    if (!s || p->state != XDDX_ACTIVE || !s->screen.SaveScreen) return -EINVAL_;
    return s->screen.SaveScreen(&s->screen, blank ? SCREEN_SAVER_ON : SCREEN_SAVER_OFF) ? result(p) : -EIO_;
}
int xddx_palette(struct xddx *p, unsigned first, unsigned count, const uint8_t *rgb)
{
    if (p && (p->framebuffer_owner || p->mapping_callbacks)) return -EBUSY_;
    struct xddx_screen *s = p && p == xddx_current ? p->current : NULL;
    if (!s || !rgb || first > 255 || count > 256 - first) return -EINVAL_;
    if (!s->open || s->scrn->depth > 8) return -EOPNOTSUPP_;
    int shift = 8 - (s->palette_bits ? s->palette_bits : 6);
    for (unsigned i = 0; i < count; i++) {
        p->palette[first + i].red = (unsigned short)(rgb[i * 3] >> shift);
        p->palette[first + i].green = (unsigned short)(rgb[i * 3 + 1] >> shift);
        p->palette[first + i].blue = (unsigned short)(rgb[i * 3 + 2] >> shift);
        p->indices[i] = (int)(first + i);
    }
    p->palette_valid = true;
    if (p->state == XDDX_ACTIVE && s->load_palette && count)
        s->load_palette(s->scrn, (int)count, p->indices, p->palette, &s->visual); /* CMapStoreColors */
    return result(p);
}
