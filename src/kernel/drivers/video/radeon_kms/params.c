/* SPDX-License-Identifier: GPL-2.0-only
 * fx-r300 round 1: the module parameters of Linux v6.1.100
 * drivers/gpu/drm/radeon/radeon_drv.c (lines 146-176) that the compiled
 * units read, with their upstream defaults. radeon_drv.c itself (the
 * pci_driver/drm_driver registration and the ioctl table) is compiled from
 * round 2 on, over fx-gpuplat's DRM dispatcher; this file then goes away.
 * CiukiOS changes no default here (decision D6 is the lead's). */
#include "include/ciuki_radeon_kms_linux.h"
#include "radeon.h" /* the upstream extern declarations type-check these */

int radeon_no_wb;
int radeon_dynclks = -1;
int radeon_agpmode = -1;
int radeon_vram_limit = 0;
int radeon_gart_size = -1; /* auto */
int radeon_benchmarking = 0;
int radeon_testing = 0;
int radeon_msi = -1;
int radeon_lockup_timeout = 10000;
int radeon_uvd = 1;
int radeon_vce = 1;
int radeon_vm_size = 8;
