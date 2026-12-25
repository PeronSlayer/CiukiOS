/* fx-quiesce2: a test-selector (probe) boot starts storage read-only and
 * without the storage writer (f9-01 storage_start_policy); acc-t23 B10
 * (image d4150b8e) beta-download-small/-chunked then saw no "[storage]
 * writeback drained" record at all: the record is published by the writer's
 * pass, and the browser probe's write gate (storage_enable_write) never
 * started one, so the download's write-behind debt had nobody to write it.
 * This suite boots the production storage path (MBR scan, FAT32 mount, VFS,
 * shared cache) on a sparse virtual disk exactly as a probe boot leaves it,
 * models the kernel's storage-writer task with a host thread (the turns of
 * mount.c storage_timer that are not disk sinks), and checks that opening
 * the gate starts the writer once, which then writes the debt and publishes
 * the record after the probe's last line, as an ordinary boot does.
 * SPDX-License-Identifier: GPL-2.0-only */
#define main budget_fixture_main
#define klog budget_fixture_log
#include "test_mount_budget.c"
#undef klog
#undef main
#include <ciuki/storage.h>
#include <ciuki/kernel.h>
#include <ciuki/boot_buffers.h>
#include <pthread.h>
#include <time.h>
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmacro-redefined"
#include <ciuki/abi.h>
#pragma clang diagnostic pop

struct ciuki_boot_info g_boot;
void klog(const char *fmt, ...) { (void)fmt; }

/* ---- the serial wire (as tests/host/fs/test_writeback_drained.c) ---------- */
#define WIRE_LINES 2048u
static pthread_mutex_t wire_lock = PTHREAD_MUTEX_INITIALIZER;
static char wire[WIRE_LINES][160];
static unsigned wire_count;
static uint64_t wire_accepted;
static void (*on_drained)(void);
uint64_t serial_write_ticket(const char *s, size_t n)
{
    pthread_mutex_lock(&wire_lock);
    assert(wire_count < WIRE_LINES && n && n < sizeof(wire[0]));
    char *line = wire[wire_count];
    memcpy(line, s, n); line[n] = 0;
    if (line[n - 1] == '\n') line[n - 1] = 0;
    if (!strncmp(line, "[storage] writeback drained ", 28) && on_drained) on_drained();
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
static unsigned wire_mark(void) { pthread_mutex_lock(&wire_lock); unsigned n = wire_count; pthread_mutex_unlock(&wire_lock); return n; }
static unsigned drained_since(unsigned from)
{
    pthread_mutex_lock(&wire_lock);
    unsigned found = 0;
    for (unsigned i = from; i < wire_count; i++) found += !strncmp(wire[i], "[storage] writeback drained ", 28);
    pthread_mutex_unlock(&wire_lock);
    return found;
}

/* ---- the disk: one MBR partition at 2048 around the sparse FAT32 model ---- */
static struct media media;
static pthread_mutex_t media_lock = PTHREAD_MUTEX_INITIALIZER;
static int disk_read(struct blkdev *d, uint64_t lba, uint32_t n, void *out)
{
    struct media *m = d->ctx;
    pthread_mutex_lock(&media_lock);
    int e = 0;
    if (lba >= 2048) e = read_blocks(&m->dev, lba - 2048, n, out);
    else {
        assert(n == 1); memset(out, 0, 512);
        if (!lba) {
            uint8_t *b = out; b[446] = 0x80; b[450] = 0x0c;
            fs_wr32(b + 454, 2048); fs_wr32(b + 458, m->total); fs_wr16(b + 510, 0xaa55);
        }
    }
    pthread_mutex_unlock(&media_lock); return e;
}
static int disk_write(struct blkdev *d, uint64_t lba, uint32_t n, const void *buf)
{
    struct media *m = d->ctx; assert(lba >= 2048);
    pthread_mutex_lock(&media_lock); int e = write_blocks(&m->dev, lba - 2048, n, buf); pthread_mutex_unlock(&media_lock);
    return e;
}
static int disk_flush(struct blkdev *d)
{
    struct media *m = d->ctx;
    pthread_mutex_lock(&media_lock); int e = flush_blocks(&m->dev); pthread_mutex_unlock(&media_lock); return e;
}
static struct blkdev disk;
/* The root directory (cluster 2) as written to the media, never the cache. */
static bool raw_entry(const char name[11], uint32_t *size)
{
    uint8_t sector[512];
    for (unsigned s = 0; s < media.spc; s++) {
        pthread_mutex_lock(&media_lock);
        assert(!read_blocks(&media.dev, media.data + s, 1, sector));
        pthread_mutex_unlock(&media_lock);
        for (unsigned slot = 0; slot < 16; slot++) {
            const uint8_t *e = sector + slot * 32;
            if (!e[0]) return false;
            if (e[0] == 0xe5 || e[11] == 0x0f || memcmp(e, name, 11)) continue;
            if (size) *size = fs_rd32(e + 28);
            return true;
        }
    }
    return false;
}

/* ---- the storage writer task (mount.c storage_timer, no disk sinks) ------- */
static pthread_t writer_thread;
static bool writer_live, writer_stop;
static unsigned writer_created, writer_passes;
static int writer_fail;                  /* the next creation fails (task_create_kernel) */
static void *writer_main(void *arg)
{
    struct storage *s = arg;
    while (!__atomic_load_n(&writer_stop, __ATOMIC_ACQUIRE) && !s->stopped) {
        cache_writer_wait(&s->cache, storage_writer_wait_ms(s, fs_now_ms()));
        if (s->stopped) break;
        (void)storage_census_service(s, fs_now_ms());
        if (storage_writeback(s, fs_now_ms()) == -FS_EBUSY) { struct timespec t = {0, 1000000}; nanosleep(&t, 0); }
        __atomic_add_fetch(&writer_passes, 1, __ATOMIC_RELAXED);
    }
    return 0;
}
int storage_host_writer_create(struct storage *s)
{
    writer_created++;
    if (writer_fail) { writer_fail = 0; return -FS_ENOMEM; }
    assert(!writer_live && s->cache.writer_online);
    __atomic_store_n(&writer_stop, false, __ATOMIC_RELEASE);
    assert(!pthread_create(&writer_thread, 0, writer_main, s));
    writer_live = true; return 0;
}
static void writer_join(void)
{
    if (!writer_live) return;
    __atomic_store_n(&writer_stop, true, __ATOMIC_RELEASE);
    cache_writer_kick(&storage_get()->cache);
    assert(!pthread_join(writer_thread, 0));
    writer_live = false;
}

/* ---- a probe boot ---------------------------------------------------------- */
static struct vfs_table table;
static bool table_open;
static struct storage *probe_boot(bool dirty)
{
    /* m.logs: root, SYSTEM, LOGS and a two-cluster BOOT.LOG use clusters 2-6
     * (the C: log directory storage_enable_write opens). */
    init(&media, 1, 8); media.logs = true; media.dirty = dirty;
    media.fsinfo_free = media.clusters - 5;      /* a clean shutdown's FSInfo count */
    disk = media.dev; disk.capacity += 2048; disk.read = disk_read; disk.write = disk_write; disk.flush = disk_flush;
    pthread_mutex_lock(&wire_lock); wire_count = 0; wire_accepted = 0; pthread_mutex_unlock(&wire_lock);
    on_drained = 0; writer_created = writer_passes = 0; writer_fail = 0;
    say("L:CPU signature=00000673");
    say("L:SELECT_SOURCE=fw_cfg");
    struct storage *s = storage_get();
    assert(s && !storage_setup(s, 512 * 1024));
    assert(!storage_add_disk(s, 0, &disk));
    storage_scandisk_policy(s, 0, false);
    /* storage_init with a test selector: storage_start_policy(probe=true)
     * creates no writer task and enables no volume. */
    struct storage_start_policy policy = storage_start_policy(true, false);
    assert(!policy.writer && !policy.enable_write && !policy.bootlog);
    struct storage_volume *v = &s->volumes[2];
    assert(v->present && v->fat.mounted && v->fat.readonly && !s->cache.writer_online);
    say("[selector] probe=browser platform=native");
    return s;
}
static void finish(struct storage *s)
{
    writer_join();
    if (table_open) vfs_table_destroy(&table);
    table_open = false;
    storage_destroy(s);
    assert(!blk_request_pool_host_cleanup());
    assert(!fs_host_contig_live);
}
static bool debt(struct storage *s) { return s->cache.dirty_bytes || s->cache.phase_bytes; }
static void put(const char *path, const char *text)
{
    int h = vfs_open(&table, path, VFS_CREATE | VFS_WRITE, VFS_DENY_NONE, 0); assert(h >= 0);
    size_t copied; assert(!vfs_write(&table, h, text, strlen(text), &copied) && copied == strlen(text));
    assert(!vfs_close(&table, h));
}
static uint32_t elapsed_ms(uint32_t since) { return fs_now_ms() - since; }
static void pause_ms(unsigned ms) { struct timespec t = {ms / 1000, (long)(ms % 1000) * 1000000}; nanosleep(&t, 0); }

static const char download[11] = {'S','M','A','L','L',' ',' ',' ','B','I','N'};
static void download_on_media(void)
{
    /* Checked at publication, under the cache lock. */
    assert(!debt(storage_get()));
    uint32_t size = 0; assert(raw_entry(download, &size) && size == 13);
}

/* 1. B10 beta-download-small: the browser probe opens C:'s gate, NetSurf
 * writes the download, the probe prints its last line; the runner waits
 * for a drained record after that line before the hard quit. */
static void gate_starts_writer(void)
{
    struct storage *s = probe_boot(false);
    struct storage_volume *v = &s->volumes[2];
    assert(!storage_enable_write(s, 2));
    assert(!v->fat.readonly);
    /* Before fx-quiesce2: writer_created == 0, writer_online false; the
     * debt below stayed in the cache and no record was ever published. */
    assert(writer_created == 1 && s->cache.writer_online && writer_live);
    assert(!storage_enable_write(s, 2) && writer_created == 1);     /* idempotent */
    assert(!vfs_table_init(&s->vfs, &table, 2)); table_open = true;
    put("C:/SMALL.BIN", "fixture bytes");
    say("CIUKI_TEST v=1 probe=browser event=DATA case=download status=complete");
    unsigned mark = wire_mark();
    on_drained = download_on_media;
    uint32_t start = fs_now_ms();
    while (!drained_since(mark) && elapsed_ms(start) < 15000) pause_ms(10);
    unsigned waited = elapsed_ms(start);
    assert(drained_since(mark) >= 1);
    on_drained = 0;
    uint32_t size = 0; assert(raw_entry(download, &size) && size == 13 && !debt(s));
    finish(s);
    printf("PASS probe boot write gate starts the storage writer once: the download is written behind and a drained record follows the probe's last line after %u ms (passes=%u)\n",
           waited, writer_passes);
}

/* 2. A large dirty C: opens its gate deferred (fx-diskresize): the writer's
 * census turns finish the integrity proof and make it writable. Without a
 * writer the probe's volume stayed read-only for the whole boot. */
static void deferred_gate(void)
{
    struct storage *s = probe_boot(true);
    struct storage_volume *v = &s->volumes[2];
    assert(v->fat.mount_pending && v->fat.census);
    assert(!storage_enable_write(s, 2));
    assert(writer_created == 1 && s->cache.writer_online);
    uint32_t start = fs_now_ms();
    while ((v->fat.mount_pending || v->fat.readonly) && elapsed_ms(start) < 120000) pause_ms(10);
    assert(!v->fat.mount_pending && !v->fat.readonly && !v->error);
    unsigned waited = elapsed_ms(start);
    say("CIUKI_TEST v=1 probe=browser event=DATA case=gate status=open");
    unsigned mark = wire_mark();
    start = fs_now_ms();
    while (!drained_since(mark) && elapsed_ms(start) < 15000) pause_ms(10);
    assert(drained_since(mark) >= 1);
    finish(s);
    printf("PASS probe boot deferred gate: the writer's census opened the dirty volume in %u ms and the record followed\n", waited);
}

/* 3. The writer cannot be created: the gate publishes nothing (as f9-02's
 * disk lease); nothing is left writable without a writer. */
static void writer_failure(void)
{
    struct storage *s = probe_boot(false);
    struct storage_volume *v = &s->volumes[2];
    writer_fail = 1;
    assert(storage_enable_write(s, 2) == -FS_ENOMEM);
    assert(writer_created == 1 && !s->cache.writer_online && !writer_live && v->fat.readonly && !v->write_requested);
    assert(!storage_enable_write(s, 2) && writer_created == 2 && writer_live && !v->fat.readonly);
    finish(s);
    puts("PASS writer creation failure: the gate stays closed (ENOMEM), a later gate starts it");
}

/* 4. Ordinary boots (writer created by storage_init) and Setup mode
 * (f9-01 D2: no fixed volume becomes writable) are unchanged. */
static void unchanged_modes(void)
{
    struct storage *s = probe_boot(false);
    s->cache.writer_online = true;               /* storage_init's writer (policy.writer) */
    assert(!storage_enable_write(s, 2) && writer_created == 0 && !s->volumes[2].fat.readonly);
    s->cache.writer_online = false;
    finish(s);
    s = probe_boot(false);
    s->setup_mode = true;
    assert(storage_enable_write(s, 2) == -FS_EROFS && writer_created == 0 && !s->cache.writer_online);
    s->setup_mode = false;
    finish(s);
    puts("PASS ordinary boot keeps its one writer; Setup mode refuses the fixed gate and starts none");
}

int main(void)
{
    assert(!storage_reserve());
    gate_starts_writer();
    deferred_gate();
    writer_failure();
    unchanged_modes();
    fflush(stdout);
    return 0;
}
