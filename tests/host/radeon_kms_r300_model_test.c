/* SPDX-License-Identifier: GPL-2.0-only
 * fx-r300 round 3: standalone host test of the R300/R4xx 3D-engine model
 * (radeon_kms_r300_model.c) on the command streams Mesa 21.3.9 r300
 * recorded (tests/host/radeon_kms_r300_*.cs, format in their headers).
 *
 * Each `bo` is placed in a flat fake GPU address space (zeroed, `data`
 * records written into it), each `cs` IB is relocated the way Linux
 * v6.1.100 r300_cs_parse does it (r300.c r300_packet0_check: COLOROFFSET0-3,
 * ZB_DEPTHOFFSET, ZB_ZPASS_ADDR, RB3D_AARESOLVE_OFFSET add the object's GPU
 * address, TX_OFFSET_n keeps bits 4:0 with RADEON_CS_KEEP_TILING_FLAGS,
 * COLORPITCH/DEPTHPITCH take the object's tiling flags without it;
 * r300_packet3_check / r100.c r100_packet3_load_vbpntr: 3D_LOAD_VBPNTR
 * addresses and the INDX_BUFFER base; the relocation is named by the NOP
 * packet that follows, radeon_cs.c radeon_cs_packet_next_reloc: reloc
 * index = NOP dword / 4), then walked packet by packet as the CP model's
 * execute() does (type 0 incl. ONE_REG_WR, type 1, type 2, type 3), every
 * register write going to r3d_write and every type-3 packet to
 * r3d_packet3. The checks read the buffer objects' raw memory, never the
 * model's state, against expectations decoded from the stream or taken
 * from the GL scene the fixture header documents.
 *
 * Usage: model_test <fixture>...  (default: the three r300 fixtures) */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "radeon_kms_r300_model.h"

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

#define GPU_BASE 0x01000000ull
#define BO_ALIGN 0x10000ull
#define MAX_BOS 32
#define MAX_IB 65536
#define MAX_RELOCS 256

struct bo { unsigned handle, domain, tiling, pitch; unsigned long long size, gpu; };
struct space { uint8_t *mem; unsigned long long bytes; struct bo bo[MAX_BOS]; unsigned nbo; unsigned unmapped; };
struct reloc { unsigned handle, rd, wr, flags; };

static void *gpu_ptr(void *ctx, uint64_t addr, size_t bytes)
{
    struct space *s = ctx;
    if (addr < GPU_BASE || addr - GPU_BASE + bytes > s->bytes) { s->unmapped++; return NULL; }
    return s->mem + (addr - GPU_BASE);
}

static struct bo *find_bo(struct space *s, unsigned handle)
{
    for (unsigned i = 0; i < s->nbo; i++) if (s->bo[i].handle == handle) return &s->bo[i];
    return NULL;
}

/* ---- relocation (Linux v6.1.100 r300_cs_parse semantics) ------------------- */
struct cs { uint32_t ib[MAX_IB]; unsigned ndw; struct reloc rel[MAX_RELOCS]; unsigned nrel; uint32_t flags0; };

static const struct bo *next_reloc(struct space *s, struct cs *c, unsigned *cursor)
{
    /* radeon_cs_packet_next_reloc: the next packet must be a type-3 NOP;
     * its dword is the dword offset of the relocation in the chunk. */
    unsigned i = *cursor;
    if (i + 1 >= c->ndw) return NULL;
    uint32_t h = c->ib[i];
    if ((h >> 30) != 3 || ((h >> 8) & 0xff) != 0x10) return NULL;
    *cursor = i + ((h >> 16) & 0x3fff) + 2;
    uint32_t index = c->ib[i + 1] / 4;
    if (index >= c->nrel) return NULL;
    return find_bo(s, c->rel[index].handle);
}

static int relocate(struct space *s, struct cs *c)
{
    const int keep = c->flags0 & 1; /* RADEON_CS_KEEP_TILING_FLAGS */
    unsigned i = 0;
    while (i < c->ndw) {
        uint32_t h = c->ib[i], type = h >> 30, count = ((h >> 16) & 0x3fff) + 1;
        unsigned cursor = i + count + 1;
        if (type == 0) {
            uint32_t reg = (h & 0x1fff) << 2;
            int one = (h >> 15) & 1;
            for (unsigned k = 0; k < count; k++) {
                unsigned at = i + 1 + k;
                uint32_t r = one ? reg : reg + 4 * k;
                int add = (r >= 0x4e28 && r <= 0x4e34) || r == 0x4f20 || r == 0x4f5c || r == 0x4e80;
                int tex = r >= 0x4540 && r <= 0x457c;
                int pitch = !keep && ((r >= 0x4e38 && r <= 0x4e44) || r == 0x4f24);
                if (r == 0x1724 || r == 0x142c || r == 0x1428 || r == 0x6578) { fprintf(stderr, "relocation of 0x%x not modelled\n", r); return -1; }
                if (!add && !tex && !pitch) continue;
                const struct bo *b = next_reloc(s, c, &cursor);
                if (!b) { fprintf(stderr, "no relocation for register 0x%04x at ib[%u]\n", r, at); return -1; }
                if (add) c->ib[at] += (uint32_t)b->gpu;
                else if (tex) c->ib[at] = keep ? (c->ib[at] & 31) | ((c->ib[at] & ~31u) + (uint32_t)b->gpu)
                                               : (c->ib[at] + (uint32_t)b->gpu) | ((b->tiling & 1) ? 1u << 2 : 0) |
                                                     ((b->tiling & 2) ? 1u << 3 : 0);
                else {
                    uint32_t flags = 0;
                    if (b->tiling & 1) flags |= 1u << 16;
                    if (b->tiling & 2) flags |= 1u << 17;
                    else if (b->tiling & 0x20) flags |= 2u << 17;
                    c->ib[at] = (c->ib[at] & ~(7u << 16)) | flags;
                }
            }
        } else if (type == 3) {
            uint32_t op = (h >> 8) & 0xff;
            if (op == 0x2f) {                                  /* 3D_LOAD_VBPNTR */
                unsigned n = c->ib[i + 1] & 0x1f, at = i + 2;
                for (unsigned a = 0; a < n; a += 2, at += 3) {
                    const struct bo *b = next_reloc(s, c, &cursor);
                    if (!b) { fprintf(stderr, "no relocation for vertex array %u\n", a); return -1; }
                    c->ib[at + 1] += (uint32_t)b->gpu;
                    if (a + 1 < n) {
                        b = next_reloc(s, c, &cursor);
                        if (!b) { fprintf(stderr, "no relocation for vertex array %u\n", a + 1); return -1; }
                        c->ib[at + 2] += (uint32_t)b->gpu;
                    }
                }
            } else if (op == 0x33) {                           /* INDX_BUFFER */
                const struct bo *b = next_reloc(s, c, &cursor);
                if (!b) { fprintf(stderr, "no relocation for INDX_BUFFER\n"); return -1; }
                c->ib[i + 2] += (uint32_t)b->gpu;
            }
        } else if (type == 1) {
            cursor = i + 3;
        } else {
            cursor = i + 1;
        }
        i = cursor;
    }
    return 0;
}

/* ---- the CP walk ------------------------------------------------------------ */
struct run { unsigned packets3, executed, unsupported; char why[160]; };

static void execute(struct r3d *m, const struct r3d_mem *mem, const struct cs *c, struct run *run)
{
    unsigned i = 0;
    while (i < c->ndw) {
        uint32_t h = c->ib[i], type = h >> 30, count = ((h >> 16) & 0x3fff) + 1;
        if (type == 0) {
            uint32_t reg = (h & 0x1fff) << 2;
            int one = (h >> 15) & 1;
            for (unsigned k = 0; k < count && i + 1 + k < c->ndw; k++) r3d_write(m, one ? reg : reg + 4 * k, c->ib[i + 1 + k]);
            i += count + 1;
        } else if (type == 1) {
            if (i + 2 < c->ndw) {
                r3d_write(m, (h & 0x7ff) << 2, c->ib[i + 1]);
                r3d_write(m, ((h >> 11) & 0x7ff) << 2, c->ib[i + 2]);
            }
            i += 3;
        } else if (type == 2) {
            i += 1;
        } else {
            if (i + count >= c->ndw + 1) break;
            int r = r3d_packet3(m, (h >> 8) & 0xff, &c->ib[i + 1], count, mem);
            run->packets3++;
            if (r > 0) run->executed++;
            if (r < 0) {
                struct r3d_stats st;
                r3d_get_stats(m, &st);
                run->unsupported++;
                snprintf(run->why, sizeof(run->why), "%s", st.last_unsupported);
            }
            i += count + 1;
        }
    }
}

/* ---- fixture ---------------------------------------------------------------- */
struct fixture {
    struct space s;
    struct cs cs[8];
    unsigned ncs;
    unsigned device;
};

static int load_fixture(const char *path, struct fixture *f)
{
    FILE *fp = fopen(path, "r");
    if (!fp) { fprintf(stderr, "cannot open %s\n", path); return -1; }
    char line[1024];
    struct { unsigned handle, domain, tiling, pitch; unsigned long long size; } pending[MAX_BOS];
    unsigned npending = 0;
    /* first pass: objects, to size the address space */
    while (fgets(line, sizeof(line), fp))
        if (!strncmp(line, "bo ", 3) && npending < MAX_BOS) {
            sscanf(line + 3, "%u %llu %u %u %u", &pending[npending].handle, &pending[npending].size,
                   &pending[npending].domain, &pending[npending].tiling, &pending[npending].pitch);
            npending++;
        }
    unsigned long long at = 0;
    for (unsigned i = 0; i < npending; i++) {
        struct bo *b = &f->s.bo[f->s.nbo++];
        b->handle = pending[i].handle; b->size = pending[i].size; b->domain = pending[i].domain;
        b->tiling = pending[i].tiling; b->pitch = pending[i].pitch;
        b->gpu = GPU_BASE + at;
        at += (b->size + BO_ALIGN - 1) / BO_ALIGN * BO_ALIGN;
    }
    f->s.bytes = at ? at : BO_ALIGN;
    f->s.mem = calloc(1, f->s.bytes);
    if (!f->s.mem) { fclose(fp); return -1; }
    rewind(fp);
    struct cs *c = NULL;
    while (fgets(line, sizeof(line), fp)) {
        if (line[0] == '#') continue;
        if (!strncmp(line, "device ", 7)) sscanf(line + 7, "%x", &f->device);
        else if (!strncmp(line, "data ", 5)) {
            unsigned handle, offset;
            int used = 0;
            if (sscanf(line + 5, "%u %u%n", &handle, &offset, &used) < 2) continue;
            struct bo *b = find_bo(&f->s, handle);
            if (!b) { fprintf(stderr, "data for unknown object %u\n", handle); fclose(fp); return -1; }
            char *p = line + 5 + used, *e;
            for (unsigned long v = strtoul(p, &e, 16); e != p; p = e, v = strtoul(p, &e, 16), offset += 4) {
                if (offset + 4 > b->size) { fprintf(stderr, "data past object %u\n", handle); fclose(fp); return -1; }
                uint32_t d = (uint32_t)v;
                memcpy(f->s.mem + (b->gpu - GPU_BASE) + offset, &d, 4);
            }
        } else if (!strncmp(line, "cs ", 3)) {
            if (f->ncs >= 8) { fclose(fp); return -1; }
            c = &f->cs[f->ncs++];
            unsigned fl1, ndw, nrel;
            sscanf(line + 3, "%u %u %u %u", &c->flags0, &fl1, &ndw, &nrel);
            c->ndw = c->nrel = 0;
        } else if (!strncmp(line, "reloc ", 6) && c && c->nrel < MAX_RELOCS) {
            struct reloc *r = &c->rel[c->nrel++];
            sscanf(line + 6, "%u %u %u %u", &r->handle, &r->rd, &r->wr, &r->flags);
        } else if (!strncmp(line, "ib ", 3) && c) {
            char *p = line + 3, *e;
            for (unsigned long v = strtoul(p, &e, 16); e != p && c->ndw < MAX_IB; p = e, v = strtoul(p, &e, 16))
                c->ib[c->ndw++] = (uint32_t)v;
        }
    }
    fclose(fp);
    return 0;
}

/* The register value the stream last wrote before its first type-3 packet
 * of opcode `op` with PRIM_TYPE `prim` (0: any), and that packet's body. */
static const uint32_t *find_draw(const struct cs *c, uint32_t op, unsigned prim, unsigned nth)
{
    unsigned i = 0, seen = 0;
    while (i < c->ndw) {
        uint32_t h = c->ib[i], type = h >> 30, count = ((h >> 16) & 0x3fff) + 1;
        if (type == 3 && ((h >> 8) & 0xff) == op && (!prim || (c->ib[i + 1] & 0xf) == prim) && seen++ == nth)
            return &c->ib[i + 1];
        i += type == 2 ? 1 : type == 1 ? 3 : count + 1;
    }
    return NULL;
}

static uint32_t last_write(const struct cs *c, uint32_t want, unsigned limit)
{
    unsigned i = 0;
    uint32_t value = 0;
    while (i < c->ndw && i < limit) {
        uint32_t h = c->ib[i], type = h >> 30, count = ((h >> 16) & 0x3fff) + 1;
        if (type == 0) {
            uint32_t reg = (h & 0x1fff) << 2;
            int one = (h >> 15) & 1;
            for (unsigned k = 0; k < count; k++)
                if ((one ? reg : reg + 4 * k) == want) value = c->ib[i + 1 + k];
        }
        i += type == 2 ? 1 : type == 1 ? 3 : count + 1;
    }
    return value;
}

static float f32(uint32_t v) { float f; memcpy(&f, &v, 4); return f; }
static uint32_t argb(const float c[4])
{
    uint32_t o = 0;
    for (int i = 0; i < 4; i++) {
        float v = c[i] < 0 ? 0 : c[i] > 1 ? 1 : c[i];
        o |= (uint32_t)(v * 255.0f + 0.5f) << (i == 3 ? 24 : 16 - 8 * i);
    }
    return o;
}

static int run_fixture(const char *path, struct fixture *f, struct r3d *m, struct run *run)
{
    if (load_fixture(path, f)) return -1;
    struct r3d_mem mem = {&f->s, gpu_ptr};
    r3d_reset(m);
    for (unsigned i = 0; i < f->ncs; i++) {
        struct cs *c = &f->cs[i];
        if (relocate(&f->s, c)) return -1;
        execute(m, &mem, c, run);
    }
    return 0;
}

/* Target 1: the glClear stream. */
static void test_glclear(const char *path)
{
    static struct fixture f;
    memset(&f, 0, sizeof(f));
    struct r3d *m = r3d_create();
    struct run run = {0};
    CHECK(m && run_fixture(path, &f, m, &run) == 0);
    if (!m || failures) { r3d_destroy(m); free(f.s.mem); return; }
    struct r3d_stats st;
    r3d_get_stats(m, &st);
    /* What the clear is: one 3D_DRAW_IMMD_2 point (PRIM_TYPE 1) — Mesa's
     * r300_blitter_draw_rectangle — whose second vertex element is the
     * clear colour (RGBA floats) and whose z is the clear depth. */
    const uint32_t *pt = find_draw(&f.cs[0], 0x35, 1, 0);
    CHECK(pt != NULL);
    if (!pt) { r3d_destroy(m); free(f.s.mem); return; }
    float color[4] = {f32(pt[5]), f32(pt[6]), f32(pt[7]), f32(pt[8])};
    uint32_t want = argb(color);
    double scale = f32(last_write(&f.cs[0], 0x42c0, f.cs[0].ndw));
    uint32_t want_z = (uint32_t)floor(f32(pt[3]) * scale + 0.5);
    unsigned w = f32(pt[1]) > 0 ? (unsigned)(2 * f32(pt[1])) : 0, h = (unsigned)(2 * f32(pt[2]));
    /* The colour and depth objects: relocations 0 and 1 of the stream
     * (COLOROFFSET0, ZB_DEPTHOFFSET). Every dword of both objects must hold
     * the clear value — a check on raw memory, independent of the tiled
     * layout the model uses. */
    const struct bo *cb = find_bo(&f.s, f.cs[0].rel[0].handle), *zbo = find_bo(&f.s, f.cs[0].rel[1].handle);
    CHECK(cb && zbo);
    unsigned bad = 0, zbad = 0;
    for (unsigned long long o = 0; cb && o < cb->size; o += 4) {
        uint32_t v;
        memcpy(&v, f.s.mem + (cb->gpu - GPU_BASE) + o, 4);
        bad += v != want;
    }
    for (unsigned long long o = 0; zbo && o < zbo->size; o += 4) {
        uint32_t v;
        memcpy(&v, f.s.mem + (zbo->gpu - GPU_BASE) + o, 4);
        zbad += v != want_z << 8;
    }
    CHECK(run.unsupported == 0);
    CHECK(st.points == 1 && st.pixels == w * h && st.depth_writes == w * h);
    CHECK(bad == 0 && zbad == 0);
    CHECK(st.unmapped == 0 && f.s.unmapped == 0);
    /* Read back through the model's surface function too. */
    struct r3d_mem mem = {&f.s, gpu_ptr};
    uint32_t v = 0, z = 0;
    CHECK(r3d_read_color(m, &mem, w - 1, h - 1, &v) == 0 && v == want);
    CHECK(r3d_read_depth(m, &mem, 0, 0, &z) == 0 && z == want_z << 8);
    printf("glclear: %s: blitter point sprite %ux%u (3D_DRAW_IMMD_2, PRIM_TYPE 1), clear colour 0x%08x, depth 0x%06x; "
           "%u pixels, %u depth writes, colour object %llu bytes all 0x%08x (%u bad), depth object all 0x%08x (%u bad), "
           "tiled writes %u%s%s %s\n",
           path, w, h, want, want_z, st.pixels, st.depth_writes, cb ? cb->size : 0, want, bad, want_z << 8, zbad,
           st.tiled_writes, run.unsupported ? ", unsupported: " : "", run.unsupported ? run.why : "",
           failures ? "FAIL" : "PASS");
    r3d_destroy(m);
    free(f.s.mem);
}

/* Targets 2/3: the first triangle. Scene (fixture header): 64x32 drawable,
 * glClearColor(0,0,0,1), flat red glColor3f(1,0,0), glBegin(GL_TRIANGLES)
 * (-0.5,-0.5) (0.5,-0.5) (0,0.5). The viewport transform is decoded from
 * the stream (VAP_VPORT_* / SE_VPORT_* scale and offset). */
static double edge(double ax, double ay, double bx, double by, double px, double py)
{
    return (bx - ax) * (py - ay) - (by - ay) * (px - ax);
}

static void test_triangle(const char *path)
{
    static struct fixture f;
    memset(&f, 0, sizeof(f));
    struct r3d *m = r3d_create();
    struct run run = {0};
    int fail0 = failures;
    CHECK(m && run_fixture(path, &f, m, &run) == 0);
    if (!m || failures != fail0) { r3d_destroy(m); free(f.s.mem); return; }
    struct r3d_stats st;
    r3d_get_stats(m, &st);
    const struct cs *c = &f.cs[f.ncs - 1];
    double vp[4];
    const uint32_t regs[4][2] = {{0x1d98, 0x2098}, {0x1d9c, 0x209c}, {0x1da0, 0x20a0}, {0x1da4, 0x20a4}};
    for (int i = 0; i < 4; i++) {
        uint32_t a = last_write(c, regs[i][0], c->ndw), b = last_write(c, regs[i][1], c->ndw);
        vp[i] = f32(a ? a : b);
    }
    const double gl[3][2] = {{-0.5, -0.5}, {0.5, -0.5}, {0.0, 0.5}};
    double x[3], y[3];
    for (int i = 0; i < 3; i++) { x[i] = gl[i][0] * vp[0] + vp[1]; y[i] = gl[i][1] * vp[2] + vp[3]; }
    double area = edge(x[0], y[0], x[1], y[1], x[2], y[2]);
    const struct bo *cb = find_bo(&f.s, c->rel[0].handle);
    CHECK(cb != NULL);
    uint32_t pitch_reg = last_write(c, 0x4e38, c->ndw);
    unsigned pitch = pitch_reg & 0x3ffe, height = cb ? (unsigned)(cb->size / 4 / (pitch ? pitch : 1)) : 0;
    CHECK(((pitch_reg >> 16) & 7) == 0); /* the triangle fixtures are recorded linear (RADEON_DEBUG=notiling) */
    const uint32_t red = 0xffff0000u, black = 0xff000000u;
    unsigned inside = 0, on_edge = 0, outside = 0, reds = 0, blacks = 0, others = 0, wrong_in = 0, wrong_out = 0;
    for (unsigned py = 0; cb && py < height; py++)
        for (unsigned px = 0; px < pitch; px++) {
            uint32_t v;
            memcpy(&v, f.s.mem + (cb->gpu - GPU_BASE) + 4ull * (py * pitch + px), 4);
            double sx = px + 0.5, sy = py + 0.5, e[3];
            for (int i = 0; i < 3; i++)
                e[i] = edge(x[(i + 1) % 3], y[(i + 1) % 3], x[(i + 2) % 3], y[(i + 2) % 3], sx, sy) * (area > 0 ? 1 : -1);
            int in = e[0] > 1e-9 && e[1] > 1e-9 && e[2] > 1e-9;
            int out = e[0] < -1e-9 || e[1] < -1e-9 || e[2] < -1e-9;
            inside += in; outside += out; on_edge += !in && !out;
            reds += v == red; blacks += v == black; others += v != red && v != black;
            wrong_in += in && v != red;
            wrong_out += out && v != black;
        }
    CHECK(run.unsupported == 0);
    CHECK(st.triangles == 1 && st.points == 1);
    CHECK(others == 0 && wrong_in == 0 && wrong_out == 0);
    CHECK(reds >= inside && reds <= inside + on_edge && inside + on_edge + outside == pitch * height);
    CHECK(st.unmapped == 0 && f.s.unmapped == 0);
    printf("triangle: %s: viewport scale/offset (%g,%g)/(%g,%g), screen vertices (%g,%g) (%g,%g) (%g,%g), analytic "
           "area %g px; red %u (centres strictly inside %u, on an edge %u), black %u, other %u, wrong inside %u, "
           "wrong outside %u; model: %u draws, %u triangles, %u points, %u pixels%s%s %s\n",
           path, vp[0], vp[2], vp[1], vp[3], x[0], y[0], x[1], y[1], x[2], y[2], fabs(area) / 2, reds, inside, on_edge,
           blacks, others, wrong_in, wrong_out, st.draws, st.triangles, st.points, st.pixels,
           run.unsupported ? ", unsupported: " : "", run.unsupported ? run.why : "", failures != fail0 ? "FAIL" : "PASS");
    /* ASCII picture of the colour buffer, for the log. */
    for (unsigned py = 0; cb && py < height; py++) {
        char row[1024];
        unsigned n = 0;
        for (unsigned px = 0; px < pitch && n + 1 < sizeof(row); px++) {
            uint32_t v;
            memcpy(&v, f.s.mem + (cb->gpu - GPU_BASE) + 4ull * (py * pitch + px), 4);
            row[n++] = v == red ? '#' : v == black ? '.' : '?';
        }
        row[n] = 0;
        printf("  %s\n", row);
    }
    /* Refusals: the same draw again with blending enabled on the reserved
     * factor code 0 ([R3XX] RB3D_BLENDCNTL SRCBLEND/DESTBLEND 00 RESERVED;
     * blending itself is modelled since fx-r300 c21), then as a line list,
     * must be refused (-1, named) and write no pixel. */
    const uint32_t *draw = find_draw(c, 0x35, 4, 0);
    if (!draw) draw = find_draw(c, 0x34, 4, 0);
    CHECK(draw != NULL);
    if (draw) {
        struct r3d_mem mem = {&f.s, gpu_ptr};
        unsigned op = find_draw(c, 0x35, 4, 0) ? 0x35 : 0x34, count = op == 0x35 ? 7 : 1;
        struct r3d_stats a, b2, d;
        r3d_get_stats(m, &a);
        r3d_write(m, 0x4e04, 1); /* RB3D_BLENDCNTL.ALPHA_BLEND_ENABLE */
        int r1 = r3d_packet3(m, op, draw, count, &mem);
        r3d_get_stats(m, &b2);
        r3d_write(m, 0x4e04, 0);
        uint32_t lines[7];
        memcpy(lines, draw, sizeof(uint32_t) * count);
        lines[0] = (lines[0] & ~0xfu) | 2; /* PRIM_TYPE 2: line list */
        int r2 = r3d_packet3(m, op, lines, count, &mem);
        r3d_get_stats(m, &d);
        CHECK(r1 == -1 && strstr(b2.last_unsupported, "blend factor 0") && b2.pixels == a.pixels);
        CHECK(r2 == -1 && strstr(d.last_unsupported, "primitive type 2") && d.pixels == a.pixels);
        CHECK(d.unsupported == a.unsupported + 2);
        /* c21: GL_ONE/GL_ZERO blending (33 << 16 | 32 << 24) draws what the
         * unblended draw drew, every pixel through the blender; then
         * DISCARD_SRC_PIXELS stays refused. */
        struct r3d_stats e0, e1;
        r3d_get_stats(m, &e0);
        r3d_write(m, 0x4e04, 1u | 4u | (33u << 16) | (32u << 24));
        CHECK(r3d_packet3(m, op, draw, count, &mem) == 1);
        r3d_get_stats(m, &e1);
        CHECK(e1.unsupported == d.unsupported && e1.blended - e0.blended == e1.pixels - e0.pixels);
        r3d_write(m, 0x4e04, 1u | (1u << 3) | (33u << 16) | (32u << 24));
        CHECK(r3d_packet3(m, op, draw, count, &mem) == -1);
        r3d_get_stats(m, &e0);
        CHECK(e0.pixels == e1.pixels && strstr(e0.last_unsupported, "DISCARD_SRC_PIXELS"));
        r3d_write(m, 0x4e04, 0);
        printf("refusals: blending -> -1 (\"%s\"), line list -> -1 (\"%s\"), no pixel written %s\n",
               b2.last_unsupported, d.last_unsupported, failures != fail0 ? "FAIL" : "PASS");
    }
    r3d_destroy(m);
    free(f.s.mem);
}

/* An independently populated coordinate ramp, not a Mesa-produced image.
 * The clear fixture supplies the existing point/PVS/ALU pipeline. Replace
 * only its RS texture input and documented sampler state. */
static void test_texture(void)
{
    int before = failures;
    static struct fixture f;
    memset(&f, 0, sizeof(f));
    struct r3d *m = r3d_create();
    struct run run = {0};
    CHECK(m && !run_fixture("tests/host/radeon_kms_r300_glclear.cs", &f, m, &run));
    if (!m || failures != before) { r3d_destroy(m); free(f.s.mem); return; }
    const uint32_t *point = find_draw(&f.cs[0], 0x35, 1, 0);
    struct bo *target = find_bo(&f.s, f.cs[0].rel[0].handle);
    CHECK(point && target);
    if (!point || !target) { r3d_destroy(m); free(f.s.mem); return; }
    unsigned w = (unsigned)(2 * f32(point[1])), h = (unsigned)(2 * f32(point[2]));
    CHECK(w == 64 && h == 32);
    uint64_t base = f.s.bytes;
    uint8_t *grown = realloc(f.s.mem, (size_t)(base + 64 * 32 * 4));
    CHECK(grown);
    if (!grown) { r3d_destroy(m); free(f.s.mem); return; }
    f.s.mem = grown; f.s.bytes += 64 * 32 * 4;
    for (unsigned y = 0; y < 32; y++) for (unsigned x = 0; x < 64; x++) {
        uint32_t value = 0xff000000u | (y << 16) | (x << 8) | (x ^ y);
        memcpy(f.s.mem + base + (y * 64 + x) * 4, &value, 4);
    }
    struct r3d_mem mem = {&f.s, gpu_ptr};
    r3d_write(m, 0x4008, 0x00020001); /* point stuffing, STR for TEX0 */
    r3d_write(m, 0x4200, 0); r3d_write(m, 0x4204, 0x3f800000);
    r3d_write(m, 0x4208, 0x3f800000); r3d_write(m, 0x420c, 0);
    r3d_write(m, 0x4104, 1);
    const uint32_t filter = 2 | (2 << 3) | (1 << 9) | (1 << 11);
    r3d_write(m, 0x4400, filter);
    r3d_write(m, 0x4480, 63 | (31 << 11));
    const uint32_t format = 12 | (3 << 9) | (2 << 12) | (1 << 15);
    r3d_write(m, 0x44c0, format);
    r3d_write(m, 0x4540, (uint32_t)(GPU_BASE + base));
    r3d_write(m, 0x4310, (r3d_reg(m, 0x4310) & 0x1fff) | (1 << 16) | (4 << 19) | (5 << 22));
    r3d_write(m, 0x4330, r3d_reg(m, 0x4330) | (1 << 3) | (1 << 6)); /* TEX0 -> temp1 */
    r3d_write(m, 0x4600, 8); /* a single level, texture then ALU */
    r3d_write(m, 0x4620, 1 | (1 << 15)); /* LD temp0, temp1, texture0 */
    CHECK(r3d_packet3(m, 0x35, point, 9, &mem) == 1);
    unsigned mismatches = 0;
    for (unsigned y = 0; y < 32; y++) for (unsigned x = 0; x < 64; x++) {
        uint32_t pixel;
        long long offset = r3d_color_offset(r3d_reg(m, 0x4e38), x, y);
        if (offset < 0 || (uint64_t)offset + 4 > target->size) { mismatches++; continue; }
        memcpy(&pixel, f.s.mem + target->gpu - GPU_BASE + (uint64_t)offset, 4);
        if (pixel != (0xff000000u | (y << 16) | (x << 8) | (x ^ y))) mismatches++;
    }
    CHECK(!mismatches);
    struct r3d_stats a, b;
    r3d_get_stats(m, &a);
    CHECK(!a.unsupported);
    /* Deliberately unsupported state must fail before writing any pixel. */
    r3d_write(m, 0x4400, (filter & ~(3 << 11)) | (2 << 11));
    CHECK(r3d_packet3(m, 0x35, point, 9, &mem) == -1);
    r3d_get_stats(m, &b);
    CHECK(b.pixels == a.pixels && b.unsupported == a.unsupported + 1 && strstr(b.last_unsupported, "nearest/clamp"));
    r3d_write(m, 0x4400, filter); r3d_write(m, 0x44c0, (format & ~31u) | 6); /* RGB565 */
    CHECK(r3d_packet3(m, 0x35, point, 9, &mem) == -1);
    r3d_get_stats(m, &b);
    CHECK(b.pixels == a.pixels && b.unsupported == a.unsupported + 2);
    r3d_write(m, 0x44c0, format); r3d_write(m, 0x4620, 1 | (3 << 15)); /* PROJ */
    CHECK(r3d_packet3(m, 0x35, point, 9, &mem) == -1);
    r3d_get_stats(m, &b);
    CHECK(b.pixels == a.pixels && b.unsupported == a.unsupported + 3);
    printf("texture model: 2048 independent ramp pixels, linear-filter/RGB565/PROJ refusals %s\n", failures == before ? "PASS" : "FAIL");
    r3d_destroy(m); free(f.s.mem);
}

int main(int argc, char **argv)
{
    const char *clear = "tests/host/radeon_kms_r300_glclear.cs";
    const char *tri[2] = {"tests/host/radeon_kms_r300_triangle.cs", "tests/host/radeon_kms_r300_triangle_vbuf.cs"};
    if (argc > 1) {
        for (int i = 1; i < argc; i++) {
            if (strstr(argv[i], "glclear")) test_glclear(argv[i]);
            else test_triangle(argv[i]);
        }
    } else {
        test_glclear(clear);
        for (int i = 0; i < 2; i++) {
            FILE *fp = fopen(tri[i], "r");
            if (!fp) { printf("triangle: %s absent, skipped\n", tri[i]); continue; }
            fclose(fp);
            test_triangle(tri[i]);
        }
    }
    test_texture();
    printf("%s (%d failures)\n", failures ? "FAIL" : "PASS", failures);
    return failures ? 1 : 0;
}
