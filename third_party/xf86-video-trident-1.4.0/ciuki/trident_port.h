/* Private Trident/xddx boundary; no userspace ABI. SPDX-License-Identifier: MIT */
#ifndef CIUKI_TRIDENT_PORT_H
#define CIUKI_TRIDENT_PORT_H
#include "../../../src/kernel/drivers/video/xddx/include/xddx_port.h"

struct trident_info {
    enum xddx_state state;
    uint16_t chipset;
    unsigned video_ram_kb;
    unsigned width, height, bpp, depth, pitch_bytes, clock_khz, refresh;
    bool accel;
    bool solid_fill, pattern_fill, color_expand, image_write;
    bool hw_cursor;
    bool panel;
    unsigned panel_width, panel_height;

    uint32_t cursor_offset;
    /* fx-e500cursor round 2: FbBase + CursorOffset, where
     * TridentLoadCursorImage stores the 1 KiB image (trident_dac.c); NULL
     * without a hardware cursor. */
    const volatile void *cursor_image;
    unsigned scissor_bottom;
    unsigned engine_timeouts, retrace_timeouts, messages;
};

int trident_port_open(const struct xddx_pci *, const struct xddx_services *,
                  const struct xddx_option *, unsigned options, struct xddx **);
void trident_port_info(const struct xddx *, struct trident_info *);

int trident_port_mode_valid(uint16_t device, const struct xddx_layout *, const struct xddx_mode *,
                        unsigned vram_kb);
int trident_port_enter(struct xddx *, const struct xddx_layout *, const struct xddx_mode *);
int trident_port_leave(struct xddx *);
int trident_port_close(struct xddx *);
void trident_port_destroy(struct xddx *);
int trident_port_sync(struct xddx *);
/* Retained physical DRI owner only: full GPU/DMA idle has been proved and
 * client aliases revoked. Calls upstream directly; caller must prove full
 * idle/posted-write completion again before CPU hand-back. No lease here. */
int trident_port_restore2d(struct xddx *);
int trident_port_fill(struct xddx *, int x, int y, int w, int h, uint32_t pixel);
int trident_port_copy(struct xddx *, int sx, int sy, int dx, int dy, int w, int h);
int trident_port_pattern(struct xddx *, int x, int y, int w, int h, const uint8_t pattern[8], uint32_t fg, uint32_t bg);
int trident_port_expand(struct xddx *, int x, int y, int w, int h, const uint8_t *bits, unsigned stride, uint32_t fg, uint32_t bg);

int trident_port_image(struct xddx *, int x, int y, int w, int h, const void *rows, unsigned stride, int rop);
int trident_port_cursor_image(struct xddx *, const uint8_t source[64 * 8], const uint8_t mask[64 * 8]);
int trident_port_cursor_colors(struct xddx *, uint32_t bg, uint32_t fg);
int trident_port_cursor_move(struct xddx *, int x, int y);
int trident_port_cursor_show(struct xddx *, bool);
int trident_port_dpms(struct xddx *, int mode);
int trident_port_blank(struct xddx *, bool);
int trident_port_palette(struct xddx *, unsigned first, unsigned count, const uint8_t *rgb);
const char *trident_port_fault(const struct xddx *);
void trident_port_fault_clear(struct xddx *);
/* Owner-admitted linear VRAM rows and upstream display-start programming. */
int trident_port_resident_rows(struct xddx *, unsigned rows);
int trident_port_adjust_frame(struct xddx *, unsigned row);
int trident_port_wait_vblank(struct xddx *);
void trident_port_home(struct xddx *); /* register-only, no wait, panic-safe */
#endif
