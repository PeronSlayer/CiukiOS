/* The production scheduler, FIFO lock and fs_service. Only the context
 * switch, clock and cached memory-copy workload are modeled. */
#define SCHED_PRIORITIES_TEST_MAIN priorities_fixture_main
#include "../scheduler_priorities_test.c"
uint32_t ticks_lo(void) { return (uint32_t)g_ticks; }
void kwork_yield(void) { task_yield(); }
#include "fs_service_policy.inc"

static unsigned switches_in_copy;
static void run_spinner(void)
{
    if (g_current!=&normal) switches_in_copy++;
}
int main(void)
{
    static uint8_t resident[8192], copy[8192];
    unsigned worst=0;
    for (unsigned worker=0;worker<2;worker++) {
        foreground_reset(); task_focus(&middle);
        /* Same process, busy UI at a higher relative thread priority. */
        task_set_base(&middle,P_NORMAL,8);
        running(&normal); task_start(&middle);
        fs_lock_init(&fifo); fs_lock_classify(&fifo,worker ? 1 : 3,0); fs_lock_take(&fifo);
        service_tick=0; fs_worker=worker ? &normal : 0;
        struct cost_probe cost={0}; normal.cost=&cost;
        uint64_t start=g_ticks;
        switches_in_copy=0; latency_switch_hook=run_spinner;
        for (unsigned i=0;i<17;i++) {
            /* 100 us per hit deliberately overstates a resident hash
             * walk/copy. Cross a PIT edge within the 8 KiB/17-hit turn. */
            if (i==9) run_tick(0); else cycles+=100;
            fs_service();
            CHECK(g_current==&normal && !switches_in_copy);
            if (i<16) memcpy(copy+i*512,resident+i*512,512);
        }
        unsigned elapsed=(unsigned)(g_ticks-start);
        if (elapsed>worst) worst=elapsed;
        CHECK(!memcmp(copy,resident,sizeof(copy)));
        printf("fx-t23lease cached-read service worker=%u elapsed_ms=%u handoffs=%u\n",
               worker,elapsed,switches_in_copy);
        CHECK(elapsed==1 && !switches_in_copy && !cost.yields);
        CHECK(normal.preempt_holds && normal.fs_bookkeeping_holds==1 && fifo.held);
        fs_lock_drop(&fifo);
        latency_switch_hook=0;
        fs_service(); /* deferred preemption remains available unlocked */
        CHECK(g_current==&middle && !normal.preempt_holds && !normal.fs_bookkeeping_holds);
        normal.cost=0; latency_switch_hook=0; fs_worker=0;
    }
    /* Nesting/try-lock, ordinary drop and owner death use the same count. */
    foreground_reset();running(&normal);
    fs_lock_init(&fifo);fs_lock_classify(&fifo,1,0);fs_lock_take(&fifo);
    fs_lock nested;fs_lock_init(&nested);fs_lock_classify(&nested,3,0);
    CHECK(fs_lock_try_take(&nested) && normal.fs_bookkeeping_holds==2);
    fs_lock_drop(&fifo);CHECK(normal.fs_bookkeeping_holds==1);
    ksync_task_exit(&normal);CHECK(!normal.fs_bookkeeping_holds && !nested.held);
    /* Long cache scans retain the existing 2 ms cooperation contract. */
    foreground_reset();running(&normal);task_start(&middle);
    fs_lock_init(&fifo);fs_lock_classify(&fifo,3,0);fs_lock_take(&fifo);
    service_tick=0;run_tick(0);run_tick(0);fs_service();
    CHECK(g_current!=&normal);running(&normal);fs_lock_drop(&fifo);
    /* A long volume operation keeps its deliberate scheduling boundary. */
    foreground_reset();running(&normal);task_start(&middle);
    fs_lock_init(&fifo);fs_lock_classify(&fifo,2,'C');fs_lock_take(&fifo);
    service_tick=0;run_tick(0);fs_service();
    CHECK(g_current!=&normal && !normal.fs_bookkeeping_holds);
    running(&normal);fs_lock_drop(&fifo);
    printf("PASS fx-t23lease resident copy under CPU-bound sibling: max=%u ms (17 modeled 100-us hits), zero short locked handoffs; long cache scans and volume work still schedule\n",worst);
    return 0;
}
