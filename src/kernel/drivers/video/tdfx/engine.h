/* Private CiukiOS adapter interfaces. SPDX-License-Identifier: GPL-2.0-only
 *
 * fx-gap61 (tdfxddx): the 2D owner is the X.Org xf86-video-tdfx 1.5.0 DDX
 * (driver.c, ddx.c); struct tdfx_engine is the owner record the 3D owner
 * (tdfx3d_owner.c) and the Mesa tdfx port (mesa_platform.c) share with it. */
#ifndef CIUKI_TDFX_ENGINE_H
#define CIUKI_TDFX_ENGINE_H
#include <ciuki/display_driver.h>

/* The register window the platform maps: I/O registers, command FIFO/AGP
 * registers (80000h), 2D (100000h) and the first 3D page (200000h). */
#define TDFX_MMIO_BYTES 0x201000u
#define TDFX_WAIT_US 20000u
#define TDFX_POLL_LIMIT 4001u
struct tdfx_io {
    void *ctx;
    uint32_t (*read)(void *, uint32_t);
    void (*write)(void *, uint32_t, uint32_t);
    uint64_t (*now)(void *);
    int (*delay)(void *, uint32_t);
    void (*drain)(void *);
};
struct tdfx_engine {
    struct accel_ops ops;
    struct tdfx_io io;
    struct fb_device fb;
    /* First byte of video memory the 2D owner keeps at the top (its command
     * FIFO, then the cursor page); the 3D owner's heap ends below it. */
    uint32_t cursor_offset, status;
    bool active, quarantined, cpu_safe, touched, shape;
    const char *reason;
    uint64_t operations, idle_waits, fallbacks;
    int (*pause)(void *);
    void *pause_arg;
    /* The DDX's command FIFO 0, lent to the 3D owner around each of its
     * register sections (xf86-video-tdfx LeaveVT/EnterVT FIFO steps); NULL
     * in owners without one. release: drained and disabled, then no 2D
     * request runs until reclaim. */
    int (*fifo_release)(struct tdfx_engine *);
    int (*fifo_reclaim)(struct tdfx_engine *);
    /* VSA-100 dies on the board (1, 2 or 4). driver.c owns the slave
     * register/shared-framebuffer decodes and assignment rollback. The
     * DDX/DRI render path still uses the master pending SLI integration;
     * 0 in owners that do not report topology. */
    unsigned dies;
    /* Changes before reset invalidates every borrower's old state, even
     * when reset itself fails. Display generation and mode remain unchanged. */
    uint32_t reset_epoch;
};
void tdfx_engine_quarantine(struct tdfx_engine *, const char *);
int tdfx_cursor_check(const struct accel_ops *, uint64_t, bool (*)(void *), void *);
extern const struct display_driver tdfx_driver;
#endif
