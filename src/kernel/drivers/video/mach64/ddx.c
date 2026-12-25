/* CiukiOS display events on the X.Org Mach64 DDX port: which upstream entry
 * point each event runs, and the conversion of CiukiOS rectangles, cursors
 * and colours to the X conventions those entry points take.
 * SPDX-License-Identifier: GPL-2.0-only
 * The arena follows drivers/video/s3virge/ddx.c (same author, same terms). */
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
static struct chunk *next_chunk(struct m64ddx_arena *a, struct chunk *c)
{
    uint8_t *n = (uint8_t *)c + sizeof(*c) + c->bytes;
    return n < a->bytes + M64DDX_ARENA_BYTES ? (struct chunk *)(void *)n : 0;
}
/* lowmem2: the backing is a NORMAL page run held only while the port has
 * live blocks (xddx_open's record lives until xddx_destroy), so only the
 * present card's driver pays, and never inside the 16 MiB boot map. */
int m64ddx_arena_reserve(struct m64ddx_arena *a)
{
    if (a->bytes) return 0;
    a->bytes = kpages_alloc(M64DDX_ARENA_BYTES);
    if (!a->bytes) { a->refused++; return -ENOMEM; }
    a->ready = false; a->backings++;
    return 0;
}
void m64ddx_arena_trim(struct m64ddx_arena *a)
{
    if (!a->bytes || a->in_use) return;
    kpages_free(a->bytes, M64DDX_ARENA_BYTES);
    a->bytes = 0; a->ready = false; a->releases++;
}
void *m64ddx_arena_alloc(struct m64ddx_arena *a, size_t bytes)
{
    if (!bytes || bytes > M64DDX_ARENA_BYTES) { a->refused++; return 0; }
    if (m64ddx_arena_reserve(a)) return 0;
    if (!a->ready) {
        struct chunk *first = (struct chunk *)(void *)a->bytes;
        first->bytes = M64DDX_ARENA_BYTES - sizeof(*first); first->used = 0;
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
    m64ddx_arena_trim(a);
    return 0;
}
void m64ddx_arena_free(struct m64ddx_arena *a, void *p)
{
    if (!p || !a->bytes) return;
    struct chunk *c = (struct chunk *)p - 1;
    if ((uint8_t *)c < a->bytes || (uint8_t *)c >= a->bytes + M64DDX_ARENA_BYTES || !c->used) return;
    c->used = 0;
    a->in_use -= c->bytes;
    m64ddx_arena_trim(a);
}

bool m64ddx_device(uint16_t vendor, uint16_t device)
{
    /* Every id of upstream atimach64probe.c Mach64PciChipsets /
     * mach64_device_match (88800GX/CX through Rage Mobility; lead decision
     * 2026-11-20 widened the f2-114 whitelist to the upstream table). */
    return vendor == 0x1002 && m64_port_chip(device, device) >= 0;
}
bool m64ddx_describe(uint16_t device, const struct fb_device *f, uint32_t vram_bytes,
                     struct xddx_layout *l, struct xddx_mode *m)
{
    if (!f || !f->present || !f->width || !f->height || !f->pitch || f->blue_pos) return false;
    /* Depths the CiukiOS presenter draws in, in the default PC channel order:
     * 5-6-5, 5-5-5, x8-8-8-8 and packed 8-8-8. fx-e500vid: packed 24 bpp is
     * depth 24 at 24 bits per pixel (Pix24Use24), which the driver
     * accelerates through its 3x pixel modifier: fills, copies and 8x8
     * patterns, no colour expansion (TRIPLE_BITS_24BPP) and no lines,
     * offscreen pixmaps or pixmap cache (ATIMach64AccelInit). */
    if (f->bpp == 16 && f->blue_size == 5 && f->green_pos == 5 && f->red_size == 5 &&
        ((f->green_size == 6 && f->red_pos == 11) || (f->green_size == 5 && f->red_pos == 10)))
        *l = (struct xddx_layout){16, f->green_size == 6 ? 16u : 15u, f->pitch / 2};
    else if ((f->bpp == 32 || f->bpp == 24) && f->blue_size == 8 && f->green_size == 8 && f->green_pos == 8 &&
             f->red_size == 8 && f->red_pos == 16)
        *l = (struct xddx_layout){f->bpp, 24, f->pitch / (f->bpp / 8)};
    else return false;
    if (f->pitch % (f->bpp / 8) || (uint64_t)f->pitch * f->height > f->size || (vram_bytes && f->size > vram_bytes)) return false;
    *m = (struct xddx_mode){f->width, f->height, 0};
    return !m64_port_mode_valid(device, l, m, vram_bytes / 1024);
}
static int opened(struct m64ddx *d, const struct xddx_pci *pci, bool cursor_page)
{
    if (d->port && (d->pci.device != pci->device || d->pci.bar0 != pci->bar0 || d->pci.bar[2] != pci->bar[2] ||
                    d->pci.primary != pci->primary || d->cursor_page != cursor_page))
        m64ddx_close(d); /* another X configuration: a new server */
    if (d->port) return 0;
    d->pci = *pci;
    d->cursor_page = cursor_page;
    d->option = (struct xddx_option){"SWCursor", "on"};
    return m64_port_open(pci, d->services, cursor_page ? 0 : &d->option, cursor_page ? 0 : 1, &d->port);
}
int m64ddx_start(struct m64ddx *d, const struct xddx_pci *pci, const struct fb_device *f, uint32_t vram_bytes,
                 bool cursor_page)
{
    struct xddx_layout l;
    struct xddx_mode m;
    if (!d || !pci || !d->services || !m64ddx_device(pci->vendor, pci->device)) return -ENODEV;
    if (!m64ddx_describe(pci->device, f, vram_bytes, &l, &m)) return -EOPNOTSUPP;
    struct m64_info info;
    if (d->lease) {
        /* A published application mode: the provider programmed it and its
         * X configuration stays; the engine starts on it. */
        m64_port_info(d->port, &info);
        if (!d->port || info.state != XDDX_ACTIVE || info.width != f->width || info.height != f->height ||
            info.bpp != f->bpp || info.pitch_bytes != f->pitch || (d->cursor_page && !cursor_page)) {
            d->reason = "lease_mismatch";
            return -EBUSY;
        }
    } else {
        int e = opened(d, pci, cursor_page);
        if (e) { d->reason = "probe_refused"; return e; }
        /* The firmware's mode stays on the screen: only the draw engine and
         * the cursor are taken over (m64_port_attach). */
        e = m64_port_attach(d->port, &l, &m);
        if (e) { d->reason = e == -ETIMEDOUT ? "engine_timeout" : "mode_refused"; return e; }
        m64_port_info(d->port, &info);
        /* The screen the driver set up must be the frame the presenter owns. */
        if (info.width != f->width || info.height != f->height || info.bpp != f->bpp || info.pitch_bytes != f->pitch) {
            (void)m64_port_leave(d->port);
            d->reason = "geometry_mismatch";
            return -EIO;
        }
    }
    d->layout = l; d->mode = m; d->fb = *f;
    d->screen = true; d->shape = false;
    d->reason = "active";
    return 0;
}
bool m64ddx_quiet(const struct m64ddx *d)
{
    struct m64_info info;
    if (!d || !d->port) return true;
    m64_port_info(d->port, &info);
    return info.state != XDDX_ACTIVE && !m64_port_fault(d->port);
}
int m64ddx_stop(struct m64ddx *d)
{
    if (!d || !d->port || !d->screen) return 0;
    d->screen = false; d->shape = false;
    if (d->lease) { /* the provider's mode stays: only the engine and cursor stop */
        (void)m64_port_cursor_show(d->port, false);
        return m64_port_sync(d->port) == -ETIMEDOUT ? -ETIMEDOUT : 0;
    }
    return m64_port_leave(d->port);
}
void m64ddx_close(struct m64ddx *d)
{
    if (!d || !d->port) return;
    m64_port_destroy(d->port);
    d->port = 0; d->screen = d->lease = d->shape = false;
}
unsigned m64ddx_capabilities(const struct m64ddx *d)
{
    struct m64_info info;
    if (!d || !d->port || !d->screen) return 0;
    m64_port_info(d->port, &info);
    if (info.state != XDDX_ACTIVE) return 0;
    return (info.accel && info.solid_fill && info.copy && !m64_port_fault(d->port) ? 1u : 0) | (info.hw_cursor ? 2u : 0);
}
static bool inside(const struct m64ddx *d, const struct fb_rect *r)
{
    return r && r->x >= 0 && r->y >= 0 && r->width > 0 && r->height > 0 &&
        (uint64_t)(uint32_t)r->x + (uint32_t)r->width <= d->fb.width &&
        ((uint64_t)(uint32_t)r->y + (uint32_t)r->height <= d->fb.height ||
         (d->resident_end && (uint32_t)r->y>=d->resident_first &&
          (uint64_t)(uint32_t)r->y+(uint32_t)r->height<=d->resident_end));
}
int m64ddx_sync(struct m64ddx *d) { return d && d->port && d->screen ? m64_port_sync(d->port) : -EIO; }
int m64ddx_fill(struct m64ddx *d, const struct fb_rect *r, uint32_t pixel)
{
    if (!d || !d->port || !d->screen) return -EIO;
    if (!inside(d, r)) return -EOPNOTSUPP;
    return m64_port_fill(d->port, r->x, r->y, r->width, r->height, pixel);
}
int m64ddx_copy(struct m64ddx *d, const struct fb_rect *r, int32_t dx, int32_t dy)
{
    if (!d || !d->port || !d->screen) return -EIO;
    struct fb_rect to = {dx, dy, r ? r->width : 0, r ? r->height : 0};
    if (!inside(d, r) || !inside(d, &to)) return -EOPNOTSUPP;
    return m64_port_copy(d->port, r->x, r->y, dx, dy, r->width, r->height);
}
int m64ddx_pattern(struct m64ddx *d, const struct fb_rect *r, const uint8_t pattern[8], uint32_t fg, uint32_t bg)
{
    if (!d || !d->port || !d->screen) return -EIO;
    if (!inside(d, r) || !pattern) return -EOPNOTSUPP;
    return m64_port_pattern(d->port, r->x, r->y, r->width, r->height, pattern, fg, bg);
}
static uint8_t reverse(uint8_t v)
{
    v = (uint8_t)((v & 0x55) << 1 | (v >> 1 & 0x55));
    v = (uint8_t)((v & 0x33) << 2 | (v >> 2 & 0x33));
    return (uint8_t)(v << 4 | v >> 4);
}
static uint32_t rgb888(const struct m64ddx *d, uint32_t pixel)
{
    /* Native pixel -> 8-8-8, the form xf86RecolorCursor passes the driver. */
    if (d->layout.depth == 24) return pixel & 0xffffff;
    unsigned green = d->layout.depth == 16 ? 6 : 5;
    unsigned r = pixel >> (5 + green) & 31, g = pixel >> 5 & ((1u << green) - 1), b = pixel & 31;
    return (r << 3 | r >> 2) << 16 | (green == 6 ? (g << 2 | g >> 4) : (g << 3 | g >> 2)) << 8 | (b << 3 | b >> 2);
}
int m64ddx_cursor_set(struct m64ddx *d, const struct accel_cursor *c)
{
    if (!d || !d->port || !d->screen) return -EIO;
    if (!c) return -EINVAL;
    if (!(m64ddx_capabilities(d) & 2)) return -EOPNOTSUPP;
    /* 32x32, leftmost pixel in bit 31 -> the X cursor bitmaps (64x64):
     * source and mask, leftmost pixel in each byte's least significant bit;
     * mask 1 is opaque, source 1 selects the foreground. */
    memset(d->source, 0, sizeof(d->source));
    memset(d->mask, 0, sizeof(d->mask));
    for (unsigned y = 0; y < 32; y++) for (unsigned b = 0; b < 4; b++) {
        d->source[y * 8 + b] = reverse((uint8_t)(c->image[y] >> (24 - 8 * b)));
        d->mask[y * 8 + b] = reverse((uint8_t)(c->mask[y] >> (24 - 8 * b)));
    }
    int e = m64_port_cursor_image(d->port, d->source, d->mask);
    if (!e) e = m64_port_cursor_colors(d->port, rgb888(d, c->background), rgb888(d, c->foreground));
    d->shape = !e;
    return e;
}
int m64ddx_cursor_move(struct m64ddx *d, int32_t x, int32_t y)
{
    if (!d || !d->port || !d->screen) return -EIO;
    if (!(m64ddx_capabilities(d) & 2)) return -EOPNOTSUPP;
    if (!d->shape) return -EINVAL;
    if (x < -63 || y < -63 || x > 2047 || y > 2047) return -EOPNOTSUPP;
    return m64_port_cursor_move(d->port, x, y);
}
int m64ddx_cursor_show(struct m64ddx *d, bool show)
{
    if (!d || !d->port || !d->screen) return show ? -EIO : 0;
    if (!(m64ddx_capabilities(d) & 2)) return show ? -EOPNOTSUPP : 0;
    if (show && !d->shape) return -EINVAL;
    return m64_port_cursor_show(d->port, show);
}
int m64ddx_dpms(struct m64ddx *d, int mode) { return d && d->port && d->screen ? m64_port_dpms(d->port, mode) : -EIO; }
int m64ddx_dri_sync(struct m64ddx *d) { return d && d->port && d->screen ? m64_port_dri_sync(d->port) : -EIO; }

bool m64ddx_app_mode(uint16_t device, unsigned width, unsigned height, unsigned bpp, unsigned pitch,
                     uint32_t vram_bytes, struct xddx_layout *l, struct xddx_mode *m)
{
    if ((bpp != 8 && bpp != 16) || !pitch || pitch % (bpp / 8)) return false;
    *l = (struct xddx_layout){bpp, bpp, pitch / (bpp / 8)};
    *m = (struct xddx_mode){width, height, 0};
    return !m64_port_mode_valid(device, l, m, vram_bytes / 1024);
}
/* fx-m64true: a desktop mode the driver sets itself because the video BIOS
 * lists none at that depth (Armada E500: no 32 bpp VBE mode). Depth 16
 * (5-6-5) or depth 24 at 32 bits per pixel, the X server's DefaultDepth 24
 * with DefaultFbBpp 32: ATIMach64Calculate programs CRTC_PIX_WIDTH 32BPP
 * (atimach64.c 795-797) and the panel expansion of ATIModeCalculate
 * (atimode.c 566-664), exactly as for an X server started at that depth. */
bool m64ddx_desktop_mode(uint16_t device, unsigned width, unsigned height, unsigned bpp, unsigned pitch,
                         uint32_t vram_bytes, struct xddx_layout *l, struct xddx_mode *m)
{
    if ((bpp != 16 && bpp != 32) || !pitch || pitch % (bpp / 8)) return false;
    *l = (struct xddx_layout){bpp, bpp == 32 ? 24u : 16u, pitch / (bpp / 8)};
    *m = (struct xddx_mode){width, height, 0};
    return !m64_port_mode_valid(device, l, m, vram_bytes / 1024);
}
int m64ddx_lease_begin(struct m64ddx *d, const struct xddx_pci *pci, unsigned width, unsigned height,
                       unsigned bpp, unsigned pitch, uint32_t vram_bytes, bool cursor_page)
{
    struct xddx_layout l;
    struct xddx_mode m;
    if (!d || !pci || !d->services || d->screen) return -EBUSY;
    if (!m64ddx_device(pci->vendor, pci->device)) return -ENODEV;
    if (!m64ddx_app_mode(pci->device, width, height, bpp, pitch, vram_bytes, &l, &m) &&
        !m64ddx_desktop_mode(pci->device, width, height, bpp, pitch, vram_bytes, &l, &m)) return -EOPNOTSUPP;
    int e = opened(d, pci, cursor_page);
    if (e) return e;
    /* An explicit mode change: the driver programs the application's mode
     * (on a panel, stretched by ATIMach64Calculate); LeaveVT gives back the
     * firmware state its ScreenInit saved. */
    e = m64_port_enter(d->port, &l, &m);
    if (!e) {
        struct m64_info info;
        m64_port_info(d->port, &info);
        if (info.width != width || info.height != height || info.bpp != bpp || info.pitch_bytes != pitch) {
            (void)m64_port_leave(d->port);
            return -EOPNOTSUPP;
        }
        d->lease = true;
    }
    return e;
}
int m64ddx_lease_end(struct m64ddx *d)
{
    if (!d || !d->port) return 0;
    d->lease = false; d->screen = false; d->shape = false;
    return m64_port_leave(d->port);
}

int m64ddx_resident_rows(struct m64ddx *d,uint32_t first,uint32_t end)
{
    if(!d || !d->screen || !d->port)return -EOPNOTSUPP;
    int e=m64_port_resident_rows(d->port,end);
    if(!e){d->resident_first=first;d->resident_end=end;}
    return e;
}
int m64ddx_adjust_frame(struct m64ddx *d,uint32_t row)
{ return d && d->screen && d->port?m64_port_adjust_frame(d->port,row):-EOPNOTSUPP; }
int m64ddx_wait_vblank(struct m64ddx *d)
{ return d && d->screen && d->port?m64_port_wait_vblank(d->port):-EOPNOTSUPP; }
