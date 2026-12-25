/* SPDX-License-Identifier: GPL-2.0-only
 * Observe the production FAT destructor, including an owned redo page.
 * Link these fixtures with --wrap=cache_fault_mark,--wrap=cache_media_lost,
 * --wrap=fs_page_free. No production hooks or replacement cleanup bodies. */
#ifndef REMOVAL_RECOVERY_FIXTURE_H
#define REMOVAL_RECOVERY_FIXTURE_H
#include <assert.h>
void fs_assert_io_unlocked(void);

static struct fat_volume *recovery_volume;
static void *recovery_page;
static unsigned recovery_releases, recovery_frees, recovery_lost;

int __real_cache_fault_mark(struct block_cache *, struct blkdev *, const struct cache_fault_mark *);
void __real_cache_media_lost(struct block_cache *, struct blkdev *);
void __real_fs_page_free(void *);

int __wrap_cache_fault_mark(struct block_cache *cache, struct blkdev *dev, const struct cache_fault_mark *mark)
{
    if (recovery_volume && cache == recovery_volume->cache && dev == recovery_volume->dev && !mark) {
        fs_assert_io_unlocked();
        assert(__atomic_load_n(&recovery_lost, __ATOMIC_ACQUIRE));
        assert(recovery_volume->mounted && !recovery_releases++);
    }
    return __real_cache_fault_mark(cache, dev, mark);
}
void __wrap_cache_media_lost(struct block_cache *cache, struct blkdev *dev)
{
    __real_cache_media_lost(cache, dev);
    if (recovery_volume && cache == recovery_volume->cache && dev == recovery_volume->dev) {
        assert(!recovery_releases && !recovery_frees);
        __atomic_store_n(&recovery_lost, 1, __ATOMIC_RELEASE);
    }
}
void __wrap_fs_page_free(void *page)
{
    if (recovery_volume && page == recovery_page) {
        fs_assert_io_unlocked();
        assert(__atomic_load_n(&recovery_lost, __ATOMIC_ACQUIRE));
        assert(recovery_volume->mounted && recovery_releases == 1 && !recovery_frees++);
    }
    __real_fs_page_free(page);
}
static void removal_recovery_arm(struct fat_volume *volume)
{
    struct cache_fault_state state;
    assert(!recovery_volume && volume->mounted && !volume->defrag_redo && !volume->prepare_cache);
    assert(!cache_fault_state(volume->cache, volume->dev, &state) && state.recoverable);
    /* A valid one-sector recovery view, backed by the real page allocator.
     * The last sector is unused fixture data, so preparation can read it. */
    void *page = fs_page_alloc(); assert(page);
    uint64_t sector = volume->dev->capacity - 1;
    assert(sector <= UINT32_MAX && !cache_read(volume->cache, volume->dev, sector, page));
    recovery_volume = volume; recovery_page = page;
    recovery_releases = recovery_frees = recovery_lost = 0;
    volume->defrag_redo = page; volume->defrag_redo_sector[0] = (uint32_t)sector;
    volume->defrag_redo_count = 1;
}
static void removal_recovery_check(void)
{
    struct fat_volume *volume = recovery_volume;
    struct cache_fault_state state;
    assert(volume && recovery_lost && recovery_releases == 1 && recovery_frees == 1);
    assert(!volume->mounted && !volume->defrag_redo && !volume->defrag_redo_count);
    assert(!cache_fault_state(volume->cache, volume->dev, &state) && !state.recoverable);
    /* A late orderly completion and a repeated close are both harmless. */
    fat_commit_unmount(volume); assert(!fat_unmount(volume));
    assert(recovery_releases == 1 && recovery_frees == 1);
}
static void removal_recovery_disarm(void)
{
    removal_recovery_check(); recovery_volume = 0; recovery_page = 0;
}
#endif
