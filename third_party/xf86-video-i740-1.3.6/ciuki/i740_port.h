/* Private kernel interface; no public SDK ABI. SPDX-License-Identifier: MIT */
#ifndef CIUKI_I740_PORT_H
#define CIUKI_I740_PORT_H
#include "../../../src/kernel/drivers/video/xddx/include/xddx_port.h"
int i740_port_mode_valid(uint16_t, const struct xddx_layout *, const struct xddx_mode *, unsigned);
int i740_port_open(const struct xddx_pci *, const struct xddx_services *, const struct xddx_option *, unsigned, struct xddx **);
int i740_port_enter(struct xddx *, const struct xddx_layout *, const struct xddx_mode *);
int i740_port_attach(struct xddx *, const struct xddx_layout *, const struct xddx_mode *);
int i740_port_leave(struct xddx *);
int i740_port_close(struct xddx *);
int i740_port_destroy(struct xddx *);
int i740_port_idle(struct xddx *);
/* Native publish handoff, not LeaveVT: retain the original desktop save. */
int i740_port_suspend(struct xddx *);
bool i740_port_suspended(const struct xddx *);
int i740_port_resume(struct xddx *);
unsigned i740_port_capabilities(const struct xddx *);
uint32_t i740_port_offscreen_end(const struct xddx *);
int i740_port_sync(struct xddx *);
int i740_port_fill(struct xddx *, int, int, int, int, uint32_t);
int i740_port_copy(struct xddx *, int, int, int, int, int, int);
int i740_port_pattern(struct xddx *, int, int, int, int, const uint8_t *, uint32_t, uint32_t);
int i740_port_expand(struct xddx *, int, int, int, int, const uint8_t *, unsigned, uint32_t, uint32_t);
int i740_port_cursor_image(struct xddx *, const uint8_t *, const uint8_t *);
int i740_port_cursor_colors(struct xddx *, uint32_t, uint32_t);
int i740_port_cursor_move(struct xddx *, int, int);
int i740_port_cursor_show(struct xddx *, bool);
int i740_port_dpms(struct xddx *, int);
int i740_port_palette(struct xddx *, unsigned, unsigned, const uint8_t *);
const char *i740_port_fault(const struct xddx *);
/* Only the display owner may clear a fault to perform a new idle/restore
 * proof. This never authorizes replay of a possibly submitted copy. */
void i740_port_fault_clear(struct xddx *);
/* Owner-admitted linear VRAM rows and upstream display-start programming. */
int i740_port_resident_rows(struct xddx *, unsigned rows);
int i740_port_resident_band(struct xddx *,unsigned *first,unsigned *end);
int i740_port_adjust_frame(struct xddx *, unsigned row);
int i740_port_wait_vblank(struct xddx *);
void i740_port_home(struct xddx *); /* register-only, no wait, panic-safe */
#endif
