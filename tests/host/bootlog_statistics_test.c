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
        CHECK(s.writes==(logged ? 30u : 1u) && !s.dropped_protected);
        CHECK(disk_count("interactive_pm=327")== (logged ? 30u : 1u));
    }
    CHECK(bytes[0]==4096 && bytes[1]==131072);
    /* Quiet hour with one activity statistic per second plus periodic hardware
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
    static const char *const sparse[]={
        "[cpu] task=sample", "[mem] ledger profile=periodic owner=1",
        "[mem] activity owner=1", "[kernel] smi_regs en=0",
        "[win32] activity pid=6", "[storage] barrier task=writer error=0",
        /* fx-idlework: an empty queue's counters, its unit rows, the pager and APM cost windows */
        "[storage] queue name=ata0 depth=0/0/0 age_ms=0 issued=9668", "[storage] queue name=ata0 unit=0 dma=1",
        "[pager] stats state=1 extents=1", "[apm] window calls=89 events=0"
    };
    for (unsigned periodic=0;periodic<2;periodic++)
        for (unsigned kind=0;kind<sizeof(sparse)/sizeof(sparse[0]);kind++) {
            reset_model(); CHECK(!bootlog_activate(&fs,true,1));
            klog("initial event"); CHECK(!bootlog_drain());
            model_now=BOOTLOG_METADATA_MS; CHECK(!bootlog_drain());
            model_now=6000; window_active=true;
            if (periodic) klog_periodic("%s",sparse[kind]);
            else klog("%s",sparse[kind]);
            window_active=false;
            CHECK(!bootlog_due(model_now));
            model_now=15999; CHECK(!bootlog_due(model_now));
            model_now=16000; CHECK(bootlog_due(model_now) && !bootlog_drain());
            CHECK(disk_count(sparse[kind])==1 && !snapshot().queued);
            CHECK(published_size==snapshot().size && !bootlog_shutdown());
        }
    puts("PASS Round 2 + fx-idlework: all ten statistic classes / both APIs persist at the 10-second boundary");
    /* A fault after a quiet period persists within one worker drain,
     * including the statistic tail in the other (prefix/runtime) stream.
     * Check all named evidence classes and both producer entry points. */
    static const char *const events[]={
        "[kernel] warning test=1", "[kernel] error test=1",
        "[kernel] fault vector=14", "[watchdog] timeout test=1",
        "[kernel] panic test=record-only", "[win32] not-responding pid=6",
        "[desktop] stall input_pending=1", "[dosvm] fullscreen=1 vm=1",
        "[dosvm] lifecycle stage=stop vm=1", "[dosvm] dpmi fail vm=1",
        "[vm-audio] irq_wait vm=1", "[storage] error code=-5",
        "[storage] barrier task=writer error=-5", "[new-device] event=1",
        "[kernel] smi count=1", "[kernel] smi_coincide count=1",
        "[kernel] bootlog writes=1", "[sched] device_overrun count=1",
        "[storage] queue depth=1", "[mem] pressure pending=1",
        /* fx-idlework: work waiting in a queue, a queue without worker, the APM window setup */
        "[storage] queue name=ata0 depth=1/0/0 age_ms=5200 issued=3", "[storage] queue name=ata0 worker=unavailable",
        "[apm] window ranges=2 source=fadt"
    };
    for (unsigned periodic=0;periodic<2;periodic++)
        for (unsigned event=0;event<sizeof(events)/sizeof(events[0]);event++) {
            reset_model(); CHECK(!bootlog_activate(&fs,true,1));
            klog("initial event"); CHECK(!bootlog_drain());
            model_now=1234;
            klog("[mem] ledger profile=periodic owner=1");
            klog_periodic("[kernel] smi_regs en=0");
            CHECK(!bootlog_due(model_now)); unsigned before=calls;
            window_active=true; /* preserve the existing output diagnostic gate */
            if (periodic) klog_periodic("%s",events[event]);
            else klog("%s",events[event]);
            window_active=false;
            CHECK(calls==before && bootlog_due(model_now));
            CHECK(!bootlog_drain() && !snapshot().queued);
            CHECK(disk_count(events[event])==1);
            CHECK(disk_count("[mem] ledger")==1 && disk_count("[kernel] smi_regs")==1);
            model_now+=BOOTLOG_SPARSE_MS;
            if (bootlog_due(model_now)) CHECK(!bootlog_drain());
            CHECK(published_size==snapshot().size);
            CHECK(!bootlog_shutdown());
        }
    puts("PASS Round 2 + fx-idlework: 46 event/API combinations drain faults and both statistic streams within one turn");
    /* Exhaust the statistic budget; kernel faults and failed barriers must
     * still be admitted, rather than inheriting a broad subsystem budget. */
    reset_model(); CHECK(!bootlog_activate(&fs,true,1));
    klog("initial event"); CHECK(!bootlog_drain()); model_now=1000;
    window_active=true;
    /* fx-t31-ui review: the boot's first windows take the stall-dump limit */
    for (unsigned i=0;i<BOOTLOG_DUMP_KIND_LINES+1;i++)
        klog_periodic("[cpu] task=flood sample=%u",i);
    CHECK(snapshot().budget_dropped_lines==1);
    klog_periodic("[kernel] fault vector=14");
    klog_periodic("[storage] barrier task=writer error=-5");
    window_active=false;
    CHECK(bootlog_due(model_now) && !bootlog_drain());
    CHECK(disk_count("[kernel] fault vector=14")==1);
    CHECK(disk_count("[storage] barrier task=writer error=-5")==1);
    CHECK(snapshot().budget_dropped_lines==1 && !snapshot().dropped_protected);
    CHECK(!bootlog_shutdown());
    /* Metadata for an earlier event cannot slide with newer sparse tails. */
    reset_model(); CHECK(!bootlog_activate(&fs,true,1));
    klog("initial event"); CHECK(!bootlog_drain());
    model_now=1000; klog("second event"); CHECK(!bootlog_drain());
    model_now=2000; klog("[win32] activity pid=6");
    model_now=9999; CHECK(!bootlog_due(model_now));
    model_now=10000; CHECK(bootlog_due(model_now) && !bootlog_drain());
    CHECK(published_size==snapshot().size && !snapshot().queued);
    CHECK(!bootlog_shutdown());
    /* 4 KiB alignment must still stop at the runtime ring boundary even
     * though a 32 KiB maximum batch could span it. */
    reset_model(); CHECK(!bootlog_activate(&fs,true,1));
    ring_position=BOOTLOG_LIMIT-4096; disk_size=BOOTLOG_LIMIT;
    char crossing[8192]; memset(crossing,'X',4096); memset(crossing+4096,'Y',4096);
    bootlog_capture_ring(crossing,sizeof(crossing)); CHECK(!bootlog_drain());
    CHECK(snapshot().rotations==1 && !snapshot().queued);
    CHECK(!memcmp(disk+BOOTLOG_LIMIT-4096,crossing,4096));
    CHECK(!memcmp(disk+BOOTLOG_PROTECTED,crossing+4096,4096));
    CHECK(!bootlog_shutdown());
    puts("PASS Round 2: metadata bounded despite newer tails; partial-batch ring wrap preserves both sides");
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
    /* fx-idlework: an idle hour of an ordinary boot, every kernel producer at
     * its idle cadence. Before: the empty queue's record every 5-10 s (each
     * log write dirtied the queue again), the pager's unchanged line every
     * 30 s and the APM cost window every 60 s were protected lines, each its
     * own aligned write; stand-ins with an unrecognised prefix replay that.
     * After: the queue and pager speak at their 10 min heartbeat, and with
     * the ledger and the APM window everything shares one write a minute. */
    for (unsigned after=0;after<2;after++) {
        reset_model(); g_boot.flags=0; window_active=false;
        CHECK(!bootlog_activate(&fs,true,1));
        klog("initial event"); CHECK(!bootlog_drain());
        unsigned long long first=snapshot().writes;
        const char *queue=after ? "[storage] queue name=ata0" : "[old-storage] queue name=ata0";
        const char *pager=after ? "[pager] stats" : "[old-pager] stats";
        const char *apm=after ? "[apm] window" : "[old-apm] window";
        for (unsigned second=1;second<=3600;second++) {
            model_now=second*1000ull;
            if (after ? !(second%600) : !(second%10))
                klog("%s depth=0/0/0 age_ms=0 issued=%u merged=0 split=0 cancelled=3 timeout=0 backpressure=0 limit=65536",queue,second);
            if (after ? !(second%600) : !(second%30))
                klog("%s state=1 extents=1 capacity=4096 free=4096 used=0 reserved=0 bad=0 out=0 in=0",pager);
            if (!(second%60)) {
                klog("%s calls=89 events=0 event_calls=59 status_calls=30 skipped=0 max_us=241",apm);
                for (unsigned owner=0;owner<22;owner++)
                    klog("[mem] ledger snapshot=%u zone=%u resident=10",second/60,owner);
            }
            if (bootlog_due(model_now)) CHECK(!bootlog_drain());
        }
        struct bootlog_stats idle=snapshot();
        unsigned long long writes=idle.writes-first;
        printf("fx-idlework idle hour (ordinary boot, kernel producers): %s writes=%llu bytes=%llu protected_dropped=%u\n",
            after ? "after" : "before",writes,(unsigned long long)idle.bytes_written,idle.dropped_protected);
        CHECK(!idle.dropped_protected && !idle.budget_dropped_lines);
        if (after) CHECK(writes<=61);
        else CHECK(writes>=360);
        CHECK(!bootlog_shutdown());
        /* Nothing is lost: every record reaches the disk, at the latest at shutdown. */
        CHECK(disk_count("[mem] ledger")==60*22 && disk_count(apm)==60 && disk_count(queue)==(after ? 6u : 360u));
    }
    puts("PASS fx-idlework: an idle hour's kernel statistics share one aligned write a minute (before: one per record)");
    return 0;
}
