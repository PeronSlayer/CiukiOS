/* SPDX-License-Identifier: MIT
 * fx-legacydrm: the kernel platform of the shared DRI1 interrupt and vblank
 * core (dri1_irq.h, dri1_irq_kernel.c). A display owner that admits a DRI1
 * module's interrupt path:
 *   1. dri1_kernel_claim(slot, its PCI function, its registry name): the
 *      routed shareable IRQ claim (line > 0, or -ENODEV: no proven route,
 *      the module stays on its no-IRQ path);
 *   2. dri1_init(dev, hooks, &dri1_kernel_platform, slot, crtcs);
 *   3. dri1_kernel_bind(slot, dev); dri1_irq_install(dev, line);
 *   ... teardown: dri1_irq_uninstall(dev) (the module's own lastclose path
 *   calls it), dri1_kernel_bind(slot, NULL), dri1_kernel_release(slot).
 * Thread context, interrupts enabled. Slots are static (one per owner). */
#ifndef CIUKI_DRM_DRI1_IRQ_KERNEL_H
#define CIUKI_DRM_DRI1_IRQ_KERNEL_H
#include "dri1_irq.h"
#include "../../../include/ciuki/ckm_export.h"   /* fx-kmod K2: CKM_EXPORT, any include path */
struct pci_func;
/* The display owner's slot: one display owner (one DRI1 family) at a time;
 * slot 1 stays spare. */
#define DRI1_DISPLAY_SLOT 0u
CKM_EXPORT extern const struct dri1_platform dri1_kernel_platform;
CKM_EXPORT int dri1_kernel_claim(unsigned slot, const struct pci_func *, const char *owner);
CKM_EXPORT_RETAINS(dri1, dri1_kernel_bind) int dri1_kernel_bind(unsigned slot, struct dri1_device *);   /* release: NULL */
/* -EBUSY while the module's interrupt is installed or its chain member's
 * removal is still refused (a refused free_irq of dri1_irq_uninstall is
 * retried here first; a member the chain already detached counts as
 * removed, registry.h -ENOENT); a failed quiesce quarantines the claim
 * (registry) and keeps it recorded here. -EIO: the claim is quarantined
 * (stuck line masked for the boot); dri1_kernel_claim then answers -EIO
 * too, and the owner's module keeps its no-IRQ path. */
CKM_EXPORT int dri1_kernel_release(unsigned slot);
#endif
