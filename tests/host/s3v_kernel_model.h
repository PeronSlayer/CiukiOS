/* SPDX-License-Identifier: MIT
 * fx-gpuhist round 20/21: the kernel side of the ViRGE 3D session's render3d exchange, as a host model shared by
 * s3v_module_test.c (the cm_* boundary) and s3v_wgl_test.c (opengl32 over the module). It is built from the REAL kernel
 * owner of the session (src/kernel/drivers/video/historical: the partition planner, the pins, the D5 verifier with the
 * DB019-B grammar, the kernel's own swap composer); the chip is a VRAM array (UPLOAD/READ move bytes, the swap executes
 * the BitBLT the real composer made). The QUERY and OPEN answers follow s3v_3d_drm.c drm_open: a window drawable's token
 * (WINDOW_TOKEN) needs the windowed request (resource 1) and may be smaller than the screen; a lease's token needs the
 * screen's size; a QUERY naming the windowed session plans a window's size, a plain one is the screen's (round 21).
 * Include after device.h and s3v_3d_owner.h. */
#ifndef S3V_KERNEL_MODEL_H
#define S3V_KERNEL_MODEL_H
static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++failures; if (failures > 30) exit(1); } } while (0)
#define E_PERM (-1)
#define E_ACCES (-13)
#define E_BUSY (-16)
#define E_INVAL (-22)
#define E_OPNOTSUPP (-95)
#define SCREEN_W 640u
#define SCREEN_H 480u
#define PITCH 1280u
#define VRAM 0x400000u
#define LEASE_TOKEN 41u
#define WINDOW_TOKEN 77u

/* ---- the model of the kernel's frontend ---------------------------------------------------------------------- */
static struct {
    int window_service, open, closed_count, revoked;
    unsigned token, generation;
    struct gpuhist_s3v_3d owner;
    struct dri1_dma_platform plat;
    unsigned char vram[VRAM];
    unsigned char staging[2][65536];
    unsigned index[2];
    unsigned submits, refused, packets, swaps, presents, uploads, reads, plane_presents;
    unsigned triangles;                    /* round 28: triangle packets (0xb53c/17, 0xb504/31) of the accepted streams */
    /* round 26: the chip's 3D command register (CMD_SET, 0xb500) as the executed streams leave it, and the value in effect
     * at the first and the last primitive of the last verified client stream (register semantics: a state block's last word
     * or a command record sets it, a primitive reads it, and it keeps its value from one DMA buffer to the next) */
    uint32_t chip_cmd, first_prim_cmd, last_prim_cmd;
    unsigned bad_index, last_bytes;
    int32_t boxes[4][4];
    unsigned box_count;
    int refuse_plain_open;
    unsigned fills, fill_pixels;           /* round 21: Rectangle Fill packets executed, pixels written */
    int fail_present;                      /* round 27: the next PRESENT_PLANE fails with -EIO (a fault of that request) */
    int refuse_submit;                     /* round 28: the next SUBMIT is refused with -EINVAL, as by the verifier */
    unsigned family;                       /* round 21: the family a QUERY/OPEN reply names (0: the ViRGE's 20) */
    int32_t win_x, win_y;                  /* round 21: the drawable's screen position (the swap's source = box - origin) */
} k;

static struct gpuhist_dri_physical physical(void)
{
    return (struct gpuhist_dri_physical){.generation = 7, .registers = 0xe1000000u, .register_bytes = 0x10000,
        .framebuffer = 0xe0000000u, .framebuffer_bytes = VRAM, .visible_bytes = SCREEN_W * SCREEN_H * 2, .width = SCREEN_W, .height = SCREEN_H,
        .pitch = PITCH, .bpp = 16, .device = 0x5631};
}
static unsigned region_base(unsigned region)
{
    switch (region) {
    case CIUKI_DRM_TEXTURE: return k.owner.layout.texture;
    case CIUKI_DRM_FRONT: return 0;
    case CIUKI_DRM_BACK: return k.owner.layout.back;
    case CIUKI_DRM_DEPTH: return k.owner.layout.depth;
    }
    return ~0u;
}
static unsigned region_bytes(unsigned region)
{
    return region == CIUKI_DRM_TEXTURE ? k.owner.layout.texture_bytes : PITCH * SCREEN_H;
}

/* One verified transaction on the owner's providers: pin, verify the staged copy, unpin. */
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
static void command_register(const uint32_t *w, unsigned n)
{
    unsigned i = 0, seen = 0;
    while (i < n) {
        unsigned len = (w[i] & 0x3fffu) + 1u, reg = (w[i] >> 14) & 0xfffcu;
        if (i + len > n) break;
        if (((reg == 0xb4d4u || reg == 0xb0d4u) && len == 13u) || (reg == 0xb500u && len == 2u)) k.chip_cmd = w[i + len - 1];
        else if ((reg == 0xb53cu && len == 18u) || (reg == 0xb504u && len == 32u) || (reg == 0xb144u && len == 16u)) {
            if (!seen++) k.first_prim_cmd = k.chip_cmd;
            k.last_prim_cmd = k.chip_cmd;
        }
        i += len;
    }
}
static unsigned packets_of(const uint32_t *w, unsigned n)
{
    unsigned i = 0, c = 0;
    while (i < n) { unsigned len = (w[i] & 0x3fffu) + 1u; i += len; ++c; }
    return c;
}
static unsigned triangles_of(const uint32_t *w, unsigned n)
{
    unsigned i = 0, c = 0;
    while (i < n) {
        unsigned len = (w[i] & 0x3fffu) + 1u, reg = (w[i] >> 14) & 0xfffcu;
        c += (reg == 0xb53cu && len == 18u) || (reg == 0xb504u && len == 32u);
        i += len;
    }
    return c;
}
/* The kernel-composed swap: the real composer's stream, verified, then executed as the BitBLT it names. */
static int do_swap(void)
{
    uint32_t words[GPUHIST_S3V_SWAP_MAX_WORDS];
    int n = gpuhist_s3v_3d_swap_stream(&k.owner, 1, words, GPUHIST_S3V_SWAP_MAX_WORDS);
    int e;
    if (n < 0) return n;
    if (!n) return 0;
    e = gpuhist_s3v_3d_swap_mode(&k.owner, 1);
    if (e) return e;
    e = verified(words, (unsigned)n);
    (void)gpuhist_s3v_3d_swap_mode(&k.owner, 0);
    if (e) return e;
    {
        unsigned count = k.owner.clip.active ? k.owner.clip.count : 1;
        for (unsigned i = 0; i < count; ++i) {
            int32_t x1 = 0, y1 = 0, x2 = (int32_t)SCREEN_W, y2 = (int32_t)SCREEN_H;
            if (k.owner.clip.active) {
                x1 = k.owner.clip.box[i].x1; y1 = k.owner.clip.box[i].y1;
                x2 = k.owner.clip.box[i].x2; y2 = k.owner.clip.box[i].y2;
            }
            for (int32_t y = y1; y < y2; ++y)
                memcpy(k.vram + (unsigned)y * PITCH + (unsigned)x1 * 2u,
                       k.vram + k.owner.layout.back + (unsigned)(y - k.owner.origin_y) * PITCH +
                           (unsigned)(x1 - k.owner.origin_x) * 2u, (unsigned)(x2 - x1) * 2u);
        }
    }
    ++k.swaps;
    return 0;
}

/* Round 21 (lead decision 4): the engine's 2D Rectangle Fill, DB019-B 15.4.4.2 and 19.4, for the packets of a verified client
 * stream: the pattern foreground colour (PAT_FG_CLR, bits 15-0 at 16 bits per pixel) over the rectangle at RDEST_XY, W-1 and H
 * from RWIDTH_HEIGHT, cut by the hardware clip (CLIP_L_R / CLIP_T_B, inclusive), at DEST_BASE with the stride of DEST_SRC_STR.
 * The model never raises a plane's bounds: a write outside VRAM would be a verifier hole, and is a failure here. */
#define MODEL_HDR_FILL ((0xa4d4u << 14) | 15u)
static void execute_fills(const uint32_t *w, unsigned count)
{
    for (unsigned i = 0; i < count;) {
        unsigned len = (w[i] & 0x3fffu) + 1u;
        if (w[i] == MODEL_HDR_FILL && len == 16u && i + 16u <= count) {
            const uint32_t *p = w + i;
            unsigned l = p[3] >> 16, r = p[3] & 0xffffu, t = p[4] >> 16, bt = p[4] & 0xffffu;
            unsigned width = ((p[13] >> 16) & 0x7ffu) + 1u, height = p[13] & 0x7ffu, dx = (p[15] >> 16) & 0x7ffu, dy = p[15] & 0x7ffu;
            unsigned stride = p[5] & 0xffffu;
            unsigned short colour = (unsigned short)(p[9] & 0xffffu);
            ++k.fills;
            for (unsigned y = dy > t ? dy : t; y < dy + height && y <= bt; ++y)
                for (unsigned x = dx > l ? dx : l; x < dx + width && x <= r; ++x) {
                    unsigned a = p[2] + y * stride + x * 2u;
                    if (a + 2u > sizeof(k.vram)) { printf("FAIL %s:%d fill outside VRAM\n", __FILE__, __LINE__); ++failures; return; }
                    memcpy(k.vram + a, &colour, 2);
                    ++k.fill_pixels;
                }
        }
        i += len;
    }
}

static void fill_info(struct ciuki_drm_info *info, unsigned buffers)
{
    const struct gpuhist_s3v_layout *l = &k.owner.layout;
    unsigned end = l->texture + l->texture_bytes;
    memset(info, 0, sizeof(*info));
    info->version = CIUKI_DRM_VERSION; info->driver = k.family ? k.family : 20; info->chipset = 0x5631; info->generation = k.generation;
    info->width = SCREEN_W; info->height = SCREEN_H; info->color_bits = 16; info->depth_bits = 16;
    info->heap_first = l->back; info->heap_bytes = end - l->back; info->front = 0; info->back = l->back;
    info->depth = l->depth; info->color_pitch = info->depth_pitch = PITCH; info->texture = l->texture;
    info->texture_bytes = l->texture_bytes; info->aperture_pitch = buffers;
}

static int exchange(void *ctx, struct ciuki_w32_render3d_args *a, void *data)
{
    struct gpuhist_dri_physical p = physical();
    int e;
    (void)ctx;
    if (a->action != CIUKI_R3D_DRM) return E_INVAL;
    switch (a->kind) {
    case CIUKI_DRM_QUERY:
    case CIUKI_DRM_OPEN: {
        struct gpuhist_s3v_3d probe;
        int windowed_request = a->resource == 1;
        if (a->kind == CIUKI_DRM_OPEN && a->token != k.token) return E_ACCES;
        if (a->kind == CIUKI_DRM_QUERY ? windowed_request : k.window_service) {
            if (!windowed_request || !a->width || !a->height || a->width > SCREEN_W || a->height > SCREEN_H) return E_OPNOTSUPP;
        } else if (a->width != SCREEN_W || a->height != SCREEN_H) return E_OPNOTSUPP;
        if (a->kind == CIUKI_DRM_OPEN && k.open) return E_BUSY;
        if (a->kind == CIUKI_DRM_QUERY) {
            memset(&probe, 0, sizeof probe);
            e = gpuhist_s3v_3d_plan(&probe, &p, 0);
            if (e) return e;
            {
                struct gpuhist_s3v_3d keep = k.owner;
                k.owner = probe;
                fill_info(data, 0);
                k.owner = keep;
            }
            return 0;
        }
        memset(&k.owner, 0, sizeof k.owner);
        e = gpuhist_s3v_3d_plan(&k.owner, &p, 0);
        if (e) return e;
        gpuhist_s3v_3d_providers(&k.owner, &k.plat);
        k.open = 1;
        k.index[0] = 3; k.index[1] = 5;
        a->context = 1;
        if (k.window_service) {
            e = gpuhist_s3v_3d_set_window(&k.owner, NULL, 0);
            if (e) return e;
        }
        fill_info(data, k.index[0] | (k.index[1] << 8));
        return 0;
    }
    case CIUKI_DRM_CLOSE:
        if (!k.open) return E_INVAL;
        ++k.closed_count;
        (void)gpuhist_s3v_3d_release(&k.owner);
        k.open = 0;
        return 0;
    }
    if (!k.open) return E_INVAL;
    if (k.revoked || a->token != k.token || a->generation != k.generation) return E_ACCES;
    switch (a->kind) {
    case CIUKI_DRM_UPLOAD:
    case CIUKI_DRM_READ: {
        unsigned region = a->format, offset = a->resource, bytes = a->bytes;
        int write = a->kind == CIUKI_DRM_UPLOAD;
        if (!data || !bytes || bytes > 65536u) return E_INVAL;
        if (getenv("S3V_TRACE")) printf("%s region=%x offset=%x bytes=%u\n", write ? "upload" : "read", region, offset, bytes);
        if (region >= 0x100u && region < 0x102u) {
            if (!write || offset || bytes > 65536u) return E_INVAL;
            memcpy(k.staging[region - 0x100u], data, bytes);
            ++k.uploads;
            return 0;
        }
        if (region < CIUKI_DRM_TEXTURE || region > CIUKI_DRM_DEPTH) return E_INVAL;
        if (region == CIUKI_DRM_FRONT && k.owner.clip.active) return E_PERM;
        if (offset > region_bytes(region) || bytes > region_bytes(region) - offset) return E_INVAL;
        if (write) { memcpy(k.vram + region_base(region) + offset, data, bytes); ++k.uploads; }
        else { memcpy(data, k.vram + region_base(region) + offset, bytes); ++k.reads; }
        return 0;
    }
    case CIUKI_DRM_CONTROL:
        if (a->resource == 1) {
            const struct { unsigned index, bytes, dirty; int vertex_prim; unsigned char sarea[608]; } *w = data;
            unsigned slot;
            if (!w || a->bytes != sizeof(*w)) return E_INVAL;
            for (slot = 0; slot < 2 && w->index != k.index[slot]; ++slot) {}
            if (slot == 2) { ++k.bad_index; return E_INVAL; }
            if (!w->bytes || (w->bytes & 3u) || w->bytes > 65536u) return E_INVAL;
            /* the desktop's boxes of this moment before the request (display_drawable_drm_control, drm_window_clip) */
            e = k.window_service && k.box_count ? gpuhist_s3v_3d_set_window(&k.owner, k.boxes, k.box_count) : 0;
            if (!e) e = verified((const uint32_t *)k.staging[slot], w->bytes / 4u);
            if (!e && k.refuse_submit) { k.refuse_submit = 0; e = E_INVAL; }
            if (getenv("S3V_TRACE")) {             /* the packet list of every stream, whatever the verdict */
                const uint32_t *x = (const uint32_t *)k.staging[slot];
                unsigned n = w->bytes / 4u, i = 0;
                printf("stream verdict=%d words=%u:", e, n);
                while (i < n) {
                    unsigned len = (x[i] & 0x3fffu) + 1u;
                    printf(" [%04x/%u %08x]", (x[i] >> 14) & 0xfffcu, len, len > 1 ? x[i + len - 1] : 0u);
                    i += len;
                }
                printf("\n");
                if (getenv("S3V_PERMIT")) e = 0;
            }
            ++k.submits;
            k.last_bytes = w->bytes;
            if (e) {
                ++k.refused;
                if (getenv("S3V_DUMP")) {          /* bounded: the first 64 words of the refused stream */
                    const uint32_t *x = (const uint32_t *)k.staging[slot];
                    printf("refused stream (%d), %u words:", e, w->bytes / 4u);
                    for (unsigned i = 0; i < 64 && i < w->bytes / 4u; ++i) printf("%s%08x", i % 8 ? " " : "\n  ", x[i]);
                    printf("\n");
                }
                return e;
            }
            execute_fills((const uint32_t *)k.staging[slot], w->bytes / 4u);   /* the verified clears reach the planes */
            command_register((const uint32_t *)k.staging[slot], w->bytes / 4u);
            k.packets += packets_of((const uint32_t *)k.staging[slot], w->bytes / 4u);
            k.triangles += triangles_of((const uint32_t *)k.staging[slot], w->bytes / 4u);
            return 0;
        }
        if (a->resource == 2) return a->bytes ? E_INVAL : 0;
        if (a->resource == 3) return a->bytes || k.window_service ? E_OPNOTSUPP : do_swap();
        return -25;
    case CIUKI_DRM_PRESENT_PLANE:
        /* round 26 (s3v_3d_drm.c drm_present_plane): a lease's BACK is the kernel's swap, FRONT copies nothing */
        if (a->bytes || (a->resource != CIUKI_DRM_FRONT && a->resource != CIUKI_DRM_BACK)) return E_INVAL;
        if (k.window_service) return E_OPNOTSUPP;
        ++k.plane_presents;
        if (k.fail_present) { k.fail_present = 0; return -5; }
        return a->resource == CIUKI_DRM_BACK ? do_swap() : 0;
    case CIUKI_DRM_PRESENT_WINDOW:
        if (!k.window_service) return E_OPNOTSUPP;
        e = gpuhist_s3v_3d_set_window(&k.owner, k.boxes, k.box_count);
        if (!e) e = gpuhist_s3v_3d_set_origin(&k.owner, k.win_x, k.win_y);
        if (!e) e = do_swap();
        a->levels = k.box_count; a->ordinal_lo = 1; a->width = SCREEN_W; a->height = SCREEN_H;
        ++k.presents;
        return e;
    }
    return -25;
}


static struct ciuki_w32_render3d_args lease_request(unsigned token, unsigned width, unsigned height, unsigned depth)
{
    struct ciuki_w32_render3d_args a;
    memset(&a, 0, sizeof a);
    a.action = CIUKI_R3D_DRM; a.token = token; a.generation = 7; a.width = width; a.height = height;
    a.format = 16; a.levels = depth;
    return a;
}
static void model_reset(int window)
{
    memset(&k, 0, sizeof k);
    k.window_service = window;
    k.token = window ? WINDOW_TOKEN : LEASE_TOKEN;
    k.generation = 7;
    memset(k.vram, 0xa5, sizeof k.vram);       /* a recognisable "other client's" content everywhere */
}
static unsigned short pixel(unsigned offset, unsigned x, unsigned y)
{
    unsigned short v;
    memcpy(&v, k.vram + offset + y * PITCH + x * 2u, 2);
    return v;
}

#endif
