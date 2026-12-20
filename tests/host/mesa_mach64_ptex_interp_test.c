/* SPDX-License-Identifier: MIT
 * fx-d3dbeta: the Mesa 7.11.2 mach64 driver's own vertex template
 * (src/mesa/drivers/dri/mach64/mach64_native_vbtmp.h) as mach64_vb.c
 * compiles it (MACH64_NATIVE_VTXFMT 1, MACH64_PREMULT_TEXCOORDS from
 * mach64_vb.h), with the numbered change
 * third_party/mesa-7.11.2/MACH64-0002-native-projective-texture-clip-interpolation.patch.
 * Run by tests/host/test_mesa_mach64_ptex_interp.py against the vendored
 * file (every case passes) and against the archive file (the made vertex
 * is wrong: the defect the change removes).
 *
 * The projective setups (MACH64_PTEX_BIT, chosen by mach64CheckTexSizes
 * for a 4-component TEX0) emit S = w s, T = w t, W = w q with w = 1 / clip w
 * (emit(); w = 1 for a vertex outside the clip volume, whose x, y and z are
 * not written). A vertex the clipper makes between an end point "out" and an
 * end point "in" (tnl/t_vb_cliptmp.h: the clip coordinates are
 * LINTERP(t, out, in), then Render.Interp) must carry the same quantities for
 * (s, t, q) = LINTERP(t, out, in): the clip-space interpolation is linear in
 * every attribute. The vertex buffer holds one vertex inside the clip volume
 * and one beyond the right plane, as math/m_clip_tmp.h cliptest_points4
 * leaves them (ClipMask set, NdcPtr (0, 0, 0, 1) for the outside one). The
 * clipper writes ClipPtr for the vertices it makes but not NdcPtr, whose rows
 * from VB->Count on keep what an earlier buffer left (here 123). */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "main/mtypes.h"
#include "main/macros.h"
#include "math/m_xform.h"
#include "tnl/t_context.h"

GLfloat _mesa_ubyte_to_float_color_tab[256];

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

typedef uint32_t CARD32;
/* mach64_context.h 293-296 (little-endian host) */
#define LE32_IN(x) (*(GLuint *)(x))
#define LE32_IN_FLOAT(x) (*(GLfloat *)(x))
#define LE32_OUT(x, y) do { *(GLuint *)(x) = (y); } while (0)
#define LE32_OUT_FLOAT(x, y) do { *(GLfloat *)(x) = (y); } while (0)
#define MACH64_DEBUG 0
#define DEBUG_VERBOSE_PRIMS 0x40
/* mach64_vb.h:40; the runner also builds the template's other convention
 * (S = s/q, T = t/q) with -DMACH64_PTEX_TEST_NO_PREMULT. */
#ifndef MACH64_PTEX_TEST_NO_PREMULT
#define MACH64_PREMULT_TEXCOORDS
#endif

enum { MAX_VERTS = 8, STORE_DWORDS = 10 * (MAX_VERTS + 1) };

typedef union { GLfloat f[10]; GLuint ui[10]; } mach64Vertex;

/* The driver state the template reads (mach64_context.h's verts,
 * vertex_size, hw_viewport and tmu_source). */
static struct {
    CARD32 verts[STORE_DWORDS];
    GLuint vertex_size;
    GLfloat hw_viewport[16];
    GLuint tmu_source[2];
} state;

static struct {
    void (*emit)(struct gl_context *, GLuint, GLuint, void *, GLuint);
    tnl_interp_func interp;
    tnl_copy_pv_func copy_pv;
    GLboolean (*check_tex_sizes)(struct gl_context *ctx);
    GLuint vertex_size;
    GLuint vertex_format;
} setup_tab[0x80];

/* mach64_vb.c 46-53, 66-73 */
#define MACH64_TEX1_BIT 0x1
#define MACH64_TEX0_BIT 0x2
#define MACH64_RGBA_BIT 0x4
#define MACH64_XYZW_BIT 0x20
#define MACH64_PTEX_BIT 0x40
#define TINY_VERTEX_FORMAT 1
#define NOTEX_VERTEX_FORMAT 2
#define TEX0_VERTEX_FORMAT 3
#define TEX1_VERTEX_FORMAT 4

#define DO_XYZW (IND & MACH64_XYZW_BIT)
#define DO_RGBA (IND & MACH64_RGBA_BIT)
#define DO_SPEC 0
#define DO_FOG 0
#define DO_TEX0 (IND & MACH64_TEX0_BIT)
#define DO_TEX1 (IND & MACH64_TEX1_BIT)
#define DO_PTEX (IND & MACH64_PTEX_BIT)

#define VERTEX mach64Vertex
#define LOCALVARS
#define GET_VIEWPORT_MAT() state.hw_viewport
#define GET_TEXSOURCE(n) state.tmu_source[n]
#define GET_VERTEX_STORE() ((GLubyte *)state.verts)
#define GET_VERTEX_SIZE() (state.vertex_size * sizeof(GLuint))
#define PTEX_FALLBACK() ((void)0)

#define WGPT0 (MACH64_XYZW_BIT | MACH64_RGBA_BIT | MACH64_TEX0_BIT | MACH64_PTEX_BIT)
#define WGPT0T1 (MACH64_XYZW_BIT | MACH64_RGBA_BIT | MACH64_TEX0_BIT | MACH64_TEX1_BIT | MACH64_PTEX_BIT)
#define IND WGPT0
#define TAG(x) x##_wgpt0
#include "mach64_native_vbtmp.h"
#define IND WGPT0T1
#define TAG(x) x##_wgpt0t1
#include "mach64_native_vbtmp.h"

static struct gl_context ctx;
static TNLcontext tnl;
static GLfloat clip[MAX_VERTS][4], ndc[MAX_VERTS][4], tex0[MAX_VERTS][4], tex1[MAX_VERTS][4], col[MAX_VERTS][4];
static GLubyte clipmask[MAX_VERTS];
static GLvector4f clip_vec, ndc_vec, tex0_vec, tex1_vec, col_vec;
static int two_units;

/* The template addresses vertex i at verts + i * vertex_size dwords and
 * writes it as the ten-dword native layout ending at that address + 10
 * dwords (SECONDARY_S/T/W, S/T/W, SPEC_ARGB, Z, ARGB, X_Y), so a smaller
 * format's first dwords belong to the vertex before it. */
static const GLfloat *dwords(GLuint i)
{
    return (const GLfloat *)(GET_VERTEX_STORE() + i * GET_VERTEX_SIZE());
}

static void vec(GLvector4f *v, GLfloat (*data)[4], GLuint size)
{
    v->data = data; v->start = data[0]; v->count = MAX_VERTS; v->stride = 4 * sizeof(GLfloat); v->size = size;
}

/* Two buffer vertices, one inside the clip volume and one beyond the right
 * plane (x > w), with different w and q; `outside` is the second's index. */
static void setup(GLuint outside)
{
    struct vertex_buffer *VB = &tnl.vb;
    static const GLfloat c[2][4] = { { 0.0f, 0.25f, 0.5f, 1.25f }, { 4.0f, -0.5f, 0.25f, 2.0f } };
    static const GLfloat q0[2][4] = { { 0.2f, 0.4f, 0.0f, 2.0f }, { 1.0f, 0.6f, 0.0f, 4.0f } };
    static const GLfloat q1[2][4] = { { 0.7f, 0.1f, 0.0f, 0.5f }, { -0.3f, 0.9f, 0.0f, 3.0f } };
    const GLuint inside = 1 - outside;
    memset(state.verts, 0, sizeof(state.verts));
    memset(clip, 0, sizeof(clip)); memset(tex0, 0, sizeof(tex0)); memset(tex1, 0, sizeof(tex1));
    for (unsigned i = 0; i < MAX_VERTS; i++)
        for (unsigned k = 0; k < 4; k++) ndc[i][k] = 123.0f;   /* stale rows */
    memcpy(clip[inside], c[0], sizeof(c[0])); memcpy(clip[outside], c[1], sizeof(c[1]));
    memcpy(tex0[inside], q0[0], sizeof(q0[0])); memcpy(tex0[outside], q0[1], sizeof(q0[1]));
    memcpy(tex1[inside], q1[0], sizeof(q1[0])); memcpy(tex1[outside], q1[1], sizeof(q1[1]));
    for (unsigned i = 0; i < 2; i++) col[i][0] = col[i][1] = col[i][2] = col[i][3] = 1.0f;
    /* math/m_clip_tmp.h cliptest_points4 */
    clipmask[inside] = 0;
    for (unsigned k = 0; k < 3; k++) ndc[inside][k] = c[0][k] / c[0][3];
    ndc[inside][3] = 1.0f / c[0][3];
    clipmask[outside] = CLIP_RIGHT_BIT; ndc[outside][0] = ndc[outside][1] = ndc[outside][2] = 0.0f;
    ndc[outside][3] = 1.0f;
    vec(&clip_vec, clip, 4); vec(&ndc_vec, ndc, 4); vec(&tex0_vec, tex0, 4); vec(&tex1_vec, tex1, 4);
    vec(&col_vec, col, 4);
    VB->Count = 2;
    VB->ClipPtr = &clip_vec; VB->NdcPtr = &ndc_vec; VB->ClipMask = clipmask;
    VB->AttribPtr[_TNL_ATTRIB_TEX0] = &tex0_vec;
    VB->AttribPtr[_TNL_ATTRIB_TEX1] = &tex1_vec;
    VB->AttribPtr[_TNL_ATTRIB_COLOR0] = &col_vec;
    if (two_units) emit_wgpt0t1(&ctx, 0, 2, state.verts, GET_VERTEX_SIZE());
    else emit_wgpt0(&ctx, 0, 2, state.verts, GET_VERTEX_SIZE());
}

/* The clipper's step: clip coordinates of the made vertex, then Interp;
 * the attributes it must carry, interpolated the same way. */
static void made(GLuint dst, GLuint out, GLuint in, GLfloat t)
{
    for (unsigned k = 0; k < 4; k++) {
        clip[dst][k] = LINTERP(t, clip[out][k], clip[in][k]);
        tex0[dst][k] = LINTERP(t, tex0[out][k], tex0[in][k]);
        tex1[dst][k] = LINTERP(t, tex1[out][k], tex1[in][k]);
    }
    if (two_units) interp_wgpt0t1(&ctx, t, dst, out, in, GL_TRUE);
    else interp_wgpt0(&ctx, t, dst, out, in, GL_TRUE);
}

static int close_to(GLfloat got, GLfloat want)
{
    return isfinite(got) && fabsf(got - want) <= 1e-5f * (1.0f + fabsf(want));
}

/* One S/T/W group of vertex i: S = s / clip w, T = t / clip w (s/q and t/q
 * without MACH64_PREMULT_TEXCOORDS), W = q / clip w. */
static void group(const char *name, const char *unit, GLuint i, const GLfloat *stw, const GLfloat *attr)
{
    const GLfloat w = 1.0f / clip[i][3];
#ifdef MACH64_PREMULT_TEXCOORDS
    const GLfloat s = attr[0] * w, t = attr[1] * w;
#else
    const GLfloat s = attr[0] / attr[3], t = attr[1] / attr[3];
#endif
    if (!close_to(stw[0], s) || !close_to(stw[1], t) || !close_to(stw[2], attr[3] * w)) {
        fprintf(stderr, "FAIL %s vertex %u %s: S %g T %g W %g; want %g %g %g\n", name, i, unit, stw[0], stw[1], stw[2],
                s, t, attr[3] * w);
        exit(1);
    }
}

static void expect(const char *name, GLuint i)
{
    const GLfloat *v = dwords(i);
    group(name, "tex0", i, v + 3, tex0[i]);
    if (two_units) group(name, "tex1", i, v, tex1[i]);
    /* VERTEX_?_X_Y (mach64_native_vbtmp.h VIEWPORT_X/Y of the projected position) */
    const GLfloat *s = state.hw_viewport, w = 1.0f / clip[i][3];
    const GLuint xy = ((const GLuint *)v)[9];
    const GLuint want = ((GLuint)(GLint)((s[0] * clip[i][0] * w + s[12]) * 4.0) << 16) |
                        ((GLuint)(GLint)((s[5] * clip[i][1] * w + s[13]) * 4.0) & 0xffff);
    if (xy != want) {
        fprintf(stderr, "FAIL %s vertex %u: X_Y %08x; want %08x\n", name, i, xy, want);
        exit(1);
    }
}

int main(int argc, char **argv)
{
    const char *name = argc > 1 ? argv[1] : "";
    for (unsigned i = 0; i < 256; i++) _mesa_ubyte_to_float_color_tab[i] = i / 255.0f;
    ctx.swtnl_context = &tnl;
    state.hw_viewport[0] = 160.0f; state.hw_viewport[5] = -120.0f; state.hw_viewport[10] = 32767.0f;
    state.hw_viewport[12] = 160.0f; state.hw_viewport[13] = 120.0f; state.hw_viewport[14] = 0.0f;
    state.tmu_source[0] = 0; state.tmu_source[1] = 1;
    init_wgpt0();
    init_wgpt0t1();
    const int clipped = !strcmp(name, "clipped"), chain = !strcmp(name, "chain"), made_in = !strcmp(name, "made-in");
    const int units = !strcmp(name, "two-units");
    if (!clipped && !chain && !made_in && !units) {
        fprintf(stderr, "usage: %s clipped|chain|made-in|two-units\n", argv[0]);
        return 2;
    }
    two_units = units;
    state.vertex_size = setup_tab[two_units ? WGPT0T1 : WGPT0].vertex_size;
    CHECK(state.vertex_size == (two_units ? 10u : 7u));
    CHECK(setup_tab[WGPT0].check_tex_sizes(&ctx) == GL_TRUE);   /* a projective setup keeps 4-component TEX0 */
    const GLuint out = 1, in = 0;
    setup(out);
    expect(name, in);   /* emit: S = s / clip w, T = t / clip w, W = q / clip w */
    /* Leaving through x = w: t from the clipper's plane distances. */
    const GLfloat dout = clip[out][3] - clip[out][0], din = clip[in][3] - clip[in][0];
    made(2, out, in, dout / (dout - din));
    expect(name, 2);
    if (chain) {   /* the made vertex is the next plane's out end point */
        made(3, 2, in, 0.375f);
        expect(name, 3);
    }
    if (made_in) {   /* ... and its in end point */
        made(3, out, 2, 0.625f);
        expect(name, 3);
    }
    printf("mach64 ptex interp %s: PASS\n", name);
    return 0;
}
