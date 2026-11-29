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
} k;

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
}
static void copy_back(int32_t x1, int32_t y1, int32_t x2, int32_t y2, int32_t ox, int32_t oy)
{
    const unsigned pitch = k.owner.layout.pitch, cpp = k.owner.layout.cpp;
    for (int32_t y = y1; y < y2; ++y)
        memcpy(k.vram + (unsigned)y * pitch + (unsigned)x1 * cpp,
               k.vram + k.owner.layout.back + (unsigned)(y - oy) * pitch + (unsigned)(x1 - ox) * cpp,
               (unsigned)(x2 - x1) * cpp);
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
            else xpm_execute(&k.xp, words, w[1] / 4u);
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
    else if (!strcmp(name, "window")) scenario_window();
    else if (!strcmp(name, "refuse")) scenario_refuse();
    else if (!strcmp(name, "probe")) scenario_probe();
    else { printf("unknown scenario\n"); return 2; }
    cm_platform_shutdown();
    if (!failures) printf("trident-module %s: PASS\n", name);
    return failures != 0;
}
