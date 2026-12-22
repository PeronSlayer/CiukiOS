/* SPDX-License-Identifier: MIT
 * fx-i740win: the kernel side of the Intel740 WGL host test (tests/host/i740_wgl_test.c). The REAL DRM frontend
 * (src/kernel/drivers/video/i740/i740_3d_drm.c) behind the REAL dispatcher (drm/drm.c) and render3d.c, over the REAL
 * session core (i740_3d_owner.c, i740_3d_verify.c, i740_3d_exec.c). The display owner's platform glue (owner.c, whose
 * own window present runs on the XFree86 DDX register model in tests/host/i740_window_present_test.c) is modelled here
 * as tests/host/win32/d3d9/mesa_i740_boundary.c models it: the scanout at local offset 0 of a 640x480 RGB565 desktop,
 * the DDX's offscreen end and cursor page after it, the AGP range in RAM, the kernel's batch buffers handed by the
 * low-priority FIFO kick to a batch engine that runs the 3D chip model (tests/host/i740_3d_model.h), whose 2D copies
 * may write the screen (model_screen). The transport routes each request as src/kernel/core/render3d_transport.c
 * does: QUERY to drm_dispatch, a window drawable's requests through core/display_drawable.c's rules (drm_dispatch
 * with the drawable's authority; PRESENT_WINDOW with the drawable's placed boxes; the lease's presents refused), the
 * lease's through drm_dispatch_lease. CONTROL records are copied as the transport copies them. */
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/fbdev.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "src/kernel/drivers/video/render3d.h"
#include "src/kernel/drivers/video/drm/drm.h"
#include "src/kernel/drivers/video/i740/gl3d.h"
#include "src/kernel/drivers/video/i740/i740_3d_drm.h"
#include "tests/host/i740_3d_model.h"
#include "tests/host/i740_wgl_kernel.h"

#define W I740_WGL_SCREEN_W
#define H I740_WGL_SCREEN_H
#define GEN I740_WGL_GENERATION
#define PID 10u
#define LOCAL_BYTES (8u << 20)
#define SCREEN_END ((((W * 2u * H) + 4095u) & ~4095u) + 4096u)   /* the DDX's offscreen end: the cursor page */
#define AGP_BUS 0x40000000u
#define AGP_BYTES (4u << 20)
#define BATCH_BUS 0x00800000u

static struct {
    uint8_t *local, *agp;
    uint32_t *batch;
    struct i740_3d_owner owner;
    struct i740_model chip;
    struct i740_3d_client client;
    const struct i740_3d_client *scope;
    int marker, in_section, lost;
    unsigned pause_kind;   /* fx-chromefin part 16 */
    uint32_t kick[2];
    unsigned fifo_words;
    uint32_t words[I740_3D_MAX_DWORDS + 64u];
    uint64_t clock;
    struct render3d_service svc;
    struct { unsigned width, height; int32_t x, y; int32_t boxes[I740_WGL_MAX_BOXES][4]; unsigned count; } window;
    struct i740_wgl_counters n;
} g;
static const struct i740_3d_screen screen = {.offset = 0, .pitch = W * 2u, .width = W, .height = H};

/* ---- the chip: low-priority FIFO kick, batch chain, fence, 3D chip model ---- */
static void batch_engine(uint32_t head, uint32_t bus)
{
    uint32_t q = (head & 0xffffu) + 1u;
    unsigned n = 0;
    g.n.batches++;
    for (unsigned hop = 0; hop <= I740_3D_BUFFERS; ++hop) {
        if (bus < BATCH_BUS || (bus & 7u) || bus - BATCH_BUS + q * 8u > I740_3D_BATCH_BYTES) { g.n.batch_errors++; return; }
        const uint32_t *b = g.batch + (bus - BATCH_BUS) / 4u;
        unsigned len = q * 2u, at = 0;
        uint32_t next = 0;
        while (at < len) {
            unsigned k = i740_3d_insn_dwords(b + at, len - at);
            if (!k) { g.n.batch_errors++; return; }
            if (b[at] >> 16 == I740_3D_BATCH >> 16) {
                if (at + 2u != len || (at & 1u)) { g.n.batch_errors++; return; }
                q = (b[at] & 0xffffu) + 1u; next = b[at + 1];
            } else if (b[at] == I740_3D_STORE) {
                if (model_run(&g.chip, g.words, n)) g.n.batch_errors++;
                n = 0;
                if (b[at + 1] != BATCH_BUS + I740_3D_BATCH_BYTES) { g.n.batch_errors++; return; }
                g.batch[I740_3D_BATCH_BYTES / 4u] = b[at + 2];
            } else if (b[at] != I740_3D_NOP) {
                if (n + k > sizeof(g.words) / sizeof(*g.words)) { g.n.batch_errors++; return; }
                memcpy(g.words + n, b + at, k * 4u); n += k;
            }
            at += k;
        }
        if (!next) break;
        bus = next;
    }
    if (n) g.n.batch_errors++;
}
static uint8_t chip_read8(void *c, uint32_t at) { (void)c; assert(at == I740_3D_LP_FIFO_COUNT); return 0; }
static void chip_write32(void *c, uint32_t at, uint32_t v)
{
    (void)c; assert(at == I740_3D_LP_FIFO && g.in_section);
    g.kick[g.fifo_words++ & 1u] = v;
    if (!(g.fifo_words & 1u)) batch_engine(g.kick[0], g.kick[1]);
}
static uint64_t chip_now(void *c) { (void)c; return g.clock += 10; }
static int chip_idle(void *c) { (void)c; return 0; }
static void chip_publish(void *c) { (void)c; }
static uint32_t chip_fence(void *c) { (void)c; return g.batch[I740_3D_BATCH_BYTES / 4u]; }
static int owner_copy(void *c, void *kernel, const void *client, unsigned bytes)
{ (void)c; return g.scope && g.scope->copy_from ? g.scope->copy_from(g.scope->ctx, kernel, client, bytes) : -EFAULT; }
static int kernel_copy(void *c, void *kernel, const void *client, unsigned bytes) { (void)c; memcpy(kernel, client, bytes); return 0; }
static const struct i740_3d_client kernel_scope = {.ctx = 0, .copy_from = kernel_copy};
static int reset_graphics(void *c) { (void)c; return 0; }
static void quarantine(void *c, const char *why) { (void)c; g.n.quarantines++; g.lost = 1; fprintf(stderr, "i740 quarantine: %s\n", why); }

/* ---- owner.c's 3D entry points (gl3d.h), modelled ---- */
static int plan(unsigned width, unsigned height, struct i740_3d_layout *out)
{
    if (g.lost) return -EOPNOTSUPP;
    if (width) return i740_3d_plan_window(width, height, &screen, 16, SCREEN_END, LOCAL_BYTES, AGP_BUS, AGP_BYTES, out);
    return i740_3d_plan(W, H, 16, W * 2u, 0, SCREEN_END, LOCAL_BYTES, AGP_BUS, AGP_BYTES, out);
}
int i740_3d_query(struct i740_3d_layout *out) { return plan(0, 0, out); }
int i740_3d_query_window(unsigned width, unsigned height, struct i740_3d_layout *out)
{ return width && height ? plan(width, height, out) : -EOPNOTSUPP; }
bool i740_3d_available(uint32_t generation) { return generation == GEN && !g.lost; }
static char volume;
void i740_3d_bound_vfs(struct vfs **out) { *out = (struct vfs *)(void *)&volume; }
int i740_3d_attempt_begin(struct vfs *v)
{ assert(v == (struct vfs *)(void *)&volume && !g.in_section); if (g.marker) return -EBUSY; g.marker = 1; return 0; }
int i740_3d_attempt_end(struct vfs *v)
{ assert(v == (struct vfs *)(void *)&volume && !g.in_section); if (g.owner.state != I740_3D_CLOSED) return -EBUSY; g.marker = 0; return 0; }
int i740_3d_enter(uint32_t generation)
{
    assert(!g.in_section);
    if (generation != GEN) return -EBUSY;
    g.in_section = 1;
    return 0;
}
void i740_3d_leave(void) { assert(g.in_section); g.in_section = 0; }
/* fx-gpuedges E1: the presenter's prepare pin (fbdev.c fbdev_render3d_prepare) brackets the OPEN section of
 * i740_3d_drm.c; it is taken outside any section and dropped after it. */
static int prepare_pin;
int fbdev_render3d_prepare(uint32_t generation)
{ assert(!g.in_section && !prepare_pin); if (generation != GEN) return -EBUSY; prepare_pin = 1; return 0; }
void fbdev_render3d_prepared(void) { assert(prepare_pin && !g.in_section); prepare_pin = 0; }
int i740_3d_active(void) { return g.owner.state != I740_3D_CLOSED; }
int i740_3d_open(unsigned process, const struct i740_3d_client *client, unsigned ww, unsigned wh, struct i740_3d_lease *out)
{
    struct i740_3d_layout l;
    unsigned generation = 0;
    assert(g.in_section && g.marker);
    if (!process || !client || !client->copy_from || !out) return -EINVAL;
    if (g.owner.state != I740_3D_CLOSED) return -EBUSY;
    int e = plan(ww, wh, &l);
    if (e) return e;
    struct i740_3d_owner_ops ops = {.ctx = 0,
        .io = {.ctx = 0, .read8 = chip_read8, .write32 = chip_write32, .now_us = chip_now, .idle = chip_idle,
               .publish = chip_publish, .fence = chip_fence, .pause = NULL},
        .batch = {.cpu = g.batch, .bus = BATCH_BUS, .fence_cpu = g.batch + I740_3D_BATCH_BYTES / 4u,
                  .fence_bus = BATCH_BUS + I740_3D_BATCH_BYTES},
        .copy_from = owner_copy, .reset_graphics = reset_graphics, .quarantine = quarantine};
    e = i740_3d_owner_open(&g.owner, &l, &ops, process, &generation);
    if (e) return e;
    model_init(&g.chip, &g.owner.binding, g.local, g.agp);
    if (l.windowed) model_screen(&g.chip, screen.offset, screen.pitch, screen.width, screen.height);
    g.client = *client;
    out->layout = l; out->generation = generation;
    g.n.opens++; g.n.window_opens += l.windowed != 0;
    return 0;
}
static int check(unsigned process, unsigned generation)
{
    if (g.owner.state != I740_3D_OPEN) return -ESTALE;
    if (process != g.owner.client || generation != g.owner.generation) return -EPERM;
    return g.lost || g.owner.quarantined ? -EIO : 0;
}
int i740_3d_submit(unsigned process, unsigned generation, const void *words, unsigned dwords)
{
    assert(g.in_section);
    g.scope = &g.client;
    int e = i740_3d_owner_submit(&g.owner, process, generation, words, dwords);
    g.scope = 0;
    g.n.submits += !e; g.n.refused += e == -EINVAL;
    return e;
}
int i740_3d_close(unsigned process, unsigned generation)
{
    if (g.owner.state == I740_3D_CLOSED) return 0;
    if (process != g.owner.client || generation != g.owner.generation) return -EPERM;
    int e = i740_3d_owner_revoke(&g.owner);
    if (!e) e = i740_3d_owner_restore2d(&g.owner);
    if (!e) e = i740_3d_owner_close(&g.owner);
    if (!e) g.n.closes++;
    return e;
}
int i740_3d_transfer(unsigned process, unsigned generation, unsigned region, unsigned offset, void *buffer,
                     unsigned bytes, bool write)
{
    int e = check(process, generation);
    if (e) return e;
    const struct i740_3d_layout *l = &g.owner.layout;
    if (!buffer || !bytes || bytes > 65536u) return -EINVAL;
    g.n.transfers++;
    if (region == CIUKI_DRM_AGP_TEXTURE) {
        if (offset > l->texture_bytes || bytes > l->texture_bytes - offset) return -EINVAL;
        if (write) memcpy(g.agp + offset, buffer, bytes); else memcpy(buffer, g.agp + offset, bytes);
        return 0;
    }
    unsigned base, row = l->width * 2u, total = row * l->height;
    switch (region) {
    case CIUKI_DRM_FRONT: base = l->front; break;
    case CIUKI_DRM_BACK: base = l->back; break;
    case CIUKI_DRM_DEPTH: base = l->depth; break;
    default: return -EINVAL;
    }
    if (((offset | bytes) & 1u) || offset > total || bytes > total - offset) return -EINVAL;
    uint8_t *data = buffer;
    for (unsigned n = 0; n < bytes;) {   /* owner.c: packed rows onto the planes' pitch */
        unsigned at = offset + n, y = at / row, x = at % row, run = row - x;
        if (run > bytes - n) run = bytes - n;
        uint8_t *v = g.local + base + y * l->pitch + x;
        if (write) memcpy(v, data + n, run); else memcpy(data + n, v, run);
        n += run;
    }
    return 0;
}
int i740_3d_idle(unsigned process, unsigned generation) { return check(process, generation); }
int i740_3d_present_plane(unsigned process, unsigned generation, unsigned plane)
{
    int e = check(process, generation);
    if (e) return e;
    if (g.owner.layout.windowed) return -EOPNOTSUPP;
    if (plane == CIUKI_DRM_FRONT) return 0;
    if (plane != CIUKI_DRM_BACK) return -EINVAL;
    const struct i740_3d_layout *l = &g.owner.layout;
    const uint32_t words[14] = {I740_3D_FLUSH, I740_3D_BLT, (l->pitch << 16) | l->pitch, 0, 0, 0, I740_3D_BLT_COPY,
        0, l->back, l->front, 0, 0, (l->height << 16) | (l->width * 2u), I740_3D_FLUSH};
    g.scope = &kernel_scope;
    e = i740_3d_owner_submit(&g.owner, process, generation, words, 14);
    g.scope = 0;
    return e;
}
int i740_3d_present_window(unsigned process, unsigned generation, unsigned plane, const struct fb_device *fb,
                           const int32_t (*boxes)[4], unsigned count, int32_t ox, int32_t oy)
{
    int e = check(process, generation);
    if (e) return e;
    const struct i740_3d_layout *l = &g.owner.layout;
    if (!l->windowed) return -EOPNOTSUPP;
    if (!fb || fb->generation != GEN) return -EOPNOTSUPP;
    if (fb->pitch != l->screen.pitch || fb->width != l->screen.width || fb->height != l->screen.height) return -EINVAL;
    return i740_3d_owner_present_window(&g.owner, process, generation, plane, boxes, count, ox, oy);
}
/* render3d.c's software slices are not reached by a DRM-only backend */
int render3d_scalar_slice(const struct render3d_request *q, struct render3d_resource *const r[R3D_REFS],
                          struct render3d_job *j, const struct render3d_host *h)
{ (void)q; (void)r; (void)j; (void)h; return -EOPNOTSUPP; }

/* ---- the transport ---- */
static void *host_alloc(void *c, size_t n) { (void)c; return calloc(1, n); }
static void host_free(void *c, void *p) { (void)c; free(p); }
static uint64_t host_now(void *c) { (void)c; return g.clock; }
static const struct render3d_host host = {.alloc = host_alloc, .free = host_free, .now_us = host_now};
static struct fb_device frame(void)
{
    return (struct fb_device){.present = true, .phys = 0xe0000000u, .size = W * H * 2u, .pitch = W * 2u, .width = W, .height = H,
        .bpp = 16, .red_size = 5, .red_pos = 11, .green_size = 6, .green_pos = 5, .blue_size = 5, .mapped = g.local,
        .generation = GEN};
}
void i740_wgl_reset(void)
{
    if (!g.local) {
        g.local = calloc(1, LOCAL_BYTES); g.agp = calloc(1, AGP_BYTES); g.batch = calloc(1, I740_3D_BATCH_BYTES + 4096u);
        assert(g.local && g.agp && g.batch);
    }
    assert(g.owner.state == I740_3D_CLOSED);
    memset(&g.n, 0, sizeof g.n);
    const struct render3d_backend *b = i740_3d_backend();
    assert(b->drm && b->drm->present_window && !b->drm_window_clip);
    assert(!b->attach(&g.svc, &host, GEN));
    i740_wgl_fill_screen(0xa5a5u);
}
void i740_wgl_window(unsigned width, unsigned height, int32_t x, int32_t y, const int32_t (*boxes)[4], unsigned count)
{
    assert(count <= I740_WGL_MAX_BOXES);
    g.window.width = width; g.window.height = height; g.window.x = x; g.window.y = y; g.window.count = count;
    if (count) memcpy(g.window.boxes, boxes, count * sizeof(*boxes));
}
static int copied(struct ciuki_w32_render3d_args *a, void *data, int window)
{
    struct fb_device fb = frame();
    void *k = data;
    if (a->kind == CIUKI_DRM_CONTROL && a->bytes && data) {
        k = malloc(a->bytes); assert(k);
        memcpy(k, data, a->bytes);
        g.n.controls++;
    }
    int e = window ? drm_dispatch(&g.svc, PID, a, k, a->bytes, &fb, true) : drm_dispatch_lease(&g.svc, PID, a, k, a->bytes, &fb);
    if (k != data) free(k);
    return e;
}
int i740_wgl_exchange(struct ciuki_w32_render3d_args *a, void *data)
{
    assert(a->action == CIUKI_R3D_DRM);
    struct fb_device fb = frame();
    if (a->kind == CIUKI_DRM_QUERY) {
        int e = drm_dispatch(&g.svc, PID, a, data, a->bytes, &fb, false);
        g.n.queries++;
        if (!e) g.n.family = ((const struct ciuki_drm_info *)data)->driver;
        return e;
    }
    if (a->token == I740_WGL_WINDOW_TOKEN) {
        /* core/display_drawable.c display_drawable_drm_control */
        if (a->generation != GEN) return -ENODEV;
        if (a->kind == CIUKI_DRM_OPEN && (a->width != g.window.width || a->height != g.window.height)) return -EOPNOTSUPP;
        if (a->kind == CIUKI_DRM_PRESENT || a->kind == CIUKI_DRM_PRESENT_PLANE) return -EACCES;
        if (a->kind == CIUKI_DRM_PRESENT_WINDOW) {
            int e = 0;
            if (g.window.count) {
                struct render3d_window w = {.x = g.window.x, .y = g.window.y, .count = g.window.count, .flags = R3D_WINDOW_RELEASE};
                for (unsigned i = 0; i < g.window.count; ++i)
                    w.box[i] = (typeof(w.box[0])){g.window.boxes[i][0], g.window.boxes[i][1], g.window.boxes[i][2], g.window.boxes[i][3]};
                e = drm_present_window(&g.svc, PID, a, &fb, &w);
            } else if (a->bytes || (a->resource != CIUKI_DRM_FRONT && a->resource != CIUKI_DRM_BACK)) e = -EINVAL;
            if (!e) {
                g.n.window_presents++; g.n.window_boxes += g.window.count;
                a->levels = g.window.count; a->width = g.window.width; a->height = g.window.height;
            }
            return e;
        }
        return copied(a, data, 1);
    }
    if (a->token == I740_WGL_LEASE_TOKEN && a->generation == GEN) {
        /* fx-chromefin part 16: the lease composes (display_present.c admission answers EAGAIN) */
        if (g.pause_kind && a->kind == g.pause_kind) { g.pause_kind = 0; g.n.pauses++; return -EAGAIN; }
        /* an AGES outside a composed lease: drm_ages itself (core/render3d_transport.c direct_ages) */
        if (a->kind == CIUKI_DRM_AGES) {
            g.n.ages++;
            return a->bytes != sizeof(struct ciuki_drm_ages) ? -EINVAL : drm_ages(&g.svc, PID, a, data);
        }
        if (a->kind == CIUKI_DRM_PRESENT) g.n.presents++;
        if (a->kind == CIUKI_DRM_PRESENT_PLANE) g.n.plane_presents++;
        return copied(a, data, 0);
    }
    return -EACCES;
}
uint16_t i740_wgl_screen(unsigned x, unsigned y) { uint16_t v; memcpy(&v, g.local + y * W * 2u + x * 2u, 2); return v; }
uint16_t i740_wgl_plane(unsigned plane, unsigned x, unsigned y)
{
    const struct i740_3d_layout *l = &g.owner.layout;
    uint16_t v;
    memcpy(&v, g.local + (plane == CIUKI_DRM_BACK ? l->back : l->front) + y * l->pitch + x * 2u, 2);
    return v;
}
void i740_wgl_fill_screen(uint16_t value)
{
    for (unsigned i = 0; i < W * H; ++i) memcpy(g.local + i * 2u, &value, 2);
}
int i740_wgl_session(void) { return g.owner.state != I740_3D_OPEN ? 0 : g.owner.layout.windowed ? 2 : 1; }
void i740_wgl_pause(unsigned kind) { g.pause_kind = kind; }
uint8_t *i740_wgl_agp(void) { return g.agp; }
unsigned i740_wgl_agp_bytes(void) { return AGP_BYTES; }
int i740_wgl_recovery_stop(void)
{
    int e = drm_close_service(&g.svc);
    if (!e) { memset(g.agp, 0xa5, AGP_BYTES); i740_wgl_fill_screen(0xa5a5u); }
    return e;
}
const struct i740_wgl_counters *i740_wgl_counters(void)
{
    g.n.violations = g.chip.violations; g.n.screen_writes = g.chip.screen_writes;
    return &g.n;
}
