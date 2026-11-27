/* SPDX-License-Identifier: MIT
 * Shared test-only colour-packet decoder: original S3 databook 15.4.5.2
 * and 19.4. Independent register model, never a runtime renderer. */
#ifndef CIUKI_GPUHIST_S3V_MODEL_H
#define CIUKI_GPUHIST_S3V_MODEL_H
#include <assert.h>
#include <stdint.h>
#include "../../src/kernel/drivers/video/historical/s3v_verify.h"

static uint32_t framebuffer[32][32];

static unsigned channel(uint32_t packed, unsigned high)
{
    return (packed >> (high ? 23 : 7)) & 255;
}

static int delta(uint32_t packed, unsigned high)
{
    return (int16_t)(packed >> (high ? 16 : 0));
}

static unsigned clamp(int value)
{
    value /= 128;
    return value < 0 ? 0 : value > 255 ? 255 : (unsigned)value;
}

static unsigned rasterize(const uint32_t *packet)
{
    assert(gpuhist_s3v_verify_triangle(packet, 18, 32, 32) == 0);
    const uint32_t *r = packet + 1;
    unsigned n01 = (r[16] >> 16) & 2047, n12 = r[16] & 2047;
    int64_t major = (int32_t)r[14], minor = (int32_t)r[12];
    unsigned pixels = 0;
    for (unsigned row = 0; row < n01 + n12; ++row) {
        if (row == n01)
            minor = (int32_t)r[10];
        int a = (int)(major / 1048576), b = (int)(minor / 1048576);
        /* Interior scanline model, left-inclusive/right-exclusive in either
         * traversal direction. Exact chip subpixel edge rules need board
         * images; an integer sample must not depend on vertex ordering. */
        int left = a < b ? a : b, right = a < b ? b : a;
        for (int x = left; x < right; ++x) {
            assert(x >= 0 && x < 32 && r[15] >= row);
            int distance = x - a;
            int blue = (int)channel(r[4], 0) * 128 +
                delta(r[2], 0) * (int)row + delta(r[0], 0) * distance;
            int green = (int)channel(r[4], 1) * 128 +
                delta(r[2], 1) * (int)row + delta(r[0], 1) * distance;
            int red = (int)channel(r[5], 0) * 128 +
                delta(r[3], 0) * (int)row + delta(r[1], 0) * distance;
            framebuffer[r[15] - row][x] = 0xff000000u |
                (clamp(red) << 16) | (clamp(green) << 8) | clamp(blue);
            ++pixels;
        }
        major += (int32_t)r[13];
        minor += (int32_t)r[row < n01 ? 11 : 9];
    }
    return pixels;
}

#endif
