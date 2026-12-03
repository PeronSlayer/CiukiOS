/* SPDX-License-Identifier: GPL-2.0-only
 * CiukiOS (fx-gpuhist round 20): the client library of the ViRGE (5631) 3D session. No Mesa types: the original
 * Mesa 6.5.3 s3v client (sdk/mesa-historical/s3v_gl.c is its X-less DRI loader) reaches the kernel's DRI1 owner
 * (src/kernel/drivers/video/s3virge/s3v_3d_drm.c) only through this unit and the shared CiukiOS DRM transport
 * (the render3d exchange every family client uses: sdk/mesa/device.h cm_exchange).
 *
 * The kernel gives the client no mapping of the video memory (the same rule as the Savage and Riva 128 ports):
 * the upstream driver's direct stores through the framebuffer pointer (texture blocks, the CPU pixel routines of
 * the back and depth planes) land in a RAM shadow of the leased range, which this unit keeps coherent through
 * copied requests (UPLOAD/READ/CONTROL):
 *   - texture heap: gpuhist_s3v_wire_texture_touch (called by the original driver's extent check before it
 *     writes a texel) arms a diff; before the next stream the 4 KiB pages whose hash changed are uploaded (the
 *     heap is read once at open, so the first diff is exact);
 *   - CPU pixels: gpuhist_s3v_wire_cpu_plane (the span begin of the transport) refreshes a plane from the card
 *     when a stream ran since its last access, then records the touched byte range; it is uploaded before the
 *     next stream;
 *   - after every stream the planes the engine may have written are stale.
 * The DMA words of the original client are written to two RAM staging buffers (the "DMA buffers" of drmMapBufs);
 * a send uploads the used prefix of the named buffer into the kernel's granted staging buffer and submits it. */
#ifndef GPUHIST_S3V_SESSION_H
#define GPUHIST_S3V_SESSION_H

struct ciuki_w32_render3d_args;
typedef int (*gpuhist_s3v_exchange)(void *ctx, struct ciuki_w32_render3d_args *args, void *data);

struct gpuhist_s3v_layout {
    unsigned width, height, pitch;       /* the live mode, 16 bits per pixel (1555) */
    unsigned back, depth, texture, texture_bytes;
    unsigned vram_end;                   /* texture + texture_bytes: the addressable VRAM of the session */
    unsigned buffer[2];                  /* the kernel's granted staging buffer indices (0 for a QUERY) */
    unsigned windowed;
};
struct gpuhist_s3v_stats {
    unsigned submits, uploads, reads, diffs, upload_bytes, read_bytes, errors, rebinds, swaps, idles, presents,
             submit_bytes, cpu_planes;
    unsigned refused;                    /* round 28: streams the kernel refused (-EINVAL), each failing only itself */
};
#define GPUHIST_S3V_PLANE_FRONT 0u
#define GPUHIST_S3V_PLANE_BACK 1u
#define GPUHIST_S3V_PLANE_DEPTH 2u

/* QUERY: the layout a session would get, nothing opened. 0 or -errno (-EOPNOTSUPP: not a 15/16 bpp mode of an
 * active ViRGE owner). `windowed` asks as a window drawable's client does. */
int gpuhist_s3v_wire_query(gpuhist_s3v_exchange, void *ctx, unsigned width, unsigned height, unsigned windowed,
                           struct gpuhist_s3v_layout *out);
/* OPEN with the display lease (token, generation) of the process, then the shadow and the first heap read. For a
 * window drawable's client (`windowed` 1) the explicit windowed OPEN is sent; with `windowed` 2 a plain OPEN is
 * sent first and repeated as a windowed one when the kernel answers -EOPNOTSUPP (the request carries no window
 * flag: opengl32 hands the module its own OPEN). One session per process. */
int gpuhist_s3v_wire_open(gpuhist_s3v_exchange, void *ctx, unsigned token, unsigned generation, unsigned width,
                          unsigned height, unsigned windowed, struct gpuhist_s3v_layout *out);
/* A capability context's session: the same layout and shadow, a transport that accepts no stream. */
int gpuhist_s3v_wire_probe(const struct gpuhist_s3v_layout *);
/* Streams, planes and heap are idle and handed back (kernel CLOSE), the shadow is freed. */
int gpuhist_s3v_wire_close(void);
int gpuhist_s3v_wire_live(void);
int gpuhist_s3v_wire_windowed(void);
/* The lease was revoked (the first -EACCES of a lease-bound request marks the session lost); while lost every
 * request but CLOSE is accepted and discarded, as the other families' clients do. */
int gpuhist_s3v_wire_lost(void);
/* Another lease of the SAME layout: OPEN on it, check the answer, replay the heap and the CPU-written rows. 0, or
 * the kernel's -errno while the new lease activates (nothing changes, ask again), -ENODEV for another layout. */
int gpuhist_s3v_wire_rebind(unsigned token, unsigned generation, unsigned long long *replayed);

unsigned char *gpuhist_s3v_wire_shadow(unsigned *bytes);   /* [0, vram_end) plus the cursor tail */
unsigned char *gpuhist_s3v_wire_staging(unsigned slot);    /* GPUHIST_S3V_BUFFER_BYTES */
const struct gpuhist_s3v_layout *gpuhist_s3v_wire_layout(void);

int gpuhist_s3v_wire_submit(unsigned slot, unsigned bytes, const void *sarea, unsigned sarea_bytes);
int gpuhist_s3v_wire_idle(void);                           /* sync CPU writes, then drain (glFinish) */
int gpuhist_s3v_wire_drain(void);                          /* drain only (the CPU access lock) */
int gpuhist_s3v_wire_swap(void);                           /* full-screen lease: the kernel's own swap */
int gpuhist_s3v_wire_present_window(unsigned plane, unsigned out[4]); /* CIUKI_DRM_PRESENT_WINDOW */
int gpuhist_s3v_wire_present_plane(unsigned plane);         /* round 26: CIUKI_DRM_PRESENT_PLANE of a lease */
void gpuhist_s3v_wire_texture_touch(void);
/* The CPU is about to access [first, last) bytes of a plane (GPUHIST_S3V_PLANE_*). */
int gpuhist_s3v_wire_cpu_plane(unsigned plane, unsigned first, unsigned last);
void gpuhist_s3v_wire_stats(struct gpuhist_s3v_stats *);
int gpuhist_s3v_wire_error(void);                          /* the first transport error of the session */
/* fx-gpuhist round 28 (lead decision a, C): 1 once after a SUBMIT the kernel refused with -EINVAL (its verifier, or a
 * malformed request record), then 0; the transport drops that stream and continues (s3v_transport.c). */
int gpuhist_s3v_wire_take_refusal(void);
#endif
