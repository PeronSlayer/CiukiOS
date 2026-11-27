/* SPDX-License-Identifier: GPL-2.0-only
 * fx-r300 round 8 (owner decision 2026-11-25 15:32: AGP on by default for
 * the R300/R4xx module; a listed layer change for fx-gpuplat's review,
 * docs/design/f7-family-radeon-r300.md 16.3): the kernel platform's AGP
 * seam (linuxdrm.h struct linuxdrm_agp; gpu-platform-complete.md 12.4) over
 * the agpgart port (include/ciuki/agp.h). kernel.c installs it as the
 * platform's agp. */
#ifndef CIUKI_LINUXDRM_AGP_KERNEL_H
#define CIUKI_LINUXDRM_AGP_KERNEL_H
#include <stdint.h>
#include "linuxdrm.h"

extern const struct linuxdrm_agp linuxdrm_kernel_agp;

struct linuxdrm_kernel_agp_stats {
    uint32_t bringups, bringup_refusals, no_requester, masters;
    int up;                       /* the bridge is up for the whole modules */
    const char *reason;           /* the port's status reason of the last bring-up */
};
void linuxdrm_kernel_agp_stats(struct linuxdrm_kernel_agp_stats *);
#endif
