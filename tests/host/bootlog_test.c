#include "boot_buffers_fixture.h"
/* Production logger on a bounded byte-addressed VFS model. Real FAT reopen
 * and qualification checks remain in fs/test_storage.c. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <ciuki/bootlog.h>
#include "../../src/kernel/fs/vfs.h"
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL bootlog %d: %s\n", __LINE__, #c); exit(1); } } while (0)
static uint32_t model_now;
static uint32_t model_now_ms(void) { return model_now; }
#define fs_now_ms model_now_ms
#include "../../src/kernel/core/bootlog.c"
#include "folder_fixture.h" /* fx-folderids: both layouts */

static struct block_cache writer_cache;
static unsigned writer_notifications,writer_served;
void cache_writer_kick(struct block_cache *cache)
{
    CHECK(cache==&writer_cache);
    /* Notifications run after releasing the logger's RAM lock. */
    CHECK(!pthread_mutex_trylock(&ram_lock)); CHECK(!pthread_mutex_unlock(&ram_lock));
    writer_notifications++;
}

static char old_records[65536];
static size_t old_length;
const char *blackbox_replay(size_t *n) { *n=old_length;return old_records; }
static struct vfs fs;
static struct fat_volume volume;
static unsigned char disk[BOOTLOG_LIMIT];
static uint32_t disk_size, disk_position;
static unsigned calls, turns, commits, truncations, publications;
static unsigned batch_yields;
void bootlog_host_yield(void)
{
    CHECK(!pthread_mutex_trylock(&ram_lock)); CHECK(!pthread_mutex_unlock(&ram_lock));
    CHECK(!pthread_mutex_trylock(&fs.lock)); CHECK(!pthread_mutex_unlock(&fs.lock));
    batch_yields++;
}
static uint32_t published_size;
static int fail_seek, fail_write, fail_truncate,fail_commit,commit_result;
static bool short_write;
static void (*device_write)(const char *,unsigned);
static void (*commit_hook)(void);
static bool sync_waiting, storage_turn, service_sync,produce_during_sync;
static void storage_call(void)
{
    /* VFS work must never happen while the producer's IRQ-equivalent lock
     * is held. Every write is one bounded worker batch. */
    CHECK(!pthread_mutex_trylock(&ram_lock)); CHECK(!pthread_mutex_unlock(&ram_lock));
    CHECK(!sync_waiting || storage_turn); /* a binder never performs VFS I/O */
    calls++;
}
int vfs_table_init(struct vfs *v, struct vfs_table *t, unsigned drive)
{ storage_call(); CHECK(v == &fs && drive == 2); t->vfs = v; return 0; }
void vfs_table_destroy(struct vfs_table *t) { storage_call(); CHECK(t->vfs == &fs); }
/* fx-t23logs D2: segment files BOOT.L01..BOOT.L12 are handles 101..112;
 * the model stores the first SEG_FILES of them. BOOT.LOG stays handle 1. */
#define SEG_FILES 3u
static unsigned char seg_disk[SEG_FILES][BOOTLOG_SEGMENT];
static uint32_t seg_disk_size[BOOTLOG_SEGMENTS + 1], seg_disk_position[BOOTLOG_SEGMENTS + 1], seg_published[BOOTLOG_SEGMENTS + 1];
static bool seg_exists[BOOTLOG_SEGMENTS + 1], seg_opened[BOOTLOG_SEGMENTS + 1];
static unsigned seg_rotations, seg_deletes, seg_commits, seg_final_publications;
static uint64_t model_free;           /* vfs_free_space: 0 keeps the single-file wrap */
static int fail_segment_open;
static unsigned segment_index(const char *path)
{
    const char *dir = fixture_folder(FOLDER_ID_LOGS, "BOOT.L"); /* fx-folderids */
    size_t n = strlen(dir);
    if (strncmp(path, dir, n) || strlen(path) != n + 2 || path[n] < '0' || path[n] > '9' || path[n + 1] < '0' || path[n + 1] > '9') return 0;
    unsigned i = (unsigned)(path[n] - '0') * 10 + (unsigned)(path[n + 1] - '0');
    CHECK(i >= 1 && i <= BOOTLOG_SEGMENTS); return i;
}
static unsigned seg_of(int h) { return h > 100 && h <= 100 + (int)BOOTLOG_SEGMENTS ? (unsigned)h - 100 : 0; }
int vfs_open(struct vfs_table *t, const char *path, unsigned mode, enum vfs_share share, uint8_t attr)
{
    storage_call(); CHECK(mode == (VFS_READ|VFS_WRITE|VFS_CREATE) && share == VFS_DENY_WRITE && !attr && t->vfs == &fs);
    unsigned i = segment_index(path);
    if (!i) { CHECK(!strcmp(path, fixture_folder(FOLDER_ID_LOGS, BOOTLOG_LEAF))); return 1; }
    if (fail_segment_open) return fail_segment_open;
    CHECK(i <= SEG_FILES && !seg_opened[i]);
    if (!seg_exists[i]) { seg_exists[i] = true; seg_disk_size[i] = seg_published[i] = 0; }
    seg_opened[i] = true; seg_disk_position[i] = 0; return 100 + (int)i;
}
int vfs_delete(struct vfs_table *t, const char *path)
{
    storage_call(); CHECK(t->vfs == &fs);
    unsigned i = segment_index(path); CHECK(i && !seg_opened[i]);
    if (!seg_exists[i]) return -FS_ENOENT;
    seg_exists[i] = false; seg_disk_size[i] = seg_published[i] = 0; seg_deletes++; return 0;
}
int vfs_free_space(struct vfs_table *t, unsigned drive, uint64_t *bytes, uint32_t *cluster)
{ storage_call(); CHECK(t->vfs == &fs && drive == 2); *bytes = model_free; *cluster = 4096; return 0; }
int vfs_log_rotate(struct vfs_table *t, const char *a, const char *b, const char *c, uint32_t capacity)
{
    storage_call(); CHECK(t->vfs==&fs);
    if (!strcmp(a,fixture_folder(FOLDER_ID_LOGS,BOOTLOG_LEAF))) {
        CHECK(!strcmp(b,fixture_folder(FOLDER_ID_LOGS,BOOTLOG_PREVIOUS_LEAF)) &&
              !strcmp(c,fixture_folder(FOLDER_ID_LOGS,BOOTLOG_OLDEST_LEAF)) && capacity==BOOTLOG_LIMIT);
        return 0; /* Names/chain recovery are tested against real FAT fixtures. */
    }
    /* The earlier boots' segments move with their BOOT.LOG, every name. */
    unsigned i = segment_index(a); CHECK(i == seg_rotations % BOOTLOG_SEGMENTS + 1 && capacity == BOOTLOG_SEGMENT);
    /* fx-folderids: the segments are leaves of the LOGS folder, like BOOT.LOG. */
    char want[16]; snprintf(want, sizeof(want), "BOOT1.L%02u", i); CHECK(!strcmp(b, fixture_folder(FOLDER_ID_LOGS, want)));
    snprintf(want, sizeof(want), "BOOT2.L%02u", i); CHECK(!strcmp(c, fixture_folder(FOLDER_ID_LOGS, want)));
    seg_exists[i] = false; seg_rotations++; return 0;
}
int vfs_seek(struct vfs_table *t, int h, int64_t offset, enum vfs_whence whence, uint64_t *at)
{
    (void)t; storage_call(); CHECK(whence == VFS_SEEK_SET && offset >= 0);
    if (seg_of(h)) { CHECK(seg_opened[seg_of(h)] && offset <= BOOTLOG_SEGMENT); *at = seg_disk_position[seg_of(h)] = (uint32_t)offset; return 0; }
    CHECK(h == 1 && offset <= BOOTLOG_LIMIT); if (fail_seek) return -FS_EIO; *at = disk_position = (uint32_t)offset; return 0;
}
int vfs_truncate(struct vfs_table *t, int h, uint64_t size)
{ (void)t; storage_call(); CHECK(h == 1 && (size == 0 || size == BOOTLOG_PROTECTED)); if (fail_truncate) return -FS_EIO; if (size > disk_size) memset(disk + disk_size, 0, (size_t)size - disk_size); disk_size = (uint32_t)size; truncations++; return 0; }
int vfs_log_write(struct vfs_table *t, int h, const void *data, size_t size, uint32_t logical_size, size_t *done)
{
    if (seg_of(h)) {
        unsigned i = seg_of(h); uint32_t *at = &seg_disk_position[i];
        storage_call(); CHECK(seg_opened[i] && size && size <= BOOTLOG_BATCH && !(size % BOOTLOG_ALIGNMENT) && !(*at % BOOTLOG_ALIGNMENT) &&
                              *at + size <= BOOTLOG_SEGMENT && logical_size <= *at + size && logical_size <= BOOTLOG_SEGMENT);
        if (fail_write) { *done = 0; return -FS_EIO; }
        memcpy(seg_disk[i - 1] + *at, data, size); *at += (uint32_t)size; seg_disk_size[i] = logical_size;
        *done = size; return 0;
    }
    (void)t; storage_call(); CHECK(h == 1 && size && size <= BOOTLOG_BATCH && !(size % BOOTLOG_ALIGNMENT) && !(disk_position % BOOTLOG_ALIGNMENT) && disk_position + size <= BOOTLOG_LIMIT);
    *done = 0; if (fail_write) return -FS_EIO;
    if (short_write) size--;
    if (disk_position > disk_size) memset(disk + disk_size, 0, disk_position - disk_size);
    if (device_write) {
        uint32_t position=ring_position==BOOTLOG_LIMIT ? BOOTLOG_PROTECTED : ring_position;
        CHECK(position>=disk_position && logical_size>=position);
        device_write((const char *)data+position-disk_position,logical_size-position);
    }
    memcpy(disk + disk_position, data, size); disk_position += (uint32_t)size;
    disk_size = logical_size;
    *done = size; return 0;
}
int vfs_log_reserve(struct vfs_table *t, int h, uint32_t capacity)
{
    if (seg_of(h)) {
        storage_call(); CHECK(capacity == BOOTLOG_SEGMENT && seg_opened[seg_of(h)] && !seg_disk_size[seg_of(h)]);
        memset(seg_disk[seg_of(h) - 1], 0, BOOTLOG_SEGMENT); return 0;
    }
    (void)t; storage_call(); CHECK(h == 1 && capacity == BOOTLOG_LIMIT);
    if (fail_truncate) return -FS_EIO;
    memset(disk, 0, sizeof(disk)); disk_size = disk_position = published_size = 0;
    truncations++; return 0;
}
int vfs_read(struct vfs_table *t, int h, void *data, size_t size, size_t *done)
{
    if (seg_of(h)) {
        unsigned i = seg_of(h); storage_call(); CHECK(seg_opened[i] && seg_disk_position[i] + size <= seg_disk_size[i]);
        memcpy(data, seg_disk[i - 1] + seg_disk_position[i], size); seg_disk_position[i] += (uint32_t)size; *done = size; return 0;
    }
    (void)t; storage_call(); CHECK(h == 1 && disk_position + size <= disk_size);
    memcpy(data, disk + disk_position, size); disk_position += (uint32_t)size; *done = size; return 0;
}
int vfs_log_publish(struct vfs_table *t, int h, bool finish)
{
    if (seg_of(h)) {
        unsigned i = seg_of(h); storage_call(); CHECK(seg_opened[i]);
        seg_published[i] = seg_disk_size[i]; seg_final_publications += finish; return 0;
    }
    (void)t; (void)finish; storage_call(); CHECK(h == 1);
    publications++; published_size = disk_size; return fail_commit ? -FS_EIO : 0;
}
int vfs_commit(struct vfs_table *t, int h)
{
    if (seg_of(h)) { storage_call(); CHECK(seg_opened[seg_of(h)]); seg_commits++; return 0; }
    (void)t; storage_call(); CHECK(h == 1); commits++;if (commit_hook) commit_hook();return fail_commit ? -FS_EIO : commit_result;
}
int vfs_close(struct vfs_table *t, int h)
{
    if (seg_of(h)) { storage_call(); CHECK(seg_opened[seg_of(h)]); seg_opened[seg_of(h)] = false; return 0; }
    (void)t; storage_call(); CHECK(h == 1); return 0;
}
static struct bootlog_stats snapshot(void) { struct bootlog_stats s; bootlog_snapshot(&s); return s; }
static void drain(void)
{
    while (snapshot().queued) {
        uint64_t writes = snapshot().writes;
        model_now += BOOTLOG_SPARSE_MS;
        CHECK(!bootlog_drain()); CHECK(snapshot().writes > writes && snapshot().writes <= writes + BOOTLOG_TURN_BLOCKS);
        turns++;
    }
}
static void reset_model(void)
{
    bootlog_reset(); old_length=0; memset(&fs, 0, sizeof(fs)); memset(&volume, 0, sizeof(volume));
    fs.volumes[2] = &volume;
    calls = turns = commits = truncations = disk_position = publications = model_now = 0;
    fail_seek = fail_write = fail_truncate = fail_commit = commit_result = 0; short_write = false;
    sync_waiting=storage_turn=service_sync=produce_during_sync=false;device_write=NULL;commit_hook=NULL;
    memset(seg_disk_size,0,sizeof(seg_disk_size)); memset(seg_disk_position,0,sizeof(seg_disk_position));
    memset(seg_published,0,sizeof(seg_published)); memset(seg_exists,0,sizeof(seg_exists)); memset(seg_opened,0,sizeof(seg_opened));
    seg_rotations=seg_deletes=seg_commits=seg_final_publications=0; model_free=0; fail_segment_open=0;
}
/* fx-ota netlog: every captured record is offered to the LAN stream, with
 * its class, also when this sink is disabled (storage failure or after
 * shutdown) and when a statistic is suppressed by the window budget. */
static unsigned netlog_calls, netlog_periodic, netlog_verbose;
static size_t netlog_bytes;
void netlog_capture(const char *s, size_t n, bool periodic, bool verbose)
{
    CHECK(s && n); netlog_calls++; netlog_bytes += n; netlog_periodic += periodic; netlog_verbose += verbose;
}
static void netlog_feed(void)
{
    reset_model(); netlog_calls = netlog_periodic = netlog_verbose = 0; netlog_bytes = 0;
    bootlog_capture("[a] one\n", 8); bootlog_capture_ring("[cpu] task=x\n", 13); bootlog_capture_verbose("[v]\n", 4);
    CHECK(netlog_calls == 3 && netlog_bytes == 25 && netlog_periodic == 2 && netlog_verbose == 1);
    /* A budget-suppressed statistic still reaches the LAN copy. */
    model_now = 1;
    for (unsigned i = 0; i < BOOTLOG_DUMP_LINES * 3; i++) bootlog_capture_ring("[cpu] task=y\n", 13);
    CHECK(netlog_calls == 3 + BOOTLOG_DUMP_LINES * 3 && snapshot().budget_dropped_lines);
    /* A disabled disk sink (failed storage) never silences the stream. */
    disabled = true; uint64_t captured = snapshot().captured;
    bootlog_capture("[storage] failure drive=C\n", 26);
    CHECK(netlog_calls == 4 + BOOTLOG_DUMP_LINES * 3 && snapshot().captured == captured);
    /* A bulk w32_log record arrives whole (the disk sink slices it). */
    char bulk[1500]; memset(bulk, 'w', sizeof(bulk)); bulk[sizeof(bulk) - 1] = '\n';
    disabled = false; size_t before = netlog_bytes; unsigned calls = netlog_calls;
    bootlog_capture(bulk, sizeof(bulk));
    CHECK(netlog_calls == calls + 1 && netlog_bytes == before + sizeof(bulk));
    reset_model();
    puts("PASS bootlog -> netlog: every record with its class, budget-suppressed and disabled-sink records included");
}
static void retention(void)
{
    reset_model(); disk_size = 9; memcpy(disk, "OLD BOOT\n", 9);
    static char text[4096]; memset(text, 'B', sizeof(text));
    /* Periodic traffic may wrap in RAM before mount; boot bytes survive. */
    for (unsigned i = 0; i < BOOTLOG_RAM / sizeof(text) + 3; i++) bootlog_capture_ring(text, sizeof(text));
    bootlog_capture("FIRST BOOT\n", 11);
    CHECK(!calls && snapshot().boot_queued == 11 && snapshot().ring_queued == BOOTLOG_RAM);
    CHECK(snapshot().dropped == 3 * sizeof(text));
    CHECK(bootlog_activate(&fs, false, 0) == -FS_EROFS && !calls && disk_size == 9);
    volume.readonly = true; CHECK(bootlog_activate(&fs, true, 1) == -FS_EROFS && !calls);
    volume.readonly = false;
    CHECK(!bootlog_activate(&fs, true, 17) && disk_size == 0);
    drain();
    CHECK(!memcmp(disk, "FIRST BOOT\n", 11));
    CHECK(disk[11] == 0 && disk[BOOTLOG_PROTECTED] == 'B');
    CHECK(snapshot().boot_size == 11 && snapshot().first_write_sequence == 18);
    /* Fill the protected region after runtime output has already started. */
    for (unsigned i = 0; i < BOOTLOG_PROTECTED / sizeof(text) - 1; i++) {
        bootlog_capture(text, sizeof(text)); drain();
    }
    bootlog_capture(text, sizeof(text) - 11); drain();
    CHECK(snapshot().boot_size == BOOTLOG_PROTECTED && !memcmp(disk, "FIRST BOOT\n", 11));
    /* Reach the exact 1 MiB boundary, wrap twice, and verify the prefix. */
    memset(text, 'R', sizeof(text));
    for (unsigned i = BOOTLOG_RAM / sizeof(text); i < BOOTLOG_RING / sizeof(text); i++) { bootlog_capture_ring(text, sizeof(text)); drain(); }
    CHECK(snapshot().size == BOOTLOG_LIMIT && !snapshot().rotations);
    for (unsigned wrap = 1; wrap <= 2; wrap++) {
        bootlog_capture("NEW RUNTIME\n", 12); drain();
        CHECK(snapshot().rotations == wrap && snapshot().size == BOOTLOG_PROTECTED + 12);
        CHECK(!memcmp(disk + BOOTLOG_PROTECTED, "NEW RUNTIME\n", 12));
        CHECK(!memcmp(disk, "FIRST BOOT\n", 11));
        for (unsigned i = 11; i < BOOTLOG_PROTECTED; i++) CHECK(disk[i] == 'B');
        if (wrap == 1) {
            for (unsigned i = 0; i < BOOTLOG_RING / sizeof(text) - 1; i++) { bootlog_capture_ring(text, sizeof(text)); drain(); }
            bootlog_capture_ring(text, sizeof(text) - 12); drain();
            CHECK(snapshot().size == BOOTLOG_LIMIT);
        }
    }
    CHECK(!bootlog_shutdown() && commits == 1 && !snapshot().active);
    unsigned before = calls; bootlog_capture("ignored", 7); bootlog_capture_ring("ignored", 7);
    CHECK(!bootlog_drain() && calls == before && !snapshot().queued);
    /* Reopening without activation preserves the file; a qualified next
     * boot replaces it rather than protecting stale records indefinitely. */
    reset_model(); CHECK(!memcmp(disk, "FIRST BOOT\n", 11));
    bootlog_capture("NEXT BOOT\n", 10); CHECK(!bootlog_activate(&fs, true, 20));
    CHECK(!bootlog_shutdown() && disk_size == 10 && !memcmp(disk, "NEXT BOOT\n", 10));
    puts("bootlog: protected pre-mount bytes, periodic routing, 320KiB boundary/two wraps, zero padding, fresh qualified boot/shutdown PASS");
}
/* fx-t23logs D2 (lead decision 2026-11-22): the boot log covers the whole
 * boot. Trial upd12n boot 58 kept 0-2 and 40-46 minutes of 46: each wrap cut
 * BOOT.LOG back to its prefix ("rotations=2", the seam at the 2:00/40:54
 * jump). Now BOOT.LOG keeps the prefix and the first lap, the ring goes on
 * in BOOT.Lnn segments (whole records, a sequence header), the oldest
 * segment is dropped first, and a segment that cannot be opened keeps the
 * old wrap. */
static void segment_line(char line[256], unsigned k)
{
    memset(line, 'x', 256); char head[16]; int n = snprintf(head, sizeof(head), "S%07u ", k);
    memcpy(line, head, (size_t)n); line[255] = '\n';
}
static unsigned segment_check(unsigned i, unsigned seq, unsigned first)
{
    const unsigned char *b = seg_disk[i - 1]; uint32_t size = seg_disk_size[i];
    char want[64]; int n = snprintf(want, sizeof(want), "[bootlog] segment seq=%u ms=", seq);
    CHECK(size && !memcmp(b, want, (size_t)n));
    const unsigned char *nl = memchr(b, '\n', size); CHECK(nl);
    uint32_t at = (uint32_t)(nl - b) + 1, count = 0;
    for (; at < size; at += 256, count++) {
        if (size - at == 7) { CHECK(!memcmp(b + at, "S-sync\n", 7)); at += 7; break; }   /* the sync probe, last */
        char line[256]; segment_line(line, first + count);
        CHECK(at + 256 <= size && !memcmp(b + at, line, 256));   /* whole, in order, nothing lost */
    }
    CHECK(at == size && seg_published[i] == size);
    return count;
}
static void segments(void)
{
    reset_model(); model_free = (uint64_t)BOOTLOG_SEGMENT_SHARE * 3u * SEG_FILES * BOOTLOG_SEGMENT;
    bootlog_capture("FIRST BOOT\n", 11);
    CHECK(!bootlog_activate(&fs, true, 1));
    CHECK(seg_rotations == BOOTLOG_SEGMENTS && snapshot().segment_max == SEG_FILES && !snapshot().segment_error);
    const unsigned lap = BOOTLOG_RING / 256, per_segment = BOOTLOG_SEGMENT / 256 - 1;   /* the header takes one record's room */
    const unsigned total = lap + 4 * per_segment + 1000;                                  /* into the fifth segment */
    static char line[256];
    for (unsigned k = 0; k < total;) {
        for (unsigned j = 0; j < 128 && k < total; j++, k++) { segment_line(line, k); bootlog_capture_ring(line, 256); }
        drain();
    }
    struct bootlog_stats st = snapshot();
    CHECK(st.segments == 5 && st.segment_reuses == 2 && !st.rotations && !st.dropped && seg_deletes == 2);
    /* A sync reaches the segment's data too. */
    bootlog_capture_ring("S-sync\n", 7); CHECK(bootlog_try_sync() == -FS_EAGAIN); drain();
    while (bootlog_try_sync() == -FS_EAGAIN) { model_now += BOOTLOG_SPARSE_MS; CHECK(!bootlog_drain()); }
    CHECK(seg_commits >= 1);
    CHECK(!bootlog_shutdown() && seg_final_publications >= 5 && !seg_opened[1] && !seg_opened[2] && !seg_opened[3]);
    /* BOOT.LOG: the prefix, then the boot's first lap, whole. */
    CHECK(!memcmp(disk, "FIRST BOOT\n", 11) && disk_size == BOOTLOG_LIMIT && published_size == BOOTLOG_LIMIT);
    for (unsigned k = 0; k < lap; k++) { segment_line(line, k); CHECK(!memcmp(disk + BOOTLOG_PROTECTED + k * 256u, line, 256)); }
    /* Segments 1 and 2 were dropped (their names reused by 4 and 5); 3, 4, 5 follow on without a gap. */
    unsigned first3 = lap + 2 * per_segment;
    CHECK(segment_check(3, 3, first3) == per_segment);
    CHECK(segment_check(1, 4, first3 + per_segment) == per_segment);
    unsigned last = segment_check(2, 5, first3 + 2 * per_segment);
    CHECK(first3 + 2 * per_segment + last == total && !memcmp(seg_disk[1] + seg_disk_size[2] - 7, "S-sync\n", 7));

    /* A segment that cannot be created keeps the single-file wrap. */
    reset_model(); model_free = (uint64_t)BOOTLOG_SEGMENT_SHARE * 3u * SEG_FILES * BOOTLOG_SEGMENT; fail_segment_open = -FS_ENOSPC;
    bootlog_capture("FIRST BOOT\n", 11); CHECK(!bootlog_activate(&fs, true, 2));
    for (unsigned k = 0; k < lap + 10;) {
        for (unsigned j = 0; j < 128 && k < lap + 10; j++, k++) { segment_line(line, k); bootlog_capture_ring(line, 256); }
        drain();
    }
    st = snapshot();
    CHECK(st.segment_error == -FS_ENOSPC && !st.segment_max && st.rotations == 1 && st.size == BOOTLOG_PROTECTED + 10 * 256u);
    CHECK(!bootlog_shutdown() && !memcmp(disk, "FIRST BOOT\n", 11));
    /* Too little free space for one segment share: the wrap, as before. */
    reset_model(); model_free = (uint64_t)BOOTLOG_SEGMENT_SHARE * 3u * BOOTLOG_SEGMENT - 1;
    CHECK(!bootlog_activate(&fs, true, 3) && !snapshot().segment_max && !snapshot().segment_error && seg_rotations == BOOTLOG_SEGMENTS);
    CHECK(!bootlog_shutdown());
    reset_model();
    printf("PASS fx-t23logs D2 boot-log segments: prefix + first lap kept, %u records over 5 segments (oldest 2 dropped), whole lines, sync/shutdown publish, failed open keeps the wrap\n", total);
}
static void errors(void)
{
    for (unsigned fault = 0; fault < 3; fault++) {
        reset_model(); CHECK(!bootlog_activate(&fs, true, 1));
        bootlog_capture("failure\n", 8);
        fail_seek = fault == 0; fail_write = fault == 1; short_write = fault == 2;
        CHECK(bootlog_drain() == -FS_EIO && !snapshot().active);
        unsigned before = calls;
        bootlog_capture("disabled\n", 9); CHECK(bootlog_drain() == -FS_EIO && calls == before);
        CHECK(bootlog_shutdown() == -FS_EIO);
    }
    reset_model(); fail_truncate = 1;
    CHECK(bootlog_activate(&fs, true, 1) == -FS_EIO && !snapshot().active);
    CHECK(bootlog_shutdown() == -FS_EIO);
    puts("bootlog: sticky seek/write/short-write/truncation errors, no recursion or retry I/O PASS");
}
static unsigned sync_pauses;
static bool cancel_sync(void *ctx) { (void)ctx;return sync_pauses>=3; }
static void pause_sync(void *ctx) {
    (void)ctx;sync_pauses++;
    if (produce_during_sync) {
        static char periodic[4096];memset(periodic,'P',sizeof(periodic));
        bootlog_capture_ring(periodic,sizeof(periodic));
    }
    if (service_sync) {
        storage_turn=true;
        int e=bootlog_drain(); CHECK(!e || e==-FS_EBUSY || e==-FS_EIO);
        storage_turn=false;
    }
}
static int sync_records(void) {
    sync_waiting=true;
    int e=bootlog_sync(cancel_sync,pause_sync,0);
    sync_waiting=false; return e;
}
static void synchronous_records(void)
{
    reset_model();CHECK(!bootlog_activate(&fs,true,1));
    bootlog_capture("[usb-storage] stage=inquiry addr=1\n",33);
    service_sync=true;sync_pauses=0;CHECK(!sync_records() && sync_pauses==1);
    CHECK(!snapshot().queued && commits==1 && !memcmp(disk,"[usb-storage] stage=inquiry addr=1\n",33));
    /* A running writer or a VFS client cannot make sync spin or steal locks. */
    bootlog_capture("next stage\n",11);
    draining=true;sync_pauses=0;
    CHECK(sync_records()==-FS_EAGAIN && sync_pauses==3 && draining);
    draining=false;fs_lock_take(&fs.lock);sync_pauses=0;
    CHECK(sync_records()==-FS_EAGAIN && sync_pauses==3);
    fs_lock_drop(&fs.lock);CHECK(!snapshot().error);
    CHECK(!bootlog_shutdown());
    puts("bootlog: USB watermark wait, storage-only drain/commit, cancellable writer/VFS contention without lock theft PASS");
}
static bool never_cancel(void *ctx) { (void)ctx;return false; }
static void notified_storage(void *ctx)
{
    (void)ctx; model_now++;
    /* An idle worker has no periodic turn for another 250 ms. Only an
     * explicit notification allows this model to service it immediately. */
    if (writer_notifications!=writer_served) {
        writer_served=writer_notifications; storage_turn=true;
        CHECK(!bootlog_drain()); storage_turn=false;
    }
}
static void checkpoint_notifications(void)
{
    reset_model(); writer_notifications=writer_served=0;
    CHECK(!bootlog_activate(&fs,true,1));
    bootlog_capture("before bind",11);
    CHECK(bootlog_try_sync()==-FS_EAGAIN && !writer_notifications);
    static struct vfs unrelated;
    bootlog_bind_writer(&unrelated,&writer_cache); CHECK(!writer_notifications);
    bootlog_bind_writer(&fs,&writer_cache); CHECK(writer_notifications==1);
    notified_storage(NULL); CHECK(commits==1);
    for (unsigned step=0;step<20;step++) {
        unsigned before=writer_notifications,io=calls;
        bootlog_capture("fullscreen checkpoint",21);
        CHECK(writer_notifications==before); /* ordinary capture stays batched */
        uint32_t began=model_now; sync_waiting=true;
        CHECK(!bootlog_sync(never_cancel,notified_storage,NULL)); sync_waiting=false;
        CHECK(model_now-began==1 && writer_notifications==before+1 && calls>io);
        CHECK(!bootlog_try_sync() && writer_notifications==before+1);
    }
    /* A watermark larger than one bounded worker turn must request its
     * continuation rather than falling back to the 250 ms idle timer. */
    static char large[BOOTLOG_PROTECTED+BOOTLOG_BATCH]; memset(large,'L',sizeof(large));
    unsigned prior=writer_notifications; uint32_t began=model_now;
    bootlog_capture(large,sizeof(large)); sync_waiting=true;
    CHECK(!bootlog_sync(never_cancel,notified_storage,NULL)); sync_waiting=false;
    CHECK(model_now-began==2 && writer_notifications==prior+2);
    unsigned before=writer_notifications;
    bootlog_capture_ring("queued",6);
    CHECK(bootlog_try_sync()==-FS_EAGAIN && writer_notifications==before+1);
    CHECK(bootlog_try_sync()==-FS_EAGAIN && writer_notifications==before+1);
    notified_storage(NULL); CHECK(!bootlog_try_sync());
    CHECK(!bootlog_shutdown());
    CHECK(bootlog_try_sync()==-FS_EAGAIN && writer_notifications==before+1);
    reset_model(); CHECK(!log_writer);
    CHECK(!bootlog_activate(&fs,true,1)); bootlog_bind_writer(&fs,&writer_cache);
    bootlog_capture("failed checkpoint",17); CHECK(bootlog_try_sync()==-FS_EAGAIN);
    before=writer_notifications; fail_commit=1;
    CHECK(bootlog_drain()==-FS_EIO && writer_notifications==before);
    CHECK(bootlog_try_sync()==-FS_EIO && writer_notifications==before);
    CHECK(bootlog_shutdown()==-FS_EIO); reset_model();
    puts("PASS fx-war2b: 20 checkpoints wake in one tick, large watermark continues in two turns, no per-record/retry/error wakes, active-sink binding and pre-bind request preserved");
}
static void sync_bounds(void)
{
    reset_model();CHECK(!bootlog_activate(&fs,true,1));
    static char bytes[8192];memset(bytes,'Z',sizeof(bytes));bootlog_capture(bytes,sizeof(bytes));
    service_sync=true;sync_pauses=0;CHECK(!sync_records() && sync_pauses==1 && commits==1);
    /* Already-written bytes still need a commit and a visible storage turn. */
    bootlog_capture("written",7);model_now += BOOTLOG_SPARSE_MS; CHECK(!bootlog_drain());
    CHECK(!snapshot().queued);sync_pauses=0;CHECK(!sync_records() && sync_pauses==1 && commits==2);
    bootlog_capture("next",4);service_sync=false;sync_pauses=0;
    unsigned before=calls;
    CHECK(bootlog_sync(never_cancel,pause_sync,NULL)==-FS_EAGAIN);
    CHECK(sync_pauses==BOOTLOG_SYNC_TIMEOUT_MS && calls==before && snapshot().active && !snapshot().error);
    service_sync=true;sync_pauses=0;CHECK(!sync_records());
    bootlog_capture("bad commit",10);fail_commit=1;sync_pauses=0;
    CHECK(sync_records()==-FS_EIO && sync_pauses==1 && snapshot().error==-FS_EIO);
    CHECK(bootlog_shutdown()==-FS_EIO);
    puts("bootlog: aligned 32KiB turns, commit-only watermark, independent deadline, recoverable wait timeout and sticky commit error PASS");
    reset_model();CHECK(!bootlog_activate(&fs,true,1));bootlog_capture("stage",5);
    service_sync=produce_during_sync=true;sync_pauses=0;
    CHECK(!sync_records() && sync_pauses==1 && commits==1 && snapshot().ring_queued==4096);
    produce_during_sync=false;CHECK(!bootlog_shutdown());
    puts("bootlog: concurrent periodic output cannot extend a bind's captured watermark PASS");
}
static unsigned overlap_turns;
static void overlap_storage(void *ctx)
{
    (void)ctx;overlap_turns++;storage_turn=true;
    unsigned wakes=writer_notifications;
    CHECK(!bootlog_drain());storage_turn=false;
    CHECK(commits==overlap_turns);
    CHECK(writer_notifications==wakes+(overlap_turns<3 ? 1u : 0u));
}
static void second_waiter(void *ctx)
{
    (void)ctx;static char newest[20000];memset(newest,'C',sizeof(newest));
    bootlog_capture(newest,sizeof(newest));
    CHECK(bootlog_try_sync()==-FS_EAGAIN); /* cannot displace older waiters */
    CHECK(!bootlog_sync(never_cancel,overlap_storage,NULL));
}
static void first_waiter(void *ctx)
{
    (void)ctx;static char newer[4096];memset(newer,'B',sizeof(newer));
    bootlog_capture(newer,sizeof(newer));
    CHECK(!bootlog_sync(never_cancel,second_waiter,NULL));
}
static void overlapping_watermarks(void)
{
    reset_model();CHECK(!bootlog_activate(&fs,true,1));bootlog_capture("first",5);
    writer_notifications=writer_served=0; bootlog_bind_writer(&fs,&writer_cache);
    overlap_turns=0;sync_waiting=true;
    CHECK(!bootlog_sync(never_cancel,first_waiter,NULL));sync_waiting=false;
    CHECK(commits==3 && overlap_turns==3 && !snapshot().queued);
    CHECK(writer_notifications==6);
    for(unsigned i=0;i<SYNC_WAITERS;i++)CHECK(!sync_waiters[i]);
    CHECK(!bootlog_shutdown());
    puts("bootlog: three overlapping bind watermarks commit at each captured byte target; later binders cannot extend earlier waits PASS");
}
static void nonblocking_records(void)
{
    reset_model();bootlog_capture("stage",5);
    CHECK(bootlog_try_sync()==-FS_EAGAIN && !calls);
    CHECK(!bootlog_activate(&fs,true,1));unsigned before=calls;
    CHECK(bootlog_try_sync()==-FS_EAGAIN && calls==before && !commits);
    CHECK(!bootlog_drain() && commits==1 && !snapshot().queued);
    before=calls;CHECK(!bootlog_try_sync() && calls==before);
    /* A watermark with no queued bytes still schedules a commit-only turn. */
    bootlog_capture("[cpu] ",6);before=calls;
    CHECK(!bootlog_due(model_now) && !bootlog_drain() && calls==before);
    /* An ordinary sparse tail waits for its coalescing deadline. */
    model_now+=BOOTLOG_SPARSE_MS;
    CHECK(bootlog_due(model_now) && !bootlog_drain());
    CHECK(!snapshot().queued && commits==1);before=calls;
    uint64_t writes=snapshot().writes;
    CHECK(bootlog_try_sync()==-FS_EAGAIN && snapshot().queued==1 && calls==before);
    CHECK(!snapshot().boot_queued && !snapshot().ring_queued && bootlog_due(model_now));
    /* The explicit request bypasses cadence without another data write. */
    CHECK(!bootlog_drain() && commits==2 && snapshot().writes==writes && !snapshot().queued);
    before=calls;CHECK(!bootlog_try_sync() && calls==before && !bootlog_due(model_now));
    bootlog_capture("bad sink",8);CHECK(bootlog_try_sync()==-FS_EAGAIN);
    fail_commit=1;CHECK(bootlog_drain()==-FS_EIO);before=calls;
    CHECK(bootlog_try_sync()==-FS_EIO && calls==before);
    CHECK(bootlog_shutdown()==-FS_EIO);
    puts("bootlog: nonblocking stage watermark, no producer I/O, commit-only turn, inactive/failed sink status PASS");
}
/* fx-testerlogs: "Start with diagnostic logging" drains every record at once
 * (a statistic tail does not wait for its 10 s window) and reset clears it. */
static void diagnostic_logging(void)
{
    reset_model(); CHECK(!bootlog_diagnostic()); CHECK(!bootlog_activate(&fs, true, 1));
    bootlog_capture("first\n", 6); CHECK(!bootlog_drain());
    bootlog_capture("[cpu] \n", 7); model_now = 999; CHECK(!bootlog_due(model_now));
    CHECK(!bootlog_shutdown());
    reset_model(); bootlog_set_diagnostic(true); CHECK(bootlog_diagnostic()); CHECK(!bootlog_activate(&fs, true, 1));
    bootlog_capture("first\n", 6); CHECK(bootlog_due(model_now) && !bootlog_drain());
    bootlog_capture("[cpu] \n", 7); CHECK(bootlog_due(model_now)); CHECK(!bootlog_drain());
    CHECK(!snapshot().queued && !memcmp(disk, "first\n[cpu] \n", 13));
    bootlog_capture_verbose("[usb] hid poll result=0\n", 24); CHECK(bootlog_due(model_now)); CHECK(!bootlog_drain());
    /* A verbose record bypasses the prefix: it is in the runtime ring, on disk already. */
    int found = 0;
    for (size_t at = 0; !found && at + 24 <= BOOTLOG_PROTECTED + 4096; at++) found = !memcmp(disk + at, "[usb] hid poll result=0\n", 24);
    CHECK(!snapshot().queued && found);
    CHECK(!bootlog_shutdown());
    reset_model(); CHECK(!bootlog_diagnostic());
    puts("bootlog: fx-testerlogs diagnostic logging drains statistic and verbose records at once; reset clears it PASS");
}
static void batching_and_cadence(void)
{
    reset_model(); CHECK(!bootlog_activate(&fs, true, 1));
    bootlog_capture("first\n", 6); CHECK(bootlog_due(model_now)); CHECK(!bootlog_drain());
    CHECK(snapshot().writes == 1 && snapshot().bytes_written == BOOTLOG_ALIGNMENT);
    CHECK(!publications && !published_size && truncations == 1);
    bootlog_capture("[cpu] \n", 7);
    model_now = 999; unsigned before = calls;
    CHECK(!bootlog_due(model_now) && !bootlog_drain() && calls == before);
    model_now = 1000; CHECK(!bootlog_due(model_now));
    model_now = BOOTLOG_METADATA_MS; CHECK(!bootlog_due(model_now));
    model_now = BOOTLOG_SPARSE_MS-1; CHECK(!bootlog_due(model_now));
    model_now = BOOTLOG_SPARSE_MS; CHECK(bootlog_due(model_now) && !bootlog_drain());
    CHECK(snapshot().writes == 2 && publications == 1 && truncations == 1);
    CHECK(!memcmp(disk, "first\n[cpu] \n", 13) && disk[13] == 0);
    model_now += BOOTLOG_METADATA_MS; CHECK(!bootlog_due(model_now));
    CHECK(publications == 1 && published_size == 13 && snapshot().writes == 2);
    static char flood[BOOTLOG_HIGH_WATER]; memset(flood, 'H', sizeof(flood));
    bootlog_capture_ring(flood, sizeof(flood));
    CHECK(bootlog_due(model_now) && !bootlog_drain()); /* high water bypasses rate */
    CHECK(!snapshot().ring_queued && publications == 2);
    CHECK(!bootlog_shutdown() && published_size == snapshot().size);
    CHECK(snapshot().bytes_written % BOOTLOG_ALIGNMENT == 0);
    CHECK(truncations == 1);
    reset_model(); model_now = UINT32_MAX - 500;
    CHECK(!bootlog_activate(&fs, true, 2)); bootlog_capture("a", 1); CHECK(!bootlog_drain());
    bootlog_capture("[cpu] b\n", 8); model_now = BOOTLOG_SPARSE_MS-502; CHECK(!bootlog_due(model_now));
    model_now = BOOTLOG_SPARSE_MS-501; CHECK(bootlog_due(model_now) && !bootlog_drain());
    CHECK(!bootlog_shutdown());
    /* A full batch is useful device work even before the sparse deadline. */
    reset_model(); CHECK(!bootlog_activate(&fs,true,3));
    bootlog_capture("a",1); CHECK(!bootlog_drain());
    for (unsigned i=0;i<BOOTLOG_BATCH/BOOTLOG_RECORD_BYTES;i++) {
        char full[BOOTLOG_RECORD_BYTES]; memset(full,'F',sizeof(full));
        memcpy(full,"[cpu] ",6); bootlog_capture(full,sizeof(full));
    }
    model_now=BOOTLOG_DRAIN_MS-1; CHECK(!bootlog_due(model_now));
    model_now=BOOTLOG_DRAIN_MS; CHECK(bootlog_due(model_now) && !bootlog_drain());
    CHECK(!snapshot().ring_queued && snapshot().writes==2);
    CHECK(!bootlog_shutdown());
    puts("bootlog: 4KiB-aligned physical writes, one-second full batches, 10-second statistic tails/high water, metadata, shutdown EOF and clock wrap PASS");
}
/* fx-fsload: every drain write's barrier is itself logged (cache.c,
 * "[storage] barrier ... error=0", coalescible). A protected line asks for
 * the bytes up to its mark; the barrier records after it wait for the next
 * pressure, a full batch or their own ten-second window. */
static unsigned self_barriers;
static void barrier_record(const char *data, unsigned n)
{
    (void)data;(void)n;self_barriers++;
    static const char line[]="[storage] barrier task=storage-writer#15 start_ms=1 end_ms=2 ms=1 bytes=4096 error=0\n";
    bootlog_capture_ring(line,sizeof(line)-1);
}
static void self_barrier_pressure(void)
{
    reset_model(); CHECK(!bootlog_activate(&fs,true,1));
    static char prefix[BOOTLOG_PROTECTED]; memset(prefix,'P',sizeof(prefix)); prefix[sizeof(prefix)-1]='\n';
    bootlog_capture(prefix,sizeof(prefix)); /* the protected prefix is full, as at runtime */
    while (snapshot().queued) { model_now+=BOOTLOG_SPARSE_MS; CHECK(!bootlog_drain()); }
    device_write=barrier_record; self_barriers=0;
    uint64_t writes=snapshot().writes; unsigned events=0;
    /* One protected periodic line every 5 s ([net] stack), the storage
     * writer's 10 ms cadence, one minute. */
    for (unsigned pass=0;pass<6000;pass++) {
        model_now+=10;
        if (pass%500==0) { static const char net[]="[net] stack ifaces=1 rx=1 tx=1\n"; bootlog_capture_ring(net,sizeof(net)-1); events++; }
        if (bootlog_due(model_now)) CHECK(!bootlog_drain());
    }
    unsigned physical=(unsigned)(snapshot().writes-writes);
    /* One write per pressure event; each sparse barrier tail joins the next. */
    CHECK(events==12 && physical<=events+1 && self_barriers==physical);
    device_write=NULL; /* the production cap: 8 barrier records a device per 2 s */
    CHECK(!bootlog_shutdown() && !snapshot().queued);
    printf("PASS fx-fsload self-barrier: protected_events=%u physical_writes=%u (one per event, no barrier-record chain)\n",events,physical);
}
static void stalled_metadata(void)
{
    reset_model();CHECK(!bootlog_activate(&fs,true,1));
    bootlog_capture("durable before stall\n",21);CHECK(!bootlog_drain());
    CHECK(!snapshot().metadata_writes && !published_size);
    fs_lock_take(&fs.lock);
    unsigned before=calls;
    for (model_now=5000;model_now<=45000;model_now+=5000) {
        CHECK(bootlog_due(model_now));
        CHECK(bootlog_drain()==-FS_EBUSY && calls==before);
        CHECK(!snapshot().metadata_writes && snapshot().writes==1 && !snapshot().error);
    }
    fs_lock_drop(&fs.lock);
    CHECK(bootlog_due(model_now) && !bootlog_drain());
    CHECK(snapshot().metadata_writes==1 && published_size==21);
    CHECK(!bootlog_shutdown());
    puts("PASS F0-36 metadata stall: deadline due 5..45s, namespace try-lock skips publication with metadata=0, unlock publishes without new data");
}
static void runtime_summaries(void)
{
    reset_model();
    static const char prefix[]="boot prefix\n";
    static const char health[]="[kernel] irqoff_section=serial_tx_byte site=c011e445 irqoff_max_us=130 violations=0\n"
        "[kernel] stretch_max_ms=1 irqoff_max_us=130 timer_gaps=0/0\n"
        "[kernel] long_paths serial_drop=4 bootlog_drain_ms=3\n";
    bootlog_capture(prefix,sizeof(prefix)-1);
    bootlog_capture_ring(health,sizeof(health)-1);
    CHECK(!bootlog_activate(&fs,true,1));drain();
    CHECK(!bootlog_shutdown());
    CHECK(published_size==BOOTLOG_PROTECTED+sizeof(health)-1);
    CHECK(!memcmp(disk,prefix,sizeof(prefix)-1) && disk[sizeof(prefix)-1]==0);
    CHECK(!strstr((const char *)disk,"[kernel]")); /* a C string sees only the prefix */
    CHECK(!memcmp(disk+BOOTLOG_PROTECTED,health,sizeof(health)-1));
    puts("bootlog: kernel attribution/stretch/long_paths persist at 128KiB past the NUL-padded prefix; full directory length required PASS");
}
static void recovered_prefix(void)
{
    reset_model();
    char block[4096];memset(block,'N',sizeof(block));
    for (unsigned i=0;i<BOOTLOG_PROTECTED/sizeof(block);i++) bootlog_capture(block,sizeof(block));
    memset(old_records,'O',sizeof(old_records));memcpy(old_records,"[blackbox] previous boot\n",25);old_length=sizeof(old_records);
    CHECK(!bootlog_activate(&fs,true,1));CHECK(snapshot().dropped==BOOTLOG_PROTECTED/2);
    service_sync=true;CHECK(!bootlog_sync(never_cancel,pause_sync,NULL));
    CHECK(published_size==BOOTLOG_PROTECTED && !memcmp(disk,old_records,sizeof(old_records)));
    CHECK(disk[sizeof(old_records)]=='N');CHECK(!bootlog_shutdown());
    puts("PASS replay prefix: immutable blackbox head, bounded current-boot prefix, dropped-byte watermark retires, sync completes");
}
/* 1,024,000 B/s diagnostic traffic plus four protected 128-byte rows each 10 ms.
 * Device time advances during the production writer, so producers continue
 * through an in-flight slow write. Verify the actual logical disk stream,
 * including records crossing aligned batches and on-disk rotations. */
#define MODEL_END 2000u
static unsigned device_bps, generated_ms, protected_count, observed_count;
static unsigned seen[1024], line_length, max_blocks;
static char line[256];
static bool arrivals;
static void produce_until(uint32_t until)
{
    static char diagnostic[256];
    memset(diagnostic,'D',sizeof(diagnostic));diagnostic[255]='\n';
    while (arrivals && generated_ms<until && generated_ms<MODEL_END) {
        if (!(generated_ms%10)) for (unsigned row=0;row<4;row++) {
            char record[128];memset(record,'P',sizeof(record));
            int n=snprintf(record,sizeof(record),"P%06u:",protected_count++);
            CHECK(n==8);record[n]='P';record[127]='\n';
            bootlog_capture_ring(record,sizeof(record));
        }
        for (unsigned i=0;i<4;i++) bootlog_capture_verbose(diagnostic,sizeof(diagnostic));
        generated_ms++;
    }
}
static void paced_device(const char *bytes,unsigned n)
{
    for (unsigned i=0;i<n;i++) {
        CHECK(line_length<sizeof(line));line[line_length++]=bytes[i];
        if (bytes[i]!='\n') continue;
        if (line[0]=='P') {
            unsigned id;CHECK(line_length==128 && sscanf(line,"P%6u:",&id)==1 && id<1024);
            for (unsigned k=8;k<127;k++) CHECK(line[k]=='P');
            CHECK(!seen[id]++);observed_count++;
        } else {
            CHECK(line_length==256);
            for (unsigned k=0;k<255;k++) CHECK(line[k]=='D');
        }
        line_length=0;
    }
    model_now+=(BOOTLOG_BATCH*1000u+device_bps-1)/device_bps;
    produce_until(model_now);
}
static void throughput(unsigned bps)
{
    reset_model();CHECK(!bootlog_activate(&fs,true,1));
    device_bps=bps;generated_ms=protected_count=observed_count=line_length=max_blocks=0;
    memset(seen,0,sizeof(seen));arrivals=true;device_write=paced_device;
    unsigned pressure_turns=0;
    while (generated_ms<MODEL_END) {
        model_now+=10;produce_until(model_now);
        if (bootlog_due(model_now)) {
            uint64_t before=snapshot().writes;uint32_t start=model_now;
            CHECK(!bootlog_drain());
            unsigned blocks=(unsigned)(snapshot().writes-before);
            CHECK(blocks<=BOOTLOG_TURN_BLOCKS);
            if (blocks>max_blocks) max_blocks=blocks;
            if (blocks>1) CHECK((model_now-start)<BOOTLOG_TURN_MS+(BOOTLOG_BATCH*1000u+bps-1)/bps);
            if (bootlog_due(model_now)) pressure_turns++;
        }
    }
    arrivals=false;CHECK(!bootlog_shutdown());device_write=NULL;
    struct bootlog_stats st=snapshot();
    CHECK(protected_count==800 && observed_count==protected_count && !line_length);
    for (unsigned i=0;i<protected_count;i++) CHECK(seen[i]==1);
    CHECK(!st.dropped_protected && !st.records_dropped_protected);
    CHECK(st.dropped==st.dropped_verbose && st.records_dropped_verbose*256u==st.dropped_verbose);
    if (bps==300000) CHECK(st.dropped_verbose && pressure_turns && max_blocks==1);
    else CHECK(!st.dropped_verbose && max_blocks>1);
    printf("PASS bootlog paced device=%u B/s input=1075200 B/s duration_ms=%u writes=%llu bytes=%llu max_blocks=%u protected=%u/%u dropped_protected=%u dropped_verbose=%u verbose_records=%u\n",
        bps,model_now,(unsigned long long)st.writes,(unsigned long long)st.bytes_written,max_blocks,
        observed_count,protected_count,st.dropped_protected,st.dropped_verbose,st.records_dropped_verbose);
}
static void class_pressure(void)
{
    reset_model();CHECK(!bootlog_activate(&fs,true,1));
    char protected[256],verbose[256];memset(protected,'P',256);memset(verbose,'D',256);
    bootlog_capture_ring(protected,256);
    for (unsigned i=1;i<BOOTLOG_RECORDS;i++) bootlog_capture_verbose(verbose,256);
    CHECK(!snapshot().dropped);
    for (unsigned i=0;i<BOOTLOG_RECORDS-1;i++) bootlog_capture_ring(protected,256);
    CHECK(snapshot().dropped_verbose==(BOOTLOG_RECORDS-1)*256 && !snapshot().dropped_protected);
    bootlog_capture_verbose(verbose,256); /* cannot evict a protected head */
    bootlog_capture_ring(protected,256);   /* protected-only exhaustion */
    CHECK(snapshot().records_dropped_protected==1 && snapshot().dropped_protected==256);
    CHECK(snapshot().records_dropped_verbose==BOOTLOG_RECORDS);
    CHECK(!bootlog_shutdown());
    for (unsigned i=0;i<BOOTLOG_RAM;i++) CHECK(disk[BOOTLOG_PROTECTED+i]=='P');
    puts("PASS bootlog classes: oldest verbose removed behind protected head, incoming verbose rejected at protected-only saturation, explicit per-class byte/record losses");
    /* A full-block write boundary splits a droppable record. Pin its
     * remainder while concurrent overflow removes later whole records. */
    reset_model();CHECK(!bootlog_activate(&fs,true,1));
    bootlog_capture_verbose("x",1);
    for (unsigned i=0;i<BOOTLOG_RECORDS-1;i++) bootlog_capture_verbose(verbose,256);
    /* A 256-slot burst forces pressure; restrict this turn to one block. */
    model_now=0;
    CHECK(!drain_owned());
    CHECK(head!=NONE && records[head].offset==255 && diag_head!=head);
    unsigned pinned=head;
    for (unsigned i=0;i<BOOTLOG_RECORDS*2;i++) bootlog_capture_verbose(verbose,256);
    CHECK(head==pinned && records[head].offset==255);
    CHECK(!bootlog_shutdown());
    CHECK(disk[BOOTLOG_PROTECTED]=='x');
    for (unsigned i=1;i<=256;i++) CHECK(disk[BOOTLOG_PROTECTED+i]=='D');
    puts("PASS bootlog whole records: partially drained verbose remainder pinned through concurrent overflow");
}
static void turn_budget(void)
{
    reset_model();
    static char prefix[BOOTLOG_PROTECTED];memset(prefix,'B',sizeof(prefix));
    static char runtime[BOOTLOG_RAM];memset(runtime,'R',sizeof(runtime));
    bootlog_capture(prefix,sizeof(prefix));bootlog_capture_ring(runtime,sizeof(runtime));
    CHECK(!bootlog_activate(&fs,true,1));
    batch_yields=0;
    CHECK(!bootlog_drain() && snapshot().writes==BOOTLOG_TURN_BLOCKS);
    CHECK(batch_yields>=BOOTLOG_TURN_BLOCKS-1);
    CHECK(bootlog_due(model_now)); /* still due without advancing the clock */
    CHECK(!bootlog_drain() && !snapshot().queued);
    CHECK(!bootlog_shutdown());
    printf("PASS 101-a bootlog budget: four-block pressure drain, batch_yields=%u with no RAM/VFS lock, frozen clock, complete prefix/runtime stream drained\n",batch_yields);
}
static void request_during_commit(void)
{
    commit_hook=NULL;
    bootlog_capture_ring("new",3);
    CHECK(bootlog_try_sync()==-FS_EAGAIN);
}
static void commit_race(void)
{
    reset_model();CHECK(!bootlog_activate(&fs,true,1));
    bootlog_capture_ring("old",3);CHECK(bootlog_try_sync()==-FS_EAGAIN);
    commit_hook=request_during_commit;
    CHECK(!bootlog_drain() && commits==1 && snapshot().ring_queued==3);
    CHECK(bootlog_try_sync()==-FS_EAGAIN); /* new bytes were not committed */
    CHECK(!bootlog_drain() && commits==2 && !snapshot().queued && !bootlog_try_sync());
    CHECK(!memcmp(disk+BOOTLOG_PROTECTED,"oldnew",6));
    CHECK(!bootlog_shutdown());
    puts("PASS bootlog sync: request published during device commit cannot advance durability beyond the captured commit target");
}
static void pressure_watermarks(void)
{
    reset_model();CHECK(!bootlog_activate(&fs,true,1));
    char record[256];memset(record,'P',sizeof(record));
    /* Prefix and ring have independent captured targets; eviction of newer
     * diagnostics cannot make the old protected head appear durable. */
    bootlog_capture_ring(record,sizeof(record));CHECK(bootlog_try_sync()==-FS_EAGAIN);
    memset(record,'D',sizeof(record));
    for (unsigned i=0;i<BOOTLOG_RECORDS*3;i++) bootlog_capture_verbose(record,sizeof(record));
    CHECK(!commits && !snapshot().dropped_protected);
    CHECK(!bootlog_drain() && commits==1 && snapshot().ring_queued);
    for (unsigned i=0;i<256;i++) CHECK(disk[BOOTLOG_PROTECTED+i]=='P');
    /* Shutdown must drain bytes newer than a still-pending watermark too. */
    CHECK(bootlog_try_sync()==-FS_EAGAIN);bootlog_capture("new prefix",10);
    bootlog_capture_ring("new ring",8);
    CHECK(!bootlog_shutdown() && !snapshot().queued && !memcmp(disk,"new prefix",10));
    puts("PASS bootlog watermarks: out-of-order verbose evictions cannot retire older protected bytes; shutdown drains beyond pending sync target");
}

static void pause_during_commit(void)
{
    CHECK(bootlog_pause_drain(100)==-FS_EBUSY);
    commit_hook=NULL;
}
static void bounded_pause(void)
{
    reset_model();CHECK(!bootlog_activate(&fs,true,1));
    unsigned before=calls;
    CHECK(bootlog_pause_drain(0)==-FS_EINVAL);
    CHECK(bootlog_pause_drain(BOOTLOG_PAUSE_MAX_MS+1)==-FS_EINVAL);
    CHECK(bootlog_pause_drain(UINT32_MAX)==-FS_EINVAL);
    CHECK(!bootlog_pause_drain(100));
    bootlog_capture_ring("ARM\n",4);bootlog_capture_ring("cut\n",4);
    CHECK(snapshot().ring_queued==8 && !snapshot().dropped_protected);
    CHECK(bootlog_try_sync()==-FS_EAGAIN);
    CHECK(!bootlog_due(model_now) && bootlog_drain()==-FS_EBUSY);
    CHECK(bootlog_shutdown()==-FS_EBUSY && calls==before);
    model_now=99;
    CHECK(bootlog_pause_drain(100)==-FS_EBUSY); /* no deadline extension */
    CHECK(!bootlog_due(model_now) && bootlog_drain()==-FS_EBUSY && calls==before);
    model_now=100;CHECK(bootlog_due(model_now));
    commit_hook=pause_during_commit;
    CHECK(!bootlog_drain() && commits==1 && !snapshot().queued);
    CHECK(!memcmp(disk+BOOTLOG_PROTECTED,"ARM\ncut\n",8));
    CHECK(!bootlog_pause_drain(BOOTLOG_PAUSE_MAX_MS));
    bootlog_capture_ring("resumed",7);CHECK(bootlog_try_sync()==-FS_EAGAIN);
    before=calls;CHECK(!bootlog_due(model_now) && bootlog_drain()==-FS_EBUSY && calls==before);
    bootlog_resume_drain();bootlog_resume_drain();
    CHECK(bootlog_due(model_now) && !bootlog_drain() && commits==2);
    model_now=UINT32_MAX-50;
    CHECK(!bootlog_pause_drain(100));bootlog_capture_ring("wrap",4);
    CHECK(bootlog_try_sync()==-FS_EAGAIN);
    CHECK(!bootlog_due(model_now-1)); /* worker sampled before pause began */
    model_now=48;CHECK(!bootlog_due(model_now) && bootlog_drain()==-FS_EBUSY);
    model_now=49;CHECK(bootlog_due(model_now) && !bootlog_drain());
    CHECK(!bootlog_pause_drain(100));bootlog_capture_ring("shutdown",8);
    model_now+=100;CHECK(!bootlog_shutdown()); /* expiry also releases shutdown */
    reset_model();CHECK(!bootlog_pause_drain(100));bootlog_reset();
    CHECK(!bootlog_activate(&fs,true,1));bootlog_capture_ring("reset",5);
    CHECK(bootlog_due(model_now) && !bootlog_drain());CHECK(!bootlog_shutdown());
    puts("PASS bootlog pause: zero I/O with protected records/sync pending, in-flight exclusion, non-nesting, explicit resume, deadline/clock wrap, shutdown and reset");
}

/* f0-56: record classes, statistic budget, summary, capacity, producer bound. */
static unsigned disk_count(const char *needle)
{
    size_t l=strlen(needle);unsigned c=0;
    for (size_t i=0;i+l<=sizeof(disk);i++) if (disk[i]==(unsigned char)needle[0] && !memcmp(disk+i,needle,l)) c++;
    return c;
}
static void statistic_budget(void)
{
    char line[256];
    /* Capacity: three logs keep at least 8 MiB, batch-aligned, within budget. */
    CHECK((uint64_t)BOOTLOG_LIMIT*3>=8u*1024u*1024u && BOOTLOG_LIMIT%BOOTLOG_BATCH==0);
    CHECK((uint64_t)BOOTLOG_LIMIT*3+3*65536u<=BOOTLOG_BUDGET && BOOTLOG_RING>BOOTLOG_RAM);
    /* Summary format and the overall/per-kind limits: `full` kinds fill the
     * window exactly; two more kinds (the last two lines longer) are dropped. */
    const unsigned per=BOOTLOG_BUDGET_KIND_LINES, full=BOOTLOG_BUDGET_LINES/BOOTLOG_BUDGET_KIND_LINES, kinds=full+2;
    CHECK(full*per==BOOTLOG_BUDGET_LINES && kinds<=10);
    reset_model();CHECK(!bootlog_activate(&fs,true,1));
    /* fx-t31-ui review: spend the boot's complete-dump allowance first (one
     * overflowing kind per window), so the window below has the ordinary
     * limits; it starts within a minute of the last complete dump. */
    for (unsigned w=0;w<BOOTLOG_DUMP_FULL;w++) {
        for (unsigned i=0;i<BOOTLOG_BUDGET_KIND_LINES+1;i++) { int n=snprintf(line,sizeof(line),"[cpu] spend=%u\n",i);bootlog_capture_ring(line,(size_t)n); }
        model_now+=BOOTLOG_BUDGET_WINDOW_MS;
    }
    CHECK(!snapshot().budget_dropped_lines);   /* all complete */
    unsigned base_windows=snapshot().budget_windows;   /* the next line closes the last window */
    unsigned bytes=0, lost=0;
    for (unsigned k=0;k<kinds;k++) for (unsigned i=0;i<per+(k==kinds-1?2:0);i++) {
        int n=snprintf(line,sizeof(line),"[cpu] k%u=%u\n",k,i);bootlog_capture_ring(line,(size_t)n);
        if (k>=full) { bytes+=(unsigned)n; lost++; }
    }
    struct bootlog_stats st=snapshot();
    CHECK(lost==2*per+2 && st.budget_dropped_lines==lost && !st.dropped && st.budget_windows==base_windows);
    model_now+=BOOTLOG_BUDGET_WINDOW_MS;
    bootlog_capture_ring("[cpu] task=next\n",16);   /* closes the window, opens the next */
    st=snapshot();CHECK(st.budget_windows==base_windows+1 && st.budget_dropped_lines==lost);
    CHECK(!bootlog_shutdown());
    char expect[256];
    snprintf(expect,sizeof(expect),"[bootlog] budget_dropped window_ms=2000 limit=%u/%u kept=%u dropped=%u bytes=%u "
        "kinds=cpu/k%u:%u,cpu/k%u:%u\n",BOOTLOG_BUDGET_LINES,BOOTLOG_BUDGET_KIND_LINES,BOOTLOG_BUDGET_LINES,lost,bytes,
        full,per,full+1,per+2);
    CHECK(disk_count(expect)==1);
    snprintf(expect,sizeof(expect),"[cpu] k0=%u\n",per-1);CHECK(disk_count(expect)==1);
    snprintf(expect,sizeof(expect),"[cpu] k%u=%u\n",full-1,per-1);CHECK(disk_count(expect)==1);
    snprintf(expect,sizeof(expect),"[cpu] k%u=0\n",full);CHECK(!disk_count(expect));
    CHECK(disk_count("[cpu] task=next\n")==1);
    /* fx-t31-ui review: whole stall dumps of 70 tasks for the first
     * BOOTLOG_DUMP_FULL windows, then cut to the ordinary per-kind limit
     * until a minute has passed since the last whole one. */
    reset_model();CHECK(!bootlog_activate(&fs,true,1));
    unsigned window_ms=0, dumps=0;
    for (unsigned w=0;w<BOOTLOG_DUMP_FULL+2;w++) {
        unsigned before=snapshot().budget_dropped_lines;
        for (unsigned i=0;i<70;i++) { int n=snprintf(line,sizeof(line),"[cpu] task=t%u#%u dump=%u\n",i,w,w);bootlog_capture_ring(line,(size_t)n); }
        unsigned dropped=snapshot().budget_dropped_lines-before;
        if (w<BOOTLOG_DUMP_FULL) { CHECK(!dropped); dumps++; }
        else CHECK(dropped==70-BOOTLOG_BUDGET_KIND_LINES);
        drain();   /* the storage task drains between windows (RAM queue) */
        model_now+=BOOTLOG_BUDGET_WINDOW_MS; window_ms+=BOOTLOG_BUDGET_WINDOW_MS;
    }
    model_now+=BOOTLOG_DUMP_INTERVAL_MS;   /* a minute later: whole again, once */
    for (unsigned w=0;w<2;w++) {
        unsigned before=snapshot().budget_dropped_lines;
        for (unsigned i=0;i<70;i++) { int n=snprintf(line,sizeof(line),"[cpu] task=t%u#%u late=%u\n",i,w,w);bootlog_capture_ring(line,(size_t)n); }
        CHECK(snapshot().budget_dropped_lines-before==(w ? 70-BOOTLOG_BUDGET_KIND_LINES : 0u));
        drain(); model_now+=BOOTLOG_BUDGET_WINDOW_MS;
    }
    bootlog_capture_ring("[cpu] task=close\n",17);
    CHECK(!bootlog_shutdown() && dumps==BOOTLOG_DUMP_FULL && window_ms);
    CHECK(disk_count("[cpu] task=t69#7 dump=7\n")==1 && !disk_count("[cpu] task=t69#8 dump=8\n"));
    CHECK(disk_count("[cpu] task=t69#0 late=0\n")==1 && !disk_count("[cpu] task=t69#1 late=1\n"));
    CHECK(disk_count(" limit=40/8 kept=8 dropped=62 ")>=1);   /* the cut dumps are summarised */
    /* A flood of statistics across many windows never drops protected lines. */
    reset_model();CHECK(!bootlog_activate(&fs,true,1));
    for (unsigned w=0;w<300;w++) {
        for (unsigned i=0;i<100;i++) {
            int n=snprintf(line,sizeof(line),"[cpu] task=t%u#%u class=1 flood=%u\n",i,w,i);bootlog_capture_ring(line,(size_t)n);
            n=snprintf(line,sizeof(line),"[mem] activity w=%u i=%u\n",w,i);bootlog_capture_ring(line,(size_t)n);
        }
        int n=snprintf(line,sizeof(line),"[user 46] stderr w=%04u\n",w);bootlog_capture_ring(line,(size_t)n);
        n=snprintf(line,sizeof(line),"[dosvm] lifecycle vm=1 w=%04u\n",w);bootlog_capture_ring(line,(size_t)n);
        n=snprintf(line,sizeof(line),"[accel] savage w=%04u\n",w);bootlog_capture_ring(line,(size_t)n);
        n=snprintf(line,sizeof(line),"[kernel] irqoff_long w=%04u\n",w);bootlog_capture_ring(line,(size_t)n);
        n=snprintf(line,sizeof(line),"[ata] w=%04u\n",w);bootlog_capture(line,(size_t)n);
        model_now+=500;
        if (w%4==3) CHECK(!bootlog_drain());
    }
    drain();CHECK(!bootlog_shutdown());
    st=snapshot();
    CHECK(!st.dropped_protected && !st.records_dropped_protected && st.budget_windows==75 &&
          st.budget_dropped_lines>50000);
    /* The ring wrapped (2.75 MiB log): the last protected lines are present. */
    for (unsigned w=299;w>=290;w--) {
        snprintf(line,sizeof(line),"[user 46] stderr w=%04u\n",w);CHECK(disk_count(line)==1);
        snprintf(line,sizeof(line),"[dosvm] lifecycle vm=1 w=%04u\n",w);CHECK(disk_count(line)==1);
        snprintf(line,sizeof(line),"[kernel] irqoff_long w=%04u\n",w);CHECK(disk_count(line)==1);
    }
    CHECK(disk_count("[bootlog] budget_dropped window_ms=")>=20);
    /* Queue saturated by statistics (no drain): protected lines evict them. */
    reset_model();CHECK(!bootlog_activate(&fs,true,1));
    CHECK(!bootlog_pause_drain(BOOTLOG_PAUSE_MAX_MS));
    for (unsigned w=0;w<40;w++) {
        for (unsigned i=0;i<BOOTLOG_BUDGET_KIND_LINES;i++) {
            int n=snprintf(line,sizeof(line),"[cpu] task=%u#%u\n",w,i);bootlog_capture_ring(line,(size_t)n);
        }
        model_now+=BOOTLOG_BUDGET_WINDOW_MS;
    }
    st=snapshot();CHECK(st.ring_queued>0 && st.dropped_statistic>0 && !st.dropped_protected);
    for (unsigned i=0;i<150;i++) {
        int n=snprintf(line,sizeof(line),"[user 7] app line %04u\n",i);bootlog_capture_ring(line,(size_t)n);
    }
    st=snapshot();CHECK(!st.dropped_protected && st.dropped_statistic>0 && st.records_dropped_statistic>0);
    bootlog_resume_drain();CHECK(!bootlog_shutdown());
    for (unsigned i=0;i<150;i++) {
        snprintf(line,sizeof(line),"[user 7] app line %04u\n",i);CHECK(disk_count(line)==1);
    }
    /* Producers never wait on the disk: saturated queue, no drain, bounded time. */
    reset_model();CHECK(!bootlog_activate(&fs,true,1));
    CHECK(!bootlog_pause_drain(BOOTLOG_PAUSE_MAX_MS));
    struct timespec a,b;unsigned io_before=calls;clock_gettime(CLOCK_MONOTONIC,&a);
    for (unsigned i=0;i<200000;i++) {
        int n=snprintf(line,sizeof(line),"[user 1] flood %u\n",i);bootlog_capture_ring(line,(size_t)n);
        n=snprintf(line,sizeof(line),"[cpu] task=x#%u\n",i);bootlog_capture_ring(line,(size_t)n);
    }
    clock_gettime(CLOCK_MONOTONIC,&b);
    long us=(b.tv_sec-a.tv_sec)*1000000L+(b.tv_nsec-a.tv_nsec)/1000;
    CHECK(us/400000<50 && calls==io_before); /* mean < 50 us per call (sanitizers), zero storage I/O */
    bootlog_resume_drain();CHECK(!bootlog_shutdown());
    printf("PASS bootlog f0-56/fx-t31-ui: statistic budget %u lines/2 s (%u per kind; the first %u stall dumps and then one a minute whole) with one summary line, protected classes survive a flood and a saturated queue, 3 x %u KiB retention, producers never block on disk\n",
           BOOTLOG_BUDGET_LINES,BOOTLOG_BUDGET_KIND_LINES,BOOTLOG_DUMP_FULL,BOOTLOG_LIMIT/1024u);
}

static void report_snapshot(void)
{
    reset_model();
    char out[4104]; memset(out,'X',sizeof(out));
    uint32_t position,dropped; size_t length;
    for (unsigned i=1;i<=20;i++) {
        char line[64]; int n=snprintf(line,sizeof(line),"[ata] count=%u\n",i);
        bootlog_capture_ring(line,(size_t)n);
    }
    unsigned before_calls=calls, before_head=head, before_tail=tail, before_used=used;
    CHECK(!bootlog_report_snapshot(&position,&dropped,out,4096,&length));
    CHECK(length && length<=4096 && !memcmp(out,"[ata] count=1\n",14));
    out[length]=0; CHECK(strstr(out,"[ata] count=20\n"));
    CHECK(calls==before_calls && head==before_head && tail==before_tail && used==before_used);
    for (unsigned i=4096;i<sizeof(out);i++) CHECK(out[i]=='X');
    CHECK(!bootlog_report_snapshot(&position,&dropped,out,16,&length) && length==15);
    CHECK(!memcmp(out,"[ata] count=20\n",15));
    CHECK(!bootlog_report_snapshot(&position,&dropped,out,1,&length) && !length);
    stats.active=true; ring_position=BOOTLOG_PROTECTED+8192;
    CHECK(bootlog_report_snapshot(&position,&dropped,out,4096,&length) && position==BOOTLOG_PROTECTED+8192);
    stats.active=false; reset_model();
    puts("PASS bootlog report: newest whole pending slices, publication order, fixed cap, wrap position, no consume/watermark/storage mutation");
}
/* fx-5: call 73 met the storage task's drain turn on the T23 (image
 * 9a60215f) and bootlog_shutdown refused at once with EBUSY. It now waits
 * for the owner within BOOTLOG_SYNC_TIMEOUT_MS; this fixture's pause hook
 * models one millisecond per turn and ends the owner's turn on cue. */
static unsigned shutdown_pauses, release_after;
static bool advance_clock;
void bootlog_host_pause(void)
{
    shutdown_pauses++;
    if (advance_clock) model_now++;
    if (release_after && shutdown_pauses==release_after) draining=false; /* drain turn ends */
}
static void shutdown_drain_owner(void)
{
    static const char line[]="[power] power off requested by pid 2\n";
    reset_model();CHECK(!bootlog_activate(&fs,true,1));
    bootlog_capture(line,sizeof(line)-1);
    draining=true;shutdown_pauses=0;release_after=39;advance_clock=true; /* 39 ms: T23 bootlog_drain_ms */
    CHECK(!bootlog_shutdown() && shutdown_pauses==39 && !snapshot().active && !draining);
    CHECK(disk_size==sizeof(line)-1 && !memcmp(disk,line,sizeof(line)-1));
    /* An owner outliving the bound: refusal without any change, then retry. */
    reset_model();CHECK(!bootlog_activate(&fs,true,1));
    bootlog_capture(line,sizeof(line)-1);
    unsigned before=calls;
    draining=true;shutdown_pauses=0;release_after=0;
    CHECK(bootlog_shutdown()==-FS_EBUSY && shutdown_pauses==BOOTLOG_SYNC_TIMEOUT_MS && calls==before);
    CHECK(snapshot().active && snapshot().queued && !stopping && !disabled && draining && !snapshot().error);
    /* A stalled clock is bounded by turns alone. */
    model_now=0;advance_clock=false;shutdown_pauses=0;
    CHECK(bootlog_shutdown()==-FS_EBUSY && shutdown_pauses==BOOTLOG_SYNC_TIMEOUT_MS && calls==before);
    draining=false;shutdown_pauses=0;
    CHECK(!bootlog_shutdown() && !shutdown_pauses && !snapshot().active && !memcmp(disk,line,sizeof(line)-1));
    puts("bootlog: shutdown waits for the storage task's drain turn (39 ms T23 case), bounded refusal changes nothing, retry seals the log PASS");
}
static void terminal_shutdown_errors(void)
{
    const int errors[]={-FS_EBUSY,-VFS_ETIMEOUT,-VFS_ECANCELLED};
    for (unsigned i=0;i<sizeof(errors)/sizeof(*errors);i++) {
        reset_model(); CHECK(!bootlog_activate(&fs,true,1));
        bootlog_capture("last record\n",12); commit_result=errors[i];
        int expected=errors[i]==-FS_EBUSY ? -FS_EIO : errors[i];
        CHECK(bootlog_shutdown()==expected);
        CHECK(snapshot().error==errors[i] && !snapshot().active && !attached && handle<0 && !draining);
        CHECK(bootlog_shutdown()==expected); /* retired error never becomes owner busy */
    }
    reset_model();
    puts("PASS shutdown terminal errors: VFS busy, timeout and cancellation retire the sink, preserve the original error, never impersonate a live owner");
}
int main(void) { segments(); checkpoint_notifications();netlog_feed(); self_barrier_pressure();report_snapshot();statistic_budget(); stalled_metadata();bounded_pause();class_pressure();turn_budget();commit_race();pressure_watermarks();throughput(4000000);throughput(300000);recovered_prefix(); retention(); errors(); shutdown_drain_owner(); terminal_shutdown_errors(); synchronous_records();sync_bounds();overlapping_watermarks();nonblocking_records();batching_and_cadence();diagnostic_logging();runtime_summaries(); return 0; }
