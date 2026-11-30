/* SPDX-License-Identifier: MIT
 * fx-explorerperf: the T23 twin of the owner's Files trial (boot 96, 2026-11-30): My Computer with fixed,
 * CD-ROM, USB and floppy drives; cold folders up to 200 rows and their revisits while a drive's free space keeps
 * changing (the trial's revisits were never cached); the owner's compressed folder (797 MB, 3,997 members,
 * folders of 1 to 13 rows: first open, every move inside it, opening a member); a Zip64 archive; a flat
 * 4,000-member archive; and the settings record (no write for a visit, one write behind at the close).
 *
 * The production Files controller, worker, ZIP reader and toolkit run natively over the fixtures the Python
 * runner wrote (test_files_explorerperf.py). Every VFS call, archive read and drive call is counted by thread;
 * host CPU converts to the T23 by the project's factor (32, files_perf_test.c), I/O at the T23 rates below.
 *
 *   files_explorerperf_test <scratch> [--strict]
 * prints PERF, TARGET (the directive's goals: GAP when missed) and PASS/FAIL lines; --strict fails on a FAIL. */
#include "replay_base.h"
#include "resize_transport.h"
#include "../../../apps/files/app.c"
#include <assert.h>
#include <fcntl.h>
#include <stdatomic.h>
#include <sys/stat.h>

/* ---- T23 rates ---- */
#define T23_CPU_SCALE 32.0      /* f6-20 model: P-III-M 1.13 GHz vs this host class (files_perf_test.c) */
#define T23_LOOKUP_US 1000.0    /* one path lookup/open/stat, warm (t23_cpu_model LOOKUP_US) */
#define T23_ENTRY_US 2.0        /* one directory entry (f1-93b) */
#define T23_READ_US_KB 40.0     /* cached file read, per KiB */
#define T23_SYNC_US 11000.0     /* one committed write (files-2106.log barriers) */
#define T23_UPLOAD_NS_B 7.46    /* CPU bytes to the surface (f4-20) */
#define T23_FRAME_US 16661.0    /* one 60 Hz frame */
/* An archive read goes to the disk (nothing of a 797 MB archive is cached): a request is one seek and rotation
 * of the T23's 2.5-inch disk, 19 ms taken as the worst case, and a transfer at the trial's own sequential rate,
 * 10.7 MB/s (boot 96 launch-stage records: files 2,576,916 bytes in 211 ms, dosbox 940,272 bytes in 75 ms). A
 * drive call (media state, label, free space, AutoPlay key) is charged 0.1 ms, an AUTORUN.INF read one lookup
 * and one disk request. */
#define T23_DISK_REQUEST_US 19000.0
#define T23_DISK_US_KB 93.4
#define T23_IOCTL_US 100.0

static struct files_app app;
static struct du_ui ui;
static struct du_window window;
static pthread_t ui_thread;
static char root[FM_PATH];
static int failures;

/* ---- counting VFS over the fixture root ---- */
struct io_count { unsigned lists, entries, stats, opens, reads, writes, syncs, mkdirs, renames, unlinks, zip_reads, ioctls, autorun, space;
                  uint64_t read_bytes, write_bytes, zip_bytes; };
static struct io_count io_ui, io_worker;
/* The window's first listing: what the worker did before the window listed anything (app.listed), and its CPU at
 * its last call then; its later work (the details it fills after the rows) is not on the first rows' path. */
static struct io_count io_before; static uint64_t worker_cpu_before;
static pthread_mutex_t io_lock = PTHREAD_MUTEX_INITIALIZER;
static struct io_count *io_here(void) { return pthread_equal(pthread_self(), ui_thread) ? &io_ui : &io_worker; }
static uint64_t thread_cpu_ns(void) { struct timespec t; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t); return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec; }
#define COUNT(field, n) do { pthread_mutex_lock(&io_lock); io_here()->field += (n); \
    if (!pthread_equal(pthread_self(), ui_thread) && !__atomic_load_n(&app.listed, __ATOMIC_ACQUIRE)) { io_before.field += (n); worker_cpu_before = thread_cpu_ns(); } \
    pthread_mutex_unlock(&io_lock); } while (0)
static int host(const char *path, char *out)
{
    if (path[0] != '/') return -ENOENT;
    int n = snprintf(out, FM_PATH + 64, "%s%s", root, path);
    return n < 0 || n >= FM_PATH + 64 ? -ENAMETOOLONG : 0;
}
struct emit_count { fm_emit emit; void *arg; };
static int emit_counted(const char *name, const struct fm_meta *meta, void *arg)
{ struct emit_count *e = arg; COUNT(entries, 1); return e->emit(name, meta, e->arg); }
static int v_list(void *ctx, const char *path, unsigned flags, fm_emit emit, void *arg)
{
    char p[FM_PATH + 64]; int r = host(path, p); if (r) return r; COUNT(lists, 1);
    struct emit_count e = {emit, arg};
    return fm_native_vfs()->list(ctx, p, flags | FM_LIST_METADATA, emit_counted, &e);
}
static int v_stat(void *ctx, const char *path, struct fm_meta *m)
{ char p[FM_PATH + 64]; int r = host(path, p); if (r) return r; COUNT(stats, 1); return fm_native_vfs()->stat_path(ctx, p, m); }
static int v_mkdir(void *ctx, const char *path)
{ char p[FM_PATH + 64]; int r = host(path, p); if (r) return r; COUNT(mkdirs, 1); return fm_native_vfs()->mkdir(ctx, p); }
static int v_rename(void *ctx, const char *a, const char *b)
{
    char p[FM_PATH + 64], q[FM_PATH + 64]; int r = host(a, p); if (!r) r = host(b, q); if (r) return r;
    COUNT(renames, 1); return fm_native_vfs()->rename(ctx, p, q);
}
static int v_unlink(void *ctx, const char *path)
{ char p[FM_PATH + 64]; int r = host(path, p); if (r) return r; COUNT(unlinks, 1); return fm_native_vfs()->unlink(ctx, p); }
static int v_rmdir(void *ctx, const char *path)
{ char p[FM_PATH + 64]; int r = host(path, p); if (r) return r; return fm_native_vfs()->rmdir(ctx, p); }
static int v_open(void *ctx, const char *path, int create)
{ char p[FM_PATH + 64]; int r = host(path, p); if (r) return r; COUNT(opens, 1); return fm_native_vfs()->open(ctx, p, create); }
static int v_read(void *ctx, int fd, void *b, unsigned n)
{ int r = fm_native_vfs()->read(ctx, fd, b, n); COUNT(reads, 1); if (r > 0) COUNT(read_bytes, (unsigned)r); return r; }
static int v_write(void *ctx, int fd, const void *b, unsigned n)
{ int r = fm_native_vfs()->write(ctx, fd, b, n); COUNT(writes, 1); if (r > 0) COUNT(write_bytes, (unsigned)r); return r; }
static int v_sync(void *ctx, int fd) { COUNT(syncs, 1); (void)ctx; (void)fd; return 0; }
static int v_close(void *ctx, int fd) { return fm_native_vfs()->close(ctx, fd); }
static const struct fm_vfs vfs = {NULL, v_list, v_stat, v_mkdir, v_rename, v_unlink, v_rmdir, v_open, v_read, v_write, v_sync, v_close,
                                  NULL, NULL, NULL, NULL, NULL};
static double io_t23_us(const struct io_count *c)
{
    return (c->lists + c->stats + c->opens + c->mkdirs + c->unlinks) * T23_LOOKUP_US + c->entries * T23_ENTRY_US +
           c->read_bytes / 1024.0 * T23_READ_US_KB + (c->syncs + c->renames) * T23_SYNC_US +
           c->zip_reads * T23_DISK_REQUEST_US + c->zip_bytes / 1024.0 * T23_DISK_US_KB + c->ioctls * T23_IOCTL_US +
           c->autorun * (T23_LOOKUP_US + T23_DISK_REQUEST_US);
}

/* ---- the archive provider over host paths (zip.c opens archives with POSIX calls) ---- */
static int map_location(const char *location, char *out, size_t cap)
{
    if (strncmp(location, "zip:/", 5)) return -EINVAL;
    int n = snprintf(out, cap, "zip:%s%s", root, location + 4);
    return n < 0 || (size_t)n >= cap ? -ENAMETOOLONG : 0;
}
struct remap { fm_shell_emit emit; void *ctx; };
static int remap_emit(void *ctx, const struct fm_shell_item *item)
{
    struct remap *r = ctx; struct fm_shell_item *copy = malloc(sizeof(*copy)); assert(copy); *copy = *item;
    size_t n = strlen(root);
    if (copy->target[0]) { assert(!strncmp(item->target + 4, root, n)); snprintf(copy->target, sizeof(copy->target), "zip:%s", item->target + 4 + n); }
    int error = r->emit(r->ctx, copy); free(copy); return error;
}
static int twin_zip_list(const char *location, fm_shell_emit emit, void *ctx, unsigned flags, struct files_zip_stats *stats)
{
    char mapped[FM_PATH]; int error = map_location(location, mapped, sizeof(mapped)); if (error) return error;
    struct remap r = {emit, ctx}; struct files_zip_stats local = {0};
    error = files_zip_list_ex(mapped, remap_emit, &r, flags, &local);
    if (pthread_equal(pthread_self(), ui_thread) && local.reads) { printf("FAIL the UI thread read an archive (%u reads)\n", local.reads); failures++; }
    COUNT(zip_reads, local.reads); COUNT(zip_bytes, local.read_bytes);
    if (stats) {
        stats->rows += local.rows; stats->members = local.members; stats->cached = local.cached;
        stats->reads += local.reads; stats->read_bytes += local.read_bytes; stats->build_us += local.build_us;
    }
    return error;
}
static int twin_zip_known(const char *location)
{ char mapped[FM_PATH]; return !map_location(location, mapped, sizeof(mapped)) && files_zip_known(mapped); }
static int twin_zip_open(const struct fm_vfs *fs, const char *location, const char *temp, char *out)
{ char mapped[FM_PATH]; int error = map_location(location, mapped, sizeof(mapped)); return error ? error : files_zip_open_member(fs, mapped, temp, out); }
static char opened[FM_PATH]; static unsigned opens;
static int twin_shell_open(struct files_app *a, const char *path) { (void)a; snprintf(opened, sizeof(opened), "%s", path); opens++; return 0; }

/* ---- drives: C: fixed, D: CD-ROM with a disc, E: USB stick, A: an empty floppy drive ---- */
static atomic_uint space_calls; static unsigned free_drift;
static int twin_media_read(struct ciuki_media_state *s)
{
    COUNT(ioctls, 1); memset(s, 0, sizeof(*s)); s->version = 1; s->size = sizeof(*s);
    s->removable_mask = (1u << 3) | (1u << 4); s->type[0] = CIUKI_MEDIA_FLOPPY; s->type[3] = CIUKI_MEDIA_OPTICAL; s->type[4] = CIUKI_MEDIA_USB;
    s->generation[2] = 1; s->generation[3] = 7; s->generation[4] = 3; return 0;
}
/* The free space of C: changes at every call: every write to C: (logs, the settings record) does that on the T23. */
static int twin_media_space(unsigned d, struct ciuki_media_space *sp)
{
    COUNT(ioctls, 1); COUNT(space, 1); atomic_fetch_add(&space_calls, 1);
    memset(sp, 0, sizeof(*sp)); sp->cluster_bytes = 4096;
    sp->total_clusters = d == 2 ? 131072u : d == 3 ? 163840u : d == 4 ? 250000u : 0;
    sp->free_clusters = d == 2 ? 50000u - (free_drift++ % 997u) : d == 4 ? 200000u : 0;
    return sp->total_clusters ? 0 : -ENXIO;
}
static int twin_volume_label(unsigned d, char out[33])
{ COUNT(ioctls, 1); snprintf(out, 33, "%s", d == 2 ? "CIUKIOS" : d == 3 ? "RETRO_CD" : d == 4 ? "USBSTICK" : ""); return 0; }
static int twin_label_key(unsigned d, struct files_label_key *k)
{ COUNT(ioctls, 1); memset(k, 0, sizeof(*k)); snprintf(k->volume, sizeof(k->volume), "%s", d == 3 ? "RETRO_CD" : "USBSTICK"); k->size = d == 3 ? 64 : 0; k->ino = d; k->modified = 1700000000; k->inf_status = d == 3; return 0; }
static int twin_autoplay(unsigned d, char label[33], int *autoplay, struct desk_launch_record *r)
{
    COUNT(autorun, d == 3); (void)r;
    snprintf(label, 33, "%s", d == 3 ? "Retro Games CD" : "USBSTICK"); *autoplay = d == 3; return 0;
}

/* ---- fixtures (the archives were written by the Python runner) ---- */
static void make_dir(const char *guest)
{ char p[FM_PATH + 64]; assert(!host(guest, p)); assert(!mkdir(p, 0755) || errno == EEXIST); }
static void make_file(const char *guest, const char *text)
{
    char p[FM_PATH + 64]; assert(!host(guest, p));
    int fd = open(p, O_WRONLY | O_CREAT | O_TRUNC, 0644); assert(fd >= 0);
    assert(write(fd, text, strlen(text)) == (ssize_t)strlen(text)); assert(!close(fd));
}
static void fixtures(void)
{
    make_dir("/Documents"); make_dir("/Games"); make_dir("/Games/DUKE3D"); make_dir("/Program Files"); make_dir("/Windows");
    make_dir("/tmp"); make_dir("/mnt"); make_dir("/mnt/d"); make_dir("/mnt/e"); make_dir("/Documents/Photos");
    make_file("/mnt/d/AUTORUN.INF", "[autorun]\r\nopen=SETUP.EXE\r\nlabel=Retro Games CD\r\n"); make_file("/mnt/d/SETUP.EXE", "MZ");
    make_file("/mnt/e/notes.txt", "usb");
    for (unsigned i = 0; i < 18; i++) { char p[64]; snprintf(p, sizeof(p), "/Games/DUKE3D/DUKE%02u.%s", i, i % 3 ? "DAT" : "EXE"); make_file(p, "MZ duke"); }
    for (unsigned i = 0; i < 200; i++) { char p[64]; snprintf(p, sizeof(p), "/Documents/Photos/IMG_%04u.JPG", i); make_file(p, "\xff\xd8\xff photo"); }
}

/* ---- measured turns (as files_perf_test.c) ---- */
static uint64_t clock_ns(clockid_t id) { struct timespec t; assert(!clock_gettime(id, &t)); return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec; }
struct frame { uint64_t cpu_ns; unsigned damage_px, renders; };
static unsigned serial;
static struct frame turn(void)
{
    struct ciuki_message m; desk_message(&m, DESK_PING, 8); m.data[0] = DESK_SHELL_VERSION; m.data[2] = DESK_RESIZE_MINOR;
    m.sender_pid = 1; desk_put32(m.data + 4, ++serial); rt_push(&m);
    unsigned renders = rt_renders; uint64_t cpu = clock_ns(CLOCK_THREAD_CPUTIME_ID);
    assert(du_window_turn(&window, clock_ns(CLOCK_MONOTONIC)) > 0);
    struct frame f = {.cpu_ns = clock_ns(CLOCK_THREAD_CPUTIME_ID) - cpu, .renders = rt_renders - renders};
    while (rt_pop(&m)) {
        if (m.data[1] == DESK_DAMAGE) f.damage_px += desk_get32(m.data + 12) * desk_get32(m.data + 16);
        for (unsigned k = 0; k < m.fd_count; k++) rt_close(m.fds[k]);
    }
    return f;
}
static int worker_busy(void)
{
    struct files_worker *w = app.worker; pthread_mutex_lock(&w->lock);
    int busy = w->busy || w->pending || w->result || w->thumb_pending || w->fav_pending; pthread_mutex_unlock(&w->lock); return busy;
}
static int icons_busy(void)
{ struct du_file_icon_stats s; du_file_icons_snapshot(&s); return s.queued > s.extracted + s.defaults + s.refused + s.stale; }
static double factor = T23_CPU_SCALE;
static double ui_us(const struct frame *f) { return f->cpu_ns / 1000.0 * factor + f->damage_px * 4.0 * T23_UPLOAD_NS_B / 1000.0; }
struct result { const char *name; double first_us; int at_click, cached; struct io_count first_io; double worker_cpu_us; unsigned rows; };
static void settle(void)
{
    for (unsigned i = 0, quiet = 0; i < 20000 && quiet < 3; i++) {
        int busy = worker_busy() || app.reading || app.loading_hold || app.merge;
        if (busy || icons_busy()) { struct timespec t = {0, 200000}; nanosleep(&t, NULL); }
        struct frame f = turn(); quiet = !busy && !icons_busy() && !f.renders ? quiet + 1 : 0;
    }
}
/* One operation: its first frame that shows `expect` (the model's folder, not loading). The worker's I/O and CPU up
 * to that frame are on the T23's path when the rows were not already on screen at the click. */
static struct result measure(const char *name, void (*op)(void *), void *arg, const char *expect)
{
    struct result r = {.name = name};
    pthread_mutex_lock(&io_lock); memset(&io_ui, 0, sizeof(io_ui)); memset(&io_worker, 0, sizeof(io_worker)); pthread_mutex_unlock(&io_lock);
    clockid_t wclock; assert(!pthread_getcpuclockid(app.worker->thread, &wclock)); uint64_t w0 = clock_ns(wclock);
    uint64_t cpu = clock_ns(CLOCK_THREAD_CPUTIME_ID);
    op(arg);
    struct frame start = {.cpu_ns = clock_ns(CLOCK_THREAD_CPUTIME_ID) - cpu};
    r.at_click = !app.loading && fm_same_path(app.model.path, expect);
    int shown = 0;
    for (unsigned i = 0; i < 20000 && !shown; i++) {
        if (worker_busy() || app.reading) { struct timespec t = {0, 100000}; nanosleep(&t, NULL); }
        struct frame f = turn(); start.cpu_ns += f.cpu_ns; start.damage_px += f.damage_px; start.renders += f.renders;
        if (!app.loading && fm_same_path(app.model.path, expect) && (r.at_click || !app.reading)) shown = 1;
    }
    assert(shown);
    pthread_mutex_lock(&io_lock); r.first_io = io_worker; pthread_mutex_unlock(&io_lock);
    r.worker_cpu_us = (clock_ns(wclock) - w0) / 1000.0 * factor;
    r.cached = app.folder_cached; r.rows = app.model.count;
    r.first_us = ui_us(&start) + io_t23_us(&io_ui) + (r.at_click ? 0 : io_t23_us(&r.first_io) + r.worker_cpu_us);
    settle();
    printf("PERF %s first_ms=%.1f at_click=%d cached=%d rows=%u worker_io_ms=%.1f worker_cpu_ms=%.1f lists=%u entries=%u stats=%u opens=%u read_kib=%llu "
           "writes=%u syncs=%u renames=%u mkdirs=%u zip_reads=%u zip_kib=%llu ioctls=%u autorun=%u\n",
           name, r.first_us / 1000.0, r.at_click, r.cached, r.rows, io_t23_us(&r.first_io) / 1000.0, r.worker_cpu_us / 1000.0,
           r.first_io.lists, r.first_io.entries, r.first_io.stats, r.first_io.opens, (unsigned long long)(r.first_io.read_bytes / 1024),
           r.first_io.writes, r.first_io.syncs, r.first_io.renames, r.first_io.mkdirs, r.first_io.zip_reads, (unsigned long long)(r.first_io.zip_bytes / 1024),
           r.first_io.ioctls, r.first_io.autorun);
    return r;
}
static void target(const struct result *r, double limit_us, const char *what)
{ printf("%s target %s first_ms=%.1f limit_ms=%.1f (%s)\n", r->first_us <= limit_us ? "PASS" : "GAP", r->name, r->first_us / 1000.0, limit_us / 1000.0, what); }
static void check(int ok, const char *what) { printf("%s %s\n", ok ? "PASS" : "FAIL", what); if (!ok) failures++; }
static void no_writes(const struct result *r)
{
    char text[256]; snprintf(text, sizeof(text), "no write, sync or rename between the click and the rows: %s", r->name);
    check(!r->first_io.writes && !r->first_io.syncs && !r->first_io.renames && !r->first_io.mkdirs && !io_ui.writes && !io_ui.syncs, text);
}

static void op_navigate(void *path) { assert(!files_navigate(&app, path)); }
static void op_command(void *id) { command(&app, (int)(intptr_t)id); }
static int find(const char *name) { for (unsigned i = 0; i < app.model.count; i++) if (!strcmp(app.model.entries[i].name, name)) return (int)i; return -1; }
static void op_open(void *name)
{ int i = find(name); assert(i >= 0); fm_select(&app.model, (unsigned)i, 0); open_item(&app, (unsigned)i, 0); }
static void wait_open(unsigned before)
{
    for (unsigned i = 0; i < 20000 && opens == before; i++) { struct timespec t = {0, 200000}; nanosleep(&t, NULL); (void)turn(); }
}
static int file_is(const char *guest, const char *text)
{
    char p[FM_PATH + 64], got[256] = ""; if (host(guest, p)) return 0;
    int fd = open(p, O_RDONLY); if (fd < 0) return 0;
    ssize_t n = read(fd, got, sizeof(got) - 1); close(fd); if (n < 0) return 0; got[n] = 0;
    return !strcmp(got, text);
}

int main(int argc, char **argv)
{
    assert(argc >= 2);
    setvbuf(stdout, NULL, _IOLBF, 0);
    snprintf(root, sizeof(root), "%s/c", argv[1]); assert(!mkdir(root, 0755) || errno == EEXIST);
    ui_thread = pthread_self();
    fixtures();
    if (getenv("FILES_PERF_SCALE")) factor = strtod(getenv("FILES_PERF_SCALE"), NULL);
    assert(!du_file_icons_root(root));
    rt_reset();
    assert(!du_window_open_resizable(&window, &ui, 3, 760, 520, "Files", 600, 360));
    struct ciuki_message m; while (rt_pop(&m)) for (unsigned k = 0; k < m.fd_count; k++) rt_close(m.fds[k]);
    assert(!du_file_icons_start(ui.wake, ui.wake_ctx));
    app.zip_list = files_zip_list; app.zip_list_ex = twin_zip_list; app.zip_known = twin_zip_known; app.zip_open_member = twin_zip_open;
    app.zip_extract = files_zip_extract_progress; app.shell_open = twin_shell_open;
    app.media_read = twin_media_read; app.media_space = twin_media_space; app.volume_label = twin_volume_label;
    app.media_label_key = twin_label_key; app.media_autoplay = twin_autoplay;

    /* 1. My Computer, the window's first listing (the trial: 338,000 us for 6 rows): the drives' rows come before the
     * slow details (free space), which the media scan that follows fills. */
    {
        pthread_mutex_lock(&io_lock); memset(&io_worker, 0, sizeof(io_worker)); memset(&io_ui, 0, sizeof(io_ui)); pthread_mutex_unlock(&io_lock);
        uint64_t cpu = clock_ns(CLOCK_THREAD_CPUTIME_ID);
        assert(!files_setup(&app, &ui, &vfs, FM_COMPUTER));
        window.configured = 1;
        clockid_t wclock; assert(!pthread_getcpuclockid(app.worker->thread, &wclock));
        struct frame start = {.cpu_ns = clock_ns(CLOCK_THREAD_CPUTIME_ID) - cpu};
        int shown = 0;
        for (unsigned i = 0; i < 20000 && !shown; i++) {
            if (app.reading || worker_busy()) { struct timespec t = {0, 100000}; nanosleep(&t, NULL); }
            struct frame f = turn(); start.cpu_ns += f.cpu_ns; start.damage_px += f.damage_px;
            if (!app.loading && !app.model.path[0] && app.model.count && app.listed) shown = 1;
        }
        assert(shown);
        (void)wclock;
        struct io_count io; uint64_t worker_ns; pthread_mutex_lock(&io_lock); io = io_before; worker_ns = worker_cpu_before; pthread_mutex_unlock(&io_lock);
        unsigned space_first = io.space;
        struct result r = {.name = "My Computer (window start)", .rows = app.model.count, .first_io = io};
        r.worker_cpu_us = worker_ns / 1000.0 * factor;
        r.first_us = ui_us(&start) + io_t23_us(&io) + r.worker_cpu_us;
        printf("PERF %s first_ms=%.1f rows=%u worker_io_ms=%.1f worker_cpu_ms=%.1f lists=%u entries=%u stats=%u opens=%u read_kib=%llu writes=%u syncs=%u ioctls=%u autorun=%u space_calls=%u\n",
               r.name, r.first_us / 1000.0, r.rows, io_t23_us(&io) / 1000.0, r.worker_cpu_us / 1000.0, io.lists, io.entries, io.stats, io.opens,
               (unsigned long long)(io.read_bytes / 1024), io.writes, io.syncs, io.ioctls, io.autorun, space_first);
        check(find("C:") >= 0 && find("D:") >= 0 && find("E:") >= 0 && find("A:") >= 0, "My Computer lists the fixed, CD-ROM, USB and floppy drives");
        check(space_first == 0, "My Computer's first rows wait for no free-space query (SHCOLSTATE_SLOW: filled in the background)");
        check(!io.autorun, "My Computer's first rows read no AUTORUN.INF (the CD's label and AutoPlay come in the background)");
        target(&r, 100000.0, "My Computer <= 100 ms");
        settle();
        check(app.volume_spaces[2].known && app.volume_spaces[4].known, "the media scan after the rows filled the free space of C: and E:");
    }
    /* 2. Cold folders and their revisits while the free space of C: changes at every media scan. */
    struct result cold_c = measure("navigate C: (cold)", op_navigate, "/", "/"); no_writes(&cold_c); target(&cold_c, 100000.0, "cold folder <= 100 ms");
    struct result games = measure("navigate C:\\Games (cold)", op_navigate, "/Games", "/Games"); no_writes(&games);
    struct result duke = measure("navigate C:\\Games\\DUKE3D (cold, 18 rows)", op_navigate, "/Games/DUKE3D", "/Games/DUKE3D"); no_writes(&duke); target(&duke, 100000.0, "cold folder <= 100 ms");
    app.media_polled = 0; (void)scan_submit(&app, SCAN_MEDIA, NULL, 0); settle();   /* a media tick: the free space of C: changed */
    unsigned before_space = atomic_load(&space_calls);
    struct result up = measure("Up to C:\\Games (revisit)", op_command, (void *)(intptr_t)C_UP, "/Games"); no_writes(&up);
    check(up.at_click && up.cached, "a revisit after a free-space change is served from the folder cache (cached=1)");
    target(&up, T23_FRAME_US, "revisit one frame");
    app.media_polled = 0; (void)scan_submit(&app, SCAN_MEDIA, NULL, 0); settle();
    struct result back = measure("Back to C:\\Games\\DUKE3D (revisit)", op_command, (void *)(intptr_t)C_BACK, "/Games/DUKE3D"); no_writes(&back);
    check(back.at_click && back.cached && atomic_load(&space_calls) > before_space, "Back after two free-space changes is still cached");
    target(&back, T23_FRAME_US, "revisit one frame");
    struct result photos = measure("navigate My Documents\\Photos (cold, 200 rows)", op_navigate, "/Documents/Photos", "/Documents/Photos"); no_writes(&photos);
    target(&photos, 100000.0, "cold folder of up to 200 rows <= 100 ms");
    struct result docs = measure("navigate My Documents (cold)", op_navigate, "/Documents", "/Documents"); no_writes(&docs);
    struct result computer = measure("navigate My Computer (again)", op_navigate, FM_COMPUTER, "");
    no_writes(&computer); target(&computer, 100000.0, "My Computer <= 100 ms");
    (void)measure("navigate My Documents (revisit)", op_navigate, "/Documents", "/Documents");

    /* 3. The owner's compressed folder: 797 MB, 3,997 members, folders of 1 to 13 rows. */
    struct result zip_first = measure("open RetroRobaCiuki.zip (first open)", op_navigate, "zip:/Documents/RetroRobaCiuki.zip|", "zip:/Documents/RetroRobaCiuki.zip|");
    no_writes(&zip_first); target(&zip_first, 500000.0, "first open of the 797 MB / 3,997-member ZIP <= 500 ms");
    check(zip_first.first_io.zip_reads <= 3, "the first open reads the archive with at most three requests (tail, central directory)");
    static const char *const walk[][2] = {
        {"zip:/Documents/RetroRobaCiuki.zip|DOS/", "into DOS"},
        {"zip:/Documents/RetroRobaCiuki.zip|DOS/Collection 03/", "into Collection 03"},
        {"zip:/Documents/RetroRobaCiuki.zip|DOS/Collection 03/Game 085/", "into Game 085"},
        {"zip:/Documents/RetroRobaCiuki.zip|Amiga/Collection 09/Game 345/", "to Amiga\\Collection 09\\Game 345"},
    };
    double zip_worst = 0;
    for (unsigned i = 0; i < sizeof(walk) / sizeof(*walk); i++) {
        char name[128]; snprintf(name, sizeof(name), "zip move: %s", walk[i][1]);
        struct result z = measure(strdup(name), op_navigate, (void *)walk[i][0], walk[i][0]); no_writes(&z);
        check(z.at_click && z.cached && !z.first_io.zip_reads, "a move inside the archive is shown from the kept index at the click");
        target(&z, T23_FRAME_US, "every move inside the archive one frame"); if (z.first_us > zip_worst) zip_worst = z.first_us;
    }
    struct result zup = measure("zip move: Up", op_command, (void *)(intptr_t)C_UP, "zip:/Documents/RetroRobaCiuki.zip|Amiga/Collection 09/");
    no_writes(&zup); target(&zup, T23_FRAME_US, "every move inside the archive one frame");
    struct result zback = measure("zip move: Back", op_command, (void *)(intptr_t)C_BACK, "zip:/Documents/RetroRobaCiuki.zip|Amiga/Collection 09/Game 345/");
    no_writes(&zback); target(&zback, T23_FRAME_US, "every move inside the archive one frame");
    check(zup.at_click && zback.at_click, "Up and Back inside the archive are shown at the click");
    check(app.model.count == 10 && find("FILE01.TXT") >= 0, "the game folder lists its ten members");
    /* opening a member: extracted to the Temp folder and opened with its program */
    unsigned before = opens;
    op_open("FILE01.TXT"); wait_open(before); settle();
    check(opens == before + 1 && !strcmp(opened, "/tmp/Temporary Directory 1 for RetroRobaCiuki.zip/Amiga/Collection 09/Game 345/FILE01.TXT"),
          "a member opens from its copy in \"Temporary Directory 1 for RetroRobaCiuki.zip\" below the Temp folder");
    check(file_is(opened, "Ciuki Amiga 09 345 01\r\n"), "the opened copy holds the member's bytes");
    before = opens; op_open("FILE01.TXT"); wait_open(before); settle();
    check(opens == before + 1 && file_is(opened, "Ciuki Amiga 09 345 01\r\n"), "opening the member again replaces its copy");
    /* leaving the archive and coming back: the kept index serves the root too */
    (void)measure("leave the archive (My Documents)", op_navigate, "/Documents", "/Documents");
    struct result zip_again = measure("open RetroRobaCiuki.zip again", op_navigate, "zip:/Documents/RetroRobaCiuki.zip|", "zip:/Documents/RetroRobaCiuki.zip|");
    check(zip_again.at_click && zip_again.cached, "the archive's root is shown from the kept index when it is opened again");
    target(&zip_again, T23_FRAME_US, "every move inside the archive one frame");

    /* 4. A Zip64 archive (Zip64 end records and extra fields on every member). */
    struct result z64 = measure("open zip64.zip (first open)", op_navigate, "zip:/Documents/zip64.zip|", "zip:/Documents/zip64.zip|");
    no_writes(&z64); target(&z64, 500000.0, "first open <= 500 ms");
    check(app.model.count == 10 && find("Folder 07") >= 0, "the Zip64 archive's root lists its ten folders");
    struct result z64in = measure("zip64 move: into Folder 07/Sub 03", op_navigate, "zip:/Documents/zip64.zip|Folder 07/Sub 03/", "zip:/Documents/zip64.zip|Folder 07/Sub 03/");
    check(z64in.at_click && app.model.count == 10, "a Zip64 folder is shown from the kept index"); target(&z64in, T23_FRAME_US, "every move inside the archive one frame");
    before = opens; op_open("ITEM735.TXT"); wait_open(before); settle();
    check(opens == before + 1 && file_is(opened, "zip64 member 735\r\n"), "a Zip64 member opens from its extracted copy");

    /* 5. A flat archive of 4,000 members (large member counts). */
    struct result flat = measure("open flat4000.zip (first open, 4,000 rows)", op_navigate, "zip:/Documents/flat4000.zip|", "zip:/Documents/flat4000.zip|");
    no_writes(&flat); target(&flat, 500000.0, "first open <= 500 ms");
    check(app.model.count == 4000, "the flat archive lists its 4,000 members");
    (void)measure("leave flat4000.zip", op_navigate, "/Documents", "/Documents");
    struct result flat_again = measure("open flat4000.zip again (4,000 rows)", op_navigate, "zip:/Documents/flat4000.zip|", "zip:/Documents/flat4000.zip|");
    check(flat_again.at_click, "the flat archive's root is shown from the kept index"); target(&flat_again, T23_FRAME_US, "every move inside the archive one frame");
    {   /* where a 4,000-row archive folder's reopen spends its time on the UI thread (best of 5, T23 model) */
        uint64_t best_list = UINT64_MAX, best_update = UINT64_MAX, best_render = UINT64_MAX;
        for (unsigned k = 0; k < 5; k++) {
            struct fm_model *tmp = calloc(1, sizeof(*tmp)); assert(tmp);
            fm_init(tmp, &vfs); tmp->namespace_count = app.model.namespace_count;
            memcpy(tmp->namespaces, app.model.namespaces, sizeof(tmp->namespaces));
            app.zip_memory = 1; uint64_t c = clock_ns(CLOCK_THREAD_CPUTIME_ID);
            int e = fm_navigate(tmp, "zip:/Documents/flat4000.zip|"); uint64_t d = clock_ns(CLOCK_THREAD_CPUTIME_ID) - c; app.zip_memory = 0;
            assert(!e && tmp->count == 4000); fm_destroy(tmp); free(tmp); if (d < best_list) best_list = d;
            for (unsigned i = 0; i < app.text_capacity; i++) app.texts[i].key = app.texts[i].pending = 0;
            c = clock_ns(CLOCK_THREAD_CPUTIME_ID); files_update(&app); d = clock_ns(CLOCK_THREAD_CPUTIME_ID) - c; if (d < best_update) best_update = d;
            ui.dirty = 1; c = clock_ns(CLOCK_THREAD_CPUTIME_ID); du_render(&ui); d = clock_ns(CLOCK_THREAD_CPUTIME_ID) - c; if (d < best_render) best_render = d;
        }
        printf("PHASE flat4000 (4,000 rows) listing_from_index_ms=%.1f files_update_first_ms=%.1f render_full_window_ms=%.1f\n",
               best_list / 1e6 * factor, best_update / 1e6 * factor, best_render / 1e6 * factor);
        settle();
    }

    /* 6. The settings record: no visit wrote it; the close does not wait for it; it is written once, behind, after
     * the window has gone (files_destroy, as files.c calls it when du_run returns). */
    char record[FM_PATH + 64]; assert(!host("/system/settings/files.navigation", record));
    {
        struct stat st;
        check(stat(record, &st) != 0, "no visit wrote the settings record (Explorer writes nothing to the disk to show a folder)");
        check(app.navigation_dirty, "the visits are in the window's record");
        app.close = NULL;
        check(files_close_request(&app) == 1, "the window closes at once: the record is not awaited");
    }
    printf("SUMMARY factor=%.1f zip_worst_move_ms=%.1f sizeof_scan=%zu sizeof_shell_item=%zu\n", factor, zip_worst / 1000.0, sizeof(struct files_scan), sizeof(struct fm_shell_item));
    du_file_icons_stop();
    pthread_mutex_lock(&io_lock); memset(&io_ui, 0, sizeof(io_ui)); pthread_mutex_unlock(&io_lock);
    files_destroy(&app); du_window_destroy(&window);
    {
        struct stat st;
        check(!stat(record, &st) && st.st_size > 0, "the window's end wrote the record");
        check(io_ui.syncs == 0 && io_ui.writes > 0, "that write is written behind (no sync)");
        printf("PERF close settings-save writes=%u write_kib=%llu syncs=%u renames=%u\n", io_ui.writes, (unsigned long long)(io_ui.write_bytes / 1024), io_ui.syncs, io_ui.renames);
    }
    files_zip_cache_clear();
    printf("%s explorerperf twin (%d failures)\n", failures ? "FAIL" : "PASS", failures);
    return argc > 2 && !strcmp(argv[2], "--strict") ? !!failures : 0;
}
