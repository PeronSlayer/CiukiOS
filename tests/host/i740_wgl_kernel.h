/* SPDX-License-Identifier: MIT
 * fx-i740win: the kernel side of tests/host/i740_wgl_test.c (i740_wgl_kernel.c). */
#ifndef CIUKI_I740_WGL_KERNEL_H
#define CIUKI_I740_WGL_KERNEL_H
#include <stdint.h>
struct ciuki_w32_render3d_args;
#define I740_WGL_SCREEN_W 640u
#define I740_WGL_SCREEN_H 480u
#define I740_WGL_GENERATION 7u
#define I740_WGL_LEASE_TOKEN 41u
#define I740_WGL_WINDOW_TOKEN 77u
#define I740_WGL_MAX_BOXES 4u
struct i740_wgl_counters {
    unsigned queries, opens, window_opens, closes, controls, submits, refused, transfers;
    unsigned presents, plane_presents, window_presents, window_boxes;
    unsigned batches, batch_errors, violations, screen_writes, quarantines;
    unsigned family;          /* the family a QUERY reply named last */
    unsigned pauses, ages;    /* fx-chromefin part 16: requests answered EAGAIN, AGES asked */
};
/* A fresh kernel: the service attached to the real frontend, the desktop filled with 0xa5a5. */
void i740_wgl_reset(void);
/* The window drawable (core/display_drawable.c): its token, size, screen position and visible boxes. */
void i740_wgl_window(unsigned width, unsigned height, int32_t x, int32_t y, const int32_t (*boxes)[4], unsigned count);
/* The transport: every render3d record of the front end, routed as render3d_transport.c does. */
int i740_wgl_exchange(struct ciuki_w32_render3d_args *a, void *data);
uint16_t i740_wgl_screen(unsigned x, unsigned y);
/* A pixel of the open client's plane (2 front, 3 back: CIUKI_DRM_FRONT/BACK), at the client's own coordinates. */
uint16_t i740_wgl_plane(unsigned plane, unsigned x, unsigned y);
void i740_wgl_fill_screen(uint16_t value);
int i740_wgl_session(void);          /* 1 lease, 2 window, 0 none */
/* fx-chromefin part 15: an accelerator recovery stop (drm.c drm_close_service: every client closed, the lease stays);
 * the AGP texture memory and the screen are wiped with 0xa5, as the desktop's reuse would. drm_close_service's result. */
int i740_wgl_recovery_stop(void);
/* fx-chromefin part 16: the lease's next request of this kind (CIUKI_DRM_*) answers EAGAIN, as the presentation
 * fence while the display composes (the device pauses and keeps its session). */
void i740_wgl_pause(unsigned kind);
uint8_t *i740_wgl_agp(void);         /* the AGP texture memory, as the desktop's reuse would write it */
unsigned i740_wgl_agp_bytes(void);
const struct i740_wgl_counters *i740_wgl_counters(void);
#endif
