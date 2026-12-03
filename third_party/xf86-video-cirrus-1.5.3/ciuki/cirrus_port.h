/* Private kernel boundary; no userspace/SDK ABI. SPDX-License-Identifier: MIT */
#ifndef CIUKI_CIRRUS_PORT_H
#define CIUKI_CIRRUS_PORT_H
#include "../../../src/kernel/drivers/video/xddx/include/xddx_port.h"
struct cirrus_info {
    enum xddx_state state;
    unsigned chipset, video_ram_kb, width, height, bpp, depth, pitch_bytes;
    unsigned cursor_offset, cursor_width, cursor_height;
    unsigned lcd_width, lcd_height;
    bool accel, hw_cursor, mmio, scanout_kept;
    unsigned engine_timeouts, retrace_timeouts;
};
bool cirrus_port_device(uint16_t vendor, uint16_t device);
int cirrus_port_open(const struct xddx_pci *, const struct xddx_services *,
                     const struct xddx_option *, unsigned, struct xddx **);
int cirrus_port_mode_valid(uint16_t, const struct xddx_layout *, const struct xddx_mode *, unsigned);
int cirrus_port_enter(struct xddx *, const struct xddx_layout *, const struct xddx_mode *);
int cirrus_port_attach(struct xddx *, const struct xddx_layout *, const struct xddx_mode *);
int cirrus_port_leave(struct xddx *);
int cirrus_port_close(struct xddx *);
void cirrus_port_destroy(struct xddx *);
void cirrus_port_info(const struct xddx *, struct cirrus_info *);
const char *cirrus_port_fault(const struct xddx *);
void cirrus_port_fault_clear(struct xddx *);
int cirrus_port_sync(struct xddx *);
int cirrus_port_fill(struct xddx *, int, int, int, int, uint32_t);
int cirrus_port_copy(struct xddx *, int, int, int, int, int, int);
int cirrus_port_pattern(struct xddx *, int, int, int, int, const uint8_t[8], uint32_t, uint32_t);
int cirrus_port_cursor_image(struct xddx *, const uint8_t[512], const uint8_t[512]);
int cirrus_port_cursor_colors(struct xddx *, uint32_t, uint32_t);
int cirrus_port_cursor_move(struct xddx *, int, int);
int cirrus_port_cursor_show(struct xddx *, bool);
int cirrus_port_dpms(struct xddx *, int);
int cirrus_port_palette(struct xddx *, unsigned, unsigned, const uint8_t *);
/* Owner-admitted linear VRAM rows and upstream display-start programming. */
int cirrus_port_resident_rows(struct xddx *, unsigned rows);
int cirrus_port_adjust_frame(struct xddx *, unsigned row);
int cirrus_port_wait_vblank(struct xddx *);
void cirrus_port_home(struct xddx *); /* register-only, no wait, panic-safe */
#endif
