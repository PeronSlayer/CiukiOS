/* SPDX-License-Identifier: MIT
 * Static DRI1 glue of the complete Mesa 7.11.2 tdfx driver. The original
 * driver and the original Glide3x h5 DRI library own all GL state, command
 * FIFO packets and register ordering. Nothing here maps MMIO or device
 * memory: the register map is a RAM model and the command ring is RAM
 * whose written ranges are sent to the kernel verifier (glue.c).
 *
 * Glide keeps one process-wide board (driInfo, _GlideRoot); a DRI1 client
 * likewise had one screen. Every context of a device shares one
 * __DRIscreen and one Glide board, and only one tdfx device may be live in
 * a process (the radeon port's one-screen rule, fx-gap61-gpufam.md). */
#include <errno.h>
#include <signal.h> /* tdfx_context.h includes it; before abi.h's signal codes */
#include <unistd.h>
#include <stdlib.h>
#include <string.h>
#include "driver.h"
#include "dri_platform.h"
#include "dri_util.h"
#include "main/context.h"
#include "main/framebuffer.h"
#include "main/texobj.h"
#include "tdfx_context.h"
#include "tdfx_screen.h"
#include "tdfx_dri.h"
#include "glue.h"
#include "../../../../src/kernel/drivers/video/tdfx/mesa_wire.h"
extern const struct __DriverAPIRec cm_tdfx_driDriverAPI;
struct area { drm_sarea_t common; TDFXSAREAPriv driver; };
struct board {
    struct cm_display display;      /* the device as the first context saw it */
    struct cm_dri_device platform;
    __DRIscreen screen;
    TDFXDRIRec device;
    struct area area;
    const __DRIconfig **configs;
    unsigned char *regs;
    struct cm_tdfx_submit *buffer;
    int screen_live, contexts;
    unsigned lfb_valid, lfb_dirty;   /* LFB planes current / written since the last upload (bit per plane) */
    struct cm_cost cost;
};
struct loader {
    struct board *board;
    struct cm_display display;
    __DRIcontext context;
    __DRIdrawable drawable;
    drm_clip_rect_t clip;
    unsigned stamp;
    int context_live, drawable_live;
};
static struct board *board;
static unsigned contexts_created;

void *cm_tdfx_dlopen(const char *name, int flags)
{
    (void)flags;
    /* tdfxInitGlide asks for libglide3-v3.so (Banshee, Voodoo3) or
     * libglide3-v5.so (Voodoo4/5); the h5 library drives both (README). */
    return name && (!strcmp(name, "libglide3-v3.so") || !strcmp(name, "libglide3-v5.so") ||
                    !strcmp(name, "libglide3.so")) ? (void *)&board : NULL;
}
void *cm_tdfx_dlsym(void *handle, const char *name) { return handle == (void *)&board ? cm_glide_symbol(name) : NULL; }
int cm_tdfx_dlclose(void *handle) { (void)handle; return 0; }
char *cm_tdfx_dlerror(void) { return "static Glide3x h5"; }
int cm_tdfx_map(int fd, drm_handle_t handle, drmSize size, drmAddressPtr address)
{
    (void)fd;
    if (!board || handle != board->device.regs || size != CM_TDFX_REGS_BYTES || !address) return -EINVAL;
    *address = board->regs;
    return 0;
}
int cm_tdfx_unmap(drmAddress address, drmSize size) { (void)address; (void)size; return 0; }

static void failed(struct board *b, int e) { b->cost.error = e; exit(1); }
/* Mesa tdfx issues no DRM command: the Linux tdfx module has none. */
static int no_command(void *p, unsigned cmd, void *data, size_t bytes)
{ (void)p; (void)cmd; (void)data; (void)bytes; return -EINVAL; }
static void lfb_sync(struct board *b, int write, unsigned planes);
/* Whether a command touches device memory: packet 3 triangles, packet 5
 * linear writes, the 3D triangle/fast-fill commands and the 2D command
 * register (h3regs.h SstRegs/SstGRegs). State-only packets, such as the
 * lfbMode writes of every grLfbLock, leave the LFB image current. */
static int command_register(uint32_t wax, uint32_t r)
{
    return wax ? r == 0x1cu : (r == 0x20u || r == 0x40u || r == 0x49u || r == 0xa8u);
}
static int touches_memory(uint32_t h)
{
    uint32_t type = CM_TDFX_PKT(h), index = (h >> 3) & 0xffu, wax = (h >> 14) & 1u;
    if (type == 3 || type == 5 || type == 2) return 1;
    if (type == 1) {
        uint32_t count = (h >> 15) & 1u ? h >> 16 : 1u;
        for (uint32_t i = 0; i < count; i++) if (command_register(wax, index + i)) return 1;
    }
    if (type == 4)
        for (uint32_t i = 0; i < 14u; i++) if (((h >> 15) & (1u << i)) && command_register(wax, index + i)) return 1;
    return 0;
}
static int submit(void *p, const uint32_t *words, uint32_t count)
{
    struct board *b = p;
    if (b->display.read_only) return 0; /* capability contexts never reach the device */
    if (!count || count > CM_TDFX_MAX_WORDS) return -EINVAL;
    if (b->lfb_dirty) lfb_sync(b, 1, b->lfb_dirty);    /* CPU pixels precede the commands that follow them */
    b->buffer->words = count;
    b->buffer->flags = 0;
    memcpy(b->buffer->data, words, count * 4u);
    uint32_t bytes = 8u + count * 4u;
    int e = b->display.ioctl(b->display.opaque, CM_TDFX_SUBMIT, b->buffer, bytes);
    if (e) failed(b, e);
    b->cost.submissions++;
    b->cost.command_bytes += bytes;
    for (uint32_t at = 0; at < count;) {
        uint32_t n = cm_tdfx_packet_words(words + at, count - at);
        if (touches_memory(words[at])) b->lfb_valid = 0;   /* the chip may have written VRAM */
        if (CM_TDFX_PKT(words[at]) == 3) b->cost.draws++;
        if (CM_TDFX_PKT(words[at]) == 5) b->cost.upload_bytes += (n - 2u) * 4u;
        at += n ? n : count;
    }
    return 0;
}
/* Glide's LFB views (Mesa spans, grLfbRead/WriteRegion) are the
 * framebuffer image at Glide's own LFB addresses; the common device keeps
 * linear aliases of front, back and depth and moves them through the
 * kernel (device.c spans, mesa_owner.c transfer). */
static void lfb_sync(struct board *b, int write, unsigned planes)
{
    const struct cm_display *d = &b->display;
    if (!d->span) return;
    uint32_t offsets[3], front_stride, lfb_stride;
    cm_glide_lfb_layout(offsets, &front_stride, &lfb_stride);
    unsigned plane_bytes = d->aperture_pitch * d->height;
    for (unsigned plane = 0; write && plane < 3; plane++) {
        if (!(planes & (1u << plane))) continue;
        unsigned row = d->width * (plane == 2 ? (d->depth_bits == 16 ? 2u : 4u) : d->color_bits / 8u);
        unsigned stride = plane ? lfb_stride : front_stride;
        for (unsigned y = 0; y < d->height; y++)
            memcpy(d->aperture + plane * plane_bytes + y * d->aperture_pitch,
                   d->framebuffer + offsets[plane] + y * stride, row);
    }
    /* Only the named planes cross the kernel boundary (fx-mesatdfx decision
     * 5): span_planes moves a plane mask; a device without it moves all. */
    int e = d->span_planes ? d->span_planes(d->opaque, write, planes) : d->span(d->opaque, write);
    if (e) failed(b, e);
    for (unsigned plane = 0; !write && plane < 3; plane++) {
        if (!(planes & (1u << plane))) continue;
        unsigned row = d->width * (plane == 2 ? (d->depth_bits == 16 ? 2u : 4u) : d->color_bits / 8u);
        unsigned stride = plane ? lfb_stride : front_stride;
        for (unsigned y = 0; y < d->height; y++)
            memcpy(d->framebuffer + offsets[plane] + y * stride,
                   d->aperture + plane * plane_bytes + y * d->aperture_pitch, row);
    }
    if (write) b->lfb_dirty &= ~planes;
    else b->lfb_valid |= planes;
}
/* Glide buffer to LFB plane mask (front, back, aux/depth/alpha). */
static unsigned plane_mask(int buffer)
{
    return buffer >= 0 && buffer <= 2 ? 1u << buffer : buffer == 3 || buffer == 4 ? 4u : 7u;
}
static void lfb(void *p, int write, int buffer)
{
    struct board *b = p;
    unsigned mask = plane_mask(buffer);
    if (write) { b->lfb_dirty |= mask; return; }
    mask &= ~b->lfb_valid;
    if (!mask) return;
    b->cost.software_spans++;
    lfb_sync(b, 0, mask);
}
/* The kernel's layout (mesa_owner.c): the RAM ring at heap_first, front,
 * textures, then the tiled back and aux buffers whose LFB views end inside
 * the framebuffer image. */
static int layout_valid(const struct cm_display *d)
{
    uint64_t fifo_end = (uint64_t)d->front;
    return d->width && d->height && d->width <= 2048 && d->height <= 2048 &&
        (d->color_bits == 16 || d->color_bits == 32) && (d->depth_bits == 16 || d->depth_bits == 24) &&
        d->front >= CM_TDFX_FIFO_BYTES && fifo_end <= d->framebuffer_bytes &&
        d->back > d->front && d->depth > d->back && d->texture && d->texture_bytes &&
        (uint64_t)d->texture + d->texture_bytes <= d->framebuffer_bytes;
}
static struct board *board_open(const struct cm_display *d)
{
    if (board) {
        if (board->display.opaque != d->opaque) return NULL; /* one Glide board per process */
        return board;
    }
    struct board *b = calloc(1, sizeof(*b));
    if (!b) return NULL;
    b->screen.fd = -1;
    b->display = *d;
    b->regs = calloc(1, CM_TDFX_REGS_BYTES);
    b->buffer = malloc(sizeof(*b->buffer) + CM_TDFX_FIFO_BYTES);
    if (!b->regs || !b->buffer) goto fail;
    /* A read-only capability context has no kernel client and performs no
     * hardware operation. Its logical DRI screen needs no physical-topology
     * request. Live rendering must obtain the actual owner's topology. */
    struct cm_tdfx_topology topology = {1, 1, 1, 1};
    if (!d->read_only && (d->ioctl(d->opaque, CM_TDFX_TOPOLOGY, &topology, sizeof(topology)) || topology.version != 1 ||
        (topology.chips != 1 && topology.chips != 2 && topology.chips != 4) || topology.samples != 1 ||
        topology.band_height != 1)) goto fail;
    unsigned physical_samples = 1;
    const char *aa_sample = getenv("FX_GLIDE_AA_SAMPLE");
    if (!d->read_only && aa_sample) {
        char *end;
        unsigned long samples = strtoul(aa_sample, &end, 10);
        if (!*aa_sample || *end || (samples != 1 && samples != 2 && samples != 4 && samples != 8)) goto fail;
        const char *old = getenv("FX_GLIDE_FORCE_OLD_AA");
        struct cm_tdfx_aa aa = {.version = 1, .samples = (uint32_t)samples,
            .force_old = old && strtol(old, NULL, 0) != 0, .legacy_offsets = 1};
        for (unsigned i = 0; i < CM_TDFX_JITTER_COUNT; i++) {
            const char *value = getenv(cm_tdfx_jitter_name(i));
            if (!value) continue;
            /* Exactly gpci.c GLIDE_34GETENV on its defined input domain.
             * No floating point crosses the kernel boundary. */
            double scaled = atof(value)*16.0f;
            if (!(scaled > -129.0 && scaled < 128.0)) goto fail;
            aa.jitter.present |= 1u << i;
            aa.jitter.value[i] = (uint32_t)((int)scaled+8)&127u;
        }
        if (d->ioctl(d->opaque, CM_TDFX_CONFIGURE_AA, &aa, sizeof aa) || aa.version != 1 ||
            aa.samples != samples || aa.texture_bytes > d->texture_bytes || aa.texture_bytes < 1024u*1024u) goto fail;
        b->display.texture_bytes = aa.texture_bytes;
        physical_samples = aa.samples;
    }
    uint32_t fifo = d->front - CM_TDFX_FIFO_BYTES - 4096u;
    b->device = (TDFXDRIRec){.regs = 0x3dfu, .regsSize = CM_TDFX_REGS_BYTES, .deviceID = (int)d->chipset,
        .width = (int)d->width, .height = (int)d->height, .mem = (int)d->framebuffer_bytes,
        .cpp = (int)(d->color_bits / 8u), .stride = (int)d->color_pitch, .fifoOffset = (int)fifo,
        .fifoSize = CM_TDFX_FIFO_BYTES, .fbOffset = (int)d->front, .backOffset = (int)d->back,
        .depthOffset = (int)d->depth, .textureOffset = (int)d->texture, .textureSize = (int)b->display.texture_bytes,
        .sarea_priv_offset = sizeof(drm_sarea_t)};
    /* No other DRI client shares the ring: the SAREA names this process as
     * the owner of the FIFO it starts at the ring's first word. */
    b->area.driver = (TDFXSAREAPriv){.fifoPtr = (int)fifo, .fifoRead = (int)fifo};
    struct cm_glide_io io = {.ctx = b, .regs = b->regs, .fifo = (uint32_t *)(void *)(d->framebuffer + fifo),
        .fifo_offset = fifo, .fifo_words = CM_TDFX_FIFO_BYTES / 4u, .submit = submit, .lfb = lfb,
        .physical_chips = topology.chips, .physical_samples = physical_samples};
    cm_glide_bind(&io);
    b->screen.DriverAPI = cm_tdfx_driDriverAPI;
    b->screen.ddx_version = (__DRIversion){1, 1, 0};
    b->screen.dri_version = (__DRIversion){4, 0, 0};
    b->screen.drm_version = (__DRIversion){1, 0, 0}; /* Linux tdfx_drv.h DRIVER_MAJOR.MINOR.PATCHLEVEL */
    b->screen.pSAREA = &b->area.common;
    b->screen.pDevPriv = &b->device;
    b->screen.devPrivSize = sizeof(b->device);
    b->screen.pFB = d->framebuffer;
    b->screen.fbSize = d->framebuffer_bytes;
    b->screen.fbWidth = d->width;
    b->screen.fbHeight = d->height;
    b->screen.fbStride = d->color_pitch;
    b->screen.fbBPP = d->color_bits;
    b->platform = (struct cm_dri_device){.display = &b->display, .private = b, .command = no_command,
        .lock = &b->area.common.lock.lock, .major = 1, .minor = 0, .patch = 0};
    board = b;
    b->screen.fd = cm_dri_open(&b->platform);
    if (b->screen.fd < 0) goto fail;
    b->configs = cm_tdfx_driDriverAPI.InitScreen(&b->screen);
    if (!b->configs) goto fail;
    b->screen_live = 1;
    return b;
fail:
    board = NULL;
    cm_glide_bind(NULL);
    if (b->screen.fd >= 0) cm_dri_close(b->screen.fd);
    free(b->buffer);
    free(b->regs);
    free(b);
    return NULL;
}
static void board_close(struct board *b)
{
    if (!b || --b->contexts > 0) return;
    if (b->screen_live) cm_tdfx_driDriverAPI.DestroyScreen(&b->screen);
    if (b->configs) {
        for (unsigned i = 0; b->configs[i]; i++) free((void *)b->configs[i]);
        free(b->configs);
    }
    cm_dri_close(b->screen.fd);
    cm_glide_bind(NULL);
    board = NULL;
    free(b->buffer);
    free(b->regs);
    free(b);
}
static int make_current(void *p)
{
    struct loader *c = p;
    if (!c) return _mesa_make_current(NULL, NULL, NULL);
    tdfxContextPtr t = c->context.driverPrivate;
    if (_mesa_get_current_context() == t->glCtx) return 1;
    c->context.driDrawablePriv = &c->drawable;
    c->context.driReadablePriv = &c->drawable;
    return cm_tdfx_driDriverAPI.MakeCurrent(&c->context, &c->drawable, &c->drawable);
}
/* Upstream leaks of tdfxDestroyContext (tdfx_context.c), which DRI1 left to
 * process exit: it never frees Glide.State, Fog.Table, the vertex layouts
 * tdfxInitContext allocated and its option cache, and it clears glCtx->DriverCtx
 * before _mesa_destroy_context, so tdfxDeleteTexture (tdfx_tex.c) skips
 * _mesa_delete_texture_object for the proxy and default textures and for
 * deleted textures still bound to a unit. The glue frees the buffers,
 * unbinds the units while the driver context is live (texture memory goes
 * back to the share group's heap through the original tdfxDeleteTexture)
 * and deletes the remaining objects as Mesa's own fallback would. */
/* A third upstream leak, at run time: tdfxTexImage2D/TexImage1D allocate a
 * tdfxMipMapLevel in every texture image's DriverData (tdfx_tex.c) and no
 * tdfx path frees it; _mesa_delete_texture_image (teximage.c) frees only
 * the image. The glue's DeleteTexture frees them when the object goes. */
static void (*upstream_delete)(struct gl_context *, struct gl_texture_object *);
static void retire_texture(struct gl_context *g, struct gl_texture_object *o)
{
    for (unsigned face = 0; face < 6; face++)
        for (unsigned level = 0; level < MAX_TEXTURE_LEVELS; level++)
            if (o->Image[face][level]) { free(o->Image[face][level]->DriverData); o->Image[face][level]->DriverData = NULL; }
    if (g->DriverCtx) { upstream_delete(g, o); return; }
    free(o->DriverData); /* proxies and defaults carry none; tdfxTMFreeTexture ran for the rest */
    o->DriverData = NULL;
    _mesa_delete_texture_object(g, o);
}
static void hook_delete(struct gl_context *g)
{
    if (g->Driver.DeleteTexture == retire_texture) return;
    upstream_delete = g->Driver.DeleteTexture;
    g->Driver.DeleteTexture = retire_texture;
}
/* _mesa_reference_texobj(slot, NULL) (texobj.c), except that the last
 * reference is deleted through this context instead of the current one:
 * the context being destroyed is not current. */
static void unbind(struct gl_context *g, struct gl_texture_object **slot)
{
    struct gl_texture_object *o = *slot;
    if (!o) return;
    *slot = NULL;
    _glthread_LOCK_MUTEX(o->Mutex);
    GLboolean last = --o->RefCount == 0;
    _glthread_UNLOCK_MUTEX(o->Mutex);
    if (last) g->Driver.DeleteTexture(g, o);
}
static void retire_context(tdfxContextPtr t)
{
    struct gl_context *g = t->glCtx;
    /* As _mesa_free_texture_data does, a moment earlier. */
    for (unsigned u = 0; u < Elements(g->Texture.Unit); u++) {
        unbind(g, &g->Texture.Unit[u]._Current);
        for (unsigned target = 0; target < NUM_TEXTURE_TARGETS; target++)
            unbind(g, &g->Texture.Unit[u].CurrentTex[target]);
    }
    for (unsigned i = 0; i < TDFX_NUM_LAYOUTS; i++) { free(t->layout[i]); t->layout[i] = NULL; }
    free(t->Glide.State); t->Glide.State = NULL;
    free(t->Fog.Table); t->Fog.Table = NULL;
    driDestroyOptionCache(&t->optionCache); /* r128DestroyContext does; tdfx omits it */
    hook_delete(g);
}
static void destroy(void *p)
{
    struct loader *c = p;
    if (!c) return;
    if (c->context_live) {
        tdfxContextPtr t = c->context.driverPrivate;
        if (_mesa_get_current_context() == t->glCtx) _mesa_make_current(NULL, NULL, NULL);
        if (t->Glide.Initialized) {
            /* tdfxDestroyContext leaves the Glide window open; DRI1 clients
             * closed it with the process. Flush and close it here. */
            t->Glide.grSstSelect(t->Glide.Board);
            t->Glide.grFlush();
            t->Glide.grSstWinClose(t->Glide.Context);
            cm_glide_flush();
        }
        if (c->drawable_live) cm_tdfx_driDriverAPI.DestroyBuffer(&c->drawable);
        retire_context(t);
        cm_tdfx_driDriverAPI.DestroyContext(&c->context);
    }
    board_close(c->board);
    free(c);
}
static void *create(const struct cm_display *d, void *share)
{
    struct loader *peer = share;
    if (!d || !d->ioctl || !d->framebuffer || !d->aperture || !layout_valid(d) ||
        (d->stencil_bits && d->stencil_bits != 8)) return NULL;
    if (peer && peer->board->display.opaque != d->opaque) return NULL;
    struct loader *c = calloc(1, sizeof(*c));
    if (!c) return NULL;
    c->display = *d;
    c->board = board_open(d);
    if (!c->board) { free(c); return NULL; }
    c->board->contexts++;
    /* fx-d3d89 round 3: the visual is one of the configs upstream builds.
     * tdfxInitScreen calls tdfxFillInModes with pixel bits 24 at cpp 4
     * (tdfx_screen.c 411-425), which passes GL_RGBA/GL_UNSIGNED_INT_8_8_8_8
     * to driCreateConfigs (tdfx_screen.c 380-389), so every 32 bpp config
     * is R8G8B8A8 (dri/common/utils.c bits_table row "Any RGBA"), and the
     * 16 bpp configs are R5G6B5 without alpha. GLX matches a request for
     * alpha 0 to such a config. tdfxSetSpanFunctions (tdfx_span.c
     * 1354-1366) takes an 8/8/8/0 visual for a packed 24-bit framebuffer
     * (tdfx##x##_RGB888: pixel x at byte x*3). On the 4-byte VSA-100 planes
     * that read and wrote the wrong pixels through misaligned addresses.
     * WGL's XRGB formats (gdi32 pixelformat.c) ask for alpha 0, so the
     * request's alpha does not choose the visual. */
    struct gl_config visual = {.rgbMode = GL_TRUE, .doubleBufferMode = d->double_buffer,
        .redBits = d->color_bits == 16 ? 5 : 8, .greenBits = d->color_bits == 16 ? 6 : 8,
        .blueBits = d->color_bits == 16 ? 5 : 8, .alphaBits = d->color_bits == 32 ? 8 : 0, .rgbBits = d->color_bits,
        .depthBits = d->depth_bits, .stencilBits = d->stencil_bits,
        .haveDepthBuffer = d->depth_bits ? GL_TRUE : GL_FALSE,
        .haveStencilBuffer = d->stencil_bits ? GL_TRUE : GL_FALSE};
    c->context.driScreenPriv = &c->board->screen;
    c->context.hHWContext = ++contexts_created;
    if (!cm_tdfx_driDriverAPI.CreateContext(API_OPENGL, &visual, &c->context, peer ? peer->context.driverPrivate : NULL))
        goto fail;
    c->context_live = 1;
    hook_delete(((tdfxContextPtr)c->context.driverPrivate)->glCtx);
    c->stamp = 1;
    c->clip = (drm_clip_rect_t){0, 0, d->width, d->height};
    c->drawable = (__DRIdrawable){.driScreenPriv = &c->board->screen, .driContextPriv = &c->context,
        .w = d->width, .h = d->height, .pStamp = &c->stamp, .lastStamp = 1, .numClipRects = 1,
        .pClipRects = &c->clip, .numBackClipRects = 1, .pBackClipRects = &c->clip};
    if (!cm_tdfx_driDriverAPI.CreateBuffer(&c->board->screen, &c->drawable, &visual, GL_FALSE)) goto fail;
    c->drawable_live = 1;
    if (!make_current(c)) goto fail;
    _mesa_check_init_viewport(((tdfxContextPtr)c->context.driverPrivate)->glCtx, d->width, d->height);
    return c;
fail:
    destroy(c);
    return NULL;
}
static int finish(void *p)
{
    struct loader *c = p;
    if (!c || !make_current(c)) return -EINVAL;
    tdfxContextPtr t = c->context.driverPrivate;
    t->glCtx->Driver.Finish(t->glCtx);
    int e = cm_glide_flush();
    return e ? e : c->board->cost.error;
}
static int swap(void *p)
{
    struct loader *c = p;
    if (!c || !make_current(c)) return -EINVAL;
    cm_tdfx_driDriverAPI.SwapBuffers(&c->drawable);
    return finish(c);
}
static void cost(void *p, struct cm_cost *out)
{
    struct loader *c = p;
    *out = c->board->cost;
    out->fallback_mask = ((tdfxContextPtr)c->context.driverPrivate)->Fallback;
}
static int wire(void *p, cm_exchange call, unsigned cmd, void *data, size_t bytes)
{
    struct ciuki_w32_render3d_args a = {.kind = CIUKI_DRM_CONTROL, .resource = cmd};
    if (cmd == CM_TDFX_TOPOLOGY || cmd == CM_TDFX_CONFIGURE_AA) {
        if (!data || bytes != (cmd == CM_TDFX_TOPOLOGY ? sizeof(struct cm_tdfx_topology) : sizeof(struct cm_tdfx_aa)))
            return -EINVAL;
        a.bytes = (uint32_t)bytes;
        return call(p, &a, data);
    }
    if (cmd != CM_TDFX_SUBMIT || bytes < 12u || bytes > 8u + CM_TDFX_FIFO_BYTES) return -EINVAL;
    a.bytes = (uint32_t)bytes;
    return call(p, &a, data);
}
static int share(void *a, void *b)
{
    struct loader *x = a, *y = b;
    if (x->board != y->board) return 0;
    return _mesa_share_state(((tdfxContextPtr)x->context.driverPrivate)->glCtx,
                             ((tdfxContextPtr)y->context.driverPrivate)->glCtx);
}
/* No rebound: the textures live in the card heap only through Glide's
 * packet-5 downloads, whose RAM copies the device does not keep. */
const struct cm_driver cm_tdfx_driver = {CM_TDFX_DRIVER, create, destroy, make_current, swap, finish, cost, wire, share,
    65536, 0, .window_present = 1 /* fx-gpuhist round 24: mesa_owner.c present_window */};
