/* SPDX-License-Identifier: GPL-2.0-only
 * fx-sis315 round 4 (moved here from sis315_session_test.c in fx-sis315win, unchanged but for the 2D copy):
 * the fake kernel around the SiS 315/330 3D session unit itself (src/kernel/drivers/video/sis/
 * sis315_3d_gl.c), shared by tests/host/sis315_session_test.c and tests/host/sis315_window_present_test.c.
 * The DRM requests go through the production shared transport (drm/drm.c, render3d.c, the WGL models' copy
 * of the CONTROL transport, drm_transport_model.h), the session through the production owner, verifier and
 * executor (sis315_3d_owner.c, _verify.c, _exec.c), and the engine is the host chip model (sis315_model.c)
 * over a simulated 16 MiB video memory: the DDX's 3D queue writer appends, its idle proof runs the model on
 * what was queued. Faked: the registry, the MMIO view mapping, the marker file system, the presenter
 * section and the DDX's plane copy (fx-sis315win: sis_engine.ddx_copy3d, whose real queue words
 * tests/host/sis_ddx_test.c checks on the release DDX; here it executes the copy it is given on the
 * simulated video memory, after the 3D words queued before it, as the shared queue orders them). Include once,
 * first. */
#ifndef CIUKI_SIS315_SESSION_FIXTURE_H
#define CIUKI_SIS315_SESSION_FIXTURE_H
#include "boot_buffers_fixture.h"
#include <ciuki/kernel.h>
#include "../../src/kernel/drivers/video/render3d.h"
#include "../../src/kernel/drivers/video/drm/drm.h"
#include "drm_transport_model.h"
#include "sis315_emit.h"
#include "sis315_model.h"
#include <stdarg.h>
#include <stdio.h>
#include "../../src/kernel/drivers/video/sis/sis315_3d_gl.c"
#include "sis315_provider_fixture.h"

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)
#define VRAM (16u << 20)
#define FRAME 0xe0000000u
#define W 600u
#define H 400u
#define PITCH 2432u          /* 64-byte aligned, wider than 600 * 4: transfers map packed rows */
#define GEN 7u

struct ciuki_boot_info g_boot;
static uint8_t *vram;
static struct sis315_model model;
static struct fb_device fb;

/* ---- the chip: the DDX's 3D queue and idle proof ----------------------------------------- */
static uint32_t queued[SIS315_3D_MAX_WORDS * 2u + 64u];
static unsigned queued_n, model_runs, queue_writes;
static bool chip_hang_on_stream, chip_drops_stream;
static int chip_queue(struct sis_engine *e, const uint32_t *w, unsigned n)
{
    (void)e;
    CHECK(n <= sizeof queued / 4u - queued_n);
    memcpy(queued + queued_n, w, n * 4u);
    queued_n += n;
    queue_writes++;
    return 0;
}
static bool copy_hang_pending;
static int chip_sync(void)
{
    if (copy_hang_pending) return -ETIMEDOUT;            /* fx-sis315win: the copy never completes */
    if (!queued_n) return 0;
    if (chip_hang_on_stream) return -ETIMEDOUT;          /* Q_STATUS never reports idle */
    if (!chip_drops_stream) {                             /* a broken engine: idle, nothing drawn */
        model.error = 0;
        CHECK(!sis315_model_run(&model, queued, queued_n));
        model_runs++;
    }
    queued_n = 0;
    return 0;
}

/* ---- the DDX's plane copy (sis_engine.ddx_copy3d, fx-sis315win) ---------------------------- */
static int copy_mode;          /* 0 copies, 1 refuses before the queue (-EINVAL), 2 engine fault after it (-EIO),
                                * 3 copies but the engine never reports idle afterwards (the next sync hangs),
                                * 4 copies nothing (a broken engine: idle, no pixels moved) */
static unsigned copies, copy_rects, copy_syncs;
static struct { uint32_t src, src_pitch, dst, dst_pitch, rect[32][6]; unsigned bpp, count; } last_copy;
static int chip_sync(void);
static int ddx_copy3d(struct sis_engine *e, uint32_t src, uint32_t src_pitch, uint32_t dst, uint32_t dst_pitch, unsigned bpp,
                      const uint32_t (*rect)[6], unsigned count)
{
    (void)e;
    CHECK(count <= 32 && (count == 0 || rect) && (bpp == 16 || bpp == 32));
    copies++;
    last_copy.src = src; last_copy.src_pitch = src_pitch; last_copy.dst = dst; last_copy.dst_pitch = dst_pitch;
    last_copy.bpp = bpp; last_copy.count = count;
    memcpy(last_copy.rect, rect, count * sizeof(rect[0]));
    if (copy_mode == 1) return -EINVAL;
    if (copy_mode == 2) return -EIO;
    CHECK(!chip_sync());       /* the 3D words queued before the copy run first (one queue) */
    if (copy_mode == 3) copy_hang_pending = true;
    if (copy_mode == 4) return 0;
    unsigned b = bpp / 8u;
    for (unsigned i = 0; i < count; ++i) {
        const uint32_t *r = rect[i];
        CHECK(r[4] && r[5]);
        for (uint32_t j = 0; j < r[5]; ++j) {
            uint64_t from = (uint64_t)src + (uint64_t)(r[1] + j) * src_pitch + (uint64_t)r[0] * b;
            uint64_t to = (uint64_t)dst + (uint64_t)(r[3] + j) * dst_pitch + (uint64_t)r[2] * b;
            CHECK(from + (uint64_t)r[4] * b <= VRAM && to + (uint64_t)r[4] * b <= VRAM);
            memmove(vram + to, vram + from, (size_t)r[4] * b);
        }
        copy_rects++;
    }
    return 0;
}
static int ddx_sync(void *ctx) { (void)ctx; copy_syncs++; return 0; }

/* ---- the fake kernel ---------------------------------------------------------------------- */
static struct resource resources[32];
static unsigned resource_count, releases;
const struct resource *registry_get(unsigned i) { return i < resource_count ? &resources[i] : 0; }
int registry_claim(enum res_type type, uint32_t start, uint32_t end, const char *owner, bool share)
{
    CHECK(start < end && !share && start >= FRAME && end <= FRAME + VRAM);
    for (unsigned i = 0; i < resource_count; ++i)
        if (resources[i].state != RS_RELEASED && start < resources[i].end && end > resources[i].start) return -EBUSY;
    CHECK(resource_count < ARRAY_SIZE(resources));
    resources[resource_count] = (struct resource){type, start, end, owner, resource_count + 11u, RS_CLAIMED, false};
    return (int)resource_count++;
}
int registry_activate(int h, gen_t gen) { CHECK(resources[h].generation == gen); resources[h].state = RS_ACTIVE; return 0; }
int registry_quiesce(int h, gen_t gen, registry_idle_proof_fn fn)
{
    CHECK(resources[h].generation == gen && resources[h].state == RS_ACTIVE);
    resources[h].state = RS_QUIESCING;
    return fn(h, gen) ? 0 : -EIO;
}
int registry_release(int h, gen_t gen)
{
    CHECK(resources[h].generation == gen && (resources[h].state == RS_CLAIMED || resources[h].state == RS_QUIESCING));
    resources[h].state = RS_RELEASED;
    releases++;
    return 0;
}
static unsigned view_maps, view_revokes, window_reserves, window_releases;
static void *window_cookie;
void *vmm_reserve_mmio(uint32_t bytes) { CHECK(bytes); window_reserves++; return window_cookie = calloc(1, 16); }
void vmm_release_mmio(void *window, uint32_t bytes) { CHECK(window == window_cookie && bytes); window_releases++; free(window); window_cookie = 0; }
void *vmm_replace_mmio(void *window, uint32_t capacity, uint32_t phys, uint32_t bytes)
{
    /* The kernel's alias of video memory from offset 0 (sis315_3d_gl.c session_open). */
    CHECK(window == window_cookie && phys == FRAME && capacity >= bytes && bytes <= VRAM);
    view_maps++;
    return vram;
}
void vmm_revoke_mmio(void *window, uint32_t bytes) { CHECK(window == vram && bytes); view_revokes++; }
static unsigned drains;
void framebuffer_write_drain(void) { drains++; }
static unsigned lose_logs;
void klog(const char *fmt, ...) { if (strstr(fmt, "3D path quarantined")) lose_logs++; }
int display_fullscreen_checkpoint(const char *step, int result) { (void)step; return result; }
int render3d_scalar_slice(const struct render3d_request *q, struct render3d_resource *const r[R3D_REFS],
                          struct render3d_job *j, const struct render3d_host *h)
{ (void)q; (void)r; (void)j; (void)h; return -EOPNOTSUPP; }

/* The presenter section (fbdev_render3d_enter/leave): no file I/O inside it. */
static bool in_section, section_busy;
static unsigned section_enters, section_leaves;
int fbdev_render3d_enter(uint32_t generation)
{
    CHECK(!in_section);
    if (section_busy || generation != fb.generation) return -EBUSY;
    in_section = true;
    section_enters++;
    return 0;
}
void fbdev_render3d_leave(void) { CHECK(in_section); in_section = false; section_leaves++; }

/* The marker file system: one settings volume, the declared 3D attempt file. */
static struct vfs fs;
static struct fat_volume volume;
static char marker_text[128];
static size_t marker_size;
static bool marker_exists, marker_open;
static int fs_fail;            /* the next file call fails with this */
static unsigned fs_calls, marker_writes, marker_clears;
static void file_call(void) { CHECK(!in_section); fs_calls++; }
static int fs_fault(void) { int e = fs_fail; fs_fail = 0; return e; }
static void marker_path(const char *path)
{ CHECK(strcasestr(path, "/settings/accel-3d-sis315-1039-") && strstr(path, ".cfg")); }
int vfs_table_init(struct vfs *v, struct vfs_table *t, unsigned drive)
{ file_call(); CHECK(v == &fs && drive == 2); t->vfs = v; return fs_fault(); }
void vfs_table_destroy(struct vfs_table *t) { file_call(); CHECK(t->vfs == &fs && !marker_open); }
int vfs_stat(struct vfs_table *t, const char *path, struct fat_entry *entry)
{
    file_call(); CHECK(t->vfs == &fs); marker_path(path);
    int e = fs_fault();
    if (e) return e;
    if (!marker_exists) return -FS_ENOENT;
    entry->size = (uint32_t)marker_size;
    return 0;
}
int vfs_open(struct vfs_table *t, const char *path, unsigned flags, enum vfs_share share, uint8_t attr)
{
    file_call(); CHECK(t->vfs == &fs && flags == (VFS_WRITE | VFS_CREATE) && share == VFS_DENY_ALL && !attr); marker_path(path);
    int e = fs_fault();
    if (e) return e;
    marker_exists = marker_open = true;
    return 3;
}
int vfs_write(struct vfs_table *t, int fd, const void *data, size_t size, size_t *done)
{
    file_call(); CHECK(t->vfs == &fs && fd == 3 && marker_open && size < sizeof marker_text);
    int e = fs_fault();
    if (e) return e;
    memcpy(marker_text, data, size);
    marker_text[size] = 0;
    marker_size = *done = size;
    marker_writes++;
    return 0;
}
int vfs_truncate(struct vfs_table *t, int fd, uint64_t size)
{
    file_call(); CHECK(t->vfs == &fs && fd == 3 && marker_open && !size);
    int e = fs_fault();
    if (e) return e;
    marker_size = 0;
    marker_clears++;
    return 0;
}
int vfs_commit(struct vfs_table *t, int fd) { file_call(); CHECK(t->vfs == &fs && fd == 3 && marker_open); return fs_fault(); }
int vfs_close(struct vfs_table *t, int fd) { file_call(); CHECK(t->vfs == &fs && fd == 3 && marker_open); marker_open = false; return fs_fault(); }

/* ---- the transport ------------------------------------------------------------------------- */
static struct render3d_service svc;
static void *host_alloc(void *c, size_t n) { (void)c; return calloc(1, n); }
static void host_free(void *c, void *p) { (void)c; free(p); }
static uint64_t host_now(void *c) { (void)c; return 1; }
static const struct render3d_host host = {.alloc = host_alloc, .free = host_free, .now_us = host_now};
static struct ciuki_w32_render3d_args args(unsigned kind, uint32_t token, uint32_t context, uint32_t bytes)
{
    return (struct ciuki_w32_render3d_args){.action = CIUKI_R3D_DRM, .kind = kind, .token = token, .generation = GEN,
        .context = context, .width = W, .height = H, .format = 32, .levels = 24, .bytes = bytes};
}
static int call(struct ciuki_w32_render3d_args *a, void *data, uint32_t pid)
{ return drm_model_dispatch(&svc, pid, a, data, &fb, true); }

/* A new boot of the provider in a 600x400x32 mode of a SiS 315-family chip. */
static void boot(uint16_t device)
{
    if (rec) kpages_free(rec, sizeof(*rec));
    if (window_cookie) free(window_cookie);
    rec = 0; floor_generation = 0; marker_held = false; claim_handle = -1; claim_gen = 0;
    view_window = 0; view_capacity = 0; view = 0; lost3d = false; scope = (struct client_scope){0};
    marker_table = 0; client = (struct drm_client){0}; memset(&plat, 0, sizeof(plat));
    memset(vram, 0, VRAM);
    memset(&svc, 0, sizeof(svc)); memset(&drm_model, 0, sizeof(drm_model));
    memset(resources, 0, sizeof(resources)); resource_count = releases = 0;
    view_maps = view_revokes = window_reserves = window_releases = 0; window_cookie = 0;
    queued_n = model_runs = queue_writes = 0; chip_hang_on_stream = chip_drops_stream = false;
    copy_mode = 0; copies = copy_rects = copy_syncs = 0; copy_hang_pending = false; drains = lose_logs = 0;
    in_section = section_busy = false; section_enters = section_leaves = 0;
    memset(&volume, 0, sizeof(volume)); volume.mounted = true; memset(&fs, 0, sizeof(fs)); fs.volumes[2] = &volume;
    marker_size = 0; marker_exists = marker_open = false; fs_fail = 0; fs_calls = marker_writes = marker_clears = 0;
    memset(&g_boot, 0, sizeof(g_boot)); g_boot.display.vram_bytes = VRAM;
    fb = (struct fb_device){.phys = FRAME, .width = W, .height = H, .pitch = PITCH, .size = PITCH * H, .bpp = 32,
        .red_size = 8, .red_pos = 16, .green_size = 8, .green_pos = 8, .blue_size = 8, .present = true, .generation = GEN};
    sis315_fx_provider(device, &fb, chip_queue);
    sis315_fx_on_sync = chip_sync;
    sis315_fx_engine.ddx_ops = (struct accel_ops){.sync = ddx_sync};
    sis315_fx_engine.ddx_copy3d = ddx_copy3d;
    sis315_model_init(&model, vram, VRAM, 0, sis315_3d_class(device));
    sis315_3d_bind_vfs(&fs);
    const struct render3d_backend *b = sis315_3d_backend();
    CHECK(!b->attach(&svc, &host, GEN) && svc.backend == b && svc.admission && b->qualified(svc.device, GEN));
    CHECK(!b->qualified(svc.device, GEN + 1));
}

static uint32_t px(unsigned offset, unsigned x, unsigned y) { uint32_t v; memcpy(&v, vram + offset + y * PITCH + x * 4u, 4); return v; }
static int marker_retained(void) { return marker_exists && marker_size > 0 && strstr(marker_text, "driver=sis315-3d\n"); }
static int resources_released(void)
{
    for (unsigned i = 0; i < resource_count; ++i) if (resources[i].state != RS_RELEASED) return 0;
    return 1;
}

/* The client's stream (the encoder of the Mesa renderer): a 2D fill of the back buffer and one
 * flat triangle over its left part. */
static uint32_t stream[SIS315_3D_MAX_WORDS];
static unsigned client_stream(const struct ciuki_drm_info *info, uint16_t device, uint32_t fill, uint32_t colour)
{
    struct sis315_target t = {.chip_class = sis315_3d_class(device) == SIS315_3D_CLASS_325 ? SIS315_CLASS_325 : SIS315_CLASS_330,
        .width = info->width, .height = info->height, .colour_bpp = 32, .colour_offset = info->back,
        .colour_pitch = info->color_pitch, .depth_bpp = 32, .depth_mode = SIS315_Z24S8, .depth_offset = info->depth,
        .depth_pitch = info->depth_pitch, .vram_bytes = VRAM};
    struct sis315_stream s = {stream, 0, SIS315_3D_MAX_WORDS};
    struct sis315_state st;
    struct sis315_vertex v[3] = {{-1, -1, 0, colour, {0}, {0}, 0, 0, 0}, {0, -1, 0, colour, {0}, {0}, 0, 0, 0}, {-1, 1, 0, colour, {0}, {0}, 0, 0, 0}};
    memset(&st, 0, sizeof st);
    sis315_default_lighting(&st.light);
    for (unsigned i = 0; i < 4; ++i) st.matrix[i * 5] = st.modelview[i * 5] = 1;
    for (unsigned i = 0; i < 3; ++i) st.normal[i * 4] = 1;
    st.vp_w = info->width; st.vp_h = info->height; st.depth_far = 1; st.colour_mask = 0xffffffffu;
    CHECK(!sis315_emit_init(&s, &t));
    CHECK(!sis315_emit_fill(&s, &t, 0, 0, 0, info->width, info->height, fill));
    CHECK(!sis315_emit_draw(&s, &t, &st, SIS315_TRIANGLES, v, 3));
    CHECK(!sis315_emit_pad(&s));
    return s.count;
}

static int open_client(struct ciuki_drm_info *info, uint32_t *handle)
{
    struct ciuki_w32_render3d_args a = args(CIUKI_DRM_OPEN, 0x77, 0, sizeof(*info));
    int e = call(&a, info, 50);
    *handle = a.context;
    return e;
}

#endif
