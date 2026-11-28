/* Native DRM file personality. Private kernel interface. SPDX-License-Identifier: MIT */
#ifndef XDDX_DRM_H
#define XDDX_DRM_H
#include <stddef.h>
#include <stdint.h>
struct xddx_drm_ops {
    int (*open)(void *ctx, const char *driver, const char *busid, void **file);
    int (*close)(void *ctx, void *file);
    int (*ioctl)(void *ctx, void *file, uint32_t command, void *argument, uint32_t bytes);
    int (*map)(void *ctx, void *file, uint64_t offset, size_t bytes, void **address, void **lease);
    int (*unmap)(void *ctx, void *lease);
    long (*read)(void *ctx, void *file, void *buffer, size_t bytes);
};
struct xddx;
int xddx_drm_available(void);
int xddx_drm_fini(struct xddx *);
void *xddx_mmap(void *, size_t, int, int, int, int64_t);
int xddx_munmap(void *, size_t);
long xddx_drm_read(int, void *, size_t);
int xddx_drm_fd_valid(int);
#endif
