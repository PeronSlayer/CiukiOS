/* fx-exitproc: ExitProcess step 1 on the production kernel (system.c
 * W32_S_EXIT_THREADS). Microsoft, ExitProcess remarks: every other thread
 * terminates without DLL_THREAD_DETACH and becomes signalled before the
 * DLL_PROCESS_DETACH notifications run. Three workers model the states a
 * peer can be in when the process exits: preempted in user mode, blocked in
 * a W32 wait (here: inside the USER/GL lock spin, a native sleep), and inside
 * a device request that never returns in time (an MCI drive spin-up). */
static struct proc_thread *exit_worker[3];
static unsigned exit_user_returns;
static uint32_t exit_klog_count;
static void exit_count_klog(const char *fmt)
{
    if (!strncmp(fmt, "[win32] exit-threads ", 21)) exit_klog_count++;
}
/* The scheduler running the admitted victims: each one reaches its user
 * return and leaves there (w32_user_return), except the device request. */
static void exit_victims_run(void)
{
    struct task *caller = g_current;
    for (unsigned i = 0; i < 2; i++) {
        struct proc_thread *v = exit_worker[i];
        if (!v->w32 || !v->w32->terminate_requested || v->stopped) continue;
        g_current = v->task; v->task->state = T_RUNNING;
        struct trap_frame tf = { .cs = 0x1b, .eip = 0x401000 };
        expect_exit = true;
        if (!setjmp(exited)) { w32_user_return(v, &tf); CHECK(false); }
        expect_exit = false;
        exit_user_returns++;
    }
    g_current = caller;
}
static void test_exit_threads(void)
{
    struct process *p;
    struct proc_thread *t = object_process(proc_supervisor(), &p);
    g_current = t->task; t->task->state = T_RUNNING;
    CHECK(ua_range(p->memory, 0x401000, 1, PROT_READ | PROT_EXEC));
    for (unsigned i = 0; i < 3; i++) {
        struct ciuki_w32_thread th = { .entry = 0x401000, .trampoline = 0x401000 };
        CHECK(!create_thread(t, &th) && th.tid);
        exit_worker[i] = proc_thread_find(p, th.tid);
        CHECK(exit_worker[i] && exit_worker[i]->w32);
    }
    exit_worker[1]->task->state = T_BLOCKED;   /* a 1 ms native sleep in a lock spin */
    exit_worker[2]->in_syscall = true;         /* a device call: never returns in time */
    exit_worker[2]->task->state = T_BLOCKED;
    struct ciuki_w32_system_args a = { .header = { 1, sizeof(a), W32_SYSTEM, 0 },
                                       .action = W32_S_EXIT_THREADS, .value = 0x2a };
    CHECK(!w32_record_validate(&a, sizeof(a), true));
    CHECK(w32_record_validate(&a, sizeof(a), false) == -EPERM);
    a.handle = 4; CHECK(w32_record_validate(&a, sizeof(a), true) == -EINVAL); a.handle = 0;
    uint64_t start = g_ticks;
    on_schedule = exit_victims_run; on_klog = exit_count_klog;
    CHECK(!w32_system_call(t, &a));
    on_schedule = 0; on_klog = 0;
    /* The old kernel refused the action (error 120) and ran nothing. */
    CHECK(!a.error && a.result == 3 && a.extra == 1 && exit_klog_count == 1);
    CHECK(exit_user_returns == 2 && g_ticks - start <= W32_EXIT_THREADS_MS + 1);
    for (unsigned i = 0; i < 2; i++) {
        struct proc_thread *v = exit_worker[i];
        CHECK(v->stopped && v->w32->ending && v->w32->identity->signalled &&
              v->w32->identity->exit_code == 0x2a);
    }
    /* The device request is admitted: it can only leave at its user return,
     * never run user code beside the detach, and cannot publish a thread. */
    struct proc_thread *busy = exit_worker[2];
    CHECK(busy->w32->terminate_requested && !busy->stopped && !busy->w32->identity->signalled);
    CHECK(busy->task->state == T_READY);
    struct ciuki_w32_thread late = { .entry = 0x401000, .trampoline = 0x401000 };
    unsigned threads = p->threads;
    CHECK(create_thread(busy, &late) == W32_STATUS_ACCESS_DENIED && p->threads == threads);
    struct ciuki_w32_system_args doomed = { .action = W32_S_EXIT_THREADS, .value = 1 };
    CHECK(!w32_system_call(busy, &doomed) && doomed.error == 5 && !doomed.result);
    /* The caller keeps running; the process is live and still exits normally. */
    CHECK(!t->stopped && !t->w32->terminate_requested && p->state == PROC_LIVE &&
          p->w32->exit_reason == W32_EXIT_NORMAL && p->live_threads == 2);
    /* A second call finds no new victim and returns at the bound. */
    struct ciuki_w32_system_args again = { .action = W32_S_EXIT_THREADS, .value = 0x2a };
    start = g_ticks;
    CHECK(!w32_system_call(t, &again) && !again.error && !again.result && again.extra == 1);
    CHECK(g_ticks - start <= W32_EXIT_THREADS_MS + 1 && exit_klog_count == 1);
    busy->in_syscall = false;
    stop_collect(p);
    g_current = &controller;
    puts("w32 exit-threads: peers terminated without thread detach and signalled before process detach, "
         "device request bounded, doomed creator refused PASS");
}
