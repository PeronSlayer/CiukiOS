/* SPDX-License-Identifier: MIT
 * CiukiOS glue between the whole Utah-GLX NV03 driver and the Riva 128 kernel
 * module. It replaces the dlsym-built glxsym hardware table (glx_symbols.c,
 * riva_symbols.c) with this attachment and routes the driver's FIFO stores to
 * a copied capture. No kernel/MMIO access happens here. */
#ifndef CIUKI_RIVA_GLUE_H
#define CIUKI_RIVA_GLUE_H
#include "riva_capture.h"

#define CIUKI_RIVA_CAPTURE_PAIRS 4096u

struct ciuki_riva_transport {
    void *ctx;
    /* Copied, ordered pairs. Returns 0 on success, a negative errno otherwise.
     * The glue keeps no pointer after the call. */
    int (*submit)(void *ctx, const struct ciuki_riva_pair *pairs, unsigned int count);
    /* Wait until the engine drained every accepted submission. 0 = idle. */
    int (*idle)(void *ctx);
    /* fx-gpuhist round 16 (riva_client.c); both optional. cpu_plane: before the glue hands out
     * a pixel of plane 0..2 (front, back, depth) at row y: refresh/record it (0 or -errno; an
     * error reads zero and writes to scratch). texture_touch: the driver took an address in
     * the texture heap, so texels may be written before the next stream. */
    int (*cpu_plane)(void *ctx, unsigned plane, unsigned y);
    void (*texture_touch)(void *ctx);
};

struct ciuki_riva_config {
    unsigned int ram_kbytes;
    unsigned int bpp;                  /* 15 only: RGB 5-5-5 in 16-bit words (XFree86 nv, NV03) */
    unsigned int width, height;
    unsigned int pitch_colour;         /* CurrentState->pitch1, bytes */
    unsigned int pitch_depth;          /* CurrentState->pitch3, bytes */
    unsigned int buffer_offset[5];     /* front, back, depth, texture, cache */
    void *linear_base;                 /* leased CPU view of the frame buffer */
    unsigned int linear_size;
    /* fx-gpuhist round 20: a windowed session (the kernel hands the 2D objects back to the desktop after every
     * request and forgets the 3D state the verifier held): the glue replays the surfaces, the triangle object's
     * state and the clip at the head of every stream after the first. */
    unsigned int windowed;
    struct ciuki_riva_transport transport;
};

/* The attachment the embedding X server hands to the original selection path
 * (glxHookSVGAServerSymbols/nvHookServerSymbols receive it as their handle).
 * server points at the X-server services in the XFree86 3.3 layouts of the
 * pinned xc-headers (GlxDriverSyms): only its non-hardware services are used. */
struct ciuki_riva_attachment {
    const struct ciuki_riva_config *config;
    const void *server; /* const GlxDriverSyms * */
};

/* Called by the embedding server before GlxExtensionInit. */
int ciuki_riva_register(const struct ciuki_riva_attachment *);

/* Totals since the process started (never reset by a session): FIFO pairs recorded, triangles the
 * driver triggered (FogAndIndex draw bits), CPU pixel accesses of the software fallbacks, and (round 20,
 * windowed sessions) the pairs of the state replays the glue put at the head of the streams. */
struct ciuki_riva_glue_stats { unsigned long long pairs, draws, cpu_pixels, replayed_pairs; };
void ciuki_riva_glue_stats(struct ciuki_riva_glue_stats *);

/* Capture state, for the host tests and the module. */
unsigned int ciuki_riva_capture_count(void);
int ciuki_riva_capture_error(void);
int ciuki_riva_flush(void);
void ciuki_riva_reset(void);
#endif
