/* SPDX-License-Identifier: MIT
 * CiukiOS (fx-gpuhist round 17): the module-private XFree86 3.3 server emulation around the
 * unmodified Utah-GLX GLX layer and nv driver; see riva_gl.h.
 *
 * What the 3.3 server provides and where it comes from here (every record is in the layout of the
 * pinned xc-headers, as the host harness tests/host/gpuhist_utah_test.c uses them):
 *   ScreenInfo/ScreenRec/DepthRec/VisualRec  one 15-bit TrueColor screen of the session's mode
 *                                            (the XFree86 nv driver's only 16-bit NV03 depth);
 *   WindowRec/WindowOptRec/ColormapRec       the full-screen drawable every context draws to: one
 *                                            clip rectangle, the whole screen (RivaSwapBuffers
 *                                            blits through that clip list); a context of a windowed
 *                                            session (round 20) has its own record, the drawable's
 *                                            box at the origin of the back plane (make_window);
 *   ClientRec, PixmapRec, GC                 inert records for the services the XSMesa layer asks
 *                                            for (scratch GCs, pixmaps); the nv path never draws
 *                                            through them;
 *   Xalloc/Xfree/ErrorF/FatalError/ids       malloc, free, nothing, a recorded flag, a counter.
 * Nothing here talks to the kernel: the hardware side of the glue (riva_glue.c) is attached
 * through the config the client library (riva_client.c) produced. */
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include "GL/gl.h"
#include "xsmesaP.h"
/* xsmesa1.c does the same: Xlib's GC and the server's GC share a name. */
#define GC XXGC
#include "gcstruct.h"
#include "windowstr.h"
#include "pixmapstr.h"
#include "scrnintstr.h"
#include "dixstruct.h"
#undef GC
#include "context.h"
#include "glx_symbols.h"
#include "glxvisual.h"
#include "riva_glx.h"
#include "riva_glue.h"
#include "riva_gl.h"
#include "riva_bufobj.h"

/* glx_symbols.h maps the server's service names onto glxsym; this file fills those very fields, so
 * it needs the plain names back. */
#undef AllocColor
#undef QueryColors
#undef ErrorF
#undef FatalError
#undef FlushAllOutput
#undef FreeScratchGC
#undef GetScratchGC
#undef DoChangeGC
#undef ValidateGC
#undef FakeClientID
#undef FindWindowWithOptional
#undef LocalClient
#undef WriteToClient
#undef Xalloc
#undef Xfree
#undef AddExtension
#undef StandardMinorOpcode
#undef AddResource
#undef CreateNewResourceType
#undef FreeResource
#undef LookupIDByClass
#undef LookupIDByType
#undef SecurityLookupIDByClass
#undef SecurityLookupIDByType
#undef screenInfo
#undef PixmapWidthPaddingInfo

#define E_BUSY (-16)
#define E_INVAL (-22)
#define E_NODEV (-19)
#define MAX_STENCIL 8u

static ScreenRec screen;
static VisualRec visual;
static WindowRec window;
static ScreenInfo sinfo;
static ExtensionEntry ext_entry;
static ClientRec client;
static DepthRec depth15;
static unsigned long visual_ids[1];
static PaddingInfo padding[33];
static WindowOptRec window_opt;
static ColormapRec colormap;
static GlxDriverSyms server;
static struct ciuki_riva_config config;
static struct ciuki_riva_attachment attachment;
static int live, fatal;

static pointer srv_lookup_id_by_type(XID id, RESTYPE t) { (void)id; (void)t; return &colormap; }
static void srv_error_f(char *fmt, ...) { (void)fmt; }
static void srv_fatal_error(char *fmt, ...) { (void)fmt; fatal = 1; }
static unsigned long *srv_xalloc(unsigned long n) { return calloc(1, n ? n : 1); }
static void srv_xfree(void *p) { free(p); }
static XID srv_fake_client_id(int c) { static XID id = 0x400000; (void)c; return ++id; }
static ExtensionEntry *srv_add_extension(char *n, int e, int er, int (*m)(), int (*s)(),
                                         void (*r)(ExtensionEntry *), unsigned short (*mo)(ClientPtr))
{ (void)n; (void)e; (void)er; (void)m; (void)s; (void)r; (void)mo; return &ext_entry; }
static RESTYPE srv_create_resource_type(DeleteType d) { static RESTYPE t = 0x80000000u; (void)d; return ++t; }
static Bool srv_add_resource(XID i, RESTYPE t, pointer v) { (void)i; (void)t; (void)v; return TRUE; }
/* The four GC operations the XSMesa layer calls (CopyArea, PolyFillRect, PolyPoint, PutImage). The
 * Mesa software fallbacks (a stencil test, stippling) draw the front buffer through them in a real
 * server's fb layer; here the window is the leased front plane, written through the glue's checked
 * pixel (ciuki_riva_pixel: the client library's RAM shadow, uploaded before the next stream), and a
 * pixmap is its own memory. GXcopy with the plane mask, as the 3.3 mfb/cfb ops do for these calls. */
static void gc_plot(DrawablePtr d, GCPtr g, int x, int y)
{
    unsigned short *word, mask = (unsigned short)g->planemask, fg = (unsigned short)g->fgPixel;
    if (d->type == DRAWABLE_WINDOW) {
        x += d->x; y += d->y;
        if (x < 0 || y < 0 || x >= (int)config.width || y >= (int)config.height) return;
        word = ciuki_riva_pixel(0, config.pitch_colour, x, y, 2);
    } else {
        PixmapPtr p = (PixmapPtr)d;
        if (x < 0 || y < 0 || x >= d->width || y >= d->height || d->depth < 8) return;
        word = (unsigned short *)((char *)p->devPrivate.ptr + (size_t)y * (unsigned)p->devKind) + x;
    }
    *word = (unsigned short)((*word & ~mask) | (fg & mask));
}
static void gc_poly_point(DrawablePtr d, GCPtr g, int mode, int n, DDXPointPtr pts)
{
    int i;
    (void)mode;
    for (i = 0; i < n; ++i) gc_plot(d, g, pts[i].x, pts[i].y);
}
static void gc_poly_fill_rect(DrawablePtr d, GCPtr g, int n, xRectangle *r)
{
    int i, x, y;
    for (i = 0; i < n; ++i)
        for (y = 0; y < r[i].height; ++y)
            for (x = 0; x < r[i].width; ++x) gc_plot(d, g, r[i].x + x, r[i].y + y);
}
/* Only XSMesaSwapBuffers' software copy reaches these two, and the nv driver replaces that swap. */
static void gc_put_image(DrawablePtr d, GCPtr g, int depth, int x, int y, int w, int h, int pad, int format, char *bits)
{ (void)d; (void)g; (void)depth; (void)x; (void)y; (void)w; (void)h; (void)pad; (void)format; (void)bits; }
static RegionPtr gc_copy_area(DrawablePtr s, DrawablePtr d, GCPtr g, int sx, int sy, int w, int h, int dx, int dy)
{ (void)s; (void)d; (void)g; (void)sx; (void)sy; (void)w; (void)h; (void)dx; (void)dy; return NULL; }
static GCOps gc_ops;

static GCPtr srv_get_scratch_gc(unsigned d, ScreenPtr s)
{
    GCPtr g = calloc(1, sizeof(struct _GC));
    (void)s;
    if (!g) return NULL;
    g->ops = &gc_ops;
    g->depth = (unsigned char)d;
    g->alu = GXcopy;
    g->planemask = ~0ul;
    return g;
}
static void srv_free_scratch_gc(GCPtr g) { free(g); }
/* ChangeGC for the three components XSMesa sets, one value per call. */
static int srv_do_change_gc(GCPtr g, BITS32 m, XID *v, int f)
{
    (void)f;
    if (m & GCForeground) g->fgPixel = *v;
    else if (m & GCPlaneMask) g->planemask = *v;
    else if (m & GCFunction) g->alu = (unsigned char)*v;
    return 0;
}
static void srv_validate_gc(DrawablePtr d, GCPtr g) { (void)d; (void)g; }
static int srv_local_client(ClientPtr c) { (void)c; return 1; }
static PixmapPtr srv_create_pixmap(ScreenPtr s, int w, int h, int d)
{
    PixmapPtr p = calloc(1, sizeof(PixmapRec));
    if (!p) return NULL;
    p->drawable.width = w; p->drawable.height = h; p->drawable.depth = d;
    p->drawable.pScreen = s; p->devKind = w * 2;
    p->devPrivate.ptr = calloc((size_t)w * h, 4);
    if (!p->devPrivate.ptr) { free(p); return NULL; }
    return p;
}
static Bool srv_destroy_pixmap(PixmapPtr p) { free(p->devPrivate.ptr); free(p); return TRUE; }

/* round 20: the server's window record of a window context (the drawable's own box). */
struct wnd {
    WindowRec rec;
    WindowOptRec opt;
};
struct ctx {
    struct ctx *next;
    XSMesaVisual v;
    XSMesaContext c;
    XSMesaBuffer b;
    struct wnd *w;                      /* NULL: the full-screen lease window */
};
static struct ctx *contexts;
static unsigned context_count;
static struct ctx *current;

static struct ctx *find(void *handle)
{
    struct ctx *x;
    for (x = contexts; x; x = x->next)
        if (x == handle) return x;
    return NULL;
}

/* The emulated server's records for a screen of width x height. */
static void build_server(const struct ciuki_riva_config *c)
{
    memset(&screen, 0, sizeof(screen));
    memset(&visual, 0, sizeof(visual));
    memset(&window, 0, sizeof(window));
    memset(&sinfo, 0, sizeof(sinfo));
    memset(&ext_entry, 0, sizeof(ext_entry));
    memset(&client, 0, sizeof(client));
    memset(&depth15, 0, sizeof(depth15));
    memset(padding, 0, sizeof(padding));
    memset(&window_opt, 0, sizeof(window_opt));
    memset(&colormap, 0, sizeof(colormap));
    memset(&server, 0, sizeof(server));
    gc_ops.PolyPoint = gc_poly_point; gc_ops.PolyFillRect = gc_poly_fill_rect;
    gc_ops.PutImage = gc_put_image; gc_ops.CopyArea = gc_copy_area;
    visual.vid = 0x21; visual.class = TrueColor; visual.bitsPerRGBValue = 5;
    visual.ColormapEntries = 32; visual.nplanes = 15;
    visual.redMask = 0x7c00; visual.greenMask = 0x03e0; visual.blueMask = 0x001f;
    visual.offsetRed = 10; visual.offsetGreen = 5; visual.offsetBlue = 0;
    visual_ids[0] = visual.vid;
    depth15.depth = 15; depth15.numVids = 1; depth15.vids = visual_ids;
    screen.width = c->width; screen.height = c->height; screen.rootDepth = 15; screen.numDepths = 1;
    screen.allowedDepths = &depth15; screen.visuals = &visual; screen.numVisuals = 1;
    screen.CreatePixmap = srv_create_pixmap; screen.DestroyPixmap = srv_destroy_pixmap;
    screen.rootVisual = visual.vid;
    sinfo.numScreens = 1; sinfo.screens[0] = &screen;
    window.drawable.x = 0; window.drawable.y = 0; window.drawable.width = c->width;
    window.drawable.height = c->height; window.drawable.depth = 15; window.drawable.pScreen = &screen;
    window.drawable.type = DRAWABLE_WINDOW;
    window.clipList.extents.x1 = 0; window.clipList.extents.y1 = 0;
    window.clipList.extents.x2 = (short)c->width; window.clipList.extents.y2 = (short)c->height;
    window.clipList.data = 0;
    /* 16 bit words, 32 bit scanline pad: what PixmapBytePad(w, 15) needs (depth 15, RGB 5-5-5). */
    padding[15].padRoundUp = 1; padding[15].padPixelsLog2 = 1; padding[15].padBytesLog2 = 2;
    padding[15].notPower2 = 0;
    window.optional = &window_opt; window_opt.colormap = 0x30;
    server.ErrorF = srv_error_f; server.FatalError = srv_fatal_error;
    server.Xalloc = srv_xalloc; server.Xfree = srv_xfree; server.FakeClientID = srv_fake_client_id;
    server.AddExtension = srv_add_extension; server.CreateNewResourceType = srv_create_resource_type;
    server.AddResource = srv_add_resource; server.GetScratchGC = srv_get_scratch_gc;
    server.FreeScratchGC = srv_free_scratch_gc; server.DoChangeGC = srv_do_change_gc;
    server.ValidateGC = srv_validate_gc; server.LocalClient = srv_local_client;
    server.screenInfo = &sinfo; server.LookupIDByType = srv_lookup_id_by_type;
    server.PixmapWidthPaddingInfo = &padding;
}

static struct wnd *make_window(unsigned width, unsigned height)
{
    struct wnd *w = calloc(1, sizeof(*w));
    if (!w) return NULL;
    w->rec.drawable.x = 0; w->rec.drawable.y = 0;
    w->rec.drawable.width = (unsigned short)width; w->rec.drawable.height = (unsigned short)height;
    w->rec.drawable.depth = 15; w->rec.drawable.pScreen = &screen;
    w->rec.drawable.type = DRAWABLE_WINDOW;
    w->rec.clipList.extents.x1 = 0; w->rec.clipList.extents.y1 = 0;
    w->rec.clipList.extents.x2 = (short)width; w->rec.clipList.extents.y2 = (short)height;
    w->rec.clipList.data = 0;
    w->rec.optional = &w->opt;
    w->opt.colormap = 0x30;
    return w;
}

int ciuki_utah_session_begin(const struct ciuki_riva_config *c)
{
    if (live) return E_BUSY;
    if (!c || !c->width || !c->height || c->width > 1600 || c->height > 1200) return E_INVAL;
    config = *c;
    fatal = 0;
    build_server(&config);
    attachment.config = &config;
    attachment.server = &server;
    if (!ciuki_riva_register(&attachment)) return E_INVAL;
    /* The unmodified selection: GlxExtensionInit -> chipset RIVA128 -> the nv driver hooks GLXProcs. */
    rivaGLXEnabled = 0;
    GlxExtensionInit();
    if (fatal || !rivaGLXEnabled || !GLXProcs.SwapBuffers || !GLXProcs.CreateVisual) return E_NODEV;
    live = 1;
    return 0;
}

void ciuki_utah_session_end(void)
{
    while (contexts) ciuki_utah_context_destroy(contexts);
    (void)ciuki_riva_flush();
    ciuki_riva_reset();
    live = 0;
}

unsigned ciuki_utah_contexts(void) { return context_count; }

int ciuki_utah_session_rebind(void)
{
    struct ctx *x;
    if (!live) return E_INVAL;
    ciuki_riva_reset();                 /* whatever was captured for the lost session is dropped */
    rivaContext.bufRender = 0;          /* riva_ctx.c RivaUpdateState03: the render surfaces are sent again */
    rivaReload3D = rivaSyncPix = 1;     /* the triangle object's state and the pixel sync, as riva_glx.c:938 */
    for (x = contexts; x; x = x->next)
        if (x->c && x->c->gl_ctx) x->c->gl_ctx->NewState = ~0u;   /* RivaUpdateState03 runs at the next draw */
    return 0;
}

void *ciuki_utah_context_create(const struct ciuki_utah_target *t, void *share)
{
    struct ctx *x, *s = NULL;
    if (!live || !t || t->alpha_bits || t->stencil_bits > MAX_STENCIL) return NULL;
    if (t->window) {
        /* a window of a windowed session. Round 22: single-buffered ones too: the layout's front plane is the window's picture
         * (riva_wire.c layout_of), so the front buffer is drawn and read there and the next present shows it */
        if (!config.windowed || !t->width || !t->height || t->width > config.width ||
            t->height > config.height) return NULL;
    } else if (config.windowed || t->width != config.width || t->height != config.height) return NULL;
    if (share && !(s = find(share))) return NULL;
    x = calloc(1, sizeof(*x));
    if (!x) return NULL;
    if (t->window && !(x->w = make_window(t->width, t->height))) { free(x); return NULL; }
    /* GLX visual of the server's screen as GLFinalizeVisuals (glxvisual.c) creates them: RGB, no alpha
     * buffer (nvInitVisuals), the XImage back buffer (RivaCreateImage reads and writes the leased
     * plane through the checked pixel), the hardware depth buffer, software stencil (nvInitVisuals:
     * "Don't really have stencil, but is faked in SW"). */
    x->v = GLXProcs.CreateVisual(&screen, &visual, GL_TRUE, GL_FALSE, t->double_buffer ? GL_TRUE : GL_FALSE,
                                 GL_TRUE, 16, (GLint)t->stencil_bits, 0, 0);
    x->c = x->v ? GLXProcs.CreateContext(x->v, s ? s->c : NULL) : NULL;
    x->b = x->c ? GLXProcs.CreateWindowBuffer(x->v, &client, x->w ? &x->w->rec : &window) : NULL;
    if (!x->b) goto fail;
    /* round 27 (lead decision 2): the NV03 has one texture engine; the nv driver programs ctx->Texture.Unit[0] only
     * (riva_ctx.c, riva_tex.c), so the core offers one unit, as later Mesa drivers of single-TMU chips set
     * ctx->Const.MaxTextureUnits in their context constructor (Mesa 6.5.3 mga_xmesa.c / i810context.c: from the
     * chip's texture units). Before the first make-current: nothing has read it yet. */
    x->c->gl_ctx->Const.MaxTextureUnits = 1;
    /* round 27: GL_ARB_vertex_buffer_object in client memory (riva_bufobj.c), registered before the extension
     * string is first built */
    if (ciuki_bufobj_context_create(x->c->gl_ctx)) {
        GLXProcs.DestroyBuffer(x->b);
        x->b = NULL;
        goto fail;
    }
    x->next = contexts;
    contexts = x;
    ++context_count;
    if (!ciuki_utah_make_current(x)) {
        ciuki_utah_context_destroy(x);
        return NULL;
    }
    return x;
fail:
    if (x->c) GLXProcs.DestroyContext(x->c);
    if (x->v) GLXProcs.DestroyVisual(x->v);
    free(x->w);
    free(x);
    return NULL;
}

void ciuki_utah_context_destroy(void *handle)
{
    struct ctx *x = find(handle), **link;
    if (!x) return;
    if (current == x) (void)ciuki_utah_make_current(NULL);
    for (link = &contexts; *link != x; link = &(*link)->next) {}
    *link = x->next;
    --context_count;
    ciuki_bufobj_context_destroy(x->c->gl_ctx);   /* round 27: its buffer-object references */
    /* the context first: it holds the buffer's Mesa framebuffer and the visual */
    GLXProcs.DestroyContext(x->c);
    GLXProcs.DestroyBuffer(x->b);
    GLXProcs.DestroyVisual(x->v);
    free(x->w);
    free(x);
}

int ciuki_utah_make_current(void *handle)
{
    struct ctx *x;
    if (!handle) {
        GLXProcs.BindBuffer(NULL, NULL);
        current = NULL;
        return 1;
    }
    x = find(handle);
    if (!x || !live) return 0;
    if (!GLXProcs.BindBuffer(x->c, x->b)) return 0;
    current = x;
    return 1;
}

int ciuki_utah_swap(void *handle)
{
    struct ctx *x = find(handle);
    GLcontext *gl;
    if (!x || !live) return E_INVAL;
    if (current != x && !ciuki_utah_make_current(x)) return E_INVAL;
    /* GLSwapBuffers (glxcmds.c): "make sure mesa flushes any open vertex buffers" */
    gl = gl_get_current_context();
    if (gl) FLUSH_VB(gl, "swapbuffers");
    if (x->w) return ciuki_utah_finish();   /* the kernel's PRESENT_WINDOW is the swap: the plane has to be complete */
    GLXProcs.SwapBuffers(x->b);
    return ciuki_riva_flush();
}

int ciuki_utah_finish(void)
{
    int e;
    GLcontext *gl = gl_get_current_context();
    if (!live) return E_INVAL;
    if (gl) FLUSH_VB(gl, "finish");
    e = ciuki_riva_flush();
    if (!e && config.transport.idle) e = config.transport.idle(config.transport.ctx);
    return e;
}

void ciuki_utah_error(unsigned error)
{
    GLcontext *gl = gl_get_current_context();
    if (gl) gl_error(gl, (GLenum)error, "CiukiOS device control");
}
