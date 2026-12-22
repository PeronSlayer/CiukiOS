/* SPDX-License-Identifier: MIT
 * CiukiOS addition: Intel740 renderer inside Mesa 6.5.3 (owner decision
 * 2026-11-26: renderers without a complete historical source are completed in
 * Mesa 6.5.3; no upstream i740 driver exists). Structure after the same-era
 * Mesa 6.5.3 i810/savage drivers (t_vertex hardware vertices, tnl render
 * callbacks, swrast fallback); grammar from docs/design/i740-3d-commands.md.
 * Every change relative to upstream Mesa is listed in PATCHES.md. */
#ifndef CIUKI_I740_CONTEXT_H
#define CIUKI_I740_CONTEXT_H
#include <stdint.h>

/* What the kernel's 3D session grants (the DRM QUERY/OPEN reply). */
struct i740_target {
    unsigned width, height, pitch;     /* full-screen surfaces, 16 bits per pixel */
    uint32_t front, back, depth;       /* local-memory byte offsets */
    uint32_t texture_bus, texture_bytes; /* the AGP texture range */
    /* fx-i740 round 5: contexts whose key is the same (the device: the DRI
     * loader passes cm_display.opaque) share one texture memory manager over
     * the range; NULL gives the context its own. */
    void *heap_key;
};
/* The transport: the kernel copies, verifies and executes every stream. */
struct i740_transport {
    void *ctx;
    int (*submit)(void *ctx, const uint32_t *words, unsigned dwords);
    /* copies bytes into the texture range at a byte offset from texture_bus */
    int (*upload)(void *ctx, uint32_t offset, const void *bytes, unsigned n);
    int (*idle)(void *ctx);
};
struct __GLcontextRec;
struct __GLcontextModesRec;
/* Creates a Mesa 6.5.3 context whose hardware path is the i740. The caller
 * owns the framebuffer (its renderbuffers serve the software fallback). */
struct __GLcontextRec *i740_create_context(const struct __GLcontextModesRec *visual,
                                         struct __GLcontextRec *share,
                                         const struct i740_target *, const struct i740_transport *);
void i740_destroy_context(struct __GLcontextRec *);
/* Copies the back buffer to the front (the swap) and submits. */
int i740_swap_buffers(struct __GLcontextRec *);
/* The kernel session is admitted again (sdk/mesa/device.c: a paused lease
 * resumed on the session it kept, or a reopened session): another user may
 * have driven the engine, so every register, buffer record and texture
 * binding is sent again before the next primitive. Texture memory is
 * restored by the device's replay. */
void i740_context_lost(struct __GLcontextRec *);
/* fx-chromefin part 16: the kernel session was reopened (a new client,
 * cm_device_follow): nothing of the old session's pending stream is
 * submitted to the new one. A resumed session keeps its stream. */
void i740_session_lost(struct __GLcontextRec *);
/* Software fallback reasons now active (0: the hardware path). */
unsigned i740_fallback_reasons(struct __GLcontextRec *);
/* Diagnostics for probes: streams submitted, dwords, fallbacks entered, last error. */
struct i740_stats { unsigned streams, dwords, fallbacks, uploads; int error;
    /* fx-i740 round 5: the device's texture memory: textures evicted, textures
     * left non-resident (software), textures resident now and their bytes */
    unsigned evictions, refusals, resident; uint32_t resident_bytes; };
void i740_get_stats(struct __GLcontextRec *, struct i740_stats *);
#endif
