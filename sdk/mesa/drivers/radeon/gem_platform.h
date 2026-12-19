/* SPDX-License-Identifier: MIT
 * Private transport bindings for the pinned libdrm_radeon GEM units.
 * Mesa's legacy BO/CS managers coexist with the same libdrm dispatchers;
 * only the GEM units use these ioctl/mapping operations. */
#ifndef CM_RADEON_GEM_PLATFORM_H
#define CM_RADEON_GEM_PLATFORM_H
#include <stddef.h>
#include <stdint.h>
#include <sys/mman.h>
#if defined(CIUKI_MESA_PE)
/* libdrm requires 64-bit GEM mmap offsets. Preserve Wine's 32-bit CRT
 * _off_t/stat declarations, then bind only these private libdrm units'
 * off_t spelling, as sdk/gallium/compat/pe/posix.h does for its module. */
#include <sys/types.h>
#undef off_t
typedef int64_t cm_radeon_gem_off_t;
#define off_t cm_radeon_gem_off_t
#endif
#ifndef PROT_READ /* The existing classic PE CRT header declares MAP_FAILED only. */
#define PROT_READ 1
#define PROT_WRITE 2
#define MAP_SHARED 1
#endif
#if defined(CIUKI_MESA_PE) && !defined(O_CLOEXEC)
/* Linux DRM PRIME flag, identical to ciuki/abi.h; Wine's CRT fcntl.h
 * has no close-on-exec flag. It is sent to DRM, never to the CRT open. */
#define O_CLOEXEC 0x80000
#endif
int cm_radeon_gem_ioctl(int, unsigned long, void *);
int cm_radeon_gem_command(int, unsigned long, void *, unsigned long);
int cm_radeon_gem_close_handle(int, uint32_t);
int cm_radeon_gem_prime_handle_to_fd(int, uint32_t, uint32_t, int *);
int cm_radeon_gem_prime_fd_to_handle(int, int, uint32_t *);
void *cm_radeon_gem_mmap(void *, size_t, int, int, int, uint64_t);
int cm_radeon_gem_munmap(void *, size_t);
#define drmIoctl cm_radeon_gem_ioctl
#define drmCommandWrite cm_radeon_gem_command
#define drmCommandWriteRead cm_radeon_gem_command
#define drmCloseBufferHandle cm_radeon_gem_close_handle
#define drmPrimeHandleToFD cm_radeon_gem_prime_handle_to_fd
#define drmPrimeFDToHandle cm_radeon_gem_prime_fd_to_handle
#define mmap(a, n, p, f, fd, o) cm_radeon_gem_mmap((a), (n), (p), (f), (fd), (uint64_t)(o))
#define munmap(a, n) cm_radeon_gem_munmap((a), (n))
#endif
