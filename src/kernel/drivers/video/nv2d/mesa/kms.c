/* SPDX-License-Identifier: GPL-2.0-only
 * v3.3 DRM IRQ/event and connector personality. Original KMS core/helpers
 * and output units own their records. All entries run in the private
 * serialized service context, including deferred IRQ and work processing.
 * No pointer is cast to the v6.1 shared DRM personality.
 */
/* Portions adapted from Linux v3.3 drm_irq.c and nv50_crtc.c. */
/*
 * Copyright (C) 2008 Maarten Maathuis.
 * All Rights Reserved.
 *
 * Permission is hereby granted, free of charge, to any person obtaining
 * a copy of this software and associated documentation files (the
 * "Software"), to deal in the Software without restriction, including
 * without limitation the rights to use, copy, modify, merge, publish,
 * distribute, sublicense, and/or sell copies of the Software, and to
 * permit persons to whom the Software is furnished to do so, subject to
 * the following conditions:
 *
 * The above copyright notice and this permission notice (including the
 * next paragraph) shall be included in all copies or substantial
 * portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
 * EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
 * MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.
 * IN NO EVENT SHALL THE COPYRIGHT OWNER(S) AND/OR ITS SUPPLIERS BE
 * LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION
 * OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION
 * WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
 *
 */
/*
 * Created: Fri Mar 19 14:30:16 1999 by faith@valinux.com
 *
 * Copyright 1999, 2000 Precision Insight, Inc., Cedar Park, Texas.
 * Copyright 2000 VA Linux Systems, Inc., Sunnyvale, California.
 * All Rights Reserved.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice (including the next
 * paragraph) shall be included in all copies or substantial portions of the
 * Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
 * VA LINUX SYSTEMS AND/OR ITS SUPPLIERS BE LIABLE FOR ANY CLAIM, DAMAGES OR
 * OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE,
 * ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR
 * OTHER DEALINGS IN THE SOFTWARE.
 */
#include "port.h"
#include "nouveau_drv.h"
#include "nouveau_crtc.h"
#include "nouveau_connector.h"
#include "drm_crtc_helper.h"
#include "../../linuxdrm/linuxdrm.h"

int ciuki_nv_kms_output(struct drm_device *dev, uint32_t index, struct linuxdrm_kms_output *out,
                       struct linuxdrm_kms_mode *modes, uint32_t max)
{
    if (!out || (max && !modes)) return -EINVAL;
    struct drm_connector *connector = NULL, *at;
    list_for_each_entry(at, &dev->mode_config.connector_list, head) {
        if (!index--) { connector = at; break; }
    }
    if (!connector) return -ENOENT;
    mutex_lock(&dev->mode_config.mutex);
    int ret = connector->funcs->fill_modes ?
        connector->funcs->fill_modes(connector, dev->mode_config.max_width, dev->mode_config.max_height) : 0;
    if (ret < 0) { mutex_unlock(&dev->mode_config.mutex); return ret; }
    memset(out, 0, sizeof(*out));
    out->connector_id = connector->base.id;
    out->connector_type = connector->connector_type;
    out->status = connector->status;
    out->width_mm = connector->display_info.width_mm;
    out->height_mm = connector->display_info.height_mm;
    snprintf(out->name, sizeof(out->name), "%s", drm_get_connector_name(connector));
    struct drm_display_mode *mode;
    list_for_each_entry(mode, &connector->modes, head) {
        if (out->modes < max) {
            struct linuxdrm_kms_mode *copy = &modes[out->modes];
            memset(copy, 0, sizeof(*copy));
            copy->clock = mode->clock;
            copy->hdisplay = mode->hdisplay; copy->hsync_start = mode->hsync_start;
            copy->hsync_end = mode->hsync_end; copy->htotal = mode->htotal;
            copy->vdisplay = mode->vdisplay; copy->vsync_start = mode->vsync_start;
            copy->vsync_end = mode->vsync_end; copy->vtotal = mode->vtotal;
            copy->flags = mode->flags; copy->type = mode->type;
            copy->vrefresh = drm_mode_vrefresh(mode);
            snprintf(copy->name, sizeof(copy->name), "%s", mode->name);
        }
        out->modes++;
    }
    mutex_unlock(&dev->mode_config.mutex);
    return 0;
}

void ciuki_nv_linux_connector_cleanup(struct drm_connector *);
int ciuki_nv_linux_mode_page_flip_ioctl(struct drm_device *, void *, struct drm_file *);

void drm_connector_cleanup(struct drm_connector *connector)
{
    /* v3.3 drm_mode_remove frees modes without retiring their object IDs.
     * Retire all three lists through drm_mode_destroy before invoking the
     * original connector cleanup, avoiding stale IDR pointers after EDID. */
    struct list_head *lists[] = {&connector->probed_modes, &connector->modes, &connector->user_modes};
    for (unsigned i = 0; i < ARRAY_SIZE(lists); i++) {
        struct drm_display_mode *mode, *next;
        list_for_each_entry_safe(mode, next, lists[i], head) {
            list_del(&mode->head);
            drm_mode_destroy(connector->dev, mode);
        }
    }
    drm_mode_connector_update_edid_property(connector, NULL);
    ciuki_nv_linux_connector_cleanup(connector);
}

int drm_mode_page_flip_ioctl(struct drm_device *dev, void *data, struct drm_file *file)
{
    struct drm_mode_crtc_page_flip *req = data;
    if (req->flags & DRM_MODE_PAGE_FLIP_EVENT)
        return ciuki_nv_linux_mode_page_flip_ioctl(dev, data, file);
    /* The original failure path dereferences its NULL event for a flip
     * without EVENT. Preserve validation and callback semantics, return
     * its error without touching a nonexistent event or its quota. */
    if (req->flags || req->reserved) return -EINVAL;
    struct drm_mode_object *c = drm_mode_object_find(dev, req->crtc_id, DRM_MODE_OBJECT_CRTC);
    struct drm_mode_object *f = drm_mode_object_find(dev, req->fb_id, DRM_MODE_OBJECT_FB);
    if (!c || !f) return -EINVAL;
    struct drm_crtc *crtc = obj_to_crtc(c);
    if (!crtc->fb) return -EBUSY;
    if (!crtc->funcs->page_flip) return -EINVAL;
    mutex_lock(&dev->mode_config.mutex);
    int ret = crtc->funcs->page_flip(crtc, obj_to_fb(f), NULL);
    mutex_unlock(&dev->mode_config.mutex);
    return ret;
}

/* ---- vblank: Linux v3.3 drivers/gpu/drm/drm_irq.c --------------------------
 * (sha256 cad86d61dbab1b310ab3a04abbe6b454841610345b9078ca720ba1c73de4b4ac,
 * https://raw.githubusercontent.com/torvalds/linux/v3.3/drivers/gpu/drm/drm_irq.c)
 * fx-gpunv A9: the counts, timestamps, waits and events of upstream, in the
 * port's serialized context (spinlocks and atomics collapse). Recorded
 * differences, none observable by a client of this driver:
 *  - drm_vblank_offdelay is 0 (Linux's drm.vblankoffdelay=0 option):
 *    drm_vblank_put never arms vblank_disable_fn, so an enabled CRTC
 *    interrupt stays enabled until drm_vblank_cleanup;
 *  - nouveau v3.3 has no get_vblank_timestamp (nouveau_drv.c 422-425), so
 *    every timestamp is drm_get_last_vbltimestamp's do_gettimeofday
 *    (738-753) and the precise-timestamp branches of vblank_disable_and_save
 *    and drm_update_vblank_count never run; its get_vblank_counter is
 *    drm_vblank_count itself, so drm_update_vblank_count adds nothing;
 *  - the per-CRTC arrays are fixed for the two pre-NV50 CRTCs (count <= 2). */
#define DRM_REDUNDANT_VBLIRQ_THRESH_NS 1000000 /* drm_irq.c 57 */
/* drm_irq.c 46-48 vblanktimestamp(); drmP.h 687 DRM_VBLANKTIME_RBSIZE 2. */
static struct timeval *vblanktimestamp(struct drm_device *dev, int crtc, u32 count)
{ return &dev->vblank_time[crtc][count % 2u]; }
static s64 timeval_ns(const struct timeval *t)
{ return (s64)t->tv_sec * 1000000000LL + (s64)t->tv_usec * 1000LL; }
/* drm_irq.c 90-94 */
static void clear_vblank_timestamps(struct drm_device *dev, int crtc)
{ memset(dev->vblank_time[crtc], 0, sizeof(dev->vblank_time[crtc])); }
int drm_vblank_init(struct drm_device *dev, int count)
{
    if (count < 0 || count > 2 || dev->num_crtcs) return -EINVAL;
    if (!dev->vblank_event_list.next) INIT_LIST_HEAD(&dev->vblank_event_list);
    else if (!list_empty(&dev->vblank_event_list)) return -EBUSY;
    memset(dev->vblank_sequence, 0, sizeof(dev->vblank_sequence));
    memset(dev->vblank_time, 0, sizeof(dev->vblank_time));
    memset(dev->last_vblank_wait, 0, sizeof(dev->last_vblank_wait));
    dev->num_crtcs = count;
    return 0;
}
void drm_vblank_cleanup(struct drm_device *dev)
{
    for (int i = 0; i < dev->num_crtcs; i++) {
        if (dev->vblank_enabled[i]) dev->driver->disable_vblank(dev, i);
        dev->vblank_enabled[i] = 0;
        dev->vblank_refs[i] = dev->vblank_inmodeset[i] = 0;
        clear_vblank_timestamps(dev, i);
    }
    /* Every file is released before the unload (drm_events_release took
     * its queued events); an event left here has no reader. */
    if (dev->vblank_event_list.next) {
        struct drm_pending_vblank_event *e, *t;
        list_for_each_entry_safe(e, t, &dev->vblank_event_list, base.link) {
            list_del(&e->base.link);
            ciuki_nv_event_destroy(&e->base);
        }
    }
    dev->num_crtcs = 0;
}
u32 drm_vblank_count(struct drm_device *dev, int crtc)
{ return crtc >= 0 && crtc < dev->num_crtcs ? dev->vblank_sequence[crtc] : 0; }
/* drm_irq.c 785-802 (the seqlock retry has no concurrent writer here). */
u32 drm_vblank_count_and_time(struct drm_device *dev, int crtc, struct timeval *vblanktime)
{
    u32 cur = drm_vblank_count(dev, crtc);
    *vblanktime = crtc >= 0 && crtc < dev->num_crtcs ? *vblanktimestamp(dev, crtc, cur) : (struct timeval){0, 0};
    return cur;
}
/* drm_irq.c 1240-1272 */
void drm_handle_vblank_events(struct drm_device *dev, int crtc)
{
    struct drm_pending_vblank_event *e, *t;
    struct timeval now;
    unsigned int seq = drm_vblank_count_and_time(dev, crtc, &now);
    list_for_each_entry_safe(e, t, &dev->vblank_event_list, base.link) {
        if (e->pipe != crtc) continue;
        if ((seq - e->event.sequence) > (1 << 23)) continue;
        e->event.sequence = seq;
        e->event.tv_sec = now.tv_sec;
        e->event.tv_usec = now.tv_usec;
        drm_vblank_put(dev, e->pipe);
        list_move_tail(&e->base.link, &e->base.file_priv->event_list);
        wake_up_interruptible(&e->base.file_priv->event_wait);
    }
}
/* drm_irq.c 1284-1350. nouveau counts in software: each acknowledged CRTC
 * interrupt is one vblank (nv04_display.c 252-263); no timer, poll or page
 * flip synthesizes one. The redundant-interrupt filter is upstream's. */
bool drm_handle_vblank(struct drm_device *dev, int crtc)
{
    if (!dev->num_crtcs) return false;
    if (crtc < 0 || crtc >= dev->num_crtcs || !dev->vblank_enabled[crtc]) return false;
    u32 vblcount = dev->vblank_sequence[crtc];
    struct timeval tvblank;
    do_gettimeofday(&tvblank);   /* drm_get_last_vbltimestamp(..., DRM_CALLED_FROM_VBLIRQ) */
    s64 diff_ns = timeval_ns(&tvblank) - timeval_ns(vblanktimestamp(dev, crtc, vblcount));
    if (diff_ns > DRM_REDUNDANT_VBLIRQ_THRESH_NS || diff_ns < -DRM_REDUNDANT_VBLIRQ_THRESH_NS) {
        *vblanktimestamp(dev, crtc, vblcount + 1) = tvblank;
        dev->vblank_sequence[crtc]++;
    }
    drm_handle_vblank_events(dev, crtc);
    return true;
}
/* drm_irq.c 880-917 (drm_update_vblank_count adds 0, see above). */
int drm_vblank_get(struct drm_device *dev, int crtc)
{
    if (crtc < 0 || crtc >= dev->num_crtcs) return -EINVAL;
    int ret = 0;
    if (++dev->vblank_refs[crtc] == 1) {
        if (!dev->vblank_enabled[crtc]) {
            ret = dev->driver->enable_vblank(dev, crtc);
            if (ret) dev->vblank_refs[crtc]--;
            else dev->vblank_enabled[crtc] = 1;
        }
    } else if (!dev->vblank_enabled[crtc]) {
        dev->vblank_refs[crtc]--;
        ret = -EINVAL;
    }
    return ret;
}
void drm_vblank_put(struct drm_device *dev, int crtc)
{
    if (crtc < 0 || crtc >= dev->num_crtcs || !dev->vblank_refs[crtc]) return;
    dev->vblank_refs[crtc]--;
    /* drm_vblank_offdelay 0: no vblank_disable_timer (see above). */
}
/* drm_irq.c 982-1018 */
void drm_vblank_pre_modeset(struct drm_device *dev, int crtc)
{
    if (crtc < 0 || crtc >= dev->num_crtcs || dev->vblank_inmodeset[crtc]) return;
    dev->vblank_inmodeset[crtc] = 1;
    if (!drm_vblank_get(dev, crtc)) dev->vblank_inmodeset[crtc] |= 2;
}
void drm_vblank_post_modeset(struct drm_device *dev, int crtc)
{
    if (crtc < 0 || crtc >= dev->num_crtcs) return;
    if (dev->vblank_inmodeset[crtc] & 2) drm_vblank_put(dev, crtc);
    dev->vblank_inmodeset[crtc] = 0;
}
/* drm_irq.c 1030-1061 (DRM_IOCTL_MODESET_CTL, drm_drv.c 130). */
int drm_modeset_ctl(struct drm_device *dev, void *data, struct drm_file *file_priv)
{
    struct drm_modeset_ctl *modeset = data;
    (void)file_priv;
    if (!dev->num_crtcs) return 0;
    unsigned int crtc = modeset->crtc;
    if (crtc >= (unsigned int)dev->num_crtcs) return -EINVAL;
    switch (modeset->cmd) {
    case _DRM_PRE_MODESET: drm_vblank_pre_modeset(dev, crtc); return 0;
    case _DRM_POST_MODESET: drm_vblank_post_modeset(dev, crtc); return 0;
    default: return -EINVAL;
    }
}
/* drm_irq.c 1063-1137 */
static int drm_queue_vblank_event(struct drm_device *dev, int pipe, union drm_wait_vblank *vblwait,
                                  struct drm_file *file_priv)
{
    struct timeval now;
    unsigned int seq;
    int ret;
    struct drm_pending_vblank_event *e = kzalloc(sizeof *e, GFP_KERNEL);
    if (e == NULL) { ret = -ENOMEM; goto err_put; }
    e->pipe = pipe;
    e->base.pid = file_priv->pid;   /* current->pid: the opener's */
    e->event.base.type = DRM_EVENT_VBLANK;
    e->event.base.length = sizeof e->event;
    e->event.user_data = vblwait->request.signal;
    e->base.event = &e->event.base;
    e->base.file_priv = file_priv;
    e->base.destroy = (void (*)(struct drm_pending_event *))kfree;
    if (file_priv->event_space < (int)sizeof e->event) { ret = -EBUSY; goto err_unlock; }
    file_priv->event_space -= sizeof e->event;
    seq = drm_vblank_count_and_time(dev, pipe, &now);
    if ((vblwait->request.type & _DRM_VBLANK_NEXTONMISS) && (seq - vblwait->request.sequence) <= (1 << 23)) {
        vblwait->request.sequence = seq + 1;
        vblwait->reply.sequence = vblwait->request.sequence;
    }
    e->event.sequence = vblwait->request.sequence;
    if ((seq - vblwait->request.sequence) <= (1 << 23)) {
        e->event.sequence = seq;
        e->event.tv_sec = now.tv_sec;
        e->event.tv_usec = now.tv_usec;
        drm_vblank_put(dev, pipe);
        list_add_tail(&e->base.link, &e->base.file_priv->event_list);
        wake_up_interruptible(&e->base.file_priv->event_wait);
        vblwait->reply.sequence = seq;
    } else {
        /* drm_handle_vblank_events will call drm_vblank_put */
        list_add_tail(&e->base.link, &dev->vblank_event_list);
        vblwait->reply.sequence = vblwait->request.sequence;
    }
    return 0;
err_unlock:
    kfree(e);
err_put:
    drm_vblank_put(dev, pipe);
    return ret;
}
/* DRM_WAIT_ON(ret, vbl_queue, timeout, condition) of drm_wait_vblank. A WGL
 * client's wait (device.c nv_mesa_wait_vblank) sleeps outside the presenter
 * section: in that mode the port checks once (one wait step, which services
 * a pending CRTC interrupt as the line would) and answers -EAGAIN, and the
 * seam's caller sleeps and asks again with the absolute target; at its 3 s
 * bound it asks once more (vblank_poll 2) and gets DRM_WAIT_ON's -EBUSY. */
#define VBLANK_WAIT_ON(ret, timeout, condition) do {                                       \
        struct ciuki_nv_port *_vp = ciuki_nv_current;                                       \
        if (_vp && _vp->vblank_poll) {                                                      \
            ciuki_nv_wait_step();                                                           \
            (ret) = (condition) ? 0 : _vp->vblank_poll > 1 ? -EBUSY : -EAGAIN;              \
        } else DRM_WAIT_ON(ret, unused, timeout, condition);                                \
    } while (0)
/* drm_irq.c 1153-1238 (DRM_IOCTL_WAIT_VBLANK, DRM_UNLOCKED: drm_drv.c 128). */
int drm_wait_vblank(struct drm_device *dev, void *data, struct drm_file *file_priv)
{
    union drm_wait_vblank *vblwait = data;
    int ret = 0;
    unsigned int flags, seq, crtc, high_crtc;
    if ((!drm_dev_to_irq(dev)) || (!dev->irq_enabled)) return -EINVAL;
    if (vblwait->request.type & _DRM_VBLANK_SIGNAL) return -EINVAL;
    if (vblwait->request.type & ~(_DRM_VBLANK_TYPES_MASK | _DRM_VBLANK_FLAGS_MASK | _DRM_VBLANK_HIGH_CRTC_MASK))
        return -EINVAL;
    flags = vblwait->request.type & _DRM_VBLANK_FLAGS_MASK;
    high_crtc = (vblwait->request.type & _DRM_VBLANK_HIGH_CRTC_MASK);
    if (high_crtc) crtc = high_crtc >> _DRM_VBLANK_HIGH_CRTC_SHIFT;
    else crtc = flags & _DRM_VBLANK_SECONDARY ? 1 : 0;
    if (crtc >= (unsigned int)dev->num_crtcs) return -EINVAL;
    ret = drm_vblank_get(dev, crtc);
    if (ret) return ret;
    seq = drm_vblank_count(dev, crtc);
    switch (vblwait->request.type & _DRM_VBLANK_TYPES_MASK) {
    case _DRM_VBLANK_RELATIVE:
        vblwait->request.sequence += seq;
        vblwait->request.type &= ~_DRM_VBLANK_RELATIVE;
        /* fall through */
    case _DRM_VBLANK_ABSOLUTE:
        break;
    default:
        ret = -EINVAL;
        goto done;
    }
    if (flags & _DRM_VBLANK_EVENT) {
        /* must hold on to the vblank ref until the event fires
         * drm_vblank_put will be called asynchronously */
        return drm_queue_vblank_event(dev, crtc, vblwait, file_priv);
    }
    if ((flags & _DRM_VBLANK_NEXTONMISS) && (seq - vblwait->request.sequence) <= (1 << 23))
        vblwait->request.sequence = seq + 1;
    dev->last_vblank_wait[crtc] = vblwait->request.sequence;
    VBLANK_WAIT_ON(ret, 3 * DRM_HZ, (((drm_vblank_count(dev, crtc) - vblwait->request.sequence) <= (1 << 23)) ||
                                     !dev->irq_enabled));
    if (ret != -EINTR && ret != -EAGAIN) {
        struct timeval now;
        vblwait->reply.sequence = drm_vblank_count_and_time(dev, crtc, &now);
        vblwait->reply.tval_sec = now.tv_sec;
        vblwait->reply.tval_usec = now.tv_usec;
    }
done:
    drm_vblank_put(dev, crtc);
    return ret;
}
void drm_calc_timestamping_constants(struct drm_crtc *crtc)
{
    u64 clock = (u64)crtc->hwmode.clock * 1000;
    if (crtc->hwmode.flags & DRM_MODE_FLAG_INTERLACE) clock *= 2;
    crtc->pixeldur_ns = clock ? div64_u64(1000000000ULL, clock) : 0;
    crtc->linedur_ns = clock ? div64_u64((u64)crtc->hwmode.crtc_htotal * 1000000000ULL, clock) : 0;
    crtc->framedur_ns = crtc->hwmode.crtc_vtotal * crtc->linedur_ns;
}

/* Device publication is private to this personality, with the same owned
 * connector lifetime as drm_sysfs.c. The display bridge consumes copies
 * of records, never kdev pointers. Hotplug generations invalidate snapshots. */
int drm_sysfs_connector_add(struct drm_connector *c)
{
    struct drm_device *dev = c->dev;
    for (unsigned i = 0; i < ARRAY_SIZE(dev->published_connectors); i++) {
        if (dev->published_connectors[i] == c) return -EBUSY;
    }
    for (unsigned i = 0; i < ARRAY_SIZE(dev->published_connectors); i++) {
        if (!dev->published_connectors[i]) {
            dev->published_connectors[i] = c;
            dev->hotplug_generation++;
            return 0;
        }
    }
    return -ENOSPC;
}
void drm_sysfs_connector_remove(struct drm_connector *c)
{
    for (unsigned i = 0; i < ARRAY_SIZE(c->dev->published_connectors); i++)
        if (c->dev->published_connectors[i] == c) {
            c->dev->published_connectors[i] = NULL;
            c->dev->hotplug_generation++;
        }
}
void drm_sysfs_hotplug_event(struct drm_device *dev) { dev->hotplug_generation++; }
void nouveau_fbcon_output_poll_changed(struct drm_device *dev)
{ drm_sysfs_hotplug_event(dev); }
/* CiukiOS has no Linux fbcon accelerated operations to disable. Keep the
 * nesting state so console ownership can enforce this exclusion. */
void nouveau_fbcon_save_disable_accel(struct drm_device *dev) { dev->console_accel_blocked++; }
void nouveau_fbcon_restore_accel(struct drm_device *dev)
{ if (dev->console_accel_blocked) dev->console_accel_blocked--; }

/* nv50_crtc.c's version-independent connector lookup, needed by nv04_dfp. */
struct nouveau_connector *nouveau_crtc_connector_get(struct nouveau_crtc *nv_crtc)
{
    struct drm_connector *connector;
    list_for_each_entry(connector, &nv_crtc->base.dev->mode_config.connector_list, head)
        if (connector->encoder && connector->encoder->crtc == &nv_crtc->base)
            return nouveau_connector(connector);
    return NULL;
}

void ciuki_nv_events_release(struct drm_file *file)
{
    struct drm_device *dev = file->minor->dev;
    struct drm_nouveau_private *priv = dev->dev_private;
    /* fx-gpunv A9: Linux v3.3 drm_fops.c 441-447 (drm_events_release,
     * sha256 aa14c366...af79d): a queued vblank event of this file is
     * removed with the vblank reference it held. */
    if (dev->vblank_event_list.next) {
        struct drm_pending_vblank_event *v, *vt;
        list_for_each_entry_safe(v, vt, &dev->vblank_event_list, base.link)
            if (v->base.file_priv == file) {
                list_del(&v->base.link);
                drm_vblank_put(dev, v->pipe);
                ciuki_nv_event_destroy(&v->base);
            }
    }
    /* A kernel-channel flip can outlive the client's file. Cancel just its
     * notification while leaving the flip state available to the original
     * hardware method, which must still update the scanout registers. */
    for (int i = 0; priv && i < priv->engine.fifo.channels; i++) {
        struct nouveau_channel *chan = priv->channels.ptr[i];
        struct nouveau_page_flip_state *flip;
        if (!chan) continue;
        list_for_each_entry(flip, &chan->nvsw.flip, head) {
            if (flip->event && flip->event->base.file_priv == file) {
                ciuki_nv_event_destroy(&flip->event->base);
                flip->event = NULL;
            }
        }
    }
    struct drm_pending_event *event, *next;
    list_for_each_entry_safe(event, next, &file->event_list, link) {
        list_del(&event->link);
        ciuki_nv_event_destroy(event);
    }
}

void ciuki_nv_event_destroy(struct drm_pending_event *event)
{
    /* v3.3 drm_crtc.c casts kfree(const void *) into the event callback
     * type. Call the allocator with its actual type in the adapter; other
     * destructors retain the declared event callback type (UBSan). */
    if (event->destroy == (void (*)(struct drm_pending_event *))ciuki_nv_kfree)
        ciuki_nv_kfree(event);
    else
        event->destroy(event);
}
