/* Bounded classic Windows DIB layouts and RLE input. SPDX-License-Identifier: MIT */
#ifndef DESK_DIBPARSE_H
#define DESK_DIBPARSE_H
#include <stdint.h>

/* Private implementation shared by native clients and the Win32 facades. */
struct dib_layout {
    uint32_t width, height, bpp, top_down, compression, image_bytes;
    uint32_t header, table, colors, entry, offset, pitch, size, masks[3];
};
static inline uint32_t dib_u16(const uint8_t *p)
{ return p[0] | (uint32_t)p[1] << 8; }
static inline uint32_t dib_u32(const uint8_t *p)
{ return dib_u16(p) | dib_u16(p + 2) << 16; }
static inline int dib_layout_read(const void *data, uint32_t n, unsigned pal_words,
                                  struct dib_layout *d)
{
    const uint8_t *b = data;
    if (!b || n < 4 || pal_words > 1) return 0;
    *d = (struct dib_layout){0};
    d->header = dib_u32(b);
    if ((d->header != 12 && d->header != 40 && d->header != 52 &&
         d->header != 56 && d->header != 108 && d->header != 124) || d->header > n)
        return 0;
    unsigned planes;
    if (d->header == 12) {
        d->width = dib_u16(b + 4); d->height = dib_u16(b + 6);
        planes = dib_u16(b + 8); d->bpp = dib_u16(b + 10);
        if (d->bpp != 1 && d->bpp != 4 && d->bpp != 8 && d->bpp != 24) return 0;
    } else {
        int32_t w = (int32_t)dib_u32(b + 4), h = (int32_t)dib_u32(b + 8);
        if (w <= 0 || !h || h < -8192 || h > 8192) return 0;
        d->width = (uint32_t)w; d->height = h < 0 ? (uint32_t)-h : (uint32_t)h;
        d->top_down = h < 0; planes = dib_u16(b + 12); d->bpp = dib_u16(b + 14);
        d->compression = dib_u32(b + 16); d->image_bytes = dib_u32(b + 20);
        d->colors = dib_u32(b + 32);
    }
    if (planes != 1 || !d->width || !d->height || d->width > 8192 || d->height > 8192 ||
        (d->bpp != 1 && d->bpp != 4 && d->bpp != 8 && d->bpp != 16 && d->bpp != 24 && d->bpp != 32) ||
        d->compression > 3 ||
        (d->compression == 1 && (d->bpp != 8 || d->top_down)) ||
        (d->compression == 2 && (d->bpp != 4 || d->top_down)) ||
        (d->compression == 3 && d->bpp != 16 && d->bpp != 32)) return 0;
    d->table = d->header;
    d->masks[0] = d->bpp == 16 ? 0x7c00 : 0xff0000;
    d->masks[1] = d->bpp == 16 ? 0x3e0 : 0xff00;
    d->masks[2] = d->bpp == 16 ? 31 : 255;
    if (d->compression == 3) {
        if (d->header == 40) { if (n < 52) return 0; d->table += 12; }
        uint32_t used = 0;
        for (unsigned i = 0; i < 3; i++) {
            uint32_t m = d->masks[i] = dib_u32(b + 40 + i * 4);
            if (!m || (m & used) || (d->bpp == 16 && m > 65535)) return 0;
            used |= m;
            while (!(m & 1)) m >>= 1;
            if (m & (m + 1)) return 0;
        }
    }
    if (d->bpp <= 8) {
        if (!d->colors) d->colors = 1u << d->bpp;
        if (d->colors > (1u << d->bpp)) return 0;
    }
    d->entry = pal_words ? 2 : d->header == 12 ? 3 : 4;
    if (d->colors > (n - d->table) / d->entry) return 0;
    d->offset = d->table + d->colors * d->entry;
    d->pitch = ((d->width * d->bpp + 31) / 32) * 4;
    d->size = d->pitch * d->height;
    return 1;
}
static inline uint32_t dib_palette_rgb(const uint8_t *b, const struct dib_layout *d, unsigned i)
{
    const uint8_t *p = b + d->table + i * d->entry;
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16;
}
static inline unsigned dib_index(const uint8_t *row, unsigned bpp, unsigned x)
{
    return bpp == 8 ? row[x] : bpp == 4 ? (row[x / 2] >> (x & 1 ? 0 : 4)) & 15
                                                    : (row[x / 8] >> (7 - (x & 7))) & 1;
}
static inline unsigned dib_component(uint32_t v, uint32_t m)
{
    while (!(m & 1)) { m >>= 1; v >>= 1; }
    v &= m;
    if (m == 31) return (v << 3) | (v >> 2);
    if (m == 63) return (v << 2) | (v >> 4);
    return (unsigned)((uint64_t)v * 255 / m);
}
static inline uint32_t dib_rgb(const uint8_t *header, const struct dib_layout *d,
                               const uint8_t *row, unsigned x)
{
    if (d->bpp <= 8) return dib_palette_rgb(header, d, dib_index(row, d->bpp, x));
    const uint8_t *p = row + x * (d->bpp / 8);
    uint32_t v = d->bpp == 16 ? dib_u16(p) : p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16;
    if (d->bpp == 32) v |= (uint32_t)p[3] << 24;
    return dib_component(v, d->masks[0]) << 16 | dib_component(v, d->masks[1]) << 8 |
           dib_component(v, d->masks[2]);
}
/* Also used as a validation pass with dst == NULL. No read exceeds n, no
 * write exceeds size. Optional coverage is a packed 1-bpp bottom-up image,
 * pitch (width+7)/8. Materialized holes keep palette index zero; transfers
 * use coverage to preserve holes without masking explicit index-zero runs. */
static inline int dib_rle_covered(const struct dib_layout *d, const uint8_t *b, uint32_t n,
                                   uint8_t *dst, uint8_t *coverage)
{
    if (!b || (d->compression != 1 && d->compression != 2) || !n) return 0;
    if (d->image_bytes) { if (d->image_bytes > n) return 0; n = d->image_bytes; }
    if (dst) for (uint32_t i = 0; i < d->size; i++) dst[i] = 0;
    uint32_t coverage_pitch = (d->width + 7) / 8;
    if (coverage) for (uint32_t i = 0; i < coverage_pitch * d->height; i++) coverage[i] = 0;
    uint32_t at = 0, x = 0, y = 0;
    while (n - at >= 2) {
        unsigned count = b[at++], v = b[at++];
        if (!count) {
            if (v == 1) return 1;
            if (v == 0) { if (y >= d->height) return 0; x = 0; y++; continue; }
            if (v == 2) {
                if (n - at < 2 || y >= d->height || b[at] > d->width - x ||
                    b[at + 1] >= d->height - y) return 0;
                x += b[at++]; y += b[at++]; continue;
            }
            count = v;
        }
        if (y >= d->height || count > d->width - x) return 0;
        unsigned bytes = d->bpp == 8 ? count : (count + 1) / 2;
        unsigned padded = (bytes + 1) & ~1u;
        int absolute = b[at - 2] == 0;
        if (absolute && padded > n - at) return 0;
        for (unsigned k = 0; k < count; k++) {
            unsigned index = absolute ? dib_index(b + at, d->bpp, k)
                           : d->bpp == 8 ? v : (v >> (k & 1 ? 0 : 4)) & 15;
            if (index >= d->colors) return 0;
            if (coverage) coverage[y * coverage_pitch + (x + k) / 8] |= (uint8_t)(0x80u >> ((x + k) & 7));
            if (dst) {
                uint8_t *p = dst + y * d->pitch;
                if (d->bpp == 8) p[x + k] = (uint8_t)index;
                else p[(x + k) / 2] |= (uint8_t)(index << ((x + k) & 1 ? 0 : 4));
            }
        }
        x += count;
        if (absolute) at += padded;
    }
    return 0; /* EOB is mandatory, including after the last EOL. */
}
static inline int dib_rle(const struct dib_layout *d, const uint8_t *b, uint32_t n, uint8_t *dst)
{ return dib_rle_covered(d, b, n, dst, 0); }
static inline int dib_pixels_valid(const struct dib_layout *d, const uint8_t *bits, uint32_t n)
{
    if (d->compression == 1 || d->compression == 2) return dib_rle(d, bits, n, 0);
    if (d->size > n) return 0;
    if (d->bpp <= 8) for (unsigned y = 0; y < d->height; y++)
        for (unsigned x = 0; x < d->width; x++)
            if (dib_index(bits + y * d->pitch, d->bpp, x) >= d->colors) return 0;
    return 1;
}
#endif
