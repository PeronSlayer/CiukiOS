/* CiukiOS host harness: drive the Intel740 Windows 98 OpenGL ICD (PV4.0) as
 * opengl32.dll would and record every DMA buffer its raster layer submits.
 *
 *   i740capture <vendor-dir> <out.txt> <scene>[,<scene>...]
 *
 * The output is a text record: "note" lines (DirectDraw/GFXDD32 events) and
 * "buf" blocks (bus address, dword count, dwords).  It contains no vendor
 * code; it is the command stream the driver produced for the scene.
 */
#define _GNU_SOURCE
#include "capture.h"

#include <signal.h>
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
static int chosen_format = 0;

int capture_width(void) { return width; }
int capture_height(void) { return height; }
int capture_pixel_format(void) { return chosen_format; }

void capture_note(const char *kind, const char *text)
{
    if (out) fprintf(out, "note %s %s\n", kind, text);
}

static int buffer_serial;
void capture_record_buffer(uint32_t phys, const uint32_t *words, uint32_t count)
{
    if (!out) return;
    if (count > 0x800) count = 0x800;
    fprintf(out, "buf %d %08x %u\n", buffer_serial++, phys, count);
    for (uint32_t i = 0; i < count; i++) fprintf(out, "%08x%c", words[i], (i % 8 == 7 || i + 1 == count) ? '\n' : ' ');
    fflush(out);
}
void capture_record_fifo(uint32_t w0, uint32_t w1) { if (out) fprintf(out, "fifo %08x %08x\n", w0, w1); }

/* ------------------------------------------------------------------ */
static struct pe_image *icd, *dev;

typedef BOOL (W32 *drv_validate)(DWORD);
typedef int (W32 *drv_describe)(void *, int, DWORD, void *);
typedef BOOL (W32 *drv_setpf)(void *, int);
typedef DWORD (W32 *drv_create)(void *);
typedef void *(W32 *drv_set)(void *, DWORD, void *);
typedef BOOL (W32 *drv_release)(DWORD);
typedef BOOL (W32 *drv_delete)(DWORD);
typedef BOOL (W32 *drv_swap)(void *);
typedef void *(W32 *drv_getproc)(const char *);

int capture_describe_pixel_format(void *dc, int i, uint32_t n, void *pfd)
{
    drv_describe f = (drv_describe)pe_export(icd, "DrvDescribePixelFormat");
    return f(dc, i, n, pfd);
}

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
    o_Begin = 7, o_Color3f = 13, o_Color4f = 29, o_Color4ub = 35, o_End = 43, o_TexCoord2f = 104,
    o_Vertex2f = 128, o_Vertex3f = 136, o_Vertex4f = 144, o_CullFace = 152, o_Fogf = 153, o_Fogfv = 154,
    o_Fogi = 155, o_Hint = 158, o_LineStipple = 167, o_LineWidth = 168, o_PointSize = 173, o_PolygonMode = 174,
    o_PolygonStipple = 175, o_Scissor = 176, o_ShadeModel = 177, o_TexParameteri = 180, o_TexImage2D = 183,
    o_TexEnvi = 186, o_DrawBuffer = 202, o_Clear = 203, o_ClearColor = 206, o_ClearDepth = 208,
    o_ColorMask = 210, o_DepthMask = 211, o_Disable = 214, o_Enable = 215, o_Finish = 216, o_Flush = 217,
    o_AlphaFunc = 240, o_BlendFunc = 241, o_DepthFunc = 245, o_PixelStorei = 250, o_ReadPixels = 256,
    o_Frustum = 289, o_LoadIdentity = 290, o_MatrixMode = 293, o_Ortho = 296, o_Viewport = 305,
    o_BindTexture = 307, o_DeleteTextures = 327, o_GenTextures = 328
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
    } else if (!strncmp(s, "pal:", 4)) {
        /* fx-i740 round 6: GL_EXT_paletted_texture as Intel's ICD exports it
         * (glColorTableEXT through DrvGetProcAddress, as opengl32's
         * wglGetProcAddress reaches it). pal:<palette internal format>:
         * <texture internal format>:<entries>[:<second palette entries>]:
         * a 16x16 index texture (index = texel number mod entries), the
         * palette entry i = (i*16, 255-i*8, i*4, i*32+15); a second palette
         * loaded after the first triangle, then a second triangle. */
        typedef void (W32 *pf_colortable)(GLenum, GLenum, GLsizei, GLenum, GLenum, const void *);
        drv_getproc gp = (drv_getproc)pe_export(icd, "DrvGetProcAddress");
        pf_colortable ct = gp ? (pf_colortable)gp("glColorTableEXT") : 0;
        char buf[128]; snprintf(buf, sizeof buf, "%s", s + 4);
        char *f[4] = { 0 }; int nf = 0;
        for (char *t = strtok(buf, ":"); t && nf < 4; t = strtok(NULL, ":")) f[nf++] = t;
        if (nf < 3 || !ct) { fprintf(stderr, "bad pal scene %s (glColorTableEXT %p)\n", s, (void *)ct); _exit(2); }
        GLenum pfmt = (GLenum)strtol(f[0], NULL, 0);
        GLint ifmt = (GLint)strtol(f[1], NULL, 0);
        int entries = atoi(f[2]), second = nf > 3 ? atoi(f[3]) : 0;
        uint8_t pal[256 * 4], idx[16 * 16];
        for (int i = 0; i < 256; i++) {
            pal[4*i] = (uint8_t)(i * 16); pal[4*i+1] = (uint8_t)(255 - i * 8); pal[4*i+2] = (uint8_t)(i * 4);
            pal[4*i+3] = (uint8_t)(i * 32 + 15);
        }
        for (int i = 0; i < 256; i++) idx[i] = (uint8_t)(i % entries);
        ortho_setup();
        GLuint t = 0;
        GLF(o_GenTextures, pf_gen)(1, &t);
        GLF(o_BindTexture, pf_eu)(GL_TEXTURE_2D, t);
        ct(GL_TEXTURE_2D, pfmt, entries, GL_RGBA, GL_UNSIGNED_BYTE, pal);
        GLF(o_TexImage2D, pf_teximage)(GL_TEXTURE_2D, 0, ifmt, 16, 16, 0, 0x1900 /* GL_COLOR_INDEX */, GL_UNSIGNED_BYTE, idx);
        GLF(o_TexParameteri, pf_eei)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        GLF(o_TexParameteri, pf_eei)(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        GLF(o_TexEnvi, pf_eei)(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
        GLF(o_Enable, pf_e)(GL_TEXTURE_2D);
        GLF(o_Begin, pf_e)(GL_TRIANGLES);
        GLF(o_Color4f, pf_ffff)(1, 1, 1, 1);
        GLF(o_TexCoord2f, pf_ff)(0, 0); GLF(o_Vertex2f, pf_ff)(8, 8);
        GLF(o_TexCoord2f, pf_ff)(1, 0); GLF(o_Vertex2f, pf_ff)(56, 8);
        GLF(o_TexCoord2f, pf_ff)(1, 1); GLF(o_Vertex2f, pf_ff)(32, 56);
        GLF(o_End, pf_v)();
        if (second) {
            for (int i = 0; i < 256; i++) pal[4*i] ^= 0xff;
            ct(GL_TEXTURE_2D, pfmt, second, GL_RGBA, GL_UNSIGNED_BYTE, pal);
            GLF(o_Begin, pf_e)(GL_TRIANGLES);
            GLF(o_TexCoord2f, pf_ff)(0, 0); GLF(o_Vertex2f, pf_ff)(8, 8);
            GLF(o_TexCoord2f, pf_ff)(1, 0); GLF(o_Vertex2f, pf_ff)(56, 8);
            GLF(o_TexCoord2f, pf_ff)(1, 1); GLF(o_Vertex2f, pf_ff)(32, 56);
            GLF(o_End, pf_v)();
        }
        GLF(o_Disable, pf_e)(GL_TEXTURE_2D);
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
    } else if (!strcmp(s, "flush")) {
        GLF(o_Flush, pf_v)();
    } else if (!strcmp(s, "finish")) {
        GLF(o_Finish, pf_v)();
    } else if (!strcmp(s, "swap")) {
        drv_swap sw = (drv_swap)pe_export(icd, "DrvSwapBuffers");
        sw((void *)0x1000);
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
    fprintf(stderr, "i740-capture: signal %d at eip=%08x (%s+%#x) addr=%p eax=%08x ebx=%08x ecx=%08x edx=%08x esi=%08x edi=%08x ebp=%08x esp=%08x\n",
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
    if (argc < 4) { fprintf(stderr, "usage: %s <vendor-dir> <out.txt> <scene,...> [-v]\n", argv[0]); return 2; }
    /* Windows 98 has no NX: the ICD generates vertex code into heap memory.
     * Re-execute once with READ_IMPLIES_EXEC so readable pages are executable. */
    int pers = personality(0xffffffff);
    if (pers != -1 && (pers & (READ_IMPLIES_EXEC | ADDR_NO_RANDOMIZE)) != (READ_IMPLIES_EXEC | ADDR_NO_RANDOMIZE)) {
        /* fixed layout as well, so repeated captures are byte-identical */
        personality((unsigned long)pers | READ_IMPLIES_EXEC | ADDR_NO_RANDOMIZE);
        execv("/proc/self/exe", argv);
        perror("re-exec");
        return 2;
    }
    for (int a = 4; a < argc; a++) {
        if (!strcmp(argv[a], "-v")) shim_set_verbose(1);
        else if (!strncmp(argv[a], "-size=", 6)) { width = atoi(argv[a] + 6); height = atoi(strchr(argv[a], 'x') + 1); }
    }
    out = fopen(argv[2], "w");
    if (!out) { perror(argv[2]); return 2; }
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

    icd = pe_load(argv[1], "gfxglicd.dll", shim_resolve);
    if (!icd) return 3;
    dev = pe_find("gfxgldev.dll");
    if (!dev) { fprintf(stderr, "gfxgldev.dll was not loaded\n"); return 3; }
    fprintf(out, "note load gfxglicd=%p gfxgldev=%p\n", (void *)icd->base, (void *)dev->base);
    if (!pe_call_dllmain(dev, 1)) { fprintf(stderr, "gfxgldev DllMain failed\n"); return 3; }
    if (!pe_call_dllmain(icd, 1)) { fprintf(stderr, "gfxglicd DllMain failed\n"); return 3; }

    drv_validate val = (drv_validate)pe_export(icd, "DrvValidateVersion");
    fprintf(out, "note icd DrvValidateVersion=%d\n", val(1));

    /* choose an RGB, double-buffered, depth pixel format */
    uint8_t pfd[40];
    drv_describe desc = (drv_describe)pe_export(icd, "DrvDescribePixelFormat");
    int n = desc((void *)0x1000, 1, sizeof pfd, pfd);
    fprintf(out, "note icd formats=%d\n", n);
    for (int i = 1; i <= n; i++) {
        desc((void *)0x1000, i, sizeof pfd, pfd);
        uint32_t flags; memcpy(&flags, pfd + 4, 4);
        fprintf(out, "note pfd %d flags=%08x type=%u color=%u depth=%u stencil=%u alpha=%u accum=%u\n", i, flags, pfd[8], pfd[9], pfd[23], pfd[24], pfd[16], pfd[18]);
        if (!chosen_format && (flags & 0x1 /* DOUBLEBUFFER */) && (flags & 0x20 /* SUPPORT_OPENGL */) && (flags & 0x4 /* DRAW_TO_WINDOW */) &&
            !(flags & 0x40 /* GENERIC_FORMAT */) && pfd[8] == 0 && pfd[23] >= 16)
            chosen_format = i;
    }
    if (!chosen_format) chosen_format = 1;
    fprintf(out, "note chosen pfd %d\n", chosen_format);
    drv_setpf setpf = (drv_setpf)pe_export(icd, "DrvSetPixelFormat");
    fprintf(out, "note icd DrvSetPixelFormat=%d\n", setpf((void *)0x1000, chosen_format));
    drv_create create = (drv_create)pe_export(icd, "DrvCreateContext");
    DWORD rc = create((void *)0x1000);
    fprintf(out, "note icd DrvCreateContext=%#x\n", rc);
    if (!rc) return 4;
    drv_set setc = (drv_set)pe_export(icd, "DrvSetContext");
    uint32_t *table = setc((void *)0x1000, rc, (void *)set_proc_table);
    if (!table) { fprintf(stderr, "DrvSetContext failed\n"); return 4; }
    fprintf(out, "note icd dispatch entries=%u\n", table[0]);
    dispatch = (void **)(table + 1);
    {
        uint32_t off = *(uint32_t *)(uintptr_t)0x1010a1c4u;
        uint32_t gc = *(uint32_t *)(teb_base() + off);
        fprintf(out, "note icd gc=%08x devclear=%08x devpriv=%08x\n", gc, *(uint32_t *)(uintptr_t)(gc + 0x2ccac), *(uint32_t *)(uintptr_t)(gc + 0x2cbd0));
    }
    fprintf(out, "note icd glClear=%p glBegin=%p glEnd=%p glVertex3f=%p\n", dispatch[o_Clear], dispatch[o_Begin], dispatch[o_End], dispatch[o_Vertex3f]);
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
    char *scenes = strdup(argv[3]);
    for (char *s = strtok(scenes, ","); s; s = strtok(NULL, ",")) {
        run_scene(s);
        fflush(out);
    }
    GLF(o_Finish, pf_v)();
    ddraw_dump_agp_blocks();
    if (getenv("I740_TEXDUMP")) ddraw_dump_agp_words(getenv("I740_TEXDUMP"));
    capture_note("scene", "end");
    drv_release rel = (drv_release)pe_export(icd, "DrvReleaseContext");
    rel(rc);
    fclose(out);
    return 0;
}
