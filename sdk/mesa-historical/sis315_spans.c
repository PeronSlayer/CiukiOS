/* SPDX-License-Identifier: MIT
 * CiukiOS addition (fx-sis315 round 3): Mesa 6.5.3 renderbuffers over the SiS 315/330 surfaces.
 * See sis315_spans.h. The depth conversions follow docs/design/sis315-3d-commands.md 6.2 (the
 * ICD's own 2D clear values and its CPU read-back decode the Z32 word); the 24/8 depth field in
 * the stencil layout is the Z32 word shifted right by two, the conversion sisgl.dll applies to
 * its depth buffer at the first stencil use (round 4; the chip's own reading is E10).
 */
#include "sis315_spans.h"
#include "glheader.h"
#include "renderbuffer.h"
#include <errno.h>
#include <string.h>

#define DEPTH24_MAX 0xffffffu

static unsigned char *at(struct gl_renderbuffer *rb, GLint x, GLint y)
{
    struct sis315_rb *r = (struct sis315_rb *)rb;
    const struct sis315_planes *p = r->planes;
    if (x < 0 || y < 0 || (GLuint)x >= p->width || (GLuint)y >= p->height) return NULL;
    return p->address(p->ctx, r->plane, (unsigned)x, p->height - 1u - (unsigned)y);
}
static uint32_t ld32(const unsigned char *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static void st32(unsigned char *p, uint32_t v) { memcpy(p, &v, 4); }
static uint16_t ld16(const unsigned char *p) { uint16_t v; memcpy(&v, p, 2); return v; }
static void st16(unsigned char *p, uint16_t v) { memcpy(p, &v, 2); }
static int wide(struct gl_renderbuffer *rb) { return ((struct sis315_rb *)rb)->planes->colour_bpp == 32; }

/* ---- colour ---------------------------------------------------------------------------- */

static void cget(struct gl_renderbuffer *rb, const unsigned char *p, GLubyte out[4])
{
    if (wide(rb)) {
        uint32_t v = ld32(p);
        out[0] = (GLubyte)(v >> 16); out[1] = (GLubyte)(v >> 8); out[2] = (GLubyte)v; out[3] = (GLubyte)(v >> 24);
    } else {
        unsigned v = ld16(p), r = v >> 11, g = (v >> 5) & 63u, b = v & 31u;
        out[0] = (GLubyte)(r << 3 | r >> 2); out[1] = (GLubyte)(g << 2 | g >> 4); out[2] = (GLubyte)(b << 3 | b >> 2);
        out[3] = 255;
    }
}
static void cput(struct gl_renderbuffer *rb, unsigned char *p, const GLubyte *c, int alpha)
{
    if (wide(rb)) st32(p, (uint32_t)(alpha ? c[3] : 255u) << 24 | (uint32_t)c[0] << 16 | (uint32_t)c[1] << 8 | c[2]);
    else st16(p, (uint16_t)((c[0] >> 3) << 11 | (c[1] >> 2) << 5 | c[2] >> 3));
}
static void c_get_row(GLcontext *ctx, struct gl_renderbuffer *rb, GLuint n, GLint x, GLint y, void *values)
{
    GLubyte (*out)[4] = values; (void)ctx;
    for (GLuint i = 0; i < n; ++i) { unsigned char *p = at(rb, x + (GLint)i, y); if (p) cget(rb, p, out[i]); }
}
static void c_get_values(GLcontext *ctx, struct gl_renderbuffer *rb, GLuint n, const GLint x[], const GLint y[], void *values)
{
    GLubyte (*out)[4] = values; (void)ctx;
    for (GLuint i = 0; i < n; ++i) { unsigned char *p = at(rb, x[i], y[i]); if (p) cget(rb, p, out[i]); }
}
static void c_put_row(GLcontext *ctx, struct gl_renderbuffer *rb, GLuint n, GLint x, GLint y, const void *values,
                      const GLubyte *mask)
{
    const GLubyte (*in)[4] = values; (void)ctx;
    for (GLuint i = 0; i < n; ++i)
        if (!mask || mask[i]) { unsigned char *p = at(rb, x + (GLint)i, y); if (p) cput(rb, p, in[i], 1); }
}
static void c_put_row_rgb(GLcontext *ctx, struct gl_renderbuffer *rb, GLuint n, GLint x, GLint y, const void *values,
                          const GLubyte *mask)
{
    const GLubyte (*in)[3] = values; (void)ctx;
    for (GLuint i = 0; i < n; ++i)
        if (!mask || mask[i]) { unsigned char *p = at(rb, x + (GLint)i, y); if (p) cput(rb, p, in[i], 0); }
}
static void c_put_mono_row(GLcontext *ctx, struct gl_renderbuffer *rb, GLuint n, GLint x, GLint y, const void *value,
                           const GLubyte *mask)
{
    (void)ctx;
    for (GLuint i = 0; i < n; ++i)
        if (!mask || mask[i]) { unsigned char *p = at(rb, x + (GLint)i, y); if (p) cput(rb, p, value, 1); }
}
static void c_put_values(GLcontext *ctx, struct gl_renderbuffer *rb, GLuint n, const GLint x[], const GLint y[],
                         const void *values, const GLubyte *mask)
{
    const GLubyte (*in)[4] = values; (void)ctx;
    for (GLuint i = 0; i < n; ++i)
        if (!mask || mask[i]) { unsigned char *p = at(rb, x[i], y[i]); if (p) cput(rb, p, in[i], 1); }
}
static void c_put_mono_values(GLcontext *ctx, struct gl_renderbuffer *rb, GLuint n, const GLint x[], const GLint y[],
                              const void *value, const GLubyte *mask)
{
    (void)ctx;
    for (GLuint i = 0; i < n; ++i)
        if (!mask || mask[i]) { unsigned char *p = at(rb, x[i], y[i]); if (p) cput(rb, p, value, 1); }
}

/* ---- depth ---------------------------------------------------------------------------- */

/* The 24/8 surface reads as Z32 until its first stencil use. */
static enum sis315_depth mode(struct gl_renderbuffer *rb)
{
    const struct sis315_planes *p = ((struct sis315_rb *)rb)->planes;
    return p->depth_mode == SIS315_Z24S8 && !p->stencil_layout ? SIS315_Z32 : p->depth_mode;
}

/* Mesa's value (16-bit raw, or 24-bit linear) of a depth word. */
static GLuint zget(struct gl_renderbuffer *rb, const unsigned char *p)
{
    double f;
    switch (mode(rb)) {
    case SIS315_Z16: return ld16(p);
    case SIS315_Z32: f = sis315_depth32_decode(ld32(p)); break;
    default: f = sis315_depth32_decode((ld32(p) & 0x00ffffffu) << 2); break;
    }
    f = f < 0 ? 0 : f > 1 ? 1 : f;
    return (GLuint)(f * DEPTH24_MAX + .5);
}
static void zput(struct gl_renderbuffer *rb, unsigned char *p, GLuint v)
{
    uint32_t w;
    float f;
    /* Round 6: swrast writes back the whole row it read even where the depth test left it (depth
     * mask off, failed fragments); a word that reads back as the same value is left as it is, so
     * that this read-modify-write cannot requantise depth or touch other bits. */
    if (zget(rb, p) == v) return;
    if (mode(rb) == SIS315_Z16) { st16(p, (uint16_t)v); return; }
    f = (float)((double)(v > DEPTH24_MAX ? DEPTH24_MAX : v) / DEPTH24_MAX);
    w = ld32(p);
    if (mode(rb) == SIS315_Z32) st32(p, (w & ~0x03ffffffu) | sis315_depth32_encode(f));
    else st32(p, (w & 0xff000000u) | (sis315_depth32_encode(f) >> 2));
}
static void zstore(struct gl_renderbuffer *rb, void *values, GLuint i, GLuint v)
{
    if (mode(rb) == SIS315_Z16) ((GLushort *)values)[i] = (GLushort)v;
    else ((GLuint *)values)[i] = v;
}
static GLuint zload(struct gl_renderbuffer *rb, const void *values, GLuint i)
{
    return mode(rb) == SIS315_Z16 ? ((const GLushort *)values)[i] : ((const GLuint *)values)[i];
}
static void z_get_row(GLcontext *ctx, struct gl_renderbuffer *rb, GLuint n, GLint x, GLint y, void *values)
{
    (void)ctx;
    for (GLuint i = 0; i < n; ++i) { unsigned char *p = at(rb, x + (GLint)i, y); zstore(rb, values, i, p ? zget(rb, p) : 0); }
}
static void z_get_values(GLcontext *ctx, struct gl_renderbuffer *rb, GLuint n, const GLint x[], const GLint y[], void *values)
{
    (void)ctx;
    for (GLuint i = 0; i < n; ++i) { unsigned char *p = at(rb, x[i], y[i]); zstore(rb, values, i, p ? zget(rb, p) : 0); }
}
static void z_put_row(GLcontext *ctx, struct gl_renderbuffer *rb, GLuint n, GLint x, GLint y, const void *values,
                      const GLubyte *mask)
{
    (void)ctx;
    for (GLuint i = 0; i < n; ++i)
        if (!mask || mask[i]) { unsigned char *p = at(rb, x + (GLint)i, y); if (p) zput(rb, p, zload(rb, values, i)); }
}
static void z_put_mono_row(GLcontext *ctx, struct gl_renderbuffer *rb, GLuint n, GLint x, GLint y, const void *value,
                           const GLubyte *mask)
{
    GLuint v = zload(rb, value, 0); (void)ctx;
    for (GLuint i = 0; i < n; ++i)
        if (!mask || mask[i]) { unsigned char *p = at(rb, x + (GLint)i, y); if (p) zput(rb, p, v); }
}
static void z_put_values(GLcontext *ctx, struct gl_renderbuffer *rb, GLuint n, const GLint x[], const GLint y[],
                         const void *values, const GLubyte *mask)
{
    (void)ctx;
    for (GLuint i = 0; i < n; ++i)
        if (!mask || mask[i]) { unsigned char *p = at(rb, x[i], y[i]); if (p) zput(rb, p, zload(rb, values, i)); }
}
static void z_put_mono_values(GLcontext *ctx, struct gl_renderbuffer *rb, GLuint n, const GLint x[], const GLint y[],
                              const void *value, const GLubyte *mask)
{
    GLuint v = zload(rb, value, 0); (void)ctx;
    for (GLuint i = 0; i < n; ++i)
        if (!mask || mask[i]) { unsigned char *p = at(rb, x[i], y[i]); if (p) zput(rb, p, v); }
}

/* ---- stencil (Z24S8 bits 31:24) -------------------------------------------------------- */

/* Round 6: the stencil is bits 31:24 of the word in both layouts. Before the first stencil use (the
 * 32-bit layout) sisgl.dll's CPU pixel path still reads and writes the stencil there: glDrawPixels
 * and glCopyPixels of GL_STENCIL_INDEX replace the top byte under the write mask and keep bits
 * 23:0, glReadPixels returns it [C:zpx/v_*]. The ICD's stencil clear emits nothing in that layout
 * (round 5; sis315_render.c keeps it from Mesa). */
static unsigned char *sat(struct gl_renderbuffer *rb, GLint x, GLint y)
{
    return at(rb, x, y);
}

static void s_get_row(GLcontext *ctx, struct gl_renderbuffer *rb, GLuint n, GLint x, GLint y, void *values)
{
    GLubyte *out = values; (void)ctx;
    for (GLuint i = 0; i < n; ++i) { unsigned char *p = sat(rb, x + (GLint)i, y); out[i] = p ? p[3] : 0; }
}
static void s_get_values(GLcontext *ctx, struct gl_renderbuffer *rb, GLuint n, const GLint x[], const GLint y[], void *values)
{
    GLubyte *out = values; (void)ctx;
    for (GLuint i = 0; i < n; ++i) { unsigned char *p = sat(rb, x[i], y[i]); out[i] = p ? p[3] : 0; }
}
static void s_put_row(GLcontext *ctx, struct gl_renderbuffer *rb, GLuint n, GLint x, GLint y, const void *values,
                      const GLubyte *mask)
{
    const GLubyte *in = values; (void)ctx;
    for (GLuint i = 0; i < n; ++i)
        if (!mask || mask[i]) { unsigned char *p = sat(rb, x + (GLint)i, y); if (p) p[3] = in[i]; }
}
static void s_put_mono_row(GLcontext *ctx, struct gl_renderbuffer *rb, GLuint n, GLint x, GLint y, const void *value,
                           const GLubyte *mask)
{
    GLubyte v = *(const GLubyte *)value; (void)ctx;
    for (GLuint i = 0; i < n; ++i)
        if (!mask || mask[i]) { unsigned char *p = sat(rb, x + (GLint)i, y); if (p) p[3] = v; }
}
static void s_put_values(GLcontext *ctx, struct gl_renderbuffer *rb, GLuint n, const GLint x[], const GLint y[],
                         const void *values, const GLubyte *mask)
{
    const GLubyte *in = values; (void)ctx;
    for (GLuint i = 0; i < n; ++i)
        if (!mask || mask[i]) { unsigned char *p = sat(rb, x[i], y[i]); if (p) p[3] = in[i]; }
}
static void s_put_mono_values(GLcontext *ctx, struct gl_renderbuffer *rb, GLuint n, const GLint x[], const GLint y[],
                              const void *value, const GLubyte *mask)
{
    GLubyte v = *(const GLubyte *)value; (void)ctx;
    for (GLuint i = 0; i < n; ++i)
        if (!mask || mask[i]) { unsigned char *p = sat(rb, x[i], y[i]); if (p) p[3] = v; }
}

/* ---- records ---------------------------------------------------------------------------- */

static GLboolean storage(GLcontext *ctx, struct gl_renderbuffer *rb, GLenum format, GLuint w, GLuint h)
{
    struct sis315_rb *r = (struct sis315_rb *)rb;
    (void)ctx; (void)format;
    if (w > r->planes->width || h > r->planes->height) return GL_FALSE;
    rb->Width = w;
    rb->Height = h;
    return GL_TRUE;
}
static void *no_pointer(GLcontext *ctx, struct gl_renderbuffer *rb, GLint x, GLint y)
{ (void)ctx; (void)rb; (void)x; (void)y; return NULL; }
static void no_delete(struct gl_renderbuffer *rb) { (void)rb; } /* embedded in the platform's record */

static int start(struct sis315_rb *r, const struct sis315_planes *p, unsigned plane)
{
    if (!r || !p || !p->address || !p->width || !p->height || (p->colour_bpp != 16 && p->colour_bpp != 32) ||
        (unsigned)p->depth_mode > SIS315_Z24S8 || plane > 2)
        return -EINVAL;
    memset(r, 0, sizeof *r);
    _mesa_init_renderbuffer(&r->base, 0);
    r->planes = p;
    r->plane = plane;
    r->base.Delete = no_delete;
    r->base.AllocStorage = storage;
    r->base.GetPointer = no_pointer;
    return 0;
}

int sis315_rb_colour(struct sis315_rb *r, const struct sis315_planes *p, unsigned plane)
{
    struct gl_renderbuffer *rb = &r->base;
    if (plane > 1 || start(r, p, plane)) return -EINVAL;
    rb->InternalFormat = rb->_ActualFormat = p->colour_bpp == 32 ? GL_RGBA8 : GL_RGB5;
    rb->_BaseFormat = GL_RGBA;
    rb->DataType = GL_UNSIGNED_BYTE;
    rb->RedBits = p->colour_bpp == 32 ? 8 : 5;
    rb->GreenBits = p->colour_bpp == 32 ? 8 : 6;
    rb->BlueBits = p->colour_bpp == 32 ? 8 : 5;
    rb->AlphaBits = p->colour_bpp == 32 ? 8 : 0;
    rb->GetRow = c_get_row; rb->GetValues = c_get_values; rb->PutRow = c_put_row; rb->PutRowRGB = c_put_row_rgb;
    rb->PutMonoRow = c_put_mono_row; rb->PutValues = c_put_values; rb->PutMonoValues = c_put_mono_values;
    return 0;
}

int sis315_rb_depth(struct sis315_rb *r, const struct sis315_planes *p)
{
    struct gl_renderbuffer *rb = &r->base;
    if (start(r, p, 2)) return -EINVAL;
    rb->_BaseFormat = GL_DEPTH_COMPONENT;
    if (p->depth_mode == SIS315_Z16) {
        rb->InternalFormat = rb->_ActualFormat = GL_DEPTH_COMPONENT16;
        rb->DataType = GL_UNSIGNED_SHORT;
        rb->DepthBits = 16;
    } else {
        rb->InternalFormat = rb->_ActualFormat = GL_DEPTH_COMPONENT24;
        rb->DataType = GL_UNSIGNED_INT;
        rb->DepthBits = 24;
    }
    rb->GetRow = z_get_row; rb->GetValues = z_get_values; rb->PutRow = z_put_row;
    rb->PutMonoRow = z_put_mono_row; rb->PutValues = z_put_values; rb->PutMonoValues = z_put_mono_values;
    return 0;
}

int sis315_rb_stencil(struct sis315_rb *r, const struct sis315_planes *p)
{
    struct gl_renderbuffer *rb = &r->base;
    if (!p || p->depth_mode != SIS315_Z24S8 || start(r, p, 2)) return -EINVAL;
    rb->InternalFormat = rb->_ActualFormat = GL_STENCIL_INDEX8_EXT;
    rb->_BaseFormat = GL_STENCIL_INDEX;
    rb->DataType = GL_UNSIGNED_BYTE;
    rb->StencilBits = 8;
    rb->GetRow = s_get_row; rb->GetValues = s_get_values; rb->PutRow = s_put_row;
    rb->PutMonoRow = s_put_mono_row; rb->PutValues = s_put_values; rb->PutMonoValues = s_put_mono_values;
    return 0;
}

int sis315_planes_stencil_layout(struct sis315_planes *p)
{
    if (!p || !p->address || p->depth_mode != SIS315_Z24S8) return -EINVAL;
    if (p->stencil_layout) return 0;
    for (unsigned row = 0; row < p->height; ++row)
        for (unsigned x = 0; x < p->width; ++x) {
            unsigned char *w = p->address(p->ctx, 2, x, row);
            st32(w, ld32(w) >> 2);
        }
    p->stencil_layout = 1;
    return 0;
}

unsigned sis315_visual_depth_bits(enum sis315_depth m) { return m == SIS315_Z16 ? 16u : 24u; }
