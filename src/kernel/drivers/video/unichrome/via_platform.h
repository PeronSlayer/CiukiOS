/* Kernel services of the bound VIA owner. SPDX-License-Identifier: MIT */
#ifndef CIUKI_VIA_PLATFORM_H
#define CIUKI_VIA_PLATFORM_H
#include "engine.h"
void uc_via_kernel_bind(struct uc_engine *, const struct pci_func *, volatile uint8_t *, uint32_t vram_bytes);
void *uc_via_kernel_dma_alloc(struct uc_engine *, gen_t generation, size_t bytes);
int uc_via_kernel_dma_free(struct uc_engine *, gen_t generation, void *, size_t bytes);
struct xddx_services;
int uc_via_kernel_ddx_bind(struct uc_engine *, struct xddx_services *);
int uc_via_kernel_ddx_unbind(struct uc_engine *);
int uc_via_kernel_session_rebind(struct uc_engine *,gen_t old_generation);
#endif
