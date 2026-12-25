/* The VMware DDX (legacy path) as an instance of the shared X server service
 * layer (src/kernel/drivers/video/xddx). SPDX-License-Identifier: MIT
 *
 * Only what is specific to xf86-video-vmware 13.4.0: the driver record, the
 * SVGA_REG_BUSY wait behind its index/value port pair, the limits its
 * PreInit sets, the Display subsection of an explicit mode, the records its
 * ScreenInit leaves in a long-lived server, the attached firmware frame
 * (../PATCHES.md item 6), the mapping checks (item 5), the FIFO hand-over
 * (item 7) and its state report. No register is programmed here: the hooks
 * below only choose which upstream code runs, and the hand-over calls the
 * driver's own vmwareWaitForFB, VMWAREStopFIFO and VMWAREInitFIFO. */
#include "config.h"
#undef malloc
#undef calloc
#undef realloc
#undef free
#include "xddx.h"
#include "vmware.h"
#include "vmware_common.h"
#include "vmware_port.h"

#define EINVAL_ 22
#define EIO_ 5
#define EBUSY_ 16
#define EOPNOTSUPP_ 95
#define ETIMEDOUT_ 110

extern DriverRec vmware;
void ciuki_vmware_stop_fifo(ScrnInfoPtr);
void ciuki_vmware_init_fifo(ScrnInfoPtr);

static bool keep;        /* the next/current screen is attached (item 6) */
static bool fifo_lent;   /* between vmware_port_fifo_release and _reclaim */
static uint64_t releases, reclaims;
static char mode_name[24];
static char *mode_names[2];

int ciuki_vmware_scanout_kept(void) { return keep; }
static bool kept_hook(void) { return keep; }
/* PATCHES.md item 5: VMWAREInitFIFO returns void and keeps a stale pointer
 * when the mapping fails. The FIFO is mapped when the driver's pointer is the
 * server's live register mapping. */
Bool ciuki_vmware_fifo_mapped(ScrnInfoPtr pScrn)
{
    VMWAREPtr v = VMWAREPTR(pScrn);
    return xddx_current && v && xddx_current->reg_map && (unsigned char *)v->vmwareFIFO == xddx_current->reg_map &&
           xddx_current->reg_bytes >= 4 * sizeof(CARD32);
}

int vmware_port_mode_valid(uint16_t device, const struct xddx_layout *l, const struct xddx_mode *m, unsigned vram_kb)
{
    if (!l || !m || (device != 0x0405 && device != 0x0710)) return -EINVAL_;
    /* VMWAREPreInit: "case 8: case 15: case 16: case 24" after
     * xf86SetDepthBpp(Support24bppFb or Support32bppFb by the host bpp). */
    if (!((l->depth == 8 && l->bpp == 8) || ((l->depth == 15 || l->depth == 16) && l->bpp == 16) ||
          (l->depth == 24 && (l->bpp == 24 || l->bpp == 32)))) return -EINVAL_;
    /* xf86ValidateModes(..., minPitch 256, maxPitch maxWidth, pitchInc bpp,
     * minHeight 128, maxHeight maxHeight, ...). */
    if (l->pitch_pixels < 256 || m->width > l->pitch_pixels || m->width < 1 || m->height < 128 ||
        m->width > 32767 || m->height > 32767) return -EINVAL_;
    if (vram_kb && (uint64_t)l->pitch_pixels * (l->bpp / 8) * m->height > (uint64_t)vram_kb * 1024u) return -EINVAL_;
    if (keep) /* the driver's default mode: max(current, 800x600) */
        return m->width >= VMWARE_PORT_MIN_ATTACH_WIDTH && m->height >= VMWARE_PORT_MIN_ATTACH_HEIGHT ? 0 : -EINVAL_;
    /* clockRanges 1 .. 400000000; no interlace, no double scan. */
    return xddx_default_mode(m, 1, 400000000, 0x7fffffff, 0x7fffffff) ? 0 : -EINVAL_;
}

/* xddx.h port hook (display_modes): the Display subsection of an explicit mode names
 * it, so that it heads pScrn->modes and VMWAREPreInit takes its size as the
 * virtual size. An attached screen names nothing: vmwareAddDefaultMode adds
 * the driver's own default mode name. */
static char **display_modes(const struct xddx_layout *l, const struct xddx_mode *m)
{
    if (keep || !m) return NULL;
    snprintf(mode_name, sizeof(mode_name), "%ux%u", m->width, m->height);
    mode_names[0] = mode_name; mode_names[1] = NULL;
    return mode_names;
}

/* SVGA_REG_BUSY through the value port (vmwareWaitForFB: "while
 * (vmwareReadReg(pVMWARE, SVGA_REG_BUSY));", unbounded upstream). */
static const struct xddx_wait busy_wait = {XDDX_WAIT_PORT, 32, true, 0, 0, 0};
static VMWAREPtr device_record(void)
{
    struct xddx *p = xddx_current;
    if (!p) return NULL;
    for (unsigned i = 0; i < XDDX_MAX_SCREENS; i++) {
        struct xddx_screen *s = &p->screens[i];
        /* PreInit polls before the screen is current: the screen being set up. */
        if (s->used && s->scrn && s->scrn->driverPrivate && (s == p->current || !p->current)) return VMWAREPTR(s->scrn);
    }
    return NULL;
}
static uint32_t selected = ~0u; /* the last index the driver wrote */
static bool wait_keep(unsigned long port, unsigned width, uint32_t value)
{
    VMWAREPtr v = device_record();
    if (!v || width != 32 || port != v->indexReg) return false;
    selected = value;
    return value == SVGA_REG_BUSY;
}
static const struct xddx_wait *wait_port(unsigned long port, unsigned width)
{
    VMWAREPtr v = device_record();
    return v && width == 32 && port == v->valueReg && selected == SVGA_REG_BUSY ? &busy_wait : NULL;
}

/* What the server frees at the end of a generation, and the driver's
 * pointers to records the server freed. VMWAREScreenInit appends its default
 * mode list and the hardware maximum to pScrn->modes at every generation
 * (vmware.c:1548-1560; untimed entries from VMWAREAddDisplayMode): in a
 * server that lives as long as the kernel they would accumulate, so the ones
 * of the closed generation are removed here. The cursor record is the
 * server's (xddx generation_end). */
static void generation_end(ScrnInfoPtr scrn, bool failed_start)
{
    VMWAREPtr v = VMWAREPTR(scrn);
    if (!v) return;
    DisplayModePtr head = scrn->modes, m = head ? head->next : NULL;
    while (m && m != head) {
        DisplayModePtr next = m->next;
        if (!m->Clock && !m->HTotal && !m->VTotal && m != scrn->currentMode) { /* VMWAREAddDisplayMode's */
            m->prev->next = m->next;
            m->next->prev = m->prev;
            xddx_free(m->name);
            xddx_free(m);
        }
        m = next;
    }
    for (unsigned i = 0; i < NUM_DYN_MODES; i++) v->dynModes[i] = NULL;
    if (failed_start) {
        xddx_free(v->xineramaState); v->xineramaState = NULL;
        xddx_free(v->xineramaNextState); v->xineramaNextState = NULL;
        v->xinerama = FALSE; v->xineramaNumOutputs = 0;
    }
    v->CursorInfoRec = NULL;
    v->oldCurs = NULL;
    fifo_lent = false;
}
/* The rows the presenter's frame occupies. */
static int last_row(ScrnInfoPtr scrn) { return scrn->virtualY - 1; }
/* The port's server hooks (xddx.h struct xddx_hooks; fx-xddxinteg round 5:
 * one X server for every port, so they are registered, not link-time). */
static const struct xddx_hooks hooks = {.display_modes = display_modes, .wait_keep = wait_keep,
    .wait_port = wait_port};
static const struct xddx_driver driver = {
    &vmware, NULL, 0, vmware_port_mode_valid, generation_end, last_row, kept_hook, &hooks
};

int vmware_port_open(const struct xddx_pci *pci, const struct xddx_services *sv, const struct xddx_option *options,
                     unsigned count, struct xddx **out)
{
    if (!pci || !out) return -EINVAL_;
    return xddx_open(&driver, pci, sv, options, count, out);
}
void vmware_port_destroy(struct xddx *p)
{
    xddx_destroy(p);
    keep = false; fifo_lent = false; selected = ~0u;
}
const char *vmware_port_fault(const struct xddx *p) { return xddx_fault(p); }
void vmware_port_fault_clear(struct xddx *p) { xddx_fault_clear(p); }
static int outcome(const struct xddx *p) { return p->fault ? (p->fault[0] == 'e' ? -ETIMEDOUT_ : -EIO_) : 0; }
static struct xddx_screen *active(struct xddx *p)
{
    struct xddx_screen *s = p && p == xddx_current ? p->current : NULL;
    return s && p->state == XDDX_ACTIVE && s->open && s->scrn && s->scrn->driverPrivate ? s : NULL;
}
int vmware_port_enter(struct xddx *p, const struct xddx_layout *l, const struct xddx_mode *m)
{
    if (!p || p != xddx_current || !l || !m) return -EINVAL_;
    if (fifo_lent) return -EBUSY_;
    if (p->current) {
        /* The legacy driver never programs less than the virtual size its
         * PreInit fixed, and an attached screen's is the firmware's: an
         * explicit mode is a new server generation of its own layout. */
        struct xddx_screen *s = p->current;
        if (keep || s->layout.bpp != l->bpp || s->layout.depth != l->depth || s->layout.pitch_pixels != l->pitch_pixels ||
            (s->scrn && ((int)m->width < s->scrn->virtualX || (int)m->height < s->scrn->virtualY))) {
            int e = xddx_close(p);
            if (e) return e;
        }
    }
    keep = false;
    return xddx_enter(p, l, m);
}
int vmware_port_attach(struct xddx *p, const struct xddx_layout *l, const struct xddx_mode *m)
{
    if (!p || p != xddx_current || !l || !m) return -EINVAL_;
    if (fifo_lent) return -EBUSY_;
    if (p->current && !(keep && p->state == XDDX_AWAY && p->current->layout.bpp == l->bpp &&
                        p->current->layout.depth == l->depth && p->current->layout.pitch_pixels == l->pitch_pixels)) {
        int e = xddx_close(p); /* LeaveVT/CloseScreen as the closing screen was entered */
        if (e) return e;
    }
    keep = true;
    int e = xddx_enter(p, l, m); /* ScreenInit, or EnterVT of the attached screen left before */
    if (e && !(p->current && p->current->open)) keep = false;
    return e;
}
int vmware_port_leave(struct xddx *p)
{
    if (p && p == xddx_current && fifo_lent) return -EBUSY_; /* reclaim first: LeaveVT syncs the FIFO */
    return xddx_leave(p);
}
int vmware_port_close(struct xddx *p)
{
    if (p && p == xddx_current && fifo_lent) return -EBUSY_;
    return xddx_close(p);
}
int vmware_port_sync(struct xddx *p)
{
    struct xddx_screen *s = active(p);
    if (!s) return -EINVAL_;
    if (fifo_lent) return -EBUSY_;
    if (p->fault) return outcome(p);
    xddx_wait_begin();
    vmwareWaitForFB(VMWAREPTR(s->scrn));
    return outcome(p);
}
int vmware_port_damage_begin(struct xddx *p, int x, int y, int w, int h)
{ return fifo_lent ? -EBUSY_ : xddx_damage_begin(p, x, y, w, h); }
int vmware_port_damage_end(struct xddx *p, int x, int y, int w, int h)
{ return fifo_lent ? -EBUSY_ : xddx_damage_end(p, x, y, w, h); }
int vmware_port_update_all(struct xddx *p)
{
    struct xddx_screen *s = active(p);
    if (!s) return -EINVAL_;
    if (fifo_lent) return -EBUSY_;
    if (p->fault) return outcome(p);
    xddx_wait_begin();
    vmwareSendSVGACmdUpdateFullScreen(VMWAREPTR(s->scrn));
    return outcome(p);
}
int vmware_port_cursor_image(struct xddx *p, const uint8_t source[64 * 8], const uint8_t mask[64 * 8],
                             unsigned hot_x, unsigned hot_y)
{
    if (fifo_lent) return -EBUSY_;
    if (p && p == xddx_current && p->fault) return outcome(p); /* the definition goes through the FIFO */
    int e = xddx_cursor_use(p, hot_x, hot_y);
    if (e) return e;
    xddx_wait_begin();
    e = xddx_cursor_image(p, source, mask);
    return e ? e : outcome(p);
}
int vmware_port_cursor_argb(struct xddx *p, unsigned width, unsigned height, unsigned hot_x, unsigned hot_y,
                            const uint32_t *argb)
{
    if (fifo_lent) return -EBUSY_;
    if (p && p == xddx_current && p->fault) return outcome(p); /* SVGA_CMD_DEFINE_ALPHA_CURSOR goes through the FIFO */
    xddx_wait_begin();
    int e = xddx_cursor_argb(p, width, height, hot_x, hot_y, argb);
    return e ? e : outcome(p);
}
int vmware_port_cursor_colors(struct xddx *p, uint32_t bg, uint32_t fg)
{
    if (fifo_lent) return -EBUSY_;
    if (p && p == xddx_current && p->fault) return outcome(p);
    xddx_wait_begin();
    int e = xddx_cursor_colors(p, bg, fg); /* vmwareSetCursorColors redefines the cursor */
    return e ? e : outcome(p);
}
/* PATCHES.md item 11: position and visibility are register writes only
 * (vmwareSetCursorPosition -> vmwareShowCursor/vmwareHideCursor ->
 * vmwareWriteCursorRegs, vmwarecurs.c:194-262: SVGA_REG_CURSOR_ID/X/Y/ON),
 * so they stay available while the FIFO is lent; the caller that lent it
 * decides whether the cursor is still its own. */
int vmware_port_cursor_move(struct xddx *p, int x, int y) { return xddx_cursor_move(p, x, y); }
int vmware_port_cursor_show(struct xddx *p, bool show) { return xddx_cursor_show(p, show); }
int vmware_port_dpms(struct xddx *p, int mode) { return fifo_lent ? -EBUSY_ : xddx_dpms(p, mode); }
int vmware_port_blank(struct xddx *p, bool blank) { return fifo_lent ? -EBUSY_ : xddx_blank(p, blank); }
int vmware_port_palette(struct xddx *p, unsigned first, unsigned count, const uint8_t *rgb)
{ return fifo_lent ? -EBUSY_ : xddx_palette(p, first, count, rgb); }

/* ---- FIFO hand-over ---- */
/* PATCHES.md item 12. Upstream, Linux vmwgfx and the devkit all treat BUSY 0
 * after one sync as drained (svga_reg.h:633-634, :679-681) and never sync
 * again; the devkit's svga_interface.txt defines empty as
 * SVGA_FIFO_NEXT_CMD == SVGA_FIFO_STOP. Neither upstream nor Linux stops the
 * FIFO after each use; the hand-over does (SVGA_REG_CONFIG_DONE 0 ends the
 * device's reads), so as a CiukiOS safeguard, inferred from the VMware
 * counters and not proven on VMware, it runs the driver's own legacy sync
 * again until the FIFO is empty, within the xddx engine budget (checked after
 * each sync: at most about 2x the budget) and at most budget/pause syncs, as
 * poll_supervise also bounds its polls by count. */
#define DRAIN_PAUSE_US 50u
static struct vmware_drain drain;         /* the last release's, kept like releases */
static uint64_t drains_resynced, resyncs;
static void drain_snapshot(const struct xddx *p, volatile CARD32 *fifo)
{
    drain.min = fifo[SVGA_FIFO_MIN]; drain.max = fifo[SVGA_FIFO_MAX];
    drain.next_cmd = fifo[SVGA_FIFO_NEXT_CMD]; drain.stop = fifo[SVGA_FIFO_STOP];
    drain.pending_word = 0;
    if (drain.next_cmd != drain.stop && !(drain.stop & 3u) && drain.stop >= drain.min && drain.stop < drain.max &&
        drain.stop < p->reg_bytes)
        drain.pending_word = fifo[drain.stop / 4];
}
int vmware_port_fifo_release(struct xddx *p)
{
    struct xddx_screen *s = active(p);
    if (!s) return -EINVAL_;
    if (fifo_lent) return 0;
    drain = (struct vmware_drain){0}; /* a latched fault must not leave the previous release's record */
    if (p->fault) return outcome(p);
    VMWAREPtr v = VMWAREPTR(s->scrn);
    if (!ciuki_vmware_fifo_mapped(s->scrn)) return -EIO_;
    volatile CARD32 *fifo = v->vmwareFIFO;
    uint64_t start = p->sv->now_us(p->sv->ctx), elapsed = 0;
    /* VMWARERestore's FIFO steps: drain... */
    for (;;) {
        xddx_wait_begin();
        vmwareWaitForFB(v);
        drain.syncs++;
        elapsed = p->sv->now_us(p->sv->ctx) - start;
        if (p->fault) break; /* BUSY never read 0: engine_timeout */
        if (fifo[SVGA_FIFO_NEXT_CMD] == fifo[SVGA_FIFO_STOP]) break;
        /* the budget, or as many pauses as fit in it should the clock stand still */
        if (elapsed > XDDX_ENGINE_BUDGET_US || drain.syncs > XDDX_ENGINE_BUDGET_US / DRAIN_PAUSE_US) {
            p->fault = "fifo_not_drained";
            break;
        }
        xddx_usleep(DRAIN_PAUSE_US);
    }
    drain.elapsed_us = elapsed > 0xffffffffu ? 0xffffffffu : (uint32_t)elapsed;
    drain_snapshot(p, fifo);
    if (drain.syncs > 1) { drains_resynced++; resyncs += drain.syncs - 1; }
    drain.result = outcome(p);
    if (p->fault) return outcome(p); /* not drained: the FIFO stays the driver's */
    /* ...then VMWAREStopFIFO. */
    ciuki_vmware_stop_fifo(s->scrn);
    fifo_lent = true;
    releases++;
    return 0;
}
int vmware_port_fifo_reclaim(struct xddx *p)
{
    struct xddx_screen *s = active(p);
    if (!s) return -EINVAL_;
    if (!fifo_lent) return 0;
    if (p->fault) return outcome(p);
    xddx_wait_begin();
    /* VMWAREEnterVT's FIFO step. */
    ciuki_vmware_init_fifo(s->scrn);
    if (p->fault) return outcome(p);
    if (!ciuki_vmware_fifo_mapped(s->scrn)) return -EIO_;
    fifo_lent = false;
    reclaims++;
    return 0;
}

void vmware_port_info(const struct xddx *p, struct vmware_info *out)
{
    if (!out) return;
    unsigned char *raw = (unsigned char *)out;
    for (size_t i = 0; i < sizeof(*out); i++) raw[i] = 0;
    out->scanout_kept = keep;
    out->fifo_releases = releases;
    out->fifo_reclaims = reclaims;
    out->drain = drain;
    out->drains_resynced = drains_resynced;
    out->resyncs = resyncs;
    if (!p) return;
    out->state = p->state;
    out->chipset = p->pci.device;
    out->engine_timeouts = p->engine_timeouts;
    out->messages = p->messages;
    out->extensions = p->extension_count;
    const struct xddx_screen *s = p->current;
    if (!s || !s->scrn || !s->scrn->driverPrivate) return;
    VMWAREPtr v = VMWAREPTR(s->scrn);
    out->capabilities = v->vmwareCapability;
    out->vram_bytes = (uint32_t)v->videoRam;
    out->fb_phys = (uint32_t)v->memPhysBase;
    out->fifo_phys = (uint32_t)v->mmioPhysBase;
    out->fifo_bytes = (uint32_t)v->mmioSize;
    out->max_width = (unsigned)v->maxWidth; out->max_height = (unsigned)v->maxHeight;
    out->primary = v->Primary;
    out->bpp = s->layout.bpp; out->depth = s->layout.depth;
    out->saved_enable = v->SavedReg.svga_reg_enable != 0;
    out->saved_fifo = v->SavedReg.svga_fifo_enabled != 0;
    out->red_mask = s->scrn->mask.red; out->green_mask = s->scrn->mask.green; out->blue_mask = s->scrn->mask.blue;
    if (!s->open) return;
    out->width = v->ModeReg.svga_reg_width; out->height = v->ModeReg.svga_reg_height;
    out->pitch_bytes = (unsigned)v->fbPitch;
    out->fb_offset = (uint32_t)v->fbOffset;
    out->fb_size = (uint32_t)v->FbSize;
    out->hw_cursor = s->cursor != NULL;
    out->alpha_cursor = s->cursor && s->cursor->UseHWCursorARGB != NULL;
    out->damage = s->shadow_post != NULL;
    out->xinerama = v->xinerama;
    out->video = v->videoStreams != NULL;
    out->fifo_owned = p->state == XDDX_ACTIVE && !fifo_lent && p->reg_map != NULL;
}
