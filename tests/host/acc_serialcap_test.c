/* acc-quake3: real CPU sampler/scheduler/donation, deterministic time.
 * A 90-minute install with a watchdog every 500 ms must fit the UART cap.
 * SPDX-License-Identifier: GPL-2.0-only */
#define HOST_SYNC_TIMERS
#define main latency_fixture_main
#include "kernel_latency_test.c"
#undef main
#define ktime_cycles sync_unused_cycles
#include "../../src/kernel/core/sync.c"
#undef ktime_cycles

static void timer_fixture_reset(void)
{
    timer_root=timer_first=timer_due_head=timer_due_tail=0;
    memset(&timer_stats,0,sizeof(timer_stats)); deferred_fn=0;
}
static unsigned cycle_records;
void klog(const char *fmt,...)
{
    if (!strstr(fmt,"[sched] donation_cycle")) return;
    char line[128]; va_list ap; va_start(ap,fmt);
    vsnprintf(line,sizeof(line),fmt,ap); va_end(ap);
    CHECK(!strcmp(line,"[sched] donation_cycle waiter=4 owner=2"));
    cycle_records++;
}
static unsigned count(const char *prefix)
{
    unsigned n=0;
    for (const char *p=records; *p;) {
        n+=!strncmp(p,prefix,strlen(prefix));
        p=strchr(p,'\n'); if (!p) break; p++;
    }
    return n;
}
static void install(unsigned boot_flags)
{
    reset(); waiters=0; owned_queues=0; dependents=0;
    static struct task extra[49]; memset(extra,0,sizeof(extra));
    for (unsigned i=0;i<ARRAY_SIZE(extra);i++) {
        extra[i]=(struct task){.id=10+i,.generation=1,.prio=P_NORMAL,.state=T_BLOCKED};
        strcpy(extra[i].name,i<13 ? "desktop" : i<16 ? "storage-writer" : "installer");
        extra[i].all_next=i+1<ARRAY_SIZE(extra) ? &extra[i+1] : 0;
    }
    ui.all_next=extra;
    for (struct task *t=all_tasks;t;t=t->all_next) {
        if (t!=&idle) t->state=T_BLOCKED;
        priority_init(t);
    }
    reporter=(struct task){.id=99,.generation=1,.prio=P_DEVICE,.state=T_BLOCKED};
    strcpy(reporter.name,"cpustat"); priority_init(&reporter); stat_task=&reporter;
    g_boot.flags=boot_flags;
    unsigned dumps=0, lines=0, bytes=0, wakes=0;
    uint64_t previous_dump=0;
    static const char stall[]="[desktop] stall stage=shell no_frame_ms=843";
    static char request;
    for (unsigned tick=500;tick<=5400000;tick+=500) {
        g_ticks=tick; cycles=(uint64_t)tick*1000+1;
        /* Repeated polling retains one edge and one real raise until the
         * request ends. It must not churn the holder's priority per poll. */
        g_current=&ui; ksync_depend(&normal,&request,KSYNC_DEPEND_IO);
        CHECK(normal.effective_priority==9 && inherit_used==1 && inherit_events[0].count==1);
        for (unsigned poll=0;poll<100;poll++) ksync_depend(&normal,&request,KSYNC_DEPEND_IO);
        CHECK(normal.effective_priority==9 && inherit_events[0].count==1);
        ksync_depend(0,0,0); CHECK(normal.effective_priority==7 && !dependents);
        g_current=&idle;
        /* Saturate every bounded event family, including overflow slots. */
        for (unsigned i=0;i<17;i++) cpu_overrun(&extra[i],4000);
        for (unsigned i=0;i<5;i++) cpu_audio_overrun(&extra[i],3000);
        for (unsigned i=0;i<9;i++) {
            cpu_inherit(&extra[i],&normal,9,KSYNC_DEPEND_IO);
            cpu_audio_producer(&extra[i],1,1,1000);
        }
        firmware_note(2125); share_stats.turns++; share_stats.group_cycles+=1000;
        cpu_stall_record(stall,sizeof(stall)-1);
        cpu_stall_record(stall,sizeof(stall)-1); /* pending request coalesces */
        if (reporter.state==T_READY) {
            wakes++; rq_remove(&reporter); reporter.state=T_BLOCKED;
        }
        record_bytes=0; records[0]=0; cpu_emit();
        unsigned n=count("[cpu] ")+count("[sched] ");
        if (count("[cpu] window_ms=")) {
            if (!boot_flags && previous_dump) CHECK(tick-previous_dump>=60000);
            previous_dump=tick; dumps++;
            CHECK(count("[cpu] task=")==52 && n<=101);
            CHECK(strstr(records,"reason=io count=1\n"));
            CHECK(strstr(records,"[sched] firmware_credit count=1 us=2125 max_us=2125\n"));
        } else CHECK(!n);
        lines+=n; bytes+=record_bytes+count(""); /* UART expands LF to CRLF */
        CHECK(!cpu_diagnostic_active());
    }
    if (!boot_flags) {
        CHECK(dumps==90 && wakes==90 && lines<=90*101 && bytes<2*1024*1024);
        printf("serialcap install: guest_ms=5400000 tasks=52 watchdog_requests=21600 dumps=%u wakes=%u cpu_sched_lines=%u wire_bytes=%u PASS\n",
               dumps,wakes,lines,bytes);
    } else CHECK(dumps==10800 && wakes==10800); /* explicit diagnostics */
    stat_task=0;
}
static void cycle_flood(void)
{
    reset(); waiters=0; dependents=0; owned_queues=0;
    cycle_records=0; cycle_recorded=false;
    struct kwait q; kwait_init(&q);
    struct kwaiter w={.task=&ui,.queue=&q}; q.head=&w;
    ui.state=T_BLOCKED; normal.depends_on=&ui;
    for (unsigned tick=0;tick<120000;tick++) {
        g_ticks=tick; kwait_set_owner(&q,&normal);
        CHECK(!w.donating && !ui.waiting_on && normal.effective_priority!=9);
    }
    CHECK(cycle_records==120);
    /* Both production call sites share this limiter, including tick zero. */
    g_ticks=119999; donation_cycle_record(&ui,&normal); CHECK(cycle_records==120);
    g_ticks=120000; donation_cycle_record(&ui,&normal); CHECK(cycle_records==121);
    q.head=0; kwait_set_owner(&q,0); normal.depends_on=0;
    printf("serialcap cycles: attempts=120000 warnings=120 refused=120000 PASS\n");
}
int main(void)
{
    install(0);
    install(CBI_F_VERBOSE);
    install(CBI_F_DIAG_VERBOSE);
    install(CBI_F_TEST_REQUEST);
    cycle_flood();
    return 0;
}
