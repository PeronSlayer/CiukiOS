/* SPDX-License-Identifier: MIT
 * Linux drm_vm.c's authenticated _DRM_SHM mapping, on CiukiOS ua_shared.
 * The owner passes only its SAREA allocation, including the DRI lock.
 * VM callbacks live in the kernel, never in a display module. */
#include <ciuki/kernel.h>
#include <ciuki/mm.h>
#include <ciuki/cpu.h>
#include <ciuki/process.h>
#include <ciuki/uaddr.h>
#include "shared_map.h"
struct drm_shared_map {
    uint32_t physical, bytes, refs, callbacks, base;
    struct uaddr *space;
    uint32_t pid;
};
static void retain(void *object)
{ struct drm_shared_map *m = object; __atomic_add_fetch(&m->refs, 1, __ATOMIC_ACQ_REL); }
static void release(void *object)
{
    struct drm_shared_map *m = object;
    /* The last extent/fault reference can end in another task. Publish
     * callback completion after its metadata stores, so close cannot free
     * the record between the final decrement and those stores. */
    __atomic_add_fetch(&m->callbacks, 1, __ATOMIC_SEQ_CST);
    if (!__atomic_sub_fetch(&m->refs, 1, __ATOMIC_SEQ_CST)) { m->base = 0; m->space = NULL; }
    __atomic_sub_fetch(&m->callbacks, 1, __ATOMIC_SEQ_CST);
}
static uint32_t page(void *object, uint32_t index)
{
    const struct drm_shared_map *m = object;
    return index < m->bytes / PAGE_SIZE ? m->physical + index * PAGE_SIZE : 0;
}
static int fault(void *object, uint32_t index, uint32_t *frame)
{ *frame = page(object, index); return *frame ? 0 : -EFAULT; }
struct drm_shared_map *drm_shared_map_create(void *backing, uint32_t bytes)
{
    uintptr_t at = (uintptr_t)backing;
    if (at > UINT32_MAX || !bytes || (bytes & (PAGE_SIZE - 1)) || (at & (PAGE_SIZE - 1)) || at < KERNEL_VBASE ||
        bytes > UINT32_MAX - at) return NULL;
    uint32_t physical = V2P(backing);
    for (uint32_t off = 0; off < bytes; off += PAGE_SIZE) {
        uint32_t pte = vmm_kernel_pte(at + off);
        if ((pte & ~4095u) != physical + off || (pte & (PTE_P | PTE_U | PTE_W)) != (PTE_P | PTE_W) ||
            (pte & (PTE_PCD | PTE_PWT))) return NULL;
    }
    struct drm_shared_map *m = kmalloc(sizeof(*m));
    if (m) { memset(m, 0, sizeof(*m)); m->physical = physical; m->bytes = bytes; }
    return m;
}
int drm_shared_map_control(struct drm_shared_map *m, uint32_t pid, uint32_t command, void *record, uint32_t bytes)
{
    struct process *p = proc_current();
    if (!m || !p || p->pid != pid || !p->memory || !record) return -EACCES;
    if (command == CIUKI_DRM_IOCTL_MAP) {
        if (bytes != sizeof(struct ciuki_drm_map) || !ua_map_shared) return -EINVAL;
        struct ciuki_drm_map *r = record;
        if (r->offset || r->bytes != m->bytes || r->pad ||
            (r->prot != PROT_READ && r->prot != (PROT_READ | PROT_WRITE))) return -EINVAL;
        if (__atomic_load_n(&m->refs, __ATOMIC_SEQ_CST) ||
            __atomic_load_n(&m->callbacks, __ATOMIC_SEQ_CST)) return -EBUSY;
        const struct ua_shared shared = { m, retain, release, page, fault };
        int32_t base = ua_map_shared(p->memory, m->bytes, r->prot, r->prot, &shared);
        if (base < 0) return base;
        m->space = p->memory; m->pid = pid; m->base = base; r->address = (uint32_t)base;
        return 0;
    }
    if (command == CIUKI_DRM_IOCTL_UNMAP) {
        if (bytes != sizeof(struct ciuki_drm_unmap)) return -EINVAL;
        struct ciuki_drm_unmap *r = record;
        if (!m->refs || m->space != p->memory || r->address != m->base || r->bytes != m->bytes) return -EINVAL;
        return ua_munmap(m->space, m->base, m->bytes);
    }
    return -ENOTTY;
}
int drm_shared_map_close(struct drm_shared_map *m)
{
    if (!m) return 0;
    if (__atomic_load_n(&m->callbacks, __ATOMIC_SEQ_CST)) return -EBUSY;
    struct process *p = m->pid ? proc_find(m->pid) : NULL;
    if (m->base && m->space && p && p->memory == m->space) {
        /* A client may have split/unmapped/reused this VA through mmap.
         * Only the intact original area can be removed here. Remaining
         * partial/inherited aliases keep close busy until their VM refs
         * end; never remove another allocation at a recycled address. */
        const struct ua_extent *at = ua_find(m->space, m->base);
        if (at && at->base == m->base && at->end == m->base + m->bytes && at->shared.object == m) {
            int e = ua_munmap(m->space, m->base, m->bytes);
            if (e) return e;
            m->base = 0; m->space = NULL;
        }
    }
    if (__atomic_load_n(&m->refs, __ATOMIC_SEQ_CST) ||
        __atomic_load_n(&m->callbacks, __ATOMIC_SEQ_CST)) return -EBUSY;
    kfree(m); return 0;
}
