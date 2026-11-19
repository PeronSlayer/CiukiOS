/* SPDX-License-Identifier: MIT
 * Included by fileicon.c. stb_image 2.30 is already vendored under
 * third_party/stb (MIT/Public Domain); every stb symbol stays static.
 * A hostile deflate stream cannot grow an allocation past one MiB.
 * These allocators have no global state and work on concurrent callers. */
#define FI_PNG_BYTES (1u << 20)
/* A freestanding includer (the Win32 USER DLL) defines ICONPNG_EXTERNAL_ALLOC
 * and supplies icon_png_malloc/realloc/free itself. */
#ifndef ICONPNG_EXTERNAL_ALLOC
static void *icon_png_malloc(size_t n) { return n <= FI_PNG_BYTES ? malloc(n) : NULL; }
static void *icon_png_realloc(void *p, size_t n) { return n <= FI_PNG_BYTES ? realloc(p, n) : NULL; }
static void icon_png_free(void *p) { free(p); }
#endif
#define STBI_MALLOC(n) icon_png_malloc(n)
#define STBI_REALLOC(p,n) icon_png_realloc(p,n)
#define STBI_FREE(p) icon_png_free(p)
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STBI_NO_SIMD
#define STBI_NO_THREAD_LOCALS
#define STBI_NO_FAILURE_STRINGS
#define STBI_ASSERT(x) ((void)0)
#define STBI_MAX_DIMENSIONS ICONX_SIZE_MAX
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wall"
#pragma clang diagnostic ignored "-Wextra"
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wimplicit-fallthrough"
#pragma clang diagnostic ignored "-Wmissing-field-initializers"
#pragma clang diagnostic ignored "-Wunused-but-set-variable"
#pragma clang diagnostic ignored "-Wdouble-promotion"
#pragma clang diagnostic ignored "-Wframe-larger-than"
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wall"
#pragma GCC diagnostic ignored "-Wextra"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
#endif
#include "../../third_party/stb/stb_image.h"
#if defined(__clang__)
#pragma clang diagnostic pop
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
/* GCC reports stb's static declarations that this configuration never defines
 * (GIF and thread-local variants) at the end of the translation unit, after
 * the pop; keep that one warning off for the rest of the includer. */
#pragma GCC diagnostic ignored "-Wunused-function"
#endif

int du_iconx_png(struct iconx *x, uint32_t at, uint32_t bytes, unsigned size, uint32_t *out)
{
    if (!out || !size || size > ICONX_SIZE_MAX || bytes > FI_PNG_BYTES ||
        at > x->limit || bytes > x->limit - at) return ICONX_EFORMAT;
    uint8_t *data = icon_png_malloc(bytes);
    if (!data) return ICONX_ELIMIT;
    if (iconx_read(x, at, data, bytes)) { icon_png_free(data); return ICONX_EIO; }
    int w = 0, h = 0, channels = 0;
    if (!stbi_info_from_memory(data, (int)bytes, &w, &h, &channels) ||
        w <= 0 || h <= 0 || w > (int)ICONX_SIZE_MAX || h > (int)ICONX_SIZE_MAX) {
        icon_png_free(data); return ICONX_EFORMAT;
    }
    uint8_t *rgba = stbi_load_from_memory(data, (int)bytes, &w, &h, &channels, 4);
    icon_png_free(data);
    if (!rgba) return ICONX_EFORMAT;
    /* The same alpha-weighted integer area filter as iconx's DIB path. */
    uint32_t total = (unsigned)w * (unsigned)h;
    for (unsigned y = 0; y < size; y++) for (unsigned z = 0; z < size; z++) {
        uint32_t sum[4] = {0};
        unsigned ylo = y * (unsigned)h, yhi = ylo + (unsigned)h;
        unsigned xlo = z * (unsigned)w, xhi = xlo + (unsigned)w;
        for (unsigned sy = ylo / size; sy <= (yhi - 1) / size; sy++) {
            unsigned top = sy * size > ylo ? sy * size : ylo;
            unsigned bottom = (sy + 1) * size < yhi ? (sy + 1) * size : yhi;
            for (unsigned sx = xlo / size; sx <= (xhi - 1) / size; sx++) {
                unsigned left = sx * size > xlo ? sx * size : xlo;
                unsigned right = (sx + 1) * size < xhi ? (sx + 1) * size : xhi;
                const uint8_t *p = rgba + (sy * (unsigned)w + sx) * 4;
                uint32_t a = (right - left) * (bottom - top) * p[3];
                sum[0] += a;
                for (unsigned c = 0; c < 3; c++) sum[c + 1] += a * p[c];
            }
        }
        uint32_t sa = sum[0], a = (sa + total / 2) / total;
        out[y * size + z] = a && sa ? a << 24 | ((sum[1] + sa / 2) / sa) << 16 |
            ((sum[2] + sa / 2) / sa) << 8 | (sum[3] + sa / 2) / sa : 0;
    }
    stbi_image_free(rgba);
    x->chosen.width = (unsigned)w; x->chosen.height = (unsigned)h; x->chosen.depth = 32;
    return ICONX_OK;
}
