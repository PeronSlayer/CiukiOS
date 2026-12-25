/* CiukiOS display events on the X.Org 3dfx DDX port: which upstream entry
 * point each event runs, and the conversion of CiukiOS rectangles, cursors
 * and colours to the X conventions those entry points take.
 * SPDX-License-Identifier: GPL-2.0-only */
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
static struct chunk *next_chunk(struct tdfx_arena *a, struct chunk *c)
{
    uint8_t *n = (uint8_t *)c + sizeof(*c) + c->bytes;
    return n < a->bytes + TDFX_ARENA_BYTES ? (struct chunk *)(void *)n : 0;
}
/* lowmem2: the backing is a NORMAL page run held only while the port has
 * live blocks (xddx_open's record lives until xddx_destroy), so only the
 * present card's driver pays, and never inside the 16 MiB boot map. */
int tdfx_arena_reserve(struct tdfx_arena *a)
{
    if (a->bytes) return 0;
    a->bytes = kpages_alloc(TDFX_ARENA_BYTES);
    if (!a->bytes) { a->refused++; return -ENOMEM; }
    a->ready = false; a->backings++;
    return 0;
}
void tdfx_arena_trim(struct tdfx_arena *a)
{
    if (!a->bytes || a->in_use) return;
    kpages_free(a->bytes, TDFX_ARENA_BYTES);
    a->bytes = 0; a->ready = false; a->releases++;
}
void *tdfx_arena_alloc(struct tdfx_arena *a, size_t bytes)
{
    if (!bytes || bytes > TDFX_ARENA_BYTES) { a->refused++; return 0; }
    if (tdfx_arena_reserve(a)) return 0;
    if (!a->ready) {
        struct chunk *first = (struct chunk *)(void *)a->bytes;
        first->bytes = TDFX_ARENA_BYTES - sizeof(*first); first->used = 0;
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
    tdfx_arena_trim(a);
    return 0;
}
void tdfx_arena_free(struct tdfx_arena *a, void *p)
{
    if (!p || !a->bytes) return;
    struct chunk *c = (struct chunk *)p - 1;
    if ((uint8_t *)c < a->bytes || (uint8_t *)c >= a->bytes + TDFX_ARENA_BYTES || !c->used) return;
    c->used = 0;
    a->in_use -= c->bytes;
    tdfx_arena_trim(a);
}

bool tdfx_ddx_device(uint16_t vendor, uint16_t device)
{
    /* xf86-video-tdfx 1.5.0 src/tdfx_driver.c tdfx_device_match. */
    return vendor == 0x121a && (device == 0x0003 || device == 0x0004 || device == 0x0005 || device == 0x0007 ||
                                device == 0x0009);
}
bool tdfx_ddx_describe(uint16_t device, const struct fb_device *f, uint32_t vram_bytes,
                       struct xddx_layout *l, struct xddx_mode *m)
{
    if (!f || !f->present || !f->width || !f->height || !f->pitch) return false;
    unsigned bytes = f->bpp / 8u;
    /* Depths TDFXPreInit accepts (8, 16, 24; 24 as packed or 32 bpp), in the
     * desktop pixel formats of vidProcCfg: CLUT, 5-6-5, 8-8-8, x8-8-8. */
    if (f->bpp == 8) *l = (struct xddx_layout){8, 8, f->pitch};
    else if (f->blue_pos) return false;
    else if (f->bpp == 16 && f->blue_size == 5 && f->green_size == 6 && f->green_pos == 5 && f->red_size == 5 &&
             f->red_pos == 11) *l = (struct xddx_layout){16, 16, f->pitch / 2};
    else if ((f->bpp == 24 || f->bpp == 32) && f->blue_size == 8 && f->green_size == 8 && f->green_pos == 8 &&
             f->red_size == 8 && f->red_pos == 16) *l = (struct xddx_layout){f->bpp, 24, f->pitch / bytes};
    else return false;
    if (f->pitch % bytes || (uint64_t)f->pitch * f->height > f->size || (vram_bytes && f->size > vram_bytes)) return false;
    *m = (struct xddx_mode){f->width, f->height, 0};
    return !tdfx_port_mode_valid(device, l, m, vram_bytes / 1024);
}
bool tdfx_ddx_app_mode(uint16_t device, unsigned width, unsigned height, unsigned bpp, unsigned pitch,
                       uint32_t vram_bytes, struct xddx_layout *l, struct xddx_mode *m)
{
    if ((bpp != 8 && bpp != 16) || !pitch || pitch % (bpp / 8)) return false;
    *l = (struct xddx_layout){bpp, bpp, pitch / (bpp / 8)};
    *m = (struct xddx_mode){width, height, 0};
    return !tdfx_port_mode_valid(device, l, m, vram_bytes / 1024);
}
static int opened(struct tdfx_ddx *d, const struct xddx_pci *pci)
{
    if (d->port && (d->pci.device != pci->device || d->pci.bar0 != pci->bar0 || d->pci.bar[1] != pci->bar[1] ||
                    d->pci.bar[2] != pci->bar[2] || d->pci.primary != pci->primary))
        tdfx_ddx_close(d); /* another X configuration: a new server */
    if (d->port) return 0;
    d->pci = *pci;
    return tdfx_port_open(pci, d->subvendor, d->subdevice, d->services, 0, 0, &d->port);
}
int tdfx_ddx_start(struct tdfx_ddx *d, const struct xddx_pci *pci, const struct fb_device *f, uint32_t vram_bytes)
{
    struct xddx_layout l;
    struct xddx_mode m;
    struct tdfx_info info;
    if (!d || !pci || !d->services || !tdfx_ddx_device(pci->vendor, pci->device)) return -ENODEV;
    if (!tdfx_ddx_describe(pci->device, f, vram_bytes, &l, &m)) return -EOPNOTSUPP;
    if (d->lease) {
        /* A published application mode: the provider programmed it and its
         * X configuration stays; the engine starts on it. */
        if (!d->port) return -EBUSY;
        tdfx_port_info(d->port, &info);
        if (info.state != XDDX_ACTIVE || info.width != f->width || info.height != f->height ||
            info.bpp != f->bpp || info.pitch_bytes != f->pitch || info.fb_offset) {
            d->reason = "lease_mismatch";
            return -EBUSY;
        }
    } else {
        int e = opened(d, pci);
        if (e) { d->reason = "probe_refused"; return e; }
        /* The firmware's mode stays on the screen: only the draw engine, its
         * command FIFO and the cursor are taken over. */
        e = tdfx_port_attach(d->port, &l, &m);
        if (e) {
            tdfx_port_info(d->port, &info);
            d->reason = e == -ETIMEDOUT ? "engine_timeout" : info.keep_refusal ? info.keep_refusal : "mode_refused";
            return e;
        }
        tdfx_port_info(d->port, &info);
        /* The screen the driver set up must be the frame the presenter owns. */
        if (info.width != f->width || info.height != f->height || info.bpp != f->bpp || info.pitch_bytes != f->pitch ||
            info.fb_offset) {
            (void)tdfx_port_leave(d->port);
            d->reason = "geometry_mismatch";
            return -EIO;
        }
    }
    d->layout = l; d->mode = m; d->fb = *f;
    d->screen = true; d->shape = false; d->released = false; d->desktop_saved = false;
    d->reason = "active";
    return 0;
}
bool tdfx_ddx_quiet(const struct tdfx_ddx *d)
{
    struct tdfx_info info;
    if (!d || !d->port) return true;
    tdfx_port_info(d->port, &info);
    return info.state != XDDX_ACTIVE && !tdfx_port_fault(d->port);
}
int tdfx_ddx_stop(struct tdfx_ddx *d)
{
    if (!d || !d->port || !d->screen) return 0;
    /* A FIFO lent to the 3D owner comes back before LeaveVT shuts it down. */
    int e = d->released ? tdfx_ddx_fifo_reclaim(d) : 0;
    d->screen = false; d->shape = false;
    if (d->lease) { /* the provider's mode stays: only the engine and cursor stop */
        (void)tdfx_port_cursor_show(d->port, false);
        int s = tdfx_port_sync(d->port);
        return e ? e : s == -ETIMEDOUT ? -ETIMEDOUT : 0;
    }
    int l = tdfx_port_leave(d->port);
    return e ? e : l;
}
void tdfx_ddx_close(struct tdfx_ddx *d)
{
    if (!d || !d->port) return;
    tdfx_port_destroy(d->port);
    d->port = 0; d->screen = d->lease = d->shape = d->released = false;
}
unsigned tdfx_ddx_capabilities(const struct tdfx_ddx *d)
{
    struct tdfx_info info;
    if (!d || !d->port || !d->screen) return 0;
    tdfx_port_info(d->port, &info);
    if (info.state != XDDX_ACTIVE) return 0;
    /* The colour cursor takes 8-8-8 colours (HARDWARE_CURSOR_TRUECOLOR_AT_8BPP):
     * a CLUT frame's pixel values are not colours, so 8 bpp keeps the
     * software cursor. */
    return (info.accel && !tdfx_port_fault(d->port) ? 1u : 0) | (info.hw_cursor && d->layout.depth > 8 ? 2u : 0);
}
static bool inside(const struct tdfx_ddx *d, const struct fb_rect *r)
{
    return r && r->x >= 0 && r->y >= 0 && r->width > 0 && r->height > 0 &&
        (uint64_t)(uint32_t)r->x + (uint32_t)r->width <= d->fb.width &&
        ((uint64_t)(uint32_t)r->y + (uint32_t)r->height <= d->fb.height ||
         (d->resident_end && (uint32_t)r->y>=d->resident_first &&
          (uint64_t)(uint32_t)r->y+(uint32_t)r->height<=d->resident_end));
}
static int ready(const struct tdfx_ddx *d)
{
    if (!d || !d->port || !d->screen) return -EIO;
    return d->released ? -EBUSY : 0;
}
int tdfx_ddx_sync(struct tdfx_ddx *d)
{
    if (!d || !d->port || !d->screen) return -EIO;
    if (d->released) return 0; /* the 3D owner proved idle when it took the FIFO */
    return tdfx_port_sync(d->port);
}
int tdfx_ddx_fill(struct tdfx_ddx *d, const struct fb_rect *r, uint32_t pixel)
{
    int e = ready(d);
    if (e) return e;
    if (!inside(d, r)) return -EOPNOTSUPP;
    return tdfx_port_fill(d->port, r->x, r->y, r->width, r->height, pixel);
}
int tdfx_ddx_copy(struct tdfx_ddx *d, const struct fb_rect *r, int32_t dx, int32_t dy)
{
    int e = ready(d);
    if (e) return e;
    struct fb_rect to = {dx, dy, r ? r->width : 0, r ? r->height : 0};
    if (!inside(d, r) || !inside(d, &to)) return -EOPNOTSUPP;
    return tdfx_port_copy(d->port, r->x, r->y, dx, dy, r->width, r->height);
}
int tdfx_ddx_pattern(struct tdfx_ddx *d, const struct fb_rect *r, const uint8_t pattern[8], uint32_t fg, uint32_t bg)
{
    int e = ready(d);
    if (e) return e;
    if (!inside(d, r) || !pattern) return -EOPNOTSUPP;
    return tdfx_port_pattern(d->port, r->x, r->y, r->width, r->height, pattern, fg, bg);
}
static uint8_t reverse(uint8_t v)
{
    v = (uint8_t)((v & 0x55) << 1 | (v >> 1 & 0x55));
    v = (uint8_t)((v & 0x33) << 2 | (v >> 2 & 0x33));
    return (uint8_t)(v << 4 | v >> 4);
}
static uint32_t rgb888(const struct tdfx_ddx *d, uint32_t pixel)
{
    /* Native pixel -> 8-8-8, the form xf86RecolorCursor passes a
     * HARDWARE_CURSOR_TRUECOLOR_AT_8BPP driver. */
    if (d->layout.depth == 24) return pixel & 0xffffff;
    unsigned r = pixel >> 11 & 31, g = pixel >> 5 & 63, b = pixel & 31;
    return (r << 3 | r >> 2) << 16 | (g << 2 | g >> 4) << 8 | (b << 3 | b >> 2);
}
int tdfx_ddx_cursor_set(struct tdfx_ddx *d, const struct accel_cursor *c)
{
    if (!d || !d->port || !d->screen) return -EIO;
    if (!c) return -EINVAL;
    if (!(tdfx_ddx_capabilities(d) & 2)) return -EOPNOTSUPP;
    /* 32x32, leftmost pixel in bit 31 -> the X cursor bitmaps (64x64 here):
     * source and mask, leftmost pixel in each byte's least significant bit.
     * mask 1 is opaque; source 1 selects the foreground. */
    memset(d->source, 0, sizeof(d->source));
    memset(d->mask, 0, sizeof(d->mask));
    for (unsigned y = 0; y < 32; y++) for (unsigned b = 0; b < 4; b++) {
        d->source[y * 8 + b] = reverse((uint8_t)(c->image[y] >> (24 - 8 * b)));
        d->mask[y * 8 + b] = reverse((uint8_t)(c->mask[y] >> (24 - 8 * b)));
    }
    int e = tdfx_port_cursor_image(d->port, d->source, d->mask);
    if (!e) e = tdfx_port_cursor_colors(d->port, rgb888(d, c->background), rgb888(d, c->foreground));
    d->shape = !e;
    return e;
}
int tdfx_ddx_cursor_move(struct tdfx_ddx *d, int32_t x, int32_t y)
{
    if (!d || !d->port || !d->screen) return -EIO;
    if (!(tdfx_ddx_capabilities(d) & 2)) return -EOPNOTSUPP;
    if (!d->shape) return -EINVAL;
    /* TDFXSetCursorPosition: HWCURLOC holds x + 64 and y + 64 (12 bits). */
    if (x < -63 || y < -63 || x > 2047 || y > 2047) return -EOPNOTSUPP;
    return tdfx_port_cursor_move(d->port, x, y);
}
int tdfx_ddx_cursor_show(struct tdfx_ddx *d, bool show)
{
    if (!d || !d->port || !d->screen) return show ? -EIO : 0;
    if (!(tdfx_ddx_capabilities(d) & 2)) return show ? -EOPNOTSUPP : 0;
    if (show && !d->shape) return -EINVAL;
    return tdfx_port_cursor_show(d->port, show);
}
int tdfx_ddx_dpms(struct tdfx_ddx *d, int mode)
{ return d && d->port && d->screen ? tdfx_port_dpms(d->port, mode) : -EIO; }
int tdfx_ddx_fifo_release(struct tdfx_ddx *d)
{
    if (!d || !d->port || !d->screen) return -EIO;
    if (!d->released) {
        int e = tdfx_port_engine_context(d->port, &d->desktop);
        if (e) return e;
        d->desktop_saved = true;
    }
    if (d->released) return 0;
    int e = tdfx_port_fifo_release(d->port);
    if (!e) d->released = true;
    return e;
}
int tdfx_ddx_fifo_reclaim(struct tdfx_ddx *d)
{
    if (!d || !d->port || !d->screen) return -EIO;
    if (!d->released) return 0;
    int e = tdfx_port_fifo_reclaim(d->port);
    if (!e) d->desktop_saved = false;
    if (!e) d->released = false;
    return e;
}
int tdfx_ddx_reset(struct tdfx_ddx *d)
{
    if (!d || !d->port || !d->screen) return -EIO;
    int e = tdfx_port_reset_fifo_to(d->port, d->desktop_saved ? &d->desktop : 0);
    if (!e) { d->released = false; d->desktop_saved = false; }
    return e;
}
int tdfx_ddx_lease_begin(struct tdfx_ddx *d, const struct xddx_pci *pci, unsigned width, unsigned height,
                         unsigned bpp, unsigned pitch, uint32_t vram_bytes)
{
    struct xddx_layout l;
    struct xddx_mode m;
    if (!d || !pci || !d->services || d->screen) return -EBUSY;
    if (!tdfx_ddx_device(pci->vendor, pci->device)) return -ENODEV;
    if (!tdfx_ddx_app_mode(pci->device, width, height, bpp, pitch, vram_bytes, &l, &m)) return -EOPNOTSUPP;
    int e = opened(d, pci);
    if (e) return e;
    /* An explicit mode change: TDFXModeInit programs the application's
     * mode; LeaveVT gives back the firmware state its ScreenInit saved. */
    e = tdfx_port_enter(d->port, &l, &m);
    if (!e) {
        struct tdfx_info info;
        tdfx_port_info(d->port, &info);
        if (info.width != width || info.height != height || info.bpp != bpp || info.pitch_bytes != pitch ||
            info.fb_offset) {
            (void)tdfx_port_leave(d->port);
            return -EOPNOTSUPP;
        }
        d->lease = true;
    }
    return e;
}
int tdfx_ddx_lease_end(struct tdfx_ddx *d)
{
    if (!d || !d->port) return 0;
    d->lease = false; d->screen = false; d->shape = false; d->released = false;
    return tdfx_port_leave(d->port);
}
