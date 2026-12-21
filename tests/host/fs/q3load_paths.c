/* fx-q3load: Quake III's pk3 directory scan over the production
 * Win32/native/VFS/FAT/cache path. unzip.c reads every central-directory
 * record of a pk3 through a C stream: fseek(SEEK_SET) then fread, and MSVCRT
 * shrinks the buffer of a seeked read-only stream to _SMALL_BUFSIZ, so each
 * record is one SetFilePointer and one 512-byte ReadFile at an offset a few
 * tens of bytes after the previous one (trial upd13f: 13,216 ReadFile and
 * 13,210 SetFilePointer in one 4 s window, all served from the cache, at
 * about 95 us per call; a 479 MB pak0.pk3 took 4.2-4.5 s per scan).
 *
 * The replay scans a seeded "central directory" (no game bytes) at the end
 * of a large file, several passes, as FS_Restart does on every map load.
 * Counted per call on the production code (host times are printed, not
 * gated: they are libc times on a shared workstation):
 *   - namespace: holds of the VFS namespace lock. The complete relay takes
 *     it 3 times for a seek and 4 for a read; the cached path once;
 *   - locks: every filesystem lock acquisition (the trial's
 *     file-cost-window-work locks=, 10.5 per call there): at most 2 for a
 *     seek (namespace, identity liveness) and 4 for a 512-byte read
 *     (namespace, identity, one cache_peek per sector);
 *   - scopes: fs_request_current calls (file-cost-window-work scopes=, 30 per
 *     call there), each an IF-clear section in the kernel before fx-q3load;
 *   - no relay or names allocation served by a contiguous PMM run, no
 *     device read, no durable barrier, exact bytes.
 * --baseline runs the complete relay only (w32_cached_handle_off) and prints
 * the same counters without the bounds: they fail there.
 * The cached path must hand over to the complete path, with the same
 * result, on a cache miss (the cold first pass, a read that begins in cold
 * sectors), above its size limit (MSVCRT's 4096-byte buffer), while a relay
 * turn is in flight on the description, under another
 * handle's byte-range lock and at the end of the file; a write through
 * another handle is visible to the next cached read; a handle without
 * GENERIC_READ is refused.
 * SPDX-License-Identifier: GPL-2.0-only */
#define CHAINCACHE_PATHS
#include "../win32/kernel32_files.c"
#include <time.h>
#define PAK_BYTES (24u * 1024u * 1024u)
#define DIRECTORY_BYTES (320u * 1024u)
#define PASSES 4u
static uint32_t barriers;
void fs_read_observer(const struct fs_read_evidence *e) { (void)e; }
void cache_barrier_observer(uint32_t ms, uint64_t bytes, int e) { (void)ms; (void)bytes; (void)e; barriers++; }
/* Host counters of what the trial's file-cost-window-work records count in the
 * kernel: filesystem lock acquisitions (locks=) and request-scope lookups (scopes=). */
extern unsigned fs_host_request_lookups;
static unsigned lock_takes, namespace_takes, cache_takes;
void __real_fs_lock_acquired(fs_lock *);
void __wrap_fs_lock_acquired(fs_lock *lock) {
    lock_takes++; namespace_takes += lock == &vfs.lock; cache_takes += lock == &cache.lock;
    __real_fs_lock_acquired(lock);
}
static uint64_t now_ns(void) { struct timespec t; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t); return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec; }
static uint8_t pak_byte(uint32_t at) { return (uint8_t)(at * 13u + (at >> 8) * 7u + (at >> 16)); }
struct cost { uint64_t calls, ns, locks, namespace_locks, cache_locks, scopes, runs; uint32_t max_locks, max_namespace, max_scopes, max_runs; };
static struct cost seeks, reads;
static uint8_t chunk[65536];
static struct ciuki_w32_file_args timed(struct cost *c, struct ciuki_w32_file_args a) {
    uint32_t runs = w32_contiguous_runs, locks0 = lock_takes, scopes0 = fs_host_request_lookups;
    uint32_t namespace0 = namespace_takes, cache0 = cache_takes; uint64_t start = now_ns();
    CHECK(!w32_file_call(client_thread, &a));
    c->ns += now_ns() - start;
    uint32_t call_locks = lock_takes - locks0, call_scopes = fs_host_request_lookups - scopes0, call_namespace = namespace_takes - namespace0;
    c->calls++; c->locks += call_locks; c->scopes += call_scopes; c->namespace_locks += call_namespace;
    c->cache_locks += cache_takes - cache0;
    runs = w32_contiguous_runs - runs; c->runs += runs;
    if (call_locks > c->max_locks) c->max_locks = call_locks;
    if (call_namespace > c->max_namespace) c->max_namespace = call_namespace;
    if (call_scopes > c->max_scopes) c->max_scopes = call_scopes;
    if (runs > c->max_runs) c->max_runs = runs;
    return a;
}
/* One pass: a record every 46 + name bytes, each a seek and a 512-byte read. */
static void scan(uint32_t user, uint32_t pak, bool check) {
    uint32_t at = PAK_BYTES - DIRECTORY_BYTES, entry = 0;
    while (at + 512u <= PAK_BYTES) {
        struct ciuki_w32_file_args a = timed(&seeks, (struct ciuki_w32_file_args){.action = W32_F_SEEK, .handle = pak, .low = at});
        CHECK(!a.error && a.low == at && !a.high);
        a = timed(&reads, (struct ciuki_w32_file_args){.action = W32_F_READ, .handle = pak, .buffer = user, .bytes = 512});
        CHECK(!a.error && a.result == 512);
        if (check) {
            CHECK(!ua_read(client->memory, chunk, user, 512));
            for (uint32_t b = 0; b < 512; b++) CHECK(chunk[b] == pak_byte(at + b));
        }
        at += 46u + 12u + (entry++ * 7u) % 40u;
    }
}
static void line(const char *name, const struct cost *c) {
    double n = c->calls ? (double)c->calls : 1;
    printf("Q3LOAD call=%s calls=%llu cpu_us=%.2f locks=%.2f max_locks=%u namespace=%.2f max_namespace=%u cache=%.2f "
           "scopes=%.2f max_scopes=%u contiguous_runs=%llu\n",
           name, (unsigned long long)c->calls, (double)c->ns / n / 1000, (double)c->locks / n, c->max_locks,
           (double)c->namespace_locks / n, c->max_namespace, (double)c->cache_locks / n,
           (double)c->scopes / n, c->max_scopes, (unsigned long long)c->runs);
}
static struct file_description *description_of(uint32_t h) { return handles[h / 4]->u.file.description; }
static void level_pairs(uint32_t user, uint32_t pak, struct cost *seek, struct cost *read) {
    for (unsigned i = 0; i < 8192; i++) {
        uint32_t at = PAK_BYTES - DIRECTORY_BYTES + (i * 37u % 319u) * 1024;
        struct ciuki_w32_file_args a = timed(seek, (struct ciuki_w32_file_args){.action=W32_F_SEEK,.handle=pak,.low=at});
        CHECK(!a.error && a.low == at && !a.high);
        a = timed(read, (struct ciuki_w32_file_args){.action=W32_F_READ,.handle=pak,.buffer=user,.bytes=1024});
        CHECK(!a.error && a.result == 1024 && !ua_read(client->memory, chunk, user, 1024));
        for (unsigned j = 0; j < 1024; j++) CHECK(chunk[j] == pak_byte(at + j));
    }
}

/* fx-hlperf4. Reuse the warmed end of the FAT32 fixture. Include both the
 * Win32 close hook and the description's last release in the close cost. */
static void level_load(uint32_t user, uint32_t pak, bool baseline) {
    struct cost seek = {0}, read = {0}, open = {0}, first = {0}, miss = {0}, write = {0}, del = {0};
    uint64_t close_ns = 0;
    unsigned device = disk[0].read_calls, flushes = disk[0].flush_calls;
    unsigned old_cr3 = host_cr3, before = invlpgs;
    host_cr3 = client->memory->as.pd_phys; /* count invalidations of a hot destination */
    level_pairs(user, pak, &seek, &read);
    CHECK(invlpgs == before);
    printf("HL resident 8192 pairs plus validation reads invlpg=%u\n", invlpgs - before);
    CHECK(!ua_mprotect(client->memory, user, PAGE_SIZE, PROT_READ) && invlpgs > before);
    before = invlpgs;
    CHECK(!ua_mprotect(client->memory, user, PAGE_SIZE, PROT_READ | PROT_WRITE) && invlpgs > before);
    host_cr3 = old_cr3;
    line("HL-Seek", &seek); line("HL-Read1024", &read);
    CHECK(device == disk[0].read_calls && flushes == disk[0].flush_calls && !read.runs && !seek.runs);
    if (!baseline) {
        CHECK(read.max_namespace == 1 && seek.max_namespace == 1);
        CHECK(read.max_locks <= 3 && read.cache_locks == read.calls && seek.max_locks <= 2);
    }
    /* The trial also trains read-ahead on the description. Keep this
     * independent of the fixed-cache legacy replay and its lock bounds. */
    CHECK(!cache_adaptive_enable(&cache, 131072));
    seek = (struct cost){0}; read = (struct cost){0};
    level_pairs(user, pak, &seek, &read);
    line("HL-AdaptiveSeek", &seek); line("HL-AdaptiveRead1024", &read);
    CHECK(device == disk[0].read_calls && flushes == disk[0].flush_calls && !cache.demand_active);
    CHECK(!read.runs && !seek.runs);
    if (!baseline) CHECK(read.max_locks <= 3 && read.cache_locks == read.calls && seek.max_locks <= 3);
    struct cache_stream *stream = &description_of(pak)->lock_description.stream;
    CHECK(stream->cache == &cache && stream->sequential == 1 && !stream->pending);
    /* Two consecutive cached pieces still train the adaptive window. */
    struct ciuki_w32_file_args next = {.action=W32_F_READ,.handle=pak,.buffer=user,.bytes=1024};
    CHECK(!w32_file_call(client_thread, &next) && !next.error && next.result == 1024);
    CHECK(stream->sequential == 2 && stream->window_bytes && !cache.demand_active);
    cache_stream_close(stream);
    cache.adaptive = false;
    put_path(USER, "C:\\BASEQ3\\PAK0.PK3");
    put_path(USER + 512, "C:\\BASEQ3\\MISSING.WAD");
    for (unsigned i = 0; i < 256; i++) {
        struct ciuki_w32_file_args a = timed(&open, (struct ciuki_w32_file_args){.action=W32_F_OPEN,
            .path=USER,.access=0x80000000u,.share=3,.disposition=3});
        CHECK(!a.error && a.result);
        uint64_t start = now_ns();
        w32_file_handle_close(client, handles[a.result / 4]);
        close_handle(a.result); close_ns += now_ns() - start;
        a = timed(&first, (struct ciuki_w32_file_args){.action=W32_F_FIRST,.path=USER,
            .buffer=user,.bytes=sizeof(struct ciuki_w32_file_info)});
        CHECK(!a.error && a.result);
        close_handle(a.result);
        a = timed(&miss, (struct ciuki_w32_file_args){.action=W32_F_FIRST,.path=USER+512,
            .buffer=user,.bytes=sizeof(struct ciuki_w32_file_info)});
        CHECK(a.error == 2 && !a.result);
    }
    line("HL-Open", &open); line("HL-First", &first); line("HL-FirstMiss", &miss);
    CHECK(!open.runs && first.runs == 1 && !miss.runs);
    CHECK(first.locks < first.calls * 5 && miss.locks < miss.calls * 5);
    printf("Q3LOAD call=HL-Close calls=256 cpu_us=%.3f\n", (double)close_ns / 256000);
    put_path(USER, "C:\\BASEQ3\\SAVE.TMP");
    for (unsigned i = 0; i < 16; i++) {
        struct ciuki_w32_file_args a = {.action=W32_F_OPEN,.path=USER,.access=0x40000000u,.share=3,.disposition=1};
        CHECK(!w32_file_call(client_thread, &a) && !a.error && a.result);
        uint32_t h = a.result;
        a = timed(&write, (struct ciuki_w32_file_args){.action=W32_F_WRITE,.handle=h,.buffer=user,.bytes=1024});
        CHECK(!a.error && a.result == 1024);
        w32_file_handle_close(client, handles[h / 4]); close_handle(h);
        a = timed(&del, (struct ciuki_w32_file_args){.action=W32_F_DELETE,.path=USER});
        CHECK(!a.error);
    }
    /* Probe both directions of invalidation outside the timed sequence. */
    for (unsigned i = 0; i < 2; i++) {
        struct ciuki_w32_file_args probe = {.action=W32_F_FIRST,.path=USER,
            .buffer=user,.bytes=sizeof(struct ciuki_w32_file_info)}, find = probe;
        CHECK(!w32_file_call(client_thread, &find) && find.error == 2);
        struct ciuki_w32_file_args a = {.action=W32_F_OPEN,.path=USER,.access=0x40000000u,.share=3,.disposition=1};
        CHECK(!w32_file_call(client_thread, &a) && !a.error && a.result);
        close_handle(a.result);
        find = probe;
        CHECK(!w32_file_call(client_thread, &find) && !find.error && find.result);
        uint32_t search = find.result;
        find = (struct ciuki_w32_file_args){.action=W32_F_NEXT,.handle=search,
            .buffer=user,.bytes=sizeof(struct ciuki_w32_file_info)};
        CHECK(!w32_file_call(client_thread, &find) && find.error == 18);
        close_handle(search);
        a = (struct ciuki_w32_file_args){.action=W32_F_DELETE,.path=USER};
        CHECK(!w32_file_call(client_thread, &a) && !a.error);
    }
    CHECK(!del.runs && !write.runs);
    line("HL-Write1024", &write); line("HL-Delete", &del);
    put_path(USER, "C:\\BASEQ3\\PAK0.PK3");
}
static void *relay_turn_ends(void *arg) {
    struct file_description *d = arg;
    struct timespec delay = {0, 30000000}; nanosleep(&delay, 0);
    vfs_lock(&vfs, 0); d->win32_relay_active = false; fs_event_wake(&vfs.volume_changed); vfs_unlock(&vfs);
    return 0;
}
static void seek_to(uint32_t h, uint32_t at) {
    struct ciuki_w32_file_args a = {.action = W32_F_SEEK, .handle = h, .low = at};
    CHECK(!w32_file_call(client_thread, &a) && !a.error && a.low == at);
}
static void edges(uint32_t user, uint32_t pak, bool baseline) {
    const uint32_t base = PAK_BYTES - DIRECTORY_BYTES;
    struct ciuki_w32_file_args a;
    /* The largest cached read (one heap relay piece), sequential and unaligned. */
    struct cost large = {0};
    seek_to(pak, base + 100u);
    for (unsigned i = 0; i < 16; i++) {
        a = timed(&large, (struct ciuki_w32_file_args){.action = W32_F_READ, .handle = pak, .buffer = user, .bytes = KHEAP_MAX_REQUEST});
        CHECK(!a.error && a.result == KHEAP_MAX_REQUEST && !ua_read(client->memory, chunk, user, KHEAP_MAX_REQUEST));
        for (uint32_t b = 0; b < KHEAP_MAX_REQUEST; b++) CHECK(chunk[b] == pak_byte(base + 100u + i * KHEAP_MAX_REQUEST + b));
    }
    line("ReadFile(2040)", &large);
    CHECK(!large.runs && (baseline || large.max_namespace == 1));
    /* MSVCRT's 4096-byte stream buffer: above the cached limit, the complete relay as before. */
    struct cost big = {0};
    seek_to(pak, base + 4096u);
    for (unsigned i = 0; i < 16; i++) {
        a = timed(&big, (struct ciuki_w32_file_args){.action = W32_F_READ, .handle = pak, .buffer = user, .bytes = 4096});
        CHECK(!a.error && a.result == 4096 && !ua_read(client->memory, chunk, user, 4096));
        for (uint32_t b = 0; b < 4096; b++) CHECK(chunk[b] == pak_byte(base + 4096u + i * 4096u + b));
    }
    line("ReadFile(4096)", &big);
    CHECK(big.max_namespace == 4);
    /* A read that begins in sectors never read: nothing is consumed, the complete path reads it all. */
    const uint32_t edge = base - 1024u; /* the directory scan warmed [base, end) only */
    unsigned device = disk[0].read_calls;
    seek_to(pak, edge);
    a = (struct ciuki_w32_file_args){.action = W32_F_READ, .handle = pak, .buffer = user, .bytes = 2000};
    CHECK(!w32_file_call(client_thread, &a) && !a.error && a.result == 2000 && !ua_read(client->memory, chunk, user, 2000));
    for (uint32_t b = 0; b < 2000; b++) CHECK(chunk[b] == pak_byte(edge + b));
    CHECK(disk[0].read_calls > device);
    a = (struct ciuki_w32_file_args){.action = W32_F_SEEK, .handle = pak, .flags = 1};
    CHECK(!w32_file_call(client_thread, &a) && !a.error && a.low == edge + 2000u);
    /* End of file: a short count, then zero, no error. */
    seek_to(pak, PAK_BYTES - 100u);
    a = (struct ciuki_w32_file_args){.action = W32_F_READ, .handle = pak, .buffer = user, .bytes = 512};
    CHECK(!w32_file_call(client_thread, &a) && !a.error && a.result == 100 && !ua_read(client->memory, chunk, user, 100));
    for (uint32_t b = 0; b < 100; b++) CHECK(chunk[b] == pak_byte(PAK_BYTES - 100u + b));
    a = (struct ciuki_w32_file_args){.action = W32_F_READ, .handle = pak, .buffer = user, .bytes = 512};
    CHECK(!w32_file_call(client_thread, &a) && !a.error && !a.result);
    /* A relay turn in flight on the description (a duplicated handle's call
     * in another thread): the call waits for it on the complete path. */
    struct file_description *d = description_of(pak);
    seek_to(pak, base);
    vfs_lock(&vfs, 0); d->win32_relay_active = true; vfs_unlock(&vfs);
    pthread_t other; CHECK(!pthread_create(&other, 0, relay_turn_ends, d));
    struct cost waited = {0};
    a = timed(&waited, (struct ciuki_w32_file_args){.action = W32_F_READ, .handle = pak, .buffer = user, .bytes = 512});
    CHECK(!pthread_join(other, 0));
    CHECK(!a.error && a.result == 512 && !ua_read(client->memory, chunk, user, 512) && waited.max_namespace > 1);
    for (uint32_t b = 0; b < 512; b++) CHECK(chunk[b] == pak_byte(base + b));
    CHECK(!d->win32_relay_active);
    /* Another handle's exclusive byte-range lock: ERROR_LOCK_VIOLATION, the pointer unmoved. */
    put_path(USER, "C:\\BASEQ3\\PAK0.PK3");
    a = (struct ciuki_w32_file_args){.action = W32_F_OPEN, .path = USER, .access = 0xc0000000u, .share = 3, .disposition = 3};
    CHECK(!w32_file_call(client_thread, &a) && a.result && !a.error);
    uint32_t writer = a.result;
    CHECK(!lock_request(writer, W32_F_LOCK, base + 256u, 16, 3));
    seek_to(pak, base);
    a = (struct ciuki_w32_file_args){.action = W32_F_READ, .handle = pak, .buffer = user, .bytes = 512};
    CHECK(!w32_file_call(client_thread, &a) && a.error == 33);
    a = (struct ciuki_w32_file_args){.action = W32_F_SEEK, .handle = pak, .flags = 1};
    CHECK(!w32_file_call(client_thread, &a) && !a.error && a.low == base);
    CHECK(!lock_request(writer, W32_F_UNLOCK, base + 256u, 16, 0));
    /* A write through the other handle is what the next cached read returns. */
    memset(chunk, 0xa5, 512); CHECK(!ua_write(client->memory, user, chunk, 512));
    seek_to(writer, base + 512u);
    a = (struct ciuki_w32_file_args){.action = W32_F_WRITE, .handle = writer, .buffer = user, .bytes = 512};
    CHECK(!w32_file_call(client_thread, &a) && !a.error && a.result == 512);
    memset(chunk, 0, 1536); CHECK(!ua_write(client->memory, user, chunk, 1536));
    seek_to(pak, base);
    a = (struct ciuki_w32_file_args){.action = W32_F_READ, .handle = pak, .buffer = user, .bytes = 1536};
    CHECK(!w32_file_call(client_thread, &a) && !a.error && a.result == 1536 && !ua_read(client->memory, chunk, user, 1536));
    for (uint32_t b = 0; b < 1536; b++) CHECK(chunk[b] == (b >= 512 && b < 1024 ? 0xa5 : pak_byte(base + b)));
    /* ReadFile needs GENERIC_READ on the handle. */
    close_handle(writer);
    put_path(USER, "C:\\BASEQ3\\PAK0.PK3");
    a = (struct ciuki_w32_file_args){.action = W32_F_OPEN, .path = USER, .access = 0x40000000u, .share = 3, .disposition = 3};
    CHECK(!w32_file_call(client_thread, &a) && a.result && !a.error);
    writer = a.result;
    a = (struct ciuki_w32_file_args){.action = W32_F_READ, .handle = writer, .buffer = user, .bytes = 512};
    CHECK(!w32_file_call(client_thread, &a) && a.error == 5);
    close_handle(writer);
    puts("Q3LOAD edges: 2040- and 4096-byte reads, cold read, end of file, relay turn in flight, byte-range lock, "
         "write visibility, access check");
}
int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    bool baseline = argc == 3 && !strcmp(argv[2], "--baseline");
    CHECK(argc == 2 || baseline);
    w32_cached_handle_off = baseline;
    ram = calloc(HOST_PAGES, PAGE_SIZE); CHECK(ram); controller.state = T_RUNNING; g_current = &controller; proc_init();
    CHECK(!fake_open(&disk[0], argv[1])); CHECK(!cache_init(&cache, 32u * 1024u * 1024u)); vfs_init(&vfs);
    CHECK(!fat_mount(&volumes[0], &cache, &disk[0].dev, 0, disk[0].dev.capacity, true) && volumes[0].spc == 8);
    CHECK(!vfs_attach(&vfs, 2, &volumes[0]) && !files_attach(&vfs, &space));
    client_thread = make_process(proc_supervisor(), &client); g_current = client_thread->task; g_current->state = T_RUNNING;
    static struct w32_process state; client->w32 = &state; state.owner = client;
    client->cwd = space->root; px_retain(client->cwd); client->cwd_retain = px_retain; client->cwd_release = px_release;
    struct ciuki_mmap_args map = {.size = sizeof(map), .length = 131072, .prot = PROT_READ | PROT_WRITE, .flags = MAP_PRIVATE | MAP_ANONYMOUS, .fd = -1};
    uint32_t user = (uint32_t)ua_mmap(client->memory, &map); CHECK((int32_t)user > 0);
    put_path(USER, "C:\\BASEQ3\\PAK0.PK3");
    struct ciuki_w32_file_args a = {.action = W32_F_OPEN, .path = USER, .access = 0x80000000u, .share = 3, .disposition = 3};
    CHECK(!w32_file_call(client_thread, &a) && a.result && !a.error);
    uint32_t pak = a.result;
    unsigned cold = disk[0].read_calls;
    scan(user, pak, true);                       /* cold: the complete path fills the cache, every byte checked */
    CHECK(disk[0].read_calls > cold);
    unsigned device_reads = disk[0].read_calls, flushes = disk[0].flush_calls;
    memset(&seeks, 0, sizeof(seeks)); memset(&reads, 0, sizeof(reads)); barriers = 0;
    for (unsigned pass = 0; pass < PASSES; pass++) scan(user, pak, pass == 0);
    line("SetFilePointer", &seeks); line("ReadFile(512)", &reads);
    CHECK(disk[0].read_calls == device_reads && disk[0].flush_calls == flushes && !barriers);
    CHECK(!seeks.runs && !reads.runs);
    if (!baseline) {
        CHECK(seeks.max_namespace == 1 && reads.max_namespace == 1);
        CHECK(seeks.max_locks <= 2 && reads.max_locks <= 4);
        CHECK(seeks.max_scopes <= 6 && reads.max_scopes <= 13);
    }
    level_load(user, pak, baseline);
    edges(user, pak, baseline);
    close_handle(pak);
    CHECK(!ua_munmap(client->memory, user, 131072));
    w32_file_load_exit(client); client->w32 = 0; CHECK(!core_allocations); all_closed(); stop_collect(client);
    CHECK(!vfs_detach(&vfs, 2)); vfs_destroy(&vfs); cache_destroy(&cache); fake_close(&disk[0]);
    CHECK(!pages_used); free(ram);
    puts(baseline ? "DONE fx-q3load baseline (complete relay only, no bounds)" :
         "PASS fx-q3load cached pk3 directory scan: one namespace hold per call, no device read, exact bytes, complete path on every edge");
    return 0;
}
