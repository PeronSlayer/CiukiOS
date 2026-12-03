/* fx-w32wake: which sleeper each kernel event makes runnable, on the
 * production channel, service, wait and message code.
 *
 * The scheduler of this harness is synchronous, so the wait queues of
 * core/sync.c are modelled: a production call that blocks (kwait_wait_until)
 * is parked with the queue, predicate and argument it passed, and the calls
 * of the other threads run while it sleeps (nested in its hook). Every
 * kwait_wake_all/kwait_wake_ready of the kernel is then applied to the
 * parked sleepers exactly as sync.c wait_wake does: wake_all makes each
 * sleeper of the queue runnable whatever its predicate says (a wake with a
 * false predicate is a context switch for nothing: `spurious`), wake_ready
 * evaluates the predicate in the waker's context and makes the sleeper
 * runnable only when it holds.
 *
 * A woken thread would return from its call and wait again. A parked call
 * cannot return while the calls nested in it run, so the test does that
 * thread's next steps on its behalf (reads the message, takes the latch)
 * and re-arms the parked wait: an enrolled wait block gets its PENDING
 * result back (a new enrolment of the same wait), the ExitProcess wait its
 * new generation. The service wait's predicate reads only link state.
 *
 * W32WAKE_BASELINE builds this file against the kernel before fx-w32wake
 * (the storm measurement only): the service wait then sleeps on w32_changed.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifdef W32WAKE_BASELINE
#define WK_SERVICE_QUEUE (&w32_changed)
#else
#define WK_SERVICE_QUEUE (&service_waits)
#endif
enum wk_class { WK_SERVER, WK_USER, WK_IDLE, WK_OBJECT, WK_SESSION, WK_SEND, WK_RECONNECT, WK_EXIT, WK_HARD, WK_CLASSES };
static const char *const wk_names[WK_CLASSES] = { "service-wait", "user-wait", "idle-user-wait", "object-wait",
    "session-wait", "send-reply-wait", "reconnect-wait", "exit-wait", "hard-error-wait" };
struct wk_sleeper {
    struct kwait *queue;
    bool (*cond)(void *);
    void *arg;
    bool parked, released;
    unsigned runnable, spurious, evaluated;         /* since wk_reset */
    /* The storm's totals: [0] caused by other events, [1] by channel sends. */
    unsigned long total_runnable[2], total_spurious[2], total_evaluated[2];
};
static struct wk_sleeper wk[WK_CLASSES];
/* Calls of the kernel's wake primitives on the three Win32 queues. A general
 * pass (w32_changed_wake: every enrolled wait evaluated, every status page
 * rewritten) wakes w32_changed exactly once, before and after fx-w32wake. */
static unsigned wk_general, wk_object_calls, wk_service_calls;
static unsigned long wk_total_general[2], wk_total_object_calls[2], wk_total_service_calls[2];
static unsigned wk_sending;                         /* 1 inside a channel send of the storm */
static void wk_wake(struct kwait *q, bool conditional)
{
    if (q == &w32_changed) { wk_general++; wk_total_general[wk_sending]++; }
    if (q == &object_waits) { wk_object_calls++; wk_total_object_calls[wk_sending]++; }
    if (q == WK_SERVICE_QUEUE && q != &w32_changed) { wk_service_calls++; wk_total_service_calls[wk_sending]++; }
    for (unsigned i = 0; i < WK_CLASSES; i++) {
        struct wk_sleeper *s = &wk[i];
        if (!s->parked || s->queue != q) continue;
        bool ready = s->cond(s->arg);
        if (conditional) {
            s->evaluated++; s->total_evaluated[wk_sending]++;
            if (!ready) continue;
        }
        s->runnable++; s->total_runnable[wk_sending]++;
        if (!ready) { s->spurious++; s->total_spurious[wk_sending]++; }
    }
}
static void wk_reset(void)
{
    for (unsigned i = 0; i < WK_CLASSES; i++) wk[i].runnable = wk[i].spurious = wk[i].evaluated = 0;
    wk_general = wk_object_calls = wk_service_calls = 0;
}
#ifndef W32WAKE_BASELINE
#define WK(c) (1u << (c))
/* Exactly the sleepers of `mask` became runnable, each with its predicate
 * true; nobody else was touched. */
static void wk_expect(const char *event, unsigned mask)
{
    for (unsigned i = 0; i < WK_CLASSES; i++) {
        if (!wk[i].parked) continue;
        bool want = (mask >> i) & 1u;
        if (wk[i].spurious || (want ? !wk[i].runnable : wk[i].runnable != 0)) {
            printf("fx-w32wake FAIL %s: %s runnable=%u spurious=%u evaluated=%u expected=%s\n", event, wk_names[i],
                wk[i].runnable, wk[i].spurious, wk[i].evaluated, want ? "woken" : "asleep");
            CHECK(false);
        }
    }
    checks++;
}
/* No Win32 code ran at all: no queue was woken and no predicate evaluated. */
static void wk_expect_silence(const char *event)
{
    wk_expect(event, 0);
    unsigned evaluated = 0;
    for (unsigned i = 0; i < WK_CLASSES; i++) evaluated += wk[i].evaluated;
    if (wk_general || wk_object_calls || wk_service_calls || evaluated) {
        printf("fx-w32wake FAIL %s: general=%u object-queue=%u service-queue=%u predicates=%u expected none\n", event,
            wk_general, wk_object_calls, wk_service_calls, evaluated);
        CHECK(false);
    }
}
#endif

/* ---- the cast ---- */
static struct process *wk_desktop, *wk_server, *wk_a, *wk_b, *wk_c, *wk_e, *wk_g, *wk_r, *wk_n;
static struct proc_thread *wk_dt, *wk_st;          /* desktop, w32srv */
static struct proc_thread *wk_at, *wk_a2, *wk_a3;  /* program A: UI thread, a thread in SendMessage, a worker */
static struct proc_thread *wk_bt, *wk_b2, *wk_b3, *wk_b4; /* program B: object wait, session wait, a worker, an idle UI thread */
static struct proc_thread *wk_ct, *wk_cw;          /* program C: ExitProcess and its other thread */
static struct proc_thread *wk_et, *wk_gt;          /* program E: hard error; program G: exits */
static struct proc_thread *wk_rt, *wk_nt;          /* native: waits for the desktop; an ordinary desktop client */
static uint32_t wk_a_desk, wk_a_desk_srv, wk_a_reg, wk_a_reg_srv, wk_b_desk, wk_b_desk_srv, wk_b_reg, wk_b_reg_srv;
static int32_t wk_native[2];                       /* N's end, the desktop's end of an ordinary channel */
static uint32_t wk_event, wk_process_handle;

static struct task *wk_enter(struct proc_thread *t, unsigned *state)
{
    struct task *saved = g_current;
    g_current = t->task; *state = g_current->state; g_current->state = T_RUNNING;
    return saved;
}
static void wk_leave(struct proc_thread *t, struct task *saved, unsigned state)
{
    t->task->state = state; g_current = saved;
}
static uint32_t wk_buffer(struct proc_thread *t)
{
    return (t->process->personality == PROC_WIN32 ? t->teb : t->tls) + 512;
}
static void wk_send_flags(struct proc_thread *from, uint32_t fd, uint32_t flags)
{
    struct ciuki_message m = { .length = 4, .data = { 1, 2, 3, 4 } };
    unsigned state; struct task *saved = wk_enter(from, &state);
    CHECK(!ua_write(from->process->memory, wk_buffer(from), &m, sizeof(m)));
    CHECK(!channel_send(from->process, (int32_t)fd, wk_buffer(from), DONTWAIT | flags));
    wk_leave(from, saved, state);
}
static void wk_send(struct proc_thread *from, uint32_t fd) { wk_send_flags(from, fd, 0); }
static int wk_recv(struct proc_thread *by, uint32_t fd)
{
    unsigned state; struct task *saved = wk_enter(by, &state);
    int r = channel_recv(by->process, (int32_t)fd, wk_buffer(by), DONTWAIT);
    /* The syscall exit of a Win32 thread's read (fx-q3msg status page). */
    if (by->process->personality == PROC_WIN32) w32_native_call_end(CIUKI_SYS_CHANNEL_RECV, w32_now(), g_current->blocked_ticks);
    wk_leave(by, saved, state);
    return r;
}
static struct ciuki_w32_service_args wk_service(struct proc_thread *t, uint32_t action, uint32_t service, uint32_t pid,
                                                uint32_t endpoint)
{
    struct ciuki_w32_service_args a = { .action = action, .service = service, .pid = pid, .endpoint = endpoint };
    unsigned state; struct task *saved = wk_enter(t, &state);
    CHECK(!w32_service_call(t, &a));
    wk_leave(t, saved, state);
    return a;
}
static struct ciuki_w32_message_args wk_message(struct proc_thread *t, struct ciuki_w32_message_args a)
{
    unsigned state; struct task *saved = wk_enter(t, &state);
    CHECK(!w32_message_call(t, &a));
    wk_leave(t, saved, state);
    return a;
}
static uint32_t wk_object(struct proc_thread *t, uint32_t action, uint32_t handle)
{
    struct ciuki_w32_object_args a = { .action = action, .handle = handle };
    unsigned state; struct task *saved = wk_enter(t, &state);
    CHECK(!w32_object_call(t, &a));
    wk_leave(t, saved, state);
    return a.error;
}
/* Both ends of the client's link to `service`, accepted by its server. */
static void wk_link(struct proc_thread *client, uint32_t service, struct proc_thread *server, uint32_t *client_fd,
                    uint32_t *server_fd)
{
    struct ciuki_w32_service_args a = wk_service(client, W32_SVC_CONNECT, service, 0, 0);
    CHECK(!a.error && a.result);
    if (client_fd) *client_fd = a.endpoint;
    for (;;) {
        a = wk_service(server, W32_SVC_ACCEPT, service, 0, 0);
        CHECK(!a.error && a.result);
        if (a.pid == client->process->pid) break;
    }
    if (server_fd) *server_fd = a.endpoint;
}
static struct proc_thread *wk_thread(struct proc_thread *first)
{
    struct ciuki_w32_thread th = { .entry = 0x401000, .trampoline = 0x401000 };
    unsigned state; struct task *saved = wk_enter(first, &state);
    CHECK(!create_thread(first, &th) && th.tid);
    wk_leave(first, saved, state);
    struct proc_thread *t = proc_thread_find(first->process, th.tid);
    CHECK(t && t->w32);
    return t;
}
/* A Win32 program whose links to the desktop and to w32srv are accepted. */
static struct proc_thread *wk_program(struct process **out, uint32_t fds[4])
{
    struct proc_thread *t = object_process(proc_supervisor(), out);
    CHECK(ua_range((*out)->memory, 0x401000, 1, PROT_READ | PROT_EXEC));
    uint32_t unused[4];
    if (!fds) fds = unused;
    wk_link(t, W32_SERVICE_DESKTOP, wk_dt, &fds[0], &fds[1]);
    wk_link(t, W32_SERVICE_W32SRV, wk_st, &fds[2], &fds[3]);
    return t;
}
static void wk_setup(void)
{
    proc_init();
    memset(wk, 0, sizeof(wk));
    wk_dt = make_process(proc_supervisor(), &wk_desktop);
    wk_st = make_process(wk_desktop, &wk_server);
    w32_service_delegate(proc_supervisor(), wk_desktop, "/Programs/desktop");
    fake_desktop_pid = wk_desktop->pid;
    w32_service_delegate(wk_desktop, wk_server, "/System/Win32/w32srv");
    CHECK(wk_desktop->w32 && wk_server->w32);
    struct ciuki_w32_service_args a = wk_service(wk_st, W32_SVC_REGISTER, W32_SERVICE_W32SRV, 0, 0);
    CHECK(!a.error && a.result);
    a = wk_service(wk_dt, W32_SVC_REGISTER, W32_SERVICE_DESKTOP, 0, 0);
    CHECK(!a.error && a.result);
    uint32_t fds[4];
    wk_at = wk_program(&wk_a, fds);
    wk_a_desk = fds[0]; wk_a_desk_srv = fds[1]; wk_a_reg = fds[2]; wk_a_reg_srv = fds[3];
    wk_a2 = wk_thread(wk_at); wk_a3 = wk_thread(wk_at);
    wk_bt = wk_program(&wk_b, fds);
    wk_b_desk = fds[0]; wk_b_desk_srv = fds[1]; wk_b_reg = fds[2]; wk_b_reg_srv = fds[3];
    wk_b2 = wk_thread(wk_bt); wk_b3 = wk_thread(wk_bt); wk_b4 = wk_thread(wk_bt);
    wk_ct = wk_program(&wk_c, 0); wk_cw = wk_thread(wk_ct);
    wk_et = wk_program(&wk_e, 0);
    wk_gt = wk_program(&wk_g, 0);
    wk_rt = make_process(wk_desktop, &wk_r);
    wk_nt = make_process(wk_desktop, &wk_n);
    /* An ordinary channel between a native program and the desktop: no
     * Win32 waiter reads either end. */
    CHECK(!channel_connect(wk_n, wk_desktop, wk_native));
    /* Program B waits for its own event and for program G to exit. */
    wk_event = object_create(wk_b3, W32_OBJ_EVENT, 0, 0);
    CHECK(!w32_handle_install(wk_b, wk_g->w32->identity, 0x1f0fff, false, &wk_process_handle));
    uint32_t handles[2] = { wk_event, wk_process_handle };
    CHECK(!ua_write(wk_b->memory, wk_bt->teb + 128, handles, sizeof(handles)));
}
static void wk_teardown(void)
{
    on_kwait_block = 0; on_kwait_wake = 0;
    g_current = &controller;
    struct process *all[] = { wk_n, wk_r, wk_g, wk_e, wk_c, wk_b, wk_a, wk_server, wk_desktop };
    for (unsigned i = 0; i < ARRAY_SIZE(all); i++)
        if (all[i]) { proc_discard(all[i]); all[i] = 0; }
    wk_n = wk_r = wk_g = wk_e = wk_c = wk_b = wk_a = wk_server = wk_desktop = 0;
    fake_desktop_pid = 0;
    CHECK(!links && !w32_accounts.endpoints);
}

/* ---- parking: each production wait is issued inside the previous one ---- */
static const enum wk_class *wk_order;
static unsigned wk_count, wk_depth;
static void (*wk_body)(void);
static void wk_issue(enum wk_class c);
static void wk_block(struct kwait *q, bool (*p)(void *), void *arg, uint64_t deadline)
{
    (void)deadline;
    CHECK(wk_depth < wk_count);
    enum wk_class c = wk_order[wk_depth];
    /* A wait that blocks again after its hook returned was left unsatisfied. */
    CHECK(!wk[c].parked && !wk[c].released);
    wk[c] = (struct wk_sleeper) { .queue = q, .cond = p, .arg = arg, .parked = true };
    struct task *self = g_current;
    self->state = T_BLOCKED;
    wk_depth++;
    if (wk_depth < wk_count) wk_issue(wk_order[wk_depth]);
    else { g_current = &controller; controller.state = T_RUNNING; wk_body(); }
    wk_depth--;
    wk[c].parked = false; wk[c].released = true;
    g_current = self; self->state = T_RUNNING;
}
static struct w32_wait *wk_wait_block(enum wk_class c) { return wk[c].arg; }
static uint32_t wk_wait_results[WK_CLASSES];
static void wk_issue_wait(enum wk_class c, struct proc_thread *t, struct ciuki_w32_wait_args a)
{
    g_current = t->task; g_current->state = T_RUNNING;
    CHECK(!w32_wait_call(t, &a) && !a.error);
    wk_wait_results[c] = a.result;
}
static void wk_issue(enum wk_class c)
{
    switch (c) {
    case WK_SERVER: {       /* w32srv's idle wait (apps/w32srv/main.c wait_work) */
        struct ciuki_w32_service_args a = { .action = W32_SVC_WAIT, .service = W32_SERVICE_W32SRV, .pid = W32_INFINITE };
        g_current = wk_st->task; g_current->state = T_RUNNING;
        CHECK(!w32_service_call(wk_st, &a) && !a.error);
        break; }
    case WK_USER:           /* USER's GetMessage / MsgWaitForMultipleObjects / WaitMessage */
        wk_issue_wait(c, wk_at, (struct ciuki_w32_wait_args) { .reserved = W32_WAIT_SERVICES, .wake_mask = W32_QS_ALL,
            .timeout = W32_INFINITE });
        break;
    case WK_IDLE:           /* another program's UI thread, idle in GetMessage */
        wk_issue_wait(c, wk_b4, (struct ciuki_w32_wait_args) { .reserved = W32_WAIT_SERVICES, .wake_mask = W32_QS_ALL,
            .timeout = W32_INFINITE });
        break;
    case WK_OBJECT:         /* WaitForMultipleObjects(event, process) */
        wk_issue_wait(c, wk_bt, (struct ciuki_w32_wait_args) { .handles = wk_bt->teb + 128, .count = 2,
            .timeout = W32_INFINITE });
        break;
    case WK_SESSION:        /* a console program's wait for the session latch */
        wk_issue_wait(c, wk_b2, (struct ciuki_w32_wait_args) { .reserved = W32_WAIT_SESSION, .timeout = W32_INFINITE });
        break;
    case WK_SEND: {         /* SendMessage to another thread: the reply wait */
        struct ciuki_w32_message_args m = { .action = W32_MSG_SEND, .tid = wk_bt->tid, .message = { .message = 0x400 } };
        g_current = wk_a2->task; g_current->state = T_RUNNING;
        CHECK(!w32_message_call(wk_a2, &m) && !m.error && m.result == 77);
        break; }
    case WK_RECONNECT: {    /* a native client waits for the desktop to register */
        struct ciuki_w32_service_args a = { .action = W32_SVC_RECONNECT, .service = W32_SERVICE_DESKTOP, .pid = W32_INFINITE };
        wk_desktop->w32->desktop_ready = false;
        g_current = wk_rt->task; g_current->state = T_RUNNING;
        CHECK(!w32_service_call(wk_rt, &a) && !a.error && a.result);
        break; }
    case WK_EXIT: {         /* ExitProcess step 1: the other threads leave */
        struct ciuki_w32_system_args a = { .action = W32_S_EXIT_THREADS, .value = 7 };
        wk_cw->task->state = T_BLOCKED;
        g_current = wk_ct->task; g_current->state = T_RUNNING;
        CHECK(!w32_system_call(wk_ct, &a) && !a.error && a.result == 1);
        break; }
    case WK_HARD:           /* "insert the disk": the faulting thread waits for the desktop's answer */
        g_current = wk_et->task; g_current->state = T_RUNNING;
        CHECK(w32_hard_error(wk_et, W32_HARD_ERROR_NO_DISK, 3, 0x12345678, true, "DISK") == W32_HARD_ERROR_RETRY);
        break;
    default: CHECK(false);
    }
}
static void wk_run(const enum wk_class *order, unsigned count, void (*body)(void))
{
    wk_order = order; wk_count = count; wk_depth = 0; wk_body = body;
    for (unsigned i = 0; i < WK_CLASSES; i++) wk[i].parked = wk[i].released = false;
    on_kwait_block = wk_block; on_kwait_wake = wk_wake;
    struct task *saved = g_current;
    wk_issue(order[0]);
    g_current = saved;
    on_kwait_block = 0; on_kwait_wake = 0;
}
/* The woken threads waited again: a fresh enrolment of each wait block, a
 * new generation for the ExitProcess wait. Whatever ended a wait must have
 * been taken first: nothing is ready after the re-arm. */
static void wk_rearm(void)
{
    static const enum wk_class enrolled[] = { WK_USER, WK_IDLE, WK_OBJECT, WK_SESSION };
    for (unsigned i = 0; i < ARRAY_SIZE(enrolled); i++)
        if (wk[enrolled[i]].parked) wk_wait_block(enrolled[i])->result = W32_WAIT_PENDING;
    if (wk[WK_EXIT].parked) ((struct exit_wait *)wk[WK_EXIT].arg)->generation = w32_changed_generation();
    void (*hook)(struct kwait *, bool) = on_kwait_wake;
    on_kwait_wake = 0;
    w32_wait_pump();
    on_kwait_wake = hook;
    for (unsigned i = 0; i < WK_CLASSES; i++)
        if (wk[i].parked && wk[i].cond(wk[i].arg)) {
            printf("fx-w32wake FAIL re-arm: %s is still ready\n", wk_names[i]);
            CHECK(false);
        }
    wk_reset();
}
#ifndef W32WAKE_BASELINE
static uint32_t wk_status_flags(struct process *p)
{
    CHECK(p->w32 && p->w32->status_frame);
    return ((volatile struct ciuki_w32_queue_status *)P2V(p->w32->status_frame))->flags;
}
static void wk_take_session(struct proc_thread *t)
{
    struct ciuki_w32_service_args a = wk_service(t, W32_SVC_SESSION, W32_SERVICE_W32SRV, 0, 0);
    CHECK(!a.error);
}
/* The desktop reads the pending hard-error record and answers Retry. */
static void wk_answer_hard_error(void)
{
    struct ciuki_w32_fault f = { 0 };
    for (unsigned i = 0; i < w32_fault_count && !f.kind; i++)
        if (w32_fault_queue[(w32_fault_head + i) % 16].kind == W32_REPORT_HARD_ERROR)
            f = w32_fault_queue[(w32_fault_head + i) % 16];
    CHECK(f.kind == W32_REPORT_HARD_ERROR);
    hard_error_unqueue(f.eip);
    struct ciuki_w32_report_args a = { .action = W32_REPORT_ANSWER, .code = f.eip, .base = W32_HARD_ERROR_RETRY };
    unsigned state; struct task *saved = wk_enter(wk_dt, &state);
    CHECK(!w32_report_call(wk_dt, &a) && a.result == 1);
    wk_leave(wk_dt, saved, state);
}
/* The admitted victim of ExitProcess reaches its user return and leaves. */
static void wk_victim_leaves(void)
{
    struct task *saved = g_current;
    CHECK(wk_cw->w32 && wk_cw->w32->terminate_requested && !wk_cw->stopped);
    g_current = wk_cw->task; wk_cw->task->state = T_RUNNING;
    struct trap_frame tf = { .cs = 0x1b, .eip = 0x401000 };
    expect_exit = true;
    if (!setjmp(exited)) { w32_user_return(wk_cw, &tf); CHECK(false); }
    expect_exit = false;
    g_current = saved;
}

/* Every waiter class asleep at once; one event at a time. */
static void wk_classes_body(void)
{
    for (unsigned i = 0; i < WK_CLASSES; i++) CHECK(wk[i].parked);
    /* The queue each class sleeps on. */
    CHECK(wk[WK_SERVER].queue == &service_waits && wk[WK_SERVER].cond == service_work_ready);
    CHECK(wk[WK_USER].queue == &object_waits && wk[WK_IDLE].queue == &object_waits &&
          wk[WK_OBJECT].queue == &object_waits && wk[WK_SESSION].queue == &object_waits);
    CHECK(wk[WK_SEND].queue == &w32_changed && wk[WK_RECONNECT].queue == &w32_changed &&
          wk[WK_EXIT].queue == &w32_changed && wk[WK_HARD].queue == &w32_changed);
    wk_rearm();
    const unsigned general = WK(WK_EXIT);   /* the ExitProcess wait follows the change generation */

    /* --- endpoints no Win32 waiter reads: no Win32 code runs at all --- */
    wk_send(wk_nt, (uint32_t)wk_native[0]);
    wk_expect_silence("native program -> desktop message");
    wk_send(wk_dt, (uint32_t)wk_native[1]);
    wk_expect_silence("desktop -> native program message");
    wk_send_flags(wk_dt, (uint32_t)wk_native[1], CIUKI_CHANNEL_NOTIFY);
    wk_expect_silence("desktop -> native program notification");
    CHECK(wk_recv(wk_dt, (uint32_t)wk_native[1]) == 1 && wk_recv(wk_nt, (uint32_t)wk_native[0]) == 1 &&
          wk_recv(wk_nt, (uint32_t)wk_native[0]) == 1);
    wk_expect_silence("native channel reads");
    {   /* a second ordinary channel, closed by one side and then released */
        int32_t pair[2];
        CHECK(!channel_connect(wk_n, wk_desktop, pair));
        wk_send(wk_nt, (uint32_t)pair[0]);
        CHECK(!desktop_close(wk_n, pair[0]));
        wk_expect_silence("native program closes its end");
        CHECK(wk_recv(wk_dt, (uint32_t)pair[1]) == 1 && wk_recv(wk_dt, (uint32_t)pair[1]) == 0);
        CHECK(!desktop_close(wk_desktop, pair[1]));
        wk_expect_silence("the channel's last end is released");
    }
    {   /* an anonymous pipe: written, read and closed */
        int32_t pipe_fds[2];
        unsigned state; struct task *saved = wk_enter(wk_nt, &state);
        CHECK(!channel_pipe_pair(wk_n, pipe_fds));
        CHECK(channel_pipe_rw(wk_n, desktop_fd(wk_n, pipe_fds[1]), wk_buffer(wk_nt), 4, true) == 4);
        CHECK(channel_pipe_rw(wk_n, desktop_fd(wk_n, pipe_fds[0]), wk_buffer(wk_nt), 4, false) == 4);
        wk_leave(wk_nt, saved, state);
        CHECK(!desktop_close(wk_n, pipe_fds[1]) && !desktop_close(wk_n, pipe_fds[0]));
        wk_expect_silence("anonymous pipe written, read and closed");
    }

    /* --- the window server's service wait --- */
    wk_send(wk_a3, wk_a_reg);
    wk_expect("request on an accepted w32srv link", WK(WK_SERVER));
    CHECK(!wk_general && wk[WK_SERVER].evaluated == 1);
    CHECK(wk_recv(wk_st, wk_a_reg_srv) == 1);
    wk_rearm();
    wk_send_flags(wk_st, wk_a_reg_srv, CIUKI_CHANNEL_REPLY);
    wk_expect_silence("w32srv's reply to its client");
    CHECK(wk_recv(wk_a3, wk_a_reg) == 1);
    wk_expect_silence("the client reads the reply");
    {   /* a new program: its pending links, then its accepted link's hang-up and its exit */
        struct process *f;
        struct proc_thread *ft = object_process(proc_supervisor(), &f);
        wk_expect("pending link (program start)", WK(WK_SERVER) | general);
        uint32_t f_reg, f_reg_srv, f_desk_srv;
        wk_link(ft, W32_SERVICE_DESKTOP, wk_dt, 0, &f_desk_srv);
        wk_link(ft, W32_SERVICE_W32SRV, wk_st, &f_reg, &f_reg_srv);
        wk_rearm();
        /* fx-w32wake: the client's close is the server's hang-up at once
         * (before: at the next send anywhere, or at the client's cleanup). */
        CHECK(!desktop_close(f, (int32_t)f_reg));
        wk_expect("client closes its w32srv endpoint (hang-up)", WK(WK_SERVER));
        CHECK(!wk_general);
        CHECK(wk_recv(wk_st, f_reg_srv) == 0);
        CHECK(!desktop_close(wk_server, (int32_t)f_reg_srv));
        wk_rearm();
        proc_stop(f, 37, 0);
        /* The stop revokes the client's ends (the desktop's link shows the
         * hang-up; w32srv has no descriptor of this client left) and ends
         * its threads, a Win32 change. */
        wk_expect("program stopped (ends revoked, threads ended)", general);
        uint32_t f_pid = f->pid;
        proc_collect(); CHECK(!proc_find(f_pid));   /* PID 1 reaps its own children */
        wk_expect("program exit (links removed, service_pending)", WK(WK_SERVER) | general);
        CHECK(wk_server->w32->service_pending && wk_recv(wk_dt, f_desk_srv) == 0);
        CHECK(!desktop_close(wk_desktop, (int32_t)f_desk_srv));
        wk_server->w32->service_pending = false;   /* W32_SVC_WAIT clears it when it returns */
        wk_rearm();
    }

    {   /* fx-w32wake: a stopping program's ends are revoked before its threads
         * end; its accepted links show the hang-up to their servers at once */
        struct process *h;
        struct proc_thread *ht = object_process(proc_supervisor(), &h);
        uint32_t h_reg_srv, h_desk_srv;
        wk_link(ht, W32_SERVICE_DESKTOP, wk_dt, 0, &h_desk_srv);
        wk_link(ht, W32_SERVICE_W32SRV, wk_st, 0, &h_reg_srv);
        wk_rearm();
        security_process_stopping(h);          /* proc_stop's revocation step (proc/process.c) */
        wk_expect("program's ends revoked at its stop (hang-up)", WK(WK_SERVER));
        CHECK(!wk_general);
        CHECK(wk_recv(wk_st, h_reg_srv) == 0 && !desktop_close(wk_server, (int32_t)h_reg_srv));
        wk_rearm();
        uint32_t h_pid = h->pid;
        proc_stop(h, 37, 0); proc_collect(); CHECK(!proc_find(h_pid));
        wk_expect("stopped program collected", WK(WK_SERVER) | general);
        CHECK(wk_recv(wk_dt, h_desk_srv) == 0 && !desktop_close(wk_desktop, (int32_t)h_desk_srv));
        wk_server->w32->service_pending = false;
        wk_rearm();
    }

    /* --- USER's wait: GetMessage, MsgWaitForMultipleObjects, WaitMessage --- */
    CHECK(!(wk_status_flags(wk_a) & CIUKI_W32_QUEUE_DESKTOP));
    wk_send(wk_dt, wk_a_desk_srv);
    wk_expect("desktop message for program A", WK(WK_USER));
    CHECK(!wk_general && !wk[WK_SERVER].evaluated && !wk[WK_SEND].evaluated && !wk[WK_EXIT].evaluated);
    CHECK(wk_wait_block(WK_USER)->result == W32_WAIT_SERVICE);
    CHECK((wk_status_flags(wk_a) & CIUKI_W32_QUEUE_DESKTOP) && !(wk_status_flags(wk_b) & CIUKI_W32_QUEUE_DESKTOP));
    CHECK(wk_recv(wk_at, wk_a_desk) == 1 && !(wk_status_flags(wk_a) & CIUKI_W32_QUEUE_DESKTOP));
    wk_rearm();
    wk_send(wk_a3, wk_a_desk);
    wk_expect("program A's message to the desktop", 0);    /* the desktop polls its descriptors */
    CHECK(!wk_general && wk[WK_SERVER].evaluated == 1 && !wk_object_calls);
    CHECK(wk_recv(wk_dt, wk_a_desk_srv) == 1);
    wk_rearm();
    struct ciuki_w32_message_args m = wk_message(wk_b3, (struct ciuki_w32_message_args) { .action = W32_MSG_POST,
        .tid = wk_at->tid, .message = { .message = 0x400 } });
    CHECK(!m.error);
    wk_expect("posted message", WK(WK_USER) | general);
    CHECK(wk_wait_block(WK_USER)->result == 0);
    m = wk_message(wk_at, (struct ciuki_w32_message_args) { .action = W32_MSG_SELECT, .token = W32_SELECT_REMOVE });
    CHECK(!m.error && m.result);
    wk_rearm();
    m = wk_message(wk_b3, (struct ciuki_w32_message_args) { .action = W32_MSG_NOTIFY, .tid = wk_at->tid,
        .message = { .message = 0x401 } });
    CHECK(!m.error);
    wk_expect("sent message (SendNotifyMessage)", WK(WK_USER) | general);
    m = wk_message(wk_at, (struct ciuki_w32_message_args) { .action = W32_MSG_GET, .bits = W32_QS_SENDMESSAGE });
    CHECK(!m.error && m.result && !(w32_queue_bits(wk_at) & W32_QS_SENDMESSAGE));
    wk_rearm();
    struct ciuki_w32_service_args a = wk_service(wk_st, W32_SVC_NOTIFY, W32_SERVICE_W32SRV, wk_a->pid, wk_at->tid);
    CHECK(!a.error && a.result);
    wk_expect("session latch for program A's UI thread", WK(WK_USER) | general);
    CHECK(wk_wait_block(WK_USER)->result == W32_WAIT_SERVICE);
    wk_take_session(wk_at);
    wk_rearm();
    a = wk_service(wk_st, W32_SVC_NOTIFY, W32_SERVICE_W32SRV, wk_b->pid, wk_b2->tid);
    CHECK(!a.error && a.result);
    wk_expect("session latch for a session-only wait", WK(WK_SESSION) | general);
    wk_take_session(wk_b2);
    wk_rearm();
    w32_fonts_changed();
    wk_expect("font change", WK(WK_USER) | WK(WK_IDLE) | WK(WK_SESSION) | general);
    for (unsigned i = 0; i < CIUKI_THREAD_MAX; i++) {
        struct proc_thread *t = proc_thread_slot(i);
        if (t && t->w32 && t->process->personality == PROC_WIN32 && t->w32->font_pending) wk_take_session(t);
    }
    wk_rearm();

    /* --- fx-w32wake round 2: routed lease input (proc/lease_input.c) ---
     * The route's ring went non-empty with interrupts off: the level
     * lease_input_pending is set and nothing has run yet. Channel traffic
     * does not publish it any more (before fx-w32wake any send did, which
     * hid a wake dropped by a full work ring): only the route's own
     * publication does, the general wake its latch runs on the device
     * worker (lease_input.c wake_work; delivery with the ring full is in
     * tests/host/kernel_sync_test.c and tests/host/lease_input_test.c). */
    status_lease_pid = wk_a->pid;
    wk_send(wk_nt, (uint32_t)wk_native[0]);
    wk_expect_silence("lease input waiting: native program -> desktop message");
    CHECK(wk_recv(wk_dt, (uint32_t)wk_native[1]) == 1);
    wk_send(wk_a3, wk_a_reg);
    wk_expect("lease input waiting: request on an accepted w32srv link", WK(WK_SERVER));
    CHECK(wk_recv(wk_st, wk_a_reg_srv) == 1);
    CHECK(!(wk_status_flags(wk_a) & CIUKI_W32_QUEUE_LEASE) && wk_wait_block(WK_USER)->result == W32_WAIT_PENDING);
    wk_reset();     /* no re-arm here: a wait that enrols while the level is set ends at once */
    w32_changed_wake();
    wk_expect("lease input published (the route's latch)", WK(WK_USER) | general);
    CHECK(wk_wait_block(WK_USER)->result == W32_WAIT_SERVICE);
    CHECK((wk_status_flags(wk_a) & CIUKI_W32_QUEUE_LEASE) && !(wk_status_flags(wk_b) & CIUKI_W32_QUEUE_LEASE));
    {   /* USER's pump reads the route's ring empty; the exit of that call
         * rewrites the program's own page (win32/syscall.c). */
        status_lease_pid = 0;
        unsigned state; struct task *saved = wk_enter(wk_at, &state);
        w32_native_call_end(CIUKI_SYS_INPUT_READ, w32_now(), g_current->blocked_ticks);
        wk_leave(wk_at, saved, state);
        CHECK(!(wk_status_flags(wk_a) & CIUKI_W32_QUEUE_LEASE));
    }
    wk_rearm();

    /* --- object waits: an event, a process handle --- */
    CHECK(!wk_object(wk_b3, W32_OBJ_SET, wk_event));
    wk_expect("event set", WK(WK_OBJECT) | general);
    CHECK(wk_wait_block(WK_OBJECT)->result == 0);
    wk_rearm();
    uint32_t g_pid = wk_g->pid;
    proc_stop(wk_g, 37, 0); proc_collect();
    CHECK(!proc_find(g_pid)); wk_g = 0;
    wk_expect("process exit (handle signalled, links removed)", WK(WK_OBJECT) | WK(WK_SERVER) | general);
    CHECK(wk_wait_block(WK_OBJECT)->result == 1);
    wk_server->w32->service_pending = false;
    {   /* both servers read the hang-up of that program and close their descriptors */
        for (unsigned fd = 0; fd < CIUKI_OPEN_MAX; fd++) {
            struct desktop_description *d = desktop_fd(wk_server, (int32_t)fd);
            if (d && d->kind == DESKTOP_CHANNEL && (channel_poll_events(d) & POLLHUP)) CHECK(!desktop_close(wk_server, (int32_t)fd));
            d = desktop_fd(wk_desktop, (int32_t)fd);
            if (d && d->kind == DESKTOP_CHANNEL && (channel_poll_events(d) & POLLHUP)) CHECK(!desktop_close(wk_desktop, (int32_t)fd));
        }
    }
    CHECK(!wk_object(wk_b3, W32_OBJ_CLOSE, wk_process_handle));
    wk_process_handle = 0;
    /* The process object stays signalled: the wait names only the event from here on. */
    wk_wait_block(WK_OBJECT)->count = 1;
    wk_rearm();

    /* --- the sleepers of w32_changed --- */
    m = wk_message(wk_bt, (struct ciuki_w32_message_args) { .action = W32_MSG_GET, .bits = W32_QS_SENDMESSAGE });
    CHECK(!m.error && m.result && m.token);
    wk_expect("sent message retrieved by its receiver", 0);
    m.action = W32_MSG_REPLY; m.message.lparam = 77;
    m = wk_message(wk_bt, m);
    CHECK(!m.error);
    wk_expect("SendMessage reply", WK(WK_SEND) | general);
    wk[WK_SEND].parked = false;             /* SendMessage returns */
    wk_rearm();
    wk_answer_hard_error();
    wk_expect("hard-error answer", WK(WK_HARD) | general);
    wk[WK_HARD].parked = false;
    wk_rearm();
    a = wk_service(wk_dt, W32_SVC_REGISTER, W32_SERVICE_DESKTOP, 0, 0);
    CHECK(!a.error && a.result);
    wk_expect("desktop registered (shell latch, reconnect)", WK(WK_RECONNECT) | WK(WK_USER) | WK(WK_IDLE) |
        WK(WK_SESSION) | general);
    wk[WK_RECONNECT].parked = false;
    for (unsigned i = 0; i < CIUKI_THREAD_MAX; i++) {
        struct proc_thread *t = proc_thread_slot(i);
        if (t && t->w32 && t->process->personality == PROC_WIN32 && t->w32->shell_pending) wk_take_session(t);
    }
    wk_rearm();
    wk_victim_leaves();
    wk_expect("ExitProcess: the other thread left", general);
    wk[WK_EXIT].parked = false;
    wk_rearm();

    /* --- the desktop goes away: USER's wait sees its endpoint's hang-up --- */
    CHECK(!desktop_close(wk_desktop, (int32_t)wk_a_desk_srv));
    wk_expect("desktop closes program A's link (hang-up)", WK(WK_USER));
    CHECK(!wk_general && wk_wait_block(WK_USER)->result == W32_WAIT_SERVICE);
    CHECK(wk_status_flags(wk_a) & CIUKI_W32_QUEUE_DESKTOP);
    CHECK(wk_recv(wk_at, wk_a_desk) == 0);

    /* Every wait still asleep ends: the parked calls return. */
    wk_send(wk_dt, wk_b_desk_srv);                         /* program B's idle UI thread */
    wk_expect("desktop message for program B", WK(WK_USER) | WK(WK_IDLE));
    a = wk_service(wk_st, W32_SVC_NOTIFY, W32_SERVICE_W32SRV, wk_b->pid, wk_b2->tid);
    CHECK(!a.error && a.result);
    CHECK(!wk_object(wk_b3, W32_OBJ_SET, wk_event));
    wk_wait_block(WK_OBJECT)->count = 2;                   /* the wait block releases both objects it retained */
    wk_send(wk_a3, wk_a_reg);                              /* w32srv's wait returns with work */
    CHECK(wk[WK_SERVER].cond(wk[WK_SERVER].arg));
}
static void test_w32wake_classes(void)
{
    static const enum wk_class order[] = { WK_SERVER, WK_OBJECT, WK_SESSION, WK_IDLE, WK_SEND, WK_RECONNECT, WK_EXIT,
        WK_HARD, WK_USER };
    wk_setup();
    wk_run(order, ARRAY_SIZE(order), wk_classes_body);
    for (unsigned i = 0; i < WK_CLASSES; i++) CHECK(wk[i].released);
    CHECK(wk_wait_results[WK_USER] == W32_WAIT_SERVICE && wk_wait_results[WK_IDLE] == W32_WAIT_SERVICE &&
          wk_wait_results[WK_SESSION] == W32_WAIT_SERVICE && wk_wait_results[WK_OBJECT] == 0);
    wk_teardown();
    puts("PASS fx-w32wake endpoints: native channel send, notification, read, close and release, w32srv reply and "
         "anonymous pipe run no Win32 wake and evaluate no Win32 predicate");
    puts("PASS fx-w32wake service wait: own queue; woken by a request and a hang-up on its accepted links, a pending "
         "link and a client's exit; not by desktop traffic, messages, objects or latches");
    puts("PASS fx-w32wake USER wait: desktop message and desktop hang-up wake only that program's wait and set only its "
         "status page; posted and sent messages, session, font and shell latches still wake");
    puts("PASS fx-w32wake object, session, SendMessage, reconnect, ExitProcess and hard-error waits: each woken by its "
         "own reason only, never with a false predicate");
    puts("PASS fx-w32wake lease input: channel traffic leaves the waiting records unpublished; the route's own general "
         "wake ends only the holder's USER wait and sets only its status page; the holder's read clears it");
}
#else
static void test_w32wake_classes(void) { puts("fx-w32wake classes: not built against the baseline kernel"); }
#endif

/* ---- the measurement: wakes per channel send in a desktop + Win32 storm ----
 * One round is one step of a window resize as the trial log shows it (T23
 * boot 086, WinRAR and the desktop exchanging hundreds of messages a second)
 * beside a native program that repaints: seven channel sends and two posted
 * messages. Asleep meanwhile: w32srv in its idle wait, the program's UI
 * thread in GetMessage, another program's UI thread idle in GetMessage, a
 * WaitForMultipleObjects, a session-only wait and a SendMessage reply wait.
 * The same file runs on the kernel before fx-w32wake (W32WAKE_BASELINE). */
#define WK_STORM_ROUNDS 1000u
static unsigned long wk_storm_sends, wk_storm_posts;
static void wk_storm_send(struct proc_thread *from, uint32_t fd, uint32_t flags)
{
    wk_sending = 1;
    wk_send_flags(from, fd, flags);
    wk_sending = 0;
    wk_storm_sends++;
}
static void wk_storm_body(void)
{
    static const enum wk_class asleep[] = { WK_SERVER, WK_USER, WK_IDLE, WK_OBJECT, WK_SESSION, WK_SEND };
    for (unsigned i = 0; i < ARRAY_SIZE(asleep); i++) CHECK(wk[asleep[i]].parked);
    wk_rearm();
    for (unsigned i = 0; i < WK_CLASSES; i++)
        for (unsigned k = 0; k < 2; k++) wk[i].total_runnable[k] = wk[i].total_spurious[k] = wk[i].total_evaluated[k] = 0;
    for (unsigned k = 0; k < 2; k++) wk_total_general[k] = wk_total_object_calls[k] = wk_total_service_calls[k] = 0;
    wk_storm_sends = wk_storm_posts = 0;
    for (unsigned round = 0; round < WK_STORM_ROUNDS; round++) {
        /* 1. the desktop's CONFIGURE reaches the program; its UI thread reads it */
        wk_storm_send(wk_dt, wk_a_desk_srv, 0);
        CHECK(wk_recv(wk_at, wk_a_desk) == 1);
        wk_rearm();
        /* 2. the program asks w32srv (window state); w32srv answers */
        wk_storm_send(wk_a3, wk_a_reg, 0);
        CHECK(wk_recv(wk_st, wk_a_reg_srv) == 1);
        wk_rearm();
        wk_storm_send(wk_st, wk_a_reg_srv, CIUKI_CHANNEL_REPLY);
        CHECK(wk_recv(wk_a3, wk_a_reg) == 1);
        wk_rearm();
        /* 3. USER posts WM_SIZE and WM_PAINT work to the UI thread */
        for (unsigned i = 0; i < 2; i++) {
            struct ciuki_w32_message_args m = wk_message(wk_a3, (struct ciuki_w32_message_args) { .action = W32_MSG_POST,
                .tid = wk_at->tid, .message = { .message = 0x400 + i } });
            CHECK(!m.error);
            wk_storm_posts++;
            m = wk_message(wk_at, (struct ciuki_w32_message_args) { .action = W32_MSG_SELECT, .token = W32_SELECT_REMOVE });
            CHECK(!m.error && m.result);
            wk_rearm();
        }
        /* 4. the program's RESIZE to the desktop and the desktop's acknowledgement */
        wk_storm_send(wk_a3, wk_a_desk, 0);
        CHECK(wk_recv(wk_dt, wk_a_desk_srv) == 1);
        wk_rearm();
        wk_storm_send(wk_dt, wk_a_desk_srv, CIUKI_CHANNEL_NOTIFY);
        CHECK(wk_recv(wk_at, wk_a_desk) == 1);
        wk_rearm();
        /* 5. a native program's frame and the desktop's acknowledgement */
        wk_storm_send(wk_nt, (uint32_t)wk_native[0], 0);
        CHECK(wk_recv(wk_dt, (uint32_t)wk_native[1]) == 1);
        wk_rearm();
        wk_storm_send(wk_dt, (uint32_t)wk_native[1], CIUKI_CHANNEL_NOTIFY);
        CHECK(wk_recv(wk_nt, (uint32_t)wk_native[0]) == 1);
        wk_rearm();
    }
#ifdef W32WAKE_BASELINE
    const char *build = "before";
#else
    const char *build = "after";
#endif
    unsigned long runnable[2] = { 0 }, spurious[2] = { 0 }, evaluated[2] = { 0 };
    printf("fx-w32wake storm %s: rounds=%u channel_sends=%lu posted_messages=%lu sleepers=%u enrolled_waits=4 "
           "win32_processes=5\n", build, WK_STORM_ROUNDS, wk_storm_sends, wk_storm_posts, (unsigned)ARRAY_SIZE(asleep));
    for (unsigned i = 0; i < ARRAY_SIZE(asleep); i++) {
        const struct wk_sleeper *s = &wk[asleep[i]];
        printf("fx-w32wake storm %s: sleeper=%s queue=%s sends: runnable=%lu spurious=%lu predicates=%lu | "
               "posts: runnable=%lu spurious=%lu predicates=%lu\n", build, wk_names[asleep[i]],
            s->queue == &object_waits ? "object_waits" : s->queue == &w32_changed ? "w32_changed" : "service_waits",
            s->total_runnable[1], s->total_spurious[1], s->total_evaluated[1],
            s->total_runnable[0], s->total_spurious[0], s->total_evaluated[0]);
        for (unsigned k = 0; k < 2; k++) {
            runnable[k] += s->total_runnable[k]; spurious[k] += s->total_spurious[k]; evaluated[k] += s->total_evaluated[k];
        }
    }
    printf("fx-w32wake storm %s: channel sends: general_passes=%lu object_queue_wakes=%lu service_queue_wakes=%lu "
           "threads_made_runnable=%lu of_which_spurious=%lu sender_context_predicates=%lu\n", build, wk_total_general[1],
        wk_total_object_calls[1], wk_total_service_calls[1], runnable[1], spurious[1], evaluated[1]);
    printf("fx-w32wake storm %s: posted messages: general_passes=%lu threads_made_runnable=%lu of_which_spurious=%lu "
           "poster_context_predicates=%lu\n", build, wk_total_general[0], runnable[0], spurious[0], evaluated[0]);
    printf("fx-w32wake storm %s: per channel send: general_passes=%.3f threads_made_runnable=%.3f spurious=%.3f "
           "sender_context_predicates=%.3f\n", build, (double)wk_total_general[1] / wk_storm_sends,
        (double)runnable[1] / wk_storm_sends, (double)spurious[1] / wk_storm_sends, (double)evaluated[1] / wk_storm_sends);
    printf("fx-w32wake storm %s: service-wait (w32srv) made runnable per round: %.3f, needed 1.000\n", build,
        (double)(wk[WK_SERVER].total_runnable[0] + wk[WK_SERVER].total_runnable[1]) / WK_STORM_ROUNDS);
#ifndef W32WAKE_BASELINE
    /* No channel send runs a general pass; nobody is woken for nothing; the
     * three needed wakes of a round (the UI thread twice, w32srv once) remain. */
    CHECK(!wk_total_general[1] && !spurious[0] && !spurious[1]);
    CHECK(wk[WK_SERVER].total_runnable[1] == WK_STORM_ROUNDS && !wk[WK_SERVER].total_runnable[0]);
    CHECK(wk[WK_USER].total_runnable[1] == 2 * WK_STORM_ROUNDS && wk[WK_USER].total_runnable[0] == wk_storm_posts);
    CHECK(runnable[1] == 3 * WK_STORM_ROUNDS);
    CHECK(!wk[WK_IDLE].total_runnable[1] && !wk[WK_OBJECT].total_runnable[1] && !wk[WK_SESSION].total_runnable[1] &&
          !wk[WK_SEND].total_runnable[1] && !wk[WK_SEND].total_evaluated[1] && !wk[WK_IDLE].total_runnable[0]);
#endif
    /* Every wait ends: the parked calls return. */
    struct ciuki_w32_message_args m = wk_message(wk_bt, (struct ciuki_w32_message_args) { .action = W32_MSG_GET,
        .bits = W32_QS_SENDMESSAGE });
    CHECK(!m.error && m.result && m.token);
    m.action = W32_MSG_REPLY; m.message.lparam = 77;
    m = wk_message(wk_bt, m);
    CHECK(!m.error);
    wk_send(wk_dt, wk_a_desk_srv);
    wk_send(wk_dt, wk_b_desk_srv);
    struct ciuki_w32_service_args a = wk_service(wk_st, W32_SVC_NOTIFY, W32_SERVICE_W32SRV, wk_b->pid, wk_b2->tid);
    CHECK(!a.error && a.result);
    CHECK(!wk_object(wk_b3, W32_OBJ_SET, wk_event));
    wk_send(wk_a3, wk_a_reg);
}
static void test_w32wake_storm(void)
{
    static const enum wk_class order[] = { WK_SERVER, WK_OBJECT, WK_SESSION, WK_IDLE, WK_SEND, WK_USER };
    wk_setup();
    wk_run(order, ARRAY_SIZE(order), wk_storm_body);
    wk_teardown();
#ifndef W32WAKE_BASELINE
    puts("PASS fx-w32wake storm: no general pass and no spurious wake per channel send; w32srv woken once per request");
#endif
}
