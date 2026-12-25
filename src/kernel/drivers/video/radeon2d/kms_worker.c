/* RADEON.CKM's KMS scanout worker (design f7-family-radeon-r300.md 21.30).
 * SPDX-License-Identifier: GPL-2.0-only
 *
 * The sequence follows Linux: radeon.ko owns the chip from load to unload
 * (radeon_driver_load_kms / radeon_driver_unload_kms), the X server's KMS
 * driver runs on it (RADEONPreInit_KMS/ScreenInit_KMS, drmmode_set_desired_
 * modes), and the console draws into the pinned scanout object through the
 * aperture (radeon_fb.c radeonfb_create_pinned_object: pin in VRAM, kmap;
 * radeonfb_create: screen_base = kptr). fx-r300 c22 (design 21.35; lead
 * decision 2 of 2026-11-29, replacing c19's unload): when the display goes
 * back to the firmware the module stays loaded, as Linux keeps radeon.ko
 * across a VT switch: the X server leaves its VT (xf86VTSwitch -> LeaveVT,
 * ATI drops DRM master), the clients keep their files and wait, and the
 * module is frozen with its own PM pair for a powered device
 * (radeon_pmops_freeze/thaw, radeon_drv.c 404-414) because the firmware,
 * unlike Linux's console, reprograms the chip and writes VRAM. At the
 * return the module is thawed and the server enters its VT again
 * (EnterVT: master, drmmode_set_desired_modes). */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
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
    if (f->pitch % (f->bpp / 8u) || f->pitch / (f->bpp / 8u) < f->width) return -EINVAL;
    if (f->width > 4096u || f->height > 4096u) return -EINVAL;
    /* fx-r300 c25 (design 21.45): the firmware frame gives the mode, not the
     * server's pitch. ATI's KMS server gets a screen of the mode's size and
     * its own displayWidth, the width aligned to 64 pixels (radeon_kms.c:
     * 803-805; CIUKI_RADEON_KMS_PITCH): an 800x600 firmware desktop with a
     * 3200-byte VBE pitch becomes an 800x600 screen on an 832-pixel pitch. */
    *layout = (struct xddx_layout){.bpp = f->bpp, .depth = depth, .pitch_pixels = CIUKI_RADEON_KMS_PITCH(f->width)};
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
    if (!proving || handle != proving->lease.handle || generation != proving->lease.generation) return false;
    enum radeon_kms_provider_state st = radeon_kms_provider_state();
    /* c22: a frozen module (CP, write-back, interrupts, GART off; bus
     * mastering off and read back by provider.c) with no aperture mapping
     * left can write nothing either. */
    return st == RADEON_KMS_PROVIDER_IDLE || (st == RADEON_KMS_PROVIDER_FROZEN && !radeon_kms_provider_maps());
}
static int quiesce(struct radeon_kms_worker *w)
{
    proving = w;
    int e = fbdev_aperture_quiesce(&w->lease, provider_stopped);
    proving = NULL;
    return e;
}
static void provide(struct radeon_kms_worker *w, bool on);

/* Undo every step above `w->stage` down to the lease; *owed when the lease
 * is left quiesced for the display's firmware mode set. Returns the first
 * refusal of a step that could not be undone (dependencies stay retained
 * and firmware access stays barred until that layer releases them). */
static int unwind(struct radeon_kms_worker *w, bool *owed)
{
    int e;
    /* A failed publication's provider may have returned with IF clear.
     * The view close then returns EINVAL without releasing anything; do
     * not mistake that refusal for an absent unpublished view. */
    if (!(read_eflags() & 0x200u)) return -EINVAL;
    /* Clients' files hold the module too. Withdraw them only after the
     * context check, before any front/server/module destructor. */
    provide(w, false);
    /* Each stage owns everything below it. A refused release keeps that
     * stage and its identity for the next display transaction; later
     * destructors must never run underneath a retained reference. */
    switch (w->stage) {
    case RADEON_KMS_WORKER_ATTACHED:
    case RADEON_KMS_WORKER_OPS:
        radeon2d_kms_ops_end(&w->ops);
        w->stage = RADEON_KMS_WORKER_PUBLISHED;
        /* fall through */
    case RADEON_KMS_WORKER_PUBLISHED:
        e = fbdev_native_withdraw(&w->lease, w->publication);
        /* A failed publish may retain an unpublished view (token zero;
         * fbdev_native.h). With IF set under our held aperture transaction EINVAL
         * means there is no matching unpublished record to retire. A
         * real retained view's close refusal must keep every dependency. */
        if (e && (w->publication || e != -EINVAL)) return e;
        w->publication = 0;
        w->stage = RADEON_KMS_WORKER_FRONT;
        /* fall through */
    case RADEON_KMS_WORKER_FRONT:
        if (w->pending_front_live) {
            e = radeon_kms_ddx_front_release(w->pending_front.fd, &w->pending_front.bo);
            if (e) return e;
            w->pending_front_live = false;
        }
        e = radeon_kms_ddx_front_release(w->front.fd, &w->front.bo);
        if (e) return e;
        w->stage = RADEON_KMS_WORKER_ACTIVE;
        /* fall through */
    case RADEON_KMS_WORKER_ACTIVE:
        e = ciuki_radeon_kms_deactivate(w->server);
        if (e) return e;
        w->server = NULL;
        w->stage = RADEON_KMS_WORKER_LOADED;
        /* fall through */
    case RADEON_KMS_WORKER_LOADED:
        e = radeon_kms_provider_unload();   /* c22: also a frozen module */
        if (e) return e;
        w->frozen = false;
        w->stage = RADEON_KMS_WORKER_LEASE;
        /* fall through */
    case RADEON_KMS_WORKER_LEASE:
        e = quiesce(w);
        if (e) return e;
        *owed = true;
        w->stage = RADEON_KMS_WORKER_QUIESCED;
        return 0;
    case RADEON_KMS_WORKER_REGISTERS:
        w->env.host_release(w->env.ctx);
        w->hosted = false;
        /* fall through */
    default:
        w->stage = RADEON_KMS_WORKER_IDLE;
        return 0;
    }
}

/* A failed activation/hand-back can leave a stopped display transaction
 * with retained resources. Resume its cleanup before any new bring-up or
 * firmware access, using the exact first unreleased stage above. */
static bool cleanup_pending(const struct radeon_kms_worker *w)
{
    return w->stage >= RADEON_KMS_WORKER_REGISTERS && w->stage <= RADEON_KMS_WORKER_OPS;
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
    /* The back of the screen pixmap: the attached frame's size and depth;
     * c23 (21.38): with a smaller mode on the CRTC the frame is the screen's
     * top-left window, which the screen's back covers (the client draws its
     * frame there at the back's pitch; the copy's visible part is the
     * CRTC's window). */
    if (back.width < w->frame.width || back.height < w->frame.height || back.cpp * 8u != w->frame.bpp) {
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
/* c22 (design 21.36): DRI2 of a GL window on the same server. */
static int p_window_acquire(void *ctx, unsigned int width, unsigned int height, unsigned int *token,
                            unsigned int *name, unsigned int *pitch)
{
    struct radeon_kms_worker *w = ctx;
    if (w->stage != RADEON_KMS_WORKER_ATTACHED) return -ENODEV;
    struct ciuki_radeon_kms_back back;
    int e = ciuki_radeon_kms_window_acquire(w->server, width, height, &back);
    if (e) return e;
    if (back.width != width || back.height != height || back.cpp * 8u != w->frame.bpp) {
        (void)ciuki_radeon_kms_window_release(w->server, back.token);
        return -EINVAL;
    }
    *token = back.token; *name = back.name; *pitch = back.pitch;
    return 0;
}
static int p_window_submit(void *ctx, unsigned int token, int x, int y, const int (*box)[4], unsigned int count)
{
    struct radeon_kms_worker *w = ctx;
    if (w->stage != RADEON_KMS_WORKER_ATTACHED) return -ENODEV;
    if (!box || !count || count > 32u) return -EINVAL;
    struct ciuki_radeon_kms_box b[32];
    for (unsigned int i = 0; i < count; i++) b[i] = (struct ciuki_radeon_kms_box){box[i][0], box[i][1], box[i][2], box[i][3]};
    return ciuki_radeon_kms_window_submit(w->server, token, x, y, b, count);
}
static int p_window_release(void *ctx, unsigned int token)
{
    struct radeon_kms_worker *w = ctx;
    return w->server ? ciuki_radeon_kms_window_release(w->server, token) : -ENODEV;
}

static void provide(struct radeon_kms_worker *w, bool on)
{
    if (!w->env.present) return;
    if (on) {
        /* A first record, or the kept one back from away (c22): the attached
         * frame's generation and size, the server's screen epoch. */
        w->provider = (struct radeon_kms_backend_provider){.ctx = w, .generation = (uint32_t)w->lease.generation,
            .width = w->frame.width, .height = w->frame.height, .bpp = w->frame.bpp,
            .authenticate = p_authenticate, .acquire = p_acquire, .submit = p_submit, .release = p_release,
            .away = false, .epoch = w->epoch, .window_acquire = p_window_acquire, .window_submit = p_window_submit,
            .window_release = p_window_release, .invalidations = w->invalidations};
        w->env.present(w->env.ctx, &w->provider);
        w->provided = true;
    } else if (w->provided) {
        w->env.present(w->env.ctx, NULL);
        w->provided = false;
    }
}
/* c22: the hand-back keeps the record given (clients and back kept, every
 * request waits) until the return gives it again or a release withdraws it. */
static void provide_away(struct radeon_kms_worker *w)
{
    if (!w->env.present || !w->provided || w->provider.away) return;
    w->provider.away = true;
    w->env.present(w->env.ctx, &w->provider);
}

/* c22: everything a frozen hand-back kept, dropped: the provider withdrawn
 * (its clients' files hold the module), the away server's CloseScreen and
 * exit, the frozen module's unload. Nothing here touches the aperture: the
 * freeze emptied VRAM of the module's objects and left nothing mapped. */
static int drop_kept(struct radeon_kms_worker *w)
{
    if (!w->hosted) {
        /* SUSPENDED: the window was given back; the frozen module's unload
         * writes its off values through it. */
        int e = w->env.host(w->env.ctx, &w->host);
        if (e) return e;
        w->hosted = true;
        w->host.aperture_base = w->env.aperture_base;
        w->host.aperture_bytes = w->env.aperture_bytes;
        e = radeon_kms_provider_rehost(&w->host);
        if (e) return e;
    }
    provide(w, false);
    if (w->server) {
        int e = ciuki_radeon_kms_deactivate(w->server);
        if (e) return e;
        w->server = NULL;
    }
    int e = radeon_kms_provider_unload();
    if (e) return e;
    w->frozen = false;
    w->releases++;
    return 0;
}

static int handover(void *ctx, const struct fb_device *firmware, bool *owed)
{
    struct radeon_kms_worker *w = ctx;
    struct xddx_layout layout;
    struct xddx_mode mode;
    if (!w || !firmware || !owed) return -EINVAL;
    *owed = false;
    if (cleanup_pending(w)) {
        int r = unwind(w, owed);
        w->error = r ? r : -EAGAIN;
        w->reason = r ? "cleanup_refused" : "cleanup_complete";
        /* The caller restores the firmware frame when owed; it must not
         * start a second provider in this aperture transaction. */
        return w->error;
    }
    if (w->stage != RADEON_KMS_WORKER_IDLE && w->stage != RADEON_KMS_WORKER_SUSPENDED) return -EBUSY;
    const bool resuming = w->stage == RADEON_KMS_WORKER_SUSPENDED;
    w->handovers++;
    int e = radeon_kms_worker_layout(firmware, &layout, &mode);
    if (e) { w->reason = "layout"; goto failed; }
    if (!resuming) {
        /* 1. The provider host's register window (BAR2). */
        e = w->env.host(w->env.ctx, &w->host);
        if (e) { w->reason = "registers"; goto failed; }
        w->hosted = true;
        w->stage = RADEON_KMS_WORKER_REGISTERS;
    } else {
        /* 1'. c22: the register window claimed again for the kept module
         * (the same function, range and window). */
        e = w->env.host(w->env.ctx, &w->host);
        if (e) { w->reason = "registers"; goto failed; }
        w->hosted = true;
        w->host.aperture_base = w->env.aperture_base;
        w->host.aperture_bytes = w->env.aperture_bytes;
        e = radeon_kms_provider_rehost(&w->host);
        if (e) {
            w->env.host_release(w->env.ctx);
            w->hosted = false;
            w->reason = "registers_changed";
            goto failed;
        }
    }
    /* 2. The whole VRAM aperture, from the retired firmware frame's claim. */
    e = fbdev_change_take_aperture(w->env.aperture_base, w->env.aperture_bytes, "radeon-kms", &w->lease);
    if (e) {
        w->reason = "aperture";
        if (resuming) {   /* nothing else taken: still SUSPENDED, BAR2 given back */
            w->env.host_release(w->env.ctx);
            w->hosted = false;
            goto failed;
        }
        goto undo;
    }
    /* c22: a kept module and server unwind from ACTIVE (CloseScreen, unload). */
    w->stage = resuming ? RADEON_KMS_WORKER_ACTIVE : RADEON_KMS_WORKER_LEASE;
    e = registry_activate(w->lease.handle, w->lease.generation);
    if (e) { w->reason = "aperture_activation"; goto undo; }
    w->env.aperture(w->env.ctx, &w->lease);
    if (resuming) {
        /* 3'. c22: the kept module thawed (bus mastering back, re-post,
         * startup, ring tests, every CRTC's mode forced). */
        e = radeon_kms_provider_resume();
        if (e) { w->reason = "thaw"; goto undo; }
        w->frozen = false;
        w->resumes++;
        /* 4'. The server back on its VT with the firmware mode when it is
         * the server's screen (xf86VTSwitch -> EnterVT: DRM master, desired
         * modes); another layout or size is a new server on the same module
         * (its screen and DRI2 buffers new: epoch). */
        if (!memcmp(&layout, &w->layout, sizeof(layout)) && mode.width == w->mode.width &&
            mode.height == w->mode.height) {
            e = xddx_enter(w->server, &layout, &mode);
            if (e) { w->reason = "enter_vt"; goto undo; }
        } else {
            e = ciuki_radeon_kms_deactivate(w->server);
            if (e) { w->reason = "server_exit"; goto undo; }
            w->server = NULL;
            e = ciuki_radeon_kms_activate(&w->env.pci, w->env.services, NULL, 0, w->env.pid,
                                          firmware->generation ? firmware->generation : 1u, &layout, &mode,
                                          &w->server);
            if (e) { w->server = NULL; w->stage = RADEON_KMS_WORKER_LOADED; w->reason = "activation"; goto undo; }
            w->layout = layout; w->mode = mode;
            w->epoch++;
            w->restarts++;
        }
    } else {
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
        w->layout = layout; w->mode = mode;
        w->epoch++;
    }
    /* 5. The scanout's front retained (pinned in VRAM) and published. */
    w->front.view_width = w->front.view_height = 0;   /* c23: the whole front */
    struct ciuki_radeon_kms_scanout sc;
    e = ciuki_radeon_kms_scanout(w->server, &sc);
    if (e) { w->reason = "scanout"; goto undo; }
    e = radeon_kms_ddx_front_acquire(sc.fd, sc.framebuffer, sc.crtc, &w->front.bo);
    if (e) { w->reason = "front"; goto undo; }
    w->front.fd = sc.fd;
    w->stage = RADEON_KMS_WORKER_FRONT;
    e = front_frame(&w->front.bo, firmware->mode_id, &w->frame);
    if (e) { w->reason = "front_layout"; goto undo; }
    w->publication = 0;
    w->stage = RADEON_KMS_WORKER_PUBLISHED;  /* also retire a failed publish's token-zero view */
    e = fbdev_native_publish(&w->lease, &w->frame, radeon_kms_native_front_access, &w->front, &w->publication);
    if (e) { w->reason = "publish"; goto undo; }
    /* 6. The owner's accel_ops on that front. */
    e = radeon2d_kms_ops_start(&w->ops, w->server, &w->frame);
    if (e) { w->reason = "ops"; goto undo; }
    w->stage = RADEON_KMS_WORKER_OPS;
    /* 7. The front becomes the display's frame (P1). */
    e = fbdev_native_attach(&w->lease, w->publication, 0, &w->ops.ops);
    if (e) { w->reason = "attach"; goto undo; }
    w->stage = RADEON_KMS_WORKER_ATTACHED;
    w->reason = resuming ? "resumed" : "attached";
    w->error = 0;
    provide(w, true);   /* c21: 3D clients on this server (design 21.34); c22: the kept record back */
    klog("[display] radeon-kms scanout %s %ux%ux%u pitch=%u front=%08x bytes=%u mode=%u epoch=%u",
         resuming ? "resumed" : "attached", w->frame.width, w->frame.height, w->frame.bpp, w->frame.pitch,
         w->frame.phys, w->frame.size, w->frame.mode_id, w->epoch);
    return 0;
undo:;
    /* c22: a failed resume ends what the hand-back kept: the clients go
     * first (their files hold the module the unwind unloads). */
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
    if (!w) return -EINVAL;
    if (cleanup_pending(w)) {
        bool owed = false;
        int r = unwind(w, &owed);
        w->reason = r ? "handback_refused" : "handed_back";
        return r ? r : owed ? 0 : -EIO;
    }
    if (w->stage != RADEON_KMS_WORKER_ATTACHED) return -EINVAL;
    if (!(read_eflags() & 0x200u)) return -EINVAL;
    w->handbacks++;
    /* c22: the 3D clients keep their files and the back; they wait. */
    provide_away(w);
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
    /* c22: the front released, the server off its VT, the module frozen,
     * the aperture quiesced with the frozen proof. */
    e = radeon_kms_ddx_front_release(w->front.fd, &w->front.bo);
    if (!e) {
        w->stage = RADEON_KMS_WORKER_ACTIVE;
        e = xddx_leave(w->server);
        if (e) w->reason = "leave_vt";
    } else {
        w->reason = "front_release";
    }
    if (!e) {
        e = radeon_kms_provider_suspend();
        if (e) w->reason = "freeze";
        else w->frozen = true;
    }
    if (!e) {
        e = quiesce(w);
        if (e) w->reason = "quiesce_frozen";
    }
    if (!e) {
        w->stage = RADEON_KMS_WORKER_QUIESCED;
        w->freezes++;
        w->reason = "handed_back_frozen";
        klog("[display] radeon-kms handback frozen epoch=%u", w->epoch);
        return 0;
    }
    /* The module could not be kept for the firmware: c19's hand-back, the
     * clients first (their files hold the module), then CloseScreen and the
     * server's exit, the unload (also of a frozen module) and the quiesce
     * with the unloaded proof. */
    w->freeze_refusals++;
    klog("[display] radeon-kms handback cannot keep the module reason=%s error=%d", w->reason, e);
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
    /* BAR2 goes back to the firmware mode's 2D owner in both cases. */
    w->env.host_release(w->env.ctx);
    w->hosted = false;
    if (w->frozen) {
        /* c22: the module and the server wait for the next hand-over. */
        w->stage = RADEON_KMS_WORKER_SUSPENDED;
        w->reason = "suspended";
        return 0;
    }
    w->stage = RADEON_KMS_WORKER_IDLE;
    w->reason = "restored";
    return 0;
}

/* c22: the display's optional release, after a hand-back (QUIESCED, before
 * its restore) or a restore (SUSPENDED): what was kept for the return goes,
 * because the transaction's next owner needs the device. */
static int release(void *ctx)
{
    struct radeon_kms_worker *w = ctx;
    if (!w) return -EINVAL;
    if (!w->frozen || (w->stage != RADEON_KMS_WORKER_QUIESCED && w->stage != RADEON_KMS_WORKER_SUSPENDED))
        return 0;
    int e = drop_kept(w);
    if (w->stage == RADEON_KMS_WORKER_SUSPENDED && w->hosted) {
        w->env.host_release(w->env.ctx);
        w->hosted = false;
    }
    if (e) { w->reason = "release_refused"; klog("[display] radeon-kms release refused error=%d", e); return e; }
    if (w->stage == RADEON_KMS_WORKER_SUSPENDED) w->stage = RADEON_KMS_WORKER_IDLE;
    w->reason = "released";
    klog("[display] radeon-kms released the kept module");
    return 0;
}

/* ---- fx-r300 c23 (docs/design/f7-family-radeon-r300.md 21.38): a present
 * lease's mode through the running server, as an X client's RandR 1.2
 * RRSetCrtcConfig (xf86RandR12CrtcSet, xf86RandR12.c 1140-1248): the CRTC
 * shows the mode, the screen and its front keep their size, the frame is
 * the front's top-left window of the mode's size at the front's pitch. No
 * hand-back, no firmware. ---- */
/* c24 (design 21.44, lead decision 1 of 2026-11-29 10:52): the RandR 1.0
 * route (RRSetScreenConfig) for a size the screen cannot show as it is, and
 * for the return to the size the screen had before it was enlarged (the
 * size a client restores with the same request). */
static bool resize_route(const struct radeon_kms_worker *w, const struct fb_device *target)
{
    if (ciuki_radeon_kms_crtc_valid(w->server, target->width, target->height, target->bpp)) return true;
    return w->home_width && target->width == w->home_width && target->height == w->home_height &&
           (w->front.bo.width != w->home_width || w->front.bo.height != w->home_height);
}
static int mode_valid(void *ctx, const struct fb_device *target)
{
    struct radeon_kms_worker *w = ctx;
    if (!w || !target || w->stage != RADEON_KMS_WORKER_ATTACHED || !w->server || !w->provided ||
        target->bpp != w->frame.bpp || !target->width || !target->height) return -EOPNOTSUPP;
    if (!resize_route(w, target)) return 0;
    return ciuki_radeon_kms_screen_valid(w->server, target->width, target->height, target->bpp) ? -EOPNOTSUPP : 0;
}
/* c24 (21.44): after the server's resize, the new front (a new buffer
 * object and framebuffer, drmmode_xf86crtc_resize) retained in place of the
 * old one, the server's screen recorded for EnterVT's comparison. */
static int front_renew(struct radeon_kms_worker *w)
{
    if (w->pending_front_live) return -EBUSY;
    struct ciuki_radeon_kms_scanout sc;
    int e = ciuki_radeon_kms_scanout(w->server, &sc);
    if (e) return e;
    struct radeon_kms_front bo;
    e = radeon_kms_ddx_front_acquire(sc.fd, sc.framebuffer, sc.crtc, &bo);
    if (e) return e;
    w->pending_front.bo = bo;
    w->pending_front.fd = sc.fd;
    w->pending_front_live = true;
    e = radeon_kms_ddx_front_release(w->front.fd, &w->front.bo);
    if (e) {
        if (!radeon_kms_ddx_front_release(sc.fd, &bo)) w->pending_front_live = false;
        return e;
    }
    w->front.bo = bo;
    w->front.fd = sc.fd;
    w->pending_front_live = false;
    w->front.view_width = w->front.view_height = 0;
    if (sc.bpp) w->layout.pitch_pixels = sc.pitch / (sc.bpp / 8u);
    w->mode.width = sc.width;
    w->mode.height = sc.height;
    return 0;
}
/* The frame of a width x height window of the pinned front (the whole
 * front when it is the front's size). */
static int view_frame(struct radeon_kms_worker *w, unsigned width, unsigned height, uint16_t mode_id)
{
    const bool whole = width == w->front.bo.width && height == w->front.bo.height;
    struct fb_device f;
    int e = front_frame(&w->front.bo, mode_id, &f);
    if (e) return e;
    if (width > f.width || height > f.height) return -EINVAL;
    w->front.view_width = whole ? 0 : width;
    w->front.view_height = whole ? 0 : height;
    f.width = width; f.height = height; f.size = f.pitch * height;
    w->frame = f;
    return 0;
}
/* From FRONT: published, the owner's ops, attached (handover's steps 5-7). */
static int show(struct radeon_kms_worker *w)
{
    w->publication = 0;
    w->stage = RADEON_KMS_WORKER_PUBLISHED;
    int e = fbdev_native_publish(&w->lease, &w->frame, radeon_kms_native_front_access, &w->front, &w->publication);
    if (e) return e;
    e = radeon2d_kms_ops_start(&w->ops, w->server, &w->frame);
    if (e) return e;
    w->stage = RADEON_KMS_WORKER_OPS;
    e = fbdev_native_attach(&w->lease, w->publication, 0, &w->ops.ops);
    if (e) return e;
    w->stage = RADEON_KMS_WORKER_ATTACHED;
    return 0;
}
static void hide(struct radeon_kms_worker *w)
{
    if (!(read_eflags() & 0x200u)) return;
    if (w->stage == RADEON_KMS_WORKER_OPS) { radeon2d_kms_ops_end(&w->ops); w->stage = RADEON_KMS_WORKER_PUBLISHED; }
    if (w->stage == RADEON_KMS_WORKER_PUBLISHED) {
        int e = fbdev_native_withdraw(&w->lease, w->publication);
        if (!e || (!w->publication && e == -EINVAL)) {
            w->publication = 0;
            w->stage = RADEON_KMS_WORKER_FRONT;
        }
    }
}
static int mode(void *ctx, const struct fb_device *target)
{
    struct radeon_kms_worker *w = ctx;
    if (mode_valid(ctx, target)) return -EOPNOTSUPP;
    const unsigned width = w->frame.width, height = w->frame.height;
    const uint16_t mode_id = w->frame.mode_id;
    w->mode_sets++;
    /* 3D requests wait while the server sets the mode (c22's away). */
    provide_away(w);
    /* fbdev_change_begin stopped the ops and revoked the mapping. */
    int e = fbdev_native_withdraw(&w->lease, w->publication);
    if (e) {
        w->reason = "withdraw_refused";
        int r = radeon2d_kms_ops_start(&w->ops, w->server, &w->frame);
        if (!r) r = fbdev_native_attach(&w->lease, w->publication, 0, &w->ops.ops);
        if (!r) provide(w, true);
        return e;
    }
    w->publication = 0;
    radeon2d_kms_ops_end(&w->ops);
    w->stage = RADEON_KMS_WORKER_FRONT;
    /* The mode on the CRTC; native xf86CrtcSetMode invalidates the screen's
     * DRI2 buffers (xddx_dri2_invalidate). c24 (lead decision 2 of
     * 2026-11-29 10:52, design 21.42): the same server and screen, so the
     * clients are kept (same epoch) and told, as DRI2InvalidateBuffers tells
     * a DRI2 client: the record's invalidation count. */
    const char *step = "crtc_set";
    const bool resize = resize_route(w, target);
    const unsigned screen_width = w->front.bo.width, screen_height = w->front.bo.height;
    bool set = false, resized = false;
    if (resize) {
        /* c24 (21.44): RRSetScreenConfig: the CRTC off, ATI's resize (a new
         * front object), the mode; the new front retained and published
         * as a new frame generation below. A DRI2 invalidation as well. */
        step = "screen_set";
        e = ciuki_radeon_kms_screen_set(w->server, target->width, target->height);
        if (!e) {
            w->invalidations++;
            w->resizes++;
            step = "front_renew";
            e = front_renew(w);
            if (e) {
                /* The server shows a front this worker could not retain:
                 * the change ends with no frame (the display latches the
                 * provider off, as after a failed hand-back). */
                w->reason = "resize_front";
                w->error = e;
                w->mode_failures++;
                klog("[display] radeon-kms resize %ux%u front error=%d", target->width, target->height, e);
                return e;
            }
            resized = true;
            if (!w->home_width) { w->home_width = screen_width; w->home_height = screen_height; }
            else if (w->front.bo.width == w->home_width && w->front.bo.height == w->home_height)
                w->home_width = w->home_height = 0;   /* back at the screen's own size */
        }
    } else {
        e = ciuki_radeon_kms_crtc_set(w->server, target->width, target->height);
        set = !e;
        if (set) w->invalidations++;
    }
    if (!e) { step = "view"; e = view_frame(w, target->width, target->height, target->mode_id); }
    if (!e) { step = "show"; e = show(w); }
    if (!e) {
        w->reason = "mode_set";
        w->error = 0;
        provide(w, true);
        klog("[display] radeon-kms mode %ux%ux%u on the server's %ux%u screen pitch=%u epoch=%u invalidations=%u",
             w->frame.width, w->frame.height, w->frame.bpp, w->front.bo.width, w->front.bo.height,
             w->frame.pitch, w->epoch, w->invalidations);
        return 0;
    }
    /* The previous mode back on the same front, attached again. */
    w->reason = "mode_refused";
    w->error = e;
    w->mode_failures++;
    hide(w);
    int r = w->stage == RADEON_KMS_WORKER_FRONT ? 0 : -EBUSY;
    if (!r && set) r = ciuki_radeon_kms_crtc_set(w->server, width, height);
    /* c24 (21.44): a resize that went through is undone the same way (the
     * screen's previous size, its front retained again, then the previous
     * CRTC window when it was one). */
    if (!r && resized) {
        r = ciuki_radeon_kms_screen_set(w->server, screen_width, screen_height);
        if (!r) { w->invalidations++; r = front_renew(w); }
        if (!r && (width != screen_width || height != screen_height))
            r = ciuki_radeon_kms_crtc_set(w->server, width, height);
        if (!r && w->home_width == screen_width && w->home_height == screen_height) w->home_width = w->home_height = 0;
    }
    if (!r) r = view_frame(w, width, height, mode_id);
    if (!r) r = show(w);
    if (!r) provide(w, true);
    klog("[display] radeon-kms mode %ux%u refused step=%s error=%d previous=%d", target->width, target->height, step, e, r);
    return e;
}

int radeon_kms_worker_register(struct radeon_kms_worker *w, const struct radeon_kms_worker_env *env)
{
    if (!w || !env || !env->host || !env->aperture || !env->host_release || !env->services ||
        !env->aperture_base || !env->aperture_bytes) return -EINVAL;
    if (w->stage != RADEON_KMS_WORKER_IDLE) return -EBUSY;
    w->env = *env;
    w->scanout = (struct display_kms_provider){.id = "radeon-kms", .ctx = w,
        .handover = handover, .handback = handback, .restore = restore, .release = release,
        .mode_valid = mode_valid, .mode = mode};
    w->reason = "registered";
    return display_kms_register(&w->scanout);
}

int radeon_kms_worker_unregister(struct radeon_kms_worker *w)
{
    if (!w) return -EINVAL;
    if (w->stage == RADEON_KMS_WORKER_SUSPENDED) {
        int e = release(w);
        if (e) return e;
    }
    if (w->stage != RADEON_KMS_WORKER_IDLE) return -EBUSY;
    return display_kms_unregister(&w->scanout);
}
