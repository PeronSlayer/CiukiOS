/* SPDX-License-Identifier: GPL-2.0-only
 * CiukiOS (fx-tridentxp round 3): the X-less DRI loader of the Mesa 6.5.3 trident client; see trident_gl.h.
 * Compiled into the trident family archive beside the driver units, so that every Mesa symbol it names resolves
 * inside the family's namespace (target.py package). CiukiOS glue only, structured as the ViRGE loader of
 * fx-gpuhist round 20 (s3v_gl.c). */
#include "trident_context.h"
#include "imports.h"
#include "dri_util.h"
#include "trident_dri.h"
#include "context.h"
#include "../mesa/dri_platform.h"
#include "probe.h"
#include "trident_span.h"
#include "trident_client.h"
#include "trident_wire.h"
#include "trident_gl.h"
#include <errno.h>
#include <string.h>

#define SCREEN_NUMBER 0
#define DRAWABLE_ID 1ul
#define REGS_HANDLE 1u               /* drmMap(1) is the display's "aperture": the copied sink below */
#define REGS_BYTES 0x20000u          /* tridentCreateScreen maps mmio.size = 0x20000 */
#define SINK_PAIRS (GPUHIST_TRIDENT_BUFFER_BYTES / 12u)
#define SINK_WORDS ((GPUHIST_TRIDENT_BUFFER_BYTES - 16u) / 4u)

struct gpuhist_trident_ctx {
    __DRIcontext record;
    __GLcontextModes *modes;
    int double_buffer;
};

static struct {
    int begun, xp;
    struct cm_display display;
    struct cm_dri_device device;
    unsigned char *sarea;
    TRIDENTDRIRec *record;              /* heap: driDestroyScreen frees the screen's dev_priv */
    __DRIscreen screen;
    __DRIscreenPrivate *screen_private;
    __GLcontextModes *screen_modes;
    int fd;
    unsigned width, height, slot, next_context;
    struct gpuhist_trident_capture sink;  /* drmMap hands the driver this record as its "MMIO" */
    struct gpuhist_pair pairs[SINK_PAIRS];
    uint32_t words[SINK_WORDS];
    struct gpuhist_trident_ctx *context, *current;
    uint64_t draws;
    int closing;                        /* round 10: the context's drawable goes with it (if_window_exists) */
} *g;

extern const struct __DriverAPIRec *gpuhist_trident_api(void); /* trident_loader.c */
static __DRIinterfaceMethods methods;

/* ---- __DRIinterfaceMethods: what libGL and the X server answer in the original stack ----------------------- */
static __DRIfuncPtr if_get_proc_address(const char *name) { return (__DRIfuncPtr)_glapi_get_proc_address(name); }
static __GLcontextModes *if_create_modes(unsigned count, size_t bytes)
{
    __GLcontextModes *first = NULL, **link = &first;
    if (bytes < sizeof(__GLcontextModes)) return NULL;
    while (count--) {
        __GLcontextModes *m = calloc(1, bytes);
        if (!m) {
            while (first) { __GLcontextModes *n = first->next; free(first); first = n; }
            return NULL;
        }
        *link = m;
        link = &m->next;
    }
    return first;
}
static void if_destroy_modes(__GLcontextModes *m)
{
    while (m) { __GLcontextModes *n = m->next; free(m); m = n; }
}
static __DRIscreen *if_get_screen(__DRInativeDisplay *dpy, int number)
{
    (void)dpy;
    return g && g->begun && number == SCREEN_NUMBER ? &g->screen : NULL;
}
/* fx-tridentxp round 10: the device's one window lives as long as its context. Mesa 6.5.3 keeps the visual and the
 * draw/read buffers (ColorDrawBuffer, _ColorDrawBufferMask, ColorReadBuffer) in the drawable's framebuffer, made by
 * the driver's CreateBuffer with the modes of the first context bound to it (dri_util.c DoBindContext); upstream
 * re-applies neither on a later bind (main/context.c _mesa_make_current), so a context made current after another on
 * the same device drew where the earlier one had left glDrawBuffer, and a single-buffered drawable refused a
 * double-buffered context (check_compatible). While the context is destroyed the window answers that it no longer
 * exists: upstream's own collection of destroyed windows' drawables (driDestroyContext ->
 * __driGarbageCollectDrawables -> driDestroyDrawable -> DestroyBuffer) frees it, and the next context's first bind
 * creates the drawable with that context's modes, as a new X window would be. */
static GLboolean if_window_exists(__DRInativeDisplay *dpy, __DRIid draw)
{
    (void)dpy;
    return draw == DRAWABLE_ID && g && !g->closing;
}
static GLboolean if_create_context(__DRInativeDisplay *dpy, int screen, int config, void *id, drm_context_t *hw)
{
    (void)dpy; (void)screen; (void)config;
    if (!id || !hw || !g) return GL_FALSE;
    *(__DRIid *)id = ++g->next_context;
    *hw = (drm_context_t)(g->next_context + 1u);   /* the kernel's context of the file is its own business */
    return GL_TRUE;
}
static GLboolean if_destroy_context(__DRInativeDisplay *dpy, int screen, __DRIid id) { (void)dpy; (void)screen; (void)id; return GL_TRUE; }
static GLboolean if_create_drawable(__DRInativeDisplay *dpy, int screen, __DRIid draw, drm_drawable_t *hw)
{
    (void)dpy; (void)screen;
    if (draw != DRAWABLE_ID || !hw) return GL_FALSE;
    *hw = 1;
    return GL_TRUE;
}
static GLboolean if_destroy_drawable(__DRInativeDisplay *dpy, int screen, __DRIid draw) { (void)dpy; (void)screen; (void)draw; return GL_TRUE; }
/* XF86DRIGetDrawableInfo: one rectangle at the origin of the planes, front and back alike. */
static GLboolean if_get_drawable_info(__DRInativeDisplay *dpy, int screen, __DRIid draw, unsigned *index,
                                      unsigned *stamp, int *x, int *y, int *w, int *h, int *count,
                                      drm_clip_rect_t **rects, int *back_x, int *back_y, int *back_count,
                                      drm_clip_rect_t **back_rects)
{
    drm_clip_rect_t *r, *b;
    (void)dpy; (void)screen;
    if (draw != DRAWABLE_ID || !g) return GL_FALSE;
    r = _mesa_malloc(sizeof(*r));
    b = _mesa_malloc(sizeof(*b));
    if (!r || !b) { _mesa_free(r); _mesa_free(b); return GL_FALSE; }
    r->x1 = r->y1 = 0;
    r->x2 = (unsigned short)g->width;
    r->y2 = (unsigned short)g->height;
    *b = *r;
    *index = 0;
    *stamp = 1;
    *x = *y = 0;
    *w = (int)g->width;
    *h = (int)g->height;
    *count = 1;
    *rects = r;
    *back_x = *back_y = 0;
    *back_count = 1;
    *back_rects = b;
    return GL_TRUE;
}
static int if_get_ust(int64_t *ust) { if (ust) *ust = 0; return 0; }
static GLboolean if_get_msc_rate(__DRInativeDisplay *dpy, __DRIid draw, int32_t *n, int32_t *d)
{ (void)dpy; (void)draw; (void)n; (void)d; return GL_FALSE; }
/* The trident driver sends no DRM command of its own (its records go through the sink). */
static int command(void *opaque, unsigned op, void *data, size_t size)
{ (void)opaque; (void)op; (void)data; (void)size; return -EOPNOTSUPP; }

/* ---- the copied sink: staged records into the client library's staging buffers ------------------------------ */
static int sink_flush(struct gpuhist_trident_capture *sink)
{
    unsigned bytes = 0;
    unsigned char *staging;
    int e;
    if (!g || sink != &g->sink) return -EINVAL;
    if (sink->error) return sink->error;
    if (!sink->count && !sink->word_count) return 0;
    staging = gpuhist_trident_wire_staging(g->slot);
    if (!staging) return sink->error = -EIO;
    if (g->xp) {
        bytes = sink->word_count * 4u;
        memcpy(staging, sink->words, bytes);
    } else {
        /* struct gpuhist_pair and the kernel's struct gpuhist_trident_pair are the same three dwords */
        for (unsigned i = 0; i < sink->count; ++i) {
            const uint32_t pair[3] = {sink->pairs[i].reg, sink->pairs[i].value, sink->pairs[i].width};
            memcpy(staging + i * 12u, pair, 12u);
        }
        bytes = sink->count * 12u;
    }
    e = gpuhist_trident_wire_submit(g->slot, bytes);
    g->slot = (g->slot + 1u) % GPUHIST_TRIDENT_BUFFERS;
    sink->count = sink->word_count = 0;
    ++sink->flushes;   /* round 4: a new submission (trident_probe.c reloads the stipple table) */
    ++g->draws;
    if (e) sink->error = e;
    return e;
}
static int flush_sink(void) { return g ? sink_flush(&g->sink) : -EINVAL; }

/* The driver's CPU access lock (trident_span.c begin/end): every staged record reaches the card first. */
static int cpu_begin(void *owner)
{
    (void)owner;
    int e = flush_sink();
    return e ? e : gpuhist_trident_wire_cpu_begin();
}
static void cpu_end(void *owner)
{
    (void)owner;
    int e = gpuhist_trident_wire_cpu_end();
    if (e && g && !g->sink.error) g->sink.error = e;
}

int gpuhist_trident_gl_begin(unsigned width, unsigned height)
{
    const struct gpuhist_trident_layout *l = gpuhist_trident_wire_layout();
    __DRIframebuffer fb;
    __DRIversion version = {1, 0, 0};
    unsigned char *shadow;
    unsigned bytes;
    drm_sarea_t *sarea;
    if (g) return -EBUSY;
    if (!l || !width || !height || width > l->width || height > l->height) return -EINVAL;
    shadow = gpuhist_trident_wire_shadow(&bytes);
    g = calloc(1, sizeof(*g));
    if (!g) return -ENOMEM;
    /* round 9: the 5:5:5 desktop's screen plane. Round 10: a window's front buffer is its R5G6B5 back plane (below) */
    gpuhist_trident_span_front_x1r5g5b5(l->front_x1r5g5b5 && !l->windowed);
    g->width = width;
    g->height = height;
    g->xp = gpuhist_trident_wire_xp(l->chipset);
    g->sink = (struct gpuhist_trident_capture){.pairs = g->pairs, .capacity = SINK_PAIRS,
        .words = g->xp ? g->words : NULL, .word_capacity = g->xp ? SINK_WORDS : 0, .flush = sink_flush};
    g->sarea = calloc(1, sizeof(drm_sarea_t) + 256u);
    g->record = calloc(1, sizeof(*g->record));
    if (!g->sarea || !g->record) goto fail;
    sarea = (drm_sarea_t *)g->sarea;
    sarea->dummy_context = 1;
    sarea->drawableTable[0].stamp = 1;
    /* the record the trident DDX's TRIDENTDRIScreenInit fills, from the kernel's OPEN answer */
    g->record->regs = REGS_HANDLE;
    g->record->regsSize = REGS_BYTES;
    g->record->deviceID = (int)l->chipset;
    g->record->width = (int)l->width;
    g->record->height = (int)l->height;
    g->record->mem = (int)l->vram_end;
    g->record->cpp = (int)l->cpp;
    /* fx-tridentxp round 10 (front-buffer drawing in a window, as the Riva 128's riva_wire.c layout_of of fx-gpuhist
     * round 22): a window's front plane is the SCREEN, which the client may neither draw on (those pixels are the
     * desktop's) nor read, and the session has one picture per window, the back plane, which the kernel's
     * PRESENT_WINDOW copies into the desktop's boxes. The driver's front buffer is therefore that plane too: a
     * single-buffered context, glDrawBuffer(GL_FRONT) and glReadBuffer(GL_FRONT) work on the picture the next present
     * shows, and opengl32 presents a front-buffer glFlush/glFinish and a single-buffered SwapBuffers through the same
     * PRESENT_WINDOW (mesa.c gl_mesa_dispatch, gl_mesa_present). A lease's front buffer stays the screen plane. */
    g->record->frontOffset = l->windowed ? (int)l->back : 0;
    g->record->frontPitch = (int)(l->pitch / l->cpp);
    g->record->backOffset = (int)l->back;
    g->record->backPitch = (int)(l->pitch / l->cpp);
    g->record->depthOffset = (int)l->depth;
    g->record->depthPitch = (int)(l->pitch / l->cpp);
    g->record->sarea_priv_offset = sizeof(drm_sarea_t);
    g->display = (struct cm_display){.driver = GPUHIST_TRIDENT_DRIVER_ID, .chipset = l->chipset,
        .width = l->width, .height = l->height, .color_bits = l->cpp * 8u, .depth_bits = l->depth_bits,
        .aperture = (unsigned char *)&g->sink, .aperture_bytes = REGS_BYTES};
    g->device = (struct cm_dri_device){.display = &g->display, .command = command,
        .lock = (volatile unsigned *)&sarea->lock};
    g->fd = cm_dri_open(&g->device);
    if (g->fd < 0) goto fail;
    methods = (__DRIinterfaceMethods){.getProcAddress = if_get_proc_address, .createContextModes = if_create_modes,
        .destroyContextModes = if_destroy_modes, .getScreen = if_get_screen, .windowExists = if_window_exists,
        .createContext = if_create_context, .destroyContext = if_destroy_context,
        .createDrawable = if_create_drawable, .destroyDrawable = if_destroy_drawable,
        .getDrawableInfo = if_get_drawable_info, .getUST = if_get_ust, .getMSCRate = if_get_msc_rate,
        .reportDamage = NULL};
    dri_interface = &methods;
    g->screen_modes = if_create_modes(1, sizeof(__GLcontextModes));
    if (!g->screen_modes) goto fail_fd;
    g->screen_modes->screen = SCREEN_NUMBER;
    memset(&fb, 0, sizeof(fb));
    fb.base = shadow;
    fb.size = (int)bytes;
    fb.stride = (int)l->pitch;
    fb.width = (int)(l->pitch / l->cpp);
    fb.height = (int)l->height;
    fb.dev_priv_size = (int)sizeof(TRIDENTDRIRec);
    fb.dev_priv = g->record;
    g->begun = 1;
    g->screen_private = __driUtilCreateNewScreen((__DRInativeDisplay *)g, SCREEN_NUMBER, &g->screen,
                                                 g->screen_modes, &version, &version, &version, &fb, sarea, g->fd,
                                                 20060314, gpuhist_trident_api());
    if (!g->screen_private || !g->screen_private->private) {
        if_destroy_modes(g->screen_modes);
        g->record = NULL;               /* owned by the screen once created */
        goto fail_fd;
    }
    g->screen.private = g->screen_private;
    /* tridentCreateScreen copies offsets and pitches but not the pixel size, which every CiukiOS record reads */
    ((tridentScreenPtr)g->screen_private->private)->cpp = l->cpp;
    return 0;
fail_fd:
    cm_dri_close(g->fd);
fail:
    free(g->record);
    free(g->sarea);
    free(g);
    g = NULL;
    return -ENODEV;
}

void gpuhist_trident_gl_end(void)
{
    if (!g) return;
    if (g->context) gpuhist_trident_gl_destroy(g->context);
    if (g->screen.destroyScreen) g->screen.destroyScreen((__DRInativeDisplay *)g, SCREEN_NUMBER, g->screen_private);
    cm_dri_close(g->fd);
    free(g->sarea);
    free(g);
    g = NULL;
}

static tridentContextPtr driver_of(const struct gpuhist_trident_ctx *c)
{
    const __DRIcontextPrivate *p = c ? c->record.private : NULL;
    return p ? (tridentContextPtr)p->driverPrivate : NULL;
}

struct gpuhist_trident_ctx *gpuhist_trident_gl_create(int double_buffer, unsigned depth_bits, unsigned alpha_bits,
                                                      unsigned stencil_bits, struct gpuhist_trident_ctx *share)
{
    const struct gpuhist_trident_layout *l = gpuhist_trident_wire_layout();
    struct gpuhist_trident_ctx *c;
    __GLcontextModes *m;
    void *shared = NULL;
    /* fx-tridentxp round 11 (lead decision 2): a 32 bpp request with a 16-bit depth buffer (gdi32's format 1 and its
     * single-buffered 32-bit format, sdk/win32/gdi32/pixelformat.c) is served with the 24-bit buffer the 32 bpp
     * layout has (the kernel's depth format follows the colour depth, trident_3d_drm.c), in the Trident module only.
     * The visual says 24: at least the precision asked, as GLX treats a depth size as a minimum (GLX 1.3 sec. 3.3.3,
     * Table 3.4, GLX_DEPTH_SIZE "Minimum") and gdi32's ChoosePixelFormat ranks sufficient precision first. The
     * vendor's own 32 bpp Blade formats name Z16 (trid3d.dll DrvDescribePixelFormat, trident-blade-3d-commands.md). */
    if (depth_bits == 16 && l && l->cpp == 4 && l->depth_bits == 24) depth_bits = 24;
    if (!g || !l || g->context || stencil_bits || (depth_bits && depth_bits != l->depth_bits) ||
        (alpha_bits && (l->cpp != 4 || alpha_bits != 8)))
        return NULL;
    if (share) shared = share->record.private;
    c = calloc(1, sizeof(*c));
    m = if_create_modes(1, sizeof(__GLcontextModes));
    if (!c || !m) { free(c); if_destroy_modes(m); return NULL; }
    m->rgbMode = GL_TRUE;
    m->redBits = m->blueBits = l->cpp == 4 ? 8 : 5;
    m->greenBits = l->cpp == 4 ? 8 : 6;
    m->alphaBits = (GLint)alpha_bits;
    m->rgbBits = (GLint)(l->cpp * 8u);
    m->depthBits = (GLint)depth_bits;
    m->haveDepthBuffer = depth_bits > 0;
    m->doubleBufferMode = double_buffer ? GL_TRUE : GL_FALSE;
    m->visualID = m->fbconfigID = 1;
    m->screen = SCREEN_NUMBER;
    c->modes = m;
    c->double_buffer = double_buffer != 0;
    c->record.mode = m;
    c->record.private = g->screen.createNewContext((__DRInativeDisplay *)g, m, 0x8014 /* GLX_RGBA_TYPE */, shared,
                                                   &c->record);
    tridentContextPtr t = driver_of(c);
    if (!c->record.private || !t) {
        if (c->record.private && c->record.destroyContext)
            c->record.destroyContext((__DRInativeDisplay *)g, SCREEN_NUMBER, c->record.private);
        if_destroy_modes(m);
        free(c);
        return NULL;
    }
    /* the owner's CPU access of the CiukiOS span/texture code (trident_span.h) and the Blade texture heap */
    t->gpuhist_cpu = (struct gpuhist_trident_cpu_access){.begin = cpu_begin, .end = cpu_end, .owner = g,
        .texture_offset = l->texture_bytes ? l->texture : 0, .texture_bytes = l->texture_bytes};
    g->context = c;
    return c;
}

void gpuhist_trident_gl_destroy(struct gpuhist_trident_ctx *c)
{
    if (!g || !c || c != g->context) return;
    if (g->current == c) (void)gpuhist_trident_gl_make_current(NULL);
    g->closing = 1;                     /* round 10: the drawable is collected with the context (if_window_exists) */
    if (c->record.destroyContext) c->record.destroyContext((__DRInativeDisplay *)g, SCREEN_NUMBER, c->record.private);
    g->closing = 0;
    if_destroy_modes(c->modes);
    g->context = NULL;
    free(c);
}

int gpuhist_trident_gl_make_current(struct gpuhist_trident_ctx *c)
{
    if (!g || !g->begun) return 0;
    if (!c) {
        if (g->current) {
            (void)flush_sink();
            if (g->current->record.unbindContext)
                (void)g->current->record.unbindContext((__DRInativeDisplay *)g, SCREEN_NUMBER, DRAWABLE_ID,
                                                       DRAWABLE_ID, &g->current->record);
        }
        _mesa_make_current(NULL, NULL, NULL);
        g->current = NULL;
        return 1;
    }
    if (c != g->context) return 0;
    /* opengl32 makes the context current before every GL call; Mesa 6.5.3's _mesa_make_current would resize the
     * buffers inside glBegin/glEnd (the ViRGE loader's round-21 finding): the bound context stays bound */
    if (c == g->current) return 1;
    if (!c->record.bindContext((__DRInativeDisplay *)g, SCREEN_NUMBER, DRAWABLE_ID, DRAWABLE_ID, &c->record)) return 0;
    g->current = c;
    return 1;
}

int gpuhist_trident_gl_failed(struct gpuhist_trident_ctx *c)
{
    tridentContextPtr t = driver_of(c);
    if (!t || !g) return t ? 0 : -EINVAL;
    return g->sink.error ? g->sink.error : t->gpuhist_cpu.error;
}

/* The pending vertices and the staged records are sent. */
static int flush_stream(struct gpuhist_trident_ctx *c, int notify)
{
    tridentContextPtr t = driver_of(c);
    if (!t || !g) return -EINVAL;
    if (g->current != c && !gpuhist_trident_gl_make_current(c)) return -EINVAL;
    if (notify) _mesa_notifySwapBuffers(t->glCtx);  /* FLUSH_VERTICES, as the upstream swap begins */
    else _mesa_Finish();
    int e = flush_sink();
    return e ? e : gpuhist_trident_gl_failed(c);
}

int gpuhist_trident_gl_finish(struct gpuhist_trident_ctx *c)
{
    int e = flush_stream(c, 0);
    if (e) return e;
    e = gpuhist_trident_wire_idle();
    return e ? e : gpuhist_trident_gl_failed(c);
}

int gpuhist_trident_gl_swap(struct gpuhist_trident_ctx *c)
{
    if (!driver_of(c)) return -EINVAL;
    if (!c->double_buffer) return gpuhist_trident_gl_finish(c);
    int e = flush_stream(c, 1);
    if (e) return e;
    e = gpuhist_trident_wire_windowed() ? gpuhist_trident_wire_idle() : gpuhist_trident_wire_swap();
    return e ? e : gpuhist_trident_gl_failed(c);
}

void *gpuhist_trident_gl_proc(const char *name)
{
    return name && name[0] == 'g' && name[1] == 'l' ? (void *)_glapi_get_proc_address(name) : NULL;
}

void gpuhist_trident_gl_error(unsigned error)
{
    GET_CURRENT_CONTEXT(ctx);
    if (ctx) _mesa_error(ctx, error, "CiukiOS");
}

void gpuhist_trident_gl_cost(struct gpuhist_trident_ctx *c, struct gpuhist_trident_cost *out)
{
    struct gpuhist_trident_stats st;
    (void)c;
    gpuhist_trident_wire_stats(&st);
    memset(out, 0, sizeof(*out));
    out->submissions = st.submits;
    out->command_bytes = st.submit_bytes;
    out->draws = g ? g->draws : 0;
    out->upload_bytes = st.upload_bytes;
    out->software_spans = st.cpu_accesses;
}
