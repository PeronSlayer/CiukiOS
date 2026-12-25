/* Exclusive destructive BIOS aperture borrow. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_PCI_APERTURE_H
#define CIUKI_PCI_APERTURE_H
#include <ciuki/registry.h>
/* Thread context, engines stopped, before scanout and TTM. The registry
 * must grant the whole measured BAR; partial heaps and firmware/live
 * framebuffer claims are never aliases of this lease. All pages are mapped
 * before return. A failed cleanup retains/quarantines the claim. */
CKM_EXPORT void *pci_bios_aperture_map(const struct pci_func *, unsigned bar, uint32_t bytes);
CKM_EXPORT int pci_bios_aperture_unmap(const struct pci_func *, void *mapping, uint32_t bytes);
CKM_EXPORT int pci_bios_aperture_status(const struct pci_func *);
CKM_EXPORT int pci_bios_aperture_idle(void);
#endif
