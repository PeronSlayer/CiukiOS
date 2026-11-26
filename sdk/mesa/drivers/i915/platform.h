/* SPDX-License-Identifier: MIT
 * fx-i915 round 2: forced into the Mesa 7.11.2 classic i915 driver and
 * libdrm 2.4.33 libdrm_intel translation units only (recipe.py). It
 * namespaces the DRI driver's loader symbols (several classic drivers live
 * in one static library) and binds the libdrm operations that are not
 * copied device commands to the static CiukiOS personality (i915.c):
 *  - drmIoctl: every i915 and core GEM ioctl, as one copied record each;
 *  - mmap/munmap of a GTT map token (drm_intel_gem_bo_map_gtt) and the CPU
 *    map address GEM_MMAP returns: a private RAM shadow kept coherent with
 *    the kernel object through PWRITE/PREAD; no client maps the aperture,
 *    the GTT or a register;
 *  - ioctl: the one raw ioctl of libdrm_intel, GEM SET_TILING
 *    (intel_bufmgr_gem.c 2253), takes the personality's answer as drmIoctl
 *    does (round 6; rounds 2-5 failed it with ENOSYS); any other raw
 *    request fails with ENOSYS.
 * Upstream files are compiled unchanged. */
#ifndef CM_I915_PLATFORM_H
#define CM_I915_PLATFORM_H
#include <stddef.h>
#include <stdint.h>
#define driDriverAPI cm_i915_driDriverAPI
#define __driDriverExtensions cm_i915_driDriverExtensions
#define __driConfigOptions cm_i915_driConfigOptions
#define __driNConfigOptions cm_i915_driNConfigOptions
#define drmIoctl cm_i915_drm_ioctl
int cm_i915_drm_ioctl(int fd, unsigned long request, void *arg);
void *cm_i915_mmap(void *, size_t, int, int, int, uint64_t);
int cm_i915_munmap(void *, size_t);
int cm_i915_raw_ioctl(int fd, unsigned long request, ...);
#ifndef CM_I915_GLUE
#include <sys/mman.h>
#ifndef PROT_READ /* CiukiOS PE CRT headers (sdk/mesa/compat-pe/sys/mman.h) */
#define PROT_READ 1
#define PROT_WRITE 2
#define MAP_SHARED 1
#endif
#define mmap(a, s, p, f, fd, o) cm_i915_mmap((a), (s), (p), (f), (fd), (uint64_t)(o))
#define munmap(a, s) cm_i915_munmap((a), (s))
#define ioctl cm_i915_raw_ioctl
/* The CiukiOS PE CRT (opengl32.dll profile) has no clock_gettime: libdrm's
 * buffer cache ages its entries in seconds (intel_bufmgr_gem.c 1113-1120),
 * read here from the PE runtime's gettimeofday (sdk/mesa/pe_runtime.c,
 * GetTickCount), a monotonic count of milliseconds. */
#if defined(CIUKI_MESA_PE)
#include <time.h>
#include <sys/time.h>
#ifndef CLOCK_MONOTONIC
#define CLOCK_MONOTONIC 1
static inline int cm_i915_clock_gettime(int clock, struct timespec *t)
{ struct timeval v; (void)clock; gettimeofday(&v, 0); t->tv_sec = v.tv_sec; t->tv_nsec = v.tv_usec * 1000; return 0; }
#define clock_gettime cm_i915_clock_gettime
#endif
/* No user ids in a CiukiOS process: never set-uid, so libdrm's
 * INTEL_DEVID_OVERRIDE guard (intel_bufmgr_gem.c 2642, 2693) sees equal ids. */
#define geteuid() 0
#define getuid() 0
#endif /* CIUKI_MESA_PE */
#endif /* !CM_I915_GLUE: the CiukiOS glue (i915.c, wire.c) needs none of these */
#endif
