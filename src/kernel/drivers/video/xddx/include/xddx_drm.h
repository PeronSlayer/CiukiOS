/* Native DRM file personality. Private kernel interface. SPDX-License-Identifier: MIT */
#ifndef XDDX_DRM_H
#define XDDX_DRM_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
/* An alias created by an ioctl (Intel's original GEM_MMAP, for example).
 * The server reserves its bookkeeping before entering the provider. A
 * returned lease is retained even on ioctl failure, for checked cleanup. */
struct xddx_drm_ioctl_map {
    void *address, *lease;
    size_t bytes;
};
struct xddx_drm_ops {
    /* A non-NULL file on error is a retained cleanup token, kept for fini.
     * close/unmap consume their token only on success; a provider whose
     * underlying object was consumed must make a cleanup retry safe. */
    int (*open)(void *ctx, const char *driver, const char *busid, void **file);
    int (*close)(void *ctx, void *file);
    /* The driver's result (Linux drm_ioctl's: 0 or a positive value the
     * caller receives unchanged), or a negative errno. */
    int (*ioctl)(void *ctx, void *file, uint32_t command, void *argument, uint32_t bytes);
    /* A returned lease is retained on error too, as for ioctl_mapped. */
    int (*map)(void *ctx, void *file, uint64_t offset, size_t bytes, void **address, void **lease);
    int (*unmap)(void *ctx, void *lease);
    long (*read)(void *ctx, void *file, void *buffer, size_t bytes);
    int (*ioctl_mapped)(void *ctx, void *file, uint32_t command, void *argument,
                        uint32_t bytes, struct xddx_drm_ioctl_map *mapping);
    int (*ready)(void *ctx, void *file);
    /* Required by a native BO library with process-fatal invariants. The
     * caller already holds this owner's guarded execution scope. This
     * callback contains the device and never returns to the failed code. */
    void (*fatal)(void *ctx, int error) __attribute__((noreturn));
    /* fx-intelops round 4: a Linux DRIVER_LEGACY (DRI1) module. Its DDX
     * drives the engine itself (XAA and the ring under the DRM lock; the
     * module only dispatches its clients' DMA), so the server keeps the
     * legacy recovery profile of a DDX without a DRM provider (server.c
     * checked_profile): a failed start leaves the VT as a failed server
     * start does, and a fault is cleared at the next close/enter/leave
     * once the owner's stop proof (release_ready) holds. */
    bool legacy;
};
struct xddx;
int xddx_drm_available(void);
int xddx_drm_fini(struct xddx *);
void *xddx_mmap(void *, size_t, int, int, int, int64_t);
int xddx_munmap(void *, size_t);
long xddx_drm_read(int, void *, size_t);
/* fx-intelops round 5: libdrm 2.4.110 drmGetKeyFromFd's answer (the
 * descriptor's st_rdev): the server's one DRM device, 0 for a closed or
 * unknown descriptor (fstat fails, st_rdev stays 0). */
unsigned long xddx_drm_key(int fd);
/* A KMS DDX's DRM master without the DRI1 lock SAREA (drm.c; the DRI1
 * DRIOpenDRMMaster and DRIMasterFD are dri.c's, xorg-server 1.7.7). */
struct _ScrnInfoRec;
int xddx_kms_open_master(struct _ScrnInfoRec *scrn, unsigned long sarea, const char *busid, const char *name);
int xddx_kms_master_fd(struct _ScrnInfoRec *scrn);
/* A BO library's mapping of a GEM_MMAP offset, released by its record.
 * Plain munmap cannot select these views by a possibly shared address. */
void *xddx_drm_map_view(int fd, int64_t offset, size_t bytes, void **view);
int xddx_drm_unmap_view(void *view, void *address, size_t bytes);
int xddx_drm_fd_valid(int);
void *xddx_drm_file_of(int);
int xddx_drm_ready(int);
#endif
