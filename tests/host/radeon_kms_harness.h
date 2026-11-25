/* SPDX-License-Identifier: GPL-2.0-only
 * fx-r300 round 1: plain-C interface between the host test
 * (radeon_kms_cp_test.c: libc, the CP/GART model, assertions) and the
 * Linux-side harness (radeon_kms_harness.c: the unchanged Linux v6.1.100
 * radeon units, r300.c/r420.c included for their static *_startup). */
#ifndef RADEON_KMS_HARNESS_H
#define RADEON_KMS_HARNESS_H
#include <stddef.h>

#define RK_BUS_AGP 0
#define RK_BUS_PCI 1
#define RK_BUS_PCIE 2

struct rk_config {
    unsigned int device;            /* PCI device ID (vendor 0x1002) */
    unsigned int bus;               /* RK_BUS_*, as radeon_driver_load_kms derives it from the capabilities */
    unsigned long long aper_base;   /* BAR0 */
    unsigned long long aper_size;
    unsigned long long reg_base;    /* BAR2 */
    unsigned int reg_size;
    void *vram;                     /* CPU view of the model's VRAM (kmapped VRAM buffer objects) */
    unsigned long long vram_bytes;
};

struct rk_status {
    int init;                       /* return of the r300_init/r420_init sequence */
    int ib_tests;                   /* radeon_ib_ring_tests */
    int accel_working, ring_ready, wb_enabled, irq_installed;
    unsigned int family, flags, num_gb_pipes, scratch_reg_fence;
    unsigned long long ring_gpu, wb_gpu, gtt_start, gtt_end, vram_start, vram_end, gart_table;
    unsigned long long last_fence_seq;
    int gart_pcie;                  /* 1 PCIE GART, 0 PCI GART */
    const char *asic;               /* "r300_asic", "r300_asic_pcie", "r420_asic" */
};

struct rk_reloc { unsigned int handle, read_domains, write_domain, flags; };

int rk_identify(unsigned int device, unsigned int *family, unsigned int *flags);
int rk_init(const struct rk_config *config, struct rk_status *status);
/* A user buffer object through the services double (GEM create of round 2). */
int rk_bo_create(unsigned long bytes, unsigned int domain, unsigned int *handle, unsigned long long *gpu);
/* The upstream radeon_cs_ioctl with an IB chunk, a reloc chunk and a flags
 * chunk built from these arrays; the arrays are the "user" memory. */
int rk_cs(const unsigned int *ib, unsigned int ib_dw, const struct rk_reloc *relocs, unsigned int nrelocs);
/* radeon_fence_wait_empty on the GFX ring, then the status refreshed. */
int rk_idle(struct rk_status *status);
void rk_fini(void);
/* Buffer objects of the double still alive (0 after rk_fini). */
unsigned int rk_live_objects(void);
#endif
