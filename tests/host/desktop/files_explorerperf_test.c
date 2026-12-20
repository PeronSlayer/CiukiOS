/* SPDX-License-Identifier: MIT
 * fx-explorerperf: the T23 twin of the owner's Files trial (boot 96, 2026-11-30): My Computer with fixed,
 * CD-ROM, USB and floppy drives; cold folders up to 200 rows and their revisits while a drive's free space keeps
 * changing (the trial's revisits were never cached); the owner's compressed folder (797 MB, 3,997 members,
 * folders of 1 to 13 rows: first open, every move inside it, opening a member); a Zip64 archive; a flat
 * 4,000-member archive; and the settings record (no write for a visit, one write behind at the close).
 *
 * The production Files controller, worker, ZIP reader and toolkit run natively over the fixtures the Python
 * runner wrote (test_files_explorerperf.py). Every VFS call, archive read and drive call is counted by thread;
 * host CPU converts to the T23 by the project's factor (32, files_perf_test.c), I/O at the T23 rates below; round 3:
 * the host's own file-call time is not CPU (io_count.host_ns), the raw figure is printed beside.
 *
 *   files_explorerperf_test <scratch> [--strict]
 * prints PERF, TARGET (the directive's goals: GAP when missed) and PASS/FAIL lines; --strict fails on a FAIL. */
#include "replay_base.h"
#include "resize_transport.h"
#include "../../../apps/files/app.c"
#include "../../../apps/w32srv/registry.h"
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
struct io_count { unsigned lists, entries, stats, opens, reads, writes, syncs, mkdirs, renames, unlinks, zip_reads, ioctls, autorun, space, volume_lists, registry;
                  uint64_t read_bytes, write_bytes, zip_bytes, host_ns; };
/* round 3: host_ns is the thread CPU the host spent inside the file calls themselves (system calls; for a directory
 * listing, without the entries' callbacks). The T23 rates above already charge those calls as I/O, and the guest's
 * FAT directory read returns each entry's metadata (CIUKI_DIRENT_METADATA, apps/files/vfs.c) where the host stats
 * every entry: counted again as CPU x32 it charged a 4,000-entry listing some 100 ms twice. It is taken out of the
 * CPU (raw figures are printed beside it). */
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
/* round 3: the worker's listing held at its start (the T23 order: the click's frame is drawn while the worker still
 * reads the folder), so the twin measures the revalidation's publication as a turn of its own */
static pthread_mutex_t list_gate_lock = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t list_gate_cond = PTHREAD_COND_INITIALIZER;
static int list_gate_armed, list_gate_held;
static void list_gate_pass(void)
{
    if (pthread_equal(pthread_self(), ui_thread)) return;
    pthread_mutex_lock(&list_gate_lock);
    if (list_gate_armed) {
        list_gate_held = 1; pthread_cond_broadcast(&list_gate_cond);
        struct timespec until; clock_gettime(CLOCK_REALTIME, &until); until.tv_sec += 30;
        while (list_gate_armed && pthread_cond_timedwait(&list_gate_cond, &list_gate_lock, &until) != ETIMEDOUT) {}
    }
    pthread_mutex_unlock(&list_gate_lock);
}
#define HOST_IO(call) ({ uint64_t host_t0 = thread_cpu_ns(); __typeof__(call) host_r = (call); COUNT(host_ns, thread_cpu_ns() - host_t0); host_r; })
/* The directory is read first (host I/O: the reads and the host's stat of every entry, timed as a whole) and its
 * entries are then handed to the caller in the same order (its own work, not timed): no clock call per entry. */
struct read_entry { char *name; struct fm_meta meta; };
struct read_buffer { struct read_entry *v; unsigned count, capacity; int error; };
static int read_one(const char *name, const struct fm_meta *meta, void *arg)
{
    struct read_buffer *b = arg;
    if (b->count == b->capacity) {
        unsigned cap = b->capacity ? b->capacity * 2 : 256; struct read_entry *v = realloc(b->v, cap * sizeof(*v));
        if (!v) return -ENOMEM;
        b->v = v; b->capacity = cap;
    }
    if (!(b->v[b->count].name = strdup(name))) return -ENOMEM;
    b->v[b->count++].meta = *meta; return 0;
}
static int v_list(void *ctx, const char *path, unsigned flags, fm_emit emit, void *arg)
{
    char p[FM_PATH + 64]; int r = host(path, p); if (r) return r; COUNT(lists, 1);
    if (!strcmp(path, "/mnt")) COUNT(volume_lists, 1);   /* fx-uiperf round 2: a volume enumeration (fm_volumes_read) */
    list_gate_pass();
    struct read_buffer b = {0};
    r = HOST_IO(fm_native_vfs()->list(ctx, p, flags | FM_LIST_METADATA, read_one, &b));
    COUNT(entries, b.count);
    for (unsigned i = 0; !r && i < b.count; i++) r = emit(b.v[i].name, &b.v[i].meta, arg);
    uint64_t t0 = thread_cpu_ns();
    for (unsigned i = 0; i < b.count; i++) free(b.v[i].name);
    free(b.v); COUNT(host_ns, thread_cpu_ns() - t0);
    return r;
}
static int v_stat(void *ctx, const char *path, struct fm_meta *m)
{ char p[FM_PATH + 64]; int r = host(path, p); if (r) return r; COUNT(stats, 1); return HOST_IO(fm_native_vfs()->stat_path(ctx, p, m)); }
static int v_mkdir(void *ctx, const char *path)
{ char p[FM_PATH + 64]; int r = host(path, p); if (r) return r; COUNT(mkdirs, 1); return fm_native_vfs()->mkdir(ctx, p); }
static int v_rename(void *ctx, const char *a, const char *b)
{
    char p[FM_PATH + 64], q[FM_PATH + 64]; int r = host(a, p); if (!r) r = host(b, q); if (r) return r;
    COUNT(renames, 1); return fm_native_vfs()->rename(ctx, p, q);
}
/* round 2: as FAT (and Windows DeleteFile), a read-only file is not deleted (the guest's volumes refuse it) */
static int v_unlink(void *ctx, const char *path)
{
    char p[FM_PATH + 64]; int r = host(path, p); if (r) return r; COUNT(unlinks, 1);
    struct stat st; if (!lstat(p, &st) && S_ISREG(st.st_mode) && !(st.st_mode & 0200)) return -EACCES;
    return fm_native_vfs()->unlink(ctx, p);
}
static int v_metadata(void *ctx, const char *path, const struct fm_meta *m)
{ char p[FM_PATH + 64]; int r = host(path, p); if (r) return r; return fm_native_vfs()->metadata(ctx, p, m); }
static int v_rmdir(void *ctx, const char *path)
{ char p[FM_PATH + 64]; int r = host(path, p); if (r) return r; return fm_native_vfs()->rmdir(ctx, p); }
static int v_open(void *ctx, const char *path, int create)
{ char p[FM_PATH + 64]; int r = host(path, p); if (r) return r; COUNT(opens, 1); return HOST_IO(fm_native_vfs()->open(ctx, p, create)); }
static int v_read(void *ctx, int fd, void *b, unsigned n)
{ int r = HOST_IO(fm_native_vfs()->read(ctx, fd, b, n)); COUNT(reads, 1); if (r > 0) COUNT(read_bytes, (unsigned)r); return r; }
static int v_write(void *ctx, int fd, const void *b, unsigned n)
{ int r = HOST_IO(fm_native_vfs()->write(ctx, fd, b, n)); COUNT(writes, 1); if (r > 0) COUNT(write_bytes, (unsigned)r); return r; }
static int v_sync(void *ctx, int fd) { COUNT(syncs, 1); (void)ctx; (void)fd; return 0; }
static int v_close(void *ctx, int fd) { return fm_native_vfs()->close(ctx, fd); }
static const struct fm_vfs vfs = {NULL, v_list, v_stat, v_mkdir, v_rename, v_unlink, v_rmdir, v_open, v_read, v_write, v_sync, v_close,
                                  v_metadata, NULL, NULL, NULL, NULL, .link_target = NULL};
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
    list_gate_pass();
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
/* round 3: a gate inside the extraction holds it once `gate_after` members have been written, so the twin sees the
 * state a long extraction is in (the clipboard's promise, the copy dialog, a Cancel, a drag begun at once). */
static pthread_mutex_t gate_lock = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t gate_cond = PTHREAD_COND_INITIALIZER;
static int gate_armed, gate_open, gate_reached; static unsigned gate_after;
struct gate_progress { const struct files_zip_progress *real; unsigned members; };
static void gate_update(void *ctx, unsigned f, unsigned t, uint64_t b, uint64_t tb, const char *n)
{ struct gate_progress *g = ctx; if (g->real && g->real->update) g->real->update(g->real->ctx, f, t, b, tb, n); }
static int gate_cancelled(void *ctx) { struct gate_progress *g = ctx; return g->real && g->real->cancelled && g->real->cancelled(g->real->ctx); }
static void gate_member(void *ctx, const char *name, uint64_t size)
{
    struct gate_progress *g = ctx;
    if (g->real && g->real->member) g->real->member(g->real->ctx, name, size);
    pthread_mutex_lock(&gate_lock);
    if (gate_armed && g->members++ == gate_after) {
        gate_reached = 1; pthread_cond_broadcast(&gate_cond);
        struct timespec until; clock_gettime(CLOCK_REALTIME, &until); until.tv_sec += 30;   /* bounded: a broken test never hangs */
        while (!gate_open && pthread_cond_timedwait(&gate_cond, &gate_lock, &until) != ETIMEDOUT) {}
    }
    pthread_mutex_unlock(&gate_lock);
}
/* round 6: the replace question and Password Needed go to the window's own callbacks, with its context */
static int gate_replace(void *ctx, const char *name, int folder, const struct fm_meta *existing, const struct fm_meta *incoming)
{ struct gate_progress *g = ctx; return g->real && g->real->replace ? g->real->replace(g->real->ctx, name, folder, existing, incoming) : FM_CANCEL; }
static int gate_password(void *ctx, const char *member)
{ struct gate_progress *g = ctx; return g->real && g->real->password ? g->real->password(g->real->ctx, member) : -ECANCELED; }
static void gate_arm(unsigned after) { pthread_mutex_lock(&gate_lock); gate_armed = 1; gate_open = gate_reached = 0; gate_after = after; pthread_mutex_unlock(&gate_lock); }
static void gate_release(void) { pthread_mutex_lock(&gate_lock); gate_open = 1; gate_armed = 0; pthread_cond_broadcast(&gate_cond); pthread_mutex_unlock(&gate_lock); }
static int twin_zip_stage(const struct fm_vfs *fs, const char *location, char *const *names, unsigned count, const char *temp,
                          const struct files_zip_progress *progress, char ***paths, char **types)
{
    char mapped[FM_PATH]; int error = map_location(location, mapped, sizeof(mapped)); if (error) return error;
    struct gate_progress g = {progress, 0}; const struct files_zip_progress wrapped = {&g, gate_update, gate_cancelled, gate_member, progress && progress->replace ? gate_replace : NULL, progress && progress->password ? gate_password : NULL};
    return files_zip_stage(fs, mapped, names, count, temp, &wrapped, paths, types);
}
/* round 5: writing archives (files_zip_update) over host paths; the same gate holds a change after `gate_after` members */
static int twin_zip_update(const struct fm_vfs *fs, const char *archive, struct files_zip_edit *edit, const struct files_zip_progress *progress)
{
    char mapped[FM_PATH]; int n = snprintf(mapped, sizeof(mapped), "%s%s", root, archive);
    if (n < 0 || n >= (int)sizeof(mapped)) return -ENAMETOOLONG;
    struct gate_progress g = {progress, 0}; const struct files_zip_progress wrapped = {&g, gate_update, gate_cancelled, gate_member, progress && progress->replace ? gate_replace : NULL, progress && progress->password ? gate_password : NULL};
    return files_zip_update(fs, mapped, edit, progress ? &wrapped : NULL);
}
static unsigned drags, drag_button, drag_count, status_effect, status_allowed;
static void twin_drag_status(struct files_app *a, uint32_t serial, unsigned effect, unsigned allowed) { (void)a; (void)serial; status_effect = effect; status_allowed = allowed; }
static int twin_drag_begin(struct files_app *a, int button, unsigned count) { (void)a; drags++; drag_button = (unsigned)button; drag_count = count; return 0; }
/* round 2: the registry service (apps/w32srv) answers HKCR, so every listing reads the file types as on the guest */
static struct wr_server registry;
static pthread_mutex_t registry_lock = PTHREAD_MUTEX_INITIALIZER;   /* the service answers one request at a time */
static uint32_t registry_exchange(const void *in, uint32_t n, void *out, uint32_t cap, uint32_t *used)
{
    COUNT(registry, 1);   /* fx-uiperf round 2: one registry request (an IPC exchange with the service on the guest) */
    size_t count = 0; pthread_mutex_lock(&registry_lock);
    uint32_t e = wr_dispatch(&registry, 42, in, n, out, cap, &count); pthread_mutex_unlock(&registry_lock);
    *used = (uint32_t)count; return e;
}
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
    make_file("/AUTORUN.INF", "[autorun]\r\nicon=drive.ico\r\n");
    make_file("/mnt/d/AUTORUN.INF", "[autorun]\r\nopen=SETUP.EXE\r\nlabel=Retro Games CD\r\nicon=drive.ico\r\n"); make_file("/mnt/d/SETUP.EXE", "MZ");
    make_file("/mnt/e/notes.txt", "usb");
    for (unsigned i = 0; i < 18; i++) { char p[64]; snprintf(p, sizeof(p), "/Games/DUKE3D/DUKE%02u.%s", i, i % 3 ? "DAT" : "EXE"); make_file(p, "MZ duke"); }
    for (unsigned i = 0; i < 200; i++) { char p[64]; snprintf(p, sizeof(p), "/Documents/Photos/IMG_%04u.JPG", i); make_file(p, "\xff\xd8\xff photo"); }
    /* round 2: a 4,000-entry disk folder (a camera card's DCIM folder) */
    make_dir("/Documents/Movies"); make_file("/Documents/Movies/HOLIDAY.AVI", "RIFF movie"); make_file("/Documents/Movies/PARTY.AVI", "RIFF movie");
    make_dir("/Documents/Copied"); make_dir("/Documents/CopyTo"); make_dir("/registry");
    make_dir("/system");   /* round 2: the session folder's parent (the file clipboard and the drag live there) */
    make_dir("/Documents/Card");
    for (unsigned i = 0; i < 4000; i++) { char p[64]; snprintf(p, sizeof(p), "/Documents/Card/DSC%05u.%s", i, i % 8 ? "JPG" : "AVI"); make_file(p, "\xff\xd8\xff card"); }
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
        if (m.data[1] == DESK_DAMAGE && getenv("DAMAGE_PROFILE"))   /* investigation aid: every damaged rectangle */
            printf("DAMAGE x=%u y=%u w=%u h=%u\n", desk_get32(m.data + 4), desk_get32(m.data + 8), desk_get32(m.data + 12), desk_get32(m.data + 16));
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
struct result { const char *name; double first_us; int at_click, cached; struct io_count first_io; double worker_cpu_us; unsigned rows; double click_us, frame_us, frame_cpu_us; unsigned turns, frame_kpx;
                double ui_cpu_us, raw_first_us; };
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
    r.click_us = start.cpu_ns / 1000.0 * factor;   /* round 2: the click's own step (adoption, update) */
    r.at_click = !app.loading && fm_same_path(app.model.path, expect);
    int shown = 0;
    for (unsigned i = 0; i < 20000 && !shown; i++) {
        if (worker_busy() || app.reading) { struct timespec t = {0, 100000}; nanosleep(&t, NULL); }
        unsigned partials_before = app.partial_revision; int filling_before = app.filling, reading_before = app.reading;
        struct frame f = turn(); start.cpu_ns += f.cpu_ns; start.damage_px += f.damage_px; start.renders += f.renders;
        if (getenv("TRIP_PROFILE") && f.cpu_ns / 1000.0 * factor > 1000.0)   /* investigation aid: the turns over 1 ms of the T23 model */
            printf("PROFILE turn %s #%u ui_ms=%.1f kpx=%u partial=%u->%u filling=%d->%d reading=%d->%d\n", name, r.turns, ui_us(&f) / 1000.0, f.damage_px / 1000,
                   partials_before, app.partial_revision, filling_before, app.filling, reading_before, app.reading);
        if (!r.turns++) { r.frame_us = ui_us(&f); r.frame_cpu_us = f.cpu_ns / 1000.0 * factor; r.frame_kpx = f.damage_px / 1000; }   /* the first frame after the click (render and upload) */
        if (!app.loading && fm_same_path(app.model.path, expect) && (r.at_click || !app.reading)) shown = 1;
    }
    assert(shown);
    pthread_mutex_lock(&io_lock); r.first_io = io_worker; uint64_t ui_host_ns = io_ui.host_ns; pthread_mutex_unlock(&io_lock);
    uint64_t worker_ns = clock_ns(wclock) - w0;
    double raw_worker_us = worker_ns / 1000.0 * factor;
    r.worker_cpu_us = (worker_ns > r.first_io.host_ns ? worker_ns - r.first_io.host_ns : 0) / 1000.0 * factor;   /* round 3: host file calls out */
    double ui_host_us = ui_host_ns / 1000.0 * factor; if (ui_host_us > ui_us(&start)) ui_host_us = ui_us(&start);
    r.cached = app.folder_cached; r.rows = app.model.count;
    r.first_us = ui_us(&start) - ui_host_us + io_t23_us(&io_ui) + (r.at_click ? 0 : io_t23_us(&r.first_io) + r.worker_cpu_us);
    r.ui_cpu_us = ui_us(&start) - ui_host_us; r.raw_first_us = ui_us(&start) + io_t23_us(&io_ui) + (r.at_click ? 0 : io_t23_us(&r.first_io) + raw_worker_us);
    settle();
    printf("PERF %s first_ms=%.1f raw_ms=%.1f ui_ms=%.1f at_click=%d cached=%d rows=%u click_ms=%.1f frame_ms=%.1f frame_cpu_ms=%.1f frame_kpx=%u turns=%u worker_io_ms=%.1f worker_cpu_ms=%.1f host_io_ms=%.1f lists=%u entries=%u stats=%u opens=%u read_kib=%llu "
           "writes=%u syncs=%u renames=%u mkdirs=%u zip_reads=%u zip_kib=%llu ioctls=%u autorun=%u\n",
           name, r.first_us / 1000.0, r.raw_first_us / 1000.0, r.ui_cpu_us / 1000.0, r.at_click, r.cached, r.rows, r.click_us / 1000.0, r.frame_us / 1000.0, r.frame_cpu_us / 1000.0, r.frame_kpx, r.turns,
           io_t23_us(&r.first_io) / 1000.0, r.worker_cpu_us / 1000.0, r.first_io.host_ns / 1000.0 * factor / 1000.0,
           r.first_io.lists, r.first_io.entries, r.first_io.stats, r.first_io.opens, (unsigned long long)(r.first_io.read_bytes / 1024),
           r.first_io.writes, r.first_io.syncs, r.first_io.renames, r.first_io.mkdirs, r.first_io.zip_reads, (unsigned long long)(r.first_io.zip_bytes / 1024),
           r.first_io.ioctls, r.first_io.autorun);
    return r;
}
static void target(const struct result *r, double limit_us, const char *what)
{ printf("%s target %s first_ms=%.1f limit_ms=%.1f (%s)\n", r->first_us <= limit_us ? "PASS" : "GAP", r->name, r->first_us / 1000.0, limit_us / 1000.0, what); }
static void check(int ok, const char *what) { printf("%s %s\n", ok ? "PASS" : "FAIL", what); if (!ok) failures++; }
/* round 3: a revisit as the T23 runs it. The click and its frame come first (the worker is held at its listing); then
 * the worker's revalidation is published in a turn of its own: an unchanged listing must cost no repaint there. */
struct trip { double click_frame_us, publish_us; unsigned publish_kpx, publish_renders; int cached, unchanged; };
static struct trip measure_trip(const char *name, void (*op)(void *), void *arg, const char *expect)
{
    struct trip t = {0};
    pthread_mutex_lock(&list_gate_lock); list_gate_armed = 1; list_gate_held = 0; pthread_mutex_unlock(&list_gate_lock);
    uint64_t cpu = clock_ns(CLOCK_THREAD_CPUTIME_ID);
    op(arg);
    struct frame f = {.cpu_ns = clock_ns(CLOCK_THREAD_CPUTIME_ID) - cpu};
    struct frame g = turn(); f.cpu_ns += g.cpu_ns; f.damage_px += g.damage_px;
    t.click_frame_us = ui_us(&f); t.cached = app.folder_cached && fm_same_path(app.model.path, expect) && !app.loading;
    for (unsigned i = 0; i < 20000; i++) {   /* the worker reached its listing: let it go and wait for its answer */
        pthread_mutex_lock(&list_gate_lock); int held = list_gate_held; pthread_mutex_unlock(&list_gate_lock);
        if (held) break;
        struct timespec pause = {0, 100000}; nanosleep(&pause, NULL);
    }
    pthread_mutex_lock(&list_gate_lock); list_gate_armed = 0; pthread_cond_broadcast(&list_gate_cond); pthread_mutex_unlock(&list_gate_lock);
    for (unsigned i = 0; i < 20000; i++) {
        struct files_worker *w = app.worker; pthread_mutex_lock(&w->lock); int ready = w->result != NULL; pthread_mutex_unlock(&w->lock);
        if (ready) break;
        struct timespec pause = {0, 100000}; nanosleep(&pause, NULL);
    }
    unsigned revalidated = app.revalidated_unchanged;
    if (getenv("TRIP_PROFILE")) {   /* investigation aid: the publication run alone, and what it left to repaint */
        uint64_t c0 = clock_ns(CLOCK_THREAD_CPUTIME_ID); scan_poll(&app); uint64_t c1 = clock_ns(CLOCK_THREAD_CPUTIME_ID);
        printf("PROFILE trip %s scan_poll_ms=%.2f dirty=%d update_regions=%u\n", name, (c1 - c0) / 1e6 * factor, ui.dirty, ui.update_count);
    }
    struct frame h = turn();
    t.publish_us = ui_us(&h); t.publish_kpx = h.damage_px / 1000; t.publish_renders = h.renders;
    t.unchanged = app.revalidated_unchanged != revalidated;
    printf("PERF trip %s click_frame_ms=%.1f publish_ms=%.1f publish_kpx=%u publish_renders=%u cached=%d unchanged_on_worker=%d\n", name,
           t.click_frame_us / 1000.0, t.publish_us / 1000.0, t.publish_kpx, t.publish_renders, t.cached, t.unchanged);
    settle();
    return t;
}
static void no_writes(const struct result *r)
{
    char text[256]; snprintf(text, sizeof(text), "no write, sync or rename between the click and the rows: %s", r->name);
    check(!r->first_io.writes && !r->first_io.syncs && !r->first_io.renames && !r->first_io.mkdirs && !io_ui.writes && !io_ui.syncs, text);
}

static void op_navigate(void *path) { assert(!files_navigate(&app, path)); }
static void op_command(void *id) { command(&app, (int)(intptr_t)id); }
static int find(const char *name) { for (unsigned i = 0; i < app.model.count; i++) if (!strcmp(app.model.entries[i].name, name)) return (int)i; return -1; }
/* ---- round 2: one UI step of a large folder (a key, the wheel, a click, a redraw): the input and the frame it
 * causes, on the UI thread, at the T23 rates (CPU x factor, surface upload) ---- */
static uint64_t input_clock = 1000000000ull;
static void input(unsigned type, unsigned code, int value, int value2)
{
    input_clock += 300000000ull;   /* never a double click */
    struct ciuki_input_event e = {.type = type, .code = code, .value = value, .value2 = value2, .monotonic_ns = input_clock};
    du_input(&ui, &e);
}
static void op_key(void *code) { input(CIUKI_INPUT_KEY, (unsigned)(intptr_t)code, 1, 0); input(CIUKI_INPUT_KEY, (unsigned)(intptr_t)code, 0, 0); }
static void op_wheel(void *rows)
{
    struct du_widget *list = W(&app, W_LIST);
    input(CIUKI_INPUT_MOTION, 0, list->box.x + list->box.w / 2, list->box.y + list->box.h / 2);
    struct ciuki_input_event wheel = {.type = CIUKI_INPUT_WHEEL, .value = (int)(intptr_t)rows}; du_input(&ui, &wheel);
}
static void op_scroll_end(void *unused)
{ (void)unused; struct du_widget *list = W(&app, W_LIST); int v = list->scroll, h = list->hscroll; du_list_ensure(list, list->count - 1); du_list_scrolled(&ui, list, v, h); }
static void op_click_row(void *index)
{
    struct du_widget *list = W(&app, W_LIST); struct du_rect at = du_list_label(list, (unsigned)(intptr_t)index);
    input(CIUKI_INPUT_MOTION, 0, at.x + at.w / 2, at.y + at.h / 2); input(CIUKI_INPUT_BUTTON, 1, 1, 0); input(CIUKI_INPUT_BUTTON, 1, 0, 0);
}
static void op_redraw(void *unused) { (void)unused; du_invalidate(&ui, (struct du_rect){0, 0, 760, 520}); }
/* a click on a Details column header (sort by it; again: the other direction) */
static void op_header(void *column)
{
    struct du_widget *list = W(&app, W_LIST); assert(list->view == DU_DETAILS);
    int x = list->box.x + 2 + 12; for (unsigned c = 0; c < (unsigned)(intptr_t)column; c++) x += list->columns[c].width;
    input(CIUKI_INPUT_MOTION, 0, x, list->box.y + 10); input(CIUKI_INPUT_BUTTON, 1, 1, 0); input(CIUKI_INPUT_BUTTON, 1, 0, 0);
}
static void op_select_all(void *unused) { (void)unused; command(&app, C_SELECT_ALL); }
static void op_type(void *ch)   /* type-ahead: one key of a name typed in the list */
{ struct du_event e = {.type = DU_EV_KEY, .ch = (unsigned)(uintptr_t)ch}; key(&app, &e); }
static double step_worst;
static double ui_step(const char *name, void (*op)(void *), void *arg)
{
    uint64_t cpu = clock_ns(CLOCK_THREAD_CPUTIME_ID);
    op(arg);
    struct frame f = {.cpu_ns = clock_ns(CLOCK_THREAD_CPUTIME_ID) - cpu};
    struct frame t = turn(); f.cpu_ns += t.cpu_ns; f.damage_px += t.damage_px; f.renders += t.renders;
    double us = ui_us(&f);
    /* a sort of a large list continues over the next turns (files_sort_async): each turn is a step of its own */
    unsigned turns = 1;
    for (unsigned i = 0; i < 2000 && app.sort_task.active; i++) {
        struct timespec pause = {0, 1100000}; nanosleep(&pause, NULL); ui.now += 1100000;   /* the task's 1 ms wake */
        struct frame g = turn(); double g_us = ui_us(&g); turns++; if (g_us > us) us = g_us;
    }
    if (us > step_worst) step_worst = us;
    printf("PERF step %s ui_ms=%.1f damage_kpx=%u renders=%u turns=%u lazy=%d active=%u scroll=%d\n", name, us / 1000.0, f.damage_px / 1000, f.renders,
           turns, app.rows_lazy, app.model.active, W(&app, W_LIST)->scroll);
    settle();
    return us;
}
static void large_folder_steps(const char *label)
{
    char name[160];
    du_focus(&ui, W_LIST);
    static const struct { const char *what; void (*op)(void *); intptr_t arg; } steps[] = {
        {"click a row", op_click_row, 2}, {"Down", op_key, DU_KEY_DOWN}, {"Page Down", op_key, DU_KEY_PGDN}, {"End", op_key, DU_KEY_END},
        {"Up", op_key, DU_KEY_UP}, {"Home", op_key, DU_KEY_HOME}, {"wheel 3 rows", op_wheel, -3}, {"scroll to the end", op_scroll_end, 0},
        {"redraw the window", op_redraw, 0}, {"Select All", op_select_all, 0}, {"Home", op_key, DU_KEY_HOME}, {"click a row", op_click_row, 5},
        {"sort by Name, descending", op_header, 0}, {"sort by Name, ascending", op_header, 0}, {"sort by Type", op_header, 2}, {"sort by Name", op_header, 0},
        {"type-ahead", op_type, 0},
    };
    for (unsigned k = 0; k < sizeof(steps) / sizeof(*steps); k++) {
        snprintf(name, sizeof(name), "%s (%s)", steps[k].what, label);
        if (steps[k].op == op_header && W(&app, W_LIST)->view != DU_DETAILS) continue;
        double us = 0;
        if (steps[k].op == op_type) {   /* each key of the typed name is one step; the slowest counts */
            const char *typed = strstr(label, "Card") ? "DSC0399" : "FILE399";
            for (const char *p = typed; *p; p++) { char one[160]; snprintf(one, sizeof(one), "%s '%c'", name, *p);
                double k_us = ui_step(one, op_type, (void *)(uintptr_t)(unsigned char)*p); if (k_us > us) us = k_us; }
        } else us = ui_step(name, steps[k].op, (void *)steps[k].arg);
        printf("%s target step %s first_ms=%.1f limit_ms=%.1f (scrolling and keyboard movement at the frame rate)\n", us <= T23_FRAME_US ? "PASS" : "GAP",
               name, us / 1000.0, T23_FRAME_US / 1000.0);
    }
    const char *typed = strstr(label, "Card") ? "DSC03990.AVI" : "FILE3990.TXT";
    check(app.model.active < app.model.count && !strncmp(app.model.entries[app.model.active].name, typed, 7) && W(&app, W_LIST)->count == app.model.count,
          "the large folder's keys, sorts and type-ahead keep the list complete and reach the typed name");
}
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
static int file_writable(const char *guest) { char p[FM_PATH + 64]; struct stat st; return !host(guest, p) && !stat(p, &st) && (st.st_mode & 0200); }
static void select_names(const char *a, const char *b)
{
    for (unsigned i = 0; i < app.model.count; i++) app.model.entries[i].selected = 0;
    int i = find(a); assert(i >= 0); fm_select(&app.model, (unsigned)i, 0);
    if (b) { int j = find(b); assert(j >= 0); app.model.entries[j].selected = 1; }
    files_update(&app);
}
static void wait_jobs(void)
{
    for (unsigned i = 0; i < 20000 && (app.zip_stage_job || app.job_active || app.loading || app.reading); i++) {
        struct timespec t = {0, 200000}; nanosleep(&t, NULL); (void)turn();
        if (app.job.state == FM_REPLACE) { printf("FAIL a copy out of the archive asked to replace a file\n"); failures++; break; }
    }
    settle();
}
/* round 2, lead decision 3: Ctrl+C, Copy To and drag out of a compressed folder (the copies are made in the Temp folder
 * and handed to the ordinary clipboard, Copy To and drag paths). The window shows Amiga\Collection 09\Game 345. */
static void zip_out_checks(void)
{
    const char *game = "zip:/Documents/RetroRobaCiuki.zip|Amiga/Collection 09/Game 345/";
    check(!strcmp(app.model.path, game), "the archive's game folder is shown");
    /* 1. Ctrl+C of two members: the clipboard names their writable copies */
    select_names("FILE02.TXT", "FILE03.TXT");
    check(!W(&app, C_COPY)->disabled, "Copy is enabled for a selection in a compressed folder");
    command(&app, C_COPY); wait_jobs();
    int ok = app.model.clipboard_count == 2 && !app.model.cut;
    for (unsigned i = 0; ok && i < 2; i++) {
        char want[64]; snprintf(want, sizeof(want), "Ciuki Amiga 09 345 %02u\r\n", i + 2);
        ok = strstr(app.model.clipboard[i], "/Temporary Directory ") && file_is(app.model.clipboard[i], want) && file_writable(app.model.clipboard[i]);
    }
    check(ok, "Ctrl+C in a compressed folder puts writable extracted copies on the clipboard");
    /* 2. Ctrl+C of a folder, then at once a click on the destination and Paste (the copy is still being prepared):
     * the navigation does not cancel it and the Paste waits for it */
    command(&app, C_UP); settle();
    select_names("Game 345", NULL);
    command(&app, C_COPY);
    assert(!files_navigate(&app, "/Documents/Copied"));
    command(&app, C_PASTE); wait_jobs();
    check(file_is("/Documents/Copied/Game 345/FILE01.TXT", "Ciuki Amiga 09 345 01\r\n") && file_is("/Documents/Copied/Game 345/FILE10.TXT", "Ciuki Amiga 09 345 10\r\n"),
          "a folder copied out of the archive and pasted at once (after a navigation) arrives with its members");
    check(file_writable("/Documents/Copied/Game 345/FILE01.TXT"), "the pasted copy is an ordinary writable file");
    /* 3. Copy To Folder */
    assert(!files_navigate(&app, game)); settle();
    select_names("FILE04.TXT", NULL);
    command(&app, FILES_COPY_TO); wait_jobs();
    check(du_dialog_id(&ui) == D_OP_DEST, "Copy To in a compressed folder opens the folder dialog with the extracted copies");
    if (du_dialog_id(&ui) == D_OP_DEST) {
        du_dialog_close(&ui);
        struct du_event e = {.type = DU_EV_DIALOG, .id = D_OP_DEST, .index = 0, .text = "/Documents/CopyTo"}; files_event(&ui, &e, &app);
        wait_jobs();
    }
    check(file_is("/Documents/CopyTo/FILE04.TXT", "Ciuki Amiga 09 345 04\r\n"), "Copy To Folder copies a member out of the archive");
    /* 4. a drag: round 4, the items at once (a promise that names them), the copies when the drop asks for them (the
     * desktop's DRAG_END with the effect), then the data object is the copies */
    select_names("FILE05.TXT", "FILE06.TXT");
    unsigned before = drags;
    struct du_event drag = {.type = DU_EV_DRAG, .id = W_LIST, .key = 1}; drag_start(&app, &drag); wait_jobs();
    char **paths = NULL; char *types = NULL; unsigned count = 0;
    int named = !fm_drag_load_promise(&app.model.fs, &paths, &types, &count);
    check(drags == before + 1 && drag_count == 2 && drag_button == 1 && named && count == 2 && types[0] == 'F' && !app.zip_stage_job &&
          !strcmp(paths[0], "/Documents/RetroRobaCiuki.zip/Amiga/Collection 09/Game 345/FILE05.TXT") &&
          fm_drag_load(&app.model.fs, &paths, &types, &count) == -EINPROGRESS,
          "round 4: a drag out of the archive begins at once with its items named, nothing extracted while it moves");
    if (named) fm_drag_free(paths, types, count);
    {   /* another Files window under the drag (here the same window on a disk folder): the promise's items are a copy */
        assert(!files_navigate(&app, "/Documents/CopyTo")); settle();
        struct du_widget *list = W(&app, W_LIST); int x = list->box.x + list->box.w / 2, y = list->box.y + list->box.h - 8;
        app.drag_status = twin_drag_status;
        files_drag_over(&app, 9001, 0, x, y, 0); unsigned plain = status_effect, plain_allowed = status_allowed;
        files_drag_over(&app, 9001, 0, x, y, FM_KEY_SHIFT); unsigned shifted = status_effect;
        files_drag_over(&app, 9001, 1, x, y, 0); app.drag_status = NULL;
        /* round 5: compressed folders are writable: Shift moves the items out (the members go once the copies are taken) */
        check(plain == FM_EFFECT_COPY && plain_allowed == (FM_EFFECT_COPY | FM_EFFECT_MOVE) && shifted == FM_EFFECT_MOVE && app.drag_promised,
              "a Files window evaluates the promised items as a copy; round 5: Shift moves them out of the archive");
        assert(!files_navigate(&app, game)); settle();
    }
    files_drag_end(&app, FM_EFFECT_COPY); wait_jobs();
    int loaded = !fm_drag_load(&app.model.fs, &paths, &types, &count);
    check(loaded && count == 2 && types[0] == 'F' &&
          file_is(paths[0], "Ciuki Amiga 09 345 05\r\n") && file_is(paths[1], "Ciuki Amiga 09 345 06\r\n"),
          "its drop asks for the data: the copies are extracted and offered to the drop target");
    if (loaded) fm_drag_free(paths, types, count);
    files_drag_end(&app, FM_EFFECT_COPY);   /* the desktop's DRAG_END after the drop: nothing more */
    check(!app.zip_stage_job, "the drag's second DRAG_END (after the drop) starts nothing");
    select_names("FILE03.TXT", NULL); drag_start(&app, &drag);
    files_drag_end(&app, FM_EFFECT_NONE); wait_jobs();
    check(fm_drag_load(&app.model.fs, &paths, &types, &count) == -ENOENT && !app.zip_stage_job,
          "a drag out of the archive that ends without a drop extracts nothing and removes its data object");
    printf("PERF zip-out clipboard=%u copied_folder=%d copy_to=%d drags=%u\n", app.model.clipboard_count,
           file_is("/Documents/Copied/Game 345/FILE05.TXT", "Ciuki Amiga 09 345 05\r\n"), file_is("/Documents/CopyTo/FILE04.TXT", "Ciuki Amiga 09 345 04\r\n"), drags);
}

/* round 3 (lead, 15:10): as Windows XP. (1) Ctrl+C takes the clipboard at once with a promise (delayed rendering):
 * a reader during the extraction gets the promise, never the previous clipboard, and the files when they are ready;
 * the standard copy dialog shows meanwhile. (2) A Paste in another window waits for that promise. (3) Cancel stops
 * the copy and removes only what it created. (4) A drag begins at once; its data object becomes the items when ready. */
static void wait_gate(void)
{
    for (unsigned i = 0; i < 20000; i++) {
        pthread_mutex_lock(&gate_lock); int reached = gate_reached; pthread_mutex_unlock(&gate_lock);
        if (reached) return;
        struct timespec t = {0, 200000}; nanosleep(&t, NULL); (void)turn();
    }
    printf("FAIL the extraction never reached the gate\n"); failures++;
}
static void turns_for(unsigned ms) { for (unsigned i = 0; i < ms; i++) { struct timespec t = {0, 1000000}; nanosleep(&t, NULL); (void)turn(); } }
static void cancel_dialog(void)
{ du_dialog_close(&ui); struct du_event e = {.type = DU_EV_DIALOG, .id = D_ZIP_STAGE, .index = 0}; files_event(&ui, &e, &app); }
static void zip_round3_checks(void)
{
    const char *game = "zip:/Documents/RetroRobaCiuki.zip|Amiga/Collection 09/Game 345/";
    struct fm_model *other = calloc(1, sizeof(*other)), *owner = calloc(1, sizeof(*other)); assert(other && owner);
    fm_init(other, &vfs); fm_init(owner, &vfs);
    /* 1. the previous clipboard, then Ctrl+C held after one of two members */
    owner->clipboard = calloc(1, sizeof(char *)); owner->clipboard[0] = strdup("/Documents/Movies/HOLIDAY.AVI"); owner->clipboard_count = 1;
    assert(!fm_clipboard_save(owner)); fm_clipboard_clear(owner);
    assert(!files_navigate(&app, game)); settle();
    select_names("FILE07.TXT", "FILE08.TXT");
    uint64_t delay = app.progress_delay_ns; app.progress_delay_ns = 0;   /* the copy dialog at once (a long copy's, after a second) */
    gate_arm(1); command(&app, C_COPY); wait_gate(); (void)turn();
    int pending = fm_clipboard_load(other);
    check(pending == -EINPROGRESS && other->clipboard_pending && !other->clipboard_count,
          "during the extraction the clipboard holds the copy's promise: a reader waits, the previous clipboard is gone");
    check(du_dialog_id(&ui) == D_ZIP_STAGE, "the copy out of the archive shows the standard copy dialog with Cancel");
    gate_release(); wait_jobs();
    int loaded = fm_clipboard_load(other);
    check(!loaded && !other->clipboard_pending && other->clipboard_count == 2 && strstr(other->clipboard[0], "/Temporary Directory ") &&
          file_is(other->clipboard[0], "Ciuki Amiga 09 345 07\r\n") && file_is(other->clipboard[1], "Ciuki Amiga 09 345 08\r\n"),
          "when the extraction ends the promise becomes the copies (delayed rendering)");
    check(du_dialog_id(&ui) != D_ZIP_STAGE && !app.zip_stage_job, "the copy dialog closes when the copy ends");
    /* 2. another window's promise: a Paste here waits for it, then pastes its files; a withdrawn promise pastes nothing */
    assert(!files_navigate(&app, "/Documents/Copied")); settle();
    assert(!fm_clipboard_promise(owner, 4242));
    command(&app, C_PASTE); turns_for(150);
    check(app.paste_wait[0] && !app.job_active && !file_is("/Documents/Copied/PARTY.AVI", "RIFF movie"),
          "a Paste made while another window's copy is extracted waits for it (no previous clipboard pasted)");
    owner->clipboard = calloc(1, sizeof(char *)); owner->clipboard[0] = strdup("/Documents/Movies/PARTY.AVI"); owner->clipboard_count = 1;
    check(!fm_clipboard_publish(owner), "the other window publishes its files in place of the promise");
    for (unsigned i = 0; i < 2000 && app.paste_wait[0]; i++) { struct timespec t = {0, 1000000}; nanosleep(&t, NULL); (void)turn(); }
    wait_jobs();
    check(!app.paste_wait[0] && file_is("/Documents/Copied/PARTY.AVI", "RIFF movie"), "the waiting Paste pastes the promised files when they arrive");
    fm_clipboard_clear(owner);
    assert(!fm_clipboard_promise(owner, 4343));
    command(&app, C_PASTE); turns_for(50);
    check(app.paste_wait[0], "a second Paste waits for a new promise");
    check(fm_clipboard_withdraw(owner) == 0, "the other window's copy is cancelled: its promise is withdrawn");
    for (unsigned i = 0; i < 2000 && app.paste_wait[0]; i++) { struct timespec t = {0, 1000000}; nanosleep(&t, NULL); (void)turn(); }
    check(!app.paste_wait[0] && !app.job_active && !du_dialog_id(&ui) && !app.model.clipboard_count,
          "a Paste waiting for a withdrawn promise ends with nothing pasted and no error");
    /* 3. Cancel: a folder copy held after three of its ten members; only what this copy created goes */
    assert(!files_navigate(&app, "zip:/Documents/RetroRobaCiuki.zip|Amiga/Collection 09/")); settle();
    make_file("/tmp/Temporary Directory 1 for RetroRobaCiuki.zip/Amiga/Collection 09/KEEP.TXT", "kept");
    select_names("Game 345", NULL);
    gate_arm(3); command(&app, C_COPY); wait_gate(); (void)turn();
    const char *partial = "/tmp/Temporary Directory 1 for RetroRobaCiuki.zip/Amiga/Collection 09/Game 345/FILE03.TXT";
    check(file_is(partial, "Ciuki Amiga 09 345 03\r\n") && du_dialog_id(&ui) == D_ZIP_STAGE, "the folder's copy is under way with its dialog");
    cancel_dialog(); gate_release(); wait_jobs();
    struct stat st; char p[FM_PATH + 64];
    check(!app.zip_stage_job && du_dialog_id(&ui) != D_ZIP_STAGE, "Cancel ends the copy and its dialog");
    check(!host("/tmp/Temporary Directory 1 for RetroRobaCiuki.zip/Amiga/Collection 09/Game 345", p) && stat(p, &st) != 0,
          "Cancel removes the partial copy (every file and folder that copy created)");
    check(file_is("/tmp/Temporary Directory 1 for RetroRobaCiuki.zip/Amiga/Collection 09/KEEP.TXT", "kept"), "Cancel removes nothing else in the Temp folder");
    check(!fm_clipboard_load(other) && !other->clipboard_count && !other->clipboard_pending, "a cancelled copy leaves an empty clipboard, not a promise");
    /* 4. a drag begins at once with its items; its drop asks for the data: the extraction runs then, with the copy
     * dialog; the data object stays a promise until the copies are there; a cancelled one is removed */
    assert(!files_navigate(&app, game)); settle();
    select_names("FILE09.TXT", NULL);
    unsigned before = drags;
    struct du_event drag = {.type = DU_EV_DRAG, .id = W_LIST, .key = 1}; drag_start(&app, &drag);
    char **paths = NULL; char *types = NULL; unsigned count = 0;
    check(drags == before + 1 && drag_count == 1 && !app.zip_stage_job && fm_drag_load(&app.model.fs, &paths, &types, &count) == -EINPROGRESS,
          "a drag out of the archive begins at once with a pending data object (nothing extracted yet)");
    gate_arm(0); files_drag_end(&app, FM_EFFECT_COPY); wait_gate(); (void)turn();
    check(app.zip_stage_job && du_dialog_id(&ui) == D_ZIP_STAGE && fm_drag_load(&app.model.fs, &paths, &types, &count) == -EINPROGRESS,
          "the drop asks for the data: the copy dialog shows the extraction, the object is still a promise");
    gate_release(); wait_jobs();
    int got = !fm_drag_load(&app.model.fs, &paths, &types, &count);
    check(got && count == 1 && file_is(paths[0], "Ciuki Amiga 09 345 09\r\n"), "the data object becomes the extracted copy when it is ready");
    if (got) fm_drag_free(paths, types, count);
    select_names("FILE10.TXT", NULL);
    drag_start(&app, &drag);
    gate_arm(0); files_drag_end(&app, FM_EFFECT_COPY); wait_gate(); (void)turn();
    cancel_dialog(); gate_release(); wait_jobs();
    check(fm_drag_load(&app.model.fs, &paths, &types, &count) == -ENOENT, "a cancelled drag's data object is removed (the desktop ends the drop)");
    app.progress_delay_ns = delay;
    fm_destroy(other); fm_destroy(owner); free(other); free(owner);
}


/* round 5 (lead decision 1, Windows XP: KB 306531): compressed folders are writable. Send To > Compressed (zipped)
 * Folder, New Folder named in place, Paste (and the replace question), Delete (the permanent delete's question), Cut
 * and Paste out (the member goes once the paste took its copy), a Shift-drag out, a drop on a .zip icon, Cancel (the
 * archive as it was) and File > New > Compressed (zipped) Folder (the registry's ShellNew Data). */
static void wait_edit(void)
{
    for (unsigned i = 0; i < 20000 && (app.zip_edit_job || app.zip_stage_job || app.job_active || app.loading || app.reading); i++) {
        struct timespec t = {0, 200000}; nanosleep(&t, NULL); (void)turn();
    }
    settle();
}
static void answer(int id, int index)
{ du_dialog_close(&ui); struct du_event e = {.type = DU_EV_DIALOG, .id = id, .index = index}; files_event(&ui, &e, &app); }
struct zip_rows { unsigned count, named; const char *name; };
static int zip_row(void *ctx, const struct fm_shell_item *item)
{ struct zip_rows *r = ctx; r->count++; if (r->name && !strcmp(item->name, r->name)) r->named++; return 0; }
/* The rows of a folder of an archive, read again from the disk (name: how many are called so). */
static unsigned archive_rows(const char *location, const char *name)
{
    char mapped[FM_PATH]; assert(!map_location(location, mapped, sizeof(mapped)));
    struct zip_rows r = {0, 0, name};   /* the kept index is read again when the archive changed (path, size, times, file) */
    int e = files_zip_list(mapped, zip_row, &r);
    return e ? 0xFFFFFFFFu : name ? r.named : r.count;
}
static int host_exists(const char *guest) { char p[FM_PATH + 64]; struct stat st; return !host(guest, p) && !stat(p, &st); }
static size_t host_bytes(const char *guest, unsigned char *out, size_t cap)
{
    char p[FM_PATH + 64]; if (host(guest, p)) return 0;
    int fd = open(p, O_RDONLY); if (fd < 0) return 0;
    ssize_t n = read(fd, out, cap); close(fd); return n > 0 ? (size_t)n : 0;
}
static void zip_round5_checks(void)
{
    app.zip_update = twin_zip_update;
    const char *zip = "zip:/Documents/Movies/HOLIDAY.zip|";
    /* 1. Send To > Compressed (zipped) Folder: a new archive beside the selection, named after its first item */
    assert(!files_navigate(&app, "/Documents/Movies")); settle();
    select_names("HOLIDAY.AVI", "PARTY.AVI");
    sendto_menu_build(&app, 0);
    struct files_operations *o = operations(&app);
    check(o && o->target_count >= 6 && !strcmp(o->labels[5], "Compressed (zipped) Folder"), "Send To lists Compressed (zipped) Folder");
    command(&app, OP_SEND_BASE + 5); wait_edit();
    check(find("HOLIDAY.zip") >= 0 && app.model.active == (unsigned)find("HOLIDAY.zip") && app.model.entries[app.model.active].selected,
          "Send To > Compressed (zipped) Folder makes HOLIDAY.zip beside the selection and selects it");
    check(archive_rows(zip, NULL) == 2 && archive_rows(zip, "HOLIDAY.AVI") == 1 && archive_rows(zip, "PARTY.AVI") == 1, "the new archive holds both files");
    check(host_exists("/Documents/Movies/HOLIDAY.AVI"), "Send To copies: the sources stay");
    /* 2. New Folder in the archive: created, then named in place */
    assert(!files_navigate(&app, zip)); settle();
    select_names("HOLIDAY.AVI", NULL);
    check(!W(&app, C_DELETE)->disabled && !W(&app, C_CUT)->disabled, "the toolbar's Delete and Cut are not greyed in a compressed folder");
    select_names("HOLIDAY.AVI", NULL); app.model.entries[app.model.active].selected = 0; files_update(&app);
    command(&app, C_NEW_FOLDER); wait_edit();
    int folder = find("New Folder");
    check(folder >= 0 && app.rename_index == folder, "New Folder in a compressed folder is created and named in place");
    if (app.rename_index >= 0) { du_set_text(W(&app, W_RENAME), "Clips"); rename_commit(&app); wait_edit(); }
    check(find("Clips") >= 0 && find("New Folder") < 0 && archive_rows(zip, "Clips") == 1, "the name typed in place renames it in the archive");
    /* 3. Paste into the archive's folder; the same name again asks Explorer's question, and Yes replaces */
    struct fm_model *clip = calloc(1, sizeof(*clip)); assert(clip); fm_init(clip, &vfs);
    clip->clipboard = calloc(1, sizeof(char *)); clip->clipboard[0] = strdup("/Documents/Copied/PARTY.AVI"); clip->clipboard_count = 1;
    assert(!fm_clipboard_save(clip)); fm_clipboard_clear(clip);
    assert(!files_navigate(&app, "zip:/Documents/Movies/HOLIDAY.zip|Clips/")); settle();
    (void)fm_clipboard_load(&app.model); files_update(&app);
    check(!W(&app, C_PASTE)->disabled, "Paste is enabled in a compressed folder");
    command(&app, C_PASTE); wait_edit();
    check(find("PARTY.AVI") >= 0 && host_exists("/Documents/Copied/PARTY.AVI"), "Paste compresses a copy of the file into the archive's folder");
    command(&app, C_PASTE); wait_edit();
    check(du_dialog_id(&ui) == D_ZIP_REPLACE && strstr(ui.dialog.text, "already contains a file named 'PARTY.AVI'"), "the same name asks whether to replace it");
    if (du_dialog_id(&ui) == D_ZIP_REPLACE) { answer(D_ZIP_REPLACE, 0); wait_edit(); }
    check(du_dialog_id(&ui) != D_ZIP_REPLACE && archive_rows("zip:/Documents/Movies/HOLIDAY.zip|Clips/", "PARTY.AVI") == 1, "Yes replaces it (one member of that name)");
    /* 4. Delete: the permanent delete's question (no Recycle Bin), then the member goes and its folder stays */
    select_names("PARTY.AVI", NULL); command(&app, C_DELETE);
    check(du_dialog_id(&ui) == D_ZIP_DELETE && strstr(ui.dialog.text, "Delete 'PARTY.AVI' from this compressed (zipped) folder?") && strstr(ui.dialog.text, "do not go to the Recycle Bin"),
          "Delete in a compressed folder asks the permanent delete's question (round 6: Windows terms, Confirm File Delete)");
    if (du_dialog_id(&ui) == D_ZIP_DELETE) { answer(D_ZIP_DELETE, 0); wait_edit(); }
    check(find("PARTY.AVI") < 0 && archive_rows(zip, "Clips") == 1, "Yes removes the member; its folder stays");
    /* 5. Cut in the archive, Paste in a disk folder: the paste moves the copy, then the member goes (delete-on-paste) */
    assert(!files_navigate(&app, zip)); settle();
    select_names("HOLIDAY.AVI", NULL);
    check(!W(&app, C_CUT)->disabled, "Cut is enabled in a compressed folder");
    command(&app, C_CUT); wait_edit();
    check(app.model.cut && app.model.clipboard_count == 1 && app.zip_watch, "Cut extracts the copy for the clipboard as a move and watches it");
    assert(!files_navigate(&app, "/Documents/CopyTo")); settle();
    command(&app, C_PASTE); wait_edit();
    for (unsigned i = 0; i < 4000 && (app.zip_watch || app.zip_edit_job); i++) { struct timespec t = {0, 1000000}; nanosleep(&t, NULL); (void)turn(); }
    wait_edit();
    check(file_is("/Documents/CopyTo/HOLIDAY.AVI", "RIFF movie") && archive_rows(zip, "HOLIDAY.AVI") == 0 && archive_rows(zip, "PARTY.AVI") == 1,
          "the pasted Cut moved the file out of the archive (extracted, then removed)");
    /* 6. a Shift-drag out: the drop's target moves the copy away; the member goes */
    assert(!files_navigate(&app, zip)); settle();
    select_names("PARTY.AVI", NULL);
    struct du_event drag = {.type = DU_EV_DRAG, .id = W_LIST, .key = 1}; drag_start(&app, &drag);
    files_drag_end(&app, FM_EFFECT_MOVE); wait_edit();
    char **paths = NULL; char *types = NULL; unsigned count = 0;
    int loaded = !fm_drag_load(&app.model.fs, &paths, &types, &count);
    check(loaded && count == 1 && app.zip_watch, "a Shift-drag's drop gets the extracted copy and the source watches it");
    if (loaded) {
        char from[FM_PATH + 64], to[FM_PATH + 64]; assert(!host(paths[0], from) && !host("/Documents/CopyTo/PARTY.AVI", to));
        check(!rename(from, to), "the drop target moves the copy (as the desktop's move would)");
        fm_drag_free(paths, types, count);
    }
    for (unsigned i = 0; i < 4000 && (app.zip_watch || app.zip_edit_job); i++) { struct timespec t = {0, 1000000}; nanosleep(&t, NULL); (void)turn(); }
    wait_edit();
    check(archive_rows(zip, "PARTY.AVI") == 0 && archive_rows(zip, "Clips") == 1, "the member moved out by the drop is removed from the archive");
    /* 7. a drop on the .zip file's icon: Ctrl copies the file into the archive's root, a plain drag on its volume moves */
    assert(!files_navigate(&app, "/Documents/Movies")); settle();
    int icon = find("HOLIDAY.zip"); assert(icon >= 0);
    struct du_rect at = du_list_label(W(&app, W_LIST), (unsigned)icon); int x = at.x + at.w / 2, y = at.y + at.h / 2;
    char *dropped[] = {"/Documents/CopyTo/HOLIDAY.AVI"}; char dropped_types[] = {'F'};
    assert(!fm_drag_save(&app.model.fs, dropped, dropped_types, 1));
    app.drag_status = twin_drag_status;
    files_drag_over(&app, 9101, 0, x, y, 0); unsigned plain = status_effect;
    files_drag_over(&app, 9101, 0, x, y, FM_KEY_CTRL); unsigned ctrl = status_effect;
    app.drag_status = NULL;
    check(plain == FM_EFFECT_MOVE && ctrl == FM_EFFECT_COPY, "a .zip icon takes a drop: a move on its volume, Ctrl a copy (as any folder)");
    files_drag_drop(&app, 9101, x, y, FM_EFFECT_COPY); wait_edit();
    check(archive_rows(zip, "HOLIDAY.AVI") == 1 && host_exists("/Documents/CopyTo/HOLIDAY.AVI"), "the dropped file is copied into the archive's root");
    /* 7b. round 6: a drag between folders of the same archive, in its own window: the member moves into Clips/ in one
     * rewrite (Ctrl: a copy), nothing is extracted, the drag's promise is withdrawn */
    assert(!files_navigate(&app, zip)); settle();
    select_names("HOLIDAY.AVI", NULL);
    { struct du_event drag2 = {.type = DU_EV_DRAG, .id = W_LIST, .key = 1}; drag_start(&app, &drag2); wait_jobs(); }
    int clips = find("Clips"); assert(clips >= 0);
    struct du_rect cr = du_list_label(W(&app, W_LIST), (unsigned)clips); int cx = cr.x + cr.w / 2, cy = cr.y + cr.h / 2;
    app.drag_status = twin_drag_status;
    files_drag_over(&app, 9201, 0, cx, cy, 0); unsigned in_plain = status_effect;
    files_drag_over(&app, 9201, 0, cx, cy, FM_KEY_CTRL); unsigned in_ctrl = status_effect;
    app.drag_status = NULL;
    check(app.zip_drag_token && in_plain == FM_EFFECT_MOVE && in_ctrl == FM_EFFECT_COPY,
          "round 6: a folder of the same archive takes the window's own items: a move, Ctrl a copy");
    files_drag_drop(&app, 9201, cx, cy, FM_EFFECT_MOVE); files_drag_end(&app, FM_EFFECT_MOVE); wait_edit();
    check(!app.zip_drag_token && !app.zip_stage_job && archive_rows(zip, "HOLIDAY.AVI") == 0 &&
          archive_rows("zip:/Documents/Movies/HOLIDAY.zip|Clips/", "HOLIDAY.AVI") == 1,
          "round 6: the member moved into the folder inside the archive, nothing extracted");
    /* 7c. round 6: files --zip-drop (items dropped on the desktop's .zip icon): compressed into the archive once its folder
     * is shown, the archive selected */
    assert(!files_navigate(&app, "/Documents/Movies")); settle();
    char **zd = calloc(1, sizeof(char *)); assert(zd && (zd[0] = strdup("/Documents/CopyTo/HOLIDAY.AVI")));
    check(!files_zip_drop(&app, "/Documents/Movies/HOLIDAY.zip", zd, 1, 0), "round 6: files --zip-drop takes the items for the archive");
    assert(!files_navigate(&app, "/Documents/Movies")); settle(); wait_edit();
    int dropped_on = find("HOLIDAY.zip");
    check(!app.zip_drop_count && archive_rows(zip, "HOLIDAY.AVI") == 1 && host_exists("/Documents/CopyTo/HOLIDAY.AVI") &&
          dropped_on >= 0 && app.model.entries[dropped_on].selected,
          "round 6: the desktop's drop on a .zip icon copies the file into the archive (the archive selected in its folder)");
    /* 8. Cancel: a change held after its first member, with the progress dialog; the archive stays as it was */
    static unsigned char before[1 << 16], after[1 << 16];
    size_t n_before = host_bytes("/Documents/Movies/HOLIDAY.zip", before, sizeof(before));
    assert(!files_navigate(&app, zip)); settle();
    uint64_t delay = app.progress_delay_ns; app.progress_delay_ns = 0;
    select_names("Clips", NULL);
    command(&app, C_DELETE); gate_arm(0);
    if (du_dialog_id(&ui) == D_ZIP_DELETE) answer(D_ZIP_DELETE, 0);
    wait_gate(); (void)turn();
    check(du_dialog_id(&ui) == D_ZIP_EDIT, "a change of the archive shows the progress dialog with Cancel");
    answer(D_ZIP_EDIT, 0); gate_release(); wait_edit();
    size_t n_after = host_bytes("/Documents/Movies/HOLIDAY.zip", after, sizeof(after));
    check(!app.zip_edit_job && du_dialog_id(&ui) != D_ZIP_EDIT && n_before && n_before == n_after && !memcmp(before, after, n_before) && find("Clips") >= 0,
          "Cancel leaves the archive byte for byte as it was");
    app.progress_delay_ns = delay;
    /* 8b. Edit > Move To Folder out of the archive: the copy is extracted, the ordinary move job takes it, the member goes */
    assert(!files_navigate(&app, zip)); settle();
    select_names("HOLIDAY.AVI", NULL);
    command(&app, FILES_MOVE_TO); wait_edit();
    check(du_dialog_id(&ui) == D_OP_DEST && app.zip_watch, "Move To Folder in a compressed folder opens the folder dialog with the extracted copy, watched");
    if (du_dialog_id(&ui) == D_OP_DEST) {
        du_dialog_close(&ui);
        struct du_event e = {.type = DU_EV_DIALOG, .id = D_OP_DEST, .index = 0, .text = "/Documents/Copied"}; files_event(&ui, &e, &app);
        wait_edit();
    }
    for (unsigned i = 0; i < 4000 && (app.zip_watch || app.zip_edit_job); i++) { struct timespec t = {0, 1000000}; nanosleep(&t, NULL); (void)turn(); }
    wait_edit();
    check(file_is("/Documents/Copied/HOLIDAY.AVI", "RIFF movie") && archive_rows(zip, "HOLIDAY.AVI") == 0 && archive_rows(zip, "Clips") == 1,
          "Move To Folder moves the member out of the archive");
    /* 9. File > New > Compressed (zipped) Folder: the registry's ShellNew Data makes an empty archive, named in place */
    assert(!files_navigate(&app, "/Documents/CopyTo")); settle();
    registered_new_build(&app, 0); o = operations(&app);
    int zip_new = -1; for (unsigned i = 0; o && i < o->extension_count; i++) if (!strcmp(o->extensions[i], ".zip")) zip_new = (int)i;
    check(zip_new >= 0 && !strcmp(o->labels[zip_new], "Compressed (zipped) Folder"), "File > New lists Compressed (zipped) Folder");
    if (zip_new >= 0) { command(&app, OP_NEW_BASE + zip_new); wait_edit(); }
    unsigned char made[64]; size_t made_n = host_bytes("/Documents/CopyTo/New Compressed (zipped) Folder.zip", made, sizeof(made));
    check(made_n == 22 && !memcmp(made, "PK\5\6", 4), "the new file is an empty archive (one end of central directory record)");
    if (app.rename_index >= 0) rename_hide(&app);
    check(archive_rows("zip:/Documents/CopyTo/New Compressed (zipped) Folder.zip|", NULL) == 0, "it opens as an empty compressed folder");
    fm_destroy(clip); free(clip);
    printf("PERF zip-write archive=%d new_menu_bytes=%u (every scenario's result is a check above)\n",
           host_exists("/Documents/Movies/HOLIDAY.zip"), (unsigned)made_n);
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
    app.zip_stage = twin_zip_stage; app.drag_begin = twin_drag_begin;
    app.zip_update = twin_zip_update;   /* round 5: as files.c (writable compressed folders) */
    app.progress_delay_ns = 1000000000ull;   /* as files.c: a copy's dialog after a second */
    { static char dir[FM_PATH + 64]; assert(!host("/registry", dir));   /* the store keeps the pointer */ struct wr_io io; wr_posix_io(&io, dir); assert(wr_init(&registry, &io, 0)); fm_registry_exchange = registry_exchange; }
    struct du_file_icon_stats icons_before; du_file_icons_snapshot(&icons_before);
    app.media_read = twin_media_read; app.media_space = twin_media_space; app.volume_label = twin_volume_label;
    app.media_label_key = twin_label_key; app.media_autoplay = twin_autoplay;

    /* Fixed-volume details accompany Computer's first rows. Removable
     * content/space and AutoRun stay off this path. */
    {
        pthread_mutex_lock(&io_lock); memset(&io_worker, 0, sizeof(io_worker)); memset(&io_ui, 0, sizeof(io_ui)); pthread_mutex_unlock(&io_lock);
        uint64_t cpu = clock_ns(CLOCK_THREAD_CPUTIME_ID);
        assert(!files_setup(&app, &ui, &vfs, FM_COMPUTER));
        window.configured = 1;
        if (getenv("TRIP_PROFILE")) printf("PROFILE start setup cpu_ms=%.1f\n", (clock_ns(CLOCK_THREAD_CPUTIME_ID) - cpu) / 1e6 * factor);
        clockid_t wclock; assert(!pthread_getcpuclockid(app.worker->thread, &wclock));
        struct frame start = {.cpu_ns = clock_ns(CLOCK_THREAD_CPUTIME_ID) - cpu};
        int shown = 0;
        for (unsigned i = 0; i < 20000 && !shown; i++) {
            if (app.reading || worker_busy()) { struct timespec t = {0, 100000}; nanosleep(&t, NULL); }
            if (getenv("TRIP_PROFILE")) {   /* investigation aid: the publication alone */
                struct files_worker *w = app.worker; pthread_mutex_lock(&w->lock); int ready = w->result != NULL; pthread_mutex_unlock(&w->lock);
                if (ready) { uint64_t c0 = clock_ns(CLOCK_THREAD_CPUTIME_ID); scan_poll(&app); uint64_t c1 = clock_ns(CLOCK_THREAD_CPUTIME_ID);
                    start.cpu_ns += c1 - c0; printf("PROFILE start scan_poll_ms=%.1f\n", (c1 - c0) / 1e6 * factor); }
            }
            struct frame f = turn(); start.cpu_ns += f.cpu_ns; start.damage_px += f.damage_px;
            if (getenv("TRIP_PROFILE") && (f.cpu_ns || f.damage_px))   /* investigation aid: the window start's turns */
                printf("PROFILE start turn %u ui_ms=%.1f cpu_ms=%.1f kpx=%u renders=%u loading=%d listed=%d count=%u\n", i, ui_us(&f) / 1000.0, f.cpu_ns / 1e6 * factor,
                       f.damage_px / 1000, f.renders, app.loading, app.listed, app.model.count);
            if (!app.loading && !app.model.path[0] && app.model.count && app.listed) shown = 1;
        }
        assert(shown);
        (void)wclock;
        struct io_count io; uint64_t worker_ns; pthread_mutex_lock(&io_lock); io = io_before; worker_ns = worker_cpu_before; pthread_mutex_unlock(&io_lock);
        unsigned space_first = io.space;
        struct result r = {.name = "My Computer (window start)", .rows = app.model.count, .first_io = io};
        r.worker_cpu_us = (worker_ns > io.host_ns ? worker_ns - io.host_ns : 0) / 1000.0 * factor;   /* round 3: host file calls out (io_count) */
        uint64_t ui_host; pthread_mutex_lock(&io_lock); ui_host = io_ui.host_ns; pthread_mutex_unlock(&io_lock);
        double ui_cpu = ui_us(&start) - ui_host / 1000.0 * factor; if (ui_cpu < 0) ui_cpu = 0;
        r.first_us = ui_cpu + io_t23_us(&io_ui) + io_t23_us(&io) + r.worker_cpu_us;
        printf("PERF %s first_ms=%.1f raw_ms=%.1f rows=%u worker_io_ms=%.1f worker_cpu_ms=%.1f lists=%u entries=%u stats=%u opens=%u read_kib=%llu writes=%u syncs=%u ioctls=%u autorun=%u space_calls=%u volume_lists=%u registry=%u\n",
               r.name, r.first_us / 1000.0, (ui_us(&start) + io_t23_us(&io) + worker_ns / 1000.0 * factor) / 1000.0, r.rows, io_t23_us(&io) / 1000.0, r.worker_cpu_us / 1000.0, io.lists, io.entries, io.stats, io.opens,
               (unsigned long long)(io.read_bytes / 1024), io.writes, io.syncs, io.ioctls, io.autorun, space_first, io.volume_lists, io.registry);
        check(find("C:") >= 0 && find("D:") >= 0 && find("E:") >= 0 && find("A:") >= 0, "My Computer lists the fixed, CD-ROM, USB and floppy drives");
        check(space_first == 1 && app.volume_spaces[2].known && !app.volume_spaces[3].known && !app.volume_spaces[4].known,
              "Computer's cold first rows include fixed space; optical, USB and floppy discovery is deferred");
        int fixed=find("C:");
        check(fixed>=0 && app.model.entries[fixed].volume_known && app.model.entries[fixed].volume_total==536870912ull,
              "fixed capacity and free space are formatted in the first Computer listing");
        int disc=find("D:");
        check(fixed>=0 && disc>=0 && app.rows[fixed].icon16 && app.rows[fixed].icon32 && app.rows[disc].icon16 && app.rows[disc].icon32 &&
              app.rows[fixed].icon16[0]==0xff1795c1 && app.rows[fixed].icon32[0]==0xff1795c1,
              "fixed AutoRun icons are complete in both sizes in the first Computer frame");
        check(!io.autorun, "Computer defers optical label, space and icon discovery");
        target(&r, 100000.0, "My Computer <= 100 ms");
        /* fx-uiperf: the window's first rows are handed over when listed; the
         * Folders tree, Favorites and the Undo level follow (trial upd13t boot
         * 159: 328 ms of tree, Favorites and Undo work before the first rows). */
        check(io.lists <= 3 && !app.undo_known, "the window's first rows wait for no tree, Favorites or Undo work");
        /* fx-uiperf round 2: the drive labels, the drive space and Computer's rows come from one volume enumeration
         * (a stat of "/" and a listing of /mnt: fm_volumes_read); the scan made 3 before (labels_refresh twice, the
         * Computer listing once; trial upd13t boot 159: 3 in the first Files window's scan). */
        check(io.volume_lists == 1, "the window's first rows enumerate the volumes once");
        settle();
        check(app.tree_count > 0 && app.undo_known, "the tree and the Undo level follow the first rows");
        check(app.volume_spaces[2].known && app.volume_spaces[3].known && app.volume_spaces[4].known, "the media scan after the rows filled fixed, optical and USB space");
        disc=find("D:");
        check(disc>=0 && app.rows[disc].icon16 && app.rows[disc].icon32 && app.rows[disc].icon16[0]==0xff1795c1 &&
              app.rows[disc].icon32[0]==0xff1795c1,"optical discovery publishes both custom icon sizes");
    }
    /* 1b. round 2: the file-icon cache. A listing reads the types' registrations (HKCR) and refreshes the icons of a
     * type whose registration changed since, alone; nothing else (it emptied the whole cache before, so every program
     * icon of a visited folder was extracted again after each visit). */
    {
        struct du_file_icon_stats a0; du_file_icons_snapshot(&a0);
        (void)measure("navigate My Documents\\Movies (types read)", op_navigate, "/Documents/Movies", "/Documents/Movies");
        (void)measure("navigate My Computer (types)", op_navigate, FM_COMPUTER, "");
        (void)measure("navigate My Documents\\Movies again (types unchanged)", op_navigate, "/Documents/Movies", "/Documents/Movies");
        struct du_file_icon_stats a1; du_file_icons_snapshot(&a1);
        check(a1.invalidations == a0.invalidations && a1.scoped == a0.scoped && !fm_association_changes(), "listings of unchanged types refresh no icon");
        int set1 = fm_registry_set(".avi", "", "CiukiOS.avi"), set2 = fm_registry_set("CiukiOS.avi", "", "Card Movie");   /* another program's edit */
        check(!set1 && !set2, "another program registers .avi anew");
        (void)measure("navigate My Computer (types 2)", op_navigate, FM_COMPUTER, "");
        (void)measure("navigate My Documents\\Movies after an association edit", op_navigate, "/Documents/Movies", "/Documents/Movies");
        struct du_file_icon_stats a2; du_file_icons_snapshot(&a2);
        check(a2.invalidations == a1.invalidations && a2.scoped == a1.scoped + 1 && fm_association_changes() == 1,
              "the type whose registration changed is refreshed alone (one scoped refresh, no whole-cache refresh)");
        printf("PERF icon-types scoped=%u scoped_entries=%u invalidations=%u\n", a2.scoped - a0.scoped, a2.scoped_entries - a0.scoped_entries, a2.invalidations - a0.invalidations);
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
    {   /* round 2, lead decision 2: the opened copy is read-only (XP); the next open clears it and replaces the copy */
        char p[FM_PATH + 64]; struct stat st;
        check(!host(opened, p) && !stat(p, &st) && !(st.st_mode & 0222), "the opened member's copy is read-only");
    }
    before = opens; op_open("FILE01.TXT"); wait_open(before); settle();
    check(opens == before + 1 && file_is(opened, "Ciuki Amiga 09 345 01\r\n"), "opening the member again replaces its copy");
    {
        char p[FM_PATH + 64]; struct stat st;
        check(!host(opened, p) && !stat(p, &st) && !(st.st_mode & 0222) && !strstr(opened, "Temporary Directory 2"),
              "the read-only copy was replaced in the same Temp folder (its attribute cleared first, as FAT refuses to delete it)");
    }
    zip_out_checks();
    zip_round3_checks();
    zip_round5_checks();   /* round 5: writable compressed folders */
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

    /* 5b. round 2: 4,000-row folders (an archive and a disk folder) redraw and revisit in one frame; the list draws only
     * the visible rows (virtual, as the Windows ListView in owner-data mode) and every key or wheel step is one frame. */
    check(app.rows_lazy, "a 4,000-row archive folder is a virtual list (only the shown rows are formatted)");
    large_folder_steps("flat4000.zip, 4,000 rows");
    unsigned partials_before_card = app.partials_shown;
    struct result card = measure("navigate My Documents\\Card (cold, 4,000 rows)", op_navigate, "/Documents/Card", "/Documents/Card"); no_writes(&card);
    /* round 3: read within the Loading grace, the folder is shown once, complete, as Explorer shows a local folder when
     * its enumeration ends (no partial listing of the first 2,048 entries, no merge of the rest into it) */
    check(app.partials_shown == partials_before_card, "a 4,000-entry local folder read within the Loading grace is shown once, complete");
    target(&card, 100000.0, "cold folder of 4,000 rows (reported against the 100 ms cold goal)");
    check(app.model.count == 4000 && app.rows_lazy, "the 4,000-entry disk folder is listed completely as a virtual list");
    large_folder_steps("Card, 4,000 rows");
    (void)measure("leave Card (My Documents)", op_navigate, "/Documents", "/Documents");
    struct result card_again = measure("Back to My Documents\\Card (revisit, 4,000 rows)", op_command, (void *)(intptr_t)C_BACK, "/Documents/Card"); no_writes(&card_again);
    check(card_again.at_click && card_again.cached, "a 4,000-row disk folder's revisit is served from the folder cache (cached=1)");
    target(&card_again, T23_FRAME_US, "a 4,000-row folder revisits in one frame");
    (void)measure("leave Card again (My Documents)", op_navigate, "/Documents", "/Documents");
    struct result flat_back = measure("open flat4000.zip a third time (4,000 rows)", op_navigate, "zip:/Documents/flat4000.zip|", "zip:/Documents/flat4000.zip|");
    check(flat_back.at_click && flat_back.cached, "the 4,000-member archive folder's revisit is served at the click");
    target(&flat_back, T23_FRAME_US, "a 4,000-row archive folder revisits in one frame");
    {   /* round 3: the return trip of the 4,000-row revisits (disk and archive): the worker compares, one repaint */
        (void)measure("leave flat4000.zip (My Documents)", op_navigate, "/Documents", "/Documents");
        struct trip card_trip = measure_trip("Back... to My Documents\\Card (4,000 rows)", op_navigate, "/Documents/Card", "/Documents/Card");
        (void)measure("leave Card a third time (My Documents)", op_navigate, "/Documents", "/Documents");
        struct trip flat_trip = measure_trip("open flat4000.zip a fourth time (4,000 rows)", op_navigate, "zip:/Documents/flat4000.zip|", "zip:/Documents/flat4000.zip|");
        check(card_trip.cached && flat_trip.cached, "both 4,000-row revisits show their kept rows at the click");
        check(card_trip.unchanged && flat_trip.unchanged, "the worker compares the revalidated 4,000-row listing (the UI thread does not)");
        check(!card_trip.publish_kpx && !flat_trip.publish_kpx, "an unchanged revalidation repaints nothing (the rows are painted once)");
        double worst = card_trip.publish_us > flat_trip.publish_us ? card_trip.publish_us : flat_trip.publish_us;
        double frame = card_trip.click_frame_us > flat_trip.click_frame_us ? card_trip.click_frame_us : flat_trip.click_frame_us;
        printf("%s target 4,000-row revisit click and frame first_ms=%.1f limit_ms=%.1f (revisit one frame)\n", frame <= T23_FRAME_US ? "PASS" : "GAP", frame / 1000.0, T23_FRAME_US / 1000.0);
        printf("%s target 4,000-row revalidation publication first_ms=%.1f limit_ms=%.1f (no second repaint)\n", worst <= T23_FRAME_US / 4 ? "PASS" : "GAP", worst / 1000.0, T23_FRAME_US / 4000.0);
    }
    printf("SUMMARY large_step_worst_ms=%.1f\n", step_worst / 1000.0);
    {   /* round 2: no listing empties the file-icon cache; an association changed elsewhere refreshes that type only */
        struct du_file_icon_stats now; du_file_icons_snapshot(&now);
        printf("PERF icon-cache invalidations=%u scoped=%u scoped_entries=%u association_changes=%llu\n", now.invalidations - icons_before.invalidations,
               now.scoped - icons_before.scoped, now.scoped_entries - icons_before.scoped_entries, (unsigned long long)fm_association_changes());
        check(now.invalidations == icons_before.invalidations && now.scoped == icons_before.scoped + 1 && fm_association_changes() == 1,
              "no folder visit, revisit or archive move refreshed the file-icon cache (whole or scoped) but for the one association edit");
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
    fm_registry_exchange = NULL; wr_destroy(&registry);
    printf("%s explorerperf twin (%d failures)\n", failures ? "FAIL" : "PASS", failures);
    return argc > 2 && !strcmp(argv[2], "--strict") ? !!failures : 0;
}
