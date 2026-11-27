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
#include <stdbool.h>
#include "linuxdrm.h"
#include "../../../include/ciuki/ckm_export.h"

extern const struct linuxdrm_agp linuxdrm_kernel_agp;

struct linuxdrm_kernel_agp_stats {
    uint32_t bringups, bringup_refusals, no_requester, masters;
    int up;                       /* the bridge is up for the whole modules */
    const char *reason;           /* the port's status reason of the last bring-up */
};
void linuxdrm_kernel_agp_stats(struct linuxdrm_kernel_agp_stats *);
/* Explicit requester binding for older DRM personalities which never install
 * linuxdrm_active(). Zero-initialize once; do not copy/move after binding.
 * All operations and binding are serialized by the display owner. The PCI
 * registry and this record outlive every operation and any boot quarantine.
 * free/release are void in linuxdrm_agp: check error after both, retaining
 * backing/ownership on failure. A failed/live binding cannot be reset. */
struct pci_func;
struct linuxdrm_kernel_agp_binding {
    struct linuxdrm_agp ops;
    const struct pci_func *requester;
    bool acquired;
    int error;
};
CKM_EXPORT_RETAINS(linuxdrm, linuxdrm_kernel_agp_unbind)
int linuxdrm_kernel_agp_bind(const struct pci_func *, struct linuxdrm_kernel_agp_binding *);
/* After release, before the consumer's storage goes away. A live or failed
 * acquisition is retained; never use unbind to clear a cleanup fault. */
CKM_EXPORT int linuxdrm_kernel_agp_unbind(struct linuxdrm_kernel_agp_binding *);
unsigned linuxdrm_kernel_agp_references(uint32_t lo, uint32_t hi);
#endif
