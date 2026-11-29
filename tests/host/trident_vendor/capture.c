/* CiukiOS host harness: drive a Trident Blade Windows 2000 OpenGL ICD
 * (tridicdp.dll: Blade 3D family; tridicdf.dll: Blade XP family) as
 * opengl32.dll would and record every command buffer it hands to the
 * display driver through ExtEscape (fx-tridentxp round 2; structure of the
 * fx-i740 harness).
 *
 *   tridcapture <vendor-dir> <icd.dll> <out.txt> <scene>[,<scene>...] [-v] [-size=WxH] [-bpp=16|32] [-z=16|24|32]
 *
 * The output is a text record: "note" lines (DirectDraw events), "esc"
 * lines (each escape and its first input dwords) and "buf" blocks (dword
 * count, dwords).  It contains no vendor code; it is the command stream the
 * driver produced for the scene.  At most 1 Mi dwords are kept per run.
 */
#define _GNU_SOURCE
#include "capture.h"

#include <signal.h>
#include <sys/mman.h>
#include <sys/personality.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ucontext.h>
#include <unistd.h>

typedef uint32_t DWORD;
typedef int BOOL;
typedef float GLfloat;
typedef double GLdouble;
typedef unsigned int GLenum;
typedef int GLint;
typedef unsigned int GLuint;
typedef int GLsizei;
typedef unsigned int GLbitfield;
typedef unsigned char GLubyte;

static FILE *out;
static int width = 64, height = 64;
static int chosen_format = 1;
static int depth_bits = 16, colour_bits = 16;
static long words_left = 1L << 20;     /* output bound: dwords kept per run */

int capture_width(void) { return width; }
int capture_height(void) { return height; }
int capture_pixel_format(void) { return chosen_format; }

void capture_note(const char *kind, const char *text)
{
    if (out) fprintf(out, "note %s %s\n", kind, text);
}

/* GDI DescribePixelFormat answers as the display driver would: format 1 is
 * the accelerated double-buffered RGBA format of the current mode with a
 * Z buffer (PIXELFORMATDESCRIPTOR, 40 bytes). */
int capture_describe_pixel_format(void *dc, int i, uint32_t n, void *pfd)
{
    (void)dc;
    if (!pfd || i < 1 || i > 1) return 1;
    uint8_t p[40];
    memset(p, 0, sizeof p);
    uint16_t sz = 40, ver = 1;
    memcpy(p, &sz, 2); memcpy(p + 2, &ver, 2);
    uint32_t flags = 0x4 | 0x20 | 0x1 | 0x1000 /* DRAW_TO_WINDOW|SUPPORT_OPENGL|DOUBLEBUFFER|SWAP_EXCHANGE */;
    memcpy(p + 4, &flags, 4);
    p[8] = 0; /* PFD_TYPE_RGBA */
    p[9] = (uint8_t)colour_bits;
    if (colour_bits == 16) { p[10] = 5; p[11] = 11; p[12] = 6; p[13] = 5; p[14] = 5; p[15] = 0; }
    else { p[10] = 8; p[11] = 16; p[12] = 8; p[13] = 8; p[14] = 8; p[15] = 0; p[16] = 8; p[17] = 24; }
    p[23] = (uint8_t)depth_bits;
    p[24] = 0;
    memcpy(pfd, p, n < 40 ? n : 40);
    return 1;
}

/* Escape 0x1100 of the Trident display driver: the ICD's only path to the
 * engine.  Sub-commands as the ICD builds them (static analysis, see
 * docs/design/trident-blade-3d-commands.md): 7 open, 8 close, 3 dispatch a
 * command buffer, 9 wait for idle.  The dispatch record carries the buffer
 * address at +0x14; the dword after the 64 KiB buffer holds its end. */
static int buffer_serial, escape_serial;
#define DMA_BYTES (512u << 10)
#define DMA_BUS 0x40000000u
static uint8_t *dma_area;
static uint32_t context_handle = 0x00c1d000u;
int capture_escape(int code, int in_size, const void *in, int out_size, void *outp)
{
    const uint32_t *w = in;
    uint32_t sub = (in && in_size >= 4) ? w[0] : 0xffffffffu;
    if (out) {
        fprintf(out, "esc %d code=%#x in=%d out=%d sub=%u", escape_serial++, code, in_size, out_size, sub);
        for (int i = 0; in && i < in_size / 4 && i < 16; i++) fprintf(out, " %08x", w[i]);
        fputc('\n', out);
    }
    if (code != 0x1100 || !in || in_size < 4) return 0;
    if (outp && out_size > 0) memset(outp, 0, (size_t)out_size);
    switch (sub) {
    case 7: /* open: a context handle */
        if (outp && out_size >= 4) memcpy(outp, &context_handle, 4);
        return 1;
    case 3: {
        if (in_size < 0x1c) return -1;
        const uint32_t *buf = (const uint32_t *)(uintptr_t)w[5];
        uint32_t end = buf[0x10000 / 4];
        uint32_t count = (end - w[5]) / 4;
        if (end < w[5] || count > 0x4000) { capture_note("error", "dispatch buffer end out of range"); return -1; }
        if (out) {
            uint32_t keep = count;
            if ((long)keep > words_left) keep = (uint32_t)(words_left > 0 ? words_left : 0);
            words_left -= keep;
            fprintf(out, "buf %d ctx=%08x flags=%08x %u%s\n", buffer_serial++, w[4], w[6], count, keep < count ? " truncated" : "");
            for (uint32_t i = 0; i < keep; i++) fprintf(out, "%08x%c", buf[i], (i % 8 == 7 || i + 1 == keep) ? '\n' : ' ');
            fflush(out);
        }
        return 1;
    }
    case 9: case 8: return 1;
    case 12: { /* XP: map the driver's command DMA area into the process
                * (tridxp.dll 0x869d8, miniport IOCTL 0x232444).  Reply: +8
                * bus base, +0x10 linear base, +0x20 bytes (two halves). */
        if (getenv("TRID_NO_DMA") || !outp || out_size < 40) return -1;
        if (!dma_area) dma_area = mmap(NULL, DMA_BYTES, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
        if (dma_area == MAP_FAILED) { dma_area = NULL; return -1; }
        uint32_t *o = outp;
        o[2] = DMA_BUS; o[3] = 0;
        o[4] = (uint32_t)(uintptr_t)dma_area;
        o[8] = DMA_BYTES;
        return 1;
    }
    case 17: { /* XP: kick the DMA engine on [start, write) (tridxp.dll 0x86510) */
        if (in_size < 0x28) return -1;
        uint32_t wr = w[5], st = w[6], bus = w[8];
        uint32_t lin = (uint32_t)(uintptr_t)dma_area;
        if (!dma_area || st < lin || wr < st || wr > lin + DMA_BYTES) { capture_note("error", "dma kick out of range"); return -1; }
        uint32_t count = (wr - st) / 4;
        const uint32_t *buf = (const uint32_t *)(uintptr_t)st;
        if (out) {
            uint32_t keep = count;
            if ((long)keep > words_left) keep = (uint32_t)(words_left > 0 ? words_left : 0);
            words_left -= keep;
            fprintf(out, "dma %d bus=%08x start=+%x flags=%08x %u%s\n", buffer_serial++, bus, st - lin, w[9], count, keep < count ? " truncated" : "");
            for (uint32_t i = 0; i < keep; i++) fprintf(out, "%08x%c", buf[i], (i % 8 == 7 || i + 1 == keep) ? '\n' : ' ');
            fflush(out);
        }
        return 1;
    }
    default: return 1;
    }
}

/* ------------------------------------------------------------------ */
static struct pe_image *icd;

typedef BOOL (W32 *drv_validate)(DWORD);
typedef DWORD (W32 *drv_create)(void *);
typedef void *(W32 *drv_set)(void *, DWORD, void *);
typedef BOOL (W32 *drv_release)(DWORD);
typedef BOOL (W32 *drv_delete)(DWORD);
typedef BOOL (W32 *drv_swap)(void *);
typedef void *(W32 *drv_getproc)(const char *);

static void **dispatch;
static void W32 set_proc_table(void *table) { (void)table; }

#define GLF(off, type) ((type)dispatch[off])
typedef void (W32 *pf_v)(void);
typedef void (W32 *pf_e)(GLenum);
typedef void (W32 *pf_ee)(GLenum, GLenum);
typedef void (W32 *pf_eef)(GLenum, GLenum, GLfloat);
typedef void (W32 *pf_eei)(GLenum, GLenum, GLint);
typedef void (W32 *pf_ef)(GLenum, GLfloat);
typedef void (W32 *pf_ei)(GLenum, GLint);
typedef void (W32 *pf_eu)(GLenum, GLuint);
typedef void (W32 *pf_b)(GLbitfield);
typedef void (W32 *pf_f)(GLfloat);
typedef void (W32 *pf_d)(GLdouble);
typedef void (W32 *pf_ff)(GLfloat, GLfloat);
typedef void (W32 *pf_fff)(GLfloat, GLfloat, GLfloat);
typedef void (W32 *pf_ffff)(GLfloat, GLfloat, GLfloat, GLfloat);
typedef void (W32 *pf_iiii)(GLint, GLint, GLsizei, GLsizei);
typedef void (W32 *pf_dddddd)(GLdouble, GLdouble, GLdouble, GLdouble, GLdouble, GLdouble);
typedef void (W32 *pf_gen)(GLsizei, GLuint *);
typedef void (W32 *pf_teximage)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *);
typedef void (W32 *pf_ubyte4)(GLubyte, GLubyte, GLubyte, GLubyte);
typedef void (W32 *pf_mask4)(GLubyte, GLubyte, GLubyte, GLubyte);
typedef void (W32 *pf_stipple)(const GLubyte *);
typedef void (W32 *pf_linestipple)(GLint, unsigned short);
typedef void (W32 *pf_readpixels)(GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void *);

/* GLCLTPROCTABLE offsets (OpenGL 1.1 order, as Mesa 6.5.3 glapioffsets.h) */
enum {
    o_Begin = 7, o_Color3f = 13, o_Color4f = 29, o_Color4ub = 35, o_End = 43, o_Normal3f = 56, o_TexCoord2f = 104,
    o_Vertex2f = 128, o_Vertex3f = 136, o_Vertex4f = 144, o_CullFace = 152, o_Fogf = 153, o_Fogfv = 154,
    o_Fogi = 155, o_Hint = 158, o_LineStipple = 167, o_LineWidth = 168, o_PointSize = 173, o_PolygonMode = 174,
    o_PolygonStipple = 175, o_Scissor = 176, o_ShadeModel = 177, o_TexParameteri = 180, o_TexImage2D = 183,
    o_TexEnvfv = 185, o_TexEnvi = 186, o_DrawBuffer = 202, o_Clear = 203, o_ClearColor = 206, o_ClearDepth = 208,
    o_ColorMask = 210, o_DepthMask = 211, o_Disable = 214, o_Enable = 215, o_Finish = 216, o_Flush = 217,
    o_AlphaFunc = 240, o_BlendFunc = 241, o_DepthFunc = 245, o_PixelStorei = 250, o_ReadPixels = 256,
    o_Frustum = 289, o_LoadIdentity = 290, o_MatrixMode = 293, o_Ortho = 296, o_Viewport = 305,
    o_BindTexture = 307, o_DeleteTextures = 327, o_GenTextures = 328,
    o_GetError = 261, o_GetString = 275, o_GetTexParameteriv = 283   /* round 7 */
};

#define GL_TRIANGLES 4
#define GL_LINES 1
#define GL_POINTS 0
#define GL_QUADS 7
#define GL_TRIANGLE_STRIP 5
#define GL_COLOR_BUFFER_BIT 0x4000
#define GL_DEPTH_BUFFER_BIT 0x100
#define GL_DEPTH_TEST 0x0B71
#define GL_BLEND 0x0BE2
#define GL_ALPHA_TEST 0x0BC0
#define GL_FOG 0x0B60
#define GL_CULL_FACE 0x0B44
#define GL_TEXTURE_2D 0x0DE1
#define GL_DITHER 0x0BD0
#define GL_SCISSOR_TEST 0x0C11
#define GL_LINE_STIPPLE 0x0B24
#define GL_POLYGON_STIPPLE 0x0B42
#define GL_SRC_ALPHA 0x0302
#define GL_ONE_MINUS_SRC_ALPHA 0x0303
#define GL_ONE 1
#define GL_ZERO 0
#define GL_LESS 0x0201
#define GL_LEQUAL 0x0203
#define GL_GREATER 0x0204
#define GL_ALWAYS 0x0207
#define GL_FLAT 0x1D00
#define GL_SMOOTH 0x1D01
#define GL_FOG_MODE 0x0B65
#define GL_FOG_DENSITY 0x0B62
#define GL_FOG_START 0x0B63
#define GL_FOG_END 0x0B64
#define GL_FOG_COLOR 0x0B66
#define GL_LINEAR 0x2601
#define GL_NEAREST 0x2600
#define GL_LINEAR_MIPMAP_LINEAR 0x2703
#define GL_EXP 0x0800
#define GL_TEXTURE_MAG_FILTER 0x2800
#define GL_TEXTURE_MIN_FILTER 0x2801
#define GL_TEXTURE_WRAP_S 0x2802
#define GL_TEXTURE_WRAP_T 0x2803
#define GL_REPEAT 0x2901
#define GL_CLAMP 0x2900
#define GL_RGB 0x1907
#define GL_RGBA 0x1908
#define GL_UNSIGNED_BYTE 0x1401
#define GL_TEXTURE_ENV 0x2300
#define GL_TEXTURE_ENV_MODE 0x2200
#define GL_MODULATE 0x2100
#define GL_DECAL 0x2101
#define GL_REPLACE 0x1E01
#define GL_BACK 0x0405
#define GL_FRONT 0x0404
#define GL_PROJECTION 0x1701
#define GL_MODELVIEW 0x1700
#define GL_GEQUAL 0x0206
#define GL_FILL 0x1B02
#define GL_LINE 0x1B01
#define GL_FRONT_AND_BACK 0x0408

static void glcall_begin(const char *scene) { capture_note("scene", scene); }

static void ortho_setup(void)
{
    GLF(o_Viewport, pf_iiii)(0, 0, width, height);
    GLF(o_MatrixMode, pf_e)(GL_PROJECTION);
    GLF(o_LoadIdentity, pf_v)();
    GLF(o_Ortho, pf_dddddd)(0, width, 0, height, -1, 1);
    GLF(o_MatrixMode, pf_e)(GL_MODELVIEW);
    GLF(o_LoadIdentity, pf_v)();
}

static void tri(float z0, float z1, float z2)
{
    GLF(o_Begin, pf_e)(GL_TRIANGLES);
    GLF(o_Color3f, pf_fff)(1, 0, 0); GLF(o_Vertex3f, pf_fff)(8, 8, z0);
    GLF(o_Color3f, pf_fff)(0, 1, 0); GLF(o_Vertex3f, pf_fff)(56, 8, z1);
    GLF(o_Color3f, pf_fff)(0, 0, 1); GLF(o_Vertex3f, pf_fff)(32, 56, z2);
    GLF(o_End, pf_v)();
}

static void make_texture(GLuint *name, int w, int h)
{
    GLF(o_GenTextures, pf_gen)(1, name);
    GLF(o_BindTexture, pf_eu)(GL_TEXTURE_2D, *name);
    uint8_t *px = malloc((size_t)(w * h * 4));
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            uint8_t *p = px + 4 * (y * w + x);
            int c = ((x >> 2) ^ (y >> 2)) & 1;
            p[0] = c ? 255 : 32; p[1] = c ? 200 : 64; p[2] = c ? 40 : 160; p[3] = c ? 255 : 128;
        }
    GLF(o_TexImage2D, pf_teximage)(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    free(px);
}

/* fx-tridentxp round 8: GL_ARB_multitexture through the ICD's DrvGetProcAddress (opengl32's wglGetProcAddress path). */
#define GL_TEXTURE0_ARB 0x84C0
typedef void (W32 *pf_mtc2f)(GLenum, GLfloat, GLfloat);
static void *icd_proc(const char *name)
{
    drv_getproc gp = (drv_getproc)pe_export(icd, "DrvGetProcAddress");
    void *p = gp ? gp(name) : NULL;
    if (!p) { fprintf(stderr, "DrvGetProcAddress(%s) = NULL\n", name); _exit(5); }
    return p;
}
/* A texture on unit `unit`: levels of a pattern whose texels encode (unit, level, index), as tex: does. */
static void define_unit_texture(int unit, GLint ifmt, int w, int h, GLint mn, GLint mg, GLint ws, GLint wt, GLint env,
                                int levels)
{
    ((pf_e)icd_proc("glActiveTextureARB"))(GL_TEXTURE0_ARB + (GLenum)unit);
    GLuint t = 0;
    GLF(o_GenTextures, pf_gen)(1, &t);
    GLF(o_BindTexture, pf_eu)(GL_TEXTURE_2D, t);
    for (int l = 0; l < levels; l++) {
        int lw = w >> l, lh = h >> l;
        if (lw < 1) lw = 1;
        if (lh < 1) lh = 1;
        uint8_t *px = malloc((size_t)(lw * lh * 4));
        for (int i = 0; i < lw * lh; i++) {
            int v = i + 1 + unit * 0x100 + l * 0x40;
            px[4*i] = (uint8_t)(((v >> 11) & 31) << 3 | unit * 4); px[4*i+1] = (uint8_t)(((v >> 5) & 63) << 2);
            px[4*i+2] = (uint8_t)((v & 31) << 3); px[4*i+3] = (uint8_t)(255 - unit * 64 - (i & 15));
        }
        GLF(o_TexImage2D, pf_teximage)(GL_TEXTURE_2D, l, ifmt, lw, lh, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
        free(px);
    }
    GLF(o_TexParameteri, pf_eei)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, mn);
    GLF(o_TexParameteri, pf_eei)(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, mg);
    GLF(o_TexParameteri, pf_eei)(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, ws);
    GLF(o_TexParameteri, pf_eei)(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wt);
    GLF(o_TexEnvi, pf_eei)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, env);
    GLF(o_Enable, pf_e)(GL_TEXTURE_2D);
}
/* One multitextured vertex: unit 0 (s, t), unit 1 (s1, t1); glVertex4f(x w, y w, 0, w) as tline: does. */
static void mvertex(float x, float y, float w, float s0, float t0, float s1, float t1, uint32_t argb)
{
    pf_mtc2f mtc = (pf_mtc2f)icd_proc("glMultiTexCoord2fARB");
    GLF(o_Color4ub, pf_ubyte4)((GLubyte)(argb >> 16), (GLubyte)(argb >> 8), (GLubyte)argb, (GLubyte)(argb >> 24));
    mtc(GL_TEXTURE0_ARB, s0, t0);
    mtc(GL_TEXTURE0_ARB + 1, s1, t1);
    GLF(o_Vertex4f, pf_ffff)(x * w, y * w, 0, w);
}

static void run_scene(const char *s)
{
    glcall_begin(s);
    if (!strcmp(s, "clear")) {
        ortho_setup();
        GLF(o_ClearColor, pf_ffff)(0.25f, 0.5f, 0.75f, 1.0f);
        GLF(o_Clear, pf_b)(GL_COLOR_BUFFER_BIT);
    } else if (!strcmp(s, "cleardepth")) {
        ortho_setup();
        GLF(o_ClearDepth, pf_d)(1.0);
        GLF(o_ClearColor, pf_ffff)(0, 0, 0, 0);
        GLF(o_Clear, pf_b)(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    } else if (!strcmp(s, "triangle")) {
        ortho_setup();
        GLF(o_ShadeModel, pf_e)(GL_SMOOTH);
        tri(0, 0, 0);
    } else if (!strcmp(s, "flat")) {
        ortho_setup();
        GLF(o_ShadeModel, pf_e)(GL_FLAT);
        tri(0, 0, 0);
        GLF(o_ShadeModel, pf_e)(GL_SMOOTH);
    } else if (!strcmp(s, "depth")) {
        ortho_setup();
        GLF(o_Enable, pf_e)(GL_DEPTH_TEST);
        GLF(o_DepthFunc, pf_e)(GL_LEQUAL);
        tri(-0.5f, 0.0f, 0.5f);
        GLF(o_DepthFunc, pf_e)(GL_GREATER);
        tri(0.25f, 0.25f, 0.25f);
        GLF(o_DepthMask, pf_e)(0);
        tri(0.1f, 0.1f, 0.1f);
        GLF(o_DepthMask, pf_e)(1);
        GLF(o_DepthFunc, pf_e)(GL_LESS);
        GLF(o_Disable, pf_e)(GL_DEPTH_TEST);
    } else if (!strcmp(s, "blend")) {
        ortho_setup();
        GLF(o_Enable, pf_e)(GL_BLEND);
        GLF(o_BlendFunc, pf_ee)(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        GLF(o_Begin, pf_e)(GL_TRIANGLES);
        GLF(o_Color4f, pf_ffff)(1, 1, 1, 0.5f); GLF(o_Vertex2f, pf_ff)(8, 8);
        GLF(o_Vertex2f, pf_ff)(56, 8); GLF(o_Vertex2f, pf_ff)(32, 56);
        GLF(o_End, pf_v)();
        GLF(o_BlendFunc, pf_ee)(GL_ONE, GL_ONE);
        tri(0, 0, 0);
        GLF(o_Disable, pf_e)(GL_BLEND);
    } else if (!strcmp(s, "alphatest")) {
        ortho_setup();
        GLF(o_Enable, pf_e)(GL_ALPHA_TEST);
        GLF(o_AlphaFunc, pf_ef)(GL_GREATER, 0.5f);
        tri(0, 0, 0);
        GLF(o_AlphaFunc, pf_ef)(GL_GEQUAL, 0.25f);
        tri(0, 0, 0);
        GLF(o_Disable, pf_e)(GL_ALPHA_TEST);
    } else if (!strcmp(s, "fog")) {
        ortho_setup();
        GLF(o_Enable, pf_e)(GL_FOG);
        GLF(o_Fogi, pf_ei)(GL_FOG_MODE, GL_LINEAR);
        GLF(o_Fogf, pf_ef)(GL_FOG_START, 0.0f);
        GLF(o_Fogf, pf_ef)(GL_FOG_END, 1.0f);
        float col[4] = { 0.5f, 0.25f, 0.125f, 1.0f };
        ((void (W32 *)(GLenum, const GLfloat *))dispatch[o_Fogfv])(GL_FOG_COLOR, col);
        tri(-0.5f, 0.0f, 0.5f);
        GLF(o_Disable, pf_e)(GL_FOG);
    } else if (!strcmp(s, "texture")) {
        ortho_setup();
        GLuint t = 0;
        make_texture(&t, 16, 16);
        GLF(o_TexParameteri, pf_eei)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        GLF(o_TexParameteri, pf_eei)(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        GLF(o_TexEnvi, pf_eei)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
        GLF(o_Enable, pf_e)(GL_TEXTURE_2D);
        GLF(o_Begin, pf_e)(GL_QUADS);
        GLF(o_Color3f, pf_fff)(1, 1, 1);
        GLF(o_TexCoord2f, pf_ff)(0, 0); GLF(o_Vertex2f, pf_ff)(8, 8);
        GLF(o_TexCoord2f, pf_ff)(1, 0); GLF(o_Vertex2f, pf_ff)(56, 8);
        GLF(o_TexCoord2f, pf_ff)(1, 1); GLF(o_Vertex2f, pf_ff)(56, 56);
        GLF(o_TexCoord2f, pf_ff)(0, 1); GLF(o_Vertex2f, pf_ff)(8, 56);
        GLF(o_End, pf_v)();
        GLF(o_TexParameteri, pf_eei)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        GLF(o_TexParameteri, pf_eei)(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        GLF(o_TexParameteri, pf_eei)(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP);
        GLF(o_TexEnvi, pf_eei)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_DECAL);
        tri(0, 0, 0);
        GLF(o_Disable, pf_e)(GL_TEXTURE_2D);
    } else if (!strncmp(s, "tex:", 4)) {
        char buf[128]; snprintf(buf, sizeof buf, "%s", s + 4);
        char *f[9] = { 0 }; int nf = 0;
        for (char *t = strtok(buf, ":"); t && nf < 9; t = strtok(NULL, ":")) f[nf++] = t;
        if (nf != 9) { fprintf(stderr, "bad tex scene %s\n", s); _exit(2); }
        GLint ifmt = (GLint)strtol(f[0], NULL, 0);
        int w = atoi(f[1]), h = atoi(strchr(f[1], 'x') + 1);
        GLint mn = (GLint)strtol(f[2], NULL, 0), mg = (GLint)strtol(f[3], NULL, 0);
        GLint ws = (GLint)strtol(f[4], NULL, 0), wt = (GLint)strtol(f[5], NULL, 0), env = (GLint)strtol(f[6], NULL, 0);
        int levels = atoi(f[8]);
        ortho_setup();
        GLuint t = 0;
        GLF(o_GenTextures, pf_gen)(1, &t);
        GLF(o_BindTexture, pf_eu)(GL_TEXTURE_2D, t);
        for (int l = 0; l < levels; l++) {
            int lw = w >> l, lh = h >> l;
            if (lw < 1) lw = 1;
            if (lh < 1) lh = 1;
            uint8_t *px = malloc((size_t)(lw * lh * 4));
            if (ifmt == 0x1907 /* GL_RGB: stored as RGB565, encode the texel index */) {
                for (int i = 0; i < lw * lh; i++) {
                    int v = i + 1;
                    px[4*i] = (uint8_t)(((v >> 11) & 31) << 3); px[4*i+1] = (uint8_t)(((v >> 5) & 63) << 2);
                    px[4*i+2] = (uint8_t)((v & 31) << 3); px[4*i+3] = 255;
                }
            } else
            for (int i = 0; i < lw * lh; i++) { px[4*i] = (uint8_t)(i * 16); px[4*i+1] = (uint8_t)(i * 4); px[4*i+2] = (uint8_t)(255 - i * 8); px[4*i+3] = (uint8_t)(i * 32 + 15); }
            GLF(o_TexImage2D, pf_teximage)(GL_TEXTURE_2D, l, ifmt, lw, lh, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
            free(px);
        }
        GLF(o_TexParameteri, pf_eei)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, mn);
        GLF(o_TexParameteri, pf_eei)(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, mg);
        GLF(o_TexParameteri, pf_eei)(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, ws);
        GLF(o_TexParameteri, pf_eei)(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wt);
        GLF(o_TexEnvi, pf_eei)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, env);
        GLF(o_Enable, pf_e)(GL_TEXTURE_2D);
        GLF(o_Begin, pf_e)(GL_TRIANGLES);
        GLF(o_Color4f, pf_ffff)(1, 0.5f, 0.25f, 0.75f);
        GLF(o_TexCoord2f, pf_ff)(0, 0); GLF(o_Vertex2f, pf_ff)(8, 8);
        GLF(o_TexCoord2f, pf_ff)(2, 0); GLF(o_Vertex2f, pf_ff)(56, 8);
        GLF(o_TexCoord2f, pf_ff)(1, 3); GLF(o_Vertex2f, pf_ff)(32, 56);
        GLF(o_End, pf_v)();
        GLF(o_Disable, pf_e)(GL_TEXTURE_2D);
    } else if (!strcmp(s, "persp")) {
        GLF(o_Viewport, pf_iiii)(0, 0, width, height);
        GLF(o_MatrixMode, pf_e)(GL_PROJECTION);
        GLF(o_LoadIdentity, pf_v)();
        GLF(o_Frustum, pf_dddddd)(-1, 1, -1, 1, 1, 10);
        GLF(o_MatrixMode, pf_e)(GL_MODELVIEW);
        GLF(o_LoadIdentity, pf_v)();
        GLF(o_Enable, pf_e)(GL_DEPTH_TEST);
        GLF(o_Begin, pf_e)(GL_TRIANGLES);
        GLF(o_Color3f, pf_fff)(1, 1, 1);
        GLF(o_TexCoord2f, pf_ff)(0, 0); GLF(o_Vertex3f, pf_fff)(-1, -1, -2);
        GLF(o_TexCoord2f, pf_ff)(1, 0); GLF(o_Vertex3f, pf_fff)(1, -1, -4);
        GLF(o_TexCoord2f, pf_ff)(0, 1); GLF(o_Vertex3f, pf_fff)(0, 1, -8);
        GLF(o_End, pf_v)();
        GLF(o_Disable, pf_e)(GL_DEPTH_TEST);
    } else if (!strcmp(s, "fog2") || !strcmp(s, "fogexp2")) {
        /* round 3: what register 0x2c14 carries (linear start/end, exp density) and the fog colour */
        ortho_setup();
        GLF(o_Enable, pf_e)(GL_FOG);
        GLF(o_Fogi, pf_ei)(GL_FOG_MODE, s[3] == '2' ? GL_LINEAR : GL_EXP);
        GLF(o_Fogf, pf_ef)(GL_FOG_START, 0.25f);
        GLF(o_Fogf, pf_ef)(GL_FOG_END, 2.0f);
        GLF(o_Fogf, pf_ef)(GL_FOG_DENSITY, 0.75f);
        float col[4] = { 0.125f, 0.75f, 1.0f, 0.5f };
        ((void (W32 *)(GLenum, const GLfloat *))dispatch[o_Fogfv])(GL_FOG_COLOR, col);
        tri(-0.5f, 0.0f, 0.5f);
        GLF(o_Disable, pf_e)(GL_FOG);
    } else if (!strcmp(s, "fogexp")) {
        ortho_setup();
        GLF(o_Enable, pf_e)(GL_FOG);
        GLF(o_Fogi, pf_ei)(GL_FOG_MODE, GL_EXP);
        GLF(o_Fogf, pf_ef)(GL_FOG_DENSITY, 0.5f);
        tri(-0.5f, 0.0f, 0.5f);
        GLF(o_Disable, pf_e)(GL_FOG);
    } else if (!strcmp(s, "strip")) {
        ortho_setup();
        GLF(o_Begin, pf_e)(GL_TRIANGLE_STRIP);
        GLF(o_Color3f, pf_fff)(1, 0, 0); GLF(o_Vertex2f, pf_ff)(4, 4);
        GLF(o_Vertex2f, pf_ff)(20, 4); GLF(o_Vertex2f, pf_ff)(4, 20);
        GLF(o_Vertex2f, pf_ff)(20, 20); GLF(o_Vertex2f, pf_ff)(4, 36);
        GLF(o_End, pf_v)();
    } else if (!strcmp(s, "linestipple")) {
        ortho_setup();
        GLF(o_Enable, pf_e)(GL_LINE_STIPPLE);
        GLF(o_LineStipple, pf_linestipple)(2, 0xf0f0);
        GLF(o_Begin, pf_e)(GL_LINES);
        GLF(o_Color3f, pf_fff)(1, 1, 0); GLF(o_Vertex2f, pf_ff)(4, 4);
        GLF(o_Vertex2f, pf_ff)(60, 40);
        GLF(o_End, pf_v)();
        GLF(o_Disable, pf_e)(GL_LINE_STIPPLE);
    } else if (!strcmp(s, "blendall")) {
        ortho_setup();
        GLF(o_Enable, pf_e)(GL_BLEND);
        static const GLenum f[] = { 0, 1, 0x300, 0x301, 0x302, 0x303, 0x304, 0x305, 0x306, 0x307, 0x308 };
        for (unsigned i = 0; i < sizeof f / sizeof f[0]; i++) {
            GLF(o_BlendFunc, pf_ee)(f[i], f[(i + 3) % (sizeof f / sizeof f[0])]);
            tri(0, 0, 0);
        }
        GLF(o_Disable, pf_e)(GL_BLEND);
    } else if (!strcmp(s, "funcs")) {
        ortho_setup();
        GLF(o_Enable, pf_e)(GL_DEPTH_TEST);
        GLF(o_Enable, pf_e)(GL_ALPHA_TEST);
        for (GLenum fn = 0x200; fn <= 0x207; fn++) {
            GLF(o_DepthFunc, pf_e)(fn);
            GLF(o_AlphaFunc, pf_ef)(0x207 - (fn - 0x200), (float)(fn - 0x200) / 8.0f);
            tri(0.1f, 0.2f, 0.3f);
        }
        GLF(o_DepthMask, pf_e)(0);
        tri(0.1f, 0.2f, 0.3f);
        GLF(o_DepthMask, pf_e)(1);
        tri(0.1f, 0.2f, 0.3f);
        GLF(o_Disable, pf_e)(GL_ALPHA_TEST);
        GLF(o_Disable, pf_e)(GL_DEPTH_TEST);
    } else if (!strcmp(s, "monofuncs")) {
        /* funcs with one colour per triangle: inside the VT8601A setup
         * colour-delta limit, so the CiukiOS builder can be compared. */
        ortho_setup();
        GLF(o_Enable, pf_e)(GL_DEPTH_TEST);
        GLF(o_Enable, pf_e)(GL_ALPHA_TEST);
        for (GLenum fn = 0x200; fn <= 0x207; fn++) {
            GLF(o_DepthFunc, pf_e)(fn);
            GLF(o_AlphaFunc, pf_ef)(0x207 - (fn - 0x200), (float)(fn - 0x200) / 8.0f);
            GLF(o_Begin, pf_e)(GL_TRIANGLES);
            GLF(o_Color4f, pf_ffff)(0.5f, 0.25f, 0.75f, 0.5f);
            GLF(o_Vertex3f, pf_fff)(8, 8, 0.1f); GLF(o_Vertex3f, pf_fff)(56, 8, 0.2f); GLF(o_Vertex3f, pf_fff)(32, 56, 0.3f);
            GLF(o_End, pf_v)();
        }
        GLF(o_DepthMask, pf_e)(0);
        GLF(o_Enable, pf_e)(GL_BLEND);
        GLF(o_BlendFunc, pf_ee)(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        GLF(o_Begin, pf_e)(GL_TRIANGLES);
        GLF(o_Color4f, pf_ffff)(0.5f, 0.25f, 0.75f, 0.5f);
        GLF(o_Vertex3f, pf_fff)(8, 8, 0.1f); GLF(o_Vertex3f, pf_fff)(56, 8, 0.2f); GLF(o_Vertex3f, pf_fff)(32, 56, 0.3f);
        GLF(o_End, pf_v)();
        GLF(o_DepthMask, pf_e)(1);
        GLF(o_Disable, pf_e)(GL_BLEND);
        GLF(o_Disable, pf_e)(GL_ALPHA_TEST);
        GLF(o_Disable, pf_e)(GL_DEPTH_TEST);
    } else if (!strcmp(s, "lines")) {
        ortho_setup();
        GLF(o_Begin, pf_e)(GL_LINES);
        GLF(o_Color3f, pf_fff)(1, 1, 0); GLF(o_Vertex2f, pf_ff)(4, 4);
        GLF(o_Color3f, pf_fff)(0, 1, 1); GLF(o_Vertex2f, pf_ff)(60, 40);
        GLF(o_End, pf_v)();
    } else if (!strcmp(s, "points")) {
        ortho_setup();
        GLF(o_Begin, pf_e)(GL_POINTS);
        GLF(o_Color3f, pf_fff)(1, 0, 1); GLF(o_Vertex2f, pf_ff)(10, 10);
        GLF(o_Vertex2f, pf_ff)(20, 30);
        GLF(o_End, pf_v)();
    } else if (!strcmp(s, "cull")) {
        ortho_setup();
        GLF(o_Enable, pf_e)(GL_CULL_FACE);
        GLF(o_CullFace, pf_e)(GL_BACK);
        tri(0, 0, 0);
        GLF(o_CullFace, pf_e)(GL_FRONT);
        tri(0, 0, 0);
        GLF(o_Disable, pf_e)(GL_CULL_FACE);
    } else if (!strcmp(s, "scissor")) {
        ortho_setup();
        GLF(o_Enable, pf_e)(GL_SCISSOR_TEST);
        GLF(o_Scissor, pf_iiii)(4, 8, 32, 16);
        tri(0, 0, 0);
        GLF(o_Disable, pf_e)(GL_SCISSOR_TEST);
    } else if (!strcmp(s, "stipple")) {
        ortho_setup();
        GLubyte pat[128];
        for (int i = 0; i < 128; i++) pat[i] = (GLubyte)((i & 4) ? 0xaa : 0x55);
        GLF(o_PolygonStipple, pf_stipple)(pat);
        GLF(o_Enable, pf_e)(GL_POLYGON_STIPPLE);
        tri(0, 0, 0);
        GLF(o_Disable, pf_e)(GL_POLYGON_STIPPLE);
    } else if (!strcmp(s, "colormask")) {
        ortho_setup();
        GLF(o_ColorMask, pf_mask4)(1, 0, 1, 1);
        tri(0, 0, 0);
        GLF(o_ColorMask, pf_mask4)(1, 1, 1, 1);
    } else if (!strcmp(s, "dither")) {
        ortho_setup();
        GLF(o_Disable, pf_e)(GL_DITHER);
        tri(0, 0, 0);
        GLF(o_Enable, pf_e)(GL_DITHER);
    } else if (!strncmp(s, "line:", 5) || !strncmp(s, "point:", 6) || !strncmp(s, "slines:", 7)) {
        /* round 4: parametric primitives, "line:x0:y0:x1:y1:argb0:argb1[:stipple-factor:pattern]",
         * "point:x:y:argb", "slines:x0:y0:x1:y1:argb0:argb1" (a GL_LINE_STRIP of the two then back);
         * window coordinates in a 64x64 ortho view, colours ARGB in hex. */
        char buf[160]; snprintf(buf, sizeof buf, "%s", strchr(s, ':') + 1);
        char *f[8] = { 0 }; int nf = 0;
        for (char *t = strtok(buf, ":"); t && nf < 8; t = strtok(NULL, ":")) f[nf++] = t;
        int point = s[0] == 'p';
        if (nf < (point ? 3 : 6)) { fprintf(stderr, "bad primitive scene %s\n", s); _exit(2); }
        ortho_setup();
        if (nf >= 8) {
            GLF(o_Enable, pf_e)(GL_LINE_STIPPLE);
            GLF(o_LineStipple, pf_linestipple)(atoi(f[6]), (unsigned short)strtoul(f[7], NULL, 16));
        }
        int nv = point ? 1 : 2;
        GLF(o_Begin, pf_e)(point ? GL_POINTS : s[0] == 's' ? 3 /* GL_LINE_STRIP */ : GL_LINES);
        for (int k = 0; k < nv + (s[0] == 's'); k++) {
            int j = k % nv;
            uint32_t c = (uint32_t)strtoul(f[2 * nv + j], NULL, 16);
            GLF(o_Color4ub, pf_ubyte4)((GLubyte)(c >> 16), (GLubyte)(c >> 8), (GLubyte)c, (GLubyte)(c >> 24));
            GLF(o_Vertex2f, pf_ff)((float)atof(f[2 * j]), (float)atof(f[2 * j + 1]));
        }
        GLF(o_End, pf_v)();
        if (nf >= 8) GLF(o_Disable, pf_e)(GL_LINE_STIPPLE);
    } else if (!strncmp(s, "zline:", 6) || !strncmp(s, "ztri:", 5)) {
        /* round 4: "zline:x0:y0:z0:x1:y1:z1:argb0:argb1", "ztri:z0:z1:z2" (tri() with these Z) */
        char buf[160]; snprintf(buf, sizeof buf, "%s", strchr(s, ':') + 1);
        char *f[8] = { 0 }; int nf = 0;
        for (char *t = strtok(buf, ":"); t && nf < 8; t = strtok(NULL, ":")) f[nf++] = t;
        ortho_setup();
        if (s[1] == 't') {
            if (nf != 3) { fprintf(stderr, "bad scene %s\n", s); _exit(2); }
            tri((float)atof(f[0]), (float)atof(f[1]), (float)atof(f[2]));
        } else {
            if (nf != 8) { fprintf(stderr, "bad scene %s\n", s); _exit(2); }
            GLF(o_Begin, pf_e)(GL_LINES);
            for (int j = 0; j < 2; j++) {
                uint32_t c = (uint32_t)strtoul(f[6 + j], NULL, 16);
                GLF(o_Color4ub, pf_ubyte4)((GLubyte)(c >> 16), (GLubyte)(c >> 8), (GLubyte)c, (GLubyte)(c >> 24));
                GLF(o_Vertex3f, pf_fff)((float)atof(f[3 * j]), (float)atof(f[3 * j + 1]), (float)atof(f[3 * j + 2]));
            }
            GLF(o_End, pf_v)();
        }
    } else if (!strncmp(s, "tline:", 6) || !strncmp(s, "tpoint:", 7)) {
        /* round 6: textured lines and points, "tline:x0:y0:s0:t0:w0:x1:y1:s1:t1:w1[:argb0:argb1]",
         * "tpoint:x:y:s:t:w[:argb]": each vertex is glVertex4f(x w, y w, 0, w) after glTexCoord2f(s, t), so the
         * window position is (x, y) and 1/w varies (a perspective-like line); the current state (boundtex:,
         * enable:0x0DE1, lw:, ps:) applies. */
        char buf[200]; snprintf(buf, sizeof buf, "%s", strchr(s, ':') + 1);
        char *f[12] = { 0 }; int nf = 0;
        for (char *t = strtok(buf, ":"); t && nf < 12; t = strtok(NULL, ":")) f[nf++] = t;
        const int nv = s[1] == 'l' ? 2 : 1;
        if (nf != 5 * nv && nf != 6 * nv) { fprintf(stderr, "bad textured primitive scene %s\n", s); _exit(2); }
        ortho_setup();
        GLF(o_Begin, pf_e)(nv == 2 ? GL_LINES : GL_POINTS);
        for (int j = 0; j < nv; j++) {
            uint32_t c = nf == 6 * nv ? (uint32_t)strtoul(f[5 * nv + j], NULL, 16) : 0xffffffffu;
            float w = (float)atof(f[5 * j + 4]);
            GLF(o_Color4ub, pf_ubyte4)((GLubyte)(c >> 16), (GLubyte)(c >> 8), (GLubyte)c, (GLubyte)(c >> 24));
            GLF(o_TexCoord2f, pf_ff)((float)atof(f[5 * j + 2]), (float)atof(f[5 * j + 3]));
            GLF(o_Vertex4f, pf_ffff)((float)atof(f[5 * j]) * w, (float)atof(f[5 * j + 1]) * w, 0, w);
        }
        GLF(o_End, pf_v)();
    } else if (!strncmp(s, "texenvcolor:", 12)) {
        /* round 6: GL_TEXTURE_ENV_COLOR (for GL_BLEND), "texenvcolor:r:g:b:a" */
        float c[4] = { 0, 0, 0, 0 };
        sscanf(s + 12, "%f:%f:%f:%f", &c[0], &c[1], &c[2], &c[3]);
        ((void (W32 *)(GLenum, GLenum, const GLfloat *))dispatch[o_TexEnvfv])(GL_TEXTURE_ENV, 0x2201 /* GL_TEXTURE_ENV_COLOR */, c);
    } else if (!strncmp(s, "wrap:", 5)) {
        /* round 6: "wrap:s:t" wrap modes of the bound texture */
        GLF(o_TexParameteri, pf_eei)(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, (GLint)strtol(s + 5, NULL, 0));
        GLF(o_TexParameteri, pf_eei)(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, (GLint)strtol(strchr(s + 5, ':') + 1, NULL, 0));
    } else if (!strcmp(s, "strings")) {
        /* round 7: what the ICD offers (GL_VENDOR, GL_RENDERER, GL_VERSION, GL_EXTENSIONS) */
        static const unsigned names[4] = { 0x1F00, 0x1F01, 0x1F02, 0x1F03 };
        for (int k = 0; k < 4; k++) {
            const char *v = ((const char *(W32 *)(GLenum))dispatch[o_GetString])(names[k]);
            char line[2048];
            snprintf(line, sizeof line, "%#x=%s", names[k], v ? v : "(null)");
            capture_note("string", line);
        }
    } else if (!strcmp(s, "geterror")) {
        /* round 7: glGetError after the preceding scenes (an enum the ICD does not know is GL_INVALID_ENUM) */
        char line[64];
        snprintf(line, sizeof line, "%#x", ((unsigned (W32 *)(void))dispatch[o_GetError])());
        capture_note("error", line);
    } else if (!strncmp(s, "gettexparam:", 12)) {
        /* round 7: "gettexparam:pname" glGetTexParameteriv of the bound 2D texture */
        GLint v[4] = { -1, -1, -1, -1 };
        ((void (W32 *)(GLenum, GLenum, GLint *))dispatch[o_GetTexParameteriv])(GL_TEXTURE_2D,
            (GLenum)strtoul(s + 12, NULL, 0), v);
        char line[64];
        snprintf(line, sizeof line, "%s=%#x", s + 12, (unsigned)v[0]);
        capture_note("texparam", line);
    } else if (!strncmp(s, "lightmodel:", 11)) {
        /* round 7: "lightmodel:pname:value" glLightModeli (GL 1.2 GL_LIGHT_MODEL_COLOR_CONTROL 0x81F8 with
         * GL_SEPARATE_SPECULAR_COLOR 0x81FA) */
        ((void (W32 *)(GLenum, GLint))dispatch[165])((GLenum)strtoul(s + 11, NULL, 0),
                                                    (GLint)strtol(strchr(s + 11, ':') + 1, NULL, 0));
    } else if (!strncmp(s, "texdef:", 7)) {
        /* round 8: "texdef:unit:ifmt:WxH:min:mag:wraps:wrapt:env:levels" a texture on that unit, enabled there
         * (glActiveTextureARB stays on that unit) */
        char buf[128]; snprintf(buf, sizeof buf, "%s", s + 7);
        char *f[9] = { 0 }; int nf = 0;
        for (char *t = strtok(buf, ":"); t && nf < 9; t = strtok(NULL, ":")) f[nf++] = t;
        if (nf != 9) { fprintf(stderr, "bad texdef scene %s\n", s); _exit(2); }
        define_unit_texture(atoi(f[0]), (GLint)strtol(f[1], NULL, 0), atoi(f[2]), atoi(strchr(f[2], 'x') + 1),
                            (GLint)strtol(f[3], NULL, 0), (GLint)strtol(f[4], NULL, 0), (GLint)strtol(f[5], NULL, 0),
                            (GLint)strtol(f[6], NULL, 0), (GLint)strtol(f[7], NULL, 0), atoi(f[8]));
    } else if (!strncmp(s, "active:", 7)) {
        /* round 8: "active:N" glActiveTextureARB(GL_TEXTURE0_ARB + N) (later enable:/disable:/texenv:/wrap: apply there) */
        ((pf_e)icd_proc("glActiveTextureARB"))(GL_TEXTURE0_ARB + (GLenum)atoi(s + 7));
    } else if (!strncmp(s, "mtri:", 5) || !strcmp(s, "mtri")) {
        /* round 8: "mtri[:n]" n multitextured triangles (different coordinates per unit, W 1, 0.5, 0.25) */
        int n = s[4] == ':' ? atoi(s + 5) : 1;
        ortho_setup();
        GLF(o_Begin, pf_e)(GL_TRIANGLES);
        for (int k = 0; k < n; k++) {
            mvertex(8.0f + (float)k, 8, 1, 0, 0, 0.25f, 0.5f, 0xffffffffu);
            mvertex(56, 8.0f + (float)k, 0.5f, 2, 0, 1.5f, 0.75f, 0xc0ff8040u);
            mvertex(32, 56, 0.25f, 1, 3, 0.125f, 2.5f, 0x80204060u);
        }
        GLF(o_End, pf_v)();
    } else if (!strncmp(s, "mprim:", 6)) {
        /* round 8: "mprim:K" a multitextured primitive: K = 5 strip (5 vertices), 6 fan (5), 1 line, 0 point */
        int k = atoi(s + 6), nv = k == 1 ? 2 : k == 0 ? 1 : 5;
        static const float pos[5][2] = { { 4, 4 }, { 40, 6 }, { 8, 44 }, { 50, 50 }, { 20, 60 } };
        ortho_setup();
        GLF(o_Begin, pf_e)((GLenum)k);
        for (int j = 0; j < nv; j++)
            mvertex(pos[j][0], pos[j][1], j & 1 ? 0.5f : 1, (float)j * 0.5f, (float)(j & 1), 0.25f * (float)j,
                    1.5f - 0.25f * (float)j, 0xff000000u | (uint32_t)(0x102030 * (j + 1)));
        GLF(o_End, pf_v)();
    } else if (!strcmp(s, "mexts")) {
        /* round 8: GL_MAX_TEXTURE_UNITS_ARB (0x84E2) and the multitexture entry points */
        GLint units = -1;
        ((void (W32 *)(GLenum, GLint *))dispatch[263 /* GetIntegerv */])(0x84E2, &units);
        char line[96];
        snprintf(line, sizeof line, "max_texture_units=%d", units);
        capture_note("string", line);
        static const char *const names[] = { "glActiveTextureARB", "glClientActiveTextureARB", "glMultiTexCoord2fARB",
                                             "glMultiTexCoord4fARB" };
        drv_getproc gp = (drv_getproc)pe_export(icd, "DrvGetProcAddress");
        for (unsigned k = 0; k < sizeof names / sizeof names[0]; k++) {
            snprintf(line, sizeof line, "%s=%s", names[k], gp && gp(names[k]) ? "present" : "absent");
            capture_note("string", line);
        }
    } else if (!strncmp(s, "texenv:", 7)) {
        GLF(o_TexEnvi, pf_eei)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, (GLint)strtol(s + 7, NULL, 0));
    } else if (!strncmp(s, "texquad:", 8)) {
        /* round 6: "texquad:n" n textured triangles of one state (texture-state resend evidence) */
        int n = atoi(s + 8);
        ortho_setup();
        GLF(o_Begin, pf_e)(GL_TRIANGLES);
        for (int k = 0; k < n; k++) {
            GLF(o_Color3f, pf_fff)(1, 1, 1);
            GLF(o_TexCoord2f, pf_ff)(0, 0); GLF(o_Vertex2f, pf_ff)(8.0f + (float)k, 8);
            GLF(o_TexCoord2f, pf_ff)(1, 0); GLF(o_Vertex2f, pf_ff)(56, 8.0f + (float)k);
            GLF(o_TexCoord2f, pf_ff)(0, 1); GLF(o_Vertex2f, pf_ff)(32, 56);
        }
        GLF(o_End, pf_v)();
    } else if (!strncmp(s, "enable:", 7) || !strncmp(s, "disable:", 8)) {
        /* round 4: state changes between primitive scenes */
        GLF(s[0] == 'e' ? o_Enable : o_Disable, pf_e)((GLenum)strtoul(strchr(s, ':') + 1, NULL, 0));
    } else if (!strncmp(s, "shade:", 6)) {
        GLF(o_ShadeModel, pf_e)(s[6] == 'f' ? GL_FLAT : GL_SMOOTH);
    } else if (!strncmp(s, "lw:", 3)) {
        GLF(o_LineWidth, pf_f)((float)atof(s + 3));
    } else if (!strncmp(s, "ps:", 3)) {
        GLF(o_PointSize, pf_f)((float)atof(s + 3));
    } else if (!strncmp(s, "depthfunc:", 10)) {
        GLF(o_DepthFunc, pf_e)((GLenum)strtoul(s + 10, NULL, 0));
    } else if (!strncmp(s, "depthmask:", 10)) {
        GLF(o_DepthMask, pf_e)((GLenum)atoi(s + 10));
    } else if (!strncmp(s, "blendfunc:", 10)) {
        GLF(o_BlendFunc, pf_ee)((GLenum)strtoul(s + 10, NULL, 0), (GLenum)strtoul(strchr(s + 10, ':') + 1, NULL, 0));
    } else if (!strncmp(s, "alphafunc:", 10)) {
        GLF(o_AlphaFunc, pf_ef)((GLenum)strtoul(s + 10, NULL, 0), (float)atof(strchr(s + 10, ':') + 1));
    } else if (!strncmp(s, "boundtex:", 9)) {
        /* round 4: bind a 16x16 RGBA checker texture with GL_NEAREST and the given env mode */
        GLuint t = 0;
        make_texture(&t, 16, 16);
        GLF(o_TexParameteri, pf_eei)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        GLF(o_TexParameteri, pf_eei)(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        GLF(o_TexEnvi, pf_eei)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, (GLint)strtoul(s + 9, NULL, 0));
    } else if (!strncmp(s, "pstip:", 6)) {
        /* round 4: polygon stipple with a distinctive pattern: byte i of the 32x32 mask is
         * "pstip:inc" i + 1 (row i / 4, byte i % 4: every byte and bit position distinct),
         * "pstip:one" only bit 7 of byte 0 (GL's first pixel of row 0). */
        GLubyte pat[128];
        for (int i = 0; i < 128; i++) pat[i] = !strcmp(s + 6, "one") ? (GLubyte)(i == 0 ? 0x80 : 0) : (GLubyte)(i + 1);
        ortho_setup();
        GLF(o_PolygonStipple, pf_stipple)(pat);
        GLF(o_Enable, pf_e)(GL_POLYGON_STIPPLE);
        tri(0, 0, 0);
        GLF(o_Disable, pf_e)(GL_POLYGON_STIPPLE);
    } else if (!strncmp(s, "stripn:", 7) || !strncmp(s, "fann:", 5)) {
        /* round 4: a triangle strip or fan of n vertices with a distinct colour and position per vertex */
        int n = atoi(strchr(s, ':') + 1), fan = s[0] == 'f';
        ortho_setup();
        GLF(o_ShadeModel, pf_e)(GL_SMOOTH);
        GLF(o_Begin, pf_e)(fan ? 6 /* GL_TRIANGLE_FAN */ : GL_TRIANGLE_STRIP);
        for (int k = 0; k < n; k++) {
            GLF(o_Color4ub, pf_ubyte4)((GLubyte)(16 + k), (GLubyte)(64 + k), (GLubyte)(128 + k), 255);
            if (fan) {
                if (k == 0) GLF(o_Vertex2f, pf_ff)(32, 32);
                else GLF(o_Vertex2f, pf_ff)(32.0f + (float)(k * 3 % 29) - 14.0f, 4.0f + (float)k);
            } else
                GLF(o_Vertex2f, pf_ff)(4.0f + (float)(k / 2) * 3.0f + (float)k * 0.25f, (k & 1) ? 40.0f : 8.0f);
        }
        GLF(o_End, pf_v)();
    } else if (!strncmp(s, "specular", 8)) {
        /* round 4: OpenGL 1.1 lighting with a specular material ("specular" untextured,
         * "speculartex" textured with GL_MODULATE): where the specular term goes. */
        ortho_setup();
        float amb[4] = { 0.1f, 0.1f, 0.1f, 1 }, dif[4] = { 0.5f, 0.25f, 0.125f, 1 }, spe[4] = { 1, 1, 1, 1 };
        float pos[4] = { 0, 0, 1, 0 }, shin[1] = { 8 }, lc[4] = { 1, 1, 1, 1 };
        void (W32 *lightfv)(GLenum, GLenum, const GLfloat *) = (void (W32 *)(GLenum, GLenum, const GLfloat *))dispatch[160];
        void (W32 *matfv)(GLenum, GLenum, const GLfloat *) = (void (W32 *)(GLenum, GLenum, const GLfloat *))dispatch[170];
        lightfv(0x4000 /* GL_LIGHT0 */, 0x1203 /* GL_POSITION */, pos);
        lightfv(0x4000, 0x1201 /* GL_DIFFUSE */, lc);
        lightfv(0x4000, 0x1202 /* GL_SPECULAR */, lc);
        matfv(GL_FRONT_AND_BACK, 0x1200 /* GL_AMBIENT */, amb);
        matfv(GL_FRONT_AND_BACK, 0x1201, dif);
        matfv(GL_FRONT_AND_BACK, 0x1202, spe);
        matfv(GL_FRONT_AND_BACK, 0x1601 /* GL_SHININESS */, shin);
        GLF(o_Enable, pf_e)(0x0B50 /* GL_LIGHTING */);
        GLF(o_Enable, pf_e)(0x4000);
        GLuint t = 0;
        if (s[8] == 't') {
            make_texture(&t, 16, 16);
            GLF(o_TexEnvi, pf_eei)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
            GLF(o_TexParameteri, pf_eei)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            GLF(o_TexParameteri, pf_eei)(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            GLF(o_Enable, pf_e)(GL_TEXTURE_2D);
        }
        GLF(o_Begin, pf_e)(GL_TRIANGLES);
        GLF(o_Normal3f, pf_fff)(0, 0, 1);      GLF(o_TexCoord2f, pf_ff)(0, 0); GLF(o_Vertex2f, pf_ff)(8, 8);
        GLF(o_Normal3f, pf_fff)(0.6f, 0, 0.8f); GLF(o_TexCoord2f, pf_ff)(1, 0); GLF(o_Vertex2f, pf_ff)(56, 8);
        GLF(o_Normal3f, pf_fff)(0, 0.6f, 0.8f); GLF(o_TexCoord2f, pf_ff)(0, 1); GLF(o_Vertex2f, pf_ff)(32, 56);
        GLF(o_End, pf_v)();
        GLF(o_Disable, pf_e)(GL_TEXTURE_2D);
        GLF(o_Disable, pf_e)(0x0B50);
    } else if (!strncmp(s, "clearsc:", 8)) {
        /* round 4: "clearsc:x:y:w:h:mask" clear inside a scissor box; mask c (colour), z, cz */
        char buf[64]; snprintf(buf, sizeof buf, "%s", s + 8);
        char *f[5] = { 0 }; int nf = 0;
        for (char *t = strtok(buf, ":"); t && nf < 5; t = strtok(NULL, ":")) f[nf++] = t;
        if (nf != 5) { fprintf(stderr, "bad clear scene %s\n", s); _exit(2); }
        ortho_setup();
        GLF(o_Enable, pf_e)(GL_SCISSOR_TEST);
        GLF(o_Scissor, pf_iiii)(atoi(f[0]), atoi(f[1]), atoi(f[2]), atoi(f[3]));
        GLF(o_ClearColor, pf_ffff)(0.25f, 0.5f, 0.75f, 0.5f);
        GLF(o_ClearDepth, pf_d)(0.5);
        GLbitfield m = 0;
        if (strchr(f[4], 'c')) m |= GL_COLOR_BUFFER_BIT;
        if (strchr(f[4], 'z')) m |= GL_DEPTH_BUFFER_BIT;
        GLF(o_Clear, pf_b)(m);
        GLF(o_Disable, pf_e)(GL_SCISSOR_TEST);
    } else if (!strcmp(s, "clearmask")) {
        /* round 4: glColorMask and glDepthMask during glClear */
        ortho_setup();
        GLF(o_ClearColor, pf_ffff)(1, 1, 1, 1);
        GLF(o_ColorMask, pf_mask4)(1, 0, 1, 1);
        GLF(o_Clear, pf_b)(GL_COLOR_BUFFER_BIT);
        GLF(o_ColorMask, pf_mask4)(1, 1, 1, 1);
        GLF(o_DepthMask, pf_e)(0);
        GLF(o_Clear, pf_b)(GL_DEPTH_BUFFER_BIT);
        GLF(o_DepthMask, pf_e)(1);
    } else if (!strcmp(s, "flush")) {
        GLF(o_Flush, pf_v)();
    } else if (!strcmp(s, "finish")) {
        GLF(o_Finish, pf_v)();
    } else if (!strcmp(s, "swap")) {
        drv_swap sw = (drv_swap)pe_export(icd, "DrvSwapBuffers");
        if (sw) sw((void *)0x1000);
    } else {
        fprintf(stderr, "unknown scene %s\n", s);
        _exit(2);
    }
}

static void segv(int sig, siginfo_t *si, void *uc_)
{
    ucontext_t *uc = uc_;
    greg_t *g = uc->uc_mcontext.gregs;
    uint32_t eip = (uint32_t)g[REG_EIP];
    const uint8_t *code = (const uint8_t *)(uintptr_t)eip;
    if (sig == SIGSEGV && code[0] == 0x0f && code[1] == 0x20 && (code[2] & 0xc0) == 0xc0 &&
        (((code[2] >> 3) & 7) == 0 || ((code[2] >> 3) & 7) == 4)) {
        /* mov r32, cr0/cr4 from ring 3: Windows 98 emulates the read.
         * CR0 = PE|MP|ET|NE|WP|AM|PG (EM clear: FPU/MMX usable); CR4 = PSE|PGE
         * without OSFXSR, as on Windows 98 before SE (the ICD takes its x87
         * path, which the analysis wants). */
        static const int regs[8] = { REG_EAX, REG_ECX, REG_EDX, REG_EBX, REG_ESP, REG_EBP, REG_ESI, REG_EDI };
        g[regs[code[2] & 7]] = (greg_t)((((code[2] >> 3) & 7) == 0) ? 0x80050033u : 0x00000090u);
        g[REG_EIP] = (greg_t)(eip + 3);
        return;
    }
    const char *where = "?";
    uint32_t rva = 0;
    for (int i = 0; i < 8; i++) {
        struct pe_image *img = pe_image_at(i);
        if (img && eip >= (uint32_t)(uintptr_t)img->base && eip < (uint32_t)(uintptr_t)img->base + img->size) {
            where = img->name; rva = eip - (uint32_t)(uintptr_t)img->base;
        }
    }
    fprintf(stderr, "trident-capture: signal %d at eip=%08x (%s+%#x) addr=%p eax=%08x ebx=%08x ecx=%08x edx=%08x esi=%08x edi=%08x ebp=%08x esp=%08x\n",
            sig, eip, where, rva, si->si_addr, (uint32_t)g[REG_EAX], (uint32_t)g[REG_EBX], (uint32_t)g[REG_ECX], (uint32_t)g[REG_EDX],
            (uint32_t)g[REG_ESI], (uint32_t)g[REG_EDI], (uint32_t)g[REG_EBP], (uint32_t)g[REG_ESP]);
    uint32_t *sp = (uint32_t *)(uintptr_t)g[REG_ESP];
    fprintf(stderr, "stack:");
    for (int i = 0; i < 12; i++) fprintf(stderr, " %08x", sp[i]);
    fprintf(stderr, "\n");
    if (out) fflush(out);
    _exit(7);
}

int main(int argc, char **argv)
{
    if (argc < 5) { fprintf(stderr, "usage: %s <vendor-dir> <icd.dll> <out.txt> <scene,...> [-v] [-size=WxH] [-bpp=16|32] [-z=16|24|32]\n", argv[0]); return 2; }
    /* Windows has no NX for this generation of ICDs (they may generate code
     * into heap memory).  Re-execute once with READ_IMPLIES_EXEC and a fixed
     * layout so repeated captures are byte-identical. */
    int pers = personality(0xffffffff);
    if (pers != -1 && (pers & (READ_IMPLIES_EXEC | ADDR_NO_RANDOMIZE)) != (READ_IMPLIES_EXEC | ADDR_NO_RANDOMIZE)) {
        personality((unsigned long)pers | READ_IMPLIES_EXEC | ADDR_NO_RANDOMIZE);
        execv("/proc/self/exe", argv);
        perror("re-exec");
        return 2;
    }
    for (int a = 5; a < argc; a++) {
        if (!strcmp(argv[a], "-v")) shim_set_verbose(1);
        else if (!strncmp(argv[a], "-size=", 6)) { width = atoi(argv[a] + 6); height = atoi(strchr(argv[a], 'x') + 1); }
        else if (!strncmp(argv[a], "-bpp=", 5)) colour_bits = atoi(argv[a] + 5);
        else if (!strncmp(argv[a], "-z=", 3)) depth_bits = atoi(argv[a] + 3);
    }
    out = fopen(argv[3], "w");
    if (!out) { perror(argv[3]); return 2; }
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = segv;
    sa.sa_flags = SA_SIGINFO;
    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGILL, &sa, NULL);
    sigaction(SIGFPE, &sa, NULL);
    sigaction(SIGBUS, &sa, NULL);
    teb_init();
    unsigned short cw = 0x27f; /* Windows default x87 control word (53-bit) */
    __asm__ volatile("fldcw %0" : : "m"(cw));

    icd = pe_load(argv[1], argv[2], shim_resolve);
    if (!icd) return 3;
    fprintf(out, "note load %s=%p bpp=%d z=%d size=%dx%d\n", argv[2], (void *)icd->base, colour_bits, depth_bits, width, height);
    if (!pe_call_dllmain(icd, 1)) { fprintf(stderr, "ICD DllMain failed\n"); return 3; }

    drv_validate val = (drv_validate)pe_export(icd, "DrvValidateVersion");
    fprintf(out, "note icd DrvValidateVersion=%d\n", val(1));
    drv_create create = (drv_create)pe_export(icd, "DrvCreateContext");
    DWORD rc = create((void *)0x1000);
    fprintf(out, "note icd DrvCreateContext=%#x\n", rc);
    if (!rc) return 4;
    drv_set setc = (drv_set)pe_export(icd, "DrvSetContext");
    uint32_t *table = setc((void *)0x1000, rc, (void *)set_proc_table);
    if (!table) { fprintf(stderr, "DrvSetContext failed\n"); return 4; }
    fprintf(out, "note icd dispatch entries=%u\n", table[0]);
    dispatch = (void **)(table + 1);
    fflush(out);

    /* A real window reports WM_WINDOWPOSCHANGED once it is shown; the ICD's
     * WH_CALLWNDPROC hook marks the drawable for validation on it. */
    {
        int id = 0;
        void *hook = shim_window_hook(&id);
        if (hook && id == 4) {
            int32_t wpos[7] = { 0x2000, 0, 0, 0, width, height, 0x40 /* SWP_SHOWWINDOW */ };
            uint32_t cwp[4] = { (uint32_t)(uintptr_t)wpos, 0, 0x47, 0x2000 };
            ((int32_t (W32 *)(int, uint32_t, void *))hook)(0, 0, cwp);
            capture_note("user", "WM_WINDOWPOSCHANGED delivered to the ICD hook");
        }
    }
    char *scenes = strdup(argv[4]);
    char *save = NULL;   /* scene parsers use strtok */
    for (char *s = strtok_r(scenes, ",", &save); s; s = strtok_r(NULL, ",", &save)) {
        run_scene(s);
        fflush(out);
    }
    GLF(o_Finish, pf_v)();
    ddraw_dump_surfaces();
    capture_note("scene", "end");
    drv_release rel = (drv_release)pe_export(icd, "DrvReleaseContext");
    rel(rc);
    fclose(out);
    return 0;
}
