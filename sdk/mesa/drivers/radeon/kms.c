/* SPDX-License-Identifier: MIT
 * Native DRI2 loader for the complete Mesa 7.11.2 R100/R200 drivers.
 * All BO/CS, rasterization, texture and blit code remains upstream.
 * The native server supplies its retained BackLeft name through OPEN;
 * private colour/depth attachments keep GL state across invalidation.
 */
#include <unistd.h>
#include "driver.h"
#include "dri_platform.h"
#include "dri_util.h"
#include "radeon_common_context.h"
#include "radeon_screen.h"
#include "radeon_context.h"
#include "radeon_bo_gem.h"
#include "main/context.h"
#include "main/hash.h"
#include "main/renderbuffer.h"
#include "math/m_matrix.h"
#include "../../../gallium/cg_drm.h"
#include "kms.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>

extern const struct __DriverAPIRec cm_radeon_driDriverAPI, cm_r200_driDriverAPI;
void cm_r200_release_context(void *);

struct kms_screen {
    struct kms_screen *next;
    unsigned refs;
    struct cm_display display;
    struct cm_dri_device platform;
    __DRIscreen screen;
    const struct __DriverAPIRec *api;
    const __DRIconfig **configs;
    volatile unsigned lock;
    struct cm_cost cost;
};
struct kms_attachment { struct radeon_bo *bo; unsigned name, pitch, cpp; };
struct kms_context {
    struct kms_screen *screen;
    struct cm_display display; /* Drawable dimensions/attachments are not screen state. */
    __DRIcontext context;
    __DRIdrawable drawable;
    drm_clip_rect_t clip;
    struct kms_attachment front, back, depth;
    struct radeon_bo *target;
    unsigned target_name, target_pitch;
    __DRIbuffer buffers[5];
    int context_live, drawable_live, presenting, double_buffer, error, resize_incomplete;
};
static struct kms_screen *screens;

static int wait_vblank(void *opaque, struct ciuki_drm_wait_vblank *w)
{
    for (struct kms_screen *s = screens; s; s = s->next) if (s->display.opaque == opaque && !s->display.read_only) {
        drmVBlank v = {0};
        v.request.type = (drmVBlankSeqType)w->type; v.request.sequence = w->sequence;
        int e = s->display.ioctl(opaque, DRM_IOCTL_WAIT_VBLANK, &v, sizeof(v));
        w->type = (uint32_t)v.reply.type; w->sequence = v.reply.sequence;
        w->tval_sec = (uint32_t)v.reply.tval_sec; w->tval_usec = (uint32_t)v.reply.tval_usec;
        return e;
    }
    return -ENODEV;
}

static radeonContextPtr radeon(struct kms_context *c) { return c->context.driverPrivate; }
static int r200_chip(unsigned id)
{
    static const unsigned short ids[] = {
#define CHIPSET(i, n, f) i,
#include "pci_ids/r200_pci_ids.h"
#undef CHIPSET
    };
    for (unsigned i = 0; i < sizeof(ids) / sizeof(ids[0]); i++) if (ids[i] == id) return 1;
    return 0;
}
static int supported_chip(unsigned id)
{
    static const unsigned short ids[] = {
#define CHIPSET(i, n, f) i,
#include "pci_ids/radeon_pci_ids.h"
#include "pci_ids/r200_pci_ids.h"
#undef CHIPSET
    };
    for (unsigned i = 0; i < sizeof(ids) / sizeof(ids[0]); i++) if (ids[i] == id) return 1;
    return 0;
}
static int command(void *opaque, unsigned command, void *data, size_t bytes)
{
    struct kms_screen *s = opaque;
    if (s->display.read_only) {
        /* QUERY supplied this identity without opening an authenticated
         * client. No BO, CS, mapping or hardware query may escape here. */
        if (command == DRM_RADEON_INFO && bytes == sizeof(struct drm_radeon_info) && data) {
            struct drm_radeon_info *q = data;
            if (q->request == RADEON_INFO_DEVICE_ID && q->value) {
                *(uint32_t *)(uintptr_t)q->value = s->display.chipset;
                return 0;
            }
        }
        return -EACCES;
    }
    if (command >= 0x60 || bytes > CIUKI_DRM_IOCTL_ARGUMENT_MAX) return -EINVAL;
    unsigned request = (3u << 30) | ((unsigned)bytes << 16) | ((unsigned)'d' << 8) | (0x40u + command);
    int e = s->display.ioctl(s->display.opaque, request, data, bytes);
    if (!e && command == DRM_RADEON_CS) s->cost.submissions++;
    return e;
}
static int attachment(struct kms_context *c, struct kms_attachment *a, unsigned cpp, int depth)
{
    const struct cm_display *d = &c->display;
    /* ATI 6.14.6 radeon_dri2.c / drmmode_get_*_align: pre-R600 tiled
     * attachments use a 256-byte pitch, 16-row height and 4 KiB base.
     * In particular R100/R200 depth addressing requires both tile bits. */
    unsigned pixels = 256u / cpp;
    unsigned tiling = RADEON_TILING_MACRO | (depth ? RADEON_TILING_MICRO : 0u);
    a->pitch = ((d->width + pixels - 1u) & ~(pixels - 1u)) * cpp;
    a->cpp = cpp;
    unsigned bytes = (a->pitch * ((d->height + 15u) & ~15u) + 4095u) & ~4095u;
    radeonScreenPtr rs = c->screen->screen.private;
    a->bo = radeon_bo_open(rs->bom, 0, bytes, 4096, RADEON_GEM_DOMAIN_VRAM, 0);
    if (!a->bo) return -ENOMEM;
    if (radeon_bo_set_tiling(a->bo, tiling, a->pitch)) return -EIO;
    return radeon_gem_get_kernel_name(a->bo, &a->name) ? -EIO : 0;
}
static __DRIbuffer *get_buffers_common(__DRIdrawable *draw, int *w, int *h, unsigned *attachments,
                                      int count, int *out, void *opaque, unsigned stride)
{
    struct kms_context *c = opaque;
    if (!c || draw != &c->drawable || !w || !h || !out || !attachments || count < 0 || count > 5)
        return NULL;
    int front = 0;
    for (int i = 0; i < count; i++) {
        unsigned kind = attachments[i * stride];
        struct kms_attachment *a;
        switch (kind) {
        case __DRI_BUFFER_FRONT_LEFT: case __DRI_BUFFER_FAKE_FRONT_LEFT: a = &c->front; front = 1; break;
        case __DRI_BUFFER_BACK_LEFT: a = &c->back; break;
        case __DRI_BUFFER_DEPTH: case __DRI_BUFFER_STENCIL: case __DRI_BUFFER_DEPTH_STENCIL: a = &c->depth; break;
        default: return NULL;
        }
        if (!a->bo || !a->name || (stride == 2 && attachments[i * stride + 1] != a->cpp * 8u)) return NULL;
        c->buffers[i] = (__DRIbuffer){.attachment = kind, .name = a->name, .pitch = a->pitch, .cpp = a->cpp};
    }
    /* A copy swap also updates GL_FRONT when the application currently
     * draws/reads only GL_BACK. Supply that persistent front along with
     * the requested attachments, as DRI2 loaders may supply extra buffers. */
    if (!front) {
        if (count == 5) return NULL;
        c->buffers[count++] = (__DRIbuffer){.attachment = __DRI_BUFFER_FRONT_LEFT, .name = c->front.name,
                                          .pitch = c->front.pitch, .cpp = c->front.cpp};
    }
    *w = (int)c->display.width; *h = (int)c->display.height; *out = count;
    return c->buffers;
}
static __DRIbuffer *get_buffers(__DRIdrawable *d, int *w, int *h, unsigned *a, int n, int *out, void *p)
{ return get_buffers_common(d, w, h, a, n, out, p, 1); }
static __DRIbuffer *get_buffers_format(__DRIdrawable *d, int *w, int *h, unsigned *a, int n, int *out, void *p)
{ return get_buffers_common(d, w, h, a, n, out, p, 2); }
static int present(struct kms_context *, int);
static void flush_front(__DRIdrawable *draw, void *opaque)
{
    struct kms_context *c = opaque;
    if (c && draw == &c->drawable && !c->presenting) {
        int e = present(c, 0);
        if (e) c->error = e;
    }
}
static const __DRIdri2LoaderExtension loader = {
    .base = {__DRI_DRI2_LOADER, 3}, .getBuffers = get_buffers,
    .flushFrontBuffer = flush_front, .getBuffersWithFormat = get_buffers_format
};
static void release_screen(struct kms_screen *s)
{
    if (!s || --s->refs) return;
    if (s->screen.private) s->api->DestroyScreen(&s->screen);
    if (s->configs) {
        for (unsigned i = 0; s->configs[i]; i++) free((void *)s->configs[i]);
        free(s->configs);
    }
    cm_dri_close(s->screen.fd);
    for (struct kms_screen **p = &screens; *p; p = &(*p)->next)
        if (*p == s) { *p = s->next; break; }
    free(s);
}
static struct kms_screen *acquire_screen(const struct cm_display *d)
{
    for (struct kms_screen *s = screens; s; s = s->next) if (s->display.opaque == d->opaque &&
                                                          s->display.read_only == d->read_only) {
        if (s->display.chipset != d->chipset ||
            s->display.color_bits != d->color_bits || s->display.depth_bits != d->depth_bits) return NULL;
        s->refs++; return s;
    }
    struct kms_screen *s = calloc(1, sizeof(*s));
    if (!s) return NULL;
    s->refs = 1; s->display = *d; s->screen.fd = -1; s->next = screens; screens = s;
    s->display.wait_vblank = wait_vblank;
    s->api = r200_chip(d->chipset) ? &cm_r200_driDriverAPI : &cm_radeon_driDriverAPI;
    s->platform = (struct cm_dri_device){.display = &s->display, .private = s, .command = command,
        .lock = &s->lock, .major = 2, .minor = 50};
    s->screen.fd = cm_dri_open(&s->platform);
    s->screen.DriverAPI = *s->api;
    s->screen.drm_version = (__DRIversion){2, 50, 0};
    s->screen.dri2.enabled = 1; s->screen.dri2.loader = (__DRIdri2LoaderExtension *)&loader;
    if (s->screen.fd < 0 || !(s->configs = s->api->InitScreen2(&s->screen))) { release_screen(s); return NULL; }
    return s;
}
static int make_current(void *opaque)
{
    struct kms_context *c = opaque;
    if (!c) return _mesa_make_current(NULL, NULL, NULL);
    if (c->resize_incomplete) return 0;
    if (_mesa_get_current_context() == radeon(c)->glCtx) return 1;
    if (c->screen->display.read_only) {
        /* Original renderbuffer objects, with no BO or allocated storage.
         * The ATI MakeCurrent path would acquire DRI2 attachments. */
        struct radeon_framebuffer *fb = c->drawable.driverPrivate;
        return _mesa_make_current(radeon(c)->glCtx, &fb->base, &fb->base);
    }
    c->context.driDrawablePriv = c->context.driReadablePriv = &c->drawable;
    return c->screen->api->MakeCurrent(&c->context, &c->drawable, &c->drawable);
}
static void destroy(void *opaque)
{
    struct kms_context *c = opaque;
    if (!c) return;
    if (c->context_live) {
        if (_mesa_get_current_context() == radeon(c)->glCtx) _mesa_make_current(NULL, NULL, NULL);
        _mesa_reference_renderbuffer(&radeon(c)->state.color.rb, NULL);
        _mesa_reference_renderbuffer(&radeon(c)->state.depth.rb, NULL);
        /* The existing classic adapter records these upstream omissions. */
        if (c->screen->api == &cm_r200_driDriverAPI) cm_r200_release_context(c->context.driverPrivate);
        else {
            r100ContextPtr r = c->context.driverPrivate;
            for (unsigned i = 0; i < RADEON_MAX_TEXTURE_UNITS; i++) {
                _math_matrix_dtr(&r->TexGenMatrix[i]); _math_matrix_dtr(&r->tmpmat[i]);
            }
        }
        c->screen->api->DestroyContext(&c->context);
    }
    if (c->drawable_live) c->screen->api->DestroyBuffer(&c->drawable);
    if (c->target) radeon_bo_unref(c->target);
    if (c->front.bo) radeon_bo_unref(c->front.bo);
    if (c->back.bo) radeon_bo_unref(c->back.bo);
    if (c->depth.bo) radeon_bo_unref(c->depth.bo);
    release_screen(c->screen); free(c);
}
static void *create(const struct cm_display *d, void *sharing)
{
    struct kms_context *share = sharing;
    if (!d || !d->ioctl || !supported_chip(d->chipset) || (!d->read_only && !d->back) ||
        !d->width || !d->height || d->width > 2048 || d->height > 2048 ||
        (d->color_bits != 16 && d->color_bits != 32) ||
        (d->depth_bits && d->depth_bits != 16 && d->depth_bits != 24) ||
        (d->alpha_bits && (d->alpha_bits != 8 || d->color_bits != 32)) ||
        (d->stencil_bits && (d->stencil_bits != 8 || d->depth_bits != 24))) return NULL;
    struct kms_context *c = calloc(1, sizeof(*c));
    if (!c) return NULL;
    c->display = *d;
    c->display.wait_vblank = wait_vblank;
    c->double_buffer = !!d->double_buffer;
    c->screen = acquire_screen(d);
    if (!c->screen) { free(c); return NULL; }
    if (share && share->screen != c->screen) goto fail;
    struct gl_config visual = {.rgbMode = GL_TRUE, .doubleBufferMode = !!d->double_buffer,
        .redBits = d->color_bits == 16 ? 5 : 8, .greenBits = d->color_bits == 16 ? 6 : 8,
        .blueBits = d->color_bits == 16 ? 5 : 8, .alphaBits = (GLint)d->alpha_bits, .rgbBits = (GLint)d->color_bits,
        .depthBits = (GLint)d->depth_bits, .stencilBits = (GLint)d->stencil_bits, .haveDepthBuffer = !!d->depth_bits,
        .haveStencilBuffer = !!d->stencil_bits};
    c->context.driScreenPriv = &c->screen->screen;
    if (!c->screen->api->CreateContext(API_OPENGL, &visual, &c->context,
                                      share ? share->context.driverPrivate : NULL)) goto fail;
    c->context_live = 1;
    if (!d->read_only && (attachment(c, &c->front, d->color_bits / 8, 0) ||
        (d->double_buffer && attachment(c, &c->back, d->color_bits / 8, 0)) ||
        (d->depth_bits && attachment(c, &c->depth, d->depth_bits == 16 ? 2 : 4, 1)))) goto fail;
    c->clip = (drm_clip_rect_t){0, 0, (unsigned short)d->width, (unsigned short)d->height};
    c->drawable = (__DRIdrawable){.driScreenPriv = &c->screen->screen, .driContextPriv = &c->context,
        .loaderPrivate = c, .w = (int)d->width, .h = (int)d->height, .numClipRects = 1, .pClipRects = &c->clip,
        .numBackClipRects = 1, .pBackClipRects = &c->clip, .swap_interval = 0, .dri2 = {.stamp = 1}};
    if (!c->screen->api->CreateBuffer(&c->screen->screen, &c->drawable, &visual, GL_FALSE)) goto fail;
    c->drawable_live = 1;
    if (!make_current(c)) goto fail;
    if (!d->read_only) _mesa_check_init_viewport(radeon(c)->glCtx, d->width, d->height);
    return c;
fail:
    destroy(c); return NULL;
}
static int present(struct kms_context *c, int back)
{
    if (c->screen->display.read_only) return -EACCES;
    if (c->presenting) return 0;
    struct kms_screen *s = c->screen;
    struct cm_display *d = &c->display;
    struct radeon_framebuffer *fb = c->drawable.driverPrivate;
    struct radeon_renderbuffer *rb = fb->color_rb[back ? 1 : 0];
    if (!rb || !rb->bo) return -EINVAL;
    c->presenting = 1;
    int e = 0;
    /* Copy-swap semantics: GL_FRONT must contain the swapped image too.
     * The server's back is a presentation target, not this GL drawable's
     * persistent front attachment. Use the original driver's blitter. */
    if (back) {
        struct radeon_renderbuffer *front = fb->color_rb[0];
        unsigned cpp = d->color_bits / 8;
        if (!front || !front->bo ||
            !radeon(c)->vtbl.blit(radeon(c)->glCtx, rb->bo, 0, rb->base.Format, rb->pitch / cpp,
                                 d->width, d->height, 0, 0, front->bo, 0, front->base.Format,
                                 front->pitch / cpp, d->width, d->height, 0, 0, d->width, d->height, 0)) {
            c->presenting = 0; return -EIO;
        }
        rb = front;
    }
    for (unsigned attempt = 0; attempt < 2; attempt++) {
        unsigned cpp = d->color_bits / 8;
        if (!d->back || d->color_pitch < d->width * cpp || d->color_pitch % cpp) { e = -EINVAL; break; }
        if (!c->target || c->target_name != d->back || c->target_pitch != d->color_pitch) {
            if (c->target) c->target = radeon_bo_unref(c->target);
            c->target = radeon_bo_open(((radeonScreenPtr)s->screen.private)->bom, d->back, 0, 0,
                                      RADEON_GEM_DOMAIN_VRAM, 0);
            c->target_name = d->back; c->target_pitch = d->color_pitch;
        }
        if (!c->target) { e = -EIO; break; }
        if (!radeon(c)->vtbl.blit(radeon(c)->glCtx, rb->bo, 0, rb->base.Format, rb->pitch / cpp,
                                 d->width, d->height, 0, 0, c->target, 0, rb->base.Format,
                                 d->color_pitch / cpp, d->width, d->height, 0, 0, d->width, d->height, 0)) {
            e = -EIO; break;
        }
        radeonFlush(radeon(c)->glCtx);
        struct cg_drm_present p = {.handle = c->target->handle, .pitch = d->color_pitch,
            .width = d->width, .height = d->height, .cpp = cpp};
        e = d->ioctl(d->opaque, CG_DRM_IOCTL_PRESENT, &p, sizeof(p));
        /* Kernel errno, also on the PE CRT which has no ESTALE spelling. */
        if (e != -116 || attempt || !d->buffers) break;
        e = d->buffers(d->opaque, d->width, d->height, &d->front, &d->back, &d->color_pitch);
        if (e) break;
    }
    c->presenting = 0;
    return e;
}
static int swap(void *opaque)
{
    struct kms_context *c = opaque;
    if (!c || !make_current(c)) return -EINVAL;
    c->error = 0;
    _mesa_Flush();
    int e = present(c, c->double_buffer);
    if (e) c->error = e;
    return c->error;
}
static void release_attachments(struct kms_context *c)
{
    if (c->front.bo) radeon_bo_unref(c->front.bo);
    if (c->back.bo) radeon_bo_unref(c->back.bo);
    if (c->depth.bo) radeon_bo_unref(c->depth.bo);
}
static int resized_buffers_ready(struct kms_context *c)
{
    struct radeon_framebuffer *fb = c->drawable.driverPrivate;
    const struct kms_attachment *a[] = {&c->front, &c->back, &c->depth};
    struct radeon_renderbuffer *rb[] = {fb->color_rb[0], fb->color_rb[1],
        radeon_get_renderbuffer(&fb->base, BUFFER_DEPTH)};
    for (unsigned i = 0; i < 3; i++) if (a[i]->bo && (!rb[i] || !rb[i]->bo ||
        radeon_gem_name_bo(rb[i]->bo) != a[i]->name || rb[i]->pitch != a[i]->pitch ||
        rb[i]->base.Width != c->display.width || rb[i]->base.Height != c->display.height)) return 0;
    return 1;
}
static int resize(void *opaque, unsigned width, unsigned height)
{
    struct kms_context *c = opaque;
    if (!c || !width || !height || width > 2048 || height > 2048) return -EINVAL;
    if (c->resize_incomplete) {
        struct radeon_framebuffer *fb = c->drawable.driverPrivate;
        if (!_mesa_make_current(radeon(c)->glCtx, &fb->base, &fb->base)) return -EIO;
        c->drawable.dri2.stamp++;
        radeon_prepare_render(radeon(c));
        c->resize_incomplete = !resized_buffers_ready(c);
        if (c->resize_incomplete) {
            _mesa_make_current(NULL, NULL, NULL);
            return -EIO;
        }
    }
    if (width == c->display.width && height == c->display.height) return 0;
    if (c->display.read_only || !c->display.buffers || c->presenting) return -EOPNOTSUPP;
    if (!make_current(c)) return -EIO;
    /* Stage all loader-owned storage before asking the server to replace
     * its presentation target. A refused allocation/query keeps the old
     * drawable, stamp and GL state. Pending old draws keep their BO refs. */
    radeonFlush(radeon(c)->glCtx);
    struct kms_context next = {.screen = c->screen, .display = c->display};
    next.display.width = width; next.display.height = height;
    int e = attachment(&next, &next.front, c->display.color_bits / 8, 0);
    if (!e && c->double_buffer) e = attachment(&next, &next.back, c->display.color_bits / 8, 0);
    if (!e && c->display.depth_bits)
        e = attachment(&next, &next.depth, c->display.depth_bits == 16 ? 2 : 4, 1);
    if (!e) e = c->display.buffers(c->display.opaque, width, height, &next.display.front,
                                 &next.display.back, &next.display.color_pitch);
    if (!e && (!next.display.back || next.display.color_pitch < width * (c->display.color_bits / 8) ||
               next.display.color_pitch % (c->display.color_bits / 8))) e = -EIO;
    if (e) { release_attachments(&next); return e; }
    struct kms_context old = {.front = c->front, .back = c->back, .depth = c->depth};
    c->front = next.front; c->back = next.back; c->depth = next.depth; c->display = next.display;
    if (c->target) c->target = radeon_bo_unref(c->target);
    c->target_name = c->target_pitch = 0;
    c->drawable.w = (int)width; c->drawable.h = (int)height;
    c->clip = (drm_clip_rect_t){0, 0, (unsigned short)width, (unsigned short)height};
    c->drawable.dri2.stamp++;
    /* Original Mesa consumes the invalidation, imports attachments, updates
     * framebuffer size and dirties render state. Never recreate the context,
     * overwrite its viewport or discard shared textures/display lists. */
    radeon_prepare_render(radeon(c));
    release_attachments(&old);
    /* Upstream's void updater can leave an attachment unchanged after a
     * refused GEM import. Keep the replacement BOs and block rendering
     * until a later resize retries that exact invalidation successfully. */
    c->resize_incomplete = !resized_buffers_ready(c);
    if (c->resize_incomplete) _mesa_make_current(NULL, NULL, NULL);
    return c->resize_incomplete ? -EIO : 0;
}
static int finish(void *opaque)
{
    struct kms_context *c = opaque;
    if (!c || !make_current(c)) return -EINVAL;
    c->error = 0;
    _mesa_Finish();
    if (!c->double_buffer && !c->screen->display.read_only) {
        int e = present(c, 0);
        if (e) c->error = e;
    }
    return c->error;
}
static int flipped(void *opaque) { return opaque != NULL; }
static int swap_interval(void *opaque, int interval)
{
    struct kms_context *c = opaque;
    if (!c || !c->double_buffer) return -ENOTSUP;
    /* A screen is shared by single- and double-buffer contexts. The
     * first context's visual does not constrain a later drawable. */
    struct cm_display display = c->display;
    struct cm_dri_device device = c->screen->platform;
    display.double_buffer = c->double_buffer; device.display = &display;
    return cm_dri_swap_interval(&device, &c->drawable,
                               ((radeonScreenPtr)c->screen->screen.private)->irq, interval);
}
static int wait_swap(void *opaque)
{
    struct kms_context *c = opaque;
    return c ? cm_dri_wait_swap(&c->screen->platform, &c->drawable) : -EINVAL;
}
static void cost(void *opaque, struct cm_cost *out)
{
    struct kms_context *c = opaque;
    *out = c->screen->cost; out->error = c->error; out->fallback_mask = radeon(c)->Fallback;
}
static int share(void *dst, void *src)
{
    struct kms_context *d = dst, *s = src;
    if (d->screen != s->screen) return 0;
    struct gl_context *dg = radeon(d)->glCtx, *sg = radeon(s)->glCtx;
    if (dg->Shared == sg->Shared) return 1;
    if (dg->Shared->RefCount != 1 || _mesa_HashFirstEntry(dg->Shared->TexObjects) ||
        _mesa_HashFirstEntry(dg->Shared->DisplayList)) return 0;
    return _mesa_share_state(dg, sg);
}
int cm_radeon_kms_wire_control(void *, cm_exchange, unsigned, void *, size_t);
static int retire(void *opaque)
{
    for (struct kms_screen *s = screens; s; s = s->next) if (s->display.opaque == opaque) return -EBUSY;
    return cm_radeon_gem_retire(opaque);
}
const struct cm_driver cm_radeon_kms_driver = {
    .id = CM_RADEON_KMS_DRIVER_ID, .create = create, .destroy = destroy, .make_current = make_current,
    .swap = swap, .finish = finish, .cost = cost, .share = share, .wire_control = cm_radeon_kms_wire_control,
    .buffer_objects = 1, .window_present = 1, .flipped = flipped, .retire = retire,
    .swap_interval = swap_interval, .wait_swap = wait_swap, .resize = resize
};
