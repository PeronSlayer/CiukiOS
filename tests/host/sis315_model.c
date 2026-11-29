/* SPDX-License-Identifier: MIT
 * Host chip model of the SiS 315/330 3D engine; see sis315_model.h. Decoding follows
 * docs/design/sis315-3d-commands.md section by section. Independent of the CiukiOS encoder: the
 * tables here are written from the specification, not shared with sdk/mesa-historical. */
#include "sis315_model.h"
#include <math.h>
#include <string.h>

#define R(m, r) ((m)->reg[((r) - 0x8000u) / 4u])
#define UNITS 2u

static float fl(uint32_t u)
{
    float f;
    memcpy(&f, &u, 4);
    return f;
}
static uint32_t fb(float f)
{
    uint32_t u;
    memcpy(&u, &f, 4);
    return u;
}

void sis315_model_init(struct sis315_model *m, uint8_t *vram, unsigned vram_bytes, uint32_t vm_base,
                       unsigned chip_class)
{
    memset(m, 0, sizeof *m);
    m->vram = vram;
    m->vram_bytes = vram_bytes;
    m->vm_base = vm_base;
    m->chip_class = chip_class;
    m->lowest = ~0ul;
}

static int fail(struct sis315_model *m, const char *why)
{
    if (!m->error) m->error = why;
    return -1;
}

static uint8_t *at(struct sis315_model *m, uint32_t address, unsigned bytes, int write)
{
    uint32_t offset = address - m->vm_base;
    if (address < m->vm_base || offset >= m->vram_bytes || bytes > m->vram_bytes - offset) return 0;
    if (write && m->allowed && !m->allowed(m->allowed_ctx, offset, bytes)) {
        m->violations++;
        return 0;
    }
    if (write) {
        if (offset < m->lowest) m->lowest = offset;
        if (offset + bytes - 1u > m->highest || m->highest == 0) m->highest = offset + bytes - 1u;
    }
    return m->vram + offset;
}

/* ---- spec 6.2 depth encodings ---------------------------------------------------------- */

static uint32_t z32(double z)
{
    uint32_t b;
    if (!(z > 0)) return 0;
    if (z >= 1) return 0x02000000u;
    b = fb((float)z) >> 4;
    return b <= 0x01f80000u ? 0 : b - 0x01f80000u;
}

uint32_t sis315_model_z24s8(float z, unsigned stencil)
{
    return (stencil & 255u) << 24 | (z32(z) >> 2);
}

/* Section 7: the 2D fill packet. */
static int fill(struct sis315_model *m, const uint32_t *d)
{
    unsigned x = d[0] & 0xffffu, y = d[0] >> 16, pitch = d[2] & 0xffffu, w = d[3] & 0xffffu,
             h = d[3] >> 16, depth = (d[5] >> 16) & 3u, bpp = depth == 2 ? 4u : depth == 1 ? 2u : 0u;
    if ((d[5] & 0xff00u) != 0xf000u || !bpp || (d[5] & ~0x0003ff00u)) return fail(m, "fill command");
    for (unsigned j = 0; j < h; ++j)
        for (unsigned i = 0; i < w; ++i) {
            uint8_t *p = at(m, d[1] + (y + j) * pitch + (x + i) * bpp, bpp, 1);
            if (!p) return fail(m, "fill outside video memory");
            if (bpp == 4) memcpy(p, &d[4], 4);
            else { uint16_t v = (uint16_t)d[4]; memcpy(p, &v, 2); }
            m->pixels_written++;
        }
    m->fills++;
    return 0;
}

/* A vertex after the transform: clip coordinates, eye distance, colour (a r g b) and the units'
 * texture coordinates. */
struct cv { double c[4]; double eye; float col[4]; float s[UNITS], t[UNITS]; float col2[4]; };
/* A projected vertex. col2: a lit two-sided vertex's colour for counter-clockwise faces (col is the
 * clockwise faces' colour then, spec 5.1). */
struct vtx { double x, y, z, inv_w; float col[4]; float fog; float s[UNITS], t[UNITS]; float col2[4]; };

/* ---- spec 5.1: the transform-and-lighting engine (round 9) ------------------------------------
 * Model reading (exact-chip item E16): GL's per-vertex lighting equation (OpenGL 1.3, 2.13.1) in
 * eye space, evaluated from the registers as sisgl.dll programs them: the model-view 0x95E0 for the
 * position, the normal matrix 0x9610 for the normal (0x9A00 bit 13 normalises it); materials at
 * 0x9A10 (and 0x9A60 for the counter-clockwise faces of a two-sided model) as diffuse, ambient,
 * specular, emission (three floats scaled by 255, then an alpha byte for the diffuse) and the
 * shininess at +0x40; the light-model ambient 0x9AA4 in [0, 1]; per slot (enable bits 0x9A00 7:0,
 * type in 0x9A04 two bits per slot from bit 31: 2 directional, 1 spot, 0 point) the position or
 * the normalised direction to a directional light, the negated normalised spot direction, the
 * colours (ambient, specular, diffuse in [0, 1]), the attenuation and the spot exponent and cosine.
 * The colour-material sources are 0x9A00 bits 31 (diffuse), 25 (ambient), 29 (specular) and 27
 * (emission): a clear bit takes the vertex colour. 0x9A00 bit 12 is the local viewer. The separate
 * specular colour is added to the primary colour before texturing (a model simplification). */
struct slot { double pos[3], dir[3], spot_dir[3], amb[3], spec[3], diff[3], att[3], exponent, cutoff; unsigned type; };

static void read_slot(struct sis315_model *m, unsigned i, struct slot *l)
{
    unsigned type = (R(m, 0x9a04) >> (30 - 2 * i)) & 3u, k;
    l->type = type;
    if (m->chip_class == 0x400) {
        unsigned b = 0x9b00 + 0x80 * i;
        for (k = 0; k < 3; ++k) {
            l->pos[k] = fl(R(m, b + 8 * k));
            l->dir[k] = l->spot_dir[k] = fl(R(m, b + 0x18 + 8 * k));
            l->amb[k] = fl(R(m, b + 0x30 + 4 * k));
            l->spec[k] = fl(R(m, b + 0x3c + 4 * k));
            l->diff[k] = fl(R(m, b + 0x48 + 4 * k));
            l->att[k] = fl(R(m, b + 0x58 + 4 * k));
        }
        l->exponent = fl(R(m, b + 0x64));
        l->cutoff = fl(R(m, b + 0x68));
    } else {
        unsigned b = 0x9b00 + 0x60 * i;
        for (k = 0; k < 3; ++k) {
            l->pos[k] = fl(R(m, b + 4 * k));
            l->dir[k] = fl(R(m, b + 4 * k));
            l->spot_dir[k] = fl(R(m, b + 0xc + 4 * k));
            l->amb[k] = fl(R(m, b + 0x18 + 4 * k));
            l->spec[k] = fl(R(m, b + 0x24 + 4 * k));
            l->diff[k] = fl(R(m, b + 0x30 + 4 * k));
            l->att[k] = fl(R(m, b + 0x40 + 4 * k));
        }
        l->exponent = fl(R(m, b + 0x4c));
        l->cutoff = fl(R(m, b + 0x50));
    }
}

static double dot3(const double *a, const double *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
static void norm3(double *v)
{
    double l = sqrt(dot3(v, v));
    if (l > 0) for (unsigned k = 0; k < 3; ++k) v[k] /= l;
}

/* One side's colour (a r g b in [0, 1]); vc the vertex colour (a r g b), or 0. */
static void light_side(struct sis315_model *m, unsigned block, const double eye[3], const double n[3], const float *vc,
                       float out[4])
{
    uint32_t a00 = R(m, 0x9a00);
    double mat[4][3], alpha = (double)(R(m, block + 0xc) & 0xffu) / 255.0, shin = fl(R(m, block + 0x40)), c[3];
    /* 0: diffuse, 1: ambient, 2: specular, 3: emission (scaled by 255) */
    static const uint32_t from_vertex[4] = {0x80000000u, 0x02000000u, 0x20000000u, 0x08000000u};
    for (unsigned k = 0; k < 4; ++k)
        for (unsigned ch = 0; ch < 3; ++ch) {
            mat[k][ch] = fl(R(m, block + 0x10 * k + 4 * ch));
            if (vc && !(a00 & from_vertex[k])) mat[k][ch] = vc[1 + ch] * 255.0;
        }
    if (vc && !(a00 & from_vertex[0])) alpha = vc[0];
    for (unsigned ch = 0; ch < 3; ++ch) c[ch] = mat[3][ch] + fl(R(m, 0x9aa4 + 4 * ch)) * mat[1][ch];
    for (unsigned i = 0; i < 8; ++i) {
        struct slot l;
        double L[3], att = 1, spot = 1, nl, h[3];
        if (!(a00 & (1u << i))) continue;
        read_slot(m, i, &l);
        if (l.type == 2) {
            memcpy(L, l.dir, sizeof L);
        } else {
            double d;
            for (unsigned k = 0; k < 3; ++k) L[k] = l.pos[k] - eye[k];
            d = sqrt(dot3(L, L));
            norm3(L);
            att = l.att[0] + l.att[1] * d + l.att[2] * d * d;
            att = att > 0 ? 1 / att : 0;
            if (l.type == 1) {
                /* GL's (-L) . d, with the slot holding -d normalised: L . slot. */
                double s = dot3(L, l.spot_dir);
                spot = s < l.cutoff || s <= 0 ? 0 : pow(s, l.exponent);
            }
        }
        nl = dot3(n, L);
        for (unsigned ch = 0; ch < 3; ++ch) c[ch] += att * spot * l.amb[ch] * mat[1][ch];
        if (nl <= 0) continue;
        if (a00 & 0x1000u) {
            double v[3] = {-eye[0], -eye[1], -eye[2]};
            norm3(v);
            for (unsigned k = 0; k < 3; ++k) h[k] = L[k] + v[k];
        } else {
            h[0] = L[0]; h[1] = L[1]; h[2] = L[2] + 1;
        }
        norm3(h);
        {
            double nh = dot3(n, h), sp = nh > 0 ? pow(nh, shin) : 0;
            for (unsigned ch = 0; ch < 3; ++ch)
                c[ch] += att * spot * (nl * l.diff[ch] * mat[0][ch] + sp * l.spec[ch] * mat[2][ch]);
        }
    }
    out[0] = (float)(alpha < 0 ? 0 : alpha > 1 ? 1 : alpha);
    for (unsigned ch = 0; ch < 3; ++ch) {
        double v = c[ch] / 255.0;
        out[1 + ch] = (float)(v < 0 ? 0 : v > 1 ? 1 : v);
    }
}

static void light_vertex(struct sis315_model *m, const uint32_t *w, const float *vc, struct cv *o)
{
    double in[4] = {fl(w[0]), fl(w[1]), fl(w[2]), 1}, eye[3], n[3], nb[3];
    unsigned two = (R(m, 0x9400) & 0x9u) == 0x9u, front_ccw = (R(m, 0x9400) & 0x10u) != 0;
    for (unsigned r = 0; r < 3; ++r) {
        eye[r] = 0;
        for (unsigned k = 0; k < 4; ++k) eye[r] += (double)fl(R(m, 0x95e0 + 4 * (k * 3 + r))) * in[k];
        /* 0x9610: the inverse in the ICD's row-vector layout, so the normal is n * N. */
        n[r] = 0;
        for (unsigned k = 0; k < 3; ++k) n[r] += (double)fl(R(m, 0x9610 + 4 * (k * 3 + r))) * fl(w[3 + k]);
    }
    if (R(m, 0x9a00) & 0x2000u) norm3(n);
    if (!two) {
        light_side(m, 0x9a10, eye, n, vc, o->col);
        memcpy(o->col2, o->col, sizeof o->col);
        return;
    }
    /* Two-sided: 0x9A10 holds the clockwise faces' material, 0x9A60 the counter-clockwise faces';
     * the back faces' normal is negated. */
    for (unsigned k = 0; k < 3; ++k) nb[k] = -n[k];
    light_side(m, 0x9a10, eye, front_ccw ? nb : n, vc, o->col);
    light_side(m, 0x9a60, eye, front_ccw ? n : nb, vc, o->col2);
}

static unsigned units(struct sis315_model *m)
{
    uint32_t e = R(m, 0x8b00) & 0x3600u;
    return e == 0x2600u ? 2u : e == 0x1600u ? 1u : 0u;
}

static void fetch(struct sis315_model *m, const uint32_t *w, unsigned words, struct cv *o)
{
    double in[4] = {fl(w[0]), fl(w[1]), fl(w[2]), 1};
    /* Spec 5.1: a lit vertex is position, normal, the colour with colour material, then the
     * units' coordinates. */
    unsigned lit = R(m, 0x8adc) == 1u, cw = lit ? (R(m, 0x9a00) & 0x4000u ? 6u : 0u) : 3u,
             tex = lit ? (cw ? 7u : 6u) : 4u;
    for (unsigned r = 0; r < 4; ++r) {
        o->c[r] = 0;
        for (unsigned k = 0; k < 4; ++k) o->c[r] += (double)fl(R(m, 0x95a0 + 4 * (k * 4 + r))) * in[k];
    }
    /* Spec 5: the model-view's third row (0x95E0 + 4 * (column * 3 + 2)) gives the eye z. */
    o->eye = 0;
    for (unsigned k = 0; k < 4; ++k) o->eye += (double)fl(R(m, 0x95e0 + 4 * (k * 3 + 2))) * in[k];
    if (cw) {
        o->col[0] = (float)(w[cw] >> 24) / 255.0f;
        o->col[1] = (float)((w[cw] >> 16) & 255u) / 255.0f;
        o->col[2] = (float)((w[cw] >> 8) & 255u) / 255.0f;
        o->col[3] = (float)(w[cw] & 255u) / 255.0f;
    }
    if (lit) {
        float vc[4];
        memcpy(vc, o->col, sizeof vc);
        light_vertex(m, w, cw ? vc : 0, o);
    } else {
        memcpy(o->col2, o->col, sizeof o->col);
    }
    for (unsigned u = 0; u < UNITS; ++u) {
        o->s[u] = tex + 2 * u < words ? fl(w[tex + 2 * u]) : 0;
        o->t[u] = tex + 1 + 2 * u < words ? fl(w[tex + 1 + 2 * u]) : 0;
    }
}

/* Spec 6.6: the per-vertex fog factor of the transform engine. Model assumption (E7): the
 * distance is |z_eye|. */
static float fog_factor(struct sis315_model *m, double eye)
{
    uint32_t mode = (R(m, 0x9a00) >> 17) & 7u;
    double d = fabs(eye), f;
    if (!(R(m, 0x8b00) & 0x8u)) return 1;
    if (mode == 7) f = (fl(R(m, 0x9a54)) - d) * fl(R(m, 0x9a58));
    else if (mode == 3) f = exp2(fl(R(m, 0x9a5c)) * d);
    else if (mode == 5) f = exp2(fl(R(m, 0x9a5c)) * d * d);
    else return 1;
    return (float)(f < 0 ? 0 : f > 1 ? 1 : f);
}

static int project(struct sis315_model *m, const struct cv *c, struct vtx *o)
{
    double bias = m->chip_class == 0x800 ? 786432.0 : 0.0;
    if (!(c->c[3] > 1e-9)) return 1;
    o->inv_w = 1.0 / c->c[3];
    o->x = c->c[0] * o->inv_w * fl(R(m, 0x9408)) + fl(R(m, 0x940c)) - bias;
    o->y = c->c[1] * o->inv_w * fl(R(m, 0x9410)) + fl(R(m, 0x9414)) - bias;
    o->z = c->c[2] * o->inv_w * fl(R(m, 0x9418)) + fl(R(m, 0x941c));
    /* Outside +-2^20 pixels (or non-finite) the model drops the primitive (spec E5). */
    if (!(fabs(o->x) < 1048576.0 && fabs(o->y) < 1048576.0 && isfinite(o->z))) return 1;
    memcpy(o->col, c->col, sizeof o->col);
    memcpy(o->col2, c->col2, sizeof o->col2);
    memcpy(o->s, c->s, sizeof o->s);
    memcpy(o->t, c->t, sizeof o->t);
    o->fog = fog_factor(m, c->eye);
    return 0;
}

/* Spec 4: 0x8ADC = 0x48 sends window coordinates and the depth value itself. */
static void pretransformed(const uint32_t *w, struct vtx *o)
{
    memset(o, 0, sizeof *o);
    o->x = fl(w[0]);
    o->y = fl(w[1]);
    o->z = fl(w[2]);
    o->inv_w = 1;
    o->fog = 1;
}

/* Spec 7.3, the bitmap quad's seven-word vertex: window x, y, depth, 1/w, colour, s, t (0x8AB0
 * 0x09863210). Model reading (E15): the depth is the window depth as in the clear quad, and no fog
 * is computed for window coordinates. */
static void bitmap_vertex(const uint32_t *w, struct vtx *o)
{
    pretransformed(w, o);
    o->inv_w = fl(w[3]);
    o->col[0] = (float)(w[4] >> 24) / 255.0f;
    o->col[1] = (float)((w[4] >> 16) & 255u) / 255.0f;
    o->col[2] = (float)((w[4] >> 8) & 255u) / 255.0f;
    o->col[3] = (float)(w[4] & 255u) / 255.0f;
    o->s[0] = fl(w[5]);
    o->t[0] = fl(w[6]);
}

static int compare(unsigned func, double a, double b)
{
    switch (func) {
    case 0: return 0;
    case 1: return a < b;
    case 2: return a == b;
    case 3: return a <= b;
    case 4: return a > b;
    case 5: return a != b;
    case 6: return a >= b;
    default: return 1;
    }
}

static float factor(unsigned code, const float src[4], const float dst[4], unsigned ch)
{
    /* ch: 0 = alpha, 1..3 = r g b. Spec Section 6, 0x8B5C. */
    switch (code) {
    case 0: return 0;
    case 1: return 1;
    case 2: return src[ch];
    case 3: return 1 - src[ch];
    case 4: return src[0];
    case 5: return 1 - src[0];
    case 6: return dst[0];
    case 7: return 1 - dst[0];
    case 8: return dst[ch];
    case 9: return 1 - dst[ch];
    case 10: return ch ? fminf(src[0], 1 - dst[0]) : 1;
    default: return 0;
    }
}

/* ---- spec 6.5: combiner operations ------------------------------------------------------ */
enum { C_PASS, C_MODULATE, C_REPLACE, C_DECAL, C_BLEND, C_ADD };
enum { A_PASS, A_MODULATE, A_REPLACE, A_BLEND, A_ADD };

static int find(const uint32_t *list, unsigned n, uint32_t v)
{
    for (unsigned i = 0; i < n; ++i)
        if (list[i] == v) return (int)i;
    return -1;
}

static int ops_of(struct sis315_model *m, unsigned unit, int *cop, int *aop)
{
    if (m->chip_class == 0x400) {
        static const uint32_t col[2][6] = {
            {0x50510500, 0x50560500, 0x60510500, 0x61469401, 0x21461401, 0x51810500},
            {0x50510500, 0x50570500, 0x70510500, 0x71479401, 0x21471401, 0x51c10500}};
        static const uint32_t alp[2][5] = {
            {0x50c43000, 0x50d83000, 0x60c43000, 0x2298a001, 0x50c4c000},
            {0x50c43000, 0x50dc3000, 0x70c43000, 0x229ca001, 0x50c4d000}};
        *cop = find(col[unit], 6, R(m, unit ? 0x8d38 : 0x8d34));
        *aop = find(alp[unit], 5, R(m, unit ? 0x8d48 : 0x8d44));
    } else {
        static const uint32_t col[2][6][2] = {
            {{0x01002101, 0x0a008080}, {0x00002101, 0x0a068080}, {0x01002101, 0x0c008080},
             {0x01006101, 0x0ae686a6}, {0x01006101, 0x0ac68692}, {0x01016101, 0x0ac08680}},
            {{0x01002101, 0x0a008080}, {0x00002101, 0x0a078080}, {0x01002101, 0x0e008080},
             {0x01006101, 0x0ae787a7}, {0x01006101, 0x0ac78793}, {0x01016101, 0x0ac08780}}};
        uint32_t c0 = R(m, unit ? 0x8db8 : 0x8db0), c1 = R(m, unit ? 0x8dbc : 0x8db4),
                 a0 = R(m, unit ? 0x8df8 : 0x8df0), a1 = R(m, unit ? 0x8dfc : 0x8df4);
        *cop = *aop = -1;
        for (int i = 0; i < 6; ++i) {
            if (col[unit][i][0] == c0 && col[unit][i][1] == c1) *cop = i;
            if (i != C_DECAL && i != C_BLEND && col[unit][i][0] == a0 && col[unit][i][1] == a1)
                *aop = i == C_PASS ? A_PASS : i == C_MODULATE ? A_MODULATE : i == C_REPLACE ? A_REPLACE : A_ADD;
        }
    }
    return *cop < 0 || *aop < 0 ? -1 : 0;
}

/* ---- spec 6.4: texels ------------------------------------------------------------------- */

static unsigned texel_bytes(uint32_t fmt) { return fmt == 0x73 || fmt == 0x74 ? 4u : 2u; }

static int wrap(int v, unsigned n, unsigned mode, int *border)
{
    /* mode: 0 repeat, 1 mirror, 2 clamp to edge, 3 border (spec 6.4 wrap fields). */
    int size = (int)n;
    *border = 0;
    switch (mode) {
    case 0: return v & (size - 1);
    case 1: {
        int period = 2 * size, r = ((v % period) + period) % period;
        return r < size ? r : period - 1 - r;
    }
    case 2: return v < 0 ? 0 : v >= size ? size - 1 : v;
    default:
        if (v < 0 || v >= size) *border = 1;
        return v < 0 ? 0 : v >= size ? size - 1 : v;
    }
}

static unsigned wrap_mode(uint32_t fieldbits, int t)
{
    /* s: repeat 0x01, mirror 0x04, clamp 0x10, border 0x44; t: the same shifted by one. */
    uint32_t f = t ? fieldbits >> 1 : fieldbits;
    if (f & 0x40u) return 3;
    if (f & 0x10u) return 2;
    if (f & 0x04u) return 1;
    return 0;
}

static void texel(struct sis315_model *m, unsigned unit, unsigned level, int u, int v, float out[4])
{
    unsigned base = 0x8ba0 + 0x60 * unit;
    uint32_t f = R(m, base), fmt = f >> 24, size = R(m, base + 8);
    unsigned w = (size >> 12) & 0xfffu, h = size & 0xfffu, lw = w >> level, lh = h >> level, bpp = texel_bytes(fmt);
    uint32_t pw = R(m, base + 0x48 + 4 * (level / 2));
    unsigned pitch = 1u << ((((level & 1u) ? pw : pw >> 16) >> 9) & 0xfu);
    int bu, bv;
    if (!lw) lw = 1;
    if (!lh) lh = 1;
    u = wrap(u, lw, wrap_mode((f >> 16) & 0xffu, 0), &bu);
    v = wrap(v, lh, wrap_mode((f >> 16) & 0xffu, 1), &bv);
    if (bu || bv) { out[0] = out[1] = out[2] = out[3] = 0; return; } /* border colour 0 (spec 6.4) */
    const uint8_t *p = at(m, R(m, base + 0x18 + 4 * level) + (unsigned)v * pitch + (unsigned)u * bpp, bpp, 0);
    if (!p) { out[0] = out[1] = out[2] = out[3] = 0; fail(m, "texture outside video memory"); return; }
    if (bpp == 4) {
        uint32_t x;
        memcpy(&x, p, 4);
        out[0] = fmt == 0x74 ? 1.0f : (float)(x >> 24) / 255;
        out[1] = (float)((x >> 16) & 255) / 255;
        out[2] = (float)((x >> 8) & 255) / 255;
        out[3] = (float)(x & 255) / 255;
    } else {
        uint16_t x;
        memcpy(&x, p, 2);
        if (fmt == 0x62) {
            /* Spec 7.3, the bitmap texture. Model reading (E15): alpha in the high byte, a luminance
             * in the low byte (the ICD writes 0xFFFF and 0 only). */
            out[0] = (float)(x >> 8) / 255;
            out[1] = out[2] = out[3] = (float)(x & 255) / 255;
        } else if (fmt == 0x63) {
            out[0] = (float)(x >> 12) / 15; out[1] = (float)((x >> 8) & 15) / 15;
            out[2] = (float)((x >> 4) & 15) / 15; out[3] = (float)(x & 15) / 15;
        } else {
            out[0] = 1; out[1] = (float)((x >> 10) & 31) / 31; out[2] = (float)((x >> 5) & 31) / 31;
            out[3] = (float)(x & 31) / 31;
        }
    }
}

static void sample_level(struct sis315_model *m, unsigned unit, unsigned level, int linear, float s, float t,
                         float out[4])
{
    uint32_t size = R(m, 0x8ba8 + 0x60 * unit);
    unsigned w = (size >> 12) & 0xfffu, h = size & 0xfffu, lw = w >> level ? w >> level : 1u,
             lh = h >> level ? h >> level : 1u;
    float u = s * (float)lw, v = t * (float)lh;
    u = isfinite(u) ? fmaxf(-1048576.0f, fminf(1048576.0f, u)) : 0;
    v = isfinite(v) ? fmaxf(-1048576.0f, fminf(1048576.0f, v)) : 0;
    if (!linear) { texel(m, unit, level, (int)floorf(u), (int)floorf(v), out); return; }
    u -= .5f; v -= .5f;
    int u0 = (int)floorf(u), v0 = (int)floorf(v);
    float fu = u - (float)u0, fv = v - (float)v0, a[4], b[4], c[4], d[4];
    texel(m, unit, level, u0, v0, a); texel(m, unit, level, u0 + 1, v0, b);
    texel(m, unit, level, u0, v0 + 1, c); texel(m, unit, level, u0 + 1, v0 + 1, d);
    for (unsigned i = 0; i < 4; ++i)
        out[i] = (a[i] * (1 - fu) + b[i] * fu) * (1 - fv) + (c[i] * (1 - fu) + d[i] * fu) * fv;
}

/* Model assumption (E7): GL's level-of-detail rule, lambda = log2 of the larger texel step. */
static void sample(struct sis315_model *m, unsigned unit, float s, float t, double lambda, float out[4])
{
    unsigned base = 0x8ba0 + 0x60 * unit;
    uint32_t filter = R(m, base + 4), mip = (filter >> 16) & 3u, levels = ((R(m, base) >> 8) & 0xfu) + 1u;
    int min_linear = (filter & 0x8000u) != 0, mag_linear = (filter & 0x40000u) != 0;
    if (!mip) levels = 1;
    if (!(lambda > 0) || !mip) {
        sample_level(m, unit, 0, lambda > 0 ? min_linear : mag_linear, s, t, out);
        return;
    }
    if (lambda > levels - 1) lambda = levels - 1;
    if (mip == 1) {
        unsigned l = (unsigned)floor(lambda + .5);
        sample_level(m, unit, l, min_linear, s, t, out);
        return;
    }
    unsigned l0 = (unsigned)floor(lambda), l1 = l0 + 1 < levels ? l0 + 1 : l0;
    float f = (float)(lambda - l0), a[4], b[4];
    sample_level(m, unit, l0, min_linear, s, t, a);
    sample_level(m, unit, l1, min_linear, s, t, b);
    for (unsigned i = 0; i < 4; ++i) out[i] = a[i] * (1 - f) + b[i] * f;
}

static void env_colour(struct sis315_model *m, unsigned unit, float out[4])
{
    uint32_t c = m->chip_class == 0x400 ? R(m, 0x8d30) : R(m, 0x8d90 + 4 * unit);
    out[0] = (float)(c >> 24) / 255; out[1] = (float)((c >> 16) & 255) / 255;
    out[2] = (float)((c >> 8) & 255) / 255; out[3] = (float)(c & 255) / 255;
}

static void combine(struct sis315_model *m, unsigned unit, const float tex[4], float colour[4])
{
    int cop, aop;
    float cc[4], in[4];
    if (ops_of(m, unit, &cop, &aop)) { fail(m, "unknown texture combiner"); return; }
    env_colour(m, unit, cc);
    memcpy(in, colour, sizeof in);
    for (unsigned ch = 1; ch < 4; ++ch) {
        float c = in[ch], t = tex[ch];
        switch (cop) {
        case C_MODULATE: c = c * t; break;
        case C_REPLACE: c = t; break;
        case C_DECAL: c = c * (1 - tex[0]) + t * tex[0]; break;
        case C_BLEND: c = c * (1 - t) + cc[ch] * t; break;
        case C_ADD: c = fminf(1, c + t); break;
        default: break;
        }
        colour[ch] = c;
    }
    switch (aop) {
    case A_MODULATE: colour[0] = in[0] * tex[0]; break;
    case A_REPLACE: colour[0] = tex[0]; break;
    case A_BLEND: colour[0] = in[0] * (1 - tex[0]) + cc[0] * tex[0]; break;
    case A_ADD: colour[0] = fminf(1, in[0] + tex[0]); break;
    default: break;
    }
}

/* ---- per pixel ------------------------------------------------------------------------- */

static void stencil_op(unsigned op, unsigned ref, uint8_t *s)
{
    switch (op) {
    case 1: *s = 0; break;
    case 2: *s = (uint8_t)ref; break;
    case 3: if (*s < 255) ++*s; break;
    case 4: if (*s) --*s; break;
    case 5: *s = (uint8_t)~*s; break;
    case 6: ++*s; break;
    case 7: --*s; break;
    default: break;
    }
}

static void pixel(struct sis315_model *m, int x, int y, double z, const float colour[4])
{
    uint32_t enable = R(m, 0x8b00), cy = R(m, 0x8b64), cx = R(m, 0x8b68), state = R(m, 0x8b04);
    int x0 = (int)((cx >> 13) & 0x1fffu), x1 = (int)(cx & 0x1fffu), y0 = (int)((cy >> 13) & 0x1fffu),
        y1 = (int)(cy & 0x1fffu);
    float src[4], dst[4];
    if (x < x0 || x > x1 || y < y0 || y > y1) return; /* spec E5: the clip bounds every write */
    memcpy(src, colour, sizeof src);
    if (enable & 0x20000u) {
        uint32_t al = R(m, 0x8b18);
        if (!compare((al >> 24) & 7u, floor(src[0] * 255 + .5), (al >> 16) & 255u)) return;
    }
    if (enable & (0x80000u | 0x100000u | 0x400000u)) {
        uint32_t zc = R(m, 0x8b08), mode = (zc >> 20) & 0xbu, zbytes = (zc & 0x00800000u) ? 4u : 2u;
        unsigned offset = R(m, 0x8b14) * 4u + (unsigned)y * (zc & 0xfffu) * 4u + (unsigned)x * zbytes;
        uint8_t *zp = at(m, offset, zbytes, 0);
        int s24 = mode == 0xb, depth_ok = 1;
        double zc01 = z < 0 ? 0 : z > 1 ? 1 : z, scaled, old;
        uint8_t st = 0;
        uint32_t word = 0;
        if (!zp) { fail(m, "depth outside video memory"); return; }
        if (zbytes == 4) {
            memcpy(&word, zp, 4);
            if (s24) { scaled = z32(zc01) >> 2; old = word & 0x00ffffffu; st = (uint8_t)(word >> 24); }
            else { scaled = z32(zc01); old = word & 0x03ffffffu; }
        } else {
            uint16_t v; memcpy(&v, zp, 2); old = v; scaled = floor(zc01 * 65535.0 + .5);
        }
        /* Round 6, the model's reading for E14: in the 32-bit layout (stencil test sent when the
         * first stencil use happened in GL_SELECT) the stencil is bits 31:24 of the word, where
         * sisgl.dll's own CPU pixel path keeps it in that layout; the depth field is bits 25:0,
         * written first, then the stencil byte over bits 31:24. */
        if ((enable & 0x400000u) && zbytes == 4 && !s24) st = (uint8_t)(word >> 24);
        if ((enable & 0x400000u) && zbytes == 4) {
            uint32_t sf = R(m, 0x8b50), so = R(m, 0x8b54), ref = (sf >> 8) & 255u, mask = sf & 255u;
            uint8_t before = st;
            if (!compare((sf >> 24) & 7u, ref & mask, st & mask)) {
                stencil_op((so >> 20) & 15u, ref, &st);
                depth_ok = 0;
            } else if ((enable & 0x80000u) && !compare((zc >> 16) & 7u, scaled, old)) {
                stencil_op((so >> 16) & 15u, ref, &st);
                depth_ok = 0;
            } else {
                stencil_op((so >> 12) & 15u, ref, &st);
            }
            {
                uint8_t wm = (uint8_t)(R(m, 0x8b0c) >> 24);
                st = (uint8_t)((st & wm) | (before & ~wm));
            }
        } else if ((enable & 0x80000u) && !compare((zc >> 16) & 7u, scaled, old)) {
            return;
        }
        if (enable & 0x100000u) {
            uint8_t *wp = at(m, offset, zbytes, 1);
            /* Round 5, the model's reading (E10): 0x8B04 bit 11 makes 0x8B0C [23:0] the depth write
             * mask (the ICD's depth-only 3D clear sets bit 11 with 0x00FFFFFF, its stencil-only
             * clears and stencil draws without depth writes set it with 0); without bit 11 depth is
             * written whatever those bits hold (the ICD's draws after its shadow lost them). */
            int zmask = !(state & 0x800u) || (R(m, 0x8b0c) & 0x00ffffffu) == 0x00ffffffu;
            if (!wp) return;
            if (zbytes == 4) {
                uint32_t nz = (depth_ok && zmask) ? (uint32_t)scaled : (uint32_t)old;
                uint32_t nw = s24 ? (uint32_t)st << 24 | (nz & 0x00ffffffu) : (word & ~0x03ffffffu) | (nz & 0x03ffffffu);
                if (!s24 && (enable & 0x400000u)) nw = (uint32_t)st << 24 | (nw & 0x00ffffffu);
                memcpy(wp, &nw, 4);
            } else if (depth_ok && zmask) {
                uint16_t v = (uint16_t)scaled;
                memcpy(wp, &v, 2);
            }
        }
        if (!depth_ok) return;
    }
    uint32_t cc = R(m, 0x8b20), cbytes = ((cc >> 16) & 0xffu) == 0x33 ? 4u : 2u, mask = R(m, 0x8b24);
    if (!mask) return;
    uint8_t *cp = at(m, R(m, 0x8b28) * 2u + (unsigned)y * (cc & 0xfffu) * 4u + (unsigned)x * cbytes, cbytes, 1);
    if (!cp) { fail(m, "colour outside video memory"); return; }
    uint32_t old = 0, out;
    if (cbytes == 4) memcpy(&old, cp, 4);
    else { uint16_t v; memcpy(&v, cp, 2); old = v; }
    if (cbytes == 4) {
        dst[0] = (float)(old >> 24) / 255; dst[1] = (float)((old >> 16) & 255) / 255;
        dst[2] = (float)((old >> 8) & 255) / 255; dst[3] = (float)(old & 255) / 255;
    } else {
        dst[0] = 1; dst[1] = (float)(old >> 11) / 31; dst[2] = (float)((old >> 5) & 63) / 63;
        dst[3] = (float)(old & 31) / 31;
    }
    if (enable & 2u) {
        uint32_t bl = R(m, 0x8b5c);
        float res[4];
        for (unsigned ch = 0; ch < 4; ++ch)
            res[ch] = fminf(1, src[ch] * factor((bl >> 4) & 15u, src, dst, ch) +
                                   dst[ch] * factor(bl & 15u, src, dst, ch));
        memcpy(src, res, sizeof res);
    }
    if (cbytes == 4) {
        out = 0;
        for (unsigned ch = 0; ch < 4; ++ch) {
            float v = fminf(1, fmaxf(0, src[ch]));
            out |= (uint32_t)floorf(v * 255 + .5f) << (24 - 8 * ch);
        }
        out = (out & mask) | (old & ~mask);
        memcpy(cp, &out, 4);
    } else {
        unsigned r = (unsigned)floorf(fminf(1, fmaxf(0, src[1])) * 31 + .5f),
                 g = (unsigned)floorf(fminf(1, fmaxf(0, src[2])) * 63 + .5f),
                 b = (unsigned)floorf(fminf(1, fmaxf(0, src[3])) * 31 + .5f);
        uint16_t v = (uint16_t)((r << 11) | (g << 5) | b), keep = 0;
        if (!(mask & 0x00ff0000u)) keep |= 0xf800;
        if (!(mask & 0x0000ff00u)) keep |= 0x07e0;
        if (!(mask & 0x000000ffu)) keep |= 0x001f;
        v = (uint16_t)((v & ~keep) | (old & keep));
        memcpy(cp, &v, 2);
    }
    m->pixels_written++;
}

/* Attributes at barycentric weights (perspective-correct texture coordinates). */
static void attributes(const struct vtx *v, const double bary[3], float colour[4], float *fog, float s[UNITS],
                       float t[UNITS])
{
    double w = 0;
    for (unsigned ch = 0; ch < 4; ++ch)
        colour[ch] = (float)(bary[0] * v[0].col[ch] + bary[1] * v[1].col[ch] + bary[2] * v[2].col[ch]);
    *fog = (float)(bary[0] * v[0].fog + bary[1] * v[1].fog + bary[2] * v[2].fog);
    for (unsigned i = 0; i < 3; ++i) w += bary[i] * v[i].inv_w;
    for (unsigned u = 0; u < UNITS; ++u) {
        double ss = 0, tt = 0;
        for (unsigned i = 0; i < 3; ++i) {
            ss += bary[i] * v[i].s[u] * v[i].inv_w;
            tt += bary[i] * v[i].t[u] * v[i].inv_w;
        }
        s[u] = (float)(ss / w);
        t[u] = (float)(tt / w);
    }
}

static double edge(const struct vtx *a, const struct vtx *b, double x, double y)
{
    return (b->x - a->x) * (y - a->y) - (b->y - a->y) * (x - a->x);
}

static void weights(const struct vtx *v, double area, double x, double y, double out[3])
{
    out[0] = edge(&v[1], &v[2], x, y) / area;
    out[1] = edge(&v[2], &v[0], x, y) / area;
    out[2] = edge(&v[0], &v[1], x, y) / area;
}

/* 1 when the fragment is discarded. */
static int shade(struct sis315_model *m, const struct vtx *v, double area, double x, double y, float colour[4])
{
    double b[3], bx[3], by[3];
    float fog, s[UNITS], t[UNITS], sx[UNITS], tx[UNITS], sy[UNITS], ty[UNITS], c2[4], f2;
    unsigned n = units(m);
    weights(v, area, x, y, b);
    attributes(v, b, colour, &fog, s, t);
    /* Spec 7.3, model reading (E15): with 0x8B04 bit 28 unit 0 is sampled (nearest) only to drop the
     * fragments whose texel alpha is zero; the colour is the vertex colour, no combiner applies. */
    if (R(m, 0x8b04) & 0x10000000u) {
        float tex[4];
        sample_level(m, 0, 0, 0, s[0], t[0], tex);
        return tex[0] == 0;
    }
    if (n && area != 0) {
        weights(v, area, x + 1, y, bx);
        weights(v, area, x, y + 1, by);
        attributes(v, bx, c2, &f2, sx, tx);
        attributes(v, by, c2, &f2, sy, ty);
    }
    for (unsigned u = 0; u < n; ++u) {
        uint32_t size = R(m, 0x8ba8 + 0x60 * u);
        double w = (size >> 12) & 0xfffu, h = size & 0xfffu, lambda = 0, tex4[4];
        float tex[4];
        if (area != 0) {
            double dx = hypot((sx[u] - s[u]) * w, (tx[u] - t[u]) * h), dy = hypot((sy[u] - s[u]) * w, (ty[u] - t[u]) * h);
            double rho = fmax(dx, dy);
            lambda = rho > 0 ? log2(rho) : -1;
        }
        sample(m, u, s[u], t[u], lambda, tex);
        (void)tex4;
        combine(m, u, tex, colour);
    }
    if (R(m, 0x8b00) & 0x8u) {
        uint32_t fc = R(m, 0x8b3c);
        float c[3] = {(float)((fc >> 16) & 255) / 255, (float)((fc >> 8) & 255) / 255, (float)(fc & 255) / 255};
        for (unsigned ch = 1; ch < 4; ++ch) colour[ch] = fog * colour[ch] + (1 - fog) * c[ch - 1];
    }
    return 0;
}

static void triangle(struct sis315_model *m, const struct vtx *v)
{
    double area = edge(&v[0], &v[1], v[2].x, v[2].y);
    struct vtx ccw[3];
    if (area == 0 || !isfinite(area)) return;
    /* Spec 5.1: a lit two-sided triangle takes the colours of its orientation (window y grows
     * downward: a GL counter-clockwise triangle has a negative area here). */
    if (R(m, 0x8adc) == 1u && (R(m, 0x9400) & 0x9u) == 0x9u && area < 0) {
        for (unsigned k = 0; k < 3; ++k) { ccw[k] = v[k]; memcpy(ccw[k].col, v[k].col2, sizeof ccw[k].col); }
        v = ccw;
    }
    /* Spec 4 / 6.1: 0x8B00 bit 11 culls; 0x8AE8 bit 31 selects the culled GL orientation (window
     * y grows downward, so a GL counter-clockwise triangle has a negative area here). */
    if ((R(m, 0x8b00) & 0x800u) && R(m, 0x8adc) != 0x48u) {
        int ccw = area < 0, cull_ccw = (R(m, 0x8ae8) >> 31) != 0;
        if (ccw == cull_ccw) { m->culled++; return; }
    }
    double minx = fmin(v[0].x, fmin(v[1].x, v[2].x)), maxx = fmax(v[0].x, fmax(v[1].x, v[2].x)),
           miny = fmin(v[0].y, fmin(v[1].y, v[2].y)), maxy = fmax(v[0].y, fmax(v[1].y, v[2].y));
    uint32_t cy = R(m, 0x8b64), cx = R(m, 0x8b68);
    double lx = (cx >> 13) & 0x1fffu, hx = cx & 0x1fffu, ly = (cy >> 13) & 0x1fffu, hy = cy & 0x1fffu;
    if (minx < lx) minx = lx;
    if (miny < ly) miny = ly;
    if (maxx > hx) maxx = hx;
    if (maxy > hy) maxy = hy;
    m->primitives++;
    for (int y = (int)ceil(miny); y <= (int)floor(maxy); ++y)
        for (int x = (int)ceil(minx); x <= (int)floor(maxx); ++x) {
            /* Sample at the integer position (the viewport offsets already subtract 0.5). Top-left
             * rule approximation: a sample exactly on an edge belongs to the triangle when the
             * edge is a left or top edge. */
            double e[3] = {edge(&v[1], &v[2], x, y), edge(&v[2], &v[0], x, y), edge(&v[0], &v[1], x, y)};
            int inside = 1;
            for (unsigned i = 0; i < 3 && inside; ++i) {
                double s = area > 0 ? e[i] : -e[i];
                if (s < 0) inside = 0;
                else if (s == 0) {
                    const struct vtx *a = &v[(i + 1) % 3], *b = &v[(i + 2) % 3];
                    double dy = area > 0 ? b->y - a->y : a->y - b->y;
                    double dx = area > 0 ? b->x - a->x : a->x - b->x;
                    if (!(dy < 0 || (dy == 0 && dx > 0))) inside = 0;
                }
            }
            if (!inside) continue;
            float colour[4];
            double z = (e[0] * v[0].z + e[1] * v[1].z + e[2] * v[2].z) / area;
            if (shade(m, v, area, x, y, colour)) continue;
            pixel(m, x, y, z, colour);
        }
}

static void segment(struct sis315_model *m, const struct vtx *a, const struct vtx *b)
{
    double dx = b->x - a->x, dy = b->y - a->y;
    int steps = (int)ceil(fmax(fabs(dx), fabs(dy)));
    m->primitives++;
    for (int i = 0; i < steps; ++i) {
        double f = (double)i / steps, bary[3] = {1 - f, f, 0};
        float colour[4], fog, s[UNITS], t[UNITS];
        struct vtx v[3] = {*a, *b, *b};
        attributes(v, bary, colour, &fog, s, t);
        for (unsigned u = 0; u < units(m); ++u) {
            float tex[4];
            sample(m, u, s[u], t[u], 0, tex);
            combine(m, u, tex, colour);
        }
        if (R(m, 0x8b00) & 0x8u) {
            uint32_t fc = R(m, 0x8b3c);
            float c[3] = {(float)((fc >> 16) & 255) / 255, (float)((fc >> 8) & 255) / 255, (float)(fc & 255) / 255};
            for (unsigned ch = 1; ch < 4; ++ch) colour[ch] = fog * colour[ch] + (1 - fog) * c[ch - 1];
        }
        pixel(m, (int)floor(a->x + dx * f + .5), (int)floor(a->y + dy * f + .5), a->z + (b->z - a->z) * f, colour);
    }
}

/* Model assumption (E11): the transform engine clips against the near (z' >= 0) and far
 * (z' <= w) planes of the 0x95A0 output, like GL's z clip planes after the 0x95A0 scale; x and y
 * are bounded by the clip rectangle at rasterisation. */
static unsigned clip_poly(const struct cv *in, unsigned n, struct cv *out)
{
    struct cv tmp[8];
    const struct cv *src = in;
    unsigned count = n;
    for (int plane = 0; plane < 2; ++plane) {
        struct cv *dst = plane ? out : tmp;
        unsigned k = 0;
        for (unsigned i = 0; i < count; ++i) {
            const struct cv *a = &src[i], *b = &src[(i + 1) % count];
            double da = plane ? a->c[3] - a->c[2] : a->c[2], db = plane ? b->c[3] - b->c[2] : b->c[2];
            if (da >= 0) dst[k++] = *a;
            if ((da >= 0) != (db >= 0) && k < 8) {
                double f = da / (da - db);
                struct cv *c = &dst[k++];
                for (unsigned r = 0; r < 4; ++r) c->c[r] = a->c[r] + (b->c[r] - a->c[r]) * f;
                c->eye = a->eye + (b->eye - a->eye) * f;
                for (unsigned ch = 0; ch < 4; ++ch) {
                    c->col[ch] = (float)(a->col[ch] + (b->col[ch] - a->col[ch]) * f);
                    c->col2[ch] = (float)(a->col2[ch] + (b->col2[ch] - a->col2[ch]) * f);
                }
                for (unsigned u = 0; u < UNITS; ++u) {
                    c->s[u] = (float)(a->s[u] + (b->s[u] - a->s[u]) * f);
                    c->t[u] = (float)(a->t[u] + (b->t[u] - a->t[u]) * f);
                }
            }
            if (k >= 8) break;
        }
        src = dst;
        count = k;
    }
    return count;
}

static int packet(struct sis315_model *m, const uint32_t *d, unsigned n)
{
    unsigned size = (R(m, 0x8ae0) >> 20) & 0x3fu, prim = R(m, 0x8ae8) & 0xffu, per;
    int pre = R(m, 0x8adc) == 0x48u;
    /* Spec 7.3: the quad primitive with seven-word vertices and no 0x8ADC is the bitmap quad. */
    int bitmap = (prim == 0xa8 || prim == 0x28) && size == 7 && !R(m, 0x8adc);
    int lit = R(m, 0x8adc) == 1u;
    if (lit ? size < 6 || size > 11 : size != 4 && size != 6 && size != 8 && !bitmap) return fail(m, "vertex size");
    if (prim == 0x88 || prim == 0x08 || prim == 0xa8 || prim == 0x28) per = 3;
    else if (prim == 0xa4 || prim == 0x24) per = 2;
    else if (prim == 0xa0 || prim == 0x20) per = 1;
    else return fail(m, "primitive type");
    if (n % (size * per)) return fail(m, "partial primitive");
    m->packets++;
    for (unsigned i = 0; i < n; i += size * per) {
        struct vtx v[8];
        if (pre || bitmap) {
            for (unsigned k = 0; k < per; ++k) {
                if (bitmap) bitmap_vertex(d + i + k * size, &v[k]);
                else pretransformed(d + i + k * size, &v[k]);
            }
            if (per == 3) triangle(m, v);
            if (m->error) return -1;
            continue;
        }
        struct cv c[3], poly[8];
        for (unsigned k = 0; k < per; ++k) fetch(m, d + i + k * size, size, &c[k]);
        if (per == 3) {
            unsigned count = clip_poly(c, 3, poly);
            if (count < 3) { m->clipped++; continue; }
            if (count != 3) m->clipped++;
            int dropped = 0;
            for (unsigned k = 0; k < count; ++k) dropped |= project(m, &poly[k], &v[k]);
            if (dropped) continue;
            for (unsigned k = 1; k + 1 < count; ++k) {
                struct vtx tri[3] = {v[0], v[k], v[k + 1]};
                triangle(m, tri);
            }
        } else if (per == 2) {
            double za = c[0].c[2], zb = c[1].c[2], wa = c[0].c[3] - za, wb = c[1].c[3] - zb;
            if ((za < 0 && zb < 0) || (wa < 0 && wb < 0)) { m->clipped++; continue; }
            for (unsigned plane = 0; plane < 2; ++plane) {
                double da = plane ? c[0].c[3] - c[0].c[2] : c[0].c[2], db = plane ? c[1].c[3] - c[1].c[2] : c[1].c[2];
                if ((da < 0) != (db < 0)) {
                    double f = da / (da - db);
                    struct cv *out = da < 0 ? &c[0] : &c[1], *keep = da < 0 ? &c[1] : &c[0];
                    struct cv mid = *keep;
                    for (unsigned r = 0; r < 4; ++r) mid.c[r] = c[0].c[r] + (c[1].c[r] - c[0].c[r]) * f;
                    mid.eye = c[0].eye + (c[1].eye - c[0].eye) * f;
                    for (unsigned ch = 0; ch < 4; ++ch) mid.col[ch] = (float)(c[0].col[ch] + (c[1].col[ch] - c[0].col[ch]) * f);
                    *out = mid;
                    m->clipped++;
                }
            }
            if (project(m, &c[0], &v[0]) | project(m, &c[1], &v[1])) continue;
            segment(m, &v[0], &v[1]);
        } else {
            if (c[0].c[2] < 0 || c[0].c[2] > c[0].c[3] || project(m, &c[0], &v[0])) { m->clipped++; continue; }
            double bary[3] = {1, 0, 0};
            float colour[4], fog, s[UNITS], t[UNITS];
            struct vtx tri[3] = {v[0], v[0], v[0]};
            attributes(tri, bary, colour, &fog, s, t);
            for (unsigned u = 0; u < units(m); ++u) {
                float tex[4];
                sample(m, u, s[u], t[u], 0, tex);
                combine(m, u, tex, colour);
            }
            if (R(m, 0x8b00) & 0x8u) {
                uint32_t fc = R(m, 0x8b3c);
                float cf[3] = {(float)((fc >> 16) & 255) / 255, (float)((fc >> 8) & 255) / 255, (float)(fc & 255) / 255};
                for (unsigned ch = 1; ch < 4; ++ch) colour[ch] = fog * colour[ch] + (1 - fog) * cf[ch - 1];
            }
            m->primitives++;
            pixel(m, (int)floor(v[0].x + .5), (int)floor(v[0].y + .5), v[0].z, colour);
        }
        if (m->error) return -1;
    }
    return 0;
}

int sis315_model_run(struct sis315_model *m, const uint32_t *w, unsigned count)
{
    unsigned i = 0;
    while (i < count && !m->error) {
        uint32_t h = w[i];
        if (h == 0x168F0000u) { ++i; continue; }
        if ((h & 0xFFFF0000u) == 0x36800000u) {
            unsigned r = h & 0xffffu;
            if (i + 1 >= count) return fail(m, "truncated write");
            if (r < 0x8000u || r > 0x9ffcu || (r & 3u)) return fail(m, "register range");
            R(m, r) = w[i + 1];
            m->writes3d++;
            i += 2;
            continue;
        }
        if (h == 0x968A0005u || h == 0xB68A0000u) {
            unsigned n;
            if (i + 1 >= count || (w[i + 1] & 0xFFF00000u) != 0x62100000u) return fail(m, "packet header");
            n = w[i + 1] & 0xfffffu;
            if (n > count - i - 2) return fail(m, "truncated packet");
            if (h == 0x968A0005u) {
                if (n != 6 || fill(m, w + i + 2)) return fail(m, "fill packet");
            } else if (packet(m, w + i + 2, n)) {
                return -1;
            }
            i += 2 + n;
            continue;
        }
        return fail(m, "unknown record");
    }
    return m->error ? -1 : 0;
}
