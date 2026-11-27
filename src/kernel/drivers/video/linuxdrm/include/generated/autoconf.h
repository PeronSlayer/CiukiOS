/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuplat round 2: the Linux v6.1.100 configuration the shared DRM
 * service layer is built with (docs/design/gpu-platform-complete.md,
 * section 5). Upstream include/linux/kconfig.h (vendored unchanged) reads
 * this file as it reads the Kconfig-generated one; IS_ENABLED(CONFIG_X)
 * is 1 only for the options defined here. Options not listed are "n".
 *
 * The values describe what the layer provides, never what a full Linux
 * build would: no SMP (one CPU, polled execution model), no lockdep or
 * debug options, no legacy (DRI1) DRM core, no fbdev emulation, no
 * debugfs, no dynamic debug, no tracepoints, no module unloading.
 *
 * Round 3 (doc 4.4-4.9): TTM (drivers/gpu/drm/ttm), the AGP backend of
 * TTM (ttm_agp_backend.c, over the agpgart port's seam) and the firmware
 * loader API (include/linux/firmware.h with CONFIG_FW_LOADER: the real
 * declarations, served by linuxdrm/firmware.c, never the inline stubs). */
#ifndef CIUKI_LINUXDRM_AUTOCONF_H
#define CIUKI_LINUXDRM_AUTOCONF_H
#define CONFIG_X86 1
#ifdef __x86_64__
#define CONFIG_X86_64 1   /* host test build only */
#define CONFIG_64BIT 1
#else
#define CONFIG_X86_32 1   /* the CiukiOS kernel (i686) */
#endif
#define CONFIG_BASE_SMALL 0
#define CONFIG_NR_CPUS 1
#define CONFIG_HZ 1000
#define CONFIG_PCI 1
#define CONFIG_MMU 1
#define CONFIG_DRM 1
#define CONFIG_DMA_SHARED_BUFFER 1
#define CONFIG_DRM_TTM 1
#define CONFIG_AGP 1
#define CONFIG_FW_LOADER 1
#endif
