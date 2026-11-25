/* fx-r300 round 5: plain-C wrappers of radeon2d's KMS render3d backend for
 * radeon_kms_cp_test.c (radeon_kms_backend_glue.c has the kernel side).
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef RADEON_KMS_BACKEND_GLUE_H
#define RADEON_KMS_BACKEND_GLUE_H
#include <stddef.h>
struct linuxdrm_platform;
struct rkb_env {
    void *ctx;
    int verbose, refuse_section;
    unsigned device, irq, generation, width, height, pitch, bpp;
    unsigned char *scanout;
    unsigned long long aperture_base, aperture_bytes, register_base, heap_first, heap_end;
    void *aperture_window, *register_window;
    unsigned register_bytes;
    unsigned (*read)(void *ctx, unsigned reg);
    void (*write)(void *ctx, unsigned reg, unsigned value);
    int (*idle)(void *ctx);
    int (*config)(void *ctx, int write, unsigned where, unsigned bytes, unsigned *value);
    int (*rom)(void *ctx, const unsigned char **data, size_t *bytes);
    void (*rom_release)(void *ctx, const unsigned char *data, size_t bytes);
    int (*write8)(void *ctx, unsigned reg, unsigned char value);
    unsigned long (*copy_from_user)(void *ctx, void *to, unsigned long long from, unsigned long n);
    unsigned long (*copy_to_user)(void *ctx, unsigned long long to, const void *from, unsigned long n);
    const struct linuxdrm_platform *services;
    /* round 6: radeon2d's VRAM hold (kms_vram.c) over fake kernel ops: the
     * window is aperture_window (reserved once), the live claims below */
    int vram_hold, fail_claim, fail_map;
    unsigned vram_bytes, scanout_bytes, cursor_offset, busy_count;
    unsigned busy_first[4], busy_end[4];
};
struct rkb_vram {
    int held;
    unsigned first, end, window, reserves, claims, releases, maps, revokes, live;
    const char *reason;
};
void rkb_vram(struct rkb_vram *out);
struct rkb_info { unsigned driver, chipset, width, height, color_bits, depth_bits; };
struct rkb_counts {
    unsigned registers, kernel_inits, lost, closes, sections, section_open, nested, engine_quarantines;
};
struct rkb_stats {
    int configured, selected, loaded, lost, last_error;
    const char *reason;
    unsigned loads, load_failures, unloads, layouts, presents;
};
void rkb_configure(const struct rkb_env *env);
int rkb_selected(void);
int rkb_attach(void);
int rkb_drm_is_adapter(void);
int rkb_layout(int query, unsigned width, unsigned height, unsigned format, unsigned levels, struct rkb_info *out);
int rkb_reserve(void);
void rkb_unreserve(void);
int rkb_stop(void);
void rkb_forget(void);
void rkb_detach(void);
void *rkb_registered_device(void);
int rkb_registered(void);
int rkb_present_hook(void);
int rkb_service_lost(void);
int rkb_engine_quarantined(void);
void rkb_engine_invalidate(void);
void rkb_counts(struct rkb_counts *out);
void rkb_stats(struct rkb_stats *out);
#endif
