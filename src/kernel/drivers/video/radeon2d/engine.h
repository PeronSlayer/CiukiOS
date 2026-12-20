/* Private MMIO port boundary. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_RADEON2D_ENGINE_H
#define CIUKI_RADEON2D_ENGINE_H
#include <ciuki/display_driver.h>
#include "registers.h"
#define RADEON_WAIT_US 20000u
#define RADEON_POLL_US 5u
#define RADEON_POLLS (RADEON_WAIT_US / RADEON_POLL_US + 1u)
#define RADEON_CURSOR_BYTES 4096u
/* Private feature masks; the legacy ABI still exposes only bits 0 and 1.
 * Optional commands use their existing part A hook-presence contracts. */
#define RADEON_RECT 1u
#define RADEON_CURSOR 2u
#define RADEON_PATTERN 4u
#define RADEON_WRITE 8u
#define RADEON_UPLOAD_WORDS 48u /* setup + all payload fits 64 FIFO slots */
/* fx-radeonops row 4 (lead decision 2026-12-19): RADEON_IGP is the
 * RS100/RS200/RS300 IGPs. Their frame buffer is system RAM behind the
 * aperture (NB_TOM), which the native 2D qualification does not model:
 * radeon_engine_prepare refuses the group read-only, so the device goes to
 * the KMS provider (radeon_kms_host_nominate), as Linux binds radeon. The
 * whole 64 KiB register BAR is claimed (radeon.h RADEON_MIN_MMIO_SIZE). */
enum radeon_group { RADEON_UNKNOWN, RADEON_R100, RADEON_R200, RADEON_R300, RADEON_R4XX, RADEON_IGP };
/* fx-r300 round 6: on R300/R4xx the whole 64 KiB register BAR is mapped
 * and claimed (Linux v6.1.100 radeon.h 2491-2511: RADEON_MIN_MMIO_SIZE,
 * r100_mm_rreg/wreg read and write every register below 64 KiB directly),
 * so the KMS module's 3D registers (0x4000-0x4fff: GB_TILE_CONFIG,
 * R400_GB_PIPE_SELECT, ...) are inside the window radeon2d lends it; the
 * 2D engine itself stays below RADEON_REGSIZE. R100/R200 keep radeonfb's
 * RADEON_REGSIZE (registers.h). */
#define RADEON_REGSIZE_R300 0x10000u
static inline uint32_t radeon_register_bytes(enum radeon_group group)
{ return group >= RADEON_R300 ? RADEON_REGSIZE_R300 : RADEON_REGSIZE; }
struct radeon_group_info {
    const char *name;
    unsigned features;
    uint32_t cache_bits;
};
struct radeon_io {
    void *ctx;
    uint32_t (*read)(void *, uint32_t);
    void (*write)(void *, uint32_t, uint32_t);
    uint64_t (*now)(void *);
    int (*delay)(void *, uint32_t);
    void (*drain)(void *);
};
struct radeon_engine {
    struct radeon_io io;
    struct accel_ops ops;
    struct fb_device fb;
    uint32_t datatype, local_base, pitch_offset, status;
    uint32_t resident_first, resident_end, scanout_row;
    bool resident_scanout;
    uint32_t memory_location;
    uint64_t local_bytes;
    const struct radeon_group_info *group;
    enum radeon_group group_id;
    unsigned verified;
    uint32_t cache_mode;
    bool testing;
    uint8_t *cursor;
    uint32_t cursor_offset;
    bool active, quarantined, cpu_safe, touched, cursor_loaded, cursor_hidden, unowned;
    /* Never set by normal 2D activation. Only a completed guarded 3D
     * qualification (radeon3d_owner.c) enables the shared-owner 3D path. */
    bool render3d_qualified;
    /* fx-legacydrm round 5 (docs/design/mesa-drm-port.md L.10): a Mesa
     * client laid out for page flipping is open (mesa_platform.c): the DRI1
     * module's ring programs CRTC_OFFSET and the flip latch of
     * CRTC_OFFSET_CNTL, so the scanout proof before a draw leaves those two
     * out (the client's close gives the console its scanout back first). */
    bool scanout_lent;
    const char *reason;
    uint64_t commands, waits, timeouts;
    int (*pause)(void *);
    void *pause_arg;
};
bool radeon_format(const struct fb_device *, uint32_t *);
int radeon_engine_prepare(struct radeon_engine *, const struct fb_device *, const struct radeon_io *, enum radeon_group);
/* Entire setup and all pixel access run inside fbdev_accel_probe. */
int radeon_engine_activate(void *);
void radeon_engine_quarantine(struct radeon_engine *, const char *);
int radeon_engine_idle(struct radeon_engine *);
int radeon_cursor_hide(struct radeon_engine *);
int radeon_cursor_set(void *, const struct accel_cursor *);
int radeon_cursor_move(void *, int32_t, int32_t);
int radeon_cursor_show(void *, bool);
extern const struct display_driver radeon2d_driver;
#endif
