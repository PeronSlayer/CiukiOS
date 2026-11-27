/* SPDX-License-Identifier: MIT
 * The matching historical server's libdrm imports on the SHARED DRI1
 * device. This is an in-kernel server adapter, never a user fd interface.
 * Binding does not admit commands, map registers or nominate a GPU. */
#ifndef CIUKI_HISTORICAL_DRI_BACKEND_H
#define CIUKI_HISTORICAL_DRI_BACKEND_H
#include "dri_loader.h"
#include "../drm/dri1_server.h"
struct gpuhist_dri_backend {
    struct gpuhist_dri_loader loader;
    struct dri1_server *server;
    void *family; /* private original-DDX adapter pins backend teardown */
    struct xddx *port;
    unsigned long generation;
    void *ctx;
    /* Must resolve the real native transport's current process/file owner,
     * or zero on failure. An X ClientRec index is not this identity. */
    uint32_t (*caller)(void *);
    struct gpuhist_dri_version *versions; /* self-contained libdrm copies */
    drmBufMapPtr buffers; /* owned native descriptor; staging only */
    drmBufPtr buffer_list; /* owned independently of the returned record */
    drm_context_t *reserved;
    drm_context_t reserved_storage[1]; /* no allocation in teardown */
    struct {
        const void *client; /* authenticated native identity, never dereferenced */
        uint64_t generation;
        uint32_t owner; /* real kernel transport file token */
    } clients[DRI1_SERVER_CONTEXTS];
};
/* Trusted physical-owner input. The existing native screen and modern
 * driverPrivate are borrowed, never created or replaced by historical DRI. */
struct gpuhist_dri_screen_config {
    struct xddx *port;
    ScrnInfoPtr scrn;
    unsigned device, bus, slot, function;
};
struct gpuhist_dri_transport;
Bool gpuhist_dri_backend_bind(struct gpuhist_dri_backend *, struct dri1_server *, uint32_t (*)(void *), void *);
Bool gpuhist_dri_backend_unbind(struct gpuhist_dri_backend *);
Bool gpuhist_dri_backend_preclose(int);
Bool gpuhist_dri_backend_quiescent(int);
Bool gpuhist_dri_backend_resource_begin(int, uint32_t context, uint32_t drawable);
void gpuhist_dri_backend_resource_end(void);
Bool gpuhist_dri_backend_sarea_layout(unsigned private_offset);
int gpuhist_drmAvailable(void);
int gpuhist_drmOpen(const char *, const char *);
int gpuhist_drmClose(int);
drmVersionPtr gpuhist_drmGetVersion(int);
void gpuhist_drmFreeVersion(drmVersionPtr);
int gpuhist_drmSetBusid(int, const char *);
int gpuhist_drmAddMap(int, drm_handle_t, drmSize, drmMapType, drmMapFlags, drm_handle_t *);
int gpuhist_drmMap(int, drm_handle_t, drmSize, drmAddressPtr);
int gpuhist_drmUnmap(drmAddress, drmSize);
drm_context_t *gpuhist_drmGetReservedContextList(int, int *);
void gpuhist_drmFreeReservedContextList(drm_context_t *);
int gpuhist_drmCreateContext(int, drm_context_t *);
int gpuhist_drmDestroyContext(int, drm_context_t);
int gpuhist_drmSetContextFlags(int, drm_context_t, drm_context_tFlags);
int gpuhist_drmAddContextTag(int, drm_context_t, void *);
int gpuhist_drmDelContextTag(int, drm_context_t);
void *gpuhist_drmGetContextTag(int, drm_context_t);
int gpuhist_drmCreateDrawable(int, drm_drawable_t *);
int gpuhist_drmDestroyDrawable(int, drm_drawable_t);
int gpuhist_drmAuthMagic(int, drm_magic_t);
int gpuhist_drmGetLock(int, drm_context_t, drmLockFlags);
int gpuhist_drmUnlock(int, drm_context_t);
int gpuhist_drmInstallSIGIOHandler(int, void (*)(int, void *, void *));
int gpuhist_drmRemoveSIGIOHandler(int);
int gpuhist_drmAddBufs(int, int, int, drmBufDescFlags, int);
drmBufMapPtr gpuhist_drmMapBufs(int);
int gpuhist_drmUnmapBufs(drmBufMapPtr);
int gpuhist_drmCommandWrite(int, unsigned long, void *, unsigned long);
#endif
