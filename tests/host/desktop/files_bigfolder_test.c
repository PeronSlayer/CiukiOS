/* SPDX-License-Identifier: MIT
 * fx-bigfolders: folders of any size in Files, T23 timing twin. The production Files controller, worker, toolkit
 * renderer and window transport (the filesperf twin's harness, files_perf_test.c) run over host fixture folders of
 * 10,000 entries (a camera stick's DCIM folder: IMG_nnnnn.JPG and MVI_nnnnn.MOV) and 50,000 entries (mixed types,
 * created in shuffled order so the directory order is not the sorted one). Host CPU converts to the T23 by the
 * filesperf factor (32, calibrated on the trial's first-frame record); I/O is charged at the T23 rates of
 * t23_cpu_model_test.c (directory open 1 ms, 2 us per entry). Checked: every view lists every entry, the first rows
 * show before the whole folder is read (partial listings), scrolling to the end, sorting, Select All, type-ahead,
 * the status bar count, memory per entry, and copy/delete/clipboard/drag/selection hand-off of 10,000 items.
 *
 *   files_bigfolder_test <scratch> [--strict]
 * prints "PERF"/"MEM" lines, "PASS" checks and "PASS|GAP target" / "PASS|FAIL guard" lines. */
#include "replay_base.h"
/* the filesperf harness is shared verbatim: its other operations and the SYSTEM mix are not used here */
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-const-variable"
#pragma clang diagnostic ignored "-Wunused-variable"
#include "resize_transport.h"
#include "../../../apps/files/app.c"
#include <assert.h>
#include <fcntl.h>
#include <stdatomic.h>
#include <sys/stat.h>
#include <sys/resource.h>

/* ---- T23 rates (see the header comment) ---- */
#define T23_FIRST_FRAME_RENDER_US 75000.0   /* trial record; cross-check only (cold: faults, glyphs) */
#define T23_CPU_SCALE 32.0                  /* f6-20 model: P-III-M 1.13 GHz vs this host class */
#define T23_LOOKUP_US 1000.0                /* one path lookup/open/stat, warm (t23_cpu_model LOOKUP_US) */
#define T23_ENTRY_US 2.0                    /* one directory entry (f1-93b) */
#define T23_READ_US_KB 40.0                 /* cached file read, per KiB (copy + syscall) */
#define T23_SYNC_US 11000.0                 /* one committed write (files#203 barriers) */
#define T23_UPLOAD_NS_B 7.46                /* CPU bytes to the surface/LFB */
#define T23_FRAME_US 16661.0                /* panel refresh_us (deskaccel record) */

static struct files_app app;
static struct du_ui ui;
static struct du_window window;
static pthread_t ui_thread;
static char root[FM_PATH];
static double factor = 1.0;

/* ---- counting VFS over the fixture root ---- */
struct io_count { unsigned lists, entries, stats, opens, reads, read_bytes, writes, write_bytes, syncs, mkdirs, renames, unlinks; };
static struct io_count io_ui, io_worker;
static pthread_mutex_t io_lock = PTHREAD_MUTEX_INITIALIZER;
static struct io_count *io_here(void) { return pthread_equal(pthread_self(), ui_thread) ? &io_ui : &io_worker; }
#define COUNT(field, n) do { pthread_mutex_lock(&io_lock); io_here()->field += (n); pthread_mutex_unlock(&io_lock); } while (0)
static int host(const char *path, char *out)
{
    if (path[0] != '/') return -ENOENT;
    int n = snprintf(out, FM_PATH + 64, "%s%s", root, path);
    return n < 0 || n >= FM_PATH + 64 ? -ENAMETOOLONG : 0;
}
/* Host file-system time (readdir, stat, read) is charged by the T23 I/O model below, not as CPU: the
 * worker's own CPU is its thread CPU time minus the time spent inside the host VFS calls. */
static uint64_t thread_ns(void) { struct timespec t; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t); return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec; }
static _Atomic uint64_t host_vfs_ns;
static __thread uint64_t callback_ns;
/* filesperf2: each per-entry callback is bracketed by two thread-CPU clock reads (a system call
 * here: about 440 ns each); about one read's cost lands inside the bracket and was charged as
 * worker CPU (1,261 entries x 0.44 us x 32 = 18 ms of the cold C:\WINDOWS\SYSTEM figure).
 * `probe_ns` is that cost, measured at start-up and removed per callback. */
static uint64_t probe_ns;
#define HOST(call) ({ uint64_t t0_ = thread_ns(); __typeof__(call) r_ = (call); atomic_fetch_add(&host_vfs_ns, thread_ns() - t0_); r_; })
struct emit_count { fm_emit emit; void *arg; };
/* fx-bigfolders: the T23 reads a large folder at 2 us per entry, so its first rows are on screen while the worker is
 * still reading; this host reads 50,000 entries before the UI's next turn. A measured visit's listing therefore stops
 * after the first partial listing's entries (FM_PROGRESS_FIRST, + 1 so its publication is done) until the window shows
 * rows (measure: hold_release); what is charged to the first rows is the worker's work up to that partial. */
static _Atomic int hold_armed, hold_release;
static __thread unsigned listing_entries;
/* fx-bigfolders: the host time inside a listing is charged as it passes (between callbacks), not when the listing
 * returns: a first partial listing is shown while its listing is still running, and the host's stat calls and the
 * hold above must not count as worker CPU at that moment. */
static __thread uint64_t host_mark;
static int emit_counted(const char *name, const struct fm_meta *meta, void *arg)
{
    struct emit_count *e = arg; COUNT(entries, 1);
    /* the two clock reads around a callback cost about one probe each: both go to the host side, the callback keeps
     * only the worker's own CPU */
    uint64_t t0 = thread_ns(); atomic_fetch_add(&host_vfs_ns, t0 - host_mark + probe_ns);
    int r = e->emit(name, meta, e->arg);
    if (++listing_entries == FM_PROGRESS_FIRST + 1 && atomic_load(&hold_armed) && !pthread_equal(pthread_self(), ui_thread))
        for (unsigned i = 0; i < 20000 && !atomic_load(&hold_release); i++) { struct timespec t = {0, 100000}; nanosleep(&t, NULL); }
    host_mark = thread_ns();
    uint64_t spent = host_mark - t0; (void)spent;
    return r;
}
static int trace_io;   /* FILES_PERF_TRACE=1: print every worker VFS path operation */
#define TRACE(kind, path) do { if (trace_io && !pthread_equal(pthread_self(), ui_thread)) fprintf(stderr, "  io %s %s\n", kind, path); } while (0)
static _Atomic unsigned watched_lists;   /* fx-bigfolders round 2: listings of /Big (the watch test) */
static _Atomic unsigned bin_lists;       /* fx-bigfolders round 3: listings of the Recycle Bin's directory */
static int v_list(void *ctx, const char *path, unsigned flags, fm_emit emit, void *arg)
{
    char p[FM_PATH + 64]; int r = host(path, p); if (r) return r; COUNT(lists, 1); TRACE("list", path);
    if (!strcmp(path, "/Big")) atomic_fetch_add(&watched_lists, 1);
    if (!strcmp(path, "/RECYCLED")) atomic_fetch_add(&bin_lists, 1);
    struct emit_count e = {emit, arg};
    listing_entries = 0;
    host_mark = thread_ns();
    r = fm_native_vfs()->list(ctx, p, flags | FM_LIST_METADATA, emit_counted, &e);
    atomic_fetch_add(&host_vfs_ns, thread_ns() - host_mark);
    return r;
}
static int v_stat(void *ctx, const char *path, struct fm_meta *m)
{ char p[FM_PATH + 64]; int r = host(path, p); if (r) return r; COUNT(stats, 1); TRACE("stat", path); return HOST(fm_native_vfs()->stat_path(ctx, p, m)); }
static int v_mkdir(void *ctx, const char *path)
{ char p[FM_PATH + 64]; int r = host(path, p); if (r) return r; COUNT(mkdirs, 1); TRACE("mkdir", path); return HOST(fm_native_vfs()->mkdir(ctx, p)); }
static int v_rename(void *ctx, const char *a, const char *b)
{
    char p[FM_PATH + 64], q[FM_PATH + 64]; int r = host(a, p); if (!r) r = host(b, q); if (r) return r;
    COUNT(renames, 1); TRACE("rename", b); return HOST(fm_native_vfs()->rename(ctx, p, q));
}
static int v_unlink(void *ctx, const char *path)
{ char p[FM_PATH + 64]; int r = host(path, p); if (r) return r; COUNT(unlinks, 1); return HOST(fm_native_vfs()->unlink(ctx, p)); }
static int v_rmdir(void *ctx, const char *path)
{ char p[FM_PATH + 64]; int r = host(path, p); if (r) return r; return fm_native_vfs()->rmdir(ctx, p); }
static int v_open(void *ctx, const char *path, int create)
{ char p[FM_PATH + 64]; int r = host(path, p); if (r) return r; COUNT(opens, 1); TRACE(create ? "create" : "open", path); return HOST(fm_native_vfs()->open(ctx, p, create)); }
static int v_read(void *ctx, int fd, void *b, unsigned n)
{ int r = HOST(fm_native_vfs()->read(ctx, fd, b, n)); COUNT(reads, 1); if (r > 0) COUNT(read_bytes, (unsigned)r); return r; }
static int v_write(void *ctx, int fd, const void *b, unsigned n)
{ int r = HOST(fm_native_vfs()->write(ctx, fd, b, n)); COUNT(writes, 1); if (r > 0) COUNT(write_bytes, (unsigned)r); return r; }
static int v_sync(void *ctx, int fd) { COUNT(syncs, 1); (void)ctx; (void)fd; return 0; }   /* the host disk is not the subject */
static int v_close(void *ctx, int fd) { return fm_native_vfs()->close(ctx, fd); }
static const struct fm_vfs vfs = {NULL, v_list, v_stat, v_mkdir, v_rename, v_unlink, v_rmdir, v_open, v_read, v_write, v_sync, v_close,
                                  NULL, NULL, NULL, NULL, NULL, .link_target = NULL};
static double io_t23_us(const struct io_count *c)
{
    /* Every path operation is one lookup; a rename and a committed write are
     * each a synchronous directory/data write on FAT. */
    return (c->lists + c->stats + c->opens + c->mkdirs + c->unlinks) * T23_LOOKUP_US + c->entries * T23_ENTRY_US +
           c->read_bytes / 1024.0 * T23_READ_US_KB + (c->syncs + c->renames) * T23_SYNC_US;
}

/* ---- fixtures ---- */
static void make_dir(const char *guest)
{ char p[FM_PATH + 64]; assert(!host(guest, p)); assert(!mkdir(p, 0755) || errno == EEXIST); }
static uint32_t seed = 0x9e3779b9u;
static uint32_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }
static void make_file(const char *guest, unsigned size, time_t when)
{
    char p[FM_PATH + 64]; assert(!host(guest, p));
    int fd = open(p, O_WRONLY | O_CREAT | O_TRUNC, 0644); assert(fd >= 0);
    /* Sparse beyond the first block: the listing reads no content. */
    unsigned char block[512] = {0}; memcpy(block, "MZ", 2);
    assert(write(fd, block, size < sizeof(block) ? size : sizeof(block)) >= 0);
    if (size > sizeof(block)) assert(!ftruncate(fd, size));
    assert(!close(fd));
    struct timespec t[2] = {{when, 0}, {when, 0}}; assert(!utimensat(AT_FDCWD, p, t, 0));
}
/* Windows 98 SE C:\WINDOWS\SYSTEM: about 1,100 entries, mostly libraries. */
static const struct { const char *ext; unsigned count; } system_mix[] = {
    {"dll", 560}, {"drv", 70}, {"vxd", 120}, {"exe", 70}, {"cpl", 14}, {"ocx", 30}, {"tlb", 20}, {"inf", 12},
    {"386", 24}, {"sys", 28}, {"acm", 16}, {"ax", 34}, {"hlp", 22}, {"cnt", 10}, {"dat", 20}, {"ini", 10},
    {"scr", 8}, {"tsp", 4}, {"nls", 10}, {"cat", 6}, {"ttf", 2}, {"bin", 6}};
static unsigned system_count;
/* Optional per-function profile (scratch build with -finstrument-functions links these in). */
__attribute__((weak)) void files_prof_reset(void);
__attribute__((weak)) void files_prof_dump(const char *name);

/* ---- measured turns ---- */
static uint64_t clock_ns(clockid_t id) { struct timespec t; assert(!clock_gettime(id, &t)); return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec; }
struct frame { uint64_t cpu_ns; unsigned damage_px, scroll_px, damages, scrolls, renders; };
static unsigned serial;
static struct frame turn(void)
{
    struct ciuki_message m; desk_message(&m, DESK_PING, 8); m.data[0] = DESK_SHELL_VERSION; m.data[2] = DESK_RESIZE_MINOR;
    m.sender_pid = 1; desk_put32(m.data + 4, ++serial); rt_push(&m);
    unsigned renders = rt_renders;
    uint64_t cpu = clock_ns(CLOCK_THREAD_CPUTIME_ID);
    assert(du_window_turn(&window, clock_ns(CLOCK_MONOTONIC)) > 0);
    struct frame f = {.cpu_ns = clock_ns(CLOCK_THREAD_CPUTIME_ID) - cpu, .renders = rt_renders - renders};
    while (rt_pop(&m)) {
        if (m.data[1] == DESK_DAMAGE) { f.damages++; f.damage_px += desk_get32(m.data + 12) * desk_get32(m.data + 16); }
        if (m.data[1] == DESK_SCROLL) { f.scrolls++; f.scroll_px += desk_get32(m.data + 12) * desk_get32(m.data + 16); }
        for (unsigned k = 0; k < m.fd_count; k++) rt_close(m.fds[k]);
    }
    return f;
}
static void add(struct frame *a, struct frame b)
{ a->cpu_ns += b.cpu_ns; a->damage_px += b.damage_px; a->scroll_px += b.scroll_px; a->damages += b.damages; a->scrolls += b.scrolls; a->renders += b.renders; }
static int worker_busy(void)
{
    struct files_worker *w = app.worker; pthread_mutex_lock(&w->lock);
    int busy = w->busy || w->pending || w->thumb_pending || w->fav_pending; pthread_mutex_unlock(&w->lock); return busy;
}
/* fx-bigfolders round 3: work the window spreads over turns (a sort, a merge, a type-ahead scan, the widest label) */
static int ui_busy(void)
{
    struct du_widget *list = W(&app, W_LIST);
    return app.sort_task.active || app.merge || app.find_pending || app.fit.active ||
           (app.rows_lazy && app.widest_next < app.model.count && (list->view == DU_LIST || list->view == DU_SMALL));
}
static int icons_busy(void)
{ struct du_file_icon_stats s; du_file_icons_snapshot(&s); return s.queued > s.extracted + s.defaults + s.refused + s.stale; }
static double t23_ui_us(const struct frame *f) { return f->cpu_ns / 1000.0 * factor + f->damage_px * 4.0 * T23_UPLOAD_NS_B / 1000.0; }

struct result { double max_turn_us, first_ui_us, first_io_us, first_worker_us; const char *name; double first_us, settled_us, worker_us; struct frame first, total; struct io_count io_w, io_u, io_first; unsigned frames, io_ui_total, waited_for_worker; double start_us, worker_cpu_us; long faults; };
static int quiet_perf;
static double t23_ui_us(const struct frame *f);
static void print_perf(const struct result *rp)
{
    const struct result r = *rp;
    printf("PERF %s first_ui_ms=%.1f first_io_ms=%.1f first_worker_ms=%.1f max_turn_ms=%.1f first_ms=%.1f settled_ms=%.1f click_ms=%.2f worker_io_ms=%.1f worker_cpu_ms=%.2f ui_cpu_ms=%.2f frames=%u damage_kpx=%u scroll_kpx=%u "
           "upload_kib=%u lists=%u entries=%u stats=%u opens=%u reads=%u read_kib=%u writes=%u syncs=%u renames=%u mkdirs=%u ui_io=%u minor_faults=%ld\n",
           r.name, r.first_ui_us / 1000.0, r.first_io_us / 1000.0, r.first_worker_us / 1000.0, r.max_turn_us / 1000.0, r.first_us / 1000.0, r.settled_us / 1000.0, r.start_us / 1000.0, r.worker_us / 1000.0, r.worker_cpu_us / 1000.0, r.total.cpu_ns / 1e6 * factor, r.frames,
           r.total.damage_px / 1000, r.total.scroll_px / 1000, r.total.damage_px * 4 / 1024,
           r.io_w.lists, r.io_w.entries, r.io_w.stats, r.io_w.opens, r.io_w.reads, r.io_w.read_bytes / 1024,
           r.io_w.writes, r.io_w.syncs, r.io_w.renames, r.io_w.mkdirs, r.io_ui_total, r.faults);
}
/* Run one operation to quiescence. `first` is the first frame that shows the
 * new content (the folder's rows, or the animation's next step). */
static struct result measure(const char *name, void (*op)(void *), void *arg, int folder, const char *expect)
{
    struct result r = {.name = name};
    pthread_mutex_lock(&io_lock); memset(&io_ui, 0, sizeof(io_ui)); memset(&io_worker, 0, sizeof(io_worker)); pthread_mutex_unlock(&io_lock);
    if (files_prof_reset) files_prof_reset();
    /* One CPU on the T23: the worker's listing, sort and tree CPU is on the click-to-rows path too. */
    clockid_t worker_clock; assert(!pthread_getcpuclockid(app.worker->thread, &worker_clock));
    struct timespec w0; assert(!clock_gettime(worker_clock, &w0));
    uint64_t host0 = atomic_load(&host_vfs_ns);
    /* filesperf2: process minor page faults of the operation (both threads): the files_scan request
     * and the listings are fresh mappings on this host's malloc (glibc: blocks over 128 KiB are mmap'd),
     * as newlib's top chunk is trimmed and refaulted on the guest. */
    struct rusage ru0; assert(!getrusage(RUSAGE_SELF, &ru0));
    atomic_store(&hold_release, 0);
    uint64_t cpu = clock_ns(CLOCK_THREAD_CPUTIME_ID);
    op(arg);
    struct frame start = {.cpu_ns = clock_ns(CLOCK_THREAD_CPUTIME_ID) - cpu};
    /* A kept folder listing is on screen when the click returns; a cold folder only after the worker's publication.
     * The host worker is far faster than the T23's, so "after the click" is what tells them apart. */
    int at_click = folder && expect && !app.loading && fm_same_path(app.model.path, expect);
    r.start_us = start.cpu_ns / 1000.0 * factor;   /* the click itself: scan request and the loading state */
    uint64_t wall = clock_ns(CLOCK_MONOTONIC), worker_wall = 0;
    int shown = 0; unsigned quiet = 0; double first_worker_cpu_us = 0;
    for (unsigned i = 0; i < 40000 && quiet < 3; i++) {
        int busy = worker_busy() || app.reading || app.loading_hold;   /* fx-explorerperf: no save follows a visit (the record is written when the window closes) */
        if (busy) { struct timespec t = {0, 200000}; nanosleep(&t, NULL); }
        else if (!worker_wall) worker_wall = clock_ns(CLOCK_MONOTONIC) - wall;
        busy |= ui_busy();   /* fx-bigfolders round 3: work spread over turns */
        struct frame f = turn();
        if (f.cpu_ns / 1000.0 * factor > r.max_turn_us) r.max_turn_us = f.cpu_ns / 1000.0 * factor;   /* fx-bigfolders: the longest UI stall */
        if (!shown) { add(&start, f); }
        add(&r.total, f);
        if (f.renders) r.frames++;
        /* A folder operation shows its rows when the model stands on the target and the list is not blanked:
         * the worker's own publication (cold) or a kept listing shown at the click (the folder cache). */
        if (!shown && (!folder || (!app.loading && (expect ? fm_same_path(app.model.path, expect) : !app.reading)))) {
            shown = 1; r.first = start; r.waited_for_worker = !at_click; atomic_store(&hold_release, 1);
            /* filesperf2: the worker's I/O and CPU up to the rows' publication; the history save
             * it does after the rows are shown belongs to the settled figure only. */
            pthread_mutex_lock(&io_lock); r.io_first = io_worker; pthread_mutex_unlock(&io_lock);
            struct timespec wf; assert(!clock_gettime(worker_clock, &wf));
            double ns = (double)(wf.tv_sec - w0.tv_sec) * 1e9 + (double)(wf.tv_nsec - w0.tv_nsec) - (double)(atomic_load(&host_vfs_ns) - host0);
            first_worker_cpu_us = (ns > 0 ? ns : 0) / 1000.0 * factor;
        }
        quiet = !busy && !icons_busy() && !f.renders && !f.damages ? quiet + 1 : 0;
        if (icons_busy()) { struct timespec t = {0, 200000}; nanosleep(&t, NULL); }
    }
    assert(shown && quiet >= 3);
    if (files_prof_dump) files_prof_dump(name);
    struct timespec w1; assert(!clock_gettime(worker_clock, &w1));
    double worker_ns = (double)(w1.tv_sec - w0.tv_sec) * 1e9 + (double)(w1.tv_nsec - w0.tv_nsec) - (double)(atomic_load(&host_vfs_ns) - host0);
    r.worker_cpu_us = (worker_ns > 0 ? worker_ns : 0) / 1000.0 * factor;
    r.io_w = io_worker; r.io_u = io_ui;
    { struct rusage ru1; assert(!getrusage(RUSAGE_SELF, &ru1)); r.faults = ru1.ru_minflt - ru0.ru_minflt; }
    r.worker_us = io_t23_us(&io_worker);
    /* The worker's CPU is small next to its I/O at these sizes; its host wall
     * time (no sleeps on this path) bounds it. */
    r.worker_us += (worker_wall ? worker_wall : 0) / 1000.0 * factor * 0.0;
    r.first_us = t23_ui_us(&r.first) + (folder && r.waited_for_worker ? io_t23_us(&r.io_first) + first_worker_cpu_us : 0) + io_t23_us(&io_ui);
    r.first_ui_us = t23_ui_us(&r.first); r.first_io_us = folder && r.waited_for_worker ? io_t23_us(&r.io_first) : 0; r.first_worker_us = folder && r.waited_for_worker ? first_worker_cpu_us : 0;
    r.settled_us = t23_ui_us(&r.total) + r.worker_us + r.worker_cpu_us + io_t23_us(&io_ui);
    r.io_ui_total = io_ui.lists + io_ui.stats + io_ui.opens + io_ui.reads;
    if (!quiet_perf) print_perf(&r);
    return r;
}

/* ---- operations ---- */
static void op_navigate(void *path) { assert(!files_navigate(&app, path)); }
static void op_back(void *unused) { (void)unused; command(&app, C_BACK); }
static void op_forward(void *unused) { (void)unused; command(&app, C_FORWARD); }
static void op_view(void *view) { set_view(&app, (enum du_view)(intptr_t)view); }
static void op_expand(void *path)
{
    for (unsigned i = 0; i < app.tree_count; i++) if (!strcmp(app.tree[i].path, (const char *)path)) { toggle_node(&app, (int)i); return; }
    assert(!"tree node");
}
static void op_scroll(void *rows)
{
    struct du_widget *list = W(&app, W_LIST);
    struct ciuki_input_event motion = {.type = CIUKI_INPUT_MOTION, .value = list->box.x + list->box.w / 2, .value2 = list->box.y + list->box.h / 2};
    du_input(&ui, &motion);
    struct ciuki_input_event wheel = {.type = CIUKI_INPUT_WHEEL, .value = (int)(intptr_t)rows};
    du_input(&ui, &wheel);
}
static uint64_t input_clock = 1000000000ull;
static void input(unsigned type, unsigned code, int value, int value2)
{
    input_clock += 300000000ull;   /* clicks are never double clicks */
    struct ciuki_input_event e = {.type = type, .code = code, .value = value, .value2 = value2, .monotonic_ns = input_clock};
    du_input(&ui, &e);
}
static void op_click_row(void *index)
{
    struct du_widget *list = W(&app, W_LIST); struct du_rect at = du_list_label(list, (unsigned)(intptr_t)index);
    input(CIUKI_INPUT_MOTION, 0, at.x + at.w / 2, at.y + at.h / 2);
    input(CIUKI_INPUT_BUTTON, 1, 1, 0); input(CIUKI_INPUT_BUTTON, 1, 0, 0);
}
static void op_sort_size(void *unused)
{
    (void)unused;
    struct du_widget *list = W(&app, W_LIST);
    int x = list->box.x + 2 + list->columns[0].width + 12, y = list->box.y + 10;
    input(CIUKI_INPUT_MOTION, 0, x, y); input(CIUKI_INPUT_BUTTON, 1, 1, 0); input(CIUKI_INPUT_BUTTON, 1, 0, 0);
}
/* fx-bigfolders round 4: a double click on the divider at the right of Details column c (the column fit) */
static void op_fit_column(void *column)
{
    struct du_widget *list = W(&app, W_LIST);
    int x = list->box.x + 2 - ((list->list_options & DU_LIST_SCROLL_COLUMNS) ? list->hscroll : 0), y = list->box.y + 10;
    for (unsigned c = 0; c <= (unsigned)(intptr_t)column; c++) x += list->columns[c].width;
    for (int k = 0; k < 2; k++) {
        input_clock += 40000000ull; struct ciuki_input_event m = {.type = CIUKI_INPUT_MOTION, .value = x, .value2 = y, .monotonic_ns = input_clock}; du_input(&ui, &m);
        input_clock += 40000000ull; struct ciuki_input_event p = {.type = CIUKI_INPUT_BUTTON, .code = 1, .value = 1, .monotonic_ns = input_clock}; du_input(&ui, &p);
        input_clock += 40000000ull; struct ciuki_input_event r = {.type = CIUKI_INPUT_BUTTON, .code = 1, .value = 0, .monotonic_ns = input_clock}; du_input(&ui, &r);
    }
    input_clock += 300000000ull;
}
static void op_command(void *id) { command(&app, (int)(intptr_t)id); }
static void op_menu(void *unused)
{
    (void)unused;
    struct du_event e = {.type = DU_EV_KEY, .key = DU_KEY_F10}; (void)e;
    du_menu_open(&ui, 0, 0);
}

static void settle_quiet(void)
{
    for (unsigned i = 0, quiet = 0; i < 40000 && quiet < 3; i++) {
        int busy = worker_busy() || app.reading || app.loading_hold;
        if (busy || icons_busy()) { struct timespec t = {0, 200000}; nanosleep(&t, NULL); }
        busy |= ui_busy();
        struct frame f = turn(); quiet = !busy && !icons_busy() && !f.renders && !f.damages ? quiet + 1 : 0;
    }
}

/* ---- fx-bigfolders fixtures ---- */
#define CAMERA_ENTRIES 10000u
#define BIG_ENTRIES 50000u
static void big_fixtures(void)
{
    time_t when = 1700000000;
    make_dir("/Documents"); make_dir("/Documents/Desktop");   /* the tree's Desktop (a profile folder) */
    make_dir("/Small"); make_dir("/Camera"); make_dir("/Big"); make_dir("/Copy");
    make_dir("/system");   /* fx-explorerperf: the image's machine settings parent; no visit creates it any more */
    for (unsigned i = 0; i < 20; i++) { char p[64]; snprintf(p, sizeof(p), "/Small/note%02u.txt", i); make_file(p, 100 + i, when + i); }
    for (unsigned i = 0; i < CAMERA_ENTRIES; i++) {
        char p[64]; snprintf(p, sizeof(p), i % 10 == 9 ? "/Camera/MVI_%05u.MOV" : "/Camera/IMG_%05u.JPG", i + 1);
        make_file(p, 600000 + rnd() % 4000000, when + (time_t)i * 7);
    }
    /* shuffled creation order: the directory order is not the name order */
    unsigned *order = malloc(BIG_ENTRIES * sizeof(*order)); assert(order);
    for (unsigned i = 0; i < BIG_ENTRIES; i++) order[i] = i;
    for (unsigned i = BIG_ENTRIES - 1; i; i--) { unsigned j = rnd() % (i + 1), t = order[i]; order[i] = order[j]; order[j] = t; }
    static const char *const ext[] = {"dat", "txt", "bin", "log", "jpg", "mp3", "doc", "zip", "001", "html"};
    for (unsigned k = 0; k < BIG_ENTRIES; k++) {
        unsigned i = order[k]; char p[64];
        if (i % 500 == 0) { snprintf(p, sizeof(p), "/Big/folder%05u", i); make_dir(p); continue; }
        snprintf(p, sizeof(p), "/Big/file%05u.%s", i, ext[i % 10]);
        make_file(p, rnd() % 3000000, when - (time_t)(rnd() % 90000000));
    }
    free(order);
}
#include <malloc.h>
static size_t heap_used(void) { struct mallinfo2 mi = mallinfo2(); return mi.uordblks + mi.hblkhd; }
static unsigned repeat_ops;   /* FILES_BIG_REPEAT=n: each scroll operation runs n more times (a profiler's samples) */
static void op_scroll_end(void *unused)
{
    (void)unused;
    struct du_widget *list = W(&app, W_LIST);
    for (unsigned k = 0; k < repeat_ops; k++) {
        int v = list->scroll, h = list->hscroll;
        if (k & 1) du_list_ensure(list, list->count - 1); else { list->scroll = list->hscroll = 0; }
        du_list_scrolled(&ui, list, v, h); du_render(&ui);
    }
    int v = list->scroll, h = list->hscroll;
    du_list_ensure(list, list->count - 1); du_list_scrolled(&ui, list, v, h);
}
static void op_select_all(void *unused) { (void)unused; command(&app, C_SELECT_ALL); }
static uint64_t key_max_ns, key_turn_max_ns;   /* fx-bigfolders round 3: the longest key of op_type and turn between keys (UI steps) */
static void op_type(void *text)
{
    du_focus(&ui, W_LIST); key_max_ns = key_turn_max_ns = 0;
    for (const char *p = text; *p; p++) {
        struct du_event e = {.type = DU_EV_KEY, .ch = (unsigned char)*p};
        uint64_t c = clock_ns(CLOCK_THREAD_CPUTIME_ID); key(&app, &e); c = clock_ns(CLOCK_THREAD_CPUTIME_ID) - c;
        if (c > key_max_ns) key_max_ns = c;
        if (app.find_pending) { struct frame f = turn(); if (f.cpu_ns > key_turn_max_ns) key_turn_max_ns = f.cpu_ns; }   /* the scan goes on between keys */
    }
}
static const char *status_left(void) { return W(&app, W_STATUS)->text; }
static int listed(const char *name)
{
    for (unsigned i = 0; i < app.model.count; i++) if (!strcmp(app.model.entries[i].name, name)) return (int)i;
    return -1;
}
static void check_sorted_by_name(void)
{
    for (unsigned i = 1; i < app.model.count; i++) {
        const struct fm_entry *a = &app.model.entries[i - 1], *b = &app.model.entries[i];
        int dirs = (a->meta.type == FM_DIR) - (b->meta.type == FM_DIR);
        assert(dirs >= 0); if (dirs) continue;
        assert(strcasecmp(a->name, b->name) <= 0);
    }
}
struct guard { char name[96]; double target_ms, guard_ms; double got_ms; };
static struct guard guards[128]; static unsigned guard_count;
static void record(const char *name, double ms, double target_ms, double guard_ms)
{ struct guard *g = &guards[guard_count++]; snprintf(g->name, sizeof(g->name), "%s", name); g->target_ms = target_ms; g->guard_ms = guard_ms; g->got_ms = ms; }
/* fx-bigfolders round 3: the longest single UI step of an operation on the T23 model (the input's own handling, or
 * one turn of the window after it): the lead's target is one frame (16.7 ms). */
static void record_step(const char *what, const char *label, const struct result *r, double extra_us)
{
    char name[160]; snprintf(name, sizeof(name), "step %s (%s)", what, label);
    double us = r->start_us > r->max_turn_us ? r->start_us : r->max_turn_us;
    if (extra_us > us) us = extra_us;
    printf("STEP %s click_ms=%.2f max_turn_ms=%.2f step_ms=%.2f\n", name, r->start_us / 1000.0, r->max_turn_us / 1000.0, us / 1000.0);
    record(name, us / 1000.0, 16.7, 0);
}
/* One folder: cold visit, the views, scrolling, sorting, Select All, type-ahead. */
static void folder_suite(const char *path, unsigned want, const char *label, const char *typed, const char *expect_typed, double scale)
{
    char name[160];
    size_t heap0 = heap_used();
    unsigned partials0 = app.partials_shown;
    W(&app, W_LIST)->view = DU_DETAILS;
    snprintf(name, sizeof(name), "navigate %s (cold)", label);
    atomic_store(&hold_armed, 1);
    struct result r = measure(name, op_navigate, (void *)path, 1, path);
    atomic_store(&hold_armed, 0);
    settle_quiet();
    unsigned partials = app.partials_shown - partials0;
    assert(fm_same_path(app.model.path, path) && !app.filling && !app.loading);
    if (app.model.count != want) { fprintf(stderr, "%s: %u entries listed, %u expected\n", path, app.model.count, want); abort(); }
    assert(W(&app, W_LIST)->count == want);
    check_sorted_by_name();
    char count_text[32]; snprintf(count_text, sizeof(count_text), "%u object(s)", want);
    if (!strstr(status_left(), count_text)) { fprintf(stderr, "status '%s' lacks '%s'\n", status_left(), count_text); abort(); }
    size_t heap1 = heap_used();
    printf("MEM %s entries=%u heap_kib=%zu bytes_per_entry=%.0f partials=%u sizeof_entry=%zu sizeof_row=%zu sizeof_item=%zu\n", label, want,
           (heap1 - heap0) / 1024, (double)(heap1 - heap0) / want, partials, sizeof(struct fm_entry), sizeof(struct files_row), sizeof(struct du_item));
    printf("PASS fx-bigfolders %s: %u entries listed completely, name order, status \"%s\", %u partial listing(s) shown first\n", label, want, status_left(), partials);
    record(name, r.first_us / 1000.0, 100.0 * scale, 0);
    snprintf(name, sizeof(name), "settled %s (cold)", label); record(name, r.settled_us / 1000.0, 0, 0);
    record_step("navigate cold", label, &r, 0);
    /* scrolling: three rows, then to the very end (Details) */
    snprintf(name, sizeof(name), "scroll 3 rows (%s Details)", label);
    struct result s3 = measure(name, op_scroll, (void *)(intptr_t)-1, 0, NULL); record(name, s3.first_us / 1000.0, 16.7, 0);
    record_step("scroll 3 rows", label, &s3, 0);
    snprintf(name, sizeof(name), "scroll to the end (%s Details)", label);
    struct result se = measure(name, op_scroll_end, NULL, 0, NULL); record(name, se.first_us / 1000.0, 16.7, 0);
    record_step("scroll to the end Details", label, &se, 0);
    {   /* the last row is drawn with its texts */
        unsigned last = app.model.count - 1;
        assert(files_row_type(&app,last) && files_row_type(&app,last)[0] && !app.texts[last].pending);
        /* fx-bigfolders round 2 decision 5: formatted texts only for shown rows, a ring of at most 1,024 slots
         * (FILES_TEXT_RING, app.c), whatever the folder's size */
        assert(app.ring_capacity && app.ring_capacity <= 1024u && app.ring_limit <= 1024u);
        struct du_rect row = du_list_row(W(&app, W_LIST), last); assert(row.w > 0 && row.h > 0);
    }
    /* sorting by Size (header click) and back by Name */
    snprintf(name, sizeof(name), "sort by Size (%s)", label);
    struct result sz = measure(name, op_sort_size, NULL, 0, NULL); record(name, sz.settled_us / 1000.0, 0, 0);
    record_step("sort by Size", label, &sz, 0);
    assert(app.model.sort == 1 && !app.sort_task.active);
    for (unsigned i = 1; i < app.model.count; i++) {
        const struct fm_entry *a = &app.model.entries[i - 1], *b = &app.model.entries[i];
        if (a->meta.type == FM_DIR || b->meta.type == FM_DIR) continue;
        assert(app.model.descending ? a->meta.size >= b->meta.size : a->meta.size <= b->meta.size);
    }
    fm_sort(&app.model, 0, 0); files_update(&app); settle_quiet();
    if (want > FILES_LAZY_ROWS) {   /* fx-bigfolders round 3: the list scrolls while a sort runs, and Esc cancels it */
        W(&app, W_LIST)->scroll = 0;
        op_sort_size(NULL); (void)turn();
        assert(app.sort_task.active && app.model.sort == 1);
        int before = W(&app, W_LIST)->scroll;
        op_scroll((void *)(intptr_t)-1); struct frame f = turn();
        assert(W(&app, W_LIST)->scroll > before && f.renders && app.sort_task.active);
        struct du_event esc = {.type = DU_EV_KEY, .key = DU_KEY_ESC}; key(&app, &esc);
        assert(!app.sort_task.active && app.model.sort == 0 && !app.model.descending);
        settle_quiet(); check_sorted_by_name();
        printf("PASS fx-bigfolders %s: the list scrolls while a sort runs (scroll %d -> %d, frame drawn) and Esc cancels it (Name order kept)\n",
               label, before, W(&app, W_LIST)->scroll);
        W(&app, W_LIST)->scroll = 0; files_update(&app); settle_quiet();
    }
    if (want > FILES_LAZY_ROWS) {   /* fx-bigfolders round 4: the Type column fitted to its data over several turns */
        struct du_widget *list = W(&app, W_LIST);
        unsigned type = 0; for (unsigned c = 0; c < list->column_count; c++) if (app.column_keys[c] == 2) type = c;
        assert(type && list->view == DU_DETAILS && (list->list_options & DU_LIST_OWNER_FIT));
        list->columns[type].width = 40; files_update(&app); settle_quiet();
        snprintf(name, sizeof(name), "fit Type column (%s)", label);
        struct result ft = measure(name, op_fit_column, (void *)(intptr_t)type, 0, NULL); record(name, ft.settled_us / 1000.0, 0, 0);
        record_step("fit Type column", label, &ft, 0);
        int fitted = list->columns[type].width;
        assert(!app.fit.active && folder_view(&app)->widths[2] == fitted);
        /* the toolkit's own measure of every row (all of them completed: test only) gives the same width */
        int widest = du_list_text_width(list, type) + 12; if (widest < 24) widest = 24;
        if (fitted != widest) { fprintf(stderr, "fit %s: width %d, every row measured gives %d\n", label, fitted, widest); abort(); }
        printf("PASS fx-bigfolders %s: the Type column fitted to its data in turns (width %d, as measuring every row)\n", label, fitted);
        files_update(&app); settle_quiet();
    }
    /* every view shows the folder: first frame of each */
    static const struct { enum du_view view; const char *name; } views[] = {
        {DU_ICONS, "Large Icons"}, {DU_SMALL, "Small Icons"}, {DU_LIST, "List"}, {DU_THUMBS, "Thumbnails"}, {DU_DETAILS, "Details"}};
    for (unsigned v = 0; v < sizeof(views) / sizeof(*views); v++) {
        snprintf(name, sizeof(name), "view %s (%s)", views[v].name, label);
        struct result rv = measure(name, op_view, (void *)(intptr_t)views[v].view, 0, NULL);
        record(name, rv.first_us / 1000.0, 16.7 * scale, 0);
        record_step(name, label, &rv, 0);
        assert(W(&app, W_LIST)->count == want && W(&app, W_LIST)->view == views[v].view);
        if (views[v].view != DU_DETAILS) {   /* the end of the folder in this view too */
            snprintf(name, sizeof(name), "scroll to the end (%s %s)", label, views[v].name);
            struct result e2 = measure(name, op_scroll_end, NULL, 0, NULL); record(name, e2.first_us / 1000.0, 16.7 * scale, 0);
            record_step(name, label, &e2, 0);
            struct du_rect row = du_list_row(W(&app, W_LIST), want - 1); assert(row.w > 0 && row.h > 0);
            W(&app, W_LIST)->scroll = W(&app, W_LIST)->hscroll = 0;
        }
    }
    if (want > FILES_LAZY_ROWS) {   /* fx-bigfolders round 4: Large Icons with Auto Arrange off (free icon positions) */
        struct result rv = measure("view Large Icons", op_view, (void *)(intptr_t)DU_ICONS, 0, NULL); (void)rv;
        int was = folder_view(&app)->auto_arrange;
        snprintf(name, sizeof(name), "Auto Arrange off (%s)", label);
        struct result off = was ? measure(name, op_command, (void *)(intptr_t)C_AUTO_ARRANGE, 0, NULL) : (struct result){0};
        if (was) record_step("Auto Arrange off (every icon takes its place)", label, &off, 0);
        assert(!folder_view(&app)->auto_arrange && W(&app, W_LIST)->icon_positions);
        snprintf(name, sizeof(name), "scroll 3 rows (%s Large Icons, free)", label);
        struct result fs = measure(name, op_scroll, (void *)(intptr_t)-1, 0, NULL);
        record_step("scroll 3 rows Large Icons free", label, &fs, 0);
        snprintf(name, sizeof(name), "click a row (%s Large Icons, free)", label);
        unsigned row = (unsigned)W(&app, W_LIST)->scroll * 4u + 1u;
        struct result fc = measure(name, op_click_row, (void *)(intptr_t)row, 0, NULL);
        record_step("click a row Large Icons free", label, &fc, 0);
        uint64_t c = clock_ns(CLOCK_THREAD_CPUTIME_ID); files_update(&app); uint64_t d = clock_ns(CLOCK_THREAD_CPUTIME_ID) - c;
        printf("PHASE %s files_update_free_icons_ms=%.2f\n", label, d / 1e6 * factor);
        {   /* the positions index answers as visiting every icon: hit tests over the page and the scroll extent, also after
             * an icon moved far down (its own row) and over another one */
            struct du_widget *list = W(&app, W_LIST);
            for (int moved = 0; moved < 2; moved++) {
                if (moved) {
                    app.model.entries[7].icon_x = 0; app.model.entries[7].icon_y = 68 * 40 + 30;   /* below the page, between rows */
                    app.model.entries[9].icon_x = app.model.entries[2].icon_x; app.model.entries[9].icon_y = app.model.entries[2].icon_y;   /* on another */
                    app.positions_moved++; files_update(&app);
                    list->scroll = 39; files_update(&app);
                }
                struct du_rect body = du_list_body(list); unsigned checked = 0;
                for (int y = body.y; y < body.y + body.h; y += 7) for (int x = body.x; x < body.x + body.w; x += 9) {
                    int with = du_list_hit(list, x, y);
                    list->list_options = (uint8_t)(list->list_options & ~DU_LIST_POSITIONS_INDEX);
                    int without = du_list_hit(list, x, y);
                    struct du_rect b2 = du_list_body(list);
                    list->list_options = (uint8_t)(list->list_options | DU_LIST_POSITIONS_INDEX);
                    struct du_rect b1 = du_list_body(list);
                    if (with != without || b1.w != b2.w) { fprintf(stderr, "positions index: hit (%d,%d) %d, every icon %d\n", x, y, with, without); abort(); }
                    checked++;
                }
                ui.dirty = 1; du_render(&ui);
                printf("PASS fx-bigfolders %s: the positions index hits as every icon does (%u points%s)\n", label, checked, moved ? ", icons moved" : "");
            }
            list->scroll = 0;
        }
        if (was) { command(&app, C_AUTO_ARRANGE); settle_quiet(); }
        fm_select_none(&app.model);
        set_view(&app, DU_DETAILS); W(&app, W_LIST)->scroll = 0; files_update(&app); settle_quiet();
    }
    {   /* phase costs (best of 5, T23 model): where a click on this folder spends its time */
        uint64_t best_update = UINT64_MAX, best_sort_name = UINT64_MAX, best_sort_size = UINT64_MAX, best_render = UINT64_MAX;
        for (unsigned k = 0; k < 5; k++) {
            uint64_t c = clock_ns(CLOCK_THREAD_CPUTIME_ID); files_update(&app); uint64_t d = clock_ns(CLOCK_THREAD_CPUTIME_ID) - c; if (d < best_update) best_update = d;
            c = clock_ns(CLOCK_THREAD_CPUTIME_ID); fm_sort(&app.model, 1, 0); d = clock_ns(CLOCK_THREAD_CPUTIME_ID) - c; if (d < best_sort_size) best_sort_size = d;
            c = clock_ns(CLOCK_THREAD_CPUTIME_ID); fm_sort(&app.model, 0, 0); d = clock_ns(CLOCK_THREAD_CPUTIME_ID) - c; if (d < best_sort_name) best_sort_name = d;
            files_update(&app);
            ui.dirty = 1; c = clock_ns(CLOCK_THREAD_CPUTIME_ID); du_render(&ui); d = clock_ns(CLOCK_THREAD_CPUTIME_ID) - c; if (d < best_render) best_render = d;
        }
        printf("PHASE %s files_update_ms=%.2f fm_sort_size_ms=%.2f fm_sort_name_ms=%.2f render_window_ms=%.2f\n", label,
               best_update / 1e6 * factor, best_sort_size / 1e6 * factor, best_sort_name / 1e6 * factor, best_render / 1e6 * factor);
        settle_quiet();
    }
    /* Select All: every entry, the status bar counts them */
    snprintf(name, sizeof(name), "Select All (%s)", label);
    struct result sa = measure(name, op_select_all, NULL, 0, NULL); record(name, sa.first_us / 1000.0, 50.0 * scale, 0);
    record_step("Select All", label, &sa, 0);
    uint64_t bytes = 0; assert(fm_selected(&app.model, &bytes) == want);
    snprintf(count_text, sizeof(count_text), "%u object(s) selected", want);
    assert(strstr(status_left(), count_text));
    fm_select_none(&app.model); files_update(&app);
    /* type-ahead reaches a row deep in the folder */
    snprintf(name, sizeof(name), "type-ahead \"%s\" (%s)", typed, label);
    app.model.find_length = 0; app.model.find_deadline = 0;
    struct result ta = measure(name, op_type, (void *)typed, 0, NULL); record(name, ta.first_us / 1000.0, 0, 0);
    { struct result k = ta; k.start_us = key_max_ns / 1000.0 * factor; record_step("type-ahead key", label, &k, key_turn_max_ns / 1000.0 * factor); }
    int at = listed(expect_typed); assert(at >= 0);
    if ((int)app.model.active != at) { fprintf(stderr, "type-ahead %s: row %u, want %d (%s)\n", typed, app.model.active, at, expect_typed); abort(); }
    struct du_rect shown = du_list_row(W(&app, W_LIST), (unsigned)at); assert(shown.w > 0 && shown.h > 0);
    printf("PASS fx-bigfolders %s: every view, the end of the folder, Size order, Select All (%u selected), type-ahead to %s\n", label, want, expect_typed);
}
/* Copy, clipboard, drag data and the selection hand-off of every item of the 10,000-entry folder, then delete. */
/* fx-bigfolders round 2: Undo of an operation on 10,000 items, with an earlier level kept. The level is too large for
 * the journal's inline records, so it is spilled to its own file beside the journal; Undo reads it back, removes the
 * 10,000 copies, and the earlier level is still there to undo. */
/* spill files are "<journal leaf>.L<id>" beside the journal (operations.inc); remove: delete them (fixture reset) */
static unsigned undo_spill_files_scan(int remove)
{
    char p[FM_PATH + 64]; assert(!host(fm_session_file(FM_SESSION_DIR), p));
    DIR *dir = opendir(p); if (!dir) return 0;
    char prefix[FM_PATH]; snprintf(prefix, sizeof(prefix), "%s.L", fm_basename(FM_UNDO_FILE));
    unsigned n = 0; struct dirent *de;
    while ((de = readdir(dir))) {
        if (strncmp(de->d_name, prefix, strlen(prefix))) continue;
        n++;
        if (remove) { char f[FM_PATH * 2 + 64]; snprintf(f, sizeof(f), "%s/%s", p, de->d_name); (void)unlink(f); }
    }
    closedir(dir); return n;
}
static unsigned undo_spill_files(void) { return undo_spill_files_scan(0); }
static uint64_t undo_file_size(const char *guest)
{ char p[FM_PATH + 64]; struct stat st; assert(!host(guest, p)); return stat(p, &st) ? 0 : (uint64_t)st.st_size; }
/* The whole host file behind a guest path (malloc'd; *n its size), NULL when it does not exist. */
static unsigned char *undo_file_bytes(const char *guest, size_t *n)
{
    char p[FM_PATH + 64]; assert(!host(guest, p)); FILE *f = fopen(p, "rb"); if (!f) return NULL;
    assert(!fseek(f, 0, SEEK_END)); long size = ftell(f); assert(size >= 0); rewind(f);
    unsigned char *b = malloc((size_t)size + 1); assert(b && fread(b, 1, (size_t)size, f) == (size_t)size);
    fclose(f); *n = (size_t)size; return b;
}
static int undo_same_file(const char *guest, const unsigned char *bytes, size_t n)
{
    size_t m = 0; unsigned char *now = undo_file_bytes(guest, &m);
    int same = now && m == n && !memcmp(now, bytes, n); free(now); return same;
}
#define PRIVATE_UNDO_ITEMS 2000u   /* 2,000 entries are above the journal's 64 KiB of inline records: a spilled level */
/* fx-rtfm round 3, item 0: the area self-test's private Undo context (files --areatest-undo, operations.h
 * fm_undo_private) with fx-bigfolders' rewritten journal. The user's journal holds a spilled level (user_spill,
 * "files.undo.L1"); the private context's own spilled level goes to "areatest.undo.L<n>" in the same personal session
 * folder, Undo reads it back from there, a user-side sweep never removes it, and the private start/exit clear removes
 * the private journal and its spill files only: the user's journal and spill file stay byte-identical. */
static void private_undo_spill(char **paths, struct fm_job *job, const char *user_spill)
{
    char user_journal[FM_PATH]; snprintf(user_journal, sizeof(user_journal), "%s", FM_UNDO_FILE);
    size_t journal_n = 0, spill_n = 0;
    unsigned char *journal = undo_file_bytes(user_journal, &journal_n), *spilled = undo_file_bytes(user_spill, &spill_n);
    assert(journal && spilled && undo_spill_files() == 1);
    fm_undo_private = 1;
    char private_journal[FM_PATH]; snprintf(private_journal, sizeof(private_journal), "%s", FM_UNDO_FILE);
    assert(!strcmp(private_journal, fm_session_file(FM_SESSION_AREATEST_UNDO)) && strcmp(private_journal, user_journal));
    /* the private context starts empty (Files' start), never seeing or clearing the user's spill file */
    assert(!fm_undo_session_start(&vfs) && undo_spill_files() == 0);
    struct fm_undo_log log; assert(fm_undo_load(&vfs, &log) == -ENOENT);
    assert(undo_same_file(user_journal, journal, journal_n) && undo_same_file(user_spill, spilled, spill_n));
    make_dir("/UndoPrivate");
    assert(!fm_job_start(job, &vfs, FM_COPY, paths, PRIVATE_UNDO_ITEMS, "/UndoPrivate")); job->record_undo = 1;
    while (job->state == FM_RUNNING) (void)fm_job_step(job);
    assert(job->state == FM_DONE && job->files == PRIVATE_UNDO_ITEMS && !job->undo_error); fm_job_destroy(job);
    char private_spill[FM_PATH]; snprintf(private_spill, sizeof(private_spill), "%s.L1", private_journal);
    assert(undo_spill_files() == 1 && undo_file_size(private_spill) > (uint64_t)PRIVATE_UNDO_ITEMS * 40);
    assert(!fm_undo_load(&vfs, &log) && log.levels == 1 && log.kind == FM_COPY && log.count == PRIVATE_UNDO_ITEMS);
    fm_undo_free(&log);
    assert(undo_same_file(user_journal, journal, journal_n) && undo_same_file(user_spill, spilled, spill_n));
    /* a second private level, so that the private Undo below leaves a spill file for the exit clear */
    assert(!fm_job_start(job, &vfs, FM_COPY, paths + PRIVATE_UNDO_ITEMS, PRIVATE_UNDO_ITEMS, "/UndoPrivate")); job->record_undo = 1;
    while (job->state == FM_RUNNING) (void)fm_job_step(job);
    assert(job->state == FM_DONE && !job->undo_error); fm_job_destroy(job);
    assert(undo_spill_files() == 2);
    /* a user-side sweep (the user's Files records an operation while the self-test runs) keeps the private spill files */
    fm_undo_private = 0;
    make_dir("/UndoUserSide"); char *one[] = {paths[CAMERA_ENTRIES - 1]};
    assert(!fm_job_start(job, &vfs, FM_COPY, one, 1, "/UndoUserSide")); job->record_undo = 1;
    while (job->state == FM_RUNNING) (void)fm_job_step(job);
    assert(job->state == FM_DONE); fm_job_destroy(job);
    assert(undo_spill_files() == 1 && undo_same_file(user_spill, spilled, spill_n));
    assert(!fm_undo_start(job, &vfs));   /* the user's newest level (that copy) undone: the user's journal is back */
    while (job->state == FM_RUNNING) (void)fm_job_step(job);
    assert(job->state == FM_DONE); fm_job_destroy(job);
    assert(undo_same_file(user_journal, journal, journal_n) && undo_same_file(user_spill, spilled, spill_n));
    fm_undo_private = 1;
    assert(undo_spill_files() == 2 && undo_file_size(private_spill) > 0);
    /* Ctrl+Z in the self-test's Files undoes the newest private level from its own spill file */
    assert(!fm_undo_start(job, &vfs));
    while (job->state == FM_RUNNING) (void)fm_job_step(job);
    assert(job->state == FM_DONE); fm_job_destroy(job);
    char last[FM_PATH]; assert(!fm_join(last, "/UndoPrivate", fm_basename(paths[2 * PRIVATE_UNDO_ITEMS - 1])));
    char first[FM_PATH]; assert(!fm_join(first, "/UndoPrivate", fm_basename(paths[0])));
    char hp[FM_PATH + 64]; struct stat st;
    assert(!host(last, hp) && stat(hp, &st)); assert(!host(first, hp) && !stat(hp, &st));
    assert(undo_spill_files() == 1 && !fm_undo_load(&vfs, &log) && log.levels == 1 && log.count == PRIVATE_UNDO_ITEMS);
    fm_undo_free(&log);
    /* Files' exit (and the next start) clears the private journal and every private spill file */
    assert(!fm_undo_session_start(&vfs));
    assert(undo_spill_files() == 0 && !undo_file_size(private_journal) && !undo_file_size(private_spill));
    assert(!undo_file_size(fm_session_file(FM_SESSION_AREATEST_UNDO_LOCK)));
    fm_undo_private = 0;
    assert(undo_spill_files() == 1);
    assert(undo_same_file(user_journal, journal, journal_n) && undo_same_file(user_spill, spilled, spill_n));
    assert(!undo_file_size(FM_UNDO_LOCK_FILE));
    free(journal); free(spilled);
    printf("PASS fx-rtfm round 3 private Undo with spill files: the self-test's spilled levels in %s.L<n>, undone from there, "
           "kept by a user-side sweep and cleared at exit; the user's journal and %s byte-identical\n",
           fm_basename(private_journal), fm_basename(user_spill));
}
static void undo_big(char **paths, struct fm_job *job)
{
    /* the session directory and its parents in the fixture */
    char dir[FM_PATH]; snprintf(dir, sizeof(dir), "%s", fm_session_file(FM_SESSION_DIR));
    for (char *slash = dir + 1; (slash = strchr(slash, '/')); slash++) { *slash = 0; make_dir(dir); *slash = '/'; }
    make_dir(dir);
    (void)vfs.unlink(NULL, FM_UNDO_FILE); (void)undo_spill_files_scan(1);
    make_dir("/UndoSmall"); make_dir("/UndoCopy");
    char *first[] = {paths[0]};
    assert(!fm_job_start(job, &vfs, FM_COPY, first, 1, "/UndoSmall")); job->record_undo = 1;
    while (job->state == FM_RUNNING) (void)fm_job_step(job);
    assert(job->state == FM_DONE); fm_job_destroy(job);
    uint64_t t0 = clock_ns(CLOCK_MONOTONIC);
    assert(!fm_job_start(job, &vfs, FM_COPY, paths, CAMERA_ENTRIES, "/UndoCopy")); job->record_undo = 1;
    while (job->state == FM_RUNNING) (void)fm_job_step(job);
    assert(job->state == FM_DONE && job->files == CAMERA_ENTRIES && !job->undo_error); fm_job_destroy(job);
    double recorded = (clock_ns(CLOCK_MONOTONIC) - t0) / 1e9;
    uint64_t journal = undo_file_size(FM_UNDO_FILE); unsigned spills = undo_spill_files();
    char spill[FM_PATH]; snprintf(spill, sizeof(spill), "%s.L1", FM_UNDO_FILE); uint64_t spill_bytes = undo_file_size(spill);
    assert(journal && journal < 65536 && spills == 1 && spill_bytes > (uint64_t)CAMERA_ENTRIES * 40);   /* the level is spilled */
    size_t m0 = heap_used();
    struct fm_undo_log log; assert(!fm_undo_load(&vfs, &log));
    size_t m1 = heap_used();
    assert(log.levels == 2 && log.kind == FM_COPY && log.count == CAMERA_ENTRIES);
    char want[FM_PATH]; assert(!fm_join(want, "/UndoCopy", fm_basename(paths[CAMERA_ENTRIES - 1])));
    assert(!strcmp(log.entries[CAMERA_ENTRIES - 1].target, want) && !strcmp(log.entries[CAMERA_ENTRIES - 1].source, paths[CAMERA_ENTRIES - 1]));
    double per_item = (double)(m1 - m0) / CAMERA_ENTRIES;
    fm_undo_free(&log);
    private_undo_spill(paths, job, spill);
    t0 = clock_ns(CLOCK_MONOTONIC);
    assert(!fm_undo_start(job, &vfs));
    while (job->state == FM_RUNNING) (void)fm_job_step(job);
    assert(job->state == FM_DONE); fm_job_destroy(job);
    double undone = (clock_ns(CLOCK_MONOTONIC) - t0) / 1e9;
    char p[FM_PATH + 64]; assert(!host("/UndoCopy", p)); DIR *d = opendir(p); assert(d);
    unsigned left = 0; struct dirent *de; while ((de = readdir(d))) left += de->d_name[0] != '.';
    closedir(d); assert(!left);
    assert(!fm_undo_load(&vfs, &log) && log.levels == 1 && log.count == 1); fm_undo_free(&log);
    assert(undo_spill_files() == 0);   /* the undone level's spill file is gone */
    assert(!fm_undo_start(job, &vfs));
    while (job->state == FM_RUNNING) (void)fm_job_step(job);
    assert(job->state == FM_DONE); fm_job_destroy(job);
    assert(fm_undo_load(&vfs, &log) == -ENOENT && undo_spill_files() == 0);
    printf("PASS fx-bigfolders round 2 Undo of 10,000 items: recorded (journal %llu B, spill file %llu B, %.0f B/item in memory), undone, the earlier level kept and undone (host %.1f s + %.1f s)\n",
           (unsigned long long)journal, (unsigned long long)spill_bytes, per_item, recorded, undone);
}
static void transfer_suite(void)
{
    assert(!files_navigate(&app, "/Camera")); settle_quiet();
    assert(app.model.count == CAMERA_ENTRIES);
    fm_select_all(&app.model, 0);
    char **paths = calloc(CAMERA_ENTRIES, sizeof(*paths)); char *types = calloc(CAMERA_ENTRIES, 1); assert(paths && types);
    for (unsigned i = 0; i < CAMERA_ENTRIES; i++) { paths[i] = malloc(FM_PATH); assert(paths[i] && !fm_entry_path(&app.model, i, paths[i])); types[i] = 'F'; }
    /* the host file clipboard and the drag data object carry every path */
    struct fm_model *clip = calloc(1, sizeof(*clip)); assert(clip); fm_init(clip, &vfs);
    clip->clipboard = calloc(CAMERA_ENTRIES, sizeof(char *)); assert(clip->clipboard);
    for (unsigned i = 0; i < CAMERA_ENTRIES; i++) clip->clipboard[i] = strdup(paths[i]);
    clip->clipboard_count = CAMERA_ENTRIES;
    pthread_mutex_lock(&io_lock); memset(&io_ui, 0, sizeof(io_ui)); pthread_mutex_unlock(&io_lock);
    assert(!fm_clipboard_save(clip)); unsigned writes = io_ui.writes;
    fm_clipboard_clear(clip); assert(!fm_clipboard_load(clip) && clip->clipboard_count == CAMERA_ENTRIES && !strcmp(clip->clipboard[CAMERA_ENTRIES - 1], paths[CAMERA_ENTRIES - 1]));
    unsigned reads = io_ui.reads;
    fm_destroy(clip); free(clip);
    assert(!fm_drag_save(&vfs, paths, types, CAMERA_ENTRIES));
    char **dragged = NULL, *dragged_types = NULL; unsigned dragged_count = 0;
    assert(!fm_drag_load(&vfs, &dragged, &dragged_types, &dragged_count) && dragged_count == CAMERA_ENTRIES && !strcmp(dragged[4321], paths[4321]));
    fm_drag_free(dragged, dragged_types, dragged_count);
    char handoff[FM_PATH]; char **back = NULL; unsigned back_count = 0;
    assert(!fm_shell_selection_write(&vfs, paths, CAMERA_ENTRIES, handoff));
    assert(!fm_shell_selection_read(&vfs, handoff, &back, &back_count) && back_count == CAMERA_ENTRIES && !strcmp(back[9999], paths[9999]));
    for (unsigned i = 0; i < back_count; i++) free(back[i]); free(back);
    printf("PASS fx-bigfolders 10,000 items: clipboard (%u writes, %u reads), drag data object and selection hand-off carry every path\n", writes, reads);
    struct fm_job *job = calloc(1, sizeof(*job)); assert(job);
    undo_big(paths, job);
    /* copy every item, then delete the copies (the transfer engine) */
    uint64_t t0 = clock_ns(CLOCK_MONOTONIC);
    assert(!fm_job_start(job, &vfs, FM_COPY, paths, CAMERA_ENTRIES, "/Copy"));
    while (job->state == FM_RUNNING) (void)fm_job_step(job);
    assert(job->state == FM_DONE && job->files == CAMERA_ENTRIES);
    fm_job_destroy(job);
    char **copies = calloc(CAMERA_ENTRIES, sizeof(*copies)); assert(copies);
    for (unsigned i = 0; i < CAMERA_ENTRIES; i++) { copies[i] = malloc(FM_PATH); assert(copies[i] && !fm_join(copies[i], "/Copy", fm_basename(paths[i]))); }
    /* move every copy into another folder, then delete the moved ones */
    make_dir("/Moved");
    assert(!fm_job_start(job, &vfs, FM_MOVE, copies, CAMERA_ENTRIES, "/Moved"));
    while (job->state == FM_RUNNING) (void)fm_job_step(job);
    assert(job->state == FM_DONE);
    fm_job_destroy(job);
    for (unsigned i = 0; i < CAMERA_ENTRIES; i++) assert(!fm_join(copies[i], "/Moved", fm_basename(paths[i])));
    assert(!fm_job_start(job, &vfs, FM_DELETE, copies, CAMERA_ENTRIES, NULL));
    while (job->state == FM_RUNNING) (void)fm_job_step(job);
    assert(job->state == FM_DONE);
    fm_job_destroy(job); free(job);
    char p[FM_PATH + 64]; assert(!host("/Copy", p)); DIR *dir = opendir(p); assert(dir);
    unsigned left = 0; struct dirent *de; while ((de = readdir(dir))) left += de->d_name[0] != '.';
    closedir(dir); assert(!left);
    assert(!host("/Moved", p)); dir = opendir(p); assert(dir);
    left = 0; while ((de = readdir(dir))) left += de->d_name[0] != '.';
    closedir(dir); assert(!left);
    printf("PASS fx-bigfolders 10,000 items: copied, moved and deleted by the transfer engine (host %.1f s)\n", (clock_ns(CLOCK_MONOTONIC) - t0) / 1e9);
    for (unsigned i = 0; i < CAMERA_ENTRIES; i++) { free(paths[i]); free(copies[i]); }
    free(paths); free(copies); free(types);
    fm_select_none(&app.model); files_update(&app);
}
/* The keyed merge sort (model.c sort_keys) equals the reference order: folders first, the column, then strcasecmp and
 * strcmp of the names, descending reversing all but the folder rule; a stable sort of the same input (random names with
 * mixed case, accents, long common prefixes, equal sizes and dates). */
#include "../../../apps/files/entry_order.h"
struct ref_context { unsigned column; int descending; };
static int ref_order(const void *x, const void *y, const void *context)
{
    const struct fm_entry *a = x, *b = y; const struct ref_context *c = context;
    if ((a->meta.type == FM_DIR) != (b->meta.type == FM_DIR)) return a->meta.type == FM_DIR ? -1 : 1;
    int r = fm_entry_order(a, b, c->column); if (!r) r = fm_entry_order(a, b, 0);
    return c->descending ? -r : r;
}
static void sort_equivalence(void)
{
    static const char *const stems[] = {"file", "File", "FILE", "\xc3\x89t\xc3\xa9", "\xc3\xa9t\xc3\xa9", "a_very_long_common_prefix_", "A_VERY_LONG_COMMON_PREFIX_", "z", "_", "0"};
    unsigned n = 3000;
    struct fm_model *m = calloc(1, sizeof(*m)); assert(m); fm_init(m, &vfs); strcpy(m->path, "/Sort");
    m->entries = fm_entries_resize(NULL, n); assert(m->entries); m->count = m->capacity = n;
    for (unsigned i = 0; i < n; i++) {
        char name[96]; snprintf(name, sizeof(name), "%s%u%s", stems[rnd() % 10], rnd() % 40, rnd() % 3 ? ".txt" : "");
        if (rnd() % 7 == 0) name[0] = (char)(name[0] == 'f' ? 'F' : name[0]);
        memset(&m->entries[i], 0, sizeof(m->entries[i]));
        m->entries[i].name = fm_entries_name(m->entries, name); assert(m->entries[i].name);
        m->entries[i].meta.type = rnd() % 9 == 0 ? FM_DIR : FM_FILE; m->entries[i].meta.size = rnd() % 4; m->entries[i].meta.modified = (int64_t)(rnd() % 5) - 2;
    }
    struct fm_entry *reference = malloc(n * sizeof(*reference)); assert(reference);
    static const unsigned columns[] = {0, 1, 3};
    for (unsigned c = 0; c < 3; c++) for (int d = 0; d < 2; d++) {
        for (unsigned i = n - 1; i; i--) { unsigned j = rnd() % (i + 1); struct fm_entry t = m->entries[i]; m->entries[i] = m->entries[j]; m->entries[j] = t; }
        memcpy(reference, m->entries, n * sizeof(*reference));
        struct ref_context rc = {columns[c], d};
        assert(fm_stable_sort(reference, n, sizeof(*reference), ref_order, &rc));
        /* fx-bigfolders round 3: the sort over several turns (fm_sort_job, odd budgets) gives the same order */
        struct fm_sort_job job; assert(!fm_sort_job_start(&job, m, columns[c], d));
        unsigned steps = 0; int r;
        while (!(r = fm_sort_job_step(&job, m, 7u + steps % 13u))) steps++;
        assert(r == 1 && job.column == columns[c]);
        unsigned *order = malloc(n * sizeof(*order)); assert(order); memcpy(order, job.order, n * sizeof(*order));
        fm_sort_job_free(&job);
        const struct fm_entry **before = malloc(n * sizeof(*before)); assert(before);
        for (unsigned i = 0; i < n; i++) before[i] = &m->entries[i];
        const char **names = malloc(n * sizeof(*names)); assert(names);
        for (unsigned i = 0; i < n; i++) names[i] = before[order[i]]->name;
        fm_sort(m, columns[c], d);
        for (unsigned i = 0; i < n; i++) if (reference[i].name != m->entries[i].name || names[i] != m->entries[i].name) {
            fprintf(stderr, "sort column %u descending %d differs at %u: %s / %s / job %s\n", columns[c], d, i, reference[i].name, m->entries[i].name, names[i]); abort();
        }
        free(order); free(before); free(names);
    }
    free(reference); fm_destroy(m); free(m);
    printf("PASS fx-bigfolders keyed sort: Name, Size and Modified, both directions, equal the reference order on %u mixed names (also sorted over several turns, fm_sort_job)\n", n);
}
/* fx-bigfolders round 2: a folder of FILES_POLL_ENTRIES entries or more is listed again only when its directory-change
 * watch signals (files_poll_due), not on a timer growing with its size. A fake watch stands in for CIUKI_DIR_WATCH. */
static int watch_opens, watch_signal, watch_rearms, watch_closes, watch_fail;
static int w_open(void *c, const char *path) { (void)c; watch_opens++; assert(!strcmp(path, "/Big")); return watch_fail ? -EOPNOTSUPP : 42; }
static int w_changed(void *c, int fd) { (void)c; assert(fd == 42); return watch_signal; }
static int w_rearm(void *c, int fd) { (void)c; assert(fd == 42); watch_signal = 0; watch_rearms++; return 0; }
static void w_close(void *c, int fd) { (void)c; assert(fd == 42); watch_closes++; }
static const struct files_watch_ops fake_watch = {NULL, w_open, w_changed, w_rearm, w_close};
/* 1.1 s pass for the media poll. Its timestamps move back instead of ui.now forward: the toolkit never moves ui.now
 * back to the clock, so a ui.now 40 s ahead would hold every other timer of the window (the history save, ...) until
 * the clock caught up, and the measurements after this suite would never settle. */
static void media_tick(void)
{
    const uint64_t step = 1100000000ull;
    if (app.media_poll_ns > step) app.media_poll_ns -= step;
    if (app.folder_poll_ns > step) app.folder_poll_ns -= step;
    app.media_polled = 0; struct du_event e = {.type = DU_EV_TICK, .id = T_MEDIA}; files_event(&ui, &e, &app); settle_quiet();
}
static void watch_suite(void)
{
    assert(app.model.count == BIG_ENTRIES && !strcmp(app.model.path, "/Big"));
    files_watch_hook = &fake_watch; watch_opens = watch_signal = watch_rearms = watch_closes = 0;
    atomic_store(&watched_lists, 0);
    media_tick();   /* armed, then the folder is listed once more (a change before the watch is not lost) */
    assert(app.watch_armed && watch_opens == 1 && atomic_load(&watched_lists) == 1);
    for (unsigned k = 0; k < 20; k++) media_tick();   /* 22 s without a change: no listing (round 1: one every 13 s) */
    assert(atomic_load(&watched_lists) == 1 && watch_opens == 1);
    make_file("/Big/zz-added.txt", 10, 1700000000);
    watch_signal = 1; media_tick();
    assert(atomic_load(&watched_lists) == 2 && watch_rearms == 1 && app.model.count == BIG_ENTRIES + 1);
    char p[FM_PATH + 64]; assert(!host("/Big/zz-added.txt", p)); assert(!unlink(p));
    media_tick(); media_tick();
    assert(atomic_load(&watched_lists) == 2 && app.model.count == BIG_ENTRIES + 1);   /* not signalled yet: not listed */
    watch_signal = 1; media_tick();
    assert(atomic_load(&watched_lists) == 3 && app.model.count == BIG_ENTRIES && watch_rearms == 2);
    printf("PASS fx-bigfolders round 2 watch: a 50,000-entry folder is listed again only when its directory-change watch signals (3 listings in 26 s, 2 changes)\n");
    /* a folder that cannot be watched falls back to the round-1 period (1 + n / 4,096 s) */
    files_watch_close(&app); watch_closes = 0; watch_fail = 1; app.watch_unavailable_set = 0; atomic_store(&watched_lists, 0);
    media_tick(); unsigned first = atomic_load(&watched_lists);
    for (unsigned k = 0; k < 5; k++) media_tick();
    assert(!app.watch_armed && app.watch_unavailable_set && first == 1 && atomic_load(&watched_lists) == 1);
    for (unsigned k = 0; k < 10; k++) media_tick();
    assert(atomic_load(&watched_lists) == 2);
    printf("PASS fx-bigfolders round 2 watch: an unwatchable folder falls back to a listing every %u s\n", 1u + BIG_ENTRIES / FILES_POLL_ENTRIES);
    watch_fail = 0; app.watch_unavailable_set = 0;
    media_tick(); assert(app.watch_armed && watch_opens == 3);
}
/* ---- fx-bigfolders round 3: a Recycle Bin of 50,000 items ----
 * The host's bin is C:'s legacy RECYCLED (no per-user context): INFO2 in the Windows 95/98/ME layout (recycle.inc
 * rb_save: header version 4, next number, live count, record size 280; records of the original ANSI path, number,
 * drive, FILETIME, size) and the stored items "Dc<number>.<ext>". */
#define BIN_ENTRIES 50000u
static void put32(unsigned char *p, uint32_t v) { p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8); p[2] = (unsigned char)(v >> 16); p[3] = (unsigned char)(v >> 24); }
static void bin_fixture(void)
{
    make_dir("/RECYCLED");
    size_t size = RB_HEADER + (size_t)BIN_ENTRIES * RB_RECORD;
    unsigned char *info = calloc(1, size); assert(info);
    put32(info, 4); put32(info + 4, BIN_ENTRIES + 1); put32(info + 8, BIN_ENTRIES); put32(info + 12, RB_RECORD);
    for (unsigned i = 0; i < BIN_ENTRIES; i++) {
        unsigned char *rec = info + RB_HEADER + (size_t)i * RB_RECORD;
        snprintf((char *)rec, RB_PATH, "C:\\Old\\Folder%02u\\note%05u.%s", i % 37, i, i % 3 ? "txt" : "doc");
        put32(rec + 260, i + 1); put32(rec + 264, 2);
        uint64_t ft = (uint64_t)(1700000000 + (int64_t)(rnd() % 90000000) + 11644473600ll) * 10000000ull;
        put32(rec + 268, (uint32_t)ft); put32(rec + 272, (uint32_t)(ft >> 32));
        unsigned bytes = 100 + rnd() % 4000; put32(rec + 276, bytes);
        char stored[64]; snprintf(stored, sizeof(stored), "/RECYCLED/Dc%u.%s", i + 1, i % 3 ? "txt" : "doc");
        make_file(stored, bytes, 1700000000);
    }
    char p[FM_PATH + 64]; assert(!host("/RECYCLED/INFO2", p));
    int fd = open(p, O_WRONLY | O_CREAT | O_TRUNC, 0644); assert(fd >= 0);
    assert(write(fd, info, size) == (ssize_t)size); assert(!close(fd));
    free(info);
}
static int bw_opens, bw_signal, bw_rearms;
static int bw_open(void *c, const char *path) { (void)c; assert(!strcmp(path, "/RECYCLED")); bw_opens++; return 77; }
static int bw_changed(void *c, int fd) { (void)c; assert(fd == 77); return bw_signal; }
static int bw_rearm(void *c, int fd) { (void)c; assert(fd == 77); bw_signal = 0; bw_rearms++; return 0; }
static void bw_close(void *c, int fd) { (void)c; assert(fd == 77); }
static const struct files_watch_ops bin_watch = {NULL, bw_open, bw_changed, bw_rearm, bw_close};
static void media_tick(void);
static void op_media_poll(void *unused)   /* one media tick, measured (media_tick without its settling) */
{
    (void)unused; const uint64_t step = 1100000000ull;
    if (app.media_poll_ns > step) app.media_poll_ns -= step;
    if (app.folder_poll_ns > step) app.folder_poll_ns -= step;
    app.media_polled = 0; struct du_event e = {.type = DU_EV_TICK, .id = T_MEDIA}; files_event(&ui, &e, &app);
}
static void bin_suite(void)
{
    uint64_t t0 = clock_ns(CLOCK_MONOTONIC);
    bin_fixture();
    printf("FIXTURES Recycle Bin %u items in %.1f s\n", BIN_ENTRIES, (clock_ns(CLOCK_MONOTONIC) - t0) / 1e9);
    W(&app, W_LIST)->view = DU_DETAILS;
    size_t heap0 = heap_used(); unsigned partials0 = app.partials_shown;
    struct result r = measure("navigate Recycle Bin 50,000 (cold)", op_navigate, (void *)FM_RECYCLE, 1, FM_RECYCLE);
    settle_quiet();
    assert(fm_is_recycle(app.model.path) && app.model.count == BIN_ENTRIES && app.model.bin_count == BIN_ENTRIES && !app.filling);
    record("navigate Recycle Bin 50,000 (cold)", r.first_us / 1000.0, 100.0, 0);
    record_step("navigate cold", "Recycle Bin 50,000", &r, 0);
    size_t heap1 = heap_used();
    unsigned partials = app.partials_shown - partials0;
    /* text only for shown rows: the ring is bounded and no row of the bin has a per-row record any more */
    assert(app.rows_lazy && app.ring_capacity <= 1024u && app.ring_limit <= 1024u);
    unsigned formatted = 0; for (unsigned i = 0; i < app.model.count; i++) formatted += app.texts[i].key != 0;
    assert(formatted <= 1024u);
    struct result se = measure("scroll to the end (Recycle Bin 50,000 Details)", op_scroll_end, NULL, 0, NULL);
    record_step("scroll to the end Details", "Recycle Bin 50,000", &se, 0);
    unsigned last = app.model.count - 1; const struct rb_item *item = rb_entry_item(&app.model, &app.model.entries[last]);
    assert(item && !strcmp(app.rows[last].text[0], rb_item_leaf(item)) && !strncmp(app.rows[last].text[1], "C:\\Old\\Folder", 13) && app.rows[last].text[2][0]);
    printf("MEM Recycle Bin 50,000 heap_kib=%zu bytes_per_item=%.0f partials=%u formatted_rows=%u\n", (heap1 - heap0) / 1024, (double)(heap1 - heap0) / BIN_ENTRIES, partials, formatted);
    printf("PASS fx-bigfolders round 3 Recycle Bin: %u items listed (%u partial listing(s) shown first), texts for %u shown rows only, the last row \"%s\" from \"%s\"\n",
           app.model.count, partials, formatted, app.rows[last].text[0], app.rows[last].text[1]);
    /* sorted by a column over several turns, like a folder */
    struct result so = measure("sort (Recycle Bin 50,000)", op_sort_size, NULL, 0, NULL);
    record_step("sort by Original Location", "Recycle Bin 50,000", &so, 0);
    assert(!app.sort_task.active && app.model.count == BIN_ENTRIES);
    /* listed again only when a bin directory's watch signals */
    files_watch_hook = &bin_watch; bw_opens = bw_signal = bw_rearms = 0; atomic_store(&bin_lists, 0);
    media_tick();   /* armed, and listed once after arming */
    assert(app.bin_watch_armed && bw_opens == 1 && atomic_load(&bin_lists) == 1 && app.model.count == BIN_ENTRIES);
    for (unsigned k = 0; k < 5; k++) media_tick();
    assert(atomic_load(&bin_lists) == 1);
    char p[FM_PATH + 64]; assert(!host("/RECYCLED/Dc8.txt", p)); assert(!unlink(p));   /* emptied behind its back */
    bw_signal = 1;
    struct result rl = measure("relist Recycle Bin 50,000 (watch)", op_media_poll, NULL, 0, NULL);
    record_step("relist after a watch signal", "Recycle Bin 50,000", &rl, 0);
    assert(atomic_load(&bin_lists) == 2 && bw_rearms == 1 && app.model.count == BIN_ENTRIES - 1);
    printf("PASS fx-bigfolders round 3 Recycle Bin watch: listed again only when its directory's watch signals (2 listings in 7 ticks, %u items after one went)\n", app.model.count);
    files_watch_close(&app); files_watch_hook = NULL;
    (void)measure("navigate Small", op_navigate, "/Small", 1, "/Small"); settle_quiet();
}
int main(int argc, char **argv)
{
    assert(argc >= 2);
    snprintf(root, sizeof(root), "%s/c", argv[1]); assert(!mkdir(root, 0755));
    ui_thread = pthread_self();
    uint64_t f0 = clock_ns(CLOCK_MONOTONIC);
    big_fixtures();
    printf("FIXTURES %u + %u entries in %.1f s\n", CAMERA_ENTRIES, BIG_ENTRIES, (clock_ns(CLOCK_MONOTONIC) - f0) / 1e9);
    {
        uint64_t batch[9];
        for (unsigned k = 0; k < 9; k++) { uint64_t t0 = thread_ns(); for (unsigned i = 0; i < 200; i++) (void)thread_ns(); batch[k] = (thread_ns() - t0) / 201; }
        for (unsigned i = 0; i < 9; i++) for (unsigned j = i + 1; j < 9; j++) if (batch[j] < batch[i]) { uint64_t t = batch[i]; batch[i] = batch[j]; batch[j] = t; }
        probe_ns = batch[4];
    }
    assert(!du_file_icons_root(root));
    rt_reset();
    assert(!du_window_open_resizable(&window, &ui, 3, 760, 520, "Files", 600, 360));
    struct ciuki_message m; while (rt_pop(&m)) for (unsigned k = 0; k < m.fd_count; k++) rt_close(m.fds[k]);
    assert(!du_file_icons_start(ui.wake, ui.wake_ctx));
    assert(!files_setup(&app, &ui, &vfs, "/Small"));
    window.configured = 1;
    factor = getenv("FILES_PERF_SCALE") ? strtod(getenv("FILES_PERF_SCALE"), NULL) : T23_CPU_SCALE;
    repeat_ops = getenv("FILES_BIG_REPEAT") ? (unsigned)atoi(getenv("FILES_BIG_REPEAT")) : 0;
    settle_quiet();
    quiet_perf = 0;
    printf("CALIBRATION factor=%.1f clock_probe_ns=%llu\n", factor, (unsigned long long)probe_ns);
    sort_equivalence();
    for (int k = getenv("FILES_BIG_NAV_LOOP") ? atoi(getenv("FILES_BIG_NAV_LOOP")) : 0; k > 0; k--) {   /* profiler samples */
        atomic_store(&hold_armed, 1); (void)measure("loop navigate Camera", op_navigate, "/Camera", 1, "/Camera"); atomic_store(&hold_armed, 0); settle_quiet();
        (void)measure("loop navigate Small", op_navigate, "/Small", 1, "/Small"); settle_quiet();
        (void)measure("loop navigate Big", op_navigate, "/Big", 1, "/Big"); settle_quiet();
        (void)measure("loop navigate Small", op_navigate, "/Small", 1, "/Small"); settle_quiet();
    }
    folder_suite("/Camera", CAMERA_ENTRIES, "Camera 10,000", "IMG_0999", "IMG_09991.JPG", 1.0);
    (void)measure("navigate Small", op_navigate, "/Small", 1, "/Small"); settle_quiet();
    folder_suite("/Big", BIG_ENTRIES, "Big 50,000", "file4321", "file43210.dat", 1.0);
    {   /* leaving the large folder: it is not kept in the folder cache (FILES_FOLDER_CACHE_ENTRIES) and the memory goes */
        size_t before = heap_used();
        (void)measure("navigate Small", op_navigate, "/Small", 1, "/Small"); settle_quiet();
        size_t after = heap_used();
        printf("MEM leave Big 50,000 freed_kib=%zd\n", (ssize_t)(before - after) / 1024);
        for (unsigned i = 0; i < FILES_FOLDER_CACHE; i++) assert(!app.folder_cache[i].entries || app.folder_cache[i].count <= FILES_FOLDER_CACHE_ENTRIES);
    }
    {   /* a request that cancels the filling scan: the folder is still listed completely afterwards */
        assert(!files_navigate(&app, "/Big"));
        for (unsigned i = 0; i < 40000 && !app.filling && app.loading; i++) { struct timespec t = {0, 100000}; nanosleep(&t, NULL); (void)turn(); }
        int was_filling = app.filling;
        if (was_filling) (void)scan_submit(&app, SCAN_COMPLETE, "/Big/file1", 0);   /* address-bar completion cancels the scan */
        settle_quiet();
        for (unsigned k = 0; k < 6 && app.filling; k++) {   /* the next media tick lists it again */
            ui.now += 1100000000ull; struct du_event e = {.type = DU_EV_TICK, .id = T_MEDIA}; files_event(&ui, &e, &app); settle_quiet();
        }
        assert(!app.filling && app.model.count == BIG_ENTRIES);
        printf("PASS fx-bigfolders a cancelled filling scan (%s) completes on the next media tick: %u entries\n", was_filling ? "cancelled while filling" : "finished before the cancel", app.model.count);
        watch_suite();
        (void)measure("navigate Small", op_navigate, "/Small", 1, "/Small"); settle_quiet();
        media_tick();
        assert(!app.watch_armed && watch_closes == 1);   /* a small folder shown: the watch is closed */
        files_watch_hook = NULL;
        printf("PASS fx-bigfolders round 2: the watch closes when a small folder is shown\n");
    }
    bin_suite();
    transfer_suite();
    int fail = 0;
    for (unsigned i = 0; i < guard_count; i++) {
        const struct guard *g = &guards[i];
        if (g->target_ms > 0) printf("%s target %s first_ms=%.1f limit_ms=%.1f\n", g->got_ms <= g->target_ms ? "PASS" : "GAP", g->name, g->got_ms, g->target_ms);
        else printf("INFO %s ms=%.1f\n", g->name, g->got_ms);
        if (g->guard_ms > 0) { int ok = g->got_ms <= g->guard_ms; printf("%s guard %s first_ms=%.1f limit_ms=%.1f\n", ok ? "PASS" : "FAIL", g->name, g->got_ms, g->guard_ms); fail |= !ok; }
    }
    du_file_icons_stop();
    files_destroy(&app); du_window_destroy(&window);
    return argc > 2 && !strcmp(argv[2], "--strict") ? fail : 0;
}
