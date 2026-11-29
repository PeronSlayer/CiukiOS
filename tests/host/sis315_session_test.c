#include "boot_buffers_fixture.h"
/* SPDX-License-Identifier: GPL-2.0-only
 * fx-sis315 round 4: the SiS 315/330 3D session unit itself (src/kernel/drivers/video/sis/
 * sis315_3d_gl.c), compiled into this host program with a fake kernel. The DRM requests go through
 * the production shared transport (drm/drm.c, render3d.c, the WGL models' copy of the CONTROL
 * transport, drm_transport_model.h), the session through the production owner, verifier and
 * executor (sis315_3d_owner.c, _verify.c, _exec.c), and the engine is the host chip model
 * (sis315_model.c) over a simulated 16 MiB video memory: the DDX's 3D queue writer appends, its
 * idle proof runs the model on what was queued. Faked: the registry, the MMIO view mapping, the
 * marker file system, the presenter section and the DDX's screen-to-screen copy. Covered: the
 * attempt marker, the first-use functional test (pass, wrong pixels, hang), losing the 3D path
 * only, a retained earlier marker, copied streams and refusals, the idle barrier, pitch-aware
 * plane transfers, the swap through the DDX copy and its CPU fallback and fault, the provider's
 * stop under the presenter and attempt_retire, both chip classes. One line per phase. */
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
static int chip_sync(void)
{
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

/* ---- the DDX's screen-to-screen copy (accel_ops.copy_rect / sync) ------------------------ */
static int copy_mode;          /* 0 copies, 1 refuses the rectangle (-EINVAL), 2 engine fault (-EIO) */
static unsigned copies, copy_syncs;
static struct fb_rect last_copy;
static int ddx_copy(void *ctx, const struct fb_rect *r, int32_t x, int32_t y)
{
    (void)ctx;
    copies++;
    last_copy = *r;
    if (copy_mode == 1) return -EINVAL;
    if (copy_mode == 2) return -EIO;
    for (int32_t j = 0; j < r->height; ++j)
        memmove(vram + (uint32_t)(y + j) * PITCH + (uint32_t)x * 4u, vram + (uint32_t)(r->y + j) * PITCH + (uint32_t)r->x * 4u,
                (size_t)r->width * 4u);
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
    copy_mode = 0; copies = copy_syncs = 0; drains = lose_logs = 0;
    in_section = section_busy = false; section_enters = section_leaves = 0;
    memset(&volume, 0, sizeof(volume)); volume.mounted = true; memset(&fs, 0, sizeof(fs)); fs.volumes[2] = &volume;
    marker_size = 0; marker_exists = marker_open = false; fs_fail = 0; fs_calls = marker_writes = marker_clears = 0;
    memset(&g_boot, 0, sizeof(g_boot)); g_boot.display.vram_bytes = VRAM;
    fb = (struct fb_device){.phys = FRAME, .width = W, .height = H, .pitch = PITCH, .size = PITCH * H, .bpp = 32,
        .red_size = 8, .red_pos = 16, .green_size = 8, .green_pos = 8, .blue_size = 8, .present = true, .generation = GEN};
    sis315_fx_provider(device, &fb, chip_queue);
    sis315_fx_on_sync = chip_sync;
    sis315_fx_engine.ddx_ops = (struct accel_ops){.copy_rect = ddx_copy, .sync = ddx_sync};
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

/* ---- phases ------------------------------------------------------------------------------- */

static void session(uint16_t device)
{
    struct ciuki_drm_info info = {0}, plan;
    uint32_t handle;
    boot(device);
    /* QUERY plans and opens nothing. */
    struct ciuki_w32_render3d_args q = args(CIUKI_DRM_QUERY, 0, 0, sizeof(info));
    CHECK(!call(&q, &info, 50));
    CHECK(info.driver == SIS315_DRM_DRIVER_ID && info.chipset == device && info.width == W && info.height == H &&
          info.color_bits == 32 && info.depth_bits == 24 && info.front == 0 && info.color_pitch == PITCH &&
          info.back % PITCH == 0 && info.back >= PITCH * H && info.depth_pitch == 2432u && info.aperture_pitch == W * 4u);
    CHECK(!marker_exists && !rec && !view_maps && claim_handle < 0);
    plan = info;
    /* OPEN: the marker first (outside the presenter), then the session and its functional test. */
    CHECK(!open_client(&info, &handle) && !memcmp(&info, &plan, sizeof(info)) && handle);
    CHECK(marker_retained() && marker_held && STATE() == SIS315_3D_OPEN && view == vram && view_maps == 1);
    CHECK(claim_handle >= 0 && resources[claim_handle].state == RS_ACTIVE &&
          resources[claim_handle].start == FRAME + info.back && resources[claim_handle].end == FRAME + rec->layout.free_end);
    CHECK(model_runs == 1 && px(info.back, 3, 12) == 0xffff0000u && px(info.back, 12, 3) == 0xff0000ffu);  /* self-test */
    CHECK(section_enters == section_leaves && !in_section && !lost3d && !sis315_fx_quarantines);
    struct ciuki_w32_render3d_args again = args(CIUKI_DRM_OPEN, 0x78, 0, sizeof(info));
    CHECK(call(&again, &info, 51) == -EBUSY);
    /* CONTROL SUBMIT: copied, verified, executed, proved idle. */
    unsigned n = client_stream(&info, device, 0xff102030u, 0xff00ff00u);
    struct ciuki_w32_render3d_args c = args(CIUKI_DRM_CONTROL, 0x77, handle, n * 4u);
    c.resource = SIS315_DRM_CMD_SUBMIT;
    CHECK(!call(&c, stream, 50) && model_runs == 2 && drm_model.controls == 1 && drm_model.copied == n * 4u);
    CHECK(px(info.back, 10, H - 10) == 0xff00ff00u && px(info.back, W - 10, 10) == 0xff102030u);
    /* A refused stream reaches nothing; foreign clients never reach the owner. */
    {
        uint32_t *bad = malloc(n * 4u);
        unsigned runs = model_runs, writes = queue_writes;
        memcpy(bad, stream, n * 4u);
        for (unsigned i = 0; i + 1 < n; ++i)
            if (bad[i] == (SIS315_W3D | 0x8b28u)) { bad[i + 1] ^= 0x00100000u; break; }   /* colour address moved */
        CHECK(call(&c, bad, 50) == -EINVAL && model_runs == runs && queue_writes == writes);
        free(bad);
    }
    CHECK(call(&c, stream, 51) == -EACCES);
    struct ciuki_w32_render3d_args f = c; f.bytes = n * 4u - 2u;
    CHECK(call(&f, stream, 50) == -EINVAL);
    f = c; f.resource = 99;
    CHECK(call(&f, stream, 50) == -ENOTTY);
    section_busy = true;
    CHECK(call(&c, stream, 50) == -EBUSY);
    section_busy = false;
    /* IDLE barrier. */
    struct ciuki_w32_render3d_args idle = args(CIUKI_DRM_CONTROL, 0x77, handle, 0);
    idle.resource = SIS315_DRM_CMD_IDLE;
    CHECK(!call(&idle, 0, 50));
    /* Transfers: the texture heap linearly, the planes as packed rows onto pitched surfaces. */
    {
        static uint8_t row[2u * W * 4u], back[2u * W * 4u];
        for (unsigned i = 0; i < sizeof row; ++i) row[i] = (uint8_t)(i * 13u + 5u);
        struct ciuki_w32_render3d_args up = args(CIUKI_DRM_UPLOAD, 0x77, handle, 256u);
        up.format = CIUKI_DRM_TEXTURE; up.resource = 64u;
        CHECK(!call(&up, row, 50) && !memcmp(vram + info.texture + 64u, row, 256u));
        struct ciuki_w32_render3d_args rd = up; rd.kind = CIUKI_DRM_READ;
        CHECK(!call(&rd, back, 50) && !memcmp(back, row, 256u));
        /* Depth: rows 2 and 3 packed (W * 4 bytes each) land on depth rows 2 and 3, 2432 apart. */
        up = args(CIUKI_DRM_UPLOAD, 0x77, handle, W * 4u + 40u);
        up.format = CIUKI_DRM_DEPTH; up.resource = 2u * W * 4u;
        CHECK(!call(&up, row, 50));
        CHECK(!memcmp(vram + info.depth + 2u * info.depth_pitch, row, W * 4u) &&
              !memcmp(vram + info.depth + 3u * info.depth_pitch, row + W * 4u, 40u) &&
              vram[info.depth + 2u * info.depth_pitch + W * 4u] == 0);                 /* the pitch gap untouched */
        rd = up; rd.kind = CIUKI_DRM_READ; memset(back, 0, sizeof back); rd.bytes = W * 4u;
        CHECK(!call(&rd, back, 50) && !memcmp(back, row, W * 4u));
        /* Back plane: the last packed row, and one byte past the plane is refused. */
        up = args(CIUKI_DRM_UPLOAD, 0x77, handle, W * 4u);
        up.format = CIUKI_DRM_BACK; up.resource = (H - 1u) * W * 4u;
        CHECK(!call(&up, row, 50) && !memcmp(vram + info.back + (H - 1u) * PITCH, row, W * 4u));
        up.resource = (H - 1u) * W * 4u + 1u;
        CHECK(call(&up, row, 50) == -EINVAL);
        up.format = 9; up.resource = 0;
        CHECK(call(&up, row, 50) == -EINVAL);
        CHECK(drains >= 3);
    }
    /* PRESENT through the DDX's screen-to-screen copy: the back buffer's rows onto the scanout. */
    n = client_stream(&info, device, 0xff445566u, 0xffff8800u);
    CHECK(!call(&c, stream, 50));
    struct ciuki_w32_render3d_args pr = args(CIUKI_DRM_PRESENT, 0x77, handle, 0);
    CHECK(!call(&pr, 0, 50) && copies == 1 && copy_syncs == 1);
    CHECK(last_copy.x == 0 && last_copy.y == (int32_t)(info.back / PITCH) && last_copy.width == (int32_t)W &&
          last_copy.height == (int32_t)H);
    CHECK(px(0, 10, H - 10) == 0xffff8800u && px(0, W - 10, 10) == 0xff445566u);
    /* The DDX refuses the rectangle: the CPU copy through the kernel's view. */
    memset(vram, 0, PITCH * H);
    copy_mode = 1;
    CHECK(!call(&pr, 0, 50) && copies == 2 && !sis315_fx_quarantines);
    CHECK(px(0, 10, H - 10) == 0xffff8800u && px(0, W - 10, 10) == 0xff445566u && px(0, W - 1, H - 1) == px(info.back, W - 1, H - 1));
    copy_mode = 0;
    /* CLOSE: revoke, idle, hand-back, view, claim, then the marker outside the presenter. */
    struct ciuki_w32_render3d_args cl = args(CIUKI_DRM_CLOSE, 0x77, handle, 0);
    CHECK(call(&cl, 0, 51) == -EACCES && STATE() == SIS315_3D_OPEN);
    CHECK(!call(&cl, 0, 50) && STATE() == SIS315_3D_CLOSED && !view && view_revokes == 1 && resources_released());
    CHECK(!marker_held && marker_exists && !marker_size && !rec && section_enters == section_leaves);
    CHECK(call(&c, stream, 50) == -EACCES);
    /* The next client: a later session generation, a new marker. */
    CHECK(!open_client(&info, &handle) && rec->generation == 2 && marker_retained() && view_maps == 2);
    cl = args(CIUKI_DRM_CLOSE, 0x77, handle, 0);
    CHECK(!call(&cl, 0, 50) && !marker_size);
    printf("sis315 session class 0x%x: marker, first-use test, %u copied controls, refusals, idle, pitch-aware transfers, "
           "DDX copy and CPU-copy swap, close, next generation PASS\n", sis315_3d_class(device), drm_model.controls);
}

/* A failed first-use test: wrong pixels lose only the 3D path; a hang quarantines the provider. */
static void lost_paths(uint16_t device)
{
    struct ciuki_drm_info info = {0};
    uint32_t handle;
    /* Wrong pixels from an idle engine. */
    boot(device);
    chip_drops_stream = true;
    CHECK(open_client(&info, &handle) == -ENODEV);
    CHECK(lost3d && lose_logs == 1 && !sis315_fx_quarantines && !sis315_fx_engine.quarantined);
    CHECK(STATE() == SIS315_3D_CLOSED && !view && view_revokes == 1 && resources_released());
    CHECK(marker_retained() && marker_held);                       /* a retained 3D attempt */
    const struct render3d_backend *b = sis315_3d_backend();
    CHECK(!b->qualified(svc.device, GEN));
    struct ciuki_w32_render3d_args q = args(CIUKI_DRM_QUERY, 0, 0, sizeof(info));
    CHECK(call(&q, &info, 50) == -EACCES);                          /* the transport: backend unqualified */
    {
        struct sis315_3d_layout l;
        CHECK(plan(24, &l) == -EOPNOTSUPP);                         /* and plan() refuses for the boot */
    }
    CHECK(!sis315_3d_attempt_retire(&fs) && marker_retained());      /* never retired */
    CHECK(!sis315_3d_stop() && marker_retained());
    sis315_3d_module_release();
    CHECK(!rec && !marker_held && window_releases == 1 && marker_retained());  /* the file stays on disk */
    /* A hang in the test: the provider is quarantined (the shared queue is in an unknown state). */
    boot(device);
    chip_hang_on_stream = true;
    CHECK(open_client(&info, &handle) == -EIO);
    CHECK(sis315_fx_quarantines == 1 && sis315_fx_engine.quarantined && !strcmp(sis315_fx_reason, "sis315_3d_selftest_hang"));
    CHECK(marker_retained());
    chip_hang_on_stream = false;
    CHECK(!b->qualified(svc.device, GEN));
    /* An earlier boot's attempt that never ended: the 3D path stays out, no session is tried. */
    boot(device);
    marker_exists = true; marker_size = 20; strcpy(marker_text, "driver=sis315-3d\nx\n");
    CHECK(open_client(&info, &handle) == -EIO && lost3d && !rec && !view_maps && !queue_writes);
    CHECK(marker_size == 20 && !sis315_fx_quarantines);
    /* A marker that cannot be written: the same, nothing on the chip. */
    boot(device);
    fs_fail = -FS_EIO;
    CHECK(open_client(&info, &handle) == -FS_EIO && lost3d && !view_maps && !queue_writes);
    printf("sis315 session class 0x%x: wrong pixels lose the 3D path only (marker retained, plan refused, never "
           "retired), a hang quarantines, a retained or unwritable marker keeps the path out PASS\n", sis315_3d_class(device));
}

/* The provider's stop under the presenter, attempt_retire outside it, and a faulting swap. */
static void stop_paths(uint16_t device)
{
    struct ciuki_drm_info info = {0};
    uint32_t handle;
    boot(device);
    CHECK(!open_client(&info, &handle));
    unsigned n = client_stream(&info, device, 0xff000000u, 0xffffffffu);
    struct ciuki_w32_render3d_args c = args(CIUKI_DRM_CONTROL, 0x77, handle, n * 4u);
    c.resource = SIS315_DRM_CMD_SUBMIT;
    CHECK(!call(&c, stream, 50));
    unsigned files = fs_calls;
    in_section = true;                         /* the provider's stop runs with the presenter held */
    CHECK(!sis315_3d_stop());
    in_section = false;
    CHECK(fs_calls == files && STATE() == SIS315_3D_CLOSED && !view && resources_released() && !client.open);
    CHECK(marker_retained() && marker_held && !plat.consumer && !svc.admission);     /* owed to attempt_retire */
    CHECK(!sis315_3d_attempt_retire(&fs) && !marker_held && !marker_size && !rec);
    CHECK(!sis315_3d_attempt_retire(&fs));     /* nothing owed: no file call */
    /* A retirement that cannot clear returns the error (display_driver.h: blocks the restart). */
    boot(device);
    CHECK(!open_client(&info, &handle));
    in_section = true; CHECK(!sis315_3d_stop()); in_section = false;
    fs_fail = -FS_EIO;
    CHECK(sis315_3d_attempt_retire(&fs) == -FS_EIO && marker_held && marker_retained());
    CHECK(!sis315_3d_attempt_retire(&fs) && !marker_held && !marker_size);
    /* An engine fault in the DDX copy of a swap quarantines the provider. */
    boot(device);
    CHECK(!open_client(&info, &handle));
    copy_mode = 2;
    struct ciuki_w32_render3d_args pr = args(CIUKI_DRM_PRESENT, 0x77, handle, 0);
    CHECK(call(&pr, 0, 50) == -EIO && sis315_fx_quarantines == 1 && !strcmp(sis315_fx_reason, "sis315_3d_present_copy") &&
          sis315_fx_engine.quarantined && plat.lost);
    CHECK(call(&pr, 0, 50) != 0);
    in_section = true; CHECK(!sis315_3d_stop()); in_section = false;
    CHECK(STATE() == SIS315_3D_CLOSED && resources_released());
    CHECK(!sis315_3d_attempt_retire(&fs) && marker_retained());     /* a quarantined engine keeps it */
    printf("sis315 session class 0x%x: stop under the presenter (no file I/O), attempt_retire (cleared, error "
           "returned, nothing owed), swap copy fault quarantines and keeps the marker PASS\n", sis315_3d_class(device));
}

int main(void)
{
    static const uint16_t devices[2] = {0x0325, 0x0330};
    vram = aligned_alloc(4096, VRAM);
    CHECK(vram);
    for (unsigned i = 0; i < 2; ++i) {
        session(devices[i]);
        lost_paths(devices[i]);
        stop_paths(devices[i]);
    }
    if (rec) kpages_free(rec, sizeof(*rec));
    free(window_cookie);
    free(vram);
    printf("sis315 session: all checks PASS\n");
    return 0;
}
