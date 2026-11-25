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
 *     CP restarted with the upstream r100_cp_init; nested enters count)
 *   ACTIVE -leave-> LOADED (CP fences drained with the D7 reset policy, the
 *     CP stopped, 2D context restored, 2D idle)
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
};

/* Identity of the frozen list, MC_FB_LOCATION starting at BAR0 (the upstream
 * r300_mc_program then rewrites the same start: no display relocation,
 * decision D8), a 3D heap inside VRAM (none: -19 "heap_absent", round 5),
 * radeon.agpmode -1 (else -22 "agpmode_refused", D15), and the family's CP microcode
 * through services->firmware (radeon/R300_cp.bin or radeon/R420_cp.bin, a
 * non-zero multiple of 8 bytes, at most the 2 KiB of the ME RAM). -95 for
 * devices outside the list (R100/R200 stay with the DRI1 port), -19 for a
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
/* LOADED -> PREPARED: -16 (EBUSY) while a client is open. */
int radeon_kms_owner_unload(void);
/* radeon2d's runtime_stop: -16 (EBUSY) while ACTIVE or while a client is
 * open; unloads a loaded module; else forgets the lent mapping (IDLE).
 * LOST answers 0 once nothing is held (the module unloaded). */
int radeon_kms_owner_stop(void);
enum radeon_kms_owner_state radeon_kms_owner_state(void);
const char *radeon_kms_owner_reason(void);
#endif
