/* Texture address containment using the original Glide layout routines.
 * This is the kernel authority boundary, not a second texture allocator.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_TDFX_MESA_TEXTURE_H
#define CIUKI_TDFX_MESA_TEXTURE_H
#include "../../../../../third_party/glide3x/ciuki/gen/texture_upstream.h"

static int tdfx_texture_level(unsigned format, unsigned logical_lod, int aspect, unsigned parity,
                              int32_t *offset, uint32_t *bytes)
{
    if (format >= sizeof(_grBitsPerTexel)/sizeof(*_grBitsPerTexel) || !_grBitsPerTexel[format] ||
        logical_lod > 11 || aspect < -3 || aspect > 3 || !parity || parity > 3) return -1;
    uint32_t prefix = 0u - _grTexCalcBaseAddress(0, (int)logical_lod, G3_ASPECT_TRANSLATE(aspect), format, parity);
    /* Glide's unsigned base arithmetic wraps at 32 bits; the hardware
     * retains 26 address bits. Sign-extend its relative offset about 256.
     * The owner checks the resulting absolute physical interval in 64 bits. */
    prefix &= 0x03ffffffu;
    *offset = prefix & 0x02000000u ? (int32_t)(prefix | 0xfc000000u) : (int32_t)prefix;
    *bytes = _grTexTextureMemRequired((int)logical_lod, (int)logical_lod, aspect, format, parity, 1);
    return *bytes ? 0 : -1;
}
static int64_t tdfx_texture_floor(int64_t value, unsigned divisor)
{
    return value >= 0 ? value / divisor : -((-value + divisor - 1) / divisor);
}
static int64_t tdfx_texture_tiled_address(int64_t x, int64_t y, unsigned stride)
{
    int64_t tx = tdfx_texture_floor(x, 128), ty = tdfx_texture_floor(y, 32);
    return (ty * stride + tx) * 4096 + (y - ty * 32) * 128 + (x - tx * 128);
}
static int tdfx_texture_tiled_level(uint32_t base, unsigned stride, unsigned format, unsigned logical,
                                    int aspect, unsigned parity, uint64_t *first, uint64_t *end)
{
    int32_t unused; uint32_t bytes;
    if (!stride || stride > 127 || tdfx_texture_level(format, logical, aspect, parity, &unused, &bytes)) return -1;
    uint32_t dx, dy;
    _grTexCalcMipmapLevelOffsetTiled(stride, 0, (int)logical, 8, aspect, format, parity, &dx, &dy);
    /* The original helper multiplies a possibly negative X offset in
     * unsigned arithmetic and shifts by three. Recover that signed byte
     * displacement, then apply the hardware's 128-byte by 32-line tiling. */
    int64_t x = (int64_t)((base / 4096u) % stride) * 128 + (base & 127u) +
        (int32_t)((dx & 0x10000000u) ? dx | 0xe0000000u : dx);
    int64_t y = (int64_t)((base / 4096u) / stride) * 32 + ((base >> 7) & 31u) + (int32_t)dy;
    unsigned ai = (unsigned)G3_ASPECT_TRANSLATE(aspect);
    const int (*dimensions)[12][2] = format == 17 || format == 22 ? _grMipMapHostWHCmp4Bit :
        format >= 23 ? _grMipMapHostWHDXT : _grMipMapHostWH;
    uint32_t row = ((uint32_t)dimensions[ai][logical][0] * _grBitsPerTexel[format] + 7u) / 8u;
    uint32_t height = (uint32_t)dimensions[ai][logical][1];
    int64_t lo = tdfx_texture_tiled_address(x, y, stride);
    int64_t hi = tdfx_texture_tiled_address(x + row - 1u, y + height - 1u, stride) + 1;
    if (lo < 0 || hi <= lo || hi > 0x04000000) return -1;
    *first = (uint64_t)lo;
    *end = (uint64_t)hi;
    return 0;
}
#endif
