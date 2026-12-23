/* Private display-owner boundary, not a public SDK ABI. SPDX-License-Identifier: MIT */
#ifndef CIUKI_CHROME_PORT_H
#define CIUKI_CHROME_PORT_H
#include "../../../src/kernel/drivers/video/xddx/include/xddx_port.h"
#include "../../../src/kernel/include/ciuki/abi.h"

/* The existing display owner supplies these leases; this port never binds
 * another device or starts a DRM master. Keep this record alive until destroy.
 * Checked map/I/O callbacks must independently enforce the same generation. */
struct chrome_platform {
    struct xddx_services services;
    uint64_t generation;
    bool (*lease_valid)(void *ctx, uint64_t generation);
    /* After all functional tests, before the module reopens client entry.
     * Reacquire retained private storage claims under the common owner. */
    int (*recover_publish)(void *ctx);
};
struct chrome_port;
struct chrome_info {
    unsigned width, height, pitch, bpp, depth, offset;
    unsigned resident_rows;
    bool accel, cursor;
    enum xddx_state state;
};
int chrome_port_info(struct chrome_port *, struct chrome_info *);
int chrome_port_open(const struct xddx_pci *, const struct chrome_platform *,
                     const struct xddx_option *, unsigned, struct chrome_port **);
int chrome_port_enter(struct chrome_port *, const struct xddx_layout *, const struct xddx_mode *);
int chrome_port_return_begin(struct chrome_port *);
int chrome_port_return_commit(struct chrome_port *);
int chrome_port_return_abort(struct chrome_port *);
int chrome_port_recover_lock(struct chrome_port *);
int chrome_port_lock_depth(struct chrome_port *);
int chrome_port_recover_rollback(struct chrome_port *, int depth);
int chrome_port_leave(struct chrome_port *);
/* fx-chromerec Part 9: after a refused EnterVT of the last chrome_port_enter
 * (server still away), restore what it programmed with VIALeaveVT's
 * register-only tail. 1 when registers were restored, 0 when EnterVT wrote
 * nothing, a negative error otherwise. Owner-private. */
int chrome_port_vt_unwind(struct chrome_port *);
/* fx-chromerec Part 9: EnterVT's register head (saves, xf86SetDesiredModes,
 * cursor and video restore) after a recovery-certified retry of an unwound
 * return; 0 or a negative error (the server keeps its fault). */
int chrome_port_vt_reenter(struct chrome_port *);
int chrome_port_recover(struct chrome_port *, bool verified_vt_return);
bool chrome_port_cpu_idle(struct chrome_port *);
int chrome_port_rebind(struct chrome_port *, uint64_t old_generation, uint64_t new_generation);
int chrome_port_close(struct chrome_port *);
int chrome_port_destroy(struct chrome_port *);
int chrome_port_sync(struct chrome_port *);
int chrome_port_resident_rows(struct chrome_port *, unsigned);
int chrome_port_adjust_frame(struct chrome_port *, unsigned);
int chrome_port_wait_vblank(struct chrome_port *);
int chrome_port_fill(struct chrome_port *, int, int, int, int, uint32_t);
int chrome_port_copy(struct chrome_port *, int, int, int, int, int, int);
const char *chrome_port_fault(const struct chrome_port *);
int chrome_port_cursor_image(struct chrome_port *, const uint8_t *, const uint8_t *);
int chrome_port_cursor_colors(struct chrome_port *, uint32_t, uint32_t);
int chrome_port_cursor_move(struct chrome_port *, int, int);
int chrome_port_cursor_show(struct chrome_port *, bool);
int chrome_port_dpms(struct chrome_port *, int);
/* Copied application boundary: caller holds presenter exclusion and binds
 * pid to the actual DRM file. Sessions/IDs never cross between files. */
struct chrome_application;
struct chrome_application_clip {
    int x, y;
    unsigned width, height, count;
    const int32_t (*boxes)[4];
};
int chrome_port_application(struct chrome_port *, struct chrome_application **,
                            uint32_t pid, struct ciuki_drm_xvmc *, void *, unsigned,
                            const struct chrome_application_clip *);
int chrome_port_application_close(struct chrome_port *, struct chrome_application *, uint32_t pid);
/* Independent idle proof and permanent owner loss are required by caller. */
int chrome_port_application_retire(struct chrome_port *, struct chrome_application *, uint32_t pid);
bool chrome_port_application_busy(const struct chrome_port *);
#endif
