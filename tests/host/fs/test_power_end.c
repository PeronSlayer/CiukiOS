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

/* ---- the process table boundary: stop now, PID 1 collects on its poll ---- */
static uint64_t fake_ms;
static unsigned stops, collect_polls;
static struct process *procs[8];
static unsigned nprocs;
uint64_t deadline_after_ms(uint32_t ms) { return fake_ms + ms; }
bool deadline_passed(uint64_t deadline) { return fake_ms >= deadline; }
void proc_stop(struct process *p, int raw_code, uint32_t signal)
{
    if (p == &supervisor || p->state == PROC_STOPPING || p->state == PROC_ZOMBIE) return;
    p->state = PROC_STOPPING; p->raw_exit = raw_code; p->status = (int32_t)signal; stops++;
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
void task_sleep_ms(uint32_t ms) { fake_ms += ms; if (++collect_polls % 3 == 0) collect(); } /* asynchronous */
#include "../../../src/kernel/proc/power_end.c"

static struct proc_fd fd_tables[8][CIUKI_OPEN_MAX];
static struct process *make(struct process *p, uint32_t pid, uint32_t ppid, const char *name,
                            uint32_t uid, uint32_t session, uint32_t role, struct px_namespace *space)
{
    CHECK(nprocs < 8);
    *p = (struct process){ .pid = pid, .ppid = ppid, .state = PROC_LIVE, .published = true, .fds = fd_tables[nprocs] };
    memset(fd_tables[nprocs], 0, sizeof(fd_tables[nprocs]));
    snprintf(p->name, sizeof(p->name), "%s", name);
    security_fixture_identity(p, uid, session, uid != CIUKI_UID_SYSTEM, role);
    p->cwd = space->root; px_retain(p->cwd);
    procs[nprocs++] = p;
    return p;
}
static void unmake(void)   /* close what the scenario left, never a stop */
{
    for (unsigned i = 0; i < nprocs; i++) {
        struct process *p = procs[i];
        for (int fd = 0; fd < CIUKI_OPEN_MAX; fd++) if (p->fds[fd].object) OK(file_close(p, fd));
        if (p->cwd) { px_release(p->cwd); p->cwd = 0; }
        p->subject = 0; p->state = PROC_ZOMBIE; p->published = false;   /* gone from the table */
    }
    nprocs = 0;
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
 * service 11; ciuki-update 37 (remote credential) and the desktop 41
 * (session 1) hold open C: files; the registry service 5 holds nothing. */
static struct process sshd, conn, shell, updater, desk, registry, logonui;
static void remote_reboot(void)
{
    struct px_namespace *space; struct storage *s = begin(&space);
    stage_update();
    make(&sshd, 11, 1, "sshd", CIUKI_UID_SYSTEM, 0, CIUKI_SECURITY_ROLE_SSHD, space);
    make(&conn, 38, 11, "sshd", CIUKI_UID_SYSTEM, 0, CIUKI_SECURITY_ROLE_SSHD, space);
    make(&shell, 39, 38, "ciuki-shell", 1000, 0, 0, space);
    make(&updater, 37, 1, "ciuki-update", 1000, 0, 0, space);
    make(&desk, 41, 1, "desktop", 1000, 1, CIUKI_SECURITY_ROLE_DESKTOP, space);
    make(&registry, 5, 1, "registry", CIUKI_UID_SYSTEM, 0, CIUKI_SECURITY_ROLE_REGISTRY, space);
    make(&logonui, 3, 2, "logon-ui", CIUKI_UID_SYSTEM, 0, CIUKI_SECURITY_ROLE_LOGON_UI, space);
    OK(px_chdir(&shell, "/Fixture dir"));      /* a remote working directory on C: */
    OK(px_chdir(&updater, "/Fixture dir"));
    (void)holder_open(&updater, "/Fixture dir/Nested.bin", O_RDONLY);
    (void)holder_open(&desk, "/SHORT.BIN", O_RDONLY);
    /* The record of the end-to-end run, now with the holder named. */
    CHECK(storage_sync() == -FS_EBUSY && !s->stopped && strstr(busy_record, "drive=C holder=identity"));
    CHECK(strstr(busy_record, "pid=37 process=ciuki-update owner=native file=Nested.bin") ||
          strstr(busy_record, "pid=41 process=desktop owner=native file=SHORT.BIN"));
    struct vfs_holder h; CHECK(storage_last_holder(&h) && (h.pid == 37 || h.pid == 41) && h.drive == 2);
    printf("record: %s\n", busy_record);
    /* The reboot's end stage, requested by the remote shell. */
    fake_ms = 0; stops = 0;
    CHECK(power_end_applications(&shell, 1) == 0 && power_spawn_refused() && stops == 3);
    CHECK(updater.state == PROC_ZOMBIE && desk.state == PROC_ZOMBIE && registry.state == PROC_ZOMBIE);
    CHECK(updater.status == SIGKILL && fake_ms > 0 && fake_ms < power_end_wait_ms);   /* waited, bounded */
    CHECK(shell.state == PROC_LIVE && conn.state == PROC_LIVE && sshd.state == PROC_LIVE);
    CHECK(logonui.state == PROC_LIVE);        /* the console's shutdown screen stays */
    CHECK(shell.cwd);                         /* the requester's cwd never blocks */
    printf("%s", power_log); power_log[0] = 0;
    OK(storage_sync());
    CHECK(s->stopped && !s->vfs.volumes[2] && !storage_last_holder(&h));
    power_end_release(); CHECK(!power_spawn_refused());
    unmake(); end(s);
    for (unsigned copy = 0; copy < 2; copy++) {
        struct scan_result scan = independent_scan(media[0].fd, copy);
        CHECK(!scan.dirty && !scan.divergent && !scan.lost && !scan.crosslinks && !scan.corrupt);
    }
    /* The staged update is durable for the next start's apply. */
    s = start(); OK(storage_enable_write(s, 2));
    struct update_status st; OK(update_status(&table, 2, &st));
    CHECK(st.pending && !strcmp(st.target, new_identity));
    unstage(); stop(s, true); reset();
    puts("PASS fx-reboot-busy remote reboot: holder named (pid, process, file), programs and services ended before the flush, requester and SSH chain kept, cwd no holder, volumes quiesced clean, staged update durable");
}
/* The holder is the requester's own SSH service: ended on the retry, the
 * connection first and the service last; the requester itself is never
 * ended and its own open file stays a refusal, named. */
static void lineage_holders(void)
{
    struct px_namespace *space; struct storage *s = begin(&space);
    make(&sshd, 11, 1, "sshd", CIUKI_UID_SYSTEM, 0, CIUKI_SECURITY_ROLE_SSHD, space);
    make(&conn, 38, 11, "sshd", CIUKI_UID_SYSTEM, 0, CIUKI_SECURITY_ROLE_SSHD, space);
    make(&shell, 39, 38, "ciuki-shell", 1000, 0, 0, space);
    (void)holder_open(&sshd, "/SHORT.BIN", O_RDONLY);
    fake_ms = 0; CHECK(power_end_applications(&shell, 1) == 0);
    CHECK(sshd.state == PROC_LIVE && conn.state == PROC_LIVE);      /* first pass: the chain is kept */
    CHECK(storage_sync() == -FS_EBUSY && strstr(busy_record, "holder=identity pid=11 process=sshd"));
    CHECK(power_end_applications(&shell, 2) == 0);
    CHECK(conn.state == PROC_ZOMBIE && sshd.state == PROC_ZOMBIE && shell.state == PROC_LIVE);
    CHECK(strstr(power_log, "end stage=lineage pid=38") && strstr(power_log, "end stage=lineage pid=11") &&
          strstr(power_log, "end stage=lineage pid=38") < strstr(power_log, "end stage=lineage pid=11"));
    OK(storage_sync()); power_end_release();
    unmake(); end(s); reset();
    /* The console's shutdown screen is ended only once it is named. */
    s = begin(&space);
    make(&shell, 39, 1, "ciuki-shell", 1000, 0, 0, space);
    make(&logonui, 3, 2, "logon-ui", CIUKI_UID_SYSTEM, 0, CIUKI_SECURITY_ROLE_LOGON_UI, space);
    (void)holder_open(&logonui, "/SHORT.BIN", O_RDONLY);
    CHECK(power_end_applications(&shell, 1) == 0 && logonui.state == PROC_LIVE);
    CHECK(storage_sync() == -FS_EBUSY && strstr(busy_record, "holder=identity pid=3 process=logon-ui"));
    CHECK(power_end_applications(&shell, 2) == 0 && logonui.state == PROC_ZOMBIE && strstr(power_log, "end stage=holder pid=3"));
    OK(storage_sync()); power_end_release();
    unmake(); end(s); reset();
    /* The requester's own file: never ended, a named refusal. */
    s = begin(&space);
    make(&shell, 39, 1, "ciuki-shell", 1000, 0, 0, space);
    int fd = holder_open(&shell, "/Fixture dir", O_RDONLY | O_DIRECTORY);   /* a directory: holder=posix */
    CHECK(storage_sync() == -FS_EBUSY && strstr(busy_record, "holder=posix pid=39 process=ciuki-shell owner=native file=Fixture_dir"));
    power_log[0] = 0;
    CHECK(power_end_applications(&shell, 2) == 0 && shell.state == PROC_LIVE);
    CHECK(strstr(power_log, "end refused: the requester pid=39 process=ciuki-shell holds Fixture_dir on drive C"));
    CHECK(storage_sync() == -FS_EBUSY && !s->stopped);
    OK(file_close(&shell, fd)); OK(storage_sync()); power_end_release();
    unmake(); end(s); reset();
    puts("PASS fx-reboot-busy lineage: an SSH-chain holder is ended on the retry (connection, then the service last), the console UI only once named, the requester never; its own open directory is a named refusal (holder=posix)");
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
    for (unsigned i = 0; i < 3; i++) fake_close(&media[i]);
    printf("fx-reboot-busy power end: %u checks\n", checks);
    return 0;
}
