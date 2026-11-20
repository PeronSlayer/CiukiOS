/* fx-gamecursor2: the software pointer over a leased screen, pure pixels.
 *
 * Windows 98 shows the system pointer over an exclusive full-screen program
 * through the display driver: the hardware cursor when the chip has one
 * that can show the shape, otherwise the DIB engine's software cursor
 * (Windows 95/98 DDK, display minidrivers, "Cursor Support"; DIB_SetCursorExt,
 * DIB_MoveCursorExt, DIB_CheckCursorExt). A software cursor keeps the screen
 * pixels it covers ("save-under"), draws the shape over them and puts them
 * back before anything else writes that part of the screen ("exclusion",
 * Windows 3.1 DDK display drivers: MoveCursor, CheckCursor, and the
 * BeginAccess/EndAccess exclusion of the DIB engine). fbdev.c owns the
 * state and the locking; this header has no locking and no globals: one
 * page's save-under, the draw, the restore and the colour arithmetic, so the
 * host tests run the same code.
 *
 * Shapes are at most 32x32 (GetSystemMetrics SM_CXCURSOR/SM_CYCURSOR on
 * Windows 98), straight-alpha ARGB as the desktop's own pointer images
 * (desk_pointer_image, drawn by compositor.c cursor_draw). A two-colour (mono) shape becomes opaque
 * foreground/background pixels. On an indexed (8 bpp palettised) lease the
 * screen's pixels are the program's palette indices: the pixel under the
 * pointer is read through the program's palette and the result is the
 * nearest entry of that palette (the DAC shows nothing else).
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_LEASE_CURSOR_CORE_H
#define CIUKI_LEASE_CURSOR_CORE_H
#include <stdbool.h>
#include <stdint.h>

#define LCUR_MAX 32u
struct lcur_format {
    unsigned bytes;                      /* 1, 2 or 4 bytes per pixel */
    unsigned red_size, red_pos, green_size, green_pos, blue_size, blue_pos;
    const uint32_t *palette;             /* 256 0xRRGGBB entries: an indexed lease; else NULL */
};
struct lcur_page {
    volatile uint8_t *base;              /* pixel (0, first) of the page (CPU view) */
    uint32_t pitch, width, height;
    uint32_t first, rows;                /* the rows base maps: [first, first+rows) */
};
struct lcur_saved {
    bool drawn;
    int32_t x, y;                        /* the drawn top-left, unclipped */
    uint32_t serial;                     /* shape (and palette) serial drawn */
    uint32_t cx, cy, cw, ch;             /* the covered rectangle on the page */
    uint8_t under[LCUR_MAX * LCUR_MAX * 4];
};

static inline uint32_t lcur_expand(uint32_t v, unsigned size)
{
    if (!size || size > 8) return 0;
    uint32_t mask = (1u << size) - 1u;
    return ((v & mask) * 255u + mask / 2u) / mask;
}
static inline uint32_t lcur_rgb(const struct lcur_format *f, uint32_t pixel)
{
    if (f->palette) return f->palette[pixel & 255u] & 0xffffffu;
    return lcur_expand(pixel >> f->red_pos, f->red_size) << 16 |
           lcur_expand(pixel >> f->green_pos, f->green_size) << 8 |
           lcur_expand(pixel >> f->blue_pos, f->blue_size);
}
/* The palette entry nearest to rgb (squared distance, the lowest index on a
 * tie): the colour the DAC can show for it. */
static inline uint32_t lcur_nearest(const uint32_t *palette, uint32_t rgb)
{
    uint32_t best = 0, distance = UINT32_MAX;
    for (uint32_t i = 0; i < 256u && distance; i++) {
        int32_t r = (int32_t)((palette[i] >> 16) & 255u) - (int32_t)((rgb >> 16) & 255u);
        int32_t g = (int32_t)((palette[i] >> 8) & 255u) - (int32_t)((rgb >> 8) & 255u);
        int32_t b = (int32_t)(palette[i] & 255u) - (int32_t)(rgb & 255u);
        uint32_t d = (uint32_t)(r * r + g * g + b * b);
        if (d < distance) { distance = d; best = i; }
    }
    return best;
}
static inline uint32_t lcur_pack(const struct lcur_format *f, uint32_t rgb)
{
    if (f->palette) return lcur_nearest(f->palette, rgb);
    if (!f->red_size || !f->green_size || !f->blue_size || f->red_size > 8 || f->green_size > 8 || f->blue_size > 8)
        return 0;
    return (((rgb >> 16) & 255u) >> (8u - f->red_size)) << f->red_pos |
           (((rgb >> 8) & 255u) >> (8u - f->green_size)) << f->green_pos |
           ((rgb & 255u) >> (8u - f->blue_size)) << f->blue_pos;
}
/* A straight-alpha source over the screen pixel, rounded as the desktop's
 * own software pointer blends it (apps/desktop/compositor.c cursor_draw). */
static inline uint32_t lcur_compose(const struct lcur_format *f, uint32_t under, uint32_t argb)
{
    unsigned a = argb >> 24;
    if (!a) return under;
    if (a == 255u) return lcur_pack(f, argb & 0xffffffu);
    uint32_t rgb = lcur_rgb(f, under), out = 0;
    for (unsigned i = 0; i < 24; i += 8)
        out |= ((((argb >> i) & 255u) * a + ((rgb >> i) & 255u) * (255u - a) + 127u) / 255u) << i;
    return lcur_pack(f, out);
}
static inline uint32_t lcur_load(const volatile uint8_t *p, unsigned bytes)
{
    if (bytes == 1) return p[0];
    if (bytes == 2) return (uint32_t)p[0] | (uint32_t)p[1] << 8;
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static inline void lcur_store(volatile uint8_t *p, unsigned bytes, uint32_t v)
{
    p[0] = (uint8_t)v;
    if (bytes >= 2) p[1] = (uint8_t)(v >> 8);
    if (bytes == 4) { p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
}
/* The page rectangle a w x h shape at (x, y) covers; false when none. */
static inline bool lcur_clip(const struct lcur_page *p, int32_t x, int32_t y, uint32_t w, uint32_t h,
                             uint32_t *cx, uint32_t *cy, uint32_t *cw, uint32_t *ch)
{
    int64_t l = x, t = y, r = (int64_t)x + w, b = (int64_t)y + h;
    if (l < 0) l = 0;
    if (t < 0) t = 0;
    if (r > p->width) r = p->width;
    if (b > p->height) b = p->height;
    if (l >= r || t >= b) return false;
    *cx = (uint32_t)l; *cy = (uint32_t)t; *cw = (uint32_t)(r - l); *ch = (uint32_t)(b - t);
    return true;
}
static inline bool lcur_overlaps(const struct lcur_saved *s, int64_t x, int64_t y, int64_t w, int64_t h)
{
    return s->drawn && s->cw && x < (int64_t)s->cx + s->cw && (int64_t)s->cx < x + w &&
           y < (int64_t)s->cy + s->ch && (int64_t)s->cy < y + h;
}
/* Put the saved pixels back; the page shows what was under the pointer. */
static inline bool lcur_mapped(const struct lcur_page *p, uint32_t y, uint32_t rows)
{
    return p->base && y >= p->first && rows <= p->rows && y - p->first <= p->rows - rows;
}
static inline void lcur_restore(const struct lcur_format *f, const struct lcur_page *p, struct lcur_saved *s)
{
    if (!s->drawn) return;
    if (s->ch && !lcur_mapped(p, s->cy, s->ch)) return;   /* the caller maps the covered rows */
    for (uint32_t j = 0; j < s->ch; j++) {
        volatile uint8_t *row = p->base + (s->cy + j - p->first) * p->pitch + s->cx * f->bytes;
        const uint8_t *src = s->under + (j * LCUR_MAX) * f->bytes;
        for (uint32_t i = 0; i < s->cw * f->bytes; i++) row[i] = src[i];
    }
    s->drawn = false;
}
/* Save the pixels under the shape, then draw it. argb holds w x h pixels,
 * w and h at most LCUR_MAX; the caller restored any earlier drawing. */
static inline void lcur_draw(const struct lcur_format *f, const struct lcur_page *p, const uint32_t *argb,
                             uint32_t w, uint32_t h, int32_t x, int32_t y, uint32_t serial, struct lcur_saved *s)
{
    s->drawn = false;
    if (!argb || !w || !h || w > LCUR_MAX || h > LCUR_MAX) return;
    s->x = x; s->y = y; s->serial = serial;
    if (!lcur_clip(p, x, y, w, h, &s->cx, &s->cy, &s->cw, &s->ch)) {
        s->cw = s->ch = 0; s->drawn = true;   /* off screen: nothing covered, still current */
        return;
    }
    if (!lcur_mapped(p, s->cy, s->ch)) { s->cw = s->ch = 0; return; }
    /* A tiny cache: a shape has few colours, the palette search is 256 steps. */
    uint32_t key[4] = {0}, value[4] = {0}; bool used[4] = {0}; unsigned next = 0;
    for (uint32_t j = 0; j < s->ch; j++) {
        volatile uint8_t *row = p->base + (s->cy + j - p->first) * p->pitch + s->cx * f->bytes;
        uint8_t *saved = s->under + (j * LCUR_MAX) * f->bytes;
        for (uint32_t i = 0; i < s->cw * f->bytes; i++) saved[i] = row[i];
        const uint32_t *src = argb + (uint32_t)((int64_t)s->cy + j - y) * w + (uint32_t)((int64_t)s->cx - x);
        for (uint32_t i = 0; i < s->cw; i++) {
            uint32_t a = src[i] >> 24;
            if (!a) continue;
            uint32_t under = lcur_load(row + i * f->bytes, f->bytes), v;
            if (f->palette && a == 255u) {
                unsigned k = 0;
                while (k < 4 && !(used[k] && key[k] == src[i])) k++;
                if (k == 4) { k = next++ & 3u; key[k] = src[i]; value[k] = lcur_pack(f, src[i] & 0xffffffu); used[k] = true; }
                v = value[k];
            } else v = lcur_compose(f, under, src[i]);
            lcur_store(row + i * f->bytes, f->bytes, v);
        }
    }
    s->drawn = true;
}
/* A screen read never sees the software pointer (the DIB engine excludes it
 * for reads too): rows [first, first+rows) of a packed copy, row_bytes apart,
 * get the saved pixels back. */
static inline void lcur_patch(const struct lcur_format *f, const struct lcur_saved *s, uint8_t *rows,
                              uint32_t row_bytes, uint32_t first, uint32_t count)
{
    if (!s->drawn || !s->cw) return;
    for (uint32_t j = 0; j < s->ch; j++) {
        uint32_t y = s->cy + j;
        if (y < first || y >= first + count) continue;
        uint8_t *dst = rows + (size_t)(y - first) * row_bytes + s->cx * f->bytes;
        const uint8_t *src = s->under + (j * LCUR_MAX) * f->bytes;
        for (uint32_t i = 0; i < s->cw * f->bytes; i++) dst[i] = src[i];
    }
}
/* The two-colour shape (accel_cursor: mask selects opaque, image the
 * foreground; left pixel in bit 31) as opaque ARGB. */
static inline void lcur_from_mono(const uint32_t mask[32], const uint32_t image[32], uint32_t fg, uint32_t bg,
                                  uint32_t out[LCUR_MAX * LCUR_MAX])
{
    for (unsigned y = 0; y < 32; y++)
        for (unsigned x = 0; x < 32; x++) {
            uint32_t bit = 0x80000000u >> x;
            out[y * LCUR_MAX + x] = !(mask[y] & bit) ? 0 : 0xff000000u | ((image[y] & bit) ? fg : bg);
        }
}
#endif
