/* Kernel services of the bound VIA owner. SPDX-License-Identifier: MIT */
#ifndef CIUKI_VIA_PLATFORM_H
#define CIUKI_VIA_PLATFORM_H
#include "engine.h"
void uc_via_kernel_bind(struct uc_engine *, const struct pci_func *, volatile uint8_t *, uint32_t vram_bytes);
#endif
