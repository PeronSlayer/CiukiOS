/* NV03 private kernel interface; no userspace/SDK ABI. MIT. */
#ifndef CIUKI_RIVA_PORT_H
#define CIUKI_RIVA_PORT_H
#include "../../../src/kernel/drivers/video/xddx/include/xddx_port.h"
struct riva_port_info {
    enum xddx_state state;
    unsigned width, height, bpp, depth, pitch, vram_bytes;
    bool accel, cursor, kept;
    unsigned engine_timeouts;
};
int riva_port_mode_valid(uint16_t, const struct xddx_layout *, const struct xddx_mode *, unsigned);
int riva_port_open(const struct xddx_pci *, const struct xddx_services *, const struct xddx_option *, unsigned, struct xddx **);
/* Negative errno retains the port: prove idle and retry before releasing leases. */
int riva_port_destroy(struct xddx *);
void riva_port_expect_vram(struct xddx *, unsigned);
int riva_port_enter(struct xddx *, const struct xddx_layout *, const struct xddx_mode *);
int riva_port_attach(struct xddx *, const struct xddx_layout *, const struct xddx_mode *);
int riva_port_leave(struct xddx *);
int riva_port_close(struct xddx *);
int riva_port_sync(struct xddx *);
int riva_port_idle(struct xddx *);
int riva_port_reset_graphics(struct xddx *); /* 2D hand-back: upstream RivaResetGraphics after a 3D client */
int riva_port_restore_failed(struct xddx *);
int riva_port_fill(struct xddx *, int, int, int, int, uint32_t);
int riva_port_copy(struct xddx *, int, int, int, int, int, int);
int riva_port_pattern(struct xddx *, int, int, int, int, const uint8_t *, uint32_t, uint32_t);
int riva_port_expand(struct xddx *, int, int, int, int, const uint8_t *, unsigned, uint32_t, uint32_t);
int riva_port_cursor_image(struct xddx *, const uint8_t *, const uint8_t *);
int riva_port_cursor_colors(struct xddx *, uint32_t, uint32_t);
int riva_port_cursor_move(struct xddx *, int, int);
int riva_port_cursor_show(struct xddx *, bool);
int riva_port_cursor_off(struct xddx *);
int riva_port_dpms(struct xddx *, int);
int riva_port_palette(struct xddx *, unsigned, unsigned, const uint8_t *);
const char *riva_port_fault(const struct xddx *);
void riva_port_fault_clear(struct xddx *);
void riva_port_info(const struct xddx *, struct riva_port_info *);
#endif

int riva_port_resident_rows(struct xddx *,unsigned);
int riva_port_adjust_frame(struct xddx *,unsigned);
int riva_port_wait_vblank(struct xddx *);
