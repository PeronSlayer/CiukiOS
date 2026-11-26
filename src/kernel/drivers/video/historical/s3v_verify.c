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
