/* SPDX-License-Identifier: MIT
 * Execute the actual physical owner entry/retirement boundaries. The shared
 * transaction/native providers and PCI/MMIO are models in this fixture;
 * their actual implementations have separate whole-server/OOM gates. No
 * unresolved symbols, privileged I/O or GPU code is executed. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef GPUHIST_PHYSICAL_S3V
#include "../../src/kernel/drivers/video/s3virge/driver.c"
#include "../../src/kernel/drivers/video/historical/dri_alias.c"
#include "../../src/kernel/drivers/video/historical/s3v_layout.c"
#include "../../src/kernel/drivers/video/historical/s3v_verify.c"
#include "../../src/kernel/drivers/video/historical/s3v_3d_owner.c"
#include "../../src/kernel/drivers/video/s3virge/dri_session.c"
unsigned gpuhist_s3v_sarea_offset(void) { return 2200; } /* sizeof(XF86DRISAREARec): 2 locks, 256 drawables, frame, context */
/* round 20: the ViRGE DRM frontend (s3v_3d_drm.c) is a consumer of this owner with its own gates
 * (tests/host/s3v_adapter_test.c, run by test_gpuhist_s3v_module.py); the owner's entry/retirement boundaries here
 * need only the two symbols driver.c names: no service attached, no client. */
int s3virge_3d_drm_stop(void) { return 0; }
const struct render3d_backend *s3virge_3d_backend(void) { return 0; }
#define OPEN s3virge_dri_open
#define OPEN_NATIVE(c) s3virge_dri_open_native(c, &native_layout)
#define NATIVE_PREPARE gpuhist_s3v_native_prepare
#define NATIVE_RELEASE gpuhist_s3v_native_release
#define CLOSE s3virge_dri_close
#define LIVE s3virge_dri_live
#define DESCRIBE s3virge_dri_describe
#define CURRENT s3virge_dri_current
#define EXIT s3virge_module_release
#define FAMILY gpuhist_s3v_owner_family
#define ATTACH gpuhist_s3v_native_attach
#define DETACH gpuhist_s3v_native_detach
#define MATCH gpuhist_s3v_native_matches
#define DDX(name) virge_ddx_##name
#define RECORD struct virge_ddx
#define FAULT s3v_port_fault
#define INFO s3v_port_info
#define RESTORE2D s3v_port_restore2d
#define PORT(name) s3v_port_##name
#define INFO_RECORD struct s3v_info
#define ARENA struct virge_arena
#define ARENA_FN(name) virge_arena_##name
#define DEVICE 0x5631u
#define VENDOR 0x5333u
#else
#include "../../src/kernel/drivers/video/trident/driver.c"
#include "../../src/kernel/drivers/video/historical/dri_alias.c"
#include "../../src/kernel/drivers/video/historical/trident_layout.c"
#include "../../src/kernel/drivers/video/historical/trident_3d_owner.c"
#include "../../src/kernel/drivers/video/trident/dri_session.c"
unsigned gpuhist_trident_sarea_offset(void) { return 2200; }
unsigned gpuhist_trident_sarea_bytes(void) { return 12; }
#define OPEN trident_dri_open
#define OPEN_NATIVE(c) trident_dri_open_native(c)
#define NATIVE_PREPARE gpuhist_trident_native_prepare
#define NATIVE_RELEASE gpuhist_trident_native_release
#define CLOSE trident_dri_close
#define LIVE trident_dri_live
#define DESCRIBE trident_dri_describe
#define CURRENT trident_dri_current
#define EXIT trident_module_exit
#define FAMILY gpuhist_trident_owner_family
#define ATTACH gpuhist_trident_native_attach
#define DETACH gpuhist_trident_native_detach
#define MATCH gpuhist_trident_native_matches
#define DDX(name) trident_ddx_##name
#define RECORD struct trident_ddx
#define FAULT trident_port_fault
#define INFO trident_port_info
#define RESTORE2D trident_port_restore2d
#define PORT(name) trident_port_##name
#define INFO_RECORD struct trident_info
#define ARENA struct trident_arena
#define ARENA_FN(name) trident_arena_##name
#define DEVICE 0x8500u
#define VENDOR 0x1023u
#endif

struct ciuki_boot_info g_boot;
static struct pci_func gpu, foreign_gpu;
static struct fb_device frame;
static struct resource resources[NCLAIMS + 1];
static const struct pci_func *current_gpu;
static const char *fault;
static bool dos, match = true, retain_open;
static unsigned opens, closes, touches, revokes, remaps, releases, native_record;
static int open_error, close_error;
static int delay_error;
static unsigned delays, safe_points, delay_total, delay_limit = 1000;
static bool lose_generation;
static bool restore_close, restore_lost_map;
static unsigned restore_calls, idle_calls, idle_fail_at;
static int restore_error, idle_error;
static bool exercise_restore_io;
static unsigned restore_io_failure;
static unsigned native_prepares, native_releases, embedded_native_record;
static int native_prepare_error, native_release_error;
#ifdef GPUHIST_PHYSICAL_S3V
static struct gpuhist_s3v_layout native_layout = {8192, 16384, 24576, 4096};
#endif
static unsigned complete_after;
static bool advance_clock, rewind_clock, lose_map, restore_busy;
static _Alignas(4096) uint8_t mmio[REGISTER_BYTES];
static uint8_t mmio_snapshot[REGISTER_BYTES];
static void hardware_complete(void)
{
#ifdef GPUHIST_PHYSICAL_S3V
    *(uint32_t *)(mmio + 0x8504) = 0x3000;
    *(uint32_t *)(mmio + 0x850c) = 0x200;
    *(uint32_t *)(mmio + 0x8588) = 0;
    *(uint32_t *)(mmio + 0x8594) = *(uint32_t *)(mmio + 0x8598) = 0;
#else
    *(uint32_t *)(mmio + 0x2120) = 0;
    *(uint32_t *)(mmio + 0x2300) = *(uint32_t *)(mmio + 0x2370) = 0;
#endif
}
static void hardware_busy(void)
{
#ifdef GPUHIST_PHYSICAL_S3V
    *(uint32_t *)(mmio + 0x8504) = 0x1000; /* FIFO empty but engine busy */
#else
    *(uint32_t *)(mmio + 0x2120) = 0x04000000; /* block-write busy */
#endif
}
#if defined(GPUHIST_PHYSICAL_S3V) && !defined(GPUHIST_PHYSICAL_NO_MASTER)
static unsigned masters;
static int master_error;
static bool master_lost;
int ciuki_agp_pci_master(const struct ciuki_agp_pci *p)
{
    assert(p && p->bus == gpu.bus && p->dev == gpu.dev && p->fn == gpu.fn &&
           p->vendor == gpu.vendor && p->device == gpu.device && p->header_type == gpu.header_type &&
           p->sub_vendor == gpu.sub_vendor && p->sub_device == gpu.sub_device &&
           p->class_code == gpu.class_code && p->subclass == gpu.subclass &&
           p->prog_if == gpu.prog_if && p->revision == gpu.revision);
    for (unsigned i = 0; i < 6; ++i) assert(p->bar[i] == gpu.bar[i]);
    ++masters;
    if (master_lost) ++resources[C_REGISTERS].generation;
    return master_error;
}
#endif
static struct gpuhist_dri_owner_config captured;
const struct gpuhist_dri_family FAMILY = {0};
int NATIVE_PREPARE(const struct gpuhist_dri_physical *p,
#ifdef GPUHIST_PHYSICAL_S3V
                   const struct gpuhist_s3v_layout *layout,
#endif
                   void **out)
{
    assert(p && out && !*out && !dri_gen() && p->port == state.ddx.port &&
        p->generation == state.generations[C_REGISTERS] && p->device == gpu.device &&
        p->register_token == (void *)state.mapped[C_REGISTERS]);
#ifdef GPUHIST_PHYSICAL_S3V
    assert(layout == &native_layout || layout == &session.layout);   /* round 18: the production session's plan */
#endif
    ++native_prepares;
    if (native_prepare_error) return native_prepare_error;
    *out = &embedded_native_record;
    return 0;
}
int NATIVE_RELEASE(void *ctx)
{
    assert(ctx == &embedded_native_record && !dri_gen());
    ++native_releases;
    return native_release_error;
}

/* Unrelated activation/provider services are linked explicitly. Reaching
 * one means the guard failed; no unresolved-symbol or success stubs hide it. */
static _Noreturn void unexpected(void) { fputs("Unexpected physical owner service\n", stderr); abort(); }
volatile uint64_t g_ticks;
bool g_cpu_tsc;
uint64_t g_tsc_per_ms;
uint64_t ktime_cycles(void) { unexpected(); }
int udelay(uint32_t us)
{
    assert(us && us <= 1000);
    ++delays;
    if (delay_error) return delay_error;
    if (us > delay_limit) return -EINVAL;
    delay_total += us;
    return 0;
}
void kpreempt_point(void)
{
    ++safe_points;
    if (lose_generation) ++resources[C_REGISTERS].generation;
    if (advance_clock) ++g_ticks;
    if (rewind_clock) --g_ticks;
    if (lose_map) state.mapped[C_REGISTERS] = NULL;
    if (complete_after && safe_points == complete_after) hardware_complete();
}
void klog(const char *fmt, ...) { unexpected(); }
int kvsnprintf(char *buf, size_t size, const char *fmt, va_list args) { unexpected(); }
unsigned pci_count(void) { unexpected(); }
const struct pci_func *pci_get(unsigned i) { unexpected(); }
const struct resource *registry_get(unsigned i) { unexpected(); }
int registry_claim(enum res_type t, uint32_t first, uint32_t end, const char *owner, bool shared) { unexpected(); }
int registry_activate(int h, gen_t g) { unexpected(); }
void *vmm_replace_framebuffer(void *w, uint32_t cap, uint32_t phys, uint32_t bytes) { unexpected(); }
bool vmm_cache_alias_ok(uint32_t phys, uint32_t bytes, uint32_t flags) { unexpected(); }
int display_fullscreen_checkpoint(const char *step, int result) { unexpected(); }
bool display_accel_disabled(const char **why) { unexpected(); }
const struct display_driver *display_driver_select(const struct fb_device *f,
    const struct display_driver *const *drivers, unsigned count, const struct pci_func **owner) { unexpected(); }
int fbdev_accel_probe(const struct fb_device *f, int (*probe)(void *), void *ctx) { unexpected(); }
int video_cursor_test(const struct accel_ops *ops, uint64_t time, bool (*cb)(void *), void *ctx) { unexpected(); }
void video_hardware_io(struct video_native *s, void *mmio) { unexpected(); }
void video_pause(void *ctx, int (*cb)(void *), void *arg) { unexpected(); }
int video_marker_begin(struct video_native *s, struct vfs *v) { unexpected(); }
int video_marker_end(struct video_native *s, struct vfs *v) { unexpected(); }
int video_marker_failed(struct video_native *s, struct vfs *v) { unexpected(); }
void video_snapshot(struct video_native *s, struct ciuki_accel_info *out) { unexpected(); }
bool video_summary(struct video_native *s, bool *r, bool *u, const char **why) { unexpected(); }
uint32_t swdib_pack(const struct fb_device *f, uint32_t c) { unexpected(); }
void swdib_fill(const struct fb_device *f, const struct fb_rect *r, uint32_t c) { unexpected(); }
void swdib_copy(const struct fb_device *f, const struct fb_rect *r, int32_t x, int32_t y) { unexpected(); }
void swdib_pattern(const struct fb_device *f, const struct fb_rect *r, const uint8_t b[8], uint32_t fg, uint32_t bg) { unexpected(); }
void INFO(const struct xddx *p, INFO_RECORD *info) { unexpected(); }
void *ARENA_FN(alloc)(ARENA *a, size_t bytes) { unexpected(); }
void ARENA_FN(free)(ARENA *a, void *p) { unexpected(); }
int ARENA_FN(reserve)(ARENA *a) { unexpected(); }
void ARENA_FN(trim)(ARENA *a) { unexpected(); }
bool DDX(device)(uint16_t vendor, uint16_t device) { unexpected(); }
bool DDX(describe)(uint16_t device, const struct fb_device *f, uint32_t bytes,
                   struct xddx_layout *l, struct xddx_mode *m) { unexpected(); }
bool DDX(app_mode)(uint16_t device, unsigned w, unsigned h, unsigned bpp, unsigned pitch,
                   uint32_t bytes, struct xddx_layout *l, struct xddx_mode *m) { unexpected(); }
int DDX(start)(RECORD *d, const struct xddx_pci *p, const struct fb_device *f, uint32_t bytes, bool cursor) { unexpected(); }
unsigned DDX(capabilities)(const RECORD *d) { unexpected(); }
int DDX(lease_begin)(RECORD *d, const struct xddx_pci *p, unsigned w, unsigned h,
                      unsigned bpp, unsigned pitch, uint32_t bytes, bool cursor) { unexpected(); }
int DDX(lease_end)(RECORD *d) { unexpected(); }

const struct pci_func *display_driver_owner(void) { return current_gpu; }
const struct fb_device *fbdev_get(void) { return &frame; }
bool display_dos_fullscreen_active(void) { return dos; }
bool registry_valid(int h, gen_t g)
{ return h >= 0 && h <= NCLAIMS && resources[h].generation == g && resources[h].state == RS_ACTIVE; }
int registry_quiesce(int h, gen_t g, registry_idle_proof_fn proof)
{
    assert(!dri_gen() && !dri_op() && registry_valid(h, g));
    assert(proof(h, g)); resources[h].state = RS_QUIESCING; return 0;
}
int registry_release(int h, gen_t g)
{ assert(resources[h].generation == g && resources[h].state == RS_QUIESCING); resources[h].state = RS_RELEASED; return 0; }
int registry_quarantine(int h, gen_t g) { (void)h; (void)g; assert(false); return -EIO; }
void *vmm_reserve_mmio(uint32_t bytes) { assert(bytes); ++remaps; return (void *)0x100000u; }
void *vmm_replace_mmio(void *w, uint32_t cap, uint32_t phys, uint32_t bytes)
{ (void)phys; assert(w && cap == bytes); ++remaps; return w; }
void vmm_revoke_mmio(void *w, uint32_t bytes)
{ assert(w && bytes && !dri_gen() && !dri_op()); ++revokes; }
void vmm_release_mmio(void *w, uint32_t bytes) { assert(w && bytes); ++releases; }
#ifndef GPUHIST_PHYSICAL_S3V
/* fx-tridentxp round 3: the DRM frontend (trident_3d_drm.c) has its own gates (gpuhist_trident_unified_test,
 * trident_adapter_test). This boundary test never opens a frontend request, so every service only the frontend
 * reaches is an unexpected call. */
#include "../../src/kernel/drivers/video/historical/trident_verify.c"
#include "../../src/kernel/drivers/video/historical/trident_xp_verify.c"
#include "../../src/kernel/drivers/video/historical/trident_xp_dma.c"
/* The 3D attempt marker's file I/O (round 3) runs only from the DRM frontend, which this test never calls. */
int vfs_table_init(struct vfs *v, struct vfs_table *t, unsigned d) { (void)v; (void)t; (void)d; unexpected(); }
void vfs_table_destroy(struct vfs_table *t) { (void)t; unexpected(); }
int vfs_open(struct vfs_table *t, const char *p, unsigned f, enum vfs_share s, uint8_t a)
{ (void)t; (void)p; (void)f; (void)s; (void)a; unexpected(); }
int vfs_close(struct vfs_table *t, int h) { (void)t; (void)h; unexpected(); }
int vfs_write(struct vfs_table *t, int h, const void *b, size_t n, size_t *d) { (void)t; (void)h; (void)b; (void)n; (void)d; unexpected(); }
int vfs_truncate(struct vfs_table *t, int h, uint64_t n) { (void)t; (void)h; (void)n; unexpected(); }
int vfs_commit(struct vfs_table *t, int h) { (void)t; (void)h; unexpected(); }
int vfs_stat(struct vfs_table *t, const char *p, struct fat_entry *e) { (void)t; (void)p; (void)e; unexpected(); }
/* XP sessions only (round 3): bus mastering through the retained server's trusted scope, after open */
static unsigned xp_server_scopes, xp_bus_masters;
static int xp_bus_master_error;
int gpuhist_dri_transport_enter_server(struct gpuhist_dri_transport *t)
{ assert(t && state.pci.device == 0x9910 && !xp_server_scopes); ++xp_server_scopes; return 0; }
int gpuhist_dri_transport_leave(struct gpuhist_dri_transport *t) { assert(t && xp_server_scopes == 1); xp_server_scopes = 0; return 0; }
int dri1_server_bus_master(struct dri1_server *s) { assert(s && xp_server_scopes == 1); ++xp_bus_masters; return xp_bus_master_error; }
struct task *g_current;
int trident_3d_drm_stop(void) { return 0; }
const struct render3d_backend *trident_3d_backend(void) { return NULL; }
int fbdev_render3d_enter(uint32_t generation) { (void)generation; unexpected(); }
void fbdev_render3d_leave(void) { unexpected(); }
void *vmm_alias_write_combined(void *w, uint32_t cap, uint32_t phys, uint32_t bytes) { (void)w; (void)cap; (void)phys; (void)bytes; unexpected(); }
void framebuffer_write_drain(void) { unexpected(); }
#endif
bool video_cpu_ready(void *ctx) { return ((struct video_native *)ctx)->cpu_safe; }
int video_sync(void *ctx) { (void)ctx; ++touches; return 0; }
int video_stop(void *ctx) { (void)ctx; ++touches; return 0; }
int video_fault(struct video_native *s, const char *why, int e) { (void)s; (void)why; ++touches; return e; }
const char *FAULT(const struct xddx *p) { assert(p); return fault; }
void DDX(close)(RECORD *d) { (void)d; ++touches; }
int DDX(sync)(RECORD *d) { (void)d; ++touches; return 0; }
int DDX(stop)(RECORD *d) { (void)d; ++touches; return 0; }
bool DDX(quiet)(const RECORD *d) { (void)d; ++touches; return true; }
int DDX(fill)(RECORD *d, const struct fb_rect *r, uint32_t c)
{ (void)d; (void)r; (void)c; ++touches; return 0; }
int DDX(copy)(RECORD *d, const struct fb_rect *r, int32_t x, int32_t y)
{ (void)d; (void)r; (void)x; (void)y; ++touches; return 0; }
int DDX(pattern)(RECORD *d, const struct fb_rect *r, const uint8_t b[8], uint32_t f, uint32_t c)
{ (void)d; (void)r; (void)b; (void)f; (void)c; ++touches; return 0; }
int DDX(cursor_set)(RECORD *d, const struct accel_cursor *c) { (void)d; (void)c; ++touches; return 0; }
int DDX(cursor_move)(RECORD *d, int32_t x, int32_t y) { (void)d; (void)x; (void)y; ++touches; return 0; }
int DDX(cursor_show)(RECORD *d, bool show) { (void)d; (void)show; ++touches; return 0; }
int DDX(dpms)(RECORD *d, int m) { (void)d; (void)m; ++touches; return 0; }
/* fx-followups7 (item 6): the port entries the owner's offscreen/flip path has called since
 * 745fa6515 (fx-hlaccel round 2 part 3, which added s3v_port_* and trident_port_*
 * {resident_rows, adjust_frame, wait_vblank} and their callers in s3virge/driver.c and
 * trident/driver.c, wait_vblank/flip/resident_release, without a fixture update here). They are
 * port-boundary calls like the DDX ones above: no hardware, a counted touch, success. */
int PORT(resident_rows)(struct xddx *p, unsigned rows) { (void)p; (void)rows; ++touches; return 0; }
int PORT(adjust_frame)(struct xddx *p, unsigned row) { (void)p; (void)row; ++touches; return 0; }
int PORT(wait_vblank)(struct xddx *p) { (void)p; ++touches; return 0; }

bool MATCH(void *ctx, struct xddx *p, unsigned device, unsigned bus, unsigned slot, unsigned function)
{
    assert((ctx == &native_record || ctx == &embedded_native_record) && p == state.ddx.port && device == gpu.device &&
           bus == gpu.bus && slot == gpu.dev && function == gpu.fn);
    return match;
}
int ATTACH(void *ctx, struct dri1_server *s, struct gpuhist_dri_transport *t)
{ (void)ctx; (void)s; (void)t; assert(false); return -EIO; }
int DETACH(void *ctx) { (void)ctx; assert(false); return -EIO; }
int RESTORE2D(struct xddx *p)
{
    assert(p == state.ddx.port && state.dri->closing && state.dri->operating &&
           !state.dri->device.platform && !state.dri->server.device && !state.dri->native_pending &&
           state.dri_restoring);
    ++restore_calls;
    if (restore_busy) hardware_busy();
    assert(CLOSE() == -EBUSY && release() == -EBUSY && stop(&state.native) == -EBUSY);
    if (exercise_restore_io) {
        /* These are the original trusted native service entries, including
         * byte/word accesses. They must work on the retained map after
         * registry loss, and latch a void callback's failure for the owner. */
        sv_write(NULL, 0x2150, 32, 0x12345678);
        assert(sv_read(NULL, 0x2150, 32) == 0x12345678);
        sv_write(NULL, 0x2154, 16, 0x9abc);
        sv_write(NULL, 0x2156, 8, 0xde);
        assert(sv_read(NULL, 0x2154, 16) == 0x9abc && sv_read(NULL, 0x2156, 8) == 0xde);
        assert(port_owned(CIUKI_VGA_COLOR_FIRST) && port_owned(CIUKI_VGA_MONO_FIRST));
        switch (restore_io_failure) {
        case 1: sv_delay(NULL, 1); break; /* udelay error */
        case 2: sv_write(NULL, 0x2151, 16, 0); break; /* unaligned */
        case 3: assert(!port_owned(0x80)); break;
        case 4: sv_delay(NULL, DRI1_DMA_WAIT_US + 1); break;
        case 5: assert(sv_read(NULL, REGISTER_BYTES, 32) == UINT32_MAX); break;
        case 6: sv_write(NULL, 0x2150, 24, 0); break;
        }
        sv_write(NULL, 0x2158, 32, 0xabcdef01); /* refused after any failure */
    }
    return restore_error;
}
static int full_idle(void *ctx)
{
    assert(ctx == &native_record && state.dri->closing && state.dri->operating);
    ++idle_calls;
    if (restore_lost_map) state.mapped[C_REGISTERS] = NULL;
    return idle_calls == idle_fail_at ? idle_error : 0;
}
int gpuhist_dri_owner_open(struct gpuhist_dri_owner *o, const struct gpuhist_dri_owner_config *c)
{
    assert(o == state.dri && !o->generation && !state.native.cpu_safe &&
           !memcmp(&c->family, &FAMILY, sizeof(FAMILY)));
    ++opens; captured = *c;
    o->hardware = c->hardware; o->native = c->native;
    o->generation = c->dma.generation; o->operating = true;
    unsigned before = touches + revokes + remaps + releases;
    assert(CLOSE() == -EBUSY && release() == -EBUSY && stop(&state.native) == -EBUSY);
    assert(window(C_REGISTERS, c->server.registers, REGISTER_BYTES) == -EBUSY);
    assert(!lease_idle(0, 0) && !cpu_ready(&state.native) && !CURRENT());
    EXIT();
    assert(touches + revokes + remaps + releases == before);
    o->operating = false;
    if (open_error && !retain_open) memset(o, 0, sizeof(*o));
    if (open_error && retain_open) o->closing = true;
    return open_error;
}
int gpuhist_dri_owner_close(struct gpuhist_dri_owner *o)
{
    assert(o == state.dri);
    ++closes;
    if (o->operating) return -EBUSY;
    if (!o->generation) return 0;
    assert(state.acquired && state.mapped[C_REGISTERS] && state.ddx.screen);
    if (close_error) { o->closing = true; return close_error; }
    if (restore_close) {
        o->closing = o->operating = o->restore_pending = true;
        int e = o->native.restore2d(o->native.ctx);
        o->operating = false;
        if (e) return e;
    }
    memset(o, 0, sizeof(*o)); return 0;
}

static void reset(void)
{
    memset(&state, 0, sizeof(state));
#ifdef GPUHIST_PHYSICAL_S3V
    state.view_claim = -1;   /* the boot value (round 20: no CPU view claim of the DRM frontend yet) */
#endif
    memset(resources, 0, sizeof(resources));
    for (unsigned i = 0; i <= NCLAIMS; ++i)
        resources[i] = (struct resource){.generation = 100u + i, .state = RS_ACTIVE};
    for (unsigned i = 0; i < NCLAIMS; ++i) {
        state.claims[i] = (int)i; state.generations[i] = resources[i].generation;
    }
    memset(mmio, 0, sizeof(mmio));
    hardware_complete();
    state.mapped[C_REGISTERS] = mmio;
    state.windows[C_REGISTERS] = mmio;
    state.acquired = true; state.vram = 8u << 20;
    gpu = (struct pci_func){.vendor = VENDOR, .device = DEVICE, .command = 3,
                            .bus = 2, .dev = 3, .fn = 1, .bar = {0xe0000000, 0xf0000000}};
    current_gpu = state.dri_adapter = &gpu;
    state.pci = (struct xddx_pci){.vendor = VENDOR, .device = DEVICE, .bar0 = gpu.bar[0],
                                .bar = {gpu.bar[0], gpu.bar[1]}};
    frame = (struct fb_device){.handle = NCLAIMS, .generation = resources[NCLAIMS].generation,
                              .phys = gpu.bar[0], .mapped = (uint8_t *)0x200000u};
    state.native.fb = frame; state.native.ready = state.native.touched = true;
    state.native.cpu_safe = true; state.native.cursor_available = true;
    state.ddx.port = (struct xddx *)0x300000u; state.ddx.screen = true;
    open_error = close_error = 0; retain_open = false; match = true; dos = false; fault = NULL;
    touches = opens = closes = revokes = remaps = releases = 0;
    delays = safe_points = delay_total = 0;
    delay_error = 0; delay_limit = 1000; lose_generation = false;
    restore_close = restore_lost_map = false;
    restore_calls = idle_calls = idle_fail_at = 0; restore_error = idle_error = 0;
    exercise_restore_io = false; restore_io_failure = 0;
    complete_after = 0;
    native_prepares = native_releases = 0;
    native_prepare_error = native_release_error = 0;
    advance_clock = rewind_clock = lose_map = restore_busy = false;
    g_ticks = 0; g_cpu_tsc = false; g_tsc_per_ms = 0;
}
static int resource_pin(void *ctx, unsigned owner, unsigned generation,
                        const uint32_t *words, unsigned count, const void *sarea,
                        unsigned bytes, void **pin) { unexpected(); }
static int resource_unpin(void *ctx, void *pin) { unexpected(); }
static struct gpuhist_dri_owner_config config(void)
{
    return (struct gpuhist_dri_owner_config){.budget = 1024u * 1024,
        .hardware = {.live = LIVE, .pin_resources = resource_pin, .unpin_resources = resource_unpin},
        .dma = {.generation = state.generations[C_REGISTERS], .register_token = (void *)state.mapped[C_REGISTERS],
                .register_bytes = REGISTER_BYTES},
        .server = {.generation = state.generations[C_REGISTERS], .framebuffer = gpu.bar[0],
                   .framebuffer_bytes = state.vram, .register_bytes = REGISTER_BYTES,
#ifdef GPUHIST_PHYSICAL_S3V
                   .registers = gpu.bar[0] + 0x1000000u},
#else
                   .registers = gpu.bar[1]},
#endif
        .native = {.ctx = &native_record, .attach = ATTACH, .detach = DETACH}};
}
static void refusal(void)
{
    assert(LIVE(NULL, state.generations[C_REGISTERS]) == -EACCES);
    struct gpuhist_dri_physical physical;
    memset(&physical, 0x55, sizeof(physical));
    assert(DESCRIBE(&physical) == -EACCES && !physical.port && !physical.generation);
    struct gpuhist_dri_owner_config c = config();
    assert(OPEN(&c) == -EACCES && !opens && !dri_gen());
}
static void admission(void)
{
    reset(); struct gpuhist_dri_owner_config c = config();
    assert(OPEN(NULL) == -EINVAL && !opens);
    struct gpuhist_dri_physical physical;
    assert(DESCRIBE(NULL) == -EINVAL && !DESCRIBE(&physical));
    assert(physical.port == state.ddx.port && physical.register_token == c.dma.register_token &&
           physical.generation == c.dma.generation && physical.registers == c.server.registers &&
           physical.register_bytes == REGISTER_BYTES && physical.framebuffer == gpu.bar[0] &&
           physical.framebuffer_bytes == state.vram && physical.device == gpu.device &&
           physical.bus == gpu.bus && physical.slot == gpu.dev && physical.function == gpu.fn);
    assert(!LIVE(NULL, c.dma.generation) && LIVE(NULL, 0) == -EACCES);
    for (unsigned i = 0; i <= NCLAIMS; ++i) {
        resources[i].generation++; refusal(); resources[i].generation--;
        resources[i].state = RS_QUIESCING; refusal(); resources[i].state = RS_ACTIVE;
    }
    dos = true; refusal(); dos = false;
    state.native.quarantined = true; refusal(); state.native.quarantined = false;
    state.native.ready = false; refusal(); state.native.ready = true;
    state.native.pause = video_sync; refusal(); state.native.pause = NULL;
    state.ddx.screen = false; refusal(); state.ddx.screen = true;
    state.ddx.lease = true; refusal(); state.ddx.lease = false;
    fault = "lost_engine"; refusal(); fault = NULL;
    foreign_gpu = gpu; current_gpu = &foreign_gpu; refusal(); current_gpu = &gpu;
    gpu.command = 0; refusal(); gpu.command = 3;
    gpu.bar[0] += 4096; refusal(); gpu.bar[0] -= 4096;
    frame.generation++; refusal(); frame.generation--;
    state.acquired = false; refusal(); state.acquired = true;
    for (unsigned i = 0; i < 3; ++i) {
        int claim = state.claims[i]; state.claims[i] = -1; refusal(); state.claims[i] = claim;
    }
    frame.pitch++; refusal(); frame.pitch--;
    frame.width++; refusal(); frame.width--;
    for (unsigned i = 0; i < 10; ++i) {
        struct gpuhist_dri_owner_config bad = c;
        switch (i) {
        case 0: bad.budget = 0; break;
        case 1: bad.storage = (const struct linuxdrm_platform *)1; break;
        case 2: bad.hardware.live = NULL; break;
        case 3: bad.server.generation++; break;
        case 4: bad.dma.register_token = NULL; break;
        case 5: bad.dma.register_bytes--; break;
        case 6: bad.server.registers += 4096; break;
        case 7: bad.server.framebuffer_bytes--; break;
        case 8: bad.native.attach = NULL; break;
        case 9: bad.native.detach = NULL; break;
        }
        assert(OPEN(&bad) == -EINVAL && !opens && !dri_gen());
    }
    match = false; assert(OPEN(&c) == -EINVAL && !opens); match = true;
    gpu.device = state.pci.device = 0xffff;
    assert(OPEN(&c) == -EOPNOTSUPP && !opens && state.native.cpu_safe);
    gpu.device = state.pci.device = DEVICE;
    state.native.cpu_safe = false; assert(OPEN(&c) == -EINVAL && !opens); state.native.cpu_safe = true;
    assert(!OPEN(&c) && opens == 1 && CURRENT() == state.dri && !cpu_ready(&state.native));
    assert(DESCRIBE(&physical) == -EBUSY && !physical.port && !physical.generation);
    assert(OPEN(&c) == -EBUSY && opens == 1);
    c.budget = 0; assert(captured.budget == 1024u * 1024);
    assert(!CLOSE() && !CURRENT() && cpu_ready(&state.native));
}
static int resource_verify(void *ctx, unsigned owner, unsigned generation,
                           const uint32_t *words, unsigned count, const void *sarea, unsigned bytes)
{ unexpected(); }
static int alias_revoke(void *ctx, unsigned owner) { unexpected(); }
static struct gpuhist_dri_owner_config native_config(void)
{
    struct gpuhist_dri_owner_config c = config();
    c.hardware.ctx = &native_record;
    c.hardware.verify = resource_verify;
    c.hardware.revoke = alias_revoke;
    /* The factory supplies its own native identity and callbacks. */
    memset(&c.native, 0xff, sizeof(c.native));
    return c;
}
static void native_setup(void)
{
    reset(); struct gpuhist_dri_owner_config c = native_config();
    assert(OPEN_NATIVE(NULL) == -EINVAL && !native_prepares);
    c.hardware.verify = NULL;
    assert(OPEN_NATIVE(&c) == -EINVAL && !native_prepares && !opens);
    c = native_config(); c.hardware.revoke = NULL;
    assert(OPEN_NATIVE(&c) == -EINVAL && !native_prepares && !opens);
    c = native_config(); c.hardware.pin_resources = NULL;
    assert(OPEN_NATIVE(&c) == -EINVAL && !native_prepares && !opens);
    c = native_config(); c.hardware.unpin_resources = NULL;
    assert(OPEN_NATIVE(&c) == -EINVAL && !native_prepares && !opens);
    c = native_config(); dos = true;
    assert(OPEN_NATIVE(&c) == -EACCES && !native_prepares && !opens); dos = false;
    native_prepare_error = -ENOMEM;
    assert(OPEN_NATIVE(&c) == -ENOMEM && native_prepares == 1 && !native_releases &&
        !state.dri_native && state.native.cpu_safe && !opens);
    native_prepare_error = 1;
    assert(OPEN_NATIVE(&c) == -EIO && native_prepares == 2 && !state.dri_native);
    native_prepare_error = 0;
    c.server.generation++;
    assert(OPEN_NATIVE(&c) == -EINVAL && native_prepares == 3 && native_releases == 1 &&
        !state.dri_native && !opens && state.native.cpu_safe);
    c = native_config();
    assert(!OPEN_NATIVE(&c) && state.dri_native == &embedded_native_record &&
        captured.native.ctx == &embedded_native_record && captured.native.attach == ATTACH &&
        captured.native.detach == DETACH && captured.native.restore2d == dri_restore2d &&
        captured.hardware.ctx == &native_record && captured.hardware.verify == resource_verify &&
        captured.hardware.revoke == alias_revoke && captured.hardware.pin_resources == resource_pin &&
        captured.hardware.unpin_resources == resource_unpin && !cpu_ready(&state.native));
    unsigned prepared = native_prepares;
    struct gpuhist_dri_physical p;
    assert(OPEN_NATIVE(&c) == -EBUSY && OPEN(&c) == -EBUSY && DESCRIBE(&p) == -EBUSY &&
        native_prepares == prepared);
    close_error = -ETIMEDOUT;
    assert(CLOSE() == -ETIMEDOUT && state.dri_native && native_releases == 1 && !cpu_ready(&state.native));
    close_error = 0;
    assert(!CLOSE() && !state.dri_native && native_releases == 2 && cpu_ready(&state.native));
    assert(!CLOSE() && native_releases == 2);

    /* Failed open before native attach must keep the same reservation when
     * the shared transaction cannot roll back; a second setup never resets it. */
    reset(); c = native_config(); open_error = -ENOMEM; retain_open = true;
    assert(OPEN_NATIVE(&c) == -ENOMEM && state.dri_native && dri_gen() && !native_releases);
    assert(OPEN_NATIVE(&c) == -EBUSY && native_prepares == 1);
    ++resources[C_REGISTERS].generation;
    close_error = -EBUSY;
    assert(CLOSE() == -EBUSY && state.dri_native && !native_releases);
    close_error = 0;
    assert(!CLOSE() && !state.dri_native && native_releases == 1);

    reset(); c = native_config(); open_error = -ENOMEM;
    assert(OPEN_NATIVE(&c) == -ENOMEM && !state.dri_native && native_releases == 1 && state.native.cpu_safe);
    /* An unexpected native-release refusal also retains CPU/mode exclusion
     * after the DMA transaction has gone, without rerunning native setup. */
    native_release_error = -EBUSY;
    assert(OPEN_NATIVE(&c) == -ENOMEM && state.dri_native && !dri_gen() && !cpu_ready(&state.native));
    assert(OPEN(&c) == -EBUSY && OPEN_NATIVE(&c) == -EBUSY && DESCRIBE(&p) == -EBUSY);
    assert(window(C_REGISTERS, c.server.registers, REGISTER_BYTES) == -EBUSY && !lease_idle(0, 0));
    assert(CLOSE() == -EBUSY && state.dri_native);
    native_release_error = 0;
    assert(!CLOSE() && !state.dri_native && cpu_ready(&state.native));
}
#ifdef GPUHIST_PHYSICAL_S3V
/* Round 18: the production caller of s3virge_dri_open_native. */
static void mode(unsigned vram, unsigned w, unsigned h, unsigned pitch, unsigned bpp)
{
    state.vram = vram;
    frame.width = w; frame.height = h; frame.pitch = pitch; frame.bpp = bpp; frame.size = pitch * h;
    state.native.fb = frame;
}
static void session_flow(void)
{
    reset(); mode(4u << 20, 640, 480, 1280, 16);
    assert(!s3virge_3d_session() && !s3virge_3d_session_close());
    assert(!s3virge_3d_session_open(0));
    const struct gpuhist_s3v_3d *s = s3virge_3d_session();
    assert(s && s == &session && s->planned && opens == 1 && state.dri_native && dri_gen() == 100u + C_REGISTERS);
    struct gpuhist_dri_owner_config *c = &captured;
    struct dri1_dma_platform providers = {0};
    struct gpuhist_s3v_3d probe = {0};
    gpuhist_s3v_3d_providers(&probe, &providers);
    assert(c->storage == NULL && c->hardware.ctx == &session && c->hardware.live == LIVE &&
        c->hardware.verify == providers.verify && c->hardware.revoke == providers.revoke &&
        c->hardware.pin_resources == providers.pin_resources && c->hardware.unpin_resources == providers.unpin_resources);
    /* measured budget, DMA and server records from the plan, never from a client */
    assert(c->budget == gpuhist_s3v_3d_budget(S3V_DMA_BUF_NR, S3V_DMA_BUF_SZ, sizeof(drm_s3v_sarea_t), GPUHIST_S3V_3D_FAMILY_BYTES));
    assert(c->dma.generation == s->generation && c->dma.buffers == 16 && c->dma.bytes == 65536 &&
        c->dma.sarea_offset == 2200 && c->dma.sarea_bytes == sizeof(drm_s3v_sarea_t) &&
        c->dma.register_token == (void *)mmio && c->dma.register_bytes == REGISTER_BYTES && c->dma.register_handle == 0x1000);
    assert(c->server.generation == s->generation && c->server.owner == 0x53330001u && c->server.framebuffer == gpu.bar[0] &&
        c->server.framebuffer_bytes == 4u << 20 && c->server.registers == gpu.bar[0] + 0x1000000u &&
        !strcmp(c->server.driver, "s3v") && !strcmp(c->server.busid, "PCI:2:3:1") && c->server.version->major == 2);
    const drm_s3v_init_t *i = c->init;
    assert(i && i->func == S3V_INIT_DMA && i->pcimode == 1 && i->mmio_offset == 0x1000 && i->sarea_priv_offset == 2200 &&
        i->front_offset == 0 && i->front_width == 640 && i->front_height == 480 && i->front_pitch == 1280 &&
        i->back_offset == s->layout.back && i->depth_offset == s->layout.depth && i->texture_offset == s->layout.texture &&
        i->back_pitch == 1280 && i->depth_pitch == 1280 && i->back_width == 640 && i->depth_height == 480);
    assert(s->layout.texture_bytes == 640u * 1024 && !(s->layout.back & 4095) && s->layout.back >= 614400);
    /* a second session, a close that fails, then the proof */
    assert(s3virge_3d_session_open(0) == -EBUSY && opens == 1);
    close_error = -ETIMEDOUT;
    assert(s3virge_3d_session_close() == -ETIMEDOUT && s3virge_3d_session() && state.dri_native);
    close_error = 0;
    assert(!s3virge_3d_session_close() && !s3virge_3d_session() && !state.dri_native && !session.planned);
    /* refusals before the owner is entered: not the exact chip's 16 bit 2/4 MiB board, or no room */
    for (unsigned k = 0; k < 4; ++k) {
        reset();
        if (k == 0) mode(8u << 20, 640, 480, 1280, 16);
        if (k == 1) mode(4u << 20, 640, 480, 2560, 32);
        if (k == 2) mode(4u << 20, 1024, 768, 2048, 16);
        if (k == 3) { mode(4u << 20, 640, 480, 1280, 16); gpu.device = 0x8a01; }
        unsigned before = opens;
        assert(s3virge_3d_session_open(0) && opens == before && !s3virge_3d_session() && !state.dri_native);
        assert(!s3virge_3d_session_close());
    }
    /* an open the owner refuses and rolled back leaves nothing, and may be retried */
    reset(); mode(4u << 20, 640, 480, 1280, 16); open_error = -ENOMEM;
    assert(s3virge_3d_session_open(0) == -ENOMEM && !s3virge_3d_session() && !state.dri_native && native_releases == 1);
    open_error = 0;
    assert(!s3virge_3d_session_open(0) && !s3virge_3d_session_close());
    /* a retained owner whose close also fails keeps the session record (its providers live in it) until the close
     * is proved; an owner whose first close succeeds leaves nothing */
    reset(); mode(4u << 20, 640, 480, 1280, 16); open_error = -ENOMEM; retain_open = true;
    assert(s3virge_3d_session_open(0) == -ENOMEM && !state.dri_native && !dri_gen() && !session.planned && !open_pending);
    reset(); mode(4u << 20, 640, 480, 1280, 16); open_error = -ENOMEM; retain_open = true; close_error = -EBUSY;
    assert(s3virge_3d_session_open(0) == -ENOMEM && state.dri_native && dri_gen() && session.planned && open_pending);
    assert(s3virge_3d_session_open(0) == -EBUSY && s3virge_3d_session());
    assert(s3virge_3d_session_close() == -EBUSY && session.planned);
    close_error = 0;
    assert(!s3virge_3d_session_close() && !session.planned && !state.dri_native && !open_pending);
    reset();
}
#else
static void mode(unsigned vram, unsigned w, unsigned h, unsigned pitch, unsigned bpp)
{
    state.vram = vram;
    frame.width = w; frame.height = h; frame.pitch = pitch; frame.bpp = bpp; frame.size = pitch * h;
    state.native.fb = frame;
}
static void session_flow(void)
{
    reset(); mode(8u << 20, 640, 480, 1280, 16);
    assert(!trident_3d_session() && !trident_3d_session_close());
    assert(!trident_3d_session_open());
    const struct gpuhist_trident_3d *s = trident_3d_session();
    assert(s && s == &session && s->planned && opens == 1 && state.dri_native && dri_gen() == 100u + C_REGISTERS);
    const struct gpuhist_dri_owner_config *c = &captured;
    struct dri1_dma_platform providers = {0};
    struct gpuhist_trident_3d probe = {0};
    gpuhist_trident_3d_providers(&probe, &providers);
    assert(c->storage == NULL && c->hardware.ctx == &session && c->hardware.live == LIVE &&
        c->hardware.verify == providers.verify && c->hardware.revoke == providers.revoke &&
        c->hardware.pin_resources == providers.pin_resources && c->hardware.unpin_resources == providers.unpin_resources);
    assert(c->budget == gpuhist_trident_3d_budget(TRIDENT_3D_BUFFERS, TRIDENT_3D_BUFFER_BYTES) && !c->init);
    assert(c->dma.generation == s->generation && c->dma.buffers == TRIDENT_3D_BUFFERS && c->dma.bytes == TRIDENT_3D_BUFFER_BYTES &&
        c->dma.sarea_offset == 2200 && c->dma.sarea_bytes == 12 && c->dma.register_token == (void *)mmio &&
        c->dma.register_bytes == REGISTER_BYTES && c->dma.register_handle == 0x1000);
    assert(c->server.generation == s->generation && c->server.owner == 0x54520001u && c->server.framebuffer == gpu.bar[0] &&
        c->server.framebuffer_bytes == 8u << 20 && c->server.registers == gpu.bar[1] &&
        c->server.register_bytes == REGISTER_BYTES && !strcmp(c->server.driver, "trident_dri") &&
        !strcmp(c->server.busid, "PCI:2:3:1") && c->server.version->major == 1);
    assert(s->layout.back == (8u << 20) - 4096 - 2 * 614400u && s->layout.depth == (8u << 20) - 4096 - 614400u);
    assert(trident_3d_session_open() == -EBUSY && opens == 1);
    close_error = -ETIMEDOUT;
    assert(trident_3d_session_close() == -ETIMEDOUT && trident_3d_session() && state.dri_native);
    close_error = 0;
    assert(!trident_3d_session_close() && !trident_3d_session() && !state.dri_native && !session.planned);
    /* fx-tridentxp round 3: the XP engine opens on the same owner and is made a bus master through the server */
    reset(); mode(8u << 20, 640, 480, 1280, 16); gpu.device = 0x9910; state.pci.device = 0x9910;
    assert(!trident_3d_session_open() && trident_3d_session() && trident_3d_session()->xp && xp_bus_masters == 1);
    assert(!trident_3d_session_close() && !trident_3d_session());
    reset(); mode(8u << 20, 640, 480, 1280, 16); gpu.device = 0x9910; state.pci.device = 0x9910;
    xp_bus_master_error = -ENODEV;   /* no bus mastering: the session is closed again, nothing retained */
    assert(trident_3d_session_open() == -ENODEV && !trident_3d_session() && !state.dri_native && xp_bus_masters == 2);
    xp_bus_master_error = 0;
    for (unsigned k = 1; k < 4; ++k) {
        reset();
        if (k == 1) mode(8u << 20, 640, 480, 1920, 24);
        if (k == 2) mode(1u << 20, 640, 480, 1280, 16);
        if (k == 3) mode(8u << 20, 640, 480, 1281, 16);
        unsigned before = opens;
        assert(trident_3d_session_open() && opens == before && !trident_3d_session() && !state.dri_native);
        assert(!trident_3d_session_close());
    }
    reset(); mode(8u << 20, 640, 480, 1280, 16); open_error = -ENOMEM;
    assert(trident_3d_session_open() == -ENOMEM && !trident_3d_session() && !state.dri_native && native_releases == 1);
    open_error = 0;
    assert(!trident_3d_session_open() && !trident_3d_session_close());
    reset(); mode(8u << 20, 640, 480, 1280, 16); open_error = -ENOMEM; retain_open = true; close_error = -EBUSY;
    assert(trident_3d_session_open() == -ENOMEM && state.dri_native && dri_gen() && session.planned && open_pending);
    assert(trident_3d_session_open() == -EBUSY && trident_3d_session());
    assert(trident_3d_session_close() == -EBUSY && session.planned);
    close_error = 0;
    assert(!trident_3d_session_close() && !session.planned && !state.dri_native && !open_pending);
    reset();
}
#endif
static void physical_io(void)
{
    reset();
    struct gpuhist_dri_owner_config c = config();
    c.hardware.ctx = &native_record; /* resources keep their own context */
    assert(!OPEN(&c) && captured.hardware.ctx == &native_record);
    const struct dri1_dma_platform *p = &captured.hardware;
    assert(p->now_us == sv_now && p->delay_us == dri_delay && p->read32 == dri_read32 &&
           p->write32 == dri_write32 && p->log == sv_log);
    assert(p->idle == dri_idle && !p->verify && !p->revoke && captured.native.restore2d == dri_restore2d);
    /* The modeled transaction deliberately accepts an incomplete config;
     * physical binding supplies completion but never resource/alias authority. */
    uint32_t value = 0xdeadbeefu;
#ifdef GPUHIST_PHYSICAL_S3V
    const unsigned reg = 0x8594, status = 0x8504;
    assert(captured.server.bus_master == dri_bus_master);
#ifdef GPUHIST_PHYSICAL_NO_MASTER
    assert(captured.server.bus_master(captured.server.ctx) == -ENODEV);
#else
    masters = 0; master_error = 0; master_lost = false;
    assert(!captured.server.bus_master(captured.server.ctx) && masters == 1);
    master_error = -EIO;
    assert(captured.server.bus_master(captured.server.ctx) == -EIO && masters == 2);
    master_error = 1;
    assert(captured.server.bus_master(captured.server.ctx) == -EIO && masters == 3);
    master_error = 0; master_lost = true;
    assert(captured.server.bus_master(captured.server.ctx) == -EACCES && masters == 4);
    master_lost = false; --resources[C_REGISTERS].generation;
    state.dri->closing = true;
    assert(captured.server.bus_master(captured.server.ctx) == -EACCES && masters == 4);
    state.dri->closing = false;
#endif
    assert(p->port_read8 == dri_port_read8 && p->port_write8 == dri_port_write8);
    uint8_t byte = 42;
    assert(p->port_read8(p->ctx, 0x80, &byte) == -EINVAL && byte == 42);
    assert(p->port_read8(p->ctx, 0x3d4, NULL) == -EINVAL);
    assert(p->port_write8(p->ctx, 0x3d4, 0x67) == -EINVAL);
    assert(p->port_write8(p->ctx, 0x80, 0) == -EINVAL);
#else
    const unsigned reg = 0x21b8, status = 0x2120;
    assert(!captured.server.bus_master);
    assert(!p->port_read8 && !p->port_write8);
    assert(p->write32(p->ctx, status, 0) == -EINVAL);
    assert(p->write32(p->ctx, 0x2c00, 0) == -EINVAL); /* XP-only register */
#endif
    assert(p->read32(p->ctx, status, NULL) == -EINVAL);
    assert(p->read32(p->ctx, 0, &value) == -EINVAL && value == 0xdeadbeefu);
    assert(p->write32(p->ctx, reg + 1, 1) == -EINVAL);
    assert(p->write32(p->ctx, REGISTER_BYTES, 1) == -EINVAL);
    assert(!p->write32(p->ctx, reg, 0x12345678));
    assert(*(uint32_t *)(mmio + reg) == 0x12345678);
    *(uint32_t *)(mmio + status) = 0xa5a51234;
    assert(!p->read32(p->ctx, status, &value) && value == 0xa5a51234);
    g_ticks = 7;
    assert(p->now_us(p->ctx) == 7000);
    g_ticks = 8;
    assert(p->now_us(p->ctx) == 8000);
    assert(!p->delay_us(p->ctx, 2501) && delay_total == 2501 && delays == 3 && safe_points == 3);
    delay_limit = 50; delays = safe_points = delay_total = 0;
    assert(!p->delay_us(p->ctx, 101) && delay_total == 101 && delays == 5 && safe_points == 3);
    delay_error = -EIO;
    assert(p->delay_us(p->ctx, 1) == -EIO);
    delay_error = 0;
    unsigned before = delays;
    assert(p->delay_us(p->ctx, DRI1_DMA_WAIT_US + 1) == -EINVAL && delays == before);
    lose_generation = true;
    assert(p->delay_us(p->ctx, 1) == -EACCES); /* final safe-point check */
    assert(p->write32(p->ctx, reg, 0) == -EACCES);
    assert(*(uint32_t *)(mmio + reg) == 0x12345678);
#ifdef GPUHIST_PHYSICAL_S3V
    assert(p->port_read8(p->ctx, 0x3d4, &byte) == -EACCES && byte == 42);
    assert(p->port_write8(p->ctx, 0x3d5, 0) == -EACCES);
#endif
    state.dri->closing = true; /* same retained map, no new submission */
    assert(!p->read32(p->ctx, status, &value) && value == 0xa5a51234);
    assert(!p->write32(p->ctx, reg, 0xabcdef01));
    assert(*(uint32_t *)(mmio + reg) == 0xabcdef01);
    state.acquired = false;
    assert(p->write32(p->ctx, reg, 0) == -EACCES);
    state.acquired = true;
    assert(!CLOSE());
    assert(p->write32(p->ctx, reg, 0) == -EACCES);
    assert(*(uint32_t *)(mmio + reg) == 0xabcdef01);
    /* Integer overflow/unaligned/missing maps refuse before touching MMIO. */
    assert(gpuhist_dri_io_write32(mmio, 3, 0, 1) == -EINVAL);
    assert(gpuhist_dri_io_write32(mmio + 1, REGISTER_BYTES - 1, 0, 1) == -EINVAL);
    assert(gpuhist_dri_io_write32(mmio, REGISTER_BYTES, UINT32_MAX, 1) == -EINVAL);
    assert(gpuhist_dri_io_read32(NULL, REGISTER_BYTES, 0, &value) == -EINVAL);
    assert(gpuhist_dri_io_read32(mmio, REGISTER_BYTES, REGISTER_BYTES, &value) == -EINVAL);
    assert(!gpuhist_dri_io_write32(mmio, REGISTER_BYTES, REGISTER_BYTES - 4, 0xface));
    assert(!gpuhist_dri_io_read32(mmio, REGISTER_BYTES, REGISTER_BYTES - 4, &value) && value == 0xface);
#ifndef GPUHIST_PHYSICAL_S3V
    reset(); gpu.device = state.pci.device = 0x9910;
    c = config(); assert(!OPEN(&c)); p = &captured.hardware;
    assert(!p->write32(p->ctx, 0x2c50, 0x1234));
    assert(*(uint32_t *)(mmio + 0x2c50) == 0x1234);
    assert(p->write32(p->ctx, 0x21b8, 0) == -EINVAL); /* i1-only register */
    assert(!CLOSE());
#endif
}
static void upstream_restore(void)
{
    reset();
    struct gpuhist_dri_owner_config c = config();
    c.hardware.ctx = &native_record;
    c.hardware.idle = full_idle;
    assert(!OPEN(&c) && captured.native.restore2d == dri_restore2d);
    assert(captured.hardware.idle == dri_idle);
    /* Separate injected restoration error paths from real polling below. */
    state.dri->hardware.idle = full_idle;
    /* A client-visible/open transaction cannot acquire cleanup authority. */
    assert(dri_restore2d(NULL) == -EBUSY && !idle_calls && !restore_calls);
    state.dri->closing = state.dri->operating = state.dri->restore_pending = true;
    state.dri->native_pending = true;
    assert(dri_restore2d(NULL) == -EBUSY && !idle_calls);
    state.dri->native_pending = false; state.dri->server.device = &state.dri->device;
    assert(dri_restore2d(NULL) == -EBUSY && !idle_calls);
    state.dri->server.device = NULL; state.dri->device.platform = &state.dri->platform;
    assert(dri_restore2d(NULL) == -EBUSY && !idle_calls);
    state.dri->device.platform = NULL; state.ddx.lease = true;
    assert(dri_restore2d(NULL) == -EBUSY && !idle_calls);
    state.ddx.lease = false;
    state.dri->hardware.idle = NULL;
    assert(dri_restore2d(NULL) == -EINVAL && !restore_calls);
    state.dri->hardware.idle = full_idle;
    state.dri->operating = false;
    restore_close = true;
    /* First full-idle failure must precede ANY upstream restore access. */
    idle_fail_at = 1; idle_error = -ETIMEDOUT;
    assert(CLOSE() == -ETIMEDOUT && idle_calls == 1 && !restore_calls &&
           dri_gen() && !cpu_ready(&state.native));
    idle_calls = 0; idle_error = 1;
    assert(CLOSE() == -EIO && idle_calls == 1 && !restore_calls);
    idle_fail_at = 0; restore_error = -EIO;
    assert(CLOSE() == -EIO && idle_calls == 2 && restore_calls == 1);
    restore_error = 1;
    assert(CLOSE() == -EIO && idle_calls == 3 && restore_calls == 2);
    restore_error = 0; idle_calls = 0; idle_fail_at = 2; idle_error = -ETIMEDOUT;
    assert(CLOSE() == -ETIMEDOUT && idle_calls == 2 && restore_calls == 3 &&
           state.acquired && state.ddx.screen && state.mapped[C_REGISTERS] == mmio &&
           state.dri->restore_pending && !cpu_ready(&state.native));
    /* Loss of admission does not discard the pinned cleanup authority. */
    ++resources[C_REGISTERS].generation;
    assert(!CURRENT());
    idle_calls = 0; idle_fail_at = 0; restore_lost_map = true;
    assert(CLOSE() == -EACCES && idle_calls == 1 && restore_calls == 3);
    restore_lost_map = false; state.mapped[C_REGISTERS] = mmio;
    assert(!CLOSE() && idle_calls == 3 && restore_calls == 4 && cpu_ready(&state.native));
    assert(dri_restore2d(NULL) == -EBUSY);
    reset(); c = config();
    c.hardware.ctx = &native_record; c.hardware.idle = full_idle;
    assert(!OPEN(&c));
    state.dri->hardware.idle = full_idle;
    ++resources[C_REGISTERS].generation;
    restore_close = exercise_restore_io = true;
    for (unsigned failure = 1; failure <= 6; ++failure) {
        restore_io_failure = failure;
        delay_error = failure == 1 ? -EIO : 0;
        assert(CLOSE() == (failure == 1 ? -EIO : -EINVAL));
        assert(!state.dri_restoring && dri_gen() && !cpu_ready(&state.native));
        assert(*(uint32_t *)(mmio + 0x2158) == 0); /* no write after a latched failure */
    }
    restore_io_failure = 0; delay_error = 0;
    assert(!CLOSE() && !state.dri_restoring && cpu_ready(&state.native));
    assert(*(uint32_t *)(mmio + 0x2158) == 0xabcdef01);
    /* The width accessors refuse overflows and preserve failed outputs. */
    uint32_t value = 42;
    assert(gpuhist_dri_io_native_read(mmio, REGISTER_BYTES, 0, 24, &value) == -EINVAL && value == 42);
    assert(gpuhist_dri_io_native_read(mmio, REGISTER_BYTES, 1, 16, &value) == -EINVAL && value == 42);
    assert(gpuhist_dri_io_native_read(mmio, REGISTER_BYTES, 0, 8, NULL) == -EINVAL);
    assert(gpuhist_dri_io_native_write(mmio, REGISTER_BYTES, UINT32_MAX, 8, 0) == -EINVAL);
    assert(gpuhist_dri_io_native_write(mmio + 1, REGISTER_BYTES - 1, 0, 16, 0) == -EINVAL);
    assert(gpuhist_dri_io_native_write(NULL, REGISTER_BYTES, 0, 32, 0) == -EINVAL);
}
static void physical_completion(void)
{
    reset();
    struct gpuhist_dri_owner_config c = config();
    c.hardware.ctx = &native_record;
    c.hardware.idle = full_idle; /* cannot replace physical completion */
    assert(!OPEN(&c) && captured.hardware.idle == dri_idle);
    assert(!dri_idle(&native_record) && !delays);
    /* Independent expected conditions from the manuals, including high
     * DMA pointer bits and block-write busy omitted by old convenience macros. */
    static const struct { unsigned offset; uint32_t value; } pending[] = {
#ifdef GPUHIST_PHYSICAL_S3V
        {0x8588, 1}, {0x8594, 4}, {0x8598, 0x100}, {0x850c, 0x1c0},
        {0x8504, 0x2000}, {0x8504, 0x1000}, {0x8504, 0x3100},
#else
        {0x2120, 0x80000000}, {0x2120, 0x40000000}, {0x2120, 0x20000000},
        {0x2120, 0x10000000}, {0x2120, 0x08000000}, {0x2120, 0x04000000},
        {0x2120, 0x02000000}, {0x2120, 0x00800000},
        {0x2300, 2}, {0x2300, 4}, {0x2370, 1}, {0x2370, 0x100}, {0x2370, 0x10000},
#endif
    };
    for (unsigned i = 0; i < sizeof(pending) / sizeof(pending[0]); ++i) {
        hardware_complete();
        *(uint32_t *)(mmio + pending[i].offset) = pending[i].value;
        memcpy(mmio_snapshot, mmio, sizeof(mmio));
        advance_clock = true; g_ticks = delays = safe_points = delay_total = 0;
        assert(dri_idle(&native_record) == -ETIMEDOUT && g_ticks == 500 && delays == 500);
        assert(!memcmp(mmio_snapshot, mmio, sizeof(mmio)) && dri_gen() &&
               !cpu_ready(&state.native) && !revokes && !releases);
        /* The SAME retained mapping can later drain; no cached timeout or
         * successful idle observation may be substituted for fresh reads. */
        advance_clock = false; complete_after = 3; delays = safe_points = delay_total = 0;
        assert(!dri_idle(&native_record) && safe_points == 3 && delay_total == 30);
        complete_after = 0;
    }
#ifdef GPUHIST_PHYSICAL_S3V
    *(uint32_t *)(mmio + 0x8594) = 0x10400; /* WPU is not pointer state */
    *(uint32_t *)(mmio + 0x8598) = 0x400;
    assert(!dri_idle(NULL));
    assert(dri_write32(NULL, 0x8588, 0) == -EINVAL);
#else
    static const struct { unsigned offset; uint32_t value; } unsupported[] = {
        {0x23b0, 0x40000000}, {0x23b0, 0x80000000}, {0x23b0, 0xc0000000},
        {0x2368, 1}, {0x2368, 0x10000}, {0x2368, 0x80000},
        {0x236c, 8}, {0x236c, 0x10}, {0x236c, 0x18},
    };
    for (unsigned i = 0; i < sizeof(unsupported) / sizeof(unsupported[0]); ++i) {
        *(uint32_t *)(mmio + unsupported[i].offset) = unsupported[i].value;
        unsigned before = delays;
        assert(dri_idle(NULL) == -EOPNOTSUPP && delays == before);
        assert(*(uint32_t *)(mmio + unsupported[i].offset) == unsupported[i].value);
        assert(dri_write32(NULL, unsupported[i].offset, 0) == -EINVAL);
        *(uint32_t *)(mmio + unsupported[i].offset) = 0;
    }
    *(uint32_t *)(mmio + 0x2120) = 0x00400001; /* Z result and scan line are not busy */
    assert(!dri_idle(NULL));
#endif
    hardware_busy(); g_ticks = delays = safe_points = delay_total = 0;
    /* Frozen clock: cumulative delay/poll bound still terminates. */
    assert(dri_idle(NULL) == -ETIMEDOUT && delay_total == DRI1_DMA_WAIT_US &&
           safe_points == DRI1_DMA_WAIT_US / 10 && !g_ticks);
    rewind_clock = true; g_ticks = 100;
    assert(dri_idle(NULL) == -ETIMEDOUT && g_ticks == 99);
    rewind_clock = false; delay_error = 1;
    assert(dri_idle(NULL) == -EIO);
    delay_error = -EIO; assert(dri_idle(NULL) == -EIO); delay_error = 0;
    lose_generation = true;
    assert(dri_idle(NULL) == -EACCES);
    lose_generation = false;
    state.dri->closing = true; hardware_complete();
    assert(!dri_idle(NULL)); /* admission lost, physical cleanup retained */
    state.dri->device.platform = NULL; state.dri->server.device = NULL;
    hardware_busy(); complete_after = safe_points + 2;
    assert(!dri_idle(NULL)); /* independent of family private/device lifetime */
    complete_after = 0; hardware_busy(); lose_map = true;
    assert(dri_idle(NULL) == -EACCES);
    lose_map = false; state.mapped[C_REGISTERS] = mmio; hardware_complete();
    restore_close = true; restore_busy = true; advance_clock = true;
    assert(CLOSE() == -ETIMEDOUT && dri_gen() && state.acquired &&
           state.ddx.screen && !cpu_ready(&state.native)); /* post-restore proof */
    restore_busy = false; hardware_complete();
    assert(!CLOSE() && cpu_ready(&state.native));
    assert(dri_idle(NULL) == -EACCES); /* old callback has no map authority */
#ifndef GPUHIST_PHYSICAL_S3V
    reset(); gpu.device = state.pci.device = 0x9910;
    c = config(); c.hardware.idle = full_idle;
    /* fx-tridentxp round 3: the driver binds the XP vendor DMA idle (tridxp.dll) and the bus-master service */
    assert(!OPEN(&c) && captured.hardware.idle == dri_idle && captured.server.bus_master == dri_bus_master);
    bool complete = false;
    assert(dri_idle_sample(NULL, &complete) == -EOPNOTSUPP); /* no i1 status encoding for XP */
    assert(!CLOSE());
#endif
}
static void retention(void)
{
    reset(); struct gpuhist_dri_owner_config c = config();
    open_error = -ENOMEM; retain_open = true;
    assert(OPEN(&c) == -ENOMEM && dri_gen() == c.dma.generation && !CURRENT());
    close_error = -ETIMEDOUT;
    unsigned before = touches + revokes + remaps + releases;
    assert(release() == -ETIMEDOUT && stop(&state.native) == -ETIMEDOUT);
    assert(sync_2d(&state.native) == -ETIMEDOUT && idle(&state.native) == -ETIMEDOUT);
    assert(hide(&state.native) == -ETIMEDOUT && restore(&state.native) == -ETIMEDOUT);
    assert(fill(&state.native, NULL, 0) == -ETIMEDOUT);
    assert(copy(&state.native, NULL, 0, 0) == -ETIMEDOUT);
    assert(pattern(&state.native, NULL, NULL, 0, 0) == -ETIMEDOUT);
    assert(cursor_set(&state.native, NULL) == -ETIMEDOUT);
    assert(cursor_move(&state.native, 0, 0) == -ETIMEDOUT);
    assert(cursor_show(&state.native, false) == -ETIMEDOUT && dpms(&state.native, 0) == -ETIMEDOUT);
    assert(provider_begin(0) == -ETIMEDOUT && provider_end() == -ETIMEDOUT);
    assert(provider_publish(NULL) == -ETIMEDOUT && prepare(NULL, 0) == -ETIMEDOUT && enter(0) == -ETIMEDOUT);
    assert(window(C_REGISTERS, c.server.registers, REGISTER_BYTES) == -EBUSY);
    assert(!lease_idle(0, 0) && !cpu_ready(&state.native)); EXIT();
    assert(touches + revokes + remaps + releases == before && state.acquired && state.ddx.screen);
    close_error = 0; assert(!CLOSE() && !dri_gen() && cpu_ready(&state.native));
    assert(!release() && !state.acquired && revokes == 1);
    state.ddx.screen = false; EXIT(); assert(releases == 1);
    reset(); c = config(); open_error = -ENOMEM;
    assert(OPEN(&c) == -ENOMEM && !dri_gen() && cpu_ready(&state.native));
    assert(!release() && revokes == 1);
}
int main(void)
{
    session_flow();
    admission(); native_setup(); physical_io(); upstream_restore(); physical_completion(); retention();
    puts("Historical physical owner: exact registry/screen admission, bounded ordered MMIO/time, retained cleanup, same-owner OOM/reentry/retirement, 2D/mode guards PASS");
    return 0;
}
