/* fx-quiesce: "[storage] writeback drained" over the production mount, VFS,
 * FAT and cache on the sparse FAT32 model (no disk image). The serial wire
 * is modelled by the two kernel entry points mount.c uses (serial ticket and
 * accepted count); a drained record is checked at its publication, under the
 * cache lock, against the raw media behind the cache.
 * SPDX-License-Identifier: GPL-2.0-only */
#define main storage_layout_fixture_main
#include "test_mount_budget.c"
#undef main
#include <ciuki/storage.h>
#include <ciuki/kernel.h>
#include <pthread.h>

/* ---- the serial wire ---------------------------------------------------- */
#define WIRE_LINES 4096u
static pthread_mutex_t wire_lock = PTHREAD_MUTEX_INITIALIZER;
static char wire[WIRE_LINES][160];
static unsigned wire_count;
static uint64_t wire_accepted;
static void (*on_drained)(const char *line);
static bool wire_refuse;                 /* a full UART queue drops the publication */
uint64_t serial_write_ticket(const char *s, size_t n)
{
    pthread_mutex_lock(&wire_lock);
    if (wire_refuse) { pthread_mutex_unlock(&wire_lock); return 0; }
    assert(wire_count < WIRE_LINES && n && n < sizeof(wire[0]));
    char *line = wire[wire_count];
    memcpy(line, s, n); line[n] = 0;
    if (line[n - 1] == '\n') line[n - 1] = 0;
    /* Checked while it is published, before any later line can follow it. */
    if (!strncmp(line, "[storage] writeback drained ", 28) && on_drained) on_drained(line);
    wire_count++;
    uint64_t ticket = ++wire_accepted;
    pthread_mutex_unlock(&wire_lock);
    return ticket;
}
void serial_snapshot(struct serial_stats *out)
{
    pthread_mutex_lock(&wire_lock);
    memset(out, 0, sizeof(*out)); out->accepted = wire_accepted; out->present = true;
    pthread_mutex_unlock(&wire_lock);
}
static void say(const char *text) { assert(serial_write_ticket(text, strlen(text)) != 0); }
static unsigned drained_since(unsigned from, char *last, size_t bytes)
{
    pthread_mutex_lock(&wire_lock);
    unsigned found = 0;
    for (unsigned i = from; i < wire_count; i++)
        if (!strncmp(wire[i], "[storage] writeback drained ", 28)) {
            found++;
            if (last) snprintf(last, bytes, "%s", wire[i]);
        }
    pthread_mutex_unlock(&wire_lock);
    return found;
}
static unsigned wire_mark(void) { pthread_mutex_lock(&wire_lock); unsigned n = wire_count; pthread_mutex_unlock(&wire_lock); return n; }

/* ---- the media behind the cache ------------------------------------------ */
static pthread_mutex_t media_lock = PTHREAD_MUTEX_INITIALIZER;
static bool fail_writes;
static int locked_read(struct blkdev *d, uint64_t lba, uint32_t n, void *out)
{
    pthread_mutex_lock(&media_lock); int e = read_blocks(d, lba, n, out); pthread_mutex_unlock(&media_lock); return e;
}
static int locked_write(struct blkdev *d, uint64_t lba, uint32_t n, const void *in)
{
    pthread_mutex_lock(&media_lock);
    int e = fail_writes ? -FS_EIO : write_blocks(d, lba, n, in);
    pthread_mutex_unlock(&media_lock); return e;
}
static int locked_flush(struct blkdev *d)
{
    pthread_mutex_lock(&media_lock); int e = flush_blocks(d); pthread_mutex_unlock(&media_lock); return e;
}
/* The root directory (cluster 2) as written to the media, never the cache. */
static bool raw_entry(struct media *m, const char name[11], uint32_t *size, uint32_t *cluster)
{
    uint8_t sector[512];
    for (unsigned s = 0; s < m->spc; s++) {
        assert(!locked_read(&m->dev, m->data + s, 1, sector));
        for (unsigned slot = 0; slot < 16; slot++) {
            const uint8_t *e = sector + slot * 32;
            if (!e[0]) return false;
            if (e[0] == 0xe5 || e[11] == 0x0f || memcmp(e, name, 11)) continue;
            if (size) *size = fs_rd32(e + 28);
            if (cluster) *cluster = fs_rd16(e + 26) | (uint32_t)fs_rd16(e + 20) << 16;
            return true;
        }
    }
    return false;
}
static uint32_t raw_fat(struct media *m, unsigned copy, uint32_t c)
{
    uint8_t sector[512];
    assert(!locked_read(&m->dev, 32 + (uint64_t)copy * m->fat + c / 128, 1, sector));
    return fs_rd32(sector + (c % 128) * 4) & 0x0fffffffu;
}

/* ---- the storage under test ---------------------------------------------- */
static struct media media;
static struct storage storage;
static struct vfs_table table;
static void start(void)
{
    init(&media, 1, 8);
    media.dev.read = locked_read; media.dev.write = locked_write; media.dev.flush = locked_flush;
    fail_writes = false; wire_refuse = false; on_drained = 0;
    pthread_mutex_lock(&wire_lock); wire_count = 0; wire_accepted = 0; pthread_mutex_unlock(&wire_lock);
    say("L:CPU signature=00000673");          /* the boot's earlier lines */
    assert(!storage_setup(&storage, 512 * 1024));
    struct fat_volume *v = &storage.volumes[2].fat;
    assert(!fat_mount(v, &storage.cache, &media.dev, 0, media.dev.capacity, false));
    assert(!fat_enable_write(v));
    assert(!vfs_attach(&storage.vfs, 2, v));
    assert(!vfs_table_init(&storage.vfs, &table, 2));
    /* fx-vcache: ordinary metadata waits for the shared writer, as booted. */
    storage.cache.writer_online = true;
}
static void stop(void)
{
    vfs_table_destroy(&table);
    storage_destroy(&storage);
    assert(!blk_request_pool_host_cleanup());
    assert(!fs_host_contig_live);
}
static bool debt(void)
{
    return storage.cache.dirty_bytes || storage.cache.phase_bytes;
}
static void put(const char *path, const char *text)
{
    int h = vfs_open(&table, path, VFS_CREATE | VFS_WRITE, VFS_DENY_NONE, 0); assert(h >= 0);
    size_t copied; assert(!vfs_write(&table, h, text, strlen(text), &copied) && copied == strlen(text));
    assert(!vfs_close(&table, h));
}

/* acc-t23 B6 2bcc4822 beta-download-cancel: NetSurf unlinks its staging file,
 * then writes the cancel record; the runner cut the power right after it. */
static const char first[11] = {'F','I','R','S','T',' ',' ',' ','B','I','N'};
static void unlink_checked(const char *line)
{
    (void)line;
    /* Published under the cache lock: the unlink is on the media now. */
    assert(!debt());
    assert(!raw_entry(&media, first, 0, 0));
    assert(raw_fat(&media, 0, 3) == 0 && raw_fat(&media, 1, 3) == 0);
}
static void unlink_drained(void)
{
    start();
    /* The boot's record 5 s before: the one-second spacing never hides the debt check. */
    uint32_t now = fs_now_ms() - 5000;
    assert(!storage_writeback(&storage, now));
    unsigned mark = wire_mark();
    assert(raw_entry(&media, first, 0, 0) && raw_fat(&media, 0, 3) == EOC);
    assert(!vfs_delete(&table, "C:/FIRST.BIN"));
    say("[console] [netsurf] download event=cancel phase=progress");
    assert(debt());
    /* Within the lazy-write age (the cache stamps dirty blocks with the real
     * clock): the unlink is cache-only and nothing says drained. A power cut
     * here leaves FIRST.BIN on the disk, as on B6. */
    now = fs_now_ms();
    assert(!storage_writeback(&storage, now));
    assert(!drained_since(mark, 0, 0) && debt());
    assert(raw_entry(&media, first, 0, 0) && raw_fat(&media, 0, 3) == EOC);
    /* The lazy writer's deadline: the record follows the cancel line only
     * once the unlink is written (checked inside the publication). */
    on_drained = unlink_checked;
    char last[160] = "";
    for (unsigned pass = 1; pass <= 8 && !drained_since(mark, last, sizeof(last)); pass++)
        assert(!storage_writeback(&storage, now + pass * 1100));
    assert(drained_since(mark, 0, 0) == 1);
    assert(strstr(last, " state=idle errors=0 accepted=") && strstr(last, " seq="));
    on_drained = 0;
    stop();
    puts("PASS B6 cancel unlink: no drained record while the unlink is cached; the record after the line follows the on-disk unlink");
}

static unsigned field(const char *line, const char *key)
{
    const char *p = strstr(line, key); assert(p);
    return (unsigned)strtoul(p + strlen(key), 0, 10);
}
static void triggers(void)
{
    start();
    uint32_t now = fs_now_ms() - 5000;   /* as unlink_drained: spacing never hides debt */
    char last[160];
    /* The first pass publishes (the boot's lines), then nothing new: silent. */
    assert(!storage_writeback(&storage, now));
    assert(drained_since(0, last, sizeof(last)) == 1 && field(last, " seq=") == 1 && field(last, " tick_ms=") == now);
    unsigned before = field(last, " accepted=");
    /* Debt that reaches zero is reported without another line. The cache
     * stamps dirty blocks with the real clock: a pass at it is not due. */
    put("C:/QUIET.TXT", "quiet");
    assert(debt());
    unsigned mark = wire_mark();
    assert(!storage_writeback(&storage, fs_now_ms()));   /* debt latched, nothing published */
    assert(!drained_since(mark, 0, 0) && debt());
    uint32_t due = fs_now_ms();
    for (unsigned pass = 1; pass <= 8 && !drained_since(mark, 0, 0); pass++) {
        now = due + pass * 1100;
        assert(!storage_writeback(&storage, now));
    }
    assert(drained_since(mark, last, sizeof(last)) == 1 && !debt() && wire_mark() == mark + 1);
    assert(field(last, " seq=") == 2 && field(last, " accepted=") > before && field(last, " errors=") == 0);
    uint32_t size; assert(raw_entry(&media, (const char[11]){'Q','U','I','E','T',' ',' ',' ','T','X','T'}, &size, 0) && size == 5);
    /* No line and no debt: silent. */
    mark = wire_mark();
    for (unsigned pass = 1; pass <= 5; pass++) assert(!storage_writeback(&storage, now + pass * 2000));
    assert(!drained_since(mark, 0, 0));
    now += 20000;
    /* Another line: one record, at most once a second (lazy-write age). */
    say("[console] other line");
    mark = wire_mark();
    assert(!storage_writeback(&storage, now));
    assert(drained_since(mark, last, sizeof(last)) == 1 && field(last, " seq=") == 3 && field(last, " tick_ms=") == now);
    say("[console] a second line");
    mark = wire_mark();
    assert(!storage_writeback(&storage, now + 999));
    assert(!drained_since(mark, 0, 0));
    assert(!storage_writeback(&storage, now + 1000));
    assert(drained_since(mark, last, sizeof(last)) == 1 && field(last, " seq=") == 4);
    now += 1000;
    /* A dropped publication (full UART queue) is retried on a later pass. */
    say("[console] dropped next");
    mark = wire_mark();
    wire_refuse = true;
    assert(!storage_writeback(&storage, now + 2000));
    wire_refuse = false;
    assert(!drained_since(mark, 0, 0));
    assert(!storage_writeback(&storage, now + 2001));
    assert(drained_since(mark, last, sizeof(last)) == 1 && field(last, " seq=") == 5);
    stop();
    puts("PASS drained triggers: once after a line or a drained debt, silent otherwise, at most once a second, a dropped record retried");
}

/* A write the device refuses keeps its block dirty: never "drained". */
static void failed_write(void)
{
    start();
    uint32_t now = fs_now_ms();
    assert(!storage_writeback(&storage, now));
    put("C:/LOST.TXT", "lost");
    say("[console] after the write");
    unsigned mark = wire_mark();
    fail_writes = true;
    now = fs_now_ms();
    for (unsigned pass = 1; pass <= 6; pass++) {
        (void)storage_writeback(&storage, now + pass * 1100);
        say("[console] still waiting");
    }
    assert(!drained_since(mark, 0, 0) && debt());
    assert(cache_error(&storage.cache, &media.dev));
    fail_writes = false;
    /* The pinned failed block is debt for good; Shut Down refuses. */
    assert(storage_shutdown(&storage));
    assert(!drained_since(mark, 0, 0));
    stop();
    puts("PASS a refused write keeps its debt: no drained record after it, Shut Down refused");
}

/* Shut Down: committed, detached, stopped; one final record. */
static void stopped(void)
{
    start();
    uint32_t now = fs_now_ms();
    assert(!storage_writeback(&storage, now));
    put("C:/LAST.TXT", "last");
    unsigned mark = wire_mark();
    vfs_table_destroy(&table);
    assert(!storage_shutdown(&storage) && storage.stopped);
    char last[160];
    assert(drained_since(mark, last, sizeof(last)) == 1 && strstr(last, " state=stopped errors=0 "));
    uint32_t size; assert(raw_entry(&media, (const char[11]){'L','A','S','T',' ',' ',' ',' ','T','X','T'}, &size, 0) && size == 4);
    say("[console] after shutdown");
    assert(storage_writeback(&storage, now + 5000) == -FS_EINVAL);
    assert(drained_since(mark, 0, 0) == 1);
    storage_destroy(&storage);
    assert(!blk_request_pool_host_cleanup());
    assert(!fs_host_contig_live);
    puts("PASS Shut Down publishes one final state=stopped record after the last write is on the media");
}

/* Two threads: a program closes a file then writes its line; the storage
 * writer runs its passes. Every drained record, at its publication, covers
 * every line published before it. */
#define FILES 20u
static unsigned lines_published;          /* under wire_lock */
static unsigned checked_records, checked_lines;
static bool program_done;
static void covered(const char *line)
{
    (void)line;
    assert(!debt());
    for (unsigned i = 0; i < lines_published; i++) {
        char name[12]; snprintf(name, sizeof(name), "Q%03u    TMP", i);
        uint32_t size = 0, cluster = 0;
        assert(raw_entry(&media, name, &size, &cluster) && size == 7);
        uint8_t data[512];
        assert(cluster >= 3 && !locked_read(&media.dev, media.data + (uint64_t)(cluster - 2) * media.spc, 1, data));
        char expect[8]; snprintf(expect, sizeof(expect), "pay%04u", i);
        assert(!memcmp(data, expect, 7));
        checked_lines++;
    }
    checked_records++;
}
static void *program(void *arg)
{
    (void)arg;
    for (unsigned i = 0; i < FILES; i++) {
        char path[32], text[8], line[64];
        snprintf(path, sizeof(path), "C:/Q%03u.TMP", i);
        snprintf(text, sizeof(text), "pay%04u", i);
        put(path, text);
        snprintf(line, sizeof(line), "[console] [program] saved %u", i);
        pthread_mutex_lock(&wire_lock);
        lines_published = i + 1;             /* the record is the line below */
        pthread_mutex_unlock(&wire_lock);
        say(line);
        struct timespec pause = {0, 2000000}; nanosleep(&pause, 0);
    }
    __atomic_store_n(&program_done, true, __ATOMIC_RELEASE);
    return 0;
}
static void concurrent(void)
{
    start();
    lines_published = checked_records = checked_lines = 0; program_done = false;
    on_drained = covered;
    pthread_t thread; assert(!pthread_create(&thread, 0, program, 0));
    uint32_t now = fs_now_ms();
    for (unsigned pass = 0; pass < 20000 && !__atomic_load_n(&program_done, __ATOMIC_ACQUIRE); pass++) {
        now += 300;
        (void)storage_writeback(&storage, now);
        struct timespec pause = {0, 500000}; nanosleep(&pause, 0);
    }
    assert(!pthread_join(thread, 0) && program_done);
    /* After the last line, the writer still publishes one covering all files. */
    unsigned mark = wire_mark();
    say("[console] end");
    for (unsigned pass = 1; pass <= 8 && !drained_since(mark, 0, 0); pass++) assert(!storage_writeback(&storage, now + pass * 1100));
    assert(drained_since(mark, 0, 0) == 1 && lines_published == FILES);
    on_drained = 0;
    printf("PASS concurrent program and writer: %u drained records, each checked against every earlier line's file on the media (%u file checks)\n",
           checked_records, checked_lines);
    assert(checked_records >= 2 && checked_lines >= FILES);
    stop();
}

int main(void)
{
    unlink_drained();
    triggers();
    failed_write();
    stopped();
    concurrent();
    fflush(stdout);
    return 0;
}
