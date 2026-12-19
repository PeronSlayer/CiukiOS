/* SPDX-License-Identifier: MIT
 * Linux DRM ioctl and process BO-map transport for classic Mesa Radeon.
 * BO allocation, CS encoding/relocations, waits and tiling stay in the
 * unchanged libdrm 2.4.110 radeon units. Mapping records retain their
 * callback after descriptor close, as the shared Gallium personality does.
 * The display callback's opaque owner is borrowed and must outlive every
 * retained mapping; descriptor close does not release that owner. The
 * production DRI2 context adapter must enforce this lifetime on refusal.
 */
#include "dri_platform.h"
#include "../../../gallium/cg_drm.h"
#include <xf86drm.h>
#include "radeon_drm.h"
#include <errno.h>
#include <stdint.h>
#include <stddef.h>
#include "kms.h"

int cm_radeon_gem_ioctl(int, unsigned long, void *);
int cm_radeon_gem_command(int, unsigned long, void *, unsigned long);
int cm_radeon_gem_close_handle(int, uint32_t);
int cm_radeon_gem_prime_handle_to_fd(int, uint32_t, uint32_t, int *);
int cm_radeon_gem_prime_fd_to_handle(int, int, uint32_t *);
void *cm_radeon_gem_mmap(void *, size_t, int, int, int, uint64_t);
int cm_radeon_gem_munmap(void *, size_t);

/* The process mapping budget matches sdk/gallium/libdrm.c. A full table
 * refuses before MAP; a refused UNMAP keeps the exact record for retry. */
static struct {
    void *address, *opaque;
    size_t bytes;
    int (*ioctl)(void *, unsigned, void *, size_t);
} views[256];

int cm_radeon_gem_command(int fd, unsigned long command, void *data, unsigned long bytes)
{
    /* The shared classic callback returns -errno; libdrm's command helpers
     * also leave errno set by ioctl(2), which its BO wait path inspects. */
    for (unsigned n = 0; n < 65536; n++) {
        int e = drmCommandWriteRead(fd, command, data, bytes);
        if (!e) return 0;
        errno = e < 0 ? -e : EIO;
        if (errno != EINTR && errno != EAGAIN) return -errno;
    }
    return -errno;
}

int cm_radeon_gem_ioctl(int fd, unsigned long request, void *argument)
{
    const struct cm_display *d = cm_dri_display(fd);
    if (!d || !d->ioctl) { errno = EBADF; return -1; }
    if (d->read_only) { errno = EACCES; return -1; }
    const unsigned bytes = CG_DRM_IOC_SIZE(request);
    if (bytes && !argument) { errno = EFAULT; return -1; }
    /* As xf86drm.c:623-632, bounded for the CiukiOS process transport. */
    for (unsigned n = 0; n < 65536; n++) {
        int e = d->ioctl(d->opaque, (unsigned)request, argument, bytes);
        if (!e) return 0;
        errno = e < 0 ? -e : EIO;
        if (errno != EINTR && errno != EAGAIN) return -1;
    }
    return -1;
}

int cm_radeon_gem_close_handle(int fd, uint32_t handle)
{
    struct drm_gem_close close = {.handle = handle};
    return cm_radeon_gem_ioctl(fd, DRM_IOCTL_GEM_CLOSE, &close);
}

int cm_radeon_gem_prime_handle_to_fd(int fd, uint32_t handle, uint32_t flags, int *out)
{
    if (!out) { errno = EINVAL; return -1; }
    struct drm_prime_handle prime = {.handle = handle, .flags = flags, .fd = -1};
    int e = cm_radeon_gem_ioctl(fd, DRM_IOCTL_PRIME_HANDLE_TO_FD, &prime);
    if (!e) *out = prime.fd;
    return e;
}

int cm_radeon_gem_prime_fd_to_handle(int fd, int prime_fd, uint32_t *out)
{
    if (!out) { errno = EINVAL; return -1; }
    struct drm_prime_handle prime = {.fd = prime_fd};
    int e = cm_radeon_gem_ioctl(fd, DRM_IOCTL_PRIME_FD_TO_HANDLE, &prime);
    if (!e) *out = prime.handle;
    return e;
}

void *cm_radeon_gem_mmap(void *hint, size_t bytes, int prot, int flags, int fd, uint64_t offset)
{
    const struct cm_display *d = cm_dri_display(fd);
    if (!d || !d->ioctl) { errno = EBADF; return (void *)-1; }
    if (hint || !bytes || !(prot & 1) || (prot & ~3) || flags != 1 ||
        (offset & 4095) || offset > UINT64_MAX - bytes) {
        errno = EINVAL; return (void *)-1;
    }
    /* Classic texture BO sizes need not be page multiples. linuxdrm_map
     * and ld_unmap perform mmap(2)'s page rounding in the kernel. */
    unsigned slot;
    for (slot = 0; slot < 256 && views[slot].address; slot++) {}
    if (slot == 256) { errno = ENOSPC; return (void *)-1; }
    struct cg_drm_map map = {.offset = offset, .bytes = bytes, .prot = (uint32_t)prot};
    if (cm_radeon_gem_ioctl(fd, CG_DRM_IOCTL_MAP, &map)) return (void *)-1;
    if (!map.address || map.address != (uint64_t)(uintptr_t)map.address) {
        errno = EINVAL; return (void *)-1;
    }
    /* The kernel's MAP returns a process address; its pointer width is the
     * process width in every profile (the LP64 host fixture included). */
    views[slot].address = (void *)(uintptr_t)map.address;
    views[slot].opaque = d->opaque;
    views[slot].bytes = bytes;
    views[slot].ioctl = d->ioctl;
    return views[slot].address;
}

int cm_radeon_gem_munmap(void *address, size_t bytes)
{
    for (unsigned i = 0; i < 256; i++) {
        if (!views[i].address || views[i].address != address || views[i].bytes != bytes) continue;
        struct cg_drm_unmap unmap = {.address = (uintptr_t)address, .bytes = bytes};
        int e = views[i].ioctl(views[i].opaque, CG_DRM_IOCTL_UNMAP, &unmap, sizeof(unmap));
        /* EACCES: no kernel client any more (sdk/gallium/libdrm.c cg_drm_munmap); fx-radeonops review r1 finding 2. */
        if (e == -EACCES) views[i].address = NULL, views[i].ioctl = NULL, views[i].opaque = NULL, views[i].bytes = 0;
        if (e) { errno = e < 0 ? -e : EIO; return -1; }
        views[i].address = NULL;
        views[i].ioctl = NULL;
        views[i].opaque = NULL;
        views[i].bytes = 0;
        return 0;
    }
    errno = EINVAL;
    return -1;
}

int cm_radeon_gem_retire(void *opaque)
{
    for (unsigned i = 0; i < 256; i++) {
        if (!views[i].address || views[i].opaque != opaque) continue;
        struct cg_drm_unmap unmap = {.address = (uintptr_t)views[i].address, .bytes = views[i].bytes};
        int e = views[i].ioctl(opaque, CG_DRM_IOCTL_UNMAP, &unmap, sizeof(unmap));
        if (e && e != -EACCES) return e < 0 ? e : -EIO;
        views[i].address = NULL; views[i].opaque = NULL; views[i].ioctl = NULL; views[i].bytes = 0;
    }
    return 0;
}
