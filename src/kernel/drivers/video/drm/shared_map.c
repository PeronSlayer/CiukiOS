/* SPDX-License-Identifier: MIT
 * Linux drm_vm.c's authenticated _DRM_SHM mapping, on CiukiOS ua_shared.
 * The owner passes only its SAREA allocation, including the DRI lock.
 * VM callbacks live in the kernel, never in a display module. */
#include <ciuki/kernel.h>
#include <ciuki/mm.h>
#include <ciuki/cpu.h>
#include <ciuki/process.h>
#include <ciuki/uaddr.h>
#include <ciuki/kpages.h>
#include "shared_map.h"
/* fx-chromefin part 14 (the lost-device path): a client the kernel retires
 * while its process lives (an accelerator recovery or mode stop, a lease
 * revoke: mesa_owner.c close_device) keeps its view. Linux keeps a _DRM_SHM
 * map's pages while a vma maps them (drm_vm.c drm_vm_shm_fault and
 * drm_vm_shm_close free the map only after the last vma); here the backing is
 * the display module's SAREA and is freed with its master, so the view is
 * revoked instead (ua_revoke_shared) and faults in private zero pages, as
 * TTM maps a dummy page into a buffer object's vma after drm_dev_unplug
 * (ttm_bo_vm.c ttm_bo_vm_dummy_page). The user library reads its lost
 * device's SAREA without a fault (sdk/mesa/drivers/unichrome/unichrome.c
 * rebound); the record lives until that view's last reference. */
struct drm_shared_map {
    uint32_t physical, bytes, refs, callbacks, base;
    struct uaddr *space;
    uint32_t pid;
    void *dummy;            /* zeroed pages of `bytes`, allocated by MAP */
    uint32_t revoked;       /* page/fault answer the dummy pages */
    uint32_t orphan;        /* closed with the revoked view mapped: its last release frees */
};
static void retain(void *object)
{ struct drm_shared_map *m = object; __atomic_add_fetch(&m->refs, 1, __ATOMIC_ACQ_REL); }
static void destroy(struct drm_shared_map *m)
{
    if (m->dummy) kpages_free(m->dummy, m->bytes);
    kfree(m);
}
static void release(void *object)
{
    struct drm_shared_map *m = object;
    /* The last extent/fault reference can end in another task. Publish
     * callback completion after its metadata stores, so close cannot free
     * the record between the final decrement and those stores. An orphan
     * is freed by its last reference only (close no longer holds it). */
    __atomic_add_fetch(&m->callbacks, 1, __ATOMIC_SEQ_CST);
    bool last = !__atomic_sub_fetch(&m->refs, 1, __ATOMIC_SEQ_CST);
    if (last) { m->base = 0; m->space = NULL; }
    bool free_now = last && __atomic_load_n(&m->orphan, __ATOMIC_SEQ_CST);
    __atomic_sub_fetch(&m->callbacks, 1, __ATOMIC_SEQ_CST);
    if (free_now) destroy(m);
}
static uint32_t page(void *object, uint32_t index)
{
    const struct drm_shared_map *m = object;
    if (index >= m->bytes / PAGE_SIZE) return 0;
    if (__atomic_load_n(&m->revoked, __ATOMIC_SEQ_CST)) return V2P(m->dummy) + index * PAGE_SIZE;
    return m->physical + index * PAGE_SIZE;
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
        /* The revocation's pages exist before the view does, so close never
         * needs an allocation (it runs in an accelerator stop). */
        if (!m->dummy && !(m->dummy = kpages_alloc(m->bytes))) return -ENOMEM;
        const struct ua_shared shared = { m, retain, release, page, fault };
        int32_t base = ua_map_shared(p->memory, m->bytes, r->prot, r->prot, &shared);
        /* A user address at or above 0x80000000 is a success: errors are the
         * top CIUKI_SYSCALL_ERROR_MAX values (abi.h), as every other
         * ua_map_shared caller tests (fx-recland review r2 finding 1). */
        if ((uint32_t)base >= (uint32_t)-CIUKI_SYSCALL_ERROR_MAX) return base;
        m->space = p->memory; m->pid = pid; m->base = base; r->address = (uint32_t)base;
        return 0;
    }
    if (command == CIUKI_DRM_IOCTL_UNMAP) {
        if (bytes != sizeof(struct ciuki_drm_unmap)) return -EINVAL;
        struct ciuki_drm_unmap *r = record;
        if (m->refs && m->space == p->memory && r->address == m->base && r->bytes == m->bytes)
            return ua_munmap(m->space, m->base, m->bytes);
        /* fx-chromefin part 14: the caller's own revoked view of an earlier,
         * closed record (its device was reopened on this client) goes the
         * same way: exactly that intact area, nothing at a reused address. */
        const struct ua_extent *at = ua_find(p->memory, r->address);
        const struct drm_shared_map *old = at && at->shared.retain == retain ? at->shared.object : NULL;
        if (!old || old == m || !__atomic_load_n(&old->orphan, __ATOMIC_SEQ_CST) || old->space != p->memory ||
            at->base != r->address || at->base != old->base || r->bytes != old->bytes ||
            at->end != old->base + old->bytes) return -EINVAL;
        return ua_munmap(p->memory, r->address, r->bytes);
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
            /* fx-chromefin part 14: the client's process lives on (its user
             * library still reads the view: a lost device). The view, and
             * only it, holds the record: its pages are revoked to the dummy
             * pages and the record becomes the view's. A record with other
             * references (an inherited alias, a fault in flight) keeps the
             * old rule below: busy until they end. */
            if (m->dummy && __atomic_load_n(&m->refs, __ATOMIC_SEQ_CST) == 1) {
                retain(m);  /* close's own reference across the revocation */
                __atomic_store_n(&m->revoked, 1, __ATOMIC_SEQ_CST);
                (void)ua_revoke_shared(m->space, m->base, m->bytes, m);
                __atomic_store_n(&m->orphan, 1, __ATOMIC_SEQ_CST);
                release(m); /* frees it if the view went meanwhile */
                return 0;
            }
            int e = ua_munmap(m->space, m->base, m->bytes);
            if (e) return e;
            m->base = 0; m->space = NULL;
        }
    }
    if (__atomic_load_n(&m->refs, __ATOMIC_SEQ_CST) ||
        __atomic_load_n(&m->callbacks, __ATOMIC_SEQ_CST)) return -EBUSY;
    destroy(m); return 0;
}
