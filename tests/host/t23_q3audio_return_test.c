/* fx-q3audio: T23 replay of the Quake III lease return beside the audio
 * refill (trial log of 2026-11-18 11:46, image identity 5f238c27; private
 * record, cited in docs/validation/fx-q3audio.md).
 *
 * Trial facts: five transport underruns, each one record after
 * `[savage-ddx] step=leave_vt` (game exit or vid_restart), with
 * `task=desktop stretch_ms=161..174` and `gap_us=172063/174611`, while the
 * session lead was already 30 periods (160 ms at 48 kHz). The desktop task
 * runs the lease return (display_present revoke -> display_set_impl ->
 * savage_display_end -> upstream SavageLeaveVT -> SavageWriteMode ->
 * SavageGEReset), whose usleep(10000) steps were busy waits without a
 * kernel safe point.
 *
 * Production code run unmodified: the scheduler (task.c slice: run queues,
 * device class, audio class, kpreempt_point, sleeping), sync.c (kwait,
 * ordered timers), cpustat and the fx-q3audio delay policy
 * (ciuki/hw_delay.h). Modeled: CPU time at 1 us resolution, the PIT, the
 * AC'97 DMA consumption of 256-frame periods at 48 kHz, udelay (busy CPU of
 * the requested length, the production bounds), and the GE reset's wait
 * sequence, verbatim from xf86-video-savage 2.3.9 SavageGEReset: one
 * usleep(10000), then per round two usleep(10000) around the CR66 reset
 * pulse and one after DEST_SRC_STR, and one more for a round whose status
 * check fails.
 *
 * Policies: `pre` is the fx-q3front platform_delay loop verbatim (udelay
 * steps, no safe point: negative control); `fix` is hw_delay_us.
 * SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE
#include <ucontext.h>
#include <sys/wait.h>
#include <unistd.h>
#pragma clang diagnostic ignored "-Wmacro-redefined"
#define HOST_SYNC_TIMERS
#define main latency_fixture_main
#include "kernel_latency_test.c"
#undef main
#define ktime_cycles sync_unused_cycles
#define udelay sync_unused_udelay
#include "../../src/kernel/core/sync.c"
#undef udelay
#undef ktime_cycles
#include <ciuki/hw_delay.h>
static void timer_fixture_reset(void)
{
    timer_root=timer_first=timer_due_head=timer_due_tail=0;
    memset(&timer_stats,0,sizeof(timer_stats));deferred_fn=0;
}
bool g_cpu_tsc=true;
void klog(const char *fmt,...) { (void)fmt; }

/* ---- coroutines: one per task; the scheduler's switch_context swaps ---- */
#define CORO_STACK (256u * 1024u)
struct coro { struct task *t; void (*fn)(void *); ucontext_t ctx; char *stack; bool preemptible; };
static struct coro coros[8];
static unsigned coro_count;
static ucontext_t main_ctx;
static struct task *on_cpu;
static struct coro *coro_of(const struct task *t)
{
    for (unsigned i=0;i<coro_count;i++) if (coros[i].t==t) return &coros[i];
    CHECK(false); return 0;
}
static void coro_entry(unsigned i) { flags=0x200; coros[i].fn(0); CHECK(false); }
static void coro_add(struct task *t, void (*fn)(void *), bool preemptible)
{
    CHECK(coro_count<8);
    struct coro *c=&coros[coro_count];
    *c=(struct coro){.t=t,.fn=fn,.preemptible=preemptible,.stack=malloc(CORO_STACK)};
    CHECK(c->stack && !getcontext(&c->ctx));
    c->ctx.uc_stack.ss_sp=c->stack; c->ctx.uc_stack.ss_size=CORO_STACK; c->ctx.uc_link=0;
    makecontext(&c->ctx,(void (*)(void))coro_entry,1,coro_count);
    coro_count++;
}
static void replay_switch(void)
{
    struct task *prev=on_cpu, *next=g_current;
    if (prev==next) return;
    on_cpu=next;
    CHECK(!swapcontext(&coro_of(prev)->ctx,&coro_of(next)->ctx));
}

/* ---- scenario and results ---- */
struct scenario {
    const char *name;
    bool fix;                 /* hw_delay_us, else the fx-q3front loop */
    unsigned failed_rounds;   /* GE reset rounds whose status check fails */
    unsigned lead;            /* session lead in periods (trial: 30) */
};
struct result {
    bool completed;
    unsigned underruns, leave_ms, max_gap_us, refill_runs;
};
static struct scenario sc;
static struct result res;
#define RETURN_AT_MS 500u
#define END_AT_MS 1500u
#define REFILL_US 150u        /* one refill service (trial refill 0.33-0.69 ms / 10 ms) */
static struct task desktop, game, refill;
static uint64_t published, last_refill;

static uint64_t boundary(void) { return 1+(g_ticks+1)*1000; }
static void finish(void);
static void do_tick(void)
{
    uint32_t saved=flags; flags=0;
    g_ticks++;
    struct trap_frame tf={.vector=0x20,.cs=coro_of(on_cpu)->preemptible ? 0x1b : 8};
    uint64_t start=cpu_irq_enter(&tf); sched_tick(); cpu_irq_leave(start);
    flags=0x200;
    for (unsigned n=0;deferred_fn && n<1024;n++) { kwork_fn fn=deferred_fn; deferred_fn=0; fn(deferred_arg); }
    flags=saved;
    if (g_ticks>=END_AT_MS) finish();
}
static void cpu(uint64_t us)
{
    while (us) {
        uint64_t room=boundary()-cycles, step=us<room ? us : room;
        cycles+=step; us-=step;
        if (cycles==boundary()) {
            do_tick();
            /* IRQ return to ring 3 preempts; the kernel only at safe points. */
            if (coro_of(on_cpu)->preemptible && g_need_resched) schedule();
        }
    }
}
/* core/sync.c udelay bounds; the wait itself is busy CPU. */
int udelay(uint32_t us)
{
    if (us>1000 || (!(read_eflags()&0x200) && us>50)) return -EINVAL;
    cpu(us); return 0;
}
/* AC'97 DMA: 256-frame periods at 48 kHz (16000/3 us each). */
static uint64_t retired(void) { return (cycles-1)*3/16000; }

/* ---- the delay services ---- */
/* Negative control: s3savage/platform.c platform_delay before fx-q3audio. */
static int pre_delay(unsigned us)
{
    while(us){
        unsigned part=us>1000u?1000u:us;
        int e=udelay(part);
        if(e==-EINVAL && part>50u){part=50u;e=udelay(part);}
        if(e)return e;
        us-=part;
    }
    return 0;
}
static int usleep_model(unsigned us) { return sc.fix ? hw_delay_us(us,HW_DELAY_STEP_US,0) : pre_delay(us); }
/* SavageGEReset (xf86-video-savage 2.3.9 savage_driver.c 4369-4440), waits only. */
static void ge_reset(unsigned failed)
{
    CHECK(!usleep_model(10000));
    for (unsigned r=1;r<10;r++) {
        CHECK(!usleep_model(10000)); cpu(5);   /* CR66 | 0x02 */
        CHECK(!usleep_model(10000)); cpu(5);   /* CR66 & ~0x02 */
        cpu(20);                               /* WaitIdleEmpty, DEST_SRC_STR */
        CHECK(!usleep_model(10000));
        if (r<=failed) { CHECK(!usleep_model(10000)); continue; } /* "restarting S3 graphics engine reset" */
        break;
    }
}

/* ---- task bodies ---- */
static void idle_main(void *arg)
{
    (void)arg;
    for (;;) { cycles=boundary(); do_tick(); if (g_need_resched || rq_any()) schedule(); }
}
static void refill_main(void *arg)
{
    (void)arg;
    for (;;) {
        uint64_t now=cycles, done=retired();
        if (last_refill && now-last_refill>res.max_gap_us) res.max_gap_us=(unsigned)(now-last_refill);
        if (published && done>=published) res.underruns++;   /* DMA ran past the published end */
        published=done+sc.lead; last_refill=now; res.refill_runs++;
        cpu(REFILL_US);
        task_sleep_ms(2);
    }
}
static void game_main(void *arg) { (void)arg; for (;;) cpu(1000); }
static void desktop_main(void *arg)
{
    (void)arg;
    task_sleep_ms(RETURN_AT_MS);
    /* The lease return enters the kernel: no preemption but safe points. */
    coro_of(&desktop)->preemptible=false;
    uint64_t t0=cycles;
    cpu(300);                       /* revoke bookkeeping, LeaveVT register restore */
    ge_reset(sc.failed_rounds);     /* SavageWriteMode: CR66 bit 0 set after 3D */
    cpu(300);
    res.leave_ms=(unsigned)((cycles-t0)/1000);
    coro_of(&desktop)->preemptible=true;
    res.completed=true;
    for (;;) task_sleep_ms(100);
}
static void finish(void)
{
    if (published && retired()>=published) res.underruns++;
    CHECK(!swapcontext(&coro_of(on_cpu)->ctx,&main_ctx));
    CHECK(false);
}
static struct task *add_task(struct task *t, const char *name, uint32_t id, enum task_prio prio, bool user)
{
    *t=(struct task){.id=id,.generation=1,.prio=prio,.state=T_BLOCKED,.user=user};
    strcpy(t->name,name);
    t->all_next=idle.all_next; idle.all_next=t;
    return t;
}
static void child(void)
{
    reset();
    normal.state=hog.state=ui.state=T_BLOCKED; idle.all_next=0;
    latency_switch_hook=replay_switch;
    waiters=0; held=0; owned_queues=0; propagating=false; dependents=0;
    coro_add(&idle,idle_main,false); on_cpu=&idle;
    add_task(&game,"quake3.exe",99,P_NORMAL,true); coro_add(&game,game_main,true);
    add_task(&desktop,"desktop",47,P_NORMAL,true); coro_add(&desktop,desktop_main,true);
    add_task(&refill,"audio-refill",20,P_DEVICE,false); coro_add(&refill,refill_main,false);
    task_set_audio_class(&refill);
    task_start(&refill); task_start(&game); task_start(&desktop);
    CHECK(!swapcontext(&main_ctx,&coro_of(&idle)->ctx));
}
static struct result run(const struct scenario *s)
{
    int fd[2]; CHECK(!pipe(fd));
    fflush(stdout);
    pid_t pid=fork(); CHECK(pid>=0);
    if (!pid) {
        close(fd[0]); sc=*s; memset(&res,0,sizeof(res)); published=last_refill=0;
        child();
        CHECK(write(fd[1],&res,sizeof(res))==(ssize_t)sizeof(res));
        _exit(0);
    }
    close(fd[1]);
    struct result r; CHECK(read(fd[0],&r,sizeof(r))==(ssize_t)sizeof(r));
    close(fd[0]);
    int status=0; CHECK(waitpid(pid,&status,0)==pid && WIFEXITED(status) && !WEXITSTATUS(status));
    return r;
}
#ifndef Q3AUDIO_MAIN
#define Q3AUDIO_MAIN main
#endif
int Q3AUDIO_MAIN(void)
{
    g_tsc_per_ms=1000;
    static const struct scenario cases[]={
        {"trial: GE reset, 3 failed rounds (160 ms), lead 30, pre-fx-q3audio",false,3,30},
        {"trial: GE reset, 3 failed rounds (160 ms), lead 30, fx-q3audio",true,3,30},
        {"one clean round (40 ms), nominal lead 8, pre-fx-q3audio",false,0,8},
        {"one clean round (40 ms), nominal lead 8, fx-q3audio",true,0,8},
        {"5 failed rounds (240 ms, past any AC'97 ring), lead 30, pre",false,5,30},
        {"5 failed rounds (240 ms, past any AC'97 ring), lead 30, fx-q3audio",true,5,30},
    };
    enum { N=sizeof(cases)/sizeof(*cases) };
    struct result r[N];
    puts("FX-Q3AUDIO replay T23 2026-11-18: Quake III lease return (SavageLeaveVT GE reset) beside the audio refill:");
    for (unsigned i=0;i<N;i++) {
        r[i]=run(&cases[i]);
        printf("  %-68s leave=%u ms underruns=%u max_refill_gap=%u us refills=%u\n",
               cases[i].name,r[i].leave_ms,r[i].underruns,r[i].max_gap_us,r[i].refill_runs);
        CHECK(r[i].completed);
    }
    /* The control reproduces the trial: a 160 ms kernel stretch, the refill
     * held off as long, an underrun at the 30-period lead. */
    CHECK(r[0].leave_ms>=150 && r[0].leave_ms<=180 && r[0].max_gap_us>=150000 && r[0].underruns>=1);
    CHECK(r[2].max_gap_us>=40000);   /* one clean round: 40 ms of the 42.7 ms nominal lead */
    CHECK(r[4].underruns>=1);
    /* fx-q3audio: the same waits, the refill keeps its 2 ms cadence (one
     * safe point per udelay step) and never underruns, whatever the lead. */
    for (unsigned i=1;i<N;i+=2) {
        CHECK(!r[i].underruns && r[i].max_gap_us<=3000);
        CHECK(r[i].leave_ms>=r[i-1].leave_ms);           /* the full upstream wait is kept */
        /* Busy steps with safe points: a CPU-bound game at the desktop's
         * level shares the CPU round-robin at each slice end, so the return
         * takes at most twice its wait plus the refill (upstream usleep
         * would sleep instead; see the validation record). */
        CHECK(r[i].leave_ms<=2*r[i-1].leave_ms+20);
    }
    puts("FX-Q3AUDIO gates: the pre-fx-q3audio control reproduces the trial underrun (160 ms stretch, lead 30); with hw_delay_us the refill gap stays <= 3 ms and no scenario underruns PASS");
    return 0;
}
