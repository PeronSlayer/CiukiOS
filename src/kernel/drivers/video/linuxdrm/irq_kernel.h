/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuplat round 4: the kernel's interrupt hooks of the shared Linux DRM
 * layer on fx-legacydrm's shared DRI1 interrupt core (irq_kernel.c;
 * docs/design/gpu-platform-complete.md 12.5 and 13.4). One display owner
 * at a time (the DRI1 display slot): the state is static, as the core's
 * slots are. */
#ifndef CIUKI_LINUXDRM_IRQ_KERNEL_H
#define CIUKI_LINUXDRM_IRQ_KERNEL_H
#include <stdint.h>
#include <ciuki/ckm_export.h>
struct linuxdrm_platform;
struct pci_func;
/* Fills the platform record's irq_attach, irq_detach, irq_save and
 * irq_restore for the display owner's PCI function `func` and its registry
 * name `owner` (pinned storage). The owner record's irq must be
 * func->irq_line (the line the module's request_irq names). */
void linuxdrm_kernel_irq_hooks(struct linuxdrm_platform *, const struct pci_func *func, const char *owner);
/* fx-kmod K2 (KM10.7 rule 2): slots of the route that point into [lo, hi).
 * The owner name is copied when stored (rule 1; "pinned storage" above is no
 * longer required of a caller). */
unsigned linuxdrm_kernel_irq_references(uint32_t lo, uint32_t hi);
/* What the hooks hold (host tests, diagnostics). */
struct linuxdrm_kernel_irq_state {
    uint32_t irq;          /* the attached line (0: none) */
    int attached;          /* the chain member is installed or its removal still refused */
    int uninstalled;       /* the member no longer enters the layer; its removal is being retried */
    uint32_t polled;       /* attaches answered -ENODEV (no proven route, quarantined line) */
    uint32_t defaults;     /* round 6: default routes made (linuxdrm_kernel_irq_default) */
    uint32_t no_function;  /* round 6: default routes refused: no registry function with the owner's
                            * bus/slot/function/IDs, or the line is not the function's */
};
void linuxdrm_kernel_irq_state(struct linuxdrm_kernel_irq_state *);
/* Round 6: the kernel platform's route when no owner installed one
 * (kernel.c): these hooks for the PCI function of the active device's
 * owner (linuxdrm_active, linuxdrm_owner_of; found in the registry), or
 * NULL (no such function, or `irq` is not its line): the polled mode. */
const struct linuxdrm_platform *linuxdrm_kernel_irq_default(uint32_t irq);
/* A versioned DRM personality uses the same DRI1 route without a v6.1
 * linuxdrm_device. pending is bounded hard-IRQ code: acknowledge/mask the
 * device and return >0 for its source. service runs under the presenter
 * reservation in thread context; it drains that source and rearms only on
 * success. The record is copied, its name is copied, its callback/context
 * references are scanned by K2. Thread context for bind/unbind; the caller
 * masks its sources before unbind. A failed detach retains all references. */
struct linuxdrm_irq_personality {
    void *ctx;
    int (*pending)(void *);
    int (*service)(void *);
};
CKM_EXPORT_RETAINS(linuxdrm, linuxdrm_kernel_irq_personality_unbind)
int linuxdrm_kernel_irq_personality_bind(const struct pci_func *, const char *, const struct linuxdrm_irq_personality *);
CKM_EXPORT int linuxdrm_kernel_irq_personality_unbind(void *ctx);
CKM_EXPORT int linuxdrm_kernel_irq_personality_status(void *ctx);
#endif
