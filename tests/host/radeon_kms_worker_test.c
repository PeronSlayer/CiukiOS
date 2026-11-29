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

typedef int (*rk_worker_scanout_fn)(void *ctx, unsigned x, unsigned y, uint32_t *pixel);
int rk_ddx_activation_worker(unsigned device, const struct radeon_kms_provider_host *tmpl,
                             rk_worker_scanout_fn scanout, void *ctx);

/* fx-r300 c21 (design 21.34), outside the composition: the backend glue's
 * forwarding to the real kms_owner.c (as kms_host.c pw_present) and the
 * client side in radeon_kms_cp_test.c. */
void rkb_provide(const void *provider);
int rk_provider_present(unsigned device, unsigned generation, unsigned frame);
struct rkb_provider_stats { int provider; unsigned back_offers, provider_presents, authentications, closes, sections,
                            section_open; };
void rkb_provider_stats(struct rkb_provider_stats *out);
static unsigned provided, withdrawn;
static void env_present(void *ctx, const struct radeon_kms_backend_provider *p)
{
    (void)ctx;
    if (p) provided++; else withdrawn++;
    rkb_provide(p);
}

#define WCHECK(c) do { if (!(c)) { fprintf(stderr, "worker check (%04x): %s\n", wdevice, #c); return __LINE__; } } while (0)
static unsigned wdevice;

/* ---- the kernel services the worker uses (models) ---- */
void klog(const char *fmt, ...)
{
    if (!getenv("RK_ACTIVATION_LOG")) return;
    va_list ap; va_start(ap, fmt); vfprintf(stderr, fmt, ap); va_end(ap); fputc('\n', stderr);
}
static struct {
    bool lease, active, quiesced, published, attached, restored;
    struct fbdev_aperture_lease token;
    gen_t publication;
    struct fb_device frame;
    fbdev_native_provider_fn provider;
    void *provider_ctx;
    const struct accel_ops *ops;
    unsigned accesses, takes, attaches, withdraws, quiesces, restores;
    int publish_error, withdraw_error, last_applied;
    uint32_t draw_x, draw_y, draw_colour;
    const struct display_kms_scanout *registered;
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
        uint32_t *p = (uint32_t *)(m->mapped + f.draw_y * m->pitch + f.draw_x * 4u);
        *p = f.draw_colour;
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
    if (f.publish_error) return f.publish_error;
    f.frame = *frame; f.provider = provider; f.provider_ctx = ctx;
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
    f.published = false; f.withdraws++;
    return 0;
}
int fbdev_aperture_quiesce(const struct fbdev_aperture_lease *lease, registry_idle_proof_fn proof)
{
    if (!same_lease(lease) || !f.active || f.published || f.quiesced) return -22;
    f.quiesces++;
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
int display_kms_register(const struct display_kms_scanout *p)
{
    if (!p || !p->handover || !p->handback || !p->restore || f.registered) return -16;
    f.registered = p;
    return 0;
}
int display_kms_unregister(const struct display_kms_scanout *p)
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
static int env_host(void *ctx, struct radeon_kms_provider_host *out)
{
    (void)ctx;
    if (host_error) return host_error;
    host_builds++;
    *out = host_template;
    return 0;
}
static void env_aperture(void *ctx, const struct fbdev_aperture_lease *lease)
{ (void)ctx; if (lease) aperture_binds++; else aperture_unbinds++; }
static void env_release(void *ctx) { (void)ctx; host_releases++; }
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
static int cycle(struct radeon_kms_worker *w, const struct fb_device *fw, rk_worker_scanout_fn scanout, void *ctx,
                 uint32_t colour)
{
    const struct display_kms_scanout *s = f.registered;
    bool owed = true;
    f.draw_x = 5; f.draw_y = 7; f.draw_colour = colour;
    int e = s->handover(s->ctx, fw, &owed);
    if (e) fprintf(stderr, "worker (%04x): handover %d reason=%s\n", wdevice, e, w->reason);
    WCHECK(!e && !owed && w->stage == RADEON_KMS_WORKER_ATTACHED && f.attached && f.ops == &w->ops.ops);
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
    /* c21: production Gallium PRESENT while attached (design 21.34). */
    WCHECK(w->provided && provided == withdrawn + 1 && w->provider.generation == (uint32_t)f.token.generation &&
           w->provider.width == 640 && w->provider.height == 480 && w->provider.bpp == 32);
    int pp = rk_provider_present(wdevice, w->provider.generation, colour & 0xffu);
    if (pp) fprintf(stderr, "worker (%04x): provider present failed at line %d\n", wdevice, pp);
    WCHECK(!pp);
    /* A display transaction: change_begin stops the ops, then the hand-back. */
    WCHECK(!change_begin());
    e = s->handback(s->ctx);
    if (e) fprintf(stderr, "worker (%04x): handback %d reason=%s\n", wdevice, e, w->reason);
    WCHECK(!e && w->stage == RADEON_KMS_WORKER_QUIESCED && f.quiesced && !f.published && !w->server);
    /* c21: the provider went first: clients closed, back released. */
    struct rkb_provider_stats ps;
    rkb_provider_stats(&ps);
    WCHECK(!w->provided && provided == withdrawn && !ps.provider && ps.closes >= 1);
    WCHECK(radeon_kms_provider_state() == RADEON_KMS_PROVIDER_IDLE && !radeon_kms_front_live());
    /* The firmware's mode set, then the restore. */
    WCHECK(s->restore(s->ctx, fw) == 0 && w->stage == RADEON_KMS_WORKER_IDLE && !f.lease);
    return 0;
}

int rk_ddx_activation_worker(unsigned device, const struct radeon_kms_provider_host *tmpl,
                             rk_worker_scanout_fn scanout, void *ctx)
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
    /* Layouts ATI's KMS driver refuses touch nothing. */
    struct fb_device odd = fw; odd.pitch = 650u * 4u;
    bool owed = true;
    WCHECK(f.registered->handover(&w, &odd, &owed) == -EINVAL && !owed && !host_builds && !f.takes);
    odd = fw; odd.bpp = 24;
    WCHECK(f.registered->handover(&w, &odd, &owed) == -EINVAL && !host_builds);
    /* No register window: nothing else taken. */
    host_error = -12;
    WCHECK(f.registered->handover(&w, &fw, &owed) == -12 && !owed && !f.takes && w.stage == RADEON_KMS_WORKER_IDLE);
    host_error = 0;
    /* Two complete cycles: the module, the server and the front come and go. */
    int c = cycle(&w, &fw, scanout, ctx, 0x00abcdefu);
    if (c) return c;
    WCHECK(host_builds == 1 && host_releases == 1 && aperture_binds == 1 && aperture_unbinds == 1);
    c = cycle(&w, &fw, scanout, ctx, 0x00123456u);
    if (c) return c;
    WCHECK(f.takes == 2 && f.restores == 2 && f.quiesces == 2 && f.withdraws == 2 && f.attaches == 2);
    /* Publication refused after the module and the server started: every
     * step undone, the lease left quiesced for the firmware (owed). */
    f.publish_error = -5;
    WCHECK(f.registered->handover(&w, &fw, &owed) == -5 && owed && w.stage == RADEON_KMS_WORKER_QUIESCED);
    WCHECK(radeon_kms_provider_state() == RADEON_KMS_PROVIDER_IDLE && !w.server && !radeon_kms_front_live());
    WCHECK(!strcmp(w.reason, "publish") && f.quiesced && !f.published);
    WCHECK(radeon_kms_worker_unregister(&w) == -EBUSY);   /* a returned scanout is restored first */
    WCHECK(!f.registered->restore(&w, &fw) && w.stage == RADEON_KMS_WORKER_IDLE);
    f.publish_error = 0;
    /* A refused withdraw keeps the module: the front is attached again. */
    const struct display_kms_scanout *s = f.registered;
    f.draw_colour = 0x00777777u;
    WCHECK(!s->handover(&w, &fw, &owed) && !owed && f.attached);
    WCHECK(!change_begin());
    f.withdraw_error = -16;
    WCHECK(s->handback(&w) == -16 && w.stage == RADEON_KMS_WORKER_ATTACHED && f.attached && f.published);
    WCHECK(radeon_kms_provider_state() == RADEON_KMS_PROVIDER_LOADED && w.server && shows(scanout, ctx, 5, 7, 0x00777777u));
    WCHECK(!change_begin() && !s->handback(&w) && !s->restore(&w, &fw) && w.stage == RADEON_KMS_WORKER_IDLE);
    WCHECK(!radeon_kms_worker_unregister(&w) && !f.registered);
    WCHECK(live_allocations == baseline && host_builds == host_releases && !forbidden);
    printf("worker %04x: RADEON.CKM KMS scanout worker on the module: hand-over (BAR2, lease, provider, ATI KMS, "
           "front pinned, published, attached), desktop pixel and EXA fill at the CRTC scanout, hand-back (withdraw, "
           "release, CloseScreen, unload, DMA proof), restore, two cycles, refusals PASS\n", device);
    return 0;
}
