/* SPDX-License-Identifier: GPL-2.0-only
 * fx-chromeh6 part 6 (review r1 finding 2, lead decision 2): a reference
 * evaluator for DRM_IOCTL_CHROME9_DRAW_FRAGMENT_PROGRAM, the generic
 * fragment-program ABI of third_party/via-chrome9-f27a5925/mesa/include/
 * drm-uapi/chrome9_drm.h ("Generic fragment-program ABI", version 1:
 * straight-line semantic records). The VX900 model verifies the command
 * stream the kernel builds from a draw but rasterizes no triangle; the e2e
 * harness (gallium_chrome9_e2e_test.c) runs this evaluator on every draw
 * the kernel accepted, writing what the program computes into the
 * destination object as the GPU would (through the GART: plain pages into
 * memory behind the CPU cache, snooped pages through it), so the pixels the
 * owner then presents are checked against the texels and the GL rules.
 *
 * What it models, from the ABI header:
 *   - vertices: post-viewport RHW records, x/y in signed 16.16 window
 *     pixels, row 0 the top row; pixel (x, y) is sampled at (x, y), the
 *     Direct3D 9 pixel centre (the driver subtracts 0.5 from GL window
 *     coordinates when half_pixel_center is set, chrome9_draw.c), with the
 *     Direct3D top-left fill rule for centres on an edge ("Rasterization
 *     Rules (Direct3D 9)");
 *   - varyings T0..T7 (IEEE single) and the PRIMARY colour (normalized
 *     D3DCOLOR) interpolated perspective-correct with rhw;
 *   - the ALU set MOV..FRC with source swizzles (ONE, ZERO), NEG, the
 *     destination writemask and DEST_SAT; scalar ops (EXP2, LOG2, RCP,
 *     RSQ) read lane 0 of the swizzled source and replicate (the Direct3D
 *     ps_2_0 replicate-swizzle rule); CMP is src0 >= 0 ? src1 : src2 per
 *     lane; KILL discards when any lane of its TEMP is negative;
 *   - TEX of a 2D texture, BGRA8888/BGRX8888, NEAREST, one level, linear
 *     or FRAGMENT_TEXTURE_FLAG_TILED (32-byte x 8-row tiles of 256 bytes),
 *     CLAMP_TO_EDGE/REPEAT/MIRRORED_REPEAT, TEX_PROJECT;
 *   - the colour write: BGRX8888/BGRA8888, clamp to [0, 1], round to
 *     nearest byte, the blend state's colour mask; scissor (half open);
 *     rows from PAGE_SIZE, or destination_offset for an EXTENDED target;
 *     DESTINATION_TILED.
 * A depth-buffered draw is modelled only with DEPTH_FUNC ALWAYS (a clear:
 * its colour does not depend on depth; the depth values themselves are not
 * modelled). A draw using anything else (another depth function, stencil,
 * blending, alpha test, queries, other formats, filters or targets) is
 * refused before any write with the feature named, and the harness counts
 * it. */
#ifndef CHROME9_FRAGMENT_REF_H
#define CHROME9_FRAGMENT_REF_H

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

struct c9ref_memory {
    /* The bytes of object `handle` at `offset` as the GPU reads and writes
     * them; false: the object or range is not reachable (refuses the draw). */
    bool (*read)(void *ctx, uint32_t handle, uint64_t offset, void *out, unsigned bytes);
    bool (*write)(void *ctx, uint32_t handle, uint64_t offset, const void *in, unsigned bytes);
    /* The destination's bytes for a masked write (the engine's own
     * read-modify-write, not a read of memory the CPU wrote). */
    bool (*read_destination)(void *ctx, uint32_t handle, uint64_t offset, void *out, unsigned bytes);
    void *ctx;
};

struct c9ref_result {
    unsigned pixels;     /* colour writes */
    unsigned killed;     /* fragments KILL discarded */
    const char *unsupported;
};

#define C9REF_TEMPS 64u
#define C9REF_PAGE 4096u

static float c9ref_f(uint32_t bits)
{
    float f;
    memcpy(&f, &bits, 4);
    return f;
}

static bool c9ref_refuse(struct c9ref_result *r, const char *what)
{
    if (!r->unsupported) r->unsupported = what;
    return false;
}

/* Byte offset of texel or pixel (x, y) of a linear or tiled surface. */
static uint64_t c9ref_at(uint64_t base, uint32_t pitch, bool tiled, uint32_t x, uint32_t y)
{
    if (!tiled) return base + (uint64_t)y * pitch + (uint64_t)x * 4u;
    return base + (uint64_t)(y >> 3) * pitch * 8u + (uint64_t)(x * 4u >> 5) * 256u + (y & 7u) * 32u + (x * 4u & 31u);
}

static int c9ref_wrap(int i, int n, uint32_t mode)
{
    switch (mode) {
    case DRM_CHROME9_TEXTURE_WRAP_REPEAT:
        i %= n;
        return i < 0 ? i + n : i;
    case DRM_CHROME9_TEXTURE_WRAP_MIRRORED_REPEAT: {
        int period = 2 * n, m = i % period;
        if (m < 0) m += period;
        return m < n ? m : period - 1 - m;
    }
    default: /* CLAMP_TO_EDGE */
        return i < 0 ? 0 : i >= n ? n - 1 : i;
    }
}

static bool c9ref_texture_ok(const struct drm_chrome9_fragment_texture_state *t, struct c9ref_result *r)
{
    if (t->target != DRM_CHROME9_FRAGMENT_TARGET_2D) return c9ref_refuse(r, "texture target other than 2D");
    if (t->format != DRM_CHROME9_FRAGMENT_TEXTURE_BGRA8888 && t->format != DRM_CHROME9_FRAGMENT_TEXTURE_BGRX8888)
        return c9ref_refuse(r, "texture format other than BGRA8888/BGRX8888");
    if (t->min_filter != DRM_CHROME9_TEXTURE_FILTER_NEAREST || t->mag_filter != DRM_CHROME9_TEXTURE_FILTER_NEAREST)
        return c9ref_refuse(r, "texture filter other than NEAREST");
    if (t->first_level || (t->last_level && t->mip_filter != DRM_CHROME9_TEXTURE_MIP_FILTER_NONE))
        return c9ref_refuse(r, "mipmapped texture");
    if (t->flags & ~(uint32_t)DRM_CHROME9_FRAGMENT_TEXTURE_FLAG_TILED) return c9ref_refuse(r, "texture flags");
    for (unsigned w = 0; w < 2; w++) {
        uint32_t mode = w ? t->wrap_t : t->wrap_s;
        if (mode != DRM_CHROME9_TEXTURE_WRAP_CLAMP_TO_EDGE && mode != DRM_CHROME9_TEXTURE_WRAP_REPEAT &&
            mode != DRM_CHROME9_TEXTURE_WRAP_MIRRORED_REPEAT)
            return c9ref_refuse(r, "texture wrap mode");
    }
    if (!t->width || !t->height || t->level_pitch[0] < t->width * 4u) return c9ref_refuse(r, "texture size");
    return true;
}

static bool c9ref_sample(const struct drm_chrome9_fragment_texture_state *t, const struct c9ref_memory *mem,
                         const float c[4], bool project, float out[4])
{
    float s = c[0], u = c[1];
    if (project) { s /= c[3]; u /= c[3]; }
    int i = c9ref_wrap((int)floorf(s * (float)t->width), (int)t->width, t->wrap_s);
    int j = c9ref_wrap((int)floorf(u * (float)t->height), (int)t->height, t->wrap_t);
    uint32_t v;
    if (!mem->read(mem->ctx, t->handle,
                   c9ref_at(t->level_offset[0], t->level_pitch[0], t->flags & DRM_CHROME9_FRAGMENT_TEXTURE_FLAG_TILED,
                            (uint32_t)i, (uint32_t)j),
                   &v, 4))
        return false;
    out[0] = (float)(v >> 16 & 0xffu) / 255.0f;
    out[1] = (float)(v >> 8 & 0xffu) / 255.0f;
    out[2] = (float)(v & 0xffu) / 255.0f;
    out[3] = t->format == DRM_CHROME9_FRAGMENT_TEXTURE_BGRX8888 ? 1.0f : (float)(v >> 24) / 255.0f;
    return true;
}

struct c9ref_fragment {
    float varying[DRM_CHROME9_FRAGMENT_MAX_VARYINGS][4];
    float primary[4];
    float position[4];
};

static bool c9ref_source(const struct drm_chrome9_fragment_source *s, const struct c9ref_fragment *frag,
                         const float temp[C9REF_TEMPS][4], const uint32_t (*constants)[4], unsigned constant_count,
                         struct c9ref_result *r, float out[4])
{
    const float *v;
    float k[4];
    switch (s->file) {
    case DRM_CHROME9_FRAGMENT_FILE_TEMP:
        if (s->index >= C9REF_TEMPS) return c9ref_refuse(r, "TEMP index");
        v = temp[s->index];
        break;
    case DRM_CHROME9_FRAGMENT_FILE_VARYING:
        if (s->index >= DRM_CHROME9_FRAGMENT_MAX_VARYINGS) return c9ref_refuse(r, "VARYING index");
        v = frag->varying[s->index];
        break;
    case DRM_CHROME9_FRAGMENT_FILE_CONSTANT:
        if (s->index >= constant_count) return c9ref_refuse(r, "CONSTANT index");
        for (unsigned l = 0; l < 4; l++) k[l] = c9ref_f(constants[s->index][l]);
        v = k;
        break;
    case DRM_CHROME9_FRAGMENT_FILE_POSITION:
        for (unsigned l = 0; l < 4; l++)
            if (s->swizzle[l] == DRM_CHROME9_FRAGMENT_SWIZZLE_Z || s->swizzle[l] == DRM_CHROME9_FRAGMENT_SWIZZLE_W)
                return c9ref_refuse(r, "POSITION z/w");
        v = frag->position;
        break;
    case DRM_CHROME9_FRAGMENT_FILE_PRIMARY:
        v = frag->primary;
        break;
    default:
        return c9ref_refuse(r, "source file");
    }
    if (s->modifier & ~(unsigned)DRM_CHROME9_FRAGMENT_MOD_NEG) return c9ref_refuse(r, "source modifier");
    for (unsigned l = 0; l < 4; l++) {
        uint8_t w = s->swizzle[l];
        float x = w <= DRM_CHROME9_FRAGMENT_SWIZZLE_W ? v[w] : w == DRM_CHROME9_FRAGMENT_SWIZZLE_ONE ? 1.0f : 0.0f;
        if (w > DRM_CHROME9_FRAGMENT_SWIZZLE_ZERO) return c9ref_refuse(r, "swizzle");
        out[l] = (s->modifier & DRM_CHROME9_FRAGMENT_MOD_NEG) ? -x : x;
    }
    return true;
}

/* One fragment: false with r->unsupported on a refusal; *kill set when
 * KILL discards it; colour the COLOR register. */
static bool c9ref_run(const struct drm_chrome9_draw_fragment_program *f,
                      const struct drm_chrome9_fragment_instruction *code, const uint32_t (*constants)[4],
                      const struct drm_chrome9_fragment_texture_state *textures, const struct c9ref_memory *mem,
                      const struct c9ref_fragment *frag, struct c9ref_result *r, bool *kill, float colour[4],
                      bool *coloured)
{
    float temp[C9REF_TEMPS][4];
    memset(temp, 0, sizeof(temp));
    *kill = false;
    *coloured = false;
    for (unsigned i = 0; i < f->instruction_count; i++) {
        const struct drm_chrome9_fragment_instruction *in = &code[i];
        float a[4] = {0}, b[4] = {0}, c[4] = {0}, d[4];
        unsigned sources = in->op == DRM_CHROME9_FRAGMENT_OP_MAD || in->op == DRM_CHROME9_FRAGMENT_OP_CMP ? 3
                         : in->op == DRM_CHROME9_FRAGMENT_OP_MOV || in->op == DRM_CHROME9_FRAGMENT_OP_EXP2 ||
                           in->op == DRM_CHROME9_FRAGMENT_OP_LOG2 || in->op == DRM_CHROME9_FRAGMENT_OP_RCP ||
                           in->op == DRM_CHROME9_FRAGMENT_OP_RSQ || in->op == DRM_CHROME9_FRAGMENT_OP_ABS ||
                           in->op == DRM_CHROME9_FRAGMENT_OP_FRC || in->op == DRM_CHROME9_FRAGMENT_OP_TEX ||
                           in->op == DRM_CHROME9_FRAGMENT_OP_KILL ? 1 : 2;
        float *src[3] = { a, b, c };
        for (unsigned s = 0; s < sources; s++)
            if (!c9ref_source(&in->src[s], frag, (const float (*)[4])temp, constants, f->constant_count, r, src[s]))
                return false;
        switch (in->op) {
        case DRM_CHROME9_FRAGMENT_OP_MOV: memcpy(d, a, sizeof(d)); break;
        case DRM_CHROME9_FRAGMENT_OP_MUL: for (unsigned l = 0; l < 4; l++) d[l] = a[l] * b[l]; break;
        case DRM_CHROME9_FRAGMENT_OP_ADD: for (unsigned l = 0; l < 4; l++) d[l] = a[l] + b[l]; break;
        case DRM_CHROME9_FRAGMENT_OP_SUB: for (unsigned l = 0; l < 4; l++) d[l] = a[l] - b[l]; break;
        case DRM_CHROME9_FRAGMENT_OP_MAD: for (unsigned l = 0; l < 4; l++) d[l] = a[l] * b[l] + c[l]; break;
        case DRM_CHROME9_FRAGMENT_OP_MIN: for (unsigned l = 0; l < 4; l++) d[l] = a[l] < b[l] ? a[l] : b[l]; break;
        case DRM_CHROME9_FRAGMENT_OP_MAX: for (unsigned l = 0; l < 4; l++) d[l] = a[l] > b[l] ? a[l] : b[l]; break;
        case DRM_CHROME9_FRAGMENT_OP_DP3: d[0] = a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; d[1] = d[2] = d[3] = d[0]; break;
        case DRM_CHROME9_FRAGMENT_OP_DP4:
            d[0] = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
            d[1] = d[2] = d[3] = d[0];
            break;
        case DRM_CHROME9_FRAGMENT_OP_EXP2: d[0] = exp2f(a[0]); d[1] = d[2] = d[3] = d[0]; break;
        case DRM_CHROME9_FRAGMENT_OP_LOG2: d[0] = log2f(fabsf(a[0])); d[1] = d[2] = d[3] = d[0]; break;
        case DRM_CHROME9_FRAGMENT_OP_RCP: d[0] = 1.0f / a[0]; d[1] = d[2] = d[3] = d[0]; break;
        case DRM_CHROME9_FRAGMENT_OP_RSQ: d[0] = 1.0f / sqrtf(fabsf(a[0])); d[1] = d[2] = d[3] = d[0]; break;
        case DRM_CHROME9_FRAGMENT_OP_ABS: for (unsigned l = 0; l < 4; l++) d[l] = fabsf(a[l]); break;
        case DRM_CHROME9_FRAGMENT_OP_CMP: for (unsigned l = 0; l < 4; l++) d[l] = a[l] >= 0.0f ? b[l] : c[l]; break;
        case DRM_CHROME9_FRAGMENT_OP_FRC: for (unsigned l = 0; l < 4; l++) d[l] = a[l] - floorf(a[l]); break;
        case DRM_CHROME9_FRAGMENT_OP_TEX:
            if (in->sampler >= f->texture_count) return c9ref_refuse(r, "TEX sampler");
            if (in->flags & ~(unsigned)DRM_CHROME9_FRAGMENT_TEX_PROJECT) return c9ref_refuse(r, "TEX flags");
            if (!c9ref_sample(&textures[in->sampler], mem, a, in->flags & DRM_CHROME9_FRAGMENT_TEX_PROJECT, d))
                return c9ref_refuse(r, "texture memory");
            break;
        case DRM_CHROME9_FRAGMENT_OP_KILL:
            for (unsigned l = 0; l < 4; l++) *kill |= a[l] < 0.0f;
            continue;
        default:
            return c9ref_refuse(r, "opcode");
        }
        if (in->dst.modifier & DRM_CHROME9_FRAGMENT_DEST_SAT)
            for (unsigned l = 0; l < 4; l++) d[l] = d[l] < 0.0f ? 0.0f : d[l] > 1.0f ? 1.0f : d[l];
        if (in->dst.modifier & ~(unsigned)DRM_CHROME9_FRAGMENT_DEST_SAT) return c9ref_refuse(r, "destination modifier");
        float *out;
        if (in->dst.file == DRM_CHROME9_FRAGMENT_DEST_TEMP) {
            if (in->dst.index >= C9REF_TEMPS) return c9ref_refuse(r, "TEMP destination index");
            out = temp[in->dst.index];
        } else if (in->dst.file == DRM_CHROME9_FRAGMENT_DEST_COLOR && !in->dst.index) {
            out = colour;
            *coloured = true;
        } else {
            return c9ref_refuse(r, "destination file");
        }
        for (unsigned l = 0; l < 4; l++)
            if (in->dst.writemask >> l & 1u) out[l] = d[l];
    }
    return true;
}

static int64_t c9ref_edge(const int64_t a[2], const int64_t b[2], const int64_t p[2])
{
    return (b[0] - a[0]) * (p[1] - a[1]) - (b[1] - a[1]) * (p[0] - a[0]);
}

/* The Direct3D top-left rule for an edge of a clockwise triangle (window
 * coordinates, y down): a top edge runs exactly horizontally to the right,
 * a left edge upwards. */
static bool c9ref_top_left(const int64_t a[2], const int64_t b[2])
{
    return (b[1] == a[1] && b[0] > a[0]) || b[1] < a[1];
}

static uint8_t c9ref_unorm8(float v)
{
    if (!(v > 0.0f)) return 0;
    if (v >= 1.0f) return 255;
    return (uint8_t)(v * 255.0f + 0.5f);
}

/* Evaluate one accepted draw into its destination. */
static bool c9ref_draw(const struct drm_chrome9_draw_fragment_program *f,
                       const struct drm_chrome9_fragment_vertex *vertices,
                       const struct drm_chrome9_fragment_instruction *code, const uint32_t (*constants)[4],
                       const struct drm_chrome9_fragment_texture_state *textures, const struct c9ref_memory *mem,
                       struct c9ref_result *r)
{
    memset(r, 0, sizeof(*r));
    const uint32_t modelled = DRM_CHROME9_FRAGMENT_BLEND | DRM_CHROME9_FRAGMENT_DESTINATION_EXTENDED |
                              DRM_CHROME9_FRAGMENT_DESTINATION_TILED | DRM_CHROME9_FRAGMENT_DEPTH |
                              DRM_CHROME9_DEPTH_FUNC_MASK | DRM_CHROME9_FRAGMENT_DEPTH_TILED;
    if ((f->flags & DRM_CHROME9_FRAGMENT_DEPTH) &&
        (f->flags & DRM_CHROME9_DEPTH_FUNC_MASK) != DRM_CHROME9_DEPTH_FUNC(DRM_CHROME9_COMPARE_ALWAYS))
        return c9ref_refuse(r, "depth test other than ALWAYS");
    if (f->flags & ~modelled) return c9ref_refuse(r, "draw flags (stencil, query, coarse/fast Z)");
    if ((f->flags & DRM_CHROME9_FRAGMENT_BLEND) &&
        (f->blend.flags & (DRM_CHROME9_BLEND_ENABLE | DRM_CHROME9_BLEND_ALPHA_TEST_ENABLE)))
        return c9ref_refuse(r, "blending or alpha test");
    if (f->destination_format != DRM_CHROME9_DESTINATION_FORMAT_BGRX8888 &&
        f->destination_format != DRM_CHROME9_DESTINATION_FORMAT_BGRA8888)
        return c9ref_refuse(r, "destination format");
    if (f->instruction_count > DRM_CHROME9_FRAGMENT_MAX_INSTRUCTIONS || f->texture_count > DRM_CHROME9_FRAGMENT_MAX_TEXTURES ||
        f->constant_count > DRM_CHROME9_FRAGMENT_MAX_CONSTANTS || f->triangle_count > DRM_CHROME9_FRAGMENT_MAX_TRIANGLES)
        return c9ref_refuse(r, "counts");
    for (unsigned t = 0; t < f->texture_count; t++)
        if (!c9ref_texture_ok(&textures[t], r)) return false;
    /* every instruction checked on a dry fragment first, so a refusal
     * writes nothing */
    {
        struct c9ref_fragment dry;
        memset(&dry, 0, sizeof(dry));
        for (unsigned v = 0; v < DRM_CHROME9_FRAGMENT_MAX_VARYINGS; v++) dry.varying[v][3] = 1.0f;
        float colour[4] = {0};
        bool kill, coloured;
        if (!c9ref_run(f, code, constants, textures, mem, &dry, r, &kill, colour, &coloured)) return false;
        if (!coloured) return c9ref_refuse(r, "no colour write");
    }
    const unsigned mask = (f->flags & DRM_CHROME9_FRAGMENT_BLEND) ? f->blend.color_mask & 0xfu : 0xfu;
    const uint64_t origin = (f->flags & DRM_CHROME9_FRAGMENT_DESTINATION_EXTENDED) && f->destination_offset
                          ? f->destination_offset : C9REF_PAGE;
    const bool tiled = f->flags & DRM_CHROME9_FRAGMENT_DESTINATION_TILED;
    unsigned x0 = 0, x1 = f->width, y0 = 0, y1 = f->height;
    if (f->scissor.flags & DRM_CHROME9_SCISSOR_ENABLE) {
        if (f->scissor.min_x > x0) x0 = f->scissor.min_x;
        if (f->scissor.max_x < x1) x1 = f->scissor.max_x;
        if (f->scissor.min_y > y0) y0 = f->scissor.min_y;
        if (f->scissor.max_y < y1) y1 = f->scissor.max_y;
    }
    for (unsigned tri = 0; tri < f->triangle_count; tri++) {
        const struct drm_chrome9_fragment_vertex *v[3] = { &vertices[tri * 3], &vertices[tri * 3 + 1],
                                                           &vertices[tri * 3 + 2] };
        int64_t p[3][2];
        for (unsigned k = 0; k < 3; k++) { p[k][0] = v[k]->x_16_16; p[k][1] = v[k]->y_16_16; }
        int64_t area = c9ref_edge(p[0], p[1], p[2]);
        if (!area) continue;
        if (area < 0) {   /* make it clockwise */
            const struct drm_chrome9_fragment_vertex *sv = v[1]; v[1] = v[2]; v[2] = sv;
            int64_t sp[2] = { p[1][0], p[1][1] };
            p[1][0] = p[2][0]; p[1][1] = p[2][1]; p[2][0] = sp[0]; p[2][1] = sp[1];
            area = -area;
        }
        int64_t lo_x = p[0][0], hi_x = p[0][0], lo_y = p[0][1], hi_y = p[0][1];
        for (unsigned k = 1; k < 3; k++) {
            if (p[k][0] < lo_x) lo_x = p[k][0];
            if (p[k][0] > hi_x) hi_x = p[k][0];
            if (p[k][1] < lo_y) lo_y = p[k][1];
            if (p[k][1] > hi_y) hi_y = p[k][1];
        }
        int64_t bx0 = lo_x >> 16, bx1 = (hi_x >> 16) + 1, by0 = lo_y >> 16, by1 = (hi_y >> 16) + 1;
        if (bx0 < (int64_t)x0) bx0 = x0;
        if (by0 < (int64_t)y0) by0 = y0;
        if (bx1 > (int64_t)x1) bx1 = x1;
        if (by1 > (int64_t)y1) by1 = y1;
        float rhw[3];
        for (unsigned k = 0; k < 3; k++) rhw[k] = c9ref_f(v[k]->rhw_float);
        for (int64_t py = by0; py < by1; py++)
            for (int64_t px = bx0; px < bx1; px++) {
                const int64_t c[2] = { px << 16, py << 16 };
                int64_t e[3] = { c9ref_edge(p[1], p[2], c), c9ref_edge(p[2], p[0], c), c9ref_edge(p[0], p[1], c) };
                bool inside = true;
                for (unsigned k = 0; k < 3 && inside; k++) {
                    const int64_t *a = p[(k + 1) % 3], *b = p[(k + 2) % 3];
                    inside = e[k] > 0 || (e[k] == 0 && c9ref_top_left(a, b));
                }
                if (!inside) continue;
                double l[3], wsum = 0;
                for (unsigned k = 0; k < 3; k++) { l[k] = (double)e[k] / (double)area * rhw[k]; wsum += l[k]; }
                struct c9ref_fragment frag;
                memset(&frag, 0, sizeof(frag));
                for (unsigned n = 0; n < DRM_CHROME9_FRAGMENT_MAX_VARYINGS; n++)
                    for (unsigned lane = 0; lane < 4; lane++) {
                        double s = 0;
                        for (unsigned k = 0; k < 3; k++) s += l[k] * c9ref_f(v[k]->varying[n][lane]);
                        frag.varying[n][lane] = (float)(s / wsum);
                    }
                for (unsigned lane = 0; lane < 4; lane++) {
                    static const unsigned shift[4] = { 16, 8, 0, 24 };   /* D3DCOLOR ARGB -> r, g, b, a */
                    double s = 0;
                    for (unsigned k = 0; k < 3; k++) s += l[k] * (double)(v[k]->color >> shift[lane] & 0xffu) / 255.0;
                    frag.primary[lane] = (float)(s / wsum);
                }
                frag.position[0] = (float)px;
                frag.position[1] = (float)py;
                float colour[4] = {0, 0, 0, 0};
                bool kill, coloured;
                if (!c9ref_run(f, code, constants, textures, mem, &frag, r, &kill, colour, &coloured)) return false;
                if (kill) { r->killed++; continue; }
                const uint64_t at = c9ref_at(origin, f->destination_pitch, tiled, (uint32_t)px, (uint32_t)py);
                uint8_t px4[4] = {0, 0, 0, 0};
                if (mask != 0xfu && !mem->read_destination(mem->ctx, f->destination_handle, at, px4, 4))
                    return c9ref_refuse(r, "destination memory");
                const uint8_t want[4] = { c9ref_unorm8(colour[2]), c9ref_unorm8(colour[1]), c9ref_unorm8(colour[0]),
                                          c9ref_unorm8(colour[3]) };   /* B, G, R, A bytes */
                static const unsigned channel[4] = { 2, 1, 0, 3 };     /* byte -> mask bit (R0 G1 B2 A3) */
                for (unsigned byte = 0; byte < 4; byte++)
                    if (mask >> channel[byte] & 1u) px4[byte] = want[byte];
                if (!mem->write(mem->ctx, f->destination_handle, at, px4, 4))
                    return c9ref_refuse(r, "destination memory");
                r->pixels++;
            }
    }
    return true;
}

#endif
