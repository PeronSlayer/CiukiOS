/* SPDX-License-Identifier: MIT
 * fx-i915 round 2: the libpciaccess interface libdrm 2.4.33 intel_bufmgr.c
 * calls in drm_intel_get_aperture_sizes (an X server helper Mesa does not
 * call). CiukiOS has no libpciaccess and gives clients no PCI access: the
 * system never initialises (i915.c), so that helper fails as upstream does
 * when pci_system_init fails; GEM_GET_APERTURE stays the aperture query. */
#ifndef CM_I915_PCIACCESS_H
#define CM_I915_PCIACCESS_H
#include <stdint.h>
typedef uint64_t pciaddr_t;
struct pci_mem_region { void *memory; pciaddr_t bus_addr, base_addr, size; unsigned is_IO:1, is_prefetchable:1, is_64:1; };
struct pci_device { uint16_t domain; uint8_t bus, dev, func; uint16_t vendor_id, device_id, subvendor_id, subdevice_id;
                    uint32_t device_class; uint8_t revision; struct pci_mem_region regions[6]; };
int pci_system_init(void);
void pci_system_cleanup(void);
struct pci_device *pci_device_find_by_slot(uint32_t domain, uint32_t bus, uint32_t dev, uint32_t func);
int pci_device_probe(struct pci_device *);
#endif
