/* CiukiOS display events on the X.Org VMware DDX port (fx-svga round 3):
 * which upstream entry point each event runs, the FIFO's lending between
 * the DDX, the presenter's traced CPU writes and the 3D owner, and the
 * conversion of CiukiOS cursors to the X conventions. ddx.h has the map.
 * SPDX-License-Identifier: GPL-2.0-only
 * The arena follows drivers/video/mach64/ddx.c (same author, same terms). */
#include "ddx.h"
#include <ciuki/kpages.h>
#if __STDC_HOSTED__
#include <errno.h>
#include <string.h>
#else
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#endif

/* ---- arena ---- */
struct chunk { uint32_t bytes; uint32_t used; }; /* payload follows; 8-byte header, 16-byte grain */
static struct chunk *next_chunk(struct vmsvga_ddx_arena *a, struct chunk *c)
{
    uint8_t *n = (uint8_t *)c + sizeof(*c) + c->bytes;
    return n < a->bytes + VMSVGA_DDX_ARENA_BYTES ? (struct chunk *)(void *)n : 0;
}
int vmsvga_ddx_arena_reserve(struct vmsvga_ddx_arena *a)
{
    if (a->bytes) return 0;
    a->bytes = kpages_alloc(VMSVGA_DDX_ARENA_BYTES);
    if (!a->bytes) { a->refused++; return -ENOMEM; }
    a->ready = false; a->backings++;
    return 0;
}
void vmsvga_ddx_arena_trim(struct vmsvga_ddx_arena *a)
{
    if (!a->bytes || a->in_use) return;
    kpages_free(a->bytes, VMSVGA_DDX_ARENA_BYTES);
    a->bytes = 0; a->ready = false; a->releases++;
}
void *vmsvga_ddx_arena_alloc(struct vmsvga_ddx_arena *a, size_t bytes)
{
    if (!bytes || bytes > VMSVGA_DDX_ARENA_BYTES) { a->refused++; return 0; }
    if (vmsvga_ddx_arena_reserve(a)) return 0;
    if (!a->ready) {
        struct chunk *first = (struct chunk *)(void *)a->bytes;
        first->bytes = VMSVGA_DDX_ARENA_BYTES - sizeof(*first); first->used = 0;
        a->ready = true; a->in_use = 0;
    }
    uint32_t need = (uint32_t)((bytes + 15) & ~(size_t)15) + 8;
    for (struct chunk *c = (struct chunk *)(void *)a->bytes; c; c = next_chunk(a, c)) {
        if (c->used) continue;
        for (struct chunk *n = next_chunk(a, c); n && !n->used; n = next_chunk(a, c)) c->bytes += sizeof(*n) + n->bytes;
        if (c->bytes < need) continue;
        if (c->bytes >= need + sizeof(*c) + 24) {
            struct chunk *rest = (struct chunk *)(void *)((uint8_t *)c + sizeof(*c) + need);
            rest->bytes = c->bytes - need - sizeof(*rest); rest->used = 0;
            c->bytes = need;
        }
        c->used = 1;
        a->in_use += c->bytes;
        if (a->in_use > a->peak) a->peak = a->in_use;
        return c + 1;
    }
    a->refused++;
    vmsvga_ddx_arena_trim(a);
    return 0;
}
void vmsvga_ddx_arena_free(struct vmsvga_ddx_arena *a, void *p)
{
    if (!p || !a->bytes) return;
    struct chunk *c = (struct chunk *)p - 1;
    if ((uint8_t *)c < a->bytes || (uint8_t *)c >= a->bytes + VMSVGA_DDX_ARENA_BYTES || !c->used) return;
    c->used = 0;
    a->in_use -= c->bytes;
    vmsvga_ddx_arena_trim(a);
}

/* ---- identity and layout ---- */
bool vmsvga_ddx_device(uint16_t vendor, uint16_t device) { return vendor == 0x15ad && device == 0x0405; }
bool vmsvga_ddx_describe(const struct fb_device *f, uint32_t vram_bytes, struct xddx_layout *l, struct xddx_mode *m)
{
    if (!f || !f->present || !f->width || !f->height || !f->pitch || f->windowed) return false;
    /* VMWAREPreInit's depths ("case 8: case 15: case 16: case 24") in the
     * PC channel order the presenter draws: 5-6-5, 5-5-5, x8-8-8-8 and
     * packed 8-8-8 (the host's bits per pixel decides which PreInit keeps). */
    if (f->bpp == 16 && f->blue_size == 5 && !f->blue_pos && f->green_pos == 5 && f->red_size == 5 &&
        ((f->green_size == 6 && f->red_pos == 11) || (f->green_size == 5 && f->red_pos == 10)))
        *l = (struct xddx_layout){16, f->green_size == 6 ? 16u : 15u, f->pitch / 2};
    else if ((f->bpp == 32 || f->bpp == 24) && f->blue_size == 8 && !f->blue_pos && f->green_size == 8 &&
             f->green_pos == 8 && f->red_size == 8 && f->red_pos == 16)
        *l = (struct xddx_layout){f->bpp, 24, f->pitch / (f->bpp / 8u)};
    else return false;
    if (f->pitch % (f->bpp / 8u) || (uint64_t)f->pitch * f->height > f->size || (vram_bytes && f->size > vram_bytes))
        return false;
    /* An attached screen is the driver's default mode, the device's size
     * when it is 800x600 or more (vmware.c:630-643, VMW_MIN_INITIAL_*). */
    if (f->width < VMWARE_PORT_MIN_ATTACH_WIDTH || f->height < VMWARE_PORT_MIN_ATTACH_HEIGHT) return false;
    if (l->pitch_pixels < 256 || f->width > l->pitch_pixels || f->width > 32767 || f->height > 32767) return false;
    *m = (struct xddx_mode){f->width, f->height, 0};
    return true;
}

/* ---- failure record (fx-vmsvga) ---- */
/* Keeps the first port failure that reached the device; e passes through. */
static int failed(struct vmsvga_ddx *d, const char *op, int e)
{
    if (!e || e == -EOPNOTSUPP || e == -EINVAL || e == -EBUSY || !d->port) return e;
    if (!d->failure.count++) {
        struct vmware_info info;
        vmware_port_info(d->port, &info);
        d->failure.op = op;
        d->failure.error = e;
        d->failure.fault = vmware_port_fault(d->port);
        d->failure.drain = info.drain;
    }
    return e;
}

/* ---- FIFO windows ---- */
static int returned(struct vmsvga_ddx *d)
{
    return d->fifo_returned ? d->fifo_returned(d->fifo_ctx) : 0;
}
/* The DDX takes the FIFO back from the presenter (VMWAREEnterVT's FIFO step,
 * VMWAREInitFIFO); no-op inside a window. */
static int window_open(struct vmsvga_ddx *d)
{
    if (d->fifo == VMSVGA_DDX_FIFO_3D) return -EBUSY;
    if (d->fifo == VMSVGA_DDX_FIFO_DRIVER) return 0;
    int e = vmware_port_fifo_reclaim(d->port);
    if (e) {
        /* VMWAREInitFIFO may have enabled the FIFO after a wait that timed
         * out: the device may be running it, so the presenter loses its
         * CPU safety until a stop proves the device idle. */
        d->fifo = VMSVGA_DDX_FIFO_DRIVER;
        d->cost.window_failures++;
        return failed(d, "fifo_reclaim", e);
    }
    d->fifo = VMSVGA_DDX_FIFO_DRIVER;
    d->cost.windows++;
    return 0;
}
/* Back to the presenter: vmwareWaitForFB until NEXT_CMD == STOP (PATCHES.md
 * item 12), VMWAREStopFIFO. A failed drain keeps the FIFO the driver's (no
 * CPU safety). */
static int window_close(struct vmsvga_ddx *d, int e)
{
    if (d->fifo != VMSVGA_DDX_FIFO_DRIVER) return e;
    int r = vmware_port_fifo_release(d->port);
    struct vmware_info info;
    vmware_port_info(d->port, &info);
    if (info.drain.syncs > 1) { d->cost.resynced++; d->resync = info.drain; }
    if (r) { d->cost.window_failures++; (void)failed(d, "fifo_release", r); return e ? e : r; }
    d->fifo = VMSVGA_DDX_FIFO_PRESENTER;
    r = returned(d);
    return e ? e : r;
}

/* ---- screen ---- */
static int opened(struct vmsvga_ddx *d, const struct xddx_pci *pci)
{
    if (d->port && (d->pci.device != pci->device || d->pci.bar0 != pci->bar0 || d->pci.bar[1] != pci->bar[1] ||
                    d->pci.bar[2] != pci->bar[2] || d->pci.primary != pci->primary))
        vmsvga_ddx_close(d); /* another X configuration: a new server */
    if (d->port) return 0;
    d->pci = *pci;
    d->fifo = VMSVGA_DDX_FIFO_DRIVER;
    return vmware_port_open(pci, d->services, 0, 0, &d->port);
}
int vmsvga_ddx_start(struct vmsvga_ddx *d, const struct xddx_pci *pci, const struct fb_device *f, uint32_t vram_bytes)
{
    struct xddx_layout l;
    struct xddx_mode m;
    if (!d || !pci || !d->services || !vmsvga_ddx_device(pci->vendor, pci->device)) return -ENODEV;
    if (d->fifo == VMSVGA_DDX_FIFO_3D) { d->reason = "fifo_lent_3d"; return -EBUSY; }
    if (!vmsvga_ddx_describe(f, vram_bytes, &l, &m)) { d->reason = "mode_unsupported"; return -EOPNOTSUPP; }
    d->failure = (struct vmsvga_ddx_failure){0};
    int e = opened(d, pci);
    if (e) { d->reason = "probe_refused"; return e; }
    /* PreInit + ScreenInit at the firmware's size with its frame kept, or
     * EnterVT of the screen the last stop left (VMWAREInitFIFO, ModeInit). */
    e = failed(d, "attach", vmware_port_attach(d->port, &l, &m));
    d->fifo = VMSVGA_DDX_FIFO_DRIVER;
    if (e) { d->reason = e == -ETIMEDOUT ? "engine_timeout" : "mode_refused"; return e; }
    struct vmware_info info;
    vmware_port_info(d->port, &info);
    /* The screen the driver set up must be the frame the presenter owns. */
    if (info.state != XDDX_ACTIVE || info.width != f->width || info.height != f->height || info.bpp != f->bpp ||
        info.pitch_bytes != f->pitch || info.fb_offset || info.fb_phys != f->phys || !info.scanout_kept) {
        (void)vmware_port_leave(d->port);
        d->reason = "geometry_mismatch";
        return -EIO;
    }
    d->layout = l; d->mode = m; d->fb = *f;
    d->screen = true; d->shape = d->visible = false;
    /* The presenter draws by CPU from now on: lend it the FIFO (drained). */
    e = window_close(d, 0);
    if (e || d->fifo != VMSVGA_DDX_FIFO_PRESENTER) {
        if (d->fifo == VMSVGA_DDX_FIFO_DRIVER) (void)vmware_port_leave(d->port);
        d->screen = false;
        d->reason = e == -ETIMEDOUT ? "engine_timeout" : "fifo_release_failed";
        return e ? e : -EIO;
    }
    d->reason = "active";
    return 0;
}
int vmsvga_ddx_stop(struct vmsvga_ddx *d)
{
    if (!d || !d->port || !d->screen) return 0;
    if (d->fifo == VMSVGA_DDX_FIFO_3D) { d->reason = "fifo_lent_3d"; return -EBUSY; }
    if (d->visible && !vmware_port_cursor_show(d->port, false)) d->visible = false;
    /* LeaveVT needs the driver's FIFO: VMWARERestore waits for it and stops
     * it again because the firmware had it disabled. */
    int e = window_open(d);
    if (!e) e = failed(d, "leave", vmware_port_leave(d->port));
    d->screen = d->shape = d->visible = false;
    if (e) { d->reason = e == -ETIMEDOUT ? "engine_timeout" : "leave_failed"; return e; }
    d->fifo = VMSVGA_DDX_FIFO_DRIVER; /* AWAY: SavedReg's FIFO state (disabled) is on the device */
    d->reason = "stopped";
    return 0;
}
void vmsvga_ddx_close(struct vmsvga_ddx *d)
{
    if (!d || !d->port) return;
    vmware_port_destroy(d->port);
    d->port = 0;
    d->screen = d->shape = d->visible = false;
    d->fifo = VMSVGA_DDX_FIFO_DRIVER;
}
bool vmsvga_ddx_cpu_ready(const struct vmsvga_ddx *d)
{
    /* Not started, stopped (AWAY: the firmware's disabled FIFO) or lent. */
    return !d || !d->screen || d->fifo != VMSVGA_DDX_FIFO_DRIVER;
}
unsigned vmsvga_ddx_capabilities(const struct vmsvga_ddx *d)
{
    struct vmware_info info;
    if (!d || !d->port || !d->screen || d->fifo == VMSVGA_DDX_FIFO_3D) return 0;
    vmware_port_info(d->port, &info);
    return info.state == XDDX_ACTIVE && info.hw_cursor && !vmware_port_fault(d->port) ? 2u : 0;
}

/* ---- cursor ---- */
static uint8_t reverse(uint8_t v)
{
    v = (uint8_t)((v & 0x55) << 1 | (v >> 1 & 0x55));
    v = (uint8_t)((v & 0x33) << 2 | (v >> 2 & 0x33));
    return (uint8_t)(v << 4 | v >> 4);
}
static bool cursor_ready(const struct vmsvga_ddx *d) { return vmsvga_ddx_capabilities(d) & 2u; }
/* The defined image and colours, in one FIFO window. RedefineCursor sends
 * SVGA_CMD_DEFINE_CURSOR with AND/XOR scanlines at the screen's bpp and
 * waits for the FIFO (vmwarecurs.c:31-95); vmwareSetCursorColors redefines
 * only when a colour changed (:97-109). */
static int define(struct vmsvga_ddx *d)
{
    int e = window_open(d);
    if (e) return e; /* a failed reclaim leaves the FIFO the driver's (no CPU safety) */
    e = failed(d, "cursor_colors", vmware_port_cursor_colors(d->port, d->bg, d->fg));
    if (!e) e = failed(d, "cursor_image", vmware_port_cursor_image(d->port, d->source, d->mask, 0, 0));
    if (!e) d->cost.cursor_images++;
    return window_close(d, e);
}
int vmsvga_ddx_cursor_set(struct vmsvga_ddx *d, const struct accel_cursor *c)
{
    if (!d || !d->port || !d->screen) return -EIO;
    if (!c) return -EINVAL;
    if (d->fifo == VMSVGA_DDX_FIFO_3D) return -EBUSY;
    if (!cursor_ready(d)) return -EOPNOTSUPP;
    /* 32x32, leftmost pixel in bit 31 -> the X cursor bitmaps (64x64):
     * source and mask, leftmost pixel in each byte's least significant bit;
     * mask 1 is opaque, source 1 selects the foreground (xf86 cursor
     * HARDWARE_CURSOR_SOURCE_MASK_NOT_INTERLEAVED, vmwarecurs.c:350-358). */
    memset(d->source, 0, sizeof(d->source));
    memset(d->mask, 0, sizeof(d->mask));
    for (unsigned y = 0; y < 32; y++) for (unsigned b = 0; b < 4; b++) {
        d->source[y * 8 + b] = reverse((uint8_t)(c->image[y] >> (24 - 8 * b)));
        d->mask[y * 8 + b] = reverse((uint8_t)(c->mask[y] >> (24 - 8 * b)));
    }
    /* The XOR scanlines carry pixels of the screen's depth: the native
     * pixel values (RedefineCursor expands with hwcur.fg/bg as given). */
    uint32_t keep = d->layout.bpp >= 24 ? 0xffffffu : 0xffffu;
    d->fg = c->foreground & keep; d->bg = c->background & keep;
    d->shape = false;
    int e = define(d);
    d->shape = !e;
    return e;
}
int vmsvga_ddx_cursor_move(struct vmsvga_ddx *d, int32_t x, int32_t y)
{
    if (!d || !d->port || !d->screen) return -EIO;
    if (d->fifo == VMSVGA_DDX_FIFO_3D) return -EBUSY;
    if (!cursor_ready(d)) return -EOPNOTSUPP;
    if (!d->shape) return -EINVAL;
    if (x < -63 || y < -63 || x > 32767 || y > 32767) return -EOPNOTSUPP;
    d->x = x; d->y = y;
    /* vmwareSetCursorPosition also shows the cursor (it ends in
     * vmwareShowCursor, vmwarecurs.c:249-271): a hidden cursor only
     * remembers its position until it is shown. */
    if (!d->visible) return 0;
    d->cost.moves++;
    return failed(d, "cursor_move", vmware_port_cursor_move(d->port, x, y));
}
int vmsvga_ddx_cursor_show(struct vmsvga_ddx *d, bool show)
{
    if (!d || !d->port || !d->screen) return show ? -EIO : 0;
    if (d->fifo == VMSVGA_DDX_FIFO_3D) return show ? -EBUSY : 0;
    if (!cursor_ready(d)) return show ? -EOPNOTSUPP : 0;
    if (show && !d->shape) return -EOPNOTSUPP;
    d->cost.shows++;
    int e = show ? failed(d, "cursor_move", vmware_port_cursor_move(d->port, d->x, d->y))
                 : failed(d, "cursor_show", vmware_port_cursor_show(d->port, false));
    if (!e) d->visible = show;
    return e;
}
int vmsvga_ddx_dpms(struct vmsvga_ddx *d, int mode)
{
    (void)mode;
    if (!d || !d->port || !d->screen) return -EIO;
    /* The legacy path registers no DPMS function (no xf86DPMSInit in
     * vmware.c; vmware_port.h): the firmware's DPMS serves. */
    return -EOPNOTSUPP;
}
int vmsvga_ddx_update(struct vmsvga_ddx *d, const struct fb_rect *r)
{
    if (!d || !d->port || !d->screen) return -EIO;
    if (r && (r->x < 0 || r->y < 0 || r->width <= 0 || r->height <= 0 ||
              (uint64_t)(uint32_t)r->x + (uint32_t)r->width > d->fb.width ||
              (uint64_t)(uint32_t)r->y + (uint32_t)r->height > d->fb.height)) return -EINVAL;
    int e = window_open(d);
    if (e) return e;
    if (r) e = failed(d, "damage", vmware_port_damage_begin(d->port, r->x, r->y, r->width, r->height));
    if (!e) e = r ? failed(d, "damage", vmware_port_damage_end(d->port, r->x, r->y, r->width, r->height))
                  : failed(d, "update_all", vmware_port_update_all(d->port));
    if (!e) d->cost.updates++;
    return window_close(d, e);
}

/* ---- the 3D owner (design S3) ---- */
int vmsvga_ddx_lend(struct vmsvga_ddx *d)
{
    if (!d || !d->port || !d->screen) return -EIO;
    if (d->fifo == VMSVGA_DDX_FIFO_3D) return 0;
    if (d->fifo != VMSVGA_DDX_FIFO_PRESENTER) return -EBUSY;
    /* The 3D owner saves and restores ENABLE/CONFIG_DONE/TRACES itself
     * (vmw_device_init/fini); the cursor is hidden first, as the hand-over
     * contract asks. */
    if (d->visible) {
        int e = failed(d, "cursor_show", vmware_port_cursor_show(d->port, false));
        if (e) return e;
    }
    d->fifo = VMSVGA_DDX_FIFO_3D;
    d->cost.lends++;
    return 0;
}
int vmsvga_ddx_reclaim(struct vmsvga_ddx *d)
{
    if (!d || !d->port || !d->screen) return -EIO;
    if (d->fifo != VMSVGA_DDX_FIFO_3D) return 0;
    d->fifo = VMSVGA_DDX_FIFO_PRESENTER;
    d->cost.reclaims++;
    /* VMWAREInitFIFO, the cursor defined again, the whole frame shown
     * again (vmware_port.h: "the caller then redefines its cursor and sends
     * a full update"), then lent to the presenter. */
    int e = window_open(d);
    if (e) return e;
    if (d->shape) {
        e = failed(d, "cursor_colors", vmware_port_cursor_colors(d->port, d->bg, d->fg));
        if (!e) e = failed(d, "cursor_image", vmware_port_cursor_image(d->port, d->source, d->mask, 0, 0));
    }
    if (!e) e = failed(d, "update_all", vmware_port_update_all(d->port));
    e = window_close(d, e);
    if (!e && d->visible) e = failed(d, "cursor_move", vmware_port_cursor_move(d->port, d->x, d->y));
    return e;
}
