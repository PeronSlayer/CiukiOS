/* SPDX-License-Identifier: MIT
 * CiukPaint's original BMP8 format plus stb PNG/BMP24. Files are replaced
 * only after all writes and close succeed; decode builds a separate image. */
#include "io.h"
#include "../../third_party/stb/stb_image.h"
#include "../../third_party/stb/stb_image_write.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "../libdeskui/publish.h"

static int dimensions(int w, int h)
{ return w > 0 && h > 0 && w <= PAINT_MAX_AXIS && h <= PAINT_MAX_AXIS && (unsigned)w * (unsigned)h <= PAINT_MAX_PIXELS; }
static void put16(uint8_t *p, unsigned n) { p[0] = (uint8_t)n; p[1] = (uint8_t)(n >> 8); }
static void put32(uint8_t *p, uint32_t n) { put16(p, n); put16(p + 2, n >> 16); }
static uint32_t get32(const uint8_t *p)
{ return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

int paint_read_image(const char *path, struct paint_image *out)
{
    FILE *f = fopen(path, "rb");
    if (!f) return -errno;
    int r = -EINVAL, w, h, comp;
    if (fseek(f, 0, SEEK_END)) { fclose(f); return -EIO; }
    long length = ftell(f);
    if (length <= 0 || length > 32 * 1024 * 1024) { fclose(f); return -EFBIG; }
    rewind(f);
    uint8_t *data = malloc((size_t)length);
    if (!data) { fclose(f); return -ENOMEM; }
    size_t read = fread(data, 1, (size_t)length, f);
    int failed = ferror(f); if (fclose(f)) failed = 1;
    if (failed || read != (size_t)length) { free(data); return -EIO; }
    if (!stbi_info_from_memory(data, (int)length, &w, &h, &comp)) goto done;
    /* stb's BMP info reports the signed DIB height, while its decoder
     * normalizes top-down images. Normalize before the allocation gate. */
    if (data[0] == 'B' && data[1] == 'M' && h < 0) {
        if (h < -PAINT_MAX_AXIS) { r = -EFBIG; goto done; }
        h = -h;
    }
    if (!dimensions(w, h)) { r = -EFBIG; goto done; }
    if (length >= 54 && data[0] == 'B' && data[1] == 'M' && get32(data + 14) >= 40) {
        unsigned bits = data[28] | (unsigned)data[29] << 8;
        uint64_t stride = (((uint64_t)(unsigned)w * bits + 31) / 32) * 4;
        /* stb's memory stream substitutes zeroes for missing bytes. Reject
         * a truncated bitmap instead of turning unread pixels black. */
        if ((uint64_t)get32(data + 10) + stride * (unsigned)h > (uint64_t)length) goto done;
    }
    uint8_t *rgba = stbi_load_from_memory(data, (int)length, &w, &h, &comp, 4);
    if (!rgba) goto done;
    size_t n = (size_t)w * (size_t)h;
    uint32_t *pixels = malloc(n * sizeof(*pixels));
    if (!pixels) { stbi_image_free(rgba); r = -ENOMEM; goto done; }
    int bitmap = length >= 2 && data[0] == 'B' && data[1] == 'M';
    for (size_t i = 0; i < n; i++) {
        unsigned a = bitmap ? 255 : rgba[i * 4 + 3]; /* legacy BMP ignores alpha */
        int red = (int)((rgba[i * 4] * a + 255 * (255 - a) + 127) / 255);
        int green = (int)((rgba[i * 4 + 1] * a + 255 * (255 - a) + 127) / 255);
        int blue = (int)((rgba[i * 4 + 2] * a + 255 * (255 - a) + 127) / 255);
        pixels[i] = (uint32_t)red << 16 | (uint32_t)green << 8 | (uint32_t)blue;
    }
    stbi_image_free(rgba);
    *out = (struct paint_image){w, h, pixels}; r = 0;
done:
    free(data); return r;
}


struct writer { FILE *file; int failed; };
static void write_bytes(void *arg, void *data, int n)
{
    struct writer *w = arg;
    if (n < 0 || (!w->failed && fwrite(data, 1, (size_t)n, w->file) != (size_t)n)) w->failed = 1;
}
/* Exact adaptive table up to 256 colors. Larger images use a bounded RGB332
 * table. This staging never mutates the editable picture or its swatches. */
struct indexed_image { int w, h; uint8_t *pixels; uint32_t colors[256]; };
static int index_image(const struct paint_image *src, struct indexed_image *dst)
{
    size_t n = (size_t)src->w * (size_t)src->h;
    *dst = (struct indexed_image){.w=src->w, .h=src->h};
    dst->pixels = malloc(n);
    if (!dst->pixels) return -ENOMEM;
    uint16_t slots[1024] = {0};
    unsigned count = 0;
    for (size_t i = 0; i < n; i++) {
        unsigned slot = (src->pixels[i] * 2654435761u) >> 22;
        while (slots[slot] && dst->colors[slots[slot]-1] != src->pixels[i]) slot = (slot+1)&1023;
        if (!slots[slot] && count == 256) {
            for (unsigned j = 0; j < 256; j++)
                dst->colors[j] = ((j >> 5) * 255 / 7) << 16 | (((j >> 2) & 7) * 255 / 7) << 8 | (j & 3) * 255 / 3;
            for (size_t j = 0; j < n; j++) {
                uint32_t rgb = src->pixels[j];
                dst->pixels[j] = (uint8_t)((rgb >> 16 & 0xe0) | (rgb >> 11 & 0x1c) | (rgb >> 6 & 3));
            }
            return 0;
        }
        if (!slots[slot]) { dst->colors[count] = src->pixels[i]; slots[slot] = (uint16_t)++count; }
        dst->pixels[i] = (uint8_t)(slots[slot]-1);
    }
    return 0;
}
static int write_bmp8(struct writer *wr, const struct indexed_image *im)
{
    uint8_t used[256] = {0}, map[256] = {0}, header[54] = {0};
    size_t n = (size_t)im->w * (size_t)im->h;
    for (size_t i = 0; i < n; i++) {
        used[im->pixels[i]] = 1;
    }
    unsigned colors = 0;
    for (int i = 0; i < 256; i++) if (used[i]) map[i] = (uint8_t)colors++;
    unsigned stride = ((unsigned)im->w + 3) & ~3u, off = 54 + colors * 4;
    header[0] = 'B'; header[1] = 'M';
    put32(header + 2, off + stride * (unsigned)im->h); put32(header + 10, off);
    put32(header + 14, 40); put32(header + 18, (unsigned)im->w); put32(header + 22, (unsigned)im->h);
    put16(header + 26, 1); put16(header + 28, 8); put32(header + 34, stride * (unsigned)im->h);
    put32(header + 38, 2835); put32(header + 42, 2835); put32(header + 46, colors); put32(header + 50, colors);
    write_bytes(wr, header, sizeof(header));
    for (int i = 0; i < 256; i++) if (used[i]) {
        uint8_t entry[4] = {(uint8_t)im->colors[i], (uint8_t)(im->colors[i] >> 8), (uint8_t)(im->colors[i] >> 16), 0};
        write_bytes(wr, entry, sizeof(entry));
    }
    uint8_t *row = calloc(stride, 1);
    if (!row) return -ENOMEM;
    for (int y = im->h - 1; y >= 0 && !wr->failed; y--) {
        for (int x = 0; x < im->w; x++) row[x] = map[im->pixels[(size_t)y * (size_t)im->w + (size_t)x]];
        write_bytes(wr, row, (int)stride);
    }
    free(row); return wr->failed ? -EIO : 0;
}

/* GIF89a, one global colour table of the indices the picture uses, one LZW-compressed frame. */
struct gif_bits { struct writer *wr; uint8_t block[255]; unsigned used; uint32_t accum; unsigned bits; };
static void gif_flush(struct gif_bits *g)
{
    if (!g->used) return;
    uint8_t length = (uint8_t)g->used;
    write_bytes(g->wr, &length, 1); write_bytes(g->wr, g->block, (int)g->used); g->used = 0;
}
static void gif_emit(struct gif_bits *g, unsigned code, unsigned size)
{
    g->accum |= (uint32_t)code << g->bits; g->bits += size;
    while (g->bits >= 8) {
        g->block[g->used++] = (uint8_t)g->accum; g->accum >>= 8; g->bits -= 8;
        if (g->used == sizeof(g->block)) gif_flush(g);
    }
}
#define GIF_HASH 8209u
static int write_gif(struct writer *wr, const struct indexed_image *im)
{
    uint8_t used[256] = {0}, map[256] = {0};
    size_t n = (size_t)im->w * (size_t)im->h;
    for (size_t i = 0; i < n; i++) { used[im->pixels[i]] = 1; }
    unsigned colors = 0;
    for (int i = 0; i < 256; i++) if (used[i]) map[i] = (uint8_t)colors++;
    unsigned table_bits = 1;
    while ((1u << table_bits) < colors) table_bits++;
    uint8_t header[13] = {'G', 'I', 'F', '8', '9', 'a'};
    put16(header + 6, (unsigned)im->w); put16(header + 8, (unsigned)im->h);
    header[10] = (uint8_t)(0x80 | (7 << 4) | (table_bits - 1));
    write_bytes(wr, header, sizeof(header));
    for (int i = 0; i < 256; i++) if (used[i]) {
        uint8_t rgb[3] = {(uint8_t)(im->colors[i] >> 16), (uint8_t)(im->colors[i] >> 8), (uint8_t)im->colors[i]};
        write_bytes(wr, rgb, 3);
    }
    for (unsigned pad = colors; pad < (1u << table_bits); pad++) { uint8_t rgb[3] = {0, 0, 0}; write_bytes(wr, rgb, 3); }
    uint8_t descriptor[10] = {0x2c}; put16(descriptor + 5, (unsigned)im->w); put16(descriptor + 7, (unsigned)im->h);
    write_bytes(wr, descriptor, sizeof(descriptor));
    unsigned min_size = table_bits < 2 ? 2 : table_bits;
    uint8_t first = (uint8_t)min_size; write_bytes(wr, &first, 1);
    uint32_t *keys = malloc(GIF_HASH * sizeof(*keys)); uint16_t *codes = malloc(GIF_HASH * sizeof(*codes));
    if (!keys || !codes) { free(keys); free(codes); return -ENOMEM; }
    struct gif_bits g = {wr, {0}, 0, 0, 0};
    unsigned clear = 1u << min_size, end = clear + 1, next = end + 1, size = min_size + 1;
    memset(keys, 0xff, GIF_HASH * sizeof(*keys));
    gif_emit(&g, clear, size);
    unsigned prefix = map[im->pixels[0]];
    for (size_t i = 1; i < n; i++) {
        unsigned c = map[im->pixels[i]]; uint32_t key = (uint32_t)prefix << 8 | c;
        unsigned slot = (key * 2654435761u) % GIF_HASH;
        while (keys[slot] != 0xffffffffu && keys[slot] != key) slot = (slot + 1) % GIF_HASH;
        if (keys[slot] == key) { prefix = codes[slot]; continue; }
        gif_emit(&g, prefix, size);
        if (next < 4096) {
            keys[slot] = key; codes[slot] = (uint16_t)next;
            if (next == (1u << size)) size++;
            next++;
        } else {                               /* the table is full: start over */
            gif_emit(&g, clear, size);
            memset(keys, 0xff, GIF_HASH * sizeof(*keys));
            next = end + 1; size = min_size + 1;
        }
        prefix = c;
    }
    gif_emit(&g, prefix, size); gif_emit(&g, end, size);
    if (g.bits) gif_emit(&g, 0, 8 - g.bits);
    gif_flush(&g);
    uint8_t trailer[2] = {0, 0x3b}; write_bytes(wr, trailer, 2);
    free(keys); free(codes);
    return wr->failed ? -EIO : 0;
}

int paint_write_image(const char *path, enum paint_format format, const struct paint_image *im)
{ return paint_write_image_quality(path,format,im,PAINT_JPEG_DEFAULT_QUALITY); }

int paint_write_image_quality(const char *path, enum paint_format format, const struct paint_image *im, int quality)
{
    if (!im || !path || !dimensions(im->w, im->h) || !im->pixels || format < PAINT_BMP8 || format > PAINT_JPEG ||
        (format == PAINT_JPEG && (quality < 1 || quality > 100))) return -EINVAL;
    for (size_t i = 0; i < (size_t)im->w * (size_t)im->h; i++)
        if (im->pixels[i] > 0xffffffu) return -EINVAL;
    char temp[PAINT_PATH_MAX]; static unsigned serial;
    int fd = -1;
    for (int i = 0; i < 32; i++) {
        int n = snprintf(temp, sizeof(temp), "%s.paint-%u.tmp", path, ++serial);
        if (n < 0 || (size_t)n >= sizeof(temp)) return -ENAMETOOLONG;
        fd = open(temp, O_WRONLY | O_CREAT | O_EXCL, 0666);
        if (fd >= 0) break;
        if (errno != EEXIST) return -errno;
    }
    if (fd < 0) return -EEXIST;
    FILE *f = fdopen(fd, "wb");
    if (!f) { int r = -errno; close(fd); unlink(temp); return r; }
    struct writer wr = {f, 0}; int r = 0;
    if (format == PAINT_BMP8 || format == PAINT_GIF) {
        struct indexed_image indexed;
        r = index_image(im, &indexed);
        if (!r) r = format == PAINT_BMP8 ? write_bmp8(&wr, &indexed) : write_gif(&wr, &indexed);
        free(indexed.pixels);
    }
    else {
        size_t n = (size_t)im->w * (size_t)im->h;
        uint8_t *rgb = malloc(n * 3);
        if (!rgb) r = -ENOMEM;
        else {
            for (size_t i = 0; i < n; i++) {
                uint32_t c = im->pixels[i];
                rgb[i * 3] = (uint8_t)(c >> 16);
                rgb[i * 3 + 1] = (uint8_t)(c >> 8);
                rgb[i * 3 + 2] = (uint8_t)c;
            }
            if (!r && !(format == PAINT_PNG ? stbi_write_png_to_func(write_bytes, &wr, im->w, im->h, 3, rgb, im->w * 3) :
                        format == PAINT_JPEG ? stbi_write_jpg_to_func(write_bytes, &wr, im->w, im->h, 3, rgb, quality) :
                                            stbi_write_bmp_to_func(write_bytes, &wr, im->w, im->h, 3, rgb))) r = -ENOMEM;
            free(rgb);
        }
    }
    if (wr.failed || fflush(f)) r = -EIO;
    if (!r && fsync(fileno(f))) r = -errno;
    if (fclose(f)) r = -EIO;
    if (!r) r = du_publish_file(temp, path);
    if (r) unlink(temp);
    return r;
}
