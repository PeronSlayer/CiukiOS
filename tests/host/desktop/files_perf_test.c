/* SPDX-License-Identifier: MIT
 * fx-area-shell / filesperf: T23 timing twin of a Files folder change and of
 * every Files animation (tree expand, view switch, progress, Back/Forward).
 *
 * The production Files controller, worker, toolkit renderer and window
 * transport run natively over real-size fixture folders on the host disk:
 * C:\ (the image's root plus the MS-DOS files), C:\WINDOWS\SYSTEM (1,100
 * entries, the Windows 98 SE mix of libraries, drivers, VxDs, programs and
 * control panels) and My Documents. Every VFS call is counted by thread and
 * kind; every DESK_DAMAGE/DESK_SCROLL the window sends is measured. Host CPU
 * is measured per phase on this machine and converted to the T23 by a
 * factor calibrated on the trial's own first-frame record (boot-000030,
 * pid=90: [deskui] first-frame render_us=75000 for the 760x520 Files window,
 * Computer view); I/O is charged at the T23 rates already used by
 * t23_cpu_model_test.c (directory open 1 ms, 2 us per entry, f1-93b) and by
 * the trial log (a committed write: 11 ms median of the files#203 barriers,
 * files-2106.log), LFB/surface bytes at 7.46 ns/B (134 MB/s, f4-20).
 *
 *   files_perf_test <scratch> [--before]
 * prints one "PERF" line per operation and "PASS"/"FAIL" budget lines. */
#include "replay_base.h"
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
static int emit_counted(const char *name, const struct fm_meta *meta, void *arg)
{
    struct emit_count *e = arg; COUNT(entries, 1); uint64_t t0 = thread_ns(); int r = e->emit(name, meta, e->arg);
    uint64_t spent = thread_ns() - t0; callback_ns += spent > probe_ns ? spent - probe_ns : 0; return r;
}
static int trace_io;   /* FILES_PERF_TRACE=1: print every worker VFS path operation */
#define TRACE(kind, path) do { if (trace_io && !pthread_equal(pthread_self(), ui_thread)) fprintf(stderr, "  io %s %s\n", kind, path); } while (0)
static int v_list(void *ctx, const char *path, unsigned flags, fm_emit emit, void *arg)
{
    char p[FM_PATH + 64]; int r = host(path, p); if (r) return r; COUNT(lists, 1); TRACE("list", path);
    struct emit_count e = {emit, arg};
    uint64_t t0 = thread_ns(); callback_ns = 0;
    r = fm_native_vfs()->list(ctx, p, flags | FM_LIST_METADATA, emit_counted, &e);
    atomic_fetch_add(&host_vfs_ns, thread_ns() - t0 - callback_ns);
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
                                  NULL, NULL, NULL, NULL, NULL};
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
static void fixtures(void)
{
    time_t when = 1700000000;
    make_dir("/Documents"); make_dir("/Games"); make_dir("/Program Files"); make_dir("/Programs"); make_dir("/System");
    make_dir("/Windows"); make_dir("/Windows/System"); make_dir("/Windows/Fonts"); make_dir("/Windows/Command");
    static const char *const dos[] = {"AUTOEXEC.BAT", "CONFIG.SYS", "COMMAND.COM", "IO.SYS", "MSDOS.SYS", "BOOTLOG.TXT",
                                      "SCANDISK.LOG", "SETUPLOG.TXT", "DETLOG.TXT", "NETLOG.TXT"};
    for (unsigned i = 0; i < sizeof(dos) / sizeof(*dos); i++) {
        char p[64]; snprintf(p, sizeof(p), "/%s", dos[i]); make_file(p, 200 + rnd() % 90000, when + i);
    }
    for (unsigned i = 0; i < 60; i++) {   /* C:\WINDOWS itself: programs, ini, logs */
        static const char *const ext[] = {"exe", "ini", "txt", "log", "bmp", "dll", "inf", "hlp"};
        char p[64]; snprintf(p, sizeof(p), "/Windows/win%03u.%s", i, ext[i % 8]); make_file(p, 1000 + rnd() % 300000, when + i);
    }
    static const char *const sub[] = {"IOSUBSYS", "VMM32", "COLOR", "ShellExt", "VIEWERS", "Macromed", "PRECOPY"};
    for (unsigned i = 0; i < sizeof(sub) / sizeof(*sub); i++) { char p[64]; snprintf(p, sizeof(p), "/Windows/System/%s", sub[i]); make_dir(p); system_count++; }
    static const char *const stem[] = {"ole", "shell", "comm", "user", "gdi", "msvc", "mfc", "win", "rpc", "net", "vfw", "msacm", "dsound",
                                        "ddraw", "d3d", "mci", "wav", "mid", "crypt", "secur", "imag", "url", "wsock", "tapi", "kern",
                                        "advapi", "ver", "lz", "comdlg", "mpr", "odbc", "jet", "vb", "oleaut", "msvcrt", "riched"};
    for (unsigned k = 0; k < sizeof(system_mix) / sizeof(*system_mix); k++)
        for (unsigned i = 0; i < system_mix[k].count; i++) {
            char p[96]; snprintf(p, sizeof(p), "/Windows/System/%s%u%c.%s", stem[rnd() % (sizeof(stem) / sizeof(*stem))], i,
                                 'a' + (char)(k % 26), system_mix[k].ext);
            make_file(p, 2048 + rnd() % 900000, when - (time_t)(rnd() % 50000000)); system_count++;
        }
    /* My Documents: the image's folders and a user's ordinary mix. */
    static const char *const docs[] = {"Desktop", "Music", "Pictures", "NetSurf", "Developer", "My Webs"};
    for (unsigned i = 0; i < sizeof(docs) / sizeof(*docs); i++) { char p[64]; snprintf(p, sizeof(p), "/Documents/%s", docs[i]); make_dir(p); }
    static const char *const kinds[] = {"txt", "doc", "bmp", "jpg", "mp3", "wav", "htm", "zip", "rtf", "xls"};
    for (unsigned i = 0; i < 40; i++) { char p[64]; snprintf(p, sizeof(p), "/Documents/Letter %02u.%s", i, kinds[i % 10]); make_file(p, 500 + rnd() % 2000000, when + i * 3600); }
}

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
static int icons_busy(void)
{ struct du_file_icon_stats s; du_file_icons_snapshot(&s); return s.queued > s.extracted + s.defaults + s.refused + s.stale; }
static double t23_ui_us(const struct frame *f) { return f->cpu_ns / 1000.0 * factor + f->damage_px * 4.0 * T23_UPLOAD_NS_B / 1000.0; }

struct result { const char *name; double first_us, settled_us, worker_us; struct frame first, total; struct io_count io_w, io_u, io_first; unsigned frames, io_ui_total, waited_for_worker; double start_us, worker_cpu_us; long faults; };
static int quiet_perf;
static double t23_ui_us(const struct frame *f);
static void print_perf(const struct result *rp)
{
    const struct result r = *rp;
    printf("PERF %s first_ms=%.1f settled_ms=%.1f click_ms=%.2f worker_io_ms=%.1f worker_cpu_ms=%.2f ui_cpu_ms=%.2f frames=%u damage_kpx=%u scroll_kpx=%u "
           "upload_kib=%u lists=%u entries=%u stats=%u opens=%u reads=%u read_kib=%u writes=%u syncs=%u renames=%u mkdirs=%u ui_io=%u minor_faults=%ld\n",
           r.name, r.first_us / 1000.0, r.settled_us / 1000.0, r.start_us / 1000.0, r.worker_us / 1000.0, r.worker_cpu_us / 1000.0, r.total.cpu_ns / 1e6 * factor, r.frames,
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
    uint64_t cpu = clock_ns(CLOCK_THREAD_CPUTIME_ID);
    op(arg);
    struct frame start = {.cpu_ns = clock_ns(CLOCK_THREAD_CPUTIME_ID) - cpu};
    /* A kept folder listing is on screen when the click returns; a cold folder only after the worker's publication.
     * The host worker is far faster than the T23's, so "after the click" is what tells them apart. */
    int at_click = folder && expect && !app.loading && fm_same_path(app.model.path, expect);
    r.start_us = start.cpu_ns / 1000.0 * factor;   /* the click itself: scan request and the loading state */
    uint64_t wall = clock_ns(CLOCK_MONOTONIC), worker_wall = 0;
    int shown = 0; unsigned quiet = 0; double first_worker_cpu_us = 0;
    for (unsigned i = 0; i < 4000 && quiet < 3; i++) {
        int busy = worker_busy() || app.reading || app.navigation_dirty || app.loading_hold;   /* filesperf2: the history save follows the rows */
        if (busy) { struct timespec t = {0, 200000}; nanosleep(&t, NULL); }
        else if (!worker_wall) worker_wall = clock_ns(CLOCK_MONOTONIC) - wall;
        struct frame f = turn();
        if (!shown) { add(&start, f); }
        add(&r.total, f);
        if (f.renders) r.frames++;
        /* A folder operation shows its rows when the model stands on the target and the list is not blanked:
         * the worker's own publication (cold) or a kept listing shown at the click (the folder cache). */
        if (!shown && (!folder || (!app.loading && (expect ? fm_same_path(app.model.path, expect) : !app.reading)))) {
            shown = 1; r.first = start; r.waited_for_worker = !at_click;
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
static void op_menu(void *unused)
{
    (void)unused;
    struct du_event e = {.type = DU_EV_KEY, .key = DU_KEY_F10}; (void)e;
    du_menu_open(&ui, 0, 0);
}

static void settle_quiet(void)
{
    for (unsigned i = 0, quiet = 0; i < 4000 && quiet < 3; i++) {
        int busy = worker_busy() || app.reading || app.navigation_dirty || app.loading_hold;
        if (busy || icons_busy()) { struct timespec t = {0, 200000}; nanosleep(&t, NULL); }
        struct frame f = turn(); quiet = !busy && !icons_busy() && !f.renders && !f.damages ? quiet + 1 : 0;
    }
}
static struct files_cached_folder *kept_slot(const char *path)
{
    for (unsigned i = 0; i < FILES_FOLDER_CACHE; i++) if (app.folder_cache[i].entries && fm_same_path(app.folder_cache[i].path, path)) return &app.folder_cache[i];
    return NULL;
}
/* filesperf5 phase: every row of the shown folder carries a width for the current font, as a kept folder's rows do. */
static void a5_prepare_rows(unsigned n)
{
    struct du_widget *list = W(&app, W_LIST);
    app.label_key = desk_text_metrics_key(desk_theme->font_ui);
    for (unsigned i = 0; i < n && i < app.text_capacity; i++) { app.texts[i].label_ok = 1; app.texts[i].label_width = (uint16_t)du_text_width(list->items[i].text[0]); }
}
int main(int argc, char **argv)
{
    assert(argc >= 2);
    snprintf(root, sizeof(root), "%s/c", argv[1]); assert(!mkdir(root, 0755));
    ui_thread = pthread_self();
    fixtures();
    trace_io = getenv("FILES_PERF_TRACE") != NULL;
    {   /* the clock read's own cost (median of 9 batches of 200): see probe_ns */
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

    /* Calibration: the first frame of the Computer view, as the trial measured it. */
    assert(!files_setup(&app, &ui, &vfs, FM_COMPUTER));
    window.configured = 1;
    for (unsigned i = 0; i < 4000 && (app.reading || worker_busy()); i++) { struct timespec t = {0, 500000}; nanosleep(&t, NULL); du_tick(&ui, ui.now); }
    scan_poll(&app);
    ui.dirty = 1;
    uint64_t best = UINT64_MAX;
    for (unsigned k = 0; k < 9; k++) {   /* the median-free minimum: the host's noise only adds */
        ui.dirty = 1; uint64_t c = clock_ns(CLOCK_THREAD_CPUTIME_ID); du_render(&ui);
        uint64_t spent = clock_ns(CLOCK_THREAD_CPUTIME_ID) - c; if (spent < best) best = spent;
    }
    factor = getenv("FILES_PERF_SCALE") ? strtod(getenv("FILES_PERF_SCALE"), NULL) : T23_CPU_SCALE;
    printf("CALIBRATION host_first_frame_render_us=%.1f t23_first_frame_render_us=%.0f trial_ratio=%.0f factor=%.1f clock_probe_ns=%llu\n",
           best / 1000.0, T23_FIRST_FRAME_RENDER_US, T23_FIRST_FRAME_RENDER_US / (best / 1000.0), factor, (unsigned long long)probe_ns);
    (void)turn();
    /* filesperf2: the Computer visit's history is saved on the turn after its rows; let that finish
     * before the first measured click (no user clicks within that millisecond). */
    for (unsigned i = 0, quiet = 0; i < 4000 && quiet < 3; i++) {
        struct timespec t = {0, 500000}; nanosleep(&t, NULL);
        struct frame f = turn(); quiet = !worker_busy() && !app.reading && !app.navigation_dirty && !f.renders ? quiet + 1 : 0;
    }

    W(&app, W_LIST)->view = DU_DETAILS;
    /* FILES_PERF_LOOP=n: repeat the SYSTEM/Documents/view cycle n times first so a sampling
     * profiler (gprof) has enough ticks; the measured table below is unaffected. */
    for (unsigned k = getenv("FILES_PERF_LOOP") ? (unsigned)atoi(getenv("FILES_PERF_LOOP")) : 0; k; k--) {
        (void)measure("loop SYSTEM", op_navigate, "/Windows/System", 1, "/Windows/System"); (void)measure("loop Documents", op_navigate, "/Documents", 1, "/Documents");
        (void)measure("loop view", op_view, (void *)(intptr_t)DU_ICONS, 0, NULL); (void)measure("loop view", op_view, (void *)(intptr_t)DU_DETAILS, 0, NULL);
    }
    /* The operation table runs FILES_PERF_PASSES times (default 3); an operation keeps its best pass, which
     * removes this host's scheduling noise. "(cold)" rows are the first visit of a folder: only pass 1 is a
     * cold visit, so they keep pass 1 and the later passes just rebuild the state they need. */
    static const struct { const char *name; void (*op)(void *); void *arg; int folder; const char *expect; } table[] = {
        {"navigate C: (cold)", op_navigate, "/", 1, "/"},
        {"navigate C:\\WINDOWS (cold)", op_navigate, "/Windows", 1, "/Windows"},
        {"navigate C:\\WINDOWS\\SYSTEM (cold)", op_navigate, "/Windows/System", 1, "/Windows/System"},
        {"back to C:\\WINDOWS (cached)", op_back, NULL, 1, "/Windows"},
        {"forward to C:\\WINDOWS\\SYSTEM (cached)", op_forward, NULL, 1, "/Windows/System"},
        {"navigate My Documents (cold)", op_navigate, "/Documents", 1, "/Documents"},
        {"navigate C: (cached)", op_navigate, "/", 1, "/"},
        {"navigate My Documents (cached)", op_navigate, "/Documents", 1, "/Documents"},
        {"navigate C:\\WINDOWS\\SYSTEM (cached)", op_navigate, "/Windows/System", 1, "/Windows/System"},
        {"view Large Icons (SYSTEM)", op_view, (void *)(intptr_t)DU_ICONS, 0, NULL},
        {"view List (SYSTEM)", op_view, (void *)(intptr_t)DU_LIST, 0, NULL},
        {"view Details (SYSTEM)", op_view, (void *)(intptr_t)DU_DETAILS, 0, NULL},
        {"scroll 3 rows (SYSTEM Details)", op_scroll, (void *)(intptr_t)-1, 0, NULL},
        {"select one row (click)", op_click_row, (void *)(intptr_t)7, 0, NULL},
        {"sort by Size (header click)", op_sort_size, NULL, 0, NULL},
        {"tree expand C:\\WINDOWS", op_expand, "/Windows", 0, NULL},
        {"menu open (animation)", op_menu, NULL, 0, NULL},
    };
    enum { OPS = sizeof(table) / sizeof(*table) };
    struct result r[OPS]; unsigned n = OPS, passes = getenv("FILES_PERF_PASSES") ? (unsigned)atoi(getenv("FILES_PERF_PASSES")) : 3;
    quiet_perf = 1;
    for (unsigned pass = 0; pass < passes; pass++) {
        for (unsigned i = 0; i < OPS; i++) {
            if (table[i].op == op_expand && pass) { app.tree_dirty = 1; }   /* the node is already open: collapse it for the repeat */
            struct result got = measure(table[i].name, table[i].op, table[i].arg, table[i].folder, table[i].expect);
            int cold = strstr(table[i].name, "(cold)") != NULL;
            if (!pass || (!cold && got.first_us < r[i].first_us)) r[i] = got;
            if (table[i].op == op_menu) { du_menu_close(&ui); (void)turn(); }
        }
    }
    quiet_perf = 0;
    for (unsigned i = 0; i < OPS; i++) print_perf(&r[i]);

    /* Phase costs on the largest folder (best of 25 on this host, then x factor): where a rebuild spends its time. */
    {
        (void)measure("phase setup SYSTEM", op_navigate, "/Windows/System", 1, "/Windows/System");
        W(&app, W_LIST)->view = DU_DETAILS; files_update(&app); (void)turn();
        uint64_t best_update = UINT64_MAX, best_layout = UINT64_MAX, best_full = UINT64_MAX, best_list = UINT64_MAX, best_cold = UINT64_MAX;
        for (unsigned k = 0; k < 25; k++) {
            /* filesperf3: a first formatting of the folder's rows (every row key cleared, as a cold visit's publication) */
            for (unsigned i = 0; i < app.text_capacity; i++) app.texts[i].key = app.texts[i].pending = 0;
            uint64_t c0 = clock_ns(CLOCK_THREAD_CPUTIME_ID); files_update(&app); uint64_t d0 = clock_ns(CLOCK_THREAD_CPUTIME_ID) - c0; if (d0 < best_cold) best_cold = d0;
            uint64_t c = clock_ns(CLOCK_THREAD_CPUTIME_ID); files_update(&app); uint64_t d = clock_ns(CLOCK_THREAD_CPUTIME_ID) - c; if (d < best_update) best_update = d;
            c = clock_ns(CLOCK_THREAD_CPUTIME_ID); files_layout(&app); d = clock_ns(CLOCK_THREAD_CPUTIME_ID) - c; if (d < best_layout) best_layout = d;
            ui.dirty = 1; c = clock_ns(CLOCK_THREAD_CPUTIME_ID); du_render(&ui); d = clock_ns(CLOCK_THREAD_CPUTIME_ID) - c; if (d < best_full) best_full = d;
            du_invalidate(&ui, W(&app, W_LIST)->box); c = clock_ns(CLOCK_THREAD_CPUTIME_ID); du_render(&ui); d = clock_ns(CLOCK_THREAD_CPUTIME_ID) - c; if (d < best_list) best_list = d;
        }
        /* The listing arrives in directory order: sort a shuffled copy of the entries (best of 9). */
        uint64_t best_sort = UINT64_MAX;
        struct fm_entry *keep = malloc(app.model.count * sizeof(*keep)); assert(keep);
        memcpy(keep, app.model.entries, app.model.count * sizeof(*keep));
        for (unsigned k = 0; k < 9; k++) {
            for (unsigned i = app.model.count - 1; i; i--) { unsigned j = rnd() % (i + 1); struct fm_entry t = app.model.entries[i]; app.model.entries[i] = app.model.entries[j]; app.model.entries[j] = t; }
            uint64_t c = clock_ns(CLOCK_THREAD_CPUTIME_ID); fm_sort(&app.model, app.model.sort, app.model.descending); uint64_t d = clock_ns(CLOCK_THREAD_CPUTIME_ID) - c; if (d < best_sort) best_sort = d;
        }
        memcpy(app.model.entries, keep, app.model.count * sizeof(*keep)); free(keep);
        printf("PHASE SYSTEM(%u rows) fm_sort_ms=%.2f\n", app.model.count, best_sort / 1e6 * factor);
        printf("PHASE SYSTEM(%u rows, Details) files_update_first_ms=%.2f files_update_ms=%.2f files_layout_ms=%.2f render_full_window_ms=%.2f render_list_only_ms=%.2f\n", app.model.count,
               best_cold / 1e6 * factor, best_update / 1e6 * factor, best_layout / 1e6 * factor, best_full / 1e6 * factor, best_list / 1e6 * factor);
    }
    /* filesperf3: the virtual list (LVN_GETDISPINFO style). A first formatting formats the first pages only; the
     * list formats a row when it draws it, the column auto-fit (du_list_text_width) formats every row; a row the
     * list formatted equals the eagerly formatted one. */
    {
        struct du_widget *list = W(&app, W_LIST); list->view = DU_DETAILS; list->scroll = 0;
        for (unsigned i = 0; i < app.text_capacity; i++) app.texts[i].key = app.texts[i].pending = 0;
        files_update(&app);
        unsigned pending = 0; for (unsigned i = 0; i < app.model.count; i++) pending += app.texts[i].pending != 0;
        assert(app.model.count > 2 * FILES_EAGER_ROWS && pending == app.model.count - FILES_EAGER_ROWS);
        unsigned last = app.model.count - 1;
        assert(app.texts[last].pending && !files_row_type(&app,last)[0] && app.rows[last].icon16);
        list->scroll = (int)last; ui.dirty = 1; du_render(&ui);
        assert(!app.texts[last].pending && files_row_type(&app,last)[0] && app.texts[last].key);
        char drawn[260]; snprintf(drawn, sizeof(drawn), "%s", files_row_type(&app,last));   /* fx-bigfolders: type is an interned pointer */
        (void)du_list_text_width(list, 2);
        /* fx-bigfolders round 2 decision 5: the auto-fit formats every row to measure it, but texts are kept only for
         * the rows of a bounded ring (1,024 slots, more than any page shows): the others wait again, with their key */
        unsigned held = 0; pending = 0;
        for (unsigned i = 0; i < app.model.count; i++) { pending += app.texts[i].pending != 0; held += app.texts[i].slot != 0; }
        assert(held && held <= 1024u && held + pending == app.model.count);
        list->scroll = 0; files_update(&app);
        list->item_shown(list, last, list->item_ctx);   /* shown again: formatted again, the same texts */
        assert(!strcmp(drawn, files_row_type(&app,last)));
        printf("PASS filesperf3 virtual list: %u rows, %u formatted at once, a drawn row and the auto-fit format the rest (texts kept for %u shown rows)\n", app.model.count, FILES_EAGER_ROWS, held);
    }
    /* filesperf4: the List view keeps each label's width (DU_LIST_LABEL_CACHE) and files_update drops them whenever a row
     * is formatted again. The layout of the cached list always equals an uncached twin of the same widget: after a
     * selection click, and after the labels of the widest names change under the very same pointers (the stale
     * case of the toolkit contract). */
    {
        struct du_widget *list = W(&app, W_LIST); list->view = DU_LIST; list->scroll = 0; list->hscroll = 0;
        assert(list->list_options & DU_LIST_LABEL_CACHE);
        files_update(&app); du_render(&ui);
        unsigned n = app.model.count; assert(n > 200);
        struct du_widget twin = *list; twin.list_options &= (uint8_t)~DU_LIST_LABEL_CACHE;
        #define SAME_LAYOUT(what) do { twin = *list; twin.list_options &= (uint8_t)~DU_LIST_LABEL_CACHE; \
            for (unsigned at = 0; at < n; at += 37) { struct du_rect x = du_list_row(list, at), y = du_list_row(&twin, at); \
                if (memcmp(&x, &y, sizeof(x))) { fprintf(stderr, "list layout differs (%s) at %u: %d,%d vs %d,%d\n", what, at, x.x, x.y, y.x, y.y); abort(); } } \
            assert(du_list_page(list) == du_list_page(&twin)); } while (0)
        SAME_LAYOUT("first");
        struct du_rect before = du_list_row(list, 60);
        fm_select(&app.model, 5, 0); files_update(&app); SAME_LAYOUT("selection");
        struct du_rect again = du_list_row(list, 60); assert(!memcmp(&before, &again, sizeof(before)));
        size_t longest = 0; for (unsigned i = 0; i < n; i++) if (strlen(app.model.entries[i].name) > longest) longest = strlen(app.model.entries[i].name);
        unsigned shrunk = 0;
        for (unsigned i = 0; i < n; i++) if (strlen(app.model.entries[i].name) + 2 >= longest && longest > 6) {
            char *text = (char *)(uintptr_t)app.model.entries[i].name; text[3] = 0; shrunk++;   /* same pointer, shorter text */
        }
        assert(shrunk);
        files_update(&app);
        SAME_LAYOUT("labels changed under the same pointers");
        struct du_rect after = du_list_row(list, 60);
        assert(memcmp(&before, &after, sizeof(before)));   /* the widest names shrank: the columns moved */
        #undef SAME_LAYOUT
        printf("PASS filesperf4 label cache in Files: List layout equals the uncached twin after a selection and after %u labels (longest %zu characters) changed under their pointers\n", shrunk, longest);
    }
    /* filesperf5: the List view's label widths are kept with the rows of a folder the window leaves, so a cached
     * revisit does not measure the labels again. Proven with canaries (a width that is wrong on purpose shows in the
     * layout only if the list used it): kept widths are used on a revisit; a renamed label, another font and a
     * folder viewed in another font are measured, never taken from the rows; the layout equals an uncached twin. */
    int fail5 = 0;
    quiet_perf = 1;
    {
        struct du_widget *list = W(&app, W_LIST);
        (void)measure("f5 setup SYSTEM", op_navigate, "/Windows/System", 1, "/Windows/System");
        set_view(&app, DU_LIST); settle_quiet(); ui.dirty = 1; du_render(&ui);
        unsigned n = app.model.count; assert(n > 500 && list->view == DU_LIST && list->count == n);
        struct du_widget twin;
        #define LAYOUT5(what) do { twin = *list; twin.list_options &= (uint8_t)~DU_LIST_LABEL_CACHE; same5 = 1; \
            for (unsigned at = 0; at < n; at += 29) { struct du_rect x = du_list_row(list, at), y = du_list_row(&twin, at); if (memcmp(&x, &y, sizeof(x))) same5 = 0; } \
            if (du_list_page(list) != du_list_page(&twin)) same5 = 0; (void)what; } while (0)
        int same5 = 0;
        LAYOUT5("start"); assert(same5);
        /* leave: the widths go into the kept rows */
        (void)measure("f5 away", op_navigate, "/Windows", 1, "/Windows");
        struct files_cached_folder *slot = kept_slot("/Windows/System"); assert(slot && slot->texts && slot->label_key);
        unsigned with_width = 0; for (unsigned i = 0; i < n; i++) with_width += slot->texts[i].label_key != 0 && slot->texts[i].label_key == (slot->texts[i].key ? slot->texts[i].key : slot->texts[i].pending) && slot->texts[i].label_width >= 8;
        assert(with_width == n);
        /* kept widths are used: every width wrong on purpose shows at once, before the worker's re-read is polled */
        for (unsigned i = 0; i < n; i++) slot->texts[i].label_width = 1000;
        assert(!files_navigate(&app, "/Windows/System"));
        assert(!app.loading && fm_same_path(app.model.path, "/Windows/System") && list->view == DU_LIST && list->count == n);
        LAYOUT5("canary"); assert(!same5);
        du_list_labels_changed(list); LAYOUT5("measured again"); assert(same5);
        settle_quiet();
        /* a renamed label is measured: the row's old width (a canary) is not taken for the new text */
        (void)measure("f5 away 2", op_navigate, "/Windows", 1, "/Windows");
        slot = kept_slot("/Windows/System"); assert(slot && slot->label_key);
        unsigned w = 0; for (unsigned i = 1; i < n; i++) if (strlen(slot->entries[i].name) > strlen(slot->entries[w].name)) w = i;
        slot->texts[w].label_width = 1;
        slot->entries[w].name = fm_entries_name(slot->entries, "WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW.DLL"); assert(slot->entries[w].name);
        assert(!files_navigate(&app, "/Windows/System") && list->count == n);
        LAYOUT5("rename"); assert(same5);
        { struct du_rect wide = du_list_row(list, 60); du_list_labels_changed(list); struct du_rect again = du_list_row(list, 60); assert(!memcmp(&wide, &again, sizeof(wide))); }
        settle_quiet();
        /* another font: the rows' widths belong to the font they were measured with */
        (void)measure("f5 away 3", op_navigate, "/Windows", 1, "/Windows");
        slot = kept_slot("/Windows/System"); assert(slot && slot->label_key);
        for (unsigned i = 0; i < n; i++) slot->texts[i].label_width = 1000;
        static struct desk_theme other; other = *desk_theme; other.font_ui = DESK_FONT_BOLD;
        const struct desk_theme *saved = desk_theme; desk_theme = &other;
        assert(!files_navigate(&app, "/Windows/System") && list->count == n);
        LAYOUT5("another font"); assert(same5);
        { struct du_rect bold = du_list_row(list, 60); desk_theme = saved; LAYOUT5("font back"); (void)bold; assert(same5); }
        settle_quiet();
        printf("PASS filesperf5 label widths kept with the rows: %u kept widths used on a revisit, a renamed label and another font measure, layouts equal the uncached twin\n", n);
        {   /* what the kept widths save and cost on the revisit: the list measuring every label against the seed from the rows
             * (both start from an emptied label cache, as files_update leaves it after a folder change; best of 25, T23 model) */
            uint64_t best_measure = UINT64_MAX, best_seed = UINT64_MAX; int sink = 0;
            a5_prepare_rows(n);
            for (unsigned k = 0; k < 25; k++) {
                du_list_labels_changed(list);
                uint64_t c = clock_ns(CLOCK_THREAD_CPUTIME_ID); sink += du_list_page(list);
                uint64_t d = clock_ns(CLOCK_THREAD_CPUTIME_ID) - c; if (d < best_measure) best_measure = d;
                du_list_labels_changed(list);
                c = clock_ns(CLOCK_THREAD_CPUTIME_ID); sink += du_list_labels_seed(list, app.label_key, label_seed_width, &app) + du_list_page(list);
                d = clock_ns(CLOCK_THREAD_CPUTIME_ID) - c; if (d < best_seed) best_seed = d;
            }
            (void)sink; du_list_labels_changed(list);
            printf("PHASE5 SYSTEM(%u labels) first List layout: measure_all_ms=%.2f seeded_from_rows_ms=%.2f\n", n, best_measure / 1e6 * factor, best_seed / 1e6 * factor);
            LAYOUT5("after the phase"); assert(same5);
        }
        /* timing: the cached revisit in List view with the widths kept and with them dropped (best of 5, T23 model) */
        double kept_ms = 1e9, measured_ms = 1e9;
        for (unsigned round = 0; round < 5; round++)
            for (int keep_widths = 0; keep_widths < 2; keep_widths++) {
                (void)measure("f5 away", op_navigate, "/Windows", 1, "/Windows");
                slot = kept_slot("/Windows/System"); assert(slot);
                if (!keep_widths) for (unsigned i = 0; i < slot->text_capacity; i++) slot->texts[i].label_key = 0;
                struct result t = measure("f5 revisit", op_navigate, "/Windows/System", 1, "/Windows/System");
                double *best = keep_widths ? &kept_ms : &measured_ms; if (t.first_us / 1000.0 < *best) *best = t.first_us / 1000.0;
                if (getenv("FILES_PERF_DEBUG5")) printf("DEBUG5 round=%u keep=%d first_ms=%.2f click_ms=%.2f frames=%u\n", round, keep_widths, t.first_us / 1000.0, t.start_us / 1000.0, t.frames);
            }
        int ok = kept_ms <= measured_ms + 0.5, hit = kept_ms * 1000.0 <= T23_FRAME_US;
        printf("%s guard5 cached List revisit with widths kept: kept_ms=%.1f measured_again_ms=%.1f\n", ok ? "PASS" : "FAIL", kept_ms, measured_ms);
        printf("%s target5 navigate C:\\WINDOWS\\SYSTEM (cached, List view) first_ms=%.1f limit_ms=%.1f\n", hit ? "PASS" : "GAP", kept_ms, T23_FRAME_US / 1000.0);
        fail5 = !ok;
        #undef LAYOUT5
    }
    quiet_perf = 0;
    printf("SUMMARY system_entries=%u model_count=%u factor=%.1f sizeof_scan=%zu sizeof_app=%zu sizeof_entry=%zu\n", system_count, app.model.count, factor,
           sizeof(struct files_scan), sizeof(struct files_app), sizeof(struct fm_entry));
    /* Two lists of limits, both T23-model milliseconds of the first frame that shows the result:
     *  - target: the lead's goal (a cached folder in one 16.7 ms frame, a cold folder and C:\\WINDOWS\\SYSTEM in 100 ms,
     *    every animation in one frame); a miss prints "GAP" and is reported, it does not fail the test;
     *  - guard: the regression ceiling (the achieved figure with this shared host's noise margin); a miss fails --strict. */
    static const struct { const char *name; double guard_ms; } guards[] = {
        /* filesperf2: tightened to round 2's figures plus this shared host's noise (about +40 %) */
        {"navigate C: (cold)", 100}, {"navigate C:\\WINDOWS (cold)", 100}, {"navigate C:\\WINDOWS\\SYSTEM (cold)", 130 /* filesperf3: 80 ms with the virtual list */},
        {"back to C:\\WINDOWS (cached)", 40}, {"forward to C:\\WINDOWS\\SYSTEM (cached)", 45}, {"navigate My Documents (cold)", 100},
        {"navigate C: (cached)", 40}, {"navigate My Documents (cached)", 40}, {"navigate C:\\WINDOWS\\SYSTEM (cached)", 45},
        {"view Large Icons (SYSTEM)", 40}, {"view List (SYSTEM)", 45}, {"view Details (SYSTEM)", 40},
        {"scroll 3 rows (SYSTEM Details)", 16.7}, {"select one row (click)", 30}, {"sort by Size (header click)", 25},
        {"tree expand C:\\WINDOWS", 35}, {"menu open (animation)", 16.7}};
    int fail = 0;
    for (unsigned i = 0; i < n; i++) {
        int cached = strstr(r[i].name, "(cached)") != NULL, system = strstr(r[i].name, "SYSTEM (cold)") != NULL;
        int folder = strncmp(r[i].name, "navigate", 8) == 0 || strncmp(r[i].name, "back", 4) == 0 || strncmp(r[i].name, "forward", 7) == 0;
        double target = cached ? T23_FRAME_US : system ? 100000.0 : folder ? 100000.0 : T23_FRAME_US;
        printf("%s target %s first_ms=%.1f limit_ms=%.1f\n", r[i].first_us <= target ? "PASS" : "GAP", r[i].name, r[i].first_us / 1000.0, target / 1000.0);
        double guard = 0;
        for (unsigned g = 0; g < sizeof(guards) / sizeof(*guards); g++) if (!strcmp(guards[g].name, r[i].name)) guard = guards[g].guard_ms;
        assert(guard > 0);
        int ok = r[i].first_us <= guard * 1000.0;
        printf("%s guard %s first_ms=%.1f limit_ms=%.1f\n", ok ? "PASS" : "FAIL", r[i].name, r[i].first_us / 1000.0, guard);
        fail |= !ok;
    }
    du_file_icons_stop();
    files_destroy(&app); du_window_destroy(&window);
    return argc > 2 && !strcmp(argv[2], "--strict") ? (fail | fail5) : 0;
}
