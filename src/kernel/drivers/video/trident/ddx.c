/* Trident display events on the shared X.Org DDX. SPDX-License-Identifier: GPL-2.0-only */
#include "ddx.h"
#include <ciuki/kpages.h>
#if __STDC_HOSTED__
#include <errno.h>
#include <string.h>
#else
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#endif

struct chunk { uint32_t bytes; uint32_t used; };
static struct chunk *next_chunk(struct trident_arena *a, struct chunk *c)
{
    uint8_t *n = (uint8_t *)c + sizeof(*c) + c->bytes;
    return n < a->bytes + TRIDENT_ARENA_BYTES ? (struct chunk *)(void *)n : 0;
}

int trident_arena_reserve(struct trident_arena *a)
{
    if (a->bytes) return 0;
    a->bytes = kpages_alloc(TRIDENT_ARENA_BYTES);
    if (!a->bytes) { a->refused++; return -ENOMEM; }
    a->ready = false; a->backings++;
    return 0;
}
void trident_arena_trim(struct trident_arena *a)
{
    if (!a->bytes || a->in_use) return;
    kpages_free(a->bytes, TRIDENT_ARENA_BYTES);
    a->bytes = 0; a->ready = false; a->releases++;
}
void *trident_arena_alloc(struct trident_arena *a, size_t bytes)
{
    if (!bytes || bytes > TRIDENT_ARENA_BYTES) { a->refused++; return 0; }
    if (trident_arena_reserve(a)) return 0;
    if (!a->ready) {
        struct chunk *first = (struct chunk *)(void *)a->bytes;
        first->bytes = TRIDENT_ARENA_BYTES - sizeof(*first); first->used = 0;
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
    trident_arena_trim(a);
    return 0;
}
void trident_arena_free(struct trident_arena *a, void *p)
{
    if (!p || !a->bytes) return;
    struct chunk *c = (struct chunk *)p - 1;
    if ((uint8_t *)c < a->bytes || (uint8_t *)c >= a->bytes + TRIDENT_ARENA_BYTES || !c->used) return;
    c->used = 0;
    a->in_use -= c->bytes;
    trident_arena_trim(a);
}

bool trident_ddx_device(uint16_t vendor, uint16_t device)
{

    return vendor == 0x1023 && (device == 0x9880 || device == 0x9540 || device == 0x8400 || device == 0x8420 ||
        device == 0x8500 || device == 0x8520 || device == 0x8600 || device == 0x8620 || device == 0x9910 ||
        device == 0x8820 || device == 0x2100 || device == 0x2200);
}
bool trident_ddx_describe(uint16_t device, const struct fb_device *f, uint32_t vram_bytes,
                        struct xddx_layout *l, struct xddx_mode *m)
{
    if (!f || !f->present || !f->width || !f->height || !f->pitch) return false;
    unsigned bytes = f->bpp / 8u;

    if (f->blue_pos) return false;
    if (f->bpp == 8) *l = (struct xddx_layout){8, 8, f->pitch};
    else if (f->bpp == 16 && f->blue_size == 5 && f->green_pos == 5 && f->red_size == 5 &&
        ((f->green_size == 6 && f->red_pos == 11) || (f->green_size == 5 && f->red_pos == 10)))
        *l = (struct xddx_layout){16, f->green_size == 6 ? 16u : 15u, f->pitch / 2};
    else if ((f->bpp == 24 || f->bpp == 32) && f->blue_size == 8 && f->green_size == 8 && f->green_pos == 8 && f->red_size == 8 && f->red_pos == 16)
        *l = (struct xddx_layout){f->bpp, 24, f->pitch / bytes};
    else return false;
    if (f->pitch % bytes || (uint64_t)f->pitch * f->height > f->size || (vram_bytes && f->size > vram_bytes)) return false;
    *m = (struct xddx_mode){f->width, f->height, 0};
    return !trident_port_mode_valid(device, l, m, vram_bytes / 1024);
}
bool trident_ddx_app_mode(uint16_t device, unsigned width, unsigned height, unsigned bpp, unsigned pitch,
                        uint32_t vram_bytes, struct xddx_layout *l, struct xddx_mode *m)
{
    if ((bpp != 8 && bpp != 16) || !pitch || pitch % (bpp / 8)) return false;
    *l = (struct xddx_layout){bpp, bpp, pitch / (bpp / 8)};
    *m = (struct xddx_mode){width, height, 0};
    return !trident_port_mode_valid(device, l, m, vram_bytes / 1024);
}
static int opened(struct trident_ddx *d, const struct xddx_pci *pci, bool cursor_page)
{
    if (d->port && (d->pci.device != pci->device || d->pci.bar0 != pci->bar0 || d->pci.bar[1] != pci->bar[1] || d->pci.primary != pci->primary ||
                    d->cursor_page != cursor_page)) trident_ddx_close(d);
    if (d->port) return 0;
    d->pci = *pci;
    d->cursor_page = cursor_page;

    d->option = (struct xddx_option){"SWCursor", "on"};
    return trident_port_open(pci, d->services, cursor_page ? 0 : &d->option, cursor_page ? 0 : 1, &d->port);
}
int trident_ddx_start(struct trident_ddx *d, const struct xddx_pci *pci, const struct fb_device *f, uint32_t vram_bytes,
                    bool cursor_page)
{
    struct xddx_layout l;
    struct xddx_mode m;
    if (!d || !pci || !d->services || !trident_ddx_device(pci->vendor, pci->device)) return -ENODEV;
    if (!trident_ddx_describe(pci->device, f, vram_bytes, &l, &m)) return -EOPNOTSUPP;
    if (d->lease) {

        struct trident_info info;
        trident_port_info(d->port, &info);
        if (!d->port || info.state != XDDX_ACTIVE || info.width != f->width || info.height != f->height ||
            info.bpp != f->bpp || info.pitch_bytes != f->pitch || (d->cursor_page && !cursor_page)) return -EBUSY;
    } else {
        int e = opened(d, pci, cursor_page);
        if (e) { d->reason = "probe_refused"; return e; }
        e = trident_port_enter(d->port, &l, &m);
        if (e) { d->reason = e == -ETIMEDOUT ? "engine_timeout" : "mode_refused"; return e; }
    }
    d->layout = l; d->mode = m; d->fb = *f;
    d->screen = true; d->shape = false;
    d->reason = "active";
    return 0;
}
bool trident_ddx_quiet(const struct trident_ddx *d)
{
    struct trident_info info;
    if (!d || !d->port) return true;
    trident_port_info(d->port, &info);
    return info.state != XDDX_ACTIVE && !trident_port_fault(d->port);
}
int trident_ddx_stop(struct trident_ddx *d)
{
    if (!d || !d->port || !d->screen) return 0;
    d->screen = false; d->shape = false;
    if (d->lease) {
        (void)trident_port_cursor_show(d->port, false);
        return trident_port_sync(d->port) == -ETIMEDOUT ? -ETIMEDOUT : 0;
    }
    return trident_port_leave(d->port);
}
void trident_ddx_close(struct trident_ddx *d)
{
    if (!d || !d->port) return;
    trident_port_destroy(d->port);
    d->port = 0; d->screen = d->lease = d->shape = false;
}
unsigned trident_ddx_capabilities(const struct trident_ddx *d)
{
    struct trident_info info;
    if (!d || !d->port || !d->screen) return 0;
    trident_port_info(d->port, &info);
    if (info.state != XDDX_ACTIVE) return 0;
    return (info.accel && !trident_port_fault(d->port) ? 1u : 0) | (info.hw_cursor && d->layout.depth != 8 ? 2u : 0);
}
static bool inside(const struct trident_ddx *d, const struct fb_rect *r)
{
    return r && r->x >= 0 && r->y >= 0 && r->width > 0 && r->height > 0 &&
        (uint64_t)(uint32_t)r->x + (uint32_t)r->width <= d->fb.width &&
        (uint64_t)(uint32_t)r->y + (uint32_t)r->height <= d->fb.height;
}
int trident_ddx_sync(struct trident_ddx *d)
{ return d && d->port && d->screen ? trident_port_sync(d->port) : -EIO; }
int trident_ddx_fill(struct trident_ddx *d, const struct fb_rect *r, uint32_t pixel)
{
    if (!d || !d->port || !d->screen) return -EIO;
    if (!inside(d, r)) return -EOPNOTSUPP;
    return trident_port_fill(d->port, r->x, r->y, r->width, r->height, pixel);
}
int trident_ddx_copy(struct trident_ddx *d, const struct fb_rect *r, int32_t dx, int32_t dy)
{
    if (!d || !d->port || !d->screen) return -EIO;
    struct fb_rect to = {dx, dy, r ? r->width : 0, r ? r->height : 0};
    if (!inside(d, r) || !inside(d, &to)) return -EOPNOTSUPP;
    return trident_port_copy(d->port, r->x, r->y, dx, dy, r->width, r->height);
}
int trident_ddx_pattern(struct trident_ddx *d, const struct fb_rect *r, const uint8_t pattern[8], uint32_t fg, uint32_t bg)
{
    if (!d || !d->port || !d->screen) return -EIO;
    if (!inside(d, r) || !pattern) return -EOPNOTSUPP;
    return trident_port_pattern(d->port, r->x, r->y, r->width, r->height, pattern, fg, bg);
}
static uint8_t reverse(uint8_t v)
{
    v = (uint8_t)((v & 0x55) << 1 | (v >> 1 & 0x55));
    v = (uint8_t)((v & 0x33) << 2 | (v >> 2 & 0x33));
    return (uint8_t)(v << 4 | v >> 4);
}
static uint32_t rgb888(const struct trident_ddx *d, uint32_t pixel)
{

    if (d->layout.depth == 24) return pixel & 0xffffff;
    unsigned green = d->layout.depth == 16 ? 6 : 5;
    unsigned r = pixel >> (5 + green) & 31, g = pixel >> 5 & ((1u << green) - 1), b = pixel & 31;
    return (r << 3 | r >> 2) << 16 | (green == 6 ? (g << 2 | g >> 4) : (g << 3 | g >> 2)) << 8 | (b << 3 | b >> 2);
}
int trident_ddx_cursor_set(struct trident_ddx *d, const struct accel_cursor *c)
{
    if (!d || !d->port || !d->screen) return -EIO;
    if (!c) return -EINVAL;
    if (!(trident_ddx_capabilities(d) & 2)) return -EOPNOTSUPP;

    memset(d->source, 0, sizeof(d->source));
    memset(d->mask, 0, sizeof(d->mask));
    for (unsigned y = 0; y < 32; y++) for (unsigned b = 0; b < 4; b++) {
        d->source[y * 8 + b] = reverse((uint8_t)(c->image[y] >> (24 - 8 * b)));
        d->mask[y * 8 + b] = reverse((uint8_t)(c->mask[y] >> (24 - 8 * b)));
    }
    int e = trident_port_cursor_image(d->port, d->source, d->mask);
    if (!e) e = trident_port_cursor_colors(d->port, rgb888(d, c->background), rgb888(d, c->foreground));
    d->shape = !e;
    return e;
}
int trident_ddx_cursor_move(struct trident_ddx *d, int32_t x, int32_t y)
{
    if (!d || !d->port || !d->screen) return -EIO;
    if (!(trident_ddx_capabilities(d) & 2)) return -EOPNOTSUPP;
    if (!d->shape) return -EINVAL;
    if (x < -63 || y < -63 || x > 2047 || y > 2047) return -EOPNOTSUPP;
    return trident_port_cursor_move(d->port, x, y);
}
int trident_ddx_cursor_show(struct trident_ddx *d, bool show)
{
    if (!d || !d->port || !d->screen) return show ? -EIO : 0;
    if (!(trident_ddx_capabilities(d) & 2)) return show ? -EOPNOTSUPP : 0;
    if (show && !d->shape) return -EINVAL;
    return trident_port_cursor_show(d->port, show);
}
int trident_ddx_dpms(struct trident_ddx *d, int mode)
{ return d && d->port ? trident_port_dpms(d->port, mode) : -EIO; }
int trident_ddx_lease_begin(struct trident_ddx *d, const struct xddx_pci *pci, unsigned width, unsigned height,
                          unsigned bpp, unsigned pitch, uint32_t vram_bytes, bool cursor_page)
{
    struct xddx_layout l;
    struct xddx_mode m;
    if (!d || !pci || !d->services || d->screen) return -EBUSY;
    if (!trident_ddx_app_mode(pci->device, width, height, bpp, pitch, vram_bytes, &l, &m)) return -EOPNOTSUPP;
    int e = opened(d, pci, cursor_page);
    if (e) return e;
    e = trident_port_enter(d->port, &l, &m);
    if (!e) d->lease = true;
    return e;
}
int trident_ddx_lease_end(struct trident_ddx *d)
{
    if (!d || !d->port) return 0;
    d->lease = false; d->screen = false; d->shape = false;
    return trident_port_leave(d->port);
}
