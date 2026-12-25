/* SPDX-License-Identifier: MIT
 * CiukiOS addition (fx-sis315 round 2); see sis315_3d_exec.h. */
#include "sis315_3d_exec.h"
#include <ciuki/abi.h>

int sis315_3d_execute(const struct sis315_3d_io *io, const uint32_t *p, unsigned words)
{
    uint32_t group[4];
    unsigned whole;
    int e;
    if (!io || !io->queue || !io->idle || !p || !words || words > SIS315_3D_MAX_WORDS) return -EINVAL;
    whole = words & ~3u;
    for (unsigned i = 0; i < whole; i += SIS315_3D_CHUNK) {
        unsigned n = whole - i < SIS315_3D_CHUNK ? whole - i : SIS315_3D_CHUNK;
        e = io->queue(io->ctx, p + i, n);
        if (e) return e;
    }
    if (whole != words) {
        for (unsigned i = 0; i < 4; ++i) group[i] = i < words - whole ? p[whole + i] : 0x168F0000u;
        e = io->queue(io->ctx, group, 4);
        if (e) return e;
    }
    return io->idle(io->ctx);
}
