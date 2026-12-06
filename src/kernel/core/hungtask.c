/* fx-hungdump kernel glue: the "hungtask" task (Linux khungtaskd), the
 * desktop liveness check, the task-state dump (Alt+SysRq+T/W, call 99 op
 * TASK_DUMP, and automatically with a report). Decisions and formats:
 * core/hungtask_model.c; overview: ciuki/hungtask.h; records and sources:
 * docs/validation/fx-hungdump.md.
 *
 * Contexts: hungtask_sysrq_key runs in the keyboard decoder with interrupts
 * possibly off (it only sets a request and wakes the task); the frame and
 * input hooks are two stores in the presenting/reading syscall; everything
 * else runs in the task or in the caller of call 99. Snapshots walk the task
 * list without a scheduling point (the kernel is not preemptible: no task
 * can exit or change its wait while the walk runs; interrupts only wake
 * tasks), each task copied with interrupts off; records are written after
 * the walk, from copies, because klog may wait for serial-queue room.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/hungtask.h>
#include <ciuki/boot_buffers.h>
#include <ciuki/kpages.h>
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/task.h>
#include <ciuki/process.h>
#include <ciuki/uaddr.h>
#include <ciuki/abi.h>
#include <ciuki/sync.h>
#pragma weak channel_process_backlog
#pragma weak task_unstarted_report /* core/task_scan.c; reduced host harnesses omit it */
#pragma weak input_pending_age
#pragma weak task_input_reader_task

#define HT_TASKS_MAX 512u
#define HT_EVENTS_MAX 8u
#define HT_REPORT_BYTES 6144u
#define REQ_ALL 1u
#define REQ_BLOCKED 2u

enum ht_mode { MODE_ALL, MODE_BLOCKED };
struct ht_sink { char *buf; size_t cap, used; unsigned lines, truncated; };
struct ht_event_rec { uint32_t id, generation, threshold; uint8_t kind; uint64_t ms; };

static struct ht_storage {
    struct kwait wake;
    volatile uint32_t requests;
    struct ht_sysrq sysrq;
    struct ht_budget budget;
    struct ht_dump_gate gate;
    struct ht_desktop desk;
    uint32_t desk_reader, desk_generation;
    volatile uint64_t last_frame, last_input;
    uint32_t hung, unblocked, sequence, lost_events, busy_refused;
    bool started, busy;
    struct task *worker;
    /* the last dump: text and counts (owned by whoever set busy) */
    char text[HT_DUMP_BYTES];
    struct ht_sink sink;
    unsigned tasks, blocked, dependent;
    char report[HT_REPORT_BYTES];
    struct task *order[HT_TASKS_MAX];
} *ht_storage;
int hungtask_buffers_reserve(void)
{
    if (!ht_storage) ht_storage=kpages_alloc(sizeof(*ht_storage));
    return ht_storage ? 0 : -ENOMEM;
}

/* ---- snapshots ---- */
static void copy_name(char out[16], const char *s)
{
    unsigned i = 0;
    for (; s && s[i] && i < 15; i++) out[i] = s[i];
    out[i] = 0;
}
static struct task *holder_of(const struct task *t, uint8_t *reason)
{
    struct task *h = t->waiting_on ? t->waiting_on->owner : 0;
    if (h) { if (reason) *reason = HT_HOLDER_OWNER; return h; }
    if (t->depends_on) { if (reason) *reason = t->depend_reason; return t->depends_on; }
    return 0;
}
/* The kernel frames of a task that is not running: switch_context saved
 * EDI, ESI, EBX, EBP and its return address at saved_esp; EBP is the frame
 * of schedule(), so the chain starts at the wait primitive. Bounded by the
 * task's own kernel stack (the same walk as core/hangdiag.c's dump). */
static unsigned walk_stack(const struct task *t, uint32_t *out, unsigned max)
{
    if (!t->kstack || t == g_current || t->state == T_RUNNING) return 0;
    uintptr_t lo = (uintptr_t)t->kstack, hi = lo + KSTACK_SIZE, esp = t->saved_esp;
    if (esp < lo || esp + 5 * sizeof(uint32_t) > hi || (esp & 3)) return 0;
    uintptr_t ebp = ((const uint32_t *)esp)[3];
    unsigned n = 0;
    while (n < max && ebp >= lo && ebp + 2 * sizeof(uint32_t) <= hi && !(ebp & 3)) {
        const uint32_t *frame = (const uint32_t *)ebp;
        out[n++] = frame[1];
        if (frame[0] <= ebp) break;
        ebp = frame[0];
    }
    return n;
}
static void view_task(const struct task *t, struct ht_view *v, bool full)
{
    memset(v, 0, sizeof(*v));
    uint32_t f = irq_save();
    v->id = t->id;
    copy_name(v->name, t->name);
    v->state = (uint8_t)t->state;
    v->cls = (uint8_t)t->prio; v->base = t->base_priority; v->effective = t->effective_priority;
    v->user = t->user; v->current = t == g_current;
    if (t->state == T_BLOCKED) {
        v->wait_kind = t->wait_kind; v->wait_note = t->wait_note; v->wait_request = t->wait_request;
        v->wait_site = t->wait_site; v->wait_object = (uint32_t)(uintptr_t)t->wait_object;
        v->wait_peer = t->wait_peer;
        v->deadline = t->wake_tick;
        v->blocked_since = t->blocked_open ? t->blocked_since : 0;
    }
    uint8_t reason = 0;
    const struct task *h = holder_of(t, &reason);
    if (h) { v->holder_id = h->id; copy_name(v->holder_name, h->name); v->holder_reason = reason; }
    if (t->depends_on) {
        v->depend_holder = t->depends_on->id;
        v->depend_object = (uint32_t)(uintptr_t)t->depend_object;
        if (t->ht.dep_holder == v->depend_holder && t->ht.dep_object == v->depend_object)
            v->depend_since = t->ht.dep_since;
    }
    v->seen = ht_track_floor(&t->ht, v->blocked_since);
    v->user_ms = (uint32_t)t->user_ticks; v->kernel_ms = (uint32_t)t->kernel_ticks;
    v->dispatches = t->dispatches;
    v->sys_nr = t->sys_last_nr; v->sys_op = t->sys_last_op; v->sys_tick = t->sys_last_tick;
    v->sys_inside = t->sys_inside;
    v->w32_wait = t->w32_wait_kind; v->w32_deliberate = t->w32_deliberate_wait;
    if (t->req_tick) {
        v->request_valid = true; v->request_peer = t->req_peer; v->request_length = t->req_length;
        v->request_tick = t->req_tick;
        for (unsigned i = 0; i < HT_REQUEST_WORDS; i++) v->request_words[i] = t->req_words[i];
    }
    if (full) v->stack_n = (uint8_t)walk_stack(t, v->stack, HT_STACK_MAX);
    irq_restore(f);
    if (full) {
        const struct proc_thread *th = proc_thread_for(t);
        if (th) { v->tid = th->tid; v->pid = th->process ? th->process->pid : 0; }
    }
}
static struct task *find_task(uint32_t id, uint32_t generation)
{
    for (struct task *t = sched_tasks(); t; t = t->all_next)
        if (t->id == id && t->generation == generation) return t;
    return 0;
}

/* ---- output ---- */
static void sink_line(struct ht_sink *s, const char *line, size_t n)
{
    if (!n) return;
    /* Room is kept for the dump's closing record. */
    if (s->used + n + 1 + HT_LINE_MAX + 2 > s->cap) { s->truncated++; return; }
    memcpy(s->buf + s->used, line, n);
    s->used += n;
    s->buf[s->used++] = '\n';
    s->buf[s->used] = 0;
    s->lines++;
}
static void sink_close(struct ht_sink *s, const char *line, size_t n)
{
    if (!n || s->used + n + 2 > s->cap) return;
    memcpy(s->buf + s->used, line, n);
    s->used += n;
    s->buf[s->used++] = '\n';
    s->buf[s->used] = 0;
    s->lines++;
}
/* Each line is its own klog record (serial, boot log, network log). The
 * text is the caller's own buffer; klog may sleep for serial room. */
static void emit_text(char *text, size_t used)
{
    size_t at = 0;
    while (at < used) {
        size_t end = at;
        while (end < used && text[end] != '\n') end++;
        char saved = text[end];
        text[end] = 0;
        if (end > at) klog("%s", text + at);
        text[end] = saved;
        at = end + 1;
    }
}
static void task_lines(struct ht_sink *s, const struct ht_view *v, uint64_t now, char *line)
{
    sink_line(s, line, ht_format_task(line, HT_LINE_MAX + 1, v, now));
    sink_line(s, line, ht_format_wait(line, HT_LINE_MAX + 1, v, now));
    if (v->request_valid && (v->wait_note || ht_dependent(v)))
        sink_line(s, line, ht_format_request(line, HT_LINE_MAX + 1, v, now));
}

static bool acquire(void)
{
    uint32_t f = irq_save();
    bool ok = !ht_storage->busy;
    if (ok) ht_storage->busy = true;
    irq_restore(f);
    return ok;
}
static void release(void)
{
    uint32_t f = irq_save();
    ht_storage->busy = false;
    irq_restore(f);
}

/* The whole dump into ht_storage->text (Linux show_state_filter: every task, or the
 * blocked ones only). Holding busy; no scheduling point. */
static void dump_build(enum ht_mode mode, uint64_t now, const char *reason)
{
    static struct ht_view v;
    static char line[HT_LINE_MAX + 1];
    struct ht_sink *s = &ht_storage->sink;
    *s = (struct ht_sink){ ht_storage->text, sizeof(ht_storage->text), 0, 0, 0 };
    ht_storage->text[0] = 0;
    unsigned n = 0, more = 0;
    for (struct task *t = sched_tasks(); t; t = t->all_next) {
        if (t->prio == P_IDLE) continue;
        if (n < HT_TASKS_MAX) ht_storage->order[n++] = t; else more++;
    }
    ht_storage->tasks = ht_storage->blocked = ht_storage->dependent = 0;
    for (unsigned i = n; i-- > 0;) {
        view_task(ht_storage->order[i], &v, false);
        ht_storage->tasks++;
        if (v.state == T_BLOCKED) ht_storage->blocked++;
        if (ht_dependent(&v)) ht_storage->dependent++;
    }
    uint32_t seq = ++ht_storage->sequence;
    size_t k = (size_t)ksnprintf(line, sizeof(line),
        "[hungtask] dump reason=%s seq=%u tasks=%u blocked=%u dependent=%u now_ms=%llu hung=%u stalls=%u",
        reason, seq, ht_storage->tasks + more, ht_storage->blocked, ht_storage->dependent, (unsigned long long)now, ht_storage->hung, ht_storage->desk.episodes);
    sink_line(s, line, k < sizeof(line) ? k : sizeof(line) - 1);
    /* Oldest first (the list holds the newest task first). */
    for (unsigned i = n; i-- > 0;) {
        view_task(ht_storage->order[i], &v, true);
        if (mode == MODE_BLOCKED && !ht_dependent(&v)) continue;
        task_lines(s, &v, now, line);
    }
    s->truncated += more;
    k = (size_t)ksnprintf(line, sizeof(line), "[hungtask] dump-end seq=%u lines=%u truncated=%u",
                          seq, s->lines + 1, s->truncated);
    sink_close(s, line, k < sizeof(line) ? k : sizeof(line) - 1);
}
static void auto_dump(uint64_t now, const char *reason)
{
    if (!ht_dump_auto_ok(&ht_storage->gate, now)) return;
    if (!acquire()) { ht_storage->busy_refused++; return; }
    dump_build(MODE_ALL, now, reason);
    emit_text(ht_storage->text, ht_storage->sink.used);
    release();
}

/* ---- reports ---- */
/* The hung task, then each holder it waits for (Linux v6.16
 * debug_show_blocker: "blocked on a mutex likely owned by task %s:%d" and
 * that task's state), formatted from copies before anything is written. */
static void report_hung(const struct ht_event_rec *e, uint64_t now)
{
    static struct ht_view v;
    static char line[HT_LINE_MAX + 1];
    struct task *t = find_task(e->id, e->generation);
    if (!t) return;
    struct ht_sink s = { ht_storage->report, sizeof(ht_storage->report), 0, 0, 0 };
    ht_storage->report[0] = 0;
    view_task(t, &v, true);
    char chain[HT_CHAIN_MAX * 24 + 8];
    size_t at = 0;
    chain[0] = 0;
    const struct task *chain_tasks[HT_CHAIN_MAX];
    unsigned links = 0;
    for (const struct task *h = holder_of(t, 0); h && links < HT_CHAIN_MAX; h = holder_of(h, 0)) {
        bool seen = h == t;
        for (unsigned i = 0; i < links; i++) seen |= chain_tasks[i] == h;
        int r = ksnprintf(chain + at, sizeof(chain) - at, "%s%s#%u%s", links ? ">" : "", h->name, h->id,
                          seen ? "(cycle)" : "");
        if (r > 0) at += (size_t)r < sizeof(chain) - at ? (size_t)r : sizeof(chain) - at - 1;
        if (seen) break;
        chain_tasks[links++] = h;
    }
    size_t k = (size_t)ksnprintf(line, sizeof(line),
        "[hungtask] blocked task=%s#%u pid=%u tid=%u for_ms=%llu threshold_ms=%u chain=%s report=%u",
        v.name, v.id, v.pid, v.tid, (unsigned long long)e->ms, e->threshold, links ? chain : "none", ht_storage->hung);
    sink_line(&s, line, k < sizeof(line) ? k : sizeof(line) - 1);
    task_lines(&s, &v, now, line);
    for (unsigned i = 0; i < links; i++) {
        view_task(chain_tasks[i], &v, true);
        task_lines(&s, &v, now, line);
    }
    emit_text(ht_storage->report, s.used);
}
static void report_unblocked(const struct ht_event_rec *e)
{
    struct task *t = find_task(e->id, e->generation);
    char name[16];
    copy_name(name, t ? t->name : "gone");
    klog("[hungtask] unblocked task=%s#%u after_ms=%llu", name, e->id, (unsigned long long)e->ms);
}
static void report_suppressed(void)
{
    if (!ht_storage->budget.suppressed && !ht_storage->lost_events) return;
    klog("[hungtask] suppressed reports=%u lost=%u dumps_refused=%u busy=%u", ht_storage->budget.suppressed,
         ht_storage->lost_events, ht_storage->gate.refused, ht_storage->busy_refused);
    ht_storage->budget.suppressed = 0; ht_storage->lost_events = 0;
}

/* The desktop's liveness from the kernel side (ht_desktop_check). */
static void desktop_scan(uint64_t now)
{
    static struct ht_view v;
    static char line[HT_LINE_MAX + 1];
    struct task *reader = task_input_reader_task ? task_input_reader_task() : 0;
    if (!reader) return;
    const struct proc_thread *th = proc_thread_for(reader);
    const struct process *p = th ? th->process : 0;
    struct ht_desktop_sample s = { .now = now, .last_frame = ht_storage->last_frame, .last_input = ht_storage->last_input };
    s.input_pending = input_pending_age ? input_pending_age(now, &s.input_age) : 0;
    s.backlog = channel_process_backlog && p ? channel_process_backlog(p, now, &s.backlog_age) : 0;
    uint64_t progress = s.last_frame > s.last_input ? s.last_frame : s.last_input;
    enum ht_desk_event e = ht_desktop_check(&ht_storage->desk, &s, HT_DESKTOP_MS);
    if (e == HT_DESK_RECOVERED) {
        klog("[hungtask] desktop-recovered after_ms=%llu episode=%u",
             (unsigned long long)(progress > ht_storage->desk.since ? progress - ht_storage->desk.since : 0), ht_storage->desk.episodes);
        return;
    }
    if (e != HT_DESK_STALL || !ht_budget_take(&ht_storage->budget, now)) return;
    report_suppressed();
    struct ht_sink out = { ht_storage->report, sizeof(ht_storage->report), 0, 0, 0 };
    ht_storage->report[0] = 0;
    view_task(reader, &v, true);
    size_t k = (size_t)ksnprintf(line, sizeof(line),
        "[hungtask] desktop-stall pid=%u reader=%s#%u frame_age_ms=%lld read_age_ms=%lld input_pending=%u input_wait_ms=%llu backlog=%u backlog_wait_ms=%llu episode=%u",
        p ? p->pid : 0, v.name, v.id,
        s.last_frame ? (long long)(now - s.last_frame) : -1LL,
        s.last_input ? (long long)(now - s.last_input) : -1LL,
        s.input_pending, (unsigned long long)s.input_age, s.backlog, (unsigned long long)s.backlog_age, ht_storage->desk.episodes);
    sink_line(&out, line, k < sizeof(line) ? k : sizeof(line) - 1);
    task_lines(&out, &v, now, line);
    emit_text(ht_storage->report, out.used);
    auto_dump(now, "desktop");
}

/* One pass (Linux check_hung_uninterruptible_tasks); events are collected
 * during the walk and reported after it. */
static void scan(uint64_t now)
{
    static struct ht_view v;
    struct ht_event_rec ev[HT_EVENTS_MAX];
    unsigned n = 0;
    for (struct task *t = sched_tasks(); t; t = t->all_next) {
        if (t->prio == P_IDLE || t == g_current) continue;
        view_task(t, &v, false);
        uint64_t ms = 0;
        uint32_t threshold = ht_threshold_ms(t->name);
        enum ht_event e = ht_check(&t->ht, &v, now, threshold, &ms);
        if (e == HT_NONE) continue;
        if (n == HT_EVENTS_MAX) {
            if (e == HT_HUNG) t->ht.reported = false;   /* reported at a later scan */
            else ht_storage->lost_events++;
            continue;
        }
        ev[n++] = (struct ht_event_rec){ t->id, t->generation, threshold, (uint8_t)e, ms };
    }
    bool dump = false;
    for (unsigned i = 0; i < n; i++) {
        if (ev[i].kind == HT_UNBLOCKED) { report_unblocked(&ev[i]); continue; }
        if (!ht_budget_take(&ht_storage->budget, now)) continue;
        report_suppressed();
        ht_storage->hung++;
        report_hung(&ev[i], now);
        dump = true;
    }
    if (dump) auto_dump(now, "hung");
    desktop_scan(now);
    if (task_unstarted_report) task_unstarted_report(now); /* fx-kstart */
}

static void sysrq_dump(uint32_t request)
{
    uint64_t now = g_ticks;
    bool all = request & REQ_ALL;
    klog("[hungtask] sysrq key=%c action=%s", all ? 't' : 'w', all ? "show-task-states" : "show-blocked-tasks");
    if (!ht_dump_log_ok(&ht_storage->gate, now)) { klog("[hungtask] dump refused reason=rate"); return; }
    if (!acquire()) { ht_storage->busy_refused++; klog("[hungtask] dump refused reason=busy"); return; }
    dump_build(all ? MODE_ALL : MODE_BLOCKED, now, all ? "sysrq-t" : "sysrq-w");
    emit_text(ht_storage->text, ht_storage->sink.used);
    release();
}

static bool requested(void *arg) { (void)arg; return ht_storage->requests != 0; }
static void worker(void *arg)
{
    (void)arg;
    uint64_t next = g_ticks + HT_SCAN_MS;
    for (;;) {
        if (!ht_storage->requests && !deadline_passed(next)) kwait_wait_until(&ht_storage->wake, requested, 0, next);
        uint32_t f = irq_save();
        uint32_t request = ht_storage->requests;
        ht_storage->requests = 0;
        irq_restore(f);
        if (request & REQ_ALL) sysrq_dump(REQ_ALL);
        else if (request & REQ_BLOCKED) sysrq_dump(REQ_BLOCKED);
        if (deadline_passed(next)) {
            scan(g_ticks);
            next = g_ticks + HT_SCAN_MS;
        }
    }
}

/* ---- entry points ---- */
void hungtask_start(void)
{
    if (!ht_storage || ht_storage->started) return;
    kwait_init(&ht_storage->wake);
    ht_storage->worker = task_create_kernel("hungtask", worker, 0, P_DEVICE);
    if (!ht_storage->worker) { klog("[hungtask] start failed error=nomem"); return; }
    ht_storage->started = true;
    task_start(ht_storage->worker);
    klog("[hungtask] armed scan_ms=%u critical_ms=%u default_ms=%u desktop_ms=%u sysrq=alt+sysrq+t/w",
         HT_SCAN_MS, HT_CRITICAL_MS, HT_DEFAULT_MS, HT_DESKTOP_MS);
}
void hungtask_desktop_frame(void) { if (ht_storage) ht_storage->last_frame = g_ticks; }
void hungtask_desktop_input(void) { if (ht_storage) ht_storage->last_input = g_ticks; }
bool hungtask_sysrq_key(uint16_t code, int32_t value)
{
    if (!ht_storage) return false;
    uint32_t f = irq_save();
    enum ht_sysrq_action a = ht_sysrq_key(&ht_storage->sysrq, code, value);
    if (a == HT_SYSRQ_DUMP_ALL || a == HT_SYSRQ_DUMP_BLOCKED) {
        ht_storage->requests |= a == HT_SYSRQ_DUMP_ALL ? REQ_ALL : REQ_BLOCKED;
        if (ht_storage->started) kwait_wake_irq(&ht_storage->wake, false);
    }
    irq_restore(f);
    return a != HT_SYSRQ_PASS;
}
int hungtask_dump_call(struct ciuki_task_dump *r, uint32_t user_buffer)
{
    if (!ht_storage) return -ENOMEM;
    if (!ht_storage->started) return -ENOSYS;
    if ((r->flags & ~(CIUKI_TASK_DUMP_BLOCKED | CIUKI_TASK_DUMP_LOG)) || r->reserved[0] || r->reserved[1] ||
        r->bytes > CIUKI_TASK_DUMP_TEXT_MAX || (r->bytes && !user_buffer)) return -EINVAL;
    if (!acquire()) { ht_storage->busy_refused++; return -EBUSY; }
    uint64_t now = g_ticks;
    bool blocked = r->flags & CIUKI_TASK_DUMP_BLOCKED;
    dump_build(blocked ? MODE_BLOCKED : MODE_ALL, now, blocked ? "remote-w" : "remote-t");
    uint32_t used = (uint32_t)ht_storage->sink.used;
    uint32_t copy = r->bytes > used ? used + 1 : r->bytes;   /* with the NUL when it fits */
    int e = copy ? copy_to_user(user_buffer, ht_storage->text, copy) : 0;
    r->bytes = copy > used ? used : copy;
    r->total = used;
    r->tasks = ht_storage->tasks; r->blocked = ht_storage->dependent;
    r->hung = ht_storage->hung; r->stalls = ht_storage->desk.episodes;
    if (ht_storage->sink.truncated || r->bytes < used) r->flags |= CIUKI_TASK_DUMP_TRUNCATED;
    if (!e && (r->flags & CIUKI_TASK_DUMP_LOG) && ht_dump_log_ok(&ht_storage->gate, now)) {
        emit_text(ht_storage->text, ht_storage->sink.used);
        r->flags |= CIUKI_TASK_DUMP_LOGGED;
    }
    release();
    return e;
}
