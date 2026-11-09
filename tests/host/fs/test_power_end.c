/* fx-reboot-busy: the QEMU fx-ota end-to-end refusal (image acaf5993) on the
 * production storage, native namespace, file descriptions, credentials,
 * update staging and the power sequence's end stage (proc/power_end.c).
 *
 * Record: ciuki-update staged a package over SSH, then ciuki-reboot from a
 * sessionless remote shell gave "[storage] shutdown busy drive=C
 * holder=identity result=-16" and "[power] shutdown refused stage=flush
 * component=storage", and the machine stayed up for good: the power path
 * ended no program, so a running program's open C: file (a retained FAT
 * identity) refused the restart. Here a remote-credential process holds a
 * working directory and an open file on C:, a session program holds
 * another, an update is staged; the reboot's end stage ends both programs
 * and a SYSTEM service, never the requesting shell or its SSH chain, and the
 * volumes quiesce. Fails on the pre-fix tree: the refusal record named no
 * process and there was no end stage.
 *
 * Only the process table's stop/collect boundary is modelled: proc_stop
 * marks a process stopping and PID 1's collect (proc/process.c
 * close_resources) closes its descriptors and working directory on the
 * next poll, as in the kernel.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kheap_limits.h>
#define main storage_fixture_main
#include "test_storage.c"
#undef main
#undef CLOCKS_PER_SEC
#undef WIFEXITED
#undef WEXITSTATUS
#undef WIFSIGNALED
#undef WTERMSIG
#include <ciuki/files.h>
#include <ciuki/clock.h>
#include <ciuki/desktop.h>
#include <ciuki/supervisor.h>
#include <ciuki/signal.h>
#include <ciuki/update.h>
#include <ciuki/sha256.h>
#include <ciuki/power_end.h>
#include "../security/subject_fixture.h"

static struct process supervisor = { .pid = 1, .state = PROC_LIVE, .published = true };
struct task *g_current;
struct desktop_ledger desktop_objects;
void *(kmalloc)(size_t bytes) { if (bytes > KHEAP_MAX_REQUEST) return 0; return malloc(bytes); }
void *(kzalloc)(size_t bytes) { if (bytes > KHEAP_MAX_REQUEST) return 0; return calloc(1, bytes); }
void kfree(void *p) { free(p); }
void panic(const char *fmt, ...) { fprintf(stderr, "unexpected panic: %s\n", fmt); abort(); }
struct process *proc_supervisor(void) { return &supervisor; }
struct proc_thread *proc_thread_for(const struct task *task) { (void)task; return 0; }
bool proc_signal_caught(struct proc_thread *thread) { (void)thread; return false; }
bool supervisor_output(struct task *t,unsigned stream,const void *b,uint32_t n)
{ (void)t;(void)stream;(void)b;(void)n; return false; }
void proc_launch_volume_read(uint32_t requested,size_t done) { (void)requested;(void)done; }
void serial_write(const char *s,size_t n) { (void)s;(void)n; abort(); }
void console_write(const char *s,size_t n) { (void)s;(void)n; abort(); }
struct process *proc_current(void) { return 0; }
void proc_set_file_ops(const struct ciuki_file_ops *ops) { (void)ops; }
void supervisor_set_io_ops(const struct supervisor_io_ops *ops) { (void)ops; }
static _Alignas(PAGE_SIZE) uint8_t descriptor_page[PAGE_SIZE];
static bool descriptor_page_live;
uint32_t pmm_alloc(void) { CHECK(!descriptor_page_live); descriptor_page_live=true; return PAGE_SIZE; }
void pmm_free(uint32_t page) { CHECK(page==PAGE_SIZE && descriptor_page_live); descriptor_page_live=false; }
static void *host_page(uint32_t page) { CHECK(page==PAGE_SIZE && descriptor_page_live); return descriptor_page; }
#define P2V(page) host_page(page)
#define V2P(ptr) ((void)(ptr), PAGE_SIZE)
bool clock_fat_utc(uint16_t date, uint16_t time, int64_t *seconds) { (void)date; (void)time; *seconds = 0; return false; }
bool clock_utc_fat(int64_t seconds, uint16_t *date, uint16_t *time) { (void)seconds; *date = 0; *time = 0; return false; }
int file_clock_now(uint32_t clock, const struct process *p, struct ciuki_timespec *out)
{ (void)clock; (void)p; memset(out, 0, sizeof(*out)); return 0; }
int update_verify_signature(const uint8_t *m, size_t n, const uint8_t *sig, size_t sl)
{ (void)m; (void)n; return sl == 2 && sig[0] == 'O' && sig[1] == 'K' ? 0 : -FS_EILSEQ; }
#include "../../../src/kernel/proc/posixpath.c"
#include "../../../src/kernel/proc/fdtable.c"
#include "../../../src/kernel/proc/devnodes.c"

/* ---- the process table boundary: stop now, PID 1 collects on its poll ----
 * Signals: a process without a handler stops at SIGTERM (default action);
 * MODEL_SAVE (the registry service, w32srv) writes and syncs its hive
 * through its own descriptor, closes it and exits some polls later;
 * MODEL_HUNG installed a handler and never exits; MODEL_SHELL (the desktop)
 * exits some polls after SIGTERM, leaving its session's programs to the
 * kernel's second wave. */
static uint64_t fake_ms;
static unsigned stops, collect_polls;
static struct process *procs[10];
static unsigned nprocs;
enum { MODEL_DEFAULT, MODEL_SAVE, MODEL_HUNG, MODEL_SHELL };
struct model { int kind, fd; uint32_t delay_ms; uint64_t at; bool termed, saved; };
static struct model models[10];
static char signal_log[2048];
uint64_t deadline_after_ms(uint32_t ms) { return fake_ms + ms; }
bool deadline_passed(uint64_t deadline) { return fake_ms >= deadline; }
static struct model *model_of(const struct process *p)
{ for (unsigned i = 0; i < nprocs; i++) if (procs[i] == p) return &models[i]; return 0; }
void proc_stop(struct process *p, int raw_code, uint32_t signal)
{
    if (p == &supervisor || p->state == PROC_STOPPING || p->state == PROC_ZOMBIE) return;
    p->state = PROC_STOPPING; p->raw_exit = raw_code; p->status = (int32_t)signal; stops++;
    size_t n = strlen(signal_log);
    snprintf(signal_log + n, sizeof(signal_log) - n, "%s:%s ", p->name, signal == SIGKILL ? "KILL" : signal == SIGTERM ? "exit-TERM" : "exit");
}
void proc_signal_post(struct process *p, struct proc_thread *t, uint32_t signo, uint32_t sender)
{
    (void)t; (void)sender;
    if (!p || p->state != PROC_LIVE) return;
    size_t n = strlen(signal_log);
    snprintf(signal_log + n, sizeof(signal_log) - n, "%s:TERM ", p->name);
    struct model *m = model_of(p);
    if (!m || m->kind == MODEL_DEFAULT) { proc_stop(p, 0, signo); return; }
    if (!m->termed) { m->termed = true; m->at = fake_ms + m->delay_ms; }
}
static void models_run(void)
{
    for (unsigned i = 0; i < nprocs; i++) {
        struct process *p = procs[i]; struct model *m = &models[i];
        if (!m->termed || p->state != PROC_LIVE || fake_ms < m->at) continue;
        if (m->kind == MODEL_SAVE) {          /* rb_stop_step: commit the held hive, then exit */
            struct file_description *d = file_fd(p, m->fd); CHECK(d);
            size_t done; vfs_lock(d->node->space->vfs, 0);
            OK(file_io_locked(d, "committed hive\n", 15, true, true, 0, &done)); CHECK(done == 15);
            OK(file_sync_locked(d)); vfs_unlock(d->node->space->vfs);
            OK(file_close(p, m->fd)); m->saved = true;
            p->state = PROC_STOPPING; p->status = 0; stops++;
        } else if (m->kind == MODEL_SHELL) { p->state = PROC_STOPPING; p->status = 0; stops++; }
    }
}
static void collect(void)   /* proc/process.c proc_collect -> close_resources */
{
    for (unsigned i = 0; i < nprocs; i++) {
        struct process *p = procs[i];
        if (p->state != PROC_STOPPING) continue;
        for (int fd = 0; fd < CIUKI_OPEN_MAX; fd++) if (p->fds[fd].object) OK(file_close(p, fd));
        if (p->cwd) { px_release(p->cwd); p->cwd = 0; }
        p->state = PROC_ZOMBIE;
    }
}
void proc_notify(void) {}
struct process *proc_find(uint32_t pid)   /* security.c session teardown */
{
    if (pid == supervisor.pid) return &supervisor;
    for (unsigned i = 0; i < nprocs; i++) if (procs[i]->pid == pid && procs[i]->state != PROC_ZOMBIE) return procs[i];
    return 0;
}
void task_sleep_ms(uint32_t ms) { fake_ms += ms; models_run(); if (++collect_polls % 3 == 0) collect(); } /* asynchronous */
/* PID 1's drain of an ended session's DOS VMs (proc/secure_console.c). */
static uint32_t drain_session; static uint64_t drain_until;
unsigned secure_session_retained(uint32_t session)
{ return session == drain_session && fake_ms < drain_until ? 1 : 0; }
#include "../../../src/kernel/proc/power_end.c"
static const struct power_end_limits test_limits = { .app_ms = 400, .hung_ms = 200, .service_ms = 400,
    .kill_ms = 100, .drain_ms = 1000, .budget_ms = 8000 };

static struct proc_fd fd_tables[10][CIUKI_OPEN_MAX];
static struct process *make_as(struct process *p, uint32_t pid, uint32_t ppid, const char *name, uint32_t uid,
                               uint32_t session, uint32_t role, bool admin, struct px_namespace *space)
{
    CHECK(nprocs < 10);
    *p = (struct process){ .pid = pid, .ppid = ppid, .state = PROC_LIVE, .published = true, .fds = fd_tables[nprocs] };
    memset(fd_tables[nprocs], 0, sizeof(fd_tables[nprocs]));
    models[nprocs] = (struct model){ .fd = -1 };
    snprintf(p->name, sizeof(p->name), "%s", name);
    security_fixture_identity(p, uid, session, admin, role);
    p->cwd = space->root; px_retain(p->cwd);
    procs[nprocs++] = p;
    return p;
}
static struct process *make(struct process *p, uint32_t pid, uint32_t ppid, const char *name,
                            uint32_t uid, uint32_t session, uint32_t role, struct px_namespace *space)
{ return make_as(p, pid, ppid, name, uid, session, role, uid != CIUKI_UID_SYSTEM, space); }
static void behave(struct process *p, int kind, uint32_t delay_ms, int fd)
{ struct model *m = model_of(p); CHECK(m); m->kind = kind; m->delay_ms = delay_ms; m->fd = fd; }
static void unmake(void)   /* close what the scenario left, never a stop */
{
    for (unsigned i = 0; i < nprocs; i++) {
        struct process *p = procs[i];
        for (int fd = 0; fd < CIUKI_OPEN_MAX; fd++) if (p->fds[fd].object) OK(file_close(p, fd));
        if (p->cwd) { px_release(p->cwd); p->cwd = 0; }
        p->subject = 0; p->state = PROC_ZOMBIE; p->published = false;   /* gone from the table */
    }
    nprocs = 0; signal_log[0] = 0;
}

/* ---- a staged update (fs/update.c), the write ciuki-update stage makes ---- */
static uint8_t old_kernel[3000], new_kernel[5000], package[16384];
static uint32_t package_bytes;
static char old_sfc[256], new_sfc[256], old_identity[UPDATE_HEX], new_identity[UPDATE_HEX];
static void hexof(const void *d, size_t n, char out[65]) { uint8_t h[32]; sha256(d, n, h); update_hex(h, 32, out, 65); }
static void put(const char *path, const void *data, size_t n)
{
    int h = vfs_open(&table, path, VFS_WRITE | VFS_CREATE | VFS_TRUNCATE, VFS_DENY_ALL, 0); CHECK(h >= 0);
    size_t done; OK(vfs_write(&table, h, data, n, &done)); CHECK(done == n); OK(vfs_commit(&table, h)); OK(vfs_close(&table, h));
}
static void append(uint32_t *at, const void *d, size_t n) { CHECK(*at + n <= sizeof(package)); memcpy(package + *at, d, n); *at += (uint32_t)n; }
static int package_read(void *ctx, uint32_t at, void *buf, uint32_t n)
{ (void)ctx; if (at > package_bytes || n > package_bytes - at) return -FS_EINVAL; memcpy(buf, package + at, n); return 0; }
static void stage_update(void)
{
    for (size_t i = 0; i < sizeof(old_kernel); i++) old_kernel[i] = (uint8_t)('A' + i % 251);
    for (size_t i = 0; i < sizeof(new_kernel); i++) new_kernel[i] = (uint8_t)('B' + i * 7 % 251);
    char k[65]; hexof(old_kernel, sizeof(old_kernel), k);
    snprintf(old_sfc, sizeof(old_sfc), "; CiukiOS System File Checker baseline: sha256 size path\n%s %u /System/VMM.ELF\n", k, (unsigned)sizeof(old_kernel));
    hexof(new_kernel, sizeof(new_kernel), k);
    snprintf(new_sfc, sizeof(new_sfc), "; CiukiOS System File Checker baseline: sha256 size path\n%s %u /System/VMM.ELF\n", k, (unsigned)sizeof(new_kernel));
    hexof(old_sfc, strlen(old_sfc), old_identity); hexof(new_sfc, strlen(new_sfc), new_identity);
    put("C:/System/VMM.ELF", old_kernel, sizeof(old_kernel));
    put("C:/System/SFC.LST", old_sfc, strlen(old_sfc));
    char s[65]; hexof(new_sfc, strlen(new_sfc), s);
    char manifest[1024];
    int n = snprintf(manifest, sizeof(manifest),
        "cup=1\nversion=1.0.1 test\ncreated=2026-11-09T00:00:00Z\nbase_image_sha256=unknown\nbase_identity=%s\ntarget_identity=%s\n"
        "file replace %u %s /System/VMM.ELF\nfile replace %u %s /System/SFC.LST\n",
        old_identity, new_identity, (unsigned)sizeof(new_kernel), k, (unsigned)strlen(new_sfc), s);
    CHECK(n > 0 && (size_t)n < sizeof(manifest));
    uint32_t at = 0; uint8_t head[16]; memcpy(head, "CUP1", 4);
    fs_wr32(head + 4, (uint32_t)n); fs_wr32(head + 8, 2); fs_wr32(head + 12, (uint32_t)(sizeof(new_kernel) + strlen(new_sfc)));
    append(&at, head, 16); append(&at, manifest, (size_t)n); append(&at, "OK", 2);
    append(&at, new_kernel, sizeof(new_kernel)); append(&at, new_sfc, strlen(new_sfc));
    package_bytes = at;
    struct update_source src = { .ctx = 0, .bytes = package_bytes, .read = package_read };
    char reason[96]; int e = update_stage(&table, 2, &src, old_identity, false, reason);
    if (e) fprintf(stderr, "stage error=%d reason=%s\n", e, reason);
    OK(e); CHECK(strstr(reason, "staged"));
}
static void unstage(void)
{
    OK(update_cancel(&table, 2));
    const char *paths[] = { "C:/System/VMM.ELF", "C:/System/SFC.LST" };
    for (unsigned i = 0; i < 2; i++) { int e = vfs_delete(&table, paths[i]); CHECK(!e || e == -FS_ENOENT); }
    (void)vfs_rmdir(&table, "C:/System/Update");
}

static struct storage *begin(struct px_namespace **space)
{
    struct storage *s = start();
    OK(files_bootstrap(&s->vfs)); OK(files_attach(&s->vfs, space));
    OK(storage_enable_write(s, 2));
    return s;
}
static void end(struct storage *s)
{
    for (int fd = 0; fd < CIUKI_OPEN_MAX; fd++) if (supervisor.fds[fd].object) OK(file_close(&supervisor, fd));
    px_release(supervisor.cwd); supervisor.cwd = 0;
    proc_fds_free(supervisor.fds); supervisor.fds = 0; CHECK(!descriptor_page_live);
    CHECK(!file_description_count());
    vfs_table_destroy(&table); storage_destroy(s); bootlog_reset();
}
static int holder_open(struct process *p, const char *path, uint32_t flags)
{
    int fd = file_open(p, path, flags, 0666);
    if (fd < 0) fprintf(stderr, "open %s as pid %u: %d\n", path, p->pid, fd);
    CHECK(fd >= 0); return fd;
}

/* The reported sequence: remote shell 39 under SSH connection 38 and the SSH
 * service 11; ciuki-update 37 (remote credential) holds an open C: file; the
 * desktop 41 (session 1) ends on SIGTERM after a while and leaves its
 * program notepad 42 (session 1, its own C: file) to the second wave; the
 * registry service 5 holds its hive open and commits it on SIGTERM; a hung
 * program 43 ignores SIGTERM; the console's logon-ui 3 stays. */
static struct process sshd, conn, shell, updater, desk, notepad, hung, registry, logonui, other;
static bool hive_committed(void)
{
    char text[32]; size_t n = 0;
    int h = vfs_open(&table, "C:/Fixture dir/HIVE.DAT", VFS_READ, VFS_DENY_NONE, 0);
    if (h < 0) return false;
    int e = vfs_read(&table, h, text, sizeof(text), &n); (void)vfs_close(&table, h);
    return !e && n == 15 && !memcmp(text, "committed hive\n", 15);
}
static void remote_reboot(void)
{
    struct px_namespace *space; struct storage *s = begin(&space);
    stage_update();
    power_end_limits_override = &test_limits;
    make(&sshd, 11, 1, "sshd", CIUKI_UID_SYSTEM, 0, CIUKI_SECURITY_ROLE_SSHD, space);
    make(&conn, 38, 11, "sshd", CIUKI_UID_SYSTEM, 0, CIUKI_SECURITY_ROLE_SSHD, space);
    make(&shell, 39, 38, "ciuki-shell", 1000, 0, 0, space);
    make(&updater, 37, 1, "ciuki-update", 1000, 0, 0, space);
    make(&desk, 41, 1, "desktop", 1000, 1, CIUKI_SECURITY_ROLE_DESKTOP, space);
    make(&notepad, 42, 41, "ciuknote", 1000, 1, 0, space);
    make(&hung, 43, 1, "hungapp", 1000, 0, 0, space);
    make(&registry, 5, 1, "registry", CIUKI_UID_SYSTEM, 0, CIUKI_SECURITY_ROLE_REGISTRY, space);
    make(&logonui, 3, 2, "logon-ui", CIUKI_UID_SYSTEM, 0, CIUKI_SECURITY_ROLE_LOGON_UI, space);
    OK(px_chdir(&shell, "/Fixture dir"));      /* a remote working directory on C: */
    OK(px_chdir(&updater, "/Fixture dir"));
    (void)holder_open(&updater, "/Fixture dir/Nested.bin", O_RDONLY);
    (void)holder_open(&notepad, "/SHORT.BIN", O_RDONLY);
    behave(&desk, MODEL_SHELL, 100, -1);
    behave(&hung, MODEL_HUNG, 0, -1);
    behave(&registry, MODEL_SAVE, 150, holder_open(&registry, "/Fixture dir/HIVE.DAT", O_CREAT | O_RDWR | O_TRUNC));
    CHECK(!hive_committed());
    /* The record of the end-to-end run, now with the holder named. */
    CHECK(storage_sync() == -FS_EBUSY && !s->stopped && strstr(busy_record, "drive=C holder=identity pid="));
    printf("record: %s\n", busy_record);
    struct vfs_holder h; CHECK(storage_last_holder(&h) && h.pid && h.drive == 2);
    /* The reboot's end stage, requested by the remote shell. */
    fake_ms = 0; stops = 0; power_log[0] = 0;
    CHECK(power_end_applications(&shell, 1) == 0 && power_spawn_refused());
    printf("%s", power_log); printf("signals: %s\n", signal_log);
    CHECK(updater.state == PROC_ZOMBIE && desk.state == PROC_ZOMBIE && notepad.state == PROC_ZOMBIE &&
          hung.state == PROC_ZOMBIE && registry.state == PROC_ZOMBIE);
    /* WM_ENDSESSION first: the registry commits its hive before it exits;
     * the desktop's program is asked only after the desktop ended; the hung
     * program is ended past its grace, named "not responding". */
    CHECK(models[7].saved && registry.status == 0 && desk.status == 0 && updater.status == SIGTERM);
    CHECK(hung.status == SIGKILL && strstr(power_log, "pid=43 process=hungapp not responding: ended"));
    CHECK(strstr(signal_log, "hungapp:TERM") && strstr(signal_log, "hungapp:TERM") < strstr(signal_log, "hungapp:KILL"));
    CHECK(strstr(signal_log, "desktop:TERM") < strstr(signal_log, "ciuknote:TERM"));
    CHECK(!strstr(signal_log, "registry:KILL") && !strstr(signal_log, "desktop:KILL") && !strstr(signal_log, "ciuknote:KILL"));
    CHECK(strstr(power_log, "end stage=programs pid=41 process=desktop signal=TERM") < strstr(power_log, "end stage=services pid=5 process=registry signal=TERM"));
    CHECK(fake_ms > 0 && fake_ms < test_limits.budget_ms && stops >= 5 && strstr(power_log, "end session=1 "));
    CHECK(shell.state == PROC_LIVE && conn.state == PROC_LIVE && sshd.state == PROC_LIVE && logonui.state == PROC_LIVE);
    CHECK(shell.cwd);                         /* the requester's cwd never blocks */
    OK(storage_sync());
    CHECK(s->stopped && !s->vfs.volumes[2] && !storage_last_holder(&h));
    unmake(); end(s);
    __atomic_store_n(&gate, false, __ATOMIC_RELEASE);   /* the machine restarts here */
    for (unsigned copy = 0; copy < 2; copy++) {
        struct scan_result scan = independent_scan(media[0].fd, copy);
        CHECK(!scan.dirty && !scan.divergent && !scan.lost && !scan.crosslinks && !scan.corrupt);
    }
    /* The staged update and the registry's commit are durable. */
    s = start(); OK(storage_enable_write(s, 2));
    struct update_status st; OK(update_status(&table, 2, &st));
    CHECK(st.pending && !strcmp(st.target, new_identity) && hive_committed());
    OK(vfs_delete(&table, "C:/Fixture dir/HIVE.DAT"));
    unstage(); stop(s, true); reset();
    puts("PASS fx-reboot-busy remote reboot: holder named; SIGTERM first (registry commits its hive, the desktop before its programs), SIGKILL only past the grace for the not-responding program; requester, SSH chain and logon screen kept; volumes quiesced clean; staged update and hive durable");
}
/* The holder is the requester's own SSH service: ended on the retry, the
 * connection first and the service last; the console UI only once named;
 * the requester never, and a refusal reopens process creation, names its
 * holder and asks PID 1 for the console session. */
static void lineage_holders(void)
{
    power_end_limits_override = &test_limits;
    struct px_namespace *space; struct storage *s = begin(&space);
    make(&sshd, 11, 1, "sshd", CIUKI_UID_SYSTEM, 0, CIUKI_SECURITY_ROLE_SSHD, space);
    make(&conn, 38, 11, "sshd", CIUKI_UID_SYSTEM, 0, CIUKI_SECURITY_ROLE_SSHD, space);
    make(&shell, 39, 38, "ciuki-shell", 1000, 0, 0, space);
    (void)holder_open(&sshd, "/SHORT.BIN", O_RDONLY);
    fake_ms = 0; power_log[0] = 0; CHECK(power_end_applications(&shell, 1) == 0);
    CHECK(sshd.state == PROC_LIVE && conn.state == PROC_LIVE);      /* first pass: the chain is kept */
    CHECK(storage_sync() == -FS_EBUSY && strstr(busy_record, "holder=identity pid=11 process=sshd"));
    CHECK(power_end_applications(&shell, 2) == 0);
    CHECK(conn.state == PROC_ZOMBIE && sshd.state == PROC_ZOMBIE && shell.state == PROC_LIVE);
    CHECK(strstr(power_log, "end stage=lineage pid=38") && strstr(power_log, "end stage=lineage pid=11") &&
          strstr(power_log, "end stage=lineage pid=38") < strstr(power_log, "end stage=lineage pid=11"));
    OK(storage_sync()); __atomic_store_n(&gate, false, __ATOMIC_RELEASE);
    unmake(); end(s); reset();
    /* The console's shutdown screen is ended only once it is named. */
    s = begin(&space);
    make(&shell, 39, 1, "ciuki-shell", 1000, 0, 0, space);
    make(&logonui, 3, 2, "logon-ui", CIUKI_UID_SYSTEM, 0, CIUKI_SECURITY_ROLE_LOGON_UI, space);
    (void)holder_open(&logonui, "/SHORT.BIN", O_RDONLY);
    CHECK(power_end_applications(&shell, 1) == 0 && logonui.state == PROC_LIVE);
    CHECK(storage_sync() == -FS_EBUSY && strstr(busy_record, "holder=identity pid=3 process=logon-ui"));
    CHECK(power_end_applications(&shell, 2) == 0 && logonui.state == PROC_ZOMBIE && strstr(power_log, "end stage=holder pid=3"));
    OK(storage_sync()); __atomic_store_n(&gate, false, __ATOMIC_RELEASE);
    unmake(); end(s); reset();
    /* The requester's own file: never ended, a named refusal; the refusal
     * reopens process creation and asks PID 1 for the console session. */
    s = begin(&space);
    make(&shell, 39, 1, "ciuki-shell", 1000, 0, 0, space);
    int fd = holder_open(&shell, "/Fixture dir", O_RDONLY | O_DIRECTORY);   /* a directory: holder=posix */
    CHECK(storage_sync() == -FS_EBUSY && strstr(busy_record, "holder=posix pid=39 process=ciuki-shell owner=native file=Fixture_dir"));
    power_log[0] = 0;
    CHECK(power_end_applications(&shell, 2) == 0 && shell.state == PROC_LIVE && power_spawn_refused());
    CHECK(strstr(power_log, "end refused: the requester pid=39 process=ciuki-shell holds Fixture_dir on drive C"));
    CHECK(storage_sync() == -FS_EBUSY && !s->stopped);
    CHECK(!power_console_restart_take());
    power_end_release(-16, "storage");
    CHECK(!power_spawn_refused() && power_console_restart_take() && !power_console_restart_take());
    CHECK(strstr(power_log, "[power] restart refused holder=posix drive=C pid=39 process=ciuki-shell file=Fixture_dir error=-16; services and the console session restart"));
    power_log[0] = 0; power_end_release(-16, "storage");   /* nothing ran: no second record */
    CHECK(!power_log[0] && !power_console_restart_take());
    OK(file_close(&shell, fd)); OK(storage_sync());
    unmake(); end(s); reset();
    puts("PASS fx-reboot-busy lineage: an SSH-chain holder is ended on the retry (connection, then the service last), the console UI only once named, the requester never; its refusal reopens process creation, names the holder once and asks PID 1 for the console session");
}
/* fx-reboot-busy item 3: an ended session's DOS VM holds its VFS table until
 * PID 1 drains it; the stage waits for that (bounded) instead of letting the
 * three attempts pass in milliseconds. */
static void dos_drain(void)
{
    power_end_limits_override = &test_limits;
    struct px_namespace *space; struct storage *s = begin(&space);
    make(&shell, 39, 1, "ciuki-shell", 1000, 0, 0, space);
    make(&desk, 41, 1, "desktop", 1000, 7, CIUKI_SECURITY_ROLE_DESKTOP, space);
    drain_session = 7; drain_until = 600; fake_ms = 0; power_log[0] = 0;
    CHECK(power_end_applications(&shell, 1) == 0 && desk.state == PROC_ZOMBIE);
    CHECK(fake_ms >= 600 && fake_ms < 600 + 50 && strstr(power_log, "end session=7") && strstr(power_log, "retained=0"));
    /* Never drained: bounded by drain_ms, reported. */
    __atomic_store_n(&gate, false, __ATOMIC_RELEASE); unmake();
    make(&shell, 39, 1, "ciuki-shell", 1000, 0, 0, space);
    make(&desk, 41, 1, "desktop", 1000, 7, CIUKI_SECURITY_ROLE_DESKTOP, space);
    drain_until = UINT64_MAX; fake_ms = 0; power_log[0] = 0;
    CHECK(power_end_applications(&shell, 1) == 1);
    CHECK(fake_ms >= test_limits.drain_ms && fake_ms < test_limits.drain_ms + 200 && strstr(power_log, "end session=7 not drained"));
    /* Later attempts wait on the same sessions within the stage budget. */
    uint64_t before = fake_ms;
    CHECK(power_end_applications(&shell, 2) == 1 && fake_ms > before && fake_ms <= test_limits.budget_ms);
    __atomic_store_n(&gate, false, __ATOMIC_RELEASE); drain_session = 0;
    unmake(); end(s); reset();
    puts("PASS fx-reboot-busy DOS drain: the stage waits for PID 1 to drain an ended session's DOS VMs (bounded, reported, every attempt within the budget)");
}
/* fx-reboot-busy item 4 (Windows XP SeShutdownPrivilege): Guest never, a
 * standard user only while nobody else is logged on, administrators and
 * SYSTEM (logon screen, Setup) always, a remote non-administrator never. */
static void shutdown_rights(void)
{
    struct px_namespace *space; struct storage *s = begin(&space);
    make_as(&desk, 41, 1, "desktop", CIUKI_UID_GUEST, 1, CIUKI_SECURITY_ROLE_DESKTOP, false, space);
    power_log[0] = 0;
    CHECK(power_shutdown_right(&desk) == -EPERM && strstr(power_log, "uid=501 (Guest) has no shutdown right"));
    unmake();
    make_as(&desk, 41, 1, "desktop", 1000, 1, CIUKI_SECURITY_ROLE_DESKTOP, false, space);
    make_as(&notepad, 42, 41, "ciuknote", 1000, 1, 0, false, space);
    CHECK(!power_shutdown_right(&desk));                      /* alone: allowed */
    make_as(&other, 51, 1, "desktop", 1001, 2, CIUKI_SECURITY_ROLE_DESKTOP, false, space);
    power_log[0] = 0;
    CHECK(power_shutdown_right(&desk) == -EPERM && strstr(power_log, "other users are logged on (pid=51"));
    unmake();
    make_as(&desk, 41, 1, "desktop", 1000, 1, CIUKI_SECURITY_ROLE_DESKTOP, false, space);
    make(&shell, 39, 38, "ciuki-shell", 1000, 0, 0, space);   /* a remote administrator's shell */
    CHECK(power_shutdown_right(&desk) == -EPERM);
    make_as(&other, 51, 1, "desktop", 1000, 1, CIUKI_SECURITY_ROLE_DESKTOP, true, space);   /* an administrator */
    CHECK(!power_shutdown_right(&other) && !power_shutdown_right(&shell));
    make_as(&updater, 37, 1, "ciuki-shell", 1002, 0, 0, false, space);   /* remote, not an administrator */
    CHECK(power_shutdown_right(&updater) == -EPERM);
    make(&logonui, 3, 2, "logon", CIUKI_UID_SYSTEM, 0, CIUKI_SECURITY_ROLE_LOGON, space);
    CHECK(!power_shutdown_right(&logonui));
    unmake(); end(s); reset();
    puts("PASS fx-reboot-busy rights: Guest refused, a standard user refused while another user's session or a remote shell exists, administrators and the logon screen allowed, a remote non-administrator refused");
}
int main(int argc, char **argv)
{
    setvbuf(stdout, 0, _IOLBF, 0);
    CHECK(argc == 4);
    for (unsigned i = 0; i < 3; i++) OK(fake_open(&media[i], argv[i + 1]));
    security_fixture_identity(&supervisor, CIUKI_UID_SYSTEM, 0, false, CIUKI_SECURITY_ROLE_OWNER);
    baseline();
    remote_reboot();
    lineage_holders();
    dos_drain();
    shutdown_rights();
    for (unsigned i = 0; i < 3; i++) fake_close(&media[i]);
    printf("fx-reboot-busy power end: %u checks\n", checks);
    return 0;
}
