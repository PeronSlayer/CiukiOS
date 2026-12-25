/* Native owner boundary for the pinned XvMC server. Private, no SDK ABI.
 * SPDX-License-Identifier: MIT */
#ifndef XDDX_NATIVE_XVMC_H
#define XDDX_NATIVE_XVMC_H
#include "xddx.h"
/* The caller holds the existing presenter reservation across the complete
 * bind/dispatch/cleanup operation. The callback validates that held authority
 * and the captured display generation; it does not acquire/release a lock.
 * retirement additionally proves that decoder/overlay/DMA
 * work cannot still touch a resource being destroyed. It cannot reenter the
 * server. The owner and ctx remain alive until unbind succeeds. */
typedef bool (*xddx_xvmc_authorize)(void *ctx, uint64_t generation, bool retirement);
int xddx_xvmc_bind(ScreenPtr, uint64_t generation, xddx_xvmc_authorize, void *ctx);
int xddx_xvmc_unbind(ScreenPtr);
XID xddx_xvmc_port(ScreenPtr, unsigned adaptor, unsigned port);
bool xddx_xvmc_busy(ScreenPtr);
/* A native visit/commit/retirement callback is in flight. Unlike busy(),
 * idle live contexts/children do not themselves refuse a retained VT. */
bool xddx_xvmc_transition_busy(ScreenPtr);
/* Explicit retained-owner rebinding, while the original screen is away.
 * Does not grant VT or authorize any hardware operation. */
int xddx_xvmc_rebind(ScreenPtr, uint64_t old_generation, uint64_t new_generation);
/* Kernel-only copied-storage boundary. The caller holds presenter exclusion;
 * visit is trusted server code, never a client-supplied function. Resolve the
 * actual typed, owned child and prove owner idle before invoking it. Same-screen
 * resource mutation, nested access and retirement refuse for the duration. No pointer
 * to the resolved resource may escape the visit. */
typedef int (*xddx_xvmc_visit)(ScreenPtr, void *child, bool subpicture, void *ctx);
int xddx_xvmc_access(ScreenPtr, ClientPtr, XID child, bool subpicture, xddx_xvmc_visit, void *ctx);
/* A decoder consumes up to three surfaces (target/past/future) atomically.
 * Resolve every owned ID and its common parent before entering trusted code.
 * The callback borrows the records only while the resource guard is held. */
typedef int (*xddx_xvmc_surfaces_visit)(ScreenPtr, void *const *children, unsigned count, void *ctx);
int xddx_xvmc_access_surfaces(ScreenPtr, ClientPtr, const XID *children, unsigned count,
                            xddx_xvmc_surfaces_visit, void *ctx);
/* As update_context below: stage work, then publish only infallible CPU
 * metadata after the final authority check, still under resource exclusion. */
typedef void (*xddx_xvmc_surfaces_commit)(void *const *children, unsigned count, void *ctx);
int xddx_xvmc_update_surfaces(ScreenPtr, ClientPtr, const XID *children, unsigned count,
                            xddx_xvmc_surfaces_visit, xddx_xvmc_surfaces_commit, void *ctx);
/* Mixed surface/subpicture operations (for example XvMC blend) must resolve
 * all typed children under the same guard and original context. */
int xddx_xvmc_access_children(ScreenPtr, ClientPtr, const XID *children,
                            const bool *subpictures, unsigned count,
                            xddx_xvmc_surfaces_visit, void *ctx);
/* Mixed-child CPU publication follows the same final authority check and
 * infallible, non-reentrant commit contract as update_surfaces. */
int xddx_xvmc_update_children(ScreenPtr, ClientPtr, const XID *children,
                            const bool *subpictures, unsigned count,
                            xddx_xvmc_surfaces_visit, xddx_xvmc_surfaces_commit, void *ctx);
/* Context operations borrow the same typed-resource and presenter guard. */
typedef int (*xddx_xvmc_context_visit)(ScreenPtr, void *context, void *ctx);
int xddx_xvmc_access_context(ScreenPtr, ClientPtr, XID context, xddx_xvmc_context_visit, void *ctx);
/* A CPU state update stages under the same guard, then commits only after
 * the client/VT/owner postcheck. commit is trusted, infallible CPU copying:
 * no allocation, device/owner callback or server reentry. A resource borrowed
 * during staging stays valid through commit; no borrowed pointer may survive
 * this complete update invocation. */
typedef void (*xddx_xvmc_context_commit)(void *context, void *ctx);
int xddx_xvmc_update_context(ScreenPtr, ClientPtr, XID context, xddx_xvmc_context_visit,
                            xddx_xvmc_context_commit, void *ctx);
/* Reset only after all screens unbind and the resource database resets. */
void xddx_xvmc_reset(void);
#endif
