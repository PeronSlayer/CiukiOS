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
};
struct dri1_server {
    struct drm_device *device;
    struct dri1_server_config config;
    struct dri1_server_context contexts[DRI1_SERVER_CONTEXTS];
    struct dri1_server_drawable drawables[DRI1_SERVER_DRAWABLES];
    uint32_t next_context, next_drawable, locked, current;
    uint32_t maps, fd;
    bool open, bus_set, shm_added, frame_added, closing, drained, dispatch;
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
int dri1_server_close(struct dri1_server *);
int dri1_server_auth(struct dri1_server *, uint32_t);
int dri1_server_context_create(struct dri1_server *, uint32_t owner, uint32_t *);
int dri1_server_context_destroy(struct dri1_server *, uint32_t);
int dri1_server_context_flags(struct dri1_server *, uint32_t, unsigned);
int dri1_server_context_tag(struct dri1_server *, uint32_t, void *, bool remove);
void *dri1_server_context_gettag(struct dri1_server *, uint32_t);
int dri1_server_context_owned(struct dri1_server *, uint32_t owner, int hardware_context);
int dri1_server_drawable_create(struct dri1_server *, uint32_t owner, uint32_t *);
int dri1_server_drawable_destroy(struct dri1_server *, uint32_t);
int dri1_server_lock(struct dri1_server *, uint32_t, unsigned);
int dri1_server_unlock(struct dri1_server *, uint32_t);
/* Native equivalent of the old SIGIO callback registration. Context
 * switches are synchronous under this reservation, never Unix signals or
 * an extra interrupt handler. Historical libdrm returns 1/0 here. */
int dri1_server_handler(struct dri1_server *, void (*)(int, void *, void *));
#endif
