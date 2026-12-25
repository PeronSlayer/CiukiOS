/* CiukiOS private Mach64 interface. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_MACH64_ENGINE_H
#define CIUKI_MACH64_ENGINE_H
#include <ciuki/accel.h>
#include <ciuki/abi.h>
struct m64_io {
    void *ctx;
    uint32_t (*read)(void *, unsigned);
    void (*write)(void *, unsigned, uint32_t);
    uint64_t (*now)(void *); /* monotonic microseconds */
    void (*drain)(void *);
};
struct m64_engine {
    struct m64_io io;
    struct fb_device fb;
    struct accel_ops ops;
    uint8_t *cursor;          /* the DDX's cursor page mapping (NULL: SWCursor) */
    uint32_t cursor_offset;   /* its page offset in video memory */
    uint64_t commands;
    unsigned timeouts;
    bool active, quarantined, cpu_safe, touched;
    const char *reason;
    int (*pause)(void *);
    void *pause_arg;
    /* fx-gap61 (mach64ddx): the 2D owner is the X.Org DDX; driver.c sets
     * these to its port (ddx.c). idle: engine idle proof (XAA Sync); hide:
     * hide the hardware cursor; dri_sync: m64_port_dri_sync. */
    int (*idle)(struct m64_engine *);
    int (*hide)(struct m64_engine *);
    int (*dri_sync)(struct m64_engine *);
    /* f7-27: optional 3D owner, closed before the 2D stop proof runs. */
    int (*render3d_stop)(struct m64_engine *);
    uint32_t vram_bytes;  /* MEM_CNTL size within the firmware VBE total (driver.c acquire) */
    uint32_t mem_cntl;    /* Read-only boot evidence, before size caps. */
    bool render3d_qualified;
    uint64_t render3d_writes;
    /* fx-gap61 Mach64 Mesa port: DRM submissions followed by a DDX restore. */
    uint64_t dri_restores;
};
void m64_attach(struct m64_engine *, const struct fb_device *, const struct m64_io *, uint8_t *, uint32_t);
void m64_quarantine(struct m64_engine *, const char *);
int m64_idle_proof(struct m64_engine *);
bool m64_format(const struct fb_device *);
bool m64_format_3d(const struct fb_device *); /* fx-e500vid: 16/32 bpp only */

/* f7-27 3D transport: CPU MMIO register writes only (no bus-master DMA,
 * no AGP). Offsets use the 2D driver's BAR2-page convention (registers.h);
 * the setup-engine block 1 sits 0x400 below block 0, as X.Org derives
 * Block1Base = Block0Base - 0x400 (atipreinit.c:1939). One budget covers
 * every FIFO wait and the final idle proof of a 3D window. */
/* fx-gap61 (Mach64 Mesa port): after the DRI module ran, the 2D owner (the
 * xf86-video-mach64 6.9.7 DDX) restores its register context exactly as its
 * ATIMach64Sync does when NeedDRISync is set (BUS_CNTL, the GUI_TRAJ_CNTL
 * components, offsets/pitches, data path, 3D/texture controls, scissor),
 * from its own NewHW images (engine->dri_sync, m64_port_dri_sync). */
int m64_dri_restore(struct m64_engine *, uint32_t bus_cntl);
/* Copy a private off-screen surface (offset, pitch in pixels, the
 * framebuffer's pixel format) to the top-left of the visible scanout with
 * the 2D blitter; the 2D context is restored afterwards. */
int m64_present_offscreen(struct m64_engine *, uint32_t offset, uint32_t pitch, uint32_t width, uint32_t height);
/* fx-gpuhist round 24: the windowed swap, one blit per visible box: rect[i] = {sx, sy, dx, dy, width, height}, the
 * source in the surface, the destination on the scanout (callers admit the boxes: drm_window_boxes_check). Linux v6.1
 * mach64_state.c mach64_dma_dispatch_swap's per-cliprect SRC_Y_X/DST_Y_X copy; one idle proof and 2D restore after
 * the last box. count 0 only proves the engine idle. */
int m64_present_rects(struct m64_engine *, uint32_t offset, uint32_t pitch, const uint32_t (*rect)[6], unsigned count);
struct m64_write { uint32_t reg, value; };
struct m64_budget { uint64_t start; unsigned reads; };
#define M64_3D_WINDOW_US 20000u
#define M64_3D_READ_LIMIT 262144u
#define M64_3D_WRITE_LIMIT 8192u
bool m64_render3d_writable(unsigned);
bool m64_render3d_readable(unsigned);
int m64_render3d_write(struct m64_engine *, const struct m64_write *, unsigned, struct m64_budget *);
int m64_render3d_idle(struct m64_engine *, struct m64_budget *);
int m64_render3d_read(struct m64_engine *, unsigned, uint32_t *);
#endif
