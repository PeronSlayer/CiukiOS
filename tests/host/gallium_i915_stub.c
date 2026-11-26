/* SPDX-License-Identifier: MIT
 * fx-i915 round 4 (gen3): the recording kernel stub behind the seam of
 * tests/host/gallium_i915_kernel.h. Not an i915 model: a GEM object table
 * (memory per object, PWRITE/PREAD, relocation processing as
 * i915_gem_execbuffer.c relocate_entry writes target offset + delta into the
 * object) with Linux v6.1.100's answers for the queries libdrm_intel 2.4.110
 * and the Mesa 21.3.9 i915 winsys make. Nothing is executed: the colour
 * buffer keeps what was written into it with PWRITE (zeroes for a new
 * object, as shmem pages are).
 *
 * Request numbers and argument records are the ones of Linux v6.1.100
 * include/uapi/drm/i915_drm.h and drm.h (third_party/linux-i915-6.1.100),
 * as scripts/headers_install.sh installs them (__user removed). Answers:
 *   DRM_IOCTL_VERSION     i915 1.6.0 "20201103" "Intel Graphics"
 *                         (i915_driver.h:16-18, i915_driver.c driver major/
 *                         minor), strings as drm_ioctl.c drm_copy_field;
 *   I915_GETPARAM         i915_getparam.c:22-176 for a gen3 board: one
 *                         render engine (HAS_BSD/HAS_BLT/HAS_VEBOX 0), no
 *                         LLC, the "always true" list 1, fences 8 on 915 and
 *                         16 on 945 (intel_ggtt_fencing.c
 *                         intel_ggtt_init_fences), anything else -EINVAL;
 *   GEM_GET_APERTURE      256 MiB, all available;
 *   GEM_CREATE            size rounded up to pages (i915_gem_create.c),
 *                         -EINVAL for 0;
 *   GEM_SET_TILING        fx-i915 round 7: NONE, or X with a power-of-two
 *                         stride of 512..8192 bytes (gem/i915_gem_tiling.c
 *                         i915_tiling_ok on gen3), kept per object; Y
 *                         -EINVAL (the client asks X: i915_debug.c 54);
 *                         swizzle NONE (a single-channel board);
 *   GEM_MMAP_GTT          fx-i915 round 8: the object's mmap offset, as
 *                         Linux's vma manager hands them out (one range of
 *                         pages per object, DRM_FILE_PAGE_OFFSET_START);
 *   CG_DRM_IOCTL_MAP      round 8: a mapping of that offset is the object's
 *                         own bytes (this stub renders nothing and keeps no
 *                         tiled layout: the fenced GTT view is the real
 *                         module's, tests/host/test_i915_port.py gtt-mmap);
 *   CG_DRM_IOCTL_UNMAP    ends it (the address and length of a MAP);
 *   GEM_MADVISE           retained = 1; GEM_BUSY busy = 0; SET_DOMAIN,
 *                         SW_FINISH, THROTTLE, WAIT 0;
 *   CG_DRM_IOCTL_PRESENT  0 when the record names a live object that holds
 *                         the frame (or -ENOTTY with
 *                         GALLIUM_I915_KERNEL_NO_PRESENT);
 *   GEM_MMAP, GEM_MMAP_OFFSET: the winsys never asks (the recorder fails
 *                         the test if it does); -ENODEV. */
#include "i915_drm.h"
#include "cg_drm.h"
#include "gallium_i915_kernel.h"
#undef NDEBUG
#include <assert.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>

#define HANDLES 4096u
#define PAGE 4096u

struct object {
    unsigned char *memory; /* NULL: free handle */
    uint64_t size, gtt;
    uint32_t tiling, stride; /* round 7: SET_TILING */
    uint64_t mmap_offset;    /* round 8: GEM_MMAP_GTT's answer (0 none yet) */
    unsigned maps;           /* live CG_DRM_IOCTL_MAP mappings */
};
/* include/drm/drm_vma_manager.h: DRM_FILE_PAGE_OFFSET_START on a 32-bit
 * kernel (0x10000 pages), the first offset an ILP32 kernel hands out. */
#define MMAP_OFFSET_START (0x10000ull << 12)

struct stub {
    uint32_t pci;
    unsigned flags;
    struct object objects[HANDLES];
    uint32_t next;
    uint64_t next_gtt;
    unsigned live;
    unsigned tiled_objects; /* round 7 */
    uint64_t next_mmap;     /* round 8 */
    unsigned maps, unmaps;
};

static struct object *object(struct stub *s, uint32_t handle) {
    return handle && handle < HANDLES && s->objects[handle].memory ? &s->objects[handle] : NULL;
}

/* drm_ioctl.c drm_copy_field: copy at most the caller's length, report the full one. */
static void copy_field(char *to, __kernel_size_t *len, const char *value) {
    size_t n = strlen(value);
    size_t copy = *len < n ? *len : n;
    if (copy && to)
        memcpy(to, value, copy);
    *len = n;
}

static int getparam(struct stub *s, struct drm_i915_getparam *gp) {
    int value;
    int is_945 = s->pci == 0x2772 || s->pci == 0x27A2 || s->pci == 0x27AE;
    switch (gp->param) {
    case I915_PARAM_CHIPSET_ID:
        value = (int)s->pci;
        break;
    case I915_PARAM_NUM_FENCES_AVAIL:
        value = is_945 ? 16 : 8;
        break;
    case I915_PARAM_HAS_BSD:
    case I915_PARAM_HAS_BLT:
    case I915_PARAM_HAS_VEBOX:
    case I915_PARAM_HAS_LLC:
        value = 0;
        break;
    case I915_PARAM_HAS_EXECBUF2:
    case I915_PARAM_HAS_RELAXED_FENCING:
    case I915_PARAM_HAS_WAIT_TIMEOUT:
    case I915_PARAM_HAS_EXEC_SOFTPIN:
    case I915_PARAM_HAS_EXEC_ASYNC:
        value = 1;
        break;
    default:
        return -EINVAL;
    }
    *gp->value = value;
    return 0;
}

static int execbuffer(struct stub *s, struct drm_i915_gem_execbuffer2 *eb) {
    struct drm_i915_gem_exec_object2 *objects = (void *)(uintptr_t)eb->buffers_ptr;
    if (!eb->buffer_count || !objects)
        return -EINVAL;
    for (uint32_t i = 0; i < eb->buffer_count; i++) {
        struct object *o = object(s, objects[i].handle);
        if (!o)
            return -ENOENT;
        struct drm_i915_gem_relocation_entry *r = (void *)(uintptr_t)objects[i].relocs_ptr;
        if (objects[i].relocation_count && !r)
            return -EFAULT;
        for (uint32_t k = 0; k < objects[i].relocation_count; k++) {
            struct object *target = object(s, r[k].target_handle);
            if (!target)
                return -ENOENT;
            if (r[k].offset > o->size - 4 || (r[k].offset & 3))
                return -EINVAL;
            if (r[k].delta >= target->size)
                return -EINVAL;
            uint32_t address = (uint32_t)(target->gtt + r[k].delta);
            memcpy(o->memory + r[k].offset, &address, 4);
            r[k].presumed_offset = target->gtt;
        }
        objects[i].offset = o->gtt;
    }
    struct object *batch = object(s, objects[eb->buffer_count - 1].handle);
    if ((uint64_t)eb->batch_start_offset + eb->batch_len > batch->size || (eb->batch_len & 7))
        return -EINVAL;
    return 0;
}

static int stub_ioctl(void *ctx, unsigned long request, void *arg) {
    struct stub *s = ctx;
    switch (request) {
    case DRM_IOCTL_VERSION: {
        struct drm_version *v = arg;
        v->version_major = 1;
        v->version_minor = 6;
        v->version_patchlevel = 0;
        copy_field(v->name, &v->name_len, "i915");
        copy_field(v->date, &v->date_len, "20201103");
        copy_field(v->desc, &v->desc_len, "Intel Graphics");
        return 0;
    }
    case DRM_IOCTL_I915_GETPARAM:
        return getparam(s, arg);
    case DRM_IOCTL_I915_GEM_GET_APERTURE: {
        struct drm_i915_gem_get_aperture *a = arg;
        a->aper_size = 256ull << 20;
        a->aper_available_size = 256ull << 20;
        return 0;
    }
    case DRM_IOCTL_I915_GEM_CREATE: {
        struct drm_i915_gem_create *c = arg;
        uint64_t size = (c->size + PAGE - 1) & ~(uint64_t)(PAGE - 1);
        if (!size)
            return -EINVAL;
        uint32_t h = 0;
        for (uint32_t n = 0; n < HANDLES - 1 && !h; n++) {
            uint32_t candidate = 1 + (s->next + n) % (HANDLES - 1);
            if (!s->objects[candidate].memory)
                h = candidate;
        }
        if (!h)
            return -ENOMEM;
        s->next = h;
        s->objects[h].memory = calloc(1, size);
        assert(s->objects[h].memory);
        s->objects[h].size = size;
        s->objects[h].gtt = s->next_gtt;
        s->next_gtt += size;
        s->live++;
        c->handle = h;
        return 0;
    }
    case DRM_IOCTL_GEM_CLOSE: {
        struct object *o = object(s, ((struct drm_gem_close *)arg)->handle);
        if (!o)
            return -EINVAL;
        assert(!o->maps); /* libdrm unmaps before GEM_CLOSE (drm_intel_gem_bo_free) */
        free(o->memory);
        memset(o, 0, sizeof(*o));
        s->live--;
        return 0;
    }
    case DRM_IOCTL_I915_GEM_PWRITE: {
        struct drm_i915_gem_pwrite *w = arg;
        struct object *o = object(s, w->handle);
        if (!o)
            return -ENOENT;
        if (w->offset > o->size || w->size > o->size - w->offset)
            return -EINVAL;
        if (w->size && !w->data_ptr)
            return -EFAULT;
        memcpy(o->memory + w->offset, (const void *)(uintptr_t)w->data_ptr, (size_t)w->size);
        return 0;
    }
    case DRM_IOCTL_I915_GEM_PREAD: {
        struct drm_i915_gem_pread *r = arg;
        struct object *o = object(s, r->handle);
        if (!o)
            return -ENOENT;
        if (r->offset > o->size || r->size > o->size - r->offset)
            return -EINVAL;
        if (r->size && !r->data_ptr)
            return -EFAULT;
        memcpy((void *)(uintptr_t)r->data_ptr, o->memory + r->offset, (size_t)r->size);
        return 0;
    }
    case DRM_IOCTL_I915_GEM_SET_DOMAIN:
        return object(s, ((struct drm_i915_gem_set_domain *)arg)->handle) ? 0 : -ENOENT;
    case DRM_IOCTL_I915_GEM_SW_FINISH:
        return object(s, ((struct drm_i915_gem_sw_finish *)arg)->handle) ? 0 : -ENOENT;
    case DRM_IOCTL_I915_GEM_BUSY: {
        struct drm_i915_gem_busy *b = arg;
        if (!object(s, b->handle))
            return -ENOENT;
        b->busy = 0;
        return 0;
    }
    case DRM_IOCTL_I915_GEM_WAIT:
        return object(s, ((struct drm_i915_gem_wait *)arg)->bo_handle) ? 0 : -ENOENT;
    case DRM_IOCTL_I915_GEM_MADVISE: {
        struct drm_i915_gem_madvise *m = arg;
        if (!object(s, m->handle))
            return -ENOENT;
        m->retained = 1;
        return 0;
    }
    case DRM_IOCTL_I915_GEM_THROTTLE:
        return 0;
    case DRM_IOCTL_I915_GEM_SET_TILING: {
        struct drm_i915_gem_set_tiling *t = arg;
        struct object *o = object(s, t->handle);
        if (!o)
            return -ENOENT;
        if (t->tiling_mode == I915_TILING_X &&
            (t->stride < 512 || t->stride > 8192 || (t->stride & (t->stride - 1))))
            return -EINVAL;
        if (t->tiling_mode != I915_TILING_NONE && t->tiling_mode != I915_TILING_X)
            return -EINVAL;
        o->tiling = t->tiling_mode;
        o->stride = t->tiling_mode == I915_TILING_NONE ? 0 : t->stride;
        t->stride = o->stride;
        t->swizzle_mode = I915_BIT_6_SWIZZLE_NONE;
        s->tiled_objects += o->tiling != I915_TILING_NONE;
        return 0;
    }
    case DRM_IOCTL_I915_GEM_GET_TILING: {
        struct drm_i915_gem_get_tiling *t = arg;
        struct object *o = object(s, t->handle);
        if (!o)
            return -ENOENT;
        t->tiling_mode = o->tiling;
        t->swizzle_mode = I915_BIT_6_SWIZZLE_NONE;
        t->phys_swizzle_mode = I915_BIT_6_SWIZZLE_NONE;
        return 0;
    }
    case DRM_IOCTL_I915_GEM_MMAP_GTT: {
        struct drm_i915_gem_mmap_gtt *m = arg;
        struct object *o = object(s, m->handle);
        if (!o)
            return -ENOENT;
        if (!o->mmap_offset) {
            o->mmap_offset = MMAP_OFFSET_START + s->next_mmap;
            s->next_mmap += o->size;
        }
        m->offset = o->mmap_offset;
        return 0;
    }
    case CG_DRM_IOCTL_MAP: {
        struct cg_drm_map *m = arg;
        struct object *o = NULL;
        for (uint32_t h = 1; h < HANDLES && !o; h++)
            if (s->objects[h].memory && s->objects[h].mmap_offset == m->offset)
                o = &s->objects[h];
        if (!o || !m->bytes || m->bytes > o->size || m->pad || (m->prot != 1 && m->prot != 3))
            return o ? -EINVAL : -EACCES;  /* drm_gem_mmap: an unknown node, or longer than the object */
        o->maps++;
        s->maps++;
        m->address = (uint64_t)(uintptr_t)o->memory;
        return 0;
    }
    case CG_DRM_IOCTL_UNMAP: {
        const struct cg_drm_unmap *u = arg;
        for (uint32_t h = 1; h < HANDLES; h++) {
            struct object *o = &s->objects[h];
            if (o->memory && o->maps && (uint64_t)(uintptr_t)o->memory == u->address &&
                ((u->bytes + PAGE - 1) & ~(uint64_t)(PAGE - 1)) <= o->size) {
                o->maps--;
                s->unmaps++;
                return 0;
            }
        }
        return -EINVAL;
    }
    case DRM_IOCTL_I915_GEM_EXECBUFFER2:
    case DRM_IOCTL_I915_GEM_EXECBUFFER2_WR: /* same number, i915_driver.c's table entry is _WR */
        return execbuffer(s, arg);
    case CG_DRM_IOCTL_PRESENT: {
        const struct cg_drm_present *p = arg;
        if (s->flags & GALLIUM_I915_KERNEL_NO_PRESENT)
            return -ENOTTY;
        struct object *o = object(s, p->handle);
        if (!o)
            return -ENOENT;
        if (!p->width || !p->height || p->width > 4096 || p->height > 4096 || (p->cpp != 2 && p->cpp != 4) ||
            p->pitch < p->width * p->cpp ||
            (uint64_t)p->offset + (uint64_t)(p->height - 1) * p->pitch + (uint64_t)p->width * p->cpp > o->size)
            return -EINVAL;
        return 0;
    }
    case DRM_IOCTL_I915_GEM_MMAP:
    case DRM_IOCTL_I915_GEM_MMAP_OFFSET:
        return -ENODEV;
    default:
        return -ENOTTY; /* drm_ioctl: an ioctl the driver does not have */
    }
}

static unsigned stub_live(void *ctx) { return ((struct stub *)ctx)->live; }

static void stub_close(void *ctx) {
    struct stub *s = ctx;
    for (uint32_t h = 0; h < HANDLES; h++)
        free(s->objects[h].memory);
    free(s);
}

int gallium_i915_kernel_open(struct gallium_i915_kernel *k, uint32_t pci_device, unsigned flags) {
    struct stub *s = calloc(1, sizeof(*s));
    if (!s)
        return -ENOMEM;
    s->pci = pci_device;
    s->flags = flags;
    s->next_gtt = 1u << 20;
    k->ioctl = stub_ioctl;
    k->live_objects = stub_live;
    k->close = stub_close;
    k->ctx = s;
    k->renders = 0;
    return 0;
}
