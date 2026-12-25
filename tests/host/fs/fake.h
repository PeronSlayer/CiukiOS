/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef FS_FAKE_H
#define FS_FAKE_H
#include "blkdev.h"
#define FAKE_LIMIT 32768u
/* Large transaction suites retain many immutable inventories. Keep their
 * undo reservation independent of the pending-write limit. */
#ifndef FAKE_UNDO_LIMIT
#define FAKE_UNDO_LIMIT FAKE_LIMIT
#endif
#define FAKE_TRACE_LIMIT 1048576u /* fx-layout-exec: a migration and its inverse in one start */
struct fake_sector { uint64_t lba; uint8_t data[512]; };
struct fake_event { uint64_t lba; char kind; };
struct fake {
    struct blkdev dev;
    int fd;
    uint64_t fail_read, fail_write, torn_lba;
    size_t torn_bytes;
    unsigned read_delay_ms, read_calls, in_read;
    bool assert_io_unlocked;
    unsigned events, writes, reads, flushes, flush_calls, cut_at, cut_mode;
    unsigned fail_write_call, fail_flush_call;
    bool cut, reorder, fail_flush, undo_enabled;
    struct fake_sector *undo, *pending;
    unsigned undo_count, pending_count;
    struct fake_event *trace;
    /* fx-dosclose round 3: with fail_write, every LBA in [fail_write,
     * fail_write_end) refuses writes (0: fail_write alone). */
    uint64_t fail_write_end;
};
int fake_open(struct fake *, const char *);
void fake_close(struct fake *);
void fake_reset(struct fake *); /* restore baseline independently of driver */
void fake_power_loss(struct fake *);
int fake_raw_read(struct fake *, uint64_t, void *);
int fake_raw_write(struct fake *, uint64_t, const void *);
#endif
