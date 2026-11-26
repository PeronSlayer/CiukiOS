/* Trident display events on the shared X.Org DDX. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_TRIDENT_DDX_H
#define CIUKI_TRIDENT_DDX_H
#include <ciuki/accel.h>
#include "../../../../../third_party/xf86-video-trident-1.4.0/ciuki/trident_port.h"


#define TRIDENT_ARENA_BYTES (160u * 1024u)
struct trident_arena {
    uint8_t *bytes;
    bool ready;
    uint32_t in_use, peak, refused;
    uint32_t backings, releases;
};
void *trident_arena_alloc(struct trident_arena *, size_t);
void trident_arena_free(struct trident_arena *, void *);

int trident_arena_reserve(struct trident_arena *);
void trident_arena_trim(struct trident_arena *);

struct trident_ddx {
    const struct xddx_services *services;
    struct xddx *port;
    struct xddx_pci pci;
    struct xddx_layout layout;
    struct xddx_mode mode;
    struct fb_device fb;
    bool cursor_page;
    bool screen, lease, shape;
    const char *reason;
    struct xddx_option option;
    uint8_t source[512], mask[512];
};

bool trident_ddx_device(uint16_t vendor, uint16_t device);

bool trident_ddx_describe(uint16_t device, const struct fb_device *, uint32_t vram_bytes,
                        struct xddx_layout *, struct xddx_mode *);

int trident_ddx_start(struct trident_ddx *, const struct xddx_pci *, const struct fb_device *, uint32_t vram_bytes,
                    bool cursor_page);
int trident_ddx_stop(struct trident_ddx *);
void trident_ddx_close(struct trident_ddx *);
unsigned trident_ddx_capabilities(const struct trident_ddx *);
int trident_ddx_sync(struct trident_ddx *);
int trident_ddx_fill(struct trident_ddx *, const struct fb_rect *, uint32_t);
int trident_ddx_copy(struct trident_ddx *, const struct fb_rect *, int32_t dx, int32_t dy);
int trident_ddx_pattern(struct trident_ddx *, const struct fb_rect *, const uint8_t[8], uint32_t fg, uint32_t bg);
int trident_ddx_cursor_set(struct trident_ddx *, const struct accel_cursor *);
int trident_ddx_cursor_move(struct trident_ddx *, int32_t, int32_t);
int trident_ddx_cursor_show(struct trident_ddx *, bool);
int trident_ddx_dpms(struct trident_ddx *, int mode);

bool trident_ddx_app_mode(uint16_t device, unsigned width, unsigned height, unsigned bpp, unsigned pitch,
                        uint32_t vram_bytes, struct xddx_layout *, struct xddx_mode *);
int trident_ddx_lease_begin(struct trident_ddx *, const struct xddx_pci *, unsigned width, unsigned height,
                          unsigned bpp, unsigned pitch, uint32_t vram_bytes, bool cursor_page);

bool trident_ddx_quiet(const struct trident_ddx *);
int trident_ddx_lease_end(struct trident_ddx *);
#endif
