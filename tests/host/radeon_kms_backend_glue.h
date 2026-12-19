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
    /* round 6: radeon2d's VRAM hold (kms_vram.c) over fake kernel ops, the
     * live claims below. Round 7: the module's on-demand aperture mappings
     * go through the test's io_map/io_unmap (aliases of the model's VRAM,
     * radeon_kms_cp_test.c); round 8 (D24): the kernel's freeable ioremap,
     * no io window. */
    int vram_hold, fail_claim, fail_map;
    unsigned vram_bytes, scanout_bytes, cursor_offset, busy_count;
    unsigned busy_first[4], busy_end[4];
    /* round 7: the claim model's environment */
    int change_pending, refuse_resume;
    /* round 7 (D23): the attempt marker (NULL: none) */
    int (*marker)(void *ctx, int clear, int *previous);
    unsigned long long (*now_us)(void *ctx);
    void *(*io_map)(unsigned phys, unsigned bytes, int uncached, int *wc);
    void (*io_unmap)(void *mapped, unsigned bytes);
    unsigned agp_mode;
    int (*agp_marker)(void *ctx, int clear, int *previous);
    int (*agp_fallback)(void *ctx);
};
struct rkb_vram {
    int held;
    unsigned first, end, claims, releases, maps, revokes, live;
    unsigned io_live, io_total, io_wc, io_refusals, io_peak_pages;
    const char *reason;
};
void rkb_vram(struct rkb_vram *out);
struct rkb_info { unsigned driver, chipset, width, height, color_bits, depth_bits, front, color_pitch; };
struct rkb_counts {
    unsigned registers, kernel_inits, lost, closes, sections, section_open, nested, engine_quarantines;
    unsigned parks, resumes, parked, park_screen_clear;   /* round 7 */
    unsigned park_screen_blocked, screen_clear;           /* round 11: actual park snapshot */
};
struct rkb_stats {
    int configured, selected, loaded, lost, last_error;
    const char *reason, *marker;
    unsigned loads, load_failures, unloads, layouts, presents, scanout_offers, present_failures;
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
int rkb_poll(void);
int rkb_attempt_retained(void);
void rkb_reset_boot(void);   /* host only: a new boot of the backend (D23's per-boot state) */
int rkb_present_bo(void *file, unsigned handle, unsigned offset, unsigned pitch, unsigned width, unsigned height,
                   unsigned cpp);
/* fx-gpuhist round 24: a window drawable's OPEN layout (render3d_service
 * window_open set, as drm.c sets it) and the adapter's present_window_bo call
 * (the recorded object of a width x height window plane, the scanout as the
 * screen, rect[i] = {source x, y, destination x, y, width, height}). */
int rkb_window_layout(unsigned width, unsigned height, struct rkb_info *out);
int rkb_present_window(void *file, unsigned handle, unsigned offset, unsigned pitch, unsigned width, unsigned height,
                       unsigned cpp, const unsigned (*rect)[6], unsigned count);
/* fx-gpuhist round 25 (lead decision 2): the adapter's held frame
 * (linuxdrm_bo_hold/put on the layer file; rkb_holds: the layer's count of
 * references held) and present_window_bo of a held frame. */
int rkb_hold(void *file, unsigned handle, void **frame);
void rkb_put(void *file, void *frame);
unsigned rkb_holds(void);
int rkb_present_window_frame(void *file, void *frame, unsigned handle, unsigned offset, unsigned pitch, unsigned width,
                             unsigned height, unsigned cpp, const unsigned (*rect)[6], unsigned count);
/* fx-gpuhist round 26 (lead decision 2): the scanout's pixel format as the kernel's fb_device names it (bpp, pitch, green
 * size: 5 for a 5:5:5 desktop, 6 for 5:6:5; red_pos 10 or 11), and the adapter's conversion hook
 * (present_window_convert: mode = drm_frame_conversion(fb, false) of the screen, 0 if the hook is missing -> -ENOTTY). */
void rkb_set_format(unsigned bpp, unsigned pitch, unsigned green_size);
int rkb_present_window_convert(void *file, void *frame, unsigned handle, unsigned offset, unsigned pitch, unsigned width,
                               unsigned height, unsigned cpp, const unsigned (*rect)[6], unsigned count, unsigned mode);
unsigned rkb_frame_mode(void);
unsigned rkb_pixel_0565_to_1555(unsigned pixel);   /* drm.h drm_pixel_0565_to_1555 */
unsigned rkb_window_presents(void);
int rkb_service_lost(void);
int rkb_engine_quarantined(void);
void rkb_engine_invalidate(void);
void rkb_counts(struct rkb_counts *out);
void rkb_stats(struct rkb_stats *out);
/* fx-r300 c21 (design 21.34): provider mode. rkb_provide forwards the
 * worker's provider record to the backend (as kms_host.c pw_present);
 * rkb_provider_attach configures the glue's display on the provider's
 * generation and size and attaches the service; rkb_back_layout is a
 * client OPEN's layout (back name and pitch); rkb_authenticate runs the
 * owner's authenticate hook on a client's primary file; rkb_present_back
 * presents with the back-naming lease; rkb_provider counters. */
void rkb_provide(const void *provider);
int rkb_provider_attach(unsigned generation, unsigned width, unsigned height, unsigned bpp, unsigned device);
int rkb_back_layout(int query, unsigned width, unsigned height, unsigned *back, unsigned *pitch);
int rkb_authenticate(void *file);
int rkb_authenticate_hook(void);
int rkb_present_back(void *file, unsigned handle, unsigned pitch, unsigned width, unsigned height, unsigned cpp,
                     unsigned back);
struct rkb_provider_stats { int provider; unsigned back_offers, provider_presents, authentications, closes, sections,
                            section_open; };
void rkb_provider_stats(struct rkb_provider_stats *out);
int rkb_client_closed(void);                     /* fx-radeonops final round: adapter.h client_closed */
void rkb_backs_held(int *back, int *window);
#endif
