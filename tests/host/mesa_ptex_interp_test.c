/* SPDX-License-Identifier: MIT
 * fx-d3dbeta: the shared classic core's vertex template (Mesa 7.11.2
 * src/mesa/tnl_dd/t_dd_vbtmp.h) as the drivers without projective-texture
 * vertices compile it (mga/mgavb.c, i810/i810vb.c: HAVE_PTEX_VERTICES 0,
 * HAVE_HW_DIVIDE 0, HAVE_HW_VIEWPORT 0), with the listed CiukiOS change
 * sdk/mesa/patches/0002-tnl_dd-fake-projective-texture-clip-interpolation.patch
 * (third_party/mesa-7.11.2/CORE-PATCHES.md). Run by
 * tests/host/test_mesa_ptex_interp.py against the patched copy the SDK
 * compiles (every case passes) and against the release file (the first case
 * must fail: the defect the change removes).
 *
 * A 4-component TEX0 (s, t, r, q) is emitted as u = s/q, v = t/q and
 * w = q / clip w (emit). A vertex the clipper makes between an end point
 * "out" and an end point "in" (tnl/t_vb_cliptmp.h POLY_CLIP: the clip
 * coordinates are LINTERP(t, out, in), then Render.Interp) must carry the
 * same quantities for (s, t, q) = LINTERP(t, out, in): the clip-space
 * interpolation is linear in every attribute. The vertex buffer here holds
 * one vertex inside the clip volume and one outside it (x > w), as the
 * clip test (math/m_clip_tmp.h cliptest_points4) leaves them: ClipMask set
 * and NdcPtr (0, 0, 0, 1) for the outside one; emit() writes no x, y, z or
 * w for it. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "main/mtypes.h"
#include "main/macros.h"
#include "math/m_xform.h"
#include "tnl/t_context.h"

#define TAG(x) ptex##x
#include "tnl_dd/t_dd_vertex.h"
#undef TAG

GLfloat _mesa_ubyte_to_float_color_tab[256];

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

enum { MAX_VERTS = 8, VERTEX_DWORDS = 8 };

/* The driver state the template reads (mgacontext.h's verts, vertex_size,
 * hw_viewport and tmu_source). */
static struct {
    ptexVertex verts[MAX_VERTS];   /* the store, vertex_size dwords apart */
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

/* t_dd_vb.c's provoking-vertex copies, which TAG(init) registers; unused. */
static void copy_pv_rgba4_spec5(struct gl_context *ctx, GLuint dst, GLuint src) { (void)ctx; (void)dst; (void)src; }
static void copy_pv_rgba4(struct gl_context *ctx, GLuint dst, GLuint src) { (void)ctx; (void)dst; (void)src; }
static void copy_pv_rgba3(struct gl_context *ctx, GLuint dst, GLuint src) { (void)ctx; (void)dst; (void)src; }

#define TEX0_BIT 0x2
#define RGBA_BIT 0x4
#define XYZW_BIT 0x20
#define PTEX_BIT 0x40

#define TINY_VERTEX_FORMAT      0
#define NOTEX_VERTEX_FORMAT     0
#define TEX0_VERTEX_FORMAT      1
#define TEX1_VERTEX_FORMAT      2
#define PROJ_TEX1_VERTEX_FORMAT 0
#define TEX2_VERTEX_FORMAT      0
#define TEX3_VERTEX_FORMAT      0
#define PROJ_TEX3_VERTEX_FORMAT 0

#define DO_XYZW (IND & XYZW_BIT)
#define DO_RGBA (IND & RGBA_BIT)
#define DO_SPEC 0
#define DO_FOG  0
#define DO_TEX0 (IND & TEX0_BIT)
#define DO_TEX1 0
#define DO_TEX2 0
#define DO_TEX3 0
#define DO_PTEX (IND & PTEX_BIT)

#define VERTEX ptexVertex
#define VERTEX_COLOR ptex_color_t
#define GET_VIEWPORT_MAT() state.hw_viewport
#define GET_TEXSOURCE(n) state.tmu_source[n]
#define GET_VERTEX_FORMAT() 0
#define GET_VERTEX_STORE() ((GLubyte *)state.verts)
#define GET_VERTEX_SIZE() (state.vertex_size * sizeof(GLuint))

#define HAVE_HW_VIEWPORT    0
#define HAVE_HW_DIVIDE      0
#define HAVE_RGBA_COLOR     0
#define HAVE_TINY_VERTICES  0
#define HAVE_NOTEX_VERTICES 0
#define HAVE_TEX0_VERTICES  1
#define HAVE_TEX1_VERTICES  1
#define HAVE_TEX2_VERTICES  0
#define HAVE_TEX3_VERTICES  0
#define HAVE_PTEX_VERTICES  0

#define PTEX_FALLBACK() ((void)0)

#define WGPT0 (XYZW_BIT | RGBA_BIT | TEX0_BIT | PTEX_BIT)
#define IND WGPT0
#define TAG(x) x##_wgpt0
#include "tnl_dd/t_dd_vbtmp.h"

/* Vertex i of the store, as the template addresses it. */
static ptexVertex *vtx(GLuint i)
{
    return (ptexVertex *)(GET_VERTEX_STORE() + i * GET_VERTEX_SIZE());
}

static struct gl_context ctx;
static TNLcontext tnl;
static GLfloat clip[MAX_VERTS][4], ndc[MAX_VERTS][4], tex[MAX_VERTS][4], col[MAX_VERTS][4];
static GLubyte clipmask[MAX_VERTS];
static GLvector4f clip_vec, ndc_vec, tex_vec, col_vec;

static void vec(GLvector4f *v, GLfloat (*data)[4], GLuint size)
{
    v->data = data; v->start = data[0]; v->count = MAX_VERTS; v->stride = 4 * sizeof(GLfloat); v->size = size;
}

/* Two buffer vertices, one inside the clip volume and one beyond the right
 * plane (x > w), with different q; `outside` is the index of the second. The
 * store starts as `fill`. emit() writes no x, y, z or w for the outside
 * vertex; the fake format's `pv.q1 = 0` (no TEX1) lands on dword 11, the
 * next vertex's w in this 8-dword format, so an outside vertex after the
 * first one emitted reads w 0 and only the first keeps what the store held. */
static void setup(float fill, GLuint outside)
{
    struct vertex_buffer *VB = &tnl.vb;
    static const GLfloat c[2][4] = { { 0.0f, 0.25f, 0.5f, 1.0f }, { 4.0f, -0.5f, 0.25f, 2.0f } };
    static const GLfloat q[2][4] = { { 0.2f, 0.4f, 0.0f, 2.0f }, { 1.0f, 0.6f, 0.0f, 4.0f } };
    const GLuint inside = 1 - outside;
    memset(clip, 0, sizeof(clip)); memset(ndc, 0, sizeof(ndc)); memset(tex, 0, sizeof(tex));
    for (unsigned i = 0; i < MAX_VERTS; i++)
        for (unsigned k = 0; k < VERTEX_DWORDS; k++) vtx(i)->f[k] = fill;
    memcpy(clip[inside], c[0], sizeof(c[0])); memcpy(tex[inside], q[0], sizeof(q[0]));
    memcpy(clip[outside], c[1], sizeof(c[1])); memcpy(tex[outside], q[1], sizeof(q[1]));
    for (unsigned i = 0; i < 2; i++) col[i][0] = col[i][1] = col[i][2] = col[i][3] = 1.0f;
    /* math/m_clip_tmp.h cliptest_points4 */
    clipmask[inside] = 0; ndc[inside][0] = c[0][0] / c[0][3]; ndc[inside][1] = c[0][1] / c[0][3];
    ndc[inside][2] = c[0][2] / c[0][3]; ndc[inside][3] = 1.0f / c[0][3];
    clipmask[outside] = CLIP_RIGHT_BIT; ndc[outside][0] = ndc[outside][1] = ndc[outside][2] = 0.0f;
    ndc[outside][3] = 1.0f;
    vec(&clip_vec, clip, 4); vec(&ndc_vec, ndc, 4); vec(&tex_vec, tex, 4); vec(&col_vec, col, 4);
    VB->Count = 2;
    VB->ClipPtr = &clip_vec; VB->NdcPtr = &ndc_vec; VB->ClipMask = clipmask;
    VB->AttribPtr[_TNL_ATTRIB_TEX0] = &tex_vec;
    VB->AttribPtr[_TNL_ATTRIB_COLOR0] = &col_vec;
    emit_wgpt0(&ctx, 0, 2, state.verts, GET_VERTEX_SIZE());
}

/* The clipper's step: clip coordinates of the made vertex, then Interp;
 * the attributes it must carry, interpolated the same way. */
static void made(GLuint dst, GLuint out, GLuint in, GLfloat t, GLfloat attr[MAX_VERTS][4])
{
    for (unsigned k = 0; k < 4; k++) {
        clip[dst][k] = LINTERP(t, clip[out][k], clip[in][k]);
        attr[dst][k] = LINTERP(t, attr[out][k], attr[in][k]);
    }
    interp_wgpt0(&ctx, t, dst, out, in, GL_TRUE);
}

static int close_to(GLfloat got, GLfloat want)
{
    return isfinite(got) && fabsf(got - want) <= 1e-5f * (1.0f + fabsf(want));
}

static void expect(const char *name, GLuint i, GLfloat attr[MAX_VERTS][4])
{
    const ptexVertex *v = vtx(i);
    const GLfloat q = attr[i][3], w = clip[i][3];
    if (!close_to(v->v.x, clip[i][0] / w) || !close_to(v->v.y, clip[i][1] / w) || !close_to(v->v.z, clip[i][2] / w) ||
        !close_to(v->v.w, q / w) || !close_to(v->v.u0, attr[i][0] / q) || !close_to(v->v.v0, attr[i][1] / q)) {
        fprintf(stderr, "FAIL %s vertex %u: x %g y %g z %g w %g u %g v %g; want %g %g %g %g %g %g\n", name, i,
                v->v.x, v->v.y, v->v.z, v->v.w, v->v.u0, v->v.v0, clip[i][0] / w, clip[i][1] / w, clip[i][2] / w,
                q / w, attr[i][0] / q, attr[i][1] / q);
        exit(1);
    }
}

int main(int argc, char **argv)
{
    GLfloat attr[MAX_VERTS][4];
    const char *name = argc > 1 ? argv[1] : "";
    for (unsigned i = 0; i < 256; i++) _mesa_ubyte_to_float_color_tab[i] = i / 255.0f;
    ctx.swtnl_context = &tnl;
    state.hw_viewport[0] = state.hw_viewport[5] = state.hw_viewport[10] = 1.0f;
    init_wgpt0();
    state.vertex_size = setup_tab[WGPT0].vertex_size;
    CHECK(state.vertex_size == VERTEX_DWORDS);
    const int clipped = !strcmp(name, "clipped"), chain = !strcmp(name, "chain"), made_in = !strcmp(name, "made-in");
    const int stale = !strcmp(name, "stale");
    if (!clipped && !chain && !made_in && !stale) {
        fprintf(stderr, "usage: %s clipped|chain|made-in|stale\n", argv[0]);
        return 2;
    }
    /* "stale": the outside vertex is the first emitted and the store held
     * another vertex there; otherwise a fresh store, outside vertex second. */
    const GLuint out = stale ? 0 : 1, in = 1 - out;
    setup(stale ? 123.0f : 0.0f, out);
    memcpy(attr, tex, sizeof(attr));
    expect(name, in, attr);   /* emit: u = s/q, v = t/q, w = q / clip w */
    /* Leaving through x = w: t from the clipper's plane distances. */
    const GLfloat dout = clip[out][3] - clip[out][0], din = clip[in][3] - clip[in][0];
    made(2, out, in, dout / (dout - din), attr);
    expect(name, 2, attr);
    if (chain) {   /* the made vertex is the next plane's out end point */
        made(3, 2, in, 0.375f, attr);
        expect(name, 3, attr);
    }
    if (made_in) {   /* ... and its in end point */
        made(3, out, 2, 0.625f, attr);
        expect(name, 3, attr);
    }
    printf("ptex interp %s: PASS\n", name);
    return 0;
}
