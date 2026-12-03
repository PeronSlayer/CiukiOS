/* SPDX-License-Identifier: GPL-2.0-only
 * CiukiOS (fx-tridentxp round 3): the client library of the Trident 3D session. No Mesa types: the Mesa 6.5.3
 * trident driver (sdk/mesa-historical/trident_gl.c is its X-less DRI loader) reaches the kernel's DRI1 owner
 * (src/kernel/drivers/video/trident/trident_3d_drm.c) only through this unit and the shared CiukiOS DRM transport
 * (the render3d exchange every family client uses: sdk/mesa/device.h cm_exchange).
 *
 * The kernel gives the client no mapping of the video memory (the rule of the Savage, Riva 128 and ViRGE ports):
 * the driver's CPU stores through the framebuffer pointer (texels of the Blade texture heap, the CPU pixel routines
 * of the planes) land in a RAM shadow of the leased range [0, vram_end), kept coherent through copied requests:
 *   - gpuhist_trident_wire_cpu_begin (the driver's CPU access lock): the engine drains, every plane a stream wrote
 *     since its last access is read back, and every region's 4 KiB pages are hashed;
 *   - gpuhist_trident_wire_cpu_end: the pages whose hash changed are uploaded (texture heap, front, back, depth);
 *   - after every stream the planes are stale.
 * A windowed session never reads or writes the front plane (the desktop's pixels).
 * Streams are staged in two RAM buffers (Blade: struct gpuhist_trident_pair records; XP: command-DMA words); a
 * submit uploads the used prefix into the kernel's granted staging buffer and submits it. */
#ifndef GPUHIST_TRIDENT_CLIENT_H
#define GPUHIST_TRIDENT_CLIENT_H

struct ciuki_w32_render3d_args;
typedef int (*gpuhist_trident_exchange)(void *ctx, struct ciuki_w32_render3d_args *args, void *data);

struct gpuhist_trident_layout {
    unsigned chipset;                    /* PCI device ID: Blade or XP engine */
    unsigned width, height, pitch, cpp;  /* the live mode, 16 or 32 bits per pixel */
    unsigned depth_bits;                 /* 16, or 24 (in a 32-bit slot) */
    unsigned back, depth, texture, texture_bytes;
    unsigned vram_end;                   /* depth + plane: the addressable VRAM of the session */
    unsigned buffer[2];                  /* the kernel's granted staging buffer indices (0 for a QUERY) */
    unsigned windowed;
    unsigned front_x1r5g5b5;             /* round 9: the screen plane is the desktop's X1R5G5B5 (16 bpp only) */
};
struct gpuhist_trident_stats {
    unsigned submits, uploads, reads, upload_bytes, read_bytes, errors, rebinds, swaps, idles, presents,
             submit_bytes, cpu_accesses;
};

int gpuhist_trident_wire_query(gpuhist_trident_exchange, void *ctx, unsigned width, unsigned height, unsigned bits,
                               unsigned windowed, struct gpuhist_trident_layout *out);
/* OPEN with the display lease (token, generation); `bits` is the colour depth the caller asks (16 or 32).
 * windowed: 0 lease, 1 window drawable, 2 a plain OPEN repeated as a windowed one on -EOPNOTSUPP. */
int gpuhist_trident_wire_open(gpuhist_trident_exchange, void *ctx, unsigned token, unsigned generation,
                              unsigned width, unsigned height, unsigned bits, unsigned windowed,
                              struct gpuhist_trident_layout *out);
/* A capability context's session: the same layout and shadow, a transport that accepts no stream. */
int gpuhist_trident_wire_probe(const struct gpuhist_trident_layout *);
int gpuhist_trident_wire_close(void);
int gpuhist_trident_wire_live(void);
int gpuhist_trident_wire_windowed(void);
int gpuhist_trident_wire_lost(void);
/* Another lease of the SAME layout: OPEN on it, replay the texture heap. 0, the kernel's -errno, -ENODEV. */
int gpuhist_trident_wire_rebind(unsigned token, unsigned generation, unsigned long long *replayed);

unsigned char *gpuhist_trident_wire_shadow(unsigned *bytes);   /* [0, vram_end) plus the reserved last page */
unsigned char *gpuhist_trident_wire_staging(unsigned slot);    /* GPUHIST_TRIDENT_BUFFER_BYTES */
const struct gpuhist_trident_layout *gpuhist_trident_wire_layout(void);

int gpuhist_trident_wire_submit(unsigned slot, unsigned bytes);
int gpuhist_trident_wire_idle(void);                           /* drain (glFinish) */
int gpuhist_trident_wire_swap(void);                           /* full-screen lease: the kernel's own swap */
int gpuhist_trident_wire_present_window(unsigned plane, unsigned out[4]);
int gpuhist_trident_wire_cpu_begin(void);
int gpuhist_trident_wire_cpu_end(void);
void gpuhist_trident_wire_stats(struct gpuhist_trident_stats *);
int gpuhist_trident_wire_error(void);
#endif
