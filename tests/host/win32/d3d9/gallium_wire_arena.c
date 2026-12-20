/* SPDX-License-Identifier: MIT
 * fx-d3dbeta round 2: the Gallium module's CONTROL_REF wire in a 64-bit host
 * process, for the Direct3D boundaries of the Gallium families.
 *
 * sdk/gallium/drm_wire.c names the caller's memory with 32-bit addresses (an
 * i686 CiukiOS process) and refuses an argument above 4 GiB with -EFAULT.
 * A host process's heap and stack lie above 4 GiB, so the module cannot
 * reach the kernel model through drm.c and the transport, which copy user
 * memory by 32-bit address as the kernel does. This unit is linked into a
 * test copy of the host module in place of drm_wire.o (build.py
 * gallium_test_module); the production module and drm_wire.c are unchanged.
 *
 * It compiles drm_wire.c itself (its cg_drm_wire and cm_drivers renamed) and
 * serves every request through the production cg_drm_wire, on a copy of the
 * argument in a MAP_32BIT arena whose own user pointers name arena copies of
 * the memory they name: the GETPARAM value, the PWRITE/PREAD data, the
 * EXECBUFFER2 object array and its relocation arrays, the VERSION strings
 * (Linux uapi: i915_drm.h, drm.h). After the request, the argument's reply
 * bytes and the memory the kernel writes (GETPARAM value, PREAD data, the
 * relocation entries' presumed offsets, the VERSION strings) are copied back,
 * and the caller's own pointers restored, as drm_ioctl copies the argument
 * out after the call. The registry is the production one: every cm_driver
 * field is copied from drm_wire.c's table, wire_control alone differs.
 *
 * cm_test_wire_arena tells the boundary the arena, which its user copies
 * accept as the process's memory (a 32-bit address is the host address). An
 * argument naming memory the arena cannot hold, or a pointer field of a
 * request this unit does not know, is refused by the kernel's copy (-EFAULT),
 * never truncated. */
#include <stdint.h>
#include <string.h>
#define cg_drm_wire cg_drm_wire_production
#define cm_drivers cm_drivers_production
#include "drm_wire.c"
#undef cg_drm_wire
#undef cm_drivers
#include "i915_drm.h"
/* The host's mmap (ciuki/abi.h, which drm_wire.c includes, gives the CiukiOS
 * names their CiukiOS values). */
#undef PROT_NONE
#undef PROT_READ
#undef PROT_WRITE
#undef PROT_EXEC
#undef MAP_SHARED
#undef MAP_PRIVATE
#undef MAP_FIXED
#undef MAP_ANONYMOUS
#undef MAP_FAILED
#include <sys/mman.h>

#ifndef MAP_32BIT
#error "MAP_32BIT: the arena must lie below 4 GiB"
#endif
#define ARENA_BYTES (64u << 20)
static uint8_t *arena;
static size_t used;
static unsigned requests;

int cm_test_wire_arena(uint64_t *base, uint64_t *bytes, unsigned *count);
int cm_test_wire_arena(uint64_t *base, uint64_t *bytes, unsigned *count) {
    if (!arena)
        return -ENOMEM;
    *base = (uint64_t)(uintptr_t)arena;
    *bytes = ARENA_BYTES;
    *count = requests;
    return 0;
}

/* n bytes in the arena (16-aligned), a copy of src when src is given;
 * NULL when the arena cannot hold them. */
static void *low(const void *src, uint64_t n) {
    if (!n)
        return NULL;
    size_t at = (used + 15u) & ~(size_t)15u;
    if (n > ARENA_BYTES || at > ARENA_BYTES - n)
        return NULL;
    used = at + n;
    if (src)
        memcpy(arena + at, src, n);
    else
        memset(arena + at, 0, n);
    return arena + at;
}
static uint64_t u64(const void *p) { return (uint64_t)(uintptr_t)p; }

static int test_wire(void *opaque, cm_exchange exchange, unsigned request, void *data, size_t bytes) {
    if (!arena) {
        void *m = mmap(NULL, ARENA_BYTES, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
        if (m == MAP_FAILED)
            return -ENOMEM;
        if ((uint64_t)(uintptr_t)m + ARENA_BYTES > UINT32_MAX) {
            munmap(m, ARENA_BYTES);
            return -ENOMEM;
        }
        arena = m;
    }
    /* The production wire's own shape checks, on the caller's argument. */
    if (bytes != CG_DRM_IOC_SIZE(request) || bytes > CIUKI_DRM_IOCTL_ARGUMENT_MAX || (bytes && !data))
        return cg_drm_wire_production(opaque, exchange, request, data, bytes);
    requests++;
    used = 0;
    uint8_t *arg = bytes ? low(data, bytes) : NULL;
    if (bytes && !arg)
        return -ENOMEM;
    /* The pointers the argument names, staged (NULL stays NULL). */
    void *value = NULL, *payload = NULL, *objects = NULL;
    void *name = NULL, *date = NULL, *desc = NULL;
    struct drm_i915_gem_exec_object2 *staged = NULL;
    switch (request) {
    case DRM_IOCTL_I915_GETPARAM: {
        drm_i915_getparam_t *g = (void *)arg;
        if (g->value && !(value = low(g->value, sizeof(int))))
            return -ENOMEM;
        if (g->value)
            g->value = value;
        break;
    }
    case DRM_IOCTL_I915_GEM_PWRITE:
    case DRM_IOCTL_I915_GEM_PREAD: {
        struct drm_i915_gem_pwrite *w = (void *)arg;
        const void *src = request == DRM_IOCTL_I915_GEM_PWRITE ? (const void *)(uintptr_t)w->data_ptr : NULL;
        if (w->data_ptr && w->size && !(payload = low(src, w->size)))
            return -ENOMEM;
        if (payload)
            w->data_ptr = u64(payload);
        break;
    }
    case DRM_IOCTL_I915_GEM_EXECBUFFER2:
    case DRM_IOCTL_I915_GEM_EXECBUFFER2_WR: {
        struct drm_i915_gem_execbuffer2 *eb = (void *)arg;
        objects = (void *)(uintptr_t)eb->buffers_ptr;
        if (objects && eb->buffer_count) {
            if (!(staged = low(objects, (uint64_t)eb->buffer_count * sizeof(*staged))))
                return -ENOMEM;
            for (uint32_t i = 0; i < eb->buffer_count; i++) {
                uint64_t n = (uint64_t)staged[i].relocation_count * sizeof(struct drm_i915_gem_relocation_entry);
                void *r = staged[i].relocs_ptr && n ? low((const void *)(uintptr_t)staged[i].relocs_ptr, n) : NULL;
                if (n && staged[i].relocs_ptr && !r)
                    return -ENOMEM;
                if (r)
                    staged[i].relocs_ptr = u64(r);
            }
            eb->buffers_ptr = u64(staged);
        }
        break;
    }
    case DRM_IOCTL_VERSION: {
        struct drm_version *v = (void *)arg;
        if ((v->name && v->name_len && !(name = low(NULL, v->name_len))) ||
            (v->date && v->date_len && !(date = low(NULL, v->date_len))) ||
            (v->desc && v->desc_len && !(desc = low(NULL, v->desc_len))))
            return -ENOMEM;
        if (name)
            v->name = name;
        if (date)
            v->date = date;
        if (desc)
            v->desc = desc;
        break;
    }
    }
    int e = cg_drm_wire_production(opaque, exchange, request, arg, bytes);
    /* The memory the kernel wrote, then the argument with the caller's own
     * pointers (drm_ioctl copies the argument out whatever the result). */
    switch (request) {
    case DRM_IOCTL_I915_GETPARAM: {
        drm_i915_getparam_t *g = (void *)arg, *mine = data;
        if (value)
            memcpy(mine->value, value, sizeof(int));
        g->value = mine->value;
        break;
    }
    case DRM_IOCTL_I915_GEM_PWRITE:
    case DRM_IOCTL_I915_GEM_PREAD: {
        struct drm_i915_gem_pwrite *w = (void *)arg, *mine = data;
        if (payload && request == DRM_IOCTL_I915_GEM_PREAD)
            memcpy((void *)(uintptr_t)mine->data_ptr, payload, w->size);
        w->data_ptr = mine->data_ptr;
        break;
    }
    case DRM_IOCTL_I915_GEM_EXECBUFFER2:
    case DRM_IOCTL_I915_GEM_EXECBUFFER2_WR: {
        struct drm_i915_gem_execbuffer2 *eb = (void *)arg, *mine = data;
        struct drm_i915_gem_exec_object2 *callers = objects;
        if (staged)
            for (uint32_t i = 0; i < mine->buffer_count; i++) {
                uint64_t n = (uint64_t)callers[i].relocation_count * sizeof(struct drm_i915_gem_relocation_entry);
                if (n && callers[i].relocs_ptr)
                    memcpy((void *)(uintptr_t)callers[i].relocs_ptr, (void *)(uintptr_t)staged[i].relocs_ptr, n);
                uint64_t relocs = callers[i].relocs_ptr;
                callers[i] = staged[i];
                callers[i].relocs_ptr = relocs;
            }
        eb->buffers_ptr = mine->buffers_ptr;
        break;
    }
    case DRM_IOCTL_VERSION: {
        struct drm_version *v = (void *)arg, *mine = data;
        if (name)
            memcpy(mine->name, name, mine->name_len < v->name_len ? mine->name_len : v->name_len);
        if (date)
            memcpy(mine->date, date, mine->date_len < v->date_len ? mine->date_len : v->date_len);
        if (desc)
            memcpy(mine->desc, desc, mine->desc_len < v->desc_len ? mine->desc_len : v->desc_len);
        v->name = mine->name;
        v->date = mine->date;
        v->desc = mine->desc;
        break;
    }
    }
    if (bytes)
        memcpy(data, arg, bytes);
    return e;
}

/* The production registry with the arena wire. */
#define DRIVERS (sizeof(cm_drivers_production) / sizeof(cm_drivers_production[0]) - 1)
static struct cm_driver drivers[DRIVERS];
_Static_assert(DRIVERS == 4, "drm_wire.c lists four families (r300, nv30, svga, i915)");
const struct cm_driver *const cm_drivers[DRIVERS + 1] = {&drivers[0], &drivers[1], &drivers[2], &drivers[3], NULL};
__attribute__((constructor)) static void test_wire_registry(void) {
    for (unsigned i = 0; i < DRIVERS; i++) {
        drivers[i] = *cm_drivers_production[i];
        drivers[i].wire_control = test_wire;
    }
}
