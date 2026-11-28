/* SPDX-License-Identifier: MIT
 * fx-nv30 round 3: host model of the NV30/NV40 3D engine (RANKINE
 * 0x0397/0x0497/0x0697, CURIE 0x4097/0x4497) for the host tests of the
 * NV34/NV40 models. It executes the 3D methods a channel's PGRAPH receives
 * and renders into the model's memory through the context DMA objects the
 * methods name, so a GL triangle submitted by the unmodified Mesa 21.3.9 nv30
 * driver becomes pixels the test can read.
 *
 * Every encoding is taken from the upstream driver that produces it, never
 * invented: vertex programs from nvfx_vertprog.c (emit_src/emit_dst/
 * nvfx_vp_emit) with nv30_vertprog.h/nv40_vertprog.h, fragment programs from
 * nvfx_fragprog.c (emit_src/emit_dst/nvfx_fp_emit) with nvfx_shader.h,
 * registers from nv30-40_3d.xml.h, the swizzled layout from nv30_transfer.c
 * swizzle2d_ptr, vertex fetch from nv30_vbo.c/nv30_push.c, the blit path
 * from nv30_transfer.c nv30_transfer_rect_blit. What upstream leaves to the
 * hardware (rasterization rule, interpolation) follows the GL rules the
 * driver targets: pixel centres at +0.5, top-left fill rule, perspective-
 * correct interpolation. Features the model does not implement (blending,
 * alpha/stencil test, culling, clipping of w <= 0, branches, conditional
 * execution, mipmapped texture filters) make it report an error
 * instead of drawing something approximate: a host pass is evidence of the
 * command path, not of silicon behaviour. */
#ifndef CIUKI_NV30_GR3D_MODEL_H
#define CIUKI_NV30_GR3D_MODEL_H
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* The memory behind a context DMA object: a pointer to `bytes` at
 * `offset`, or NULL (out of the object's range). */
typedef uint8_t *(*gr3d_mem_fn)(void *ctx, uint32_t dma_handle, uint64_t offset, uint64_t bytes);

struct gr3d_vtx {
    float pos[4], out[16][4]; /* out: 0 COL0 1 COL1 2 BFC0 3 BFC1 4 FOGC 5 PSZ 8+n TC(n) */
};
struct gr3d {
    int curie;
    void *ctx;
    gr3d_mem_fn mem;
    uint32_t r[0x2000 / 4];
    float vpc[544][4];
    uint32_t vpi[544][4];
    uint32_t upload_inst, upload_word, upload_const;
    float attr[16][4];
    uint32_t inline_words, inline_pos;
    float inline_buf[64];
    struct gr3d_vtx v[4];
    uint32_t nv, nvert_prim, prim;
    /* statistics */
    uint32_t clears, triangles, pixels, vertices, vp_runs, fp_runs, tex_fetches, depth_rejects;
    /* Round 5: index batches executed, and an optional hook run when
     * VB_INDEX_BATCH arrives, before the indices are fetched: the host test
     * plays the client's CPU or other channel rewriting its index buffer
     * between the kernel's scan and the GPU's fetch. */
    uint32_t index_batches;
    void (*before_index_fetch)(void *arg);
    void *before_index_arg;
    char error[200];
};

static void gr3d_fail(struct gr3d *g, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
#include <stdarg.h>
static void gr3d_fail(struct gr3d *g, const char *fmt, ...)
{
    if (g->error[0])
        return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g->error, sizeof(g->error), fmt, ap);
    va_end(ap);
}

#define GR(m) (g->r[(m) / 4])

static float gr3d_f(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }

static void gr3d_init(struct gr3d *g, int curie, void *ctx, gr3d_mem_fn mem)
{
    memset(g, 0, sizeof(*g));
    g->curie = curie;
    g->ctx = ctx;
    g->mem = mem;
    for (int i = 0; i < 16; i++)
        g->attr[i][3] = 1.0f;
}

/* nv30_transfer.c swizzle2d_ptr: offset (in texels) of (x, y) in a
 * swizzled w x h surface (powers of two). */
static uint32_t gr3d_swz(uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    uint32_t k = 0;
    while ((1u << (k + 1)) <= (w < h ? w : h))
        k++;
    uint32_t km = (1u << k) - 1, m = 0;
    for (uint32_t b = 0; b < k; b++)
        m |= ((x >> b) & 1u) << (2 * b) | ((y >> b) & 1u) << (2 * b + 1);
    m += (((y >> k) * (w >> k)) + (x >> k)) << k << k;
    (void)km;
    return m;
}

/* ------------------------------------------------------ vertex program --- */
struct gr3d_vsrc { int type, index, neg, abs; uint32_t swz[4]; };

static void gr3d_swizzle(const float *in, const struct gr3d_vsrc *s, float *out)
{
    for (int i = 0; i < 4; i++) {
        float v = in[s->swz[i]];
        if (s->abs)
            v = fabsf(v);
        out[i] = s->neg ? -v : v;
    }
}

static int gr3d_vp_run(struct gr3d *g, const float in[16][4], struct gr3d_vtx *o)
{
    float t[64][4];
    memset(t, 0, sizeof(t));
    memset(o, 0, sizeof(*o));
    for (int i = 0; i < 16; i++)
        o->out[i][3] = 1.0f;
    if (!g->curie && !g->upload_inst && !GR(0x1e94)) {
        /* NV30 DDX fixed transform path: MODELVIEW then PROJECTION,
         * followed by the optional per-unit texture matrix. */
        float eye[4]={0};
        for(int row=0;row<4;row++)for(int col=0;col<4;col++)
            eye[row]+=gr3d_f(GR(0x480+4*(row*4+col)))*in[0][col];
        for(int row=0;row<4;row++)for(int col=0;col<4;col++)
            o->pos[row]+=gr3d_f(GR(0x680+4*(row*4+col)))*eye[col];
        memcpy(o->out[0],in[3],16);memcpy(o->out[1],in[4],16);
        for(int u=0;u<8;u++) {
            if(GR(0x240+4*u)) {
                memset(o->out[8+u],0,16);
                for(int row=0;row<4;row++)for(int col=0;col<4;col++)
                    o->out[8+u][row]+=gr3d_f(GR(0x6c0+0x40*u+4*(row*4+col)))*in[8+u][col];
            } else memcpy(o->out[8+u],in[8+u],16);
        }
        return 0;
    }
    uint32_t pc = GR(0x1ea0); /* VP_START_FROM_ID */
    g->vp_runs++;
    for (uint32_t steps = 0; steps < 544; steps++, pc++) {
        if (pc >= 544) {
            gr3d_fail(g, "VP ran past the program memory");
            return -1;
        }
        const uint32_t *hw = g->vpi[pc];
        uint32_t vop, sop, input, cst, sr[3], neg_bit, swz_shift[4];
        int abs[3];
        if (!g->curie) {
            vop = (hw[1] >> 23) & 0x1f;
            sop = ((hw[0] & 1) << 4) | (hw[1] >> 28);
            input = (hw[1] >> 9) & 0xf;
            cst = (hw[1] >> 14) & 0x1ff;
            sr[0] = ((hw[1] & 0x1ff) << 6) | (hw[2] >> 26);
            sr[1] = (hw[2] >> 11) & 0x7fff;
            sr[2] = ((hw[2] & 0x7ff) << 4) | (hw[3] >> 28);
            neg_bit = 14;
            swz_shift[0] = 12; swz_shift[1] = 10; swz_shift[2] = 8; swz_shift[3] = 6;
            if ((hw[0] & (1u << 14)) || (hw[0] & (1u << 27)) || (hw[3] & 2)) {
                gr3d_fail(g, "VP %u: conditional or relative addressing not modelled", pc);
                return -1;
            }
        } else {
            vop = (hw[1] >> 22) & 0x1f;
            sop = (hw[1] >> 27) & 0x1f;
            input = (hw[1] >> 8) & 0xf;
            cst = (hw[1] >> 12) & 0x1ff;
            sr[0] = ((hw[1] & 0xff) << 9) | (hw[2] >> 23);
            sr[1] = (hw[2] >> 6) & 0x1ffff;
            sr[2] = ((hw[2] & 0x3f) << 11) | (hw[3] >> 21);
            neg_bit = 16;
            swz_shift[0] = 14; swz_shift[1] = 12; swz_shift[2] = 10; swz_shift[3] = 8;
            if ((hw[0] & (1u << 13)) || (hw[0] & (1u << 27)) || (hw[3] & 2)) {
                gr3d_fail(g, "VP %u: conditional or relative addressing not modelled", pc);
                return -1;
            }
        }
        for (int i = 0; i < 3; i++)
            abs[i] = (hw[0] >> (21 + i)) & 1;
        float src[3][4];
        for (int i = 0; i < 3; i++) {
            struct gr3d_vsrc s = {.type = (int)(sr[i] & 3), .neg = (int)((sr[i] >> neg_bit) & 1), .abs = abs[i]};
            s.index = (int)((sr[i] >> 2) & (g->curie ? 0x1f : 0xf));
            for (int k = 0; k < 4; k++)
                s.swz[k] = (sr[i] >> swz_shift[k]) & 3;
            const float *reg;
            static const float zero[4];
            switch (s.type) {
            case 1: reg = t[s.index]; break;
            case 2: reg = in[input]; break;
            case 3:
                if (cst >= 544) {
                    gr3d_fail(g, "VP %u: constant %u", pc, cst);
                    return -1;
                }
                reg = g->vpc[cst];
                break;
            default: reg = zero; break;
            }
            gr3d_swizzle(reg, &s, src[i]);
        }
        float vr[4] = {0}, sres = 0;
        const float *a = src[0], *b = src[1], *cc = src[2];
        switch (vop) {
        case 0: break;
        case 1: memcpy(vr, a, 16); break;
        case 2: for (int i = 0; i < 4; i++) vr[i] = a[i] * b[i]; break;
        case 3: for (int i = 0; i < 4; i++) vr[i] = a[i] + cc[i]; break; /* ADD uses src0 + src2 */
        case 4: for (int i = 0; i < 4; i++) vr[i] = a[i] * b[i] + cc[i]; break;
        case 5: vr[0] = vr[1] = vr[2] = vr[3] = a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; break;
        case 6: vr[0] = vr[1] = vr[2] = vr[3] = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + b[3]; break;
        case 7: vr[0] = vr[1] = vr[2] = vr[3] = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3]; break;
        case 9: for (int i = 0; i < 4; i++) vr[i] = a[i] < b[i] ? a[i] : b[i]; break;
        case 10: for (int i = 0; i < 4; i++) vr[i] = a[i] > b[i] ? a[i] : b[i]; break;
        case 11: for (int i = 0; i < 4; i++) vr[i] = a[i] < b[i] ? 1.0f : 0.0f; break;
        case 12: for (int i = 0; i < 4; i++) vr[i] = a[i] >= b[i] ? 1.0f : 0.0f; break;
        case 14: for (int i = 0; i < 4; i++) vr[i] = a[i] - floorf(a[i]); break;
        case 15: for (int i = 0; i < 4; i++) vr[i] = floorf(a[i]); break;
        default:
            gr3d_fail(g, "VP %u: vector opcode %u not modelled", pc, vop);
            return -1;
        }
        switch (sop) {
        case 0: break;
        case 1: sres = cc[0]; break;
        case 2: sres = 1.0f / cc[0]; break;
        case 4: sres = 1.0f / sqrtf(fabsf(cc[0])); break;
        case 13: sres = log2f(fabsf(cc[0])); break;
        case 14: sres = exp2f(cc[0]); break;
        default:
            gr3d_fail(g, "VP %u: scalar opcode %u not modelled", pc, sop);
            return -1;
        }
        /* Destinations: emit_dst/nvfx_vp_emit. Masks X=8 Y=4 Z=2 W=1. */
        for (int slot = 0; slot < 2; slot++) {
            int active = slot ? sop != 0 : vop != 0;
            if (!active)
                continue;
            uint32_t mask, dest;
            int output, temp = -1;
            if (!g->curie) {
                output = (hw[0] >> 20) & 1;
                dest = (hw[3] >> 2) & 0x1f;
                mask = slot ? (output ? hw[3] >> 16 : hw[3] >> 24) & 0xf : (output ? hw[3] >> 12 : hw[3] >> 20) & 0xf;
                if (!output && ((hw[0] >> 16) & 0xf) != 0xf)
                    temp = (int)((hw[0] >> 16) & 0xf);
            } else {
                output = slot ? (hw[3] >> 12) & 1 : (hw[0] >> 30) & 1;
                dest = (hw[3] >> 2) & 0x1f;
                mask = slot ? (hw[3] >> 17) & 0xf : (hw[3] >> 13) & 0xf;
                uint32_t ti = slot ? (hw[3] >> 7) & 0x1f : (hw[0] >> 15) & 0x3f;
                if (!output && ti != (slot ? 0x1fu : 0x3fu))
                    temp = (int)ti;
            }
            float *d = NULL;
            if (output) {
                int idx;
                if (!g->curie)
                    idx = dest == 0 ? -1 : dest == 3 ? 0 : dest == 4 ? 1 : dest == 1 ? 2 : dest == 2 ? 3 : dest == 5 ? 4
                        : dest == 6 ? 5 : dest >= 8 && dest < 16 ? (int)dest : -2;
                else
                    idx = dest == 0 ? -1 : dest == 1 ? 0 : dest == 2 ? 1 : dest == 3 ? 2 : dest == 4 ? 3 : dest == 5 ? 4
                        : dest == 6 ? 5 : dest >= 7 && dest < 15 ? (int)dest + 1 : -2;
                if (idx == -2) {
                    gr3d_fail(g, "VP %u: output %u not modelled", pc, dest);
                    return -1;
                }
                d = idx == -1 ? o->pos : o->out[idx];
            } else if (temp >= 0) {
                d = t[temp];
            }
            if (!d)
                continue;
            for (int k = 0; k < 4; k++)
                if (mask & (8u >> k)) {
                    float v = slot ? sres : vr[k];
                    if (g->curie && (hw[0] >> 26) & 1)
                        v = v < 0 ? 0 : v > 1 ? 1 : v;
                    d[k] = v;
                }
        }
        if (hw[3] & 1)
            return 0;
    }
    gr3d_fail(g, "VP did not reach its LAST instruction");
    return -1;
}

/* ---------------------------------------------------- fragment program --- */
struct gr3d_frag {
    float in[16][4];  /* 0 POSITION 1 COL0 2 COL1 3 FOGC 4+n TC(n) */
};

static int gr3d_tex(struct gr3d *g, uint32_t unit, const float *coord, int project, float *out);

static float gr3d_rc_input(struct gr3d *g,uint32_t input,int k,const float regs[64][4])
{
    unsigned src=input&15,component=(input&16)?3:k;float v;
    if(src==0)v=0;
    else if(src==1||src==2){uint32_t c=GR(src==1?0x908:0x90c);v=((c>>(component==3?24:16-8*component))&255)/255.f;}
    else if(src>=8&&src<12)v=regs[src-8][component];
    else {gr3d_fail(g,"DDX combiner input %u not modelled",src);return 0;}
    switch((input>>5)&7) {
    case 0:return fmaxf(0,v);case 1:return 1-fmaxf(0,v);
    case 2:return 2*fmaxf(0,v)-1;case 3:return 1-2*fmaxf(0,v);
    case 4:return fmaxf(0,v)-.5f;case 5:return .5f-fmaxf(0,v);
    case 6:return v;default:return -v;
    }
}

static int gr3d_fp_run(struct gr3d *g, const struct gr3d_frag *f, float color[4])
{
    float rr[64][4], hh[64][4];
    memset(rr, 0, sizeof(rr));
    memset(hh, 0, sizeof(hh));
    uint32_t fp = GR(0x08e4), dma = (fp & 3) == 1 ? GR(0x0184) : (fp & 3) == 2 ? GR(0x0188) : 0;
    uint64_t off = fp & ~3u;
    int half_color = 0, wrote = 0;
    g->fp_runs++;
    for (uint32_t n = 0; n < 1024; n++) {
        const uint8_t *p = g->mem(g->ctx, dma, off, 16);
        if (!p) {
            gr3d_fail(g, "FP instruction %u at %#llx unreachable", n, (unsigned long long)off);
            return -1;
        }
        uint32_t hw[4];
        memcpy(hw, p, 16);
        if (hw[2] & 0x80000000u && g->curie) {
            gr3d_fail(g, "FP %u: branch not modelled", n);
            return -1;
        }
        int konst = (hw[1] & 3) == 2 || (hw[2] & 3) == 2 || (hw[3] & 3) == 2;
        float imm[4] = {0};
        if (konst) {
            const uint8_t *q = g->mem(g->ctx, dma, off + 16, 16);
            if (!q) {
                gr3d_fail(g, "FP constant unreachable");
                return -1;
            }
            memcpy(imm, q, 16);
        }
        if (((hw[1] >> 18) & 7) != 7 || (hw[0] & (1u << 8))) {
            gr3d_fail(g, "FP %u: condition codes not modelled", n);
            return -1;
        }
        uint32_t op = (hw[0] >> 24) & 0x3f, input = (hw[0] >> 13) & 0xf, unit = (hw[0] >> 17) & 0xf;
        float s[3][4];
        for (int i = 0; i < 3; i++) {
            uint32_t sr = hw[i + 1];
            uint32_t type = sr & 3, idx = (sr >> 2) & 0x3f;
            const float *reg;
            static const float zero[4];
            if (type == 0)
                reg = (sr >> 8) & 1 ? hh[idx] : rr[idx];
            else if (type == 1)
                reg = f->in[input];
            else if (type == 2)
                reg = imm;
            else
                reg = zero;
            struct gr3d_vsrc v = {.neg = (int)((sr >> 17) & 1), .abs = (int)((hw[1] >> (29 + i)) & 1)};
            for (int k = 0; k < 4; k++)
                v.swz[k] = (sr >> (9 + 2 * k)) & 3;
            gr3d_swizzle(reg, &v, s[i]);
        }
        float r[4] = {0};
        const float *a = s[0], *b = s[1], *c = s[2];
        switch (op) {
        case 0x00: break;
        case 0x01: memcpy(r, a, 16); break;
        case 0x02: for (int i = 0; i < 4; i++) r[i] = a[i] * b[i]; break;
        case 0x03: for (int i = 0; i < 4; i++) r[i] = a[i] + b[i]; break;
        case 0x04: for (int i = 0; i < 4; i++) r[i] = a[i] * b[i] + c[i]; break;
        case 0x05: r[0] = r[1] = r[2] = r[3] = a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; break;
        case 0x06: r[0] = r[1] = r[2] = r[3] = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3]; break;
        case 0x08: for (int i = 0; i < 4; i++) r[i] = a[i] < b[i] ? a[i] : b[i]; break;
        case 0x09: for (int i = 0; i < 4; i++) r[i] = a[i] > b[i] ? a[i] : b[i]; break;
        case 0x10: for (int i = 0; i < 4; i++) r[i] = a[i] - floorf(a[i]); break;
        case 0x11: for (int i = 0; i < 4; i++) r[i] = floorf(a[i]); break;
        case 0x17: case 0x18:
            if (gr3d_tex(g, unit, a, op == 0x18, r))
                return -1;
            break;
        case 0x1a: r[0] = r[1] = r[2] = r[3] = 1.0f / a[0]; break;
        case 0x1c: r[0] = r[1] = r[2] = r[3] = exp2f(a[0]); break;
        case 0x1d: r[0] = r[1] = r[2] = r[3] = log2f(fabsf(a[0])); break;
        default:
            gr3d_fail(g, "FP %u: opcode %#x not modelled", n, op);
            return -1;
        }
        static const float scale[8] = {1, 2, 4, 8, 1, 0.5f, 0.25f, 0.125f};
        uint32_t sc = (hw[2] >> 28) & 7;
        for (int i = 0; i < 4; i++) {
            r[i] *= scale[sc];
            if (hw[0] >> 31)
                r[i] = r[i] < 0 ? 0 : r[i] > 1 ? 1 : r[i];
        }
        if (!(hw[0] & (1u << 30))) {
            uint32_t dst = (hw[0] >> 1) & (g->curie ? 0x3f : 0x1f), mask = (hw[0] >> 9) & 0xf;
            int half = (hw[0] >> 7) & 1;
            float *d = half ? hh[dst] : rr[dst];
            for (int i = 0; i < 4; i++)
                if (mask & (1u << i))
                    d[i] = r[i];
            if (dst == 0 && mask) {
                half_color = half;
                wrote = 1;
            }
        }
        off += konst ? 32 : 16;
        if (hw[0] & 1) {
            (void)wrote;
            memcpy(color, half_color ? hh[0] : rr[0], 16);
            if(!g->curie && (GR(0x8fc)&15)) {
                if((GR(0x8fc)&15)!=1 || GR(0x910)!=0xc00 || GR(0x914)!=0xc00 ||
                   (GR(0x8f4)!=0xc && GR(0x8f4)!=0x1c) || GR(0x8f8)!=0x1c00) {
                    gr3d_fail(g,"DDX register combiner configuration not modelled");return -1;
                }
                for(int k=0;k<4;k++) {
                    uint32_t inp=GR(k==3?0x900:0x904);
                    float a=gr3d_rc_input(g,inp>>24,k,(const float(*)[4])hh);
                    float b=gr3d_rc_input(g,inp>>16,k,(const float(*)[4])hh);
                    float c=gr3d_rc_input(g,inp>>8,k,(const float(*)[4])hh);
                    float d=gr3d_rc_input(g,inp,k,(const float(*)[4])hh);
                    color[k]=fmaxf(0,fminf(1,a*b+c*d));
                }
                if(GR(0x8f4)==0x1c)color[0]=color[1]=color[2]=color[3];
            }
            return 0;
        }
    }
    gr3d_fail(g, "FP without END");
    return -1;
}

/* Textures (nv30_texture.c, nv30_transfer.c rect blit): 2D, nearest,
 * A8R8G8B8 (CURIE 0x05, RANKINE 0x06/0x12 RECT), swizzled or linear, the
 * identity swizzle 0xaae4 of nv30_format.c. */
static int gr3d_texel(struct gr3d *g, uint32_t unit, int x, int y, uint32_t w, uint32_t h,
                     uint32_t pitch, int linear, uint32_t fmt, float *out)
{
    uint32_t base=0x1a00+0x20*unit,f=GR(base+4),wrap=GR(base+8),cpp;
    int rgba=g->curie?fmt==5:fmt==6||fmt==0x12;
    int lum=g->curie?fmt==1:fmt==0||fmt==0x13||fmt==0x1b;
    int la=g->curie?fmt==0xb:fmt==0x1a||fmt==0x20;
    int rgb565=g->curie?fmt==4:fmt==5||fmt==0x11;
    if(!rgba&&!lum&&!la&&!rgb565){gr3d_fail(g,"texture format %#x not modelled",fmt);return -1;}
    cpp=rgba?4:lum?1:2;
    int xy[2]={x,y};uint32_t size[2]={w,h};
    for(int k=0;k<2;k++) {
        unsigned mode=(wrap>>(k*8))&0xf;
        if(mode==1) {xy[k]%=(int)size[k];if(xy[k]<0)xy[k]+=size[k];}
        else if(mode==2) {int n=(int)size[k]*2;xy[k]%=n;if(xy[k]<0)xy[k]+=n;if(xy[k]>=(int)size[k])xy[k]=n-1-xy[k];}
        else if(mode==3)xy[k]=xy[k]<0?0:xy[k]>=(int)size[k]?(int)size[k]-1:xy[k];
        else if(mode==4 || mode==5) {
            if(xy[k]<0||xy[k]>=(int)size[k]){uint32_t b=GR(base+0x1c);out[0]=((b>>16)&255)/255.f;out[1]=((b>>8)&255)/255.f;out[2]=(b&255)/255.f;out[3]=(b>>24)/255.f;return 0;}
        } else {gr3d_fail(g,"texture wrap %u not modelled",mode);return -1;}
    }
    uint64_t at=linear?(uint64_t)xy[1]*pitch+(uint64_t)xy[0]*cpp:(uint64_t)gr3d_swz(xy[0],xy[1],w,h)*cpp;
    uint32_t dma=(f&3)==1?GR(0x184):GR(0x188),v=0;
    uint8_t *p=g->mem(g->ctx,dma,GR(base)+at,cpp);
    if(!p){gr3d_fail(g,"texture unit %u texel unreachable",unit);return -1;}
    memcpy(&v,p,cpp);float raw[4];
    if(rgba){raw[0]=((v>>16)&255)/255.f;raw[1]=((v>>8)&255)/255.f;raw[2]=(v&255)/255.f;raw[3]=(v>>24)/255.f;}
    else if(rgb565){raw[0]=((v>>11)&31)/31.f;raw[1]=((v>>5)&63)/63.f;raw[2]=(v&31)/31.f;raw[3]=1;}
    else {raw[0]=raw[1]=raw[2]=(v&255)/255.f;raw[3]=la?(v>>8)/255.f:1;}
    uint32_t filter=GR(base+0x14),swz=GR(base+0x10)&0xffff;
    for(int k=0;k<4;k++) {
        /* SIGNED_RED/GREEN/BLUE/ALPHA in the pinned class header. */
        unsigned flag=k==3?31:30-k;
        if(filter&(1u<<flag)){unsigned b=(unsigned)lrintf(raw[k]*255);raw[k]=(float)(int8_t)b/127.f;if(raw[k]<-1)raw[k]=-1;}
    }
    for(int k=0;k<4;k++) {
        unsigned shift=(3-k)*2,sel=(swz>>(8+shift))&3,src=3-((swz>>shift)&3);
        if(sel>2){gr3d_fail(g,"texture swizzle selector 3");return -1;}
        out[k]=sel==0?0:sel==1?1:raw[src];
    }
    return 0;
}
static int gr3d_tex(struct gr3d *g, uint32_t unit, const float *coord, int project, float *out)
{
    uint32_t base=0x1a00+0x20*unit,f=GR(base+4),en=GR(base+0xc);
    g->tex_fetches++;
    if(!(en&(g->curie?0x80000000u:0x40000000u))){memset(out,0,16);return 0;}
    uint32_t fmt=g->curie?(f>>8)&0x1f:(f>>8)&255,dims=(f>>4)&0xf;
    int rect=g->curie?(f&0x4000)!=0:fmt==0x12||fmt==0x11||fmt==0x13||fmt==0x1b||fmt==0x20;
    int linear=g->curie?(f&0x2000)!=0:rect;
    if(dims!=1 && dims!=2){gr3d_fail(g,"texture dimension %u not modelled",dims);return -1;}
    uint32_t w,h,pitch=g->curie?GR(0x1840+4*unit)&0xfffff:GR(base+0x10)>>16;
    if(g->curie||rect){w=GR(base+0x18)>>16;h=GR(base+0x18)&0xffff;}
    else {w=1u<<((f>>20)&15);h=1u<<((f>>24)&15);}
    if(dims==1)h=1;
    if(!w||!h){gr3d_fail(g,"empty texture");return -1;}
    float s=coord[0],t=dims==1?0:coord[1];
    if(project){s/=coord[3];t/=coord[3];}
    if(!rect){s*=w;t*=h;}
    uint32_t filter=GR(base+0x14),min=(filter>>16)&15,mag=(filter>>24)&15;
    if(min!=1 && min!=2){gr3d_fail(g,"mipmapped filter %u not modelled",min);return -1;}
    if(mag==2 || min==2) {
        s-=.5f;t=dims==1?0:t-.5f;
        int x=(int)floorf(s),y=(int)floorf(t);float a=s-x,b=t-y,v[4][4];
        for(int k=0;k<4;k++)if(gr3d_texel(g,unit,x+(k&1),y+(k>>1),w,h,pitch,linear,fmt,v[k]))return -1;
        for(int k=0;k<4;k++)out[k]=(v[0][k]*(1-a)+v[1][k]*a)*(1-b)+(v[2][k]*(1-a)+v[3][k]*a)*b;
        return 0;
    }
    return gr3d_texel(g,unit,(int)floorf(s),(int)floorf(t),w,h,pitch,linear,fmt,out);
}

/* --------------------------------------------------------- framebuffer --- */
static uint8_t *gr3d_target(struct gr3d *g, int zeta, uint32_t x, uint32_t y, uint32_t *cpp)
{
    uint32_t fmt = GR(0x0208);
    uint32_t c = zeta ? ((fmt & 0xe0) == 0x20 ? 2 : 4) : ((fmt & 0x1f) == 3 ? 2 : 4);
    uint32_t pitch = zeta ? (g->curie ? GR(0x022c) : GR(0x020c) >> 16) : (g->curie ? GR(0x020c) : GR(0x020c) & 0xffff);
    uint64_t at;
    if ((fmt & 0xf00) == 0x200)
        at = (uint64_t)gr3d_swz(x, y, 1u << ((fmt >> 16) & 0xff), 1u << ((fmt >> 24) & 0xff)) * c;
    else
        at = (uint64_t)y * pitch + (uint64_t)x * c;
    *cpp = c;
    return g->mem(g->ctx, zeta ? GR(0x0198) : GR(0x0194), (zeta ? GR(0x0214) : GR(0x0210)) + at, c);
}

static uint32_t gr3d_pack(struct gr3d *g, const float *c)
{
    uint32_t v[4];
    for (int i = 0; i < 4; i++) {
        float x = c[i] < 0 ? 0 : c[i] > 1 ? 1 : c[i];
        v[i] = (uint32_t)lrintf(x * 255.0f);
    }
    if ((GR(0x0208) & 0x1f) == 3)
        return (uint32_t)lrintf((c[0] < 0 ? 0 : c[0] > 1 ? 1 : c[0]) * 31.0f) << 11 |
               (uint32_t)lrintf((c[1] < 0 ? 0 : c[1] > 1 ? 1 : c[1]) * 63.0f) << 5 |
               (uint32_t)lrintf((c[2] < 0 ? 0 : c[2] > 1 ? 1 : c[2]) * 31.0f);
    (void)g;
    return v[3] << 24 | v[0] << 16 | v[1] << 8 | v[2];
}

/* The surface clip: RT_HORIZ/RT_VERT, SCISSOR, VIEWPORT_HORIZ/VERT. */
static void gr3d_bounds(struct gr3d *g, int *x0, int *y0, int *x1, int *y1)
{
    uint32_t c[3][2] = {{GR(0x0200), GR(0x0204)}, {GR(0x08c0), GR(0x08c4)}, {GR(0x0a00), GR(0x0a04)}};
    *x0 = *y0 = 0;
    *x1 = *y1 = 4096;
    for (int i = 0; i < 3; i++) {
        int x = (int)(c[i][0] & 0xffff), w = (int)(c[i][0] >> 16), y = (int)(c[i][1] & 0xffff), h = (int)(c[i][1] >> 16);
        if (i && !w && !h)
            continue; /* never programmed */
        if (x > *x0) *x0 = x;
        if (y > *y0) *y0 = y;
        if (x + w < *x1) *x1 = x + w;
        if (y + h < *y1) *y1 = y + h;
    }
}

static void gr3d_clear(struct gr3d *g, uint32_t what)
{
    int x0, y0, x1, y1;
    g->clears++;
    gr3d_bounds(g, &x0, &y0, &x1, &y1);
    uint32_t cmask = (what >> 4) & 0xf;
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) {
            uint32_t cpp;
            if (cmask && (GR(0x0220) & 1)) {
                uint8_t *p = gr3d_target(g, 0, (uint32_t)x, (uint32_t)y, &cpp);
                if (!p) {
                    gr3d_fail(g, "clear: colour (%d,%d) unreachable", x, y);
                    return;
                }
                uint32_t old = 0, v = GR(0x1d90), m = 0;
                if (cmask != 0xf && cpp == 4) {
                    memcpy(&old, p, 4);
                    m = (cmask & 1 ? 0x00ff0000u : 0) | (cmask & 2 ? 0x0000ff00u : 0) | (cmask & 4 ? 0xffu : 0) |
                        (cmask & 8 ? 0xff000000u : 0);
                    v = (v & m) | (old & ~m);
                }
                memcpy(p, &v, cpp);
            }
            if (what & 3) {
                uint8_t *p = gr3d_target(g, 1, (uint32_t)x, (uint32_t)y, &cpp);
                if (!p) {
                    gr3d_fail(g, "clear: zeta (%d,%d) unreachable", x, y);
                    return;
                }
                uint32_t old = 0, v = GR(0x1d8c);
                memcpy(&old, p, cpp);
                if (cpp == 4)
                    v = ((what & 1) ? v & 0xffffff00u : old & 0xffffff00u) | ((what & 2) ? v & 0xff : old & 0xff);
                memcpy(p, &v, cpp);
            }
        }
}

static void gr3d_triangle(struct gr3d *g, const struct gr3d_vtx *a, const struct gr3d_vtx *b, const struct gr3d_vtx *c)
{
    const struct gr3d_vtx *v[3] = {a, b, c};
    float wx[3], wy[3], wz[3], iw[3];
    if (GR(0x183c)) { /* CULL_FACE_ENABLE */
        gr3d_fail(g, "culling not modelled");
        return;
    }
    if (GR(0x0310) || GR(0x0304) || GR(0x0328) || GR(0x0348) || GR(0x0374)) {
        gr3d_fail(g, "blend/alpha/stencil/logic op not modelled (%08x %08x %08x %08x %08x)", GR(0x0310), GR(0x0304),
                  GR(0x0328), GR(0x0348), GR(0x0374));
        return;
    }
    for (int i = 0; i < 3; i++) {
        float w = v[i]->pos[3];
        if (!(w > 0)) {
            gr3d_fail(g, "clipping of w <= 0 not modelled");
            return;
        }
        iw[i] = 1.0f / w;
        /* window = ndc * VIEWPORT_SCALE + VIEWPORT_TRANSLATE (0x0a20/0x0a30) */
        wx[i] = v[i]->pos[0] * iw[i] * gr3d_f(GR(0x0a30)) + gr3d_f(GR(0x0a20));
        wy[i] = v[i]->pos[1] * iw[i] * gr3d_f(GR(0x0a34)) + gr3d_f(GR(0x0a24));
        wz[i] = v[i]->pos[2] * iw[i] * gr3d_f(GR(0x0a38)) + gr3d_f(GR(0x0a28));
    }
    float area = (wx[1] - wx[0]) * (wy[2] - wy[0]) - (wx[2] - wx[0]) * (wy[1] - wy[0]);
    if (area == 0)
        return;
    g->triangles++;
    int x0, y0, x1, y1;
    gr3d_bounds(g, &x0, &y0, &x1, &y1);
    float minx = fminf(wx[0], fminf(wx[1], wx[2])), maxx = fmaxf(wx[0], fmaxf(wx[1], wx[2]));
    float miny = fminf(wy[0], fminf(wy[1], wy[2])), maxy = fmaxf(wy[0], fmaxf(wy[1], wy[2]));
    if ((int)floorf(minx) > x0) x0 = (int)floorf(minx);
    if ((int)floorf(miny) > y0) y0 = (int)floorf(miny);
    if ((int)ceilf(maxx) < x1) x1 = (int)ceilf(maxx);
    if ((int)ceilf(maxy) < y1) y1 = (int)ceilf(maxy);
    int flat = GR(0x0368) == 0x1d00; /* SHADE_MODEL_FLAT: the provoking vertex is the last (FLATSHADE_FIRST 0) */
    const struct gr3d_vtx *pv = GR(0x1454) ? a : c;
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) {
            float px = (float)x + 0.5f, py = (float)y + 0.5f, e[3];
            int inside = 1;
            for (int i = 0; i < 3 && inside; i++) {
                int j = (i + 1) % 3, k = (i + 2) % 3;
                /* edge opposite vertex k from i to j, oriented by the area sign */
                float ex = wx[j] - wx[i], ey = wy[j] - wy[i];
                float ev = (ex * (py - wy[i]) - ey * (px - wx[i])) * (area > 0 ? 1.0f : -1.0f);
                if (area < 0) { ex = -ex; ey = -ey; }
                /* top-left rule: a pixel centre exactly on an edge belongs to
                 * top edges (horizontal, interior below in y-down) and left edges */
                int topleft = (ey == 0 && ex > 0) || ey < 0;
                if (ev < 0 || (ev == 0 && !topleft))
                    inside = 0;
                e[k] = ev;
            }
            if (!inside)
                continue;
            float sum = e[0] + e[1] + e[2];
            float b[3] = {e[0] / sum, e[1] / sum, e[2] / sum};
            float z = b[0] * wz[0] + b[1] * wz[1] + b[2] * wz[2];
            float pw = b[0] * iw[0] + b[1] * iw[1] + b[2] * iw[2];
            struct gr3d_frag f;
            memset(&f, 0, sizeof(f));
            f.in[0][0] = px; f.in[0][1] = py; f.in[0][2] = z; f.in[0][3] = pw;
            for (int s = 0; s < 16; s++) {
                int slot = s == 1 ? 0 : s == 2 ? 1 : s == 3 ? 4 : s >= 4 && s < 12 ? s + 4 : -1;
                if (slot < 0)
                    continue;
                for (int k = 0; k < 4; k++) {
                    if (flat && (s == 1 || s == 2))
                        f.in[s][k] = pv->out[slot][k];
                    else
                        f.in[s][k] = (b[0] * v[0]->out[slot][k] * iw[0] + b[1] * v[1]->out[slot][k] * iw[1] +
                                      b[2] * v[2]->out[slot][k] * iw[2]) / pw;
                }
            }
            uint32_t cpp;
            if (GR(0x0a74)) { /* DEPTH_TEST_ENABLE */
                uint8_t *zp = gr3d_target(g, 1, (uint32_t)x, (uint32_t)y, &cpp);
                if (!zp) {
                    gr3d_fail(g, "zeta (%d,%d) unreachable", x, y);
                    return;
                }
                uint32_t old = 0, zmax = cpp == 4 ? 0xffffffu : 0xffffu;
                memcpy(&old, zp, cpp);
                uint32_t zo = cpp == 4 ? old >> 8 : old;
                float zc = z < 0 ? 0 : z > 1 ? 1 : z;
                uint32_t zn = (uint32_t)lrintf(zc * (float)zmax);
                int pass;
                switch (GR(0x0a6c)) {
                case 0x200: pass = 0; break;
                case 0x201: pass = zn < zo; break;
                case 0x202: pass = zn == zo; break;
                case 0x203: pass = zn <= zo; break;
                case 0x204: pass = zn > zo; break;
                case 0x205: pass = zn != zo; break;
                case 0x206: pass = zn >= zo; break;
                default: pass = 1; break;
                }
                if (!pass) {
                    g->depth_rejects++;
                    continue;
                }
                if (GR(0x0a70)) {
                    uint32_t nv = cpp == 4 ? zn << 8 | (old & 0xff) : zn;
                    memcpy(zp, &nv, cpp);
                }
            }
            float color[4];
            if (gr3d_fp_run(g, &f, color))
                return;
            uint8_t *cp = gr3d_target(g, 0, (uint32_t)x, (uint32_t)y, &cpp);
            if (!cp) {
                gr3d_fail(g, "colour (%d,%d) unreachable", x, y);
                return;
            }
            uint32_t pix = gr3d_pack(g, color), old = 0, mask = GR(0x0324);
            memcpy(&old, cp, cpp);
            if (cpp == 4) { /* COLOR_MASK B 0-7, G 8-15, R 16-23, A 24-31 (nv30-40_3d.xml.h:356-359) */
                uint32_t m = (mask & 0xff000000u ? 0xff000000u : 0) | (mask & 0x00ff0000u ? 0x00ff0000u : 0) |
                             (mask & 0x0000ff00u ? 0x0000ff00u : 0) | (mask & 0xffu ? 0xffu : 0);
                pix = (pix & m) | (old & ~m);
            }
            memcpy(cp, &pix, cpp);
            g->pixels++;
        }
}

/* ---------------------------------------------------------- primitives --- */
static void gr3d_vertex(struct gr3d *g, const float in[16][4])
{
    struct gr3d_vtx vx;
    if (!g->prim) {
        gr3d_fail(g, "vertex outside VERTEX_BEGIN_END");
        return;
    }
    if (gr3d_vp_run(g, in, &vx))
        return;
    g->vertices++;
    switch (g->prim) {
    case 5: /* TRIANGLES */
        g->v[g->nv++] = vx;
        if (g->nv == 3) {
            gr3d_triangle(g, &g->v[0], &g->v[1], &g->v[2]);
            g->nv = 0;
        }
        break;
    case 6: /* TRIANGLE_STRIP */
        if (g->nv < 2) {
            g->v[g->nv++] = vx;
            break;
        }
        if (g->nvert_prim & 1)
            gr3d_triangle(g, &g->v[1], &g->v[0], &vx);
        else
            gr3d_triangle(g, &g->v[0], &g->v[1], &vx);
        g->v[0] = g->v[1];
        g->v[1] = vx;
        break;
    case 7: case 10: /* TRIANGLE_FAN, POLYGON */
        if (g->nv < 2) {
            g->v[g->nv++] = vx;
            break;
        }
        gr3d_triangle(g, &g->v[0], &g->v[1], &vx);
        g->v[1] = vx;
        break;
    case 8: /* QUADS */
        g->v[g->nv++] = vx;
        if (g->nv == 4) {
            gr3d_triangle(g, &g->v[0], &g->v[1], &g->v[2]);
            gr3d_triangle(g, &g->v[0], &g->v[2], &g->v[3]);
            g->nv = 0;
        }
        break;
    default:
        gr3d_fail(g, "primitive %u not modelled", g->prim);
        return;
    }
    g->nvert_prim++;
}

/* Vertex fetch of element i (VTXFMT/VTXBUF, nv30_vbo.c:212-251). */
static void gr3d_fetch(struct gr3d *g, uint32_t i)
{
    float in[16][4];
    memcpy(in, g->attr, sizeof(in));
    for (int a = 0; a < 16; a++) {
        uint32_t fmt = GR(0x1740 + 4 * a), size = (fmt >> 4) & 0xf, stride = (fmt >> 8) & 0xff, vb = GR(0x1680 + 4 * a);
        if (!size)
            continue;
        uint32_t dma = vb & 0x80000000u ? GR(0x01a0) : GR(0x019c);
        if ((fmt & 0xf) != 2) {
            gr3d_fail(g, "vertex type %u not modelled", fmt & 0xf);
            return;
        }
        const uint8_t *p = g->mem(g->ctx, dma, (vb & 0x0fffffff) + (uint64_t)i * stride, size * 4);
        if (!p) {
            gr3d_fail(g, "vertex %u attribute %d unreachable", i, a);
            return;
        }
        float v[4] = {0, 0, 0, 1};
        memcpy(v, p, size * 4);
        memcpy(in[a], v, 16);
    }
    gr3d_vertex(g, (const float(*)[4])in);
}

static void gr3d_method(struct gr3d *g, uint32_t mthd, uint32_t data)
{
    if (g->error[0] || mthd >= 0x2000)
        return;
    GR(mthd) = data;
    if (mthd >= 0x0b80 && mthd < 0x0b90) {          /* VP_UPLOAD_INST(0..3) */
        g->vpi[g->upload_inst % 544][(mthd - 0x0b80) / 4] = data;
        if (mthd == 0x0b8c)
            g->upload_inst++;
    } else if (mthd == 0x1e9c) {                     /* VP_UPLOAD_FROM_ID */
        g->upload_inst = data;
    } else if (mthd == 0x1efc) {                     /* VP_UPLOAD_CONST_ID */
        g->upload_const = data;
    } else if (mthd >= 0x1f00 && mthd < 0x1f40) {   /* VP_UPLOAD_CONST(0..3) X..W */
        uint32_t k = (mthd - 0x1f00) / 4;
        memcpy(&g->vpc[(g->upload_const + k / 4) % 544][k % 4], &data, 4);
    } else if (mthd == 0x1d94) {                     /* CLEAR_BUFFERS */
        gr3d_clear(g, data);
    } else if (mthd == 0x1808) {                     /* VERTEX_BEGIN_END */
        if (data && g->prim)
            gr3d_fail(g, "VERTEX_BEGIN_END %u inside a primitive", data);
        g->prim = data;
        g->nv = 0;
        g->nvert_prim = 0;
        g->inline_pos = 0;
    } else if (mthd == 0x1814) {                     /* VB_VERTEX_BATCH */
        for (uint32_t i = 0; i <= (data >> 24) && !g->error[0]; i++)
            gr3d_fetch(g, (data & 0xffffff) + i);
    } else if (mthd == 0x180c) {                     /* VB_ELEMENT_U16 */
        gr3d_fetch(g, data & 0xffff);
        gr3d_fetch(g, data >> 16);
    } else if (mthd == 0x1810) {                     /* VB_ELEMENT_U32 */
        gr3d_fetch(g, data);
    } else if (mthd == 0x1818) {                     /* VERTEX_DATA: enabled V32_FLOAT attributes in order */
        uint32_t words = 0;
        for (int a = 0; a < 16; a++) {
            uint32_t fmt = GR(0x1740 + 4 * a);
            if (((fmt >> 4) & 0xf) && (fmt & 0xf) != 2) {
                gr3d_fail(g, "inline vertex type %u not modelled", fmt & 0xf);
                return;
            }
            words += (fmt >> 4) & 0xf;
        }
        if (!words || words > 64) {
            gr3d_fail(g, "VERTEX_DATA without a vertex format");
            return;
        }
        memcpy(&g->inline_buf[g->inline_pos++], &data, 4);
        if (g->inline_pos == words) {
            float in[16][4];
            memcpy(in, g->attr, sizeof(in));
            uint32_t at = 0;
            for (int a = 0; a < 16; a++) {
                uint32_t fmt = GR(0x1740 + 4 * a), size = (fmt >> 4) & 0xf;
                if (!size)
                    continue;
                float v[4] = {0, 0, 0, 1};
                memcpy(v, &g->inline_buf[at], size * 4);
                memcpy(in[a], v, 16);
                at += size;
            }
            g->inline_pos = 0;
            gr3d_vertex(g, (const float(*)[4])in);
        }
    } else if (mthd >= 0x1c00 && mthd < 0x1d00) {   /* VTX_ATTR_4F(i) X..W */
        uint32_t a = (mthd - 0x1c00) / 16, k = (mthd / 4) & 3;
        memcpy(&g->attr[a][k], &data, 4);
        if (a == 0 && k == 3)
            gr3d_vertex(g, (const float(*)[4])g->attr);
    } else if (mthd >= 0x1500 && mthd < 0x1600) {   /* VTX_ATTR_3F(i) X..Z */
        uint32_t a = (mthd - 0x1500) / 16, k = (mthd / 4) & 3;
        if (k < 3) {
            memcpy(&g->attr[a][k], &data, 4);
            g->attr[a][3] = 1.0f;
            if (a == 0 && k == 2)
                gr3d_vertex(g, (const float(*)[4])g->attr);
        }
    } else if (mthd >= 0x1880 && mthd < 0x1900) {   /* VTX_ATTR_2F(i) X, Y */
        uint32_t a = (mthd - 0x1880) / 8, k = (mthd / 4) & 1;
        memcpy(&g->attr[a][k], &data, 4);
        if (k == 1) {
            g->attr[a][2] = 0.0f;
            g->attr[a][3] = 1.0f;
            if (a == 0)
                gr3d_vertex(g, (const float(*)[4])g->attr);
        }
    } else if (mthd >= 0x1900 && mthd < 0x1940) {   /* VTX_ATTR_2I(i): two signed 16-bit values */
        uint32_t a = (mthd - 0x1900) / 4;
        g->attr[a][0] = (float)(int16_t)(data & 0xffff);
        g->attr[a][1] = (float)(int16_t)(data >> 16);
        g->attr[a][2] = 0.0f;
        g->attr[a][3] = 1.0f;
        if (a == 0)
            gr3d_vertex(g, (const float(*)[4])g->attr);
    } else if (mthd >= 0x1940 && mthd < 0x1980) {   /* VTX_ATTR_4UB(i) */
        uint32_t a = (mthd - 0x1940) / 4;
        for (int k = 0; k < 4; k++)
            g->attr[a][k] = (float)((data >> (8 * k)) & 0xff) / 255.0f;
        if (a == 0)
            gr3d_vertex(g, (const float(*)[4])g->attr);
    } else if (mthd == 0x1824) {                     /* VB_INDEX_BATCH */
        /* Round 5: COUNT-1 in 24-31 and START in 0-23 (elements from
         * IDXBUF_OFFSET), the indices in memory through DMA_VTXBUF0/1 as
         * IDXBUF_FORMAT selects (DMA1 bit 0, TYPE U32 0x00/U16 0x10;
         * nv30-40_3d.xml.h:1540-1553), each one fetched as an element plus
         * NV40 VB_ELEMENT_BASE (nv30_vbo.c:470-475). */
        uint32_t fmt = GR(0x1820), isz = (fmt & 0xf0) == 0x10 ? 2 : (fmt & 0xf0) == 0 ? 4 : 0;
        uint32_t count = (data >> 24) + 1, dma = fmt & 1 ? GR(0x01a0) : GR(0x019c);
        if (!isz) {
            gr3d_fail(g, "IDXBUF_FORMAT %08x not modelled", fmt);
            return;
        }
        if (g->before_index_fetch)
            g->before_index_fetch(g->before_index_arg);
        const uint8_t *p = g->mem(g->ctx, dma, GR(0x181c) + (uint64_t)(data & 0xffffff) * isz, (uint64_t)count * isz);
        if (!p) {
            gr3d_fail(g, "index batch %08x unreachable", data);
            return;
        }
        g->index_batches++;
        int32_t base = g->curie ? (int32_t)GR(0x173c) : 0;
        for (uint32_t i = 0; i < count && !g->error[0]; i++) {
            uint32_t v = 0;
            memcpy(&v, p + i * isz, isz);
            gr3d_fetch(g, (uint32_t)((int32_t)v + base));
        }
    }
}
#undef GR
#endif
