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
 *    before the probe: ciuki_i915_stolen_resource). Round 10 (contract
 *    21.1): the whole decoded range, as Linux uses it: i915_adjust_stolen
 *    trims the GTT when it lies inside, the initial plane object is taken
 *    first, and the rings and the scratch take stolen pages
 *    (gt/intel_ring.c create_ring_vma, gt/intel_gt.c
 *    intel_gt_init_scratch); the CPU reaches a stolen ring through the
 *    owner's view of the aperture (glue.c ciuki_i915_aperture_map).
 *    During the probe, after the memory regions and before GEM init (Linux
 *    v6.1.100 i915_driver_probe: intel_modeset_init_nogem, whose
 *    intel_crtc_initial_plane_config -> intel_find_initial_plane_obj runs
 *    before i915_gem_init), the scanout the firmware programmed (cfg.scan_*:
 *    what display/i9xx_plane.c i9xx_get_initial_plane_config reads) becomes
 *    the initial plane object as display/intel_plane_initial.c
 *    initial_plane_vma makes it (47-150): base rounded down to
 *    I915_GTT_MIN_ALIGNMENT, on a non-DGFX device the stolen offset is the
 *    GGTT base (phys_base = base: the firmware maps stolen 1:1 from GGTT 0,
 *    which the port checks entry by entry against the adjusted stolen base
 *    i915->dsm.start the object's pages will name: otherwise no takeover),
 *    size rounded up to the region's page size,
 *    i915_gem_object_create_region_at, cache coherency I915_CACHE_NONE (no
 *    WT on these chips), linear (the owner admits only a linear plane), and
 *    (round 10, contract 21.2) the vma pinned at the plane's own GGTT
 *    address: PIN_GLOBAL | PIN_OFFSET_FIXED | base | PIN_MAPPABLE (HAS_GMCH),
 *    on the scanout's entries the owner leases (probe.c lease_record; the
 *    bind writes the same stolen pages there, the GTT gate admits only the
 *    leased values). The pin is the one the plane state holds
 *    (intel_find_initial_plane_obj's __i915_vma_pin: plane_state->ggtt_vma),
 *    released at teardown. Not done: the fbcon size rule
 *    (CONFIG_FRAMEBUFFER_CONSOLE: no fbcon here).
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
#include "i915_vma.h"
#include "intel_memory_region.h"
#include "gem/i915_gem_ioctls.h"
#include "display/intel_display_types.h"
#include <drm/drm_auth.h>
#include "drm_internal.h"   /* drm_master_internal_acquire/release (drm_auth.c), as linuxdrm/kms.c */
#include <drm/drm_client.h>
#include <drm/drm_crtc.h>
#include <drm/drm_framebuffer.h>
#include <drm/drm_modeset_lock.h>
#include <drm/drm_plane.h>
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
    /* Round 10: the object is pinned on the entries the owner leases (the
     * same page-rounded range, probe.c lease_record). */
    if (!p->lease_count || p->lease_first != base >> PAGE_SHIFT || p->lease_count != size >> PAGE_SHIFT) {
        ciuki_i915_log("[i915] initial plane: the scanout's entries are not leased, no takeover\n");
        return;
    }
    /* phys_base = base (intel_plane_initial.c 91-93): stolen offset ==
     * GGTT offset, the firmware's 1:1 mapping, checked here against the
     * pages the object will name (i915_pages_create_for_stolen: dsm.start +
     * offset, after i915_adjust_stolen). */
    if ((u64)base + size > i915->stolen_usable_size) {
        ciuki_i915_log("[i915] initial plane: beyond the usable stolen memory, no takeover\n");
        return;
    }
    for (u32 i = 0; i < size >> PAGE_SHIFT; i++) {
        u32 pte = p->io.pte_read(p->io.ctx, (base >> PAGE_SHIFT) + i);
        if (!(pte & 1u) || (u64)(pte & ~0xfffu) != i915->dsm.start + base + ((u64)i << PAGE_SHIFT)) {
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
    /* initial_plane_vma 139-149: the vma at the plane's base. */
    struct i915_vma *vma = i915_vma_instance(obj, &to_gt(i915)->ggtt->vm, NULL);
    if (IS_ERR(vma)) {
        ciuki_i915_log("[i915] initial plane: vma %d, no takeover\n", (int)PTR_ERR(vma));
        i915_gem_object_put(obj);
        return;
    }
    u64 pinctl = PIN_GLOBAL | PIN_OFFSET_FIXED | base;
    if (HAS_GMCH(i915)) pinctl |= PIN_MAPPABLE;
    int err = i915_vma_pin(vma, 0, 0, pinctl);
    if (err) {
        ciuki_i915_log("[i915] initial plane: fixed pin at 0x%x: %d, no takeover\n", base, err);
        i915_gem_object_put(obj);
        return;
    }
    p->front = obj;
    p->front_vma = vma;
    p->stats.front = true;
    p->stats.front_offset = base;
    p->stats.front_pages = size >> PAGE_SHIFT;
    p->stats.front_gtt = (u32)vma->node.start;
    p->stats.front_fixed = vma->node.start == base;
    ciuki_i915_log("[i915] initial plane: stolen +0x%x, %u pages at GGTT 0x%llx, %ux%u pitch %u pipe %c\n", base,
                   size >> PAGE_SHIFT, (unsigned long long)vma->node.start, c->scan_width, c->scan_height,
                   c->scan_pitch, c->scan_pipe ? 'B' : 'A');
}
/* probe.c teardown, before the GEM and region teardown (Linux releases the
 * plane's framebuffer at intel_modeset_driver_remove): the plane state's
 * pin (intel_unpin_fb_vma: i915_vma_unpin) and the object. Its unbind
 * clears the lease, which puts the leased values back (probe.c). */
void ciuki_i915_takeover_release(struct i915_port *p)
{
    if (p->front_vma) { i915_vma_unpin(p->front_vma); p->front_vma = NULL; }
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
/* ---- round 11 (contract 22.2 P4.1a): the internal present client -----------
 * With the display lent the module binds once and stays bound, so its own
 * file must not be an ordinary open: drm_open would count it
 * (dev->open_count, so no later close would ever be the last and reach
 * drm_lastclose) and make it the first primary file, the DRM master
 * (drm_auth.c drm_master_open 333-352), which blocks console commits and a
 * DDX's SETMASTER. Upstream's kernel clients are internal:
 * drm_client_init -> drm_client_open (drm_client.c 35-51: drm_file_alloc
 * on the primary minor, linked on dev->filelist_internal), released from
 * the unregister callback at drm_dev_unregister (185-203). Its requests
 * are the ioctl functions called with client->file, as drm_client.c calls
 * drm_mode_create_dumb (289). */
static void present_client_unregister(struct drm_client_dev *client)
{
    struct i915_port *p = ciuki_i915_current;
    drm_client_release(client);                   /* closes the file: its handles go with it */
    if (p) {
        p->present_drm_file = NULL;
        p->present_internal = false;
        p->batch_handle = 0;
    }
}
/* Every hotplug event reaches the registered clients after the fbdev
 * emulation reconfigured (drm_client_dev_hotplug; also once at
 * drm_client_register): the console's selection is completed (fbdev.c). */
static int present_client_hotplug(struct drm_client_dev *client)
{
    struct i915_port *p = ciuki_i915_current;
    (void)client;
    return p && p->i915 ? ciuki_i915_console_hotplug(p) : 0;
}
static const struct drm_client_funcs present_client_funcs = {
    .owner = THIS_MODULE, .unregister = present_client_unregister, .hotplug = present_client_hotplug,
};
static int client_open_fn(void *arg)
{
    struct i915_port *p = arg;
    struct drm_i915_gem_create batch = { .size = PAGE_SIZE };
    int e = drm_client_init(&p->i915->drm, &p->present_client, "ciukios-present", &present_client_funcs);
    if (e) return e;
    drm_client_register(&p->present_client);
    p->present_drm_file = p->present_client.file;
    p->present_internal = true;
    e = i915_gem_create_ioctl(&p->i915->drm, &batch, p->present_drm_file);
    if (!e) p->batch_handle = batch.handle;
    return e;
}
int ciuki_i915_present_open(struct i915_port *p)
{
    if (ciuki_i915_has_display(p)) {
        if (p->present_internal) return 0;
        int e = linuxdrm_call_user(client_open_fn, p, &kernel_user);
        return e == -ETIMEDOUT ? -EIO : e;
    }
    return p->front ? present_open(p) : 0;
}
void ciuki_i915_present_close(struct i915_port *p)
{
    /* The internal client goes at drm_dev_unregister (its callback). */
    if (!p->present_file) return;
    (void)linuxdrm_close(p->present_file);        /* the front and batch handles go with it */
    p->present_file = NULL; p->present_drm_file = NULL; p->front_handle = p->batch_handle = 0;
}
bool ciuki_i915_present_client(const struct drm_file *file)
{
    struct i915_port *p = ciuki_i915_current;
    return p && file && file == p->present_drm_file;
}
bool ciuki_i915_server_client(struct drm_file *file)
{
    struct i915_port *p = ciuki_i915_current;
    return p && file && file == p->server_drm_file && drm_is_current_master(file);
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

/* The scanout a present copies into: the round 9-10 initial plane object
 * (cfg.scan_*) on the window lease, or (round 11) the committed primary
 * plane's framebuffer. */
struct scanout { u32 pitch, width, height, cpp, pipe; bool wait; };
/* I830DRI2CopyRegion + intel_uxa_copy (header 2), fx-gpuhist round 24 per
 * box: the scan-line wait of the region's extents on the plane's pipe
 * (intel_dri.c: box = REGION_EXTENTS of the GC's composite clip, y1/y2
 * clipped to the covering CRTC, full height on gen < 4 two lines early),
 * then CopyArea through the clip, which UXA runs as one XY_SRC_COPY_BLT per
 * clip box (uxa_copy_n_to_n -> intel_uxa_copy). q[i] = {source x, y in the
 * client's plane, destination x, y on the scanout, width, height}; the
 * plane's pixel (0,0) is (sx, sy) of the client object. Returns the dword
 * count; reloc[2i] and reloc[2i+1] the dwords box i's destination and
 * source relocations patch. */
static unsigned uxa_batch(const struct scanout *c, u32 *b, const u32 (*q)[6], unsigned count, u32 sx, u32 sy,
                          u32 src_pitch, unsigned *reloc, bool *waited)
{
    unsigned n = 0;
    *waited = false;
    /* The covering CRTC is the plane's pipe (crtcbox = 0,0 .. width,height). */
    u32 y1 = c->height, y2 = 0;
    for (unsigned i = 0; i < count; i++) {
        if (q[i][3] < y1) y1 = q[i][3];
        if (q[i][3] + q[i][5] > y2) y2 = q[i][3] + q[i][5];
    }
    if (y2 > c->height) y2 = c->height;
    if (y1 == 0 && y2 == c->height) y2 -= 2;              /* full height, gen < 4: two lines early */
    if (c->wait && y2 > y1) {
        u32 pipe = c->pipe ? UXA_MI_LOAD_SCAN_LINES_DISPLAY_PIPEB : 0;
        u32 event = c->pipe ? UXA_MI_WAIT_FOR_PIPEB_SCAN_LINE_WINDOW : UXA_MI_WAIT_FOR_PIPEA_SCAN_LINE_WINDOW;
        b[n++] = UXA_MI_LOAD_SCAN_LINES_INCL | pipe;
        b[n++] = (y1 << 16) | (y2 - 1);
        b[n++] = UXA_MI_LOAD_SCAN_LINES_INCL | pipe;
        b[n++] = (y1 << 16) | (y2 - 1);
        b[n++] = UXA_MI_WAIT_FOR_EVENT | event;
        *waited = true;
    }
    u32 cmd = UXA_XY_SRC_COPY_BLT_CMD, br13 = UXA_ROP_S << 16;
    if (c->cpp == 4) { cmd |= UXA_XY_SRC_COPY_BLT_WRITE_ALPHA | UXA_XY_SRC_COPY_BLT_WRITE_RGB; br13 |= (1u << 25) | (1u << 24); }
    else br13 |= 1u << 24;
    for (unsigned i = 0; i < count; i++) {
        u32 dx = q[i][2], dy = q[i][3], w = q[i][4], h = q[i][5];
        b[n++] = cmd;
        b[n++] = br13 | c->pitch;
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

/* Every box inside the client's width x height plane and inside the
 * scanout, and inside the blitter's 15-bit coordinates from (sx, sy). */
static bool boxes_fit(const u32 (*q)[6], unsigned count, u32 width, u32 height, const struct scanout *s, u32 sx, u32 sy)
{
    for (unsigned i = 0; i < count; i++) {
        const uint32_t *r = q[i];
        if (!r[4] || !r[5] || r[0] > width || r[4] > width - r[0] || r[1] > height || r[5] > height - r[1] ||
            r[2] > s->width || r[4] > s->width - r[2] || r[3] > s->height || r[5] > s->height - r[3] ||
            sx + r[0] + r[4] > 0x7fff || sy + r[1] + r[5] > 0x7fff)
            return false;
    }
    return true;
}

/* The batch of one present: PRESENT runs inside the platform's presenter
 * section (i915_platform.c section_enter), one at a time, so one static
 * batch image serves every call (5 + 8 per box + 2 dwords, inside the one
 * page batch object), on the initial plane object and on the committed
 * scanout alike. */
static u32 batch_words[5 + 8 * I915_PORT_PRESENT_RECTS + 2];
static struct drm_i915_gem_relocation_entry batch_relocs[2 * I915_PORT_PRESENT_RECTS];

/* ---- round 11 (contract 22.2 P4.10a): PRESENT on the committed scanout ------
 * One layer operation: the destination is read from the committed state
 * under the mode-setting locks, the copy is submitted and awaited, the
 * references go. No commit can run in between (the layer runs one operation
 * at a time), so a present never targets a framebuffer a commit replaced,
 * and a replacement never meets a present in flight. While a file is the
 * DRM master it owns the display (a DDX presents its own clients through
 * DRI2): drm_master_internal_acquire, the exclusion drm_client_modeset_commit
 * uses (drm_auth.c 455-465), held for the present. Bit 15 of a pitch selects
 * nothing on these chips (i830_reg.h: no tiled-blit bits before gen4).
 * fx-gpuhist round 24-25 on this path: a window present names the object the
 * adapter holds (`held`, opened from the object itself, never the client's
 * handle) and the window's boxes (`q`, `count`); q NULL is the whole frame,
 * clipped to the committed scanout (intel_uxa_copy's clip). */
struct kms_present {
    struct linuxdrm_file *f;
    struct drm_gem_object *held;
    u32 handle, pitch, width, height, cpp;
    u64 offset;
    const u32 (*q)[6];
    unsigned count;
};
static int present_committed(struct i915_port *p, const struct kms_present *a)
{
    struct drm_device *dev = &p->i915->drm;
    struct drm_file *file = p->present_drm_file;
    struct drm_framebuffer *fb = NULL;
    struct drm_crtc *crtc;
    struct scanout s = { 0 };
    drm_modeset_lock_all(dev);
    drm_for_each_crtc(crtc, dev) {
        if (!crtc->state || !crtc->state->active || !crtc->primary || !crtc->primary->state ||
            !crtc->primary->state->fb) continue;
        fb = crtc->primary->state->fb;
        drm_framebuffer_get(fb);
        s.pipe = (u32)to_intel_crtc(crtc)->pipe;
        s.width = min_t(u32, fb->width, crtc->state->mode.hdisplay);
        s.height = min_t(u32, fb->height, crtc->state->mode.vdisplay);
        s.wait = true;                         /* an active pipe: the scan-line wait is meaningful */
        break;
    }
    drm_modeset_unlock_all(dev);
    if (!fb) return -EAGAIN;                   /* no active CRTC: the display is not the console's now */
    struct drm_i915_gem_object *front = intel_fb_obj(fb), *src = NULL;
    u32 front_handle = 0, src_handle = 0;
    int e = -EINVAL;
    s.pitch = fb->pitches[0];
    s.cpp = fb->format->cpp[0];
    if (!front || fb->offsets[0] || a->cpp != s.cpp || (s.cpp != 2 && s.cpp != 4) || s.pitch > 0x7fff) goto out;
    u32 sy = (u32)(a->offset / a->pitch), sx = (u32)(a->offset % a->pitch) / a->cpp;
    const u32 whole[1][6] = { { 0, 0, 0, 0, min(a->width, s.width), min(a->height, s.height) } };
    const u32 (*q)[6] = a->q ? a->q : whole;
    unsigned count = a->q ? a->count : 1;
    if (!boxes_fit(q, count, a->width, a->height, &s, sx, sy)) goto out;
    src = a->held ? i915_gem_object_get(to_intel_bo(a->held)) : i915_gem_object_lookup(linuxdrm_drm_file(a->f), a->handle);
    e = src ? 0 : -ENOENT;
    if (!e) e = drm_gem_handle_create(file, &src->base, &src_handle);
    if (!e) e = drm_gem_handle_create(file, &front->base, &front_handle);
    if (e) goto out;
    unsigned at[2 * I915_PORT_PRESENT_RECTS];
    bool waited;
    unsigned n = uxa_batch(&s, batch_words, q, count, sx, sy, a->pitch, at, &waited);
    struct drm_i915_gem_pwrite pw = { .handle = p->batch_handle, .size = n * 4u, .data_ptr = (uintptr_t)batch_words };
    e = i915_gem_pwrite_ioctl(dev, &pw, file);
    for (unsigned i = 0; i < count; i++) {
        batch_relocs[2 * i] = (struct drm_i915_gem_relocation_entry){
            .target_handle = front_handle, .offset = at[2 * i] * 4u, .presumed_offset = (u64)-1,
            .read_domains = I915_GEM_DOMAIN_RENDER, .write_domain = I915_GEM_DOMAIN_RENDER };
        batch_relocs[2 * i + 1] = (struct drm_i915_gem_relocation_entry){
            .target_handle = src_handle, .offset = at[2 * i + 1] * 4u, .presumed_offset = (u64)-1,
            .read_domains = I915_GEM_DOMAIN_RENDER, .write_domain = 0 };
    }
    bool src_tiled = i915_gem_object_get_tiling(src) != I915_TILING_NONE;
    struct drm_i915_gem_exec_object2 objs[3] = {
        { .handle = src_handle, .flags = src_tiled ? EXEC_OBJECT_NEEDS_FENCE : 0 },
        { .handle = front_handle,
          .flags = i915_gem_object_get_tiling(front) != I915_TILING_NONE ? EXEC_OBJECT_NEEDS_FENCE : 0 },
        { .handle = p->batch_handle, .relocation_count = 2 * count, .relocs_ptr = (uintptr_t)batch_relocs },
    };
    struct drm_i915_gem_execbuffer2 eb = {
        .buffers_ptr = (uintptr_t)objs, .buffer_count = 3, .batch_len = n * 4u, .flags = I915_EXEC_DEFAULT,
    };
    p->present_pipe = s.pipe;                  /* what the verifier admits the scan-line wait for */
    p->present_lines = s.height;
    if (!e) e = i915_gem_execbuffer2_ioctl(dev, &eb, file);
    if (!e) {
        struct drm_i915_gem_wait wait = { .bo_handle = front_handle, .timeout_ns = 1000000000ll };
        e = i915_gem_wait_ioctl(dev, &wait, file);
    }
    if (!e) {
        p->stats.kms_presents++;
        p->stats.kms_present_pipe = s.pipe;
        p->stats.blt_presents++;
        if (waited) p->stats.scanline_waits++;
        if (src_tiled) p->stats.fenced_presents++;
    }
out:
    if (src_handle) (void)drm_gem_handle_delete(file, src_handle);
    if (front_handle) (void)drm_gem_handle_delete(file, front_handle);
    if (src) i915_gem_object_put(src);
    drm_framebuffer_put(fb);
    return e;
}
static int present_kms_fn(void *arg)
{
    const struct kms_present *a = arg;
    struct i915_port *p = ciuki_i915_current;
    if (!p->present_internal || !p->batch_handle) return -ENODEV;
    if (p->display_suspended) { p->stats.kms_present_refused++; return -EAGAIN; }   /* the firmware has the display */
    struct drm_device *dev = &p->i915->drm;
    if (!drm_master_internal_acquire(dev)) { p->stats.kms_present_refused++; return -EAGAIN; }
    int e = present_committed(p, a);
    drm_master_internal_release(dev);
    if (e == -EAGAIN) p->stats.kms_present_refused++;
    return e;
}
static int present_kms(struct i915_port *p, struct kms_present *a)
{
    if (!a->f || !a->width || !a->height || !a->cpp || !a->pitch || a->pitch > 0x7fff ||
        (u64)a->width * a->cpp > a->pitch || a->offset % a->cpp || a->offset > 0xffffffffull ||
        (a->q && (!a->count || a->count > I915_PORT_PRESENT_RECTS))) return -EINVAL;
    int ke = linuxdrm_call_user(present_kms_fn, a, &kernel_user);
    if (!ke && p->fault) ke = -EIO;
    return ke == -ETIMEDOUT ? -EIO : ke;
}

/* Round 9-10: the copy into the initial plane object on the window lease. */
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
    const struct scanout fs = { .pitch = c->scan_pitch, .width = c->scan_width, .height = c->scan_height,
                                .cpp = c->scan_cpp, .pipe = c->scan_pipe, .wait = true };
    if (!boxes_fit(q, count, width, height, &fs, sx, sy)) return -EINVAL;
    int e = present_open(p);
    if (e) return e;
    struct open_args oa = { .client = f, .held = held, .handle = handle };
    e = linuxdrm_call(open_fn, &oa);
    if (e) return e == -ETIMEDOUT ? -EIO : e;
    unsigned at[2 * I915_PORT_PRESENT_RECTS];
    bool waited;
    unsigned n = uxa_batch(&fs, batch_words, q, count, sx, sy, pitch, at, &waited);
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
    if (ciuki_i915_has_display(p)) {
        struct kms_present a = { .f = f, .handle = handle, .pitch = pitch, .width = width, .height = height, .cpp = cpp,
                                 .offset = offset };
        return present_kms(p, &a);
    }
    if (!p->front) return -ENODEV;
    const struct i915_port_config *c = &p->cfg;
    if (!width || !height) return -EINVAL;
    /* intel_uxa_copy's clip to the destination drawable. */
    const uint32_t whole[1][6] = { { 0, 0, 0, 0, width < c->scan_width ? width : c->scan_width,
                                     height < c->scan_height ? height : c->scan_height } };
    return present_blt(f, NULL, handle, offset, pitch, width, height, cpp, whole, 1);
}

/* fx-intelops round 4: the global name of a client's object (the GEM_FLINK
 * ioctl, drm_gem.c drm_gem_flink_ioctl), by its handle on the client's file
 * or, held, through the port's own file: the name a DRI2 buffer carries,
 * opened by the X server (drm_intel_bo_gem_create_from_name, GEM_OPEN) for
 * its DRI2 copy while it is the DRM master. A name lives while the object
 * has a handle: the last handle's release removes it (drm_gem.c
 * drm_gem_object_handle_free 182-191). A held object (its client handle may
 * be closed) keeps the port file's handle the name was made from until
 * i915_port_flink_put, after the server opened the name (*kept); a client
 * handle needs none (*kept = 0). */
struct flink_args { struct linuxdrm_file *f; struct drm_gem_object *held; u32 handle; u32 *name, *kept; };
static int flink_fn(void *arg)
{
    struct flink_args *a = arg;
    struct i915_port *p = ciuki_i915_current;
    struct drm_device *dev = &p->i915->drm;
    struct drm_file *file = a->held ? p->present_drm_file : linuxdrm_drm_file(a->f);
    u32 handle = a->handle;
    if (!file) return -ENODEV;
    int e = a->held ? drm_gem_handle_create(file, a->held, &handle) : 0;
    if (e) return e;
    struct drm_gem_flink flink = { .handle = handle };
    e = drm_gem_flink_ioctl(dev, &flink, file);
    if (e && a->held) (void)drm_gem_handle_delete(file, handle);
    if (!e) {
        *a->name = flink.name;
        *a->kept = a->held ? handle : 0;
    }
    return e;
}
int i915_port_flink(struct linuxdrm_file *f, uint32_t handle, struct drm_gem_object *held, uint32_t *name,
                    uint32_t *kept)
{
    struct i915_port *p = ciuki_i915_current;
    if (!name || !kept || (!held && !f)) return -EINVAL;
    *kept = 0;
    if (!p || !p->ldev || p->abandoned) return -ENODEV;
    if (linuxdrm_quarantined(p->ldev)) return -EIO;
    struct flink_args a = { .f = f, .held = held, .handle = handle, .name = name, .kept = kept };
    int e = linuxdrm_call(flink_fn, &a);
    if (!e && p->fault) e = -EIO;
    return e == -ETIMEDOUT ? -EIO : e;
}
static int flink_put_fn(void *arg)
{
    struct i915_port *p = ciuki_i915_current;
    u32 handle = *(u32 *)arg;
    return p->present_drm_file ? drm_gem_handle_delete(p->present_drm_file, handle) : -ENODEV;
}
int i915_port_flink_put(uint32_t kept)
{
    struct i915_port *p = ciuki_i915_current;
    if (!kept) return 0;
    if (!p || !p->ldev || p->abandoned) return -ENODEV;
    /* A quarantined layer runs no operation: the port's file and its
     * handles go with the module's teardown. */
    if (linuxdrm_quarantined(p->ldev)) return -EIO;
    int e = linuxdrm_call(flink_put_fn, &kept);
    return e == -ETIMEDOUT ? -EIO : e;
}
int i915_port_present_blt_rects(struct linuxdrm_file *f, struct drm_gem_object *obj, uint64_t offset, uint32_t pitch,
                                uint32_t width, uint32_t height, uint32_t cpp, const uint32_t (*rect)[6], unsigned count)
{
    if (!obj) return -EINVAL;   /* round 25: the held object only */
    struct i915_port *p = ciuki_i915_current;
    if (!p || !p->ldev || p->abandoned) return -ENODEV;
    if (linuxdrm_quarantined(p->ldev)) return -EIO;
    if (ciuki_i915_has_display(p)) {
        struct kms_present a = { .f = f, .held = obj, .pitch = pitch, .width = width, .height = height, .cpp = cpp,
                                 .offset = offset, .q = rect, .count = count };
        return present_kms(p, &a);
    }
    return present_blt(f, obj, 0, offset, pitch, width, height, cpp, rect, count);
}
