/* SPDX-License-Identifier: MIT
 * Host harness for the whole Utah-GLX NV03 driver (sdk/utah-historical).
 * It plays the XFree86 3.3 server (the pinned xc-headers layouts) around the
 * UNMODIFIED GlxExtensionInit/GLXProcs/nv path, renders through Mesa 3.2 and
 * the nv units, and takes the copied capture through the kernel verifier
 * (nv3_3d_verify), the executor (nv3_3d_exec) and an independent chip model
 * up to a rendered triangle. The upstream software path is a diagnostic.
 * The chip model is CiukiOS-written from the object layouts of riva_hw.h and
 * the command usage of riva_prim.c; it is not NVIDIA documentation. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <assert.h>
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
#include "glx_symbols.h"
#include "glxvisual.h"
#include "riva_glx.h"
#include "riva_glue.h"
#include "../../src/kernel/drivers/video/riva128/nv3_3d_verify.h"
#include "../../src/kernel/drivers/video/riva128/nv3_3d_exec.h"
#include "../../src/kernel/drivers/video/riva128/nv3_3d_owner.h"

/* glx_symbols.h maps the server's service names onto glxsym; the harness
 * fills those very fields, so it needs the plain names back. */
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
#include "riva_chip_model.h"

/* ---- the fake XFree86 3.3 server ------------------------------------- */
static ScreenRec screen;
static VisualRec visual;
static WindowRec window;
static ScreenInfo sinfo;
static ExtensionEntry ext_entry;
static ClientRec client;
static DepthRec depth16;
static unsigned long visual_ids[1];

static PaddingInfo padding[33];
static WindowOptRec window_opt;
static ColormapRec colormap;
static pointer fake_LookupIDByType(XID id, RESTYPE t) { (void)id; (void)t; return &colormap; }
static void fake_ErrorF(char *fmt, ...) { (void)fmt; }
static void fake_FatalError(char *fmt, ...) { (void)fmt; abort(); }
static unsigned long *fake_Xalloc(unsigned long n) { return calloc(1, n ? n : 1); }
static void fake_Xfree(void *p) { free(p); }
static XID fake_FakeClientID(int c) { static XID id = 0x400000; (void)c; return ++id; }
static ExtensionEntry *fake_AddExtension(char *n, int e, int er, int (*m)(), int (*s)(),
                                         void (*r)(ExtensionEntry *), unsigned short (*mo)(ClientPtr))
{ (void)n; (void)e; (void)er; (void)m; (void)s; (void)r; (void)mo; return &ext_entry; }
static RESTYPE fake_CreateNewResourceType(DeleteType d) { static RESTYPE t = 0x80000000u; (void)d; return ++t; }
static Bool fake_AddResource(XID i, RESTYPE t, pointer v) { (void)i; (void)t; (void)v; return TRUE; }
static GCPtr fake_GetScratchGC(unsigned d, ScreenPtr s) { GCPtr g = calloc(1, sizeof(struct _GC)); (void)d; (void)s; return g; }
static void fake_FreeScratchGC(GCPtr g) { free(g); }
static int fake_DoChangeGC(GCPtr g, BITS32 m, XID *v, int f) { (void)g; (void)m; (void)v; (void)f; return 0; }
static void fake_ValidateGC(DrawablePtr d, GCPtr g) { (void)d; (void)g; }
static int fake_LocalClient(ClientPtr c) { (void)c; return 1; }
static PixmapPtr fake_CreatePixmap(ScreenPtr s, int w, int h, int d)
{
    PixmapPtr p = calloc(1, sizeof(PixmapRec));
    p->drawable.width = w; p->drawable.height = h; p->drawable.depth = d;
    p->drawable.pScreen = s; p->devKind = w * 2;
    p->devPrivate.ptr = calloc((size_t)w * h, 4);
    return p;
}
static Bool fake_DestroyPixmap(PixmapPtr p) { free(p->devPrivate.ptr); free(p); return TRUE; }

static struct ciuki_riva_config config = {
    .bpp = 15, .width = WIDTH, .height = HEIGHT,
    .pitch_colour = WIDTH * 2, .pitch_depth = WIDTH * 2,
};
static GlxDriverSyms server;
static struct ciuki_riva_attachment attachment;

static void bring_up(void)
{
    CHECK(nv3_3d_plan(WIDTH, HEIGHT, 15, WIDTH * 2, 0, VRAM, &layout) == 0);
    struct nv3_3d_client_view view;
    nv3_3d_client_view(&layout, &view);
    config.ram_kbytes = view.ram_kbytes;
    config.linear_size = view.linear_size;
    for (unsigned i = 0; i < 5; ++i) config.buffer_offset[i] = view.buffer_offset[i];
    config.pitch_colour = view.pitch_colour;
    config.pitch_depth = view.pitch_depth;
    vram = calloc(1, VRAM);
    config.linear_base = vram;
    config.transport.submit = submit;
    config.transport.idle = idle;
    binding = (struct nv3_3d_binding){.owner = 1, .generation = 1, .width = WIDTH, .height = HEIGHT,
        .bpp = 15, .ram_bytes = USABLE, .front = {FRONT, WIDTH * 2}, .back = {BACK, WIDTH * 2},
        .depth = {DEPTH, WIDTH * 2}, .texture_offset = TEXTURE, .texture_bytes = layout.texture_bytes};
    memset(&vstate, 0, sizeof(vstate));
    visual.vid = 0x21; visual.class = TrueColor; visual.bitsPerRGBValue = 5;
    visual.ColormapEntries = 32; visual.nplanes = 15;
    visual.redMask = 0x7c00; visual.greenMask = 0x03e0; visual.blueMask = 0x001f;
    visual.offsetRed = 10; visual.offsetGreen = 5; visual.offsetBlue = 0;
    visual_ids[0] = visual.vid;
    depth16.depth = 15; depth16.numVids = 1; depth16.vids = visual_ids;
    screen.width = WIDTH; screen.height = HEIGHT; screen.rootDepth = 15; screen.numDepths = 1;
    screen.allowedDepths = &depth16; screen.visuals = &visual; screen.numVisuals = 1;
    screen.CreatePixmap = fake_CreatePixmap; screen.DestroyPixmap = fake_DestroyPixmap;
    screen.rootVisual = visual.vid;
    sinfo.numScreens = 1; sinfo.screens[0] = &screen;
    window.drawable.x = 0; window.drawable.y = 0; window.drawable.width = WIDTH;
    window.drawable.height = HEIGHT; window.drawable.depth = 15; window.drawable.pScreen = &screen;
    window.drawable.type = DRAWABLE_WINDOW;
    window.clipList.extents.x1 = 0; window.clipList.extents.y1 = 0;
    window.clipList.extents.x2 = WIDTH; window.clipList.extents.y2 = HEIGHT;
    window.clipList.data = 0;
    /* 16 bit words, 32 bit scanline pad: what PixmapBytePad(w, 15) needs
     * (depth 15, RGB 5-5-5: the XFree86 nv driver's only 16-bit NV03 depth). */
    padding[15].padRoundUp = 1; padding[15].padPixelsLog2 = 1; padding[15].padBytesLog2 = 2;
    padding[15].notPower2 = 0;
    window.optional = &window_opt; window_opt.colormap = 0x30;
    memset(&server, 0, sizeof(server));
    server.ErrorF = fake_ErrorF; server.FatalError = fake_FatalError;
    server.Xalloc = fake_Xalloc; server.Xfree = fake_Xfree; server.FakeClientID = fake_FakeClientID;
    server.AddExtension = fake_AddExtension; server.CreateNewResourceType = fake_CreateNewResourceType;
    server.AddResource = fake_AddResource; server.GetScratchGC = fake_GetScratchGC;
    server.FreeScratchGC = fake_FreeScratchGC; server.DoChangeGC = fake_DoChangeGC;
    server.ValidateGC = fake_ValidateGC; server.LocalClient = fake_LocalClient;
    server.screenInfo = &sinfo; server.LookupIDByType = fake_LookupIDByType;
    server.PixmapWidthPaddingInfo = &padding;
    attachment.config = &config; attachment.server = &server;
    CHECK(ciuki_riva_register(&attachment));
}

extern void GlxExtensionInit(void);

static void draw_triangle(void)
{
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glDisable(GL_DEPTH_TEST);
    glShadeModel(GL_SMOOTH);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0.0, WIDTH, 0.0, HEIGHT, -1.0, 1.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glBegin(GL_TRIANGLES);
    glColor3f(1.0f, 0.0f, 0.0f); glVertex3f(100.0f, 100.0f, 0.0f);
    glColor3f(0.0f, 1.0f, 0.0f); glVertex3f(400.0f, 120.0f, 0.0f);
    glColor3f(0.0f, 0.0f, 1.0f); glVertex3f(200.0f, 380.0f, 0.0f);
    glEnd();
    glFinish();
}

/* More of the driver's own command shapes: depth test, 64x64 and 256x256
 * textures in two formats, mipmap chain, fog, blending, scissor, lines and
 * points. Every stream the driver emits must pass the verifier. */
static void draw_features(void)
{
    static unsigned char texels[256 * 256 * 4];
    for (unsigned i = 0; i < sizeof(texels); ++i) texels[i] = (unsigned char)(i * 37u + (i >> 8));
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glBegin(GL_TRIANGLES);
    glColor3f(1, 1, 0); glVertex3f(50, 50, -0.5f); glVertex3f(300, 60, -0.5f); glVertex3f(150, 300, -0.5f);
    glColor3f(0, 1, 1); glVertex3f(80, 80, 0.2f); glVertex3f(350, 90, 0.2f); glVertex3f(200, 330, 0.2f);
    glEnd();
    glEnable(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 64, 64, 0, GL_RGB, GL_UNSIGNED_BYTE, texels);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glBegin(GL_QUADS);
    glColor3f(1, 1, 1);
    glTexCoord2f(0, 0); glVertex3f(400, 100, 0.1f);
    glTexCoord2f(1, 0); glVertex3f(600, 100, 0.1f);
    glTexCoord2f(1, 1); glVertex3f(600, 300, 0.1f);
    glTexCoord2f(0, 1); glVertex3f(400, 300, 0.1f);
    glEnd();
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 256, 256, 0, GL_RGBA, GL_UNSIGNED_BYTE, texels);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glBegin(GL_TRIANGLES);
    glColor4f(1, 1, 1, 0.5f);
    glTexCoord2f(0, 0); glVertex3f(20, 340, 0.3f);
    glTexCoord2f(1, 0); glVertex3f(220, 340, 0.3f);
    glTexCoord2f(0.5f, 1); glVertex3f(120, 460, 0.3f);
    glEnd();
    glDisable(GL_TEXTURE_2D);
    glDisable(GL_BLEND);
    glEnable(GL_FOG);
    glFogf(GL_FOG_START, 0.0f); glFogf(GL_FOG_END, 1.0f);
    glEnable(GL_SCISSOR_TEST);
    glScissor(300, 20, 200, 200);
    glBegin(GL_LINES);
    glColor3f(1, 0, 1); glVertex3f(10, 10, 0.1f); glVertex3f(630, 470, 0.1f);
    glVertex3f(10, 470, 0.1f); glVertex3f(630, 10, 0.1f);
    glEnd();
    glPointSize(5.0f);
    glBegin(GL_POINTS);
    glVertex3f(320, 240, 0.1f); glVertex3f(1000, 1000, 0.1f);
    glEnd();
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_FOG);
    glFinish();
}

static unsigned coverage16(const unsigned char *base, unsigned pitch)
{
    unsigned n = 0;
    for (unsigned y = 0; y < HEIGHT; ++y)
        for (unsigned x = 0; x < WIDTH; ++x)
            n += ((const unsigned short *)(base + (size_t)y * pitch))[x] != 0;
    return n;
}

/* The upstream Mesa 3.2 software path (XSMesa XImage back buffer) renders the
 * same scene; the comparison is a diagnostic, not a gate. */
/* The diagnostic's software context, destroyed (upstream xsmesa1.c XSMesaDestroyContext) once the
 * hardware context is current again, so the run ends without an unreachable Mesa 3.2 context. */
static XSMesaContext soft_context;
static void software_diagnostic(const unsigned char *hardware_back)
{
    GLX_PROCS saved = GLXProcs;
    XSMesaVisual v;
    XSMesaContext c;
    XSMesaBuffer b;
    /* glxmesa.c's own software defaults, in place of the nv overrides. */
    GLXProcs.CreateImage = GLXCreateImage;
    GLXProcs.DestroyImage = GLXDestroyImage;
    GLXProcs.GetPixel = GLXGetPixel;
    GLXProcs.PutPixel = GLXPutPixel;
    GLXProcs.GetDepth = GLXGetDepth;
    GLXProcs.PutDepth = GLXPutDepth;
    GLXProcs.CreateDepthBuffer = GLXCreateDepthBuffer;
    v = XSMesaCreateVisual(&screen, &visual, GL_TRUE, GL_FALSE, GL_TRUE, GL_TRUE, 16, 0, 0, 0);
    c = v ? XSMesaCreateContext(v, NULL) : NULL;
    soft_context = c;
    b = v ? XSMesaCreateWindowBuffer(v, &client, &window) : NULL;
    if (!(v && c && b && b->backimage && XSMesaBindBuffer(c, b))) {
        GLXProcs = saved;
        printf("software diagnostic: unavailable\n");
        return;
    }
    XSMesaMakeCurrent(c);
    draw_triangle();
    GLXProcs = saved;
    {
        const unsigned char *soft = (const unsigned char *)b->backimage->data;
        unsigned pitch = (unsigned)b->backimage->bytes_per_line, only_hw = 0, only_sw = 0, both = 0;
        unsigned long long diff = 0;
        /* The software clear colour comes from XSMesa's GC-based pixel (fake
         * server), so the background is taken from the corner pixel. */
        const unsigned short bg = ((const unsigned short *)soft)[0];
        for (unsigned y = 0; y < HEIGHT; ++y)
            for (unsigned x = 0; x < WIDTH; ++x) {
                unsigned short h = ((const unsigned short *)(hardware_back + (size_t)y * WIDTH * 2u))[x];
                unsigned short w = ((const unsigned short *)(soft + (size_t)y * pitch))[x];
                if (h && w == bg) ++only_hw;
                else if (!h && w != bg) ++only_sw;
                else if (h && w != bg) {
                    ++both;
                    diff += (unsigned)abs((int)((h >> 10) & 31) * 8 - (int)((w >> 10) & 31) * 8) +
                            (unsigned)abs((int)((h >> 5) & 31) * 8 - (int)((w >> 5) & 31) * 8) +
                            (unsigned)abs((int)(h & 31) * 8 - (int)(w & 31) * 8);
                }
            }
        printf("software diagnostic: shared %u, hardware-only %u, software-only %u, mean channel error %.2f\n",
               both, only_hw, only_sw, both ? (double)diff / (3.0 * both) : 0.0);
    }
}

int main(void)
{
    bring_up();
    GlxExtensionInit();
    /* The unmodified server selection picked the nv driver for chipset RIVA128. */
    CHECK(GLXProcs.SwapBuffers != NULL);
    printf("riva glx enabled: %d\n", rivaGLXEnabled);
    CHECK(rivaGLXEnabled);
    if (rivaGLXEnabled) {
        XSMesaVisual v = GLXProcs.CreateVisual(&screen, &visual, GL_TRUE, GL_FALSE, GL_TRUE, GL_FALSE, 16, 0, 0, 0);
        XSMesaContext c = v ? GLXProcs.CreateContext(v, NULL) : NULL;
        XSMesaBuffer b = v ? GLXProcs.CreateWindowBuffer(v, &client, &window) : NULL;
        CHECK(v && c && b);
        if (v && c && b) {
            CHECK(GLXProcs.BindBuffer(c, b));
            draw_triangle();
            ciuki_riva_flush();
            printf("streams %u pairs %u rejected %u model draws %u\n", accepted_streams, accepted_pairs,
                   rejected_streams, model_draws);
            CHECK(accepted_streams == 1 && rejected_streams == 0 && !ciuki_riva_capture_error());
            /* Independent geometry: the triangle covers 41000 pixels (shoelace). */
            {
                unsigned covered = coverage16(vram + BACK, WIDTH * 2u);
                printf("model coverage %u (analytic 41000)\n", covered);
                CHECK(covered > 41000u - 800u && covered < 41000u + 800u);
            }
            software_diagnostic(vram + BACK);
            {
                unsigned before = accepted_streams;
                CHECK(GLXProcs.BindBuffer(c, b)); /* the diagnostic made its software context current */
                if (soft_context) { XSMesaDestroyContext(soft_context); soft_context = NULL; }
                draw_features();
                ciuki_riva_flush();
                printf("feature scene: %u stream(s), %u pairs total, rejected %u, capture error %d\n",
                       accepted_streams - before, accepted_pairs, rejected_streams, ciuki_riva_capture_error());
                CHECK(accepted_streams > before && rejected_streams == 0 && !ciuki_riva_capture_error());
            }
            /* The original swap: SetSurfaces2D(front, back), screen-to-screen
             * copy through the window clip, then the surfaces are restored. */
            GLXProcs.SwapBuffers(b);
            ciuki_riva_flush();
            CHECK(!ciuki_riva_capture_error() && rejected_streams == 0 && blits >= 1);
            CHECK(memcmp(vram + FRONT, vram + BACK, WIDTH * HEIGHT * 2u) == 0);
            printf("swap: %u blit(s), streams %u, rejected %u\n", blits, accepted_streams, rejected_streams);
        }
    }
    return failures ? 1 : 0;
}
