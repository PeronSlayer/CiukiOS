/* Requester-owned PCI expansion ROM snapshot. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NV2D_ROM_H
#define CIUKI_NV2D_ROM_H
#include <ciuki/registry.h>

/* Called under the display presenter with the 2D owner stopped and no 3D
 * engine running. The bound function must have an assigned, measured ROM
 * BAR. Returns complete PCI image-chain bytes (<= capacity <= 64 KiB) or
 * -errno. No pointer escapes. -EIO means uncertain hardware/claim cleanup:
 * disable DMA, quarantine the consumer, retain the module for this boot.
 * Other refusals leave decode, mappings and claims exactly as found. */
int nv2d_rom_copy(const struct pci_func *, void *, uint32_t capacity);
int nv2d_rom_unload_ready(void);
#endif
