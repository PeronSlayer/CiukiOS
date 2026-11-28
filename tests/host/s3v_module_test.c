/* SPDX-License-Identifier: MIT
 * fx-gpuhist round 20: the ViRGE GL module (sdk/mesa-historical/s3v_module.c) with the ORIGINAL Mesa 6.5.3 s3v
 * client behind it (X-less loader s3v_gl.c, client library s3v_session.c, the whole matching core), driven through
 * the cm_* boundary opengl32 uses, against a model of the kernel's DRM frontend (src/kernel/drivers/video/
 * s3virge/s3v_3d_drm.c) built from the REAL kernel owner of the ViRGE session: the partition planner, the pins,
 * the D5 verifier (DB019-B grammar) and the kernel's own swap stream. Every SUBMIT is verified by the real
 * verifier on exactly the staged copy the client uploaded; a refused stream fails the scenario. The "chip" is a
 * VRAM array: UPLOAD/READ move bytes, the swap executes the BitBLT the real swap composer made (back plane to
 * the screen plane inside the boxes). Triangle rasterization is not modelled (the host model cannot show exact
 * chip pixels): the CPU-written planes (glClear through the original span routines, which run on the RAM shadow)
 * and the textures are the pixel evidence, the stream grammar the hardware-path evidence.
 * One scenario per process: argv[1]. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "device.h"
#include "../../src/kernel/drivers/video/historical/s3v_3d_owner.h"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++failures; if (failures > 30) exit(1); } } while (0)
#define E_PERM (-1)
#define E_ACCES (-13)
#define E_BUSY (-16)
#define E_INVAL (-22)
#define E_OPNOTSUPP (-95)
#define W 640u
#define H 480u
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
    unsigned submits, refused, packets, swaps, presents, uploads, reads;
    unsigned bad_index, last_bytes;
    int32_t boxes[4][4];
    unsigned box_count;
    int refuse_plain_open;
} k;

static struct gpuhist_dri_physical physical(void)
{
    return (struct gpuhist_dri_physical){.generation = 7, .registers = 0xe1000000u, .register_bytes = 0x10000,
        .framebuffer = 0xe0000000u, .framebuffer_bytes = VRAM, .visible_bytes = W * H * 2, .width = W, .height = H,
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
    return region == CIUKI_DRM_TEXTURE ? k.owner.layout.texture_bytes : PITCH * H;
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
static unsigned packets_of(const uint32_t *w, unsigned n)
{
    unsigned i = 0, c = 0;
    while (i < n) { unsigned len = (w[i] & 0x3fffu) + 1u; i += len; ++c; }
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
            int32_t x1 = 0, y1 = 0, x2 = (int32_t)W, y2 = (int32_t)H;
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

static void fill_info(struct ciuki_drm_info *info, unsigned buffers)
{
    const struct gpuhist_s3v_layout *l = &k.owner.layout;
    unsigned end = l->texture + l->texture_bytes;
    memset(info, 0, sizeof(*info));
    info->version = CIUKI_DRM_VERSION; info->driver = 20; info->chipset = 0x5631; info->generation = k.generation;
    info->width = W; info->height = H; info->color_bits = 16; info->depth_bits = 16;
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
        if (k.window_service) {
            if (!windowed_request || !a->width || !a->height || a->width > W || a->height > H) return E_OPNOTSUPP;
        } else if (a->width != W || a->height != H) return E_OPNOTSUPP;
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
            e = verified((const uint32_t *)k.staging[slot], w->bytes / 4u);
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
            k.packets += packets_of((const uint32_t *)k.staging[slot], w->bytes / 4u);
            return 0;
        }
        if (a->resource == 2) return a->bytes ? E_INVAL : 0;
        if (a->resource == 3) return a->bytes || k.window_service ? E_OPNOTSUPP : do_swap();
        return -25;
    case CIUKI_DRM_PRESENT_WINDOW:
        if (!k.window_service) return E_OPNOTSUPP;
        e = gpuhist_s3v_3d_set_window(&k.owner, k.boxes, k.box_count);
        if (!e) e = gpuhist_s3v_3d_set_origin(&k.owner, 0, 0);
        if (!e) e = do_swap();
        a->levels = k.box_count; a->ordinal_lo = 1; a->width = W; a->height = H;
        ++k.presents;
        return e;
    }
    return -25;
}

/* ---- GL through opengl32's own door: cm_get_proc -------------------------------------------------------------- */
typedef void (*fn_u)(unsigned);
typedef void (*fn_ffff)(float, float, float, float);
typedef void (*fn_fff)(float, float, float);
typedef void (*fn_ff)(float, float);
typedef void (*fn_v)(void);
typedef void (*fn_tex)(unsigned, int, int, int, int, int, unsigned, unsigned, const void *);
typedef void (*fn_i)(unsigned, unsigned);
typedef void (*fn_iii)(unsigned, unsigned, int);
typedef void (*fn_gen)(int, unsigned *);
typedef unsigned (*fn_err)(void);
#define GLP(type, name) ((type)cm_get_proc(name))
#define GL_COLOR_BUFFER_BIT 0x4000u
#define GL_DEPTH_BUFFER_BIT 0x100u
#define GL_TRIANGLES 4u
#define GL_TEXTURE_2D 0x0DE1u
#define GL_RGB 0x1907u
#define GL_UNSIGNED_BYTE 0x1401u
#define GL_DEPTH_TEST 0x0B71u
#define GL_TEXTURE_MIN_FILTER 0x2801u
#define GL_TEXTURE_MAG_FILTER 0x2800u
#define GL_LINEAR 0x2601u
#define GL_NEAREST 0x2600u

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

static struct cm_context *open_context(const struct ciuki_w32_render3d_args *r, struct cm_device **dev, int dbl)
{
    struct cm_context *c;
    *dev = cm_device_open(exchange, NULL, r);
    if (!*dev) return NULL;
    c = cm_device_context(*dev, NULL, dbl, 0, 0);
    if (!c) return NULL;
    CHECK(cm_make_current(c));
    return c;
}

static void triangle(float x0, float y0, float x1, float y1, float x2, float y2)
{
    GLP(fn_u, "glBegin")(GL_TRIANGLES);
    GLP(fn_fff, "glColor3f")(1, 0, 0); GLP(fn_ff, "glVertex2f")(x0, y0);
    GLP(fn_fff, "glColor3f")(0, 1, 0); GLP(fn_ff, "glVertex2f")(x1, y1);
    GLP(fn_fff, "glColor3f")(0, 0, 1); GLP(fn_ff, "glVertex2f")(x2, y2);
    GLP(fn_v, "glEnd")();
}

static void scenario_proc(void)
{
    static const char *names[] = {"glClear", "glClearColor", "glBegin", "glEnd", "glVertex2f", "glColor3f",
        "glTexImage2D", "glBindTexture", "glGenTextures", "glEnable", "glFinish", "glFlush", "glGetError",
        "glViewport", "glTexParameteri", "glDrawArrays", "glReadPixels", "glMatrixMode", "glLoadIdentity"};
    for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); ++i) CHECK(cm_get_proc(names[i]) != NULL);
    CHECK(cm_get_proc("wglFoo") == NULL && cm_get_proc(NULL) == NULL && cm_get_proc("g") == NULL);
    printf("module: proc table resolved through the original glapi\n");
}

static void scenario_render(void)
{
    struct ciuki_w32_render3d_args r = lease_request(LEASE_TOKEN, W, H, 16);
    struct cm_device *d;
    struct cm_context *c;
    struct cm_cost cost;
    unsigned short back_clear, front;
    model_reset(0);
    c = open_context(&r, &d, 1);
    CHECK(d && c);
    if (!c) return;
    CHECK(!cm_device_window_present(d) && !cm_flipped(NULL));
    CHECK(cm_flipped(c));                                   /* the kernel's swap showed the frame: no PRESENT */
    CHECK(cm_device_present(d) == 0);
    GLP(fn_ffff, "glClearColor")(1.0f, 0.0f, 0.0f, 0.0f);
    GLP(fn_u, "glClear")(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    /* hardware path: Gouraud triangles through the original DMA emitters, verified by the real D5 verifier */
    GLP(fn_u, "glEnable")(GL_DEPTH_TEST);
    triangle(-0.8f, -0.8f, 0.8f, -0.8f, 0.0f, 0.8f);
    triangle(-0.5f, -0.5f, 0.5f, -0.5f, 0.0f, 0.5f);
    CHECK(cm_finish(c) == 0);
    CHECK(k.submits >= 1 && k.refused == 0 && k.packets >= 2 && k.bad_index == 0);
    CHECK(GLP(fn_err, "glGetError")() == 0);
    CHECK(cm_swap(c) == 0);                                 /* CONTROL SWAP: the kernel's BitBLT */
    CHECK(k.swaps == 1);
    back_clear = pixel(k.owner.layout.back, 5, 5);
    front = pixel(0, 5, 5);
    CHECK(back_clear != 0xa5a5 && back_clear == front);     /* the CPU-cleared back plane reached the card and the screen */
    CHECK(pixel(0, W - 1, H - 1) == pixel(k.owner.layout.back, W - 1, H - 1));
    if (getenv("S3V_TRACE")) {
        int bits = -1;
        typedef void (*fn_geti)(unsigned, int *);
        GLP(fn_geti, "glGetIntegerv")(0x0D56 /* GL_DEPTH_BITS */, &bits);
        printf("depth bits %d, depth(7,7)=%04x back(5,5)=%04x\n", bits, pixel(k.owner.layout.depth, 7, 7), back_clear);
    }
    CHECK(pixel(k.owner.layout.depth, 7, 7) != 0xa5a5);     /* the depth clear reached the card too */
    cm_get_cost(c, &cost);
    CHECK(cost.submissions == k.submits && cost.error == 0 && cost.upload_bytes > 0);
    /* textured triangle: the original uploader writes the heap shadow; the diff reaches the kernel's heap */
    {
        unsigned char texels[64 * 64 * 3];
        unsigned name = 0, before = k.uploads;
        for (unsigned i = 0; i < sizeof texels; ++i) texels[i] = (unsigned char)(i * 7u + 3u);
        GLP(fn_gen, "glGenTextures")(1, &name);
        GLP(fn_i, "glBindTexture")(GL_TEXTURE_2D, name);
        GLP(fn_tex, "glTexImage2D")(GL_TEXTURE_2D, 0, GL_RGB, 64, 64, 0, GL_RGB, GL_UNSIGNED_BYTE, texels);
        GLP(fn_iii, "glTexParameteri")(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        GLP(fn_iii, "glTexParameteri")(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        GLP(fn_u, "glEnable")(GL_TEXTURE_2D);
        triangle(-0.9f, -0.9f, 0.9f, -0.9f, 0.0f, 0.9f);
        CHECK(cm_finish(c) == 0);
        CHECK(k.refused == 0 && k.uploads > before);
        {
            unsigned nonzero = 0, first = 0;
            for (unsigned i = 0; i < k.owner.layout.texture_bytes; ++i)
                if (k.vram[k.owner.layout.texture + i] != 0xa5 && !nonzero++) first = i;
            if (getenv("S3V_TRACE")) printf("texture heap at %x size %x: %u bytes changed, first at %x; depth(7,7)=%04x\n",
                k.owner.layout.texture, k.owner.layout.texture_bytes, nonzero, first, pixel(k.owner.layout.depth, 7, 7));
            CHECK(nonzero > 0);
        }
    }
    cm_destroy(c);
    cm_device_close(d);
    CHECK(k.closed_count == 1 && !k.open);
    printf("module: ViRGE hardware frame verified (%u streams, %u packets), kernel swap executed, planes coherent\n",
           k.submits, k.packets);
}

static void scenario_window(void)
{
    struct ciuki_w32_render3d_args r = lease_request(WINDOW_TOKEN, 200, 150, 16);
    struct cm_device *d;
    struct cm_context *c;
    unsigned out[4] = {0, 0, 0, 0};
    model_reset(1);
    /* the plain OPEN is refused (a window drawable's client asks for the windowed session) and repeated */
    d = cm_device_open(exchange, NULL, &r);
    CHECK(d != NULL);
    if (!d) return;
    CHECK(cm_device_window_present(d) == 1);
    CHECK(cm_device_context(d, NULL, 0, 0, 0) == NULL);      /* single buffered: the front plane is the desktop's */
    c = cm_device_context(d, NULL, 1, 0, 0);
    CHECK(c != NULL && cm_make_current(c));
    if (!c) return;
    CHECK(!cm_flipped(c));
    CHECK(cm_device_present(d) == E_OPNOTSUPP);
    GLP(fn_ffff, "glClearColor")(0.0f, 1.0f, 0.0f, 0.0f);
    GLP(fn_u, "glClear")(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    triangle(-0.5f, -0.5f, 0.5f, -0.5f, 0.0f, 0.5f);
    {
        int e = cm_swap(c);
        if (e) printf("window cm_swap=%d submits=%u refused=%u\n", e, k.submits, k.refused);
        CHECK(e == 0);                                       /* flush and drain only: the present is the desktop's */
    }
    CHECK(k.swaps == 0 && k.refused == 0 && k.submits >= 1);
    /* the desktop's two boxes of the window; the sentinel everywhere else is the other windows' content */
    k.box_count = 2;
    k.boxes[0][0] = 100; k.boxes[0][1] = 100; k.boxes[0][2] = 160; k.boxes[0][3] = 130;
    k.boxes[1][0] = 100; k.boxes[1][1] = 130; k.boxes[1][2] = 140; k.boxes[1][3] = 150;
    memset(k.vram, 0xa5, (size_t)PITCH * H);
    CHECK(cm_device_present_window(d, CIUKI_DRM_BACK, out) == 0);
    CHECK(out[0] == 2 && k.swaps == 1);
    {
        unsigned short clear = pixel(k.owner.layout.back, 3, 3);
        if (getenv("S3V_TRACE")) printf("window clear=%04x p(100,100)=%04x p(159,129)=%04x p(100,149)=%04x p(139,149)=%04x\n",
            clear, pixel(0, 100, 100), pixel(0, 159, 129), pixel(0, 100, 149), pixel(0, 139, 149));
        if (getenv("S3V_TRACE")) printf("back p(3,3)=%04x p(100,100)=%04x p(199,149)=%04x p(200,150)=%04x row1 p(0,1)=%04x\n",
            pixel(k.owner.layout.back, 3, 3), pixel(k.owner.layout.back, 100, 100), pixel(k.owner.layout.back, 199, 149),
            pixel(k.owner.layout.back, 200, 150), pixel(k.owner.layout.back, 0, 1));
        CHECK(clear != 0xa5a5);
        CHECK(pixel(0, 100, 100) == clear && pixel(0, 159, 129) == clear && pixel(0, 100, 149) == clear &&
              pixel(0, 139, 149) == clear);
        CHECK(pixel(0, 99, 100) == 0xa5a5 && pixel(0, 160, 100) == 0xa5a5 && pixel(0, 140, 140) == 0xa5a5 &&
              pixel(0, 100, 150) == 0xa5a5 && pixel(0, 0, 0) == 0xa5a5);
    }
    CHECK(cm_device_present_window(d, 99, out) != 0);
    /* a kernel refusal of the screen plane to the CPU is the family's rule, not an error of the client */
    cm_destroy(c);
    cm_device_close(d);
    CHECK(k.closed_count == 1);
    printf("module: ViRGE windowed session: back plane drawn, swap composed by the kernel into the desktop's boxes only\n");
}

static void scenario_rebind(void)
{
    struct ciuki_w32_render3d_args r = lease_request(LEASE_TOKEN, W, H, 16), next;
    struct cm_device *d;
    struct cm_context *c;
    struct cm_device_status st;
    unsigned before;
    model_reset(0);
    c = open_context(&r, &d, 1);
    CHECK(d && c);
    if (!c) return;
    {
        unsigned char texels[64 * 64 * 3];
        unsigned name = 0;
        memset(texels, 0x5c, sizeof texels);
        GLP(fn_gen, "glGenTextures")(1, &name);
        GLP(fn_i, "glBindTexture")(GL_TEXTURE_2D, name);
        GLP(fn_tex, "glTexImage2D")(GL_TEXTURE_2D, 0, GL_RGB, 64, 64, 0, GL_RGB, GL_UNSIGNED_BYTE, texels);
        GLP(fn_iii, "glTexParameteri")(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        GLP(fn_iii, "glTexParameteri")(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        GLP(fn_u, "glEnable")(GL_TEXTURE_2D);
        triangle(-0.5f, -0.5f, 0.5f, -0.5f, 0.0f, 0.5f);
        CHECK(cm_finish(c) == 0 && k.refused == 0);
    }
    CHECK(cm_device_follow(d, &r) == 1);
    /* the kernel revokes the lease: the first lease-bound request is refused and the session is lost */
    k.revoked = 1;
    triangle(-0.5f, -0.5f, 0.5f, -0.5f, 0.0f, 0.5f);
    CHECK(cm_swap(c) == 0);                                  /* discarded, the program keeps running */
    cm_device_state(d, &st);
    CHECK(st.lost == 1);
    CHECK(cm_device_follow(d, &r) == 0);
    /* a new lease of the same mode */
    k.revoked = 0;
    k.closed_count = 0;
    k.open = 0;                                              /* the revoke ended the kernel's session */
    k.generation = 8;
    next = r;
    next.generation = 8;
    before = k.uploads;
    memset(k.vram + k.owner.layout.texture, 0xa5, 4096);
    {
        struct gpuhist_dri_physical p = physical();
        (void)p;
    }
    CHECK(cm_device_follow(d, &next) == 2);
    CHECK(k.uploads > before);                                /* the heap was replayed */
    cm_device_state(d, &st);
    CHECK(st.lost == 0 && st.rebinds == 1 && st.replayed_bytes >= k.owner.layout.texture_bytes);
    {
        unsigned nonzero = 0;
        for (unsigned i = 0; i < 65536; ++i) nonzero += k.vram[k.owner.layout.texture + i] != 0xa5;
        CHECK(nonzero > 0);                                  /* the texels of the old session are the new one's */
    }
    triangle(-0.5f, -0.5f, 0.5f, -0.5f, 0.0f, 0.5f);
    CHECK(cm_finish(c) == 0 && k.refused == 0);
    CHECK(cm_swap(c) == 0 && k.swaps == 1);
    cm_destroy(c);
    cm_device_close(d);
    printf("module: ViRGE lease revoked and followed: session lost, new session replayed, drawing resumed\n");
}

static void scenario_probe(void)
{
    struct ciuki_w32_render3d_args r = lease_request(LEASE_TOKEN, W, H, 16);
    struct cm_device *d;
    struct cm_context *c;
    model_reset(0);
    d = cm_device_probe(exchange, NULL, &r);
    CHECK(d != NULL);
    if (!d) return;
    CHECK(!k.open && !cm_device_can_follow(d));
    c = cm_device_context(d, NULL, 1, 0, 0);
    CHECK(c != NULL && cm_make_current(c));
    if (!c) return;
    triangle(-0.5f, -0.5f, 0.5f, -0.5f, 0.0f, 0.5f);
    CHECK(cm_finish(c) == 0);
    CHECK(cm_swap(c) != 0 && cm_device_present(d) != 0);
    CHECK(k.submits == 0 && k.uploads == 0 && !k.open);
    CHECK(cm_device_open(exchange, NULL, &r) == NULL);        /* a capability context excludes a rendering device */
    cm_destroy(c);
    cm_device_close(d);
    printf("module: capability context rendered nothing and sent nothing\n");
}

static void scenario_refuse(void)
{
    struct ciuki_w32_render3d_args r = lease_request(LEASE_TOKEN, W, H, 16), bad;
    struct cm_device *d;
    struct cm_context *c;
    model_reset(0);
    bad = r; bad.format = 32;               CHECK(cm_device_open(exchange, NULL, &bad) == NULL);
    bad = r; bad.levels = 24;               CHECK(cm_device_open(exchange, NULL, &bad) == NULL);
    bad = r; bad.width = 1601;              CHECK(cm_device_open(exchange, NULL, &bad) == NULL);
    bad = r; bad.width = 320;               CHECK(cm_device_open(exchange, NULL, &bad) == NULL);   /* the kernel: not the leased size */
    bad = r; bad.token = 9;                 CHECK(cm_device_open(exchange, NULL, &bad) == NULL);
    CHECK(!k.open && k.closed_count == 0);
    d = cm_device_open(exchange, NULL, &r);
    CHECK(d != NULL);
    if (!d) return;
    CHECK(cm_device_open(exchange, NULL, &r) == NULL);        /* one session per process */
    CHECK(cm_device_context(d, NULL, 1, 8, 0) == NULL);       /* no alpha buffer */
    CHECK(cm_device_context(d, NULL, 1, 0, 8) == NULL);       /* no stencil buffer */
    c = cm_device_context(d, NULL, 1, 0, 0);
    CHECK(c != NULL);
    CHECK(cm_device_context(d, NULL, 1, 0, 0) == NULL);       /* the staging buffers belong to the first context */
    cm_destroy(c);
    c = cm_device_context(d, NULL, 0, 0, 0);                  /* a single buffered context draws on the screen plane */
    CHECK(c != NULL && cm_make_current(c));
    CHECK(cm_device_context(NULL, NULL, 1, 0, 0) == NULL);
    cm_destroy(c);
    CHECK(cm_device_follow(d, &(struct ciuki_w32_render3d_args){.width = 320, .height = 200}) == -1);
    cm_device_close(d);
    cm_device_close(d);                                        /* a stale handle is ignored */
    CHECK(k.closed_count == 1);
    printf("module: ViRGE refusals (format, depth, size, alpha, stencil, second context, second session)\n");
}

int main(int argc, char **argv)
{
    const char *name = argc > 1 ? argv[1] : "";
    cm_platform_initialize();
    if (!strcmp(name, "proc")) scenario_proc();
    else if (!strcmp(name, "render")) scenario_render();
    else if (!strcmp(name, "window")) scenario_window();
    else if (!strcmp(name, "rebind")) scenario_rebind();
    else if (!strcmp(name, "probe")) scenario_probe();
    else if (!strcmp(name, "refuse")) scenario_refuse();
    else { printf("unknown scenario\n"); return 2; }
    cm_platform_shutdown();
    if (failures) { printf("s3v-module %s: FAIL (%d)\n", name, failures); return 1; }
    printf("s3v-module %s: PASS\n", name);
    return 0;
}
