/* Private native DDX transport; no userspace ABI. SPDX-License-Identifier: MIT */
#ifndef CIUKI_RADEON_DDX_TRANSPORT_H
#define CIUKI_RADEON_DDX_TRANSPORT_H
#include <stddef.h>
#include "front.h"
/* Every call requires the existing serialized display/DRM reservation.
 * Only a full KMS provider can open. Tokens are never host descriptors.
 * Entries return negative errno; map returns NULL and sets *error. */
int radeon_kms_ddx_open(unsigned int pid, unsigned int generation);
int radeon_kms_ddx_close(int fd);
int radeon_kms_ddx_ioctl(int fd, unsigned long command, void *argument);
int radeon_kms_ddx_master(int fd);
int radeon_kms_ddx_read(int fd, void *buffer, unsigned int bytes);
int radeon_kms_ddx_ready(int fd);
void *radeon_kms_ddx_map(int fd, unsigned long long offset, size_t bytes, int *error);
int radeon_kms_ddx_unmap(void *address, size_t bytes);
/* BO-library views have identity independent of their possibly equal
 * kernel addresses. *lease is nonzero on success; release exactly once.
 * fx-gpumerge round 6: handle 0 takes the view of any handle whose
 * GEM_MMAP published offset (the shared libdrm core maps by offset, as
 * mmap(2) of the GEM_MMAP offset does). */
void *radeon_kms_ddx_map_bo(int fd, unsigned int handle, unsigned long long offset,
                          size_t bytes, unsigned int *lease, int *error);
int radeon_kms_ddx_unmap_bo(unsigned int lease, void *address, size_t bytes);
/* Retain the real active front. The same file/master and CRTC are checked
 * again at each synchronous access; release is permitted after VT loss. */
int radeon_kms_ddx_front_acquire(int fd, unsigned int framebuffer, unsigned int crtc,
                                struct radeon_kms_front *out);
int radeon_kms_ddx_front_access(int fd, const struct radeon_kms_front *,
                               radeon_kms_front_access_fn, void *ctx);
int radeon_kms_ddx_front_release(int fd, const struct radeon_kms_front *);
/* Refuses while any file or BO view remains. Call before losing a display
 * generation; never clears a still-live descriptor or mapping. */
int radeon_kms_ddx_end(unsigned int generation);
/* fx-r300 c22: the layer file of a transport fd of the current generation
 * (NULL: none). */
struct linuxdrm_file;
struct linuxdrm_file *radeon_kms_ddx_layer_file(int fd);
#endif
