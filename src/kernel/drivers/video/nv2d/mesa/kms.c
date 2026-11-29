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

int drm_vblank_init(struct drm_device *dev, int count)
{
    if (count < 0 || count > 2 || dev->num_crtcs) return -EINVAL;
    memset(dev->vblank_sequence, 0, sizeof(dev->vblank_sequence));
    dev->num_crtcs = count;
    return 0;
}
void drm_vblank_cleanup(struct drm_device *dev)
{
    for (int i = 0; i < dev->num_crtcs; i++) {
        if (dev->vblank_enabled[i]) dev->driver->disable_vblank(dev, i);
        dev->vblank_enabled[i] = 0;
        dev->vblank_refs[i] = dev->vblank_inmodeset[i] = 0;
    }
    dev->num_crtcs = 0;
}
u32 drm_vblank_count(struct drm_device *dev, int crtc)
{ return crtc >= 0 && crtc < dev->num_crtcs ? dev->vblank_sequence[crtc] : 0; }
/* nouveau uses a software counter: each actual acknowledged CRTC IRQ is
 * counted once. No timer, poll or page-flip submission synthesizes vblank. */
bool drm_handle_vblank(struct drm_device *dev, int crtc)
{
    if (crtc < 0 || crtc >= dev->num_crtcs || !dev->vblank_enabled[crtc]) return false;
    dev->vblank_sequence[crtc]++;
    return true;
}
int drm_vblank_get(struct drm_device *dev, int crtc)
{
    if (crtc < 0 || crtc >= dev->num_crtcs) return -EINVAL;
    if (!dev->vblank_enabled[crtc]) {
        int ret = dev->driver->enable_vblank(dev, crtc);
        if (ret) return ret;
        dev->vblank_enabled[crtc] = 1;
    }
    dev->vblank_refs[crtc]++;
    return 0;
}
void drm_vblank_put(struct drm_device *dev, int crtc)
{
    if (crtc < 0 || crtc >= dev->num_crtcs || !dev->vblank_refs[crtc]) return;
    dev->vblank_refs[crtc]--;
    /* Linux drm.vblankoffdelay=0 semantics: keep the IRQ enabled until
     * cleanup, retaining a continuous software counter on these chips. */
}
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
