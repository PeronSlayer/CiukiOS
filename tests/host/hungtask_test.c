/* fx-hungdump: the hung-task detector, the desktop liveness check, the
 * Alt+SysRq filter and the task-state dump, on fake tasks and waits.
 * The model (core/hungtask_model.c) and the kernel glue (core/hungtask.c)
 * are compiled into this file with the kernel's own formatter
 * (lib/fmt.c), so the records checked here are byte for byte the kernel's.
 * Cases: thresholds and the D/S classification; Linux check_hung_task
 * episodes (once per episode, the unblocked record, a task that ran between
 * scans, a block older than the detector); the desktop stall/recovery and
 * the young-message race; the report budget and the dump gates; SysRq key
 * sequences (PS/2 set-2 0x84 decoded as 0x54, QEMU's Alt release/press
 * before it, USB Print Screen with Alt, right Alt, repeats, Alt released
 * first); record formats and their 240-byte limit; then a frozen session
 * (CD Player waiting for w32srv's reply, w32srv on a mutex held by
 * storage-io, the desktop depending on w32srv) scanned every 2 s: reports,
 * holder chains, kernel stack frames, the decoded W32R request, the
 * automatic dump, the unblocked records, the desktop stall and recovery;
 * the SysRq and remote dumps (blocked filter, log gate, EBUSY, EINVAL,
 * truncation) and a dump of 600 tasks.
 * Build: scripts/test/host_kernel_tests.sh (clang, ASan/UBSan).
 * SPDX-License-Identifier: GPL-2.0-only */
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/task.h>
#include <ciuki/process.h>
#include <ciuki/abi.h>
#include <ciuki/hungtask.h>

/* <sys/mman.h> clashes with abi.h's PROT_* (the kernel's own values):
 * Linux x86-64 mmap(2) with MAP_32BIT, declared here. */
void *mmap(void *addr, size_t length, int prot, int flags, int fd, off_t offset);
int munmap(void *addr, size_t length);
#define HOST_PROT_RW 3
#define HOST_MAP_ANON_32BIT (0x02 | 0x20 | 0x40)   /* MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT */
#define HOST_MAP_FAILED ((void *)-1)

static unsigned failures;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); failures++; } } while (0)

static uint32_t test_irq_save(void) { return 0x200; }
static void test_irq_restore(uint32_t flags) { (void)flags; }
#undef irq_save
#define irq_save test_irq_save
#define irq_restore test_irq_restore

/* ---- the kernel around core/hungtask.c ---- */
volatile uint64_t g_ticks;
struct task *g_current;
static struct task *task_list;
struct task *sched_tasks(void) { return task_list; }

static char log_text[1 << 21];
static size_t log_used;
static unsigned log_lines, log_long;
void klog(const char *fmt, ...)
{
    char line[1024];
    va_list ap; va_start(ap, fmt);
    int n = vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if ((unsigned)n > HT_LINE_MAX) log_long++;
    if (strncmp(line, "[hungtask] ", 11)) log_long++;
    if (log_used + (size_t)n + 2 < sizeof(log_text)) {
        memcpy(log_text + log_used, line, (size_t)n);
        log_used += (size_t)n;
        log_text[log_used++] = '\n';
        log_text[log_used] = 0;
    }
    log_lines++;
}
/* HT_TRACE=1 prints each phase's records before they are cleared. */
static void log_reset(void)
{
    if (getenv("HT_TRACE") && log_used) fprintf(stderr, "---\n%s", log_text);
    log_used = 0; log_text[0] = 0; log_lines = 0;
}
static bool logged(const char *s) { return strstr(log_text, s) != 0; }

void kwait_init(struct kwait *q) { memset(q, 0, sizeof(*q)); }
bool kwait_wait_until(struct kwait *q, kwait_cond_fn cond, void *arg, uint64_t d)
{ (void)q; (void)cond; (void)arg; (void)d; abort(); }
static unsigned wakes;
void kwait_wake_irq(struct kwait *q, bool io) { (void)q; (void)io; wakes++; }
bool deadline_passed(uint64_t d) { return g_ticks >= d; }
static struct task worker_task;
struct task *task_create_kernel(const char *name, void (*fn)(void *), void *arg, enum task_prio prio)
{
    (void)fn; (void)arg;
    CHECK(!strcmp(name, "hungtask") && prio == P_DEVICE);
    worker_task.id = 80; worker_task.generation = 800; strcpy(worker_task.name, name);
    worker_task.prio = prio; worker_task.state = T_BLOCKED;
    return &worker_task;
}
static unsigned starts;
void task_start(struct task *t) { CHECK(t == &worker_task); starts++; t->state = T_READY; }

/* Fake user memory for call 99: one buffer, its address is the user VA. */
static uint32_t user_faults;
int copy_to_user(uint32_t dst, const void *src, uint32_t bytes)
{
    if (dst == 0xdead0000u) { user_faults++; return -EFAULT; }
    memcpy((void *)(uintptr_t)dst, src, bytes);
    return 0;
}

/* Processes, threads and the desktop's pending work. */
#define FAKE_THREADS 16
static struct process procs[FAKE_THREADS];
static struct proc_thread threads[FAKE_THREADS];
static unsigned thread_count;
struct proc_thread *proc_thread_for(const struct task *task)
{
    for (unsigned i = 0; i < thread_count; i++) if (threads[i].task == task) return &threads[i];
    return 0;
}
static struct task *reader;
struct task *task_input_reader_task(void) { return reader; }
static unsigned input_pending;
static uint64_t input_since;
unsigned input_pending_age(uint64_t now, uint64_t *age)
{
    if (age) *age = input_pending ? now - input_since : 0;
    return input_pending;
}
static unsigned backlog;
static uint64_t backlog_since;
static const struct process *backlog_asked;
unsigned channel_process_backlog(const struct process *p, uint64_t now, uint64_t *oldest)
{
    backlog_asked = p;
    if (oldest) *oldest = backlog ? now - backlog_since : 0;
    return backlog;
}

#include "../../src/kernel/lib/fmt.c"
#include "../../src/kernel/core/hungtask_model.c"
#include "../../src/kernel/core/hungtask.c"

/* ---- helpers ---- */
static void link_tasks(struct task **tasks, unsigned n)
{
    task_list = 0;
    for (unsigned i = 0; i < n; i++) { tasks[i]->all_next = task_list; task_list = tasks[i]; }
}
static void bind_thread(struct task *t, uint32_t pid, uint32_t tid)
{
    unsigned i = thread_count++;
    procs[i].pid = pid;
    threads[i].task = t; threads[i].tid = tid; threads[i].process = &procs[i];
}
static void make_task(struct task *t, uint32_t id, const char *name, enum task_state state, bool user)
{
    memset(t, 0, sizeof(*t));
    t->id = id; t->generation = id * 10; snprintf(t->name, sizeof(t->name), "%s", name);
    t->state = state; t->user = user; t->prio = P_NORMAL; t->base_priority = 7; t->effective_priority = 7;
}
static void block(struct task *t, uint64_t since, unsigned kind, uint32_t site)
{
    t->state = T_BLOCKED; t->blocked_open = true; t->blocked_since = since;
    t->wait_kind = (uint8_t)kind; t->wait_site = site;
}
/* A kernel stack below 4 GiB (MAP_32BIT) holding switch_context's frame
 * (EDI, ESI, EBX, EBP, return) and an EBP chain of `n` return addresses. */
static void fake_stack(struct task *t, const uint32_t *returns, unsigned n)
{
    uint8_t *s = mmap(0, KSTACK_SIZE, HOST_PROT_RW, HOST_MAP_ANON_32BIT, -1, 0);
    CHECK(s != HOST_MAP_FAILED);
    if (s == HOST_MAP_FAILED) return;
    t->kstack = s;
    uint32_t base = (uint32_t)(uintptr_t)s;
    uint32_t *sw = (uint32_t *)(s + 0x1000);
    uint32_t frame = base + 0x2000;
    sw[0] = 1; sw[1] = 2; sw[2] = 3; sw[3] = frame; sw[4] = 0xc0100000u;
    for (unsigned i = 0; i < n; i++) {
        uint32_t *f = (uint32_t *)(uintptr_t)frame;
        uint32_t next = i + 1 < n ? frame + 0x100 : 0;
        f[0] = next; f[1] = returns[i];
        frame = next;
    }
    t->saved_esp = base + 0x1000;
}
static unsigned count(const char *hay, const char *needle)
{
    unsigned n = 0;
    for (const char *p = hay; (p = strstr(p, needle)); p += strlen(needle)) n++;
    return n;
}

/* ---- model ---- */
static void test_classification(void)
{
    CHECK(ht_threshold_ms("desktop") == HT_CRITICAL_MS && ht_threshold_ms("w32srv") == HT_CRITICAL_MS);
    CHECK(ht_threshold_ms("logon") == HT_CRITICAL_MS && ht_threshold_ms("logon-ui") == HT_CRITICAL_MS);
    CHECK(ht_threshold_ms("storage-io") == HT_CRITICAL_MS && ht_threshold_ms("storage-writer") == HT_CRITICAL_MS);
    CHECK(ht_threshold_ms("registry") == HT_CRITICAL_MS && ht_threshold_ms("accounts") == HT_CRITICAL_MS);
    CHECK(ht_threshold_ms("CDPLAYER.EXE") == HT_DEFAULT_MS && ht_threshold_ms("hungtask") == HT_DEFAULT_MS);
    CHECK(ht_threshold_ms("storage") == HT_DEFAULT_MS && ht_threshold_ms("") == HT_DEFAULT_MS && !ht_critical(0));
    struct ht_view v = { .state = T_BLOCKED, .wait_kind = HT_WAIT_KWAIT };
    CHECK(!ht_dependent(&v) && ht_state_char(&v) == 'S');
    v.holder_id = 9;
    CHECK(ht_dependent(&v) && ht_state_char(&v) == 'D');
    v.holder_id = 0; v.wait_kind = HT_WAIT_MUTEX;
    CHECK(ht_dependent(&v));
    v.wait_kind = HT_WAIT_KWAIT; v.wait_note = HT_NOTE_CHANNEL_RECV;
    CHECK(!ht_dependent(&v));
    v.wait_request = true;
    CHECK(ht_dependent(&v));
    v.wait_note = HT_NOTE_CHANNEL_SEND; v.wait_request = false;
    CHECK(ht_dependent(&v));
    v.wait_note = 0; v.wait_kind = HT_WAIT_SLEEP;
    CHECK(!ht_dependent(&v));
    v.wait_kind = HT_WAIT_WORD;
    CHECK(!ht_dependent(&v));
    v.holder_id = 3; v.state = T_READY;
    CHECK(!ht_dependent(&v) && ht_state_char(&v) == 'R');
    v.state = T_RUNNING; CHECK(ht_state_char(&v) == 'R');
    v.state = T_ZOMBIE; CHECK(ht_state_char(&v) == 'Z');
    v.state = T_DEAD; CHECK(ht_state_char(&v) == 'X');
    CHECK(!strcmp(ht_wait_name(HT_WAIT_MUTEX), "mutex") && !strcmp(ht_wait_name(99), "unknown"));
    CHECK(!strcmp(ht_note_name(HT_NOTE_CHANNEL_RECV), "channel-recv") && !strcmp(ht_holder_name(4), "channel"));
    CHECK(!strcmp(ht_holder_name(HT_HOLDER_OWNER), "owner") && !strcmp(ht_holder_name(9), "depend"));
}
static void test_episodes(void)
{
    struct ht_track k = { 0 };
    struct ht_view v = { .state = T_BLOCKED, .wait_kind = HT_WAIT_MUTEX, .blocked_since = 1000, .dispatches = 5 };
    uint64_t ms = 0;
    for (uint64_t now = 2000; now <= 10000; now += 2000) CHECK(ht_check(&k, &v, now, 10000, &ms) == HT_NONE);
    /* The first scan saw it at 2000: the block itself (1000) is earlier, so 11000 at 12000. */
    CHECK(ht_check(&k, &v, 12000, 10000, &ms) == HT_HUNG && ms == 11000);
    CHECK(ht_blocked_ms(&v, 12000) == 11000);
    for (uint64_t now = 14000; now <= 40000; now += 2000) CHECK(ht_check(&k, &v, now, 10000, &ms) == HT_NONE);
    /* It ran between two scans and blocked again: the episode ended. */
    v.dispatches = 6; v.blocked_since = 41000;
    CHECK(ht_check(&k, &v, 42000, 10000, &ms) == HT_UNBLOCKED && ms == 42000 - 1000);
    CHECK(ht_check(&k, &v, 50000, 10000, &ms) == HT_NONE);
    CHECK(ht_check(&k, &v, 52000, 10000, &ms) == HT_HUNG && ms == 10000);
    /* Woken and still not dispatched (ready): the episode ends too. */
    v.state = T_READY;
    CHECK(ht_check(&k, &v, 54000, 10000, &ms) == HT_UNBLOCKED);
    CHECK(ht_check(&k, &v, 56000, 10000, &ms) == HT_NONE);
    /* A block older than the detector counts from the first scan. */
    struct ht_track k2 = { 0 };
    struct ht_view old = { .state = T_BLOCKED, .holder_id = 2, .blocked_since = 0, .dispatches = 1 };
    CHECK(ht_check(&k2, &old, 500000, 10000, &ms) == HT_NONE);
    CHECK(ht_check(&k2, &old, 510000, 10000, &ms) == HT_HUNG && ms == 10000);
    /* An idle wait is never reported (Linux leaves interruptible sleepers alone). */
    struct ht_track k3 = { 0 };
    struct ht_view idle = { .state = T_BLOCKED, .wait_kind = HT_WAIT_WORD, .blocked_since = 1, .dispatches = 1 };
    for (uint64_t now = 2000; now <= 3600000; now += 2000) CHECK(ht_check(&k3, &idle, now, 10000, &ms) == HT_NONE);
    /* A polling waiter (1 ms sleeps keeping a ksync_depend edge, as the VFS
     * reservation and registry transports wait): it runs between scans,
     * yet it is one episode from the edge's first sight. */
    struct ht_track k5 = { 0 };
    struct ht_view p = { .state = T_BLOCKED, .wait_kind = HT_WAIT_SLEEP, .holder_id = 13, .depend_holder = 13,
                         .depend_object = 0xc0de0000u, .blocked_since = 1999, .dispatches = 100 };
    CHECK(ht_check(&k5, &p, 2000, 10000, &ms) == HT_NONE && k5.dep_since == 1999 && p.depend_since == 1999);
    for (uint64_t now = 4000; now <= 10000; now += 2000) {
        p.dispatches += 7; p.blocked_since = now - 1; p.state = (now / 2000) % 2 ? T_READY : T_BLOCKED;
        CHECK(ht_check(&k5, &p, now, 10000, &ms) == HT_NONE);
    }
    p.dispatches += 7; p.blocked_since = 11999; p.state = T_BLOCKED;
    CHECK(ht_check(&k5, &p, 12000, 10000, &ms) == HT_HUNG && ms == 10001);
    p.dispatches += 7; p.state = T_READY;
    CHECK(ht_check(&k5, &p, 14000, 10000, &ms) == HT_NONE);              /* same edge: same episode */
    char wl[HT_LINE_MAX + 1];
    ht_format_wait(wl, sizeof(wl), &p, 14000);                            /* ready, still waiting */
    CHECK(strstr(wl, "kind=none") && strstr(wl, " depend_ms=12001") && strstr(wl, " holder="));
    p.depend_object = 0xc0de1000u;                                       /* a new object: a new episode */
    CHECK(ht_check(&k5, &p, 16000, 10000, &ms) == HT_UNBLOCKED && ms == 14001 && k5.dep_since == 16000);
    p.depend_holder = 0; p.holder_id = 0;                                /* the edge dropped */
    CHECK(ht_check(&k5, &p, 18000, 10000, &ms) == HT_NONE && !k5.dep_since);
    CHECK(ht_format_wait(wl, sizeof(wl), &p, 18000) == 0);
    /* A dependent wait that becomes an idle one in the same block: no report, no record. */
    struct ht_track k4 = { 0 };
    struct ht_view w = { .state = T_BLOCKED, .wait_note = HT_NOTE_CHANNEL_RECV, .wait_request = true, .blocked_since = 100 };
    CHECK(ht_check(&k4, &w, 2000, 10000, &ms) == HT_NONE);
    w.wait_request = false;
    CHECK(ht_check(&k4, &w, 20000, 10000, &ms) == HT_NONE);
}
static void test_desktop_model(void)
{
    struct ht_desktop d = { 0 };
    struct ht_desktop_sample s = { .now = 5000 };
    CHECK(ht_desktop_check(&d, &s, 10000) == HT_DESK_NONE);              /* no frame yet: boot */
    s.last_frame = 1000; s.now = 60000;
    CHECK(ht_desktop_check(&d, &s, 10000) == HT_DESK_NONE);              /* idle desktop, nothing pending */
    s.backlog = 1; s.backlog_age = 5;                                     /* a message that just arrived */
    CHECK(ht_desktop_check(&d, &s, 10000) == HT_DESK_NONE);
    s.backlog_age = 10000;
    CHECK(ht_desktop_check(&d, &s, 10000) == HT_DESK_STALL && d.episodes == 1 && d.since == 1000);
    s.now = 90000; s.backlog_age = 40000;
    CHECK(ht_desktop_check(&d, &s, 10000) == HT_DESK_NONE);              /* once per episode */
    s.last_input = 90500; s.now = 91000;
    CHECK(ht_desktop_check(&d, &s, 10000) == HT_DESK_RECOVERED && !d.stalled);
    s.backlog = 0; s.input_pending = 2; s.input_age = 9999; s.now = 100499;
    CHECK(ht_desktop_check(&d, &s, 10000) == HT_DESK_NONE);              /* progress 9999 ms ago */
    s.now = 100500; s.input_age = 10000;
    CHECK(ht_desktop_check(&d, &s, 10000) == HT_DESK_STALL && d.episodes == 2);
    s.last_frame = 100600; s.now = 101000;
    CHECK(ht_desktop_check(&d, &s, 10000) == HT_DESK_RECOVERED);
    s.input_pending = 0; s.input_age = 50000; s.now = 200000;
    CHECK(ht_desktop_check(&d, &s, 10000) == HT_DESK_NONE);              /* an age without events counts nothing */
}
static void test_budget_and_gates(void)
{
    struct ht_budget b = { 0 };
    for (unsigned i = 0; i < HT_REPORTS_PER_WINDOW; i++) CHECK(ht_budget_take(&b, 1000 + i));
    CHECK(!ht_budget_take(&b, 2000) && !ht_budget_take(&b, 60999) && b.suppressed == 2);
    CHECK(ht_budget_take(&b, 61000));
    struct ht_dump_gate g = { 0 };
    CHECK(ht_dump_auto_ok(&g, 0));                                        /* the first, even at tick 0 */
    CHECK(!ht_dump_auto_ok(&g, 59999) && ht_dump_auto_ok(&g, 60000));
    CHECK(ht_dump_auto_ok(&g, 120000) && ht_dump_auto_ok(&g, 180000));
    CHECK(!ht_dump_auto_ok(&g, 900000) && g.autos == HT_AUTO_DUMPS_MAX);  /* four per boot */
    CHECK(ht_dump_log_ok(&g, 100) && !ht_dump_log_ok(&g, 5099) && ht_dump_log_ok(&g, 5100));
}
static void test_sysrq_model(void)
{
    struct ht_sysrq s = { 0 };
    CHECK(ht_sysrq_key(&s, HT_KEY_T, 1) == HT_SYSRQ_PASS);               /* T alone */
    CHECK(ht_sysrq_key(&s, HT_KEY_T, 0) == HT_SYSRQ_PASS);
    CHECK(ht_sysrq_key(&s, HT_KEY_ALT, 1) == HT_SYSRQ_PASS);
    CHECK(ht_sysrq_key(&s, HT_KEY_T, 1) == HT_SYSRQ_PASS && !s.active);  /* Alt+T reaches the program */
    CHECK(ht_sysrq_key(&s, HT_KEY_T, 0) == HT_SYSRQ_PASS);
    CHECK(ht_sysrq_key(&s, HT_KEY_SYSRQ, 1) == HT_SYSRQ_PASS && s.active); /* the SysRq key itself passes */
    CHECK(ht_sysrq_key(&s, HT_KEY_T, 1) == HT_SYSRQ_DUMP_ALL);
    CHECK(ht_sysrq_key(&s, HT_KEY_T, 2) == HT_SYSRQ_SWALLOW);             /* autorepeat */
    CHECK(ht_sysrq_key(&s, HT_KEY_SYSRQ, 0) == HT_SYSRQ_PASS && s.active); /* SysRq released, Alt held */
    CHECK(ht_sysrq_key(&s, HT_KEY_T, 0) == HT_SYSRQ_SWALLOW);
    CHECK(ht_sysrq_key(&s, HT_KEY_W, 1) == HT_SYSRQ_DUMP_BLOCKED);
    CHECK(ht_sysrq_key(&s, HT_KEY_ALT, 0) == HT_SYSRQ_PASS && !s.active); /* Alt released first */
    CHECK(ht_sysrq_key(&s, HT_KEY_W, 0) == HT_SYSRQ_SWALLOW);             /* its release is still withheld */
    CHECK(ht_sysrq_key(&s, HT_KEY_W, 1) == HT_SYSRQ_PASS);
    CHECK(ht_sysrq_key(&s, HT_KEY_W, 0) == HT_SYSRQ_PASS);
    /* Print Screen without Alt is a key like any other. */
    CHECK(ht_sysrq_key(&s, HT_KEY_PRINT, 1) == HT_SYSRQ_PASS && !s.active);
    CHECK(ht_sysrq_key(&s, HT_KEY_PRINT, 0) == HT_SYSRQ_PASS);
    /* USB: KEY_SYSRQ arrives as Print Screen 0x137 with Alt held; right Alt. */
    CHECK(ht_sysrq_key(&s, HT_KEY_ALTGR, 1) == HT_SYSRQ_PASS);
    CHECK(ht_sysrq_key(&s, HT_KEY_PRINT, 1) == HT_SYSRQ_PASS && s.active);
    CHECK(ht_sysrq_key(&s, HT_KEY_T, 1) == HT_SYSRQ_DUMP_ALL);
    CHECK(ht_sysrq_key(&s, HT_KEY_T, 0) == HT_SYSRQ_SWALLOW);
    CHECK(ht_sysrq_key(&s, HT_KEY_ALTGR, 0) == HT_SYSRQ_PASS && !s.active);
    /* QEMU 9.2 ps2.c, left Alt held, set 2: F0 11, 11, 84 (Alt up, Alt down, SysRq). */
    struct ht_sysrq q = { 0 };
    CHECK(ht_sysrq_key(&q, HT_KEY_ALT, 1) == HT_SYSRQ_PASS);
    CHECK(ht_sysrq_key(&q, HT_KEY_ALT, 0) == HT_SYSRQ_PASS);
    CHECK(ht_sysrq_key(&q, HT_KEY_ALT, 1) == HT_SYSRQ_PASS);
    CHECK(ht_sysrq_key(&q, HT_KEY_SYSRQ, 1) == HT_SYSRQ_PASS && q.active);
    CHECK(ht_sysrq_key(&q, HT_KEY_T, 1) == HT_SYSRQ_DUMP_ALL);
    /* An Alt repeat changes nothing; SysRq without Alt does not arm. */
    struct ht_sysrq r = { 0 };
    CHECK(ht_sysrq_key(&r, HT_KEY_ALT, 2) == HT_SYSRQ_PASS && !r.alt_left);
    CHECK(ht_sysrq_key(&r, HT_KEY_SYSRQ, 1) == HT_SYSRQ_PASS && !r.active);
}
static void test_formats(void)
{
    char line[HT_LINE_MAX + 1];
    struct ht_view v = {
        .id = 71, .pid = 12, .tid = 36, .name = "CDPLAYER.EXE", .state = T_BLOCKED, .cls = 2, .base = 7,
        .effective = 9, .user_ms = 57, .kernel_ms = 50, .dispatches = 1234, .sys_nr = 63, .sys_op = 5,
        .sys_tick = 88700, .sys_inside = true, .wait_kind = HT_WAIT_KWAIT, .wait_note = HT_NOTE_CHANNEL_RECV,
        .wait_request = true, .wait_site = 0xc04a1234u, .wait_object = 0xc1234560u, .wait_peer = 6,
        .blocked_since = 88743, .holder_id = 39, .holder_name = "w32srv", .holder_reason = HT_HOLDER_OWNER,
        .w32_wait = 6, .stack = { 0xc0101010u, 0xc0202020u }, .stack_n = 2,
        .request_valid = true, .request_peer = 6, .request_length = 256, .request_tick = 88740,
        .request_words = { 2, 77, HT_W32R_BEGIN, 29, 0, 0, 1, 12 },
    };
    size_t n = ht_format_task(line, sizeof(line), &v, 100000);
    CHECK(n == strlen(line) && n <= HT_LINE_MAX);
    CHECK(!strcmp(line, "[hungtask] task CDPLAYER.EXE#71 pid=12 tid=36 state=D prio=2/7/9 cpu_ms=57/50 runs=1234 "
                        "sys=63:5 sys_age_ms=11300 in_sys=1"));
    n = ht_format_wait(line, sizeof(line), &v, 100000);
    CHECK(n == strlen(line) && n <= HT_LINE_MAX);
    CHECK(!strcmp(line, "[hungtask] wait CDPLAYER.EXE#71 for_ms=11257 kind=kwait/channel-recv+request site=c04a1234 "
                        "object=c1234560 peer=6 holder=w32srv#39/owner deadline_ms=none w32=6 stack=c0101010,c0202020"));
    n = ht_format_request(line, sizeof(line), &v, 100000);
    CHECK(!strcmp(line, "[hungtask] request CDPLAYER.EXE#71 peer=6 age_ms=11260 len=256 w32r=begin:op=12:id=77:total=29"));
    v.request_words[2] = HT_W32R_READ; v.request_words[4] = 232;
    ht_format_request(line, sizeof(line), &v, 100000);
    CHECK(strstr(line, " w32r=read:id=77:offset=232") != 0);
    /* Not a W32R packet: only the first four bytes (a desktop packet's version and opcode). */
    uint32_t desk[HT_REQUEST_WORDS] = { 0x00008503u, 0x6c6c6548u, 0x6f57206fu, 0x00646c72u };
    ht_request_text(line, sizeof(line), desk, 16);
    CHECK(!strcmp(line, "head=00008503") && !strstr(line, "6c6c"));
    v.request_words[5] = 1;                                   /* an error field: not a request */
    ht_request_text(line, sizeof(line), v.request_words, 256);
    CHECK(!strncmp(line, "head=", 5));
    /* The deadline, a declared Win32 wait, no stack; and a running task has no wait line. */
    v.deadline = 100250; v.w32_deliberate = true; v.stack_n = 0; v.wait_note = 0; v.holder_id = 0;
    ht_format_wait(line, sizeof(line), &v, 100000);
    CHECK(strstr(line, " deadline_ms=250 w32=6/declared") && !strstr(line, "stack=") && !strstr(line, "holder="));
    v.state = T_RUNNING;
    CHECK(ht_format_wait(line, sizeof(line), &v, 100000) == 0 && !line[0]);
    /* Long names and every field at its maximum stay within the record limit. */
    struct ht_view big = v;
    memset(big.name, 'N', 15); big.name[15] = 0; memset(big.holder_name, 'H', 15); big.holder_name[15] = 0;
    big.id = big.pid = big.tid = big.holder_id = 0xffffffffu; big.state = T_BLOCKED;
    big.user_ms = big.kernel_ms = big.dispatches = big.sys_nr = big.sys_op = 0xffffffffu;
    big.wait_note = HT_NOTE_CHANNEL_RECV; big.wait_request = true; big.wait_peer = 0xffffffffu;
    big.w32_wait = 0xffffffffu; big.stack_n = HT_STACK_MAX; big.deadline = UINT64_MAX; big.blocked_since = 0;
    for (unsigned i = 0; i < HT_STACK_MAX; i++) big.stack[i] = 0xffffffffu;
    CHECK(ht_format_task(line, sizeof(line), &big, UINT64_MAX) <= HT_LINE_MAX);
    CHECK(ht_format_wait(line, sizeof(line), &big, UINT64_MAX) <= HT_LINE_MAX);
    CHECK(ht_format_request(line, sizeof(line), &big, UINT64_MAX) <= HT_LINE_MAX);
    /* A small buffer is cut and terminated. */
    char small[16];
    CHECK(ht_format_task(small, sizeof(small), &v, 100000) == 15 && small[15] == 0);
    CHECK(ht_format_task(small, 0, &v, 100000) == 0);
}

/* ---- the frozen session ---- */
static struct task storage, w32srv, desktop, cdplayer, notepad, pager, zombie, idle;
static struct kwait storage_mutex, w32srv_reply, device_queue;
static void session_setup(void)
{
    thread_count = 0;
    make_task(&storage, 13, "storage-io", T_BLOCKED, false);
    block(&storage, 900, HT_WAIT_KWAIT, 0xc0331111u);
    storage.wait_object = &device_queue;
    make_task(&w32srv, 39, "w32srv", T_BLOCKED, true);
    block(&w32srv, 1000, HT_WAIT_MUTEX, 0xc0442222u);
    storage_mutex.owner = &storage;
    w32srv.waiting_on = &storage_mutex; w32srv.wait_object = &storage_mutex;
    w32srv.sys_last_nr = 64; w32srv.sys_last_op = 3; w32srv.sys_last_tick = 990; w32srv.sys_inside = true;
    static const uint32_t frames[] = { 0xc0101010u, 0xc0202020u, 0xc0303030u };
    fake_stack(&w32srv, frames, 3);
    bind_thread(&w32srv, 6, 5);
    make_task(&desktop, 40, "desktop", T_BLOCKED, true);
    block(&desktop, 1500, HT_WAIT_KWAIT, 0xc0553333u);
    desktop.depends_on = &w32srv; desktop.depend_reason = 4;
    desktop.effective_priority = 9; desktop.base_priority = 9;
    bind_thread(&desktop, 7, 6);
    make_task(&cdplayer, 71, "CDPLAYER.EXE", T_BLOCKED, true);
    block(&cdplayer, 2000, HT_WAIT_KWAIT, 0xc0664444u);
    w32srv_reply.owner = &w32srv;
    cdplayer.waiting_on = &w32srv_reply; cdplayer.wait_object = &w32srv_reply;
    cdplayer.wait_note = HT_NOTE_CHANNEL_RECV; cdplayer.wait_request = true; cdplayer.wait_peer = 6;
    cdplayer.req_peer = 6; cdplayer.req_length = 256; cdplayer.req_tick = 1990;
    const uint32_t words[HT_REQUEST_WORDS] = { 2, 77, HT_W32R_BEGIN, 29, 0, 0, 1, 12 };
    memcpy(cdplayer.req_words, words, sizeof(words));
    cdplayer.w32_wait_kind = 6;
    bind_thread(&cdplayer, 12, 36);
    make_task(&notepad, 90, "NOTEPAD.EXE", T_BLOCKED, true);
    block(&notepad, 2000, HT_WAIT_MUTEX, 0xc0775555u);
    notepad.waiting_on = &storage_mutex;
    bind_thread(&notepad, 14, 40);
    make_task(&pager, 5, "pager", T_BLOCKED, false);
    block(&pager, 0, HT_WAIT_SLEEP, 0xc0886666u);
    pager.wake_tick = 2500;
    make_task(&zombie, 60, "gone", T_ZOMBIE, true);
    make_task(&idle, 1, "idle", T_READY, false);
    idle.prio = P_IDLE;
    struct task *tasks[] = { &idle, &pager, &storage, &w32srv, &desktop, &zombie, &cdplayer, &worker_task, &notepad };
    link_tasks(tasks, sizeof(tasks) / sizeof(tasks[0]));
}
static void scan_to(uint64_t until)
{
    for (; g_ticks + HT_SCAN_MS <= until;) { g_ticks += HT_SCAN_MS; scan(g_ticks); }
}
static void test_session(void)
{
    log_reset();
    memset(ht_storage, 0, sizeof(*ht_storage));
    g_ticks = 0;
    hungtask_start();
    CHECK(ht_storage->started && starts == 1 && logged("[hungtask] armed scan_ms=2000 critical_ms=10000 default_ms=120000"));
    g_current = &worker_task;
    worker_task.state = T_RUNNING;
    session_setup();
    reader = &desktop;
    g_ticks = 1000; hungtask_desktop_frame();
    g_ticks = 0;                                              /* scans at 2000, 4000, ... */
    input_since = 1200; input_pending = 3;
    log_reset();
    scan_to(10000);
    CHECK(log_lines == 0);                                     /* nothing has waited 10 s yet */
    scan_to(12000);
    /* w32srv (1000) and the desktop (1500) are past 10 s; CD Player has 120 s. */
    CHECK(logged("[hungtask] blocked task=w32srv#39 pid=6 tid=5 for_ms=11000 threshold_ms=10000 chain=storage-io#13 report="));
    CHECK(logged("[hungtask] blocked task=desktop#40 pid=7 tid=6 for_ms=10500 threshold_ms=10000 chain=w32srv#39>storage-io#13 report="));
    CHECK(logged(" report=1\n") && logged(" report=2\n") && !logged(" report=3\n"));
    CHECK(logged("[hungtask] wait w32srv#39 for_ms=11000 kind=mutex site=c0442222"));
    CHECK(logged("holder=storage-io#13/owner deadline_ms=none stack=c0101010,c0202020,c0303030\n"));
    CHECK(logged("[hungtask] task w32srv#39 pid=6 tid=5 state=D prio=2/7/7 cpu_ms=0/0 runs=0 sys=64:3 sys_age_ms=11010 in_sys=1\n"));
    CHECK(logged("[hungtask] wait desktop#40 for_ms=10500 kind=kwait site=c0553333"));
    CHECK(logged("holder=w32srv#39/channel"));
    CHECK(logged("[hungtask] task storage-io#13 pid=0 tid=0 state=S"));
    CHECK(!logged("blocked task=CDPLAYER.EXE") && !logged("blocked task=NOTEPAD.EXE") && !logged("blocked task=pager"));
    /* One automatic dump for both reports, every task but the idle one. */
    CHECK(count(log_text, "[hungtask] dump reason=hung seq=1 tasks=8 blocked=6 dependent=4 now_ms=12000 hung=2") == 1);
    CHECK(logged("[hungtask] request CDPLAYER.EXE#71 peer=6 age_ms=10010 len=256 w32r=begin:op=12:id=77:total=29\n"));
    CHECK(logged("[hungtask] task pager#5") && logged("[hungtask] wait pager#5 for_ms=10000 kind=sleep") &&
          logged("deadline_ms=0"));
    CHECK(logged("[hungtask] task gone#60 pid=0 tid=0 state=Z") && !logged("task idle#1"));
    CHECK(logged("[hungtask] task hungtask#80 pid=0 tid=0 state=R") && logged("current=1"));
    CHECK(logged("[hungtask] dump-end seq=1 lines="));
    /* Oldest first in the dump. */
    const char *dump = strstr(log_text, "dump reason=hung");
    CHECK(dump && strstr(dump, "task pager#5") < strstr(dump, "task storage-io#13") &&
          strstr(dump, "task storage-io#13") < strstr(dump, "task NOTEPAD.EXE#90"));
    /* The desktop: no frame since 1000 and input waiting since 1200. */
    CHECK(logged("[hungtask] desktop-stall pid=7 reader=desktop#40 frame_age_ms=11000 read_age_ms=-1 input_pending=3 input_wait_ms=10800 backlog=0 backlog_wait_ms=0 episode=1\n"));
    CHECK(backlog_asked == &procs[1]);
    CHECK(count(log_text, "[hungtask] dump reason=") == 1);  /* the desktop's dump waits for the gate */
    CHECK(ht_storage->gate.refused == 1 && ht_storage->budget.used == 3 && ht_storage->hung == 2);
    CHECK(log_long == 0);
    /* Once per episode. */
    log_reset();
    scan_to(30000);
    CHECK(log_lines == 0);
    /* The desktop presents again; w32srv runs and blocks on something else. */
    g_ticks = 31000; hungtask_desktop_frame();
    input_pending = 0;                                        /* the desktop read its input */
    g_ticks = 30000;
    w32srv.dispatches++; w32srv.blocked_since = 31500; w32srv.waiting_on = 0; w32srv.wait_kind = HT_WAIT_WORD;
    scan_to(32000);
    CHECK(logged("[hungtask] unblocked task=w32srv#39 after_ms=31000\n"));
    CHECK(logged("[hungtask] desktop-recovered after_ms=30000 episode=1\n"));
    /* The desktop still waits on w32srv: one report only. */
    CHECK(!logged("unblocked task=desktop"));
    /* CD Player and Notepad reach Linux's 120 s. */
    log_reset();
    scan_to(122000);
    CHECK(logged("[hungtask] blocked task=CDPLAYER.EXE#71 pid=12 tid=36 for_ms=120000 threshold_ms=120000 chain=w32srv#39 report="));
    CHECK(logged("[hungtask] blocked task=NOTEPAD.EXE#90 pid=14 tid=40 for_ms=120000 threshold_ms=120000 chain=storage-io#13 report="));
    CHECK(count(log_text, "[hungtask] dump reason=hung seq=2") == 1);
    CHECK(log_long == 0);
}
static void test_dumps(void)
{
    static char user[CIUKI_TASK_DUMP_TEXT_MAX];
    struct ciuki_task_dump r;
    /* Alt+SysRq+T on the keyboard: the request, the wake, the dump. */
    log_reset();
    wakes = 0;
    CHECK(!hungtask_sysrq_key(HT_KEY_ALT, 1) && !hungtask_sysrq_key(HT_KEY_SYSRQ, 1));
    CHECK(hungtask_sysrq_key(HT_KEY_T, 1) && ht_storage->requests == REQ_ALL && wakes == 1);
    CHECK(hungtask_sysrq_key(HT_KEY_T, 0) && !hungtask_sysrq_key(HT_KEY_SYSRQ, 0) && !hungtask_sysrq_key(HT_KEY_ALT, 0));
    ht_storage->requests = 0;
    g_ticks = 200000;
    sysrq_dump(REQ_ALL);
    CHECK(logged("[hungtask] sysrq key=t action=show-task-states\n"));
    CHECK(logged("[hungtask] dump reason=sysrq-t") && logged("task pager#5") && logged("dump-end"));
    sysrq_dump(REQ_BLOCKED);                                  /* within 5 s: refused */
    CHECK(logged("[hungtask] sysrq key=w action=show-blocked-tasks\n") && logged("[hungtask] dump refused reason=rate\n"));
    /* call 99 TASK_DUMP: blocked only, logged. */
    log_reset();
    g_ticks = 210000;
    memset(&r, 0, sizeof(r));
    r.version = CIUKI_TASK_DUMP_VERSION; r.size = sizeof(r);
    r.flags = CIUKI_TASK_DUMP_BLOCKED | CIUKI_TASK_DUMP_LOG;
    r.buffer = (uint32_t)(uintptr_t)user; r.bytes = sizeof(user);
    uint8_t *low = mmap(0, CIUKI_TASK_DUMP_TEXT_MAX, HOST_PROT_RW, HOST_MAP_ANON_32BIT, -1, 0);
    CHECK(low != HOST_MAP_FAILED);
    r.buffer = (uint32_t)(uintptr_t)low;
    CHECK(hungtask_dump_call(&r, r.buffer) == 0);
    const char *text = (const char *)low;
    CHECK(r.bytes == r.total && r.bytes == strlen(text) && text[r.bytes - 1] == '\n');
    CHECK(r.flags == (CIUKI_TASK_DUMP_BLOCKED | CIUKI_TASK_DUMP_LOG | CIUKI_TASK_DUMP_LOGGED));
    CHECK(r.tasks == 8 && r.blocked == 3 && r.hung == 4 && r.stalls == 1);
    CHECK(!strncmp(text, "[hungtask] dump reason=remote-w seq=", 36));
    CHECK(strstr(text, "task CDPLAYER.EXE#71") && strstr(text, "task desktop#40") && strstr(text, "task NOTEPAD.EXE#90"));
    CHECK(!strstr(text, "task pager#5") && !strstr(text, "task storage-io#13") && !strstr(text, "task gone#60"));
    CHECK(strstr(log_text, text) != 0);                     /* the same lines went to the logs */
    /* Again at once: returned, not logged. */
    log_reset();
    r.flags = CIUKI_TASK_DUMP_LOG; r.bytes = sizeof(user);
    CHECK(hungtask_dump_call(&r, r.buffer) == 0 && !(r.flags & CIUKI_TASK_DUMP_LOGGED) && log_lines == 0);
    CHECK(strstr(text, "dump reason=remote-t") && strstr(text, "task pager#5"));
    /* A short buffer: cut, no NUL, the whole length reported. */
    memset(low, 'x', 200);
    r.flags = 0; r.bytes = 100;
    CHECK(hungtask_dump_call(&r, r.buffer) == 0 && r.bytes == 100 && r.total > 100 &&
          (r.flags & CIUKI_TASK_DUMP_TRUNCATED) && low[100] == 'x');
    /* No buffer: counts only. */
    r.flags = 0; r.bytes = 0;
    CHECK(hungtask_dump_call(&r, 0) == 0 && r.bytes == 0 && r.total > 0 && r.tasks == 8);
    /* Refusals. */
    r.flags = 0x80; r.bytes = 0;
    CHECK(hungtask_dump_call(&r, 0) == -EINVAL);
    r.flags = 0; r.reserved[1] = 1;
    CHECK(hungtask_dump_call(&r, 0) == -EINVAL);
    r.reserved[1] = 0; r.bytes = CIUKI_TASK_DUMP_TEXT_MAX + 1;
    CHECK(hungtask_dump_call(&r, r.buffer) == -EINVAL);
    r.bytes = 10;
    CHECK(hungtask_dump_call(&r, 0) == -EINVAL);
    ht_storage->busy = true;
    r.bytes = 0;
    CHECK(hungtask_dump_call(&r, 0) == -EBUSY);
    ht_storage->busy = false;
    r.bytes = 16;
    CHECK(hungtask_dump_call(&r, 0xdead0000u) == -EFAULT && user_faults == 1 && !ht_storage->busy);
    munmap(low, CIUKI_TASK_DUMP_TEXT_MAX);
    CHECK(log_long == 0);
}
static void test_large_dump(void)
{
    enum { N = 600 };
    struct task *many = calloc(N, sizeof(*many));
    struct task **list = calloc(N, sizeof(*list));
    CHECK(many && list);
    if (!many || !list) return;
    for (unsigned i = 0; i < N; i++) {
        char name[16]; snprintf(name, sizeof(name), "worker%u", i);
        make_task(&many[i], 1000 + i, name, T_BLOCKED, false);
        block(&many[i], 10, HT_WAIT_MUTEX, 0xc0990000u + i);
        many[i].waiting_on = &storage_mutex;
        list[i] = &many[i];
    }
    link_tasks(list, N);
    thread_count = 0;
    log_reset();
    g_ticks = 400000;
    CHECK(acquire());
    dump_build(MODE_ALL, g_ticks, "test");
    release();
    CHECK(ht_storage->sink.used < HT_DUMP_BYTES && ht_storage->sink.truncated > 0 && ht_storage->tasks == HT_TASKS_MAX);
    const char *end = strstr(ht_storage->text, "[hungtask] dump-end seq=");
    CHECK(end && end[strlen(end) - 1] == '\n' && !strchr(end, '\n')[1]);
    unsigned lines = 0, truncated = 0;
    CHECK(end && sscanf(end, "[hungtask] dump-end seq=%*u lines=%u truncated=%u", &lines, &truncated) == 2);
    CHECK(lines == count(ht_storage->text, "\n") && truncated == ht_storage->sink.truncated);
    CHECK(strstr(ht_storage->text, "tasks=600 "));                    /* the header counts the ones past the table */
    free(many); free(list);
    task_list = 0;
}

int main(void)
{
    CHECK(!hungtask_buffers_reserve());
    test_classification();
    test_episodes();
    test_desktop_model();
    test_budget_and_gates();
    test_sysrq_model();
    test_formats();
    test_session();
    test_dumps();
    test_large_dump();
    if (failures) { fprintf(stderr, "%s", log_text); fprintf(stderr, "hungtask_test: %u failures\n", failures); return 1; }
    printf("hungtask_test: ok\n");
    return 0;
}
