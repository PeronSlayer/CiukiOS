/* Native entry points for glxdri.c 1.7.7's per-client lifetimes.
 * Private kernel interface. Mesa core objects stay with their frontend;
 * these mandatory callbacks are the real provider, never success stubs.
 * SPDX-License-Identifier: MIT */
#ifndef XDDX_GLX_DRI_H
#define XDDX_GLX_DRI_H
#include "xddx.h"
#include "xddx_protocol.h"
struct xddx_glx_context;
struct xddx_glx_drawable;
struct xddx_glx_core {
    void *ctx;
    void *(*create_context)(void *, unsigned hw, void *share);
    int (*destroy_context)(void *, void *);
    void *(*create_drawable)(void *, unsigned hw);
    int (*destroy_drawable)(void *, void *);
    int (*bind)(void *, void *context, void *draw, void *read);
    int (*unbind)(void *, void *context);
    int (*swap)(void *, void *drawable);
};
int xddx_glx_context_create(ScreenPtr, ClientPtr, VisualID, const struct xddx_glx_core *,
                            struct xddx_glx_context *share, struct xddx_glx_context **);
int xddx_glx_context_destroy(ClientPtr, struct xddx_glx_context *);
int xddx_glx_drawable_create(ScreenPtr, ClientPtr, DrawablePtr, const struct xddx_glx_core *,
                             struct xddx_glx_drawable **);
int xddx_glx_drawable_destroy(ClientPtr, struct xddx_glx_drawable *);
int xddx_glx_make_current(ClientPtr, struct xddx_glx_context *, struct xddx_glx_drawable *draw,
                          struct xddx_glx_drawable *read);
int xddx_glx_lose_current(ClientPtr, struct xddx_glx_context *);
int xddx_glx_swap(ClientPtr, struct xddx_glx_drawable *);
int xddx_glx_client_close(ClientPtr);
bool xddx_glx_screen_busy(ScreenPtr);
/* Retained provider roots for the common module-unload scan. */
unsigned xddx_glx_references(uint32_t lo, uint32_t hi);
/* The identity is a kernel-owned DRM file personality, never a user VA.
 * Frontend calls the real Mesa method before its COMMIT/BIND/SWAP ack. */
struct cm_i810_glx_wire;
int xddx_glx_remote_request(ScreenPtr, const void *identity, struct cm_i810_glx_wire *, uint32_t bytes);
bool xddx_glx_remote_screen_busy(ScreenPtr);
unsigned xddx_glx_remote_references(uint32_t lo, uint32_t hi);
#endif
