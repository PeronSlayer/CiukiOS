/* SPDX-License-Identifier: MIT
 * fx-i915 round 4 (gen3, P6 client half; round 5: 945GME): the Intel 915G/915GM/945G/945GM/945GME
 * Gallium family of the CiukiOS module (CG_FAMILY_I915): Mesa 21.3.9's i915
 * pipe driver (src/gallium/drivers/i915) on its unmodified DRM winsys
 * (src/gallium/winsys/i915/drm) and libdrm 2.4.110's libdrm_intel
 * (third_party/libdrm-2.4.110-intel), through the module's one libdrm
 * personality (libdrm.c, cg_drm.h; docs/design/gpu-platform-complete.md 7.3,
 * 7.4; docs/design/f7-family-intel-gen2-gen3.md 13, "Gen3 (P6)").
 *
 * Screen creation is what Mesa's static DRM target does for i915
 * (src/gallium/auxiliary/target-helpers/drm_helper.h:76-88,
 * pipe_i915_create_screen): i915_drm_winsys_create(fd), then
 * i915_screen_create(iws). Not taken from there: debug_screen_wrap (the
 * environment-selected trace/rbug/noop wrappers, drivers the module does not
 * build). Glue around the two calls, no upstream logic changed:
 *
 *  - Probes before the upstream code runs, because upstream does not fail
 *    boundedly there: the kernel driver is "i915" (drmGetVersion);
 *    I915_PARAM_CHIPSET_ID answers an admitted chip (the winsys only asserts
 *    the request, i915_drm_winsys.c:19-29, and i915_screen_create also takes
 *    G33/Q33/Q35/Pineview, i915_screen.c:661-682, which are outside the
 *    1998-2004 baseline: lead decision 3 of fx-i915 round 4);
 *    I915_PARAM_HAS_EXECBUF2 answers: without it drm_intel_bufmgr_gem_init
 *    returns NULL (libdrm 2.4.110 intel_bufmgr_gem.c:3611-3618) and the
 *    winsys dereferences it (drm_intel_bufmgr_gem_enable_reuse,
 *    i915_drm_winsys.c:76).
 *  - When i915_screen_create fails the winsys is destroyed; upstream's
 *    target leaks it (drm_helper.h:86-87).
 *
 *  - Buffer-object maps. The winsys maps every object with
 *    drm_intel_gem_bo_map_gtt (i915_drm_buffer.c:185), which is
 *    DRM_IOCTL_I915_GEM_MMAP_GTT, mmap(2) of the returned offset on the DRM
 *    descriptor and SET_DOMAIN(GTT, GTT) (intel_bufmgr_gem.c:1477-1582). The
 *    i915 kernel port gives a client no mapping of the aperture or the GTT
 *    (gpu-platform-complete.md 4.3: "VRAM BOs: no client mapping of the PCI
 *    aperture. A map request returns a RAM shadow"), and the client-mapping
 *    service of the object's own pages that 4.3 names for i915 shmem objects
 *    is not built yet (12.7, 12.9). Until it is, a map is served here as the
 *    gen2 classic client serves it (sdk/mesa/drivers/i915/i915.c): a
 *    process-local shadow per object, written to the kernel object with
 *    GEM_PWRITE before the next EXECBUFFER2 (or SW_FINISH, PREAD, PRESENT)
 *    that names it and read back with GEM_PREAD when the GPU has written
 *    the object since. The family interposes on the display's ioctl path
 *    (the personality calls display->ioctl, libdrm.c drmIoctl,
 *    cg_drm_mmap): GEM_MMAP_GTT answers a map token, CG_DRM_IOCTL_MAP of
 *    that token the shadow, CG_DRM_IOCTL_UNMAP ends the mapping; none of the
 *    three reaches the kernel. Differences from the gen2 personality, each
 *    measured against this driver:
 *      * the bufmgr's VMA cache is set to 0
 *        (drm_intel_bufmgr_gem_set_vma_cache_size, libdrm's own knob,
 *        intel_bufmgr_gem.c:3047-3056, 1233-1273): libdrm then unmaps an
 *        object when its last user unmaps it, so the family knows exactly
 *        when a mapping is live. With the default (unlimited) cache libdrm
 *        keeps every mapping it ever made, which would also exhaust the
 *        personality's mapping table (libdrm.c CG_DRM_MAPPINGS);
 *      * an object that is not mapped is uploaded once, whole, at the next
 *        request that needs it, and its shadow is freed then (a texture
 *        written level by level is one PWRITE; no second copy is kept);
 *      * an object that is still mapped for writing when a batch names it
 *        (the vertex buffer of i915_prim_vbuf.c, mapped at 193 for its whole
 *        life and written between draws) keeps a copy of what the kernel has
 *        and uploads the 4 KiB blocks that differ;
 *      * a mapping that was only read (the `write` argument of the winsys'
 *        buffer_map, i915_resource_texture.c:848-849, which the upstream
 *        winsys ignores) uploads nothing.
 *    GEM_MMAP (the CPU map libdrm_intel offers but this winsys never asks
 *    for) is refused with -ENODEV, Linux's answer for a device without
 *    legacy CPU maps (v6.1.100 gem/i915_gem_mman.c i915_gem_mmap_ioctl).
 *
 *  - Tiling (fx-i915 round 7, lead directive: upstream's default). The
 *    driver tiles as Mesa 21.3.9 does by default (I915_NO_TILING unset,
 *    I915_USE_BLITTER set: i915_debug.c 52-62; i915_texture_tiling,
 *    i915_resource_texture.c 163-180: X tiles for every 2D, cube and volume
 *    texture; window colour buffers X, i9x5_display_target_layout 226-253);
 *    the winsys' buffer_create_tiled reaches the kernel's SET_TILING
 *    (libdrm 2.4.110 drm_intel_bo_alloc_tiled), whose answer is kept per
 *    object. A tiled object's shadow is its fenced GTT view, which the
 *    winsys' drm_intel_gem_bo_map_gtt shows on Linux: it is exchanged with
 *    the kernel through CG_DRM_IOCTL_GTT_COPY (the kernel's fence emulation
 *    with the machine's bit-6 swizzle) instead of GEM_PWRITE/PREAD, which
 *    move raw bytes on Linux ("requiring manual detiling by the client",
 *    i915_gem.c 776-781). Rounds 4-6 decorated buffer_create_tiled to ask
 *    I915_TILE_NONE and refused a SET_TILING other than NONE.
 *
 *  - Present (gpu-platform-complete.md 4.8, cg_drm.h). The colour
 *    attachment is already a system-memory object in the display's format
 *    (round 7: X-tiled; the kernel's present reads its GTT view), so no blit
 *    is needed: the context is flushed with a fence, the
 *    fence awaited, and the object's GEM handle and pitch
 *    (resource_get_handle, WINSYS_HANDLE_TYPE_KMS, i915_resource_texture.c:
 *    768-782, i915_drm_buffer.c:154-155) go to the kernel in one
 *    CG_DRM_IOCTL_PRESENT, whose display owner copies the rows into its
 *    scanout. While the kernel has no side for the request (-ENOTTY, or
 *    -EOPNOTSUPP), the frame is read back through the driver's transfer
 *    path and copied into the display plane, as the svga family does. */
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <xf86drm.h>
#include "drm-uapi/i915_drm.h"
#include "ciuki_gallium.h"
#include "cg_drm.h"
#include "pciaccess.h"
#include "pipe/p_context.h"
#include "pipe/p_defines.h"
#include "pipe/p_screen.h"
#include "pipe/p_state.h"
#include "frontend/winsys_handle.h"
#include "util/format/u_format.h"
#include "util/simple_mtx.h"
#include "util/u_box.h"
#include "i915/i915_public.h"
#include "i915/i915_reg.h"
#include "i915/i915_winsys.h"
#include "i915/drm/i915_drm_public.h"
#include "i915/drm/i915_drm_winsys.h"

/* The driver's own table (i915_screen.c:661-682; i915_reg.h:945-954), as
 * upstream lists it (fx-i915 round 5: admission follows upstream, 945GME
 * included), less G33/Q33/Q35/Pineview, outside the 1998-2004 baseline
 * (lead decision 3 of round 4). The E7221 (0x258A), which the kernel module
 * binds (Linux INTEL_I915G_IDS), is not in this driver's table: its screen
 * would fail upstream ("unknown pci id"), so the family is refused here
 * before any object exists and the client keeps the software provider. */
static bool admitted(uint32_t id) {
    return id == PCI_CHIP_I915_G || id == PCI_CHIP_I915_GM || id == PCI_CHIP_I945_G || id == PCI_CHIP_I945_GM ||
           id == PCI_CHIP_I945_GME;
}

/* libpciaccess for libdrm_intel's aperture probe (compat/i915/pciaccess.h):
 * a system without PCI access. */
int pci_system_init(void) { return ENOSYS; }
void pci_system_cleanup(void) {}
struct pci_device *pci_device_find_by_slot(uint32_t domain, uint32_t bus, uint32_t dev, uint32_t func) {
    (void)domain;
    (void)bus;
    (void)dev;
    (void)func;
    return NULL;
}
int pci_device_probe(struct pci_device *p) {
    (void)p;
    return ENOSYS;
}

/* ---- buffer objects and their shadows ------------------------------------ */

#define BLOCK 4096u
#define BUCKETS 256u
/* GEM_MMAP_GTT offsets: this base plus the handle in pages. The base is the
 * first offset Linux's vma manager gives on an ILP32 kernel
 * (include/drm/drm_vma_manager.h DRM_FILE_PAGE_OFFSET_START << PAGE_SHIFT),
 * so a token also fits the 32-bit off_t of the CiukiOS i686 targets. */
#define MAP_TOKEN 0x10000000u
#define MAP_HANDLES ((0xffffffffu - MAP_TOKEN) >> 12)
/* Shadows of unmapped objects waiting for their upload: above this many
 * bytes they are all uploaded and freed at once. */
#define DEFERRED_MAX (8u << 20)

struct bo {
    struct bo *next;
    uint32_t handle;
    uint32_t size;          /* the kernel object's size (whole pages) */
    unsigned char *shadow;  /* the client's view; NULL: the kernel object is the only copy */
    unsigned char *image;   /* what the kernel has, kept only while a writer's mapping spans batches */
    unsigned maps;          /* live CG_DRM_IOCTL_MAP mappings of the shadow */
    bool write;             /* a writer mapped the shadow since the last upload decision */
    bool dirty;             /* unmapped; the whole shadow is newer than the kernel object */
    bool stale;             /* the GPU may have written the object since the shadow was read */
    bool kernel_data;       /* the kernel object was ever written (else it is zero pages) */
    bool tiled;             /* round 7: the kernel's SET_TILING answer is not NONE (the shadow is the GTT view) */
};

struct device {
    bool busy;
    struct pipe_screen *screen;
    void (*destroy)(struct pipe_screen *);
    int fd;
    struct cm_display kernel;      /* the display as the frontend gave it: the kernel's ioctl path */
    struct cm_display personality; /* the display the descriptor names: ioctl = the family's interposer */
    struct i915_winsys *iws;
    void *(*map)(struct i915_winsys *, struct i915_winsys_buffer *, bool);
    /* The driver's context entry points the family decorates (contexts). */
    struct pipe_context *(*context_create)(struct pipe_screen *, void *, unsigned);
    void (*context_destroy)(struct pipe_context *);
    struct bo *bos[BUCKETS];
    uint64_t deferred;             /* bytes of dirty shadows */
};

/* One record per screen of this family; `lock` guards the table, `sync`
 * every device's objects and the requests that touch them (one display
 * owner per boot: one device in practice). */
static struct device devices[CG_DRM_DEVICES];
static simple_mtx_t lock = _SIMPLE_MTX_INITIALIZER_NP;
static simple_mtx_t sync_lock = _SIMPLE_MTX_INITIALIZER_NP;

static int kernel(struct device *d, unsigned long request, void *arg) {
    return d->kernel.ioctl(d->kernel.opaque, (unsigned)request, arg, CG_DRM_IOC_SIZE(request));
}

static struct bo *bo_find(struct device *d, uint32_t handle) {
    for (struct bo *b = d->bos[handle % BUCKETS]; b; b = b->next)
        if (b->handle == handle)
            return b;
    return NULL;
}

static void shadow_free(struct device *d, struct bo *b) {
    if (b->dirty)
        d->deferred -= b->size;
    free(b->shadow);
    free(b->image);
    b->shadow = b->image = NULL;
    b->dirty = b->write = false;
}

static void bo_forget(struct device *d, uint32_t handle) {
    for (struct bo **p = &d->bos[handle % BUCKETS]; *p; p = &(*p)->next)
        if ((*p)->handle == handle) {
            struct bo *b = *p;
            *p = b->next;
            shadow_free(d, b);
            free(b);
            return;
        }
}

/* Round 7: a tiled object's shadow (its GTT view) to or from the kernel. */
static int bo_gtt_copy(struct device *d, struct bo *b, uint32_t at, uint32_t bytes, bool write) {
    for (uint32_t done = 0; done < bytes;) {
        uint32_t n = bytes - done < CG_DRM_GTT_COPY_MAX ? bytes - done : CG_DRM_GTT_COPY_MAX;
        struct cg_drm_gtt_copy c;
        memset(&c, 0, sizeof(c));
        c.handle = b->handle;
        c.write = write;
        c.offset = at + done;
        c.bytes = n;
        c.data = (uint64_t)(uintptr_t)(b->shadow + at + done);
        int e = kernel(d, CG_DRM_IOCTL_GTT_COPY, &c);
        if (e)
            return e;
        done += n;
    }
    return 0;
}

static int bo_pwrite(struct device *d, struct bo *b, uint32_t at, uint32_t bytes) {
    struct drm_i915_gem_pwrite w;
    memset(&w, 0, sizeof(w));
    w.handle = b->handle;
    w.offset = at;
    w.size = bytes;
    w.data_ptr = (uint64_t)(uintptr_t)(b->shadow + at);
    int e = b->tiled ? bo_gtt_copy(d, b, at, bytes, true) : kernel(d, DRM_IOCTL_I915_GEM_PWRITE, &w);
    if (!e) {
        b->kernel_data = true;
        if (b->image)
            memcpy(b->image + at, b->shadow + at, bytes);
    }
    return e;
}

static int bo_pread(struct device *d, struct bo *b) {
    struct drm_i915_gem_pread r;
    memset(&r, 0, sizeof(r));
    r.handle = b->handle;
    r.size = b->size;
    r.data_ptr = (uint64_t)(uintptr_t)b->shadow;
    int e = b->tiled ? bo_gtt_copy(d, b, 0, b->size, false) : kernel(d, DRM_IOCTL_I915_GEM_PREAD, &r);
    if (!e) {
        b->stale = false;
        if (b->image)
            memcpy(b->image, b->shadow, b->size);
    }
    return e;
}

/* Make the kernel object equal to the shadow. `spans`: a batch is about to
 * name the object, so a writer that stays mapped gets the block copy. */
static int bo_upload(struct device *d, struct bo *b, bool spans) {
    if (!b->shadow)
        return 0;
    if (b->image) {
        uint32_t start = 0, run = 0;
        for (uint32_t at = 0; at < b->size; at += BLOCK) {
            uint32_t n = b->size - at < BLOCK ? b->size - at : BLOCK;
            if (memcmp(b->shadow + at, b->image + at, n)) {
                if (!run)
                    start = at;
                run = at + n - start;
            } else if (run) {
                int e = bo_pwrite(d, b, start, run);
                if (e)
                    return e;
                run = 0;
            }
        }
        if (run) {
            int e = bo_pwrite(d, b, start, run);
            if (e)
                return e;
        }
    } else if (b->dirty || (b->maps && b->write)) {
        int e = bo_pwrite(d, b, 0, b->size);
        if (e)
            return e;
        if (b->maps && b->write && spans && (b->image = malloc(b->size)))
            memcpy(b->image, b->shadow, b->size);
        /* Without the copy (no memory) the next batch uploads it whole again. */
    }
    if (b->dirty) {
        b->dirty = false;
        d->deferred -= b->size;
    }
    if (!b->maps)
        shadow_free(d, b);
    return 0;
}

static int bo_upload_handle(struct device *d, uint32_t handle, bool spans) {
    struct bo *b = bo_find(d, handle);
    return b ? bo_upload(d, b, spans) : 0;
}

static int gem_create(struct device *d, struct drm_i915_gem_create *c) {
    int e = kernel(d, DRM_IOCTL_I915_GEM_CREATE, c);
    if (e)
        return e;
    uint64_t size = (c->size + (BLOCK - 1)) & ~(uint64_t)(BLOCK - 1); /* i915_gem_create: round_up(size, PAGE_SIZE) */
    struct bo *b = size && size <= UINT32_MAX ? calloc(1, sizeof(*b)) : NULL;
    if (!b) {
        struct drm_gem_close close = {.handle = c->handle};
        kernel(d, DRM_IOCTL_GEM_CLOSE, &close);
        return -ENOMEM;
    }
    bo_forget(d, c->handle); /* never present: the kernel reuses a handle only after its close */
    b->handle = c->handle;
    b->size = (uint32_t)size;
    b->next = d->bos[b->handle % BUCKETS];
    d->bos[b->handle % BUCKETS] = b;
    return 0;
}

static int gem_map(struct device *d, struct cg_drm_map *m) {
    uint64_t handle = m->offset >= MAP_TOKEN ? (m->offset - MAP_TOKEN) >> 12 : 0;
    struct bo *b = handle && handle <= MAP_HANDLES && !((m->offset - MAP_TOKEN) & (BLOCK - 1))
                       ? bo_find(d, (uint32_t)handle) : NULL;
    if (!b || !m->bytes || m->bytes > b->size)
        return -EINVAL; /* drm_gem_mmap: no such node, or longer than the object */
    if (!b->shadow) {
        if (!(b->shadow = calloc(1, b->size)))
            return -ENOMEM;
        if (b->kernel_data) {
            int e = bo_pread(d, b);
            if (e) {
                shadow_free(d, b);
                return e;
            }
        }
        b->stale = false;
    } else if (b->dirty) {
        /* Mapped again before its upload: the shadow is the newest copy. */
        b->dirty = false;
        d->deferred -= b->size;
        b->write = true;
    }
    b->maps++;
    m->address = (uint64_t)(uintptr_t)b->shadow;
    return 0;
}

static int gem_unmap(struct device *d, const struct cg_drm_unmap *u) {
    struct bo *b = NULL;
    for (unsigned i = 0; i < BUCKETS && !b; i++)
        for (struct bo *c = d->bos[i]; c && !b; c = c->next)
            if (c->shadow && (uint64_t)(uintptr_t)c->shadow == u->address && c->maps)
                b = c;
    if (!b)
        return -EINVAL;
    if (--b->maps)
        return 0;
    if (b->image) {
        /* A writer whose mapping spanned batches: its last blocks now. */
        int e = bo_upload(d, b, false);
        if (b->shadow) /* the upload failed: nothing more can be done with it */
            shadow_free(d, b);
        return e;
    }
    if (!b->write) {
        shadow_free(d, b); /* only read */
        return 0;
    }
    b->write = false;
    b->dirty = true;
    d->deferred += b->size;
    if (d->deferred > DEFERRED_MAX)
        for (unsigned i = 0; i < BUCKETS; i++)
            for (struct bo *c = d->bos[i]; c; c = c->next)
                if (c->dirty) {
                    int e = bo_upload(d, c, false);
                    if (e)
                        return e;
                }
    return 0;
}

static int gem_execbuffer(struct device *d, unsigned long request, struct drm_i915_gem_execbuffer2 *eb) {
    struct drm_i915_gem_exec_object2 *objects = (void *)(uintptr_t)eb->buffers_ptr;
    if (eb->buffer_count && !objects)
        return -EFAULT;
    for (uint32_t i = 0; i < eb->buffer_count; i++) {
        int e = bo_upload_handle(d, objects[i].handle, true);
        if (e)
            return e;
    }
    int e = kernel(d, request, eb);
    if (e)
        return e;
    /* What the GPU may write: every relocation target with a write domain
     * (the colour and depth buffers, blit destinations). */
    for (uint32_t i = 0; i < eb->buffer_count; i++) {
        const struct drm_i915_gem_relocation_entry *r = (void *)(uintptr_t)objects[i].relocs_ptr;
        for (uint32_t k = 0; r && k < objects[i].relocation_count; k++) {
            if (!r[k].write_domain)
                continue;
            uint32_t target = r[k].target_handle;
            if (eb->flags & I915_EXEC_HANDLE_LUT) {
                if (target >= eb->buffer_count)
                    continue;
                target = objects[target].handle;
            }
            struct bo *b = bo_find(d, target);
            if (b) {
                b->kernel_data = true;
                b->stale = b->shadow != NULL;
            }
        }
    }
    return 0;
}

/* The display ioctl path the personality sees for this family's descriptor. */
static int interposer(void *opaque, unsigned request, void *arg, size_t bytes) {
    struct device *d = opaque;
    if (bytes != CG_DRM_IOC_SIZE(request) || (bytes && !arg))
        return -EINVAL;
    int e;
    simple_mtx_lock(&sync_lock);
    switch (request) {
    case CG_DRM_IOCTL_MAP:
        e = gem_map(d, arg);
        break;
    case CG_DRM_IOCTL_UNMAP:
        e = gem_unmap(d, arg);
        break;
    case CG_DRM_IOCTL_PRESENT:
        e = bo_upload_handle(d, ((struct cg_drm_present *)arg)->handle, false);
        if (!e)
            e = kernel(d, request, arg);
        break;
    case DRM_IOCTL_I915_GEM_CREATE:
        e = gem_create(d, arg);
        break;
    case DRM_IOCTL_GEM_CLOSE:
        bo_forget(d, ((struct drm_gem_close *)arg)->handle);
        e = kernel(d, request, arg);
        break;
    case DRM_IOCTL_I915_GEM_MMAP:
        e = -ENODEV;
        break;
    case DRM_IOCTL_I915_GEM_MMAP_GTT: {
        struct drm_i915_gem_mmap_gtt *m = arg;
        if (!bo_find(d, m->handle))
            e = -ENOENT;
        else if (m->handle > MAP_HANDLES)
            e = -ENOSPC;
        else {
            m->offset = (uint64_t)MAP_TOKEN + ((uint64_t)m->handle << 12);
            e = 0;
        }
        break;
    }
    case DRM_IOCTL_I915_GEM_SET_TILING: {
        /* Round 7: the kernel's own answer (i915_gem_tiling.c), kept per
         * object. A shadow kept across the change goes to the kernel in
         * the old layout first and is read again in the new one. */
        struct drm_i915_gem_set_tiling *s = arg;
        struct bo *b = bo_find(d, s->handle);
        e = b && b->shadow ? bo_upload(d, b, false) : 0;
        if (!e)
            e = kernel(d, request, arg);
        if (!e && b) {
            bool tiled = s->tiling_mode != I915_TILING_NONE;
            if (tiled != b->tiled && b->shadow) {
                b->tiled = tiled;
                e = bo_pread(d, b);
            }
            b->tiled = tiled;
        }
        break;
    }
    case DRM_IOCTL_I915_GEM_GET_TILING: {
        struct drm_i915_gem_get_tiling *g = arg;
        e = kernel(d, request, arg);
        struct bo *b = e ? NULL : bo_find(d, g->handle);
        if (b)
            b->tiled = g->tiling_mode != I915_TILING_NONE;
        break;
    }
    case DRM_IOCTL_I915_GEM_EXECBUFFER2:
    case DRM_IOCTL_I915_GEM_EXECBUFFER2_WR:
        e = gem_execbuffer(d, request, arg);
        break;
    case DRM_IOCTL_I915_GEM_SET_DOMAIN: {
        struct bo *b = bo_find(d, ((struct drm_i915_gem_set_domain *)arg)->handle);
        bool refetch = b && b->shadow && b->stale;
        /* CPU writes first, then the kernel's wait, then what the GPU wrote. */
        e = refetch ? bo_upload(d, b, false) : 0;
        if (!e)
            e = kernel(d, request, arg);
        if (!e && refetch && b->shadow)
            e = bo_pread(d, b);
        break;
    }
    case DRM_IOCTL_I915_GEM_SW_FINISH:
        e = bo_upload_handle(d, ((struct drm_i915_gem_sw_finish *)arg)->handle, false);
        if (!e)
            e = kernel(d, request, arg);
        break;
    case DRM_IOCTL_I915_GEM_PREAD:
        e = bo_upload_handle(d, ((struct drm_i915_gem_pread *)arg)->handle, false);
        if (!e)
            e = kernel(d, request, arg);
        break;
    case DRM_IOCTL_I915_GEM_PWRITE: {
        const struct drm_i915_gem_pwrite *w = arg;
        struct bo *b = bo_find(d, w->handle);
        e = b ? bo_upload(d, b, false) : 0;
        if (!e)
            e = kernel(d, request, arg);
        if (!e && b) {
            b->kernel_data = true;
            if (b->shadow && b->tiled)
                e = bo_pread(d, b); /* round 7: raw bytes under a GTT view */
            else if (b->shadow && w->offset <= b->size && w->size <= b->size - w->offset) {
                memcpy(b->shadow + w->offset, (const void *)(uintptr_t)w->data_ptr, (size_t)w->size);
                if (b->image)
                    memcpy(b->image + w->offset, b->shadow + w->offset, (size_t)w->size);
            }
        }
        break;
    }
    case DRM_IOCTL_I915_GEM_MADVISE: {
        const struct drm_i915_gem_madvise *m = arg;
        struct bo *b = bo_find(d, m->handle);
        /* The buffer cache gives the contents up: nothing left to upload. */
        if (b && m->madv == I915_MADV_DONTNEED && !b->maps)
            shadow_free(d, b);
        e = kernel(d, request, arg);
        break;
    }
    default:
        e = kernel(d, request, arg);
        break;
    }
    simple_mtx_unlock(&sync_lock);
    return e;
}

/* ---- the winsys table entries the family decorates ----------------------- */

static struct device *device_of_winsys(const struct i915_winsys *iws) {
    for (unsigned i = 0; i < CG_DRM_DEVICES; i++)
        if (devices[i].busy && devices[i].iws == iws)
            return &devices[i];
    return NULL;
}

/* The mapping's purpose, which the upstream winsys drops (i915_drm_buffer.c:
 * 172-196 maps every buffer with drm_intel_gem_bo_map_gtt whatever `write`
 * says): recorded before the map, so a read leaves nothing to upload. */
static void *buffer_map(struct i915_winsys *iws, struct i915_winsys_buffer *buffer, bool write) {
    struct device *d = device_of_winsys(iws);
    if (!d)
        return NULL;
    if (write) {
        simple_mtx_lock(&sync_lock);
        struct bo *b = bo_find(d, intel_bo(buffer)->handle);
        if (b)
            b->write = true;
        simple_mtx_unlock(&sync_lock);
    }
    return d->map(iws, buffer, write);
}

/* ---- screens ------------------------------------------------------------- */

static void device_release(struct device *d) {
    for (unsigned i = 0; i < BUCKETS; i++)
        while (d->bos[i])
            bo_forget(d, d->bos[i]->handle);
    simple_mtx_lock(&lock);
    memset(d, 0, sizeof(*d));
    simple_mtx_unlock(&lock);
}

static struct device *device_of_screen(const struct pipe_screen *screen) {
    struct device *d = NULL;
    simple_mtx_lock(&lock);
    for (unsigned i = 0; i < CG_DRM_DEVICES && !d; i++)
        if (devices[i].busy && devices[i].screen == screen)
            d = &devices[i];
    simple_mtx_unlock(&lock);
    return d;
}

/* ---- contexts ------------------------------------------------------------ */

/* pipe->destroy of every context of this family: the context's vertex
 * buffers are unbound through the Gallium interface first, then the
 * driver's destroy runs. i915_set_vertex_buffers keeps a reference to each
 * bound buffer in the context (util_set_vertex_buffers_count,
 * i915_state.c:973-975) and i915_destroy releases the framebuffer and the
 * constant buffers but not those (i915_context.c:137-166; unchanged in Mesa
 * 24.1.7), while st/mesa's cso_unbind_context unbinds no vertex buffer
 * (cso_unbind_context, cso_context.c:295-402): every destroyed context
 * kept its last vertex buffer, the 512 KiB glBegin/glEnd upload buffer of
 * vbo_exec_vtx_map (vbo_exec_draw.c:248, ctx->Const.glBeginEndBufferSize),
 * alive for the life of the process. softpipe
 * releases them in its destroy (sp_context.c:116-117). The unbind is the
 * one st/mesa issues when it changes vertex buffers
 * (cso_set_vertex_buffers_and_elements, cso_context.c:1166); no upstream
 * logic changes. */
static void context_destroy(struct pipe_context *pipe) {
    struct device *d = device_of_screen(pipe->screen);
    if (!d || !d->context_destroy)
        return;
    pipe->set_vertex_buffers(pipe, 0, 0, PIPE_MAX_ATTRIBS, false, NULL);
    d->context_destroy(pipe);
}

static struct pipe_context *context_create(struct pipe_screen *screen, void *priv, unsigned flags) {
    struct device *d = device_of_screen(screen);
    if (!d || !d->context_create)
        return NULL;
    struct pipe_context *pipe = d->context_create(screen, priv, flags);
    if (!pipe)
        return NULL;
    /* Every context of the driver has the same destroy (i915_destroy,
     * i915_context.c:196). */
    simple_mtx_lock(&lock);
    d->context_destroy = pipe->destroy;
    simple_mtx_unlock(&lock);
    pipe->destroy = context_destroy;
    return pipe;
}

/* screen->destroy of every screen of this family: the driver's destroy
 * (i915_destroy_screen destroys the winsys, whose buffer manager closes its
 * objects on the descriptor), then the family's descriptor and records. */
static void screen_destroy(struct pipe_screen *screen) {
    struct device *d = device_of_screen(screen);
    if (!d)
        return;
    d->destroy(screen);
    cg_drm_close(d->fd);
    device_release(d);
}

static bool getparam(int fd, int param, int *value) {
    struct drm_i915_getparam gp;
    memset(&gp, 0, sizeof(gp));
    gp.param = param;
    gp.value = value;
    return drmIoctl(fd, DRM_IOCTL_I915_GETPARAM, &gp) == 0;
}

static struct pipe_screen *screen_create(const struct cm_display *display) {
    if (!display || display->driver != CG_FAMILY_I915 || !display->ioctl)
        return NULL;
    struct device *d = NULL;
    simple_mtx_lock(&lock);
    for (unsigned i = 0; i < CG_DRM_DEVICES && !d; i++)
        if (!devices[i].busy)
            d = &devices[i];
    if (d) {
        d->busy = true;
        d->kernel = *display;
        d->personality = *display;
        d->personality.ioctl = interposer;
        d->personality.opaque = d;
        d->fd = -1;
    }
    simple_mtx_unlock(&lock);
    if (!d)
        return NULL;
    int fd = cg_drm_open(&d->personality);
    if (fd < 0) {
        device_release(d);
        return NULL;
    }
    struct pipe_screen *screen = NULL;
    drmVersionPtr version = drmGetVersion(fd);
    int id = 0, execbuf2 = 0;
    if (version && version->name && !strcmp(version->name, "i915") && getparam(fd, I915_PARAM_CHIPSET_ID, &id) &&
        admitted((uint32_t)id) && getparam(fd, I915_PARAM_HAS_EXECBUF2, &execbuf2)) {
        struct i915_winsys *iws = i915_drm_winsys_create(fd);
        if (iws) {
            /* Unmap when the last user unmaps (see the head of this file). */
            drm_intel_bufmgr_gem_set_vma_cache_size(i915_drm_winsys(iws)->gem_manager, 0);
            d->iws = iws;
            d->map = iws->buffer_map;
            iws->buffer_map = buffer_map;
            screen = i915_screen_create(iws);
            if (!screen)
                iws->destroy(iws);
        }
    }
    drmFreeVersion(version);
    if (!screen) {
        cg_drm_close(fd);
        device_release(d);
        return NULL;
    }
    simple_mtx_lock(&lock);
    d->fd = fd;
    d->screen = screen;
    d->destroy = screen->destroy;
    d->context_create = screen->context_create;
    simple_mtx_unlock(&lock);
    screen->destroy = screen_destroy;
    screen->context_create = context_create;
    return screen;
}

/* ---- present ------------------------------------------------------------- */

static bool format_presentable(enum pipe_format format, uint32_t color_bits) {
    if (color_bits == 32)
        return format == PIPE_FORMAT_B8G8R8X8_UNORM || format == PIPE_FORMAT_B8G8R8A8_UNORM;
    return color_bits == 16 && format == PIPE_FORMAT_B5G6R5_UNORM;
}

/* The frame through the driver's transfer path into the display plane. */
static int cpu_present(const struct cm_display *d, struct pipe_context *pipe, struct pipe_resource *color,
                       unsigned cpp) {
    uint64_t last = (uint64_t)d->front + (uint64_t)(d->height - 1) * d->color_pitch + (uint64_t)d->width * cpp;
    if (!d->framebuffer || d->color_pitch < (uint64_t)d->width * cpp || last > d->framebuffer_bytes)
        return -EINVAL; /* a buffer-object display of sdk/mesa/device.c carries no plane */
    struct pipe_box box;
    u_box_2d(0, 0, (int)d->width, (int)d->height, &box);
    struct pipe_transfer *transfer = NULL;
    const unsigned char *map = pipe->texture_map(pipe, color, 0, PIPE_MAP_READ, &box, &transfer);
    if (!map || !transfer)
        return -EIO;
    int e = 0;
    if (transfer->stride < d->width * cpp)
        e = -EIO;
    else
        /* Row 0 of a window-system colour buffer is the top row (st/mesa
         * draws winsys framebuffers inverted), as in the softpipe family. */
        for (uint32_t y = 0; y < d->height; y++)
            memcpy(d->framebuffer + d->front + (size_t)y * d->color_pitch, map + (size_t)y * transfer->stride,
                   (size_t)d->width * cpp);
    pipe->texture_unmap(pipe, transfer);
    return e;
}

static int present(const struct cm_display *d, struct pipe_screen *screen, struct pipe_context *pipe,
                   struct pipe_resource *color) {
    if (!d || !screen || !pipe || !color || d->read_only)
        return -EINVAL;
    unsigned cpp = util_format_get_blocksize(color->format);
    if (!format_presentable(color->format, d->color_bits) || color->width0 != d->width ||
        color->height0 != d->height || !d->width || !d->height || d->width > 4096 || d->height > 4096)
        return -EINVAL;
    struct device *dev = device_of_screen(screen);
    if (!dev)
        return -ENODEV;
    /* Submit what the context still holds and wait for it. The driver's
     * fence_finish answers false even after a completed wait (it compares
     * the winsys' 0 with 1, i915_screen.c:607-617, i915_drm_fence.c:65-80),
     * so the wait's result is read with a second, non-blocking query: the
     * winsys drops the fence's batch object once it has waited. */
    struct pipe_fence_handle *fence = NULL;
    pipe->flush(pipe, &fence, 0);
    if (!fence)
        return -EIO;
    (void)screen->fence_finish(screen, NULL, fence, PIPE_TIMEOUT_INFINITE);
    bool done = screen->fence_finish(screen, NULL, fence, 0);
    screen->fence_reference(screen, &fence, NULL);
    if (!done)
        return -ETIMEDOUT;
    struct winsys_handle handle;
    memset(&handle, 0, sizeof(handle));
    handle.type = WINSYS_HANDLE_TYPE_KMS;
    if (!screen->resource_get_handle(screen, pipe, color, &handle, 0) || !handle.handle ||
        handle.stride < d->width * cpp)
        return -EIO;
    struct cg_drm_present request;
    memset(&request, 0, sizeof(request));
    request.handle = handle.handle;
    request.offset = handle.offset;
    request.pitch = handle.stride;
    request.width = d->width;
    request.height = d->height;
    request.cpp = cpp;
    int e = drmIoctl(dev->fd, CG_DRM_IOCTL_PRESENT, &request) ? -errno : 0;
    if (e == -ENOTTY || e == -EOPNOTSUPP)
        e = cpu_present(d, pipe, color, cpp);
    return e;
}

const struct cg_family cg_i915_family = {
    .id = CG_FAMILY_I915,
    .name = "i915",
    .screen_create = screen_create,
    .present = present,
};
