/* fx-instwin32: the 8.3 alias of a long name costs one directory pass.
 *
 * The Wise 8.1 installer of Python 2.2 (acc-installer-wise32) writes every
 * file as ~GLHnnnn.TMP and renames it to its long name with MoveFile; 631 of
 * its 2,182 files land in Doc\lib and most of them share the alias basis
 * MODULE (module-*.html). The alias search probed MODULE~1, MODULE~2, ... with
 * one whole-directory scan per candidate, so the k-th colliding name cost k
 * scans: 33,282 scans for that install and up to 0.75 s of kernel time in one
 * MoveFile on qemu-t23 (serial record `file-cost ... action=11 ... tx=656747`).
 *
 * This runs the same pattern through the production Win32 file service
 * (W32_F_OPEN/WRITE/MOVE over vfs.c/fat.c/cache.c, a fake block device) and
 * bounds the directory sectors every MoveFile reads by a constant number of
 * directory passes. The aliases themselves do not change: the lowest free
 * numeric tail, the basis cut to make room for its digits (Microsoft FAT
 * specification 1.03, "The Numeric-Tail Generation Algorithm"; Windows 98
 * Resource Kit, chapter 10, "Long File Name Support in Windows 98"), checked
 * here against an independent model, including a freed tail that is reused,
 * a preferred tail (fat_create_hint), a basis that itself contains "~1" and a
 * directory that already holds 2,499 tails of one basis (more than two
 * search windows of FAT_ALIAS_WINDOW tails).
 * SPDX-License-Identifier: GPL-2.0-only */
#define CHAINCACHE_PATHS
#include "../win32/kernel32_files.c"
#include <time.h>
#include <errno.h>
#include <stdatomic.h>
#include <ciuki/system_settings.h>
static struct system_perf vcache_policy;
const struct system_perf *system_performance(void) { return &vcache_policy; }
static uint64_t foreground_barriers;
void cache_barrier_observer(uint32_t ms,uint64_t bytes,int error) {
    (void)ms; (void)bytes; (void)error; foreground_barriers++;
}
static atomic_bool writer_stop;
static _Thread_local bool measuring_worker;
static atomic_uint worker_checkpoints;
static int (*model_write)(struct blkdev *,uint64_t,uint32_t,const void *);
static int (*model_flush)(struct blkdev *);
static void model_wait(uint64_t ns) {
    struct timespec left={(time_t)(ns/1000000000u),(long)(ns%1000000000u)};
    while (nanosleep(&left,&left)) CHECK(errno==EINTR);
}
static int timed_write(struct blkdev *d,uint64_t lba,uint32_t count,const void *buf) {
    model_wait((uint64_t)count*10000u); return model_write(d,lba,count,buf);
}
static int timed_flush(struct blkdev *d) { model_wait(2000000u); return model_flush(d); }
void cache_checkpoint_observer(void) { if (measuring_worker) atomic_fetch_add(&worker_checkpoints,1); }
static void *lazy_writer(void *unused) {
    (void)unused; measuring_worker=true;
    while (!atomic_load(&writer_stop)) {
        CHECK(!cache_writeback_tick(&cache,fs_now_ms()));
        cache_writer_wait(&cache,10);
    }
    return 0;
}
/* Directory sectors read: one per 16 slots of a pass (walk_read), one per
 * slot a mutation reads or rewrites (dir_read, dir_write). */
static uint64_t dir_reads;
void fs_host_work(enum fs_work_kind kind, bool logical, unsigned units) {
    (void)logical;
    if (kind == FS_WORK_DIR_READ) dir_reads += units;
}
static double now_ms(void) {
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000.0 + t.tv_nsec / 1e6;
}
static bool baseline;
/* ---- the independent model: basis and lowest free numeric tail ---- */
#define MODEL_NAMES 1024u
struct model { char name[64], alias[13]; };
static struct model model[MODEL_NAMES];
static unsigned model_count;
static bool short_char(int c) {
    return c > 32 && c != '.' && !strchr("\"*+,/:;<=>?[\\]|", c);
}
/* Microsoft FAT specification: strip leading periods and all spaces, keep the
 * first 8 characters before the last period and the first 3 after it, upper
 * case, '_' for a character an 8.3 name cannot hold; any change is lossy. */
static bool model_basis(const char *name, char base[9], char ext[4]) {
    size_t n = strlen(name), begin = 0, last = n;
    while (begin < n && (name[begin] == ' ' || name[begin] == '.')) begin++;
    for (size_t i = begin; i < n; i++) if (name[i] == '.') last = i;
    bool lossy = begin != 0, dot = false; unsigned b = 0, x = 0;
    for (size_t i = begin; i < n; i++) {
        int c = (unsigned char)name[i];
        if (c == '.') { if (i != last) lossy = true; dot = true; continue; }
        if (c == ' ') { lossy = true; continue; }
        if (c >= 'a' && c <= 'z') c -= 32;
        if (!short_char(c)) { c = '_'; lossy = true; }
        if (i < last) { if (!dot && b < 8) base[b++] = (char)c; else lossy = true; }
        else { if (x < 3) ext[x++] = (char)c; else lossy = true; }
    }
    if (!b) { base[b++] = '_'; lossy = true; }
    base[b] = 0; ext[x] = 0;
    return lossy;
}
static void model_join(char out[13], const char *base, unsigned keep, unsigned tail, const char *ext) {
    int n = tail ? snprintf(out, 13, "%.*s~%u", (int)keep, base, tail) : snprintf(out, 13, "%s", base);
    if (*ext) snprintf(out + n, 13 - (size_t)n, ".%s", ext);
}
static bool model_used(const char *alias, const char *skip) {
    for (unsigned i = 0; i < model_count; i++)
        if (model[i].name[0] && !strcmp(model[i].alias, alias) && (!skip || strcmp(model[i].name, skip))) return true;
    return false;
}
static void model_alias(const char *name, unsigned hint, char out[13]) {
    char base[9], ext[4]; bool lossy = model_basis(name, base, ext);
    model_join(out, base, 8, 0, ext);
    if (!lossy && !model_used(out, name)) return;
    for (unsigned attempt = 0; attempt <= 999999; attempt++) {
        unsigned tail = attempt ? attempt : hint;
        if (!tail || (attempt && tail == hint)) continue;
        char digits[8]; unsigned k = (unsigned)snprintf(digits, sizeof(digits), "%u", tail);
        unsigned keep = (unsigned)strlen(base); if (keep > 7 - k) keep = 7 - k;
        model_join(out, base, keep, tail, ext);
        if (!model_used(out, name)) return;
    }
    CHECK(!"model: no free tail");
}
static struct model *model_add(const char *name, unsigned hint) {
    CHECK(model_count < MODEL_NAMES && strlen(name) < sizeof(model[0].name));
    struct model *m = &model[model_count];
    model_alias(name, hint, m->alias); strcpy(m->name, name); model_count++;
    return m;
}
static void model_remove(const char *name) {
    for (unsigned i = 0; i < model_count; i++) if (!strcmp(model[i].name, name)) { model[i].name[0] = 0; return; }
    CHECK(!"model: unknown name");
}
/* ---- helpers over the Win32 service and the FAT driver ---- */
static struct ciuki_w32_file_args w32(struct ciuki_w32_file_args a) { CHECK(!w32_file_call(client_thread, &a) && !a.error); return a; }
static uint32_t directory_sectors(uint32_t first) {
    struct fat_volume *v = &volumes[0]; uint32_t n = 0;
    for (uint32_t c = first; c >= 2 && c < v->clusters + 2; n++) { uint32_t next; CHECK(!fat_get_cluster(v, c, &next)); c = next; }
    return n * v->spc;
}
static void expect_alias(uint32_t dir, const struct model *m) {
    struct fat_entry e;
    CHECK(!fat_lookup(&volumes[0], dir, m->name, &e));
    if (strcmp(e.alias, m->alias)) {
        fprintf(stderr, "W32ALIAS name=\"%s\" alias=%s expected=%s\n", m->name, e.alias, m->alias);
        CHECK(!"alias differs from the numeric-tail model");
    }
    CHECK(!strcmp(e.name, m->name));
    /* The alias opens the same file (an MS-DOS program's view of it). */
    struct fat_entry by_alias; CHECK(!fat_lookup(&volumes[0], dir, m->alias, &by_alias) && by_alias.index == e.index);
}
static uint32_t directory_of(const char *path) {
    struct fat_entry e; uint32_t dir = volumes[0].root; char part[64];
    for (const char *p = path; *p;) {
        size_t n = strcspn(p, "\\"); CHECK(n && n < sizeof(part)); memcpy(part, p, n); part[n] = 0;
        CHECK(!fat_lookup(&volumes[0], dir, part, &e) && (e.attr & FAT_ATTR_DIR) && e.first); dir = e.first;
        p += n; if (*p) p++;
    }
    return dir;
}
/* ---- the Wise pattern: ~GLHnnnn.TMP written, then MoveFile to the name ---- */
#define DOC_FILES 631u /* Python 2.2's Doc\lib */
/* One directory pass reads each directory sector once. A MoveFile needs the
 * destination lookup, the alias search and the free-slot search, the source
 * and parent resolution and the slot rewrites: a constant number of passes. */
#define MOVE_PASSES 8u
static void doc_name(unsigned i, char out[64]) {
    static const char *const words[] = {"SimpleHTTPServer", "xml.dom", "os.path", "BaseHTTPServer", "ConfigParser",
                                        "xml.sax.handler", "distutils", "curses.textpad"};
    switch (i % 5) {
    case 0: case 1: case 2: snprintf(out, 64, "module-%s%u.html", words[i % 8], i); break;
    case 3: snprintf(out, 64, "node%u.html", i); break;
    default: snprintf(out, 64, "idx%u.css", i); break; /* a plain 8.3 name: its own alias */
    }
}
static void wise_pattern(uint32_t user) {
    static const char dir_path[] = "C:\\PYTHON22\\Doc\\lib";
    CHECK(!path_request("C:\\PYTHON22", W32_F_MKDIR) && !path_request("C:\\PYTHON22\\Doc", W32_F_MKDIR) &&
          !path_request(dir_path, W32_F_MKDIR));
    uint32_t dir = directory_of("PYTHON22\\Doc\\lib");
    unsigned first = model_count; uint8_t body[300];
    CHECK(!fat_commit(&volumes[0]));
    bool timed=getenv("VCACHE_IO_MODEL") && !strcmp(getenv("VCACHE_IO_MODEL"),"timed");
    if (timed) {
        model_write=disk[0].dev.write;model_flush=disk[0].dev.flush;
        disk[0].dev.write=timed_write;disk[0].dev.flush=timed_flush;
    }
    uint64_t barriers_before=foreground_barriers, checkpoints_before=0;
    for (unsigned i=0;i<CACHE_DEVICES;i++) checkpoints_before+=cache.devices[i].checkpoints;
    unsigned writes_before=disk[0].writes, flushes_before=disk[0].flush_calls;
    pthread_t worker; atomic_store(&writer_stop,false); cache.writer_online=true;
    CHECK(!pthread_create(&worker,0,lazy_writer,0));
    uint64_t total = 0, worst = 0, worst_sectors = 0, pass_total = 0, rename_barriers = 0;
    unsigned worst_at = 0, fenced_moves = 0; double start = now_ms(), move_ms = 0;
    for (unsigned i = 0; i < DOC_FILES; i++) {
        char name[64], from[160], to[160]; doc_name(i, name);
        snprintf(from, sizeof(from), "%s\\~GLH%04x.TMP", dir_path, i + 2);
        snprintf(to, sizeof(to), "%s\\%s", dir_path, name);
        struct ciuki_w32_file_args a = open_request(from, 0x40000000u, 0, 2);
        CHECK(a.result && !a.error);
        for (unsigned k = 0; k < sizeof(body); k++) body[k] = (uint8_t)(i * 13u + k);
        CHECK(!ua_write(client->memory, user, body, sizeof(body)));
        CHECK(w32((struct ciuki_w32_file_args){.action = W32_F_WRITE, .handle = a.result, .buffer = user, .bytes = sizeof(body)}).result == sizeof(body));
        struct ciuki_w32_file_info stamp={.write_date=0x5d7b,.write_time=0x6000};
        CHECK(!ua_write(client->memory,user,&stamp,sizeof(stamp)));
        CHECK(!w32((struct ciuki_w32_file_args){.action=W32_F_TIMES,.handle=a.result,.flags=4,
                    .buffer=user,.bytes=sizeof(stamp)}).error);
        put_path(USER,from);
        CHECK(!w32((struct ciuki_w32_file_args){.action=W32_F_ATTR,.path=USER,.flags=0x20}).error);
        close_handle(a.result);
        struct model *m = model_add(name, 0);
        struct fat_entry journal;
        int journal_status=fat_lookup(&volumes[0],volumes[0].root,"CIUKIDF.LOG",&journal);
        CHECK(!journal_status || journal_status==-FS_ENOENT);
        bool journal_missing=journal_status==-FS_ENOENT;
        uint64_t sectors = directory_sectors(dir), before = dir_reads, barriers = foreground_barriers; double t = now_ms();
        CHECK(!move_request(from, to));
        uint64_t fences=foreground_barriers-barriers; rename_barriers+=fences;
        if (fences) {
            fenced_moves++;
            /* R2 old-or-new recovery requires hard redo fences for a
             * multi-sector ownership move. Bound that work, including the
             * first fixed-size log allocation, without permitting ordinary
             * create/write/close to become synchronous. */
            /* In write-through mode even in-place moves have a fence, so
             * the first fenced move need not allocate the redo log. */
            if (!baseline) CHECK(fences<=(journal_missing ? 128u : 32u));
        }
        move_ms += now_ms() - t;
        uint64_t cost = dir_reads - before;
        if (!baseline && fences>32u) {
            CHECK(journal_missing);
            CHECK(!fat_lookup(&volumes[0],volumes[0].root,"CIUKIDF.LOG",&journal));
            CHECK(journal.size==11u*512u);
        }
        total += cost; pass_total += sectors;
        /* worst in directory passes, not in absolute reads */
        if (cost * worst_sectors >= worst * sectors) { worst = cost; worst_sectors = sectors; worst_at = i; }
        if (!baseline && cost > MOVE_PASSES * sectors + 64) {
            fprintf(stderr, "W32ALIAS MoveFile %u \"%s\" alias=%s read %llu directory sectors, directory has %llu\n", i, name,
                    m->alias, (unsigned long long)cost, (unsigned long long)sectors);
            CHECK(!"fx-instwin32: MoveFile reads more than a constant number of directory passes");
        }
    }
    CHECK(!fat_commit(&volumes[0]));
    atomic_store(&writer_stop,true); cache_writer_kick(&cache); CHECK(!pthread_join(worker,0));
    cache.writer_online=false;
    double elapsed = now_ms() - start;
    if (timed) { disk[0].dev.write=model_write;disk[0].dev.flush=model_flush; }
    uint64_t checkpoints=0;
    for (unsigned i=0;i<CACHE_DEVICES;i++) checkpoints+=cache.devices[i].checkpoints;
    checkpoints-=checkpoints_before;
    printf("VCACHE wise files=%u mode=%s io_model=%s foreground_barriers=%llu checkpoints=%llu flush_commands=%u "
           "worker_checkpoints=%u transport_bytes=%llu dirty_peak=%u phase_peak=%u data_bytes=%u pool_bytes=%u hash_bytes=%u dirty_budget=%u modeled_ms=%.2f wall_ms=%.2f\n",
           DOC_FILES,baseline ? "before" : vcache_policy.disable_write_behind ? "disabled" : "enabled",
           timed ? "timed" : "counted",
           (unsigned long long)(foreground_barriers-barriers_before),(unsigned long long)checkpoints,
           disk[0].flush_calls-flushes_before,atomic_load(&worker_checkpoints),(unsigned long long)(disk[0].writes-writes_before)*512,
           cache.dirty_peak,cache.phase_peak,cache.data_pages*4096,(cache.data_pages+cache.meta_pages+cache.workspace_pages+cache.writeback_pages)*4096,
           cache.hash_pages*4096,cache.dirty_budget,(disk[0].flush_calls-flushes_before)*2.0+(disk[0].writes-writes_before)*0.01,elapsed);
    printf("VCACHE namespace redo fenced_moves=%u rename_barriers=%llu ordinary_barriers=%llu\n",
           fenced_moves,(unsigned long long)rename_barriers,
           (unsigned long long)(foreground_barriers-barriers_before-rename_barriers));
    if (!baseline && !vcache_policy.disable_write_behind) CHECK(foreground_barriers-barriers_before-rename_barriers==1);
    CHECK(!cache.phase_bytes && !cache.dirty_bytes);
    /* Discard volatile device/cache state: check all aliases and all bytes
     * against the model after the explicit frontier, never via dirty hits. */
    fake_power_loss(&disk[0]); cache_invalidate(&cache,&disk[0].dev,false);
    printf("W32ALIAS pattern=wise-temp-rename files=%u directory_sectors=%u move_dir_sector_reads=%llu passes_per_move=%.2f "
           "worst_move=%u worst_move_passes=%.1f move_ms=%.0f elapsed_ms=%.0f\n",
           DOC_FILES, directory_sectors(dir), (unsigned long long)total, (double)total / (double)pass_total, worst_at,
           (double)worst / (double)worst_sectors, move_ms, elapsed);
    if (!baseline) CHECK(total <= (uint64_t)MOVE_PASSES * pass_total);
    /* Every file under its long name, with the modelled alias and its bytes. */
    for (unsigned i = first; i < model_count; i++) {
        expect_alias(dir,&model[i]);
        struct fat_entry entry; size_t got; uint8_t bytes[300];
        CHECK(!fat_lookup(&volumes[0],dir,model[i].name,&entry));
        CHECK(!fat_read(&volumes[0],&entry,0,bytes,sizeof(bytes),&got) && got==sizeof(bytes));
        for (unsigned k=0;k<sizeof(bytes);k++) CHECK(bytes[k]==(uint8_t)((i-first)*13u+k));
    }
    char last[64], path[160]; doc_name(DOC_FILES - 1, last); snprintf(path, sizeof(path), "%s\\%s", dir_path, last);
    struct ciuki_w32_file_args a = open_request(path, 0x80000000u, 7, 3); CHECK(a.result && !a.error);
    CHECK(w32((struct ciuki_w32_file_args){.action = W32_F_READ, .handle = a.result, .buffer = user, .bytes = 4096}).result == sizeof(body));
    CHECK(!ua_read(client->memory, body, user, sizeof(body)));
    for (unsigned k = 0; k < sizeof(body); k++) CHECK(body[k] == (uint8_t)((DOC_FILES - 1) * 13u + k));
    close_handle(a.result);
    /* The listing a program sees (FindFirstFile/FindNextFile): each name once. */
    snprintf(path, sizeof(path), "%s\\*", dir_path); put_path(USER, path);
    struct ciuki_w32_file_args f = {.action = W32_F_FIRST, .path = USER, .buffer = USER2, .bytes = sizeof(struct ciuki_w32_file_info)};
    CHECK(!w32_file_call(client_thread, &f) && !f.error && f.result);
    unsigned found = 0; uint32_t h = f.result;
    for (;;) {
        struct ciuki_w32_file_info info; CHECK(!ua_read(client->memory, &info, USER2, sizeof(info)));
        if (strcmp(info.name, ".") && strcmp(info.name, "..")) {
            unsigned k = first; while (k < model_count && strcmp(model[k].name, info.name)) k++;
            CHECK(k < model_count && !strcmp(model[k].alias, info.alias)); found++;
        }
        struct ciuki_w32_file_args n = {.action = W32_F_NEXT, .handle = h, .buffer = USER2, .bytes = sizeof(struct ciuki_w32_file_info)};
        CHECK(!w32_file_call(client_thread, &n));
        if (n.error) { CHECK(n.error == 18); break; }
    }
    close_handle(h);
    CHECK(found == DOC_FILES);
}
/* ---- the numeric tail itself, straight on the FAT driver ---- */
static const struct model *create_long(uint32_t dir, const char *name, unsigned hint) {
    struct model *m = model_add(name, hint); struct fat_entry e;
    CHECK(!fat_create_hint(&volumes[0], dir, name, 0, hint, &e));
    if (strcmp(e.alias, m->alias)) {
        fprintf(stderr, "W32ALIAS create \"%s\" hint=%u alias=%s expected=%s\n", name, hint, e.alias, m->alias);
        CHECK(!"created alias differs from the numeric-tail model");
    }
    return m;
}
static void tail_rules(void) {
    CHECK(!path_request("C:\\TAILS", W32_F_MKDIR));
    uint32_t dir = directory_of("TAILS"); unsigned first = model_count; char name[64];
    /* ~1..~9, then the basis gives up a character for each further digit. */
    for (unsigned i = 0; i < 120; i++) { snprintf(name, sizeof(name), "Status Report for week %u.txt", i); create_long(dir, name, 0); }
    CHECK(!strcmp(model[first].alias, "STATUS~1.TXT") && !strcmp(model[first + 8].alias, "STATUS~9.TXT") &&
          !strcmp(model[first + 9].alias, "STATU~10.TXT") && !strcmp(model[first + 99].alias, "STAT~100.TXT"));
    /* A freed tail is the lowest free one again. */
    struct fat_entry e;
    CHECK(!fat_lookup(&volumes[0], dir, "Status Report for week 41.txt", &e) && !strcmp(e.alias, "STATU~42.TXT"));
    CHECK(!fat_remove(&volumes[0], &e, false)); model_remove("Status Report for week 41.txt");
    CHECK(!strcmp(create_long(dir, "Status Report for the year.txt", 0)->alias, "STATU~42.TXT"));
    /* A preferred tail is taken when free, else the lowest free one. */
    CHECK(!strcmp(create_long(dir, "Status Report preferred.txt", 300)->alias, "STAT~300.TXT"));
    CHECK(!strcmp(create_long(dir, "Status Report preferred again.txt", 300)->alias, "STAT~121.TXT"));
    CHECK(!strcmp(create_long(dir, "Status Report preferred low.txt", 7)->alias, "STAT~122.TXT"));
    /* An 8.3 name is its own alias; a second spelling of it is the same file. */
    CHECK(!strcmp(create_long(dir, "STATUS~1.DOC", 0)->alias, "STATUS~1.DOC"));
    CHECK(fat_create(&volumes[0], dir, "status~3.txt", 0, &e) == -FS_EEXIST);
    /* The basis may hold "~1" itself: only the generated tail counts. */
    CHECK(!strcmp(create_long(dir, "a~1 first.txt", 0)->alias, "A~1FIR~1.TXT"));
    CHECK(!strcmp(create_long(dir, "a~1 first copy.txt", 0)->alias, "A~1FIR~2.TXT"));
    CHECK(!strcmp(create_long(dir, "A~1FIR~1.TXT.bak", 0)->alias, "A~1FIR~1.BAK"));
    /* A short basis keeps all of it; no extension stays without one. */
    CHECK(!strcmp(create_long(dir, "a b.c d", 0)->alias, "AB~1.CD"));
    CHECK(!strcmp(create_long(dir, "a  b.c  d", 0)->alias, "AB~2.CD"));
    CHECK(!strcmp(create_long(dir, "read me first", 0)->alias, "README~1"));
    CHECK(!strcmp(create_long(dir, "read me first again", 0)->alias, "README~2"));
    /* A rename in place (same slots: only the spelling changes) keeps the
     * file's own tail out of the search, so it keeps that tail. */
    CHECK(!fat_lookup(&volumes[0], dir, "read me first", &e));
    CHECK(!fat_rename(&volumes[0], &e, dir, "Read Me First") && !strcmp(e.alias, "README~1"));
    model_remove("read me first"); CHECK(!strcmp(model_add("Read Me First", 0)->alias, "README~1"));
    CHECK(!fat_commit(&volumes[0]));
    for (unsigned i = first; i < model_count; i++) if (model[i].name[0]) expect_alias(dir, &model[i]);
    puts("W32ALIAS tails: ~1..~9, ~10.., ~100.., freed tail reused, preferred tail, basis with ~1, in-place rename");
}
/* The fixture's BIG folder holds LONGNA~1.TXT .. LON~<held>.TXT except
 * LON~<gap>.TXT: more used tails than one search window covers. */
static void many_tails(unsigned held, unsigned gap) {
    uint32_t dir = directory_of("BIG"); struct fat_entry e; char expect[16];
    uint64_t sectors = directory_sectors(dir), before = dir_reads; double start = now_ms();
    CHECK(!fat_create(&volumes[0], dir, "Long Name of a report.txt", 0, &e));
    uint64_t first_cost = dir_reads - before;
    snprintf(expect, sizeof(expect), "LON~%u.TXT", gap); CHECK(!strcmp(e.alias, expect));
    before = dir_reads;
    CHECK(!fat_create(&volumes[0], dir, "Long Name of another report.txt", 0, &e));
    uint64_t second_cost = dir_reads - before;
    snprintf(expect, sizeof(expect), "LON~%u.TXT", held + 1); CHECK(!strcmp(e.alias, expect));
    CHECK(!fat_commit(&volumes[0]));
    printf("W32ALIAS pattern=many-tails held=%u directory_sectors=%llu create_passes=%.1f,%.1f elapsed_ms=%.0f\n", held,
           (unsigned long long)sectors, (double)first_cost / (double)sectors, (double)second_cost / (double)sectors, now_ms() - start);
    /* The name lookup, one pass for each window of tails up to the free
     * one, the free-slot search. */
    unsigned windows = held / FAT_ALIAS_WINDOW + 1; CHECK(windows >= 3 && gap > 2 * FAT_ALIAS_WINDOW);
    if (!baseline) CHECK(first_cost <= (windows + 2) * sectors + 64 && second_cost <= (windows + 2) * sectors + 64);
    for (unsigned t = 1; t <= held + 1; t += 499) {
        snprintf(expect, sizeof(expect), t < 10 ? "LONGNA~%u.TXT" : t < 100 ? "LONGN~%u.TXT" : t < 1000 ? "LONG~%u.TXT" : "LON~%u.TXT", t);
        CHECK(!fat_lookup(&volumes[0], dir, expect, &e));
    }
}
int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    CHECK(argc == 4 || (argc == 5 && (!strcmp(argv[4],"--baseline") || !strcmp(argv[4],"--write-through"))));
    baseline = argc == 5 && !strcmp(argv[4],"--baseline");
    vcache_policy=system_perf_default();
    vcache_policy.disable_write_behind=argc==5 && !strcmp(argv[4],"--write-through"); /* report only: the code before fx-instwin32 exceeds the bounds */
    unsigned held = (unsigned)strtoul(argv[2], 0, 10), gap = (unsigned)strtoul(argv[3], 0, 10);
    ram = calloc(HOST_PAGES, PAGE_SIZE); CHECK(ram); controller.state = T_RUNNING; g_current = &controller; proc_init();
    CHECK(!fake_open(&disk[0], argv[1])); CHECK(!cache_init(&cache, 32u * 1024u * 1024u)); vfs_init(&vfs);
    CHECK(!fat_mount(&volumes[0], &cache, &disk[0].dev, 0, disk[0].dev.capacity, true) && volumes[0].spc == 8);
    CHECK(!vfs_attach(&vfs, 2, &volumes[0]) && !files_attach(&vfs, &space));
    client_thread = make_process(proc_supervisor(), &client); g_current = client_thread->task; g_current->state = T_RUNNING;
    static struct w32_process state; client->w32 = &state;
    client->cwd = space->root; px_retain(client->cwd); client->cwd_retain = px_retain; client->cwd_release = px_release;
    struct ciuki_mmap_args map = {.size = sizeof(map), .length = 8192, .prot = PROT_READ | PROT_WRITE, .flags = MAP_PRIVATE | MAP_ANONYMOUS, .fd = -1};
    uint32_t user = (uint32_t)ua_mmap(client->memory, &map); CHECK((int32_t)user > 0);
    struct vfs_request request = {.deadline = UINT64_MAX, .now = win32_file_now, .pause = win32_file_pause, .site = "win32", .operation = "move"};
    struct fs_request_scope scope; fs_request_enter(&scope, &request);
    wise_pattern(user);
    tail_rules();
    many_tails(held, gap);
    fs_request_leave(&scope);
    CHECK(!ua_munmap(client->memory, user, 8192));
    client->w32 = 0; CHECK(!core_allocations); all_closed(); stop_collect(client);
    CHECK(!vfs_detach(&vfs, 2)); vfs_destroy(&vfs); cache_destroy(&cache); fake_close(&disk[0]);
    CHECK(!pages_used); free(ram);
    puts("PASS fx-instwin32 MoveFile to a long name: one directory pass for its 8.3 alias, the same numeric tails");
    return 0;
}
