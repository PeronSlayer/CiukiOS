/* SPDX-License-Identifier: MIT
 * fx-chromefin part 16 (review r7 finding 4): the uaddr and physical-memory
 * side of src/kernel/drivers/video/drm/shared_map.c for a host program whose
 * user library really writes through its view (the UniChrome loader's lock
 * word and ctxOwner). tests/host/drm_shared_map_test.c's mock answers fixed
 * numbers; here:
 *  - a frame is a page of one memfd ("physical memory"), given out the
 *    first time a ua_shared.page() answer names it (the module's SAREA
 *    frames, and the record's dummy frames after a revocation);
 *  - ua_map_shared makes a view at a 32-bit host address (the ABI's
 *    ciuki_drm_map.address) whose pages map the frames page() answers, as
 *    uaddr.c installs them (proc/uaddr.c ua_map_shared/shared_fault);
 *  - ua_revoke_shared maps every page again from page(), as the next fault
 *    after uaddr.c's revocation does (shared_fault re-reads the object);
 *  - ua_munmap removes the view and drops its reference (ua_munmap's
 *    release); shm_host_exit is the process's exit.
 * The record itself, its revocation, orphan and dead-view rules are the
 * production file, unchanged. */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/process.h>
#include <ciuki/uaddr.h>
#include <assert.h>
#include <stdlib.h>
#include "drm_shared_map_host.h"
#define SHM_VIEWS 8u
static struct process process;
static struct uaddr space;
static struct ua_extent views[SHM_VIEWS];
static int view_live[SHM_VIEWS];
struct shm_host_counts shm_host;
void shm_host_init(uint32_t pid)
{
    shm_mem_init();
    process.pid = pid; process.memory = &space;
}
/* The pages of a view mapped from what page() answers now. */
static void install(struct ua_extent *e)
{
    for (uint32_t i = 0; i < (e->end - e->base) / PAGE_SIZE; i++) {
        uint32_t frame = e->shared.page(e->shared.object, i);
        assert(frame);
        shm_mem_install(e->base + i * PAGE_SIZE, frame);
    }
}
struct process *proc_current(void) { return &process; }
struct process *proc_find(uint32_t pid) { return process.pid == pid ? &process : NULL; }
struct ua_extent *ua_find(const struct uaddr *u, uint32_t address)
{
    assert(u == &space);
    for (unsigned i = 0; i < SHM_VIEWS; i++)
        if (view_live[i] && views[i].base <= address && address < views[i].end) return &views[i];
    return NULL;
}
void *(kmalloc)(size_t bytes) { shm_host.records++; return calloc(1, bytes); }
void kfree(void *p) { if (p) shm_host.records--; free(p); }
uint32_t vmm_kernel_pte(uint32_t address) { return (address - KERNEL_VBASE) | PTE_P | PTE_W; }
int32_t ua_map_shared(struct uaddr *u, uint32_t bytes, uint32_t prot, uint32_t maximum, const struct ua_shared *shared)
{
    assert(u == &space && prot == maximum && bytes && !(bytes & (PAGE_SIZE - 1)));
    unsigned slot = 0;
    while (slot < SHM_VIEWS && view_live[slot]) slot++;
    assert(slot < SHM_VIEWS);
    uint32_t at = shm_mem_reserve(bytes);
    views[slot] = (struct ua_extent){.base = at, .end = at + bytes, .prot = prot, .maximum = maximum, .shared = *shared};
    view_live[slot] = 1;
    shared->retain(shared->object);
    install(&views[slot]);
    shm_host.maps++; shm_host.views++; shm_host.last_base = views[slot].base;
    return (int32_t)views[slot].base;
}
static int remove_view(struct ua_extent *e)
{
    unsigned slot = (unsigned)(e - views);
    shm_mem_release(e->base, e->end - e->base);
    view_live[slot] = 0; shm_host.views--;
    struct ua_shared s = e->shared;
    s.release(s.object);
    return 0;
}
int ua_munmap(struct uaddr *u, uint32_t base, uint32_t bytes)
{
    assert(u == &space);
    struct ua_extent *e = ua_find(u, base);
    if (!e || e->base != base || e->end - e->base != bytes) return -EINVAL;
    shm_host.unmaps++;
    return remove_view(e);
}
int ua_revoke_shared(struct uaddr *u, uint32_t base, uint32_t bytes, const void *object)
{
    assert(u == &space);
    struct ua_extent *e = ua_find(u, base);
    assert(e && e->base == base && e->end - e->base == bytes && e->shared.object == object);
    install(e);
    shm_host.revokes++;
    return (int)(bytes / PAGE_SIZE);
}
void shm_host_exit(void)
{
    for (unsigned i = 0; i < SHM_VIEWS; i++) if (view_live[i]) remove_view(&views[i]);
}
int shm_host_view_frame(uint32_t base, uint32_t index, uint32_t *frame)
{
    const struct ua_extent *e = ua_find(&space, base);
    if (!e || e->base != base) return -EINVAL;
    *frame = e->shared.page(e->shared.object, index);
    return 0;
}
