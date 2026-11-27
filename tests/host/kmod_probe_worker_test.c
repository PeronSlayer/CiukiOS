/* fx-kmod K2, lane unbind: the render3d probe worker's exit request and join
 * (docs/design/kernel-modules.md KM10.4 step 4.3, KM10.7 "Stacks", KM10.7.1
 * "render3d probe worker tasks"), through the production
 * render3d_probe_worker.h. The worker runs on its own ucontext stack: a wait
 * whose predicate is false parks it and returns to the test, which plays the
 * scheduler (the idle task runs only when the test lets it). Before K2 the
 * worker waited for ever for a desktop frame, so after a settled stop a task
 * kept running module text and the unload's stack scan refused the module.
 * Build: scripts/test/host_kmod_tests.sh (lane k2-unbind). SPDX-License-Identifier: GPL-2.0-only */
#define _XOPEN_SOURCE 700
#include <ucontext.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include "../../src/kernel/drivers/video/render3d_probe_worker.h"

static unsigned failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

/* ---- the scheduler model ---- */
struct task *g_current;
static struct task test_task = {.state = T_RUNNING}, worker_task;
static ucontext_t test_context, worker_context;
static unsigned char worker_stack[256 * 1024];
static void (*worker_fn)(void *);
static bool worker_created, worker_parked, worker_returned;
static unsigned creates, starts, reaps, wakes, sleeps;
static uint64_t clock_us;
static char log_text[16384];
static size_t log_used;
void klog(const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt);
    int n = vsnprintf(log_text + log_used, sizeof(log_text) - log_used, fmt, ap);
    va_end(ap);
    if (n > 0 && (size_t)n < sizeof(log_text) - log_used - 1) { log_used += (size_t)n; log_text[log_used++] = '\n'; log_text[log_used] = 0; }
}
static void worker_trampoline(void)
{
    worker_fn(0);
    worker_returned = true;
    worker_task.state = T_ZOMBIE;         /* task_exit: a zombie until reaped */
    g_current = &test_task;
}
struct task *task_create_kernel(const char *name, void (*fn)(void *), void *arg, enum task_prio prio)
{
    (void)arg;
    CHECK(!worker_created || worker_task.state == T_DEAD);
    CHECK(prio == P_IDLE && !strcmp(name, "3d-probe"));
    memset(&worker_task, 0, sizeof(worker_task)); worker_task.state = T_READY;
    worker_fn = fn; worker_created = true; worker_parked = false; worker_returned = false; creates++;
    CHECK(!getcontext(&worker_context));
    worker_context.uc_stack.ss_sp = worker_stack; worker_context.uc_stack.ss_size = sizeof(worker_stack);
    worker_context.uc_link = &test_context;
    makecontext(&worker_context, worker_trampoline, 0);
    return &worker_task;
}
void task_start(struct task *t) { CHECK(t == &worker_task); starts++; }
void task_reap(struct task *t)
{
    CHECK(t == &worker_task && t->state == T_ZOMBIE && t != g_current);
    t->state = T_DEAD; reaps++;
}
/* One slice of the idle worker: it runs until it waits with a false
 * predicate, sleeps, or returns. */
static void run_worker(void)
{
    if (!worker_created || worker_returned || worker_task.state == T_DEAD) return;
    g_current = &worker_task; worker_parked = false;
    CHECK(!swapcontext(&test_context, &worker_context));
    g_current = &test_task;
}
static void park(void) { worker_parked = true; CHECK(!swapcontext(&worker_context, &test_context)); }
bool kwait_wait_until(struct kwait *q, kwait_cond_fn cond, void *arg, uint64_t deadline)
{
    (void)q; (void)deadline;
    CHECK(g_current == &worker_task);
    while (!cond(arg)) park();
    return true;
}
void kwait_init(struct kwait *q) { memset(q, 0, sizeof(*q)); }
void kwait_wake_all(struct kwait *q) { (void)q; wakes++; }
/* The test's sleep is a tick in which the idle worker may run; the worker's
 * own sleep gives the processor back. */
void task_sleep_ms(uint32_t ms)
{
    sleeps++; clock_us += 1000u * ms;
    if (g_current == &worker_task) park(); else run_worker();
}
void task_yield(void) { }   /* a hint: the qualification's checkpoints do not give the processor away here */
static unsigned prepares, prepared_calls;
int fbdev_render3d_prepare(uint32_t generation) { (void)generation; prepares++; return 0; }
void fbdev_render3d_prepared(void) { prepared_calls++; }

/* ---- the owner (a family's 3D owner, as mach64_3d_owner.c uses the header) ---- */
static unsigned runs;
static uint32_t ran_generation;
static bool run_blocks;           /* the qualification run sleeps until released */
static uint64_t now(void *ctx) { (void)ctx; return clock_us; }
static void qualification(void *arg)
{
    (void)arg; runs++; ran_generation = bg.generation;
    while (run_blocks) task_sleep_ms(1);
}
/* The owner's settled stop (under the presenter: no wait) and the module's
 * exit (may sleep), as the families' wrappers call them. */
static int owner_stop(int result) { if (!result) (void)bg_exit_request(); return result; }
static int module_exit_join(void) { return bg_join(1000); }

static void reset(void)
{
    if (worker_created && worker_task.state == T_ZOMBIE) { bg.finished = true; bg_reap(); }
    memset(&bg, 0, sizeof(bg));
    worker_created = worker_parked = worker_returned = false; run_blocks = false;
    creates = starts = reaps = wakes = sleeps = runs = prepares = prepared_calls = 0;
    ran_generation = 0; log_used = 0; log_text[0] = 0; g_current = &test_task;
}
static bool queued(uint32_t generation)
{
    bool q = bg_queue("fake", generation, qualification, 0, now, 0);
    run_worker();                     /* the idle task reaches its wait and parks */
    return q;
}

/* 1. The unbind: the settled stop asks the waiting worker to leave; the
 *    display class's join outside the presenter lets it run; the module's
 *    exit reaps it. No qualification runs, no task is left. */
static void exit_request_test(void)
{
    reset();
    CHECK(queued(5) && worker_parked && bg.phase == BG_WAITING && !runs);
    CHECK(!owner_stop(0) && bg.phase == BG_EXIT && wakes >= 1);
    CHECK(!bg_exit_request());        /* one request; a second finds no waiting worker */
    run_worker();                     /* the idle task takes the request and returns */
    CHECK(worker_returned && worker_task.state == T_ZOMBIE && bg.phase == BG_STOPPED && bg.finished && !runs);
    CHECK(strstr(log_text, "[3d] probe result=blocked reason=stopped error=-125 marker=unarmed"));
    CHECK(!prepares && !prepared_calls);
    CHECK(!module_exit_join() && reaps == 1 && !bg.task && worker_task.state == T_DEAD);
    puts("PASS kmod probe worker: a settled stop asks the waiting worker to leave (no wait under the presenter); "
         "the worker returns without running (reason=stopped); the module's exit joins and reaps it");
}
/* 2. A transient stop refusal keeps the worker queued (reversible phase). */
static void refused_stop_test(void)
{
    reset();
    CHECK(queued(5));
    CHECK(owner_stop(-EBUSY) == -EBUSY && bg.phase == BG_WAITING && worker_parked);
    bg_presented(5); run_worker();
    CHECK(runs == 1 && ran_generation == 5 && bg.finished && !strstr(log_text, "reason=stopped"));
    puts("PASS kmod probe worker: a refused stop leaves the worker queued; the qualification runs at the desktop frame");
}
/* 3. A stop followed by a start (mode change, recovery): the owner's next
 *    desktop frame withdraws the request the worker had not taken, and the
 *    worker continues exactly as before K2: same generation, it runs; a new
 *    generation, mode_changed. */
static void withdraw_test(void)
{
    reset();
    CHECK(queued(5) && !owner_stop(0) && bg.phase == BG_EXIT);
    bg_presented(5);                  /* recovery: the same generation draws again */
    CHECK(bg.phase == BG_WAITING && bg.ready);
    run_worker();
    CHECK(runs == 1 && ran_generation == 5 && !strstr(log_text, "reason=stopped") && bg.phase == BG_RUNNING);
    CHECK(!module_exit_join() && reaps == 1);
    reset();
    CHECK(queued(5) && !owner_stop(0));
    bg_presented(6);                  /* mode change: the new mode's first frame */
    run_worker();
    CHECK(!runs && strstr(log_text, "result=blocked reason=mode_changed") && !strstr(log_text, "reason=stopped"));
    CHECK(!module_exit_join() && reaps == 1);
    puts("PASS kmod probe worker: a desktop frame after the stop withdraws the request: recovery runs the "
         "qualification, a mode change blocks it with mode_changed, as before the exit request");
}
/* 4. The owner queues again while the request is pending and the idle task
 *    has not run: the worker is kept with the new parameters. */
static void requeue_test(void)
{
    reset();
    CHECK(queued(5) && !owner_stop(0));
    CHECK(bg_queue("fake", 7, qualification, 0, now, 0) && bg.phase == BG_WAITING && creates == 1);
    CHECK(strstr(log_text, "worker=kept"));
    bg_presented(7); run_worker();
    CHECK(runs == 1 && ran_generation == 7);
    CHECK(!module_exit_join() && reaps == 1);
    /* The worker took the request first: the queue refuses (as a queue
     * beside a live worker always did) and the join reaps the stopped one. */
    reset();
    CHECK(queued(5) && !owner_stop(0));
    run_worker();
    CHECK(bg.phase == BG_STOPPED && bg.finished);
    CHECK(bg_queue("fake", 7, qualification, 0, now, 0) && creates == 2 && reaps == 1);   /* reaped, a new task */
    bg_presented(7); run_worker();
    CHECK(runs == 1 && ran_generation == 7 && !module_exit_join() && reaps == 2);
    puts("PASS kmod probe worker: a queue while the request is untaken keeps the worker (worker=kept); "
         "after the worker left, the old task is reaped and a new one queued");
}
/* 5. A worker already running its qualification is not interrupted (its run
 *    is bounded by the probe budget, and the owner's stop refuses while it is
 *    active). The join is bounded: it reports -ETIMEDOUT with the task kept,
 *    which the unload's task scan then finds; once the run ends the join
 *    succeeds. */
static void running_join_test(void)
{
    reset();
    run_blocks = true;
    CHECK(queued(5)); bg_presented(5); run_worker();
    CHECK(runs == 1 && bg.phase == BG_RUNNING && worker_parked && !worker_returned);
    CHECK(!bg_exit_request());
    unsigned before = sleeps;
    CHECK(module_exit_join() == -ETIMEDOUT && bg.task == &worker_task && !reaps && sleeps - before >= 1000);
    run_blocks = false;
    CHECK(!module_exit_join() && reaps == 1 && !bg.task);
    puts("PASS kmod probe worker: a running qualification is not interrupted; the join is bounded "
         "(-ETIMEDOUT, task kept for the scan) and reaps once the run ends");
}
/* 6. No worker: nothing to ask, nothing to join. */
static void idle_test(void)
{
    reset();
    CHECK(!bg_exit_request() && !module_exit_join() && !reaps && !creates);
    puts("PASS kmod probe worker: no worker, no request, the join returns at once");
}
int main(void)
{
    g_current = &test_task;
    exit_request_test(); refused_stop_test(); withdraw_test(); requeue_test(); running_join_test(); idle_test();
    printf("kmod probe worker: %u failures\n", failures);
    return failures ? 1 : 0;
}
