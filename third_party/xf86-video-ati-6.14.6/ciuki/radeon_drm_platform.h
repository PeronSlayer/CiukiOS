/* Native libdrm compilation bindings. SPDX-License-Identifier: MIT */
#ifndef CIUKI_RADEON_DDX_DRM_PLATFORM_H
#define CIUKI_RADEON_DDX_DRM_PLATFORM_H
#include "gen/radeon_drm_namespace.h"
/* The DDX release has an old in-tree radeon_drm.h. Use the single
 * libdrm ABI header for both DDX and BO/CS units in this composition. */
#include "../../libdrm-2.4.110/include/drm/radeon_drm.h"
#include "config.h"
#include <sys/mman.h>
#include <stdio.h>
#include <unistd.h>
#include <errno.h>
#undef errno
#define errno (*xddx_errno_location())
void ciuki_radeon_drm_qsort(void *, size_t, size_t, int (*)(const void *, const void *));
#define qsort ciuki_radeon_drm_qsort
#ifndef ERANGE
#define ERANGE 34
#endif
#ifndef EFAULT
#define EFAULT 14
#endif
#ifndef EPIPE
#define EPIPE 32
#endif
int ciuki_radeon_drm_fprintf(void *, const char *, ...);
#define fprintf ciuki_radeon_drm_fprintf
#if !__STDC_HOSTED__
#define stderr ((FILE *)2)
#endif
#ifndef O_CLOEXEC
#define O_CLOEXEC 02000000
#endif
void *ciuki_radeon_drm_mmap(void *, size_t, int, int, int, int64_t);
int ciuki_radeon_drm_munmap(void *, size_t);
void *ciuki_radeon_drm_bo_map(int fd, unsigned handle, uint64_t offset, size_t bytes, unsigned *lease);
int ciuki_radeon_drm_bo_unmap(unsigned lease, void *, size_t);
#undef mmap
#undef munmap
#define mmap ciuki_radeon_drm_mmap
#define munmap ciuki_radeon_drm_munmap
#endif
