/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gap61 (G5): private state behind the Linux services of
 * include/ciuki_radeon_linux.h, shared by the verifier and transport units
 * of the radeon DRI1 port. Never exported from the combined object. */
#ifndef CIUKI_RADEON_PORT_H
#define CIUKI_RADEON_PORT_H
#include "ciuki_radeon_linux.h"
#include "radeon_mesa.h"

#define CIUKI_RADEON_REGFILE_BYTES 0x4000u /* R100/R200 register aperture the lifecycle touches */
#define CIUKI_RADEON_ARENA_BYTES (72u * 1024u)
#define CIUKI_RADEON_MAPS 8u
#define CIUKI_RADEON_WINDOWS 4u
#define CIUKI_RADEON_GART_PAGES (RADEON_MESA_GART_BYTES / PAGE_SIZE)

struct ciuki_radeon_window { const void *base; uint32_t bytes; int writable; };

struct ciuki_radeon_port {
    const struct radeon_mesa_io *io;       /* transport: the owner's MMIO; NULL in the verifier */
    void *ctx;
    void *(*alloc)(void *, size_t);
    void (*free)(void *, void *);
    uint32_t *regs;                        /* verifier register file, CIUKI_RADEON_REGFILE_BYTES */
    drm_local_map_t maps[CIUKI_RADEON_MAPS];
    unsigned nmaps;
    struct firmware firmware;
    const char *firmware_name;
    unsigned char *arena;
    uint32_t arena_used;
    int arena_on;
    struct ciuki_radeon_window windows[CIUKI_RADEON_WINDOWS];
    unsigned nwindows;
    uint32_t wptr_last;
    int wrapped;
    int fault;
    /* fx-q3cpu round 5: inside radeon_mesa_control_ref, the caller's data
     * range (by its user address), read through the transport's
     * copy_from_user before the kernel windows are consulted. */
    const struct radeon_mesa_user *user;
    struct ciuki_radeon_window user_window;
    uint64_t staged_bytes; /* copies that found source = destination */
    /* fx-legacydrm: the transport's interrupt core (NULL on the verifier)
     * and the CRTC count radeon_driver_load passed drm_vblank_init. */
    struct dri1_device *vbl;
    unsigned vblank_crtcs;
};

/* One port operation at a time: the render3d service reservation (the
 * display worker's poll, or a CONTROL in the calling thread since fx-q3cpu
 * round 4), or a host test. */
void ciuki_radeon_enter(struct ciuki_radeon_port *);
void ciuki_radeon_leave(void);
/* Copy windows: the copied wire payload and the glue's result records are
 * the only "user" memory an original handler may read or write. */
void ciuki_radeon_window(const void *, uint32_t, int);
drm_local_map_t *ciuki_radeon_map(struct ciuki_radeon_port *, resource_size_t, unsigned long, enum drm_map_type,
                                  void *);

/* Original static handlers of radeon_state.c used by the transport unit. */
int ciuki_radeon_setparam(struct drm_device *, void *, struct drm_file *);
#endif
