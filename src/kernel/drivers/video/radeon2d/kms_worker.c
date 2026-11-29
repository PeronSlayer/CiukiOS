/* RADEON.CKM's KMS scanout worker (design f7-family-radeon-r300.md 21.30).
 * SPDX-License-Identifier: GPL-2.0-only
 *
 * The sequence follows Linux: radeon.ko owns the chip from load to unload
 * (radeon_driver_load_kms / radeon_driver_unload_kms), the X server's KMS
 * driver runs on it (RADEONPreInit_KMS/ScreenInit_KMS, drmmode_set_desired_
 * modes), and the console draws into the pinned scanout object through the
 * aperture (radeon_fb.c radeonfb_create_pinned_object: pin in VRAM, kmap;
 * radeonfb_create: screen_base = kptr). When the display goes back to the
 * firmware, the client leaves (CloseScreen, process exit), the module is
 * unloaded and the fbdev mode is restored, as drm_fb_helper_lastclose and
 * radeon_driver_lastclose_kms (radeon_kms.c:636-639) give the display back. */
#include <ciuki/kernel.h>
#include <ciuki/registry.h>
#include "kms_worker.h"

/* Exact little-endian DRM fourcc codes (libdrm 2.4.110 drm_fourcc.h lines
 * 133, 143, 151), as kms_front.c decodes them. */
#define WORKER_FOURCC(a,b,c,d) ((uint32_t)(a) | (uint32_t)(b) << 8 | (uint32_t)(c) << 16 | (uint32_t)(d) << 24)

int radeon_kms_worker_layout(const struct fb_device *f, struct xddx_layout *layout, struct xddx_mode *mode)
{
    if (!f || !layout || !mode || !f->present || f->windowed || !f->width || !f->height || !f->pitch) return -EINVAL;
    unsigned depth;
    if (f->bpp == 32 && f->red_size == 8 && f->green_size == 8 && f->blue_size == 8) depth = 24;
    else if (f->bpp == 16 && f->green_size == 6) depth = 16;
    else if (f->bpp == 16 && f->green_size == 5) depth = 15;
    else return -EINVAL;
    if (f->pitch % (f->bpp / 8u)) return -EINVAL;
    unsigned pitch = f->pitch / (f->bpp / 8u);
    /* kms_mode_valid (radeon_kms_activation.c): pitch a multiple of 64
     * pixels, at most 4096, at least the width. */
    if (pitch < f->width || pitch > 4096u || pitch % 64u || f->width > 4096u || f->height > 4096u) return -EINVAL;
    *layout = (struct xddx_layout){.bpp = f->bpp, .depth = depth, .pitch_pixels = pitch};
    *mode = (struct xddx_mode){.width = f->width, .height = f->height, .refresh = 0};
    return 0;
}

static int front_frame(const struct radeon_kms_front *bo, uint16_t mode_id, struct fb_device *out)
{
    if (!bo->width || !bo->height || !bo->pitch || bo->physical > UINT32_MAX || bo->bytes > UINT32_MAX ||
        bo->bytes != (unsigned long long)bo->pitch * bo->height) return -EINVAL;
    struct fb_device f = {.width = bo->width, .height = bo->height, .pitch = bo->pitch, .size = (uint32_t)bo->bytes,
                          .phys = (uint32_t)bo->physical, .mode_id = mode_id, .handle = -1};
    switch (bo->format) {
    case WORKER_FOURCC('X','R','2','4'):
        f.bpp = 32; f.red_size = f.green_size = f.blue_size = f.rsvd_size = 8;
        f.red_pos = 16; f.green_pos = 8; f.rsvd_pos = 24;
        break;
    case WORKER_FOURCC('R','G','1','6'):
        f.bpp = 16; f.red_size = f.blue_size = 5; f.green_size = 6; f.red_pos = 11; f.green_pos = 5;
        break;
    case WORKER_FOURCC('X','R','1','5'):
        f.bpp = 16; f.red_size = f.green_size = f.blue_size = 5; f.rsvd_size = 1;
        f.red_pos = 10; f.green_pos = 5; f.rsvd_pos = 15;
        break;
    default: return -EINVAL;
    }
    *out = f;
    return 0;
}

static struct radeon_kms_worker *proving;   /* the worker whose stopped proof runs (one display transaction) */
/* The aperture's DMA-stopped proof: the provider is unloaded (radeon_device_
 * fini stopped the CP and interrupts; provider.c turned bus mastering off and
 * read it back), so no engine can write VRAM any more. */
static bool provider_stopped(int handle, gen_t generation)
{
    return proving && handle == proving->lease.handle && generation == proving->lease.generation &&
        radeon_kms_provider_state() == RADEON_KMS_PROVIDER_IDLE;
}
static int quiesce(struct radeon_kms_worker *w)
{
    proving = w;
    int e = fbdev_aperture_quiesce(&w->lease, provider_stopped);
    proving = NULL;
    return e;
}

/* Undo every step above `w->stage` down to the lease; *owed when the lease
 * is left quiesced for the display's firmware mode set. Returns the first
 * refusal of a step that could not be undone (the device then stays
 * quarantined by that layer, never touched by firmware). */
static int unwind(struct radeon_kms_worker *w, bool *owed)
{
    int first = 0;
#define UNDO(call) do { int u_ = (call); if (u_ && !first) first = u_; } while (0)
    switch (w->stage) {
    case RADEON_KMS_WORKER_ATTACHED:
    case RADEON_KMS_WORKER_OPS:
        radeon2d_kms_ops_end(&w->ops);
        /* fall through */
    case RADEON_KMS_WORKER_PUBLISHED:
        UNDO(fbdev_native_withdraw(&w->lease, w->publication));
        w->publication = 0;
        /* fall through */
    case RADEON_KMS_WORKER_FRONT:
        UNDO(radeon_kms_ddx_front_release(w->front.fd, &w->front.bo));
        /* fall through */
    case RADEON_KMS_WORKER_ACTIVE:
        UNDO(ciuki_radeon_kms_deactivate(w->server));
        w->server = NULL;
        /* fall through */
    case RADEON_KMS_WORKER_LOADED:
        UNDO(radeon_kms_provider_unload());
        /* fall through */
    case RADEON_KMS_WORKER_LEASE:
        if (!first) {
            int e = quiesce(w);
            if (e) first = e;
            else { *owed = true; w->stage = RADEON_KMS_WORKER_QUIESCED; return 0; }
        }
        return first;
    case RADEON_KMS_WORKER_REGISTERS:
        w->env.host_release(w->env.ctx);
        /* fall through */
    default:
        w->stage = RADEON_KMS_WORKER_IDLE;
        return first;
    }
#undef UNDO
}

/* fx-r300 c21 (design 21.34): the activated server's DRI2 for the 3D
 * backend (kms_owner.c provider mode), one server turn each. */
static int p_authenticate(void *ctx, unsigned int magic)
{
    struct radeon_kms_worker *w = ctx;
    return w->stage == RADEON_KMS_WORKER_ATTACHED ? ciuki_radeon_kms_authenticate(w->server, magic) : -ENODEV;
}
static int p_acquire(void *ctx, unsigned int *token, unsigned int *name, unsigned int *pitch)
{
    struct radeon_kms_worker *w = ctx;
    if (w->stage != RADEON_KMS_WORKER_ATTACHED) return -ENODEV;
    struct ciuki_radeon_kms_back back;
    int e = ciuki_radeon_kms_present_acquire(w->server, &back);
    if (e) return e;
    /* The back of the screen pixmap: the attached frame's size and depth. */
    if (back.width != w->frame.width || back.height != w->frame.height || back.cpp * 8u != w->frame.bpp) {
        (void)ciuki_radeon_kms_present_release(w->server, back.token);
        return -EINVAL;
    }
    *token = back.token; *name = back.name; *pitch = back.pitch;
    return 0;
}
static int p_submit(void *ctx, unsigned int token)
{
    struct radeon_kms_worker *w = ctx;
    return w->stage == RADEON_KMS_WORKER_ATTACHED ? ciuki_radeon_kms_present_submit(w->server, token) : -ENODEV;
}
static int p_release(void *ctx, unsigned int token)
{
    struct radeon_kms_worker *w = ctx;
    return w->server ? ciuki_radeon_kms_present_release(w->server, token) : -ENODEV;
}
static void provide(struct radeon_kms_worker *w, bool on)
{
    if (!w->env.present || w->provided == on) return;
    if (on) {
        w->provider = (struct radeon_kms_backend_provider){.ctx = w, .generation = (uint32_t)w->lease.generation,
            .width = w->frame.width, .height = w->frame.height, .bpp = w->frame.bpp,
            .authenticate = p_authenticate, .acquire = p_acquire, .submit = p_submit, .release = p_release};
        w->env.present(w->env.ctx, &w->provider);
    } else {
        w->env.present(w->env.ctx, NULL);
    }
    w->provided = on;
}

static int handover(void *ctx, const struct fb_device *firmware, bool *owed)
{
    struct radeon_kms_worker *w = ctx;
    struct xddx_layout layout;
    struct xddx_mode mode;
    if (!w || !firmware || !owed) return -EINVAL;
    *owed = false;
    if (w->stage != RADEON_KMS_WORKER_IDLE) return -EBUSY;
    w->handovers++;
    int e = radeon_kms_worker_layout(firmware, &layout, &mode);
    if (e) { w->reason = "layout"; goto failed; }
    /* 1. The provider host's register window (BAR2). */
    e = w->env.host(w->env.ctx, &w->host);
    if (e) { w->reason = "registers"; goto failed; }
    w->stage = RADEON_KMS_WORKER_REGISTERS;
    /* 2. The whole VRAM aperture, from the retired firmware frame's claim. */
    e = fbdev_change_take_aperture(w->env.aperture_base, w->env.aperture_bytes, "radeon-kms", &w->lease);
    if (e) { w->reason = "aperture"; goto undo; }
    w->stage = RADEON_KMS_WORKER_LEASE;
    e = registry_activate(w->lease.handle, w->lease.generation);
    if (e) { w->reason = "aperture_activation"; goto undo; }
    w->env.aperture(w->env.ctx, &w->lease);
    /* 3. radeon_driver_load_kms with the whole VRAM (provider.c). */
    w->host.aperture_base = w->env.aperture_base;
    w->host.aperture_bytes = w->env.aperture_bytes;
    e = radeon_kms_provider_load(&w->host);
    if (e) { w->reason = "provider_load"; goto undo; }
    w->stage = RADEON_KMS_WORKER_LOADED;
    /* 4. Xorg InitOutput on the module: the firmware mode as the desired
     * mode, the display generation's DRM lease. */
    e = ciuki_radeon_kms_activate(&w->env.pci, w->env.services, NULL, 0, w->env.pid,
                                  firmware->generation ? firmware->generation : 1u, &layout, &mode, &w->server);
    if (e) { w->server = NULL; w->reason = "activation"; goto undo; }
    w->stage = RADEON_KMS_WORKER_ACTIVE;
    /* 5. The scanout's front retained (pinned in VRAM) and published. */
    struct ciuki_radeon_kms_scanout sc;
    e = ciuki_radeon_kms_scanout(w->server, &sc);
    if (e) { w->reason = "scanout"; goto undo; }
    e = radeon_kms_ddx_front_acquire(sc.fd, sc.framebuffer, sc.crtc, &w->front.bo);
    if (e) { w->reason = "front"; goto undo; }
    w->front.fd = sc.fd;
    w->stage = RADEON_KMS_WORKER_FRONT;
    e = front_frame(&w->front.bo, firmware->mode_id, &w->frame);
    if (e) { w->reason = "front_layout"; goto undo; }
    e = fbdev_native_publish(&w->lease, &w->frame, radeon_kms_native_front_access, &w->front, &w->publication);
    if (e) { w->reason = "publish"; goto undo; }
    w->stage = RADEON_KMS_WORKER_PUBLISHED;
    /* 6. The owner's accel_ops on that front. */
    e = radeon2d_kms_ops_start(&w->ops, w->server, &w->frame);
    if (e) { w->reason = "ops"; goto undo; }
    w->stage = RADEON_KMS_WORKER_OPS;
    /* 7. The front becomes the display's frame (P1). */
    e = fbdev_native_attach(&w->lease, w->publication, 0, &w->ops.ops);
    if (e) { w->reason = "attach"; goto undo; }
    w->stage = RADEON_KMS_WORKER_ATTACHED;
    w->reason = "attached";
    w->error = 0;
    provide(w, true);   /* c21: 3D clients on this server (design 21.34) */
    klog("[display] radeon-kms scanout attached %ux%ux%u pitch=%u front=%08x bytes=%u mode=%u",
         w->frame.width, w->frame.height, w->frame.bpp, w->frame.pitch, w->frame.phys, w->frame.size,
         w->frame.mode_id);
    return 0;
undo:;
    int u = unwind(w, owed);
    if (u) klog("[display] radeon-kms handover undo refused error=%d stage=%u", u, (unsigned)w->stage);
failed:
    w->failures++;
    w->error = e;
    klog("[display] radeon-kms handover failed reason=%s error=%d firmware_owed=%u", w->reason, e, (unsigned)*owed);
    return e;
}

static int handback(void *ctx)
{
    struct radeon_kms_worker *w = ctx;
    if (!w || w->stage != RADEON_KMS_WORKER_ATTACHED) return -EINVAL;
    w->handbacks++;
    /* c21: the 3D backend's clients go first (their files hold the module
     * the unload below needs free), its back is released on the live
     * server. The display's change excludes every other server user. */
    provide(w, false);
    /* fbdev_change_begin stopped the ops and revoked the mapping. The
     * publication goes first; if that is refused, the front is attached
     * again and the display keeps the module (no firmware call). */
    int e = fbdev_native_withdraw(&w->lease, w->publication);
    if (e) {
        w->reason = "withdraw_refused";
        int r = radeon2d_kms_ops_start(&w->ops, w->server, &w->frame);
        if (!r) r = fbdev_native_attach(&w->lease, w->publication, 0, &w->ops.ops);
        if (!r) provide(w, true);
        klog("[display] radeon-kms handback refused error=%d reattach=%d", e, r);
        return e;
    }
    w->publication = 0;
    radeon2d_kms_ops_end(&w->ops);
    w->stage = RADEON_KMS_WORKER_FRONT;
    bool owed = false;
    e = unwind(w, &owed);
    w->reason = e ? "handback_refused" : "handed_back";
    klog("[display] radeon-kms handback result=%d stage=%u", e, (unsigned)w->stage);
    return e ? e : owed ? 0 : -EIO;
}

static int restore(void *ctx, const struct fb_device *confirmed)
{
    struct radeon_kms_worker *w = ctx;
    if (!w || !confirmed || w->stage != RADEON_KMS_WORKER_QUIESCED) return -EINVAL;
    int e = fbdev_aperture_restore(&w->lease, confirmed);
    w->restores++;
    if (e) { w->reason = "restore_refused"; return e; }
    w->env.aperture(w->env.ctx, NULL);
    memset(&w->lease, 0, sizeof(w->lease));
    w->env.host_release(w->env.ctx);
    w->stage = RADEON_KMS_WORKER_IDLE;
    w->reason = "restored";
    return 0;
}

int radeon_kms_worker_register(struct radeon_kms_worker *w, const struct radeon_kms_worker_env *env)
{
    if (!w || !env || !env->host || !env->aperture || !env->host_release || !env->services ||
        !env->aperture_base || !env->aperture_bytes) return -EINVAL;
    if (w->stage != RADEON_KMS_WORKER_IDLE) return -EBUSY;
    w->env = *env;
    w->scanout = (struct display_kms_scanout){.id = "radeon-kms", .ctx = w,
        .handover = handover, .handback = handback, .restore = restore};
    w->reason = "registered";
    return display_kms_register(&w->scanout);
}

int radeon_kms_worker_unregister(struct radeon_kms_worker *w)
{
    if (!w) return -EINVAL;
    if (w->stage != RADEON_KMS_WORKER_IDLE) return -EBUSY;
    return display_kms_unregister(&w->scanout);
}
