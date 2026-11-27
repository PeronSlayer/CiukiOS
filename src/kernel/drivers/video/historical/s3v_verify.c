/* SPDX-License-Identifier: MIT
 * S3 ViRGE databook 15.4.5.2 and 19.4: S11.20 edges, bottom-to-top
 * scanlines, 0xb53c..0xb57c colour/geometry packet. Validate every row before
 * a caller may emit anything; no partially validated hardware writes. */
#include "s3v_verify.h"

int gpuhist_s3v_verify_triangle(const uint32_t *copy, unsigned words,
                                unsigned width, unsigned height)
{
    if (!copy || words != 18 || !width || width > 1024 ||
        !height || height > 1024 || copy[0] != ((0xb53cu << 14) | 17u))
        return -22;
    const uint32_t *r = copy + 1;
    unsigned y = r[15], count = r[16];
    unsigned first = (count >> 16) & 0x7ffu, second = count & 0x7ffu;
    unsigned rows = first + second;
    if (y >= height || (count & 0x7800f800u) || !rows || rows > y + 1 ||
        (r[4] & 0x80008000u) || (r[5] & 0x80008000u) ||
        r[6] || r[7] || r[8])
        return -22;
    int64_t limit = (int64_t)(width - 1) * 1048576;
    for (unsigned row = 0; row < rows; ++row) {
        int64_t major = (int32_t)r[14] + (int64_t)(int32_t)r[13] * row;
        int64_t minor = row < first ?
            (int32_t)r[12] + (int64_t)(int32_t)r[11] * row :
            (int32_t)r[10] + (int64_t)(int32_t)r[9] * (row - first);
        if (major < 0 || major > limit || minor < 0 || minor > limit)
            return -22;
        if ((count & 0x80000000u) ? major > minor : major < minor)
            return -22;
    }
    return 0;
}

int gpuhist_s3v_verify_stream(const struct gpuhist_s3v_binding *b,
                            const uint32_t *copy, unsigned words)
{
    /* Original s3vRenderPrimitive: twelve contiguous state registers from
     * 0xb4d4 to 0xb500. S3 databook 19.4; s3v_regs.h command definitions.
     * Colour-only: autoexecute, hardware clip, 1555, no texture/fog/alpha/Z.
     * All disabled address registers are zero instead of inherited state. */
    const uint32_t command = 0x83000007u;
    if (!b || !copy || words < 31 || words > 16384 ||
        !b->owner || !b->generation || b->owner != b->surface_owner ||
        b->generation != b->surface_generation || b->device != 0x5631 ||
        !b->width || !b->height || b->width > 1024 || b->height > 1024 ||
        b->cpp != 2 || b->pitch < b->width * 2 || b->pitch > 4096 ||
        (b->pitch & 7) || (b->offset & 7) || b->offset >= 0x400000 ||
        !b->bytes || (uint64_t)b->pitch * b->height > b->bytes ||
        /* Original DDX/physical cursor owns the final 1 KiB of VRAM.
         * A retained surface descriptor cannot grant those bytes to 3D. */
        b->framebuffer_bytes <= 1024 || b->framebuffer_bytes > 0x400000 ||
        b->offset > b->framebuffer_bytes - 1024 ||
        b->bytes > b->framebuffer_bytes - 1024 - b->offset ||
        b->x1 >= b->x2 || b->y1 >= b->y2 || b->x2 > b->width || b->y2 > b->height)
        return -22;
    const uint32_t state[13] = {(0xb4d4u << 14) | 12u,
        0, b->offset, (b->x1 << 16) | (b->x2 - 1),
        (b->y1 << 16) | (b->y2 - 1), b->pitch << 16, b->pitch,
        0, 0, 0, 0, 0, command};
    for (unsigned i = 0; i < 13; ++i) if (copy[i] != state[i]) return -22;
    unsigned triangles = 0;
    for (unsigned at = 13; at < words;) {
        if (copy[at] == ((0xb500u << 14) | 1u)) {
            /* The original CMDCHANGE emits this complete command record. */
            if (words - at < 2 || copy[at + 1] != command) return -22;
            at += 2;
        } else {
            if (words - at < 18 || gpuhist_s3v_verify_triangle(copy + at, 18, b->width, b->height))
                return -22;
            ++triangles;
            at += 18;
        }
    }
    return triangles ? 0 : -22;
}
