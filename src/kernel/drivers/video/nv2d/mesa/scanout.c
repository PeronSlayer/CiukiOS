/* SPDX-License-Identifier: GPL-2.0-only
 * Native display transaction for the private Linux v3.3 personality.
 * Original nouveau owns programming, timing validation, routing and flips.
 * This adapter owns two framebuffer/BOs and the saved-display lifetime.
 * Serialized by the display owner, as all other v3.3 entries are.
 */
#include "port.h"
#include "nouveau_drv.h"
#include "nouveau_fb.h"
#include "nouveau_crtc.h"
#include "nouveau_hw.h"
#include "drm_crtc_helper.h"
#include "drm_fourcc.h"

struct ciuki_nv_scanout {
    struct drm_crtc *crtc;
    struct drm_connector *connector;
    struct drm_display_mode mode;
    struct nouveau_framebuffer *fb[2];
    unsigned front;
    bool external; /* fbdev owns the published front's CPU mapping */
    struct ciuki_nv_scanout *retained; /* candidates possibly touched on a failed commit */
};

/* No scanout, BO mapping or pin may leave while a submitted flip still
 * refers to it. Linux's channel idle uses the original bounded fence wait;
 * the wrapper marks timeouts lost and disables bus mastering. */
int ciuki_nv_scanout_drain(struct ciuki_nv_port *p)
{
    struct drm_nouveau_private *priv = p->dev->dev_private;
    for (int i = 0; i < priv->engine.fifo.channels && !p->lost; i++) {
        struct nouveau_channel *chan = priv->channels.ptr[i];
        if (!chan) continue;
        /* channel_idle is void and logs an allocation refusal without
         * proving completion. Use its original fence operations directly,
         * keeping the error; even a flip whose fence allocation failed may
         * already have submitted its software method before returning. */
        struct nouveau_fence *fence = NULL;
        int ret = nouveau_fence_new(chan, &fence, true);
        if (!ret) ret = nouveau_fence_wait(fence, false, false);
        nouveau_fence_unref(&fence);
        if (ret) return p->lost ? -EIO : ret;
        if (!p->lost && !list_empty(&chan->nvsw.flip)) ciuki_nv_fail(p, "scanout_flip_incomplete");
    }
    return p->lost ? -EIO : 0;
}

static int drop(struct ciuki_nv_port *p, struct ciuki_nv_scanout *s)
{
    for (unsigned i = 0; i < 2; i++) {
        struct nouveau_framebuffer *fb = s->fb[i];
        if (!fb) continue;
        struct nouveau_bo *bo = fb->nvbo;
        nouveau_bo_unmap(bo);
        /* v3.3 disable clears crtc->fb but does not unpin, and a full
         * modeset adds a pin in commit. All these pins belong to this
         * transaction; no other owner can name these private BOs. */
        while (bo->pin_refcnt > 0) {
            if (nouveau_bo_unpin(bo)) {
                ciuki_nv_fail(p, "scanout_unpin");
                return -EIO;
            }
        }
        fb->base.funcs->destroy(&fb->base);
        s->fb[i] = NULL;
    }
    kfree(s);
    return 0;
}

static int make_fb(struct ciuki_nv_port *p, struct ciuki_nv_scanout *s,
                   unsigned i, u32 width, u32 height, u32 cpp)
{
    u32 pitch = ALIGN(width * cpp, 64u);
    u32 bytes = PAGE_ALIGN(pitch * height);
    struct nouveau_bo *bo = NULL;
    struct nouveau_framebuffer *fb = kzalloc(sizeof(*fb), GFP_KERNEL);
    if (!fb) return -ENOMEM;
    int ret = nouveau_gem_new(p->dev, (int)bytes, 0, NOUVEAU_GEM_DOMAIN_VRAM, 0, 0, &bo);
    if (ret) { kfree(fb); return ret; }
    struct drm_mode_fb_cmd2 cmd = {.width = width, .height = height,
        .pitches = {pitch}, .pixel_format = cpp == 4 ? DRM_FORMAT_XRGB8888 : DRM_FORMAT_RGB565};
    ret = nouveau_framebuffer_init(p->dev, fb, &cmd, bo);
    if (ret) { drm_gem_object_unreference_unlocked(bo->gem); kfree(fb); return ret; }
    s->fb[i] = fb; /* framebuffer destructor now owns the GEM reference */
    ret = nouveau_bo_pin(bo, TTM_PL_FLAG_VRAM);
    if (!ret) ret = nouveau_bo_map(bo);
    if (!ret) {
        u64 first = bo->bo.offset, end = first + bytes;
        if (first < p->cfg.heap_first || end > (u64)p->cfg.heap_first + p->cfg.heap_bytes || !bo->kmap.virtual)
            ret = -ENOSPC;
        else memset_io(bo->kmap.virtual, 0, bytes);
    }
    return ret;
}

static void describe(struct ciuki_nv_port *p, struct ciuki_nv_scanout *s, struct nv_mesa_scanout *out)
{
    struct drm_framebuffer *fb = &s->fb[0]->base;
    memset(out, 0, sizeof(*out));
    for (unsigned i = 0; i < 2; i++) {
        out->pixels[i] = s->fb[i]->nvbo->kmap.virtual;
        out->offset[i] = (u32)s->fb[i]->nvbo->bo.offset;
    }
    out->width = fb->width; out->height = fb->height;
    out->cpp = fb->bits_per_pixel / 8; out->pitch = fb->pitches[0];
    out->bytes = fb->pitches[0] * fb->height;
    out->front = s->front;
    out->crtc_id = s->crtc->base.id;
    out->connector_id = s->connector->base.id;
    out->hotplug_generation = p->dev->hotplug_generation;
}

/* A server handle retains the exact pinned front, independently of fbdev's
 * CPU mapping. It is never exposed as a client flink name. The caller must
 * drain and delete this handle before any modeset/flip/restore. */
int ciuki_nv_scanout_target(struct ciuki_nv_port *p, struct drm_file *file,
                            uint32_t *handle, struct nv_mesa_scanout *out)
{
    struct ciuki_nv_scanout *s = p->scanout;
    if (!s || !s->external || s->retained || p->lost) return -EBUSY;
    int ret = drm_gem_handle_create(file, s->fb[s->front]->nvbo->gem, handle);
    if (!ret) describe(p, s, out);
    return ret;
}

int ciuki_nv_scanout_check(struct ciuki_nv_port *p, struct drm_crtc *crtc, u32 offset)
{
    unsigned head = nouveau_crtc(crtc)->index;
    struct drm_nouveau_private *priv = p->dev->dev_private;
    u32 actual = nv_rd32(p->dev, NV_PCRTC_START + head * 0x2000u);
    bool bus_fault = actual == UINT32_MAX;
    /* nv_set_crtc_base: NV04's 24th address bit lives in CRE_HEB[6]. */
    if (!bus_fault && priv->card_type == NV_04)
        actual = (actual & ~(1u << 24)) | ((u32)(NVReadVgaCrtc(p->dev, head, NV_CIO_CRE_HEB__INDEX) & 0x40) << 18);
    if (bus_fault || actual != offset) {
        ciuki_nv_fail(p, bus_fault ? "scanout_bus" : "scanout_start");
        return -EIO;
    }
    return 0;
}

static int commit(struct ciuki_nv_port *p, struct ciuki_nv_scanout *s, bool check_start)
{
    struct drm_connector *connectors[] = {s->connector};
    struct drm_mode_set set = {.crtc = s->crtc, .fb = &s->fb[s->front]->base,
        .mode = &s->mode, .connectors = connectors, .num_connectors = 1};
    int ret = s->crtc->funcs->set_config(&set);
    if (p->lost) return -EIO;
    if (!ret && (s->crtc->fb != set.fb || !s->crtc->enabled)) {
        ciuki_nv_fail(p, "scanout_graph");
        return -EIO;
    }
    if (!ret && check_start) ret = ciuki_nv_scanout_check(p, s->crtc, s->fb[s->front]->nvbo->bo.offset);
    return ret;
}

static int restore_managed(struct ciuki_nv_port *p, struct ciuki_nv_scanout *s)
{
    int ret = commit(p, s, false);
    /* set_config can have restored only the software graph after a failed
     * driver mode_set. Its same-mode fast path need not touch hardware;
     * explicitly force the saved timing again and check the bool result. */
    if (!ret && !drm_crtc_helper_set_mode(s->crtc, &s->mode, 0, 0, &s->fb[s->front]->base)) ret = -EIO;
    if (!ret) ret = ciuki_nv_scanout_check(p, s->crtc, s->fb[s->front]->nvbo->bo.offset);
    return p->lost ? -EIO : ret;
}

/* Restore the exact pre-load display through the original NV04 routines.
 * No previous DRM framebuffer is supported by the initial ownership grant:
 * it would belong to another client and needs that client's transaction. */
static int original_display(struct ciuki_nv_port *p, struct drm_crtc *crtc)
{
    struct drm_mode_set off = {.crtc = crtc};
    int ret = crtc->funcs->set_config(&off);
    struct drm_nouveau_private *priv = p->dev->dev_private;
    if (!ret && !p->lost) ret = priv->engine.display.init(p->dev);
    if (!ret && !p->lost) {
        struct drm_crtc *c;
        list_for_each_entry(c, &p->dev->mode_config.crtc_list, head) {
            unsigned head = nouveau_crtc(c)->index;
            struct nv04_crtc_reg *saved = &priv->saved_reg.crtc_reg[head];
            u32 expected = saved->fb_start;
            if (priv->card_type == NV_04)
                expected = (expected & ~(1u << 24)) | ((u32)(saved->CRTC[NV_CIO_CRE_HEB__INDEX] & 0x40) << 18);
            ret = ciuki_nv_scanout_check(p, c, expected);
            if (ret) break;
        }
    }
    return p->lost ? -EIO : ret;
}

static int select_output(struct ciuki_nv_port *p, u32 index, u32 width, u32 height,
                         struct ciuki_nv_scanout *s)
{
    struct drm_device *dev = p->dev;
    struct drm_connector *c;
    list_for_each_entry(c, &dev->mode_config.connector_list, head) {
        if (index--) continue;
        s->connector = c;
        break;
    }
    if (!s->connector) return -ENOENT;
    c = s->connector;
    int ret = c->funcs->fill_modes(c, dev->mode_config.max_width, dev->mode_config.max_height);
    if (ret < 0) return ret;
    if (c->status != connector_status_connected) return -ENODEV;
    struct drm_display_mode *m, *chosen = NULL;
    list_for_each_entry(m, &c->modes, head) {
        if (m->hdisplay != width || m->vdisplay != height || m->status != MODE_OK) continue;
        if (!chosen || (m->type & DRM_MODE_TYPE_PREFERRED)) chosen = m;
        if (m->type & DRM_MODE_TYPE_PREFERRED) break;
    }
    if (!chosen) return -ENOENT;
    s->mode = *chosen; /* probing/hotplug can later replace the mode list */
    struct drm_connector_helper_funcs *helper = c->helper_private;
    struct drm_encoder *encoder = helper && helper->best_encoder ? helper->best_encoder(c) : c->encoder;
    if (!encoder) return -ENODEV;
    unsigned n = 0;
    struct drm_crtc *crtc;
    list_for_each_entry(crtc, &dev->mode_config.crtc_list, head) {
        if ((encoder->possible_crtcs & (1u << n)) &&
            (!p->scanout || p->scanout->crtc == crtc)) {
            s->crtc = crtc;
            return 0;
        }
        n++;
    }
    return -ENOSPC;
}

int ciuki_nv_scanout_set(struct ciuki_nv_port *p, u32 output, u32 width, u32 height, u32 cpp,
                         struct nv_mesa_scanout *out)
{
    if (!out || !width || !height || width > 2048 || height > 2048 || (cpp != 2 && cpp != 4)) return -EINVAL;
    if (p->lost) return -EIO;
    struct ciuki_nv_scanout *old = p->scanout;
    if (old && old->external) return -EBUSY;
    if (!old) {
        struct drm_crtc *c;
        list_for_each_entry(c, &p->dev->mode_config.crtc_list, head)
            if (c->fb || c->enabled) return -EBUSY;
    }
    struct ciuki_nv_scanout *s = kzalloc(sizeof(*s), GFP_KERNEL);
    if (!s) return -ENOMEM;
    int ret = select_output(p, output, width, height, s);
    u32 generation = p->dev->hotplug_generation;
    /* A native lease keeps its original output; routing another connector
     * would require a separate saved graph/ownership transaction. */
    if (!ret && old && old->connector != s->connector) ret = -EBUSY;
    if (!ret) ret = make_fb(p, s, 0, width, height, cpp);
    if (!ret) ret = make_fb(p, s, 1, width, height, cpp);
    if (!ret) ret = ciuki_nv_scanout_drain(p);
    /* A wait may service the original hotplug poll. A changed connector
     * snapshot is a retry/refusal, before hardware mutation, not a GPU
     * fault. The owner can re-probe and select the new monitor's timing. */
    if (!ret && s->connector->status != connector_status_connected) ret = -ENODEV;
    if (!ret && generation != p->dev->hotplug_generation) ret = -EAGAIN;
    if (!ret) {
        mutex_lock(&p->dev->mode_config.mutex);
        ret = commit(p, s, true);
        if (ret && !p->lost) {
            int restore = old ? restore_managed(p, old) : original_display(p, s->crtc);
            if (restore) ciuki_nv_fail(p, "scanout_commit_restore");
        }
        mutex_unlock(&p->dev->mode_config.mutex);
    }
    if (p->lost) {
        s->retained = old;
        p->scanout = s;
        return -EIO;
    }
    if (ret) {
        if (drop(p, s)) { s->retained = old; p->scanout = s; return -EIO; }
        return ret;
    }
    p->scanout = s;
    if (old && drop(p, old)) { s->retained = old; return -EIO; }
    describe(p, s, out);
    return 0;
}

int ciuki_nv_scanout_flip(struct ciuki_nv_port *p, unsigned buffer, struct nv_mesa_scanout *out)
{
    if (!out || buffer >= 2) return -EINVAL;
    if (p->lost) return -EIO;
    struct ciuki_nv_scanout *s = p->scanout;
    if (!s) return -ENODEV;
    if (s->external) return -EBUSY;
    int ret = ciuki_nv_scanout_drain(p);
    if (!ret && s->front != buffer) {
        mutex_lock(&p->dev->mode_config.mutex);
        ret = s->crtc->funcs->page_flip(s->crtc, &s->fb[buffer]->base, NULL);
        mutex_unlock(&p->dev->mode_config.mutex);
        bool submitted = !ret;
        if (!p->lost) {
            int idle = ciuki_nv_scanout_drain(p);
            if (idle) { ciuki_nv_fail(p, "scanout_flip_drain"); return -EIO; }
            int check = ciuki_nv_scanout_check(p, s->crtc, s->fb[submitted ? buffer : s->front]->nvbo->bo.offset);
            if (check) return check;
        }
        if (!ret) s->front = buffer;
    }
    if (!ret) describe(p, s, out);
    return p->lost ? -EIO : ret;
}

int ciuki_nv_scanout_restore(struct ciuki_nv_port *p)
{
    if (p->lost) return -EIO;
    struct ciuki_nv_scanout *s = p->scanout;
    if (!s) {
        if (!p->display_used) return 0;
        if (p->display_files || p->display_maps || p->drawable_borrowed) return -EBUSY;
        int ret = ciuki_nv_scanout_drain(p);
        struct drm_crtc *crtc;
        mutex_lock(&p->dev->mode_config.mutex);
        list_for_each_entry(crtc, &p->dev->mode_config.crtc_list, head) {
            if (!ret) ret = original_display(p, crtc);
            break; /* original display.init restores and verifies every head */
        }
        mutex_unlock(&p->dev->mode_config.mutex);
        if (ret) { ciuki_nv_fail(p, "display_restore"); return -EIO; }
        p->display_used = false;
        return 0;
    }
    if (s->external) return -EBUSY;
    int ret = ciuki_nv_scanout_drain(p);
    mutex_lock(&p->dev->mode_config.mutex);
    if (!ret) ret = original_display(p, s->crtc);
    mutex_unlock(&p->dev->mode_config.mutex);
    if (ret) { ciuki_nv_fail(p, "scanout_restore"); return -EIO; }
    if (drop(p, s)) return -EIO;
    p->scanout = NULL;
    return 0;
}

int ciuki_nv_scanout_cpu(struct ciuki_nv_port *p, bool acquire, struct nv_mesa_scanout *out)
{
    if (p->lost) return -EIO;
    struct ciuki_nv_scanout *s=p->scanout;
    if (!s || !out || s->external==!acquire) return -EINVAL;
    int ret=ciuki_nv_scanout_drain(p);
    if (ret) return ret;
    if (!acquire) {
        describe(p,s,out);
        for (unsigned i=0;i<2;i++) { nouveau_bo_unmap(s->fb[i]->nvbo);out->pixels[i]=NULL; }
        s->external=true;
    } else {
        for (unsigned i=0;i<2 && !ret;i++) ret=nouveau_bo_map(s->fb[i]->nvbo);
        if (ret) { ciuki_nv_fail(p,"scanout_cpu_reclaim");return -EIO; }
        s->external=false;
        describe(p,s,out);
    }
    return 0;
}

int ciuki_nv_scanout_pm_detach(struct ciuki_nv_port *p)
{
    struct ciuki_nv_scanout *s = p->scanout;
    if (!s || s->external || s->retained) return -EBUSY;
    for (unsigned i = 0; i < 2; i++) nouveau_bo_unmap(s->fb[i]->nvbo);
    return 0;
}
int ciuki_nv_scanout_pm_finish(struct ciuki_nv_port *p, struct nv_mesa_scanout *out)
{
    struct ciuki_nv_scanout *s = p->scanout;
    if (!s || s->external || s->retained || !out) return -EBUSY;
    if (s->crtc->fb != &s->fb[s->front]->base || !s->crtc->enabled) return -EIO;
    for (unsigned i = 0; i < 2; i++)
        if (!s->fb[i]->nvbo->kmap.virtual || !s->fb[i]->nvbo->pin_refcnt) return -EIO;
    int ret = ciuki_nv_scanout_check(p, s->crtc, s->fb[s->front]->nvbo->bo.offset);
    if (!ret) describe(p, s, out);
    return ret;
}
