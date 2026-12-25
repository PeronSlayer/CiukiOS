/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuhist round 22 (lead decision 1): the ViRGE DRM frontend over the REAL retained owner and a register-level,
 * DMA-executing ViRGE chip model (tests/host/s3v_chip_model.h).
 *
 * Real, compiled from the production sources: the frontend (s3v_3d_drm.c, #included), the session glue that builds the owner
 * configuration (dri_session.c, #included), the shared transport (drm/drm.c, render3d.c), the ViRGE 3D owner with the full
 * D5 verifier and the kernel's swap composer (s3v_3d_owner.c, s3v_layout.c, s3v_verify.c, dri_alias.c), the retained DRI1
 * owner (dri_owner.c: pool, server, transport, DMA core), the ORIGINAL s3v_dma.c kernel module and the original native X.Org
 * DRI module and ViRGE DDX behind it (tests/host/s3v_retained_screen.c is the only X-domain glue: the screen they run on).
 * Modelled: what driver.c owns in production and this fixture mirrors line for line (the physical snapshot, the owner's
 * hardware services over the chip, the presenter section, the kernel's view of VRAM, the 2D hand-back), the page allocator
 * behind the owner's pool (its runs are the bus addresses the chip fetches from), and the chip.
 *
 * What a frame shows: a client stream built by hand (the words Mesa 6.5.3 emits: a Rectangle Fill clear, the 3D state block,
 * a Gouraud triangle, a 3D line) goes through UPLOAD and CONTROL SUBMIT, is copied and verified by the real verifier, handed
 * to the original module, which programs the chip's command DMA registers; the chip fetches the buffer from system memory
 * when its engine gets to it and executes the packets. The pixels the scenarios compare come from the chip's VRAM, read back
 * through the frontend's own READ, and from an expectation computed from the databook's rules, never from the verifier. */
#define _POSIX_C_SOURCE 200112L
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/kernel.h>
#include "../../src/kernel/drivers/video/render3d.h"
#include "../../src/kernel/drivers/video/drm/drm.h"
#include "drm_transport_model.h"
#include "../../src/kernel/drivers/video/historical/dri_owner.h"
#include "../../src/kernel/drivers/video/historical/dri_idle.h"
#include "../../src/kernel/drivers/video/historical/s3v_dma.h"
#include "../../src/kernel/drivers/video/historical/s3v_3d_owner.h"
#include "../../src/kernel/drivers/video/linuxdrm/linuxdrm.h"
#include "../../src/kernel/drivers/video/s3virge/dri.h"
#include "../../src/kernel/drivers/video/s3virge/s3v_3d_drm.h"
#include "s3v_chip_model.h"

#define W 640u
#define H 480u
#define PITCH 1280u
#define VRAM 0x400000u
#define BAR0 0xe0000000u

/* the X-domain half */
struct xddx *s3v_screen_open(unsigned width, unsigned height, unsigned vram_bytes);
void s3v_screen_close(void);
unsigned s3v_screen_allocations(void);

static struct chip *chip;
static struct gpuhist_dri_owner owner_rec;       /* immovable, zeroed: the transaction's record (driver.c's `state.dri`) */
static struct {
    struct xddx *port;
    void *native;                                /* the native record the preparer reserved (driver.c's dri_native) */
    bool alive, in_section, view, windowed;
    uint64_t now;
    uint32_t bus;
    unsigned heap, runs;                         /* the page allocator's ledger */
    unsigned enters, leaves, handbacks, faults, restores, bus_masters, logs, views, view_ends;
    int enter_error;
    unsigned char token[16];                     /* the registers' mapping token (never dereferenced) */
} fx;

/* ---- the page allocator behind the owner's pool; its runs are what the chip can fetch ---------------------------- */
static void *fx_alloc(void *ctx, size_t bytes) { (void)ctx; void *p = malloc(bytes); assert(p); ++fx.heap; return p; }
static void fx_free(void *ctx, void *p) { (void)ctx; assert(p && fx.heap); --fx.heap; free(p); }
static void *fx_pages(void *ctx, uint32_t count, uint32_t limit, uint32_t *bus)
{
    void *p = NULL;
    (void)ctx;
    assert(count && limit == UINT32_MAX);
    assert(!posix_memalign(&p, 65536, (size_t)count * 4096));
    memset(p, 0xa5, (size_t)count * 4096);
    fx.bus += (count + 16u) * 65536u;
    *bus = fx.bus;
    chip_run_add(chip, fx.bus, p, count * 4096u);
    ++fx.runs;
    return p;
}
static void fx_free_pages(void *ctx, void *p, uint32_t bus, uint32_t count)
{ (void)ctx; (void)bus; (void)count; assert(p && fx.runs); chip_run_remove(chip, p); --fx.runs; free(p); }
static const struct linuxdrm_platform storage = {.ctx = &fx, .alloc = fx_alloc, .free = fx_free,
    .dma_alloc_run = fx_pages, .dma_free_run = fx_free_pages};
const struct linuxdrm_platform *linuxdrm_kernel_platform(void) { return &storage; }

/* ---- the physical driver's services over the chip (driver.c: dri_read32 ... dri_restore2d), mirrored ---------------- */
int s3virge_dri_live(void *ctx, unsigned generation) { (void)ctx; return fx.alive && generation == 7 ? 0 : -EACCES; }
static uint64_t fx_now(void *ctx) { (void)ctx; return fx.now; }
static int fx_delay(void *ctx, unsigned us)
{
    (void)ctx;
    if (us > DRI1_DMA_WAIT_US) return -EINVAL;
    fx.now += us;                                 /* time passes, and the engine gets its polls */
    chip_tick(chip);
    return 0;
}
static bool fx_register(unsigned offset, bool write)
{
    if (offset == 0x8588) return !write;          /* video DMA completion, never a client control */
    switch (offset) {
    case 0x8504: case 0x850c: case 0x8590: case 0x8594: case 0x8598: case 0x859c: return true;
    default: return false;
    }
}
static int fx_read32(void *ctx, unsigned offset, uint32_t *value)
{
    (void)ctx;
    if (!value || !fx_register(offset, false)) return -EINVAL;
    return chip_read(chip, offset, value);
}
static int fx_write32(void *ctx, unsigned offset, uint32_t value)
{
    (void)ctx;
    if (!fx_register(offset, true)) return -EINVAL;
    return chip_write(chip, offset, value);
}
static int fx_idle_sample(void *ctx, bool *complete)
{
    uint32_t video, wp, rp, command, engine;
    int e = fx_read32(ctx, 0x8588, &video);
    if (!e) e = fx_read32(ctx, 0x8594, &wp);
    if (!e) e = fx_read32(ctx, 0x8598, &rp);
    if (!e) e = fx_read32(ctx, 0x850c, &command);
    if (!e) e = fx_read32(ctx, 0x8504, &engine);
    if (!e) *complete = !(video & 1u) && (wp & 0xfffcu) == (rp & 0xfffcu) && (command & 0x3c0u) == 0x200u &&
                        (engine & 0x3f00u) == 0x3000u;
    return e;
}
static int fx_idle(void *ctx) { return gpuhist_dri_idle_wait(ctx, fx_idle_sample, fx_now, fx_delay); }
static int fx_port_read8(void *ctx, uint16_t port, uint8_t *value)
{
    (void)ctx;
    if (!value || (port != 0x3d4 && port != 0x3d5)) return -EINVAL;
    return chip_port_read(chip, port, value);
}
static int fx_port_write8(void *ctx, uint16_t port, uint8_t value)
{
    (void)ctx;
    if ((port != 0x3d4 && port != 0x3d5) || (port == 0x3d4 && value != 0x66)) return -EINVAL;
    return chip_port_write(chip, port, value);
}
static void fx_log(void *ctx, const char *format, va_list args) { (void)ctx; (void)format; (void)args; ++fx.logs; }
static int fx_bus_master(void *ctx) { (void)ctx; ++fx.bus_masters; return 0; }
static int fx_restore2d(void *ctx)
{
    (void)ctx;
    if (!owner_rec.closing || !owner_rec.restore_pending) return -EBUSY;   /* only the last cleanup phase */
    int e = fx_idle(NULL);
    if (!e) ++fx.restores;
    return e > 0 ? -EIO : e;
}

/* the physical snapshot under the display reservation (driver.c s3virge_dri_describe) */
int s3virge_dri_describe(struct gpuhist_dri_physical *out)
{
    if (!out) return -EINVAL;
    memset(out, 0, sizeof(*out));
    if (fx.native || owner_rec.generation) return -EBUSY;
    int e = s3virge_dri_live(NULL, 7);
    if (e) return e;
    *out = (struct gpuhist_dri_physical){.port = fx.port, .register_token = fx.token, .generation = 7,
        .registers = BAR0 + 0x1000000u, .register_bytes = 0x10000u, .framebuffer = BAR0, .framebuffer_bytes = VRAM,
        .visible_bytes = PITCH * H, .width = W, .height = H, .pitch = PITCH, .bpp = 16, .device = 0x5631, .bus = 1};
    return 0;
}
struct gpuhist_dri_owner *s3virge_dri_current(void)
{
    return owner_rec.generation && !owner_rec.operating && !owner_rec.closing &&
        !s3virge_dri_live(NULL, owner_rec.generation) ? &owner_rec : NULL;
}
/* driver.c dri_open and s3virge_dri_open_native: the checks, the services bound, the native record prepared */
int s3virge_dri_open_native(const struct gpuhist_dri_owner_config *input, const struct gpuhist_s3v_layout *layout)
{
    if (!input) return -EINVAL;
    if (fx.native || owner_rec.generation || owner_rec.operating) return -EBUSY;
    struct gpuhist_dri_owner_config c = *input;
    if (!c.hardware.verify || !c.hardware.revoke || !c.hardware.pin_resources || !c.hardware.unpin_resources) return -EINVAL;
    struct gpuhist_dri_physical p;
    int e = s3virge_dri_describe(&p);
    if (e) return e;
    e = gpuhist_s3v_native_prepare(&p, layout, &fx.native);
    if (e) return e < 0 ? e : -EIO;
    c.native = (struct gpuhist_dri_native){.ctx = fx.native, .attach = gpuhist_s3v_native_attach,
        .detach = gpuhist_s3v_native_detach};
    assert(gpuhist_s3v_native_matches(c.native.ctx, p.port, p.device, p.bus, p.slot, p.function));
    if (c.storage || !c.budget || c.hardware.live != s3virge_dri_live || c.server.generation != c.dma.generation ||
        c.dma.register_token != p.register_token || c.dma.register_bytes != 0x10000u ||
        c.server.register_bytes != 0x10000u || c.server.registers != BAR0 + 0x1000000u ||
        c.server.framebuffer != BAR0 || c.server.framebuffer_bytes != VRAM) return -EINVAL;
    c.hardware.now_us = fx_now;
    c.hardware.delay_us = fx_delay;
    c.hardware.read32 = fx_read32;
    c.hardware.write32 = fx_write32;
    c.hardware.idle = fx_idle;
    c.hardware.log = fx_log;
    c.hardware.port_read8 = fx_port_read8;
    c.hardware.port_write8 = fx_port_write8;
    c.server.bus_master = fx_bus_master;
    c.native.restore2d = fx_restore2d;
    c.family = gpuhist_s3v_owner_family;
    e = gpuhist_dri_owner_open(&owner_rec, &c);
    if (!owner_rec.generation) {
        int released = gpuhist_s3v_native_release(fx.native);
        if (!released) fx.native = NULL;
    }
    return e;
}
int s3virge_dri_close(void)
{
    bool retained = owner_rec.generation != 0 || fx.native != NULL;
    int e = owner_rec.generation ? gpuhist_dri_owner_close(&owner_rec) : 0;
    if (!e && fx.native) {
        e = gpuhist_s3v_native_release(fx.native);
        if (!e) fx.native = NULL;
        else e = e < 0 ? e : -EIO;
    }
    if (!e && retained) { fx.windowed = false; if (fx.view) { fx.view = false; ++fx.view_ends; } }
    return e;
}

/* ---- the platform entries of the frontend that driver.c implements (dri.h) ----------------------------------------- */
bool s3virge_3d_available(unsigned generation) { return fx.alive && generation == 7; }
int s3virge_3d_enter(unsigned generation)
{
    assert(!fx.in_section && generation == 7);
    if (fx.enter_error) return fx.enter_error;
    fx.in_section = true; ++fx.enters;
    return 0;
}
void s3virge_3d_leave(void) { assert(fx.in_section); fx.in_section = false; ++fx.leaves; }
/* fx-gpuedges E1: fbdev's prepare pin around the frontend's OPEN section and after its CLOSE section (render3d.h);
 * taken only outside a presenter section and always given back. */
static bool fx_pinned;
int fbdev_render3d_prepare(uint32_t generation) { assert(!fx.in_section && !fx_pinned && generation == 7); fx_pinned = true; return 0; }
void fbdev_render3d_prepared(void) { assert(fx_pinned && !fx.in_section); fx_pinned = false; }
int s3virge_3d_view_begin(void)
{
    if (!s3virge_3d_session() || !owner_rec.generation || owner_rec.closing) return -ESTALE;
    if (fx.view) return -EBUSY;
    fx.view = true; ++fx.views;
    return 0;
}
int s3virge_3d_transfer(unsigned region, unsigned offset, void *buffer, unsigned bytes, bool write)
{
    const struct gpuhist_s3v_3d *s = s3virge_3d_session();
    unsigned plane = PITCH * H, base, extent_bytes;
    assert(fx.in_section);
    if (!s || !owner_rec.generation || owner_rec.closing || !fx.view) return -ESTALE;
    switch (region) {
    case 1: base = s->layout.texture; extent_bytes = s->layout.texture_bytes; break;
    case 2: base = 0; extent_bytes = plane; break;
    case 3: base = s->layout.back; extent_bytes = plane; break;
    case 4: base = s->layout.depth; extent_bytes = plane; break;
    default: return -EINVAL;
    }
    if (region == 2 && s->clip.active) return -EPERM;
    if (!buffer || !bytes || offset > extent_bytes || bytes > extent_bytes - offset) return -EINVAL;
    assert(chip_idle(chip));                      /* the frontend idles after every dispatch: the CPU never races the engine */
    if (write) memcpy(chip->vram + base + offset, buffer, bytes); else memcpy(buffer, chip->vram + base + offset, bytes);
    return 0;
}
void s3virge_3d_set_windowed(bool on) { fx.windowed = on; }
int s3virge_3d_handback2d(void)
{
    if (!owner_rec.generation || owner_rec.closing || owner_rec.operating) return -ESTALE;
    int e = fx_idle(NULL);
    if (!e) ++fx.handbacks;
    return e > 0 ? -EIO : e;
}
void s3virge_3d_fault(int error) { (void)error; ++fx.faults; }

/* the real frontend and the real session glue, last: they use everything above */
#include "../../src/kernel/drivers/video/s3virge/s3v_3d_drm.c"
#include "../../src/kernel/drivers/video/s3virge/dri_session.c"

/* ---- harness ---------------------------------------------------------------------------------------------------- */
static struct render3d_service svc;
static struct fb_device fb;
const struct fb_device *fbdev_get(void) { return &fb; }   /* round 26: the screen of the leased CONTROL swap */
static void *host_alloc(void *c, size_t n) { (void)c; return calloc(1, n); }
static void host_free(void *c, void *p) { (void)c; free(p); }
static uint64_t host_now(void *c) { (void)c; return 1; }
static const struct render3d_host host = {.alloc = host_alloc, .free = host_free, .now_us = host_now};
static int window_client;
static struct ciuki_w32_render3d_args args(unsigned kind, uint32_t token, uint32_t context, uint32_t bytes)
{
    return (struct ciuki_w32_render3d_args){.action = CIUKI_R3D_DRM, .kind = kind, .token = token, .generation = 7,
        .context = context, .width = W, .height = H, .bytes = bytes};
}
static int call(struct ciuki_w32_render3d_args *a, void *data)
{
    if (window_client && a->kind == CIUKI_DRM_OPEN) return drm_dispatch(&svc, 50, a, data, a->bytes, &fb, true);
    return drm_model_dispatch(&svc, 50, a, data, &fb, true);
}
static void balanced(void) { assert(!fx.in_section && fx.enters == fx.leaves && !fx_pinned); }
static void up(int window, unsigned latency)
{
    const struct render3d_backend *b = s3virge_3d_backend();
    memset(chip, 0, sizeof *chip);
    chip->latency = latency;
    memset(chip->vram, 0xa5, sizeof chip->vram);          /* another client's pixels everywhere */
    memset(&fx, 0, sizeof fx);
    fx.alive = true; fx.bus = 0x1000000u;
    fx.port = s3v_screen_open(W, H, VRAM);
    memset(&svc, 0, sizeof svc);
    memset(&drm_model, 0, sizeof drm_model);
    fb = (struct fb_device){.generation = 7, .width = W, .height = H, .bpp = 16};
    assert(b->drm == &s3virge_drm_driver && !b->attach(&svc, &host, 7) && svc.backend == b);
    window_client = window != 0;
    assert(b->qualified(svc.device, 7));
}
static void down(void)
{
    int stopped = s3virge_3d_drm_stop();
    assert(!stopped);
    balanced();
    assert(!owner_rec.generation && !fx.native && !fx.heap && !fx.runs && !s3virge_3d_session());
    s3v_screen_close();
    assert(!chip->error);
}

/* ---- the client's words (the packets Mesa 6.5.3 emits; constants of DB019-B 19.4) -------------------------------- */
#define FILL_COMMAND (0x01u | 0x02u | 0x04u | 0x20u | 0x100u | (0xF0u << 17) | (0x3u << 25) | (0x2u << 27))
#define BASE_COMMAND 0x83000007u
static unsigned put_fill(uint32_t *w, uint32_t dest, unsigned cw, unsigned ch, unsigned cl, unsigned ct, uint32_t colour,
                         unsigned x, unsigned y, unsigned fw, unsigned fh)
{
    const uint32_t p[16] = {(0xa4d4u << 14) | 15u, 0, dest, (cl << 16) | (cl + cw - 1), (ct << 16) | (ct + ch - 1),
        (PITCH << 16) | PITCH, ~0u, ~0u, 0, colour, 0, 0, FILL_COMMAND, ((fw - 1) << 16) | fh, 0, (x << 16) | y};
    memcpy(w, p, sizeof p);
    return 16;
}
static unsigned put_state(uint32_t *w, uint32_t zbase, uint32_t dest, unsigned cw, unsigned ch)
{
    const uint32_t p[13] = {(0xb4d4u << 14) | 12u, zbase, dest, (0u << 16) | (cw - 1), (0u << 16) | (ch - 1),
        (PITCH << 16), PITCH, 0, 0, 0, 0, 0, BASE_COMMAND};
    memcpy(w, p, sizeof p);
    return 13;
}
/* a triangle widening upward: left edge x = x0, right edge x0 + row, rows from Y START down; colour red/green/blue 0..255 flat */
static unsigned put_triangle(uint32_t *w, unsigned x0, unsigned ystart, unsigned rows, unsigned red, unsigned green, unsigned blue)
{
    uint32_t p[18] = {(0xb53cu << 14) | 17u};
    p[1 + 4] = (green << 23) | (blue << 7);          /* GS_BS */
    p[1 + 5] = red << 7;                              /* AS_RS */
    p[1 + 14] = x0 << 20; p[1 + 13] = 1u << 20;       /* the major (right) edge: XSTART0, dXdY02 */
    p[1 + 12] = x0 << 20; p[1 + 11] = 0;              /* the minor (left) edge: XSTART1, dXdY01 */
    p[1 + 15] = ystart; p[1 + 16] = rows << 16;       /* Y START, Y COUNT (rows, then none: one edge pair) */
    memcpy(w, p, sizeof p);
    return 18;
}
static uint16_t rgb555(unsigned r, unsigned g, unsigned b) { return (uint16_t)(((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3)); }

/* ---- the client's calls ------------------------------------------------------------------------------------------ */
struct client { uint32_t token, handle; struct ciuki_drm_info info; unsigned buffer[2]; };
static void client_open(struct client *c, uint32_t token, unsigned width, unsigned height, int windowed)
{
    struct ciuki_w32_render3d_args a = args(CIUKI_DRM_OPEN, token, 0, sizeof c->info);
    a.width = width; a.height = height;
    if (windowed) a.resource = S3V_DRM_OPEN_WINDOWED;
    memset(c, 0, sizeof *c);
    assert(!call(&a, &c->info));
    c->token = token; c->handle = a.context;
    c->buffer[0] = c->info.aperture_pitch & 0xffu; c->buffer[1] = (c->info.aperture_pitch >> 8) & 0xffu;
    balanced();
}
static int client_upload(struct client *c, unsigned buffer, const uint32_t *words, unsigned count)
{
    struct ciuki_w32_render3d_args u = args(CIUKI_DRM_UPLOAD, c->token, c->handle, count * 4u);
    u.format = S3V_DRM_REGION_STAGING + buffer; u.resource = 0;
    return call(&u, (void *)words);
}
static int client_submit(struct client *c, unsigned buffer, unsigned count)
{
    struct s3v_drm_submit *sub = calloc(1, sizeof *sub);
    struct ciuki_w32_render3d_args s = args(CIUKI_DRM_CONTROL, c->token, c->handle, sizeof *sub);
    int e;
    assert(sub);
    s.resource = S3V_DRM_CMD_SUBMIT;
    sub->index = c->buffer[buffer]; sub->bytes = count * 4u; sub->dirty = 0x55; sub->vertex_prim = 4;
    e = call(&s, sub);
    free(sub);
    return e;
}
static int client_control(struct client *c, unsigned command)
{
    struct ciuki_w32_render3d_args f = args(CIUKI_DRM_CONTROL, c->token, c->handle, 0);
    f.resource = command;
    return call(&f, NULL);
}
static uint16_t client_pixel(struct client *c, unsigned region, unsigned x, unsigned y)
{
    uint16_t v = 0;
    struct ciuki_w32_render3d_args r = args(CIUKI_DRM_READ, c->token, c->handle, 2);
    r.format = region; r.resource = y * PITCH + x * 2u;
    assert(!call(&r, &v));
    return v;
}
static int refused(struct client *c, const uint32_t *words, unsigned count)
{
    int e = client_upload(c, 0, words, count);
    if (e) { fprintf(stderr, "refused-case upload -> %d\n", e); return e; }
    e = client_submit(c, 0, count);
    if (e != -EINVAL) fprintf(stderr, "refused-case submit -> %d\n", e);
    balanced();
    return e;
}
/* the client alternates its two staging buffers as Mesa 6.5.3 does (_bufNum = !_bufNum on every flush); the kernel's own swap
 * stream uses the first, so a client's next stream may land on the buffer the swap used a moment ago */
static unsigned flip;
static void run(struct client *c, const uint32_t *words, unsigned count)
{
    const unsigned b = flip++ & 1u;
    int e = client_upload(c, b, words, count);
    if (e) fprintf(stderr, "upload -> %d\n", e);
    assert(!e);
    e = client_submit(c, b, count);
    if (e) fprintf(stderr, "submit -> %d (chip: %s, verified %u rejected %u; server locked %u current %u word %08x)\n", e,
                   chip->error ? chip->error : "-", session.verified, session.rejected, owner_rec.server.locked,
                   owner_rec.server.current, *(volatile uint32_t *)owner_rec.server.device->maps[0].handle);
    assert(!e);
    balanced();
}

/* ---- scenarios ---------------------------------------------------------------------------------------------------- */
/* A lease client's frame: clear colour and depth by the engine's fills, a triangle and a line, the kernel's swap. */
static void lease_frame(unsigned latency)
{
    struct client c;
    uint32_t words[128];
    unsigned n = 0;
    up(0, latency);
    client_open(&c, 0x77, W, H, 0);
    assert(owner_rec.generation == 7 && owner_rec.server.open && fx.bus_masters == 1);
    const uint32_t back = c.info.back, depth = c.info.depth;
    n += put_fill(words + n, back, W, H, 0, 0, rgb555(0, 0, 255), 0, 0, W, H);
    n += put_fill(words + n, depth, W, H, 0, 0, 0xffff, 0, 0, W, H);
    n += put_state(words + n, depth, back, W, H);
    n += put_triangle(words + n, 100, 199, 50, 255, 0, 0);
    run(&c, words, n);
    assert(chip->starts == 1 && chip->fills == 2 && chip->triangles == 1 && !chip->unmodelled && !chip->error);
    assert(chip->pixels == 2u * W * H + (49u * 50u) / 2u);                          /* two planes, and rows 0..49 of 0..49 pixels */
    /* the back plane: the clear everywhere, the triangle's interior red (row 20 of 50: x 100..119 on y = 199 - 20) */
    assert(client_pixel(&c, CIUKI_DRM_BACK, 0, 0) == rgb555(0, 0, 255));
    assert(client_pixel(&c, CIUKI_DRM_BACK, W - 1, H - 1) == rgb555(0, 0, 255));
    assert(client_pixel(&c, CIUKI_DRM_BACK, 110, 179) == rgb555(255, 0, 0));
    assert(client_pixel(&c, CIUKI_DRM_BACK, 119, 179) == rgb555(255, 0, 0));
    assert(client_pixel(&c, CIUKI_DRM_BACK, 120, 179) == rgb555(0, 0, 255));      /* right edge exclusive */
    assert(client_pixel(&c, CIUKI_DRM_BACK, 99, 179) == rgb555(0, 0, 255));       /* left of the left edge */
    assert(client_pixel(&c, CIUKI_DRM_BACK, 100, 199) == rgb555(0, 0, 255));      /* row 0 is empty */
    assert(client_pixel(&c, CIUKI_DRM_DEPTH, 5, 5) == 0xffff);
    assert(client_pixel(&c, CIUKI_DRM_FRONT, 0, 0) == 0xa5a5);                    /* the screen is nobody's until the swap */
    /* a second frame's stream in the OTHER staging buffer, then the kernel's swap: one BitBLT of the plane onto the screen */
    n = put_fill(words, back, W, H, 0, 0, rgb555(0, 255, 0), 0, 0, W, H);
    run(&c, words, n);
    {
        int e = client_control(&c, S3V_DRM_CMD_SWAP);
        if (e || chip->blits != 1) fprintf(stderr, "swap -> %d blits %u chip %s verified %u rejected %u\n", e, chip->blits,
                                           chip->error ? chip->error : "-", session.verified, session.rejected);
        assert(!e && chip->blits == 1);
    }
    assert(client_pixel(&c, CIUKI_DRM_FRONT, 0, 0) == rgb555(0, 255, 0) &&
           client_pixel(&c, CIUKI_DRM_FRONT, W - 1, H - 1) == rgb555(0, 255, 0));
    assert(!client_control(&c, S3V_DRM_CMD_IDLE) && chip_idle(chip));
    /* the clear is a fill of exactly the rectangle named: a partial one leaves the rest of the plane alone */
    n = put_fill(words, back, 200, 100, 10, 20, rgb555(255, 255, 0), 10, 20, 200, 100);
    run(&c, words, n);
    assert(client_pixel(&c, CIUKI_DRM_BACK, 10, 20) == rgb555(255, 255, 0) &&
           client_pixel(&c, CIUKI_DRM_BACK, 209, 119) == rgb555(255, 255, 0) &&
           client_pixel(&c, CIUKI_DRM_BACK, 210, 119) == rgb555(0, 255, 0) &&
           client_pixel(&c, CIUKI_DRM_BACK, 209, 120) == rgb555(0, 255, 0) &&
           client_pixel(&c, CIUKI_DRM_BACK, 9, 20) == rgb555(0, 255, 0));
    /* a stream the verifier refuses never reaches the engine: a clip past the plane, a foreign pitch, a state block that names
     * another surface than the first fill; the engine saw no new transfer, wrote nothing, and the session works afterwards */
    {
        const unsigned starts = chip->starts, packets = chip->packets;
        n = put_fill(words, back, W + 1, H, 0, 0, 0x1234, 0, 0, W, H);
        assert(refused(&c, words, n) == -EINVAL);
        n = put_fill(words, back, W, H, 0, 0, 0x1234, 0, 0, W, H); words[5] = (PITCH + 2u) << 16 | (PITCH + 2u);
        assert(refused(&c, words, n) == -EINVAL);
        n = put_fill(words, 0, W, H, 0, 0, 0x1234, 0, 0, W, H); n += put_state(words + n, depth, back, W, H);   /* a state block naming another surface than the first fill */
        assert(refused(&c, words, n) == -EINVAL);
        assert(chip->starts == starts && chip->packets == packets && !chip->error);
        assert(client_pixel(&c, CIUKI_DRM_FRONT, 3, 3) == rgb555(0, 255, 0));
    }
    assert(!chip->error);
    printf("s3v retained: lease frame (latency %u): clear, depth clear, triangle, kernel swap executed by the chip, refused streams never reach it PASS\n", latency);
    {
        struct ciuki_w32_render3d_args cl = args(CIUKI_DRM_CLOSE, 0x77, c.handle, 0);
        int e = call(&cl, NULL);
        if (e || owner_rec.generation || !fx.restores) fprintf(stderr, "close -> %d generation %u restores %u chip %s native %p\n", e,
                                                                owner_rec.generation, fx.restores, chip->error ? chip->error : "-", fx.native);
        assert(!e && !owner_rec.generation && fx.restores >= 1);
        balanced();
    }
    down();
}

/* A single-buffered lease client draws on the screen plane: its glClear is the engine's fill of the screen (round 22, decision 4). */
static void front_frame(void)
{
    struct client c;
    uint32_t words[64];
    unsigned n = 0;
    up(0, 2);
    client_open(&c, 0x77, W, H, 0);
    n += put_fill(words + n, 0, W, H, 0, 0, rgb555(255, 0, 255), 0, 0, W, H);
    n += put_state(words + n, c.info.depth, 0, W, H);
    n += put_triangle(words + n, 300, 150, 30, 0, 255, 0);
    run(&c, words, n);
    assert(chip->fills == 1 && chip->triangles == 1 && !chip->unmodelled && !chip->error);
    assert(client_pixel(&c, CIUKI_DRM_FRONT, 0, 0) == rgb555(255, 0, 255));
    assert(client_pixel(&c, CIUKI_DRM_FRONT, W - 1, H - 1) == rgb555(255, 0, 255));      /* the whole plane, the last row too */
    assert(client_pixel(&c, CIUKI_DRM_FRONT, 310, 130) == rgb555(0, 255, 0));
    assert(client_pixel(&c, CIUKI_DRM_BACK, 5, 5) == 0xa5a5);                              /* nothing else written */
    /* the upstream front fill (h - 1 lines: its last row is missing) is still a valid stream: the chip leaves the last row alone */
    n = put_fill(words, 0, W, H, 0, 0, rgb555(255, 255, 255), 0, 0, W, H - 1);
    run(&c, words, n);
    assert(client_pixel(&c, CIUKI_DRM_FRONT, 0, H - 2) == rgb555(255, 255, 255) &&
           client_pixel(&c, CIUKI_DRM_FRONT, 0, H - 1) == rgb555(255, 0, 255));
    {
        struct ciuki_w32_render3d_args cl = args(CIUKI_DRM_CLOSE, 0x77, c.handle, 0);
        assert(!call(&cl, NULL));
    }
    down();
    puts("s3v retained: single-buffered lease: the engine's fill of the screen plane, whole plane, verified PASS");
}

/* A window drawable's client: the back plane drawn at the plane's origin, the kernel's BitBLT per visible box. */
static void window_frame(void)
{
    struct client c;
    uint32_t words[128];
    unsigned n = 0;
    struct render3d_window w;
    up(1, 3);
    client_open(&c, 0x21, 200, 150, 1);
    assert(rec.windowed && fx.windowed && session.clip.active);
    memset(&w, 0, sizeof w);
    w.x = 100; w.y = 60; w.count = 2;
    w.box[0].x1 = 100; w.box[0].y1 = 60; w.box[0].x2 = 300; w.box[0].y2 = 100;
    w.box[1].x1 = 100; w.box[1].y1 = 100; w.box[1].x2 = 250; w.box[1].y2 = 210;
    assert(!s3virge_3d_backend()->drm_window_clip(svc.device, &w));
    n += put_fill(words + n, c.info.back, 200, 150, 0, 0, rgb555(0, 0, 255), 0, 0, 200, 150);
    n += put_state(words + n, c.info.depth, c.info.back, 200, 150);
    n += put_triangle(words + n, 100, 100, 50, 255, 0, 0);
    run(&c, words, n);
    assert(chip->fills == 1 && chip->triangles == 1 && !chip->error && !chip->unmodelled);
    assert(client_pixel(&c, CIUKI_DRM_BACK, 110, 80) == rgb555(255, 0, 0));
    assert(client_pixel(&c, CIUKI_DRM_BACK, 0, 0) == rgb555(0, 0, 255));
    assert(client_pixel(&c, CIUKI_DRM_BACK, 250, 10) == 0xa5a5);                          /* outside the 200x150 clear */
    {
        const unsigned handbacks = fx.handbacks;
        assert(!s3v_present_window(&rec, &fb, CIUKI_DRM_BACK, &w) && chip->blits == 2 && fx.handbacks == handbacks + 1);
    }
    assert(session.origin_x == 100 && session.origin_y == 60);
    /* the window's pixels reach the screen inside the boxes only (screen = window + origin); the desktop's pixels around stay */
    assert(chip->vram[0] == 0xa5);
    assert(((uint16_t *)chip->vram)[60 * (PITCH / 2) + 100] == rgb555(0, 0, 255));         /* window (0,0) */
    assert(((uint16_t *)chip->vram)[140 * (PITCH / 2) + 210] == rgb555(255, 0, 0));         /* window (110,80): the triangle, in box 2 */
    assert(((uint16_t *)chip->vram)[99 * (PITCH / 2) + 299] == rgb555(0, 0, 255));          /* last pixel of box 1 */
    assert(((uint16_t *)chip->vram)[160 * (PITCH / 2) + 290] == 0xa5a5);                    /* window (190,100): between the boxes' union, outside */
    assert(((uint16_t *)chip->vram)[59 * (PITCH / 2) + 100] == 0xa5a5);                     /* the row above the window */
    assert(((uint16_t *)chip->vram)[60 * (PITCH / 2) + 99] == 0xa5a5);                      /* the column left of it */
    assert(((uint16_t *)chip->vram)[210 * (PITCH / 2) + 100] == 0xa5a5);                    /* the row below box 2 */
    /* round 22: the desktop's exposure repaint (R3D_WINDOW_REPAINT) shows the last completed frame from the back plane, the one
     * picture of the session: with the frame whole it is one more BitBLT per box; once the client has begun the next frame
     * (a stream wrote the plane) the repaint copies nothing (-EAGAIN) and the screen keeps the last frame; the client's own swap
     * shows the new frame whole, and the repaint is a copy again */
    {
        struct render3d_window rp = w, sw = w;
        const uint16_t old_colour = rgb555(0, 0, 255), new_colour = rgb555(255, 255, 0);
        unsigned blits = chip->blits;
        rp.flags = R3D_WINDOW_RELEASE | R3D_WINDOW_REPAINT; sw.flags = R3D_WINDOW_RELEASE;
        assert(!s3v_present_window(&rec, &fb, CIUKI_DRM_FRONT, &rp) && chip->blits == blits + 2);
        n = put_fill(words, c.info.back, 200, 150, 0, 0, new_colour, 0, 0, 200, 150);
        run(&c, words, n);                                                                  /* the next frame has begun */
        blits = chip->blits;
        assert(s3v_present_window(&rec, &fb, CIUKI_DRM_FRONT, &rp) == -EAGAIN && chip->blits == blits);
        assert(((uint16_t *)chip->vram)[60 * (PITCH / 2) + 100] == old_colour);             /* the screen still shows the last frame */
        assert(!s3v_present_window(&rec, &fb, CIUKI_DRM_FRONT, &sw) && chip->blits == blits + 2);
        assert(((uint16_t *)chip->vram)[60 * (PITCH / 2) + 100] == new_colour);             /* its own swap shows the new one */
        blits = chip->blits;
        assert(!s3v_present_window(&rec, &fb, CIUKI_DRM_FRONT, &rp) && chip->blits == blits + 2);
        {   /* the CPU painting the back plane is a begun frame too; a CPU read is not */
            uint16_t pixel16 = 0x1234;
            struct ciuki_w32_render3d_args u = args(CIUKI_DRM_UPLOAD, 0x21, c.handle, 2), rd;
            u.format = CIUKI_DRM_BACK; u.resource = 0;
            assert(client_pixel(&c, CIUKI_DRM_BACK, 0, 0) == new_colour);
            assert(!s3v_present_window(&rec, &fb, CIUKI_DRM_FRONT, &rp));
            assert(!call(&u, &pixel16));
            assert(s3v_present_window(&rec, &fb, CIUKI_DRM_FRONT, &rp) == -EAGAIN);
            (void)rd;
            assert(!s3v_present_window(&rec, &fb, CIUKI_DRM_FRONT, &sw));
        }
    }
    /* a stream that names the screen plane's pixels outside every box is refused whole */
    {
        const unsigned starts = chip->starts;
        n = put_fill(words, 0, 100, 100, 0, 0, 0x1234, 0, 0, 100, 100);
        assert(refused(&c, words, n) == -EINVAL && chip->starts == starts);
    }
    {
        struct ciuki_w32_render3d_args cl = args(CIUKI_DRM_CLOSE, 0x21, c.handle, 0);
        assert(!call(&cl, NULL));
    }
    down();
    puts("s3v retained: window session: back plane drawn by the chip, one BitBLT per visible box with the origin, nothing outside the boxes PASS");
}

/* A stream whose first fill names an address that is no surface of the session (the texture heap) is refused by the owner's pin
 * stage. fx-gpuhist round 23 (lead decision 4): that is the client's invalid stream, not a device fault: -EINVAL for THAT request
 * (as Linux DRM fails the ioctl), the pins of the refused stream are let go, nothing reached the chip, the device stays qualified
 * and the very next valid stream of the same client is served. Quarantine stays for real faults (stuck_engine below). */
static void pin_refusal(void)
{
    struct client c;
    uint32_t words[32];
    unsigned n;
    up(0, 0);
    client_open(&c, 0x77, W, H, 0);
    for (unsigned round = 0; round < 3; ++round) {      /* repeated: no refusal accumulates into a loss */
        n = put_fill(words, c.info.texture, W, H, 0, 0, 0x1234, 0, 0, W, H);
        assert(!client_upload(&c, round & 1u, words, n));
        assert(client_submit(&c, round & 1u, n) == -EINVAL);
        balanced();
        assert(!chip->starts && !chip->packets && !chip->error && !fx.faults);
        assert(s3virge_3d_backend()->qualified(svc.device, 7));
    }
    n = put_fill(words, c.info.back, W, H, 0, 0, rgb555(0, 0, 255), 0, 0, W, H);
    run(&c, words, n);                                   /* the next valid stream is served */
    assert(chip->starts == 1 && chip->fills == 1 && !chip->error && !fx.faults);
    assert(client_pixel(&c, CIUKI_DRM_BACK, 0, 0) == rgb555(0, 0, 255) &&
           client_pixel(&c, CIUKI_DRM_BACK, W - 1, H - 1) == rgb555(0, 0, 255));
    assert(s3virge_3d_backend()->qualified(svc.device, 7));
    assert(!client_control(&c, S3V_DRM_CMD_IDLE) && chip_idle(chip));
    {
        int stopped = s3virge_3d_drm_stop();
        (void)stopped;
        balanced();
    }
    if (owner_rec.generation || fx.native) assert(!s3virge_3d_session_close());
    assert(!owner_rec.generation && !fx.native && !fx.heap && !fx.runs);
    s3v_screen_close();
    puts("s3v retained: a first fill outside the session's surfaces is refused for that request only (no quarantine, no chip access); the next valid stream is served PASS");
}

/* An engine that never completes: every request fails with the engine's error, the device is lost for the boot, and the
 * stop leaves the retained owner for the retry that closes it once the engine drains. */
static void stuck_engine(void)
{
    struct client c;
    uint32_t words[64];
    unsigned n;
    up(0, 1);
    client_open(&c, 0x77, W, H, 0);
    n = put_fill(words, c.info.back, W, H, 0, 0, rgb555(255, 0, 0), 0, 0, W, H);
    assert(!client_upload(&c, 0, words, n));
    chip->stuck = true;
    {
        /* the bounded idle wait gives up (-ETIMEDOUT), which is the engine's error here (-EIO): the frontend ends the device for
         * this boot; the next request is refused */
        int first = client_submit(&c, 0, n), second;
        balanced();
        second = client_control(&c, S3V_DRM_CMD_IDLE);
        fprintf(stderr, "stuck engine: submit %d, then idle %d, faults %u qualified %d chip %s\n", first, second, fx.faults,
                (int)s3virge_3d_backend()->qualified(svc.device, 7), chip->error ? chip->error : "-");
        assert(first == -EIO && second < 0 && fx.faults == 1 && !chip->error);
    }
    balanced();
    assert(!s3virge_3d_backend()->qualified(svc.device, 7));                               /* the device is lost for this boot */
    chip->stuck = false;
    assert(!chip->error);
    {
        int stopped = s3virge_3d_drm_stop();
        (void)stopped;
        balanced();
    }
    assert(!chip->error);
    /* the owner may be retained: the retry closes it, then nothing is left */
    if (owner_rec.generation || fx.native) assert(!s3virge_3d_session_close());
    assert(!owner_rec.generation && !fx.native && !fx.heap && !fx.runs);
    s3v_screen_close();
    puts("s3v retained: a stuck engine is reported as the engine's error, the device is lost, the retained owner closes once it drains PASS");
}

/* fx-gpuhist round 26 (lead decisions 2 and the D3D7 Flip): PRESENT_PLANE of a leased client (BACK is the kernel's swap, FRONT
 * copies nothing), and the x1r5g5b5 frame on a 5:6:5 screen converted inside the swap: no BitBLT is issued, the screen holds
 * exactly drm_pixel_1555_to_0565 of the back plane inside the swap's rectangles and the old pixels elsewhere, the back plane is
 * read (the CPU view asserts the engine idle) and never changed. A 5:5:5 screen keeps the chip's BitBLT. */
static void screen_565(void)
{
    fb.mapped = chip->vram; fb.pitch = PITCH; fb.size = PITCH * H;
    fb.red_size = 5; fb.red_pos = 11; fb.green_size = 6; fb.green_pos = 5; fb.blue_size = 5;
}
static uint16_t screen_at(unsigned x, unsigned y) { return ((uint16_t *)chip->vram)[y * (PITCH / 2) + x]; }
static void convert_frames(void)
{
    struct client c;
    uint32_t words[128];
    unsigned n = 0;
    /* a lease on a 5:5:5 screen: PRESENT_PLANE BACK is the chip's BitBLT, FRONT nothing */
    up(0, 2);
    fb.mapped = chip->vram; fb.pitch = PITCH; fb.size = PITCH * H;
    fb.red_size = 5; fb.red_pos = 10; fb.green_size = 5; fb.green_pos = 5; fb.blue_size = 5;
    client_open(&c, 0x77, W, H, 0);
    n = put_fill(words, c.info.back, W, H, 0, 0, rgb555(0, 255, 0), 0, 0, W, H);
    run(&c, words, n);
    assert(drm_present_plane(&rec, &fb, CIUKI_DRM_FRONT) == 0 && chip->blits == 0 && screen_at(0, 0) == 0xa5a5);
    assert(drm_present_plane(&rec, &fb, CIUKI_DRM_BACK) == 0 && chip->blits == 1 && screen_at(0, 0) == rgb555(0, 255, 0));
    assert(drm_present_plane(&rec, &fb, 7) == -EINVAL);
    {
        struct ciuki_w32_render3d_args cl = args(CIUKI_DRM_CLOSE, 0x77, c.handle, 0);
        assert(!call(&cl, NULL));
    }
    assert(drm_present_plane(&rec, &fb, CIUKI_DRM_BACK) == -EACCES);            /* a closed client */
    down();
    /* a lease on a 5:6:5 screen: the swap converts, PRESENT_PLANE BACK and the CONTROL swap alike */
    up(0, 3);
    screen_565();
    client_open(&c, 0x77, W, H, 0);
    n = 0;
    n += put_fill(words + n, c.info.back, W, H, 0, 0, rgb555(0, 0, 255), 0, 0, W, H);
    n += put_state(words + n, c.info.depth, c.info.back, W, H);
    n += put_triangle(words + n, 100, 199, 50, 255, 0, 0);
    run(&c, words, n);
    {
        const unsigned blits = chip->blits, fills = chip->fills;
        assert(drm_present_plane(&rec, &fb, CIUKI_DRM_BACK) == 0);
        assert(chip->blits == blits && chip->fills == fills && !chip->error);     /* the engine copied nothing */
        for (unsigned y = 0; y < H; y += 7) for (unsigned x = 0; x < W; x += 3)
            assert(screen_at(x, y) == drm_pixel_1555_to_0565(client_pixel(&c, CIUKI_DRM_BACK, x, y)));
        assert(screen_at(W - 1, H - 1) == drm_pixel_1555_to_0565(rgb555(0, 0, 255)) && screen_at(110, 179) == 0xf800);
        assert(client_pixel(&c, CIUKI_DRM_BACK, 110, 179) == rgb555(255, 0, 0));      /* the plane itself is untouched */
    }
    n = put_fill(words, c.info.back, W, H, 0, 0, rgb555(255, 255, 255), 0, 0, W, H);
    run(&c, words, n);
    assert(!client_control(&c, S3V_DRM_CMD_SWAP) && screen_at(5, 5) == 0xffff && screen_at(W - 1, H - 1) == 0xffff);
    {
        struct ciuki_w32_render3d_args cl = args(CIUKI_DRM_CLOSE, 0x77, c.handle, 0);
        assert(!call(&cl, NULL));
    }
    down();
    puts("s3v retained: PRESENT_PLANE of a lease (BACK = the kernel swap, FRONT = nothing), and on a 5:6:5 screen the swap converts x1r5g5b5 to r5g6b5 itself: no BitBLT, every pixel pixman's PASS");
    /* a window on a 5:6:5 desktop: the swap per visible box converts, a repaint too; PRESENT_PLANE is not a window's */
    up(1, 3);
    screen_565();
    client_open(&c, 0x21, 200, 150, 1);
    struct render3d_window w;
    memset(&w, 0, sizeof w);
    w.x = 100; w.y = 60; w.count = 2; w.flags = R3D_WINDOW_RELEASE;
    w.box[0].x1 = 100; w.box[0].y1 = 60; w.box[0].x2 = 300; w.box[0].y2 = 100;
    w.box[1].x1 = 101; w.box[1].y1 = 100; w.box[1].x2 = 250; w.box[1].y2 = 210;      /* an odd screen x */
    assert(!s3virge_3d_backend()->drm_window_clip(svc.device, &w));
    n = 0;
    n += put_fill(words + n, c.info.back, 200, 150, 0, 0, rgb555(0, 0, 255), 0, 0, 200, 150);
    n += put_state(words + n, c.info.depth, c.info.back, 200, 150);
    n += put_triangle(words + n, 100, 100, 50, 255, 0, 0);
    run(&c, words, n);
    {
        const unsigned blits = chip->blits;
        assert(!s3v_present_window(&rec, &fb, CIUKI_DRM_BACK, &w) && chip->blits == blits);
        for (unsigned y = 0; y < H; ++y) for (unsigned x = 0; x < W; ++x) {
            bool in = (x >= 100 && x < 300 && y >= 60 && y < 100) || (x >= 101 && x < 250 && y >= 100 && y < 210);
            assert(screen_at(x, y) == (in ? drm_pixel_1555_to_0565(client_pixel(&c, CIUKI_DRM_BACK, x - 100, y - 60)) : 0xa5a5));
        }
        assert(screen_at(210, 140) == 0xf800);                                          /* the triangle, converted */
        n = put_fill(words, c.info.back, 200, 150, 0, 0, rgb555(255, 255, 0), 0, 0, 200, 150);
        run(&c, words, n);
        assert(!s3v_present_window(&rec, &fb, CIUKI_DRM_FRONT, &w) && screen_at(100, 60) == 0xffe0 && chip->blits == blits);
        struct render3d_window rp = w;
        rp.flags = R3D_WINDOW_RELEASE | R3D_WINDOW_REPAINT;
        memset(chip->vram + 60 * PITCH + 200, 0xa5, 2);                                 /* an exposure damaged (100, 60) */
        assert(!s3v_present_window(&rec, &fb, CIUKI_DRM_FRONT, &rp) && screen_at(100, 60) == 0xffe0 && chip->blits == blits);
        assert(drm_present_plane(&rec, &fb, CIUKI_DRM_BACK) == -EOPNOTSUPP && drm_present_plane(&rec, &fb, CIUKI_DRM_FRONT) == -EOPNOTSUPP);
    }
    {
        struct ciuki_w32_render3d_args cl = args(CIUKI_DRM_CLOSE, 0x21, c.handle, 0);
        assert(!call(&cl, NULL));
    }
    down();
    puts("s3v retained: a window on a 5:6:5 desktop: each visible box converted inside the swap (odd x too), repaints too, nothing outside, no BitBLT PASS");
}

int main(void)
{
    chip = calloc(1, sizeof *chip);
    assert(chip);
    lease_frame(0);
    lease_frame(5);
    front_frame();
    window_frame();
    convert_frames();
    pin_refusal();
    stuck_engine();
    free(chip);
    puts("s3v retained: PASS");
    return 0;
}
