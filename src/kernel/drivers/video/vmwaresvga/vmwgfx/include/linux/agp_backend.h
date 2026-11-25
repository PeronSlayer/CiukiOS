/* SPDX-License-Identifier: GPL-2.0-only
 * The struct drm_legacy.h embeds (struct drm_agp_head), with the fields of
 * Linux v6.1.100 include/linux/agp_backend.h. The port has no AGP: vmwgfx
 * uses GMR/MOB guest memory, never an AGP aperture. */
#ifndef CIUKI_VMW_AGP_BACKEND_H
#define CIUKI_VMW_AGP_BACKEND_H
#include <ciuki_vmwgfx_linux.h>
enum chipset_type { NOT_SUPPORTED, SUPPORTED };
struct agp_version { u16 major; u16 minor; };
struct agp_kern_info {
    struct agp_version version;
    struct pci_dev *device;
    enum chipset_type chipset;
    unsigned long mode;
    unsigned long aper_base;
    size_t aper_size;
    int max_memory;
    int current_memory;
    bool cant_use_aperture;
    unsigned long page_mask;
    const struct vm_operations_struct *vm_ops;
};
struct agp_bridge_data;
struct agp_memory;
#endif
