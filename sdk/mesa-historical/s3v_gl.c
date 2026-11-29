/* SPDX-License-Identifier: GPL-2.0-only
 * CiukiOS (fx-gpuhist round 20): the X-less DRI loader of the original Mesa 6.5.3 s3v client; see s3v_gl.h.
 * Compiled into the family archive beside the original driver units, so that every Mesa symbol it names is
 * resolved inside the family's namespace (target.py package). CiukiOS glue only: the screen and drawable
 * records, the interface methods of libGL, the shared libdrm personality's command callback. */
#include "s3v_context.h"
#include "imports.h"
#include "dri_util.h"
#include "s3v_dri.h"
#include "context.h"
#include "../mesa/dri_platform.h"
#include "s3v_session.h"
#include "s3v_wire.h"
#include "s3v_gl.h"
#include <errno.h>
#include <string.h>

#define SCREEN_NUMBER 0
#define DRAWABLE_ID 1ul
#define S3V_LOG_TEX_GRANULARITY 16 /* xc/programs/Xserver/hw/xfree86/drivers/s3virge/s3v_common.h */

struct gpuhist_s3v_ctx {
    __DRIcontext record;
    __GLcontextModes *modes;
    int double_buffer, bound;
};

static struct {
    int begun;
    struct cm_display display;
    struct cm_dri_device device;
    unsigned lock_word;
    drmBufMap buffers;
    drmBuf list[GPUHIST_S3V_BUFFERS];
    unsigned char *sarea;
    S3VDRIRec *record;                  /* heap: driDestroyScreen frees the screen's dev_priv */
    __DRIscreen screen;
    __DRIscreenPrivate *screen_private;
    __GLcontextModes *screen_modes;
    int fd;
    unsigned width, height;
    unsigned next_grant;
    unsigned next_context;
    struct gpuhist_s3v_ctx *context, *current;
    int closing;                        /* round 27 (r26 addendum): the context's drawable goes with it (if_window_exists) */
} g;

extern const struct __DriverAPIRec *gpuhist_s3v_api(void); /* s3v_loader.c */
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
    return g.begun && number == SCREEN_NUMBER ? &g.screen : NULL;
}
/* fx-gpuhist round 27 (round 26 addendum, the change fx-tridentxp round 10 made in trident_gl.c): the device's one window
 * lives as long as its context. Mesa 6.5.3 keeps the visual and the draw/read buffers (ColorDrawBuffer,
 * _ColorDrawBufferMask, ColorReadBuffer) in the drawable's framebuffer, made by the driver's CreateBuffer with the modes
 * of the first context bound to it (dri_util.c driBindContext -> __driCreateNewDrawable); _mesa_make_current
 * (main/context.c) re-applies neither on a later bind, so a context made current after another on the same device drew
 * where the earlier one had left glDrawBuffer (a single-buffered context drew into a back buffer it never shows), and a
 * single-buffered drawable refused a double-buffered context (check_compatible). While the context is destroyed the
 * window answers that it no longer exists: upstream's own collection of destroyed windows' drawables (driDestroyContext ->
 * __driGarbageCollectDrawables -> driDestroyDrawable -> DestroyBuffer) frees it, and the next context's first bind
 * creates the drawable with that context's modes, as a new X window would be. */
static GLboolean if_window_exists(__DRInativeDisplay *dpy, __DRIid draw)
{
    (void)dpy;
    return draw == DRAWABLE_ID && !g.closing;
}
static GLboolean if_create_context(__DRInativeDisplay *dpy, int screen, int config, void *id, drm_context_t *hw)
{
    (void)dpy; (void)screen; (void)config;
    if (!id || !hw) return GL_FALSE;
    *(__DRIid *)id = ++g.next_context;
    /* The kernel's own context of this file is its business (the SUBMIT record never carries one); the lock word
     * holds this one, as the DRI lock does. Context 1 is the dummy context of the SAREA. */
    *hw = (drm_context_t)(g.next_context + 1u);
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
/* XF86DRIGetDrawableInfo: the drawable is one rectangle at the origin (the original driver never reads the
 * cliprects of its drawable, and its pixels are the back plane's). The clip array is Mesa-allocated: dri_util frees it. */
static GLboolean if_get_drawable_info(__DRInativeDisplay *dpy, int screen, __DRIid draw, unsigned *index,
                                      unsigned *stamp, int *x, int *y, int *w, int *h, int *count,
                                      drm_clip_rect_t **rects, int *back_x, int *back_y, int *back_count,
                                      drm_clip_rect_t **back_rects)
{
    drm_clip_rect_t *r;
    (void)dpy; (void)screen;
    if (draw != DRAWABLE_ID) return GL_FALSE;
    r = _mesa_malloc(sizeof(*r));
    if (!r) return GL_FALSE;
    r->x1 = 0;
    r->y1 = 0;
    r->x2 = (unsigned short)g.width;
    r->y2 = (unsigned short)g.height;
    *index = 0;
    *stamp = 1;
    *x = *y = 0;
    *w = (int)g.width;
    *h = (int)g.height;
    *count = 1;
    *rects = r;
    *back_x = *back_y = 0;
    *back_count = 0;
    *back_rects = NULL;
    return GL_TRUE;
}
static int if_get_ust(int64_t *ust) { if (ust) *ust = 0; return 0; }
static GLboolean if_get_msc_rate(__DRInativeDisplay *dpy, __DRIid draw, int32_t *n, int32_t *d)
{ (void)dpy; (void)draw; (void)n; (void)d; return GL_FALSE; }

/* ---- the shared libdrm personality's command callback (sdk/mesa/dri_platform.c) -------------------------------- */
static int command(void *opaque, unsigned op, void *data, size_t size)
{
    (void)opaque;
    if (op == 0x10001 && size == sizeof(drmDMAReq)) {
        drmDMAReq *r = data;
        if (r->send_count) {
            /* one send of one staged buffer: its used prefix goes to the kernel's staging buffer, verified and
             * run there, then the stream is idle (the staging buffer is free again) */
            int slot;
            if (r->send_count != 1 || r->request_count || !r->send_list || !r->send_sizes) return -EINVAL;
            slot = r->send_list[0];
            if (slot < 0 || slot >= (int)GPUHIST_S3V_BUFFERS || r->send_sizes[0] <= 0) return -EINVAL;
            return gpuhist_s3v_wire_submit((unsigned)slot, (unsigned)r->send_sizes[0],
                                           g.sarea + sizeof(drm_sarea_t), GPUHIST_S3V_SAREA_BYTES);
        }
        if (r->request_count != 1 || !r->request_list || !r->request_sizes || r->granted_count) return -EINVAL;
        /* the kernel granted two buffers at OPEN; each context's constructor asks for two */
        r->request_list[0] = (int)(g.next_grant++ % GPUHIST_S3V_BUFFERS);
        r->request_sizes[0] = (int)GPUHIST_S3V_BUFFER_BYTES;
        r->granted_count = 1;
        return 0;
    }
    if (op == 1 && !data && !size) return 0;                         /* S3V reset: the owner reset the engine at OPEN */
    if ((op == 10 || op == 11) && !data && !size) return gpuhist_s3v_wire_drain();  /* simple (flush) lock */
    if (op == 12 && !data && !size) return 0;                        /* simple unlock */
    return -EOPNOTSUPP;
}

int gpuhist_s3v_gl_begin(unsigned width, unsigned height)
{
    const struct gpuhist_s3v_layout *l = gpuhist_s3v_wire_layout();
    __DRIframebuffer fb;
    __DRIversion version = {1, 0, 0};
    unsigned char *shadow;
    unsigned bytes;
    drm_sarea_t *sarea;
    if (g.begun) return -EBUSY;
    if (!l || !width || !height || width > l->width || height > l->height) return -EINVAL;
    shadow = gpuhist_s3v_wire_shadow(&bytes);
    memset(&g, 0, sizeof(g));
    g.width = width;
    g.height = height;
    g.sarea = calloc(1, sizeof(drm_sarea_t) + sizeof(S3VSAREARec) + 16u);
    if (!g.sarea) return -ENOMEM;
    sarea = (drm_sarea_t *)g.sarea;
    sarea->dummy_context = 1;
    sarea->drawableTable[0].stamp = 1;
    /* the record the original DDX fills (s3v_dri.c:700-728), from the kernel's OPEN answer */
    g.record = calloc(1, sizeof(*g.record));
    if (!g.record) { free(g.sarea); memset(&g, 0, sizeof(g)); return -ENOMEM; }
    g.record->deviceID = (int)GPUHIST_S3V_CHIPSET;
    g.record->width = (int)l->width;
    g.record->height = (int)l->height;
    g.record->mem = (int)l->vram_end;
    g.record->cpp = 2;
    g.record->bitsPerPixel = 16;
    g.record->fbOffset = 0;
    g.record->fbStride = (int)l->pitch;
    g.record->logTextureGranularity = S3V_LOG_TEX_GRANULARITY;
    g.record->sarea_priv_offset = sizeof(drm_sarea_t);
    g.record->frontOffset = 0;
    g.record->frontPitch = (int)l->pitch;
    g.record->backOffset = l->back;
    g.record->backPitch = (int)l->pitch;
    g.record->backSize = (drmSize)l->pitch * l->height;
    g.record->depthOffset = l->depth;
    g.record->depthPitch = (int)l->pitch;
    g.record->depthSize = (drmSize)l->pitch * l->height;
    g.record->texOffset = l->texture;
    g.record->texSize = l->texture_bytes;
    g.record->bufferSize = l->pitch * l->height;
    g.record->dmaBufSize = GPUHIST_S3V_BUFFER_BYTES;
    g.record->bufNumBufs = (int)GPUHIST_S3V_BUFFERS;
    for (unsigned i = 0; i < GPUHIST_S3V_BUFFERS; ++i) {
        g.list[i].idx = (int)i;
        g.list[i].total = (int)GPUHIST_S3V_BUFFER_BYTES;
        g.list[i].address = gpuhist_s3v_wire_staging(i);
    }
    g.buffers.count = (int)GPUHIST_S3V_BUFFERS;
    g.buffers.list = g.list;
    g.display = (struct cm_display){.driver = GPUHIST_S3V_DRIVER_ID, .chipset = GPUHIST_S3V_CHIPSET,
        .width = l->width, .height = l->height, .color_bits = 16, .depth_bits = 16};
    g.device = (struct cm_dri_device){.display = &g.display, .command = command, .lock = (volatile unsigned *)&sarea->lock,
        .buffers = &g.buffers};
    g.fd = cm_dri_open(&g.device);
    if (g.fd < 0) { free(g.record); free(g.sarea); memset(&g, 0, sizeof(g)); return -ENODEV; }
    methods = (__DRIinterfaceMethods){.getProcAddress = if_get_proc_address, .createContextModes = if_create_modes,
        .destroyContextModes = if_destroy_modes, .getScreen = if_get_screen, .windowExists = if_window_exists,
        .createContext = if_create_context, .destroyContext = if_destroy_context,
        .createDrawable = if_create_drawable, .destroyDrawable = if_destroy_drawable,
        .getDrawableInfo = if_get_drawable_info, .getUST = if_get_ust, .getMSCRate = if_get_msc_rate,
        .reportDamage = NULL};
    dri_interface = &methods;                   /* "must be set by the driver's __driCreateNewScreen" */
    g.screen_modes = if_create_modes(1, sizeof(__GLcontextModes));
    if (!g.screen_modes) { cm_dri_close(g.fd); free(g.record); free(g.sarea); memset(&g, 0, sizeof(g)); return -ENOMEM; }
    g.screen_modes->screen = SCREEN_NUMBER;
    memset(&fb, 0, sizeof(fb));
    fb.base = shadow;
    fb.size = (int)bytes;
    fb.stride = (int)l->pitch;
    fb.width = (int)(l->pitch / 2u);       /* fbWidth * cpp is the plane pitch (the original DDX: displayWidth) */
    fb.height = (int)l->height;
    fb.dev_priv_size = (int)sizeof(S3VDRIRec);
    fb.dev_priv = g.record;
    g.begun = 1;
    g.screen_private = __driUtilCreateNewScreen((__DRInativeDisplay *)&g, SCREEN_NUMBER, &g.screen, g.screen_modes,
                                                &version, &version, &version, &fb, sarea, g.fd, 20060314,
                                                gpuhist_s3v_api());
    if (!g.screen_private) {
        if_destroy_modes(g.screen_modes);
        cm_dri_close(g.fd);
        free(g.record);
        free(g.sarea);
        memset(&g, 0, sizeof(g));
        return -ENODEV;
    }
    g.screen.private = g.screen_private;
    return 0;
}

void gpuhist_s3v_gl_end(void)
{
    if (!g.begun) return;
    if (g.context) gpuhist_s3v_gl_destroy(g.context);
    if (g.screen.destroyScreen) g.screen.destroyScreen((__DRInativeDisplay *)&g, SCREEN_NUMBER, g.screen_private);
    cm_dri_close(g.fd);
    free(g.sarea);
    memset(&g, 0, sizeof(g));
}

static s3vContextPtr driver_of(const struct gpuhist_s3v_ctx *c)
{
    const __DRIcontextPrivate *p = c ? c->record.private : NULL;
    return p ? (s3vContextPtr)p->driverPrivate : NULL;
}

struct gpuhist_s3v_ctx *gpuhist_s3v_gl_create(int double_buffer, unsigned depth_bits, unsigned alpha_bits,
                                              unsigned stencil_bits, struct gpuhist_s3v_ctx *share)
{
    struct gpuhist_s3v_ctx *c;
    __GLcontextModes *m;
    void *shared = NULL;
    if (!g.begun || g.context || alpha_bits || stencil_bits || (depth_bits && depth_bits != 16)) return NULL;
    if (gpuhist_s3v_wire_windowed() && !double_buffer) return NULL;   /* the front plane is the desktop's */
    if (share) shared = share->record.private;
    c = calloc(1, sizeof(*c));
    m = if_create_modes(1, sizeof(__GLcontextModes));
    if (!c || !m) { free(c); if_destroy_modes(m); return NULL; }
    /* s3v_span.c selects its 5:5:5 span routines on this triple; the screen is XRGB1555 */
    m->rgbMode = GL_TRUE;
    m->redBits = m->blueBits = 5;
    m->greenBits = 6;
    m->rgbBits = 16;
    m->depthBits = (GLint)depth_bits;
    m->haveDepthBuffer = depth_bits > 0;   /* driFillInModes' rule (common/utils.c): _mesa_Clear and the swrast depth clear test it */
    m->doubleBufferMode = double_buffer ? GL_TRUE : GL_FALSE;
    m->visualID = m->fbconfigID = 1;
    m->screen = SCREEN_NUMBER;
    c->modes = m;
    c->double_buffer = double_buffer != 0;
    c->record.mode = m;
    /* driCreateNewContext returns the context's private record; libGL stores it in the __DRIcontext */
    c->record.private = g.screen.createNewContext((__DRInativeDisplay *)&g, m, 0x8014 /* GLX_RGBA_TYPE */, shared,
                                                  &c->record);
    if (!c->record.private) {
        if_destroy_modes(m);
        free(c);
        return NULL;
    }
    g.context = c;
    return c;
}

void gpuhist_s3v_gl_destroy(struct gpuhist_s3v_ctx *c)
{
    if (!c || c != g.context) return;
    if (g.current == c) (void)gpuhist_s3v_gl_make_current(NULL);
    g.closing = 1;                      /* round 27: the drawable is collected with the context (if_window_exists) */
    if (c->record.destroyContext) c->record.destroyContext((__DRInativeDisplay *)&g, SCREEN_NUMBER, c->record.private);
    g.closing = 0;
    if_destroy_modes(c->modes);
    g.context = NULL;
    free(c);
}

int gpuhist_s3v_gl_make_current(struct gpuhist_s3v_ctx *c)
{
    if (!g.begun) return 0;
    if (!c) {
        if (g.current && g.current->record.unbindContext)
            (void)g.current->record.unbindContext((__DRInativeDisplay *)&g, SCREEN_NUMBER, DRAWABLE_ID, DRAWABLE_ID,
                                                  &g.current->record);
        _mesa_make_current(NULL, NULL, NULL);
        g.current = NULL;
        return 1;
    }
    if (c != g.context) return 0;
    /* Round 21: opengl32 makes the context current before every GL call (mesa.c gl_mesa_dispatch), as the classic module's
     * Mesa 7 does, where re-binding the current context is free. Mesa 6.5.3's _mesa_make_current always runs
     * _mesa_resizebuffers, which raises GL_INVALID_OPERATION inside glBegin/glEnd: the bound context stays bound. */
    if (c == g.current) return 1;
    if (!c->record.bindContext((__DRInativeDisplay *)&g, SCREEN_NUMBER, DRAWABLE_ID, DRAWABLE_ID, &c->record)) return 0;
    g.current = c;
    return 1;
}

int gpuhist_s3v_gl_failed(struct gpuhist_s3v_ctx *c)
{
    s3vContextPtr v = driver_of(c);
    return v ? v->transport_error : 0;
}

/* The pending vertices and the DMA stream are sent; the engine is drained. */
static int flush_stream(struct gpuhist_s3v_ctx *c, int notify)
{
    s3vContextPtr v = driver_of(c);
    if (!v) return -EINVAL;
    if (g.current != c && !gpuhist_s3v_gl_make_current(c)) return -EINVAL;
    if (notify) _mesa_notifySwapBuffers(v->glCtx);   /* what the upstream swap calls first: FLUSH_VERTICES, driver flush */
    else _mesa_Finish();
    gpuhist_s3v_flush(v);
    return v->transport_error;
}

int gpuhist_s3v_gl_finish(struct gpuhist_s3v_ctx *c)
{
    int e = flush_stream(c, 0);
    if (e) return e;
    e = gpuhist_s3v_wire_idle();
    return e ? e : gpuhist_s3v_gl_failed(c);
}

int gpuhist_s3v_gl_swap(struct gpuhist_s3v_ctx *c)
{
    s3vContextPtr v = driver_of(c);
    int e;
    if (!v) return -EINVAL;
    if (!c->double_buffer) return gpuhist_s3v_gl_finish(c);
    e = flush_stream(c, 1);
    if (e) return e;
    e = gpuhist_s3v_wire_windowed() ? gpuhist_s3v_wire_idle() : gpuhist_s3v_wire_swap();
    /* the kernel's copy used the engine: the next stream restates everything (s3vSwapBuffers' own
     * restore_primitive = -1, and the context-owner change of s3vGetLock) */
    v->restore_primitive = -1;
    v->dirty = ~0u;
    return e ? e : v->transport_error;
}

void *gpuhist_s3v_gl_proc(const char *name)
{
    return name && name[0] == 'g' && name[1] == 'l' ? (void *)_glapi_get_proc_address(name) : NULL;
}

void gpuhist_s3v_gl_error(unsigned error)
{
    GET_CURRENT_CONTEXT(ctx);
    if (ctx) _mesa_error(ctx, error, "CiukiOS");
}

void gpuhist_s3v_gl_cost(struct gpuhist_s3v_ctx *c, struct gpuhist_s3v_cost *out)
{
    struct gpuhist_s3v_stats st;
    (void)c;
    gpuhist_s3v_wire_stats(&st);
    memset(out, 0, sizeof(*out));
    out->submissions = st.submits;
    out->command_bytes = st.submit_bytes;
    out->draws = st.submits;
    out->upload_bytes = st.upload_bytes;
    out->software_spans = st.cpu_planes;
}

void gpuhist_s3v_gl_rebound(void)
{
    s3vContextPtr v = driver_of(g.context);
    if (v) {
        v->restore_primitive = -1;
        v->dirty = ~0u;
    }
}
