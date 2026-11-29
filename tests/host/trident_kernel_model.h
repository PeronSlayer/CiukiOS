/* SPDX-License-Identifier: MIT
 * fx-tridentxp round 10: the kernel side of the Trident 3D session's render3d exchange, as a host model shared by
 * trident_module_test.c (the cm_* boundary, rounds 3-9, where it was written) and trident_wgl_test.c (opengl32 over the
 * module). It is built from the REAL kernel owner (src/kernel/drivers/video/historical/trident_3d_owner.c: the planner,
 * the binding and the verify provider over the Blade and XP grammars); every SUBMIT is verified by the real provider on
 * exactly the staged copy the client uploaded and then executed by the independent chip models (Blade engine:
 * gpuhist_trident_i1model.h; XP engine: gpuhist_trident_xpmodel.h); UPLOAD/READ move bytes of the VRAM array; SWAP and
 * PRESENT_WINDOW copy the back plane as trident_3d_drm.c does (round 9: converted on a 5:5:5 desktop as drm.c
 * drm_present_convert). Include after device.h, trident_3d_owner.h and the two chip models. */
#ifndef TRIDENT_KERNEL_MODEL_H
#define TRIDENT_KERNEL_MODEL_H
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

static void setup(unsigned chip, unsigned bpp, unsigned w, unsigned h)
{
    memset(&k, 0, sizeof k);
    k.chip = chip; k.bpp = bpp; k.width = w; k.height = h;
    k.token = LEASE_TOKEN; k.generation = 9;
    k.blade.vram = k.vram; k.blade.vram_bytes = VRAM;
    k.xp.vram = k.vram; k.xp.vram_bytes = VRAM;
}
#endif
