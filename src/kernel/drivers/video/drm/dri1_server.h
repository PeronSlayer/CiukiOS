/* SPDX-License-Identifier: MIT
 * Native X server services of the existing DRI1 DMA device. Not a DRM
 * template, PCI owner, user mapping API or second DMA/interrupt core.
 * All calls run under the display/DRM reservation. The kernel owner, not
 * an fd, XID or SAREA, supplies the authenticated file/process identity. */
#ifndef CIUKI_DRI1_SERVER_H
#define CIUKI_DRI1_SERVER_H
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#define DRI1_SERVER_CONTEXTS 256u
#define DRI1_SERVER_DRAWABLES 256u
struct drm_device;
struct dri1_server_context {
    uint32_t id, owner, flags;
    void *tag;
    bool live;
    /* fx-gpuhist round 22: a context the KERNEL made for its own frontend client (dri1_server_context_create_kernel),
     * not one the native DRI module made for an X client: it has no DRIContextPriv tag and never takes part in the
     * module's DRISwapContext (the physical driver hands the engine between 2D and 3D itself). */
    bool kernel;
};
struct dri1_server_drawable { uint32_t id, owner; };
struct dri1_server_version {
    int major, minor, patchlevel;
    const char *date, *description; /* immutable owner-pinned metadata */
};
struct dri1_server_config {
    uint32_t generation, owner;
    uint32_t framebuffer, framebuffer_bytes;
    uint32_t registers, register_bytes; /* exact already pinned physical extent */
    const struct dri1_server_version *version; /* absent means unavailable */
    const char *driver, *busid; /* immutable, owner-pinned strings */
    void *ctx;
    /* The transport's real authentication lookup. No magic is accepted
     * merely because it is nonzero or matches a server context/XID. */
    int (*auth)(void *, uint32_t magic);
    /* Revoke every CLIENT alias before any context/SHM teardown. Retried
     * after failure, including after generation loss; success is a proof. */
    int (*revoke)(void *);
    /* Required per-file cleanup on THIS device: full idle, revoke aliases,
     * reclaim grants and original family locks. No success default. Called
     * after closing admission, including after owner generation loss. */
    int (*reclaim)(void *, unsigned owner);
    /* Optional native-server family initialization and existing PCI-owner
     * bus-master service. Neither callback grants client submission access. */
    int (*command)(void *, unsigned, const void *, size_t);
    int (*bus_master)(void *);
};
struct dri1_server {
    struct drm_device *device;
    void *file_transport; /* one private copied transport pins close/unbind */
    struct dri1_server_config config;
    struct dri1_server_context contexts[DRI1_SERVER_CONTEXTS];
    struct dri1_server_drawable drawables[DRI1_SERVER_DRAWABLES];
    struct { uint32_t owner; bool drained; } closed_files[DRI1_SERVER_CONTEXTS];
    uint32_t next_context, next_drawable, locked, current;
    uint32_t maps, fd;
    uint32_t resource_depth; /* paired DIX pre-unlink/destructor scope */
    bool open, bus_set, shm_added, frame_added, closing, drained, dispatch;
    bool buffers_added, table_added, buffers_mapped;
    void (*swap)(int, void *, void *);
};
int dri1_server_bind(struct dri1_server *, struct drm_device *, const struct dri1_server_config *);
int dri1_server_unbind(struct dri1_server *);
int dri1_server_live(struct dri1_server *);
int dri1_server_sarea_layout(struct dri1_server *, uint32_t private_offset);
int dri1_server_open(struct dri1_server *, const char *, const char *);
int dri1_server_busid(struct dri1_server *, const char *);
int dri1_server_addmap(struct dri1_server *, uint32_t, uint32_t, unsigned, unsigned, uint32_t *);
int dri1_server_map(struct dri1_server *, uint32_t, uint32_t, void **);
int dri1_server_unmap(struct dri1_server *, void *, uint32_t);
/* preclose closes admission first; idle THEN revoke. On failure the DMA
 * device is quarantined and EVERY allocation, tag and map stays pinned. */
int dri1_server_preclose(struct dri1_server *);
int dri1_server_quiescent(struct dri1_server *);
/* Under the display reservation: close admission, prove idle and prepare
 * this context's lock BEFORE DIX unlink. Supply one context/drawable ID,
 * or both zero for fullscreen with no remaining drawable. Nested scopes
 * share the proof; end reopens only scoped admission.
 * No file is closed, grant revoked or permanent idle proof cached here. */
int dri1_server_resource_begin(struct dri1_server *, uint32_t context, uint32_t drawable);
int dri1_server_resource_end(struct dri1_server *);
int dri1_server_close(struct dri1_server *);
int dri1_server_auth(struct dri1_server *, uint32_t);
int dri1_server_context_create(struct dri1_server *, uint32_t owner, uint32_t *);
/* The same context for a kernel frontend's own client (fx-gpuhist round 22): lockable without a DRI module tag and never
 * passed to the swap handler. The lock, the current-context record and the SHM word keep the same rules. */
int dri1_server_context_create_kernel(struct dri1_server *, uint32_t owner, uint32_t *);
int dri1_server_context_destroy(struct dri1_server *, uint32_t);
int dri1_server_context_flags(struct dri1_server *, uint32_t, unsigned);
int dri1_server_context_tag(struct dri1_server *, uint32_t, void *, bool remove);
void *dri1_server_context_gettag(struct dri1_server *, uint32_t);
int dri1_server_context_owned(struct dri1_server *, uint32_t owner, int hardware_context);
/* Pure retained-state predicate for an active copied DMA submission. Both
 * the kernel lock/current-context record and SHM word must agree. No
 * dri1_dma_live recursion, no user field can grant ownership. */
int dri1_server_context_locked(void *, unsigned owner, int hardware_context);
/* Kernel file identity, never a native client index. Closed tokens cannot
 * reopen within this binding. Cleanup retains resources on failure and is
 * retryable independently of admission/liveness. */
int dri1_server_owner_live(void *, unsigned owner);
int dri1_server_client_close(struct dri1_server *, uint32_t owner);
int dri1_server_drawable_create(struct dri1_server *, uint32_t owner, uint32_t *);
int dri1_server_drawable_destroy(struct dri1_server *, uint32_t);
int dri1_server_lock(struct dri1_server *, uint32_t, unsigned);
int dri1_server_unlock(struct dri1_server *, uint32_t);
int dri1_server_addbufs(struct dri1_server *, int count, int bytes, unsigned flags, unsigned long start);
int dri1_server_buffer_count(struct dri1_server *);
int dri1_server_mapbufs(struct dri1_server *, unsigned expected_count);
int dri1_server_buffer(struct dri1_server *, unsigned index, int *bytes, void **staging);
int dri1_server_unmapbufs(struct dri1_server *);
int dri1_server_command(struct dri1_server *, unsigned, const void *, size_t);
int dri1_server_bus_master(struct dri1_server *);
/* Native equivalent of the old SIGIO callback registration. Context
 * switches are synchronous under this reservation, never Unix signals or
 * an extra interrupt handler. Historical libdrm returns 1/0 here. */
int dri1_server_handler(struct dri1_server *, void (*)(int, void *, void *));
#endif
