/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915 round 9 (port plan P4: the module owns the display; contract
 * docs/design/f7-family-intel-gen2-gen3.md section 20): the present by the
 * blitter, as the X server runs it on gen2/gen3.
 *
 * 1. Stolen memory and the firmware scanout. gem/i915_gem_stolen.c
 *    (compiled unchanged) owns the graphics stolen memory it is given, the
 *    range arch/x86/kernel/early-quirks.c publishes as
 *    intel_graphics_stolen_res; here what the display owner lends from the
 *    base it decoded with the same rule (cfg.stolen_bus/stolen_bytes, set
 *    before the probe: ciuki_i915_stolen_resource): this round the pages
 *    the scanout occupies, so the region holds the initial plane object
 *    only and the rings and the scratch keep their internal pages (Linux
 *    places them in stolen when it has room: intel_ring.c create_ring_vma,
 *    gt/intel_gt.c intel_gt_init_scratch; the port's CPU path to a stolen
 *    page, the aperture io_mapping, is a later step: contract 20.2). During the probe, after the memory
 *    regions and before GEM init (Linux v6.1.100 i915_driver_probe:
 *    intel_modeset_init_nogem, whose intel_crtc_initial_plane_config ->
 *    intel_find_initial_plane_obj runs before i915_gem_init), the scanout
 *    the firmware programmed (cfg.scan_*: what
 *    display/i9xx_plane.c i9xx_get_initial_plane_config reads) becomes the
 *    initial plane object as display/intel_plane_initial.c initial_plane_vma
 *    makes it (59-130): base rounded down to I915_GTT_MIN_ALIGNMENT, on a
 *    non-DGFX device the stolen offset is the GGTT base (phys_base = base,
 *    the firmware maps stolen 1:1 from GGTT 0, which the port checks entry
 *    by entry: otherwise no takeover), size rounded up to the region's page
 *    size, i915_gem_object_create_region_at, cache coherency
 *    I915_CACHE_NONE (no WT on these chips), linear (the owner admits only
 *    a linear plane). Not done here: the fixed GGTT pin at the plane's base
 *    (PIN_OFFSET_FIXED | base): the GGTT outside the window stays the
 *    owner's in this lease (ballooned, probe.c), so the object binds inside
 *    the window, its entries naming the same stolen pages the plane scans;
 *    the fbcon size rule (CONFIG_FRAMEBUFFER_CONSOLE: no fbcon here).
 * 2. The present client. A DRM file of the module (linuxdrm_open, as the X
 *    server opens the device) holds the front object's handle and a batch
 *    object. Each present opens the client's colour object in it
 *    (drm_gem_handle_create, the core of GEM_OPEN of the name Mesa's DRI2
 *    buffer carries) and submits the X server's batch with the module's
 *    execbuffer, which the verifier (D5) checks as every batch:
 *    xf86-video-intel 2.21.15 src/uxa/intel_dri.c I830DRI2CopyRegion: on
 *    gen < 6 with swapbuffers_wait (intel_driver.c 599-601, on by default)
 *    the scan-line window of the covering CRTC's pipe
 *    (MI_LOAD_SCAN_LINES_INCL twice, MI_WAIT_FOR_EVENT; a full-height copy
 *    ends two lines early on gen < 4), then CopyArea of the drawable's
 *    size at (0,0): src/uxa/intel_uxa.c intel_uxa_prepare_copy (BR13 =
 *    I830CopyROP[GXcopy] << 16 with the depth bits) and intel_uxa_copy
 *    (destination clipped to the drawable, XY_SRC_COPY_BLT with
 *    WRITE_ALPHA|WRITE_RGB at 32 bpp, no tiled-blit bits before gen4: both
 *    operands go through fence registers, OUT_RELOC_PIXMAP_FENCED), then
 *    intel_batch_submit (MI_BATCH_BUFFER_END, a qword pad,
 *    drm_intel_bo_mrb_exec with I915_EXEC_DEFAULT on a chip without a BLT
 *    ring). Constants: src/uxa/i830_reg.h 54-83. The X server does not
 *    wait; CiukiOS's PRESENT ends inside the owner's presenter section, so
 *    the copy's completion is awaited (GEM_WAIT, bounded).
 * User pointers of the ioctls are kernel addresses (selftest.c's rule). */
#include "port.h"
#include "gem/i915_gem_region.h"
#include "gem/i915_gem_stolen.h"
#include "gem/i915_gem_object.h"
#include "intel_memory_region.h"
#include <drm/drm_file.h>
#include <drm/drm_gem.h>
#include <drm/i915_drm.h>
#include <uapi/drm/i915_drm.h>

/* xf86-video-intel 2.21.15 src/uxa/i830_reg.h */
#define UXA_MI_WAIT_FOR_EVENT                (0x03u << 23)   /* 54 */
#define UXA_MI_WAIT_FOR_PIPEB_SCAN_LINE_WINDOW (1u << 5)     /* 59 */
#define UXA_MI_WAIT_FOR_PIPEA_SCAN_LINE_WINDOW (1u << 1)     /* 61 */
#define UXA_MI_LOAD_SCAN_LINES_INCL          (0x12u << 23)   /* 64 */
#define UXA_MI_LOAD_SCAN_LINES_DISPLAY_PIPEB (1u << 20)      /* 66 */
#define UXA_XY_SRC_COPY_BLT_CMD              ((2u << 29) | (0x53u << 22) | 6)   /* 80 */
#define UXA_XY_SRC_COPY_BLT_WRITE_ALPHA      (1u << 21)      /* 81 */
#define UXA_XY_SRC_COPY_BLT_WRITE_RGB        (1u << 20)      /* 82 */
#define UXA_MI_BATCH_BUFFER_END              (0xAu << 23)    /* 46 */
#define UXA_ROP_S                            0xccu           /* I830CopyROP[GXcopy], intel_uxa.c 53 */

static int kread(void *ctx, void *dst, linuxdrm_u64 address, uint32_t bytes)
{
    (void)ctx;
    memcpy(dst, (const void *)(uintptr_t)address, bytes);
    return 0;
}
static int kwrite(void *ctx, linuxdrm_u64 address, const void *src, uint32_t bytes)
{
    (void)ctx;
    memcpy((void *)(uintptr_t)address, src, bytes);
    return 0;
}
static const struct linuxdrm_user kernel_user = { NULL, kread, kwrite };
static int ioc(struct linuxdrm_file *f, uint32_t cmd, void *arg)
{
    return linuxdrm_ioctl(f, cmd, arg, _IOC_SIZE(cmd), (linuxdrm_u64)(uintptr_t)arg, &kernel_user);
}

void ciuki_i915_stolen_resource(const struct i915_port_config *cfg)
{
    if (cfg->stolen_bytes && (u64)cfg->stolen_bus + cfg->stolen_bytes <= 0x100000000ull)
        intel_graphics_stolen_res = (struct resource)DEFINE_RES_MEM(cfg->stolen_bus, cfg->stolen_bytes);
    else
        intel_graphics_stolen_res = (struct resource){ .start = 0, .end = (resource_size_t)-1,
                                                       .name = "Graphics Stolen Memory", .flags = IORESOURCE_MEM };
    intel_graphics_stolen_res.name = "Graphics Stolen Memory";
}

static u32 scan_bytes(const struct i915_port_config *c) { return c->scan_pitch * c->scan_height; }

/* Inside the probe (probe.c), after intel_memory_regions_hw_probe and
 * before GEM init: the initial plane object (header 1). No object (and the
 * reason logged) when the plane is absent, not 1:1 stolen, or the region
 * refuses it; PRESENT then reads through the GTT (i915_port_present_gtt). */
void ciuki_i915_takeover(struct i915_port *p)
{
    struct drm_i915_private *i915 = p->i915;
    const struct i915_port_config *c = &p->cfg;
    struct intel_memory_region *mem = i915->mm.stolen_region;
    p->stats.stolen_pages = mem ? (u32)(resource_size(&mem->region) >> PAGE_SHIFT) : 0;
    if (!c->scan_pitch || !c->scan_height || !c->scan_width || (c->scan_cpp != 2 && c->scan_cpp != 4) ||
        c->scan_pipe > 1 || c->scan_width * c->scan_cpp > c->scan_pitch)
        return;
    if (!mem || !drm_mm_initialized(&i915->mm.stolen)) {
        ciuki_i915_log("[i915] initial plane: no stolen region, the present reads through the GTT\n");
        return;
    }
    u32 base = round_down(c->scan_gtt, I915_GTT_MIN_ALIGNMENT);
    u32 size = round_up(c->scan_gtt + scan_bytes(c), mem->min_page_size) - base;
    /* phys_base = base (intel_plane_initial.c 91-93): stolen offset ==
     * GGTT offset, the firmware's 1:1 mapping, checked here. */
    for (u32 i = 0; i < size >> PAGE_SHIFT; i++) {
        u32 pte = p->io.pte_read(p->io.ctx, (base >> PAGE_SHIFT) + i);
        if (!(pte & 1u) || (pte & ~0xfffu) != c->stolen_bus + base + (i << PAGE_SHIFT)) {
            ciuki_i915_log("[i915] initial plane: GGTT entry %u is not stolen + offset, no takeover\n",
                           (base >> PAGE_SHIFT) + i);
            return;
        }
    }
    struct drm_i915_gem_object *obj = i915_gem_object_create_region_at(mem, base, size, 0);
    if (IS_ERR(obj)) {
        ciuki_i915_log("[i915] initial plane: create_region_at %d, no takeover\n", (int)PTR_ERR(obj));
        return;
    }
    i915_gem_object_set_cache_coherency(obj, HAS_WT(i915) ? I915_CACHE_WT : I915_CACHE_NONE);
    p->front = obj;
    p->stats.front = true;
    p->stats.front_offset = base;
    p->stats.front_pages = size >> PAGE_SHIFT;
    ciuki_i915_log("[i915] initial plane: stolen +0x%x, %u pages, %ux%u pitch %u pipe %c\n", base, size >> PAGE_SHIFT,
                   c->scan_width, c->scan_height, c->scan_pitch, c->scan_pipe ? 'B' : 'A');
}
/* probe.c teardown, before the GEM and region teardown (Linux releases the
 * plane's framebuffer at intel_modeset_driver_remove). */
void ciuki_i915_takeover_release(struct i915_port *p)
{
    if (p->front) { i915_gem_object_put(p->front); p->front = NULL; }
}

static int handle_fn(void *arg)
{
    struct i915_port *p = arg;
    return drm_gem_handle_create(p->present_drm_file, &p->front->base, &p->front_handle);
}
/* The present client (header 2): opened after the bind and again after a
 * destroy refused with the engine busy. */
static int present_open(struct i915_port *p)
{
    if (p->present_file) return 0;
    if (!p->front) return -ENODEV;
    int e = linuxdrm_open(p->ldev, 0, 0, &p->present_file);
    if (e) { p->present_file = NULL; return e; }
    p->present_drm_file = linuxdrm_drm_file(p->present_file);
    e = p->present_drm_file ? linuxdrm_call(handle_fn, p) : -ENODEV;
    struct drm_i915_gem_create batch = { .size = PAGE_SIZE };
    if (!e) e = ioc(p->present_file, DRM_IOCTL_I915_GEM_CREATE, &batch);
    if (e) {
        (void)linuxdrm_close(p->present_file);
        p->present_file = NULL; p->present_drm_file = NULL; p->front_handle = 0;
        return e;
    }
    p->batch_handle = batch.handle;
    return 0;
}
int ciuki_i915_present_open(struct i915_port *p) { return p->front ? present_open(p) : 0; }
void ciuki_i915_present_close(struct i915_port *p)
{
    if (!p->present_file) return;
    (void)linuxdrm_close(p->present_file);        /* the front and batch handles go with it */
    p->present_file = NULL; p->present_drm_file = NULL; p->front_handle = p->batch_handle = 0;
}
bool ciuki_i915_present_client(const struct drm_file *file)
{
    struct i915_port *p = ciuki_i915_current;
    return p && file && file == p->present_drm_file;
}

/* GEM_OPEN's core for the client's object (the X server opens the DRI2
 * buffer's name): a handle in the present client, and its tiling. Round 25
 * (lead decision 2): a held object (the window's frame) is opened from the
 * object itself, its own reference for the call, never by the client's
 * handle. */
struct open_args { struct linuxdrm_file *client; struct drm_gem_object *held; u32 handle, opened, tiling; };
static int open_fn(void *arg)
{
    struct open_args *a = arg;
    struct i915_port *p = ciuki_i915_current;
    struct drm_file *file = a->held ? NULL : linuxdrm_drm_file(a->client);
    struct drm_i915_gem_object *obj = a->held ? i915_gem_object_get(to_intel_bo(a->held)) :
                                      file ? i915_gem_object_lookup(file, a->handle) : NULL;
    if (!obj) return -ENOENT;
    a->tiling = i915_gem_object_get_tiling(obj);
    int e = drm_gem_handle_create(p->present_drm_file, &obj->base, &a->opened);
    i915_gem_object_put(obj);
    return e;
}

/* I830DRI2CopyRegion + intel_uxa_copy (header 2), fx-gpuhist round 24 per
 * box: the scan-line wait of the region's extents on the plane's pipe
 * (intel_dri.c: box = REGION_EXTENTS of the GC's composite clip, y1/y2
 * clipped to the covering CRTC, full height on gen < 4 two lines early),
 * then CopyArea through the clip, which UXA runs as one XY_SRC_COPY_BLT per
 * clip box (uxa_copy_n_to_n -> intel_uxa_copy). q[i] = {source x, y in the
 * client's plane, destination x, y on the plane object, width, height};
 * the plane's pixel (0,0) is (sx, sy) of the client object. Returns the
 * dword count; reloc[2i] and reloc[2i+1] the dwords box i's destination
 * and source relocations patch. */
static unsigned uxa_batch(const struct i915_port_config *c, u32 *b, const u32 (*q)[6], unsigned count, u32 sx, u32 sy,
                          u32 src_pitch, unsigned *reloc, bool *waited)
{
    unsigned n = 0;
    *waited = false;
    /* The covering CRTC is the plane's pipe (crtcbox = 0,0 .. width,height). */
    u32 y1 = c->scan_height, y2 = 0;
    for (unsigned i = 0; i < count; i++) {
        if (q[i][3] < y1) y1 = q[i][3];
        if (q[i][3] + q[i][5] > y2) y2 = q[i][3] + q[i][5];
    }
    if (y2 > c->scan_height) y2 = c->scan_height;
    if (y1 == 0 && y2 == c->scan_height) y2 -= 2;         /* full height, gen < 4: two lines early */
    if (y2 > y1) {
        u32 pipe = c->scan_pipe ? UXA_MI_LOAD_SCAN_LINES_DISPLAY_PIPEB : 0;
        u32 event = c->scan_pipe ? UXA_MI_WAIT_FOR_PIPEB_SCAN_LINE_WINDOW : UXA_MI_WAIT_FOR_PIPEA_SCAN_LINE_WINDOW;
        b[n++] = UXA_MI_LOAD_SCAN_LINES_INCL | pipe;
        b[n++] = (y1 << 16) | (y2 - 1);
        b[n++] = UXA_MI_LOAD_SCAN_LINES_INCL | pipe;
        b[n++] = (y1 << 16) | (y2 - 1);
        b[n++] = UXA_MI_WAIT_FOR_EVENT | event;
        *waited = true;
    }
    u32 cmd = UXA_XY_SRC_COPY_BLT_CMD, br13 = UXA_ROP_S << 16;
    if (c->scan_cpp == 4) { cmd |= UXA_XY_SRC_COPY_BLT_WRITE_ALPHA | UXA_XY_SRC_COPY_BLT_WRITE_RGB; br13 |= (1u << 25) | (1u << 24); }
    else br13 |= 1u << 24;
    for (unsigned i = 0; i < count; i++) {
        u32 dx = q[i][2], dy = q[i][3], w = q[i][4], h = q[i][5];
        b[n++] = cmd;
        b[n++] = br13 | c->scan_pitch;
        b[n++] = (dy << 16) | dx;                         /* dst x1,y1 */
        b[n++] = ((dy + h) << 16) | ((dx + w) & 0xffff);  /* dst x2,y2 */
        reloc[2 * i] = n; b[n++] = 0;                     /* the front object */
        b[n++] = ((sy + q[i][1]) << 16) | ((sx + q[i][0]) & 0xffff);
        b[n++] = src_pitch;
        reloc[2 * i + 1] = n; b[n++] = 0;                 /* the client's object */
    }
    b[n++] = UXA_MI_BATCH_BUFFER_END;
    if (n & 1) b[n++] = 0;                                /* MI_NOOP */
    return n;
}

/* The batch of one present: PRESENT runs inside the platform's presenter
 * section (i915_platform.c section_enter), one at a time, so one static
 * batch image serves every call (5 + 8 per box + 2 dwords, inside the one
 * page batch object). */
static u32 batch_words[5 + 8 * I915_PORT_PRESENT_RECTS + 2];
static struct drm_i915_gem_relocation_entry batch_relocs[2 * I915_PORT_PRESENT_RECTS];

static int present_blt(struct linuxdrm_file *f, struct drm_gem_object *held, uint32_t handle, uint64_t offset,
                       uint32_t pitch, uint32_t width, uint32_t height, uint32_t cpp, const uint32_t (*q)[6],
                       unsigned count)
{
    struct i915_port *p = ciuki_i915_current;
    if (!p || !p->ldev || p->abandoned) return -ENODEV;
    if (linuxdrm_quarantined(p->ldev)) return -EIO;
    if (!p->front) return -ENODEV;
    const struct i915_port_config *c = &p->cfg;
    if (!f || !width || !height || cpp != c->scan_cpp || !pitch || pitch > 0x7fff || (u64)width * cpp > pitch ||
        offset % cpp || offset > 0xffffffffull || !count || count > I915_PORT_PRESENT_RECTS) return -EINVAL;
    u32 sy = (u32)(offset / pitch), sx = (u32)(offset % pitch) / cpp;
    for (unsigned i = 0; i < count; i++) {
        const uint32_t *r = q[i];
        if (!r[4] || !r[5] || r[0] > width || r[4] > width - r[0] || r[1] > height || r[5] > height - r[1] ||
            r[2] > c->scan_width || r[4] > c->scan_width - r[2] || r[3] > c->scan_height ||
            r[5] > c->scan_height - r[3] || sx + r[0] + r[4] > 0x7fff || sy + r[1] + r[5] > 0x7fff)
            return -EINVAL;
    }
    int e = present_open(p);
    if (e) return e;
    struct open_args oa = { .client = f, .held = held, .handle = handle };
    e = linuxdrm_call(open_fn, &oa);
    if (e) return e == -ETIMEDOUT ? -EIO : e;
    unsigned at[2 * I915_PORT_PRESENT_RECTS];
    bool waited;
    unsigned n = uxa_batch(c, batch_words, q, count, sx, sy, pitch, at, &waited);
    struct drm_i915_gem_pwrite pw = { .handle = p->batch_handle, .size = n * 4u, .data_ptr = (uintptr_t)batch_words };
    e = ioc(p->present_file, DRM_IOCTL_I915_GEM_PWRITE, &pw);
    for (unsigned i = 0; i < count; i++) {
        batch_relocs[2 * i] = (struct drm_i915_gem_relocation_entry){
            .target_handle = p->front_handle, .offset = at[2 * i] * 4u, .presumed_offset = (u64)-1,
            .read_domains = I915_GEM_DOMAIN_RENDER, .write_domain = I915_GEM_DOMAIN_RENDER };
        batch_relocs[2 * i + 1] = (struct drm_i915_gem_relocation_entry){
            .target_handle = oa.opened, .offset = at[2 * i + 1] * 4u, .presumed_offset = (u64)-1,
            .read_domains = I915_GEM_DOMAIN_RENDER, .write_domain = 0 };
    }
    /* drm_intel_bo_emit_reloc_fence: a tiled operand needs its fence. */
    struct drm_i915_gem_exec_object2 objs[3] = {
        { .handle = oa.opened, .flags = oa.tiling != I915_TILING_NONE ? EXEC_OBJECT_NEEDS_FENCE : 0 },
        { .handle = p->front_handle },
        { .handle = p->batch_handle, .relocation_count = 2 * count, .relocs_ptr = (uintptr_t)batch_relocs },
    };
    struct drm_i915_gem_execbuffer2 eb = {
        .buffers_ptr = (uintptr_t)objs, .buffer_count = 3, .batch_len = n * 4u, .flags = I915_EXEC_DEFAULT,
    };
    if (!e) e = ioc(p->present_file, DRM_IOCTL_I915_GEM_EXECBUFFER2_WR, &eb);
    if (!e) {
        struct drm_i915_gem_wait wait = { .bo_handle = p->front_handle, .timeout_ns = 1000000000ll };
        e = ioc(p->present_file, DRM_IOCTL_I915_GEM_WAIT, &wait);
    }
    struct drm_gem_close cl = { .handle = oa.opened };
    (void)ioc(p->present_file, DRM_IOCTL_GEM_CLOSE, &cl);
    if (!e) {
        p->stats.blt_presents++;
        if (waited) p->stats.scanline_waits++;
        if (oa.tiling != I915_TILING_NONE) p->stats.fenced_presents++;
    }
    return e;
}

int i915_port_present_blt(struct linuxdrm_file *f, uint32_t handle, uint64_t offset, uint32_t pitch, uint32_t width,
                          uint32_t height, uint32_t cpp)
{
    struct i915_port *p = ciuki_i915_current;
    if (!p || !p->ldev || p->abandoned) return -ENODEV;
    if (linuxdrm_quarantined(p->ldev)) return -EIO;
    if (!p->front) return -ENODEV;
    const struct i915_port_config *c = &p->cfg;
    if (!width || !height) return -EINVAL;
    /* intel_uxa_copy's clip to the destination drawable. */
    const uint32_t whole[1][6] = { { 0, 0, 0, 0, width < c->scan_width ? width : c->scan_width,
                                     height < c->scan_height ? height : c->scan_height } };
    return present_blt(f, NULL, handle, offset, pitch, width, height, cpp, whole, 1);
}

int i915_port_present_blt_rects(struct linuxdrm_file *f, struct drm_gem_object *obj, uint64_t offset, uint32_t pitch,
                                uint32_t width, uint32_t height, uint32_t cpp, const uint32_t (*rect)[6], unsigned count)
{
    if (!obj) return -EINVAL;   /* round 25: the held object only */
    return present_blt(f, obj, 0, offset, pitch, width, height, cpp, rect, count);
}
