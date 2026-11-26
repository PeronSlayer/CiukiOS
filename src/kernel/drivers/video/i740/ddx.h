/* Display-event adapter for the complete i740 DDX; private. GPL-2.0-only */
#ifndef CIUKI_I740_DDX_H
#define CIUKI_I740_DDX_H
#include "platform.h"
struct i740_ddx {
    struct i740_platform platform;
    struct xddx *port;
    struct xddx_layout layout;
    struct xddx_mode mode;
    bool active, application, quarantined;
    bool shape;
    uint8_t source[512], mask[512];
    const char *reason;
};
void i740_ddx_init(struct i740_ddx *);
bool i740_ddx_describe(uint16_t device, const struct fb_device *, uint32_t vram,
                       struct xddx_layout *, struct xddx_mode *);
/* Attach keeps firmware scanout. Application modes run upstream ModeInit. */
int i740_ddx_start(struct i740_ddx *, const struct pci_func *, const struct fb_device *, uint32_t vram, bool application);
int i740_ddx_set_mode(struct i740_ddx *, const struct fb_device *);
/* Bounded idle + saved state restoration before resource withdrawal. */
int i740_ddx_stop(struct i740_ddx *);
/* Preserve scanout and the original desktop snapshot across fbdev publish. */
int i740_ddx_suspend(struct i740_ddx *);
/* restore_only permits the quiescing current frame's different geometry. */
int i740_ddx_reacquire(struct i740_ddx *, const struct pci_func *, const struct fb_device *, bool restore_only);
int i740_ddx_sync(struct i740_ddx *);
int i740_ddx_fill(struct i740_ddx *, const struct fb_rect *, uint32_t);
int i740_ddx_copy(struct i740_ddx *, const struct fb_rect *, int32_t, int32_t);
int i740_ddx_pattern(struct i740_ddx *, const struct fb_rect *, const uint8_t[8], uint32_t, uint32_t);
int i740_ddx_cursor_set(struct i740_ddx *, const struct accel_cursor *);
int i740_ddx_cursor_move(struct i740_ddx *, int32_t, int32_t);
int i740_ddx_cursor_show(struct i740_ddx *, bool);
int i740_ddx_dpms(struct i740_ddx *, int);
int i740_ddx_palette(struct i740_ddx *, unsigned, unsigned, const uint8_t *);
#endif
