/* fx-q3kernel: the kernel side of the Quake III (VISE) installer's file calls
 * over the production Win32/native/VFS/FAT/cache path. Per installed file
 * VISE makes CreateDirectory calls on existing folders, a
 * GetFileAttributes probe, sequential ReadFile calls of the setup archive
 * (about 2.6 KB each; acc-t23 5820ad31 shows 11-12 cache lookups and 0.6-0.8
 * FAT links per call in the gaps) with SetFilePointer, then CreateFile
 * (CREATE_ALWAYS), one WriteFile of the whole file (one 19-33 KB data
 * barrier per file in the run), FlushFileBuffers, SetFileTime, CloseHandle
 * and SetFileAttributes.
 *
 * Measured per call kind: the cost probe's phases (the call's whole kernel
 * interval, us on this host), cache lookups, durable barriers, and the
 * allocations the kernel serves with a contiguous PMM run (w32_alloc above
 * KHEAP_MAX_REQUEST). Under TCG such a run cost 433-724 us before
 * fx-q3kernel (write-cost-us setup= and relay= on beta-img7..11), the most
 * of a small call. Bounds:
 *   - a call on a handle that moves at most KHEAP_MAX_REQUEST bytes needs no
 *     contiguous run; a larger ReadFile or WriteFile one (its relay); a call
 *     on a path one (its names buffer). Before fx-q3kernel every call also
 *     took the names buffer: these bounds fail on that code;
 *   - reads, seeks, attribute probes and CreateDirectory of an existing
 *     folder publish no durable barrier, FlushFileBuffers on a clean file
 *     one (its commit, nothing dirty); WriteFile, SetFileTime,
 *     SetFileAttributes and CreateFile keep their C2 barrier sets;
 *   - a 2.6 KB read costs at most two lookups per sector it touches plus a
 *     FAT sector pair.
 * Every installed file is read back and compared.
 * SPDX-License-Identifier: GPL-2.0-only */
#define CHAINCACHE_PATHS
#include "../win32/kernel32_files.c"
#include <time.h>
#include <sched.h>
#define ARCHIVE_BYTES (6u * 1024u * 1024u)
#define FILES 48u
#define READ_BYTES 2600u
static uint32_t barriers;
void fs_read_observer(const struct fs_read_evidence *e) { (void)e; }
void cache_barrier_observer(uint32_t ms, uint64_t bytes, int e) { (void)ms; (void)bytes; (void)e; barriers++; }
/* The per-call cost record (w32_cost_publish, every call on the host). */
static uint64_t phase_us[COST_PHASES];
static uint32_t call_lookups, call_tx;
/* fs_page_alloc: a zeroed page per call (transaction images, lookups). */
void *__real_fs_page_alloc(void);
static uint32_t fs_pages;
void *__wrap_fs_page_alloc(void) { fs_pages++; return __real_fs_page_alloc(); }
static const char *const phase_names[COST_PHASES] = {"other", "setup", "relay", "pin", "copy", "admit", "sync", "turn",
    "tx", "scan", "data", "publish", "barrier", "meta", "post", "guard"};
static uint32_t field(const char *line, const char *name) {
    char key[32]; snprintf(key, sizeof(key), " %s=", name);
    const char *at = strstr(line, key); CHECK(at);
    return (uint32_t)strtoul(at + strlen(key), 0, 10);
}
void w32_cost_observer(const char *line) {
    CHECK(strlen(line) < 240);
    bool us = strstr(line, "-cost-us ") != 0, fat = strstr(line, "-cost-us-fat ") != 0;
    for (unsigned i = us ? 0 : COST_TX; (us || fat) && i < (us ? COST_TX : COST_PHASES); i++)
        phase_us[i] += field(line, phase_names[i]);
    if (strstr(line, "-cost-cache ")) { call_lookups = field(line, "lookups"); call_tx = field(line, "tx"); }
}
static uint64_t now_ns(void) { struct timespec t; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t); return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec; }
static uint8_t archive_byte(uint32_t at) { return (uint8_t)(at * 13u + (at >> 8) * 7u + (at >> 16)); }
static uint8_t file_byte(uint32_t file, uint32_t at) { return (uint8_t)(at * 5u + file * 29u + (at >> 9)); }

enum kind { K_MKDIR, K_PROBE, K_SEEK, K_READ, K_READ_SMALL, K_OPEN, K_WRITE, K_FLUSH, K_TIMES, K_CLOSE, K_ATTR, K_KINDS };
static const char *const kind_names[K_KINDS] = {"CreateDirectory(existing)", "GetFileAttributes(absent)",
    "SetFilePointer", "ReadFile(2600)", "ReadFile(512)", "CreateFile(CREATE_ALWAYS)", "WriteFile(whole file)",
    "FlushFileBuffers", "SetFileTime", "CloseHandle", "SetFileAttributes"};
struct cost { uint64_t calls, us, cpu_ns, runs, barriers, lookups, tx, pages, phases[COST_PHASES]; uint32_t max_runs, max_barriers, max_lookups; };
static struct cost costs[K_KINDS];
struct snap { uint64_t cpu; uint32_t runs, barriers, pages; };
static struct snap begin(void) {
    memset(phase_us, 0, sizeof(phase_us)); call_lookups = call_tx = 0;
    return (struct snap){now_ns(), w32_contiguous_runs, barriers, fs_pages};
}
static void charge(enum kind k, struct snap s) {
    struct cost *c = &costs[k];
    uint32_t runs = w32_contiguous_runs - s.runs, br = barriers - s.barriers;
    c->calls++; c->cpu_ns += now_ns() - s.cpu; c->runs += runs; c->barriers += br; c->lookups += call_lookups;
    c->tx += call_tx; c->pages += fs_pages - s.pages;
    for (unsigned i = 0; i < COST_PHASES; i++) { c->phases[i] += phase_us[i]; c->us += phase_us[i]; }
    if (runs > c->max_runs) c->max_runs = runs;
    if (br > c->max_barriers) c->max_barriers = br;
    if (call_lookups > c->max_lookups) c->max_lookups = call_lookups;
}
static struct ciuki_w32_file_args fcall(enum kind k, struct ciuki_w32_file_args a) {
    struct snap s = begin();
    CHECK(!w32_file_call(client_thread, &a));
    charge(k, s);
    return a;
}
static struct ciuki_w32_file_args path_call(enum kind k, const char *path, struct ciuki_w32_file_args a) {
    put_path(USER, path); a.path = USER;
    return fcall(k, a);
}
static uint8_t chunk[65536];
static void install(uint32_t user, uint32_t archive, uint32_t i, uint32_t *from) {
    char target[64]; snprintf(target, sizeof(target), "C:\\Q3ADEMO\\DEMOQ3\\FILE%02u.DAT", i);
    CHECK(path_call(K_MKDIR, "C:\\Q3ADEMO", (struct ciuki_w32_file_args){.action = W32_F_MKDIR}).error == 183);
    CHECK(path_call(K_MKDIR, "C:\\Q3ADEMO\\DEMOQ3", (struct ciuki_w32_file_args){.action = W32_F_MKDIR}).error == 183);
    CHECK(path_call(K_PROBE, target, (struct ciuki_w32_file_args){.action = W32_F_STAT, .buffer = user,
        .bytes = sizeof(struct ciuki_w32_file_info)}).error == 2);
    /* The compressed member: a seek, small header reads, then 2.6 KB reads. */
    uint32_t size = 2000u + (i * 7919u) % 38000u, reads = (size + 3u * READ_BYTES - 1u) / (3u * READ_BYTES) + 2u;
    struct ciuki_w32_file_args a = fcall(K_SEEK, (struct ciuki_w32_file_args){.action = W32_F_SEEK, .handle = archive, .low = *from});
    CHECK(!a.error && a.low == *from);
    for (unsigned r = 0; r < 2; r++) {
        a = fcall(K_READ_SMALL, (struct ciuki_w32_file_args){.action = W32_F_READ, .handle = archive, .buffer = user, .bytes = 512});
        CHECK(!a.error && a.result == 512 && !ua_read(client->memory, chunk, user, 512));
        for (uint32_t b = 0; b < 512; b++) CHECK(chunk[b] == archive_byte(*from + b));
        *from += 512;
    }
    for (unsigned r = 0; r < reads; r++) {
        if (*from + READ_BYTES > ARCHIVE_BYTES) {
            *from = 0;
            CHECK(!fcall(K_SEEK, (struct ciuki_w32_file_args){.action = W32_F_SEEK, .handle = archive}).error);
        }
        a = fcall(K_READ, (struct ciuki_w32_file_args){.action = W32_F_READ, .handle = archive, .buffer = user, .bytes = READ_BYTES});
        CHECK(!a.error && a.result == READ_BYTES && !ua_read(client->memory, chunk, user, READ_BYTES));
        for (uint32_t b = 0; b < READ_BYTES; b++) CHECK(chunk[b] == archive_byte(*from + b));
        *from += READ_BYTES;
    }
    a = path_call(K_OPEN, target, (struct ciuki_w32_file_args){.action = W32_F_OPEN, .access = 0x40000000u, .disposition = 2});
    CHECK(a.result && !a.error);
    uint32_t h = a.result;
    for (uint32_t b = 0; b < size; b++) chunk[b] = file_byte(i, b);
    CHECK(!ua_write(client->memory, user, chunk, size));
    a = fcall(K_WRITE, (struct ciuki_w32_file_args){.action = W32_F_WRITE, .handle = h, .buffer = user, .bytes = size});
    CHECK(!a.error && a.result == size);
    CHECK(!fcall(K_FLUSH, (struct ciuki_w32_file_args){.action = W32_F_FLUSH, .handle = h}).error);
    struct ciuki_w32_file_info info = {.write_date = (uint16_t)((19u << 9) | (12u << 5) | 1u), .write_time = (uint16_t)(i << 5)};
    CHECK(!ua_write(client->memory, user, &info, sizeof(info)));
    CHECK(!fcall(K_TIMES, (struct ciuki_w32_file_args){.action = W32_F_TIMES, .handle = h, .buffer = user,
        .bytes = sizeof(info), .flags = 4}).error);
    struct snap s = begin(); close_handle(h); charge(K_CLOSE, s);
    CHECK(!path_call(K_ATTR, target, (struct ciuki_w32_file_args){.action = W32_F_ATTR, .flags = 0x20}).error);
}
static void verify(uint32_t user, uint32_t i) {
    char target[64]; snprintf(target, sizeof(target), "C:\\Q3ADEMO\\DEMOQ3\\FILE%02u.DAT", i);
    uint32_t size = 2000u + (i * 7919u) % 38000u;
    put_path(USER, target);
    struct ciuki_w32_file_args a = {.action = W32_F_OPEN, .path = USER, .access = 0x80000000u, .share = 1, .disposition = 3};
    CHECK(!w32_file_call(client_thread, &a) && a.result && !a.error);
    uint32_t h = a.result;
    a = (struct ciuki_w32_file_args){.action = W32_F_READ, .handle = h, .buffer = user, .bytes = 65536};
    CHECK(!w32_file_call(client_thread, &a) && !a.error && a.result == size && !ua_read(client->memory, chunk, user, size));
    for (uint32_t b = 0; b < size; b++) CHECK(chunk[b] == file_byte(i, b));
    a = (struct ciuki_w32_file_args){.action = W32_F_STAT, .handle = h, .buffer = user, .bytes = sizeof(struct ciuki_w32_file_info)};
    struct ciuki_w32_file_info info;
    CHECK(!w32_file_call(client_thread, &a) && !a.error && !ua_read(client->memory, &info, user, sizeof(info)));
    CHECK(info.size_low == size && (info.attributes & 0x20) && info.write_time == (uint16_t)(i << 5));
    close_handle(h);
}
static void report(void) {
    uint64_t total_runs = 0, total_calls = 0;
    for (unsigned k = 0; k < K_KINDS; k++) {
        const struct cost *c = &costs[k];
        double n = c->calls ? (double)c->calls : 1;
        char phases[512]; unsigned at = 0;
        for (unsigned i = 0; i < COST_PHASES; i++)
            if (c->phases[i]) at += (unsigned)snprintf(phases + at, sizeof(phases) - at, " %s=%.1f", phase_names[i], (double)c->phases[i] / n);
        phases[at] = 0;
        printf("Q3KERNEL call=%s calls=%llu us=%.1f cpu_us=%.1f contiguous_runs=%.2f max_runs=%u barriers=%.2f "
               "max_barriers=%u lookups=%.1f max_lookups=%u fat_tx=%.2f zeroed_pages=%.2f phases_us:%s\n", kind_names[k],
               (unsigned long long)c->calls, (double)c->us / n, (double)c->cpu_ns / n / 1000, (double)c->runs / n, c->max_runs,
               (double)c->barriers / n, c->max_barriers, (double)c->lookups / n, c->max_lookups, (double)c->tx / n,
               (double)c->pages / n, phases);
        total_runs += c->runs; total_calls += c->calls;
    }
    printf("Q3KERNEL total calls=%llu contiguous_runs=%llu (%.2f per call)\n", (unsigned long long)total_calls,
           (unsigned long long)total_runs, (double)total_runs / (double)total_calls);
}
static void bounds(void) {
    /* Contiguous runs: none on a handle for <= KHEAP_MAX_REQUEST bytes. */
    static const enum kind none[] = {K_SEEK, K_READ_SMALL, K_FLUSH, K_TIMES, K_CLOSE};
    for (unsigned i = 0; i < sizeof(none) / sizeof(none[0]); i++) CHECK(!costs[none[i]].max_runs);
    CHECK(costs[K_READ].max_runs == 1 && costs[K_WRITE].max_runs == 1);         /* the relay only */
    static const enum kind named[] = {K_MKDIR, K_PROBE, K_OPEN, K_ATTR};
    /* fx-hlperf4 split the per-call name buffers (input, pair, second pair)
     * below KHEAP_MAX_REQUEST: a named call takes no contiguous run. */
    for (unsigned i = 0; i < sizeof(named) / sizeof(named[0]); i++) CHECK(!costs[named[i]].max_runs);
    /* Ordinary metadata is cache acceptance; only an explicit flush drains it. */
    static const enum kind clean[] = {K_MKDIR, K_PROBE, K_SEEK, K_READ, K_READ_SMALL, K_CLOSE};
    for (unsigned i = 0; i < sizeof(clean) / sizeof(clean[0]); i++) CHECK(!costs[clean[i]].max_barriers);
    CHECK(costs[K_FLUSH].max_barriers <= 1);                                   /* the commit request, nothing dirty */
    CHECK(costs[K_WRITE].max_barriers <= 5); /* ordinary writes may complete buffered */
    CHECK(!costs[K_TIMES].max_barriers && !costs[K_ATTR].max_barriers && !costs[K_OPEN].max_barriers);
    /* A 2.6 KB read touches at most 7 sectors (two lookups each) and one FAT sector pair. */
    CHECK(costs[K_READ].max_lookups <= 2 * 7 + 2);
}
static unsigned spin_stop;
static uint64_t spin_turns;
static void *cpu_sibling(void *arg) {
    (void)arg;
    while (!__atomic_load_n(&spin_stop,__ATOMIC_ACQUIRE))
        __atomic_add_fetch(&spin_turns,1,__ATOMIC_RELAXED);
    return 0;
}
static uint64_t wall_us(void) {
    struct timespec t; CHECK(!clock_gettime(CLOCK_MONOTONIC,&t));
    return (uint64_t)t.tv_sec*1000000u+(uint64_t)t.tv_nsec/1000;
}
static void cached_reads_with_sibling(uint32_t user,uint32_t archive) {
    /* Both host threads run on one allowed CPU, in the same process. The
     * scheduler regression separately executes target fs_service verbatim. */
    cpu_set_t saved,one;
    CHECK(!pthread_getaffinity_np(pthread_self(),sizeof(saved),&saved));
    CPU_ZERO(&one);
    for (int cpu=0;cpu<CPU_SETSIZE;cpu++) if (CPU_ISSET(cpu,&saved)) { CPU_SET(cpu,&one); break; }
    CHECK(CPU_COUNT(&one)==1 && !pthread_setaffinity_np(pthread_self(),sizeof(one),&one));
    struct ciuki_w32_file_args seek={.action=W32_F_SEEK,.handle=archive};
    CHECK(!w32_file_call(client_thread,&seek) && !seek.error);
    struct ciuki_w32_file_args read={.action=W32_F_READ,.handle=archive,.buffer=user,.bytes=8192};
    CHECK(!w32_file_call(client_thread,&read) && !read.error && read.result==8192);
    unsigned reads=disk[0].read_calls,flushes=disk[0].flush_calls;
    spin_stop=0; spin_turns=0;
    pthread_t sibling; CHECK(!pthread_create(&sibling,0,cpu_sibling,0));
    while (!__atomic_load_n(&spin_turns,__ATOMIC_RELAXED)) sched_yield();
    uint64_t start=wall_us(),max_read=0,max_seek=0;
    for (unsigned i=0;i<256;i++) {
        seek=(struct ciuki_w32_file_args){.action=W32_F_SEEK,.handle=archive};
        uint64_t at=wall_us(); CHECK(!w32_file_call(client_thread,&seek) && !seek.error);
        uint64_t duration=wall_us()-at; if (duration>max_seek) max_seek=duration;
        read=(struct ciuki_w32_file_args){.action=W32_F_READ,.handle=archive,.buffer=user,.bytes=8192};
        at=wall_us(); CHECK(!w32_file_call(client_thread,&read) && !read.error && read.result==8192);
        duration=wall_us()-at; if (duration>max_read) max_read=duration;
        CHECK(observed_read_hits>=16 && !observed_read_wait);
        CHECK(!ua_read(client->memory,chunk,user,8192));
        for (unsigned b=0;b<8192;b++) CHECK(chunk[b]==archive_byte(b));
    }
    uint64_t elapsed=wall_us()-start;
    __atomic_store_n(&spin_stop,1,__ATOMIC_RELEASE); CHECK(!pthread_join(sibling,0));
    CHECK(!pthread_setaffinity_np(pthread_self(),sizeof(saved),&saved));
    CHECK(disk[0].read_calls==reads && disk[0].flush_calls==flushes);
    printf("FX-T23LEASE cached 8192-byte reads=256 seeks=256 total_us=%llu max_read_us=%llu max_seek_us=%llu sibling_turns=%llu disk_reads=0 barriers=0\n",
           (unsigned long long)elapsed,(unsigned long long)max_read,(unsigned long long)max_seek,(unsigned long long)spin_turns);
    CHECK(max_read<100000 && max_seek<100000 && elapsed<5000000 && spin_turns);
}
int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    CHECK(argc == 2 || (argc == 3 && !strcmp(argv[2], "--baseline")));
    ram = calloc(HOST_PAGES, PAGE_SIZE); CHECK(ram); controller.state = T_RUNNING; g_current = &controller; proc_init();
    CHECK(!fake_open(&disk[0], argv[1])); CHECK(!cache_init(&cache, 32u * 1024u * 1024u)); vfs_init(&vfs);
    CHECK(!fat_mount(&volumes[0], &cache, &disk[0].dev, 0, disk[0].dev.capacity, true) && volumes[0].spc == 8);
    CHECK(!vfs_attach(&vfs, 2, &volumes[0]) && !files_attach(&vfs, &space));
    client_thread = make_process(proc_supervisor(), &client); g_current = client_thread->task; g_current->state = T_RUNNING;
    static struct w32_process state; client->w32 = &state;
    client->cwd = space->root; px_retain(client->cwd); client->cwd_retain = px_retain; client->cwd_release = px_release;
    struct ciuki_mmap_args map = {.size = sizeof(map), .length = 131072, .prot = PROT_READ | PROT_WRITE, .flags = MAP_PRIVATE | MAP_ANONYMOUS, .fd = -1};
    uint32_t user = (uint32_t)ua_mmap(client->memory, &map); CHECK((int32_t)user > 0);
    struct vfs_request request = {.deadline = UINT64_MAX, .now = win32_file_now, .pause = win32_file_pause, .site = "win32", .operation = "install"};
    struct fs_request_scope scope; fs_request_enter(&scope, &request);
    CHECK(!path_request("C:\\Q3ADEMO", W32_F_MKDIR) && !path_request("C:\\Q3ADEMO\\DEMOQ3", W32_F_MKDIR));
    put_path(USER, "C:\\SETUP\\ARCHIVE.BIN");
    struct ciuki_w32_file_args a = {.action = W32_F_OPEN, .path = USER, .access = 0x80000000u, .share = 1, .disposition = 3};
    CHECK(!w32_file_call(client_thread, &a) && a.result && !a.error);
    uint32_t archive = a.result, from = 0;
    memset(costs, 0, sizeof(costs));
    for (uint32_t i = 0; i < FILES; i++) install(user, archive, i, &from);
    cached_reads_with_sibling(user,archive);
    close_handle(archive);
    report();
    if (argc == 2) bounds();
    for (uint32_t i = 0; i < FILES; i++) verify(user, i);
    fs_request_leave(&scope);
    CHECK(!ua_munmap(client->memory, user, 131072));
    client->w32 = 0; CHECK(!core_allocations); all_closed(); stop_collect(client);
    CHECK(!vfs_detach(&vfs, 2)); vfs_destroy(&vfs); cache_destroy(&cache); fake_close(&disk[0]);
    CHECK(!pages_used); free(ram);
    puts("PASS fx-q3kernel installer file calls: no per-call contiguous run on a handle, C2 barriers kept, exact bytes");
    return 0;
}
