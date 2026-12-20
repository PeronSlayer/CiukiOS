/* fx-r300 continuation 19 (docs/design/f7-family-radeon-r300.md 21.30):
 * RADEON.CKM's KMS scanout worker (radeon2d/kms_worker.c) on the real
 * Linux v6.1.100 radeon module model (provider.c), the real ATI 6.14.6 KMS
 * server (ciuki_radeon_kms_activate) and the real front provider
 * (kms_front.c over radeon_kms_ddx_front_access). Compiled with the kernel
 * headers into the activation composition (tests/host/test_radeon_kms.py).
 * The display and fbdev services the worker calls are modelled here with
 * their contracts (aperture lease, one validating provider access at
 * publication and at attach, withdraw, the DMA-stopped proof at quiesce,
 * restore); the production fbdev/display side of the same sequence is
 * tested in fbdev_native_test.c (P1) and display_kms_test.c (P2).
 * The pixels the "desktop" writes through the attached front are read back
 * from the model's VRAM at the CRTC scanout the module programmed.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/mm.h>   /* VMM_CACHE_WC/UC */
#include "../../src/kernel/drivers/video/radeon2d/kms_worker.h"
#include "radeon_kms_backend_glue.h"
#include "radeon_kms_classic_model.h"

typedef int (*rk_worker_scanout_fn)(void *ctx, unsigned x, unsigned y, uint32_t *pixel);
int rk_ddx_activation_worker(unsigned device, const struct radeon_kms_provider_host *tmpl,
                             rk_worker_scanout_fn scanout, void *ctx, bool display_only);

/* fx-r300 c21 (design 21.34), outside the composition: the backend glue's
 * forwarding to the real kms_owner.c (as kms_host.c pw_present) and the
 * client side in radeon_kms_cp_test.c. */
void rkb_provide(const void *provider);
int rk_provider_present(unsigned device, unsigned generation, unsigned frame);
void rkb_provider_stats(struct rkb_provider_stats *out);
/* fx-r300 c22 (design 21.35): the client kept across the hand-back (radeon_kms_cp_test.c). */
int rk_provider_keep(unsigned device, unsigned generation, unsigned frame);
int rk_provider_keep_away(unsigned device);
int rk_provider_keep_resume(unsigned device, unsigned generation, unsigned frame, int dead);
int rk_provider_keep_close(unsigned device);
int rk_provider_window(unsigned device, unsigned generation, unsigned frame);   /* c22, design 21.36 */
int rk_window_drm(unsigned device, unsigned generation, unsigned frame);                  /* c24, design 21.41 */
int rk_window_drm_keep(unsigned device, unsigned generation, unsigned frame);
int rk_window_drm_keep_away(unsigned device, unsigned firmware_generation);
int rk_window_drm_keep_resume(unsigned device, unsigned generation, unsigned frame);
int rk_invalidate_open(unsigned device, unsigned generation, unsigned width, unsigned height);     /* c24, 21.42 */
int rk_invalidate_after(unsigned device, unsigned generation, unsigned width, unsigned height);
/* c22 (design 21.35): the single live run. The LP64 Gallium/DDX tier links
 * the live Mesa bridge (radeon_kms_gallium_ddx_test.c); the -m32 tier has
 * no module to load and skips it (weak, counted). */
int rk_gallium_render_provider(int fd, unsigned name, unsigned pitch, unsigned width, unsigned height,
                               unsigned frame, int (*present)(void *, unsigned, unsigned, unsigned, unsigned),
                               void *ctx) __attribute__((weak));
/* c24 (design 21.42): the same bridge with the stale back and the query. */
int rk_gallium_render_requery(int fd, unsigned name, unsigned pitch, unsigned width, unsigned height, unsigned frame,
                              int (*present)(void *, unsigned, unsigned, unsigned, unsigned), void *ctx,
                              int (*buffers)(void *, unsigned, unsigned, unsigned *, unsigned *), void *buffers_ctx,
                              int (*between)(void *), void *between_ctx) __attribute__((weak));
int rk_classic_wgl_render(int fd, unsigned name, unsigned pitch, unsigned width, unsigned height, int window,
                          int (*present)(void *, unsigned, unsigned, unsigned, unsigned), void *ctx) __attribute__((weak));
int rk_classic_render_lifecycle(int fd, unsigned name, unsigned pitch, unsigned width, unsigned height,
                                int (*present)(void *, unsigned, unsigned, unsigned, unsigned), void *ctx,
                                int (*between)(void *), void *between_ctx) __attribute__((weak));
int rk_classic_render_fragments(int fd, unsigned name, unsigned pitch, unsigned width, unsigned height,
                                unsigned color_bits, unsigned depth_bits,
                                int (*present)(void *, unsigned, unsigned, unsigned, unsigned), void *ctx) __attribute__((weak));
int rkb_provider_window_layout(int query, unsigned width, unsigned height, unsigned *back, unsigned *pitch);
int rkb_provider_present_window(void *file, unsigned handle, unsigned pitch, unsigned width, unsigned height,
                                unsigned back, const unsigned (*rect)[6], unsigned count, int stale_screen);
int rkb_back_buffers(unsigned width, unsigned height, unsigned *back, unsigned *pitch);
void rkb_service_generation(unsigned generation);
void rkb_display_frame(unsigned generation, unsigned width, unsigned height);
void rkb_detach(void);
void rkb_reset_boot(void);
void rk_worker_gpu_hang(void);
unsigned rk_worker_gpu_resets(void);
unsigned rk_ddx_model_3d_pixels(void);
unsigned rk_ddx_model_3d_errors(void);
unsigned rk_ddx_model_classic_states(void);
int rk_worker_frozen_master(int fd);
int rk_frozen_pin_check(void);
static int frozen_pins(void)
{
    int e = rk_frozen_pin_check();
    if (e) fprintf(stderr, "frozen display pin check: %d\n", e);
    return e;
}
int rk_front_probe(unsigned framebuffer, int operation);
unsigned rk_scanout_width(void);   /* c23 (radeon_kms_cp_test.c) */
void rk_ddc_monitor(int wide);     /* c25 (radeon_kms_cp_test.c): the four-width monitor */
int rkb_provider_attach(unsigned generation, unsigned width, unsigned height, unsigned bpp, unsigned device);
int rkb_back_layout(int query, unsigned width, unsigned height, unsigned *back, unsigned *pitch);
int rkb_reserve(void);
void rkb_unreserve(void);
int rkb_authenticate(void *file);
int rkb_present_back(void *file, unsigned handle, unsigned pitch, unsigned width, unsigned height, unsigned cpp,
                     unsigned back);
struct linuxdrm_file;
struct linuxdrm_file *radeon_kms_ddx_layer_file(int fd);
/* The server's one libdrm core (xddx/drm.c, fx-gpumerge round 6) over the
 * bound transport; ciuki_radeon_drm_transport_fd gives a descriptor's
 * transport token. */
int drmOpen(const char *name, const char *busid);
int drmClose(int fd);
int ciuki_radeon_drm_transport_fd(int fd);
static unsigned live_runs, live_skips;
static unsigned wdevice;   /* the board under test (defined again below: one tentative definition) */
struct live { struct linuxdrm_file *lf; unsigned back; unsigned presents; unsigned queries; int fd; };
struct classic_resize_live { struct live client; rk_worker_scanout_fn scanout; void *ctx; };
int rk_classic_render_resize(int fd, unsigned name, unsigned pitch,
                            int (*present)(void *, unsigned, unsigned, unsigned, unsigned), void *ctx,
                            int (*buffers)(void *, unsigned, unsigned, unsigned *, unsigned *));
static int classic_resize_buffers(void *ctx, unsigned width, unsigned height, unsigned *back, unsigned *pitch)
{
    struct live *l = &((struct classic_resize_live *)ctx)->client;
    int e = rkb_provider_window_layout(0, width, height, back, pitch);
    if (!e) { l->back = *back; l->queries++; }
    return e;
}
static int classic_resize_present(void *ctx, unsigned handle, unsigned pitch, unsigned width, unsigned height)
{
    struct classic_resize_live *r = ctx;
    struct live *l = &r->client;
    const unsigned rect[][6] = {{0, 0, 20, 30, width, height}};
    l->presents++;
    int e = rkb_provider_present_window(l->lf, handle, pitch, width, height, l->back, rect, 1, 0);
    uint32_t center = 0, corner = 0, outside = 0;
    if (!e && (r->scanout(r->ctx, 20 + width / 2, 30 + height / 2, &center) ||
               r->scanout(r->ctx, 21, 31, &corner) || r->scanout(r->ctx, 5, 5, &outside) ||
               (center & 0xffffffu) != 0xffu || (corner & 0xffffffu) != 0xff00u ||
               (outside & 0xffffffu) != 0x224466u)) e = -EIO;
    return e;
}
/* c24: cm_display.buffers of the live client: the kernel's BUFFERS layout,
 * which becomes the lease's back for its next PRESENT. */
static int live_buffers(void *ctx, unsigned width, unsigned height, unsigned *back, unsigned *pitch)
{
    struct live *l = ctx;
    l->queries++;
    int e = rkb_back_buffers(width, height, back, pitch);
    if (e) fprintf(stderr, "worker (%04x): live BUFFERS %ux%u answered %d\n", wdevice, width, height, e);
    if (!e) l->back = *back;
    return e;
}
static int live_present(void *ctx, unsigned handle, unsigned pitch, unsigned width, unsigned height)
{
    struct live *l = ctx;
    l->presents++;
    int e = rkb_present_back(l->lf, handle, pitch, width, height, 4, l->back);
    if (e && e != -116)   /* ESTALE: the expected notification of 21.42 */
        fprintf(stderr, "worker (%04x): live PRESENT %u answered %d (back %u pitch %u %ux%u)\n", wdevice, l->presents, e,
                l->back, pitch, width, height);
    return e;
}
static int present565(void *ctx, unsigned handle, unsigned pitch, unsigned width, unsigned height)
{
    struct live *l = ctx;
    l->presents++;
    return rkb_present_back(l->lf, handle, pitch, width, height, 2, l->back);
}
static int classic_window_present(void *ctx, unsigned handle, unsigned pitch, unsigned width, unsigned height)
{
    struct live *l = ctx;
    if (width != 320 || height != 240) return -EINVAL;
    const unsigned rect[][6] = {{0, 0, 20, 30, 160, height}, {200, 0, 220, 30, 120, height}};
    l->presents++;
    return rkb_provider_present_window(l->lf, handle, pitch, width, height, l->back, rect, 2, 0);
}
static unsigned provided, withdrawn, aways;
static void env_present(void *ctx, const struct radeon_kms_backend_provider *p)
{
    (void)ctx;
    if (!p) withdrawn++;
    else if (p->away) aways++;
    else provided++;
    rkb_provide(p);
}

#define WCHECK(c) do { if (!(c)) { fprintf(stderr, "worker check (%04x): %s\n", wdevice, #c); return __LINE__; } } while (0)
static unsigned wdevice;

/* fx-radeonops: only the worker's calls are redirected to these wrappers.
 * A failure retains the real publication/front/server/module; the next
 * call executes its actual release on the register/CP model. */
static int front_release_error, deactivate_error, unload_error;
static unsigned front_release_repeats;
static unsigned front_release_calls, deactivate_calls, unload_calls;
static uint32_t worker_flags = 0x200u;
uint32_t rk_worker_eflags(void) { return worker_flags; }
int rk_worker_front_release(int fd, const struct radeon_kms_front *bo)
{
    front_release_calls++;
    if (front_release_error) {
        int e = front_release_error;
        if (front_release_repeats) front_release_repeats--;
        else front_release_error = 0;
        return e;
    }
    return radeon_kms_ddx_front_release(fd, bo);
}
int rk_worker_deactivate(struct xddx *x)
{
    deactivate_calls++;
    if (deactivate_error) { int e = deactivate_error; deactivate_error = 0; return e; }
    int e = ciuki_radeon_kms_deactivate(x);
    if (e) fprintf(stderr, "worker (%04x): deactivate %d state=%u fault=%s\n", wdevice, e,
                   (unsigned)xddx_state(x), xddx_fault(x) ? xddx_fault(x) : "none");
    return e;
}
int rk_worker_unload(void)
{
    unload_calls++;
    if (unload_error) { int e = unload_error; unload_error = 0; return e; }
    return radeon_kms_provider_unload();
}

/* ---- the kernel services the worker uses (models) ---- */
void klog(const char *fmt, ...)
{
    if (!getenv("RK_ACTIVATION_LOG")) return;
    va_list ap; va_start(ap, fmt); vfprintf(stderr, fmt, ap); va_end(ap); fputc('\n', stderr);
}
static struct {
    bool lease, active, quiesced, published, attached, restored;
    int quiesce_error;   /* c22: the next quiesce refuses its proof once */
    struct fbdev_aperture_lease token;
    gen_t publication;
    struct fb_device frame;
    fbdev_native_provider_fn provider;
    void *provider_ctx;
    const struct accel_ops *ops;
    unsigned accesses, takes, attaches, withdraws, quiesces, restores;
    int publish_error, withdraw_error, attach_error, last_applied;
    bool retain_failed_publish;
    bool publish_irq_off;
    int unpublished_withdraw_error;
    uint32_t draw_x, draw_y, draw_colour;
    const struct display_kms_provider *registered;
} f;
int fbdev_change_take_aperture(uint32_t start, uint32_t bytes, const char *owner, struct fbdev_aperture_lease *out)
{
    if (f.lease || !owner || !bytes) return -EBUSY;
    f.takes++;
    f.lease = true; f.active = f.quiesced = false;
    f.token = (struct fbdev_aperture_lease){.handle = 7, .generation = 100 + f.takes, .start = start, .end = start + bytes};
    *out = f.token;
    return 0;
}
int registry_activate(int handle, gen_t generation)
{
    if (!f.lease || handle != f.token.handle || generation != f.token.generation || f.active) return -EINVAL;
    f.active = true;
    return 0;
}
static int same_lease(const struct fbdev_aperture_lease *l) { return l && f.lease && !memcmp(l, &f.token, sizeof(*l)); }
/* fbdev_native_pixels' contract: the actual BO's geometry/format/range and
 * an applied UC/WC type, then (attach only) the desktop's pixel. */
struct access { int calls, draw; };
static int mapped(void *ctx, const struct fb_device *m, int applied)
{
    struct access *a = ctx;
    if (a->calls++) return -5;
    if (!m || !m->mapped || m->phys != f.frame.phys || m->size != f.frame.size || m->width != f.frame.width ||
        m->height != f.frame.height || m->pitch != f.frame.pitch || m->bpp != f.frame.bpp ||
        m->red_pos != f.frame.red_pos || m->green_size != f.frame.green_size || m->rsvd_size != f.frame.rsvd_size ||
        (applied != VMM_CACHE_WC && applied != VMM_CACHE_UC)) return -5;
    f.last_applied = applied;
    if (a->draw) {
        memcpy((void *)(m->mapped + f.draw_y * m->pitch + f.draw_x * (m->bpp / 8u)), &f.draw_colour, m->bpp / 8u);
    }
    return 0;
}
static int access_front(int draw)
{
    struct access a = {.draw = draw};
    f.accesses++;
    int e = f.provider(f.provider_ctx, mapped, &a);
    return e ? e : a.calls == 1 ? 0 : -5;
}
int fbdev_native_publish(const struct fbdev_aperture_lease *lease, const struct fb_device *frame,
                         fbdev_native_provider_fn provider, void *ctx, gen_t *publication)
{
    if (!same_lease(lease) || !f.active || f.published || !frame || frame->mapped || !provider || !publication ||
        frame->phys < lease->start || frame->size > lease->end - frame->phys ||
        (uint64_t)frame->pitch * frame->height != frame->size) return -22;
    f.frame = *frame; f.provider = provider; f.provider_ctx = ctx;
    if (f.publish_error) {
        if (f.retain_failed_publish) { f.published = true; f.publication = 0; }
        if (f.publish_irq_off) worker_flags = 0;
        return f.publish_error;
    }
    int e = access_front(0);
    if (e) return e;
    f.published = true; f.publication = 500 + f.takes;
    *publication = f.publication;
    return 0;
}
int fbdev_native_attach(const struct fbdev_aperture_lease *lease, gen_t publication, unsigned flags,
                        const struct accel_ops *accel)
{
    if (!same_lease(lease) || !f.published || publication != f.publication || flags || f.attached) return -22;
    if (f.attach_error) return f.attach_error;
    int e = access_front(1);   /* the proof, and the desktop's first pixel through the front */
    if (e) return e;
    f.attached = true; f.ops = accel; f.attaches++;
    return 0;
}
int fbdev_native_withdraw(const struct fbdev_aperture_lease *lease, gen_t publication)
{
    if (!same_lease(lease) || !f.published || publication != f.publication) return -22;
    if (f.attached) return -16;   /* a change detaches first */
    if (f.withdraw_error) { int e = f.withdraw_error; f.withdraw_error = 0; return e; }
    if (!publication && f.unpublished_withdraw_error) {
        int e = f.unpublished_withdraw_error; f.unpublished_withdraw_error = 0; return e;
    }
    f.published = false; f.withdraws++;
    return 0;
}
int fbdev_aperture_quiesce(const struct fbdev_aperture_lease *lease, registry_idle_proof_fn proof)
{
    if (!same_lease(lease) || !f.active || f.published || f.quiesced) return -22;
    f.quiesces++;
    if (f.quiesce_error) { int e = f.quiesce_error; f.quiesce_error = 0; return e; }
    if (!proof(lease->handle, lease->generation)) return -5;
    f.quiesced = true;
    return 0;
}
int fbdev_aperture_restore(const struct fbdev_aperture_lease *lease, const struct fb_device *confirmed)
{
    if (!same_lease(lease) || !f.quiesced || !confirmed) return -22;
    f.restores++; f.lease = f.active = f.quiesced = false;
    return 0;
}
int display_kms_register(const struct display_kms_provider *p)
{
    if (!p || !p->handover || !p->handback || !p->restore || f.registered) return -16;
    f.registered = p;
    return 0;
}
int display_kms_unregister(const struct display_kms_provider *p)
{
    if (p != f.registered) return -22;
    f.registered = NULL;
    return 0;
}
/* fbdev_change_begin on the attached scanout: the ops stop, the mapping goes. */
static int change_begin(void)
{
    int e = f.ops->stop(f.ops->ctx);
    f.attached = false; f.ops = NULL;
    return e;
}

/* ---- the worker's environment over the module model ---- */
static struct radeon_kms_provider_host host_template;
static int host_error;
static unsigned host_builds, host_releases, aperture_binds, aperture_unbinds;
/* c22: the register window is valid only while the worker holds BAR2
 * (kms_host.c pw_valid reads the live claim): a frozen module that touched
 * a register while SUSPENDED would latch LOST. */
static bool host_held;
static int env_valid(void *ctx) { return host_held && host_template.valid(ctx); }
static int env_host(void *ctx, struct radeon_kms_provider_host *out)
{
    (void)ctx;
    if (host_error) return host_error;
    host_builds++;
    *out = host_template;
    out->valid = env_valid;
    host_held = true;
    return 0;
}
static void env_aperture(void *ctx, const struct fbdev_aperture_lease *lease)
{ (void)ctx; if (lease) aperture_binds++; else aperture_unbinds++; }
static void env_release(void *ctx) { (void)ctx; host_releases++; host_held = false; }
static unsigned long live_allocations;
static void *sv_alloc(void *ctx, size_t bytes) { (void)ctx; void *p = calloc(1, bytes); if (p) live_allocations++; return p; }
static void sv_free(void *ctx, void *p, size_t bytes) { (void)ctx; (void)bytes; if (p) { live_allocations--; free(p); } }
static uint64_t clock_us;
static uint64_t sv_now(void *ctx) { (void)ctx; return clock_us += 10; }
static void sv_delay(void *ctx, unsigned us) { (void)ctx; clock_us += us; }
static void sv_log(void *ctx, const char *format, va_list args)
{ (void)ctx; if (getenv("RK_ACTIVATION_LOG")) vfprintf(stderr, format, args); }
/* The KMS DDX never maps a BAR, touches a register or a port (radeon_kms.c
 * PreInit_KMS: info->MMIO = NULL): as kms_host.c's services, these refuse
 * and are counted. */
static unsigned forbidden;
static int sv_map(void *ctx, enum xddx_map_kind kind, uint64_t physical, uint32_t bytes, void **out)
{ (void)ctx; (void)kind; (void)physical; (void)bytes; forbidden++; if (out) *out = NULL; return -1; }
static void sv_unmap(void *ctx, enum xddx_map_kind kind, void *address, uint32_t bytes)
{ (void)ctx; (void)kind; (void)address; (void)bytes; forbidden++; }
static uint32_t sv_reg_read(void *ctx, uint32_t offset, unsigned width) { (void)ctx; (void)offset; (void)width; forbidden++; return 0; }
static void sv_reg_write(void *ctx, uint32_t offset, unsigned width, uint32_t value)
{ (void)ctx; (void)offset; (void)width; (void)value; forbidden++; }
static uint8_t sv_port_in(void *ctx, uint16_t port) { (void)ctx; (void)port; forbidden++; return 0xff; }
static void sv_port_out(void *ctx, uint16_t port, uint8_t value) { (void)ctx; (void)port; (void)value; forbidden++; }
static const struct xddx_services services = {.map = sv_map, .unmap = sv_unmap, .reg_read = sv_reg_read,
    .reg_write = sv_reg_write, .port_in = sv_port_in, .port_out = sv_port_out, .delay_us = sv_delay,
    .now_us = sv_now, .alloc = sv_alloc, .free = sv_free, .log = sv_log};

static int shows(rk_worker_scanout_fn scanout, void *ctx, unsigned x, unsigned y, uint32_t colour)
{
    uint32_t pixel = 0;
    return !scanout(ctx, x, y, &pixel) && (pixel & 0xffffffu) == (colour & 0xffffffu);
}
/* c22 (design 21.35): live Mesa r300 (the production sdk/gallium/r300.c
 * DRI2 back path in the real Gallium module) as a client of the kernel's
 * provider backend on the attached server, in one run: its file opened on
 * the server's DRM device (drmOpen: a primary file of the generation),
 * authenticated by the backend (drm_getmagic, the server's
 * DRI2Authenticate), the back imported by name, rendered, flushed and
 * PRESENTed through the backend's provider_present (the server's GPU copy,
 * no fence wait at the swap), the triangle read back at the CRTC scanout. */
static int live_mesa(struct radeon_kms_worker *w, rk_worker_scanout_fn scanout, void *ctx, unsigned frame)
{
    if (!rk_gallium_render_provider || !getenv("CIUKI_R300_GALLIUM_DDX_MODULE")) { live_skips++; return 0; }
    rkb_detach();
    rkb_reset_boot();
    WCHECK(rkb_provider_attach(w->provider.generation, 640, 480, 32, wdevice) == 0);
    unsigned back = 0, pitch = 0;
    WCHECK(rkb_back_layout(0, 640, 480, &back, &pitch) == 0 && back && pitch >= 640u * 4u);
    WCHECK(rkb_reserve() == 0);
    int fd = drmOpen("radeon", "pci:0000:01:00.0");
    WCHECK(fd > 0);
    struct live l = {.lf = radeon_kms_ddx_layer_file(ciuki_radeon_drm_transport_fd(fd)), .back = back};
    WCHECK(l.lf && rkb_authenticate(l.lf) == 0);
    int e = rk_gallium_render_provider(ciuki_radeon_drm_transport_fd(fd), back, pitch, 640, 480, frame, live_present, &l);
    WCHECK(!e && l.presents == 1);
    /* render(): clear (frame odd: green, even: blue), flat triangle (odd:
     * blue, even: red) from (-0.75,-0.75), (0.75,-0.75), (0,0.75). */
    const uint32_t clear = (frame & 1u) ? 0x0000ff00u : 0x000000ffu, tri = (frame & 1u) ? 0x000000ffu : 0x00ff0000u;
    static const unsigned in[][2] = {{320, 240}, {320, 400}, {320, 100}, {200, 380}, {440, 380}};
    static const unsigned out[][2] = {{10, 10}, {630, 470}, {100, 240}, {540, 240}, {320, 450}, {320, 30}};
    for (unsigned i = 0; i < sizeof(in) / sizeof(in[0]); i++) WCHECK(shows(scanout, ctx, in[i][0], in[i][1], tri));
    for (unsigned i = 0; i < sizeof(out) / sizeof(out[0]); i++) WCHECK(shows(scanout, ctx, out[i][0], out[i][1], clear));
    WCHECK(drmClose(fd) == 0);
    rkb_unreserve();
    live_runs++;
    return 0;
}

/* c24 (design 21.42): live Mesa r300 kept across a DRI2 invalidation. The
 * client's back is acquired before the server sets a mode on the same
 * screen (live_requery_open); after it (live_requery_run) the production
 * r300.c present meets the kernel's ESTALE, asks its buffers again
 * (cm_display.buffers -> CIUKI_DRM_BUFFERS layout), imports the new back by
 * name and presents the frame into it: the triangle at the CRTC scanout. */
static struct live requery;
static unsigned requery_pitch;
static int live_requery_open(struct radeon_kms_worker *w)
{
    memset(&requery, 0, sizeof(requery));
    if (!rk_gallium_render_requery || !getenv("CIUKI_R300_GALLIUM_DDX_MODULE")) return 0;
    rkb_detach();
    rkb_reset_boot();
    WCHECK(rkb_provider_attach(w->provider.generation, 640, 480, 32, wdevice) == 0);
    WCHECK(rkb_back_layout(0, 640, 480, &requery.back, &requery_pitch) == 0 && requery.back);
    WCHECK(rkb_reserve() == 0);
    requery.fd = drmOpen("radeon", "pci:0000:01:00.0");
    WCHECK(requery.fd > 0);
    requery.lf = radeon_kms_ddx_layer_file(ciuki_radeon_drm_transport_fd(requery.fd));
    WCHECK(requery.lf && rkb_authenticate(requery.lf) == 0);
    return 0;
}
/* Between the two frames: the server sets the mode again (the game's mode
 * set through RandR), then the display's frame and drm.c's carry follow. */
struct requery_mode { struct radeon_kms_worker *w; const struct fb_device *game; int error; };
static int requery_between(void *ctx)
{
    struct requery_mode *q = ctx;
    const struct display_kms_provider *s = f.registered;
    int e = change_begin();
    if (!e) e = s->mode(s->ctx, q->game);
    if (e) { q->error = e; return e; }
    rkb_display_frame(q->w->provider.generation, 640, 480);
    rkb_service_generation(q->w->provider.generation);   /* drm.c's carry of the kept client */
    return 0;
}
static int live_requery_run(struct radeon_kms_worker *w, rk_worker_scanout_fn scanout, void *ctx, unsigned frame,
                            const struct fb_device *game)
{
    if (!requery.fd) return 1;   /* no live module: the caller sets the mode itself */
    const unsigned stale = requery.back;
    struct requery_mode q = {w, game, 0};
    int e = rk_gallium_render_requery(ciuki_radeon_drm_transport_fd(requery.fd), stale, requery_pitch, 640, 480, frame, live_present, &requery,
                                      live_buffers, &requery, requery_between, &q);
    WCHECK(!e && !q.error && requery.presents == 3 && requery.queries == 1 && requery.back && requery.back != stale);
    const uint32_t clear = (frame & 1u) ? 0x0000ff00u : 0x000000ffu, tri = (frame & 1u) ? 0x000000ffu : 0x00ff0000u;
    static const unsigned in[][2] = {{320, 240}, {320, 400}, {200, 380}, {440, 380}};
    static const unsigned out[][2] = {{10, 10}, {630, 470}, {100, 240}, {540, 240}};
    for (unsigned i = 0; i < sizeof(in) / sizeof(in[0]); i++) WCHECK(shows(scanout, ctx, in[i][0], in[i][1], tri));
    for (unsigned i = 0; i < sizeof(out) / sizeof(out[0]); i++) WCHECK(shows(scanout, ctx, out[i][0], out[i][1], clear));
    WCHECK(drmClose(requery.fd) == 0);
    requery.fd = 0;
    rkb_unreserve();
    live_runs++;
    return 0;
}

/* The attached scanout, after a first hand-over or a resume (c22). */
static int attached(struct radeon_kms_worker *w, const struct fb_device *fw, rk_worker_scanout_fn scanout, void *ctx,
                    uint32_t colour)
{
    WCHECK(w->stage == RADEON_KMS_WORKER_ATTACHED && f.attached && f.ops == &w->ops.ops && !w->frozen);
    WCHECK(radeon_kms_provider_state() == RADEON_KMS_PROVIDER_LOADED && w->server);
    WCHECK(f.frame.width == 640 && f.frame.height == 480 && f.frame.bpp == 32 && f.frame.mode_id == fw->mode_id);
    WCHECK(f.frame.phys >= host_template.aperture_base && radeon_kms_front_live());
    /* P1: the desktop's pixel, written through the attached front, is what
     * the CRTC scans out of VRAM. */
    WCHECK(shows(scanout, ctx, 5, 7, colour));
    /* The owner's engine on that front (EXA solid fill, completed). */
    const struct accel_ops *ops = f.ops;
    WCHECK((ops->capabilities(ops->ctx) & 1u) && ops->cpu_ready(ops->ctx));
    const struct fb_rect r = {600, 440, 40, 40};
    WCHECK(!ops->fill_rect(ops->ctx, &r, 0x00c0ffeeu));
    WCHECK(shows(scanout, ctx, 639, 479, 0x00c0ffeeu) && shows(scanout, ctx, 5, 7, colour));
    WCHECK(w->provided && !w->provider.away && w->provider.generation == (uint32_t)f.token.generation &&
           w->provider.width == 640 && w->provider.height == 480 && w->provider.bpp == 32);
    return 0;
}
static int handover_ok(struct radeon_kms_worker *w, const struct fb_device *fw, uint32_t colour)
{
    const struct display_kms_provider *s = f.registered;
    bool owed = true;
    f.draw_x = 5; f.draw_y = 7; f.draw_colour = colour;
    int e = s->handover(s->ctx, fw, &owed);
    if (e) fprintf(stderr, "worker (%04x): handover %d reason=%s\n", wdevice, e, w->reason);
    WCHECK(!e && !owed);
    WCHECK(rk_front_probe(w->front.bo.framebuffer, 0) == 2); /* CRTC + native front */
    return 0;
}
/* c22: the hand-back keeps the module (frozen), the server (off its VT)
 * and the provider record (away); the restore leaves them SUSPENDED. */
static int handback_kept(struct radeon_kms_worker *w, const struct fb_device *fw)
{
    const struct display_kms_provider *s = f.registered;
    const unsigned w0 = withdrawn, releases0 = host_releases, quiesces0 = f.quiesces, aways0 = aways;
    struct xddx *server = w->server;
    WCHECK(!change_begin());
    int e = s->handback(s->ctx);
    if (e) fprintf(stderr, "worker (%04x): handback %d reason=%s\n", wdevice, e, w->reason);
    WCHECK(!e && w->stage == RADEON_KMS_WORKER_QUIESCED && w->frozen && f.quiesced && !f.published);
    WCHECK(!frozen_pins());
    WCHECK(f.quiesces == quiesces0 + 1 && w->server == server && xddx_state(server) == XDDX_AWAY);
    WCHECK(radeon_kms_provider_state() == RADEON_KMS_PROVIDER_FROZEN && !radeon_kms_front_live() &&
           !radeon_kms_provider_maps());
    WCHECK(w->provided && w->provider.away && withdrawn == w0 && aways == aways0 + 1);
    /* The firmware's mode set, then the restore: SUSPENDED, BAR2 kept. */
    WCHECK(s->restore(s->ctx, fw) == 0 && w->stage == RADEON_KMS_WORKER_SUSPENDED && !f.lease);
    /* BAR2 given back for the firmware mode's 2D owner, as after c19. */
    WCHECK(host_releases == releases0 + 1 && !w->hosted && radeon_kms_provider_state() == RADEON_KMS_PROVIDER_FROZEN);
    /* Without the window the frozen module is never thawed (nor unloaded). */
    WCHECK(radeon_kms_provider_resume() == -16 && radeon_kms_provider_state() == RADEON_KMS_PROVIDER_FROZEN);
    return 0;
}
/* A classic Mesa context and its imported attachments remain live while
 * the original Linux module resets, then freezes/reposts for firmware.
 * Pixel coverage belongs to the classic raster oracle, separately. */
struct classic_cycle {
    struct radeon_kms_worker *worker;
    const struct fb_device *firmware;
    rk_worker_scanout_fn scanout;
    void *scanout_ctx;
    unsigned phase;
};
static int classic_between(void *opaque)
{
    struct classic_cycle *c = opaque;
    struct radeon_kms_worker *w = c->worker;
    struct xddx *server = w->server;
    const unsigned epoch = w->epoch, resets = rk_worker_gpu_resets();
    const unsigned takes = f.takes, restores = f.restores, handbacks = w->handbacks;
    const gen_t publication = w->publication;
    const struct fb_device frame = w->frame;
    const struct fb_rect box = {17, 19, 13, 11};
    WCHECK(shows(c->scanout, c->scanout_ctx, 320, 240, c->phase ? 0x000000ffu : 0x00ff0000u) &&
           shows(c->scanout, c->scanout_ctx, 10, 10, c->phase ? 0x0000ff00u : 0x000000ffu));
    if (c->phase++ == 0) {
        WCHECK(rk_front_probe(w->front.bo.framebuffer, 0) == 2);
        rk_worker_gpu_hang();
        WCHECK(!f.ops->fill_rect(f.ops->ctx, &box, 0x00bada55u));
        WCHECK(rk_front_probe(w->front.bo.framebuffer, 0) == 2);
        WCHECK(rk_worker_gpu_resets() == resets + 1 && w->server == server && w->epoch == epoch &&
               w->publication == publication && f.takes == takes && f.restores == restores &&
               w->handbacks == handbacks && !memcmp(&w->frame, &frame, sizeof(frame)));
        return 0;
    }
    int e = handback_kept(w, c->firmware);
    if (!e) e = handover_ok(w, c->firmware, 0x00336699u);
    if (e) return e;
    WCHECK(w->server == server && w->epoch == epoch && w->stage == RADEON_KMS_WORKER_ATTACHED && !w->frozen);
    /* The real display/DRM core carries retained clients to the newly
     * published framebuffer generation. This native bridge supplies that
     * existing carry, just like requery_between above. */
    rkb_display_frame(w->provider.generation, 640, 480);
    rkb_service_generation(w->provider.generation);
    return 0;
}
static int cycle(struct radeon_kms_worker *w, const struct fb_device *fw, rk_worker_scanout_fn scanout, void *ctx,
                 uint32_t colour)
{
    const struct display_kms_provider *s = f.registered;
    int c = handover_ok(w, fw, colour);
    if (!c) c = attached(w, fw, scanout, ctx, colour);
    if (c) return c;
    /* c21: production Gallium PRESENT while attached (design 21.34). */
    int pp = rk_provider_present(wdevice, w->provider.generation, colour & 0xffu);
    if (pp) fprintf(stderr, "worker (%04x): provider present failed at line %d\n", wdevice, pp);
    WCHECK(!pp);
    /* c22 (design 21.36): a GL window's own back and its copy through the
     * window's visible boxes. */
    pp = rk_provider_window(wdevice, w->provider.generation, colour & 0xffu);
    if (pp) fprintf(stderr, "worker (%04x): window present failed at line %d\n", wdevice, pp);
    WCHECK(!pp);
    /* c24 (design 21.41): the same window client through drm.c and the
     * Linux DRM adapter. */
    pp = rk_window_drm(wdevice, w->provider.generation, colour & 0xffu);
    if (pp) fprintf(stderr, "worker (%04x): drm window failed at line %d\n", wdevice, pp);
    WCHECK(!pp);
    pp = live_mesa(w, scanout, ctx, colour & 0xffu);
    if (pp) return pp;
    /* A display transaction: change_begin stops the ops, then the hand-back. */
    WCHECK(!change_begin());
    int e = s->handback(s->ctx);
    if (e) fprintf(stderr, "worker (%04x): handback %d reason=%s\n", wdevice, e, w->reason);
    WCHECK(!e && w->stage == RADEON_KMS_WORKER_QUIESCED && f.quiesced && !f.published);
    /* c22: the module and the server kept; the release (a present lease's
     * transaction) then drops them before the restore: the c19 end state. */
    WCHECK(w->frozen && w->server && w->provider.away && !frozen_pins());
    WCHECK(!rk_worker_frozen_master(w->front.fd));
    WCHECK(s->release(s->ctx) == 0 && !w->frozen && !w->server && w->stage == RADEON_KMS_WORKER_QUIESCED);
    struct rkb_provider_stats ps;
    rkb_provider_stats(&ps);
    WCHECK(!w->provided && provided == withdrawn && !ps.provider);
    WCHECK(radeon_kms_provider_state() == RADEON_KMS_PROVIDER_IDLE && !radeon_kms_front_live());
    /* The firmware's mode set, then the restore. */
    WCHECK(s->restore(s->ctx, fw) == 0 && w->stage == RADEON_KMS_WORKER_IDLE && !f.lease);
    return 0;
}

int rk_ddx_activation_worker(unsigned device, const struct radeon_kms_provider_host *tmpl,
                             rk_worker_scanout_fn scanout, void *ctx, bool display_only)
{
    wdevice = device;
    memset(&f, 0, sizeof(f));
    provided = withdrawn = 0;
    host_template = *tmpl;
    host_error = 0; host_builds = host_releases = aperture_binds = aperture_unbinds = forbidden = 0;
    const unsigned long baseline = live_allocations;
    static struct radeon_kms_worker w;
    memset(&w, 0, sizeof(w));
    const struct radeon_kms_worker_env env = {.host = env_host, .aperture = env_aperture, .host_release = env_release,
        .services = &services, .pid = 7101,
        .pci = {.vendor = 0x1002, .device = (uint16_t)device, .bus = 1, .bar0 = tmpl->aperture_base,
                .bar = {tmpl->aperture_base, 0xd000, tmpl->register_base}, .bar_bytes = {tmpl->aperture_bytes, 256, 0x10000}},
        .aperture_base = (uint32_t)tmpl->aperture_base, .aperture_bytes = (uint32_t)tmpl->aperture_bytes,
        .present = env_present};
    const struct fb_device fw = {.width = 640, .height = 480, .pitch = 2560, .size = 2560u * 480u,
        .phys = (uint32_t)tmpl->aperture_base, .bpp = 32, .red_size = 8, .red_pos = 16, .green_size = 8, .green_pos = 8,
        .blue_size = 8, .rsvd_size = 8, .rsvd_pos = 24, .mode_id = 0x112, .present = true, .generation = 41};
    struct radeon_kms_worker_env bad = env; bad.host = NULL;
    WCHECK(radeon_kms_worker_register(&w, &bad) == -EINVAL && !f.registered);
    WCHECK(!radeon_kms_worker_register(&w, &env) && f.registered == &w.scanout);
    WCHECK(!strcmp(f.registered->id, "radeon-kms"));
    /* Layouts ATI's KMS driver refuses touch nothing. c25 (design 21.45):
     * the firmware's pitch is not the server's (a 650-pixel VBE pitch on a
     * 640-pixel mode is a 640-pixel screen on ATI's own 640-pixel pitch);
     * a firmware frame whose pitch is below its width is malformed. */
    struct fb_device odd = fw; odd.pitch = 600u * 4u;
    bool owed = true;
    WCHECK(f.registered->handover(&w, &odd, &owed) == -EINVAL && !owed && !host_builds && !f.takes);
    {
        struct xddx_layout l; struct xddx_mode m;
        odd = fw; odd.pitch = 650u * 4u; odd.size = odd.pitch * odd.height;
        WCHECK(!radeon_kms_worker_layout(&odd, &l, &m) && l.pitch_pixels == 640 && m.width == 640);
        odd = fw; odd.width = 4100; odd.pitch = 4160u * 4u;
        WCHECK(radeon_kms_worker_layout(&odd, &l, &m) == -EINVAL);
    }
    odd = fw; odd.bpp = 24;
    WCHECK(f.registered->handover(&w, &odd, &owed) == -EINVAL && !host_builds);
    /* No register window: nothing else taken. */
    host_error = -12;
    WCHECK(f.registered->handover(&w, &fw, &owed) == -12 && !owed && !f.takes && w.stage == RADEON_KMS_WORKER_IDLE);
    host_error = 0;
    if (display_only) {
        /* R100/R200 use the same real provider and ATI KMS lifecycle.
         * The R300 Gallium triangle helpers below are a different Mesa
         * driver and must not be used as evidence for classic GEM/CS. */
        int c = handover_ok(&w, &fw, 0x00224466u);
        if (!c) c = attached(&w, &fw, scanout, ctx, 0x00224466u);
        if (c) return c;
        /* Classic Mesa uses the same authenticated primary and retained
         * DDX back. This checks actual CS validation/CP/fences and DDX
         * submission; the R300 raster oracle below is not an R100 oracle. */
        if (rk_gallium_render_provider && getenv("CIUKI_RADEON_CLASSIC_DDX_MODULE")) {
            rkb_detach(); rkb_reset_boot();
            WCHECK(!rkb_provider_attach(w.provider.generation, 640, 480, 32, wdevice));
            struct rkb_info renderer;
            /* This fixture attaches the active provider directly; it does
             * not acquire the separate native guest's register/VRAM host. */
            WCHECK(!rkb_layout(1, 640, 480, 32, 24, &renderer) &&
                   renderer.driver == RADEON_KMS_CLASSIC_FAMILY && renderer.chipset == wdevice);
            unsigned back = 0, pitch = 0;
            WCHECK(!rkb_back_layout(0, 640, 480, &back, &pitch) && back && pitch >= 2560);
            WCHECK(!rkb_reserve());
            int fd = drmOpen("radeon", "pci:0000:01:00.0");
            WCHECK(fd > 0);
            struct live l = {.lf = radeon_kms_ddx_layer_file(ciuki_radeon_drm_transport_fd(fd)), .back = back};
            WCHECK(l.lf && !rkb_authenticate(l.lf));
            struct classic_cycle cycle = {.worker = &w, .firmware = &fw, .scanout = scanout, .scanout_ctx = ctx};
            unsigned pixels = rk_ddx_model_3d_pixels();
            WCHECK(rk_classic_render_lifecycle &&
                   !rk_classic_render_lifecycle(ciuki_radeon_drm_transport_fd(fd), back, pitch, 640, 480,
                                                live_present, &l, classic_between, &cycle) && l.presents == 3 && cycle.phase == 2);
            WCHECK(!rk_ddx_model_3d_errors() && rk_ddx_model_3d_pixels() > pixels);
            if (!shows(scanout, ctx, 320, 240, 0x000000ffu) || !shows(scanout, ctx, 10, 10, 0x0000ff00u)) {
                uint32_t center = 0, corner = 0;
                (void)scanout(ctx, 320, 240, &center); (void)scanout(ctx, 10, 10, &corner);
                fprintf(stderr, "classic %04x: center=%08x corner=%08x\n", device, center, corner);
            }
            WCHECK(shows(scanout, ctx, 320, 240, 0x000000ffu) && shows(scanout, ctx, 10, 10, 0x0000ff00u));
            if (rk_classic_render_fragments) {
                for (unsigned depth = 16; depth <= 24; depth += 8) {
                    WCHECK(!rk_classic_render_fragments(ciuki_radeon_drm_transport_fd(fd), back, pitch, 640, 480,
                                                         32, depth, live_present, &l));
                    WCHECK(shows(scanout, ctx, 320, 240, 0x0000ff00u) && shows(scanout, ctx, 10, 10, 0) &&
                           !rk_ddx_model_3d_errors());
                }
                const unsigned states = R1D_Z16 | R1D_Z24 | R1D_ALPHA | R1D_BLEND | R1D_STENCIL |
                    R1D_TEXTURE | R1D_FILTER | R1D_COMBINE | R1D_PERSPECTIVE | R1D_PROJECTIVE;
                WCHECK((rk_ddx_model_classic_states() & states) == states);
            }
            if (rk_classic_wgl_render) {
                WCHECK(!rk_classic_wgl_render(ciuki_radeon_drm_transport_fd(fd), back, pitch, 640, 480, 0,
                                               live_present, &l));
                WCHECK(shows(scanout, ctx, 320, 240, 0x000000ffu) && shows(scanout, ctx, 10, 10, 0x0000ff00u));
                unsigned window_back = 0, window_pitch = 0;
                WCHECK(!rkb_provider_window_layout(0, 320, 240, &window_back, &window_pitch) && window_back);
                struct live window = {.lf = l.lf, .back = window_back};
                const struct fb_rect entire = {0, 0, 640, 480};
                WCHECK(!f.ops->fill_rect(f.ops->ctx, &entire, 0x00224466u));
                WCHECK(!rk_classic_wgl_render(ciuki_radeon_drm_transport_fd(fd), window_back, window_pitch, 320, 240, 1,
                                               classic_window_present, &window) && window.presents == 1);
                WCHECK(shows(scanout, ctx, 160, 150, 0x000000ffu) && shows(scanout, ctx, 30, 40, 0x0000ff00u) &&
                       shows(scanout, ctx, 200, 150, 0x00224466u) && shows(scanout, ctx, 270, 150, 0x0000ff00u) &&
                       shows(scanout, ctx, 5, 5, 0x00224466u) && shows(scanout, ctx, 350, 150, 0x00224466u));
                struct classic_resize_live resized = {.client = {.lf = l.lf, .back = window_back},
                                                       .scanout = scanout, .ctx = ctx};
                WCHECK(!rk_classic_render_resize(ciuki_radeon_drm_transport_fd(fd), window_back, window_pitch,
                                                 classic_resize_present, &resized, classic_resize_buffers) &&
                       resized.client.presents == 4 && resized.client.queries == 3);
                WCHECK(shows(scanout, ctx, 180, 150, 0x000000ffu) && shows(scanout, ctx, 21, 31, 0x0000ff00u) &&
                       shows(scanout, ctx, 5, 5, 0x00224466u));
                printf("worker %04x: same classic context resized 320x240 -> 130x70 -> 402x302 -> 320x240, "
                       "real DRI2/CP raw-tiled draw and ATI window PRESENT PASS\n", device);
                printf("worker %04x: production WGL fullscreen and window -> classic Mesa -> actual DRM/DDX, "
                       "raw-tiled scanout samples and untouched outside window PASS\n", device);
            }
            /* fx-radeonops final round (lead review of fx-drmrender, finding 3): the lease holder's
             * close (the adapter's ld_close -> client_closed) gives the DRI2 back and the window
             * back to the server while the device stays reserved, as when render clients remain
             * open; the unreserve then finds nothing held. */
            int back_held = 0, window_held = 0;
            rkb_backs_held(&back_held, &window_held);
            WCHECK(back_held && (window_held || !rk_classic_wgl_render));
            WCHECK(!drmClose(fd));
            WCHECK(!rkb_client_closed());
            rkb_backs_held(&back_held, &window_held);
            WCHECK(!back_held && !window_held && rkb_registered_device());
            rkb_unreserve();
            rkb_backs_held(&back_held, &window_held);
            WCHECK(!back_held && !window_held);
            printf("worker %04x: lease holder close releases the DRI2 and window backs with the device still "
                   "reserved PASS\n", device);
            printf("worker %04x: same live classic GEM/DRI2 context across GPU reset and firmware freeze/thaw, "
                   "upstream CS checker/CP -> ATI DDX PRESENT and raw-tiled colour samples PASS\n", device);
        }
        struct xddx *server = w.server;
        const uint32_t epoch = w.epoch;
        const unsigned resumes = w.resumes;
        c = handback_kept(&w, &fw);
        if (c) return c;
        c = handover_ok(&w, &fw, 0x00336699u);
        if (!c) c = attached(&w, &fw, scanout, ctx, 0x00336699u);
        if (c) return c;
        WCHECK(w.server == server && w.epoch == epoch && w.resumes == resumes + 1 && !w.restarts);
        const struct display_kms_provider *s = f.registered;
        WCHECK(!change_begin() && !s->handback(&w) && !frozen_pins() && !s->release(&w) && !s->restore(&w, &fw));
        if (rk_classic_render_fragments && getenv("CIUKI_RADEON_CLASSIC_DDX_MODULE")) {
            struct fb_device rgb565 = fw;
            rgb565.bpp = 16; rgb565.pitch = 640 * 2; rgb565.size = rgb565.pitch * rgb565.height;
            rgb565.red_size = 5; rgb565.red_pos = 11; rgb565.green_size = 6; rgb565.green_pos = 5;
            rgb565.blue_size = 5; rgb565.blue_pos = 0; rgb565.rsvd_size = rgb565.rsvd_pos = 0;
            rgb565.mode_id = 0x111;
            int e = s->handover(&w, &rgb565, &owed);
            if (e) fprintf(stderr, "worker %04x RGB565: handover=%d reason=%s stage=%u owed=%u\n",
                           device, e, w.reason, (unsigned)w.stage, (unsigned)owed);
            WCHECK(!e && !owed && f.attached && f.frame.bpp == 16);
            rkb_detach(); rkb_reset_boot();
            WCHECK(!rkb_provider_attach(w.provider.generation, 640, 480, 16, wdevice));
            unsigned back = 0, pitch = 0;
            WCHECK(!rkb_back_layout(0, 640, 480, &back, &pitch) && back && pitch >= 1280 && !rkb_reserve());
            int fd = drmOpen("radeon", "pci:0000:01:00.0"); WCHECK(fd > 0);
            struct live l = {.lf = radeon_kms_ddx_layer_file(ciuki_radeon_drm_transport_fd(fd)), .back = back};
            WCHECK(l.lf && !rkb_authenticate(l.lf));
            /* The existing live_present names a 32-bit image. Use a typed
             * callback here so the real provider validates RGB565. */
            for (unsigned depth = 16; depth <= 24; depth += 8) {
                WCHECK(!rk_classic_render_fragments(ciuki_radeon_drm_transport_fd(fd), back, pitch, 640, 480,
                                                     16, depth, present565, &l));
                WCHECK(shows(scanout, ctx, 320, 240, 0x07e0u) && shows(scanout, ctx, 10, 10, 0) &&
                       !rk_ddx_model_3d_errors());
            }
            const unsigned states = R1D_RGB565 | R1D_Z16 | R1D_Z24 | R1D_ALPHA | R1D_BLEND | R1D_STENCIL |
                R1D_TEXTURE | R1D_FILTER | R1D_COMBINE | R1D_PERSPECTIVE | R1D_PROJECTIVE;
            WCHECK((rk_ddx_model_classic_states() & states) == states);
            WCHECK(!drmClose(fd)); rkb_unreserve();
            WCHECK(!change_begin() && !s->handback(&w) && !frozen_pins() && !s->release(&w) && !s->restore(&w, &rgb565));
            printf("worker %04x: RGB565 GEM/CS colour + Z16/Z24 tests and actual ATI PRESENT scanout PASS\n", device);
        }
        /* Retire a frozen graph in stages. A refused server close and then
         * a refused module unload retain exactly that stage, without thaw
         * or another hardware reset just to restore pin counts. */
        WCHECK(!handover_ok(&w, &fw, 0x00336699u));
        WCHECK(!change_begin() && !s->handback(&w) && w.frozen && !frozen_pins());
        const unsigned resumes_before = w.resumes, resets_before = rk_worker_gpu_resets();
        struct xddx *frozen_server = w.server;
        deactivate_error = -EBUSY;
        WCHECK(s->release(&w) == -EBUSY && w.server == frozen_server && w.frozen && !frozen_pins());
        unload_error = -EBUSY;
        WCHECK(s->release(&w) == -EBUSY && !w.server && w.frozen && !frozen_pins());
        WCHECK(!s->release(&w) && !w.frozen && !w.server && !s->release(&w));
        WCHECK(w.resumes == resumes_before && rk_worker_gpu_resets() == resets_before);
        WCHECK(!s->restore(&w, &fw) && w.stage == RADEON_KMS_WORKER_IDLE);
        printf("worker %04x: frozen graph final close, retained server/module retries, no repin/reset PASS\n", device);
        WCHECK(!radeon_kms_worker_unregister(&w) && !f.registered && !w.server && !w.provided);
        WCHECK(radeon_kms_provider_state() == RADEON_KMS_PROVIDER_IDLE && live_allocations == baseline);
        WCHECK(host_builds == host_releases && !forbidden);
        printf("worker %04x: R100/R200 provider, ATI KMS/EXA pixels, freeze/thaw with the same server/front, "
               "firmware handback and complete release PASS; physical tiling/precision oracle remains\n", device);
        return 0;
    }
    /* Two complete cycles ended by the release: the module, the server and
     * the front come and go (c19's sequence, now a present lease's). */
    int c = cycle(&w, &fw, scanout, ctx, 0x00abcdefu);
    if (c) return c;
    WCHECK(host_builds == 1 && host_releases == 1 && aperture_binds == 1 && aperture_unbinds == 1);
    c = cycle(&w, &fw, scanout, ctx, 0x00123456u);
    if (c) return c;
    WCHECK(f.takes == 2 && f.restores == 2 && f.quiesces == 2 && f.withdraws == 2 && f.attaches == 2);
    /* c22 (design 21.35): the module kept across the firmware's use, as
     * Linux keeps radeon.ko across a VT switch: a 3D client kept open. */
    {
        const struct display_kms_provider *s = f.registered;
        c = handover_ok(&w, &fw, 0x00224466u);
        if (!c) c = attached(&w, &fw, scanout, ctx, 0x00224466u);
        if (c) return c;
        struct xddx *server = w.server;
        const uint32_t epoch = w.epoch;
        const unsigned freezes0 = w.freezes;
        int k = rk_provider_keep(wdevice, w.provider.generation, 1);
        if (k) fprintf(stderr, "worker (%04x): kept client failed at line %d\n", wdevice, k);
        WCHECK(!k);
        c = handback_kept(&w, &fw);
        if (c) return c;
        WCHECK(w.freezes == freezes0 + 1 && !w.resumes && radeon_kms_provider_state() == RADEON_KMS_PROVIDER_FROZEN);
        k = rk_provider_keep_away(wdevice);
        if (k) fprintf(stderr, "worker (%04x): kept client while away failed at line %d\n", wdevice, k);
        WCHECK(!k);
        /* The aperture is somebody else's while SUSPENDED: a hand-over that
         * cannot take it changes nothing. */
        f.lease = true;
        bool owed = true;
        WCHECK(s->handover(&w, &fw, &owed) == -EBUSY && !owed && w.stage == RADEON_KMS_WORKER_SUSPENDED);
        f.lease = false;
        /* The return: thaw (re-post, CP, every CRTC's mode forced), EnterVT
         * on the same server, the same front layout, the record back. */
        c = handover_ok(&w, &fw, 0x00336699u);
        if (!c) c = attached(&w, &fw, scanout, ctx, 0x00336699u);
        if (c) return c;
        WCHECK(w.server == server && w.epoch == epoch && w.resumes == 1 && !w.restarts && !strcmp(w.reason, "resumed"));
        WCHECK(w.freezes == freezes0 + 1 && radeon_kms_provider_state() == RADEON_KMS_PROVIDER_LOADED && w.hosted);
        WCHECK(host_builds == host_releases + 1);
        k = rk_provider_keep_resume(wdevice, w.provider.generation, 2, 0);
        if (k) fprintf(stderr, "worker (%04x): kept client resume failed at line %d\n", wdevice, k);
        WCHECK(!k);
        /* Another firmware layout at the return: a new server on the same
         * module (new epoch); the kept client's back went with the old
         * screen. */
        c = handback_kept(&w, &fw);
        if (c) return c;
        struct fb_device fw16 = fw;
        fw16.bpp = 16; fw16.pitch = 1280; fw16.size = 1280u * 480u;
        fw16.red_size = 5; fw16.red_pos = 11; fw16.green_size = 6; fw16.green_pos = 5; fw16.blue_size = 5;
        fw16.rsvd_size = 0; fw16.rsvd_pos = 0; fw16.mode_id = 0x111;
        owed = true;
        f.draw_colour = 0x0000f81fu;
        int e = s->handover(&w, &fw16, &owed);
        if (e) fprintf(stderr, "worker (%04x): 16-bit resume %d reason=%s\n", wdevice, e, w.reason);
        WCHECK(!e && !owed && w.stage == RADEON_KMS_WORKER_ATTACHED && w.restarts == 1 && w.epoch == epoch + 1);
        WCHECK(f.frame.bpp == 16 && f.frame.width == 640 && w.provider.epoch == epoch + 1 && w.provider.bpp == 16);
        k = rk_provider_keep_resume(wdevice, w.provider.generation, 3, 1);
        if (k) fprintf(stderr, "worker (%04x): kept client after the restart failed at line %d\n", wdevice, k);
        WCHECK(!k);
        WCHECK(!rk_provider_keep_close(wdevice));
        /* A module that cannot be kept (the quiesce refuses the frozen
         * proof): c19's hand-back, the clients closed, the away server's
         * exit, the frozen module's unload, the quiesce with the unloaded
         * proof. */
        WCHECK(!change_begin());
        f.quiesce_error = -5;
        e = s->handback(&w);
        if (e) fprintf(stderr, "worker (%04x): fallback handback %d reason=%s\n", wdevice, e, w.reason);
        WCHECK(!e && w.stage == RADEON_KMS_WORKER_QUIESCED && !w.frozen && !w.server && w.freeze_refusals == 1);
        WCHECK(radeon_kms_provider_state() == RADEON_KMS_PROVIDER_IDLE && !w.provided);
        WCHECK(!s->restore(&w, &fw16) && w.stage == RADEON_KMS_WORKER_IDLE && host_builds == host_releases);
    }
    /* fx-r300 c24 (design 21.41): a window drawable's client through drm.c
     * and the adapter kept across the hand-back: parked while the module is
     * frozen, moved to the new generation at the resume, swapping again. */
    {
        const struct display_kms_provider *s = f.registered;
        c = handover_ok(&w, &fw, 0x00446688u);
        if (!c) c = attached(&w, &fw, scanout, ctx, 0x00446688u);
        if (c) return c;
        int k = rk_window_drm_keep(wdevice, w.provider.generation, 6);
        if (k) fprintf(stderr, "worker (%04x): drm window keep failed at line %d\n", wdevice, k);
        WCHECK(!k);
        c = handback_kept(&w, &fw);
        if (c) return c;
        k = rk_window_drm_keep_away(wdevice, fw.generation);
        if (k) fprintf(stderr, "worker (%04x): drm window away failed at line %d\n", wdevice, k);
        WCHECK(!k);
        c = handover_ok(&w, &fw, 0x00557799u);
        if (!c) c = attached(&w, &fw, scanout, ctx, 0x00557799u);
        if (c) return c;
        k = rk_window_drm_keep_resume(wdevice, w.provider.generation, 7);
        if (k) fprintf(stderr, "worker (%04x): drm window resume failed at line %d\n", wdevice, k);
        WCHECK(!k);
        /* Back to idle as a cycle ends: the hand-back, the release, the restore. */
        WCHECK(!change_begin());
        int e = s->handback(s->ctx);
        if (e) fprintf(stderr, "worker (%04x): handback %d reason=%s\n", wdevice, e, w.reason);
        WCHECK(!e && w.stage == RADEON_KMS_WORKER_QUIESCED);
        WCHECK(s->release(s->ctx) == 0 && !w.frozen && !w.server);
        WCHECK(s->restore(s->ctx, &fw) == 0 && w.stage == RADEON_KMS_WORKER_IDLE);
    }
    /* fx-r300 c23 (design 21.38): a full-screen game's mode through the
     * running server (RandR 1.2 RRSetCrtcConfig: xf86RandR12CrtcSet ->
     * xf86CrtcSetModeTransform -> drmmode_set_mode_major on the same front),
     * no hand-back: a 1024x768 desktop, the game at 640x480 (the CRTC's
     * window of the same front), back to 1024x768. */
    {
        const struct display_kms_provider *s = f.registered;
        WCHECK(s->mode_valid && s->mode);
        struct fb_device desk = fw;
        desk.width = 1024; desk.height = 768; desk.pitch = 4096; desk.size = 4096u * 768u; desk.mode_id = 0x118;
        f.draw_x = 5; f.draw_y = 7; f.draw_colour = 0x00135790u;
        bool owed = true;
        int e = s->handover(s->ctx, &desk, &owed);
        if (e) fprintf(stderr, "worker (%04x): 1024x768 handover %d reason=%s\n", wdevice, e, w.reason);
        WCHECK(!e && !owed && w.stage == RADEON_KMS_WORKER_ATTACHED && f.frame.width == 1024 && f.frame.pitch == 4096);
        WCHECK(rk_scanout_width() == 1024 && shows(scanout, ctx, 5, 7, 0x00135790u));
        const uint32_t epoch = w.epoch, frame_phys = f.frame.phys;
        const unsigned handbacks0 = w.handbacks, builds0 = host_builds, takes0 = f.takes;
        /* What the server cannot show on its screen keeps c22's path. */
        struct fb_device game = desk;
        game.width = 640; game.height = 480; game.pitch = 2560; game.size = 2560u * 480u; game.mode_id = 0x112;
        struct fb_device other = game; other.bpp = 16; other.pitch = 1280;
        WCHECK(s->mode_valid(s->ctx, &other) == -EOPNOTSUPP);
        /* c24 (21.44): larger than the screen is the RandR resize route now;
         * this monitor offers no 1280x1024, so it stays refused. */
        other = desk; other.width = 1280; other.height = 1024;
        WCHECK(s->mode_valid(s->ctx, &other) == -EOPNOTSUPP);
        other = game; other.width = 704; other.height = 512;
        WCHECK(s->mode_valid(s->ctx, &other) == -EOPNOTSUPP);   /* no mode of that size */
        WCHECK(s->mode_valid(s->ctx, &game) == 0);
        /* c24 (design 21.42): a full-screen client open on the desktop's
         * screen before the game's mode, through drm.c. */
        const uint32_t invalidations = w.invalidations;
        int k = rk_invalidate_open(wdevice, w.provider.generation, 1024, 768);
        if (k) fprintf(stderr, "worker (%04x): invalidate open failed at line %d\n", wdevice, k);
        WCHECK(!k);
        /* The lease's transaction: change_begin detaches, the provider sets
         * the mode and attaches the 640x480 window of the same front. */
        WCHECK(!change_begin());
        f.draw_x = 9; f.draw_y = 11; f.draw_colour = 0x00a0b0c0u;
        e = s->mode(s->ctx, &game);
        if (e) fprintf(stderr, "worker (%04x): game mode %d reason=%s\n", wdevice, e, w.reason);
        WCHECK(!e && w.stage == RADEON_KMS_WORKER_ATTACHED && f.attached && w.mode_sets == 1);
        WCHECK(f.frame.width == 640 && f.frame.height == 480 && f.frame.pitch == 4096 && f.frame.size == 4096u * 480u &&
               f.frame.phys == frame_phys && f.frame.mode_id == 0x112 && f.frame.bpp == 32);
        WCHECK(w.handbacks == handbacks0 && host_builds == builds0 && f.takes == takes0 && !w.frozen);
        /* c24: the same server and screen: the epoch stays, the server's
         * DRI2 invalidation is counted (decision 2 of 2026-11-29 10:52). */
        WCHECK(w.provided && !w.provider.away && w.provider.width == 640 && w.provider.height == 480 &&
               w.provider.epoch == epoch && w.epoch == epoch && w.provider.invalidations == invalidations + 1);
        /* The CRTC shows the mode; the frame's pixels and the owner's EXA
         * fill at the mode's corner are at the scanout. */
        WCHECK(rk_scanout_width() == 640 && shows(scanout, ctx, 9, 11, 0x00a0b0c0u));
        const struct accel_ops *ops = f.ops;
        const struct fb_rect r = {600, 440, 40, 40};
        WCHECK(!ops->fill_rect(ops->ctx, &r, 0x00fedcbau) && shows(scanout, ctx, 639, 479, 0x00fedcbau));
        /* c24: the client opened before the mode is kept and re-queries. */
        k = rk_invalidate_after(wdevice, w.provider.generation, 640, 480);
        if (k) fprintf(stderr, "worker (%04x): invalidate after the mode failed at line %d\n", wdevice, k);
        WCHECK(!k);
        /* The game's 3D: a whole-mode client presents through the server. */
        int pp = rk_provider_present(wdevice, w.provider.generation, 0x5a);
        if (pp) fprintf(stderr, "worker (%04x): game-mode provider present failed at line %d\n", wdevice, pp);
        WCHECK(!pp);
        /* c24 (design 21.42): the game sets its mode again (the same mode,
         * through the server): another DRI2 invalidation of the screen, the
         * epoch kept; live Mesa's back acquired before it is stale after. */
        pp = live_requery_open(&w);
        if (pp) fprintf(stderr, "worker (%04x): live requery open failed at line %d\n", wdevice, pp);
        WCHECK(!pp);
        f.draw_x = 9; f.draw_y = 11; f.draw_colour = 0x00a0b0c0u;
        pp = live_requery_run(&w, scanout, ctx, 0x2b, &game);
        if (pp == 1) {   /* this tier has no live module: the mode set alone */
            live_skips++;
            WCHECK(!change_begin());
            e = s->mode(s->ctx, &game);
            if (e) fprintf(stderr, "worker (%04x): game mode again %d reason=%s\n", wdevice, e, w.reason);
            WCHECK(!e);
        } else if (pp) {
            fprintf(stderr, "worker (%04x): live requery failed at line %d\n", wdevice, pp);
            WCHECK(!pp);
        }
        WCHECK(f.attached && w.mode_sets == 2 && w.provider.epoch == epoch &&
               w.provider.invalidations == invalidations + 2 && rk_scanout_width() == 640);
        /* A refused withdrawal leaves the mode and the attachment as they were. */
        WCHECK(!change_begin());
        f.withdraw_error = -16;
        WCHECK(s->mode(s->ctx, &desk) == -16 && f.attached && w.stage == RADEON_KMS_WORKER_ATTACHED &&
               f.frame.width == 640 && rk_scanout_width() == 640 && w.provided && !w.provider.away);
        /* The lease's return: the desktop's mode through the server again. */
        WCHECK(!change_begin());
        f.draw_x = 1000; f.draw_y = 700; f.draw_colour = 0x00777777u;
        e = s->mode(s->ctx, &desk);
        if (e) fprintf(stderr, "worker (%04x): desktop mode %d reason=%s\n", wdevice, e, w.reason);
        WCHECK(!e && f.attached && f.frame.width == 1024 && f.frame.height == 768 && f.frame.size == 4096u * 768u &&
               f.frame.mode_id == 0x118 && !w.front.view_width && w.mode_sets == 4);
        WCHECK(rk_scanout_width() == 1024 && shows(scanout, ctx, 1000, 700, 0x00777777u));
        WCHECK(w.provider.width == 1024 && w.provider.epoch == epoch && w.provider.invalidations == invalidations + 3 &&
               w.handbacks == handbacks0);

        /* The end of the case: c22's release path. */
        WCHECK(!change_begin());
        e = s->handback(s->ctx);
        WCHECK(!e && s->release(s->ctx) == 0 && s->restore(s->ctx, &desk) == 0 && w.stage == RADEON_KMS_WORKER_IDLE);
        f.draw_x = 5; f.draw_y = 7;
    }
    /* c24 (design 21.44, lead decision 1 of 2026-11-29 10:52): a game mode
     * larger than the desktop's screen through RandR's RRSetScreenConfig:
     * the CRTC off, ATI's drmmode_xf86crtc_resize (a new front object), the
     * mode; the new front retained and published as a new frame; no
     * hand-back. A full-screen client open before it is kept and re-queries
     * (21.42). The return restores the screen's own size. The 640x480
     * desktop, the game at 800x600 (ATI's resize aligns the pitch to 64
     * pixels: 832, drmmode_get_pitch_align). */
    {
        const struct display_kms_provider *s = f.registered;
        const struct fb_device desk = fw;
        f.draw_x = 5; f.draw_y = 7; f.draw_colour = 0x00246802u;
        bool owed = true;
        int e = s->handover(s->ctx, &desk, &owed);
        if (e) fprintf(stderr, "worker (%04x): 640x480 handover %d reason=%s\n", wdevice, e, w.reason);
        WCHECK(!e && !owed && w.stage == RADEON_KMS_WORKER_ATTACHED && f.frame.width == 640 && f.frame.pitch == 2560);
        WCHECK(rk_scanout_width() == 640 && shows(scanout, ctx, 5, 7, 0x00246802u));
        const uint32_t epoch = w.epoch, invalidations = w.invalidations, frame_phys = f.frame.phys;
        const unsigned handbacks0 = w.handbacks, builds0 = host_builds, takes0 = f.takes, sets0 = w.mode_sets;
        struct fb_device big = desk;
        big.width = 800; big.height = 600; big.pitch = 3328; big.size = 3328u * 600u; big.mode_id = 0x115;
        WCHECK(s->mode_valid(s->ctx, &big) == 0 && !w.home_width && !w.resizes);
        struct fb_device none = desk; none.width = 1280; none.height = 1024;
        WCHECK(s->mode_valid(s->ctx, &none) == -EOPNOTSUPP);   /* no probed mode of that size */
        int k = rk_invalidate_open(wdevice, w.provider.generation, 640, 480);
        if (k) fprintf(stderr, "worker (%04x): resize: invalidate open failed at line %d\n", wdevice, k);
        WCHECK(!k);
        WCHECK(!change_begin());
        f.draw_x = 790; f.draw_y = 590; f.draw_colour = 0x00314159u;
        e = s->mode(s->ctx, &big);
        if (e) fprintf(stderr, "worker (%04x): resize mode %d reason=%s\n", wdevice, e, w.reason);
        WCHECK(!e && f.attached && w.stage == RADEON_KMS_WORKER_ATTACHED && w.resizes == 1 && w.mode_sets == sets0 + 1);
        WCHECK(f.frame.width == 800 && f.frame.height == 600 && f.frame.pitch == 3328 && f.frame.size == 3328u * 600u &&
               f.frame.phys != frame_phys && f.frame.mode_id == 0x115 && w.front.bo.width == 800 &&
               w.home_width == 640 && w.home_height == 480);
        WCHECK(w.handbacks == handbacks0 && host_builds == builds0 && f.takes == takes0 && !w.frozen);
        WCHECK(rk_scanout_width() == 800 && shows(scanout, ctx, 790, 590, 0x00314159u));
        const struct accel_ops *ops = f.ops;
        const struct fb_rect corner = {736, 536, 64, 64};
        WCHECK(!ops->fill_rect(ops->ctx, &corner, 0x00abcdefu) && shows(scanout, ctx, 799, 599, 0x00abcdefu) &&
               shows(scanout, ctx, 736, 536, 0x00abcdefu));
        WCHECK(w.provided && w.provider.width == 800 && w.provider.height == 600 && w.provider.epoch == epoch &&
               w.provider.invalidations == invalidations + 1);
        k = rk_invalidate_after(wdevice, w.provider.generation, 800, 600);
        if (k) fprintf(stderr, "worker (%04x): resize: invalidate after failed at line %d\n", wdevice, k);
        WCHECK(!k);
        /* The return: the screen's own size again (a second resize). */
        WCHECK(s->mode_valid(s->ctx, &desk) == 0);
        WCHECK(!change_begin());
        f.draw_x = 630; f.draw_y = 470; f.draw_colour = 0x00777777u;
        e = s->mode(s->ctx, &desk);
        if (e) fprintf(stderr, "worker (%04x): resize return %d reason=%s\n", wdevice, e, w.reason);
        WCHECK(!e && f.attached && f.frame.width == 640 && f.frame.height == 480 && f.frame.pitch == 2560 &&
               w.front.bo.width == 640 && w.front.bo.height == 480 && !w.home_width && w.resizes == 2);
        WCHECK(rk_scanout_width() == 640 && shows(scanout, ctx, 630, 470, 0x00777777u));
        WCHECK(w.provider.width == 640 && w.provider.epoch == epoch && w.provider.invalidations == invalidations + 2 &&
               w.handbacks == handbacks0);
        /* The end of the case: c22's release path. */
        WCHECK(!change_begin());
        e = s->handback(s->ctx);
        WCHECK(!e && s->release(s->ctx) == 0 && s->restore(s->ctx, &desk) == 0 && w.stage == RADEON_KMS_WORKER_IDLE);
        f.draw_x = 5; f.draw_y = 7;
    }
    /* fx-r300 c25 (design 21.45, lead decision of 2026-11-29 13:03): a
     * desktop shows a frame of its mode's size; ATI's 64-pixel alignment is
     * the pitch only (radeon_kms.c:803-805 displayWidth = RADEON_ALIGN(
     * virtualX, 64), virtualX the mode's width as xf86InitialConfiguration
     * sizes it without a Display Virtual line). The firmware's pitch is the
     * mode's width, as a VBE BIOS reports LinBytesPerScanLine, so it is not
     * a multiple of 64 pixels at 800 and 1400. The monitor offers the four
     * widths (rk_ddc_monitor's second EDID). */
    {
        const struct display_kms_provider *s = f.registered;
        static const struct { unsigned width, height, bpp; uint16_t mode_id; } desktops[] = {
            {800, 600, 32, 0x115}, {1024, 768, 32, 0x118}, {1152, 864, 32, 0x160}, {1400, 1050, 32, 0x161},
            {800, 600, 16, 0x114}};
        rk_ddc_monitor(1);
        for (unsigned i = 0; i < sizeof(desktops) / sizeof(desktops[0]); i++) {
            const unsigned wd = desktops[i].width, ht = desktops[i].height, cpp = desktops[i].bpp / 8u;
            const unsigned aligned = (wd + 63u) & ~63u, pitch = aligned * cpp;
            struct fb_device desk = fw;
            desk.width = wd; desk.height = ht; desk.pitch = wd * cpp; desk.size = desk.pitch * ht;
            desk.mode_id = desktops[i].mode_id;
            if (cpp == 2) {
                desk.bpp = 16; desk.red_size = 5; desk.red_pos = 11; desk.green_size = 6; desk.green_pos = 5;
                desk.blue_size = 5; desk.rsvd_size = 0; desk.rsvd_pos = 0;
            }
            struct xddx_layout layout;
            struct xddx_mode mode;
            WCHECK(!radeon_kms_worker_layout(&desk, &layout, &mode) && layout.pitch_pixels == aligned &&
                   mode.width == wd && mode.height == ht);
            const uint32_t colour = cpp == 2 ? 0x0000f81fu : 0x00a1b2c3u, fill = cpp == 2 ? 0x000007e0u : 0x00d4e5f6u;
            /* The fixture's draw is a 32-bit store (mapped): at 16 bpp it
             * stays at the top-left, where it cannot leave the front. */
            f.draw_x = cpp == 4 ? wd - 1 : 5; f.draw_y = cpp == 4 ? ht - 1 : 7; f.draw_colour = colour;
            bool owed = true;
            int e = s->handover(s->ctx, &desk, &owed);
            if (e) fprintf(stderr, "worker (%04x): %ux%ux%u handover %d reason=%s\n", wdevice, wd, ht, desktops[i].bpp, e,
                           w.reason);
            WCHECK(!e && !owed && w.stage == RADEON_KMS_WORKER_ATTACHED && f.attached);
            if (f.frame.width != wd || f.frame.pitch != pitch)
                fprintf(stderr, "worker (%04x): %ux%u desktop: frame %ux%u pitch %u\n", wdevice, wd, ht, f.frame.width,
                        f.frame.height, f.frame.pitch);
            /* The display's frame, the pinned front and the server's screen:
             * the mode's size on the aligned pitch. */
            WCHECK(f.frame.width == wd && f.frame.height == ht && f.frame.pitch == pitch && f.frame.size == pitch * ht &&
                   f.frame.bpp == desktops[i].bpp && f.frame.mode_id == desk.mode_id);
            WCHECK(w.front.bo.width == wd && w.front.bo.height == ht && w.front.bo.pitch == pitch &&
                   !w.front.view_width && !w.front.view_height);
            struct ciuki_radeon_kms_scanout sc;
            WCHECK(!ciuki_radeon_kms_scanout(w.server, &sc) && sc.width == wd && sc.height == ht && sc.pitch == pitch);
            WCHECK(w.layout.pitch_pixels == aligned && w.mode.width == wd);
            /* The CRTC shows the mode's width; the desktop's last pixel,
             * written through the attached front, is what it scans out. */
            WCHECK(rk_scanout_width() == wd);
            if (cpp == 4) WCHECK(shows(scanout, ctx, wd - 1, ht - 1, colour));
            /* The owner's engine on the front up to the last visible column;
             * the pitch's padding (800: columns 800-831) is not the frame's. */
            const struct accel_ops *ops = f.ops;
            const struct fb_rect edge = {(int)wd - 16, 0, 16, 16};
            WCHECK(!ops->fill_rect(ops->ctx, &edge, fill));
            if (cpp == 4) {
                WCHECK(shows(scanout, ctx, wd - 1, 0, fill) && shows(scanout, ctx, wd - 16, 15, fill) &&
                       !shows(scanout, ctx, wd - 17, 0, fill));
                if (aligned != wd) WCHECK(!shows(scanout, ctx, wd, 0, fill));
            }
            /* The 3D provider record has the screen's size. */
            WCHECK(w.provided && !w.provider.away && w.provider.width == wd && w.provider.height == ht &&
                   w.provider.bpp == desktops[i].bpp);
            /* The cycle's end: the hand-back, the release, the restore. */
            WCHECK(!change_begin());
            e = s->handback(s->ctx);
            WCHECK(!e && s->release(s->ctx) == 0 && s->restore(s->ctx, &desk) == 0 &&
                   w.stage == RADEON_KMS_WORKER_IDLE);
        }
        rk_ddc_monitor(0);
        f.draw_x = 5; f.draw_y = 7;
    }
    /* Publication refused after the module and the server started: every
     * step undone, the lease left quiesced for the firmware (owed). */
    f.publish_error = -5;
    {
        int pe = f.registered->handover(&w, &fw, &owed);
        if (pe != -5 || !owed || w.stage != RADEON_KMS_WORKER_QUIESCED)
            fprintf(stderr, "worker (%04x): publish refusal %d owed=%u stage=%u reason=%s provider=%d\n", wdevice, pe,
                    (unsigned)owed, (unsigned)w.stage, w.reason, (int)radeon_kms_provider_state());
        WCHECK(pe == -5 && owed && w.stage == RADEON_KMS_WORKER_QUIESCED);
    }
    WCHECK(radeon_kms_provider_state() == RADEON_KMS_PROVIDER_IDLE && !w.server && !radeon_kms_front_live());
    WCHECK(!strcmp(w.reason, "publish") && f.quiesced && !f.published);
    WCHECK(radeon_kms_worker_unregister(&w) == -EBUSY);   /* a returned scanout is restored first */
    WCHECK(!f.registered->restore(&w, &fw) && w.stage == RADEON_KMS_WORKER_IDLE);
    f.publish_error = 0;
    /* A refused cleanup must stop at its first retained object, preserve
     * all dependency identities and retry exactly there. No new firmware
     * owner is admitted before the final DMA proof and restore. */
    for (unsigned cut = 0; cut < 7; cut++) {
        const unsigned fronts = front_release_calls, servers = deactivate_calls, modules = unload_calls;
        const unsigned restores = f.restores, hosts = host_builds;
        if (cut == 0) { f.attach_error = -ENOMEM; f.withdraw_error = -EBUSY; }
        else f.publish_error = -ENOMEM;
        if (cut == 1) front_release_error = -EBUSY;
        if (cut == 2) deactivate_error = -EBUSY;
        if (cut == 3) unload_error = -EBUSY;
        if (cut == 4) f.quiesce_error = -EBUSY;
        if (cut == 5) { f.retain_failed_publish = true; f.withdraw_error = -EBUSY; }
        if (cut == 6) { f.retain_failed_publish = true; f.publish_irq_off = true; }
        owed = true;
        WCHECK(f.registered->handover(&w, &fw, &owed) == -ENOMEM && !owed);
        const enum radeon_kms_worker_stage stages[] = {RADEON_KMS_WORKER_PUBLISHED, RADEON_KMS_WORKER_FRONT,
            RADEON_KMS_WORKER_ACTIVE, RADEON_KMS_WORKER_LOADED, RADEON_KMS_WORKER_LEASE,
            RADEON_KMS_WORKER_PUBLISHED, RADEON_KMS_WORKER_PUBLISHED};
        WCHECK(w.stage == stages[cut] && f.restores == restores && !f.attached && !f.quiesced && w.hosted);
        WCHECK(f.published == (cut == 0 || cut >= 5) && (w.publication != 0) == (cut == 0));
        WCHECK((w.server != NULL) == (cut < 3 || cut >= 5) && !!radeon_kms_front_live() == (cut < 2 || cut >= 5));
        WCHECK(front_release_calls == fronts + (cut > 0 && cut < 5) &&
               deactivate_calls == servers + (cut >= 2 && cut < 5) && unload_calls == modules + (cut >= 3 && cut < 5));
        WCHECK(radeon_kms_worker_unregister(&w) == -EBUSY);
        WCHECK(f.registered->restore(&w, &fw) == -EINVAL && f.restores == restores);
        if (cut == 6) WCHECK(f.registered->handback(&w) == -EINVAL && f.published &&
                            front_release_calls == fronts && deactivate_calls == servers && unload_calls == modules);
        worker_flags = 0x200u;
        f.attach_error = f.publish_error = 0; f.retain_failed_publish = f.publish_irq_off = false;
        /* Alternate display hand-back retry and a new hand-over retry. The
         * latter first finishes cleanup, reporting firmware owed; it must
         * not load another module in the same aperture transaction. */
        if (cut & 1u) WCHECK(!f.registered->handback(&w));
        else {
            WCHECK(f.registered->handover(&w, &fw, &owed) == -EAGAIN && owed);
            WCHECK(host_builds == hosts + 1);
        }
        WCHECK(w.stage == RADEON_KMS_WORKER_QUIESCED && f.quiesced && !f.published && !w.server &&
               !radeon_kms_front_live() && radeon_kms_provider_state() == RADEON_KMS_PROVIDER_IDLE);
        WCHECK(front_release_calls == fronts + 1 + (cut == 1) && deactivate_calls == servers + 1 + (cut == 2) &&
               unload_calls == modules + 1 + (cut == 3));
        WCHECK(!f.registered->restore(&w, &fw) && w.stage == RADEON_KMS_WORKER_IDLE && !w.hosted);
        WCHECK(live_allocations == baseline && host_builds == host_releases);
    }
    printf("worker %04x: six retained cleanup boundaries (including unpublished token zero), IF-off refusal and exact-stage retries PASS\n",
           device);
    /* RandR's show/hide pair has the same unpublished-view lifetime as
     * initial takeover. A refused close stops rollback while the view
     * still holds the front; a later hand-back retires it before teardown. */
    for (unsigned irq_off = 0; irq_off < 2; irq_off++) {
        const struct display_kms_provider *s = f.registered;
        WCHECK(!s->handover(&w, &fw, &owed) && !owed && f.attached);
        const unsigned fronts = front_release_calls, servers = deactivate_calls, modules = unload_calls;
        void *server = w.server;
        const uint32_t epoch = w.epoch;
        WCHECK(!change_begin());
        f.publish_error = -ENOMEM;
        f.retain_failed_publish = true;
        f.publish_irq_off = irq_off;
        f.unpublished_withdraw_error = irq_off ? 0 : -EBUSY;
        WCHECK(s->mode(s->ctx, &fw) == -ENOMEM && w.stage == RADEON_KMS_WORKER_PUBLISHED &&
               f.published && !f.publication && !w.publication && !f.attached && w.server == server &&
               radeon_kms_front_live() && w.epoch == epoch && w.provided && w.provider.away);
        WCHECK(front_release_calls == fronts && deactivate_calls == servers && unload_calls == modules);
        WCHECK(s->restore(s->ctx, &fw) == -EINVAL && radeon_kms_worker_unregister(&w) == -EBUSY);
        if (irq_off) WCHECK(s->handback(s->ctx) == -EINVAL && f.published && w.server == server &&
                            w.provided && w.provider.away);
        worker_flags = 0x200u;
        f.publish_error = 0; f.retain_failed_publish = f.publish_irq_off = false;
        WCHECK(!s->handback(s->ctx) && w.stage == RADEON_KMS_WORKER_QUIESCED && !f.published &&
               !w.server && !radeon_kms_front_live());
        WCHECK(!s->restore(s->ctx, &fw) && w.stage == RADEON_KMS_WORKER_IDLE && !w.hosted);
        WCHECK(live_allocations == baseline && host_builds == host_releases);
        printf("worker %04x: RandR unpublished view retains front/server until close retry (IF-off=%u) PASS\n", device, irq_off);
    }
    /* The replacement acquired during ATI's resize is also retained when
     * both front releases refuse. Retrying its release must precede the
     * old front and server, even when that retry itself refuses once. */
    {
        const struct display_kms_provider *s = f.registered;
        WCHECK(!s->handover(&w, &fw, &owed) && !owed && f.attached);
        const unsigned servers = deactivate_calls, modules = unload_calls;
        struct fb_device big = fw;
        big.width = 800; big.height = 600; big.pitch = 3328; big.size = 3328u * 600u; big.mode_id = 0x115;
        WCHECK(!change_begin());
        front_release_error = -EBUSY; front_release_repeats = 1;
        WCHECK(s->mode(s->ctx, &big) == -EBUSY && w.stage == RADEON_KMS_WORKER_FRONT &&
               w.pending_front_live && w.pending_front.bo.width == 800 && w.front.bo.width == 640 &&
               !f.published && !f.attached && w.server && w.provided && w.provider.away);
        WCHECK(deactivate_calls == servers && unload_calls == modules);
        front_release_error = -EBUSY;
        WCHECK(s->handback(s->ctx) == -EBUSY && w.stage == RADEON_KMS_WORKER_FRONT &&
               w.pending_front_live && w.server && deactivate_calls == servers && unload_calls == modules);
        WCHECK(s->restore(s->ctx, &fw) == -EINVAL && radeon_kms_worker_unregister(&w) == -EBUSY);
        WCHECK(!s->handback(s->ctx) && w.stage == RADEON_KMS_WORKER_QUIESCED && !w.pending_front_live &&
               !w.server && !radeon_kms_front_live());
        WCHECK(!s->restore(s->ctx, &fw) && w.stage == RADEON_KMS_WORKER_IDLE && !w.hosted);
        WCHECK(live_allocations == baseline && host_builds == host_releases);
        printf("worker %04x: resize retains old/replacement fronts across refused cleanup retries PASS\n", device);
    }
    /* A refused withdraw keeps the module: the front is attached again. */
    const struct display_kms_provider *s = f.registered;
    f.draw_colour = 0x00777777u;
    WCHECK(!s->handover(&w, &fw, &owed) && !owed && f.attached);
    WCHECK(!change_begin());
    f.withdraw_error = -16;
    WCHECK(s->handback(&w) == -16 && w.stage == RADEON_KMS_WORKER_ATTACHED && f.attached && f.published);
    WCHECK(radeon_kms_provider_state() == RADEON_KMS_PROVIDER_LOADED && w.server && shows(scanout, ctx, 5, 7, 0x00777777u));
    WCHECK(w.provided && !w.provider.away);   /* c22: the record back as it was */
    /* A hang on the live desktop recovers through the module's own
     * fence/reset path. No display transaction, hand-back, new server or
     * publication is needed to draw the next frame. */
    {
        const unsigned resets = rk_worker_gpu_resets(), takes = f.takes, restores = f.restores;
        const unsigned handbacks = w.handbacks, epoch = w.epoch;
        struct xddx *server = w.server;
        const gen_t publication = w.publication;
        const struct fb_device frame = w.frame;
        const struct fb_rect box = {17, 19, 13, 11};
        rk_worker_gpu_hang();
        WCHECK(!f.ops->fill_rect(f.ops->ctx, &box, 0x00bada55u));
        WCHECK(rk_worker_gpu_resets() == resets + 1 && w.server == server && w.epoch == epoch &&
               w.publication == publication && f.takes == takes && f.restores == restores &&
               w.handbacks == handbacks && !memcmp(&w.frame, &frame, sizeof(frame)));
        WCHECK(w.stage == RADEON_KMS_WORKER_ATTACHED && f.attached && w.provided && !w.provider.away);
        WCHECK(!f.ops->fill_rect(f.ops->ctx, &box, 0x00bada55u));
        WCHECK(shows(scanout, ctx, 17, 19, 0x00bada55u) && shows(scanout, ctx, 29, 29, 0x00bada55u));
        printf("worker %04x: upstream hang reset and subsequent EXA draw on the same display generation PASS\n", device);
    }
    /* c22: a kept hand-back, then the module's exit while SUSPENDED: the
     * unregister drops the provider, the away server and the frozen module. */
    WCHECK(!change_begin() && !s->handback(&w) && !s->restore(&w, &fw) && w.stage == RADEON_KMS_WORKER_SUSPENDED);
    WCHECK(!radeon_kms_worker_unregister(&w) && !f.registered && w.stage == RADEON_KMS_WORKER_IDLE);
    WCHECK(radeon_kms_provider_state() == RADEON_KMS_PROVIDER_IDLE && !w.server && !w.provided);
    WCHECK(live_allocations == baseline && host_builds == host_releases && !forbidden);
    printf("worker %04x: RADEON.CKM KMS scanout worker on the module: hand-over (BAR2, lease, provider, ATI KMS, "
           "front pinned, published, attached), desktop pixel and EXA fill at the CRTC scanout, c22 hand-back with "
           "the module kept (LeaveVT, freeze, DMA proof), a client kept open and waiting (EAGAIN), resume (thaw, "
           "EnterVT, same server and back, the client's next frame at the scanout), restart for another layout "
           "(new epoch, dead back), the c19 fallback, release, two released cycles, c23 game mode through the "
           "server (1024x768 screen, 640x480 CRTC window, 3D present, refused withdrawal, return), c25 desktops of 800, "
           "1024, 1152 and 1400 pixels (and 800 at 16 bpp) shown at their mode's width on ATI's 64-pixel pitch, "
           "refusals PASS\n",
           device);
    printf("worker %04x: live Mesa r300 through the provider backend in one run: %u (skipped %u: no live module in "
           "this tier)\n", device, live_runs, live_skips);
    return 0;
}
