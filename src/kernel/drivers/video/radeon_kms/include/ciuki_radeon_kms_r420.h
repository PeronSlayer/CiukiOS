/* SPDX-License-Identifier: GPL-2.0-only
 * fx-r300 round 6: forced first line of the unchanged upstream r420.c
 * (build.py UNIT_DEFINES "-include"; PATCHES.md round 6), nowhere else.
 *
 * Linux v6.1.100 r420.c keeps the R420-family CP errata pair static: the
 * RESYNC that r420_startup queues right after r100_cp_init (r420.c 206-224,
 * called at 292: "RV410 and R420 can lock up if CP DMA to host memory
 * happens while the 2D engine is busy. The proper workaround is to queue a
 * RESYNC at the beginning of the CP init") and the DSTCACHE finish plus the
 * scratch release that r420_suspend runs before r100_cp_disable (226-240,
 * called at 342). The module stops and restarts the CP between 3D sessions
 * with the upstream suspend/resume CP pair (design 13.2); on the families
 * radeon_asic_init binds to r420_asic (CHIP_R420, CHIP_R423, CHIP_RV410:
 * radeon_asic.c 2356-2365) that pair includes these two functions, which
 * device.c reaches through the wrappers below. No upstream byte changes:
 * the two static functions are declared here and defined by r420.c itself,
 * later in the same translation unit. */
#ifndef CIUKI_RADEON_KMS_R420_H
#define CIUKI_RADEON_KMS_R420_H
struct radeon_device;
static void r420_cp_errata_init(struct radeon_device *rdev);
static void r420_cp_errata_fini(struct radeon_device *rdev);
void ciuki_radeon_kms_r420_cp_errata_init(struct radeon_device *rdev);
void ciuki_radeon_kms_r420_cp_errata_fini(struct radeon_device *rdev);
void ciuki_radeon_kms_r420_cp_errata_init(struct radeon_device *rdev) { r420_cp_errata_init(rdev); }
void ciuki_radeon_kms_r420_cp_errata_fini(struct radeon_device *rdev) { r420_cp_errata_fini(rdev); }
#endif
