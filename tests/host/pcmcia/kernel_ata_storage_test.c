/* SPDX-License-Identifier: GPL-2.0-only
 * Production PC Card Stop preflight/removal over the actual storage/VFS
 * stack. Two ATA units: open-file/cwd and flush refusals preserve mounts;
 * a second-unit reservation/mutation must be acquired in the full union;
 * irreversible replacement expires old handles through ata_host_detach. */
#define main storage_fixture_main
#include "../fs/test_storage.c"
#undef main
#include <ciuki/ata.h>
#include "../../../src/kernel/drivers/pcmcia/platform.h"
#include "../fs/removal_recovery_fixture.h"

static unsigned channel_removes, irq_detaches, contexts_freed;
static void free_context(void *p, size_t bytes) { CHECK(p && bytes); contexts_freed++; free(p); }
#define kpages_free free_context
void ata_hotplug_remove(struct ata_channel *c, bool surprise)
{ CHECK(surprise); channel_removes++; c->hotplug_free = true; } /* no controller I/O after preparation */
void pcp_irq_detach(unsigned irq, void *cookie)
{ CHECK(irq == 5 && cookie); irq_detaches++; }
#include "kernel_ata_stop.inc"
void test_ata_detach_replaced(void *channel);

static unsigned holder_ready;
static bool mutation_only;
static unsigned stop_flushing;
static unsigned stop_writes, stop_flushes;
static struct blkdev *racing_device;
static void wait_for(unsigned *flag)
{
    for (unsigned waited = 0; !__atomic_load_n(flag, __ATOMIC_ACQUIRE); waited++) {
        assert(waited < 5000); /* both threads wait; do not share the check counter */
        struct timespec delay = {0, 1000000}; nanosleep(&delay, 0);
    }
}
static int lost_during_flush(struct blkdev *dev)
{
    CHECK(dev == racing_device);
    CHECK(!stop_flushing); /* a second transport flush after loss is forbidden */
    /* Stop may replay recovery metadata before this flush announces loss.
     * From this boundary onward neither Stop nor detach may issue I/O. */
    stop_writes = media[1].writes + media[2].writes;
    stop_flushes = media[1].flush_calls + media[2].flush_calls;
    __atomic_store_n(&stop_flushing, 1, __ATOMIC_RELEASE);
    wait_for(&recovery_lost);
    /* Removal has announced loss, but must wait for Stop's reservation.
     * Its destructor must not free a view still used by preparation. */
    CHECK(!recovery_releases && !recovery_frees && recovery_volume->mounted);
    return -FS_EIO;
}
static void *remove_during_stop(void *arg)
{
    struct storage *s = arg;
    wait_for(&stop_flushing);
    assert(!storage_remove_removable(s, racing_device, true));
    return 0;
}
static void *hold_second_unit(void *arg)
{
    struct vfs *v = arg;
    struct vfs_io_state io = {0};
    if (mutation_only) {
        fs_lock_take(&v->lock); v->mutating |= 1u << 5; fs_lock_drop(&v->lock);
    } else {
        vfs_lock(v, 1u << 5);
        io = vfs_io_begin_locked(v);
    }
    __atomic_store_n(&holder_ready, 1, __ATOMIC_RELEASE);
    for (unsigned waited = 0;; waited++) {
        fs_lock_take(&v->lock);
        bool queued = v->diagnostic_waiters[5] != 0;
        CHECK(!(v->reserved & (1u << 4))); /* Stop must not retain the earlier unit */
        fs_lock_drop(&v->lock);
        if (queued) break;
        CHECK(waited < 5000);
        struct timespec delay = {0, 1000000}; nanosleep(&delay, 0);
    }
    if (mutation_only) {
        fs_lock_take(&v->lock); v->mutating &= ~(1u << 5);
        fs_event_wake(&v->volume_changed); fs_lock_drop(&v->lock);
    } else {
        vfs_io_end_locked(v, io);
        vfs_unlock(v);
    }
    return 0;
}

int main(int argc, char **argv)
{
    CHECK(argc == 5);
    for (unsigned i = 0; i < 3; i++) OK(fake_open(&media[i], argv[i + 1]));
    struct storage *s = start();
    struct ata_channel *c = calloc(1, sizeof(*c)); CHECK(c);
    struct pck_ata *a = calloc(1, sizeof(*a)); CHECK(a);
    a->c = c; a->irq = 5; a->member = true; c->port_ctx = a;
    for (unsigned u = 0; u < 2; u++) {
        c->devices[u].block = media[u + 1].dev;
        OK(storage_add_removable(s, &c->devices[u].block));
        CHECK(storage_activate_removable(s, &c->devices[u].block) == 1);
        a->published[u] = true;
    }
    CHECK(s->vfs.volumes[4] && s->vfs.volumes[5]);
    void *channels[] = { a };
    if (!strcmp(argv[4], "surprise") || !strcmp(argv[4], "stop-race")) {
        removal_recovery_arm(&s->volumes[4].fat);
        unsigned writes = media[1].writes + media[2].writes;
        unsigned flushes = media[1].flush_calls + media[2].flush_calls;
        if (!strcmp(argv[4], "stop-race")) {
            racing_device = &c->devices[0].block;
            racing_device->flush = lost_during_flush;
            pthread_t remover; OK(pthread_create(&remover, 0, remove_during_stop, s));
            CHECK(pcp_ata_prepare_stop(channels, 1) == -FS_EIO);
            OK(pthread_join(remover, 0));
            CHECK(media[1].writes + media[2].writes == stop_writes);
            CHECK(media[1].flush_calls + media[2].flush_calls == stop_flushes);
            /* The armed overlay has exactly one sector. Its replay writes
             * that sector before the first flush; no other preparation I/O
             * is needed here (this session's FAT flags are already dirty). */
            CHECK(stop_writes==writes+1 && stop_flushes==flushes);
            printf("Stop preparation writes=%u flushes=%u; post-loss writes=0 flushes=0\n",
                   stop_writes-writes,stop_flushes-flushes);
            writes=stop_writes; flushes=stop_flushes;
            CHECK(!s->vfs.volumes[4] && s->vfs.volumes[5]);
            removal_recovery_check();
        }
        /* Real upstream void detach -> platform -> shared storage path. */
        test_ata_detach_replaced(a);
        CHECK(channel_removes == 1 && irq_detaches == 1 && contexts_freed == 1);
        CHECK(!s->vfs.volumes[4] && !s->vfs.volumes[5]);
        CHECK(media[1].writes + media[2].writes == writes && media[1].flush_calls + media[2].flush_calls == flushes);
        removal_recovery_disarm();
        goto done;
    }
    if (!strcmp(argv[4], "reservation") || !strcmp(argv[4], "mutation")) {
        mutation_only = !strcmp(argv[4], "mutation");
        pthread_t holder;
        OK(pthread_create(&holder, 0, hold_second_unit, &s->vfs));
        while (!__atomic_load_n(&holder_ready, __ATOMIC_ACQUIRE)) {
            struct timespec delay = {0, 1000000}; nanosleep(&delay, 0);
        }
        OK(pcp_ata_prepare_stop(channels, 1));
        OK(pthread_join(holder, 0));
        CHECK(!a->published[0] && !a->published[1] && !s->vfs.volumes[4] && !s->vfs.volumes[5]);
        pcp_ata_remove(a, false);
        CHECK(channel_removes == 1 && irq_detaches == 1 && contexts_freed == 1);
        goto done;
    }
    if (!strcmp(argv[4], "flush")) {
        /* FAT16 owns a cache fault marker (FAT12 has no hard-error bit).
         * A later unit's refusal must preserve that mounted session. */
        struct storage_volume *v = &s->volumes[4];
        struct cache_fault_state before, after;
        CHECK(v->fat.type == 16 && !v->fat.readonly && v->fat.writable_session);
        OK(cache_fault_state(&s->cache, &v->io, &before));
        CHECK(before.recoverable && !before.marked && !before.faults);
        media[2].fail_flush = true;
        CHECK(pcp_ata_prepare_stop(channels, 1) == -FS_EIO);
        CHECK(a->published[0] && a->published[1] && s->vfs.volumes[4] && s->vfs.volumes[5]);
        CHECK(s->volumes[4].fat.mounted && s->volumes[5].fat.mounted);
        CHECK(!channel_removes && !irq_detaches && !contexts_freed);
        OK(cache_fault_state(&s->cache, &v->io, &after));
        CHECK(after.recoverable == before.recoverable && after.marked == before.marked &&
              after.faults == before.faults && after.lost == before.lost && !after.retrying);
        media[2].fail_flush = false;

        /* The retained mount must still record a hard error durably, keep
         * the sector queued for retry, and recover from a transient fault.
         * Use an unused data sector, leaving the fixture's files intact. */
        uint64_t sector = v->io.capacity - 1;
        uint8_t data[512], disk[512];
        OK(fake_raw_read(&media[1], sector, data)); data[0] ^= 0x5a;
        OK(cache_write(&s->cache, &v->io, sector, data));
        media[1].fail_write = sector; fault_record[0] = 0;
        CHECK(storage_writeback(s, fs_now_ms() + 5001) == -FS_EIO);
        OK(cache_fault_state(&s->cache, &v->io, &after));
        CHECK(after.recoverable && after.marked && after.retrying &&
              after.faults == before.faults + 1 && !after.lost);
        CHECK(!cache_error(&s->cache, &v->io) && !v->fat.readonly);
        CHECK(strstr(fault_record, "drive=E ") &&
              strstr(fault_record, "hard_error=recorded scope=sector fallback=retry"));
        for (unsigned copy = 0; copy < v->fat.fats; copy++) {
            OK(fake_raw_read(&media[1], v->fat.reserved + copy * v->fat.fat_sectors, disk));
            CHECK(!(fs_rd16(disk + 2) & 0x4000)); /* FAT16 HrdErrBitMask */
        }
        media[1].fail_write = UINT64_MAX;
        OK(storage_writeback(s, fs_now_ms() + 10002));
        OK(cache_fault_state(&s->cache, &v->io, &after));
        CHECK(after.recoverable && after.marked && !after.retrying && !after.lost &&
              after.faults == before.faults + 1 && !cache_dirty_bytes(&s->cache, &v->io));
        OK(fake_raw_read(&media[1], sector, disk)); CHECK(!memcmp(data, disk, sizeof(data)));
        OK(vfs_mkdir(&table, "E:/AFTER", 0)); OK(vfs_rmdir(&table, "E:/AFTER"));
        for (unsigned copy = 0; copy < v->fat.fats; copy++) {
            OK(fake_raw_read(&media[1], v->fat.reserved + copy * v->fat.fat_sectors, disk));
            CHECK(!(fs_rd16(disk + 2) & 0x4000)); /* later writes keep the hard error */
        }
        test_ata_detach_replaced(a);
        CHECK(channel_removes == 1 && irq_detaches == 1 && contexts_freed == 1);
        goto done;
    }
    int h = vfs_open(&table, "F:/SHORT.BIN", VFS_READ | VFS_WRITE, VFS_DENY_NONE, 0); CHECK(h >= 0);
    size_t n; OK(vfs_write(&table, h, "dirty CF data", 13, &n)); CHECK(n == 13);
    unsigned writes = media[1].writes + media[2].writes;
    unsigned flushes = media[1].flush_calls + media[2].flush_calls;
    if (!strcmp(argv[4], "replacement")) {
        /* SS_DETECT belongs to the new card. The old host's void remove
         * cannot refuse, even with an old writable handle still open. */
        test_ata_detach_replaced(a);
        CHECK(channel_removes == 1 && irq_detaches == 1 && contexts_freed == 1);
        CHECK(!s->vfs.volumes[4] && !s->vfs.volumes[5] && c->devices[1].block.quarantined);
        CHECK(media[1].writes + media[2].writes == writes && media[1].flush_calls + media[2].flush_calls == flushes);
        char data[16];
        CHECK(vfs_read(&table, h, data, sizeof(data), &n) == -FS_EIO);
        CHECK(vfs_write(&table, h, "stale", 5, &n) == -FS_EIO);
        (void)vfs_close(&table, h);
        goto done;
    }
    CHECK(pcp_ata_prepare_stop(channels, 1) == -FS_EBUSY);
    CHECK(a->published[0] && a->published[1] && s->vfs.volumes[4] && s->vfs.volumes[5]);
    CHECK(s->volumes[4].fat.mounted && s->volumes[5].fat.mounted);
    CHECK(media[1].writes + media[2].writes == writes && media[1].flush_calls + media[2].flush_calls == flushes);
    CHECK(!channel_removes && !irq_detaches && !contexts_freed && !c->devices[1].block.quarantined);
    OK(vfs_write(&table, h, "still usable", 12, &n)); CHECK(n == 12);
    OK(vfs_close(&table, h));
    OK(vfs_chdir(&table, "F:/Fixture dir"));
    CHECK(pcp_ata_prepare_stop(channels, 1) == -FS_EBUSY);
    CHECK(a->published[0] && a->published[1] && s->vfs.volumes[4] && s->vfs.volumes[5]);
    OK(vfs_chdir(&table, "F:/")); OK(vfs_chdir(&table, "C:/"));
    OK(pcp_ata_prepare_stop(channels, 1));
    CHECK(!a->published[0] && !a->published[1] && !s->vfs.volumes[4] && !s->vfs.volumes[5]);
    CHECK(!channel_removes && media[2].flush_calls > flushes);
    pcp_ata_remove(a, false);
    CHECK(channel_removes == 1 && irq_detaches == 1 && contexts_freed == 1);
done:
    free(c); stop(s, true);
    for (unsigned i = 0; i < 3; i++) fake_close(&media[i]);
    CHECK(!blk_request_pool_host_cleanup());
    printf("PASS PC Card ATA storage: %s\n", argv[4]);
    return 0;
}
