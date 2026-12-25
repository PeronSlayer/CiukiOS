/* Production scheduler + sleeping mutexes; only CPU/context boundaries faked.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/process.h>
#define HOST_SYNC_TIMERS
#define main latency_fixture_main
#include "kernel_latency_test.c"
#undef main
#include <setjmp.h>
#define ktime_cycles sync_unused_cycles
#include "../../src/kernel/core/sync.c"
#undef ktime_cycles
static void timer_fixture_reset(void)
{
    timer_root=timer_first=timer_due_head=timer_due_tail=0;
    memset(&timer_stats,0,sizeof(timer_stats));deferred_fn=0;
}
#define P2V(p) ((void *)(uintptr_t)(p))
#define V2P(p) ((uint32_t)(uintptr_t)(p))
#include "../../src/kernel/fs/fs_port.h"
bool g_cpu_tsc;
static unsigned cycle_records;
void klog(const char *fmt, ...) { if (strstr(fmt,"donation_cycle")) cycle_records++; }
static struct kmutex locks[2];
static struct task middle;
static unsigned stage, scenario;
static unsigned inversion_priority;
static jmp_buf cancelled;

static void priority_reset(void)
{
    reset(); waiters=0; held=0; owned_queues=0; propagating=false; cycle_records=0; dependents=0;
    normal.state=hog.state=ui.state=T_BLOCKED;
    middle=(struct task){.id=5,.generation=1,.prio=P_NORMAL,.state=T_BLOCKED};
    strcpy(middle.name,"middle");ui.all_next=&middle;
    kmutex_init(&locks[0]);kmutex_init(&locks[1]);
}
static void running(struct task *t)
{
    if (t->state==T_READY) rq_remove(t);
    t->state=T_RUNNING;g_current=t;priority_init(t);
}
static void park(void) { g_current->state=T_BLOCKED;g_current->wake_tick=0;schedule(); }
static void input_and_io(void)
{
    priority_reset(); task_start(&normal); task_start(&ui);
    task_focus(&normal); CHECK(normal.base_priority==9 && normal.effective_priority==9);
    task_input_delivered(&ui);CHECK(!ui.input_priority);
    task_input_delivered(&normal);CHECK(normal.effective_priority==11 && normal.input_expiry==20);
    schedule();CHECK(g_current==&normal);
    for(unsigned i=0;i<10;i++)run_tick(0);
    task_input_delivered(&normal);CHECK(normal.effective_priority==11 && normal.input_expiry==30);
    for(unsigned i=0;i<19;i++)run_tick(0);
    CHECK(normal.input_priority==11);run_tick(0);CHECK(normal.effective_priority==9);
    task_input_delivered(&normal);task_focus(&ui);
    CHECK(normal.base_priority==7 && !normal.input_priority && normal.effective_priority==7);
    CHECK(scheduler_stats.input_granted==3 && scheduler_stats.input_expired==2);
    task_focus(0);normal.state=T_BLOCKED;
    task_io_completed(&normal);CHECK(normal.io_priority==8 && normal.io_ticks==10);
    task_start(&normal);running(&normal);
    for(unsigned i=0;i<9;i++)run_tick(0);
    CHECK(normal.io_priority==8);run_tick(0);
    CHECK(!normal.io_priority && normal.effective_priority==7 && scheduler_stats.io_expired==1);
    task_io_completed(&normal);CHECK(scheduler_stats.io_granted==1); /* polling */
    priority_reset();task_focus(&normal);g_ticks=UINT64_MAX-10;
    task_input_delivered(&normal);
    for(unsigned i=0;i<19;i++)run_tick(0);
    CHECK(normal.input_priority==11);run_tick(0);CHECK(!normal.input_priority);
    priority_reset();task_input_delivered(&ui);
    CHECK(ui.focused && ui.input_priority==11); /* shell/internal window */
    puts("f0-45 input: focus base 9, +2 refresh/20ms expiry/focus loss; I/O +1/10 running ticks/no polling PASS");
}
static void input_forwarding(void)
{
    priority_reset(); task_focus(&ui);
    task_input_forward(&middle,&normal); CHECK(!normal.input_priority);
    task_input_forward(&ui,&normal);
    CHECK(normal.base_priority==7 && normal.input_priority==9 && normal.input_expiry==20);
    for (unsigned i=0;i<19;i++) run_tick(0);
    CHECK(normal.input_forwarded); run_tick(0);
    CHECK(!normal.input_priority && !normal.input_forwarded && !input_proxy);
    task_input_forward(&ui,&normal); task_focus(&middle);
    CHECK(!normal.input_priority && !normal.input_expiry && !input_proxy);
    task_input_forward(&middle,&normal); task_input_withdraw(&normal);
    CHECK(normal.base_priority==7 && !normal.input_priority && !input_proxy);
    puts("F1-87 D forwarded input: focused source only, base7 unchanged, 20ms expiry and native/DOS focus withdrawal PASS");
}
static struct kwait completion;
static bool completed;
static bool completion_ready(void *arg) { (void)arg;return completed; }
static void complete_hook(void)
{
    CHECK(g_current==&idle);
    kwait_wake_io(&completion);CHECK(normal.state==T_BLOCKED && !normal.io_priority);
    completed=true;kwait_wake_io(&completion);
    CHECK(normal.state==T_READY && normal.io_priority==8);
    kwait_wake_io(&completion);CHECK(scheduler_stats.io_granted==1);
    latency_switch_hook=0;schedule();CHECK(g_current==&normal);
}
static void completion_test(void)
{
    priority_reset();kwait_init(&completion);completed=false;running(&normal);
    latency_switch_hook=complete_hook;
    CHECK(kwait_wait_until(&completion,completion_ready,0,10));
    CHECK(!waiters && scheduler_stats.io_granted==1 && scheduler_stats.wakeups==1);
    puts("f0-45 completion: production wait, false IRQ predicate, one wake/boost, repeated wake ignored PASS");
}
static void inversion_hook(void)
{
    uint32_t switched_flags=flags;flags=0x200;
    if(stage==0) {
        CHECK(g_current==&normal && normal.effective_priority==inversion_priority);
        stage=1;
        CHECK(kmutex_lock_until(&locks[1],100));
        CHECK(stage==2 && g_current==&normal);
        kmutex_unlock(&locks[1]);kmutex_unlock(&locks[0]);
        CHECK(normal.effective_priority==7);
        stage=3;park();CHECK(g_current==&hog);
    } else if(stage==1) {
        CHECK(g_current==&middle && middle.effective_priority==inversion_priority);
        CHECK(ui.effective_priority==9 && ui.state==T_READY);
        if(inversion_priority==SCHED_DEVICE)cycles+=500;
        stage=2;kmutex_unlock(&locks[1]);CHECK(middle.effective_priority==7);park();
        CHECK(g_current==&normal);
    }
    flags=switched_flags;
}
static void inversion_test(void)
{
    for(unsigned service=0;service<2;service++) {
    priority_reset();running(&normal);kmutex_lock(&locks[0]);normal.state=T_BLOCKED;
    running(&middle);kmutex_lock(&locks[1]);middle.state=T_BLOCKED;
    task_start(&normal);task_start(&middle);task_start(&ui);
    inversion_priority=service ? SCHED_DEVICE : SCHED_HIGH;
    task_set_class(&hog,service ? P_DEVICE : P_HIGH);running(&hog);stage=0;latency_switch_hook=inversion_hook;
    CHECK(kmutex_lock_until(&locks[0],100));
    CHECK(stage==3 && g_current==&hog && !waiters);
    kmutex_unlock(&locks[0]);CHECK(!held);
    if(service)CHECK(device_cpu_total>=500); /* debit inherited service before unlock */
    }
    puts("f0-45 inversion: high -> low -> middle inherit 13/24, competitor 9 bypassed, unlock withdrawal/service debit PASS");
}
static void withdrawal_hook(void)
{
    uint32_t switched_flags=flags;flags=0x200;
    CHECK(g_current==&normal && normal.effective_priority==13);
    if(scenario==1) {
        ksync_task_exit(&hog);hog.state=T_ZOMBIE;
        CHECK(normal.effective_priority==7 && !waiters && !locks[0].wait.head);
        latency_switch_hook=0;longjmp(cancelled,1);
    }
    if(scenario==2) {
        ksync_task_exit(&normal);normal.state=T_ZOMBIE;
        CHECK(!normal.preempt_holds && !locks[0].owner);
    } else {
        for(unsigned i=0;i<3;i++)run_tick(0);
        CHECK(hog.state==T_READY && normal.effective_priority==7 && !hog.waiting_on);
    }
    latency_switch_hook=0;schedule();CHECK(g_current==&hog);
    flags=switched_flags;
}
static void withdrawal_tests(void)
{
    for(scenario=0;scenario<3;scenario++) {
        priority_reset();running(&normal);kmutex_lock(&locks[0]);normal.state=T_BLOCKED;
        task_start(&normal);task_set_class(&hog,P_HIGH);running(&hog);
        latency_switch_hook=withdrawal_hook;
        if(setjmp(cancelled)) { CHECK(scenario==1);continue; }
        bool acquired=kmutex_lock_until(&locks[0],3);
        CHECK(acquired==(scenario==2) && !waiters);
        if(acquired)kmutex_unlock(&locks[0]);
        else {running(&normal);kmutex_unlock(&locks[0]);}
    }
    puts("f0-45 donation: timeout withdraws before waiter resumes, cancellation unlinks stack, owner death wakes/retires locks PASS");
}
static void cycle_hook(void)
{
    uint32_t switched_flags=flags;flags=0x200;
    if(stage==0) {
        CHECK(g_current==&normal);stage=1;
        CHECK(!kmutex_lock_until(&locks[0],2));
        CHECK(cycle_records==1 && !normal.waiting_on);
        kmutex_unlock(&locks[1]);stage=2;park();
    } else if(stage==1) {
        CHECK(g_current==&idle);stage=10;run_tick(0);run_tick(0);schedule();
    }
    flags=switched_flags;
}
static void cycle_test(void)
{
    priority_reset();task_set_class(&hog,P_HIGH);
    running(&hog);kmutex_lock(&locks[0]);hog.state=T_BLOCKED;
    running(&normal);kmutex_lock(&locks[1]);normal.state=T_BLOCKED;task_start(&normal);
    running(&hog);stage=0;latency_switch_hook=cycle_hook;
    CHECK(kmutex_lock_until(&locks[1],10));
    CHECK(stage==2 && cycle_records==1 && !waiters);
    kmutex_unlock(&locks[1]);kmutex_unlock(&locks[0]);
    puts("f0-45 cycle: protected record, no cyclic donation, timed wait progresses and recovers PASS");
}
static fs_lock fifo;
static void fifo_hook(void)
{
    if(stage) return;
    uint32_t saved=flags;flags=0x200;stage=1;
    CHECK(g_current==&normal && normal.effective_priority==13 && fifo.wait.owner==&normal);
    CHECK(fifo.serving==0 && fifo.next==2);
    if(scenario) {ksync_task_exit(&normal);normal.state=T_ZOMBIE;}
    else fs_lock_drop(&fifo);
    CHECK(normal.effective_priority==7 && fifo.serving==1 && !fifo.held);
    CHECK(!fs_lock_try_take(&fifo)); /* an unserved ticket cannot be overtaken */
    if(!scenario)normal.state=T_BLOCKED;
    schedule();CHECK(g_current==&hog);flags=saved;
}
static void fifo_test(void)
{
    for(scenario=0;scenario<2;scenario++) {
        priority_reset();fs_lock_init(&fifo);running(&normal);fs_lock_take(&fifo);
        normal.state=T_BLOCKED;task_start(&normal);task_start(&ui);
        task_set_class(&hog,P_HIGH);running(&hog);stage=0;latency_switch_hook=fifo_hook;
        fs_lock_take(&fifo);
        CHECK(fifo.serving==1 && fifo.next==2 && fifo.wait.owner==&hog && !waiters);
        fs_lock_drop(&fifo);CHECK(fifo.serving==2 && !owned_queues);
    }
    puts("f0-45 FIFO fs_lock: holder inherits 13, ticket order/try-lock retained, unlock and owner-death withdrawal PASS");
}
static uint32_t ticket_base;
static void fifo_cancel_hook(void)
{
    uint32_t saved=flags;flags=0x200;
    if(stage==0) {
        CHECK(g_current==&normal);stage=1;
        normal.state=T_READY;rq_push(&normal);running(&middle);
        fs_lock_take(&fifo);
        CHECK(stage==2 && g_current==&middle && fifo.serving==ticket_base+1u);
        fs_lock_drop(&fifo);latency_switch_hook=0;longjmp(cancelled,1);
    } else if(stage==1) {
        CHECK(g_current==&normal && fifo.next==ticket_base+3u);
        ksync_task_exit(&hog);hog.state=T_ZOMBIE;
        CHECK(fifo.next==ticket_base+2u && normal.effective_priority==7);
        CHECK(fifo.wait.head && *fifo.wait.head->ticket==ticket_base+1u);
        fs_lock_drop(&fifo);CHECK(!fs_lock_try_take(&fifo));stage=2;park();
    }
    flags=saved;
}
static void fifo_cancellation(void)
{
    for(unsigned wrap=0;wrap<2;wrap++) {
        priority_reset();fs_lock_init(&fifo);ticket_base=wrap ? UINT32_MAX : 0;
        fifo.next=fifo.serving=ticket_base;
        running(&normal);fs_lock_take(&fifo);normal.state=T_BLOCKED;task_start(&normal);
        task_set_class(&hog,P_HIGH);running(&hog);stage=0;latency_switch_hook=fifo_cancel_hook;
        if(!setjmp(cancelled)) {fs_lock_take(&fifo);CHECK(false);}
        CHECK(stage==2 && fifo.serving==ticket_base+2u && fifo.next==fifo.serving);
        CHECK(!held && !waiters && !owned_queues);
    }
    puts("f0-45 FIFO cancellation: middle ticket removed, later real waiter retains order/progress, uint32 wrap PASS");
}
static void combined_load(void)
{
    priority_reset(); task_focus(&ui);audio_focus=&normal;
    task_start(&normal);task_start(&ui);task_start(&middle);task_start(&hog);schedule();
    unsigned max_input=0, max_device=0, ui_runs=0, services=0, vm_ticks=0, ordinary=0;
    uint64_t delivered=0,last_service=0;
    bool pending=false;
    for(unsigned tick=0;tick<1000;tick++) {
        if(tick%17==0) {delivered=g_ticks;pending=true;task_input_delivered(&ui);}
        if(g_current==&ui && pending) {
            unsigned delay=(unsigned)(g_ticks-delivered);if(delay>max_input)max_input=delay;
            pending=false;ui_runs++;
        }
        bool service=g_current==&hog;
        if(service) {
            if(services && g_ticks-last_service>max_device)max_device=g_ticks-last_service;
            last_service=g_ticks;services++;
        } else { ordinary++; if(g_current==&normal)vm_ticks++; }
        run_tick(0);
        if(service) { task_device_deadline(&hog,g_ticks+3);task_sleep_ms(2); }
        else if(g_current==&ui)task_sleep_ms(1);
        else kpreempt_point();
        CHECK(device_used<=4); /* admitted load, no urgent exception */
        CHECK(device_cpu_total<=4*g_tsc_per_ms);
    }
    CHECK(max_input<=10 && middle.max_wait_ticks<=100 && max_device<=4);
    CHECK(ms(stretch_max)<=2);
    CHECK(vm_ticks*10<=ordinary*8+8 && ui_runs>40 && middle.dispatches);
    CHECK(scheduler_stats.starvation_granted==scheduler_stats.starvation_expired && !middle.boosted);
    printf("f0-45 combined: input_max=%ums normal_wait=%llums audio_service_gap=%ums stretch_max=%ums device_max=4/10 vm=%u/%u ui_responses=%u dispatches=%u/%u/%u/%u wakeups=%u urgent=%u PASS\n",
        max_input,(unsigned long long)middle.max_wait_ticks,max_device,ms(stretch_max),vm_ticks,ordinary,ui_runs,
        normal.dispatches,ui.dispatches,middle.dispatches,hog.dispatches,scheduler_stats.wakeups,scheduler_stats.audio_urgent);
}
static void saturation_test(void)
{
    priority_reset();task_start(&normal);task_start(&hog);schedule();
    for(unsigned i=0;i<4;i++)run_tick(0);
    CHECK(hog.device_demoted && device_used==4);
    task_device_deadline(&hog,g_ticks);schedule();
    CHECK(g_current==&hog && scheduler_stats.audio_urgent==1);
    run_tick(0);kpreempt_point();CHECK(g_current==&normal);
    priority_reset();task_start(&normal);task_start(&hog);schedule();
    for(unsigned i=0;i<8;i++) { cycles+=500;schedule(); }
    CHECK(g_current==&normal && hog.device_demoted && !device_used);
    CHECK(device_cpu_total==4000 && scheduler_stats.budget_exhausted);
    puts("f0-45 overload: aggregate exhaustion requeues ordinary work, urgent audio dispatch served/reported (outside admission) PASS");
    puts("f0-45 short device turns: 8 x 500us without a PIT tick charge 4ms and throttle at handoff PASS");
}
/* f1-98 (R2): reservation dependencies of polling waiters (ksync_depend):
 * the holder of a drive reservation or the cache lock runs at least at the
 * highest waiter's priority, transitively, recorded, withdrawn at release,
 * at the waiter's withdrawal and at either task's exit. */
static char drive_c, cache_object, other_object;
static void reservation_inheritance_test(void)
{
    priority_reset(); task_start(&normal); task_start(&middle);
    running(&ui); CHECK(ui.effective_priority==9 && normal.effective_priority==7);
    ksync_depend(&normal,&drive_c,KSYNC_DEPEND_DRIVE);
    CHECK(ui.depends_on==&normal && normal.inherited_priority==9 && normal.effective_priority==9);
    CHECK(inherit_used==1 && inherit_events[0].from_id==ui.id && inherit_events[0].to_id==normal.id);
    CHECK(inherit_events[0].level==9 && inherit_events[0].reason==KSYNC_DEPEND_DRIVE && inherit_events[0].count==1);
    ksync_depend(&normal,&drive_c,KSYNC_DEPEND_DRIVE); /* the next poll changes nothing */
    CHECK(inherit_events[0].count==1 && dependents==&ui && !ui.depend_next);
    ui.state=T_BLOCKED; /* asleep in its request pause: still lending */
    running(&normal); ksync_depend_release(&other_object); CHECK(normal.effective_priority==9);
    ksync_depend_release(&drive_c);
    CHECK(normal.effective_priority==7 && !normal.inherited_priority && !ui.depends_on && !dependents);
    cycles+=1000; record_bytes=0; records[0]=0; g_boot.flags=CBI_F_VERBOSE; cpu_emit(); g_boot.flags=0;
    CHECK(strstr(records,"[sched] inherit from=desktop#4 to=worker#2 level=9 reason=drive count=1\n"));

    /* Transitive: desktop(9) -> middle (drive) -> worker (cache); the
     * waiter's input boost propagates and expires along the chain. */
    priority_reset(); task_start(&normal);
    running(&middle); ksync_depend(&normal,&cache_object,KSYNC_DEPEND_CACHE);
    CHECK(middle.depends_on==&normal && normal.effective_priority==7 && !inherit_used); /* no raise, no record */
    middle.state=T_BLOCKED;
    running(&ui); ksync_depend(&middle,&drive_c,KSYNC_DEPEND_DRIVE); ui.state=T_BLOCKED;
    CHECK(middle.effective_priority==9 && normal.effective_priority==9 && inherit_used==2);
    CHECK(inherit_events[1].from_id==middle.id && inherit_events[1].to_id==normal.id &&
          inherit_events[1].reason==KSYNC_DEPEND_CACHE && inherit_events[1].level==9);
    task_input_delivered(&ui);
    CHECK(ui.effective_priority==11 && middle.effective_priority==11 && normal.effective_priority==11);
    for (unsigned i=0;i<20;i++) run_tick(0);
    CHECK(ui.effective_priority==9 && middle.effective_priority==9 && normal.effective_priority==9);
    /* A dependency closing a cycle lends nothing. */
    running(&normal); ksync_depend(&ui,&other_object,KSYNC_DEPEND_DRIVE);
    CHECK(!normal.depends_on && normal.effective_priority==9 && ui.effective_priority==9);
    /* The waiter's withdrawal (admitted, cancelled, timed out). */
    running(&ui); ksync_depend(0,0,0);
    CHECK(!ui.depends_on && middle.effective_priority==7 && normal.effective_priority==7);
    /* Exits: a dying holder drops its waiters' edges, a dying waiter its own. */
    ksync_depend(&middle,&drive_c,KSYNC_DEPEND_DRIVE); CHECK(normal.effective_priority==9);
    ksync_task_exit(&normal); CHECK(!middle.depends_on && middle.effective_priority==9);
    ksync_task_exit(&ui); CHECK(!dependents && middle.effective_priority==7 && !middle.inherited_priority);

    /* Share lending: a desktop member waiting for a non-member holder lends
     * it the group's share, only for the dependency. */
    priority_reset(); task_start(&normal); task_set_share_group(&ui,true);
    running(&ui); ksync_depend(&normal,&drive_c,KSYNC_DEPEND_DRIVE);
    CHECK(normal.share_lent && share_ready==1);
    ui.state=T_BLOCKED; running(&normal); ksync_depend_release(&drive_c);
    CHECK(!normal.share_lent && !share_ready);
    task_set_share_group(&ui,false);

    /* kmutex lock-order panics keep the kwait-only graph. */
    CHECK(!lock_cycle(&ui,&normal));
    puts("F1-98 reservation inheritance: holder raised to the waiter (9), transitive, input boost +2 and expiry propagate, cycle refused, release/withdrawal/exit restore 7, [sched] inherit record, share lent only while waited for PASS");
}
/* A priority-9 waiter for drive C beside a busy focused VM at 9: the 7
 * holder that still has 5 ms of work inside its hold. */
static unsigned holder_dispatch(bool edge)
{
    priority_reset();
    task_set_base(&middle,P_NORMAL,9); audio_focus=&middle; task_start(&middle);
    running(&ui); if (edge) ksync_depend(&normal,&drive_c,KSYNC_DEPEND_DRIVE);
    ui.state=T_BLOCKED; task_start(&normal); schedule();
    unsigned work=5; uint64_t start=g_ticks;
    while (work && g_ticks-start<2000) {
        if (g_current==&normal) work--;
        run_tick(0); kpreempt_point();
    }
    CHECK(!work);
    unsigned elapsed=(unsigned)(g_ticks-start);
    struct task *was=g_current; running(&normal); ksync_depend_release(&drive_c);
    CHECK(normal.effective_priority==7 && !dependents);
    (void)was; audio_focus=0;
    return elapsed;
}
static void holder_dispatch_test(void)
{
    unsigned without=holder_dispatch(false), with=holder_dispatch(true);
    printf("F1-98 drive hold beside a busy focused VM=9, waiter at 9: holder's 5 ms finish in %u ms without inheritance (starvation boosts), %u ms with PASS\n",without,with);
    CHECK(without>=300 && with<=40);
}
#include "../../src/kernel/proc/priority.c"
static void mappings(void)
{
    /* fx-threadprio: nice goes through the Win32 step table; nice -20 is
     * TIME_CRITICAL (15) instead of the old private band (13). */
    CHECK(proc_priority_posix(0,0,0)==7 && proc_priority_posix(0,0,-20)==15 && proc_priority_posix(0,0,19)==1);
    CHECK(proc_priority_posix(1,0,0)==-EPERM && proc_priority_posix(0,0,20)==-EINVAL);
    CHECK(proc_priority_win32(0x20,0,false)==7 && proc_priority_win32(0x20,0,true)==9);
    CHECK(proc_priority_win32(0x80,2,false)==15 && proc_priority_win32(0x40,-15,false)==1);
    CHECK(proc_priority_win32(0x100,0,false)==-EPERM && proc_priority_win32(0x20,3,false)==-EINVAL);
    /* The shared class (proc_priority_kind) equals the expression the Win32
     * SetThreadPriority path used before fx-threadprio, for every class and
     * step: SetThreadPriority keeps its behaviour. */
    const int steps[]={-15,-2,-1,0,1,2,15};
    const uint32_t classes[]={0x40,0x20,0x80};
    for (unsigned c=0;c<3;c++) for (unsigned s=0;s<7;s++) {
        enum task_prio old=classes[c]==0x40 || steps[s]==-15 ? P_IDLE : steps[s]==15 ? P_INTERACTIVE : P_NORMAL;
        CHECK(proc_priority_kind(classes[c],steps[s])==old && proc_priority_step_valid(steps[s]));
    }
    CHECK(!proc_priority_step_valid(3) && !proc_priority_step_valid(-3) && !proc_priority_step_valid(14));
    /* Nice bands: every nice value maps to a step whose reported nice maps
     * back to the same step; only nonzero nice leaves NORMAL. */
    int step, back, nice_back;
    for (int n=CIUKI_NICE_MIN;n<=CIUKI_NICE_MAX;n++) {
        CHECK(proc_priority_nice_step(n,&step) && proc_priority_step_nice(step,&nice_back));
        CHECK(proc_priority_nice_step(nice_back,&back) && back==step && (n==0)==(step==0));
        CHECK(n>0 ? step<0 : n<0 ? step>0 : true);
    }
    CHECK(!proc_priority_nice_step(20,&step) && !proc_priority_nice_step(-21,&step));
    const int nice_of[]={19,6,3,0,-2,-5,-19};
    for (unsigned s=0;s<7;s++) CHECK(proc_priority_step_nice(steps[s],&nice_back) && nice_back==nice_of[s]);
    /* pthreads-win32 rounding of sched_priority. */
    CHECK(proc_priority_snap(-14,&step) && step==-2 && proc_priority_snap(-3,&step) && step==-2);
    CHECK(proc_priority_snap(3,&step) && step==2 && proc_priority_snap(14,&step) && step==2);
    CHECK(proc_priority_snap(-15,&step) && step==-15 && proc_priority_snap(15,&step) && step==15);
    CHECK(!proc_priority_snap(16,&step) && !proc_priority_snap(-16,&step));
}
static uint64_t bench_cycles(void)
{
    unsigned lo,hi;
    __asm__ volatile("lfence; rdtsc" : "=a"(lo),"=d"(hi) :: "memory");
    return ((uint64_t)hi<<32)|lo;
}
static int benchmark(void)
{
    reset();rq_push(&normal);rq_push(&ui);schedule();
    const unsigned iterations=1000000;
    uint64_t start=bench_cycles();
    for(unsigned i=0;i<iterations;i++)schedule();
    uint64_t schedule_cost=bench_cycles()-start;
    start=bench_cycles();
    for(unsigned i=0;i<iterations;i++){g_ticks++;sched_tick();}
    uint64_t tick_cost=bench_cycles()-start;
    printf("schedule_cycles=%.2f tick_cycles=%.2f iterations=%u tasks=4\n",
        (double)schedule_cost/iterations,(double)tick_cost/iterations,iterations);
    return 0;
}
#include "proc/dosvm_wait_test.inc"
/* fx-dossched: a blocked device's recovered service budget must raise its
 * runnable dependency owner immediately, without waiting for the blocked
 * consumer to wake. Exercise both real sync.c dependency mechanisms. */
static void device_donation_recovery(void)
{
    for (unsigned kind = 0; kind < 2; kind++) {
        priority_reset(); running(&hog); task_set_audio_class(&hog);
        sched_charge_runtime(&hog, 2000, 1000); priority_update(&hog);
        CHECK(hog.device_demoted && hog.effective_priority == CIUKI_SCHED_NORMAL);
        task_start(&normal);
        struct kwait queue = {.owner = &normal};
        struct kwaiter waiter = {.task = &hog, .queue = &queue, .donating = true};
        if (!kind) ksync_depend(&normal, &queue, KSYNC_DEPEND_IO);
        else {
            queue.head = waiters = &waiter;
            hog.waiting_on = &queue;
            donor_add(&waiter.donor, &hog, &normal); /* synthetic wait's incoming index */
            donation_update(&normal);
        }
        CHECK(normal.inherited_priority == CIUKI_SCHED_NORMAL);
        hog.state = T_BLOCKED; running(&idle);
        g_ticks = 10; device_cpu_refresh = true; schedule();
        CHECK(hog.state == T_BLOCKED && !hog.device_demoted && hog.effective_priority == SCHED_DEVICE);
        CHECK(normal.inherited_priority == SCHED_DEVICE && g_current == &normal);
        if (!kind) { running(&hog); ksync_depend(0, 0, 0); hog.state = T_BLOCKED; }
        else wait_unlink(&waiter);
        CHECK(!normal.inherited_priority);
    }
    puts("fx-dossched blocked device recovery: real kwait/reservation donation raises the runnable owner before waiter wake PASS");
}
/* fx-fgproc: the foreground boost belongs to the process that owns the
 * focused thread (Win32 "Priority Boosts"). img27c replay: a focused UI
 * thread spinning at 9 (NetSurf main loop), its own save worker and the
 * storage-io executor that serves the worker's disk requests. Before the
 * change the worker sat at 7 and only ran on the 100 ms anti-starvation
 * step, and its request donated 7 to storage-io, so each request also
 * waited for the step (404 ms barriers on the T23 log).
 * fx-dosdisk: the executor is a device-class task since then (blkreq.c
 * BLK_EXECUTOR_CLASS; replay tests/host/fs/wait_latency_test.c). The task
 * modelled here stays an ordinary base-7 holder: the donation it checks is
 * what the executor runs on while the device budget has demoted it. */
static struct process fg_process_a, fg_process_b;
static struct task storage_io, background;
static char io_queue;
static void foreground_reset(void)
{
    priority_reset();
    storage_io=(struct task){.id=6,.generation=1,.prio=P_NORMAL,.state=T_BLOCKED};strcpy(storage_io.name,"storage-io");
    background=(struct task){.id=7,.generation=1,.prio=P_NORMAL,.state=T_BLOCKED,.user=true};strcpy(background.name,"bgapp");
    middle.all_next=&storage_io; storage_io.all_next=&background;
    strcpy(middle.name,"netsurf"); strcpy(normal.name,"saver");
    middle.process=normal.process=&fg_process_a; background.process=&fg_process_b;
    priority_init(&storage_io); priority_init(&background);
}
/* Ticks until target has run `work` ticks beside the spinning focused
 * thread (first: ticks before its first dispatch); UINT32_MAX if never. */
static unsigned fg_run(struct task *target, unsigned work, unsigned limit, unsigned *first)
{
    uint64_t start=g_ticks; *first=UINT32_MAX;
    while (work && g_ticks-start<limit) {
        if (g_current==target) { if (*first==UINT32_MAX) *first=(unsigned)(g_ticks-start); work--; }
        run_tick(0); kpreempt_point();
    }
    return work ? UINT32_MAX : (unsigned)(g_ticks-start);
}
static void foreground_process_test(void)
{
    /* Whole process at the foreground base; kernel/background unchanged. */
    foreground_reset(); task_focus(&middle);
    unsigned worker_base=normal.base_priority, background_base=background.base_priority, io_base=storage_io.base_priority;
    printf("fx-fgproc bases with netsurf focused: ui=%u worker=%u storage-io=%u background=%u\n",
           middle.base_priority,worker_base,io_base,background_base);
    CHECK(middle.base_priority==9 && worker_base==9 && io_base==7 && background_base==7);
    struct task fresh={.id=8,.generation=1,.prio=P_NORMAL,.state=T_BLOCKED,.process=&fg_process_a};
    priority_init(&fresh); CHECK(fresh.base_priority==9); /* a thread created in the foreground */

    /* The worker's own CPU work beside the spinning UI thread. */
    running(&middle); task_start(&normal);
    unsigned first, elapsed=fg_run(&normal,20,2000,&first);
    printf("fx-fgproc worker beside spinning focused UI: first dispatch %u ms, 20 ms of work done in %u ms, starvation boosts %u\n",
           first,elapsed,g_starvation_boosts);
    CHECK(first<=10 && elapsed<=60 && !g_starvation_boosts);

    /* The worker's disk request: storage-io inherits the worker's level. */
    foreground_reset(); task_focus(&middle);
    task_start(&middle); running(&normal);
    ksync_depend(&storage_io,&io_queue,KSYNC_DEPEND_IO); normal.state=T_BLOCKED;
    CHECK(storage_io.inherited_priority==9 && storage_io.effective_priority==9);
    task_start(&storage_io); schedule();
    unsigned io_first, io_elapsed=fg_run(&storage_io,4,2000,&io_first);
    printf("fx-fgproc storage-io serving the worker: inherits %u, first dispatch %u ms, 4 ms request done in %u ms, starvation boosts %u\n",
           storage_io.inherited_priority,io_first,io_elapsed,g_starvation_boosts);
    CHECK(io_first<=10 && io_elapsed<=40 && !g_starvation_boosts);
    cycles+=1000; record_bytes=0; records[0]=0; g_boot.flags=CBI_F_VERBOSE; cpu_emit(); g_boot.flags=0;
    CHECK(strstr(records,"[sched] inherit from=saver#2 to=storage-io#6 level=9 reason=io count=1\n"));
    running(&storage_io); ksync_depend_release(&io_queue);
    CHECK(!storage_io.inherited_priority && storage_io.effective_priority==7);

    /* Input boost stays on the focused thread; focus moves the whole boost. */
    foreground_reset(); task_start(&normal); task_start(&background); task_focus(&middle);
    task_input_delivered(&middle);
    CHECK(middle.effective_priority==11 && normal.effective_priority==9 && !normal.input_priority);
    task_focus(&normal); /* same process: bases unchanged, input boost withdrawn */
    CHECK(!middle.focused && middle.base_priority==9 && normal.base_priority==9 && middle.effective_priority==9);
    task_focus(&background);
    CHECK(middle.base_priority==7 && normal.base_priority==7 && normal.effective_priority==7);
    CHECK(background.base_priority==9 && background.effective_priority==9 && storage_io.base_priority==7);
    CHECK(rq_head[7]==&normal && rq_head[9]==&background); /* ready tasks requeued at once */
    task_focus(&ui); /* the compositor (no process) */
    CHECK(background.base_priority==7 && normal.base_priority==7 && ui.base_priority==9);
    task_focus(&middle); task_focus(0);
    CHECK(middle.base_priority==7 && normal.base_priority==7 && background.base_priority==7);

    /* Background process unchanged: its worker still waits for the step. */
    foreground_reset(); task_focus(&middle); running(&middle); task_start(&background);
    unsigned bg_first; (void)fg_run(&background,1,400,&bg_first);
    printf("fx-fgproc background process beside the focused process: first dispatch %u ms (anti-starvation step)\n",bg_first);
    CHECK(bg_first>=100 && g_starvation_boosts==1);
    task_focus(0);
    puts("fx-fgproc foreground process: all its threads at 9, kernel/background at 7, worker and storage-io run within one quantum, focus moves the boost atomically PASS");
}
/* fx-w32first2: start boost. T23 boot b768d41c: telephon.exe (base 7) was
 * runnable but not running 45-66 % of each second of its start beside the
 * desktop compositor (9) and w32srv (7) on a 90-99 % busy CPU. A program
 * the user starts runs at the foreground base until its first frame, its
 * first input idle or the 5 s bound, and the server it waits on inherits
 * that level (channel donation). */
static char w32srv_queue;
static void start_boost_test(void)
{
    /* Negative control: no boost, the starting thread waits for the step. */
    foreground_reset(); running(&ui); task_start(&middle);
    unsigned plain_first, plain=fg_run(&middle,20,2000,&plain_first);
    CHECK(middle.base_priority==7 && plain_first>=100);
    /* The start boost: the whole starting process at the compositor's level. */
    foreground_reset(); uint32_t granted=scheduler_stats.start_boosts;
    task_start_boost(&fg_process_a,g_ticks+5000);
    CHECK(scheduler_stats.start_boosts==granted+1 && task_process_foreground(&fg_process_a));
    CHECK(middle.base_priority==9 && normal.base_priority==9 && background.base_priority==7 && storage_io.base_priority==7);
    running(&ui); task_start(&middle);
    unsigned first, boosted=fg_run(&middle,20,2000,&first);
    char plain_text[24];
    if (plain==UINT32_MAX) snprintf(plain_text,sizeof(plain_text),"more than 2000");
    else snprintf(plain_text,sizeof(plain_text),"%u",plain);
    printf("fx-w32first2 starting thread beside the spinning compositor: plain first dispatch %u ms, 20 ms in %s ms; "
           "start-boosted first dispatch %u ms, 20 ms in %u ms\n",plain_first,plain_text,first,boosted);
    CHECK(first<=10 && boosted<=60);
    /* Its request to the window server: w32srv inherits the start level. */
    running(&middle); ksync_depend(&storage_io,&w32srv_queue,KSYNC_DEPEND_CHANNEL); middle.state=T_BLOCKED;
    CHECK(storage_io.inherited_priority==9 && storage_io.effective_priority==9);
    running(&storage_io); ksync_depend_release(&w32srv_queue);
    CHECK(!storage_io.inherited_priority && storage_io.effective_priority==7);
    /* The first frame (or input idle) ends it at once. */
    task_start_boost_end(&fg_process_a);
    CHECK(middle.base_priority==7 && normal.base_priority==7 && !task_process_foreground(&fg_process_a));
    /* The bound: at most 5 s, ended by the timer without any other event. */
    foreground_reset(); task_start_boost(&fg_process_a,g_ticks+60000);
    CHECK(middle.base_priority==9);
    uint64_t start=g_ticks; running(&ui);
    while (middle.base_priority==9 && g_ticks-start<6000) { run_tick(0); kpreempt_point(); }
    printf("fx-w32first2 start boost bound: requested 60000 ms, ended after %llu ms\n",(unsigned long long)(g_ticks-start));
    CHECK(middle.base_priority==7 && g_ticks-start>=4990 && g_ticks-start<=5010);
    /* A focused process is foreground; the focus and the boost combine. */
    foreground_reset(); task_start_boost(&fg_process_b,g_ticks+100); task_focus(&middle);
    CHECK(background.base_priority==9 && middle.base_priority==9);
    task_start_boost_end(&fg_process_b); CHECK(background.base_priority==7 && middle.base_priority==9);
    task_focus(0);
    puts("fx-w32first2 start boost: starting process at the foreground base, w32srv inherits it, first frame/idle ends it, 5 s bound PASS");
}
/* fx-t23desk: the session desktop's input/compositor thread is a user
 * thread of the compositor class (P_INTERACTIVE, spawn.c). Beside a focused
 * application it is at the foreground level, not below it, and a thread
 * that holds an inherited service-edge level (the trial log:
 * `[sched] inherit from=w32srv#46 to=hl.exe#125 level=15`) cannot starve
 * it: the 100 ms starvation dispatch it had as P_NORMAL still applies. */
static struct process desk_process;
static void compositor_class_test(void)
{
    foreground_reset(); ui.process=&desk_process; priority_update(&ui);
    task_focus(&middle);
    CHECK(ui.base_priority==9 && middle.base_priority==9 && normal.base_priority==9);
    ui.prio=P_NORMAL; priority_update(&ui);          /* the class before fx-t23desk */
    unsigned old_base=ui.base_priority;
    ui.prio=P_INTERACTIVE; priority_update(&ui);
    CHECK(old_base==7 && ui.base_priority==9);
    /* A CPU-bound focused thread at an inherited level 15. */
    task_set_inherited(&middle,15); running(&middle); task_start(&ui);
    unsigned first; unsigned done=fg_run(&ui,1,600,&first);
    printf("fx-t23desk compositor beside a level-15 holder: base %u (P_NORMAL %u), first dispatch %u ms, starvation boosts %u\n",
           ui.base_priority,old_base,first,g_starvation_boosts);
    CHECK(done!=UINT32_MAX && first>=100 && first<=150 && g_starvation_boosts==1);
    /* Kernel P_INTERACTIVE tasks (no process) keep their old policy. */
    foreground_reset(); task_focus(&middle); task_set_inherited(&middle,15); running(&middle); task_start(&ui);
    (void)fg_run(&ui,1,300,&first);
    CHECK(first==UINT32_MAX && !g_starvation_boosts);
    task_set_inherited(&middle,0); task_focus(0); ui.process=0; priority_update(&ui);
    puts("fx-t23desk compositor class: foreground level beside the focused application, starvation dispatch beside an inherited level 15, kernel tasks unchanged PASS");
}
/* fx-savage2dq: the trial's w32srv#46 -> hl.exe#125 level 15 must
 * protect a live request only. Reply/revoke ends the transitive donation
 * before the game becomes CPU bound for seconds. Other donors still win. */
static void channel_request_lifetime(void)
{
    priority_reset();
    ui.id=46; middle.id=125; strcpy(ui.name,"w32srv"); strcpy(middle.name,"hl.exe");
    task_set_inherited(&ui,15);
    running(&ui); ksync_depend(&middle,&locks[0],KSYNC_DEPEND_CHANNEL);
    CHECK(middle.inherited_priority==15 && middle.effective_priority==15);
    running(&middle); ksync_depend_revoke(&middle,&locks[0]);
    CHECK(!ui.depends_on && !middle.inherited_priority && middle.effective_priority==7);
    for (unsigned i=0;i<3000;i++) { run_tick(0); CHECK(middle.effective_priority==7); }
    task_set_inherited(&ui,15);
    running(&ui); ksync_depend(&middle,&locks[0],KSYNC_DEPEND_CHANNEL);
    task_set_base(&hog,P_NORMAL,9);
    running(&hog); ksync_depend(&middle,&locks[1],KSYNC_DEPEND_DRIVE);
    CHECK(middle.effective_priority==15);
    running(&middle); ksync_depend_revoke(&middle,&locks[0]);
    CHECK(middle.inherited_priority==9);
    ksync_depend_revoke(&middle,&locks[1]); CHECK(middle.effective_priority==7);
    puts("fx-savage2dq channel lifetime: trial 46 -> 125 level 15, reply drops immediately, 3 s CPU work at base, independent donor retained PASS");
}
/* fx-safefirst (QEMU acc-safe-restart-shutdown, image 080f5cac): the
 * idle-class UNIFIED.IMG check (dos-image, P_IDLE) is preempted inside its
 * C: read while PID 1's OWNER COMMIT waits for readers==0 and the boot-log
 * writer polls its own publication guard (always runnable at 7). P_IDLE has
 * no starvation dispatch, so without an edge the read never finishes; the
 * VFS now names the in-flight reader (vfs.c reader_holder), and the waiter's
 * level lets it finish its 5 ms at once. */
static struct task verifier;
static char readers_c;
static unsigned idle_reader_dispatch(bool edge)
{
    priority_reset();
    verifier=(struct task){.id=29,.generation=1,.prio=P_IDLE,.state=T_BLOCKED};
    strcpy(verifier.name,"dos-image"); middle.all_next=&verifier; priority_init(&verifier);
    task_start(&middle);
    running(&normal); if (edge) ksync_depend(&verifier,&readers_c,KSYNC_DEPEND_DRIVE);
    normal.state=T_BLOCKED; task_start(&verifier); schedule();
    unsigned work=5; uint64_t start=g_ticks;
    while (work && g_ticks-start<2000) {
        if (g_current==&verifier) work--;
        run_tick(0); kpreempt_point();
    }
    unsigned elapsed=work ? UINT32_MAX : (unsigned)(g_ticks-start);
    running(&verifier); ksync_depend_release(&readers_c);
    CHECK(!verifier.inherited_priority && !verifier.effective_priority && !normal.depends_on && !dependents);
    middle.all_next=0;
    return elapsed;
}
static void idle_reader_inheritance_test(void)
{
    unsigned without=idle_reader_dispatch(false), with=idle_reader_dispatch(true);
    printf("fx-safefirst idle-class reader beside a polling level-7 writer: 5 ms of read %s without the edge (no starvation dispatch for P_IDLE), %u ms with the waiter's edge PASS\n",
           without==UINT32_MAX ? "never finishes in 2 s" : "finished", with);
    CHECK(without==UINT32_MAX && with<=40 && !g_starvation_boosts);
}
/* fx-threadprio: the compositor (P_INTERACTIVE user thread, base 9) beside
 * a CPU-bound worker of the focused process. The worker's level comes from
 * the shared table exactly as pthread_setschedparam/setpriority (thread.c
 * proc_priority_thread_apply) and SetThreadPriority give it. The compositor
 * wakes every 16 ms for 2 ms of work; the result is its worst dispatch delay
 * and worst frame completion. A NORMAL worker runs at 7+2 = 9 beside it
 * (round robin, up to a quantum); BELOW_NORMAL or lower stays below 9. */
static void compositor_frames(int relative, unsigned *worst_wait, unsigned *worst_frame, unsigned *level)
{
    foreground_reset(); ui.process=&desk_process; priority_update(&ui);
    task_focus(&middle);                 /* the application's UI thread, blocked */
    task_set_base(&normal,proc_priority_kind(0x20,relative),(unsigned)proc_priority_win32(0x20,relative,false));
    running(&normal); ui.state=T_BLOCKED; *worst_wait=*worst_frame=0; *level=normal.base_priority;
    for (unsigned frame=0;frame<60;frame++) {
        for (unsigned i=0;i<14;i++) { run_tick(0); kpreempt_point(); }
        uint64_t start=g_ticks;
        task_start(&ui); kpreempt_point();
        while (g_current!=&ui && g_ticks-start<200) { run_tick(0); kpreempt_point(); }
        CHECK(g_current==&ui);
        unsigned wait=(unsigned)(g_ticks-start), work=2;
        while (work) { if (g_current==&ui) work--; run_tick(0); kpreempt_point(); }
        while (g_current!=&ui && g_ticks-start<400) { run_tick(0); kpreempt_point(); }
        CHECK(g_current==&ui);
        unsigned done=(unsigned)(g_ticks-start);
        if (wait>*worst_wait) *worst_wait=wait;
        if (done>*worst_frame) *worst_frame=done;
        park();
        CHECK(g_current==&normal);
    }
    task_focus(0); ui.process=0; priority_update(&ui);
}
static void lowered_worker_test(void)
{
    const int steps[]={CIUKI_THREAD_PRIORITY_IDLE,CIUKI_THREAD_PRIORITY_LOWEST,CIUKI_THREAD_PRIORITY_BELOW_NORMAL};
    unsigned wait,frame,level;
    for (unsigned i=0;i<3;i++) {
        compositor_frames(steps[i],&wait,&frame,&level);
        printf("fx-threadprio compositor beside a busy step %d worker of the focused process (level %u): worst dispatch %u ms, worst 2 ms frame %u ms\n",
               steps[i],level,wait,frame);
        CHECK(level<SCHED_FOREGROUND);
        /* Within the 20 ms input-boost window by a wide margin: the compositor
         * is dispatched at its wake and its frame is never interleaved. */
        CHECK(wait==0 && frame<=3 && !g_starvation_boosts);
    }
    compositor_frames(CIUKI_THREAD_PRIORITY_NORMAL,&wait,&frame,&level);
    printf("fx-threadprio negative control, NORMAL worker (level %u, the compositor's 9): worst dispatch %u ms, worst frame %u ms\n",
           level,wait,frame);
    CHECK(level==SCHED_FOREGROUND && frame>3);
    puts("fx-threadprio lowered worker: BELOW_NORMAL/LOWEST/IDLE workers of the focused process never delay the compositor (dispatch 0 ms, frame <= 3 ms); a NORMAL worker shares its level PASS");
}
/* fx-nsresponsive: T23 5aa45cc4 page-load replay. The focused NetSurf UI
 * thread is CPU bound (layout passes of 49-231 ms) and receives every
 * motion the compositor forwards (+2: 11). PS/2 motion every 8 ms; the
 * compositor (P_INTERACTIVE, base 9) reads the queue, forwards the motion
 * and draws the pointer in 2 ms. Before: each motion woke the compositor at
 * 9 behind the boosted client, so the pointer waited for the boost to
 * expire and for the client's quantum. After: enqueue raises the input
 * reader to SCHED_RAW_INPUT (13) and it is dispatched at once. */
static void raw_input_frames(bool raw, unsigned *worst_wait, unsigned *worst_frame, unsigned *level)
{
    foreground_reset(); ui.process=&desk_process; priority_update(&ui);
    task_focus(&middle); raw_reader=0;
    if (raw) task_input_reader(&ui);
    running(&middle); ui.state=T_BLOCKED; *worst_wait=*worst_frame=*level=0;
    for (unsigned motion=0;motion<60;motion++) {
        while (g_ticks%8) { run_tick(0); kpreempt_point(); }
        uint64_t start=g_ticks;
        task_input_raw();                 /* i8042.c enqueue */
        task_start(&ui); kpreempt_point(); /* the reader's poll wakes */
        while (g_current!=&ui && g_ticks-start<300) { run_tick(0); kpreempt_point(); }
        CHECK(g_current==&ui);
        if (ui.effective_priority>*level) *level=ui.effective_priority;
        unsigned wait=(unsigned)(g_ticks-start), work=2;
        task_input_delivered(&middle);    /* channel.c: CIUKI_CHANNEL_INPUT */
        while (work && g_ticks-start<600) { if (g_current==&ui) work--; run_tick(0); kpreempt_point(); }
        CHECK(!work);
        unsigned done=(unsigned)(g_ticks-start);
        if (wait>*worst_wait) *worst_wait=wait;
        if (done>*worst_frame) *worst_frame=done;
        if (g_current==&ui) park();
        else { ui.state=T_BLOCKED; if (rq_linked(&ui)) rq_remove(&ui); }
        CHECK(g_current==&middle);
    }
    CHECK(scheduler_stats.raw_input_granted==(raw ? scheduler_stats.raw_input_granted : 0));
    raw_reader=0; task_focus(0); ui.process=0; ui.input_raw=false; ui.input_priority=0; priority_update(&ui);
}
static void raw_input_test(void)
{
    unsigned wait,frame,level;
    raw_input_frames(false,&wait,&frame,&level);
    printf("fx-nsresponsive before (no raw-input reader): compositor at %u beside a focused client at 11, worst motion dispatch %u ms, worst 2 ms pointer frame %u ms\n",
           level,wait,frame);
    CHECK(level==SCHED_FOREGROUND && wait>=10 && frame>=12);
    raw_input_frames(true,&wait,&frame,&level);
    printf("fx-nsresponsive after (raw-input reader): compositor at %u, worst motion dispatch %u ms, worst 2 ms pointer frame %u ms\n",
           level,wait,frame);
    CHECK(level==SCHED_RAW_INPUT && wait==0 && frame<=2);
    /* Expiry: 20 ticks after the last event the reader is back at its base. */
    foreground_reset(); ui.process=&desk_process; priority_update(&ui); raw_reader=0;
    task_input_reader(&ui); task_input_raw();
    CHECK(ui.input_raw && ui.effective_priority==SCHED_RAW_INPUT && scheduler_stats.raw_input_granted==1);
    task_input_raw(); CHECK(scheduler_stats.raw_input_granted==1); /* refresh, not a new episode */
    running(&normal);
    for (unsigned i=0;i<19;i++) run_tick(0);
    CHECK(ui.effective_priority==SCHED_RAW_INPUT); run_tick(0);
    CHECK(!ui.input_raw && !ui.input_priority && ui.effective_priority==ui.base_priority);
    /* A dead reader is forgotten; device/idle tasks never become readers. */
    task_input_reader(&hog); CHECK(raw_reader==&ui);
    ui.state=T_ZOMBIE; task_input_raw(); CHECK(!ui.input_raw);
    raw_reader=0; ui.process=0; ui.state=T_BLOCKED; priority_update(&ui);
    puts("fx-nsresponsive raw input: the desktop input reader runs at 13 for 20 ms after each queued event, ahead of a focused client's +2 boost (motion dispatch 0 ms, was >= 10 ms) PASS");
}
/* fx-animfluid round 3: the trusted logon screen beside a starting session.
 * The session desktop's compositor (P_INTERACTIVE, 9) is CPU-bound while it
 * starts; LOGON_UI draws its "Please wait" dissolve: 4 ms of work, then it
 * sleeps to the next 60 Hz frame. At P_NORMAL (7, upd12m) it ran only when
 * the 100 ms starvation boost lifted it (T23 boot 52: a 15,048 px frame took
 * 111 ms, the next frame came 172 ms later); in the high class (13,
 * supervisor.c) every frame starts within a tick of its wake-up. */
static void logon_ui_class_test(void)
{
    unsigned waits[2]={0,0}, frames[2]={0,0};
    for (unsigned high=0;high<2;high++) {
        priority_reset(); task_focus(&ui);
        if (high) task_set_class(&middle,P_HIGH);
        task_start(&ui); task_start(&middle); schedule();
        unsigned work=0; uint64_t ready=g_ticks; bool waiting=true;
        for (unsigned tick=0;tick<2000;tick++) {
            if (g_current==&middle) {
                if (waiting) {
                    unsigned wait=(unsigned)(g_ticks>ready ? g_ticks-ready : 0);
                    if (wait>waits[high]) waits[high]=wait;
                    waiting=false; work=0;
                }
                run_tick(0);
                if (++work>=4) { frames[high]++; ready=g_ticks+13; waiting=true; task_sleep_ms(13); }
                else kpreempt_point();
            } else { run_tick(0); kpreempt_point(); }
        }
        CHECK(high ? middle.base_priority==SCHED_HIGH : middle.base_priority==CIUKI_SCHED_NORMAL);
    }
    CHECK(waits[0]>=90 && frames[0]<=25);       /* the trial machine's figures: a frame every ~100 ms */
    CHECK(waits[1]<=1 && frames[1]>=110);       /* one 60 Hz frame per 17 ms (2000 ms / 17 = 117) */
    middle.prio=P_NORMAL; priority_update(&middle);
    printf("fx-animfluid logon class: beside a busy compositor at 9, LOGON_UI at 7 waits %u ms for a turn (%u frames in 2 s), at 13 %u ms (%u frames) PASS\n",
           waits[0],frames[0],waits[1],frames[1]);
}
/* fx-animsmooth: the compositor's frame boost (task_frame_boost, abi.h
 * CIUKI_PRIORITY_FRAME). Trial upd12p (boot 65): every window animation's
 * frames took 2-3 times their own work while the program that had just
 * opened its window (focused: 7 + 2 = the compositor's own 9) was still
 * starting. A 60 Hz compositor frame of 9 ms of work beside a CPU-bound
 * focused thread at 9: round robin interleaves it (the negative control);
 * with the boost (13, requested for 50 ms by every frame) each frame runs
 * at its wake in one piece. The boost expires on its own timer, is not
 * additive, and a focus change does not end it. */
static void frame_boost_frames(bool boost, unsigned *worst_wait, unsigned *worst_frame, unsigned *level)
{
    foreground_reset(); ui.process=&desk_process; ui.prio=P_INTERACTIVE; priority_update(&ui);
    task_focus(&middle);
    /* the focused program's busy thread: NORMAL step, 7 + the foreground 2 = the compositor's 9 */
    task_set_base(&normal,proc_priority_kind(0x20,CIUKI_THREAD_PRIORITY_NORMAL),(unsigned)proc_priority_win32(0x20,CIUKI_THREAD_PRIORITY_NORMAL,false));
    running(&normal); ui.state=T_BLOCKED; *worst_wait=*worst_frame=*level=0;
    for (unsigned frame=0;frame<30;frame++) {
        while (g_ticks%17) { run_tick(0); kpreempt_point(); }
        uint64_t start=g_ticks;
        if (boost) task_frame_boost(&ui,50);
        task_start(&ui); kpreempt_point();
        while (g_current!=&ui && g_ticks-start<200) { run_tick(0); kpreempt_point(); }
        CHECK(g_current==&ui);
        if (ui.effective_priority>*level) *level=ui.effective_priority;
        unsigned wait=(unsigned)(g_ticks-start), work=9;
        while (work && g_ticks-start<400) { if (g_current==&ui) work--; run_tick(0); kpreempt_point(); }
        CHECK(!work);
        unsigned done=(unsigned)(g_ticks-start);
        if (wait>*worst_wait) *worst_wait=wait;
        if (done>*worst_frame) *worst_frame=done;
        if (g_current==&ui) park();
        else { ui.state=T_BLOCKED; if (rq_linked(&ui)) rq_remove(&ui); }
    }
    task_frame_boost(&ui,0);
    task_focus(0); ui.process=0; ui.prio=P_NORMAL; priority_update(&ui);
    normal.prio=P_NORMAL; normal.configured_priority=0; priority_update(&normal);
}
static void frame_boost_test(void)
{
    unsigned wait,frame,level;
    frame_boost_frames(false,&wait,&frame,&level);
    printf("fx-animsmooth before: compositor at %u beside a busy focused thread at 9, worst dispatch %u ms, worst 9 ms frame %u ms\n",level,wait,frame);
    CHECK(level==SCHED_FOREGROUND && frame>=12);
    frame_boost_frames(true,&wait,&frame,&level);
    printf("fx-animsmooth after (frame boost): compositor at %u, worst dispatch %u ms, worst 9 ms frame %u ms\n",level,wait,frame);
    CHECK(level==SCHED_HIGH && wait==0 && frame<=9);
    /* Expiry, refresh, no withdrawal by a focus change, an explicit end. */
    foreground_reset(); ui.process=&desk_process; ui.prio=P_INTERACTIVE; priority_update(&ui);
    unsigned granted=scheduler_stats.frame_granted;
    task_frame_boost(&ui,20);
    CHECK(ui.frame_priority==SCHED_HIGH && ui.effective_priority==SCHED_HIGH && scheduler_stats.frame_granted==granted+1);
    task_frame_boost(&ui,20); CHECK(scheduler_stats.frame_granted==granted+1);   /* refreshed, not a new episode */
    task_focus(&middle); task_focus(&ui); task_focus(&middle);
    CHECK(ui.effective_priority==SCHED_HIGH);
    running(&normal);
    for (unsigned i=0;i<19;i++) run_tick(0);
    CHECK(ui.effective_priority==SCHED_HIGH); run_tick(0);
    CHECK(!ui.frame_priority && ui.effective_priority==ui.base_priority);
    task_frame_boost(&ui,50); CHECK(ui.effective_priority==SCHED_HIGH);
    task_frame_boost(&ui,0); CHECK(!ui.frame_priority && ui.effective_priority==ui.base_priority);
    ui.state=T_ZOMBIE; task_frame_boost(&ui,50); CHECK(!ui.frame_priority);
    ui.state=T_BLOCKED; task_focus(0); ui.process=0; ui.prio=P_NORMAL; priority_update(&ui);
    puts("fx-animsmooth frame boost: the compositor at 13 for the animation's frames, ahead of a busy focused program at its own 9 (frame 9 ms, was >= 12), expiring on its timer, kept across focus changes PASS");
}
/* fx-scperf round 2: PeekMessage's yield (W32_S_YIELD_PROCESS) goes only to
 * a ready thread of the caller's process; the trial's StarCraft loop yielded
 * 2,000-7,000 times a second to whatever else was ready. */
static void process_yield_test(void)
{
    foreground_reset(); task_focus(&middle);
    ui.process=&desk_process; ui.prio=P_INTERACTIVE; priority_update(&ui);
    running(&middle);                 /* netsurf (process a), spinning in its loop */
    task_start(&background);          /* another process, below */
    task_start(&ui);                  /* the compositor's process, at the same level */
    CHECK(background.state==T_READY && ui.state==T_READY && ui.effective_priority==middle.effective_priority);
    uint64_t switches=g_sched_switches;
    CHECK(!task_yield_process() && g_current==&middle && g_sched_switches==switches);
    task_start(&normal);              /* a thread of the same process, ready at its level */
    CHECK(normal.state==T_READY && normal.effective_priority==middle.effective_priority);
    CHECK(task_yield_process() && g_current!=&middle && middle.state==T_READY && g_sched_switches==switches+1);
    /* A kernel task (no process) never yields through this call. */
    ui.process=0; running(&ui); switches=g_sched_switches;
    CHECK(!task_yield_process() && g_current==&ui && g_sched_switches==switches);
    ui.state=T_BLOCKED; ui.prio=P_NORMAL; priority_update(&ui); task_focus(0);
    puts("fx-scperf process-local yield: no switch with only other processes ready (same level or below), "
         "a yield when a thread of its own process is ready at its level, none for a kernel task PASS");
}
/* fx-gtad3d round 3 (item 3): an accelerator stop beside a busy program
 * (T23 boot 187: the Savage stop of a lease revoke on the display worker,
 * P_NORMAL 7, while the game's movie decoder ran at 10-11: engine_us=8198715,
 * the boot's other stops 78-194 ms). The stop busy-waits its hardware delays
 * with a kernel safe point every step (hw_delay.h), so below the decoder it
 * ran only on the 100 ms starvation dispatch, one tick each time. fbdev.c
 * accel_stop raises the stopping task to SCHED_BOOST_CAP for the stop with
 * task_set_base, as fx-22's full-screen return does (Win95 DDK
 * Time_Critical_Boost). The replay: 80 ms of stop work, before and after. */
static unsigned stop_replay(bool raise, unsigned *first)
{
    foreground_reset(); task_focus(&middle);
    task_set_base(&middle,P_NORMAL,8);      /* the decoder: 8 + the foreground 2 = 10 */
    CHECK(middle.effective_priority==10 && storage_io.effective_priority==CIUKI_SCHED_NORMAL);
    running(&middle);
    if (raise) task_set_base(&storage_io,P_NORMAL,SCHED_BOOST_CAP);
    task_start(&storage_io); kpreempt_point();
    uint32_t boosts=g_starvation_boosts;
    unsigned elapsed=fg_run(&storage_io,80,20000,first);
    if (raise) {
        CHECK(storage_io.effective_priority==SCHED_BOOST_CAP && g_starvation_boosts==boosts);
        task_set_base(&storage_io,P_NORMAL,0);
        CHECK(storage_io.effective_priority==CIUKI_SCHED_NORMAL);
    }
    task_set_base(&middle,P_NORMAL,0); task_focus(0);
    return elapsed;
}
static void stop_raise_replay_test(void)
{
    unsigned first, before=stop_replay(false,&first);
    printf("fx-gtad3d stop beside a decoder at 10, worker at 7: 80 ms of stop work done in %u ms (first dispatch %u ms)\n",before,first);
    CHECK(before!=UINT32_MAX && before>=5000);
    unsigned after=stop_replay(true,&first);
    printf("fx-gtad3d stop raised to %u: 80 ms of stop work done in %u ms (first dispatch %u ms)\n",SCHED_BOOST_CAP,after,first);
    CHECK(after<=81 && first<=1);
    puts("fx-gtad3d stop raise: the accelerator stop beside a busy program finishes in its own work time (was about 100 times longer) PASS");
}
#ifndef SCHED_PRIORITIES_TEST_MAIN
#define SCHED_PRIORITIES_TEST_MAIN main
#endif
int SCHED_PRIORITIES_TEST_MAIN(int argc,char **argv)
{
    if(argc==2 && !strcmp(argv[1],"--benchmark"))return benchmark();
    mappings();
    device_donation_recovery();
    input_and_io();completion_test();inversion_test();withdrawal_tests();cycle_test();fifo_test();fifo_cancellation();combined_load();saturation_test();
    input_forwarding();dosvm_wait_dependency_test();dosvm_wait_combined_load();
    reservation_inheritance_test();holder_dispatch_test();idle_reader_inheritance_test();foreground_process_test();start_boost_test();compositor_class_test();channel_request_lifetime();
    lowered_worker_test();
    raw_input_test();
    logon_ui_class_test();
    frame_boost_test();
    process_yield_test();
    stop_raise_replay_test();
    return 0;
}
