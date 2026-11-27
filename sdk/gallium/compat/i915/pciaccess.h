/* SPDX-License-Identifier: MIT
 * fx-i915 (gen3): the libpciaccess interface libdrm 2.4.110
 * intel/intel_bufmgr.c names in drm_intel_probe_agp_aperture_size (327-352:
 * the size of PCI region 2 of device 0:2.0 as the "mappable" aperture of
 * drm_intel_get_aperture_sizes, which the Mesa i915 winsys calls only for
 * its total, i915_drm_winsys.c:33-41). CiukiOS has no libpciaccess and gives
 * clients no PCI access: the system never initialises (sdk/gallium/i915.c),
 * so the probe answers 0 as upstream does when pci_system_init fails, and
 * the helper falls back to its 64 MiB minimum (intel_bufmgr.c:373-374).
 * Only the members upstream reads are declared. */
#ifndef CG_I915_PCIACCESS_H
#define CG_I915_PCIACCESS_H
#include <stdint.h>
typedef uint64_t pciaddr_t;
struct pci_mem_region {
    void *memory;
    pciaddr_t bus_addr, base_addr, size;
    unsigned is_IO : 1, is_prefetchable : 1, is_64 : 1;
};
struct pci_device {
    uint16_t domain;
    uint8_t bus, dev, func;
    uint16_t vendor_id, device_id, subvendor_id, subdevice_id;
    uint32_t device_class;
    uint8_t revision;
    struct pci_mem_region regions[6];
};
int pci_system_init(void);
void pci_system_cleanup(void);
struct pci_device *pci_device_find_by_slot(uint32_t domain, uint32_t bus, uint32_t dev, uint32_t func);
int pci_device_probe(struct pci_device *);
#endif
