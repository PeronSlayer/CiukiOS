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
    /* fx-exitq3b: the device-call worker owns a mutex a DLL detach waits for. */
    struct w32_object *held = w32_object_new(W32_OBJ_MUTEX);
    CHECK(held);
    held->u.mutex.owner = exit_worker[2]->tid; held->u.mutex.recursion = 1; w32_retain(held);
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
     * never run user code beside the detach, and cannot publish a thread.
     * fx-exitq3b: it is terminated for every Win32 observer before the call
     * returns (Microsoft, ExitProcess remarks: the threads "become signaled"
     * before DLL_PROCESS_DETACH): its handle is signalled with the exit code
     * and its mutex abandoned, while its kernel state still drains (the old
     * code left it unsignalled, STILL_ACTIVE, the mutex owned). */
    struct proc_thread *busy = exit_worker[2];
    CHECK(busy->w32->terminate_requested && !busy->stopped && !busy->w32->ending);
    CHECK(busy->w32->identity->signalled && busy->w32->identity->exit_code == 0x2a);
    CHECK(!held->u.mutex.owner && held->abandoned);
    CHECK(busy->task->state == T_READY);
    struct ciuki_w32_object_args own = { .action = W32_OBJ_CREATE, .type = W32_OBJ_MUTEX, .value = 1 };
    CHECK(!w32_object_call(busy, &own) && !own.error && own.result);
    struct w32_object *late_mutex = w32_lookup(busy, own.result, W32_OBJ_MUTEX);
    CHECK(late_mutex && !late_mutex->u.mutex.owner);
    CHECK(!w32_handle_close(p, own.result));
    struct ciuki_w32_thread late = { .entry = 0x401000, .trampoline = 0x401000 };
    unsigned threads = p->threads;
    CHECK(create_thread(busy, &late) == W32_STATUS_ACCESS_DENIED && p->threads == threads);
    struct ciuki_w32_system_args doomed = { .action = W32_S_EXIT_THREADS, .value = 1 };
    CHECK(!w32_system_call(busy, &doomed) && doomed.error == 5 && !doomed.result);
    /* The caller keeps running; the process is live and still exits normally. */
    CHECK(!t->stopped && !t->w32->terminate_requested && p->state == PROC_LIVE &&
          p->w32->exit_reason == W32_EXIT_NORMAL && p->live_threads == 2);
    /* A second call finds no victim left: the signalled thread only drains,
     * so the call returns at once and reports it. */
    struct ciuki_w32_system_args again = { .action = W32_S_EXIT_THREADS, .value = 0x2a };
    start = g_ticks;
    CHECK(!w32_system_call(t, &again) && !again.error && !again.result && again.extra == 1);
    CHECK(g_ticks == start && exit_klog_count == 1);
    struct w32_object *busy_identity = busy->w32->identity;
    w32_retain(busy_identity);
    busy->in_syscall = false;
    w32_release(held);
    stop_collect(p);
    /* The real death keeps the exit code of the logical termination. */
    CHECK(busy_identity->signalled && busy_identity->exit_code == 0x2a);
    w32_release(busy_identity);
    g_current = &controller;
    puts("w32 exit-threads: peers terminated without thread detach and signalled before process detach, "
         "device request bounded, doomed creator refused PASS");
}

/* fx-exitq3c: the review's maximum-object / many-draining-peer case.
 * Populate scheduler slots directly to stress even beyond the public
 * per-process thread cap (16), without changing that cap. */
static struct w32_object *exit_population[W32_OBJECT_MAX];
static unsigned exit_population_count, exit_progress, exit_safe_points, exit_max_progress;
static void exit_work_safe_point(void)
{
    CHECK((host_flags & 0x200) && g_current->state == T_RUNNING);
    unsigned progress = 0;
    while (exit_progress && !exit_population[exit_progress-1]->u.timer.routine) {
        exit_progress--;
        progress++;
    }
    if (progress > exit_max_progress) exit_max_progress = progress;
    CHECK(progress <= 32);
    /* 64 cold lines at 150 ns plus 2048 cycles at 233 MHz, rounded up
     * to 20 us/node; includes name scanning and constant-time retirement. */
    CHECK((uint64_t)progress * 20000 <= 1000000);
    exit_safe_points++;
}
static void test_exit_threads_population(void)
{
    struct process *p;
    struct proc_thread *t = object_process(proc_supervisor(), &p);
    g_current = t->task; t->task->state = T_RUNNING;
    struct proc_thread peers[CIUKI_THREAD_MAX] = {0};
    unsigned count = 0;
    for (unsigned i = 0; i < CIUKI_THREAD_MAX; i++) {
        if (proc_thread_slot(i)) continue;
        struct proc_thread *v = &peers[count++];
        v->process = p; v->tid = next_tid++; v->slot = i;
        v->in_syscall = true;
        CHECK(!w32_thread_objects_init(v));
        threads[i] = v;
    }
    CHECK(count >= 128); /* includes the population named by the review */
    exit_population_count = 0;
    while (w32_accounts.objects < W32_OBJECT_MAX) {
        struct w32_object *o = w32_object_new(W32_OBJ_TIMER);
        CHECK(o);
        o->u.timer.tid = peers[0].tid; o->u.timer.routine = 0x401000;
        exit_population[exit_population_count++] = o;
    }
    exit_progress = exit_population_count; exit_safe_points = exit_max_progress = 0;
    unsigned points = preempt_points;
    struct ciuki_w32_system_args a = { .action = W32_S_EXIT_THREADS, .value = 0x2a };
    on_preempt_point = exit_work_safe_point;
    CHECK(!w32_system_call(t, &a) && !a.error && a.result == count && a.extra == count);
    on_preempt_point = 0;
    CHECK(!exit_progress && exit_max_progress == 32);
    /* Every peer's full scan must dispatch, including scans that mutate no
     * node. The old code has zero such safe points and fails this assertion. */
    unsigned per_peer = 1 + (exit_population_count + 31) / 32;
    CHECK(exit_safe_points == count * per_peer && preempt_points - points == exit_safe_points);
    for (unsigned i = 0; i < count; i++) {
        CHECK(peers[i].w32->identity->signalled && peers[i].w32->identity->exit_code == 0x2a);
        threads[peers[i].slot] = 0;
        w32_thread_objects_cleanup(&peers[i]);
    }
    for (unsigned i = 0; i < exit_population_count; i++) {
        CHECK(!exit_population[i]->u.timer.routine);
        w32_release(exit_population[i]); exit_population[i] = 0;
    }
    stop_collect(p);
    printf("w32 exit population: peers=%u objects=%u safe_points=%u max_slice_nodes=%u modeled_slice_us=640 PASS\n",
           count, W32_OBJECT_MAX, exit_safe_points, exit_max_progress);
}

/* Dispatch is real: it can retire the peer and close the very object used
 * as the traversal cursor. Also exercise mutexes whose ownership is their
 * final reference, so the constant-time unlink path actually frees them. */
static struct proc_thread *exit_reaped;
static struct w32_object *exit_cursor, *exit_successor, *exit_file;
static unsigned exit_dispatch;
static void exit_reap_and_close(void)
{
    CHECK(host_flags & 0x200);
    if (++exit_dispatch != 2) return; /* after the first 32 object visits */
    CHECK(exit_cursor->refs == 3 && exit_successor->refs == 2);
    CHECK(exit_file->refs == 1 && model_file_refs == 1);
    w32_release(exit_file); exit_file = 0;
    CHECK(!model_file_refs); /* file retirement was not deferred by a cursor */
    w32_release(exit_cursor); /* the iterator's retained cursor stays alive */
    w32_release(exit_successor); /* real death below unlinks the successor */
    threads[exit_reaped->slot] = 0;
    w32_thread_objects_cleanup(exit_reaped);
    kfree(exit_reaped); exit_reaped = 0;
}
static void test_exit_threads_dispatch(void)
{
    struct process *p;
    struct proc_thread *t = object_process(proc_supervisor(), &p);
    g_current = t->task; t->task->state = T_RUNNING;
    unsigned slot = 0;
    while (proc_thread_slot(slot)) slot++;
    CHECK(slot < CIUKI_THREAD_MAX);
    exit_reaped = kzalloc(sizeof(*exit_reaped)); CHECK(exit_reaped);
    exit_reaped->process = p; exit_reaped->tid = next_tid++; exit_reaped->slot = slot;
    CHECK(!w32_thread_objects_init(exit_reaped)); threads[slot] = exit_reaped;
    uint32_t tid = exit_reaped->tid;
    for (unsigned i = 0; i < 130; i++) {
        struct w32_object *o = w32_object_new(W32_OBJ_MUTEX); CHECK(o);
        o->u.mutex.owner = tid; o->u.mutex.recursion = 1;
        /* At the first slice boundary: 129..98 retired, cursor 97,
         * successor 96. These two have an extra external reference. */
        if (i == 97) { exit_cursor = o; w32_retain(o); }
        if (i == 96) { exit_successor = o; w32_retain(o); }
        o->name = w32_alloc(261 * 2); CHECK(o->name);
        for (unsigned j = 0; j < 260; j++) o->name[j] = 'x';
    }
    exit_file = w32_object_new(W32_OBJ_FILE); CHECK(exit_file);
    exit_file->u.file.description = &model_file; model_file_refs++;
    exit_dispatch = 0;
    on_preempt_point = exit_reap_and_close;
    struct ciuki_w32_system_args a = { .action = W32_S_EXIT_THREADS, .value = 0x2a };
    CHECK(!w32_system_call(t, &a) && !a.error && a.result == 1 && !a.extra);
    on_preempt_point = 0;
    CHECK(!exit_reaped && exit_dispatch >= 3);
    for (struct w32_object *o = w32_objects; o; o = o->next)
        CHECK(o->type != W32_OBJ_MUTEX || o->u.mutex.owner != tid);
    stop_collect(p);
    puts("w32 exit dispatch: peer reaped, retained cursor closed, successor removed, named owner-only mutexes retired, file close not deferred PASS");
}

/* fx-gtad3d round 3 (item 2): a process ended while threads are inside
 * calls names each call (T23 boot 187: three GTA III threads entered calls
 * during a lease revoke and never returned; nothing in the log named the
 * calls). The production begin/end hooks set and clear the call in
 * progress; w32_process_stopping writes the records for a forced stop only,
 * before the threads are interrupted. */
static unsigned stop_thread_records, stop_lines;
static uint8_t stop_kstack[3][KSTACK_SIZE] __attribute__((aligned(16)));
static char stop_thread_line[4][512];
static char stop_line[24][256];   /* fx-gtad3d round 4: every [win32] stop- record */
static void stop_thread_klog(const char *line)
{
    if (strncmp(line, "[win32] stop-", 13)) return;
    if (stop_lines < 24) snprintf(stop_line[stop_lines], sizeof(stop_line[0]), "%s", line);
    stop_lines++;
    if (strncmp(line, "[win32] stop-thread ", 20)) return;
    if (stop_thread_records < 4) memcpy(stop_thread_line[stop_thread_records], line, sizeof(stop_thread_line[0]));
    stop_thread_records++;
}
/* The stop record of TID that contains every NEEDLE (NULL-terminated). */
static const char *stop_find(const char *prefix, uint32_t tid, const char *const *needles)
{
    char key[24]; snprintf(key, sizeof(key), " tid=%u ", tid);
    for (unsigned i = 0; i < stop_lines && i < 24; i++) {
        if (strncmp(stop_line[i], prefix, strlen(prefix)) || !strstr(stop_line[i], key)) continue;
        bool all = true;
        for (unsigned k = 0; needles[k]; k++) all = all && strstr(stop_line[i], needles[k]);
        if (all) return stop_line[i];
    }
    return NULL;
}
static void test_stop_report(void)
{
    struct process *p;
    struct proc_thread *t = object_process(proc_supervisor(), &p);
    g_current = t->task; t->task->state = T_RUNNING;
    CHECK(ua_range(p->memory, 0x401000, 1, PROT_READ | PROT_EXEC));
    struct proc_thread *worker[3];
    for (unsigned i = 0; i < 3; i++) {
        struct ciuki_w32_thread th = { .entry = 0x401000, .trampoline = 0x401000 };
        CHECK(!create_thread(t, &th) && th.tid);
        worker[i] = proc_thread_find(p, th.tid); CHECK(worker[i]);
    }
    /* The native hooks: WaitOnAddress (call 23) set and cleared. */
    struct task *caller = g_current;
    g_current = worker[0]->task;
    struct trap_frame tf = { .eax = CIUKI_SYS_WAIT_WORD, .ebx = 0x709a40dc, .ecx = 7 };
    uint64_t start, blocked;
    w32_native_call_begin(&tf, &start, &blocked);
    CHECK(worker[0]->task->w32_in_call && worker[0]->task->w32_call_op == W32_NATIVE_DIAGNOSTIC &&
          worker[0]->task->w32_call_action == CIUKI_SYS_WAIT_WORD && worker[0]->task->w32_call_words[0] == 0x709a40dc);
    w32_native_call_end(CIUKI_SYS_WAIT_WORD, start, blocked);
    CHECK(!worker[0]->task->w32_in_call);
    /* Worker 0 blocked in WaitForSingleObject(handle 0x2c, INFINITE) for 5 s;
     * worker 1 waits for a critical section worker 0 owns (round 4); worker 2
     * runs user code (round 4: named, with its code). */
    w32_native_call_begin(&tf, &start, &blocked);   /* the same thread, now a wait */
    g_current = caller;
    struct task *k = worker[0]->task;
    k->w32_call_op = W32_WAIT; k->w32_call_action = 0;
    k->w32_call_words[0] = 1; k->w32_call_words[1] = 0x2c; k->w32_call_words[2] = 0xffffffffu; k->w32_call_words[3] = 0;
    k->w32_call_since = w32_now(); worker[0]->in_syscall = true; k->state = T_BLOCKED;
    /* fx-gtad3d round 4 (item 3): RTL_CRITICAL_SECTION {DebugInfo, LockCount,
     * RecursionCount, OwningThread, ...} with its debug block's back pointer
     * (ntdll critical.c debug_block); worker 1 waits on &OwningThread for
     * worker 0's tid (RtlEnterCriticalSection's wait_word). */
    struct ciuki_w32_vm vm = { .bytes = 4096, .flags = W32_MEM_RESERVE | W32_MEM_COMMIT, .protect = W32_PAGE_READWRITE };
    CHECK(!w32_vm_alloc(p->memory, &vm));
    uint32_t cs = vm.address + 0x100, debug = vm.address + 0x200;
    uint32_t section[6] = { debug, (uint32_t)-2, 1, worker[0]->tid, 0, 0 }, block[2] = { 0xc1050000u, cs };
    CHECK(!ua_write(p->memory, cs, section, sizeof(section)) && !ua_write(p->memory, debug, block, sizeof(block)));
    /* Each worker entered the kernel from user mode at its entry (the user
     * frame at the top of its kernel stack, as task.c prepares it). */
    void *saved_kstack[3]; bool saved_user[3];
    for (unsigned i = 0; i < 3; i++) {
        struct task *w = worker[i]->task;
        saved_kstack[i] = w->kstack; saved_user[i] = w->user;
        w->kstack = stop_kstack[i]; w->user = true;
        struct trap_frame *uf = (struct trap_frame *)(stop_kstack[i] + KSTACK_SIZE - sizeof(*uf));
        *uf = (struct trap_frame){ .eip = 0x401000, .cs = 0x1b, .user_esp = vm.address + 0x800, .user_ss = 0x23 };
    }
    /* The PEB loader list names the image of 0x401000 (LDR_DATA_TABLE_ENTRY:
     * links, DllBase at 0x18, BaseDllName at 0x2c), as ntdll keeps it. */
    const struct ua_extent *image = ua_find(p->memory, 0x401000);
    CHECK(image && image->kind == UA_W32 && image->w32_type == W32_MEM_IMAGE && p->w32_peb);
    uint32_t ldr = vm.address + 0x300, entry = vm.address + 0x340, name = vm.address + 0x3a0;
    uint32_t ldr_data[4] = { 0x28, 1, 0, entry }, entry_data[13] = { ldr + 12, ldr + 12 };
    entry_data[6] = image->w32_allocation; entry_data[11] = 16 | (18u << 16); entry_data[12] = name;
    const uint16_t gta3[8] = { 'g','t','a','3','.','e','x','e' };
    uint32_t saved_ldr = 0; CHECK(!ua_read(p->memory, &saved_ldr, p->w32_peb + 12, 4));
    CHECK(!ua_write(p->memory, ldr, ldr_data, sizeof(ldr_data)) && !ua_write(p->memory, ldr + 16, (uint32_t[]){ entry }, 4) &&
          !ua_write(p->memory, entry, entry_data, sizeof(entry_data)) && !ua_write(p->memory, name, gta3, sizeof(gta3)) &&
          !ua_write(p->memory, p->w32_peb + 12, &ldr, 4));
    struct task *waiter = worker[1]->task;
    waiter->w32_call_op = W32_NATIVE_DIAGNOSTIC; waiter->w32_call_action = CIUKI_SYS_WAIT_WORD;
    waiter->w32_call_words[0] = cs + 12; waiter->w32_call_words[1] = worker[0]->tid;
    waiter->w32_call_words[2] = waiter->w32_call_words[3] = 0;
    waiter->w32_call_since = w32_now(); waiter->w32_in_call = true; worker[1]->in_syscall = true; waiter->state = T_BLOCKED;
    g_ticks += 5000;
    on_klog_line = stop_thread_klog;
    w32_process_stopping(p, 0);                     /* a normal exit: no record */
    CHECK(!stop_thread_records);
    CHECK(host_flags & 0x200u);
    stop_find_irq_on = 0;
    w32_process_stopping(p, 9);                     /* End Task */
    on_klog_line = 0;
    CHECK(stop_thread_records == 3 && stop_lines <= 24);
    /* Round 5 (review r1 finding 9): the owner was looked up with IF clear. */
    CHECK(!stop_find_irq_on);
    CHECK(stop_find("[win32] stop-thread ", worker[0]->tid, (const char *const[]){
          " state=blocked call=Wait:", " call_ms=5000", " args=00000001:0000002c:ffffffff:00000000", " holder=none#0", NULL}));
    /* Round 4: the waited address's place, the section's owner and state. */
    char lock[24], owner[24]; snprintf(lock, sizeof(lock), " lock=%08x ", cs); snprintf(owner, sizeof(owner), " owner_tid=%u ", worker[0]->tid);
    CHECK(stop_find("[win32] stop-thread ", worker[1]->tid, (const char *const[]){" call=WaitOnAddress:", NULL}));
    CHECK(stop_find("[win32] stop-site ", worker[1]->tid, (const char *const[]){" kind=wait module=private ", " offset=10c", NULL}));
    CHECK(stop_find("[win32] stop-lock ", worker[1]->tid, (const char *const[]){lock, owner, " state=blocked ", " recursion=1 ", " verified=1", NULL}));
    /* Each thread's user instruction pointer (its entry, 0x401000, here). */
    char eip_offset[24]; snprintf(eip_offset, sizeof(eip_offset), " offset=%x", 0x401000 - image->w32_allocation);
    for (unsigned i = 0; i < 3; i++)
        CHECK(stop_find("[win32] stop-site ", worker[i]->tid, (const char *const[]){" kind=eip module=gta3.exe ", eip_offset, NULL}));
    /* Round 4: a thread in user code is named (T23 boot 190, tid 90). */
    CHECK(stop_find("[win32] stop-thread ", worker[2]->tid, (const char *const[]){" call=none", NULL}));
    /* A word that is no critical section names no owner. */
    stop_lines = stop_thread_records = 0;
    waiter->w32_call_words[0] = vm.address + 0x400; waiter->w32_call_words[1] = 0x223;
    on_klog_line = stop_thread_klog;
    w32_process_stopping(p, 9);
    on_klog_line = 0;
    CHECK(stop_find("[win32] stop-site ", worker[1]->tid, (const char *const[]){" kind=wait module=private ", " offset=400", NULL}));
    for (unsigned i = 0; i < stop_lines && i < 24; i++) CHECK(strncmp(stop_line[i], "[win32] stop-lock ", 18));
    /* Round 5 (review r1 finding 8): a key in a mapped view is named
     * "mapped" (the copy reads only the literal's 7 bytes; ASan checks). */
    struct ua_extent *view = (struct ua_extent *)ua_find(p->memory, vm.address + 0x400);
    CHECK(view && view->kind == UA_W32 && view->w32_type == W32_MEM_PRIVATE);
    view->w32_type = W32_MEM_MAPPED;
    stop_lines = stop_thread_records = 0;
    on_klog_line = stop_thread_klog;
    w32_process_stopping(p, 9);
    on_klog_line = 0;
    view->w32_type = W32_MEM_PRIVATE;
    CHECK(stop_find("[win32] stop-site ", worker[1]->tid, (const char *const[]){" kind=wait module=mapped ", " offset=400", NULL}));
    p->w32->exit_reason = W32_EXIT_NORMAL;
    k->w32_in_call = false; worker[0]->in_syscall = false; k->state = T_READY;
    waiter->w32_in_call = false; worker[1]->in_syscall = false; waiter->state = T_READY;
    for (unsigned i = 0; i < 3; i++) { worker[i]->task->kstack = saved_kstack[i]; worker[i]->task->user = saved_user[i]; }
    CHECK(!ua_write(p->memory, p->w32_peb + 12, &saved_ldr, 4));
    stop_collect(p);
    g_current = &controller;
    puts("w32 stop-thread: an ended process names each thread's call in progress (call, duration, arguments, holder), its code and waited address (module+offset), a critical section's owner, and threads in user code; normal exits write nothing; owner looked up with IF clear; mapped views named PASS");
}
