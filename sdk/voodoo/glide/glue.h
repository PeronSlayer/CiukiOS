/* SPDX-License-Identifier: MIT
 * fx-voodoo12 round 2: C API of the CiukiOS glue of the Glide3x sst1/cvg
 * client builds (recipe.py). One glue per build: ciukigl-voodoo1.dll links
 * Glide sst1 with it, ciukigl-voodoo2.dll Glide cvg.
 *
 * The module binds the glue before grGlideInit with
 *   - the transport of the private CM_VOODOO_* requests
 *     (src/kernel/drivers/video/voodoo/voodoo_wire.h): `call(command,
 *     record, bytes)` with the record in and out, 0 or a negative errno.
 *     On CiukiOS it is the render3d call with action CIUKI_R3D_DRM, token
 *     CIUKI_DRM_VOODOO_TOKEN, kind CIUKI_DRM_CONTROL, resource = command
 *     (cm_voodoo_glide_exchange, transport.c); the host tests call the
 *     kernel owner directly;
 *   - the board window: CM_VOODOO_GLIDE_WINDOW_BYTES of address space whose
 *     bytes [CM_VOODOO_GLIDE_RAM_FIRST, CM_VOODOO_GLIDE_RAM_END) are
 *     read/write memory and the rest is reserved without access. Glide
 *     computes its register, LFB and texture pointers from the base as from
 *     the board's BAR0 (16 MiB: registers, cvg command FIFO window at
 *     2 MiB, LFB at 4 MiB, texture space at 8 MiB). Every register and
 *     texture access goes through the store seam (ciuki_glide_seam.h), so
 *     those pages are never touched; a stray access faults. The memory part
 *     holds the cvg command ring (2-4 MiB, the CPU window of the command
 *     FIFO) and the LFB window of grLfbLock (4-6 MiB: 2048-byte stride, up
 *     to 1024 rows of 16-bit pixels);
 *   - the session flags of the OPEN that grSstWinOpen sends
 *     (CM_VOODOO_OPEN_FULLSCREEN: the board takes the monitor through the
 *     pass-through relay; 0: windowed, the module copies the front buffer
 *     with cm_voodoo_glide_read). */
#ifndef CM_VOODOO_GLIDE_GLUE_H
#define CM_VOODOO_GLIDE_GLUE_H
#include <stdint.h>
#include "voodoo_wire.h"

#define CM_VOODOO_GLIDE_WINDOW_BYTES 0x1000000u
#define CM_VOODOO_GLIDE_RAM_FIRST 0x200000u
#define CM_VOODOO_GLIDE_RAM_END 0x600000u

struct cm_voodoo_glide_io {
    int (*call)(unsigned command, void *record, uint32_t bytes);
    unsigned char *board;
    uint32_t open_flags;
};
/* Before grGlideInit; NULL unbinds (after grGlideShutdown). */
void cm_voodoo_glide_bind(const struct cm_voodoo_glide_io *);
/* Sends every complete record/packet Glide has produced: 0 or the first
 * error of the session (sticky; the session is then lost for the glue and
 * later stores are dropped, as the kernel ends a session it refuses). */
int cm_voodoo_glide_flush(void);
int cm_voodoo_glide_error(void);
/* The board as the kernel reported it at QUERY or OPEN (zeroes before). */
const struct cm_voodoo_info *cm_voodoo_glide_info(void);
/* grSstControl's relay without Glide (the module's mode change): 0/-errno. */
int cm_voodoo_glide_relay(int fullscreen);
/* Rows of a colour buffer as RGB565 (buffer 0 front, 1 back), after
 * everything Glide produced: the windowed-3D copy of xm_glide.c FXgetImage
 * (grLfbReadRegion of the front buffer). out holds width*height pixels. */
int cm_voodoo_glide_read(uint32_t buffer, uint32_t x, uint32_t y, uint32_t width, uint32_t height, uint16_t *out);

struct cm_voodoo_glide_stats {
    uint64_t record_submissions, record_words, packet_submissions, packet_words, wraps;
    uint64_t register_stores, register_loads, unknown_loads, texture_stores, lfb_seam_stores, ring_stores;
    uint64_t lfb_locks, lfb_refused, lfb_fills, lfb_fill_cached, lfb_flushes, lfb_records;
    uint64_t direct_cvg_registers, direct_cvg_swaps, float_lvalues, stray, probe_opens, reads;
    uint32_t direct_cvg_last;      /* chip << 8 | register of the last direct cvg store (diagnostics) */
};
extern struct cm_voodoo_glide_stats cm_voodoo_glide_stats;

/* transport.c: the CiukiOS transport over a render3d exchange (the cm_*
 * boundary's cm_exchange of sdk/mesa/device.h): fills one
 * ciuki_w32_render3d_args {CIUKI_R3D_DRM, CIUKI_DRM_CONTROL,
 * CIUKI_DRM_VOODOO_TOKEN, resource = command, bytes} and calls
 * exchange(ctx, &args, record). Bind it with cm_voodoo_glide_set_exchange
 * and use cm_voodoo_glide_exchange_call as io.call. */
typedef int (*cm_voodoo_glide_exchange_fn)(void *ctx, void *render3d_args, void *payload);
void cm_voodoo_glide_set_exchange(cm_voodoo_glide_exchange_fn, void *ctx);
int cm_voodoo_glide_exchange_call(unsigned command, void *record, uint32_t bytes);
#endif
