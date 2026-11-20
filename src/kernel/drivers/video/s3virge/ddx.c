/* CiukiOS display events on the X.Org S3 ViRGE DDX port: which upstream
 * entry point each event runs, and the conversion of CiukiOS rectangles,
 * cursors and colours to the X conventions those entry points take.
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
static struct chunk *next_chunk(struct virge_arena *a, struct chunk *c)
{
    uint8_t *n = (uint8_t *)c + sizeof(*c) + c->bytes;
    return n < a->bytes + VIRGE_ARENA_BYTES ? (struct chunk *)(void *)n : 0;
}
/* lowmem2: the backing is a NORMAL page run held only while the port has
 * live blocks (xddx_open's record lives until xddx_destroy), so only the
 * present card's driver pays, and never inside the 16 MiB boot map. */
int virge_arena_reserve(struct virge_arena *a)
{
    if (a->bytes) return 0;
    a->bytes = kpages_alloc(VIRGE_ARENA_BYTES);
    if (!a->bytes) { a->refused++; return -ENOMEM; }
    a->ready = false; a->backings++;
    return 0;
}
void virge_arena_trim(struct virge_arena *a)
{
    if (!a->bytes || a->in_use) return;
    kpages_free(a->bytes, VIRGE_ARENA_BYTES);
    a->bytes = 0; a->ready = false; a->releases++;
}
void *virge_arena_alloc(struct virge_arena *a, size_t bytes)
{
    if (!bytes || bytes > VIRGE_ARENA_BYTES) { a->refused++; return 0; }
    if (virge_arena_reserve(a)) return 0;
    if (!a->ready) {
        struct chunk *first = (struct chunk *)(void *)a->bytes;
        first->bytes = VIRGE_ARENA_BYTES - sizeof(*first); first->used = 0;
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
    virge_arena_trim(a);
    return 0;
}
void virge_arena_free(struct virge_arena *a, void *p)
{
    if (!p || !a->bytes) return;
    struct chunk *c = (struct chunk *)p - 1;
    if ((uint8_t *)c < a->bytes || (uint8_t *)c >= a->bytes + VIRGE_ARENA_BYTES || !c->used) return;
    c->used = 0;
    a->in_use -= c->bytes;
    virge_arena_trim(a);
}

bool virge_ddx_device(uint16_t vendor, uint16_t device)
{
    /* xf86-video-s3virge 1.10.4 src/s3v_driver.c S3VPciChipsets. */
    return vendor == 0x5333 && (device == 0x5631 || device == 0x883d || device == 0x8a01 || device == 0x8a10 ||
                                device == 0x8c01 || device == 0x8c03 || device == 0x8904 || device == 0x8a13);
}
bool virge_ddx_describe(uint16_t device, const struct fb_device *f, uint32_t vram_bytes,
                        struct xddx_layout *l, struct xddx_mode *m)
{
    if (!f || !f->present || !f->width || !f->height || !f->pitch) return false;
    unsigned bytes = f->bpp / 8u;
    /* Depths the driver accelerates (S3VScreenInit: none at 32 bpp): 5-6-5,
     * 5-5-5 and packed 8-8-8, in the default PC channel order. */
    if (f->blue_pos) return false;
    if (f->bpp == 16 && f->blue_size == 5 && f->green_pos == 5 && f->red_size == 5 &&
        ((f->green_size == 6 && f->red_pos == 11) || (f->green_size == 5 && f->red_pos == 10)))
        *l = (struct xddx_layout){16, f->green_size == 6 ? 16u : 15u, f->pitch / 2};
    else if (f->bpp == 24 && f->blue_size == 8 && f->green_size == 8 && f->green_pos == 8 && f->red_size == 8 && f->red_pos == 16)
        *l = (struct xddx_layout){24, 24, f->pitch / 3};
    else return false;
    if (f->pitch % bytes || (uint64_t)f->pitch * f->height > f->size || (vram_bytes && f->size > vram_bytes)) return false;
    *m = (struct xddx_mode){f->width, f->height, 0};
    return !s3v_port_mode_valid(device, l, m, vram_bytes / 1024);
}
bool virge_ddx_app_mode(uint16_t device, unsigned width, unsigned height, unsigned bpp, unsigned pitch,
                        uint32_t vram_bytes, struct xddx_layout *l, struct xddx_mode *m)
{
    if ((bpp != 8 && bpp != 16) || !pitch || pitch % (bpp / 8)) return false;
    *l = (struct xddx_layout){bpp, bpp, pitch / (bpp / 8)};
    *m = (struct xddx_mode){width, height, 0};
    return !s3v_port_mode_valid(device, l, m, vram_bytes / 1024);
}
static int opened(struct virge_ddx *d, const struct xddx_pci *pci, bool cursor_page)
{
    if (d->port && (d->pci.device != pci->device || d->pci.bar0 != pci->bar0 || d->pci.primary != pci->primary ||
                    d->cursor_page != cursor_page)) virge_ddx_close(d); /* another X configuration: a new server */
    if (d->port) return 0;
    d->pci = *pci;
    d->cursor_page = cursor_page;
    /* Without a free last page the cursor image has nowhere to live: the X
     * configuration option that makes the driver leave it alone. */
    d->option = (struct xddx_option){"SWCursor", "on"};
    return s3v_port_open(pci, d->services, cursor_page ? 0 : &d->option, cursor_page ? 0 : 1, &d->port);
}
int virge_ddx_start(struct virge_ddx *d, const struct xddx_pci *pci, const struct fb_device *f, uint32_t vram_bytes,
                    bool cursor_page)
{
    struct xddx_layout l;
    struct xddx_mode m;
    if (!d || !pci || !d->services || !virge_ddx_device(pci->vendor, pci->device)) return -ENODEV;
    if (!virge_ddx_describe(pci->device, f, vram_bytes, &l, &m)) return -EOPNOTSUPP;
    if (d->lease) {
        /* A published application mode: the provider already entered it and
         * its X configuration stays. */
        struct s3v_info info;
        s3v_port_info(d->port, &info);
        if (!d->port || info.state != XDDX_ACTIVE || info.width != f->width || info.height != f->height ||
            info.bpp != f->bpp || info.pitch_bytes != f->pitch || (d->cursor_page && !cursor_page)) return -EBUSY;
    } else {
        int e = opened(d, pci, cursor_page);
        if (e) { d->reason = "probe_refused"; return e; }
        e = s3v_port_enter(d->port, &l, &m);
        if (e) { d->reason = e == -ETIMEDOUT ? "engine_timeout" : "mode_refused"; return e; }
    }
    d->layout = l; d->mode = m; d->fb = *f;
    d->screen = true; d->shape = false;
    d->reason = "active";
    return 0;
}
bool virge_ddx_quiet(const struct virge_ddx *d)
{
    struct s3v_info info;
    if (!d || !d->port) return true;
    s3v_port_info(d->port, &info);
    return info.state != XDDX_ACTIVE && !s3v_port_fault(d->port);
}
int virge_ddx_stop(struct virge_ddx *d)
{
    if (!d || !d->port || !d->screen) return 0;
    d->screen = false; d->shape = false;
    if (d->lease) { /* the provider's mode stays: only the engine and cursor stop */
        (void)s3v_port_cursor_show(d->port, false);
        return s3v_port_sync(d->port) == -ETIMEDOUT ? -ETIMEDOUT : 0;
    }
    return s3v_port_leave(d->port);
}
void virge_ddx_close(struct virge_ddx *d)
{
    if (!d || !d->port) return;
    s3v_port_destroy(d->port);
    d->port = 0; d->screen = d->lease = d->shape = false;
}
unsigned virge_ddx_capabilities(const struct virge_ddx *d)
{
    struct s3v_info info;
    if (!d || !d->port || !d->screen) return 0;
    s3v_port_info(d->port, &info);
    if (info.state != XDDX_ACTIVE) return 0;
    return (info.accel && !s3v_port_fault(d->port) ? 1u : 0) | (info.hw_cursor ? 2u : 0);
}
static bool inside(const struct virge_ddx *d, const struct fb_rect *r)
{
    return r && r->x >= 0 && r->y >= 0 && r->width > 0 && r->height > 0 &&
        (uint64_t)(uint32_t)r->x + (uint32_t)r->width <= d->fb.width &&
        (uint64_t)(uint32_t)r->y + (uint32_t)r->height <= d->fb.height;
}
int virge_ddx_sync(struct virge_ddx *d)
{ return d && d->port && d->screen ? s3v_port_sync(d->port) : -EIO; }
int virge_ddx_fill(struct virge_ddx *d, const struct fb_rect *r, uint32_t pixel)
{
    if (!d || !d->port || !d->screen) return -EIO;
    if (!inside(d, r)) return -EOPNOTSUPP;
    return s3v_port_fill(d->port, r->x, r->y, r->width, r->height, pixel);
}
int virge_ddx_copy(struct virge_ddx *d, const struct fb_rect *r, int32_t dx, int32_t dy)
{
    if (!d || !d->port || !d->screen) return -EIO;
    struct fb_rect to = {dx, dy, r ? r->width : 0, r ? r->height : 0};
    if (!inside(d, r) || !inside(d, &to)) return -EOPNOTSUPP;
    return s3v_port_copy(d->port, r->x, r->y, dx, dy, r->width, r->height);
}
int virge_ddx_pattern(struct virge_ddx *d, const struct fb_rect *r, const uint8_t pattern[8], uint32_t fg, uint32_t bg)
{
    if (!d || !d->port || !d->screen) return -EIO;
    if (!inside(d, r) || !pattern) return -EOPNOTSUPP;
    return s3v_port_pattern(d->port, r->x, r->y, r->width, r->height, pattern, fg, bg);
}
static uint8_t reverse(uint8_t v)
{
    v = (uint8_t)((v & 0x55) << 1 | (v >> 1 & 0x55));
    v = (uint8_t)((v & 0x33) << 2 | (v >> 2 & 0x33));
    return (uint8_t)(v << 4 | v >> 4);
}
static uint32_t rgb888(const struct virge_ddx *d, uint32_t pixel)
{
    /* Native pixel -> 8-8-8, the form xf86RecolorCursor passes the driver. */
    if (d->layout.depth == 24) return pixel & 0xffffff;
    unsigned green = d->layout.depth == 16 ? 6 : 5;
    unsigned r = pixel >> (5 + green) & 31, g = pixel >> 5 & ((1u << green) - 1), b = pixel & 31;
    return (r << 3 | r >> 2) << 16 | (green == 6 ? (g << 2 | g >> 4) : (g << 3 | g >> 2)) << 8 | (b << 3 | b >> 2);
}
int virge_ddx_cursor_set(struct virge_ddx *d, const struct accel_cursor *c)
{
    if (!d || !d->port || !d->screen) return -EIO;
    if (!c) return -EINVAL;
    if (!(virge_ddx_capabilities(d) & 2)) return -EOPNOTSUPP;
    /* 32x32, leftmost pixel in bit 31 -> the X cursor bitmaps (64x64 here):
     * source and mask, leftmost pixel in each byte's least significant bit.
     * mask 1 is opaque; source 1 selects the foreground. */
    memset(d->source, 0, sizeof(d->source));
    memset(d->mask, 0, sizeof(d->mask));
    for (unsigned y = 0; y < 32; y++) for (unsigned b = 0; b < 4; b++) {
        d->source[y * 8 + b] = reverse((uint8_t)(c->image[y] >> (24 - 8 * b)));
        d->mask[y * 8 + b] = reverse((uint8_t)(c->mask[y] >> (24 - 8 * b)));
    }
    int e = s3v_port_cursor_image(d->port, d->source, d->mask);
    if (!e) e = s3v_port_cursor_colors(d->port, rgb888(d, c->background), rgb888(d, c->foreground));
    d->shape = !e;
    return e;
}
int virge_ddx_cursor_move(struct virge_ddx *d, int32_t x, int32_t y)
{
    if (!d || !d->port || !d->screen) return -EIO;
    if (!(virge_ddx_capabilities(d) & 2)) return -EOPNOTSUPP;
    if (!d->shape) return -EINVAL;
    if (x < -63 || y < -63 || x > 2047 || y > 2047) return -EOPNOTSUPP;
    return s3v_port_cursor_move(d->port, x, y);
}
int virge_ddx_cursor_show(struct virge_ddx *d, bool show)
{
    if (!d || !d->port || !d->screen) return show ? -EIO : 0;
    if (!(virge_ddx_capabilities(d) & 2)) return show ? -EOPNOTSUPP : 0;
    if (show && !d->shape) return -EINVAL;
    return s3v_port_cursor_show(d->port, show);
}
int virge_ddx_dpms(struct virge_ddx *d, int mode)
{ return d && d->port ? s3v_port_dpms(d->port, mode) : -EIO; }
int virge_ddx_lease_begin(struct virge_ddx *d, const struct xddx_pci *pci, unsigned width, unsigned height,
                          unsigned bpp, unsigned pitch, uint32_t vram_bytes, bool cursor_page)
{
    struct xddx_layout l;
    struct xddx_mode m;
    if (!d || !pci || !d->services || d->screen) return -EBUSY;
    if (!virge_ddx_app_mode(pci->device, width, height, bpp, pitch, vram_bytes, &l, &m)) return -EOPNOTSUPP;
    int e = opened(d, pci, cursor_page);
    if (e) return e;
    e = s3v_port_enter(d->port, &l, &m);
    if (!e) d->lease = true;
    return e;
}
int virge_ddx_lease_end(struct virge_ddx *d)
{
    if (!d || !d->port) return 0;
    d->lease = false; d->screen = false; d->shape = false;
    return s3v_port_leave(d->port);
}
