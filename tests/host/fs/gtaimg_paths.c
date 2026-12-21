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
 * where it was (the game's handle is overlapped, which keeps no pointer;
 * round 2 checks the synchronous-handle rule, pointer = offset + bytes).
 * It also checks the [win32] file-load-pattern record that tells these
 * apart on a trial machine: in a scan every (offset, size) pair is read
 * once; the retry loop is one pair read again and again; a texture
 * dictionary and a model requested in turn are two pairs read alternately.
 * The fixture's clock only moves when the replay moves it, so an interval
 * ends where the replay says.
 *
 * Round 2 (lead decisions 1, 2 and 4) checks the changed answers on the same
 * production path: a positioned read of at least one byte that starts at or
 * after the end of the file is ERROR_HANDLE_EOF (38) with 0 bytes on either
 * handle kind, a read crossing the end returns its short count and a 0-byte
 * read succeeds (Wine 10.0 ntdll/tests/file.c test_read_write and
 * kernel32/tests/file.c test_overlapped_read, which run on Windows); a
 * handle opened without FILE_FLAG_OVERLAPPED moves its pointer to offset +
 * bytes after a positioned read or write, at end of file too, and an
 * overlapped one does not (Microsoft ReadFile/WriteFile, fastfat
 * read.c/write.c, Wine 10.0 NtReadFile/NtWriteFile); ReadFile without an
 * OVERLAPPED at the end stays TRUE with 0 bytes. The end-of-file reads are
 * counted in the file-load-io record (errors=) and named by a file-fail
 * record, so a trial log shows them. The [win32] file-create record names
 * the files a program creates or truncates in its own folder (TXD.IMG),
 * bounded per process.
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
static char pattern_line[240], io_line[240];
static unsigned pattern_count;
void w32_load_observer(const char *line) {
    CHECK(strlen(line) < sizeof(pattern_line));
    if (!strncmp(line, "[win32] file-load-io ", 21)) snprintf(io_line, sizeof(io_line), "%s", line);
    if (strncmp(line, "[win32] file-load-pattern ", 26)) return;
    snprintf(pattern_line, sizeof(pattern_line), "%s", line);
    pattern_count++;
}
static uint64_t line_field(const char *line, const char *name) {
    char key[32]; snprintf(key, sizeof(key), " %s=", name);
    const char *at = strstr(line, key); CHECK(at);
    return strtoull(at + strlen(key), 0, 10);
}
static uint64_t pattern_field(const char *name) { return line_field(pattern_line, name); }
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
    /* fx-gtamenu2: the trial's 33-sector dictionary crosses the relay
     * boundary. Check every byte on repeats and after advancing. */
    pattern_count = 0;
    for (unsigned i = 0; i < 32; i++) cd_read(h, 6848, 33, "dictionary");
    cd_read(h, 6848 + 33, 1, "after dictionary");
    clock_ms += 4000; (void)position_of(h);
    CHECK(pattern_count == 1 && pattern_field("prev") == 14024704u);
    CHECK(pattern_field("prev_bytes") == 67584u && pattern_field("prev_reads") == 32);
    CHECK(pattern_field("last") == 14024704u + 67584u && pattern_field("last_reads") == 1);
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
/* ---- fx-gtatexconv round 2 ---- */
#define IMG_PATH "C:\\PROGRAMS\\GTAIII\\MODELS\\GTA3.IMG"
#define TXD_PATH "C:\\PROGRAMS\\GTAIII\\MODELS\\TXD.IMG"
static struct ciuki_w32_file_args open_file(const char *path, uint32_t access, uint32_t share, uint32_t disposition,
                                            uint32_t flags) {
    put_path(USER, path);
    struct ciuki_w32_file_args a = {.action = W32_F_OPEN, .path = USER, .access = access, .share = share,
                                    .disposition = disposition, .flags = flags};
    CHECK(!w32_file_call(client_thread, &a));
    return a;
}
/* ReadFile/WriteFile with an OVERLAPPED (kernel32 io(): flags 0x10000 and
 * the offset) or without one (the file pointer). */
static struct ciuki_w32_file_args file_io(uint32_t h, bool write, bool positioned, uint64_t offset, uint32_t bytes) {
    CHECK(bytes <= USER_BYTES);
    if (!write) { memset(got, 0xcc, bytes); CHECK(!ua_write(client->memory, user, got, bytes)); }
    struct ciuki_w32_file_args a = {.action = write ? W32_F_WRITE : W32_F_READ, .handle = h, .buffer = user,
                                    .bytes = bytes, .flags = positioned ? 0x10000u : 0,
                                    .low = (uint32_t)offset, .high = (uint32_t)(offset >> 32)};
    CHECK(!w32_file_call(client_thread, &a));
    return a;
}
static void seek_to(uint32_t h, uint64_t at) {
    struct ciuki_w32_file_args a = {.action = W32_F_SEEK, .handle = h, .low = (uint32_t)at, .high = (uint32_t)(at >> 32)};
    CHECK(!w32_file_call(client_thread, &a) && !a.error && ((uint64_t)a.high << 32 | a.low) == at);
}
/* Lead decision 1: a positioned read at or after the end of the file. */
static void end_of_file(void) {
    fail_reset(); fail_seen = 0; fail_capture = true;
    /* GTA III's handle: FILE_FLAG_NO_BUFFERING|OVERLAPPED|RANDOM_ACCESS. */
    uint32_t h = open_img();
    struct ciuki_w32_file_args a = file_io(h, false, true, img_bytes, SECTOR);          /* exactly at the end */
    CHECK(a.error == 38 && !a.result && position_of(h) == 0);
    a = file_io(h, false, true, img_bytes + 4096u, 117u * SECTOR);                    /* after the end */
    CHECK(a.error == 38 && !a.result && position_of(h) == 0);
    a = file_io(h, false, true, (uint64_t)1 << 32, SECTOR);                          /* OffsetHigh 1 */
    CHECK(a.error == 38 && !a.result && position_of(h) == 0);
    a = file_io(h, false, true, img_bytes - SECTOR, 2u * SECTOR);                     /* crossing: the short count */
    CHECK(!a.error && a.result == SECTOR && first_wrong(img_bytes - SECTOR, SECTOR) == UINT32_MAX);
    a = file_io(h, false, true, img_bytes, 0);                                         /* 0 bytes at the end */
    CHECK(!a.error && !a.result && position_of(h) == 0);
    a = file_io(h, false, true, img_bytes - 117u * SECTOR, 117u * SECTOR);            /* the archive's last file */
    CHECK(!a.error && a.result == 117u * SECTOR && first_wrong(img_bytes - 117u * SECTOR, 117u * SECTOR) == UINT32_MAX);
    /* One file-fail record names the first end-of-file read; the two after
     * it within the fold window are counted, not printed. */
    CHECK(fail_seen == 1 && strstr(fail_lines[0], "api=ReadFile") && strstr(fail_lines[0], " error=38 ") &&
          strstr(fail_lines[0], "path=\"C:\\PROGRAMS\\GTAIII\\MODELS\\GTA3.IMG\""));
    printf("GTAIMG eof %s\n", fail_lines[0]);
    /* The interval record counts them: 6 reads, 3 errors, requested >
     * bytes (the crossing read's short count). The trial's windows had
     * errors=0 and requested == bytes: no read there met the end. */
    struct w32_object *o = w32_lookup(client_thread, h, W32_OBJ_FILE); CHECK(o);
    io_line[0] = 0; w32_file_handle_close(client, o); close_handle(h);
    printf("GTAIMG eof %s\n", io_line);
    CHECK(io_line[0] && line_field(io_line, "reads") == 6 && line_field(io_line, "errors") == 3);
    CHECK(line_field(io_line, "bytes") == 118u * SECTOR && line_field(io_line, "requested") == (1u + 117u + 1u + 2u + 117u) * SECTOR);
    /* A handle opened without FILE_FLAG_OVERLAPPED answers the same, and a
     * ReadFile without an OVERLAPPED at the end stays TRUE with 0 bytes. */
    a = open_file(IMG_PATH, 0x80000000u, 1, 3, 0x80u); CHECK(!a.error && a.result); h = a.result;
    a = file_io(h, false, true, img_bytes, SECTOR);
    CHECK(a.error == 38 && !a.result);
    seek_to(h, img_bytes);
    a = file_io(h, false, false, 0, SECTOR);
    CHECK(!a.error && !a.result && position_of(h) == img_bytes);
    seek_to(h, img_bytes + 4096u);
    a = file_io(h, false, false, 0, 4u);                                               /* the cached path */
    CHECK(!a.error && !a.result && position_of(h) == img_bytes + 4096u);
    a = file_io(h, false, false, 0, 600u * 1024u > USER_BYTES ? USER_BYTES : 600u * 1024u); /* the complete path */
    CHECK(!a.error && !a.result);
    close_handle(h);
    fail_capture = false;
    puts("PASS fx-gtatexconv round 2 end of file: positioned read at/after the end ERROR_HANDLE_EOF with 0 bytes on "
         "both handle kinds, crossing read short, 0-byte read and pointer read at the end TRUE/0, counted and recorded");
}
/* Lead decision 2: the file pointer after a positioned read or write. */
static void positioned_pointer(void) {
    /* Synchronous handle: offset + bytes, also at and after the end. */
    struct ciuki_w32_file_args a = open_file(IMG_PATH, 0x80000000u, 1, 3, 0x80u);
    CHECK(!a.error && a.result); uint32_t h = a.result;
    CHECK(position_of(h) == 0);
    a = file_io(h, false, true, 3u * SECTOR, 5u * SECTOR);
    CHECK(!a.error && a.result == 5u * SECTOR && first_wrong(3u * SECTOR, 5u * SECTOR) == UINT32_MAX);
    CHECK(position_of(h) == 8u * SECTOR);
    a = file_io(h, false, false, 0, SECTOR);                       /* the next read continues there */
    CHECK(!a.error && a.result == SECTOR && first_wrong(8u * SECTOR, SECTOR) == UINT32_MAX && position_of(h) == 9u * SECTOR);
    a = file_io(h, false, true, 1000u * SECTOR, 33u * SECTOR);     /* more than one relay chunk */
    CHECK(!a.error && a.result == 33u * SECTOR && position_of(h) == 1033u * SECTOR);
    a = file_io(h, false, true, img_bytes - SECTOR, 2u * SECTOR);  /* crossing: offset + the short count */
    CHECK(!a.error && a.result == SECTOR && position_of(h) == img_bytes);
    a = file_io(h, false, true, img_bytes + 4096u, SECTOR);         /* after the end: offset + 0 */
    CHECK(a.error == 38 && !a.result && position_of(h) == img_bytes + 4096u);
    a = file_io(h, false, true, 100, 0);                           /* 0 bytes: offset */
    CHECK(!a.error && !a.result && position_of(h) == 100);
    close_handle(h);
    /* GTA III's overlapped handle keeps no pointer. */
    h = open_img();
    seek_to(h, 7u * SECTOR);
    a = file_io(h, false, true, 3u * SECTOR, 5u * SECTOR);
    CHECK(!a.error && a.result == 5u * SECTOR && position_of(h) == 7u * SECTOR);
    close_handle(h);
    /* Writes: the C runtime's synchronous TXD.IMG handle, then an
     * overlapped one. */
    a = open_file(TXD_PATH, 0x40000000u, 3, 2, 0x80u); CHECK((!a.error || a.error == 183) && a.result); h = a.result;
    for (uint32_t b = 0; b < 4096; b++) txd_chunk[b] = (uint8_t)(b * 5u + 1u);
    CHECK(!ua_write(client->memory, user, txd_chunk, 4096));
    a = file_io(h, true, false, 0, 4096); CHECK(!a.error && a.result == 4096 && position_of(h) == 4096);
    a = file_io(h, true, true, 8192, 4096); CHECK(!a.error && a.result == 4096 && position_of(h) == 12288);
    a = file_io(h, true, true, 0, 4096); CHECK(!a.error && a.result == 4096 && position_of(h) == 4096);
    a = file_io(h, true, false, 0, 4096); CHECK(!a.error && a.result == 4096 && position_of(h) == 8192);  /* continues at 4096 */
    close_handle(h);
    a = open_file(TXD_PATH, 0x40000000u, 3, 3, 0x40000080u); CHECK(!a.error && a.result); h = a.result;
    a = file_io(h, true, true, 12288, 4096); CHECK(!a.error && a.result == 4096 && position_of(h) == 0);
    close_handle(h);
    a = open_file(TXD_PATH, 0x80000000u, 3, 3, 0x80u); CHECK(!a.error && a.result); h = a.result;
    a = file_io(h, false, true, 0, 16384); CHECK(!a.error && a.result == 16384 && position_of(h) == 16384);
    CHECK(!ua_read(client->memory, got, user, 16384));
    for (uint32_t b = 0; b < 16384; b++) CHECK(got[b] == (uint8_t)((b % 4096) * 5u + 1u));
    close_handle(h);
    puts("PASS fx-gtatexconv round 2 file pointer: synchronous handle offset + bytes after positioned reads and "
         "writes (end of file, crossing, 0 bytes, relay chunks), overlapped handle unmoved");
}
/* Lead decision 4: the [win32] file-create record. */
static void expect_create(unsigned at, uint32_t h, unsigned disposition, unsigned existed, unsigned creates,
                          const char *path) {
    char want[256];
    snprintf(want, sizeof(want),
             "[win32] file-create pid=%u tid=%u handle=%x disposition=%u existed=%u creates=%u path=\"%s\"",
             client->pid, client_thread->tid, h, disposition, existed, creates, path);
    CHECK(at < fail_seen);
    if (strcmp(fail_lines[at], want)) printf("GTAIMG got  %s\nGTAIMG want %s\n", fail_lines[at], want);
    CHECK(!strcmp(fail_lines[at], want));
}
static uint32_t create_one(const char *path, uint32_t access, unsigned disposition, uint32_t expect_error) {
    struct ciuki_w32_file_args a = open_file(path, access, 3, disposition, 0x80u);
    CHECK(a.error == expect_error);
    if (a.result) close_handle(a.result);
    return a.result;
}
static void create_records(void) {
    struct w32_process *w = client->w32;
    snprintf(w->native_image, sizeof(w->native_image), "%s", "/PROGRAMS/GTAIII/gta3.exe");
    memset(w->create_keys, 0, sizeof(w->create_keys)); memset(w->create_counts, 0, sizeof(w->create_counts));
    w->create_paths = 0; w->create_limited = false;
    CHECK(!path_request(TXD_PATH, W32_F_DELETE));
    fail_reset(); fail_seen = 0; fail_capture = true;
    /* GTA III's fopen("wb"): CREATE_ALWAYS of a missing file. */
    uint32_t h = create_one(TXD_PATH, 0x40000000u, 2, 0);
    CHECK(fail_seen == 1); expect_create(0, h, 2, 0, 1, TXD_PATH);
    /* The same name in another case is the same file: creates=2, existed. */
    h = create_one("c:\\programs\\gtaiii\\models\\txd.img", 0x40000000u, 2, 183);
    CHECK(fail_seen == 2); expect_create(1, h, 2, 1, 2, "C:\\programs\\gtaiii\\models\\txd.img");
    create_one(TXD_PATH, 0x40000000u, 2, 183);                                    /* 3: not recorded */
    CHECK(fail_seen == 2);
    h = create_one(TXD_PATH, 0x40000000u, 2, 183);                                /* 4: recorded */
    CHECK(fail_seen == 3); expect_create(2, h, 2, 1, 4, TXD_PATH);
    /* Opens that create nothing. */
    create_one(TXD_PATH, 0x80000000u, 3, 0);                                      /* OPEN_EXISTING */
    create_one(TXD_PATH, 0x40000000u, 4, 183);                                    /* OPEN_ALWAYS, existing */
    create_one(TXD_PATH, 0x80000000u, 4, 183);                                    /* OPEN_ALWAYS for reading */
    CHECK(fail_seen == 3);
    /* OPEN_ALWAYS of a missing file, then TRUNCATE_EXISTING of it. */
    const char *caps = "C:\\PROGRAMS\\GTAIII\\MODELS\\CAPS.DAT";
    h = create_one(caps, 0x40000000u, 4, 0);
    CHECK(fail_seen == 4); expect_create(3, h, 4, 0, 1, caps);
    h = create_one(caps, 0x40000000u, 5, 0);
    CHECK(fail_seen == 5); expect_create(4, h, 5, 1, 2, caps);
    /* CREATE_NEW; again it fails (ERROR_FILE_EXISTS, a file-fail record). */
    const char *fresh = "C:\\PROGRAMS\\GTAIII\\NEW.DAT";
    h = create_one(fresh, 0xc0000000u, 1, 0);
    CHECK(fail_seen == 6); expect_create(5, h, 1, 0, 1, fresh);
    create_one(fresh, 0xc0000000u, 1, 80);
    CHECK(fail_seen == 7 && strstr(fail_lines[6], "[win32] file-fail ") && strstr(fail_lines[6], " error=80 "));
    /* Outside the program's folder, a device, a failed create: none. */
    create_one("C:\\PROGRAMS\\OUT.DAT", 0x40000000u, 2, 0);
    create_one("C:\\OUT.DAT", 0x40000000u, 2, 0);
    create_one("C:\\PROGRAMS\\GTAIII\\NUL", 0x40000000u, 2, 0);
    CHECK(fail_seen == 7);
    /* A long name keeps its tail within the 256-byte line. */
    char longname[300] = "C:\\PROGRAMS\\GTAIII\\MODELS\\";
    size_t used = strlen(longname);
    memset(longname + used, 'L', 200); memcpy(longname + used + 200, ".DAT", 5);
    h = create_one(longname, 0x40000000u, 2, 0);
    CHECK(fail_seen == 8 && strlen(fail_lines[7]) < 256 && strstr(fail_lines[7], "path=\"...LLLL"));
    CHECK(!strcmp(fail_lines[7] + strlen(fail_lines[7]) - 11, "LLLLLL.DAT\""));
    printf("GTAIMG long %s (%zu bytes)\n", fail_lines[7], strlen(fail_lines[7]));
    /* Paths so far: TXD.IMG, CAPS.DAT, NEW.DAT, the long one. Twelve more
     * fill the 16 slots; the next distinct path gives one limit record,
     * later ones nothing; a recorded path still counts. */
    char name[64];
    for (unsigned i = 0; i < 14; i++) {
        snprintf(name, sizeof(name), "C:\\PROGRAMS\\GTAIII\\F%02u.DAT", i);
        create_one(name, 0x40000000u, 2, 0);
    }
    CHECK(fail_seen == 8 + 12 + 1);
    snprintf(name, sizeof(name), "[win32] file-create-limit pid=%u tid=%u paths=16", client->pid, client_thread->tid);
    CHECK(!strcmp(fail_lines[20], name));
    for (unsigned n = 5; n <= 8; n++) h = create_one(TXD_PATH, 0x40000000u, 2, 183);
    CHECK(fail_seen == 22); expect_create(21, h, 2, 1, 8, TXD_PATH);
    /* A program at a drive root or without an image path has no folder. */
    snprintf(w->native_image, sizeof(w->native_image), "%s", "/gta3.exe");
    create_one("C:\\ROOT.DAT", 0x40000000u, 2, 0);
    w->native_image[0] = 0;
    create_one("C:\\PROGRAMS\\GTAIII\\MODELS\\ZZ.DAT", 0x40000000u, 2, 0);
    CHECK(fail_seen == 22);
    fail_capture = false;
    CHECK(image_folder_holds("/PROGRAMS/GTAIII/gta3.exe", "/programs/gtaiii/models/txd.img"));
    CHECK(!image_folder_holds("/PROGRAMS/GTAIII/gta3.exe", "/PROGRAMS/GTAIII2/X.DAT"));
    CHECK(!image_folder_holds("/PROGRAMS/GTAIII/gta3.exe", "/PROGRAMS/GTAIII/"));
    CHECK(!image_folder_holds("/PROGRAMS/GTAIII/gta3.exe", "/PROGRAMS/GTAIII"));
    CHECK(!image_folder_holds("/mnt/D/SETUP.EXE", "/mnt/D/X.DAT"));
    CHECK(image_folder_holds("/mnt/D/GAME/G.EXE", "/mnt/d/game/save/x.sav"));
    CHECK(!image_folder_holds("gta3.exe", "/gta3.dat"));
    /* Leave the volume as replay() found it. */
    const char *made[] = {caps, fresh, "C:\\PROGRAMS\\OUT.DAT", "C:\\OUT.DAT", longname, "C:\\ROOT.DAT",
                          "C:\\PROGRAMS\\GTAIII\\MODELS\\ZZ.DAT"};
    for (unsigned i = 0; i < sizeof(made) / sizeof(*made); i++) CHECK(!path_request(made[i], W32_F_DELETE));
    for (unsigned i = 0; i < 14; i++) {
        snprintf(name, sizeof(name), "C:\\PROGRAMS\\GTAIII\\F%02u.DAT", i);
        CHECK(!path_request(name, W32_F_DELETE));
    }
    w->native_image[0] = 0;
    puts("PASS fx-gtatexconv round 2 file-create records: create/truncate in the program's folder only, case-blind "
         "path key, repeats at powers of two, 16 paths then one limit record, long path tail, no record outside");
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
    end_of_file();           /* round 2, lead decision 1 */
    positioned_pointer();    /* round 2, lead decision 2 */
    create_records();        /* round 2, lead decision 4 */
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
