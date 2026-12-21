/* SPDX-License-Identifier: GPL-2.0-only
 * fx-voodoo12 round 3: Mesa 6.2.1's 3dfx driver (fxMesa, src/mesa/
 * drivers/glide) on the host model. The module's host archives
 * (sdk/voodoo/mesa/build.py: the Mesa 6.2.1 core, drivers/glide and the
 * CiukiOS frontend, the cm_* boundary opengl32 calls) are linked with the
 * Glide3x client build of the chip (sdk/voodoo/glide: the listed store seam
 * and the glue in place of the init library), the kernel owner
 * (src/kernel/drivers/video/voodoo/voodoo_{owner,verify,hw}.c, reached with
 * a copied record as the kernel binding copies it) and the chip model of
 * tests/host/voodoo_model.h. Every GL call goes through cm_get_proc, as
 * opengl32 resolves them. One process per scenario (fxMesa and Glide keep
 * their detection per process), chosen by argv[1]:
 *   fullscreen  page_flip: the OPEN takes the relay; glClear, a flat, a
 *               smooth-shaded and a textured triangle into the back buffer,
 *               cm_swap answers 1 (the board shows the frame), the model's
 *               front buffer holds them; the GL strings and the limits
 *               WineD3D 9.0 reads at adapter initialisation are printed
 *   windowed    no relay: the same frame, cm_swap answers 0 and the window
 *               copy (xm_api.c FXgetImage) is in the RAM framebuffer
 *   refused     the desktop refuses the relay: the session opens windowed
 *               (round 2 point 9) and the swap copies
 * Round 4: the chip model computes the pixel pipeline (voodoo_model.h:
 * iterated colours, the combine units, fbzMode's Y origin about fbiInit3
 * yOrigin that fxMesa's GR_ORIGIN_LOWER_LEFT selects, texture fetch, the
 * 4x4 dither), so every pixel of the three triangles is checked against
 * the colour worked out from the vertices, in screen orientation (GL window
 * row y is screen row 479 - y). */
#include "voodoo_transport.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include "ciuki_mesa.h"
#include "glue.h"
#include "voodoo_model.h"
#include "../../src/kernel/drivers/video/voodoo/voodoo_owner.h"
#include "user_trap_host.h"

#if CIUKI_VOODOO_CHIP_DEVICE == 2
#define CHIP_CVG 1
#define CHIP_NAME "cvg"
#else
#define CHIP_CVG 0
#define CHIP_NAME "sst1"
#endif
#define PID 91u
/* fbzColorPath fields (sst1/incsrc/sst.h:292-342, cvg/incsrc/cvgdefs.h:
 * 481-533: the same bits on both chips). */
#define SST_RGBSELECT 0x3u
#define SST_LOCALSELECT (1u << 4)
#define SST_LOCALSELECT_OVERRIDE_WITH_ATEX (1u << 7)
#define SST_CC_ZERO_OTHER (1u << 8)
#define SST_CC_SUB_CLOCAL (1u << 9)
#define SST_CC_ADD_CLOCAL (1u << 14)
#define SST_CC_ADD_ALOCAL (1u << 15)
#define SST_CC_INVERT_OUTPUT (1u << 16)
#define SST_ENTEXTUREMAP (1u << 27)
#define W 640u
#define H 480u

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static struct vm m;
static struct voodoo_owner owner;
struct desk { int acquires, releases, refuse; };
static struct desk desk;
static unsigned commands[16];
static int last_error;
static uint64_t open_fifo_violations;
static int desk_acquire(void *c) { struct desk *d = c; if (d->refuse) return -16; d->acquires++; return 0; }
static void desk_release(void *c) { struct desk *d = c; d->releases++; }

/* Voodoo2: the vertex colours of the last triangle packet the client sent
 * (packet 3, cvg cvgdefs.h: x, y, then the RGB floats and alpha unless the
 * packed-colour bit is set), read from the record before the owner gets it
 * (the stream's own colours, beside the pixels the model computes). */
static float vertex_rgb[16][3];
static unsigned vertex_count;
static void capture_packets(const uint32_t *record, size_t bytes)
{
    if (bytes < 8u || record[0] > (bytes - 8u) / 4u) return;
    const uint32_t *w = record + 2;
    for (uint32_t at = 0, n; at < record[0]; at += n) {
        n = voodoo_packet_words(w + at, record[0] - at);
        if (!n) return;
        uint32_t h = w[at];
        if ((h & 7u) != 3u) continue;
        uint32_t nv = VD_PKT3_NVERTEX(h), mask = VD_PKT3_PMASK(h), vw = vm_pkt3_vertex(h);
        vertex_count = 0;
        for (uint32_t k = 0; k < nv && k < 16u; k++) {
            const uint32_t *v = w + at + 1u + k * vw;
            if (h & VD_PKT3_PACKED) {
                uint32_t argb = (mask & 3u) ? v[2] : 0xffffffffu;
                for (int c = 0; c < 3; c++) vertex_rgb[k][c] = (float)((argb >> (16 - 8 * c)) & 0xffu);
            } else if (mask & 1u) {
                for (int c = 0; c < 3; c++) vertex_rgb[k][c] = vm_f(v[2 + c]);
            } else for (int c = 0; c < 3; c++) vertex_rgb[k][c] = -1.0f;
            vertex_count++;
        }
    }
}

/* The cm_display ioctl: the kernel binding's copy of the record in and back
 * (abi.h CIUKI_DRM_VOODOO_TOKEN), the owner never sees the client's memory. */
static int transport(void *opaque, unsigned command, void *record, size_t bytes)
{
    (void)opaque;
    void *k = NULL;
    if (command >= 0x50u && command < 0x60u) commands[command - 0x50u]++;
    if (command == CM_VOODOO_PACKETS) capture_packets(record, bytes);
    if (bytes) {
        k = malloc(bytes);
        memcpy(k, record, bytes);
    }
    if ((command == CM_VOODOO_OPEN || command == CM_VOODOO_OPEN_VIDEO || command == CM_VOODOO_OPEN_INI)) m.check = 0;      /* the kernel's own bring-up renders anywhere */
    int e = voodoo_host_control(&owner, PID, command, k, (uint32_t)bytes);
    if ((command == CM_VOODOO_OPEN || command == CM_VOODOO_OPEN_VIDEO || command == CM_VOODOO_OPEN_INI) && !e) {
        m.check = 1;
        open_fifo_violations = m.fifo_violations;
    }
    if (bytes) {
        memcpy(record, k, bytes);
        free(k);
    }
    if (e && !last_error) {
        last_error = e;
        fprintf(stderr, "  refused command 0x%x bytes %zu error %d why=%s\n", command, bytes, e,
                owner.verifier.why ? owner.verifier.why : "-");
    }
    return e;
}

static void setup(void)
{
    if (CHIP_CVG) vm_init(&m, 1, DAC_ICS, 4, 2, 4, 4);       /* Voodoo2 12 MiB */
    else vm_init(&m, 0, DAC_ATT, 2, 1, 2, 0);                 /* Voodoo Graphics 4 MiB */
    struct voodoo_io io = {&m, vm_cfg_read, vm_cfg_write, vm_read, vm_write, vm_write16, vm_now, vm_delay, vm_lfb};
    struct voodoo_display d = {&desk, desk_acquire, desk_release};
    memset(commands, 0, sizeof(commands));
    last_error = 0;
    CHECK(voodoo_owner_claim(&owner, &io, CHIP_CVG ? 0x0002 : 0x0001, 2, &d) == 0);
    user_trap_host_voodoo(&owner, PID);
}

static uint32_t pixel(int buffer, uint32_t x, uint32_t y)
{
    uint32_t at;
    return vm_phys(&m, buffer, x, y, &at) ? vm_fb_load16(&m, at) : 0xdeadu;
}
static int monitor_3d(void) { return (m.fbi[VR_FBIINIT0] & VD_EN_VGA_PASSTHRU) != 0; }

static void safety(const char *when)
{
    const struct cm_voodoo_glide_stats *s = &cm_voodoo_glide_stats;
    CHECK(m.outside == 0);
    CHECK(m.fifo_hits == 0);
    CHECK(m.lock_violations == 0);
    CHECK(m.init_violations == 0);
    CHECK(m.fifo_violations == open_fifo_violations);
    CHECK(m.unknown_packets == 0);
    CHECK(owner.stats.refused == 0);
    CHECK(owner.verifier.stats.refused == 0);
    CHECK(s->stray == 0);
    CHECK(cm_voodoo_glide_error() == 0);
    CHECK(last_error == 0);
    if (owner.verifier.why || last_error || cm_voodoo_glide_error())
        fprintf(stderr, "  %s %s: verifier=%s owner_error=%d glue_error=%d lost=%s\n", CHIP_NAME, when,
                owner.verifier.why ? owner.verifier.why : "-", last_error, cm_voodoo_glide_error(),
                owner.lost_reason ? owner.lost_reason : "-");
}

/* GL through the module boundary (cm_get_proc), as opengl32 resolves it. */
#define GLFN(ret, name, args) static ret (*p_##name) args
GLFN(const GLubyte *, glGetString, (GLenum));
GLFN(void, glGetIntegerv, (GLenum, GLint *));
GLFN(void, glGetFloatv, (GLenum, GLfloat *));
GLFN(GLenum, glGetError, (void));
GLFN(void, glViewport, (GLint, GLint, GLsizei, GLsizei));
GLFN(void, glMatrixMode, (GLenum));
GLFN(void, glLoadIdentity, (void));
GLFN(void, glOrtho, (GLdouble, GLdouble, GLdouble, GLdouble, GLdouble, GLdouble));
GLFN(void, glClearColor, (GLclampf, GLclampf, GLclampf, GLclampf));
GLFN(void, glClear, (GLbitfield));
GLFN(void, glDisable, (GLenum));
GLFN(void, glEnable, (GLenum));
GLFN(void, glShadeModel, (GLenum));
GLFN(void, glBegin, (GLenum));
GLFN(void, glEnd, (void));
GLFN(void, glColor3f, (GLfloat, GLfloat, GLfloat));
GLFN(void, glVertex2f, (GLfloat, GLfloat));
GLFN(void, glTexCoord2f, (GLfloat, GLfloat));
GLFN(void, glGenTextures, (GLsizei, GLuint *));
GLFN(void, glBindTexture, (GLenum, GLuint));
GLFN(void, glTexImage2D, (GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const GLvoid *));
GLFN(void, glTexParameteri, (GLenum, GLenum, GLint));
GLFN(void, glTexEnvi, (GLenum, GLenum, GLint));
GLFN(void, glFinish, (void));
GLFN(void, glFogi, (GLenum, GLint));                 /* round 5 */
GLFN(void, glFogf, (GLenum, GLfloat));
GLFN(void, glFogfv, (GLenum, const GLfloat *));
GLFN(void, glTexEnvf, (GLenum, GLenum, GLfloat));
static int resolve(void)
{
#define R(name) do { *(void **)&p_##name = cm_get_proc(#name); if (!p_##name) { fprintf(stderr, "  no %s\n", #name); return 0; } } while (0)
    R(glGetString); R(glGetIntegerv); R(glGetFloatv); R(glGetError); R(glViewport); R(glMatrixMode); R(glLoadIdentity);
    R(glOrtho); R(glClearColor); R(glClear); R(glDisable); R(glEnable); R(glShadeModel); R(glBegin); R(glEnd);
    R(glColor3f); R(glVertex2f); R(glTexCoord2f); R(glGenTextures); R(glBindTexture); R(glTexImage2D);
    R(glTexParameteri); R(glTexEnvi); R(glFinish); R(glFogi); R(glFogf); R(glFogfv); R(glTexEnvf);
#undef R
    return 1;
}

static int has_ext(const char *ext, const char *name)
{
    size_t n = strlen(name);
    for (const char *p = ext; p && (p = strstr(p, name)); p += n)
        if ((p == ext || p[-1] == ' ') && (p[n] == ' ' || !p[n])) return 1;
    return 0;
}

/* The strings and the limits WineD3D 9.0 reads at adapter initialisation
 * (third_party/wine9-d3d/dlls/wined3d/adapter_gl.c
 * wined3d_adapter_init_gl_caps / wined3d_adapter_init_limits). */
static void report_strings(void)
{
    const char *vendor = (const char *)p_glGetString(GL_VENDOR), *renderer = (const char *)p_glGetString(GL_RENDERER);
    const char *version = (const char *)p_glGetString(GL_VERSION), *ext = (const char *)p_glGetString(GL_EXTENSIONS);
    CHECK(vendor && renderer && version && ext);
    if (!vendor || !renderer || !version || !ext) return;
    printf("chip %s\nGL_VENDOR %s\nGL_RENDERER %s\nGL_VERSION %s\nGL_EXTENSIONS %s\n", CHIP_NAME, vendor, renderer,
           version, ext);
    static const struct { GLenum e; const char *name, *ext; } ints[] = {
        {GL_MAX_TEXTURE_SIZE, "GL_MAX_TEXTURE_SIZE", 0},
        {GL_MAX_TEXTURE_UNITS_ARB, "GL_MAX_TEXTURE_UNITS_ARB", "GL_ARB_multitexture"},
        {GL_MAX_LIGHTS, "GL_MAX_LIGHTS", 0},
        {GL_MAX_CLIP_PLANES, "GL_MAX_CLIP_PLANES (GL_MAX_CLIP_DISTANCES)", 0},
        {GL_MAX_TEXTURE_STACK_DEPTH, "GL_MAX_TEXTURE_STACK_DEPTH", 0},
        {GL_MAX_MODELVIEW_STACK_DEPTH, "GL_MAX_MODELVIEW_STACK_DEPTH", 0},
        {GL_MAX_PROJECTION_STACK_DEPTH, "GL_MAX_PROJECTION_STACK_DEPTH", 0},
        {GL_MAX_3D_TEXTURE_SIZE, "GL_MAX_3D_TEXTURE_SIZE", "GL_EXT_texture3D"},
        {GL_MAX_CUBE_MAP_TEXTURE_SIZE_ARB, "GL_MAX_CUBE_MAP_TEXTURE_SIZE_ARB", "GL_ARB_texture_cube_map"},
        {GL_MAX_ELEMENTS_VERTICES, "GL_MAX_ELEMENTS_VERTICES", "GL_EXT_draw_range_elements"},
        {GL_MAX_ELEMENTS_INDICES, "GL_MAX_ELEMENTS_INDICES", "GL_EXT_draw_range_elements"},
        {GL_RED_BITS, "GL_RED_BITS", 0}, {GL_GREEN_BITS, "GL_GREEN_BITS", 0}, {GL_BLUE_BITS, "GL_BLUE_BITS", 0},
        {GL_ALPHA_BITS, "GL_ALPHA_BITS", 0}, {GL_DEPTH_BITS, "GL_DEPTH_BITS", 0},
        {GL_STENCIL_BITS, "GL_STENCIL_BITS", 0}, {GL_AUX_BUFFERS, "GL_AUX_BUFFERS", 0},
    };
    for (size_t i = 0; i < sizeof(ints) / sizeof(*ints); i++) {
        if (ints[i].ext && !has_ext(ext, ints[i].ext)) { printf("%s - (no %s)\n", ints[i].name, ints[i].ext); continue; }
        GLint v = -1;
        p_glGetIntegerv(ints[i].e, &v);
        printf("%s %d\n", ints[i].name, v);
    }
    GLint vp[2] = {0, 0};
    p_glGetIntegerv(GL_MAX_VIEWPORT_DIMS, vp);
    printf("GL_MAX_VIEWPORT_DIMS %d %d\n", vp[0], vp[1]);
    static const struct { GLenum e; const char *name, *ext; } floats[] = {
        {GL_ALIASED_POINT_SIZE_RANGE, "GL_ALIASED_POINT_SIZE_RANGE", 0},
        {GL_ALIASED_LINE_WIDTH_RANGE, "GL_ALIASED_LINE_WIDTH_RANGE", 0},
        {GL_MAX_TEXTURE_LOD_BIAS_EXT, "GL_MAX_TEXTURE_LOD_BIAS_EXT", "GL_EXT_texture_lod_bias"},
        {GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, "GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT", "GL_EXT_texture_filter_anisotropic"},
    };
    for (size_t i = 0; i < sizeof(floats) / sizeof(*floats); i++) {
        if (floats[i].ext && !has_ext(ext, floats[i].ext)) { printf("%s - (no %s)\n", floats[i].name, floats[i].ext); continue; }
        GLfloat f[2] = {-1.0f, -1.0f};
        p_glGetFloatv(floats[i].e, f);
        printf("%s %g %g\n", floats[i].name, (double)f[0], (double)f[1]);
    }
    static const char *const watched[] = {
        "GL_ARB_multitexture", "GL_ARB_texture_env_combine", "GL_ARB_texture_env_dot3", "GL_ARB_texture_cube_map",
        "GL_ARB_texture_compression", "GL_ARB_vertex_buffer_object", "GL_ARB_vertex_program", "GL_ARB_fragment_program",
        "GL_ARB_framebuffer_object", "GL_EXT_framebuffer_object", "GL_EXT_texture3D", "GL_EXT_secondary_color",
        "GL_EXT_fog_coord", "GL_EXT_stencil_wrap", "GL_EXT_texture_env_combine", "GL_EXT_paletted_texture",
        "GL_EXT_blend_func_separate", "GL_ARB_point_parameters", "GL_EXT_texture_compression_s3tc",
        "GL_3DFX_texture_compression_FXT1",
    };
    for (size_t i = 0; i < sizeof(watched) / sizeof(*watched); i++)
        printf("has %s %d\n", watched[i], has_ext(ext, watched[i]));
    CHECK(strstr(renderer, CHIP_CVG ? "Voodoo2" : "Voodoo") != NULL);
    CHECK(p_glGetError() == GL_NO_ERROR);
}

/* The colour the pixel pipeline outputs for the last untextured triangle.
 * fxMesa selects Glide's GR_COMBINE_FUNCTION_LOCAL with the iterated
 * colour as the local one; Glide writes that as fbzColorPath ZERO_OTHER |
 * ADD_CLOCAL with LOCALSELECT clear (sst1 gglide.c:902-904, cvg gglide.c:
 * 1378-1380), whose output is the iterated colour. Besides the pixels
 * (check_frame, round 4), the register state and the iterated colours the
 * stream carries are checked: sst1 the float start colour and gradients
 * (sst1/incsrc/sst.h:643-668: Fr at 0x28, Fdrdx 0x30, Fdrdy 0x38), Voodoo2
 * the vertex colours of the triangle packet. */
static void iterated(float rgb[3][3], int *gradient)
{
    const uint32_t cc = SST_CC_ZERO_OTHER | SST_CC_SUB_CLOCAL | SST_CC_ADD_CLOCAL | SST_CC_ADD_ALOCAL |
                        SST_CC_INVERT_OUTPUT | SST_LOCALSELECT | SST_LOCALSELECT_OVERRIDE_WITH_ATEX | SST_ENTEXTUREMAP;
    CHECK((m.fbi[VR_FBZCOLORPATH] & cc) == (SST_CC_ZERO_OTHER | SST_CC_ADD_CLOCAL));
    *gradient = 0;
    if (CHIP_CVG) {
        CHECK(vertex_count == 3);
        for (unsigned k = 0; k < 3; k++) for (int c = 0; c < 3; c++) rgb[k][c] = vertex_rgb[k][c];
        return;
    }
    for (int c = 0; c < 3; c++) {
        rgb[0][c] = rgb[1][c] = rgb[2][c] = vm_f(m.fbi[0x28 + c]);
        *gradient |= m.fbi[0x30 + c] != 0 || m.fbi[0x38 + c] != 0;
    }
}
static int near(const float a[3], float r, float g, float b)
{
    return fabsf(a[0] - r) < 0.5f && fabsf(a[1] - g) < 0.5f && fabsf(a[2] - b) < 0.5f;
}
/* fx-voodoo12 round 4: expected pixels from the vertices and the chip's
 * documented arithmetic, not read back from the model. A pixel is judged
 * only when its centre lies at least 1 pixel inside every edge or outside
 * one (the edge fill rule does not enter). GL window coordinates: fxMesa
 * draws with GR_ORIGIN_LOWER_LEFT (fxapi.c grSstWinOpen), so the board
 * flips raster row y to screen row yOrigin - y = 479 - y (fbiInit3 yOrigin,
 * fbzMode bit 17), and the pixel at screen (x, sr) has its centre at
 * (x + 0.5, 479 - sr + 0.5). Colours: the plane through the vertex colours
 * at that centre (Glide's SST_PARMADJUST), the 8-bit integer part of the
 * 12.12 iterator, then RGB565 through the Voodoo's ordered dither (GL's
 * GL_DITHER is on by default; fxsetup.c:2078-2083 grDitherMode(GR_DITHER_4x4))
 * with the hardware-verified equations MAME records (voodoo_render.h:104-113
 * the red/blue and green equations), indexed by screen row and column. The
 * matrix is the 4x4 one on Voodoo Graphics; Glide cvg turns a 4x4 request
 * into the 2x2 dither unless FX_GLIDE_NO_DITHER_SUB=0 (gpci.c:766-771 the
 * default, gglide.c:1798-1806 SST_DITHER2x2), whose matrix MAME takes from
 * the iteagle memory tests (voodoo_render.cpp:33-47). */
struct xtri { double x[3], y[3], c[3][3]; };
static int xside(const struct xtri *t, double px, double py)
{
    double area = (t->x[1] - t->x[0]) * (t->y[2] - t->y[0]) - (t->y[1] - t->y[0]) * (t->x[2] - t->x[0]);
    int in = 1;
    for (int k = 0; k < 3; k++) {
        int a = k, b = (k + 1) % 3;
        double ex = t->x[b] - t->x[a], ey = t->y[b] - t->y[a], len = sqrt(ex * ex + ey * ey);
        double d = (ex * (py - t->y[a]) - ey * (px - t->x[a])) / len * (area < 0 ? -1.0 : 1.0);
        if (d <= -1.0) return -1;
        if (d < 1.0) in = 0;
    }
    return in;
}
static void xplane(const struct xtri *t, double px, double py, uint32_t c8[3])
{
    double det = (t->x[1] - t->x[0]) * (t->y[2] - t->y[0]) - (t->x[2] - t->x[0]) * (t->y[1] - t->y[0]);
    for (int c = 0; c < 3; c++) {
        double d1 = t->c[1][c] - t->c[0][c], d2 = t->c[2][c] - t->c[0][c];
        double ddx = (d1 * (t->y[2] - t->y[0]) - d2 * (t->y[1] - t->y[0])) / det;
        double ddy = (d2 * (t->x[1] - t->x[0]) - d1 * (t->x[2] - t->x[0])) / det;
        double v = floor(t->c[0][c] + ddx * (px - t->x[0]) + ddy * (py - t->y[0]));
        c8[c] = (uint32_t)(v < 0 ? 0 : v > 255 ? 255 : v);
    }
}
static const uint8_t dither4[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
static const uint8_t dither2[16] = {8, 10, 8, 10, 11, 9, 11, 9, 8, 10, 8, 10, 11, 9, 11, 9};
static uint32_t dither565(const uint32_t c8[3], uint32_t x, uint32_t sr)
{
    uint32_t d = (CHIP_CVG ? dither2 : dither4)[(sr & 3u) * 4u + (x & 3u)];
#define RB(v) ((((v) << 1) - ((v) >> 4) + ((v) >> 7) + d) >> 4)
#define G(v) ((((v) << 2) - ((v) >> 4) + ((v) >> 6) + d) >> 4)
    return RB(c8[0]) << 11 | G(c8[1]) << 5 | RB(c8[2]);
#undef RB
#undef G
}
/* The texture of frame(): 256x256 RGB, rows (t) below 128 yellow | magenta
 * (s below | from 128), rows from 128 cyan | white; GL_NEAREST, GL_REPLACE.
 * At the pixel centre s = (x - 100) / 200, t = (y - 330) / 140 (the
 * triangle's texture coordinates), texel = floor(256 s), floor(256 t);
 * pixels within 0.1 texel of the quadrant boundary are not judged. */
static int texel565(double px, double py, uint32_t *out)
{
    double s = (px - 100.0) / 200.0 * 256.0, t = (py - 330.0) / 140.0 * 256.0;
    if (fabs(s - 128.0) < 0.1 || fabs(t - 128.0) < 0.1) return 0;
    static const uint32_t quad[2][2] = {{0xffe0u, 0xf81fu}, {0x07ffu, 0xffffu}};
    *out = quad[t >= 128.0][s >= 128.0];
    return 1;
}
struct judged { unsigned inside, bad; };
static void judge(struct judged *j, const char *what, int buffer, uint32_t x, uint32_t sr, uint32_t want)
{
    uint32_t got = pixel(buffer, x, sr);
    if (got != want && j->bad++ < 4)
        fprintf(stderr, "  %s %s: screen (%u,%u) = 0x%04x, expected 0x%04x\n", CHIP_NAME, what, x, sr, got, want);
}
/* GL window rectangle [x0, x1) x [y0, y1) of the triangle, in buffer `buffer`. */
static unsigned check_tri(int buffer, const char *what, const struct xtri *t, int kind, uint32_t flat565,
                          uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1)
{
    struct judged j = {0, 0};
    for (uint32_t gy = y0; gy < y1; gy++)
        for (uint32_t x = x0; x < x1; x++) {
            double px = x + 0.5, py = gy + 0.5;
            uint32_t sr = 479u - gy, want;
            int side = xside(t, px, py);
            if (side < 0) { judge(&j, what, buffer, x, sr, 0x0000u); continue; }
            if (side == 0) continue;
            if (kind == 0) want = flat565;
            else if (kind == 1) { uint32_t c8[3]; xplane(t, px, py, c8); want = dither565(c8, x, sr); }
            else if (!texel565(px, py, &want)) continue;
            judge(&j, what, buffer, x, sr, want);
            j.inside++;
        }
    CHECK(j.bad == 0);
    if (j.bad) fprintf(stderr, "  %s %s: %u of %u judged pixels differ\n", CHIP_NAME, what, j.bad, j.inside);
    return j.inside;
}

/* One frame: black clear, a flat green triangle, a smooth red/green/blue
 * one with gradients of 255/240 = 17/16 per pixel and a GL_REPLACE textured
 * one (the quadrant texture of texel565). The smooth triangle is given in
 * normalized device coordinates with an identity projection, so that Mesa's
 * viewport transform (window = 320 + 320 x, 240 + 240 y) gives exact window
 * coordinates: Voodoo2 receives the vertices unsnapped (fxapi.c:387-397
 * snapVertices, the 1/16 rounding of fxvbtmp.h:132-143, is on for Voodoo
 * Graphics only), and glOrtho's 2/640 is not exact in binary. Each triangle
 * is flushed
 * (glFinish, then the glue's flush as cm_finish does) and its register state
 * checked before the next one changes it. */
static unsigned char texels[256 * 256 * 3];
static void frame(void)
{
    float rgb[3][3];
    int gradient;
    p_glViewport(0, 0, (GLsizei)W, (GLsizei)H);
    p_glMatrixMode(GL_PROJECTION);
    p_glLoadIdentity();
    p_glOrtho(0, W, 0, H, -1, 1);
    p_glMatrixMode(GL_MODELVIEW);
    p_glLoadIdentity();
    p_glDisable(GL_DEPTH_TEST);
    p_glClearColor(0, 0, 0, 1);
    p_glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    p_glShadeModel(GL_FLAT);
    p_glColor3f(0, 1, 0);
    p_glBegin(GL_TRIANGLES);
    p_glVertex2f(100, 100); p_glVertex2f(300, 100); p_glVertex2f(100, 300);
    p_glEnd();
    p_glFinish();
    CHECK(cm_voodoo_glide_flush() == 0);
    iterated(rgb, &gradient);
    CHECK(near(rgb[0], 0, 255, 0) && near(rgb[1], 0, 255, 0) && near(rgb[2], 0, 255, 0) && !gradient);
    fprintf(stderr, "  %s flat: fbzColorPath=0x%08x iterated=%g/%g/%g\n", CHIP_NAME, m.fbi[VR_FBZCOLORPATH],
            (double)rgb[0][0], (double)rgb[0][1], (double)rgb[0][2]);
    p_glShadeModel(GL_SMOOTH);
    p_glMatrixMode(GL_PROJECTION);
    p_glLoadIdentity();
    p_glBegin(GL_TRIANGLES);                    /* window (380,105), (620,105), (620,345) */
    p_glColor3f(1, 0, 0); p_glVertex2f(0.1875f, -0.5625f);
    p_glColor3f(0, 1, 0); p_glVertex2f(0.9375f, -0.5625f);
    p_glColor3f(0, 0, 1); p_glVertex2f(0.9375f, 0.4375f);
    p_glEnd();
    p_glOrtho(0, W, 0, H, -1, 1);
    p_glMatrixMode(GL_MODELVIEW);
    p_glFinish();
    CHECK(cm_voodoo_glide_flush() == 0);
    iterated(rgb, &gradient);
    if (CHIP_CVG) {
        unsigned seen = 0;
        for (unsigned k = 0; k < 3; k++)
            seen |= near(rgb[k], 255, 0, 0) ? 1u : near(rgb[k], 0, 255, 0) ? 2u : near(rgb[k], 0, 0, 255) ? 4u : 8u;
        CHECK(seen == 7u);
    } else {
        CHECK(gradient);
    }
    fprintf(stderr, "  %s smooth: fbzColorPath=0x%08x first=%g/%g/%g gradients=%d\n", CHIP_NAME,
            m.fbi[VR_FBZCOLORPATH], (double)rgb[0][0], (double)rgb[0][1], (double)rgb[0][2], gradient);
    for (unsigned y = 0; y < 256; y++)
        for (unsigned x = 0; x < 256; x++) {
            unsigned char *t = texels + (y * 256u + x) * 3u;
            int right = x >= 128, top = y >= 128;
            t[0] = top && !right ? 0 : 255;
            t[1] = !top && right ? 0 : 255;
            t[2] = !top && !right ? 0 : 255;
        }
    GLuint tex = 0;
    p_glGenTextures(1, &tex);
    p_glBindTexture(GL_TEXTURE_2D, tex);
    p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    p_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 256, 256, 0, GL_RGB, GL_UNSIGNED_BYTE, texels);
    p_glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    p_glEnable(GL_TEXTURE_2D);
    p_glBegin(GL_TRIANGLES);
    p_glTexCoord2f(0, 0); p_glVertex2f(100, 330);
    p_glTexCoord2f(1, 0); p_glVertex2f(300, 330);
    p_glTexCoord2f(0, 1); p_glVertex2f(100, 470);
    p_glEnd();
    p_glDisable(GL_TEXTURE_2D);
    p_glFinish();
    CHECK(cm_voodoo_glide_flush() == 0);
    CHECK((m.fbi[VR_FBZCOLORPATH] & (SST_RGBSELECT | SST_ENTEXTUREMAP)) == (1u | SST_ENTEXTUREMAP));
    CHECK(p_glGetError() == GL_NO_ERROR);
}

/* The frame in one of the model's buffers, every pixel judged in screen
 * orientation: the clear outside, the flat green triangle, the dithered
 * Gouraud colours and the texels with t growing up the screen. */
static void check_frame(int buffer, const char *when)
{
    static const struct xtri flat = {{100, 300, 100}, {100, 100, 300}, {{0}}};
    static const struct xtri smooth = {{380, 620, 620}, {105, 105, 345}, {{255, 0, 0}, {0, 255, 0}, {0, 0, 255}}};
    static const struct xtri textured = {{100, 300, 100}, {330, 330, 470}, {{0}}};
    unsigned f = check_tri(buffer, "flat", &flat, 0, 0x07e0u, 90, 90, 310, 310);
    unsigned g = check_tri(buffer, "smooth", &smooth, 1, 0, 370, 95, 640, 355);
    unsigned t = check_tri(buffer, "textured", &textured, 2, 0, 90, 320, 310, 480);
    CHECK(f > 18000 && g > 26000 && t > 13000);
    CHECK(pixel(buffer, 20, 20) == 0x0000u && pixel(buffer, 639, 479) == 0x0000u);
    /* hand-worked pixel: GL (500, 150) is screen (500, 329): R = 255 - 1.0625 *
     * 120.5 = 126.97, G = 1.0625 * (120.5 - 45.5) = 79.69, B = 1.0625 * 45.5 =
     * 48.34 -> 126/79/48; d = m[329 & 3][500 & 3]: 12 (4x4) or 11 (2x2): red
     * (252 - 7 + 0 + d) >> 4 = 16, green (316 - 4 + 1 + d) >> 4 = 20, blue
     * (96 - 3 + 0 + d) >> 4 = 6 either way */
    CHECK(pixel(buffer, 500, 329) == (16u << 11 | 20u << 5 | 6u));
    CHECK(pixel(buffer, 130, 479 - 350) == 0xffe0u && pixel(buffer, 250, 479 - 350) == 0xf81fu);   /* t low */
    CHECK(pixel(buffer, 130, 479 - 440) == 0x07ffu && pixel(buffer, 110, 479 - 440) == 0x07ffu);   /* t high */
    CHECK(m.unmodelled == 0);
    fprintf(stderr, "  %s %s: judged flat=%u smooth=%u textured=%u draws=%llu tex_writes=%llu\n", CHIP_NAME, when, f, g,
            t, (unsigned long long)m.draws, (unsigned long long)m.tex_writes);
}

/* fx-voodoo12 round 5 (item 6): fog and trilinear filtering through fxMesa
 * into the back buffer, checked against the documented arithmetic (as
 * tests/host/voodoo_model_test.c states it), dithering off:
 *   - GL_LINEAR fog, start 0, end 4: fxsetup.c:1859-1870 builds the table
 *     with guFogGenerateLinear (gu.c:164-186: entry i at guFogTableIndexToW(i);
 *     entry 0 at W 1 is (GrFog_t)(255 * 0.25) = 63) and selects
 *     GR_FOG_WITH_TABLE_ON_Q; a flat triangle with an identity projection has
 *     1/W = 1 (fxvbtmp.h:126-129), entry 0: colour = C + (F - C) * 64 / 256
 *     (cvgdefs.h:580); fog colour (255 * 1.0, 255 * 0.5, 0) as fxsetup.c:
 *     1846-1851 truncates it;
 *   - GL_LINEAR_MIPMAP_LINEAR with GL_TEXTURE_LOD_BIAS_EXT 0.5 (fxddtex.c:
 *     273-283, grTexLodBiasValue) on a 32x32 texture, one colour per level,
 *     16 Glide units per pixel (LOD 4): Voodoo2 blends in one pass over its
 *     two TMUs (fxddtex.c:351-375: GR_MIPMAP_NEAREST + LODblend; fxsetup.c:
 *     377-401, 462-470: TMU0 the odd levels with ONE_MINUS_LOD_FRACTION,
 *     TMU1 the even ones): level 5 + ((level 4 - level 5) * 128) >> 8; the
 *     one-TMU Voodoo Graphics takes GR_MIPMAP_NEAREST_DITHER (no blend):
 *     level 4, or the LOD-dithered level when Glide allows LOD dither. */
static const unsigned char level_rgb[6][3] = {{255, 0, 0}, {0, 255, 0}, {0, 0, 255}, {255, 255, 255}, {0, 0, 0},
                                              {132, 130, 132}};
static uint32_t rgb565(const unsigned char c[3]) { return (uint32_t)(c[0] >> 3) << 11 | (uint32_t)(c[1] >> 2) << 5 | c[2] >> 3; }
static uint32_t level_mix(int lo, int hi, uint32_t f)       /* lo: local (TMU0), hi: other (TMU1) */
{
    int32_t o[3];
    for (int k = 0; k < 3; k++) {
        int32_t l = level_rgb[lo][k], h = level_rgb[hi][k];
        o[k] = l + (((h - l) * (int32_t)(f + 1u)) >> 8);
        o[k] = o[k] < 0 ? 0 : o[k] > 255 ? 255 : o[k];
    }
    return (uint32_t)(o[0] >> 3) << 11 | (uint32_t)(o[1] >> 2) << 5 | (uint32_t)o[2] >> 3;
}
static unsigned box_check(const char *what, int buffer, uint32_t x0, uint32_t gy0, uint32_t w, uint32_t h,
                          uint32_t (*want)(uint32_t x, uint32_t sr))
{
    unsigned bad = 0;
    for (uint32_t gy = gy0; gy < gy0 + h; gy++)
        for (uint32_t x = x0; x < x0 + w; x++) {
            uint32_t sr = H - 1u - gy, got = pixel(buffer, x, sr), exp = want(x, sr);
            if (got != exp && bad++ < 4) fprintf(stderr, "  %s %s: (%u,%u) = 0x%04x, expected 0x%04x\n", CHIP_NAME, what,
                                                 x, sr, got, exp);
        }
    CHECK(bad == 0);
    return bad;
}
static uint32_t want_const;
static uint32_t want_fixed(uint32_t x, uint32_t sr) { (void)x; (void)sr; return want_const; }
static uint32_t want_sst1_mip(uint32_t x, uint32_t sr)
{
    /* LOD 4 + 0.5 (8.8: 0x480) plus the 4x4 matrix << 4 when dithered */
    uint32_t lod = 0x480u + ((m.tmu[0][VR_TEXTUREMODE] & (1u << 4)) ? (uint32_t)dither4[(sr & 3u) * 4u + (x & 3u)] << 4 : 0u);
    return rgb565(level_rgb[(lod >> 8) - 3u]);
}
static void fog_and_trilinear(void)
{
    p_glMatrixMode(GL_PROJECTION);
    p_glLoadIdentity();
    p_glMatrixMode(GL_MODELVIEW);
    p_glLoadIdentity();
    p_glDisable(GL_DITHER);
    p_glShadeModel(GL_FLAT);
    /* fog: window (100,120), (300,120), (100,300), exact in NDC */
    static const GLfloat fog_colour[4] = {1.0f, 0.5f, 0.0f, 1.0f};
    p_glEnable(GL_FOG);
    p_glFogi(GL_FOG_MODE, GL_LINEAR);
    p_glFogf(GL_FOG_START, 0.0f);
    p_glFogf(GL_FOG_END, 4.0f);
    p_glFogfv(GL_FOG_COLOR, fog_colour);
    p_glColor3f(0, 1, 0);
    p_glBegin(GL_TRIANGLES);
    p_glVertex2f(-0.6875f, -0.5f); p_glVertex2f(-0.0625f, -0.5f); p_glVertex2f(-0.6875f, 0.25f);
    p_glEnd();
    p_glFinish();
    CHECK(cm_voodoo_glide_flush() == 0);
    p_glDisable(GL_FOG);
    CHECK((m.fbi[VR_FOGMODE] & 1u) && !(m.fbi[VR_FOGMODE] & (3u << 3)));     /* the table, on W */
    CHECK(((m.fbi[VR_FOGTABLE] >> 8) & 0xffu) == 63u && (m.fbi[VR_FOGCOLOR] & 0xffffffu) == 0xff7f00u);
    want_const = (uint32_t)(63u >> 3) << 11 | (uint32_t)(223u >> 2) << 5;        /* (0 + 63, 255 - 32, 0) */
    box_check("fog", 1, 110, 130, 40, 40, want_fixed);
    /* trilinear: window (300,120), (500,120), (300,300), u and v 1/16 per pixel */
    static unsigned char lv[32 * 32 * 3];
    GLuint tex = 0;
    p_glGenTextures(1, &tex);
    p_glBindTexture(GL_TEXTURE_2D, tex);
    p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    for (int level = 0; level < 6; level++) {
        int side = 32 >> level;
        for (int i = 0; i < side * side; i++) memcpy(lv + 3 * i, level_rgb[level], 3);
        p_glTexImage2D(GL_TEXTURE_2D, level, GL_RGB, side, side, 0, GL_RGB, GL_UNSIGNED_BYTE, lv);
    }
    p_glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    p_glTexEnvf(GL_TEXTURE_FILTER_CONTROL_EXT, GL_TEXTURE_LOD_BIAS_EXT, 0.5f);
    p_glEnable(GL_TEXTURE_2D);
    p_glBegin(GL_TRIANGLES);
    p_glTexCoord2f(0, 0); p_glVertex2f(-0.0625f, -0.5f);
    p_glTexCoord2f(12.5f, 0); p_glVertex2f(0.5625f, -0.5f);
    p_glTexCoord2f(0, 11.25f); p_glVertex2f(-0.0625f, 0.25f);
    p_glEnd();
    p_glDisable(GL_TEXTURE_2D);
    p_glFinish();
    CHECK(cm_voodoo_glide_flush() == 0);
    CHECK(((m.tmu[0][VR_TLOD] >> 12) & 63u) == 2u);                 /* bias 0.5 in 4.2 */
    if (CHIP_CVG) {
        CHECK((m.tmu[0][VR_TEXTUREMODE] & (1u << 30)) && (m.tmu[0][VR_TLOD] & (3u << 18)) == (3u << 18));
        want_const = level_mix(2, 1, 0x7fu);       /* TMU0 level 5 (GL 2), TMU1 level 4 (GL 1), 255 - 0x80 */
        box_check("trilinear", 1, 310, 130, 40, 40, want_fixed);
    } else box_check("mipmap", 1, 310, 130, 40, 40, want_sst1_mip);
    CHECK(m.unmodelled == 0);
    CHECK(p_glGetError() == GL_NO_ERROR);
    fprintf(stderr, "  %s fog/trilinear: fog=0x%04x mip=0x%04x fogMode=0x%08x textureMode0=0x%08x tLOD0=0x%08x\n",
            CHIP_NAME, pixel(1, 120, H - 1u - 140u), pixel(1, 320, H - 1u - 140u), m.fbi[VR_FOGMODE],
            m.tmu[0][VR_TEXTUREMODE], m.tmu[0][VR_TLOD]);
    p_glEnable(GL_DITHER);
}

static uint32_t *ram;   /* the window's XRGB8888 copy (cm_display framebuffer) */
static struct cm_context *open_context(int fullscreen)
{
    static struct cm_display d;
    ram = calloc(W * H, 4);
    d = (struct cm_display){.driver = 22, .chipset = CHIP_CVG ? 0x0002u : 0x0001u, .width = W, .height = H,
                            .color_bits = 32, .depth_bits = 16, .double_buffer = 1, .color_pitch = W * 4u,
                            .framebuffer = (unsigned char *)ram, .framebuffer_bytes = W * H * 4u,
                            .ioctl = transport, .page_flip = fullscreen ? 1u : 0u};
    cm_platform_initialize();
    struct cm_context *c = cm_create(&d, NULL);
    CHECK(c != NULL);
    if (c) CHECK(resolve());
    return c;
}

static void scenario(int fullscreen, int refuse)
{
    setup();
    desk.refuse = refuse;
    memset(&cm_voodoo_glide_stats, 0, sizeof(cm_voodoo_glide_stats));
    struct cm_context *c = open_context(fullscreen);
    if (!c) { fprintf(stderr, "  %s: cm_create failed (owner error %d)\n", CHIP_NAME, last_error); return; }
    int board_shows = fullscreen && !refuse;
    CHECK(owner.state == VOODOO_SESSION && owner.fullscreen == board_shows && monitor_3d() == board_shows);
    CHECK(desk.acquires == board_shows);
    CHECK(commands[CM_VOODOO_OPEN_VIDEO - 0x50] >= 1);
    if (fullscreen && !refuse) report_strings();
    frame();
    check_frame(1, "back");
    safety("frame");
    int shown = cm_swap(c);
    CHECK(shown == (board_shows ? 1 : 0));
    check_frame(0, "front");
    CHECK(m.swaps >= 1);
    if (board_shows) {                          /* round 5: fog and trilinear (fullscreen only) */
        fog_and_trilinear();
        safety("fog/trilinear");
    }
    if (!board_shows) {
        /* xm_api.c FXgetImage as the frontend does it: output row y is the
         * LFB row fxMesa->height - H + y, RGB565 widened, opaque. */
        unsigned same = 0;
        for (uint32_t y = 0; y < H; y += 3)
            for (uint32_t x = 0; x < W; x += 5) {
                uint32_t p = pixel(0, x, y), q = ram[y * W + x];
                uint32_t want = 0xff000000u | ((p & 0xf800u) >> 8) << 16 | ((p & 0x07e0u) >> 3) << 8 | (p & 0x001fu) << 3;
                same += q == want;
            }
        CHECK(same == ((H + 2) / 3) * (W / 5));
        CHECK(ram[20 * W + 20] == 0xff000000u);
        /* the window is top-down like the screen: GL y 440 (cyan texels) is
         * window row 39, GL y 350 (yellow texels) row 129 */
        CHECK(ram[39 * W + 130] == 0xff00fcf8u && ram[129 * W + 130] == 0xfff8fc00u);
        /* FXgetImage's grLfbReadRegion read the board (fx-tdfxfin Part 11:
         * Glide's own loads, through the store seam or the kernel's trap) */
        CHECK(owner.stats.lfb_loads >= 1);
    }
    safety("swap");
    cm_destroy(c);
    CHECK(owner.state == VOODOO_IDLE && !monitor_3d());
    CHECK(desk.releases == desk.acquires);
    cm_platform_shutdown();
    free(ram);
    vm_free(&m);
}

int main(int argc, char **argv)
{
    const char *which = argc > 1 ? argv[1] : "fullscreen";
    setenv("FX_GLIDE_NO_SPLASH", "1", 1);
    /* Upstream's switch for fxapi.c's Linux-only signal and atexit handlers
     * (fxapi.c:86-133, 694-706); the PE module compiles neither path. */
    setenv("MESA_FX_NO_SIGNALS", "1", 1);
    if (!strcmp(which, "fullscreen")) scenario(1, 0);
    else if (!strcmp(which, "windowed")) scenario(0, 0);
    else if (!strcmp(which, "refused")) scenario(1, 1);
    else { fprintf(stderr, "unknown scenario %s\n", which); return 2; }
    fprintf(stderr, "voodoo-mesa %s %s: %s\n", CHIP_NAME, which, failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}
