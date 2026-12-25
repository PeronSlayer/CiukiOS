/* SPDX-License-Identifier: MIT
 * fx-q3cpu round 5: the copies of the production transport
 * (src/kernel/core/render3d_transport.c direct_control) for the WGL host
 * models, which otherwise call drm_dispatch with the client's own buffer
 * and so could not see a reply the kernel never copies back:
 *  - CIUKI_DRM_CONTROL: the record is copied into "kernel" memory, the
 *    control runs on the copy, and the family's reply bytes
 *    (drm_control_out, Linux drm_ioctl's out_size) are copied back;
 *  - CIUKI_DRM_CONTROL_REF: Savage's 28-byte record is passed as read; a
 *    ciuki_drm_ioctl_ref has its argument copied and its reply bytes copied
 *    back, and the port copies the data range through drm_user_copy.
 *  - CIUKI_DRM_WAIT_VBLANK (fx-legacydrm round 5): direct_wait_vblank's
 *    copy in, drm_wait_vblank on the copy (the client's checks, the
 *    family's wait) and the copy back after every answer (_IOWR).
 *  - CIUKI_DRM_AGES (round 5): direct_ages's drm_ages on a kernel record,
 *    copied out after every answer (_IOR).
 *  - fx-chromerec Part 7: a CONTROL or CONTROL_REF naming the family's
 *    holder UNLOCK (drm_driver unlock_command) goes to drm_holder_unlock
 *    before any lease, pause or generation gate, as direct_control sends it.
 *  - the rest (OPEN, CLOSE, PRESENT, transfers): a lease's request goes
 *    through drm_dispatch_lease, as display_present_drm_control's does
 *    (round 5: an OPEN of the leased mode may be laid out for a page flip).
 *  - fx-gpuhist round 23: a request under a 3D add-in board's token (CIUKI_DRM_VOODOO_TOKEN, opengl32's board probe
 *    sdk/win32/opengl32/voodoo_board.c) never reaches the display service in the production transport:
 *    w32_render3d_call hands it to display_addin_route first (src/kernel/drivers/video/addin.c), which answers ENODEV
 *    while no board module is bound ("Tokens stay recognized while the optional module is absent: clients get ENODEV
 *    rather than sending a private protocol to the primary display"). The model does the same and counts it apart
 *    (addin_probes), so `controls` keeps counting the family's own CONTROL copies, which the wire tests assert on.
 * One address space here: a user address is the pointer itself (only a
 * 32-bit build sends CONTROL_REF). DRM_MODEL_NO_REPLY=1 in the environment
 * skips the copy back, as the transport did before round 5, so a test can
 * show that it depends on the replies. */
#ifndef CIUKI_DRM_TRANSPORT_MODEL_H
#define CIUKI_DRM_TRANSPORT_MODEL_H
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "src/kernel/drivers/video/drm/drm.h"
static struct {
    unsigned controls, refs, ioctl_refs, replies, vblank_waits, ages, addin_probes;
    uint64_t copied, replied, data_read, data_written;
    void (*before_vblank)(void);   /* fx-gpunv A9: runs as a WAIT_VBLANK reaches drm.c */
    void (*after_vblank)(void);    /* fx-gpunv review r1: runs as drm.c answers the WAIT_VBLANK */
    /* fx-chromefin part 9 (review r1 finding 6): direct_control's routing
     * of a request that is not the lease's (a windowed client's goes through
     * display_drawable_drm_control); NULL: drm_dispatch as before. */
    int (*route)(struct render3d_service *, uint32_t, struct ciuki_w32_render3d_args *, void *, uint32_t,
                 const struct fb_device *);
    /* ua_read / ua_write failing on the data range (-EFAULT). */
    bool fault_read, fault_write;
} drm_model;
static int drm_model_read(void *ctx, void *dst, uint32_t address, uint32_t bytes)
{
    (void)ctx;
    if (!bytes) return 0;
    if (!address || drm_model.fault_read) return -14;
    memcpy(dst, (const void *)(uintptr_t)address, bytes);
    drm_model.data_read += bytes;
    return 0;
}
static int drm_model_write(void *ctx, uint32_t address, const void *src, uint32_t bytes)
{
    (void)ctx;
    if (!bytes) return 0;
    if (!address || drm_model.fault_write) return -14;
    memcpy((void *)(uintptr_t)address, src, bytes);
    drm_model.data_written += bytes;
    return 0;
}
static int drm_model_no_reply(void)
{
    static int no_reply = -1;
    if (no_reply < 0) no_reply = getenv("DRM_MODEL_NO_REPLY") != NULL;
    return no_reply;
}
static int drm_model_dispatch(struct render3d_service *s, uint32_t pid, struct ciuki_w32_render3d_args *a, void *data,
                              const struct fb_device *fb, bool lease)
{
    if (a->action == CIUKI_R3D_DRM && a->token == CIUKI_DRM_VOODOO_TOKEN) {
        /* display_addin_route (drivers/video/addin.c) with no add-in module
         * bound: result 0, EINVAL for a bad record (a result or error already
         * set), otherwise ENODEV; the display service never sees it. */
        drm_model.addin_probes++;
        if (a->result || a->error) { a->result = 0; a->error = 22; return -22; }
        a->result = 0; a->error = 19;
        return -19;
    }
    if (a->kind == CIUKI_DRM_CONTROL && a->bytes && data) {
        void *k = malloc(a->bytes);
        assert(k);
        memcpy(k, data, a->bytes);
        int e = drm_holder_unlock(s, pid, a, k, a->bytes);
        if (e == DRM_HOLDER_UNLOCK_NONE)
            e = drm_model.route ? drm_model.route(s, pid, a, k, a->bytes, fb) : drm_dispatch(s, pid, a, k, a->bytes, fb, lease);
        uint32_t out = drm_model_no_reply() ? 0 : drm_control_out(s, a->resource, k, a->bytes);
        if (out) { memcpy(data, k, out); drm_model.replies++; drm_model.replied += out; }
        drm_model.controls++; drm_model.copied += a->bytes;
        free(k);
        return e;
    }
    if (a->kind == CIUKI_DRM_CONTROL_REF) {
        struct drm_user_copy user = {0, drm_model_read, drm_model_write};
        struct drm_control_ref r = {.user = &user, .record_bytes = a->bytes};
        void *k = NULL;
        uint32_t at = 0;
        if (a->bytes == sizeof(r.ref)) memcpy(&r.ref, data, sizeof(r.ref));
        else if (a->bytes == sizeof(r.ioctl)) {
            memcpy(&r.ioctl, data, sizeof(r.ioctl));
            if (r.ioctl.argument_bytes > CIUKI_DRM_IOCTL_ARGUMENT_MAX) return -22;
            r.argument_bytes = r.ioctl.argument_bytes;
            at = r.ioctl.argument_address;
            if (r.argument_bytes) {
                k = malloc(r.argument_bytes);
                assert(k);
                memcpy(k, (const void *)(uintptr_t)at, r.argument_bytes);
                r.argument = k;
                drm_model.copied += r.argument_bytes;
            }
            drm_model.ioctl_refs++;
        } else if (a->bytes) return -22;
        int e = drm_holder_unlock(s, pid, a, &r, a->bytes);
        if (e == DRM_HOLDER_UNLOCK_NONE)
            e = drm_model.route ? drm_model.route(s, pid, a, &r, a->bytes, fb) : drm_dispatch(s, pid, a, &r, a->bytes, fb, lease);
        uint32_t out = drm_model_no_reply() ? 0 : drm_control_out(s, a->resource, k, r.argument_bytes);
        if (out) { memcpy((void *)(uintptr_t)at, k, out); drm_model.replies++; drm_model.replied += out; }
        drm_model.refs++;
        free(k);
        return e;
    }
    if (a->kind == CIUKI_DRM_WAIT_VBLANK) {
        struct ciuki_drm_wait_vblank w;
        if (a->bytes != sizeof(w) || !data) return -22;
        memcpy(&w, data, sizeof(w));
        if (drm_model.before_vblank) drm_model.before_vblank();
        /* The service/lease generation pair is drm_wait_vblank's own check here. */
        int e = drm_wait_vblank(s, pid, a, &w, NULL, NULL);
        if (drm_model.after_vblank) drm_model.after_vblank();
        memcpy(data, &w, sizeof(w));
        drm_model.vblank_waits++;
        return e;
    }
    if (a->kind == CIUKI_DRM_AGES) {
        struct ciuki_drm_ages g;
        if (a->bytes != sizeof(g) || !data) return -22;
        int e = drm_ages(s, pid, a, &g);
        memcpy(data, &g, sizeof(g));
        drm_model.ages++;
        return e;
    }
    if (drm_model.route) return drm_model.route(s, pid, a, data, a->bytes, fb);
    return lease ? drm_dispatch_lease(s, pid, a, data, a->bytes, fb) : drm_dispatch(s, pid, a, data, a->bytes, fb, false);
}
#endif
