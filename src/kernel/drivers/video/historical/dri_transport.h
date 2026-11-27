/* SPDX-License-Identifier: MIT
 * Private copied transport on the existing DRI1 server/device. Every call
 * holds the SAME display reservation; this service acquires no other lock,
 * device, mapping or hardware authority. No public wire/API lives here. */
#ifndef CIUKI_GPUHIST_DRI_TRANSPORT_H
#define CIUKI_GPUHIST_DRI_TRANSPORT_H
#include "../drm/dri1_server.h"
#include "../drm/drm.h"

struct gpuhist_dri_file {
    const void *identity; /* retained kernel per-open record, never dereferenced */
    uint32_t process;
    uint32_t owner;
    uint32_t magic;
    bool authenticated;
    bool closing;
    bool closed;
};
struct gpuhist_dri_transport {
    struct dri1_server *server;
    uint32_t generation;
    uint32_t used;
    uint32_t next_owner;
    uint32_t next_magic;
    uint32_t current; /* 0: none, 1..CONTEXTS: file, CONTEXTS+1: trusted server */
    bool copying; /* no scope/lifetime reentry across a fallible callback */
    bool closing; /* permanent admission stop until successful retirement */
    bool retiring; /* provider callbacks cannot retire or unbind recursively */
    struct drm_user_copy user; /* copied per request; ctx lives through leave */
    struct gpuhist_dri_file files[DRI1_SERVER_CONTEXTS];
};
/* Starts zeroed; bind before the server's first open, as sole file-token
 * issuer for this server binding. Bind pins server close/unbind. Backends
 * and the physical owner must retain both records through transport unbind. */
int gpuhist_dri_transport_bind(struct gpuhist_dri_transport *, struct dri1_server *);
/* All files closed, no request active; unbind before server close/unbind.
 * Global preclose may run first, then file close reuses its drain proof. */
int gpuhist_dri_transport_unbind(struct gpuhist_dri_transport *);
/* Native backend/display-owner close, never a client request. No active
 * request scope may survive this call. Stop admission, prove full idle and
 * ALL alias revocation through this SAME server, then close every retained
 * file and unbind. Failure retains the complete transport for retry after
 * generation loss. No allocation, DIX/tag destruction or per-file callback
 * follows the global proof. Original native destructors run afterward. */
int gpuhist_dri_transport_retire(struct gpuhist_dri_transport *);
/* Kernel-only identity and process arguments, supplied from the actual open
 * file and caller, NEVER from a client record, fd number, XID or context.
 * Tokens and identity tombstones are not reused within a bind. A failed
 * close retains the per-open record until retry succeeds, also after loss. */
int gpuhist_dri_file_open(struct gpuhist_dri_transport *, const void *identity,
                         uint32_t process, uint32_t *owner);
int gpuhist_dri_file_close(struct gpuhist_dri_transport *, const void *identity, uint32_t process);
int gpuhist_dri_file_magic(struct gpuhist_dri_transport *, const void *identity,
                          uint32_t process, uint32_t *magic);
/* dri1_server_config.auth, through the owner's ctx forwarder. ONLY the
 * trusted native DRI authentication path calls this; no user command may
 * dispatch it directly. A client scope can authenticate only its own file;
 * an explicit trusted-server scope may authenticate any pending file. */
int gpuhist_dri_transport_auth(void *, uint32_t magic);
/* Native auth preflight ONLY: resolve the current scoped file (or explicit
 * server scope) against this pending magic, without granting any authority
 * or consuming it. Output is unchanged on error. The native backend must
 * check its client/generation/association before calling auth. */
int gpuhist_dri_transport_auth_caller(void *, uint32_t magic, uint32_t *owner);
/* Per-request scopes, no nesting. Unauthenticated client scopes permit the
 * original native auth handshake, but caller/copies/uploads fail until auth.
 * The real transport supplies its own drm_user_copy; NEVER trust a client
 * callback. No scope implies caller == 0, never the reserved server owner. */
int gpuhist_dri_transport_enter(struct gpuhist_dri_transport *, const void *identity,
                               uint32_t process, const struct drm_user_copy *);
int gpuhist_dri_transport_enter_server(struct gpuhist_dri_transport *);
/* Validate the existing trusted scope during native ScreenInit, before fd open. */
int gpuhist_dri_transport_server_scope(struct gpuhist_dri_transport *);
/* Refuses during user copying OR a copied DMA submission. Keep the real
 * caller/user-copy context pinned until the family's submission returns. */
int gpuhist_dri_transport_leave(struct gpuhist_dri_transport *);
uint32_t gpuhist_dri_transport_caller(void *); /* gpuhist_dri_backend.caller */
int gpuhist_dri_transport_context(void *, unsigned owner, int context);
/* dri1_dma_platform copy callbacks, through the owner's ctx forwarder.
 * Client addresses are 32-bit; no kernel alias is accepted as a fallback.
 * Every actual user access goes through the scoped drm_user_copy. */
int gpuhist_dri_transport_copy_from(void *, void *kernel, const void *client, size_t);
int gpuhist_dri_transport_copy_to(void *, void *client, const void *kernel, size_t);
/* The owner's copied UPLOAD: private kernel entry, no opcode or ABI change.
 * Copies once to temporary storage, then revalidates before committing to
 * the same file's granted, nonpending staging buffer. No DMA or MMIO write. */
int gpuhist_dri_transport_upload(struct gpuhist_dri_transport *, int context,
                                unsigned index, unsigned offset, uint32_t address, unsigned bytes);
#endif
