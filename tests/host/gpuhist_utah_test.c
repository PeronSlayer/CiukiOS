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
#define WIDTH 640u
#define HEIGHT 480u
#define VRAM (4u << 20)
/* The partition is the display owner's (nv3_3d_plan), not a test choice: the unmodified
 * Utah texture heap, buffer and swap code run on exactly the layout the kernel binds. */
static struct nv3_3d_layout layout;
#define FRONT (layout.front)
#define BACK (layout.back)
#define DEPTH (layout.depth)
#define TEXTURE (layout.texture)
#define CACHE (layout.cache)
#define USABLE (layout.usable_bytes)

static unsigned char *vram;
static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++failures; } } while (0)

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

/* ---- the Riva 128 side ------------------------------------------------ */
static struct nv3_3d_binding binding;
static struct nv3_3d_state vstate;
static unsigned accepted_streams, accepted_pairs, rejected_streams, idle_calls;
static unsigned model_draws, blits;
static struct { int objects_ok; unsigned colour, depth; int have3d; unsigned dst2d, src2d; } chip;
static struct { uint32_t x_bits[16], y_bits[16], z_bits[16], argb[16]; } slot;
static uint32_t control_word;

static unsigned short *pix16(unsigned base, unsigned x, unsigned y)
{ return (unsigned short *)(vram + base + y * (WIDTH * 2u) + x * 2u); }

static float fbits(uint32_t u) { union { float f; uint32_t u; } b; b.u = u; return b.f; }

static void model_triangle(unsigned a, unsigned b2, unsigned c)
{
    unsigned idx[3] = {a, b2, c};
    float x[3], y[3], z[3];
    for (int i = 0; i < 3; ++i) {
        x[i] = fbits(slot.x_bits[idx[i]]); y[i] = fbits(slot.y_bits[idx[i]]); z[i] = fbits(slot.z_bits[idx[i]]);
    }
    float area = (x[1] - x[0]) * (y[2] - y[0]) - (y[1] - y[0]) * (x[2] - x[0]);
    if (area == 0.0f) return;
    int xmin = (int)floorf(fminf(x[0], fminf(x[1], x[2])));
    int xmax = (int)ceilf(fmaxf(x[0], fmaxf(x[1], x[2])));
    int ymin = (int)floorf(fminf(y[0], fminf(y[1], y[2])));
    int ymax = (int)ceilf(fmaxf(y[0], fmaxf(y[1], y[2])));
    if (xmin < 0) xmin = 0;
    if (ymin < 0) ymin = 0;
    if (xmax > (int)WIDTH) xmax = (int)WIDTH;
    if (ymax > (int)HEIGHT) ymax = (int)HEIGHT;
    unsigned zfunc = (control_word >> 16) & 0xf;
    for (int py = ymin; py < ymax; ++py)
        for (int px = xmin; px < xmax; ++px) {
            float cx = px + 0.5f, cy = py + 0.5f;
            float w0 = ((x[1] - cx) * (y[2] - cy) - (y[1] - cy) * (x[2] - cx)) / area;
            float w1 = ((x[2] - cx) * (y[0] - cy) - (y[2] - cy) * (x[0] - cx)) / area;
            float w2 = 1.0f - w0 - w1;
            if (w0 < 0 || w1 < 0 || w2 < 0) continue;
            float zz = w0 * z[0] + w1 * z[1] + w2 * z[2];
            unsigned zi = (unsigned)(zz * 65535.0f + 0.5f);
            unsigned short *zp = pix16(chip.depth, px, py);
            int pass = zfunc == 8 || zfunc == 0;
            if (zfunc == 2) pass = zi < *zp;
            if (zfunc == 4) pass = zi <= *zp;
            if (zfunc == 5) pass = zi > *zp;
            if (zfunc == 7) pass = zi >= *zp;
            if (!pass) continue;
            unsigned r = 0, g = 0, bl = 0;
            float comp[3] = {w0, w1, w2};
            for (int i = 0; i < 3; ++i) {
                uint32_t col = slot.argb[idx[i]];
                r += (unsigned)(comp[i] * ((col >> 16) & 255) + 0.5f);
                g += (unsigned)(comp[i] * ((col >> 8) & 255) + 0.5f);
                bl += (unsigned)(comp[i] * (col & 255) + 0.5f);
            }
            if (r > 255) r = 255;
            if (g > 255) g = 255;
            if (bl > 255) bl = 255;
            *pix16(chip.colour, px, py) = (unsigned short)(((r >> 3) << 10) | ((g >> 3) << 5) | (bl >> 3));
            if (!(control_word & 0x04000000u)) *zp = (unsigned short)zi;
            ++model_draws;
        }
}

/* Chip model: decodes the verified pairs exactly as the FIFO would. */
static void model_execute(const struct nv3_3d_pair *p, unsigned n)
{
    for (unsigned i = 0; i < n; ++i) {
        uint32_t off = p[i].offset, v = p[i].value;
        if (off == NV3_3D_SURFACE_OFFSET) {
            /* the object bound by the preceding SetObject picks the register */
            static uint32_t bound;
            (void)bound;
        }
        if (off == NV3_3D_SET_OBJECT && v == NV3_3D_OBJ_SURF3D_COLOUR) { chip.colour = p[i + 1].value; chip.have3d = 1; }
        if (off == NV3_3D_SET_OBJECT && v == NV3_3D_OBJ_SURF3D_DEPTH) chip.depth = p[i + 1].value;
        if (off == NV3_3D_SET_OBJECT && v == NV3_3D_OBJ_SURF2D_DST) chip.dst2d = p[i + 1].value;
        if (off == NV3_3D_SET_OBJECT && v == NV3_3D_OBJ_SURF2D_SRC) chip.src2d = p[i + 1].value;
        if (off == NV3_3D_BLT_SIZE) {
            unsigned sx = p[i - 2].value & 0xffff, sy = p[i - 2].value >> 16;
            unsigned dx = p[i - 1].value & 0xffff, dy = p[i - 1].value >> 16;
            unsigned w = v & 0xffff, h = v >> 16;
            for (unsigned y = 0; y < h; ++y)
                for (unsigned x = 0; x < w; ++x)
                    *pix16(chip.dst2d, dx + x, dy + y) = *pix16(chip.src2d, sx + x, sy + y);
            ++blits;
        }
        if (off == NV3_3D_STATE + 16) control_word = v;
        if (off >= NV3_3D_VERTEX && off < NV3_3D_VERTEX + 32 && off == NV3_3D_VERTEX) {
            unsigned sl = v & 0xf;
            slot.argb[sl] = p[i + 1].value;
            slot.x_bits[sl] = p[i + 2].value; slot.y_bits[sl] = p[i + 3].value;
            slot.z_bits[sl] = p[i + 4].value;
            if (v & 0xff0) model_triangle(v & 0xf, (v >> 4) & 0xf, (v >> 8) & 0xf);
        }
    }
}

static uint16_t io_read16(void *ctx, uint32_t o) { (void)ctx; (void)o; return 0x7ffc; }
static void io_write32(void *ctx, uint32_t o, uint32_t v) { (void)ctx; (void)o; (void)v; }
static uint64_t io_now(void *ctx) { static uint64_t t; (void)ctx; return t += 1; }
static int io_idle(void *ctx) { (void)ctx; ++idle_calls; return 0; }

static int submit(void *ctx, const struct ciuki_riva_pair *pairs, unsigned count)
{
    struct nv3_3d_pair copy[CIUKI_RIVA_CAPTURE_PAIRS];
    struct nv3_3d_io io = {0, io_read16, io_write32, io_now, io_idle};
    (void)ctx;
    if (getenv("UTAH_DUMP")) for (unsigned i = 0; i < count; ++i) printf("  %04x %08x\n", pairs[i].offset, pairs[i].value);
    for (unsigned i = 0; i < count; ++i) { copy[i].offset = pairs[i].offset; copy[i].value = pairs[i].value; }
    if (nv3_3d_verify(&binding, &vstate, copy, count)) { ++rejected_streams; return -22; }
    if (nv3_3d_execute(&io, copy, count, 1000)) return -16;
    model_execute(copy, count);
    ++accepted_streams;
    accepted_pairs += count;
    return 0;
}
static int idle(void *ctx) { (void)ctx; return 0; }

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
