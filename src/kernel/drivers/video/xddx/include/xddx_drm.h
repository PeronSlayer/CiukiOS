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
/* A BO library's mapping of a GEM_MMAP offset, released by its record.
 * Plain munmap cannot select these views by a possibly shared address. */
void *xddx_drm_map_view(int fd, int64_t offset, size_t bytes, void **view);
int xddx_drm_unmap_view(void *view, void *address, size_t bytes);
int xddx_drm_fd_valid(int);
void *xddx_drm_file_of(int);
struct _ScrnInfoRec;
int xddx_drm_master_open(struct _ScrnInfoRec *, unsigned long, const char *, const char *);
int xddx_drm_master_fd(struct _ScrnInfoRec *);
#endif
