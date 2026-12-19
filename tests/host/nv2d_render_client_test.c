/* SPDX-License-Identifier: MIT
 * fx-gpunv render minor: render-node DRM clients of the NV04-NV2x family,
 * end to end. The shared device adapter (sdk/mesa/device.c cm_device_probe,
 * fx-drmrender render_open) and the complete Mesa 7.11.2 nouveau_vieux
 * driver with libdrm 2.4.33 -> the copied transport (drm_transport_model.h)
 * -> the production drm.c render-client table -> DRM driver 10 of the nv2d
 * owner (nv2d/mesa_owner.c open_render) -> a render file of the Linux v3.3
 * nouveau port (nv2d/mesa/device.c nv_mesa_render_open), on the native
 * display device the owner retains, on the RIVA TNT (NV04) and GeForce3
 * (NV20) models of nouveau_gpu_model.h. Per chip:
 *  - the capability (probe) screen alone: the original screen and context
 *    code on the render client, the chip's renderer string and limits, no
 *    request refused, no DRI2 name, swap or present, the file released;
 *  - beside the lease holder (a borrowed drawable client): the probe screen
 *    and a second, raw render client; the Linux v6.1.100 render permission
 *    on every request kind (drm_ioctl_permit with the DRM_RENDER_ALLOW
 *    flags of nouveau_drm.c nouveau_ioctls[] and drm_ioctl.c drm_ioctls[]);
 *    the render file's channel and work stay out of the lease holder's
 *    admission evidence, which still passes with that channel open; the
 *    lease holder swaps and presents; every present kind of a render client
 *    answers EACCES;
 *  - process exit (drm_reap) and the service close (drm_close_service)
 *    release render files; nv_mesa_destroy waits for them;
 *  - no retained device: EOPNOTSUPP without render_device, ENODEV while
 *    none is published; the probe then stays refused.
 * --hang N: a render file whose channel hangs at its close keeps the file
 * with the lost device (-EIO), quarantines the service and the instance. */
#define USE_MGL_NAMESPACE 1
#define GL_GLEXT_PROTOTYPES
#include <GL/gl.h>
#include <GL/glext.h>
#undef NDEBUG
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ciuki_mesa.h"
#include "sdk/mesa/device.h"
#include <sys/mman.h>
#include "nouveau_gpu_model.h"
#include "nv_mesa.h"
#include "sdk/mesa/drivers/nouveau/wire.h"
#include "drm.h"   /* struct drm_gem_flink/drm_gem_open */
#include "src/kernel/drivers/video/nv2d/mesa_owner.h"
#include "src/kernel/drivers/video/drm/drm.h"
#include "src/kernel/drivers/video/render3d.h"
#include <ciuki/fbdev.h>
#include "tests/host/drm_transport_model.h"

#define PID 10u
#define GENERATION 12u
#define LEASE_TOKEN 11u

static struct nvgm gpu;
static long live_allocs;
static void *t_alloc(void *c, size_t n) { (void)c; void *p = malloc(n); if (p) live_allocs++; return p; }
static void t_free(void *c, void *p) { (void)c; if (p) { live_allocs--; free(p); } }
/* The native display's output probe, as tests/host/mesa_nouveau_kernel_test.c
 * --native: the VGA input status toggles its retrace bit, and the DAC load
 * sense (nv04_dac.c nv17_dac_sample_load / nv04_dac_detect) sees a monitor. */
static unsigned hsync_samples;
static uint32_t t_read(void *c, uint32_t o)
{
    (void)c;
    if (o == 0x6013da) return ++hsync_samples & 1u;
    if (o == 0x680608 || o == 0x682608 || o == 0x680670) return nvgm_read(&gpu, o) | (1u << 28);
    return nvgm_read(&gpu, o);
}
static void t_write(void *c, uint32_t o, uint32_t v) { (void)c; nvgm_write(&gpu, o, v); }
static uint8_t t_read8(void *c, uint32_t o)
{
    (void)c;
    if (o == 0x6013da || o == 0x6013ba) return ++hsync_samples & 1u;
    if (o == 0x6013c2) return 0x10;
    return nvgm_read8(&gpu, o);
}
static void t_write8(void *c, uint32_t o, uint8_t v) { (void)c; nvgm_write8(&gpu, o, v); }
static uint64_t t_now(void *c) { (void)c; return gpu.now_ns; }
static void t_delay(void *c, unsigned us) { (void)c; gpu.now_ns += (uint64_t)us * 1000u; }
static void *t_dma_alloc(void *c, uint32_t *bus) { (void)c; return nvgm_page_alloc(&gpu, bus); }
static void t_dma_free(void *c, void *p, uint32_t bus) { (void)c; nvgm_page_free(&gpu, p, bus); }
static void t_step(void *c) { (void)c; gpu.now_ns += 1000; nvgm_pump(&gpu); }
static int master;
static int t_master(void *c, int enabled) { (void)c; master = enabled; return 0; }
static void *t_cpu_reserve(void *ctx, uint32_t bytes) { (void)ctx; return nvgm_cpu_reserve(&gpu, bytes); }
static int t_cpu_bind(void *ctx, void *view, const uint32_t *frames, uint32_t count, int iomem)
{ (void)ctx; return nvgm_cpu_bind(&gpu, view, frames, count, iomem); }
static void t_cpu_release(void *ctx, void *view, uint32_t bytes) { (void)ctx; nvgm_cpu_release(&gpu, view, bytes); }
static const struct nv_mesa_io io = {
    .cpu_reserve = t_cpu_reserve, .cpu_bind = t_cpu_bind, .cpu_release = t_cpu_release,
    .alloc = t_alloc, .free = t_free, .read = t_read, .write = t_write, .read8 = t_read8, .write8 = t_write8,
    .now_ns = t_now, .delay_us = t_delay, .dma_alloc = t_dma_alloc, .dma_free = t_dma_free, .step = t_step,
    .bus_master = t_master,
};

/* The owner as nv2d/mesa_platform.c sets it up on a native display: OPEN
 * borrows the retained device, a render client opens its file on it. */
static struct {
    struct nv_mesa *nv;
    int published;
    unsigned begins, borrows, returns, render_devices;
} native;
static int begin(void *ctx, struct nv_mesa_config *c) { (void)ctx; (void)c; native.begins++; return -EOPNOTSUPP; }
static int end(void *ctx, int lost) { (void)ctx; (void)lost; assert(!"no hand-over on a native device"); return 0; }
static int borrow(void *ctx, struct nv_mesa_config *c, struct nv_mesa **out)
{
    (void)ctx;
    if (!native.published) return -ENODEV;
    int e = nv_mesa_drawable_acquire(native.nv, c);
    if (!e) { *out = native.nv; native.borrows++; }
    return e;
}
static int return_device(void *ctx, struct nv_mesa *nv)
{
    (void)ctx;
    assert(nv == native.nv);
    native.returns++;
    return nv_mesa_drawable_release(nv);
}
static int render_device(void *ctx, struct nv_mesa **out)
{
    (void)ctx;
    native.render_devices++;
    if (!native.published) return -ENODEV;
    *out = native.nv;
    return 0;
}
static struct nv_mesa_owner owner;
static bool qualified(void *ctx, uint32_t generation) { (void)ctx; return generation == GENERATION; }
static void *host_alloc(void *ctx, size_t n) { (void)ctx; return calloc(1, n); }
static void host_free(void *ctx, void *p) { (void)ctx; free(p); }
static const struct render3d_backend backend = {.drm = &nv_mesa_drm_driver, .qualified = qualified};
static struct render3d_service *service;
static struct fb_device fb;

/* The transport: a lease holder's request under its lease; a render
 * client's under the render node's device permission (render3d_transport.c
 * drm_live, display_render_drm_live), i.e. verified for this live process. */
static unsigned refused, swaps, names, controls;
static int exchange(void *opaque, struct ciuki_w32_render3d_args *a, void *data)
{
    (void)opaque;
    bool render = a->token == CIUKI_DRM_RENDER_TOKEN;
    bool lease = render || (a->token == LEASE_TOKEN && a->generation == GENERATION);
    if (a->kind == CIUKI_DRM_CONTROL || a->kind == CIUKI_DRM_CONTROL_REF) {
        controls++;
        if (a->resource == CM_NOUVEAU_SWAP) swaps++;
        if (a->resource == CM_NOUVEAU_GEM_FLINK || a->resource == CM_NOUVEAU_GEM_OPEN) names += render;
    }
    int e = drm_model_dispatch(service, PID, a, data, &fb, lease);
    if (e) {
        refused++;
        fprintf(stderr, "DRM kind=%u token=%#x command=%#x error=%d\n", a->kind, a->token, a->resource, e);
    }
    return e;
}

/* A render client of this process opened and driven with raw requests, as
 * a Linux process's ioctls on its /dev/dri/renderD128 file. */
struct raw { struct ciuki_w32_render3d_args a; struct ciuki_drm_info info; };
static int raw_open(struct raw *r, uint32_t w, uint32_t h)
{
    memset(r, 0, sizeof(*r));
    r->a = (struct ciuki_w32_render3d_args){.header = {1, sizeof(r->a), W32_RENDER3D, 0}, .action = CIUKI_R3D_DRM,
        .kind = CIUKI_DRM_OPEN, .token = CIUKI_DRM_RENDER_TOKEN, .generation = GENERATION, .width = w, .height = h,
        .format = 32, .levels = 24, .bytes = sizeof(r->info)};
    return drm_model_dispatch(service, PID, &r->a, &r->info, &fb, true);
}
static int raw_kind(struct raw *r, uint32_t kind, void *data, uint32_t bytes)
{
    struct ciuki_w32_render3d_args a = r->a;
    a.kind = kind; a.resource = 0; a.bytes = bytes; a.width = a.height = a.format = a.levels = 0;
    return drm_model_dispatch(service, PID, &a, data, &fb, true);
}
static int raw_control(struct raw *r, uint32_t command, void *payload, uint32_t bytes)
{
    struct { struct cm_nouveau_wire w; uint8_t data[2048]; } m;
    assert(bytes <= sizeof(m.data));
    m.w = (struct cm_nouveau_wire){CM_NOUVEAU_WIRE_VERSION, command, bytes, 0};
    memcpy(m.data, payload, bytes);
    struct ciuki_w32_render3d_args a = r->a;
    a.kind = CIUKI_DRM_CONTROL; a.resource = command; a.bytes = (uint32_t)sizeof(m.w) + bytes;
    a.width = a.height = a.format = a.levels = 0;   /* as sdk/mesa/drivers/nouveau/wire.c */
    int e = drm_model_dispatch(service, PID, &a, &m, &fb, true);
    memcpy(payload, m.data, bytes);
    return e;
}
static int raw_close(struct raw *r) { return raw_kind(r, CIUKI_DRM_CLOSE, NULL, 0); }

static unsigned port_channels(void)
{
    struct nv_mesa_stats st;
    nv_mesa_get_stats(native.nv, &st);
    return st.channels;
}
static uint64_t port_refused(void)
{
    struct nv_mesa_stats st;
    nv_mesa_get_stats(native.nv, &st);
    return st.refused;
}

struct chip { uint32_t chipset, device; const char *name; GLint texture_size, units; };
/* nv04_context.c 191-194 (11 levels: 1024, 2 units); nv20_context.c 459-461
 * (4 units, Mesa's MAX_TEXTURE_LEVELS 15: 16384), as tests/host/mesa_nouveau_test.c. */
static const struct chip chips[] = {
    {0x04, 0x0020, "RIVA TNT (NV04)", 1024, 2},
    {0x20, 0x0200, "GeForce3 (NV20)", 16384, 4},
};

static void *cookie;
static struct nv_mesa_scanout scanout;
static void device_up(const struct chip *chip)
{
    const uint32_t vram = chip->chipset < 0x10 ? 16u << 20 : 32u << 20;
    nvgm_init(&gpu, chip->chipset, chip->device, vram);
    cookie = mmap(NULL, 16u << 20, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    assert(cookie != MAP_FAILED);
    /* The native display's device (mesa_platform.c native_begin): display only, then its KMS scanout. */
    struct nv_mesa_config cfg = {.pci_device = (uint16_t)chip->device, .bar0 = 0xd0000000u, .bar1 = NVGM_BAR1,
        .bar1_bytes = vram, .vram_bytes = vram, .irq = 11, .mmio_cookie = (uintptr_t)cookie,
        .heap = gpu.vram + (2u << 20), .heap_first = 2u << 20, .heap_bytes = vram - (3u << 20),
        .ram_budget = 32u << 20, .width = 640, .height = 480, .cpp = 4, .zcpp = 4, .scanout_pitch = 2560,
        .display_only = 1};
    memset(&native, 0, sizeof(native));
    int e = nv_mesa_create(&io, &cfg, &native.nv);
    if (e) { fprintf(stderr, "%s: create %d\n", chip->name, e); abort(); }
    e = nv_mesa_kms_set(native.nv, 0, 640, 480, 4, &scanout);
    if (e) { fprintf(stderr, "%s: kms_set %d\n", chip->name, e); abort(); }
    assert(!nv_mesa_kms_cpu(native.nv, 0, &scanout));
    native.published = 1;
    owner = (struct nv_mesa_owner){.io = &io, .pci_device = (uint16_t)chip->device, .ready = 1,
        .generation = GENERATION, .begin = begin, .end = end, .borrow = borrow, .return_device = return_device,
        .render_device = render_device};
    service = calloc(1, sizeof(*service));
    assert(service);
    service->backend = &backend; service->admission = true; service->generation = GENERATION;
    service->device = &owner; service->host = (struct render3d_host){.alloc = host_alloc, .free = host_free};
    service->heap_first = cfg.heap_first; service->heap_end = cfg.heap_first + cfg.heap_bytes;
    fb = (struct fb_device){.width = 640, .height = 480, .pitch = scanout.pitch, .bpp = 32, .red_size = 8,
        .red_pos = 16, .green_size = 8, .green_pos = 8, .blue_size = 8, .present = true, .generation = GENERATION};
}
static void device_down(void)
{
    assert(!drm_clients_open(service));
    free(service);
    service = NULL;
    assert(!nv_mesa_kms_cpu(native.nv, 1, &scanout) && !nv_mesa_kms_restore(native.nv));
    assert(!nv_mesa_destroy(native.nv));
    assert(!live_allocs && !gpu.pages_live && !master);
    munmap(cookie, 16u << 20);
    nvgm_free(&gpu);
}

static const struct ciuki_w32_render3d_args probe_request = {.header = {1, sizeof(struct ciuki_w32_render3d_args),
    W32_RENDER3D, 0}, .action = CIUKI_R3D_DRM, .width = 64, .height = 48, .format = 32, .levels = 24};

/* The capability screen (opengl32 mesa.c's capability context): its
 * renderer and limits through the original context code. */
static void probe_screen(const struct chip *chip, struct cm_device **out_device, struct cm_context **out_ctx)
{
    unsigned refused0 = refused, swaps0 = swaps, names0 = names, render0 = drm_render_count(service);
    struct cm_device *device = cm_device_probe(exchange, NULL, &probe_request);
    assert(device && drm_render_count(service) == render0 + 1);
    struct cm_context *ctx = cm_device_context(device, NULL, 1, 8, 8);
    if (!ctx) { fprintf(stderr, "%s: capability screen refused (%u refusals)\n", chip->name, refused - refused0); abort(); }
    char renderer[128], expect[16];
    snprintf(renderer, sizeof(renderer), "%s", (const char *)glGetString(GL_RENDERER));
    snprintf(expect, sizeof(expect), "Mesa DRI nv%02X", chip->chipset);
    const char *vendor = (const char *)glGetString(GL_VENDOR);
    GLint texture = 0, units = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &texture);
    glGetIntegerv(GL_MAX_TEXTURE_UNITS, &units);
    if (glGetError() != GL_NO_ERROR || strncmp(renderer, expect, strlen(expect)) || !vendor || strcmp(vendor, "Nouveau") ||
        texture != chip->texture_size || units != chip->units || refused != refused0 || swaps != swaps0 || names != names0) {
        fprintf(stderr, "%s capability screen: \"%s\" / \"%s\", texture %d units %d, %u refused, %u swaps, %u names\n",
                chip->name, renderer, vendor ? vendor : "-", texture, units, refused - refused0, swaps - swaps0,
                names - names0);
        abort();
    }
    printf("%s capability screen on a render client: %s / %s, max texture %d, %d units, no refusal, name, swap or "
           "present PASS\n", chip->name, renderer, vendor, texture, units);
    *out_device = device;
    *out_ctx = ctx;
}
static void probe_close(struct cm_device *device, struct cm_context *ctx)
{
    unsigned render0 = drm_render_count(service);
    cm_destroy(ctx);
    cm_device_close(device);
    assert(drm_render_count(service) == render0 - 1);
}

/* An empty submission (the suffix only), as libdrm's flush of an empty
 * ring: counted as a push buffer by the port. */
static uint32_t pushed[2];
static void raw_push(struct raw *r, int channel, uint32_t push, uint32_t *suffix)
{
    uint32_t words[2] = {suffix[0], suffix[1]};
    pushed[0] = words[0]; pushed[1] = words[1];
    struct { struct cm_nouveau_bo_range r; uint32_t words[2]; } w = {{push, 0, sizeof(words), 0}, {words[0], words[1]}};
    assert(!raw_control(r, CM_NOUVEAU_BO_WRITE, &w, sizeof(w)));
    struct {
        struct drm_nouveau_gem_pushbuf req;
        struct drm_nouveau_gem_pushbuf_bo bo;
        struct drm_nouveau_gem_pushbuf_push push;
    } m = {.req = {.channel = (uint32_t)channel, .nr_buffers = 1, .nr_push = 1},
           .bo = {.handle = push, .read_domains = NOUVEAU_GEM_DOMAIN_VRAM, .valid_domains = NOUVEAU_GEM_DOMAIN_VRAM},
           .push = {.bo_index = 0, .offset = 0, .length = sizeof(words)}};
    assert(!raw_control(r, DRM_NOUVEAU_GEM_PUSHBUF, &m, sizeof(m)));
    suffix[0] = m.req.suffix0; suffix[1] = m.req.suffix1;
    struct drm_nouveau_gem_cpu_prep prep = {.handle = push};
    assert(!raw_control(r, DRM_NOUVEAU_GEM_CPU_PREP, &prep, sizeof(prep)));
}

static bool live_none(uint32_t pid, uint32_t token, uint32_t generation)
{ (void)pid; (void)generation; return token != CIUKI_DRM_RENDER_TOKEN; }
static bool live_all(uint32_t pid, uint32_t token, uint32_t generation) { (void)pid; (void)token; (void)generation; return true; }

static void run(const struct chip *chip)
{
    device_up(chip);
    const unsigned base_channels = port_channels();
    refused = swaps = names = controls = 0;

    /* 1. The capability screen alone: no lease holder, the device the owner retains. */
    struct cm_device *pdev; struct cm_context *pctx;
    probe_screen(chip, &pdev, &pctx);
    assert(!service->drm && !native.borrows && !native.begins && port_channels() > base_channels);
    probe_close(pdev, pctx);
    assert(!drm_clients_open(service) && port_channels() == base_channels);
    printf("%s: render client alone: opened on the retained native device (nothing loaded, borrowed or handed over), "
           "closed with its channels and objects PASS\n", chip->name);

    /* 2. Beside the lease holder. Its OPEN borrows the device (drawable_acquire saves the admission evidence). */
    struct ciuki_w32_render3d_args lease = {.header = {1, sizeof(lease), W32_RENDER3D, 0}, .action = CIUKI_R3D_DRM,
        .token = LEASE_TOKEN, .generation = GENERATION, .width = 160, .height = 120, .format = 32, .levels = 24};
    struct cm_device *primary = cm_device_open(exchange, NULL, &lease);
    assert(primary && service->drm && native.borrows == 1);
    probe_screen(chip, &pdev, &pctx);

    struct raw r;
    assert(!raw_open(&r, 64, 48) && r.a.context && drm_render_count(service) == 2);
    assert(!r.info.front && !r.info.back && !r.info.color_pitch && !r.info.flags && r.info.driver == NV_MESA_DRIVER_ID &&
           r.info.chipset == chip->device && r.info.depth_pitch);
    /* drm_ioctl_permit for a render file, request by request. */
    uint64_t refused0 = port_refused();
    struct drm_nouveau_getparam gp = {.param = NOUVEAU_GETPARAM_CHIPSET_ID};
    assert(!raw_control(&r, DRM_NOUVEAU_GETPARAM, &gp, sizeof(gp)) && gp.value == chip->chipset);
    struct drm_nouveau_setparam sp = {.param = 1};
    assert(raw_control(&r, DRM_NOUVEAU_SETPARAM, &sp, sizeof(sp)) == -EACCES);           /* AUTH|MASTER|ROOT_ONLY */
    struct drm_nouveau_gem_new bo = {.info = {.size = 4096, .domain = NOUVEAU_GEM_DOMAIN_VRAM}};
    assert(!raw_control(&r, DRM_NOUVEAU_GEM_NEW, &bo, sizeof(bo)) && bo.info.handle);
    struct drm_nouveau_gem_info info = {.handle = bo.info.handle};
    assert(!raw_control(&r, DRM_NOUVEAU_GEM_INFO, &info, sizeof(info)) && info.size == 4096);
    struct drm_gem_flink flink = {.handle = bo.info.handle};
    assert(raw_control(&r, CM_NOUVEAU_GEM_FLINK, &flink, sizeof(flink)) == -EACCES && !flink.name);
    struct drm_gem_open open = {.name = CM_NOUVEAU_NAME_FRONT};                           /* the lease holder's front */
    assert(raw_control(&r, CM_NOUVEAU_GEM_OPEN, &open, sizeof(open)) == -EACCES && !open.handle);
    struct cm_nouveau_bo_range range = {0};
    assert(raw_control(&r, CM_NOUVEAU_SWAP, &range, sizeof(range)) == -EACCES);
    int32_t result = 0;
    assert(raw_control(&r, CM_NOUVEAU_ADMISSION, &result, sizeof(result)) == -EACCES);
    assert(port_refused() == refused0 + 5);
    /* The file's own handles only (drm_gem_object_lookup on the render file). */
    struct { struct cm_nouveau_bo_range r; uint32_t v; } io_rec = {{bo.info.handle + 64, 0, 4, 0}, 0};
    assert(raw_control(&r, CM_NOUVEAU_BO_READ, &io_rec, sizeof(io_rec)) == -ENOENT);
    /* Every request kind but CONTROL, CONTROL_REF and CLOSE is the lease holder's. */
    static const uint32_t kinds[] = {CIUKI_DRM_PRESENT, CIUKI_DRM_PRESENT_PLANE, CIUKI_DRM_PRESENT_WINDOW,
        CIUKI_DRM_PRESENT_BOXES, CIUKI_DRM_BUFFERS, CIUKI_DRM_UPLOAD, CIUKI_DRM_READ};
    for (unsigned i = 0; i < sizeof(kinds) / sizeof(kinds[0]); i++) assert(raw_kind(&r, kinds[i], NULL, 0) == -EACCES);
    struct ciuki_drm_wait_vblank vbl = {0};
    assert(raw_kind(&r, CIUKI_DRM_WAIT_VBLANK, &vbl, sizeof(vbl)) == -EACCES);
    struct ciuki_drm_ages ages = {0};
    assert(raw_kind(&r, CIUKI_DRM_AGES, &ages, sizeof(ages)) == -EACCES);
    printf("%s: render file permission: GETPARAM/GEM_NEW/GEM_INFO admitted; SETPARAM, GEM_FLINK, GEM_OPEN of the lease "
           "holder's name, SWAP, ADMISSION refused EACCES; foreign handles absent; present/upload/buffers/vblank/ages "
           "EACCES PASS\n", chip->name);

    /* The render file's channel and work: two submissions and two reads. */
    struct drm_nouveau_channel_alloc ca = {.fb_ctxdma_handle = 0xbeef0201u, .tt_ctxdma_handle = 0xbeef0202u};
    assert(!raw_control(&r, DRM_NOUVEAU_CHANNEL_ALLOC, &ca, sizeof(ca)));
    struct drm_nouveau_gem_pushbuf first = {.channel = (uint32_t)ca.channel};
    assert(!raw_control(&r, DRM_NOUVEAU_GEM_PUSHBUF, &first, sizeof(first)));
    uint32_t suffix[2] = {first.suffix0, first.suffix1};
    struct nv_mesa_stats before, after;
    nv_mesa_get_stats(native.nv, &before);
    raw_push(&r, ca.channel, bo.info.handle, suffix);
    raw_push(&r, ca.channel, bo.info.handle, suffix);
    for (unsigned i = 0; i < 2; i++) {
        struct { struct cm_nouveau_bo_range r; uint32_t v[2]; } back = {{bo.info.handle, 0, 8, 0}, {0, 0}};
        assert(!raw_control(&r, CM_NOUVEAU_BO_READ, &back, sizeof(back)) && back.v[0] == pushed[0] &&
               back.v[1] == pushed[1]);
    }
    nv_mesa_get_stats(native.nv, &after);
    assert(after.pushbufs >= before.pushbufs + 2 && after.bo_reads >= before.bo_reads + 2);
    /* Channel freed: the set matches again, yet the render work is not the
     * lease holder's evidence, so its premature check stays refused. */
    struct drm_nouveau_channel_free cf = {.channel = ca.channel};
    assert(!raw_control(&r, DRM_NOUVEAU_CHANNEL_FREE, &cf, sizeof(cf)));
    struct { struct cm_nouveau_wire w; int32_t result; } premature = {
        {CM_NOUVEAU_WIRE_VERSION, CM_NOUVEAU_ADMISSION, sizeof(int32_t), 0}, 0};
    assert(nv_mesa_wire(native.nv, CM_NOUVEAU_ADMISSION, &premature, sizeof(premature)) == -EINVAL);
    /* A render channel stays open across the lease holder's real bootstrap. */
    ca = (struct drm_nouveau_channel_alloc){.fb_ctxdma_handle = 0xbeef0201u, .tt_ctxdma_handle = 0xbeef0202u};
    assert(!raw_control(&r, DRM_NOUVEAU_CHANNEL_ALLOC, &ca, sizeof(ca)));
    gpu.raster_enabled = 1;
    unsigned refused1 = refused;
    struct cm_context *ctx = cm_device_context(primary, NULL, 1, 8, 8);
    if (!ctx) { fprintf(stderr, "%s: lease holder's bootstrap refused beside a render channel\n", chip->name); abort(); }
    assert(refused == refused1);
    gpu.raster_enabled = 0;
    glViewport(0, 0, 160, 120); glClearColor(.2f, .4f, .6f, 1); glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glBegin(GL_TRIANGLES); glColor3f(1, 0, 0); glVertex2f(-.5f, -.5f); glVertex2f(.5f, -.5f); glVertex2f(0, .5f); glEnd();
    assert(glGetError() == GL_NO_ERROR && !cm_swap(ctx) && swaps == 1);
    assert(!cm_device_present(primary));
    printf("%s: lease holder beside two render clients: render channel and work kept out of its admission evidence "
           "(premature check refused), bootstrap admitted with a render channel open, swap and present PASS\n", chip->name);

    /* Teardown in any order: the lease holder first; the render files stay. */
    cm_destroy(ctx);
    cm_device_close(primary);
    assert(!service->drm && native.returns == 1 && drm_render_count(service) == 2);
    assert(nv_mesa_destroy(native.nv) == -EBUSY);   /* render files close first */
    probe_close(pdev, pctx);
    /* Process exit: drm_reap closes the render client whose process is gone. */
    drm_reap(service, live_all);                     /* live: the family's poll on the first render client */
    assert(drm_render_count(service) == 1);
    drm_reap(service, live_none);
    assert(drm_render_count(service) == 0 && port_channels() == base_channels);
    /* The service close (owner stop, render3d_close) closes every render client. */
    assert(!raw_open(&r, 64, 48) && drm_render_count(service) == 1);
    ca = (struct drm_nouveau_channel_alloc){.fb_ctxdma_handle = 0xbeef0201u, .tt_ctxdma_handle = 0xbeef0202u};
    assert(!raw_control(&r, DRM_NOUVEAU_CHANNEL_ALLOC, &ca, sizeof(ca)));
    assert(!drm_close_service(service) && !drm_clients_open(service) && port_channels() == base_channels);
    assert(raw_control(&r, DRM_NOUVEAU_GETPARAM, &gp, sizeof(gp)) == -EACCES);   /* closed: no such client */
    printf("%s: render files released at CLOSE, at process exit (drm_reap) and at the service close; destroy waits "
           "for them PASS\n", chip->name);

    /* No retained device: no render node. */
    native.published = 0;
    unsigned refused2 = refused;
    assert(raw_open(&r, 64, 48) == -ENODEV && !drm_clients_open(service));
    struct cm_device *none = cm_device_probe(exchange, NULL, &probe_request);
    assert(none && !cm_device_context(none, NULL, 1, 8, 8) && !drm_clients_open(service));
    cm_device_close(none);
    native.published = 1;
    owner.render_device = NULL;
    assert(raw_open(&r, 64, 48) == -EOPNOTSUPP && !drm_clients_open(service));
    owner.render_device = render_device;
    assert(refused == refused2 + 1);   /* the probe's render OPEN (ENODEV); the probe then stays refused */
    printf("%s: no retained device: ENODEV, no render node: EOPNOTSUPP, the capability screen stays refused PASS\n",
           chip->name);
    device_down();
}

/* A render file whose channel hangs at its close. */
static void hang(const struct chip *chip)
{
    device_up(chip);
    struct raw r;
    assert(!raw_open(&r, 64, 48));
    struct drm_nouveau_channel_alloc ca = {.fb_ctxdma_handle = 0xbeef0201u, .tt_ctxdma_handle = 0xbeef0202u};
    assert(!raw_control(&r, DRM_NOUVEAU_CHANNEL_ALLOC, &ca, sizeof(ca)));
    struct drm_nouveau_gem_new bo = {.info = {.size = 4096, .domain = NOUVEAU_GEM_DOMAIN_VRAM}};
    assert(!raw_control(&r, DRM_NOUVEAU_GEM_NEW, &bo, sizeof(bo)));
    struct drm_nouveau_gem_pushbuf first = {.channel = (uint32_t)ca.channel};
    assert(!raw_control(&r, DRM_NOUVEAU_GEM_PUSHBUF, &first, sizeof(first)));
    gpu.hung = 1;
    uint32_t words[2] = {first.suffix0, first.suffix1};
    struct { struct cm_nouveau_bo_range r; uint32_t words[2]; } w = {{bo.info.handle, 0, sizeof(words), 0},
                                                                    {words[0], words[1]}};
    assert(!raw_control(&r, CM_NOUVEAU_BO_WRITE, &w, sizeof(w)));
    struct {
        struct drm_nouveau_gem_pushbuf req;
        struct drm_nouveau_gem_pushbuf_bo bo;
        struct drm_nouveau_gem_pushbuf_push push;
    } m = {.req = {.channel = (uint32_t)ca.channel, .nr_buffers = 1, .nr_push = 1},
           .bo = {.handle = bo.info.handle, .read_domains = NOUVEAU_GEM_DOMAIN_VRAM,
                  .valid_domains = NOUVEAU_GEM_DOMAIN_VRAM},
           .push = {.bo_index = 0, .offset = 0, .length = sizeof(words)}};
    (void)raw_control(&r, DRM_NOUVEAU_GEM_PUSHBUF, &m, sizeof(m));   /* queued; the hang shows at the idle proof */
    int e = raw_close(&r);
    assert(e == -EIO && service->quarantined && drm_render_count(service) == 1);
    assert(nv_mesa_destroy(native.nv) == -EIO && nv_mesa_unload_ready() == -EBUSY && gpu.pages_live && live_allocs);
    printf("%s: a render file whose channel hangs at its close: -EIO, file and device retained, service quarantined "
           "PASS\n", chip->name);
}

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    if (argc == 3 && !strcmp(argv[1], "--hang")) {
        unsigned i = (unsigned)atoi(argv[2]);
        assert(i < sizeof(chips) / sizeof(chips[0]));
        hang(&chips[i]);
        return 0;
    }
    for (unsigned i = 0; i < sizeof(chips) / sizeof(chips[0]); i++) run(&chips[i]);
    puts("nv2d render minor: capability screens and render files on NV04 and NV20 through drm.c, nv2d/mesa_owner.c "
         "and the Linux v3.3 nouveau port PASS");
    return 0;
}
