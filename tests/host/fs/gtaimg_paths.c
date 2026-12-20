/* fx-gtatexconv: GTA III's CdStream reads of MODELS\GTA3.IMG over the
 * production Win32/native/VFS/FAT/cache path (fake block device only).
 *
 * GTA III's streamer (behaviour documented by the open re3 project's
 * CdStream.cpp and Streaming.cpp, read for behaviour only, no code copied)
 * opens the archive once with
 *   CreateFile(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
 *              FILE_FLAG_NO_BUFFERING | FILE_FLAG_OVERLAPPED |
 *              FILE_FLAG_RANDOM_ACCESS | FILE_ATTRIBUTE_READONLY, NULL)
 * after a one-sector probe read at offset 0 on a first handle that it closes
 * again; then a reader thread serves every request with
 *   ReadFile(h, buffer, sectors * 2048, NULL, &overlapped)
 * with OVERLAPPED.Offset = sector * 2048, OffsetHigh 0 and hEvent NULL, and
 * never calls SetFilePointer on the handle. A request is one file (or up to
 * four adjacent files) of the archive, so offsets are 2048-byte multiples and
 * sizes 1 to about 128 sectors. When the game cannot use what it read it
 * requests the same block again (the T23 trial upd14j showed about 880 reads
 * and 210 MB in each 4 s window, requested == bytes, errors=0, seeks=0).
 * During the first-run texture conversion the main thread writes
 * MODELS\TXD.IMG through the C runtime: CreateFile(GENERIC_WRITE,
 * FILE_SHARE_READ | FILE_SHARE_WRITE, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL),
 * 4096-byte buffer flushes and ftell = SetFilePointer(0, FILE_CURRENT).
 *
 * The replay checks, on the production code, that every positioned read
 * returns the bytes at its OVERLAPPED offset (each 512-byte block of the
 * seeded archive carries its own offset, so a block from anywhere else is
 * caught), whatever the order of the offsets (forward, backward, the same
 * block repeated, across clusters at half-cluster alignment, larger than
 * one relay chunk), with the cache warm or evicting, with the TXD.IMG writer
 * interleaved, and that a positioned read leaves the handle's file pointer
 * where it was (Windows keeps no pointer for an overlapped handle; the
 * synchronous-handle rule, pointer = offset + bytes, is not what the kernel
 * does for this flag and the game never reads the pointer).
 * It also checks the [win32] file-load-pattern record that tells these
 * apart on a trial machine: in a scan every (offset, size) pair is read
 * once; the retry loop is one pair read again and again; a texture
 * dictionary and a model requested in turn are two pairs read alternately.
 * The fixture's clock only moves when the replay moves it, so an interval
 * ends where the replay says.
 * SPDX-License-Identifier: GPL-2.0-only */
#define CHAINCACHE_PATHS
#include "../win32/kernel32_files.c"
#define GTA_FLAGS (0x20000000u | 0x40000000u | 0x10000000u | 0x1u) /* NO_BUFFERING|OVERLAPPED|RANDOM_ACCESS|READONLY */
#define SECTOR 2048u
#define USER_BYTES (512u * 1024u)
static uint32_t img_bytes;
static unsigned cluster_bytes;
void fs_read_observer(const struct fs_read_evidence *e) { (void)e; }
void cache_barrier_observer(uint32_t ms, uint64_t bytes, int e) { (void)ms; (void)bytes; (void)e; }
static uint32_t clock_ms = 100000;
uint32_t fs_host_clock_ms(void) { return clock_ms; }
/* The newest [win32] file-load-pattern line and how many were published. */
static char pattern_line[240];
static unsigned pattern_count;
void w32_load_observer(const char *line) {
    CHECK(strlen(line) < sizeof(pattern_line));
    if (strncmp(line, "[win32] file-load-pattern ", 26)) return;
    snprintf(pattern_line, sizeof(pattern_line), "%s", line);
    pattern_count++;
}
static uint64_t pattern_field(const char *name) {
    char key[32]; snprintf(key, sizeof(key), " %s=", name);
    const char *at = strstr(pattern_line, key); CHECK(at);
    return strtoull(at + strlen(key), 0, 10);
}
/* The seeded archive (gtaimg.py writes the same bytes): each 512-byte block
 * k holds k*512 as a little-endian 64-bit number, then a pattern rotated by
 * (k*29) mod 251. No game byte. */
static uint8_t img_byte(uint32_t at) {
    uint32_t k = at / 512u, j = at % 512u;
    if (j < 8) return (uint8_t)(((uint64_t)k * 512u) >> (8u * j));
    uint32_t i = (k * 29u + j) % 251u;
    return (uint8_t)(i * 73u + 11u);
}
static uint8_t got[USER_BYTES];
static uint32_t user;
/* First wrong byte of a read, or UINT32_MAX. */
static uint32_t first_wrong(uint32_t offset, uint32_t bytes) {
    CHECK(!ua_read(client->memory, got, user, bytes));
    for (uint32_t b = 0; b < bytes; b++) if (got[b] != img_byte(offset + b)) return b;
    return UINT32_MAX;
}
static uint64_t position_of(uint32_t h) {
    struct ciuki_w32_file_args a = {.action = W32_F_SEEK, .handle = h, .flags = 1};
    CHECK(!w32_file_call(client_thread, &a) && !a.error);
    return (uint64_t)a.high << 32 | a.low;
}
static unsigned reads, wrong_reads;
/* One CdStream request: ReadFile(h, user, sectors*2048, NULL, &ov) with
 * ov.Offset = sector*2048 (kernel32 io(): flags 0x10000, low/high). */
static void cd_read(uint32_t h, uint32_t sector, uint32_t sectors, const char *what) {
    uint32_t offset = sector * SECTOR, bytes = sectors * SECTOR;
    CHECK(bytes <= USER_BYTES && offset + bytes <= img_bytes);
    memset(got, 0xcc, bytes); CHECK(!ua_write(client->memory, user, got, bytes));
    uint64_t before = position_of(h);
    struct ciuki_w32_file_args a = {.action = W32_F_READ, .handle = h, .buffer = user, .bytes = bytes,
                                    .flags = 0x10000u, .low = offset, .high = 0};
    CHECK(!w32_file_call(client_thread, &a));
    reads++;
    uint32_t bad = !a.error && a.result == bytes ? first_wrong(offset, bytes) : 0;
    if (a.error || a.result != bytes || bad != UINT32_MAX) {
        if (wrong_reads++ < 8)
            printf("GTAIMG wrong %s cluster=%u offset=%u bytes=%u error=%u result=%u first_bad=%u got=%02x want=%02x\n",
                   what, cluster_bytes, offset, bytes, a.error, a.result, bad,
                   bad < bytes ? got[bad] : 0, bad < bytes ? img_byte(offset + bad) : 0);
    }
    CHECK(position_of(h) == before);
}
static uint32_t rng = 0x6a3c0f15u;
static uint32_t next(void) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }
static uint32_t open_img(void) {
    put_path(USER, "C:\\PROGRAMS\\GTAIII\\MODELS\\GTA3.IMG");
    struct ciuki_w32_file_args a = {.action = W32_F_OPEN, .path = USER, .access = 0x80000000u, .share = 1,
                                    .disposition = 3, .flags = GTA_FLAGS};
    CHECK(!w32_file_call(client_thread, &a) && a.result && !a.error);
    return a.result;
}
/* The C runtime's TXD.IMG stream: CREATE_ALWAYS, 4096-byte flushes, ftell. */
static uint32_t txd, txd_bytes;
static uint8_t txd_chunk[4096];
static void txd_flush(void) {
    for (uint32_t b = 0; b < 4096; b++) txd_chunk[b] = (uint8_t)((txd_bytes + b) * 7u + 3u);
    CHECK(!ua_write(client->memory, user + USER_BYTES - 4096, txd_chunk, 4096));
    struct ciuki_w32_file_args a = {.action = W32_F_WRITE, .handle = txd, .buffer = user + USER_BYTES - 4096, .bytes = 4096};
    CHECK(!w32_file_call(client_thread, &a) && !a.error && a.result == 4096);
    txd_bytes += 4096;
    a = (struct ciuki_w32_file_args){.action = W32_F_SEEK, .handle = txd, .flags = 1};
    CHECK(!w32_file_call(client_thread, &a) && !a.error && a.low == txd_bytes && !a.high);
}
static void replay(bool writer) {
    const uint32_t sectors = img_bytes / SECTOR;
    /* CdStreamInit's probe: one sector at 0 on a first handle, then closed. */
    uint32_t probe = open_img();
    cd_read(probe, 0, 1, "probe");
    close_handle(probe);
    uint32_t h = open_img();
    if (writer) {
        put_path(USER, "C:\\PROGRAMS\\GTAIII\\MODELS\\TXD.IMG");
        struct ciuki_w32_file_args a = {.action = W32_F_OPEN, .path = USER, .access = 0x40000000u, .share = 3,
                                        .disposition = 2, .flags = 0x80u};
        CHECK(!w32_file_call(client_thread, &a) && a.result);
        txd = a.result; txd_bytes = 0;
    }
    /* Forward and backward requests of 1..128 sectors at any sector. */
    for (unsigned i = 0; i < 1500; i++) {
        uint32_t n = 1 + next() % 128u, s = next() % (sectors - n);
        cd_read(h, s, n, "random");
        if (writer && i % 3 == 0) txd_flush();
    }
    /* A scan's record, at the handle's close (the fixture's close_handle
     * leaves the production close notification to the caller). */
    struct w32_object *o = w32_lookup(client_thread, h, W32_OBJ_FILE); CHECK(o);
    pattern_count = 0; w32_file_handle_close(client, o); close_handle(h);
    printf("GTAIMG scan %s\n", pattern_line);
    CHECK(pattern_count == 1 && pattern_field("last_reads") == 1 && pattern_field("prev_reads") == 1);
    h = open_img();
    /* The retry loop: the same block again and again (one file of about
     * 117 sectors, the trial's average read), then its neighbours. The
     * interval ends after the 400th read, at the next call on the handle
     * (cd_read's own pointer query). */
    uint32_t s = (sectors / 3) | 1u;
    pattern_count = 0;
    for (unsigned i = 0; i < 400; i++) cd_read(h, s, 117, "repeat");
    CHECK(!pattern_count);
    clock_ms += 4000; (void)position_of(h);
    printf("GTAIMG retry %s\n", pattern_line);
    CHECK(pattern_count == 1 && pattern_field("last") == (uint64_t)s * SECTOR);
    CHECK(pattern_field("last_bytes") == 117u * SECTOR && pattern_field("last_reads") == 400);
    CHECK(!pattern_field("prev") && !pattern_field("prev_bytes") && !pattern_field("prev_reads"));
    /* Two requests in turn (a dictionary of 117 sectors and a model of 9
     * after it): two pairs, each read half the time. */
    pattern_count = 0;
    for (unsigned i = 0; i < 100; i++) cd_read(h, i % 2 ? s + 117 : s, i % 2 ? 9 : 117, "alternate");
    clock_ms += 4000; (void)position_of(h);
    printf("GTAIMG alternate %s\n", pattern_line);
    CHECK(pattern_count == 1 && pattern_field("last") == (uint64_t)(s + 117) * SECTOR);
    CHECK(pattern_field("last_bytes") == 9u * SECTOR && pattern_field("last_reads") == 50);
    CHECK(pattern_field("prev") == (uint64_t)s * SECTOR && pattern_field("prev_bytes") == 117u * SECTOR);
    CHECK(pattern_field("prev_reads") == 50);
    for (unsigned i = 0; i < 64; i++) cd_read(h, s + (i % 2 ? 117 : 0) - (i % 3 ? 0 : 1), 117, "neighbour");
    /* Half-cluster starts that cross cluster boundaries, odd sector counts. */
    for (uint32_t k = 0; k < 64; k++) cd_read(h, k * 2u + 1u, 3u + k % 5u, "half-cluster");
    /* Larger than one relay chunk (BLKDEV_READ_BYTES): 65536 + 2048 and 240 KB. */
    cd_read(h, 5, 33, "chunk+1"); cd_read(h, 1001, 120, "240k"); cd_read(h, sectors - 120, 120, "end");
    if (writer) {
        close_handle(txd);
        /* What the writer stored is what a reader gets back. */
        put_path(USER, "C:\\PROGRAMS\\GTAIII\\MODELS\\TXD.IMG");
        struct ciuki_w32_file_args a = {.action = W32_F_OPEN, .path = USER, .access = 0x80000000u, .share = 1, .disposition = 3};
        CHECK(!w32_file_call(client_thread, &a) && a.result && !a.error);
        uint32_t back = a.result;
        for (uint32_t at = 0; at < txd_bytes; at += 4096) {
            a = (struct ciuki_w32_file_args){.action = W32_F_READ, .handle = back, .buffer = user, .bytes = 4096};
            CHECK(!w32_file_call(client_thread, &a) && !a.error && a.result == 4096);
            CHECK(!ua_read(client->memory, got, user, 4096));
            for (uint32_t b = 0; b < 4096; b++) CHECK(got[b] == (uint8_t)((at + b) * 7u + 3u));
        }
        close_handle(back);
    }
    close_handle(h);
}
int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    CHECK(argc == 5);
    img_bytes = (uint32_t)strtoul(argv[2], 0, 10);
    cluster_bytes = (unsigned)strtoul(argv[3], 0, 10);
    uint32_t cache_mb = (uint32_t)strtoul(argv[4], 0, 10);
    CHECK(img_bytes && img_bytes % SECTOR == 0 && cache_mb);
    ram = calloc(HOST_PAGES, PAGE_SIZE); CHECK(ram); controller.state = T_RUNNING; g_current = &controller; proc_init();
    CHECK(!fake_open(&disk[0], argv[1])); CHECK(!cache_init(&cache, cache_mb * 1024u * 1024u)); vfs_init(&vfs);
    CHECK(!fat_mount(&volumes[0], &cache, &disk[0].dev, 0, disk[0].dev.capacity, true));
    CHECK(volumes[0].spc * 512u == cluster_bytes);
    CHECK(!vfs_attach(&vfs, 2, &volumes[0]) && !files_attach(&vfs, &space));
    client_thread = make_process(proc_supervisor(), &client); g_current = client_thread->task; g_current->state = T_RUNNING;
    static struct w32_process state; client->w32 = &state;
    client->cwd = space->root; px_retain(client->cwd); client->cwd_retain = px_retain; client->cwd_release = px_release;
    struct ciuki_mmap_args map = {.size = sizeof(map), .length = USER_BYTES, .prot = PROT_READ | PROT_WRITE, .flags = MAP_PRIVATE | MAP_ANONYMOUS, .fd = -1};
    user = (uint32_t)ua_mmap(client->memory, &map); CHECK((int32_t)user > 0);
    replay(false);           /* cold, then warm or evicting */
    replay(true);            /* the conversion's writer interleaved */
    printf("GTAIMG cluster=%u cache_mb=%u img_bytes=%u reads=%u wrong=%u\n", cluster_bytes, cache_mb, img_bytes, reads, wrong_reads);
    CHECK(!wrong_reads);
    CHECK(!ua_munmap(client->memory, user, USER_BYTES));
    client->w32 = 0; CHECK(!core_allocations); all_closed(); stop_collect(client);
    CHECK(!vfs_detach(&vfs, 2)); vfs_destroy(&vfs); cache_destroy(&cache); fake_close(&disk[0]);
    CHECK(!pages_used); free(ram);
    printf("PASS fx-gtatexconv CdStream replay cluster=%u cache_mb=%u: positioned reads exact at every offset, pointer unmoved, writer interleaved\n",
           cluster_bytes, cache_mb);
    return 0;
}
