/* 101-a: real formatted output -> RAM logger -> aligned VFS writes.
 * SPDX-License-Identifier: GPL-2.0-only */
#define CIUKI_CPU_H
#include <stdlib.h>
#include <ciuki/kernel.h>
#include <ciuki/cpustat.h>
static uint32_t irq_save(void) { return 0x200; }
static void irq_restore(uint32_t f) { (void)f; }
static void cli(void) { }
static void hlt(void) { abort(); }
static uint32_t read_cr2(void) { return 0; }
struct ciuki_boot_info g_boot;
static bool window_active;
bool cpu_diagnostic_active(void) { return window_active; }
void serial_write(const char *s,size_t n) { (void)s; (void)n; }
void console_write(const char *s,size_t n) { (void)s; (void)n; }
void serial_panic(void) { }
void console_reclaim(void) { }
void console_set_color(uint32_t fg,uint32_t bg) { (void)fg; (void)bg; }
#define main previous_bootlog_main
#include "bootlog_test.c"
#undef main
#include "../../src/kernel/core/output.c"

static void statistics(void)
{
    klog_periodic("[cpu] window_ms=2000 interactive_pm=327 switches=11594");
    klog_periodic("[sched] device_overrun task=storage-writer#15 count=22 consumed_us=3787");
    klog_periodic("[kernel] irqoff_long site=c019bd31 us=2129 phase=ldt/debug");
    klog_periodic("[kernel] smi count=1 max_us=2117");
    klog_periodic("[kernel] smi_coincide ec_near=2");
    klog_periodic("[ec] thinkpad keys nvram_polls=20");
    klog_periodic("[storage] queue name=ata0 depth=0/0/0");
    klog_periodic("[kernel] bootlog writes=1 bytes=32768");
}
int main(void)
{
    setvbuf(stdout,NULL,_IONBF,0);
    uint64_t bytes[2];
    for (unsigned logged=0;logged<2;logged++) {
        reset_model(); g_boot.flags=logged ? CBI_F_VERBOSE : 0;
        CHECK(!bootlog_activate(&fs,true,1));
        for (unsigned w=0;w<30;w++) {
            model_now+=2000;
            window_active=!logged && !w; /* admitted first normal window */
            statistics(); window_active=false;
            if (bootlog_due(model_now)) CHECK(!bootlog_drain());
        }
        CHECK(!bootlog_shutdown());
        struct bootlog_stats s=snapshot(); bytes[logged]=s.bytes_written;
        printf("101-a statistics disk replay: logged=%u windows=30 writes=%llu bytes=%llu protected_dropped=%u\n",
            logged,(unsigned long long)s.writes,(unsigned long long)s.bytes_written,s.dropped_protected);
        CHECK(s.writes==(logged ? 3u : 1u) && !s.dropped_protected);
        CHECK(disk_count("interactive_pm=327")== (logged ? 30u : 1u));
    }
    CHECK(bytes[0]==32768 && bytes[1]==98304);
    /* Quiet hour with one real event per second plus periodic hardware
     * evidence: exercise physical aligned
     * bytes, not a text-size estimate. Every event is kept, sparse tails
     * coalesce, explicit durability still bypasses the cadence. */
    reset_model(); g_boot.flags=0; window_active=false;
    CHECK(!bootlog_activate(&fs,true,1));
    for (unsigned second=0;second<3600;second++) {
        model_now=second*1000;
        statistics();
        klog("[win32] activity pid=6 tid=6 task=6 start_ms=%u end_ms=%u user_ms=0 kernel_ms=1 blocked_ms=999",
            second*1000,(second+1)*1000);
        if (!(second%2)) klog_periodic("[kernel] smi_regs en=00000000 sts=00000000 rise=00000000 mitigated=00000000 rearm=0 legkey=0000/0000/0000");
        if (!(second%60)) {
            klog_periodic("[storage] barrier task=storage-writer#15 start_ms=%u end_ms=%u ms=12 bytes=32768 error=0",
                second*1000,second*1000+12);
            for (unsigned owner=0;owner<24;owner++)
                klog("[mem] ledger profile=periodic snapshot=%u owner=%u resident=10",second/60,owner);
        }
        if (bootlog_due(model_now)) CHECK(!bootlog_drain());
    }
    CHECK(!bootlog_shutdown());
    struct bootlog_stats hour=snapshot();
    CHECK(hour.bytes_written<=3u*1024u*1024u && !hour.dropped_protected && !hour.budget_dropped_lines);
    CHECK(disk_count("[win32] activity")==3600 && disk_count("[mem] ledger")==1440);
    CHECK(disk_count("[kernel] smi_regs")==1800 && disk_count("[storage] barrier")==60);
    printf("fx-t23noise quiet hour: events=6900 physical_writes=%llu physical_bytes=%llu protected_dropped=%u\n",
        (unsigned long long)hour.writes,(unsigned long long)hour.bytes_written,hour.dropped_protected);
    /* Normal milestones, faults and unknown periodic producers still reach
     * the protected sink. Only recognized performance records are opt-in. */
    reset_model(); g_boot.flags=0; window_active=false;
    klog("[storage] failure test=protected");
    klog_periodic("[kernel] lock_order violations=1");
    klog_periodic("[new-device] error=preserved");
    CHECK(!bootlog_activate(&fs,true,1)); drain(); CHECK(!bootlog_shutdown());
    CHECK(disk_count("failure test=protected")==1 && disk_count("lock_order violations=1")==1 &&
          disk_count("[new-device] error=preserved")==1);
    puts("PASS output/bootlog: sparse writes coalesced, all logged trial rows, normal faults and unknown producers retained");
    return 0;
}
