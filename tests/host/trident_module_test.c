/* SPDX-License-Identifier: MIT
 * fx-tridentxp round 3: the Trident GL module (sdk/mesa-historical/trident_module.c) with the Mesa 6.5.3 trident
 * client behind it (X-less loader trident_gl.c, client library trident_client.c, the CiukiOS renderer and the whole
 * matching core), driven through the cm_* boundary opengl32 uses, against a model of the kernel's DRM frontend
 * (src/kernel/drivers/video/trident/trident_3d_drm.c) built from the REAL kernel owner (trident_3d_owner.c: the
 * planner, the binding and the verify provider over the Blade and XP grammars). Every SUBMIT is verified by the real
 * provider on exactly the staged copy the client uploaded (a refused stream fails the scenario) and then executed
 * by the independent chip models of the round-1/2 tests (Blade engine: gpuhist_trident_i1model.h; XP engine:
 * gpuhist_trident_xpmodel.h); UPLOAD/READ move bytes of the VRAM array; SWAP and PRESENT_WINDOW copy the back
 * plane as the kernel does. Pixels of the front plane after the swap are the evidence. One scenario per process. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "device.h"
#include "../../src/kernel/drivers/video/historical/trident_3d_owner.h"
#include "gpuhist_trident_i1model.h"
#include "gpuhist_trident_xpmodel.h"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++failures; if (failures > 30) exit(1); } } while (0)
#define E_ACCES (-13)
#define E_BUSY (-16)
#define E_INVAL (-22)
#define E_OPNOTSUPP (-95)
#define VRAM (8u << 20)
#define LEASE_TOKEN 41u
#define WINDOW_TOKEN 77u

static struct {
    unsigned chip, bpp, width, height;
    int window_service, open;
    unsigned token, generation;
    struct gpuhist_trident_3d owner;
    struct dri1_dma_platform plat;
    unsigned char vram[VRAM];
    unsigned char staging[2][65536];
    unsigned index[2];
    unsigned submits, refused, swaps, presents, uploads, reads, closes;
    int32_t boxes[4][4];
    unsigned box_count;
    int32_t win_x, win_y;
    struct i1m blade;
    struct xpm xp;
    unsigned blade_continuations;   /* round 5: strip/fan continuation records the Blade streams carried */
    int x555;                       /* round 9: the desktop is X1R5G5B5 (the kernel converts what it copies) */
} k;

static unsigned xp_tex_loads;   /* round 6: 0x2d00 register writes in the verified XP streams (two per texture load) */
static struct gpuhist_dri_physical physical(void)
{
    unsigned cpp = k.bpp / 8u;
    return (struct gpuhist_dri_physical){.generation = 7, .registers = 0xe1000000u, .register_bytes = 0x20000,
        .framebuffer = 0xe0000000u, .framebuffer_bytes = VRAM, .visible_bytes = k.width * k.height * cpp,
        .width = k.width, .height = k.height, .pitch = k.width * cpp, .bpp = k.bpp, .device = k.chip};
}
static unsigned plane(void) { return k.owner.layout.buffer_bytes; }
static int region(unsigned r, unsigned *base, unsigned *bytes)
{
    switch (r) {
    case CIUKI_DRM_TEXTURE: *base = k.owner.layout.texture; *bytes = k.owner.layout.texture_bytes; return *bytes ? 0 : -1;
    case CIUKI_DRM_FRONT: *base = 0; *bytes = plane(); return k.window_service ? -2 : 0;
    case CIUKI_DRM_BACK: *base = k.owner.layout.back; *bytes = plane(); return 0;
    case CIUKI_DRM_DEPTH: *base = k.owner.layout.depth; *bytes = plane(); return 0;
    }
    return -1;
}
static int verified(const uint32_t *words, unsigned count)
{
    void *pin = NULL;
    int e = k.plat.pin_resources(k.plat.ctx, 1, 7, words, count, NULL, 0, &pin);
    if (!e) e = k.plat.verify(k.plat.ctx, 1, 7, words, count, NULL, 0);
    if (pin) {
        int u = k.plat.unpin_resources(k.plat.ctx, pin);
        if (!e) e = u;
    }
    return e;
}
static void fill_info(struct ciuki_drm_info *info, const struct gpuhist_trident_3d *o, unsigned buffers)
{
    const struct gpuhist_trident_layout *l = &o->layout;
    memset(info, 0, sizeof(*info));
    info->version = CIUKI_DRM_VERSION; info->driver = 21; info->chipset = k.chip; info->generation = k.generation;
    info->width = k.width; info->height = k.height; info->color_bits = k.bpp; info->depth_bits = k.bpp == 32 ? 24 : 16;
    info->heap_first = l->texture_bytes ? l->texture : l->back;
    info->heap_bytes = l->depth + l->buffer_bytes - info->heap_first;
    info->back = l->back; info->depth = l->depth; info->color_pitch = info->depth_pitch = l->pitch;
    info->texture = l->texture; info->texture_bytes = l->texture_bytes; info->aperture_pitch = buffers;
    if (k.x555) info->aperture_pitch |= 0x10000u;   /* round 9: TRIDENT_DRM_INFO_FRONT_X1R5G5B5 */
}
static void copy_back(int32_t x1, int32_t y1, int32_t x2, int32_t y2, int32_t ox, int32_t oy)
{
    const unsigned pitch = k.owner.layout.pitch, cpp = k.owner.layout.cpp;
    for (int32_t y = y1; y < y2; ++y) {
        unsigned char *dst = k.vram + (unsigned)y * pitch + (unsigned)x1 * cpp;
        memcpy(dst, k.vram + k.owner.layout.back + (unsigned)(y - oy) * pitch + (unsigned)(x1 - ox) * cpp,
               (unsigned)(x2 - x1) * cpp);
        /* round 9: then the kernel's conversion of the copied pixels (drm.c drm_present_convert, pixman's rule) */
        for (int32_t x = 0; k.x555 && x < x2 - x1; ++x) {
            uint16_t p;
            memcpy(&p, dst + x * 2, 2);
            p = (uint16_t)(((p >> 1) & 0x7fe0u) | (p & 0x1fu));
            memcpy(dst + x * 2, &p, 2);
        }
    }
}

static int exchange(void *ctx, struct ciuki_w32_render3d_args *a, void *data)
{
    struct gpuhist_dri_physical p = physical();
    unsigned base, bytes;
    int e;
    (void)ctx;
    if (a->action != CIUKI_R3D_DRM) return E_INVAL;
    switch (a->kind) {
    case CIUKI_DRM_QUERY:
    case CIUKI_DRM_OPEN: {
        int windowed_request = a->resource == 1;
        if (a->kind == CIUKI_DRM_OPEN && a->token != k.token) return E_ACCES;
        if (a->kind == CIUKI_DRM_QUERY ? windowed_request : k.window_service) {
            if (!windowed_request || !a->width || !a->height || a->width > k.width || a->height > k.height)
                return E_OPNOTSUPP;
        } else if (a->width != k.width || a->height != k.height) return E_OPNOTSUPP;
        if (a->kind == CIUKI_DRM_OPEN && k.open) return E_BUSY;
        if (a->kind == CIUKI_DRM_QUERY) {
            static struct gpuhist_trident_3d probe;
            memset(&probe, 0, sizeof probe);
            e = gpuhist_trident_3d_plan(&probe, &p);
            if (e) return e;
            fill_info(data, &probe, 0);
            return 0;
        }
        memset(&k.owner, 0, sizeof k.owner);
        e = gpuhist_trident_3d_plan(&k.owner, &p);
        if (e) return e;
        memset(&k.plat, 0, sizeof k.plat);
        gpuhist_trident_3d_providers(&k.owner, &k.plat);
        if (k.window_service) {
            e = gpuhist_trident_3d_set_window(&k.owner, NULL, 0);
            if (e) return e;
        }
        k.open = 1;
        k.index[0] = 3; k.index[1] = 5;
        a->context = 1;
        fill_info(data, &k.owner, k.index[0] | (k.index[1] << 8));
        return 0;
    }
    case CIUKI_DRM_CLOSE:
        if (!k.open) return E_INVAL;
        ++k.closes;
        k.open = 0;
        CHECK(!gpuhist_trident_3d_release(&k.owner));
        return 0;
    case CIUKI_DRM_UPLOAD:
    case CIUKI_DRM_READ:
        if (!k.open) return E_ACCES;
        if (a->format == 0x100u || a->format == 0x101u) {
            if (a->kind != CIUKI_DRM_UPLOAD || a->resource > 65536u || a->bytes > 65536u - a->resource) return E_INVAL;
            memcpy(k.staging[a->format - 0x100u] + a->resource, data, a->bytes);
            return 0;
        }
        e = region(a->format, &base, &bytes);
        if (e == -2) return -1;              /* EPERM: a window never transfers the screen plane */
        if (e || a->resource > bytes || a->bytes > bytes - a->resource || a->bytes > 65536u) return E_INVAL;
        if (a->kind == CIUKI_DRM_UPLOAD) { memcpy(k.vram + base + a->resource, data, a->bytes); ++k.uploads; }
        else { memcpy(data, k.vram + base + a->resource, a->bytes); ++k.reads; }
        return 0;
    case CIUKI_DRM_CONTROL:
        if (!k.open) return E_ACCES;
        if (a->resource == 1) {
            const unsigned *w = data;
            unsigned slot = w[0] == k.index[0] ? 0 : w[0] == k.index[1] ? 1 : 2;
            if (a->bytes != 8 || slot > 1 || !w[1] || w[1] > 65536u) return E_INVAL;
            const uint32_t *words = (const uint32_t *)k.staging[slot];
            ++k.submits;
            if (k.window_service) CHECK(!gpuhist_trident_3d_set_window(&k.owner, k.boxes, k.box_count));
            e = verified(words, w[1] / 4u);
            if (e) { ++k.refused; printf("refused stream: %d (%u bytes)\n", e, w[1]); return e; }
            if (gpuhist_trident_blade_engine(k.chip))
                for (unsigned i = 0; i < w[1] / 12u; ++i) {
                    /* round 5: count the strip/fan continuation records (VT8601A p.117 partial vertex) */
                    if (words[3 * i] == 0x213c && (words[3 * i + 1] >> 30) == 1 && !(words[3 * i + 1] >> 21 & 1))
                        ++k.blade_continuations;
                    i1m_write(&k.blade, words[3 * i], words[3 * i + 1]);
                }
            else {
                for (unsigned i = 0; i < w[1] / 4u; ++i) xp_tex_loads += words[i] == 0x7f88340fu;   /* round 6 */
                xpm_execute(&k.xp, words, w[1] / 4u);
            }
            return 0;
        }
        if (a->resource == 2) return a->bytes ? E_INVAL : 0;
        if (a->resource == 3) {
            if (a->bytes || k.window_service) return E_OPNOTSUPP;
            copy_back(0, 0, (int32_t)k.width, (int32_t)k.height, 0, 0);
            ++k.swaps;
            return 0;
        }
        return -25;
    case CIUKI_DRM_PRESENT_WINDOW:
        if (!k.open || !k.window_service) return E_OPNOTSUPP;
        for (unsigned i = 0; i < k.box_count; ++i)
            copy_back(k.boxes[i][0], k.boxes[i][1], k.boxes[i][2], k.boxes[i][3], k.win_x, k.win_y);
        ++k.presents;
        return 0;
    }
    return E_INVAL;
}

/* ---- GL through opengl32's own door: cm_get_proc -------------------------------------------------------------- */
typedef void (*fn_u)(unsigned);
typedef void (*fn_ffff)(float, float, float, float);
typedef void (*fn_fff)(float, float, float);
typedef void (*fn_ff)(float, float);
typedef void (*fn_v)(void);
typedef unsigned (*fn_err)(void);
typedef void (*fn_ii)(unsigned, unsigned);
typedef void (*fn_uf)(unsigned, float);
typedef void (*fn_ui)(unsigned, int);
typedef void (*fn_ius)(int, unsigned short);
typedef void (*fn_ufp)(unsigned, const float *);
typedef void (*fn_gen)(int, unsigned *);
typedef void (*fn_uui)(unsigned, unsigned, int);
typedef void (*fn_teximage)(unsigned, int, int, int, int, int, unsigned, unsigned, const void *);
#define GL_POINTS 0u
#define GL_LINES 1u
#define GL_FOG 0x0B60u
#define GL_LINE_STIPPLE 0x0B24u
#define GL_FOG_START 0x0B63u
#define GL_FOG_END 0x0B64u
#define GL_FOG_MODE 0x0B65u
#define GL_FOG_COLOR 0x0B66u
#define GL_LINEAR 0x2601u
#define GL_QUADS 7u                 /* round 5: the textured XP quad */
#define GL_TRIANGLE_STRIP 5u        /* round 5: the render-stage hook */
#define GL_TRIANGLE_FAN 6u
#define GL_TEXTURE_2D 0x0DE1u
#define GL_RGB 0x1907u
#define GL_UNSIGNED_BYTE 0x1401u
#define GL_NEAREST 0x2600u
#define GL_TEXTURE_MAG_FILTER 0x2800u
#define GL_TEXTURE_MIN_FILTER 0x2801u
#define GL_TEXTURE_ENV 0x2300u
#define GL_TEXTURE_ENV_MODE 0x2200u
#define GL_REPLACE 0x1E01u
#define GLP(type, name) ((type)cm_get_proc(name))
#define GL_COLOR_BUFFER_BIT 0x4000u
#define GL_DEPTH_BUFFER_BIT 0x100u
#define GL_TRIANGLES 4u
#define GL_DEPTH_TEST 0x0B71u
#define GL_BLEND 0x0BE2u
#define GL_SRC_ALPHA 0x0302u
#define GL_ONE_MINUS_SRC_ALPHA 0x0303u
#define GL_LESS 0x0201u

static void triangle(float z, float r, float g, float b)
{
    GLP(fn_u, "glBegin")(GL_TRIANGLES);
    GLP(fn_fff, "glColor3f")(r, g, b); GLP(fn_fff, "glVertex3f")(-0.8f, -0.8f, z);
    GLP(fn_fff, "glVertex3f")(0.8f, -0.8f, z);
    GLP(fn_fff, "glVertex3f")(0.0f, 0.8f, z);
    GLP(fn_v, "glEnd")();
}
static uint32_t front_pixel(unsigned x, unsigned y)
{
    uint32_t v = 0;
    memcpy(&v, k.vram + y * k.owner.layout.pitch + x * k.owner.layout.cpp, k.owner.layout.cpp);
    return v;
}
static unsigned red_of(uint32_t v) { return k.bpp == 32 ? (v >> 16) & 255 : ((v >> 11) & 31) << 3; }
static unsigned green_of(uint32_t v) { return k.bpp == 32 ? (v >> 8) & 255 : ((v >> 5) & 63) << 2; }
static unsigned blue_of(uint32_t v) { return k.bpp == 32 ? v & 255 : (v & 31) << 3; }

static void setup(unsigned chip, unsigned bpp, unsigned w, unsigned h)
{
    memset(&k, 0, sizeof k);
    k.chip = chip; k.bpp = bpp; k.width = w; k.height = h;
    k.token = LEASE_TOKEN; k.generation = 9;
    k.blade.vram = k.vram; k.blade.vram_bytes = VRAM;
    k.xp.vram = k.vram; k.xp.vram_bytes = VRAM;
}
static struct ciuki_w32_render3d_args request(unsigned w, unsigned h)
{
    struct ciuki_w32_render3d_args r;
    memset(&r, 0, sizeof r);
    r.token = k.token; r.generation = k.generation; r.width = w; r.height = h;
    r.format = k.bpp; r.levels = k.bpp == 32 ? 24 : 16;
    return r;
}

static void scenario_render(unsigned chip, unsigned bpp)
{
    setup(chip, bpp, 320, 240);
    struct ciuki_w32_render3d_args r = request(320, 240);
    struct cm_device *d = cm_device_open(exchange, NULL, &r);
    CHECK(d != NULL);
    if (!d) return;
    struct cm_context *c = cm_device_context(d, NULL, 1, 0, 0);
    CHECK(c != NULL);
    if (!c) { cm_device_close(d); return; }
    CHECK(cm_make_current(c));
    GLP(fn_ffff, "glClearColor")(0, 0, 1, 1);
    GLP(fn_u, "glClear")(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    triangle(0, 1, 0, 0);
    CHECK(GLP(fn_err, "glGetError")() == 0);
    CHECK(!cm_swap(c));
    CHECK(k.submits >= 1 && !k.refused && k.swaps == 1);
    uint32_t centre = front_pixel(160, 120), corner = front_pixel(2, 2);
    CHECK(red_of(centre) > 200 && green_of(centre) < 40 && blue_of(centre) < 40);    /* the hardware triangle */
    CHECK(blue_of(corner) > 200 && red_of(corner) < 40);                              /* the CPU clear */
    /* Z test: a nearer green triangle, then a farther red one that must lose */
    GLP(fn_u, "glEnable")(GL_DEPTH_TEST);
    GLP(fn_u, "glDepthFunc")(GL_LESS);
    GLP(fn_u, "glClear")(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    triangle(-0.5f, 0, 1, 0);
    triangle(0.5f, 1, 0, 0);
    CHECK(!cm_swap(c));
    centre = front_pixel(160, 120);
    CHECK(green_of(centre) > 200 && red_of(centre) < 40);
    /* blending */
    GLP(fn_u, "glDisable")(GL_DEPTH_TEST);
    GLP(fn_u, "glClear")(GL_COLOR_BUFFER_BIT);
    GLP(fn_u, "glEnable")(GL_BLEND);
    GLP(fn_ii, "glBlendFunc")(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    GLP(fn_u, "glBegin")(GL_TRIANGLES);
    GLP(fn_ffff, "glColor4f")(1, 0, 0, 0.5f); GLP(fn_ff, "glVertex2f")(-0.8f, -0.8f);
    GLP(fn_ff, "glVertex2f")(0.8f, -0.8f); GLP(fn_ff, "glVertex2f")(0, 0.8f);
    GLP(fn_v, "glEnd")();
    CHECK(!cm_swap(c));
    centre = front_pixel(160, 120);
    CHECK(red_of(centre) > 100 && red_of(centre) < 160 && blue_of(centre) > 100 && blue_of(centre) < 160);
    CHECK(GLP(fn_err, "glGetError")() == 0 && !k.refused);
    struct cm_cost cost;
    cm_get_cost(c, &cost);
    CHECK(!cost.error && cost.submissions >= 3);
    printf("module: %04x/%u: %u verified streams, %u swaps, %u uploads, %u reads, cost %llu submissions %llu bytes\n",
           chip, bpp, k.submits, k.swaps, k.uploads, k.reads, (unsigned long long)cost.submissions,
           (unsigned long long)cost.command_bytes);
    cm_destroy(c);
    cm_device_close(d);
    CHECK(k.closes == 1 && !k.open);
}

/* fx-tridentxp round 3: one-pixel points and lines (the XP engine's vendor words; Mesa's software path on the Blade
 * engine) and per-vertex linear fog (XP: the vendor fog dword; Blade: the vendor ICD's CPU fog of the vertex colours).
 * Integer window coordinates, as the vendor captures: the placement of a non-integer point or line on the chip is an
 * exact-chip item. 320x240: window (100, 60) is screen row 179. */
static void scenario_prims(unsigned chip, unsigned bpp)
{
    setup(chip, bpp, 320, 240);
    const int xp = chip == 0x9910 || chip == 0x8820;
    struct ciuki_w32_render3d_args r = request(320, 240);
    struct cm_device *d = cm_device_open(exchange, NULL, &r);
    CHECK(d != NULL);
    if (!d) return;
    struct cm_context *c = cm_device_context(d, NULL, 1, 0, 0);
    CHECK(c != NULL);
    if (!c) { cm_device_close(d); return; }
    CHECK(cm_make_current(c));
    GLP(fn_ffff, "glClearColor")(0, 0, 1, 1);
    GLP(fn_u, "glClear")(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    GLP(fn_u, "glBegin")(GL_POINTS);
    GLP(fn_fff, "glColor3f")(1, 0, 0); GLP(fn_ff, "glVertex2f")(100.f / 160.f - 1.f, 60.f / 120.f - 1.f);
    GLP(fn_v, "glEnd")();
    GLP(fn_u, "glBegin")(GL_LINES);
    GLP(fn_fff, "glColor3f")(1, 1, 0);
    GLP(fn_ff, "glVertex2f")(40.f / 160.f - 1.f, 30.f / 120.f - 1.f);
    GLP(fn_ff, "glVertex2f")(200.f / 160.f - 1.f, 30.f / 120.f - 1.f);
    GLP(fn_v, "glEnd")();
    CHECK(GLP(fn_err, "glGetError")() == 0);
    CHECK(!cm_swap(c));
    CHECK(!k.refused);
    uint32_t pt = front_pixel(100, 179), beside = front_pixel(101, 179), ln = front_pixel(120, 209),
             end = front_pixel(200, 209);
    CHECK(red_of(pt) > 200 && green_of(pt) < 40 && blue_of(pt) < 40);
    CHECK(blue_of(beside) > 200 && red_of(beside) < 40);
    CHECK(red_of(ln) > 200 && green_of(ln) > 200 && blue_of(ln) < 40);
    CHECK(blue_of(end) > 200);                                  /* the last vertex's pixel is not drawn */
    if (xp) CHECK(k.xp.points == 1 && k.xp.lines == 1 && !k.xp.unsupported);
    /* round 4: the Blade engine's RE point and line records (VT8601A pp.119-121), and glClear as the engines' fills */
    else CHECK(k.blade.lines == 2 && k.blade.fills >= 1);
    /* XP: this layout puts the back plane above 4 MiB; round 5 (lead decision 2) admits 2D fill bases up to the
     * card's 16 MiB, so glClear of the colour and of the 16-bit or 32-bit Z is the vendor's 2D fill here too */
    if (xp) CHECK(k.xp.fills >= 2);
    /* round 4: a stippled line (mask 0x00ff, factor 1) on both engines: 8 pixels on, 8 off */
    GLP(fn_u, "glClear")(GL_COLOR_BUFFER_BIT);
    GLP(fn_u, "glEnable")(GL_LINE_STIPPLE);
    GLP(fn_ius, "glLineStipple")(1, 0x00ff);
    GLP(fn_u, "glBegin")(GL_LINES);
    GLP(fn_fff, "glColor3f")(1, 1, 1);
    GLP(fn_ff, "glVertex2f")(40.f / 160.f - 1.f, 40.f / 120.f - 1.f);
    GLP(fn_ff, "glVertex2f")(80.f / 160.f - 1.f, 40.f / 120.f - 1.f);
    GLP(fn_v, "glEnd")();
    GLP(fn_u, "glDisable")(GL_LINE_STIPPLE);
    CHECK(GLP(fn_err, "glGetError")() == 0);
    CHECK(!cm_swap(c));
    CHECK(!k.refused);
    for (unsigned x = 40; x < 72; ++x) {
        const uint32_t p = front_pixel(x, 199);
        CHECK(((x - 40) / 8) % 2 == 0 ? red_of(p) > 200 && blue_of(p) > 200 : blue_of(p) > 200 && red_of(p) < 40);
    }
    if (xp) CHECK(k.xp.lines == 2 && (k.xp.r[0xc04 / 4] >> 11 & 1) && k.xp.r[0xc8c / 4] == 0x00ff0001u);
    else CHECK(k.blade.lines == 3 && k.blade.style_skips >= 8);
    /* linear fog 0..1 at eye depth 0.5: half the red triangle, half the green fog colour */
    GLP(fn_u, "glClear")(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    const float green[4] = {0, 1, 0, 1};
    GLP(fn_u, "glEnable")(GL_FOG);
    GLP(fn_ui, "glFogi")(GL_FOG_MODE, (int)GL_LINEAR);
    GLP(fn_uf, "glFogf")(GL_FOG_START, 0.f);
    GLP(fn_uf, "glFogf")(GL_FOG_END, 1.f);
    GLP(fn_ufp, "glFogfv")(GL_FOG_COLOR, green);
    triangle(-0.5f, 1, 0, 0);
    GLP(fn_u, "glDisable")(GL_FOG);
    CHECK(GLP(fn_err, "glGetError")() == 0);
    CHECK(!cm_swap(c));
    CHECK(!k.refused);
    uint32_t centre = front_pixel(160, 120);
    CHECK(red_of(centre) > 100 && red_of(centre) < 160 && green_of(centre) > 100 && green_of(centre) < 160 &&
          blue_of(centre) < 40);
    if (xp) CHECK((k.xp.r[0xc04 / 4] & 4u) && k.xp.r[0xc0c / 4] == 0xff00ff00u && k.xp.r[0xc10 / 4] == 0 &&
                  k.xp.r[0xc14 / 4] == 0x3f800000u && k.xp.triangles >= 1);
    if (xp) {
        /* round 5: a textured quad on the XP engine (the vendor's texture blocks): a 4 x 4 GL_RGB texture, GL_REPLACE,
         * nearest, made resident in the owner's heap through the CPU access and sampled by the chip model */
        unsigned char texels[4 * 4 * 3];
        for (unsigned ty = 0; ty < 4; ++ty) for (unsigned tx = 0; tx < 4; ++tx) {
            texels[(ty * 4 + tx) * 3] = (unsigned char)(tx * 80); texels[(ty * 4 + tx) * 3 + 1] = (unsigned char)(ty * 80);
            texels[(ty * 4 + tx) * 3 + 2] = 200;
        }
        unsigned name = 0;
        const unsigned texels_before = k.xp.texels;
        GLP(fn_gen, "glGenTextures")(1, &name);
        GLP(fn_ii, "glBindTexture")(GL_TEXTURE_2D, name);
        GLP(fn_teximage, "glTexImage2D")(GL_TEXTURE_2D, 0, (int)GL_RGB, 4, 4, 0, GL_RGB, GL_UNSIGNED_BYTE, texels);
        GLP(fn_uui, "glTexParameteri")(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, (int)GL_NEAREST);
        GLP(fn_uui, "glTexParameteri")(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, (int)GL_NEAREST);
        GLP(fn_uui, "glTexEnvi")(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, (int)GL_REPLACE);
        GLP(fn_u, "glEnable")(GL_TEXTURE_2D);
        GLP(fn_u, "glClear")(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        GLP(fn_u, "glBegin")(GL_QUADS);
        GLP(fn_fff, "glColor3f")(1, 1, 1);
        GLP(fn_ff, "glTexCoord2f")(0, 0); GLP(fn_ff, "glVertex2f")(-1, -1);
        GLP(fn_ff, "glTexCoord2f")(1, 0); GLP(fn_ff, "glVertex2f")(1, -1);
        GLP(fn_ff, "glTexCoord2f")(1, 1); GLP(fn_ff, "glVertex2f")(1, 1);
        GLP(fn_ff, "glTexCoord2f")(0, 1); GLP(fn_ff, "glVertex2f")(-1, 1);
        GLP(fn_v, "glEnd")();
        GLP(fn_u, "glDisable")(GL_TEXTURE_2D);
        CHECK(GLP(fn_err, "glGetError")() == 0);
        CHECK(!cm_swap(c));
        CHECK(!k.refused && k.xp.texels > texels_before + 1000);
        for (unsigned y = 10; y < 240; y += 37) for (unsigned x = 10; x < 320; x += 41) {
            /* the chip model lights interior pixel centres only (no silicon edge rule, an exact-chip item): skip
             * the centres on the quad's shared diagonal */
            const double edge = (y + .5) - (240.0 - .75 * (x + .5));
            if (edge > -1.5 && edge < 1.5) continue;
            const uint32_t p = front_pixel(x, 239 - y);
            const unsigned tx = x * 4 / 320, ty = y * 4 / 240;
            if (!(red_of(p) + 12 >= tx * 80 && red_of(p) <= tx * 80 + 12 && green_of(p) + 12 >= ty * 80 &&
                  green_of(p) <= ty * 80 + 12 && blue_of(p) > 180))
                printf("texel mismatch at GL (%u,%u): got r%u g%u b%u, want texel (%u,%u)\n", x, y, red_of(p),
                       green_of(p), blue_of(p), tx, ty);
            CHECK(red_of(p) + 12 >= tx * 80 && red_of(p) <= tx * 80 + 12 && green_of(p) + 12 >= ty * 80 &&
                  green_of(p) <= ty * 80 + 12 && blue_of(p) > 180);
        }
    }
    {
        /* round 5: a GL_TRIANGLE_STRIP (6 vertices) and a GL_TRIANGLE_FAN (5) through the render-stage hook: each one
         * engine strip record (3 + 2 continuations), the pixels as the independent triangles would give */
        const unsigned before = xp ? k.xp.continuations : k.blade_continuations;
        GLP(fn_u, "glClear")(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        GLP(fn_u, "glBegin")(GL_TRIANGLE_STRIP);
        GLP(fn_fff, "glColor3f")(1, 0, 0);
        const float sx[6] = {-0.9f, -0.9f, -0.5f, -0.5f, -0.1f, -0.1f}, sy[6] = {-0.9f, -0.1f, -0.9f, -0.1f, -0.9f, -0.1f};
        for (unsigned i = 0; i < 6; ++i) GLP(fn_ff, "glVertex2f")(sx[i], sy[i]);
        GLP(fn_v, "glEnd")();
        GLP(fn_u, "glBegin")(GL_TRIANGLE_FAN);
        GLP(fn_fff, "glColor3f")(0, 1, 0);
        const float fx[5] = {0.5f, 0.9f, 0.8f, 0.5f, 0.2f}, fy[5] = {0.5f, 0.5f, 0.8f, 0.9f, 0.8f};
        for (unsigned i = 0; i < 5; ++i) GLP(fn_ff, "glVertex2f")(fx[i], fy[i]);
        GLP(fn_v, "glEnd")();
        CHECK(GLP(fn_err, "glGetError")() == 0);
        CHECK(!cm_swap(c));
        CHECK(!k.refused);
        CHECK((xp ? k.xp.continuations : k.blade_continuations) >= before + 5);
        const uint32_t strip = front_pixel(80, 239 - 60), fanp = front_pixel(256, 239 - 204), off = front_pixel(160, 120);
        CHECK(red_of(strip) > 200 && green_of(strip) < 40 && green_of(fanp) > 200 && red_of(fanp) < 40 &&
              blue_of(off) > 200 && red_of(off) < 40);
    }
    printf("module: %04x/%u prims: point, line and stippled line %s, glClear %s, linear fog %s%s, strip and fan as "
           "engine strip records: "
           "%u verified streams\n", chip, bpp, xp ? "as vendor words" : "as Blade RE records",
           xp ? "as the XP 2D fill (back plane above 4 MiB)" : "as Blade fills",
           xp ? "as the vendor fog dword" : "as the vendor CPU fog",
           xp ? ", textured quad through the XP texture unit" : "", k.submits);
    cm_destroy(c);
    cm_device_close(d);
    CHECK(k.closes == 1 && !k.open);
}


/* ---- fx-tridentxp round 6 --------------------------------------------------------------------------------------
 * Blade: textured RE lines and points, wide points, textured strips; both engines: indexed strips (glDrawElements);
 * XP: the texture blocks once per state and submission, BLEND with the environment colour, GL_CLAMP and the
 * vendor's -0.5 placement. Window (x, y) is screen pixel (x, 239 - y) in the 320 x 240 mode. */
typedef void (*fn_f)(float);
typedef void (*fn_uufp)(unsigned, unsigned, const float *);
typedef void (*fn_vp)(int, unsigned, int, const void *);
typedef void (*fn_de)(unsigned, int, unsigned, const void *);
#define GL_POINT_SIZE_FN "glPointSize"
#define GL_VERTEX_ARRAY 0x8074u
#define GL_COLOR_ARRAY 0x8076u
#define GL_FLOAT 0x1406u
#define GL_UNSIGNED_SHORT 0x1403u
#define GL_MODULATE 0x2100u
#define GL_BLEND_ENV 0x0BE2u
#define GL_TEXTURE_ENV_COLOR 0x2201u
#define GL_TEXTURE_WRAP_S 0x2802u
#define GL_TEXTURE_WRAP_T 0x2803u
#define GL_CLAMP 0x2900u
#define GL_REPEAT 0x2901u
static float nx(float x) { return x / 160.f - 1.f; }
static float ny(float y) { return y / 120.f - 1.f; }
static void rgb_texture(unsigned w, unsigned h)
{
    unsigned char texels[16 * 16 * 3];
    for (unsigned ty = 0; ty < h; ++ty) for (unsigned tx = 0; tx < w; ++tx) {
        texels[(ty * w + tx) * 3] = (unsigned char)(tx * 80); texels[(ty * w + tx) * 3 + 1] = (unsigned char)(ty * 80);
        texels[(ty * w + tx) * 3 + 2] = 200;
    }
    unsigned name = 0;
    GLP(fn_gen, "glGenTextures")(1, &name);
    GLP(fn_ii, "glBindTexture")(GL_TEXTURE_2D, name);
    GLP(fn_teximage, "glTexImage2D")(GL_TEXTURE_2D, 0, (int)GL_RGB, (int)w, (int)h, 0, GL_RGB, GL_UNSIGNED_BYTE, texels);
    GLP(fn_uui, "glTexParameteri")(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, (int)GL_NEAREST);
    GLP(fn_uui, "glTexParameteri")(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, (int)GL_NEAREST);
    GLP(fn_uui, "glTexEnvi")(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, (int)GL_REPLACE);
}
static void textured_quad(float x0, float y0, float x1, float y1, float s1, float t1)
{
    GLP(fn_u, "glBegin")(GL_QUADS);
    GLP(fn_fff, "glColor3f")(1, 1, 1);
    GLP(fn_ff, "glTexCoord2f")(0, 0); GLP(fn_ff, "glVertex2f")(nx(x0), ny(y0));
    GLP(fn_ff, "glTexCoord2f")(s1, 0); GLP(fn_ff, "glVertex2f")(nx(x1), ny(y0));
    GLP(fn_ff, "glTexCoord2f")(s1, t1); GLP(fn_ff, "glVertex2f")(nx(x1), ny(y1));
    GLP(fn_ff, "glTexCoord2f")(0, t1); GLP(fn_ff, "glVertex2f")(nx(x0), ny(y1));
    GLP(fn_v, "glEnd")();
}
static int near_texel(uint32_t p, unsigned tx, unsigned ty)
{
    return red_of(p) + 12 >= tx * 80 && red_of(p) <= tx * 80 + 12 && green_of(p) + 12 >= ty * 80 &&
           green_of(p) <= ty * 80 + 12 && blue_of(p) > 180;
}
static void scenario_round6(unsigned chip, unsigned bpp)
{
    setup(chip, bpp, 320, 240);
    const int xp = chip == 0x9910 || chip == 0x8820;
    struct ciuki_w32_render3d_args r = request(320, 240);
    struct cm_device *d = cm_device_open(exchange, NULL, &r);
    CHECK(d != NULL);
    if (!d) return;
    struct cm_context *c = cm_device_context(d, NULL, 1, 0, 0);
    CHECK(c != NULL);
    if (!c) { cm_device_close(d); return; }
    CHECK(cm_make_current(c));
    GLP(fn_ffff, "glClearColor")(0, 0, 0, 1);
    /* indexed strip (glDrawElements, client-side indices): one engine strip record, the pixels of its triangles */
    {
        const unsigned before = xp ? k.xp.continuations : k.blade_continuations;
        static const float pos[12] = {-0.9f, -0.9f, -0.9f, -0.1f, -0.5f, -0.9f, -0.5f, -0.1f, -0.1f, -0.9f, -0.1f, -0.1f};
        static const unsigned short idx[6] = {0, 1, 2, 3, 4, 5};
        GLP(fn_u, "glClear")(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        GLP(fn_fff, "glColor3f")(1, 0, 0);
        GLP(fn_u, "glEnableClientState")(GL_VERTEX_ARRAY);
        GLP(fn_vp, "glVertexPointer")(2, GL_FLOAT, 0, pos);
        GLP(fn_de, "glDrawElements")(GL_TRIANGLE_STRIP, 6, GL_UNSIGNED_SHORT, idx);
        GLP(fn_u, "glDisableClientState")(GL_VERTEX_ARRAY);
        CHECK(GLP(fn_err, "glGetError")() == 0);
        CHECK(!cm_swap(c));
        CHECK(!k.refused && (xp ? k.xp.continuations : k.blade_continuations) >= before + 3);
        const uint32_t in = front_pixel(80, 239 - 60), out = front_pixel(160, 120);
        CHECK(red_of(in) > 200 && red_of(out) < 40);
    }
    if (!xp) {
        rgb_texture(4, 1);
        GLP(fn_u, "glEnable")(GL_TEXTURE_2D);
        /* a textured line, s 0..1 over 160 pixels: 40 pixels per texel (tline:) */
        GLP(fn_u, "glClear")(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        const unsigned texels0 = k.blade.re_texels;
        GLP(fn_u, "glBegin")(GL_LINES);
        GLP(fn_fff, "glColor3f")(1, 1, 1);
        GLP(fn_ff, "glTexCoord2f")(0, 0); GLP(fn_ff, "glVertex2f")(nx(40), ny(50));
        GLP(fn_ff, "glTexCoord2f")(1, 0); GLP(fn_ff, "glVertex2f")(nx(200), ny(50));
        GLP(fn_v, "glEnd")();
        /* a textured point at window (20.5, 20.5), s = 0.6: texel 2 (tpoint:) */
        GLP(fn_u, "glBegin")(GL_POINTS);
        GLP(fn_ff, "glTexCoord2f")(0.6f, 0); GLP(fn_ff, "glVertex2f")(nx(20.5f), ny(20.5f));
        GLP(fn_v, "glEnd")();
        CHECK(GLP(fn_err, "glGetError")() == 0);
        CHECK(!cm_swap(c));
        CHECK(!k.refused && k.blade.re_texels >= texels0 + 161);
        for (unsigned t = 0; t < 4; ++t) CHECK(near_texel(front_pixel(40 + 40 * t + 20, 239 - 50), t, 0));
        CHECK(near_texel(front_pixel(20, 239 - 20), 2, 0));
        /* a textured strip (the render-stage hook takes textured Blade strips now) */
        const unsigned cont = k.blade_continuations;
        GLP(fn_u, "glClear")(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        GLP(fn_u, "glBegin")(GL_TRIANGLE_STRIP);
        GLP(fn_fff, "glColor3f")(1, 1, 1);
        for (unsigned i = 0; i < 6; ++i) {
            GLP(fn_ff, "glTexCoord2f")((float)(i / 2) / 3.f + .01f, 0);
            GLP(fn_ff, "glVertex2f")(nx(40.f + 60.f * (float)(i / 2)), ny(i & 1 ? 160.f : 40.f));
        }
        GLP(fn_v, "glEnd")();
        GLP(fn_u, "glDisable")(GL_TEXTURE_2D);
        CHECK(GLP(fn_err, "glGetError")() == 0);
        CHECK(!cm_swap(c));
        CHECK(!k.refused && k.blade_continuations >= cont + 3);
        CHECK(near_texel(front_pixel(50, 239 - 100), 0, 0) && near_texel(front_pixel(110, 239 - 100), 1, 0));
        /* a wide point (glPointSize 3) at window (100.5, 60.5): three columns of RE records (ps:) */
        const unsigned lines = k.blade.lines;
        GLP(fn_u, "glClear")(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        GLP(fn_f, GL_POINT_SIZE_FN)(3.f);
        GLP(fn_u, "glBegin")(GL_POINTS);
        GLP(fn_fff, "glColor3f")(0, 1, 0); GLP(fn_ff, "glVertex2f")(nx(100.5f), ny(60.5f));
        GLP(fn_v, "glEnd")();
        GLP(fn_f, GL_POINT_SIZE_FN)(1.f);
        CHECK(GLP(fn_err, "glGetError")() == 0);
        CHECK(!cm_swap(c));
        CHECK(!k.refused && k.blade.lines == lines + 3);
        for (unsigned y = 59; y <= 61; ++y) for (unsigned x = 99; x <= 101; ++x)
            CHECK(green_of(front_pixel(x, 239 - y)) > 200);
        CHECK(green_of(front_pixel(98, 239 - 60)) < 40 && green_of(front_pixel(102, 239 - 60)) < 40 &&
              green_of(front_pixel(100, 239 - 62)) < 40);
        printf("module: %04x/%u round 6: indexed strip, textured line and point (%u RE texels), textured strip, "
               "wide point as 3 RE records: %u verified streams\n", chip, bpp, k.blade.re_texels - texels0, k.submits);
    } else {
        /* placement (lead decision 4): a GL rectangle 10..20 x 10..20 lights exactly pixels 10..19 under the model's
         * integer sampling, only because the records carry GL minus half a pixel */
        GLP(fn_u, "glClear")(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        GLP(fn_u, "glBegin")(GL_QUADS);
        GLP(fn_fff, "glColor3f")(1, 1, 0);
        GLP(fn_ff, "glVertex2f")(nx(10), ny(10)); GLP(fn_ff, "glVertex2f")(nx(20), ny(10));
        GLP(fn_ff, "glVertex2f")(nx(20), ny(20)); GLP(fn_ff, "glVertex2f")(nx(10), ny(20));
        GLP(fn_v, "glEnd")();
        CHECK(!cm_swap(c) && !k.refused);
        for (unsigned y = 9; y <= 20; ++y) for (unsigned x = 9; x <= 20; ++x) {
            const int inside = x >= 10 && x <= 19 && y >= 10 && y <= 19, on = red_of(front_pixel(x, 239 - y)) > 200;
            const double diag = (double)x - (double)y;   /* the quad's shared diagonal: no silicon edge rule */
            if (inside && diag > -1 && diag < 1 && !on) continue;
            CHECK(inside == on);
        }
        /* the texture blocks once: two textured quads of one texture state in one submission, one load (2 writes of
         * 0x2d00); a GL_BLEND state, a second load */
        rgb_texture(4, 4);
        GLP(fn_u, "glEnable")(GL_TEXTURE_2D);
        GLP(fn_u, "glClear")(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        const unsigned loads0 = xp_tex_loads, submits0 = k.submits;
        textured_quad(0, 0, 160, 120, 1, 1);
        textured_quad(160, 120, 320, 240, 1, 1);
        /* the first use makes the texture resident (a CPU access, which drains the staged clear first) */
        CHECK(!cm_swap(c) && !k.refused && k.submits <= submits0 + 2 && xp_tex_loads == loads0 + 2);
        CHECK(near_texel(front_pixel(20, 239 - 20), 0, 0) && near_texel(front_pixel(300, 239 - 220), 3, 3));
        /* BLEND: C = Cf (1 - Ct) + Cc Ct with a white fragment and Cc = (0.25, 0.5, 0.75) */
        const float env[4] = {0.25f, 0.5f, 0.75f, 1.f};
        GLP(fn_uui, "glTexEnvi")(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, (int)GL_BLEND_ENV);
        GLP(fn_uufp, "glTexEnvfv")(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, env);
        GLP(fn_u, "glClear")(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        textured_quad(0, 0, 320, 240, 1, 1);
        CHECK(!cm_swap(c) && !k.refused && xp_tex_loads == loads0 + 4);
        {
            const uint32_t p = front_pixel(100, 239 - 130);                 /* texel (1, 2): Ct = (80, 160, 200) */
            const double want[3] = {255 - 80 + .25 * 80, 255 - 160 + .5 * 160, 255 - 200 + .75 * 200};
            CHECK(fabs(red_of(p) - want[0]) < 14 && fabs(green_of(p) - want[1]) < 14 && fabs(blue_of(p) - want[2]) < 14);
        }
        /* GL_CLAMP, s and t 0..2: the right and top halves repeat the edge texels */
        GLP(fn_uui, "glTexEnvi")(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, (int)GL_REPLACE);
        GLP(fn_uui, "glTexParameteri")(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, (int)GL_CLAMP);
        GLP(fn_uui, "glTexParameteri")(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, (int)GL_CLAMP);
        GLP(fn_u, "glClear")(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        textured_quad(0, 0, 320, 240, 2, 2);
        GLP(fn_u, "glDisable")(GL_TEXTURE_2D);
        CHECK(GLP(fn_err, "glGetError")() == 0);
        CHECK(!cm_swap(c) && !k.refused);
        for (unsigned i = 0; i < 3; ++i) {
            static const unsigned at[3][4] = {{300, 220, 3, 3}, {250, 20, 3, 0}, {30, 20, 0, 0}};   /* t 0.17: row 0 */
            const uint32_t p = front_pixel(at[i][0], 239 - at[i][1]);
            if (!near_texel(p, at[i][2], at[i][3]))
                printf("clamp pixel (%u,%u): r%u g%u b%u want texel (%u,%u)\n", at[i][0], at[i][1], red_of(p), green_of(p),
                       blue_of(p), at[i][2], at[i][3]);
            CHECK(near_texel(p, at[i][2], at[i][3]));
        }
        printf("module: %04x/%u round 6: indexed strip, -0.5 placement, texture blocks once per submission (%u loads), "
               "BLEND, GL_CLAMP: %u verified streams\n", chip, bpp, (xp_tex_loads - loads0) / 2, k.submits);
    }
    cm_destroy(c);
    cm_device_close(d);
    CHECK(k.closes == 1 && !k.open);
}

/* ---- fx-tridentxp round 7: XP textured lines and points, wide points (the vendor's grid), wide lines on the vendor's
 * offsets, BLEND on ALPHA (as MODULATE) and on LUMINANCE_ALPHA (the vendor's word where the alpha is unobservable) */
typedef void (*fn_uip)(unsigned, int *);
#define GL_ALPHA 0x1906u
#define GL_LUMINANCE_ALPHA 0x190Au
#define GL_ALPHA_TEST 0x0BC0u
#define GL_GREATER 0x0204u
#define GL_ALPHA_BITS 0x0D55u
static void plain_texture(unsigned format, unsigned w, unsigned h)
{
    unsigned char texels[16 * 16 * 2];
    const unsigned bpt = format == GL_LUMINANCE_ALPHA ? 2 : 1;
    for (unsigned ty = 0; ty < h; ++ty) for (unsigned tx = 0; tx < w; ++tx) {
        texels[(ty * w + tx) * bpt] = (unsigned char)(format == GL_ALPHA ? 63 + 64 * tx : tx * 80);
        if (bpt == 2) texels[(ty * w + tx) * bpt + 1] = 255;
    }
    unsigned name = 0;
    GLP(fn_gen, "glGenTextures")(1, &name);
    GLP(fn_ii, "glBindTexture")(GL_TEXTURE_2D, name);
    GLP(fn_teximage, "glTexImage2D")(GL_TEXTURE_2D, 0, (int)format, (int)w, (int)h, 0, format, GL_UNSIGNED_BYTE, texels);
    GLP(fn_uui, "glTexParameteri")(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, (int)GL_NEAREST);
    GLP(fn_uui, "glTexParameteri")(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, (int)GL_NEAREST);
}
static void scenario_round7(unsigned chip, unsigned bpp)
{
    setup(chip, bpp, 320, 240);
    struct ciuki_w32_render3d_args r = request(320, 240);
    struct cm_device *d = cm_device_open(exchange, NULL, &r);
    CHECK(d != NULL);
    if (!d) return;
    struct cm_context *c = cm_device_context(d, NULL, 1, 0, 0);
    CHECK(c != NULL);
    if (!c) { cm_device_close(d); return; }
    CHECK(cm_make_current(c));
    GLP(fn_ffff, "glClearColor")(0, 0, 0, 1);
    /* 1. a textured line, s 0..1 over 160 pixels (40 per texel), and a textured point (s 0.6: texel 2) (tline:, tpoint:) */
    rgb_texture(4, 1);
    GLP(fn_u, "glEnable")(GL_TEXTURE_2D);
    GLP(fn_u, "glClear")(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    const unsigned lines0 = k.xp.lines, points0 = k.xp.points, texels0 = k.xp.texels;
    GLP(fn_u, "glBegin")(GL_LINES);
    GLP(fn_fff, "glColor3f")(1, 1, 1);
    GLP(fn_ff, "glTexCoord2f")(0, 0); GLP(fn_ff, "glVertex2f")(nx(40), ny(50));
    GLP(fn_ff, "glTexCoord2f")(1, 0); GLP(fn_ff, "glVertex2f")(nx(200), ny(50));
    GLP(fn_v, "glEnd")();
    GLP(fn_u, "glBegin")(GL_POINTS);
    GLP(fn_ff, "glTexCoord2f")(0.6f, 0); GLP(fn_ff, "glVertex2f")(nx(20.5f), ny(20.5f));
    GLP(fn_v, "glEnd")();
    CHECK(GLP(fn_err, "glGetError")() == 0);
    CHECK(!cm_swap(c));
    CHECK(!k.refused && k.xp.lines == lines0 + 1 && k.xp.points == points0 + 1 && k.xp.texels >= texels0 + 161 &&
          !k.xp.unsupported);
    for (unsigned t = 0; t < 4; ++t) CHECK(near_texel(front_pixel(40 + 40 * t + 20, 239 - 50), t, 0));
    CHECK(near_texel(front_pixel(20, 239 - 20), 2, 0));
    /* 2. a size-3 point at (100.5, 60.5): 9 one-pixel points over GL's 3 x 3 square; a textured size-2 point at
     *    (150, 100): GL's 2 x 2 square around the corner, every pixel texel 2 (ps:N,point:, ps:3,tpoint:) */
    GLP(fn_u, "glClear")(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    const unsigned points1 = k.xp.points;
    GLP(fn_f, GL_POINT_SIZE_FN)(2.f);
    GLP(fn_u, "glBegin")(GL_POINTS);
    GLP(fn_ff, "glTexCoord2f")(0.6f, 0); GLP(fn_ff, "glVertex2f")(nx(150), ny(100));
    GLP(fn_v, "glEnd")();
    GLP(fn_u, "glDisable")(GL_TEXTURE_2D);
    GLP(fn_f, GL_POINT_SIZE_FN)(3.f);
    GLP(fn_u, "glBegin")(GL_POINTS);
    GLP(fn_fff, "glColor3f")(0, 1, 0); GLP(fn_ff, "glVertex2f")(nx(100.5f), ny(60.5f));
    GLP(fn_v, "glEnd")();
    GLP(fn_f, GL_POINT_SIZE_FN)(1.f);
    CHECK(GLP(fn_err, "glGetError")() == 0);
    CHECK(!cm_swap(c));
    CHECK(!k.refused && k.xp.points == points1 + 4 + 9 && !k.xp.unsupported);
    for (unsigned y = 59; y <= 61; ++y) for (unsigned x = 99; x <= 101; ++x) CHECK(green_of(front_pixel(x, 239 - y)) > 200);
    CHECK(green_of(front_pixel(98, 239 - 60)) < 40 && green_of(front_pixel(102, 239 - 60)) < 40 &&
          green_of(front_pixel(100, 239 - 62)) < 40 && green_of(front_pixel(100, 239 - 58)) < 40);
    for (unsigned y = 99; y <= 100; ++y) for (unsigned x = 149; x <= 150; ++x) CHECK(near_texel(front_pixel(x, 239 - y), 2, 0));
    CHECK(blue_of(front_pixel(148, 239 - 100)) < 40 && blue_of(front_pixel(151, 239 - 100)) < 40 &&
          blue_of(front_pixel(150, 239 - 98)) < 40 && blue_of(front_pixel(150, 239 - 101)) < 40);
    /* 3. wide lines on the XP ICD's offsets (lw:): width 2 x-major at y 80 -> vendor rows 158, 159; width 3 y-major
     *    at x 250 -> columns 248..250 */
    GLP(fn_u, "glClear")(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    GLP(fn_f, "glLineWidth")(2.f);
    GLP(fn_u, "glBegin")(GL_LINES);
    GLP(fn_fff, "glColor3f")(1, 0, 0);
    GLP(fn_ff, "glVertex2f")(nx(40), ny(80)); GLP(fn_ff, "glVertex2f")(nx(200), ny(80));
    GLP(fn_v, "glEnd")();
    GLP(fn_f, "glLineWidth")(3.f);
    GLP(fn_u, "glBegin")(GL_LINES);
    GLP(fn_fff, "glColor3f")(0, 1, 0);
    GLP(fn_ff, "glVertex2f")(nx(250), ny(20)); GLP(fn_ff, "glVertex2f")(nx(250), ny(200));
    GLP(fn_v, "glEnd")();
    GLP(fn_f, "glLineWidth")(1.f);
    CHECK(GLP(fn_err, "glGetError")() == 0);
    CHECK(!cm_swap(c) && !k.refused);
    CHECK(red_of(front_pixel(100, 158)) > 200 && red_of(front_pixel(100, 159)) > 200 &&
          red_of(front_pixel(100, 157)) < 40 && red_of(front_pixel(100, 160)) < 40);
    CHECK(green_of(front_pixel(248, 139)) > 200 && green_of(front_pixel(249, 139)) > 200 &&
          green_of(front_pixel(250, 139)) > 200 && green_of(front_pixel(247, 139)) < 40 &&
          green_of(front_pixel(251, 139)) < 40);
    /* 4. BLEND on ALPHA: OpenGL 1.1 table 3.18 gives C = Cf, A = Af At, the vendor's MODULATE A8 record */
    plain_texture(GL_ALPHA, 4, 4);
    GLP(fn_u, "glEnable")(GL_TEXTURE_2D);
    GLP(fn_uui, "glTexEnvi")(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, (int)GL_BLEND_ENV);
    const float env[4] = {0.25f, 0.5f, 0.75f, 1.f};
    GLP(fn_uufp, "glTexEnvfv")(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, env);
    GLP(fn_u, "glClear")(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    unsigned loads = xp_tex_loads;
    GLP(fn_u, "glBegin")(GL_QUADS);
    GLP(fn_fff, "glColor3f")(1, 0, 0);
    GLP(fn_ff, "glTexCoord2f")(0, 0); GLP(fn_ff, "glVertex2f")(nx(0), ny(0));
    GLP(fn_ff, "glTexCoord2f")(1, 0); GLP(fn_ff, "glVertex2f")(nx(320), ny(0));
    GLP(fn_ff, "glTexCoord2f")(1, 1); GLP(fn_ff, "glVertex2f")(nx(320), ny(240));
    GLP(fn_ff, "glTexCoord2f")(0, 1); GLP(fn_ff, "glVertex2f")(nx(0), ny(240));
    GLP(fn_v, "glEnd")();
    CHECK(!cm_swap(c) && !k.refused && xp_tex_loads == loads + 2 && k.xp.r[0xd04 / 4] == 0x04001114u &&
          (k.xp.r[0xd00 / 4] & 0xffffff00u) == 0x00204000u);
    CHECK(red_of(front_pixel(100, 100)) > 200 && green_of(front_pixel(100, 100)) < 40);
    /* 5. BLEND on LUMINANCE_ALPHA: the vendor's word (fragment alpha) only where nothing reads the alpha */
    int alpha_bits = -1;
    GLP(fn_uip, "glGetIntegerv")(GL_ALPHA_BITS, &alpha_bits);
    plain_texture(GL_LUMINANCE_ALPHA, 4, 4);
    for (unsigned pass = 0; pass < 2; ++pass) {
        if (pass) {   /* an alpha test reads the alpha result: Mesa draws */
            GLP(fn_u, "glEnable")(GL_ALPHA_TEST);
            GLP(fn_uf, "glAlphaFunc")(GL_GREATER, 0.f);
        }
        GLP(fn_u, "glClear")(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        loads = xp_tex_loads;
        textured_quad(0, 0, 320, 240, 1, 1);
        CHECK(GLP(fn_err, "glGetError")() == 0);
        CHECK(!cm_swap(c) && !k.refused);
        const int hardware = !pass && alpha_bits == 0;
        CHECK(xp_tex_loads == loads + (hardware ? 2u : 0u));
        if (hardware) CHECK(k.xp.r[0xd04 / 4] == 0x04d01212u && (k.xp.r[0xd00 / 4] & 0xffffff00u) == 0x10002800u);
        const uint32_t p = front_pixel(100, 239 - 130);                         /* texel 1: L = 80 */
        const double want[3] = {255 - 80 + .25 * 80, 255 - 80 + .5 * 80, 255 - 80 + .75 * 80};
        CHECK(fabs(red_of(p) - want[0]) < 14 && fabs(green_of(p) - want[1]) < 14 && fabs(blue_of(p) - want[2]) < 14);
    }
    GLP(fn_u, "glDisable")(GL_ALPHA_TEST);
    GLP(fn_u, "glDisable")(GL_TEXTURE_2D);
    printf("module: %04x/%u round 7: textured line and point, wide points (%u one-pixel points), wide lines on the "
           "vendor's offsets, BLEND on ALPHA as MODULATE, BLEND on LUMINANCE_ALPHA (alpha bits %d): %u verified "
           "streams\n", chip, bpp, k.xp.points - points1, alpha_bits, k.submits);
    cm_destroy(c);
    cm_device_close(d);
    CHECK(k.closes == 1 && !k.open);
}

static void scenario_window(void)
{
    setup(0x8500, 16, 320, 240);
    k.window_service = 1; k.token = WINDOW_TOKEN;
    k.boxes[0][0] = 40; k.boxes[0][1] = 30; k.boxes[0][2] = 200; k.boxes[0][3] = 150;
    k.box_count = 1; k.win_x = 40; k.win_y = 30;
    struct ciuki_w32_render3d_args r = request(160, 120);
    struct cm_device *d = cm_device_open(exchange, NULL, &r);
    CHECK(d != NULL && cm_device_window_present(d));
    if (!d) return;
    CHECK(cm_device_context(d, NULL, 0, 0, 0) == NULL);           /* the front plane is the desktop's */
    struct cm_context *c = cm_device_context(d, NULL, 1, 0, 0);
    CHECK(c != NULL);
    if (!c) { cm_device_close(d); return; }
    CHECK(cm_make_current(c));
    GLP(fn_ffff, "glClearColor")(0, 0, 1, 1);
    GLP(fn_u, "glClear")(GL_COLOR_BUFFER_BIT);
    triangle(0, 1, 0, 0);
    CHECK(!cm_swap(c));                                            /* drains; the present is the window's */
    unsigned out[4] = {0};
    CHECK(!cm_device_present_window(d, CIUKI_DRM_BACK, out) && k.presents == 1);
    uint32_t inside = front_pixel(40 + 80, 30 + 60), outside = front_pixel(10, 10);
    CHECK(red_of(inside) > 200 && !outside);
    CHECK(!k.refused && k.submits >= 1);
    printf("module: window 160x120 at (40,30): %u streams, %u present(s)\n", k.submits, k.presents);
    cm_destroy(c);
    cm_device_close(d);
}

static void scenario_refuse(void)
{
    setup(0x8500, 16, 320, 240);
    struct ciuki_w32_render3d_args r = request(320, 240), bad;
    bad = r; bad.format = 24;  CHECK(cm_device_open(exchange, NULL, &bad) == NULL);
    bad = r; bad.levels = 8;   CHECK(cm_device_open(exchange, NULL, &bad) == NULL);
    bad = r; bad.width = 4096; CHECK(cm_device_open(exchange, NULL, &bad) == NULL);
    bad = r; bad.width = 300;  CHECK(cm_device_open(exchange, NULL, &bad) == NULL);   /* not the leased size */
    bad = r; bad.token = 9;    CHECK(cm_device_open(exchange, NULL, &bad) == NULL);
    bad = r; bad.format = 32; bad.levels = 24; CHECK(cm_device_open(exchange, NULL, &bad) == NULL); /* not the mode */
    struct cm_device *d = cm_device_open(exchange, NULL, &r);
    CHECK(d != NULL);
    CHECK(cm_device_open(exchange, NULL, &r) == NULL);              /* one session per process */
    CHECK(cm_device_context(d, NULL, 1, 0, 8) == NULL);             /* no stencil */
    cm_device_close(d);
    k.chip = 0x2100;                                                /* XP4: no 3D engine */
    CHECK(cm_device_open(exchange, NULL, &r) == NULL);
    printf("module: refusals (format, depth, size, lease, token, mode, one session, stencil, XP4)\n");
}

static void scenario_probe(void)
{
    setup(0x9910, 32, 320, 240);
    struct ciuki_w32_render3d_args r = request(320, 240);
    struct cm_device *d = cm_device_probe(exchange, NULL, &r);
    CHECK(d != NULL);
    if (!d) return;
    struct cm_context *c = cm_device_context(d, NULL, 1, 0, 0);
    CHECK(c != NULL);
    if (c) {
        CHECK(cm_make_current(c));
        CHECK(cm_swap(c) == E_ACCES && !k.submits && !k.open);
        cm_destroy(c);
    }
    cm_device_close(d);
    printf("module: capability context (no stream, no session)\n");
}


/* ---- fx-tridentxp round 8: GL_ARB_multitexture on the XP engine (the vendor's second unit) ------------------------ */
typedef void (*fn_uff)(unsigned, float, float);
#define GL_TEXTURE0_ARB 0x84C0u
#define GL_TEXTURE1_ARB 0x84C1u
#define GL_MAX_TEXTURE_UNITS_ARB 0x84E2u
#define GL_LUMINANCE 0x1909u
#define GL_EXTENSIONS_R8 0x1F03u
typedef const unsigned char *(*fn_str)(unsigned);
/* A 2 x 1 GL_LUMINANCE texture on the active unit: L 255 then 128, GL_NEAREST, GL_MODULATE. */
static void luminance_texture(void)
{
    const unsigned char texels[2] = {255, 128};
    unsigned name = 0;
    GLP(fn_gen, "glGenTextures")(1, &name);
    GLP(fn_ii, "glBindTexture")(GL_TEXTURE_2D, name);
    GLP(fn_teximage, "glTexImage2D")(GL_TEXTURE_2D, 0, (int)GL_LUMINANCE, 2, 1, 0, GL_LUMINANCE, GL_UNSIGNED_BYTE, texels);
    GLP(fn_uui, "glTexParameteri")(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, (int)GL_NEAREST);
    GLP(fn_uui, "glTexParameteri")(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, (int)GL_NEAREST);
    GLP(fn_uui, "glTexEnvi")(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, (int)GL_MODULATE);
}
/* A quad over the window, unit 0 s 0..1 (four texels of rgb_texture, 80 pixels each), unit 1 s 0..1 (two texels). */
static void multitextured_quad_at(unsigned mode, int unit0_fixed);
static void multitextured_quad(unsigned mode) { multitextured_quad_at(mode, 0); }
/* round 9: unit0_fixed gives unit 0 one constant coordinate (s 0.9, its last L/RGB texel), so a vertex that carried unit
 * 0's coordinates where unit 1's belong would sample one texel across the quad */
static void multitextured_quad_at(unsigned mode, int unit0_fixed)
{
    const fn_uff mtc = GLP(fn_uff, "glMultiTexCoord2fARB");
    static const float x[4] = {0, 320, 320, 0}, y[4] = {0, 0, 240, 240}, s[4] = {0, 1, 1, 0}, t[4] = {0, 0, 1, 1};
    static const unsigned strip[4] = {0, 1, 3, 2};
    GLP(fn_u, "glBegin")(mode);
    GLP(fn_fff, "glColor3f")(1, 1, 1);
    for (unsigned i = 0; i < 4; ++i) {
        const unsigned j = mode == GL_TRIANGLE_STRIP ? strip[i] : i;
        mtc(GL_TEXTURE0_ARB, unit0_fixed ? 0.9f : s[j], unit0_fixed ? 0.5f : t[j]);
        mtc(GL_TEXTURE1_ARB, s[j], t[j]);
        GLP(fn_ff, "glVertex2f")(nx(x[j]), ny(y[j]));
    }
    GLP(fn_v, "glEnd")();
}
/* The expected two-stage colour at window column x (unit 0 REPLACE, unit 1 MODULATE by L). */
static int multitexture_pixel_ok(unsigned x)
{
    const uint32_t p = front_pixel(x, 239 - 130);
    const unsigned t0 = x / 80, L = x < 160 ? 255 : 128;
    const int r = (int)(t0 * 80 * L / 255), b = (int)(200 * L / 255);
    return abs((int)red_of(p) - r) <= 12 && green_of(p) <= 12 && abs((int)blue_of(p) - b) <= 12;
}
static void scenario_round8(unsigned chip, unsigned bpp)
{
    setup(chip, bpp, 320, 240);
    struct ciuki_w32_render3d_args r = request(320, 240);
    struct cm_device *d = cm_device_open(exchange, NULL, &r);
    CHECK(d != NULL);
    if (!d) return;
    struct cm_context *c = cm_device_context(d, NULL, 1, 0, 0);
    CHECK(c != NULL);
    if (!c) { cm_device_close(d); return; }
    CHECK(cm_make_current(c));
    int units = -1;
    GLP(fn_uip, "glGetIntegerv")(GL_MAX_TEXTURE_UNITS_ARB, &units);
    const int xp = chip == 0x9910 || chip == 0x8820;
    const char *ext = (const char *)GLP(fn_str, "glGetString")(GL_EXTENSIONS_R8);
    CHECK(ext && !strstr(ext, "GL_ARB_multitexture") == !xp);
    /* mexts: the XP ICD's two units; the Blade ICD lists no GL_ARB_multitexture, so the query is GL_INVALID_ENUM there */
    CHECK(xp ? units == 2 && GLP(fn_err, "glGetError")() == 0 : units == -1 && GLP(fn_err, "glGetError")() == 0x500);
    if (!xp) {
        printf("module: %04x/%u round 8: Blade engine: no GL_ARB_multitexture (the unit query is GL_INVALID_ENUM), one texture unit\n", chip, bpp);
        cm_destroy(c);
        cm_device_close(d);
        CHECK(k.closes == 1 && !k.open);
        return;
    }
    GLP(fn_ffff, "glClearColor")(0, 0, 0, 1);
    const fn_u active = GLP(fn_u, "glActiveTextureARB");
    rgb_texture(4, 1);
    GLP(fn_u, "glEnable")(GL_TEXTURE_2D);
    active(GL_TEXTURE1_ARB);
    luminance_texture();
    GLP(fn_u, "glEnable")(GL_TEXTURE_2D);
    unsigned passes = 0, hardware = 0;
    for (unsigned mode = 0; mode < 2; ++mode) {
        /* 1. a quad (two triangles) and a strip with both units: one load of both units' blocks, unit 1's MODULATE L8 word */
        GLP(fn_u, "glClear")(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        const unsigned loads = xp_tex_loads, texels0 = k.xp.texels1, cont = k.xp.continuations;
        multitextured_quad(mode ? GL_TRIANGLE_STRIP : GL_QUADS);
        CHECK(GLP(fn_err, "glGetError")() == 0);
        CHECK(!cm_swap(c) && !k.refused && !k.xp.unsupported);
        CHECK(xp_tex_loads == loads + 2 && k.xp.texels1 >= texels0 + 320 * 230 && (k.xp.r[0xc04 / 4] & 0x700u) == 0x700u &&
              k.xp.r[0xd14 / 4] == 0x00108212u && (k.xp.r[0xd0c / 4] & 0xffu) == 0x20u);
        if (mode) CHECK(k.xp.continuations == cont + 1);   /* the strip as one strip record (two triangles) */
        for (unsigned x = 40; x < 320; x += 80) CHECK(multitexture_pixel_ok(x));
        ++passes; ++hardware;
    }
    /* 2. the vendor's limits: unit 1 BLEND with a colour other than unit 0's goes to Mesa (same picture, no texture
     *    load); BLEND with unit 0's colour on the hardware. Round 9 (lead decision 2): unit 1's GL_NEAREST-minify /
     *    GL_LINEAR-magnify pair is on the hardware with the vendor's words (minify-linear 0x90000 in unit 1's filter
     *    word 0x2d34 too; the engine's reading is exact-chip item 28) */
    GLP(fn_uui, "glTexParameteri")(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, (int)GL_LINEAR);
    GLP(fn_u, "glClear")(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    unsigned loads = xp_tex_loads;
    multitextured_quad(GL_QUADS);
    CHECK(GLP(fn_err, "glGetError")() == 0);
    CHECK(!cm_swap(c) && !k.refused && xp_tex_loads == loads + 2 && (k.xp.r[0xd34 / 4] & 0x90000u) == 0x90000u);
    /* unit 1 magnifies linearly here: columns 80 and 240 are its texel centres (s 0.25, 0.75), where linear = nearest */
    CHECK(multitexture_pixel_ok(80) && multitexture_pixel_ok(240));
    ++passes; ++hardware;
    GLP(fn_uui, "glTexParameteri")(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, (int)GL_NEAREST);
    GLP(fn_uui, "glTexEnvi")(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, (int)GL_BLEND_ENV);
    const float env1[4] = {0.25f, 0.5f, 0.75f, 1.f};
    GLP(fn_uufp, "glTexEnvfv")(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, env1);
    for (unsigned same = 0; same < 2; ++same) {
        if (same) { active(GL_TEXTURE0_ARB); GLP(fn_uufp, "glTexEnvfv")(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, env1); active(GL_TEXTURE1_ARB); }
        GLP(fn_u, "glClear")(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        loads = xp_tex_loads;
        multitextured_quad(GL_QUADS);
        CHECK(GLP(fn_err, "glGetError")() == 0);
        CHECK(!cm_swap(c) && !k.refused && xp_tex_loads == loads + (same ? 2u : 0u));
        if (same) CHECK(k.xp.r[0xd14 / 4] == 0x04d08212u);
        /* C = Cp (1 - L) + Cc L: column 40 (texel 0 = (0, 0, 200), L 1) -> Cc; column 280 (texel 3 = (240, 0, 200), L 0.5) */
        const uint32_t p = front_pixel(40, 239 - 130), q = front_pixel(280, 239 - 130);
        CHECK(abs((int)red_of(p) - 64) <= 12 && abs((int)green_of(p) - 128) <= 12 && abs((int)blue_of(p) - 191) <= 12);
        CHECK(abs((int)red_of(q) - (int)(240 * 127 / 255 + 64 * 128 / 255)) <= 12 &&
              abs((int)green_of(q) - 128 * 128 / 255) <= 12 && abs((int)blue_of(q) - (int)(200 * 127 / 255 + 191 * 128 / 255)) <= 12);
        ++passes; hardware += same;
    }
    /* 3. round 9 (lead decision 3): unit 1 alone, the ICD's first stage with unit 1's texture, coordinates and own
     *    environment colour (test_trident_vendor.py round 9): MODULATE L8 (C = L) and BLEND with a colour other than unit
     *    0's (C = (1 - L) + Cc L), on the hardware as one-unit records (0x2c04 bit 9 clear) */
    active(GL_TEXTURE0_ARB);
    GLP(fn_u, "glDisable")(GL_TEXTURE_2D);
    active(GL_TEXTURE1_ARB);
    const float env2[4] = {0.75f, 0.25f, 0.5f, 1.f};
    for (unsigned blend = 0; blend < 2; ++blend) {
        GLP(fn_uui, "glTexEnvi")(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, (int)(blend ? GL_BLEND_ENV : GL_MODULATE));
        if (blend) GLP(fn_uufp, "glTexEnvfv")(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, env2);
        GLP(fn_u, "glClear")(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        loads = xp_tex_loads;
        multitextured_quad_at(blend ? GL_TRIANGLE_STRIP : GL_QUADS, 1);   /* unit 1's coordinates, not unit 0's */
        CHECK(GLP(fn_err, "glGetError")() == 0);
        CHECK(!cm_swap(c) && !k.refused && !k.xp.unsupported && xp_tex_loads == loads + 2 &&
              (k.xp.r[0xc04 / 4] & 0x700u) == 0x500u);
        for (unsigned x = 40; x < 320; x += 80) {
            const uint32_t p = front_pixel(x, 239 - 130);
            const int L = x < 160 ? 255 : 128;
            const int want[3] = {blend ? (255 * (255 - L) + 191 * L) / 255 : L, blend ? (255 * (255 - L) + 64 * L) / 255 : L,
                                 blend ? (255 * (255 - L) + 128 * L) / 255 : L};
            CHECK(abs((int)red_of(p) - want[0]) <= 12 && abs((int)green_of(p) - want[1]) <= 12 &&
                  abs((int)blue_of(p) - want[2]) <= 12);
        }
        ++passes; ++hardware;
    }
    GLP(fn_u, "glDisable")(GL_TEXTURE_2D);
    active(GL_TEXTURE0_ARB);
    printf("module: %04x/%u round 8/9: %d texture units; %u multitexture passes (%u on the hardware: both units as a quad "
           "and a strip, the filter-quirk pair, BLEND with unit 0's colour, unit 1 alone MODULATE and BLEND with its own "
           "colour; Mesa for unit 1 BLEND with another colour beside unit 0): %u verified streams\n",
           chip, bpp, units, passes, hardware, k.submits);
    cm_destroy(c);
    cm_device_close(d);
    CHECK(k.closes == 1 && !k.open);
}

/* ---- fx-tridentxp round 9: a 5:5:5 desktop (lead decision 1) --------------------------------------------------------- */
#define GL_FRONT 0x0404u
#define GL_BACK 0x0405u
typedef void (*fn_readpixels)(int, int, int, int, unsigned, unsigned, void *);
static unsigned r5(uint32_t v) { return (v >> 10) & 31; }
static unsigned g5(uint32_t v) { return (v >> 5) & 31; }
static unsigned b5(uint32_t v) { return v & 31; }
static void scenario_x555(unsigned chip, int window)
{
    setup(chip, 16, 320, 240);
    k.x555 = 1;
    if (window) {
        k.window_service = 1; k.token = WINDOW_TOKEN;
        k.boxes[0][0] = 41; k.boxes[0][1] = 30; k.boxes[0][2] = 201; k.boxes[0][3] = 150;
        k.box_count = 1; k.win_x = 41; k.win_y = 30;
    }
    struct ciuki_w32_render3d_args r = request(window ? 160 : 320, window ? 120 : 240);
    struct cm_device *d = cm_device_open(exchange, NULL, &r);
    CHECK(d != NULL);
    if (!d) return;
    /* hardware frames: R5G6B5 in the back plane, converted by the kernel's copy */
    struct cm_context *c = cm_device_context(d, NULL, 1, 0, 0);
    CHECK(c != NULL);
    if (!c) { cm_device_close(d); return; }
    CHECK(cm_make_current(c));
    GLP(fn_ffff, "glClearColor")(0, 0, 1, 1);
    GLP(fn_u, "glClear")(GL_COLOR_BUFFER_BIT);
    triangle(0, 1, 0, 0);
    CHECK(GLP(fn_err, "glGetError")() == 0);
    CHECK(!cm_swap(c));
    const unsigned ox = window ? 41 : 0, oy = window ? 30 : 0, cx = ox + (window ? 80 : 160), cy = oy + (window ? 60 : 120);
    if (window) { unsigned out[4] = {0}; CHECK(!cm_device_present_window(d, CIUKI_DRM_BACK, out) && k.presents == 1); }
    else CHECK(k.swaps == 1);
    CHECK(k.submits >= 1 && !k.refused);
    uint32_t centre = front_pixel(cx, cy), corner = front_pixel(ox + 2, oy + 2);
    CHECK(r5(centre) == 31 && g5(centre) == 0 && b5(centre) == 0 && !(centre & 0x8000));   /* the hardware triangle */
    CHECK(b5(corner) == 31 && r5(corner) == 0 && g5(corner) == 0);                         /* the hardware clear */
    {   /* a 5:6:5 green of 0x2a (6 bits) appears as 0x15 (its top five bits) */
        GLP(fn_ffff, "glClearColor")(0, 42.f / 63.f, 0, 1);
        GLP(fn_u, "glClear")(GL_COLOR_BUFFER_BIT);
        CHECK(!cm_swap(c));
        if (window) { unsigned out[4] = {0}; CHECK(!cm_device_present_window(d, CIUKI_DRM_BACK, out)); }
        corner = front_pixel(ox + 2, oy + 2);
        CHECK(g5(corner) == 21 && !r5(corner) && !b5(corner));
    }
    if (!window) {
        /* the front plane from a double-buffered context: GL_FRONT draws and clears on the CPU, packed 5:5:5 */
        const unsigned submits = k.submits;
        GLP(fn_u, "glDrawBuffer")(GL_FRONT);
        GLP(fn_ffff, "glClearColor")(1, 1, 0, 1);
        GLP(fn_u, "glClear")(GL_COLOR_BUFFER_BIT);
        triangle(0, 0, 1, 0);
        GLP(fn_v, "glFinish")();
        CHECK(GLP(fn_err, "glGetError")() == 0);
        CHECK(k.submits == submits);                                   /* the engine never wrote the 5:5:5 plane */
        centre = front_pixel(cx, cy); corner = front_pixel(2, 2);
        CHECK(g5(centre) == 31 && !r5(centre) && !b5(centre) && !(centre & 0x8000));
        CHECK(r5(corner) == 31 && g5(corner) == 31 && !b5(corner));
        unsigned char rgb[3] = {0};
        GLP(fn_u, "glReadBuffer")(GL_FRONT);
        GLP(fn_readpixels, "glReadPixels")(2, 2, 1, 1, GL_RGB, GL_UNSIGNED_BYTE, rgb);
        CHECK(rgb[0] == 255 && rgb[1] == 255 && rgb[2] == 0);         /* 5:5:5 read back as 5:5:5 */
        GLP(fn_u, "glDrawBuffer")(GL_BACK);
        GLP(fn_u, "glReadBuffer")(GL_BACK);
        GLP(fn_ffff, "glClearColor")(0, 0, 1, 1);
        GLP(fn_u, "glClear")(GL_COLOR_BUFFER_BIT);
        triangle(0, 1, 0, 0);
        CHECK(!cm_swap(c) && k.submits > submits);                    /* back on the engine */
        centre = front_pixel(cx, cy);
        CHECK(r5(centre) == 31 && !g5(centre) && !b5(centre));
    }
    CHECK(GLP(fn_err, "glGetError")() == 0 && !k.refused);
    cm_destroy(c);
    if (!window) {
        /* a single-buffered context draws only the front plane: on the CPU, packed 5:5:5. A device of its own: the
         * loader keeps one drawable per device, whose draw-buffer mask (per framebuffer in Mesa 6.5.3) a context made
         * current later on the same device inherits (report, round 9) */
        cm_device_close(d);
        CHECK(k.closes == 1 && !k.open);
        d = cm_device_open(exchange, NULL, &r);
        CHECK(d != NULL);
        if (!d) return;
        const unsigned submits = k.submits;
        c = cm_device_context(d, NULL, 0, 0, 0);
        CHECK(c != NULL);
        if (c) {
            CHECK(cm_make_current(c));
            GLP(fn_ffff, "glClearColor")(0, 1, 1, 1);
            GLP(fn_u, "glClear")(GL_COLOR_BUFFER_BIT);
            triangle(0, 1, 0, 1);
            CHECK(!cm_swap(c));
            {
                const unsigned err = GLP(fn_err, "glGetError")();
                if (err || k.submits != submits) printf("single-buffered: error 0x%x, submits %u -> %u\n", err, submits, k.submits);
                CHECK(!err && k.submits == submits);
            }
            centre = front_pixel(cx, cy); corner = front_pixel(2, 2);
            CHECK(r5(centre) == 31 && !g5(centre) && b5(centre) == 31);
            CHECK(!r5(corner) && g5(corner) == 31 && b5(corner) == 31);
            cm_destroy(c);
        }
    } else CHECK(cm_device_context(d, NULL, 0, 0, 0) == NULL);      /* the window's front plane is the desktop's */
    printf("module: %04x 5:5:5 %s: %u streams, %u swaps, %u presents, %u uploads, %u reads\n", chip,
           window ? "window" : "lease", k.submits, k.swaps, k.presents, k.uploads, k.reads);
    cm_device_close(d);
    CHECK(k.closes == (window ? 1u : 2u) && !k.open);
}

int main(int argc, char **argv)
{
    const char *name = argc > 1 ? argv[1] : "";
    cm_platform_initialize();
    if (!strcmp(name, "blade16")) scenario_render(0x8500, 16);
    else if (!strcmp(name, "blade32")) scenario_render(0x9880, 32);
    else if (!strcmp(name, "xp32")) scenario_render(0x9910, 32);
    else if (!strcmp(name, "xp16")) scenario_render(0x8820, 16);
    else if (!strcmp(name, "prims-blade16")) scenario_prims(0x8500, 16);
    else if (!strcmp(name, "prims-blade32")) scenario_prims(0x9880, 32);
    else if (!strcmp(name, "prims-xp32")) scenario_prims(0x9910, 32);
    else if (!strcmp(name, "prims-xp16")) scenario_prims(0x8820, 16);
    else if (!strcmp(name, "r6-blade16")) scenario_round6(0x8500, 16);   /* round 6 */
    else if (!strcmp(name, "r6-blade32")) scenario_round6(0x9880, 32);
    else if (!strcmp(name, "r6-xp32")) scenario_round6(0x9910, 32);
    else if (!strcmp(name, "r6-xp16")) scenario_round6(0x8820, 16);
    else if (!strcmp(name, "r7-xp32")) scenario_round7(0x9910, 32);   /* round 7 */
    else if (!strcmp(name, "r7-xp16")) scenario_round7(0x8820, 16);
    else if (!strcmp(name, "r8-xp32")) scenario_round8(0x9910, 32);   /* round 8 */
    else if (!strcmp(name, "r8-xp16")) scenario_round8(0x8820, 16);
    else if (!strcmp(name, "r8-blade")) scenario_round8(0x8500, 16);
    else if (!strcmp(name, "window")) scenario_window();
    else if (!strcmp(name, "x555-blade")) scenario_x555(0x8500, 0);   /* round 9 */
    else if (!strcmp(name, "x555-xp")) scenario_x555(0x8820, 0);
    else if (!strcmp(name, "x555-xp9910")) scenario_x555(0x9910, 0);
    else if (!strcmp(name, "x555-window-blade")) scenario_x555(0x8500, 1);
    else if (!strcmp(name, "x555-window-xp")) scenario_x555(0x8820, 1);
    else if (!strcmp(name, "refuse")) scenario_refuse();
    else if (!strcmp(name, "probe")) scenario_probe();
    else { printf("unknown scenario\n"); return 2; }
    cm_platform_shutdown();
    if (!failures) printf("trident-module %s: PASS\n", name);
    return failures != 0;
}
