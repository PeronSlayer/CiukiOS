/* SPDX-License-Identifier: GPL-2.0-only
 * fx-r300 rounds 1, 4: the R300/R4xx KMS 3D owner as a guest of the native
 * radeon2d display owner (docs/design/f7-family-radeon-r300.md sections 6
 * and 12.6). radeon2d keeps the PCI function, the BAR mappings, the
 * framebuffer, the cursor, the 2D engine between 3D sessions and the
 * quarantine (with its VESA fallback); this owner borrows the register
 * window for the module's lifetime and the engine for each 3D session, and
 * gives the engine back with radeon2d's 2D context restored.
 *
 * Round 4 lifecycle (the module is bound from load to unload: its
 * interrupt handler, timers, work items and TTM objects live that long):
 *   IDLE -prepare-> PREPARED (identity, layout, the family's CP microcode
 *     through the kernel's firmware service; nothing touched)
 *   PREPARED -load-> LOADED (2D engine idle and its context saved, port
 *     bound to the lent accessors, upstream radeon_device_init: CP up, then
 *     stopped again with the upstream r100_cp_disable (round 5), 2D context
 *     restored and idle re-proved; the CP is stopped between sessions)
 *   LOADED -enter-> ACTIVE (one 3D session: 2D idle, 2D context saved, the
 *     CP restarted with the upstream r100_cp_init; nested enters count;
 *     round 7: a retained CP is reused, the parked claim resumed)
 *   ACTIVE -leave-> LOADED (round 7, D19 replaced: the claim parked with
 *     the CP still running the queued work; the display worker's poll, a
 *     pending mode change, the close or the unload release it: CP fences
 *     drained with the D7 reset policy, the CP stopped, 2D context
 *     restored, 2D idle. Without the park hooks: released at every leave)
 * Round 5: every DRM_IOCTL_RADEON_CS of a client is one session by itself
 * (the module's engine hook, nested in a session radeon2d may hold), and
 * each step that touches the engine (load, enter..leave, unload, the LOST
 * teardown) runs inside radeon2d's presenter section (host->enter/leave),
 * as each R100/R200 DRM operation does (radeon2d/mesa_owner.c section).
 *   LOADED -unload-> PREPARED (no client open: radeon_device_fini, port
 *     unbound, 2D context restored, bus mastering off)
 *   any -fault-> LOST (radeon2d quarantined: VESA fallback; every later
 *     request refused for the boot; the module's interrupt action disabled;
 *     stop unloads once no client is open, after proving the CP stopped,
 *     else keeps every DMA resource and answers -5).
 * The CiukiOS DRM wire reaches the loaded module through the layer's
 * adapter: radeon2d registers radeon_kms_layer_device() with
 * linuxdrm_ciuki_register (gpu-platform-complete.md 4.1) while LOADED. */
#ifndef CIUKI_RADEON_KMS_OWNER_H
#define CIUKI_RADEON_KMS_OWNER_H
#include "ciuki_radeon_kms.h"

enum radeon_kms_owner_state {
    RADEON_KMS_IDLE, RADEON_KMS_PREPARED, RADEON_KMS_LOADED, RADEON_KMS_ACTIVE, RADEON_KMS_LOST
};

/* What radeon2d lends. */
struct radeon_kms_owner_host {
    void *ctx;
    /* The kernel's shared Linux DRM services (pages, IRQ, firmware, AGP,
     * revoke of client mappings; gpu-platform-complete.md 12.1). */
    const struct linuxdrm_platform *services;
    unsigned int vendor, device, irq;
    unsigned long long aperture_base, aperture_bytes, register_base;  /* BAR0, BAR2 bus addresses */
    void *aperture_window, *register_window;                          /* radeon2d's mappings */
    unsigned int register_bytes;
    unsigned long long heap_first, heap_end;   /* radeon2d's 3D heap in VRAM (byte offsets) */
    unsigned int (*read)(void *ctx, unsigned int reg);
    void (*write)(void *ctx, unsigned int reg, unsigned int value);
    unsigned char (*read8)(void *ctx, unsigned int reg);
    int (*write8)(void *ctx, unsigned int reg, unsigned char value);
    int (*config)(void *ctx, int write, unsigned int where, unsigned int bytes, unsigned int *value);
    unsigned long (*copy_from_user)(void *ctx, void *to, unsigned long long from, unsigned long n);
    unsigned long (*copy_to_user)(void *ctx, unsigned long long to, const void *from, unsigned long n);
    int (*rom)(void *ctx, const unsigned char **data, size_t *bytes);
    void (*rom_release)(void *ctx, const unsigned char *data, size_t bytes);
    /* radeon2d's mapping is still this generation's, the engine active and
     * not quarantined. */
    int (*valid)(void *ctx);
    /* radeon_engine_idle: 0 once the 2D engine proved idle. */
    int (*idle)(void *ctx);
    /* radeon_engine_quarantine: the engine is lost for the boot; the
     * display keeps its mode through radeon2d's VESA fallback. */
    void (*quarantine)(void *ctx, const char *reason);
    /* PRESENT (radeon_kms_platform.present): optional. */
    int (*present)(void *ctx, void *client, const struct radeon_kms_image *image);
    /* Round 5: radeon2d's presenter section (the kernel: fbdev_render3d_enter
     * of the owner's generation and fbdev_render3d_leave) around each step
     * that touches the engine. enter: 0, or -errno when refused (nothing is
     * touched then). Optional (the host tests may drive the owner without). */
    int (*enter)(void *ctx);
    void (*leave)(void *ctx);
    /* Module parameters; NULL: radeon_kms_default_params. */
    const struct radeon_kms_params *params;
    /* Round 7 (radeon_kms_platform io_map/io_unmap): the module's on-demand
     * CPU mappings of the aperture when aperture_window is NULL. Optional. */
    void *(*io_map)(void *ctx, unsigned int offset, unsigned int bytes, int caching);
    void (*io_unmap)(void *ctx, void *address, unsigned int bytes);
    /* Round 7 (design 15.4; D19 replaced: CS submissions pipelined as Linux
     * radeon runs them): the 3D claim is kept between requests while the CP
     * runs the client's queued work, as the DRI1 owners keep theirs
     * (mesa-drm-port.md L.8.1, radeon2d/mesa_platform.c section_leave/poll):
     * park leaves the presenter with the claim kept
     * (fbdev_render3d_park_screen(radeon_kms_scanout_clear()) then park:
     * CPU borrowing is refused while scanout readers/writers are pending),
     * resume takes a parked claim back (fbdev_render3d_resume: 0, or
     * -errno when it is no longer parked: the owner enters afresh),
     * change_pending is fbdev_change_pending (a mode change waits: release
     * instead of parking), now_us the clock of the display worker's hold.
     * Optional: without park/resume every request ends with the CP stopped
     * (round 5's per-CS sessions). */
    void (*park)(void *ctx);
    int (*resume)(void *ctx);
    int (*change_pending)(void *ctx);
    unsigned long long (*now_us)(void *ctx);
    /* Round 7 (radeon_kms_platform scanout_*, design 15.5): radeon2d's
     * current scanout at VRAM offset 0; pitch 0: none. */
    unsigned int scanout_width, scanout_height, scanout_pitch, scanout_cpp;
    /* Round 8 (appended): the function's subsystem IDs for upstream's
     * AGP-mode quirk list (radeon_kms_identity). 0: none. */
    unsigned int subsystem_vendor, subsystem_device;
    /* r300_mc_program may relocate VRAM. Update the 2D owner's base before
     * restoring its pitch/offset registers and proving idle. */
    int (*mc_relocated)(void *ctx, unsigned int location);
    /* Firmware-only register lease after LOST. Must validate independently
     * of valid(), restore all eight BIOS scratch words and read them back.
     * Does not grant the module MMIO access. 0 or -errno. */
    int (*firmware_restore)(void *ctx, const unsigned int scratch[8]);
    /* Applied cache/physical metadata from the retained aperture map. */
    int (*io_query)(void *ctx, const void *address, unsigned int bytes,
                     unsigned long long *physical, int *applied);
};
/* Round 7: a parked claim with no request for this long, or with a mode
 * change waiting, is released by radeon_kms_owner_poll (radeon2d's
 * RADEON_MESA_HOLD_US, Savage's SAVAGE3D_MESA_HOLD_US). */
#define RADEON_KMS_HOLD_US 20000ull

/* Identity of the frozen list, readable MC_FB_LOCATION (D8: relocation is
 * admitted; mc_relocated updates the 2D owner), a 3D heap inside VRAM
 * (none: -19 "heap_absent", round 5)
 * (round 7: every radeon.agpmode, as Linux), and the family's CP microcode
 * through services->firmware (radeon/R100_cp.bin, R200_cp.bin, R300_cp.bin
 * or R420_cp.bin, a
 * non-zero multiple of 8 bytes, at most the 2 KiB of the ME RAM). -95 for
 * devices outside the discrete R100–R4xx list, -19 for a
 * refused layout, -2 when the microcode does not load. The host is copied. */
int radeon_kms_owner_prepare(const struct radeon_kms_owner_host *host);
/* PREPARED -> LOADED. -errno and PREPARED (with a reason) when the device
 * could not be loaded or 3D is not accelerated (the module is unloaded
 * again); LOST when the lent mapping or the device failed underneath. */
int radeon_kms_owner_load(void);
/* LOADED -> ACTIVE: the 2D engine idle, its context saved, the CP running.
 * In ACTIVE: one more nesting level. */
int radeon_kms_owner_enter(void);
/* The last nesting level: ACTIVE -> LOADED: CP fences drained (bounded,
 * D7), the CP stopped, 2D context restored and re-proved idle. */
int radeon_kms_owner_leave(void);
/* Round 7: the display worker's maintenance (the adapter's poll, under the
 * render3d service reservation): a parked claim held past RADEON_KMS_HOLD_US
 * without a request, or with a mode change waiting, is released (fences
 * drained with the D7 policy, the CP stopped, radeon2d's 2D context back
 * and proved idle, the presenter left). 0, or -5 on a loss; a refused
 * section is retried at the next poll (0). */
int radeon_kms_owner_poll(void);
/* Round 7: release a retained CP now (the client's close). 0 or -5. */
int radeon_kms_owner_release(void);
/* Round 7: the CP runs with the claim retained (1), parked between
 * requests (2 when also parked), or not (0). */
int radeon_kms_owner_retained(void);
/* LOADED -> PREPARED: -16 (EBUSY) while a client is open. A retained CP is
 * released first (round 7). */
int radeon_kms_owner_unload(void);
/* radeon2d's runtime_stop: -16 (EBUSY) while ACTIVE or while a client is
 * open; unloads a loaded module; else forgets the lent mapping (IDLE).
 * LOST answers 0 once nothing is held (the module unloaded). */
int radeon_kms_owner_stop(void);
enum radeon_kms_owner_state radeon_kms_owner_state(void);
const char *radeon_kms_owner_reason(void);
#endif
