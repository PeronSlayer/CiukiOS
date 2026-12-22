/* Production 3D owner against the real keyed-marker implementation and the
 * unchanged committed/cache VFS fixture. Each variant is a separate boot.
 * SPDX-License-Identifier: GPL-2.0-only */
#define _XOPEN_SOURCE 700
#include <ucontext.h>
#include <ciuki/kheap_limits.h>
#define main old_marker_main
#define klog old_marker_log
#include "display_attempt_test.c"
#undef klog
#undef main
#include <stdlib.h>
#include <ciuki/mm.h>
#include <ciuki/desktop.h>
#include <ciuki/task.h>
#include <ciuki/selftest.h>
#include <ciuki/bootstat.h>
static struct bootstat_record family_boot3;
void bootstat_update_get(struct bootstat_record *out) { *out=family_boot3; }
#include "../../src/kernel/drivers/video/s3savage/savage3d.h"
#include "../../src/kernel/drivers/video/s3savage/mesa_drm.h"
#include "../../src/kernel/drivers/video/s3savage/texture_stage.h"
#include "../../src/kernel/drivers/video/drm/drm.h"
#include <ciuki/agp.h>
#include <ciuki/system_settings.h>
/* fx-q3cpu round 6: attempt.c names the native SETTINGS folder when the
 * native layout is active (variant 76). */
#define THREE_KEY (native_layout_active() ? "C:/CiukiOS/System/Settings/accel-3d-s3savage-5333-8c2e.cfg" : \
                                            "C:/system/settings/accel-3d-s3savage-5333-8c2e.cfg")
bool native_layout_active(void);
struct ciuki_boot_info g_boot;
static struct pci_func pci3={.vendor=0x5333,.device=0x8c2e,.revision=1,.command=3,
    .bar={0xd0000000,0xe0000000,0xf0000000}};
static struct fb_device fb3={.width=1024,.height=768,.pitch=4096,.size=3145728,
    .phys=0xe0000000,.bpp=32,.present=true,.generation=42};
static struct savage2d engine3;
static struct resource claims3[128];   /* fx-q3scanout: variant 92 opens four clients a mode */
static unsigned variant3, claimed3, released3, quarantined3, locked3, stores3, packets3, logs3;
static unsigned shadow_screens3; /* fx-q3cpu round 5 */
/* fx-q3cpu round 6: the shadow page's durable attempt and fallback records
 * (variants 77-80), and the variants that open Mesa clients per mode. */
static unsigned shadow_attempts3,shadow_fallbacks3;
static char shadow_screen3[256],shadow_fallback3[256];
static char bciwc_line3[256]; static unsigned bciwc_records3;   /* fx-bciwc */
#define BCIWC_KEY "C:/system/settings/accel-bciwc-5333-8a22.cfg"
/* fx-bciwc round 2: the variant's second argument (93 fault, 97
 * control_engine|restore, 65 bciwc: the SuperSavage probe's call site), the
 * attempt's later records, and the SuperSavage's key. */
static const char *bciwc_arg3; static char bciwc_attempt3[256]; static unsigned bciwc_releases3;
#define BCIWC_SUPER_KEY "C:/system/settings/accel-bciwc-5333-8c2e.cfg"
static bool bciwc_variant3(void) { return (variant3>=93 && variant3<=99) || (variant3==65 && bciwc_arg3); }
static char display3d_agp3[160],display3d_shadow3[160];   /* fx-q3cpu round 7 */
/* fx-q3exit: 85 is 77 (agp=0, the shadow page under its durable attempt)
 * with the trial's Quake III closes (upd12o boot 62): the display worker's
 * reap and the lease revoke's accelerator stop closing one client, in both
 * orders, and a quarantined service whose claims must not outlive the stop. */
static bool q3exit3(void) { return variant3==85 || variant3==86 || variant3==87; }   /* fx-q3exit round 2: 86 is 85 with a 3D fault; fx-glqual: 87 */
static bool mesa_variant3(void) { return (variant3>=73 && variant3<=84) || q3exit3() || variant3==92 || variant3==100; }   /* fx-q3scanout: 92; fx-hllight Part 2: 100 */
/* fx-q3cpu round 7: 82 is 80 (both attempts left by one freeze) with a
 * DISPLAY3D change made earlier in the boot (present_overlap=1, shadow=1). */
static bool both3(void) { return variant3==80 || variant3==82; }
static char scanout92_line[4][256];   /* fx-q3scanout (variant 92): the last open, enter, leave and totals records */
static bool prepared3, return_busy3;
/* fx-revokebusy (variant 85): fbdev.c's mode change in its close wait or
 * admission (fbdev_change_pending: the reap leaves its client to the stop)
 * and its draining latch (new preparation pins refused: a closer's heap
 * return is deferred to the stop, savage3d_owner.c return_heap). */
static bool revoke_pending3, revoke_draining3;
bool fbdev_change_pending(void) { return revoke_pending3; }
static bool mesa_client3,mesa_teardown3;
/* fx-q3exit (variant 85): the second closer run inside the first one's
 * shadow attempt marker write (the trial's blocking point), the [3d] mesa
 * close records, and the end of the variant after the class case. */
static void (*reentry85)(void);
static unsigned reentries85,mesa_closes85,mesa_quarantine_closes3;
static bool finished85;
static bool agp_open_fault3;
/* fx-q3exit round 2: a stop runs (the fbdev presenter held: no marker I/O),
 * the closer run at the stop's "[3d] mesa close" record, and the last
 * "[3d] mesa attempt_end" record. */
static bool presenter85;
static void (*reentry_close85)(void);
static char attempt_end85[256];
/* fx-agpport (variant 74): the last [3d] mesa heaps record. */
static char mesa_heaps74[256];
/* fx-savageagp: the last [agp] fallback record and the [agp] attempt lines. */
static char agp_fallback76[256];
static unsigned agp_attempts76,agp_refusals74;
static char plane_record76[256];
static unsigned plane_records76;
/* fx-savage16 (variant 73): the last [3d] mesa open record. */
static char mesa_open73[256];
static char mesa_zero83[160];   /* fx-anim3d round 2: the last [3d] mesa zero record */
/* fx-hlstep: the last [3d] mesa refusal and refusal-buffer records, and their count. */
static char refusal_line93[2][256];
static unsigned refusals93;
static unsigned mesa_fill_count3,mesa_fail_fill3;
static unsigned mesa_entries3;
static unsigned take_busy3;
static void *allocations3[512];
static unsigned allocations_count3, reserves3, page_live3, prepare_ok3, minimum_started3;
static uint32_t page_sizes3[512], page_bytes3;
static unsigned page_attempts3, page_failures3, fail_page3=UINT32_MAX;
static void (*worker3)(void *);
static bool frame3, worker_running3;
static uint64_t now3;
/* fx-q3native: the img55 lease's 2D activation holds the display pin. */
static unsigned busy72;
static bool refused72; /* fx-q3lease3: 2D of the mode was refused (retained attempt) */
static unsigned prepares3, paced_yields3, client_sleeps3, cost_queries3;
static unsigned enumeration_queries;
static ucontext_t mode_caller, mode_worker;
static unsigned char mode_stack[128*1024];
static bool mode_probe_paused, mode_probe_done;
static enum task_prio probe_priority3;
static unsigned cancelled_slices3, cost_parts3;
static bool mode_bridge_active3;
static bool mode_variant3(void) { return variant3==47 || variant3==52 || (variant3>=54 && variant3<=56); }
bool owner_mode_interrupted(void);
void owner_mode_setup(struct savage2d *);
int owner_mode_prepare(uint32_t);
void owner_mode_prepared(void);
int owner_mode_prepare_cancel(uint32_t,void (*)(void));
void owner_mode_fullscreen(void);
void owner_mode_resume(void)
{
    assert(mode_probe_paused && !mode_probe_done && prepared3 && !locked3);
    /* A continuously runnable normal task wins over an idle worker. */
    if (variant3==54 && probe_priority3==P_IDLE) return;
    worker_running3=true;
    assert(!swapcontext(&mode_caller,&mode_worker));
    worker_running3=false;
    assert(mode_probe_done && !prepared3 && !size_of(THREE_KEY));
}
static void mode_probe_entry(void)
{
    worker3(0); mode_probe_done=true;
    assert(!swapcontext(&mode_worker,&mode_caller));
    abort();
}
void owner_enumerate_formats(void);
int owner_enumeration_exchange(struct ciuki_w32_render3d_args *a,void *payload)
{
    assert(a->action==CIUKI_R3D_QUERY && payload);
    enumeration_queries++;
    return savage3d_owner_prepare(fb3.generation);
}
static uint32_t heap_first3=0x300000;
/* fx-savagefam: the tiled aperture the owner claims (SuperSavage BAR2; the
 * Savage4 family's BAR1 + 32 MiB in variant 88). */
static uint32_t alias3=0xf0000000;
static struct savage3d_device *observed3;
/* fx-anim3d round 2 (83): the desktop's animation client. The owner's
 * write-combined alias of the claimed heap (mtrr_framebuffer_extend and
 * vmm_alias_write_combined, core/mtrr.c and core/vmm.c in the kernel) is
 * the same host memory as the uncached `linear` window here, so what goes
 * through it is visible there. wc3 grants the MTRR range (1024x768x32);
 * without it (640x480x32, 400x300x32) the uncached word stores remain. */
static bool wc3;
static unsigned wc_maps3, wc_extends3;
static uint8_t *heap_host3;
/* fx-anim3d round 5 (83): the first heap byte the owner claims (0: the
 * heap's first; the desktop's client keeping 2D rows: after them) and the
 * rows the last take left to the 2D cache. */
static uint32_t claim_base3, keep_seen3;
static uint32_t base3(void) { return claim_base3 ? claim_base3 : heap_first3; }
bool mtrr_framebuffer_extend(uint32_t phys,uint32_t bytes)
{
    assert(phys==0xe0000000u && bytes>heap_first3);
    wc_extends3++; return wc3;
}
void *vmm_alias_write_combined(void *window,uint32_t capacity,uint32_t phys,uint32_t bytes)
{
    assert(wc3 && window && capacity>=bytes && phys==0xe0000000u+base3() && heap_host3);
    wc_maps3++; return heap_host3;
}
static unsigned minimum_calls3, minimum_total3, marker_diagnostics3, fault_messages3;
static bool bookkeeping_rebind71;
static unsigned yields61,revalidate_records61;
/* fx-t34 (T23 img34 640x480 fullsize_prepare: 556419 us elapsed, 30 yields
 * of 511255 us in all, -110 budget_phase): variant 62 charges each of the
 * first 30 yields of every gate preparation 17042 us of scheduler latency
 * (511255/30) and 100 us of CPU per clock read. */
static bool prepare62;
/* fx-t34 (T23 528d22de 1024x768 minimum: 553612 us, 38 yields of 515461 us
 * in all, engine 550 us, -110 budget_phase): variant 63 gives the minimum
 * 420 ms of its own work and charges its yield 99 ms of scheduler latency
 * (519 ms in all: refused before the fix, qualified after). */
static bool minimum63;
/* fx-t34 (T23 863c29ad 1024x768 minimum: 659 ms, 633 ms in 26 yields at
 * P_IDLE during logon): variant 64's first minimum gives 600 ms to one
 * yield; the overrun is contention: marker cleared, deferred, retried once. */
static bool jumped64;
static unsigned retry_sleeps15;
/* fx-savprobe2: savage3d_owner.c SAVAGE3D_PROBE_RETRIES (retries per worker). */
#define RETRIES15 6u
static unsigned trusted65;
static unsigned deferred64,retry_sleeps64,results64,contended64;
static unsigned minimum_yields63,minimums63;
static unsigned prepare_yields62,max_prepare_yields62,refusals62,prepares62;
static uint64_t yield_started61;
static struct task worker_task3;
struct task *g_current;
static unsigned reaped3, marker_checks3, optional_calls3[2], fullsize_calls3, d24_logs3, optional_refusals3;
static char stop_record3[512], lost_record3[512], hang_record3[512], stream_record3[512], cleanup_record3[512];
static unsigned rerun_calls3;
/* fx-accellost: variant 7 is the T23 all-ones state read, variant 28 a
 * prepare-phase budget overrun deferred and retried once. */
static unsigned refusals7, deferred28, retry_sleeps28, results28;
static bool jumped28;
/* fx-savage3d: variant 29 fails the first marker CLEAR (T23 712f000a: -205
 * under first-boot disk contention); it is retried after the pin. */
static unsigned retries29, retry_sleeps29, registers10;
static bool injected29;
static bool delayed_begin, marker_begin_phase;
/* fx-savage3d2: variant 30 is a minimum that runs every command on a
 * readable register file and draws nothing (wrong pixels): a contained
 * failure, refused without charging the 2D engine or keeping the marker. */
static unsigned refused30, steps30, samples30, pixels30, states30, vertices30, results30;
static uint32_t regs30[0x80000/4];
/* Probe2 P2: UART backpressure while dumping buffered samples must not
 * change first qualification or the cached minimum's 50 ms result. */
static unsigned slow_logs3, slow_results3;
static bool slow_dump_closed3=true;
static unsigned diagnostics30, minimum_pixels30, layouts30, minimum_states30, minimum_vertices30;
/* fx-hllight Part 2 (variant 100): the close records ([3d] mesa stage,
 * stage-fold) and the per-second ones (driver-upload, driver-stage,
 * driver-stage-wait). */
static char stage100[2][256],second100[3][256];
void klog_periodic(const char *fmt,...)
{
    char line[256];va_list args;va_start(args,fmt);
    int n=kvsnprintf(line,sizeof(line),fmt,args);va_end(args);
    assert(n>0 && n<(int)sizeof(line));
    if (!strncmp(line,"[3d] driver-upload ",19)) memcpy(second100[0],line,(size_t)n+1);
    if (!strncmp(line,"[3d] driver-stage ",18)) memcpy(second100[1],line,(size_t)n+1);
    if (!strncmp(line,"[3d] driver-stage-wait ",23)) memcpy(second100[2],line,(size_t)n+1);
}
static bool diagnostic_expired;
static unsigned diagnostic_read_checks;
static unsigned sweep_lines3,sweep_states3,sweep_pixels3,sweep_summaries3;
void task_reap(struct task *t)
{
    assert(t==&worker_task3 && t!=g_current && t->state==T_ZOMBIE &&
        reaped3<((variant3==44 || (variant3>=54 && variant3<=56) || variant3==59 || variant3==60) ? 2u : 1u));
    reaped3++; t->state=T_DEAD; worker3=0;
}
void kwait_init(struct kwait *q) { memset(q,0,sizeof(*q)); }
bool kwait_wait_until(struct kwait *q,kwait_cond_fn cond,void *arg,uint64_t deadline)
{ (void)q; assert(worker_running3 && frame3 && deadline==UINT64_MAX && cond(arg)); return true; }
void kwait_wake_all(struct kwait *q) { (void)q; assert(frame3); }
struct task *task_create_kernel(const char *name,void (*fn)(void *),void *arg,enum task_prio prio)
{
    assert(!worker3 && !locked3 && !arg && prio==P_IDLE && !strcmp(name,"savage-3d-probe"));
    probe_priority3=prio;
    worker3=fn; worker_task3=(struct task){.state=T_READY,.prio=prio}; return &worker_task3;
}
void task_set_class(struct task *t,enum task_prio prio)
{ assert(t==&worker_task3 && (prio==P_NORMAL || prio==P_IDLE)); probe_priority3=t->prio=prio; }
void task_start(struct task *t) { assert(t==&worker_task3 && (!frame3 || variant3==18 || variant3==59 || variant3==60)); }
void task_yield(void)
{
    assert(worker_running3 && !locked3);
    bool transfer=false;
    if (observed3 && observed3->probing && observed3->consumer) {
        struct render3d_resource *r=observed3->consumer->contexts[0].resources;
        transfer=(variant3==55 && r[1].resident && !r[2].resident) ||
            (variant3==56 && observed3->failed_phase==8 && observed3->probe_work.row>0);
    }
    if ((variant3==47 || transfer || ((variant3==52 || variant3==54) && observed3 && observed3->probe_work.kind && now3>22000000)) && prepared3 && size_of(THREE_KEY)==14 && !mode_probe_paused) {
        mode_probe_paused=true;
        assert(!swapcontext(&mode_worker,&mode_caller));
    }
    if (variant3==41) { now3+=2000; paced_yields3++; }
    if (variant3==62 && prepare62 && prepare_yields62<30) {
        now3+=17042; if (++prepare_yields62>max_prepare_yields62) max_prepare_yields62=prepare_yields62;
    }
    if (variant3==64 && minimum63 && !jumped64) { jumped64=true; now3+=600000; }
    if (variant3==63 && minimum63 && minimum_yields63<38) { now3+=99000; minimum_yields63++; }
    if (variant3==61 && minimum_calls3>=2) { yield_started61=now3; now3+=86474; yields61++; }
    if ((variant3==15 || variant3==16) && size_of(THREE_KEY)) now3+=variant3==15 ? 600000 : SAVAGE3D_PROBE_TOTAL_US;
    if (variant3>=49 && variant3<=56 && observed3 && observed3->probe_work.kind) now3+=2000;
    if (variant3==28 && !jumped28) { jumped28=true; now3+=SAVAGE3D_PROBE_PHASE_US+1000; } /* boot contention */
    if (variant3>=31 && variant3<=36 && observed3 && observed3->diagnosing && !diagnostic_expired) {
        bool expire=(variant3==31 || variant3==35) && packets3==24;
        expire|=variant3==32 && packets3==48 && observed3->evidence.diagnostic_count==1;
        if ((variant3==33 || variant3==36) && observed3->failed_phase==8 &&
            packets3==(variant3==33 ? 48u : 72u)) expire=++diagnostic_read_checks==3;
        if (expire) {
            assert(!observed3->dirty && engine3.cpu_safe && !engine3.event_pending);
            now3+=variant3==35 ? SAVAGE3D_PROBE_TOTAL_US-SAVAGE3D_PROBE_MARKER_US : SAVAGE3D_PROBE_PHASE_US;
            diagnostic_expired=true;
        }
    }
}
void task_sleep_ms(uint32_t ms)
{
    assert(!locked3 && (ms==1 || (variant3==28 && ms==10000 && deferred28==1 && !retry_sleeps28++) ||
        (variant3==29 && ms==SAVAGE3D_MARKER_RETRY_MS && !prepared3 && !retry_sleeps29++) ||
        (variant3==64 && ms==10000 && deferred64==1 && !retry_sleeps64++) ||
        (variant3==15 && ms==10000 && retry_sleeps15++<RETRIES15)));
    if (variant3!=43 && variant3!=46) now3+=ms*1000ull;
    if ((variant3==39 || variant3==40 || (variant3>=43 && variant3<=56)) && !worker_running3) {
        client_sleeps3++;
        if (variant3==39 || variant3==44) {
            worker_running3=true; worker3(0); worker_running3=false;
            if (variant3==44) worker_task3.state=T_ZOMBIE;
        }
    }
}
/* The real blkreq.c request scope (built with FS_HOST) converts the owner's
 * deadline exactly as the block layer does for every marker VFS operation. */
uint32_t blk_request_remaining_ms(void);
bool blk_request_interrupted(void);
static unsigned bciwc_marker_ops3;
static void marker_deadline3(void)
{
    const struct vfs_request *r=fs_request_current();
    if (!r) { assert(!worker_running3); return; } /* fixture-side retry setup */
    if (!strcmp(r->operation,"bciwc-marker")) {
        /* fx-bciwc (93-98): the write-combining qualification's attempt, from
         * the boot worker around its step, never under the presenter. */
        assert(bciwc_variant3() && !presenter85 && !locked3 && worker_running3 && r->background);
        uint32_t left=blk_request_remaining_ms();
        assert(left>0 && left<=2000 && !blk_request_interrupted());
        bciwc_marker_ops3++;
        return;
    }
    if (!strcmp(r->operation,"3d-family-marker")) {
        /* fx-savagefam (88, 89): the family session attempt, at a Mesa OPEN or
         * its clean close (display worker), never from the boot worker nor
         * under the presenter, bounded like the AGP attempt (2 s). */
        assert((variant3==88 || variant3==89 || variant3==90 || variant3==91) && !presenter85 && !locked3 && !worker_running3 && mesa_client3 && r->background);
        uint32_t left=blk_request_remaining_ms();
        assert(left>0 && left<=2000 && !blk_request_interrupted());
        return;
    }
    if (!strcmp(r->operation,"agp-marker") || !strcmp(r->operation,"agp-fallback") ||
        !strcmp(r->operation,"shadow-marker") || !strcmp(r->operation,"shadow-fallback")) {
        /* fx-savageagp: an agp=1 Mesa open/close (the display worker),
         * never under the presenter, bounded like the probe's marker.
         * fx-q3cpu round 6: the shadow page's attempt (77, 78, 80). */
        bool shadow=r->operation[0]=='s';
        /* fx-q3exit round 2 (lead decision 2): never under the presenter. */
        assert(!presenter85);
        assert(!locked3 && !worker_running3 && mesa_client3 && r->background &&
            (shadow ? variant3==77 || variant3==78 || both3() || variant3==81 || q3exit3() || (variant3>=88 && variant3<=92) :
                      (variant3>=74 && variant3<=76) || both3()));
        uint32_t left=blk_request_remaining_ms();
        assert(left>0 && left<=2000 && !blk_request_interrupted());
        /* fx-q3exit: the other thread runs while this one waits for the
         * disk (once per armed close). */
        if (reentry85 && !strcmp(r->operation,"shadow-marker")) {
            void (*other)(void)=reentry85; reentry85=0; reentries85++; other();
        }
        return;
    }
    assert(!locked3 && worker_running3 && r->background && !strcmp(r->operation,"3d-probe-marker"));
    uint32_t left=blk_request_remaining_ms();
    assert(left>=SAVAGE3D_PROBE_MARKER_US/2000 &&
        left<=(marker_begin_phase ? SAVAGE3D_PROBE_BEGIN_US : SAVAGE3D_PROBE_MARKER_US)/1000 &&
        !blk_request_interrupted());
    if (variant3==48 && !delayed_begin) {
        /* img25: the VFS waiter resumes after 3.244347 s. The old 1 s
         * request is already expired at this point, before any GPU work. */
        assert(marker_begin_phase && !minimum_started3 && !packets3);
        now3+=3244347; delayed_begin=true;
        assert(!blk_request_interrupted() && blk_request_remaining_ms()>500);
    }
    marker_checks3++;
    if (variant3==69 && size_of(THREE_KEY)==14) volume.readonly=true;
    if (variant3==29 && !injected29 && size_of(THREE_KEY)==14 && !opened && !table_open) {
        assert(prepared3); /* the first CLEAR, still under the display pin */
        injected29=true; fail_step=step+1;
    }
}
static char rewrite83[256];   /* fx-q3cpu round 8: the last [3d] display3d rewrite record */
void klog(const char *fmt,...)
{
    assert(!locked3); logs3++;
    char line[512]; va_list ap; va_start(ap,fmt); vsnprintf(line,sizeof(line),fmt,ap); va_end(ap);
    if (strstr(line,"[3d] mesa close_quarantined ")) mesa_quarantine_closes3++;
    if (variant3==92 && strstr(line,"[3d] mesa scanout-front state=")) {   /* fx-q3scanout */
        unsigned k=strstr(line,"state=open") ? 0 : strstr(line,"state=enter") ? 1 : strstr(line,"state=leave") ? 2 : 3;
        snprintf(scanout92_line[k],sizeof(scanout92_line[k]),"%s",line);
    }
    if (strstr(line,"[3d] display3d rewrite ")) snprintf(rewrite83,sizeof(rewrite83),"%s",line);
    if (strstr(line,"[3d] diagnostic ")) marker_diagnostics3++;
    if (strstr(line,"[3d] quarantined reason=engine_timeout") && strstr(line,"recovery=driver_reset hardware=0")) fault_messages3++;
    if (strstr(line,"phase=marker_begin") && strstr(line,"state=begin")) marker_begin_phase=true;
    if (strstr(line,"phase=marker_clear") && strstr(line,"state=begin")) marker_begin_phase=false;
    if (variant3==71 && !bookkeeping_rebind71 && strstr(line,"[3d] probe cost=")) {
        /* The finished GPU attempt is still dumping, before task_exit/reap.
         * A game's mode transition must reuse evidence immediately. */
        bookkeeping_rebind71=true;
        unsigned calls=minimum_total3, io=step, packets=packets3, sleeps=client_sleeps3;
        assert(worker_running3 && !prepared3 && engine3.render3d_qualified);
        assert(!savage3d_owner_stop(&engine3));
        fb3.width=640; fb3.height=480; fb3.pitch=2560; fb3.size=640*480*4; fb3.generation++;
        engine3.width=640; engine3.height=480; engine3.rows=2048;
        heap_first3=(fb3.size+4095)&~4095u;
        savage3d_boot_diagnostic(&engine3,&fb3);
        assert(!savage3d_owner_prepare(fb3.generation) && engine3.render3d_qualified);
        assert(minimum_total3==calls && step==io && packets3==packets && client_sleeps3==sleeps);
    }
    if (strstr(line," cost=") || strstr(line," cost_io=") || strstr(line," cost_work=") || strstr(line," cost_slices=")) {
        assert(strlen(line)<=254);
        if (variant3==53 && strstr(line,"cost" ) && strstr(line,"index=1")) cost_parts3++;
        if (strstr(line," cost_slices=")) {
            assert(strstr(line," slices=") && strstr(line," max_slice_us="));
            if (variant3==53) assert(strstr(line,"max_slice_us=10000:0:10000") || strstr(line,"max_slice_us=0:0:0"));
        }
    }
    if (strstr(line,"phase=sweep")) {
        assert(strlen(line)<254 && !prepared3 && claimed3==released3);
        if (strstr(line,"phase=sweep_summary")) {
            sweep_summaries3++;
            assert(strstr(line,"admission=refused") && strstr(line,"dest_bit7=trial_only"));
        } else if (strstr(line,"phase=sweep_state")) sweep_states3++;
        else if (strstr(line,"phase=sweep_pixel")) sweep_pixels3++;
        else sweep_lines3++;
    }
    bool known=strstr(line,"[3d] probe") || strstr(line,"[3d] fullsize") || strstr(line,"[3d] precision") ||
        strstr(line,"[3d] runtime") || strstr(line,"[3d] attachment") || strstr(line,"[accel] retry ") ||
        strstr(line,"[3d] stop_failed") || strstr(line,"[3d] release_failed") || strstr(line,"[3d] stop state=") ||
        strstr(line,"[3d] engine_hang ") || strstr(line,"[3d] stream ") || strstr(line,"[3d] engine_hang_cleanup ") ||
        strstr(line,"[3d] mesa scanout-front ") ||   /* fx-q3scanout */
        strstr(line,"[3d] mesa defer ") ||           /* fx-q3submit */
        strstr(line,"[3d] mesa open ") || strstr(line,"[3d] mesa close ") || strstr(line,"[3d] mesa close_refused ") ||
        strstr(line,"[3d] mesa close_quarantined ") || strstr(line,"[3d] engine_hang_reset3d ") ||
        strstr(line,"[3d] mesa zero ") || strstr(line,"[3d] texture-wc ") || strstr(line,"[3d] mesa texture ") ||
        strstr(line,"[3d] mesa stage ") || strstr(line,"[3d] mesa stage-fold ") ||   /* fx-hllight (Part 2: the fold) */
        strstr(line,"[3d] mesa cost ") || strstr(line,"[3d] diagnostic ") || strstr(line,"[3d] mesa frame=") ||
        strstr(line,"[3d] mesa heaps ") || strstr(line,"[3d] mesa agp ") || strstr(line,"[agp] switch ") ||
        strstr(line,"[agp] attempt ") || strstr(line,"[agp] fallback ") || strstr(line,"[agp] fault ") ||
        strstr(line,"[agp] recovery decision=retry reason=clean_session ") ||
        strstr(line,"[3d] shadow recovery decision=retry reason=clean_session ") ||
        (variant3==86 && (!strcmp(line,"[3d] shadow fault reason=engine_fault shadow=1 marker=retained next=shadow_off") ||
                         !strcmp(line,"[3d] family fault reason=engine_fault marker=retained next=software"))) ||
        strstr(line,"[agp] fetch refused ") || strstr(line,"[3d] mesa control_error ") ||
        strstr(line,"[3d] mesa refusal ") || strstr(line,"[3d] mesa refusal-buffer ") ||   /* fx-hlstep */
        strstr(line,"[3d] admission ") || strstr(line,"[3d] quarantined ") || strstr(line,"[3d] shadow screen ") ||
        strstr(line,"[3d] shadow fault ") || strstr(line,"[3d] shadow attempt ") || strstr(line,"[3d] shadow fallback ") || strstr(line,"[3d] shadow off ") ||
        strstr(line,"[3d] display3d rewrite ") || strstr(line,"[3d] mesa attempt_end ") ||
        ((variant3==88 || variant3==89 || variant3==90 || variant3==91) && (strstr(line,"[3d] family ") || strstr(line,"[accel] attempt ") || strstr(line,"[3d] shadow screen on=0 reason=chip ")));   /* fx-savagefam: the session attempt */
    if (strstr(line,"[3d] bciwc attempt ")) {   /* fx-bciwc round 2: the open attempt's END or annotation */
        assert(bciwc_variant3() && strlen(line)<254);
        snprintf(bciwc_attempt3,sizeof(bciwc_attempt3),"%s",line); known=true;
    } else if (strstr(line,"[3d] bciwc ")) {   /* fx-bciwc (93-98) */
        assert(bciwc_variant3() && strlen(line)<254);
        snprintf(bciwc_line3,sizeof(bciwc_line3),"%s",line); bciwc_records3++; known=true;
    }
    if (strstr(line,"[3d] family ") || strstr(line,"source=upstream_dri")) assert(strlen(line)<254);
    /* fx-q3cpu round 5: the host owner has no shadow status page (hosted
     * builds take it only from savage3d_shadow_test_platform, which declines
     * before variant 77). */
    if (strstr(line,"[3d] shadow screen ")) {
        assert(variant3>=77 || strstr(line,"[3d] shadow screen on=0 reason=hosted "));
        snprintf(shadow_screen3,sizeof(shadow_screen3),"%s",line); shadow_screens3++;
    }
    if (strstr(line,"[3d] shadow attempt ")) {
        char identity[128];
        snprintf(identity,sizeof(identity)," pci=5333:%04x marker=C:/System/Settings/accel-shadow-5333-%04x.cfg ",pci3.device,pci3.device);
        assert(strstr(line,identity));
        shadow_attempts3++;
    }
    if (strstr(line,"[3d] shadow fallback ")) { snprintf(shadow_fallback3,sizeof(shadow_fallback3),"%s",line); shadow_fallbacks3++; }
    /* fx-q3cpu round 7: the read-back of display3d.cfg, per fallback. */
    if (strstr(line,"[3d] display3d rewrite ")) {
        assert(strlen(line)<254);
        bool agp=strstr(line," op=agp-fallback ")!=0;
        assert(agp || strstr(line," op=shadow-fallback ") || (variant3==84 && strstr(line," op=area-fallback ")));
        snprintf(agp ? display3d_agp3 : display3d_shadow3,sizeof(display3d_agp3),"%s",line);
    }
    if (!known) fprintf(stderr,"Unexpected owner log (variant %u): %s\n",variant3,line);
    assert(known);
    if (strstr(line,"[3d] mesa ")) {
        assert(mesa_client3 && strlen(line)<254);
        if (strstr(line,"[3d] mesa open ")) memcpy(mesa_open73,line,strlen(line)+1);
        if (strstr(line,"[3d] mesa zero ")) snprintf(mesa_zero83,sizeof(mesa_zero83),"%s",line);   /* fx-anim3d round 2 */
        if (strstr(line,"[3d] mesa heaps ")) memcpy(mesa_heaps74,line,strlen(line)+1);
        if (strstr(line,"[3d] mesa frame=")) { memcpy(plane_record76,line,strlen(line)+1); plane_records76++; }
        if (strstr(line,"[3d] mesa close_refused ")) assert(mesa_teardown3 && strstr(line,"error=-5"));
        if (strstr(line,"[3d] mesa close ")) {
            assert(mesa_teardown3 && strstr(line,"error=0")); mesa_closes85++;
            /* fx-q3exit round 2: the other closer, inside this close. */
            if (reentry_close85) { void (*other)(void)=reentry_close85; reentry_close85=0; reentries85++; other(); }
        }
        if (strstr(line,"[3d] mesa attempt_end ")) snprintf(attempt_end85,sizeof(attempt_end85),"%s",line);
        /* fx-hllight Part 2 (variant 100): the client's close records. */
        if (strstr(line,"[3d] mesa stage ")) snprintf(stage100[0],sizeof(stage100[0]),"%s",line);
        if (strstr(line,"[3d] mesa stage-fold ")) snprintf(stage100[1],sizeof(stage100[1]),"%s",line);
        /* fx-hlstep: the pair, the refusal first. */
        if (strstr(line,"[3d] mesa refusal ")) { snprintf(refusal_line93[0],sizeof(refusal_line93[0]),"%s",line); refusals93++; }
        if (strstr(line,"[3d] mesa refusal-buffer ")) {
            assert(refusals93); snprintf(refusal_line93[1],sizeof(refusal_line93[1]),"%s",line);
        }
    }
    if (strstr(line,"[3d] engine_hang_cleanup ")) memcpy(cleanup_record3,line,strlen(line)+1);
    if (strstr(line,"[agp] fallback ")) {
        snprintf(agp_fallback76,sizeof(agp_fallback76),"%s",line);
        if (agp_open_fault3) { engine3.quarantined=true;observed3->lost=true; }
    }
    if (strstr(line,"[agp] fetch refused handle=7 command=32767 error=-5")) agp_refusals74++;
    /* fx-q3cpu round 5 item 6: the marker's real path through the SETTINGS
     * folder ID, native layout in variant 76, legacy otherwise. */
    if (strstr(line,"[agp] attempt ")) {
        agp_attempts76++;
        assert(strstr(line,variant3==76 ? " pci=5333:8c2e marker=C:/CiukiOS/System/Settings/accel-agp-5333-8c2e.cfg " :
                                          " pci=5333:8c2e marker=C:/System/Settings/accel-agp-5333-8c2e.cfg "));
    }
    if (strstr(line,"[agp] switch "))
        assert(strstr(line,variant3==76 ? "(C:/CiukiOS/System/Settings/display3d.cfg)" : "(C:/System/Settings/display3d.cfg)"));
    if (strstr(line,"[3d] stream ")) { assert(!stream_record3[0]); memcpy(stream_record3,line,strlen(line)+1); }
    if (strstr(line,"[3d] stop_failed")) memcpy(stop_record3,line,strlen(line)+1);
    if (strstr(line,"[3d] stop state=")) memcpy(lost_record3,line,strlen(line)+1);
    if (strstr(line,"[3d] engine_hang ")) { assert(!hang_record3[0]); memcpy(hang_record3,line,strlen(line)+1); }
    if ((variant3==37 || variant3==38) && strstr(line,"phase=sample stage=slow_log")) {
        /* Variant 37 reproduces the reviewed first-minimum 600 ms delay.
         * Variant 38 isolates the cached 50 ms bound, then exceeds the
         * phase and total budgets too, without delaying the first dump. */
        if (variant3==37 || minimum_calls3>1) {
            struct display_3d_report r;
            savage3d_qualification_report(&r);
            slow_dump_closed3=slow_dump_closed3 && !r.active && r.qualified && !r.error &&
                !strcmp(r.marker,"clear") && !prepared3 &&
                claimed3==released3 && !size_of(THREE_KEY) && engine3.render3d_qualified;
            now3+=variant3==37 || minimum_calls3==3 ? 600000 :
                minimum_calls3==2 ? SAVAGE3D_REVALIDATE_US+1000 : SAVAGE3D_PROBE_TOTAL_US+1000;
            slow_logs3++;
        }
    }
    if ((variant3==37 || variant3==38) && strstr(line,"[3d] probe result=")) {
        assert(strstr(line,"result=qualified") && strstr(line,"error=0 hardware=1") &&
            strstr(line,"marker=clear") && strstr(line,"accel2d=1"));
        slow_results3++;
    }
    if (variant3==7 && strstr(line,"[3d] probe result=")) {
        assert(strstr(line,"result=blocked reason=state_unreadable error=-6 hardware=0 phase=1 expected=00048c40 actual=ffffffff"));
        assert(strstr(line,"packets=0") && strstr(line,"marker=clear")); refusals7++;
    }
    if (variant3==28 && strstr(line,"phase=deferred reason=budget_phase retry_ms=10000")) deferred28++;
    /* fx-savage3d trial evidence: BAR0 base and each register's value. */
    /* fx-savage3d2: the first BCI command fails without an idle proof, so
     * MM48C24 stays in S3's configuration (left=1) and the loss is not
     * contained; the sequence record names the documents. */
    if (variant3==10 && (strstr(line,"phase=registers bar0=d0000000 mm48c24=00000000 mm48c18=00000000") ||
        strstr(line,"phase=power firmware=00000000 clock3d=on action=vendor wrote=00001f17 readback=00001f17 restored=00001f17 left=1") ||
        strstr(line,"phase=sequence power=s3ssav.dll-6.13.10.1290:MM48C24=1F17 mm850c=none") ||
        strstr(line,"phase=step index=2 name=write_mask reg=960100d7 value=00000002") ||
        (strstr(line,"[3d] probe result=failed reason=engine_probe error=-5 hardware=0 phase=3") &&
         strstr(line,"marker=retained contained=0 accel2d=0")))) registers10++;
    if (variant3>=30 && variant3<=36 && strstr(line,"phase=step index=")) steps30++;
    if (variant3>=30 && variant3<=36 && (strstr(line,"phase=sample ") || strstr(line,"phase=pixel ") ||
        strstr(line,"phase=state_words ") || strstr(line,"phase=vertex_words ") || strstr(line,"phase=minimum_result "))) {
        assert(strlen(line)<256); /* production log buffer, outside presenter */
        if (strstr(line,"phase=sample ")) { assert(strstr(line,"valid=7") && strstr(line,"error=0")); samples30++; }
        if (strstr(line,"phase=pixel ")) { assert(strstr(line,"color=00000000 physical=00000000 copy=00000000 z_native=0000")); pixels30++; }
        if (strstr(line,"phase=state_words ")) states30++;
        if (strstr(line,"phase=vertex_words ")) vertices30++;
        if (strstr(line,"phase=minimum_result ")) {
            assert(strstr(line,"round=1 color=00000000 copy=00000000 z=65535") && strstr(line,"failures=0f")); results30++;
        }
    }
    if (variant3>=30 && variant3<=36 && strstr(line,"phase=minimum_")) {
        assert(strlen(line)<254); /* fits the production klog line buffer */
        if (strstr(line,"phase=minimum_diagnostic")) {
            assert(strstr(line,"texture=0") && strstr(line,"admission=refused"));
            diagnostics30++;
        }
        if (strstr(line,"phase=minimum_pixels")) minimum_pixels30++;
        if (strstr(line,"phase=minimum_layout")) layouts30++;
        if (strstr(line,"phase=minimum_state")) minimum_states30++;
        if (strstr(line,"phase=minimum_vertex")) minimum_vertices30++;
    }
    if (variant3>=30 && variant3<=36 && variant3!=34 && strstr(line,"[3d] probe result=")) {
        /* Initial minimum plus two solid diagnostic jobs, all restored. */
        assert(strstr(line,"result=refused reason=engine_probe error=-5 hardware=0 phase=7"));
        /* The initial color mismatch wins over its independent bad D16,
         * even after auxiliary draws and their timeout checkpoints. */
        assert(strstr(line,"expected=004080c0 actual=00000000"));
        if (variant3==30) assert(strstr(line,"packets=412 triangles=17 copies=18"));
        else if (variant3==36) assert(strstr(line,"packets=72 triangles=3 copies=3"));
        else if (variant3==31 || variant3==35) assert(strstr(line,"packets=24 triangles=1 copies=1"));
        else assert(strstr(line,"packets=48 triangles=2 copies=2"));
        assert(strstr(line,"marker=clear contained=1 accel2d=1")); refused30++;
    }
    if (variant3>=31 && variant3<=36 && strstr(line,"phase=optional_refused gate=minimum_diagnostic")) {
        assert(strstr(line,variant3==35 ? "reason=budget_total" : "reason=budget_phase"));
        optional_refusals3++;
    }
    if (variant3==34 && strstr(line,"[3d] probe result=")) {
        assert(strstr(line,"result=failed") && strstr(line,"marker=retained contained=0 accel2d=0"));
    }
    if (variant3==29 && strstr(line,"phase=marker_clear_retry")) {
        assert(strstr(line,"attempt=1 error=-5 sleep_ms=1000") && !prepared3 && engine3.render3d_qualified); retries29++;
    }
    if (variant3==29 && strstr(line,"[3d] probe result=")) assert(strstr(line,"result=qualified") && strstr(line,"marker=clear"));
    if (variant3==28 && strstr(line,"[3d] probe result=")) {
        assert(results28++ ? strstr(line,"result=qualified") && strstr(line,"marker=clear") :
            strstr(line,"result=deferred reason=budget_phase error=-110 hardware=0") && strstr(line,"marker=clear"));
    }
    if (strstr(line,"phase=prepare index=0 state=end") && strstr(line,"error=0")) prepare_ok3++;
    if (variant3==62 && (strstr(line,"phase=fullsize_prepare ") || strstr(line,"phase=d24s8_prepare ") ||
        strstr(line,"phase=rgb565_prepare "))) {
        prepare62=strstr(line,"state=begin")!=0;
        if (prepare62) prepare_yields62=0;
        else { assert(strstr(line,"error=0")); prepares62++; }
    }
    if (variant3==62 && strstr(line,"phase=optional_refused")) refusals62++;
    if (variant3==62 && strstr(line,"[3d] probe result=")) assert(strstr(line,"result=qualified") && strstr(line,"marker=clear"));
    if (strstr(line,"phase=minimum index=0 state=begin")) minimum_started3++;
    if (variant3==63 && strstr(line,"phase=minimum index=")) {
        minimum63=strstr(line,"state=begin")!=0;
        if (minimum63) { minimum_yields63=0; now3+=420000; } /* the phase's own work: 420 ms, under the 500 ms allowance */
        else { assert(strstr(line,"error=0")); minimums63++; }
    }
    if (variant3==64 && strstr(line,"phase=minimum index=")) minimum63=strstr(line,"state=begin")!=0;
    if (variant3==65 && strstr(line,"[3d] probe phase=target_trusted ") && strstr(line,"oracle=off")) trusted65++;
    if (variant3==65 && strstr(line,"[3d] probe result=")) assert(strstr(line,"result=qualified") && strstr(line,"marker=clear"));
    if (variant3==64 && strstr(line,"[3d] probe phase=contended reason=budget_phase marker=clear")) contended64++;
    if (variant3==64 && strstr(line,"phase=deferred reason=budget_phase retry_ms=")) deferred64++;
    if (variant3==64 && strstr(line,"[3d] probe result=")) {
        assert(results64++ ? strstr(line,"result=qualified") && strstr(line,"marker=clear") :
            strstr(line,"result=deferred reason=budget_phase") && strstr(line,"marker=clear"));
    }
    if (variant3==63 && strstr(line,"[3d] probe result=")) assert(strstr(line,"result=qualified") && strstr(line,"marker=clear"));
    if ((variant3==5 || variant3==11) && strstr(line,"[3d] probe result=")) assert(strstr(line,"marker=unknown"));
    if (!strstr(line," cost=") && !strstr(line," cost_") && (strstr(line,"d24s8") || strstr(line,"D24S8"))) d24_logs3++;
    if (variant3==42 && strstr(line," cost=")) {
        /* Extra diagnostics cannot expire a gate or delay same-generation
         * admission after marker/ownership cleanup has completed. */
        assert(!prepared3 && !locked3 && !size_of(THREE_KEY));
        now3+=SAVAGE3D_PROBE_TOTAL_US+1000;
        assert(!savage3d_owner_prepare(fb3.generation));
        cost_queries3++;
    }
    if (variant3==22 && strstr(line,"[3d] probe result=")) assert(strstr(line,"result=qualified") && strstr(line,"marker=clear"));
    if ((variant3==22 || variant3==26 || variant3==50 || variant3==51) && strstr(line,"phase=optional_refused")) {
        assert(strstr(line,variant3==22 ? "gate=rgb565 reason=budget_phase" :
            variant3==50 ? "gate=d24s8 reason=budget_phase" : "gate=d24s8 reason=budget_total"));
        optional_refusals3++;
    }
    if (variant3==26 && strstr(line,"[3d] probe result=")) assert(strstr(line,"result=qualified") && strstr(line,"marker=clear"));
    if (variant3==27 && strstr(line,"[3d] probe result=")) assert(strstr(line,"reason=budget_total") && strstr(line,"marker=retained"));
    if (variant3==25 && strstr(line,"[3d] probe result=") && strstr(line,"budget_revalidate")) assert(strstr(line,"marker=clear"));
    if (variant3==61 && strstr(line,"[3d] probe phase=revalidate ")) {
        assert(strstr(line,"bound_us=50000 engine_us=802 ")); revalidate_records61++;
    }
    if (variant3==61 && strstr(line,"[3d] probe result=")) assert(!strstr(line,"budget_revalidate") && strstr(line,"result=qualified"));
}
static void *backing_alloc3(size_t bytes)
{
    assert(!locked3);
    if (variant3==9 && allocations_count3==2) return 0;
    void *p=calloc(1,bytes); assert(p && allocations_count3<512);
    allocations3[allocations_count3++]=p; return p;
}
void *(kmalloc)(size_t bytes)
{ if (bytes > KHEAP_MAX_REQUEST) return 0; return backing_alloc3(bytes); }
void *desktop_buffer_alloc(uint32_t bytes,enum mm_owner owner)
{
    assert(bytes && owner==MM_IO_REQUEST);
    if (page_attempts3++==fail_page3) { page_failures3++; return 0; }
    void *p=backing_alloc3(bytes);
    if (p) {
        page_sizes3[allocations_count3-1]=bytes; page_live3++;
        page_bytes3+=(bytes+PAGE_SIZE-1)&~(PAGE_SIZE-1);
        assert(page_bytes3+savage3d_backend()->resident_bytes<=R3D_RAM_LIMIT);
    }
    return p;
}
void desktop_buffer_free(void *p,uint32_t bytes,enum mm_owner owner)
{
    assert(owner==MM_IO_REQUEST && p);
    for (unsigned i=0;i<allocations_count3;i++) if (allocations3[i]==p) {
        assert(page_sizes3[i]==bytes && page_live3);
        page_sizes3[i]=0; page_live3--;
        page_bytes3-=(bytes+PAGE_SIZE-1)&~(PAGE_SIZE-1);
        kfree(p); return;
    }
    assert(0);
}
void kfree(void *p)
{
    assert(!locked3);
    for (unsigned i=0;i<allocations_count3;i++) if (allocations3[i]==p) { allocations3[i]=0; free(p); return; }
    assert(!p);
}
const struct fb_device *fbdev_get(void) { return &fb3; }
const struct pci_func *display_driver_owner(void) { return &pci3; }
uint32_t pmm_free_count(void) { return 10000; }
uint32_t pmm_total_usable(void) { return 20000; }
/* fx-q3exit round 2: registry.c's f3-43 takeover. An offer (after the
 * quarantine and the owner's proof) names the successor; only that owner's
 * exact-range claim consumes it, in the same slot with a fresh generation. */
static const char *offered3[ARRAY_SIZE(claims3)];
static unsigned offers3, takeovers3, refused_offers3;
int registry_offer_takeover(int h,gen_t generation,const char *successor,registry_idle_proof_fn proof)
{
    assert(!locked3 && h>=0 && (unsigned)h<claimed3 && generation==claims3[h].generation &&
        claims3[h].state!=RS_RELEASED && successor && !strcmp(successor,"savage-3d") && proof);
    if (claims3[h].state!=RS_QUARANTINED) { claims3[h].state=RS_QUARANTINED; quarantined3++; }
    offered3[h]=0;
    if (!proof(h,generation)) { refused_offers3++; return -EFAULT; }
    offered3[h]=successor; offers3++; return 0;
}
int registry_claim(enum res_type type,uint32_t first,uint32_t end,const char *owner,bool share)
{
    assert(!locked3 && type==RES_MMIO && !share && !strcmp(owner,"savage-3d"));
    for (unsigned i=0;i<claimed3;i++)
        if (claims3[i].state==RS_QUARANTINED && offered3[i] && !strcmp(offered3[i],owner) &&
            claims3[i].start==first && claims3[i].end==end) {
            offered3[i]=0; takeovers3++;
            claims3[i].generation+=1000; claims3[i].state=RS_CLAIMED;   /* fresh generation */
            return (int)i;
        }
    assert(prepared3 && claimed3<ARRAY_SIZE(claims3));
    if (!(claimed3%2)) assert(first==0xe0000000+base3() && end==0xe0000000+engine3.cursor_offset);
    else assert(first==alias3 && end==alias3+0x800000);
    unsigned i=claimed3++;
    claims3[i]=(struct resource){.type=type,.start=first,.end=end,.owner=owner,.generation=7+i,.state=RS_CLAIMED};
    return (int)i;
}
const struct resource *registry_get(unsigned i) { assert(i<claimed3); return &claims3[i]; }
void registry_inventory(struct registry_inventory_copy *out)
{
    memset(out,0,sizeof(*out));
    if (variant3==12) {
        out->resource_count=1;
        out->resources[0]=(struct resource){.type=RES_MMIO,.start=0xe0900000,.end=0xe0901000,.state=RS_QUARANTINED};
    }
    if (variant3==13) out->truncated=true;
}
int registry_activate(int h,gen_t generation)
{
    assert(!locked3 && h>=0 && (unsigned)h<claimed3 && generation==claims3[h].generation && claims3[h].state==RS_CLAIMED);
    claims3[h].state=RS_ACTIVE; return 0;
}
int registry_quiesce(int h,gen_t generation,registry_idle_proof_fn proof)
{
    assert(!locked3 && h>=0 && (unsigned)h<claimed3 && generation==claims3[h].generation && claims3[h].state==RS_ACTIVE);
    claims3[h].state=RS_QUIESCING; return proof(h,generation) ? 0 : -EIO;
}
int registry_release(int h,uint32_t generation)
{
    /* QUIESCING with its proof, or a CLAIMED rollback (a takeover's claim). */
    assert(!locked3 && h>=0 && (unsigned)h<claimed3 && generation==claims3[h].generation &&
        (claims3[h].state==RS_QUIESCING || claims3[h].state==RS_CLAIMED));
    claims3[h].state=RS_RELEASED; released3++; return 0;
}
int registry_quarantine(int h,gen_t generation)
{
    assert(h>=0 && (unsigned)h<claimed3 && generation==claims3[h].generation);
    claims3[h].state=RS_QUARANTINED; quarantined3++; offered3[h]=0; return 0;
}
void *vmm_reserve_mmio(uint32_t bytes) { reserves3++; return backing_alloc3(bytes); }
/* fx-kmod K2 (KM10.5): a growing write-combined heap window gives the smaller one back
 * (heap_wc_map), and SAVAGE.CKM's exit the rest; the backing stays the fixture's until teardown. */
void vmm_release_mmio(void *window,uint32_t bytes) { assert(window && bytes && !locked3); }
void *vmm_replace_mmio(void *p,uint32_t capacity,uint32_t phys,uint32_t bytes)
{
    assert(!locked3 && capacity>=bytes && (phys==0xe0000000+base3() || phys==alias3));
    if (phys==0xe0000000+base3()) heap_host3=p;   /* fx-anim3d round 2: the heap's host memory */
    return variant3==4 && phys==alias3 ? 0 : p;
}
void vmm_revoke_mmio(void *p,uint32_t bytes) { assert(!locked3 && p && bytes); }
int savage2d_cache_transfer(void *ctx,bool take)
{
    assert(ctx==&engine3 && prepared3 && !locked3);
    keep_seen3=take ? engine3.cache_keep_rows : 0; engine3.cache_keep_rows=0;   /* fx-anim3d round 5 */
    if (take) engine3.rows=keep_seen3 ? engine3.height+keep_seen3 : engine3.height;
    else engine3.rows=2048;
    return 0;
}
int fbdev_render3d_cache(uint32_t generation,int (*fn)(void *,bool),void *ctx,bool take)
{
    assert(generation==fb3.generation && prepared3 && !locked3);
    if (!take && return_busy3) { return_busy3=false; return -EBUSY; }
    if (take && take_busy3 && worker_running3==false) { take_busy3--; return -EBUSY; }
    return fn(ctx,take);
}
bool fbdev_render3d_interrupted(void)
{ return mode_bridge_active3 && owner_mode_interrupted(); }
int fbdev_render3d_prepare_cancel(uint32_t generation,void (*cancel)(void))
{
    assert(!locked3 && !prepared3 && generation==fb3.generation);
    if (mode_bridge_active3) { int e=owner_mode_prepare_cancel(generation,cancel); if (e) return e; }
    if (variant3==19 && prepares3++<3) return -EBUSY;
    if (variant3==72 && busy72) { busy72--; prepares3++; return -EBUSY; }
    if (revoke_draining3) return -EBUSY;   /* fx-revokebusy: fbdev.c render3d_draining */
    prepared3=true; return 0;
}
int fbdev_render3d_prepare(uint32_t generation)
{ return fbdev_render3d_prepare_cancel(generation,0); }
bool fbdev_render3d_mode_refused(uint32_t generation)
{ return refused72 && generation==fb3.generation; }
void fbdev_render3d_prepared(void) {
    assert(!locked3 && prepared3); prepared3=false;
    if (mode_bridge_active3) owner_mode_prepared();
    /* Once the pin drops, a mode switch may stop the restored engine
     * before the cancelled worker publishes its result. */
    if (variant3==56 && mode_bridge_active3 && mode_probe_paused) engine3.active=false;
}
int fbdev_render3d_enter(uint32_t generation)
{
    if(mesa_client3) {
        assert(!mesa_teardown3 && !locked3 && generation==fb3.generation);
        mesa_entries3++;locked3=1;return 0;
    }
    assert(!locked3 && prepared3 && generation==fb3.generation &&
        /* fx-bciwc (93-98): the family admission has no probe marker; the step enters under its own attempt */
        (size_of(THREE_KEY)==14 || (variant3>=93 && variant3<=99 && size_of(BCIWC_KEY)) ||
         /* fx-bciwc round 2 (review F7): the SuperSavage's step, after the probe's marker CLEAR */
         (variant3==65 && bciwc_arg3 && size_of(BCIWC_SUPER_KEY))) && !opened && !table_open);
    if (variant3==6) return -EBUSY;
    locked3=1; return 0;
}
void fbdev_render3d_leave(void) { assert(locked3); locked3=0; }
void fbdev_render3d_yield(void) { assert(locked3); }
/* fx-q3disp: refusing keeps the paced poll of these fixtures. */
int fbdev_render3d_sleep(void) { assert(locked3); return -ENOSYS; }
static bool mesa_parked3;
void fbdev_render3d_park(void) { assert(mesa_client3 && locked3 && !mesa_parked3);mesa_parked3=true;locked3=0; }
/* fx-hllight Part 2 (variant 100, step 6g): a mode change between a staged
 * store and its flush; fbdev.c refuses the resume of a stale generation
 * (generation!=device.generation -> -EIO). */
static bool refuse100;
int fbdev_render3d_resume(uint32_t generation)
{
    if (refuse100) { assert(mesa_client3 && mesa_parked3 && !locked3); return -EIO; }
    assert(mesa_client3 && mesa_parked3 && !locked3 && generation==fb3.generation);mesa_parked3=false;locked3=1;return 0;
}
/* fx-savage3d: MM48C24 (BCI power management, readable MM48Cxx bank)
 * keeps what was written; every other register reads zero (AGD readback
 * fails, so the minimum's first verified 2D-shared write is lost). */
static uint32_t power3;
static uint32_t read_engine3(void *ctx,uint32_t reg)
{
    (void)ctx; assert(locked3 && (mesa_client3 || size_of(THREE_KEY)==14) && !opened && !table_open);
    if (reg==SAVAGE_STATUS && variant3!=7) return 0x07e00000u; /* idle, FIFO empty (T23) */
    if (variant3>=30 && variant3<=36) return reg==SAVAGE3D_BCI_POWER ? power3 : reg<sizeof(regs30) ? regs30[reg/4] : 0;
    if (variant3!=7 && reg==0x48c40) return regs30[reg/4];
    return variant3==7 ? UINT32_MAX : reg==SAVAGE3D_BCI_POWER ? power3 : 0;
}
static uint16_t read16_engine3(void *ctx,uint32_t reg) { return (uint16_t)read_engine3(ctx,reg); }
static void write_engine3(void *ctx,uint32_t reg,uint32_t value)
{
    (void)ctx; assert(locked3 && (mesa_client3 || size_of(THREE_KEY)==14) && !opened && !table_open); stores3++;
    assert(reg==SAVAGE3D_BCI_POWER || reg==0x48c40); /* never MM850C (fx-savage3d2) */
    if (reg==SAVAGE3D_BCI_POWER) power3=value;
    else regs30[reg/4]=value;
}
static void drain_engine3(void *ctx) { (void)ctx; }
static uint64_t clock_engine3(void *ctx) { (void)ctx; if (variant3==41) now3++; if (variant3==62 && prepare62) now3+=100; if ((variant3==55 || variant3==56) && !mode_probe_done) now3+=locked3 ? 1 : 100; return now3; }
static void fault_engine3(void *ctx) { (void)ctx; engine3.cpu_safe=false; }
int savage2d_render3d_batch(struct savage2d *s,const uint32_t *words,unsigned n)
{ (void)s; (void)words; (void)n; assert(0); return -EIO; }
int savage2d_render3d_stream(struct savage2d *s,const uint32_t *words,unsigned n,unsigned *consumed)
{ (void)s; (void)words; (void)n; (void)consumed; assert(0); return -EIO; }
/* Like the 2D owner: a command whose completion wait fails leaves the
 * engine without an idle proof (wait_idle_budget: cpu_safe=false). */
/* fx-savageplane: the presentation copies (destination base 0 = scanout)
 * the Mesa client's driver sends, on either path: the synchronous packet
 * or the queued ring batch. Source base, descriptor and count. */
static uint32_t plane_source76,plane_descriptor76;
static unsigned plane_copies76,plane_packets76,plane_queued76,plane_flips76;
static void plane_note76(const uint32_t *words,unsigned n,bool queued)
{
    for (unsigned i=0;i+8<n;i++)
        if (words[i]==0x960400e2u && words[i+1] && words[i+5]==0x4bcc0900u) plane_flips76++; /* plane -> plane */
        else if (words[i]==0x960400e2u && words[i+5]==0x4bcc0900u) {
            plane_source76=words[i+3];plane_descriptor76=words[i+4];plane_copies76++;
            if (queued) plane_queued76++; else plane_packets76++;
        }
}
/* fx-q3scanout (variant 92): every word the Mesa client's ring receives, and
 * the pointer hook of a claim that queued a write of the scanout. */
static uint32_t log92[16384];
static unsigned logged92,written92;
static void note92(const uint32_t *words,unsigned n)
{
    if (variant3!=92 && variant3!=100) return;   /* fx-hllight Part 2: 100 */
    for (unsigned i=0;i<n;i++) { assert(logged92<sizeof(log92)/sizeof(log92[0])); log92[logged92++]=words[i]; }
}
/* fx-hllight Part 2 (variant 100): where each fenced batch ends in log92,
 * and the engine model's 2D copies. When the engine passes a ticket (a wait,
 * a finish, or the case's own pass100) the staged copies of the batches up
 * to it execute: every EXA copy whose source is the client's staging ring
 * (linear descriptors, savage_exa.c SavageCopy) moves its rows into the
 * heap's host memory, in ring order. Nothing else is interpreted. */
static struct { uint64_t ticket; unsigned end; } batch_end100[4096];
static unsigned executed100;
static uint64_t ran100;
static uint32_t ring100,ring_bytes100,heap_first100;
static void run100(uint64_t ticket)
{
    if (variant3!=100 || ticket<=ran100) return;
    for (uint64_t t=ran100+1;t<=ticket;t++) {
        assert(batch_end100[t%4096].ticket==t);
        unsigned end=batch_end100[t%4096].end;
        for (unsigned i=executed100;i<end;) {
            if (i+8<end && log92[i]==0x960400e2u && log92[i+5]==0x4bcc0900u &&
                log92[i+3]>=ring100 && log92[i+3]<ring100+ring_bytes100) {
                const uint32_t dst=log92[i+1],bd=log92[i+2],src=log92[i+3],wh=log92[i+8];
                assert(bd==log92[i+4] && (bd&0xff000000u)==0x10000000u && !log92[i+6] && !log92[i+7]);
                const unsigned pixel=((bd>>16)&255u)/8u,pitch=(bd&0xffffu)*pixel;
                for (unsigned y=0;y<(wh>>16);y++)
                    memmove(heap_host3+(dst-heap_first100)+y*pitch,heap_host3+(src-heap_first100)+y*pitch,(wh&0xfffu)*pixel);
                i+=9;
            } else i++;
        }
        executed100=end;
    }
    ran100=ticket;
}
void fbdev_render3d_scanout_written(void);
void fbdev_render3d_scanout_written(void) { assert(mesa_client3 && locked3); written92++; }
int savage2d_render3d_packet(struct savage2d *s,const uint32_t *words,unsigned n)
{
    if(mesa_client3) { assert(s==&engine3 && words && n && locked3);plane_note76(words,n,false);return 0; }
    assert(s==&engine3 && words && n && locked3 && size_of(THREE_KEY)==14 && !opened && !table_open); packets3++;
    if ((variant3>=30 && variant3<=36) || variant3==56) {
        if (variant3==34 && observed3 && observed3->diagnosing) {
            engine3.cpu_safe=false; diagnostic_expired=true;
            now3+=SAVAGE3D_PROBE_PHASE_US;
            return -ETIMEDOUT;
        }
        return 0;
    }
    engine3.cpu_safe=false; return -EIO;
}
/* This fixture models the unchanged qualification stream only. The actual
 * Mesa FIFO path is exercised separately by mesa_fifo_test.c. */
int savage2d_drm_stream(struct savage2d *s,const uint32_t *words,unsigned n,unsigned *consumed)
{
    if(mesa_client3) {
        assert(s==&engine3 && words && n && locked3);
        if (mesa_fail_fill3 && ++mesa_fill_count3==mesa_fail_fill3) return -EIO;
        *consumed=n;return 0;
    }
    assert(0 && "qualification fixture must not enter Mesa client submission"); return -EOPNOTSUPP;
}
int savage2d_drm_continue(struct savage2d *s,const uint32_t *words,unsigned n,unsigned *consumed)
{ return savage2d_drm_stream(s,words,n,consumed); }
int savage2d_drm_restore(struct savage2d *s,uint32_t mask,const uint32_t bitmap[4])
{ (void)mask;assert(mesa_client3 && locked3 && s==&engine3 && bitmap);return 0; }
int savage2d_drm_validate(const uint32_t *words,unsigned n)
{ assert(mesa_client3 && words && n);return 0; }
int savage2d_drm_queue(struct savage2d *s,const uint32_t *words,unsigned n,unsigned *done,bool setup)
{
    /* fx-hllight Part 2 (review r1 section 6 step 6f): a closing client
     * queues nothing but its pending staged copies (their leading
     * BCI_CMD_WAIT|WAIT_2D|WAIT_3D). */
    (void)setup;assert(mesa_client3 && locked3 && (!mesa_teardown3 || words[0]==SAVAGE_STAGE_WAIT) && s==&engine3 && words && n);
    plane_note76(words,n,true); note92(words,n);
    *done=n;s->drm_tail++;s->drm_count++;s->event_pending=true;s->cpu_safe=false;
    batch_end100[s->drm_tail%4096].ticket=s->drm_tail; batch_end100[s->drm_tail%4096].end=logged92;
    return 0;
}
/* fx-q3cpu round 4: a continued faked-DMA flush, without a fence or ring
 * slot; the control's next savage2d_drm_queue ticket covers it. */
int savage2d_drm_queue_more(struct savage2d *s,const uint32_t *words,unsigned n,unsigned *done,bool setup)
{
    (void)setup;assert(mesa_client3 && locked3 && !mesa_teardown3 && s==&engine3 && words && n);
    plane_note76(words,n,true); note92(words,n);
    *done=n;s->drm_unfenced+=n;s->cpu_safe=false;return 0;
}
int savage2d_drm_wait(struct savage2d *s,uint64_t ticket)
{ assert(mesa_client3 && locked3 && s==&engine3 && ticket<=s->drm_tail);s->drm_done=ticket;run100(ticket);return 0; }
int savage2d_drm_poll(struct savage2d *s)
{ assert(mesa_client3 && locked3 && s==&engine3);return 0; }
int savage2d_drm_finish(struct savage2d *s)
{ assert(mesa_client3 && locked3 && s==&engine3);s->drm_done=s->drm_tail;s->drm_count=0;s->event_pending=false;s->cpu_safe=true;run100(s->drm_tail);return 0; }
void savage2d_gpu_split(struct savage2d *s,uint64_t now) { (void)now; assert(s==&engine3); }
void savage2d_wait_point(void) {} /* scheduling is covered by the connected/latency fixtures */
void kpreempt_point(void)
{ assert(mesa_client3 && !mesa_teardown3); }
/* Variants 21-23 test the owner's decisions after a restored, qualified
 * minimum (the engine model is the backend suite's); earlier variants call
 * the production gates unchanged (link-time --wrap). */
int __real_savage3d_probe(struct savage3d_device *);
int __real_savage3d_fullsize_probe(struct savage3d_device *,struct render3d_service *);
int __real_savage3d_color565_probe(struct savage3d_device *,struct render3d_service *);
int __real_savage3d_depth24_probe(struct savage3d_device *,struct render3d_service *);
int __wrap_savage3d_probe(struct savage3d_device *d)
{
    minimum_total3++;
    if (variant3==2 || variant3==5 || variant3==11 || variant3==14) {
        observed3=d; minimum_started3++; d->qualified=d->engine->render3d_qualified=true; return 0;
    }
    if (variant3<21 || (variant3>=30 && variant3<=36) || ((variant3==55 || variant3==56) && !mode_probe_done)) { observed3=d; return __real_savage3d_probe(d); }
    if (variant3==28) assert(deferred28==1 && retry_sleeps28==1); /* only the retry reaches hardware */
    assert(!locked3 && prepared3 && d->consumer && d->probe_checkpoint && d->job_yield && d->job_sleep && (variant3==68 || size_of(THREE_KEY)==14));
    observed3=d;
    /* fx-t29 variant 60: the re-run minimum after the 2D recovery fails
     * (a contained refusal): only then is 3D off for the boot. */
    if (variant3==60 && rerun_calls3++) { d->qualified=false; d->refused=true; d->contained=true; return -EIO; }
    if (variant3==37 || variant3==38) {
        minimum_calls3++;
        d->evidence.valid=true;
        d->evidence.sample_count=1;
        d->evidence.samples[0].stage="slow_log";
    }
    if (variant3==25 && minimum_calls3++) {
        /* fx-t30: the cached bound is engine time (the minimum's engine
         * windows), never the wall clock of the attempt. */
        d->probe_cost[2]+=SAVAGE3D_REVALIDATE_US;
        return d->probe_checkpoint(d->probe_ctx);
    }
    /* fx-t30 (T23 img30 BOOT.LOG 18893-18901): the cached minimum before
     * Quake III yielded 86 ms at its first checkpoint (yields=1
     * yield_us=86474, engine_us=0) and the old absolute 50 ms deadline
     * refused it with budget_revalidate. Scheduler latency is not engine
     * time: the minimum runs and qualifies. */
    if (variant3==61 && minimum_calls3++) {
        int e=d->probe_checkpoint(d->probe_ctx);
        assert(now3-yield_started61>=86474);
        if (e) return e;
        d->probe_cost[2]+=802; /* the boot minimum's engine_us */
        e=d->probe_checkpoint(d->probe_ctx);
        if (e) return e;
    }
    d->qualified=true; d->engine->render3d_qualified=true; return 0;
}
int __wrap_savage3d_fullsize_probe(struct savage3d_device *d,struct render3d_service *r)
{
    if (variant3==2 || variant3==5 || variant3==11 || variant3==14) { d->fullsize_qualified=d->perspective_qualified=true; return 0; }
    if (variant3<21) return __real_savage3d_fullsize_probe(d,r);
    assert(d->consumer && r && d->fullsize_testing==false);
    if ((variant3==57 || variant3==58) && !fullsize_calls3++) {
        /* fx-t26 lead decision: the first 640x480 clear never completes. The
         * 2D owner's CR66 reset has run: it proved idle (57; the job's
         * hook gave back MM48C24, nothing dirty) or it did not (58). The real
         * classifier decides; the owner keeps or drops the minimum. */
        assert(d->qualified && d->mode_width==640 && d->mode_height==480);
        d->fullsize_testing=true;
        d->probe_phase(d->probe_ctx,"fullsize",1,true,0);
        struct savage2d *e=d->engine;
        e->quarantined=true; e->active=false; e->event_pending=false; e->render3d_fault=true;
        e->render3d_hang=true; e->hang_status=0x07400000; e->render3d_reset=variant3==57;
        e->cpu_safe=variant3==57; e->hang_reset_error=variant3==57 ? 0 : -EIO;
        d->failed_phase=3;
        savage3d_backend()->quarantine(d);
        assert(variant3==57 ? d->optional_hang && d->qualified && !d->lost && !d->refused : d->lost && !d->qualified);
        d->probe_phase(d->probe_ctx,"fullsize",1,false,-EIO);
        d->fullsize_testing=false;
        return -EIO;
    }
    if ((variant3==59 || variant3==60) && !fullsize_calls3++) {
        /* fx-t29 (T23 img29 BOOT.LOG 342-350): the 256-triangle phase (index
         * 4, execute phase 4) never completes; the last completion wait had
         * seen 07e00000; the CR66 reset leaves 07c00000, which X.Org
         * SavageGEReset accepts (ge_idle) though the whole engine is not
         * idle. The job targeted the 3D heap only. The stream record carries
         * the words submitted before the end of the old budget. */
        assert(d->qualified && d->mode_width==640 && d->mode_height==480);
        d->fullsize_testing=true;
        for (unsigned i=1;i<=4;i++) d->probe_phase(d->probe_ctx,"fullsize",i,true,0),
            d->probe_phase(d->probe_ctx,"fullsize",i,false,i==4 ? -EIO : 0);
        struct savage2d *e=d->engine;
        e->quarantined=true; e->active=false; e->event_pending=false; e->render3d_fault=true;
        e->render3d_hang=true; e->hang_status=0x07e00000; e->render3d_reset=false; e->ge_idle=true;
        e->hang_offscreen=true; e->last_raw=0x07c00000; e->cpu_safe=false; e->hang_reset_error=-EIO;
        /* The job left the vendor 3D clock configuration and a tile value:
         * nothing may be written back without a whole-engine idle proof. */
        power3=0x00003f17; regs30[0x48c40/4]=0x00000c41;
        d->dirty=SAVAGE3D_DIRTY_TILE|SAVAGE3D_DIRTY_POWER|SAVAGE3D_DIRTY_BCI;
        d->pending_tile=0; d->pending_power=0x00003f00; d->pending_valid=true;
        e->stream=(struct savage_stream_record){.stage="feed",.words=2828,.total=7168,.commands=101,
            .reads=3312,.last_status=0x07c00000,.event_expected=0x12b,.event_actual=0x12a,.us=20004,
            .max_gap_us=21,.error=-EIO};
        d->stream_evidence=e->stream; d->stream_gate="fullsize"; d->stream_windows=1;
        d->stream_width=640; d->stream_height=480; d->stream_noted_windows=1;
        d->failed_phase=4;
        savage3d_backend()->quarantine(d);
        /* Lead decision (review item 6): the qualified minimum is kept,
         * pending the 2D recovery and a re-run minimum probe. */
        assert(!d->lost && d->qualified && d->optional_hang && d->ge_pending && d->contained);
        d->fullsize_testing=false;
        return -EIO;
    }
    if (variant3==41) {
        /* A small CPU window is not a scheduler quantum. Model 12,000
         * checkpoints with 2 ms of runnable competition on every yield.
         * This is a scheduling regression, not a T23 throughput estimate. */
        d->probe_phase(d->probe_ctx,"fullsize",1,true,0);
        for (unsigned i=0;i<12000;i++) assert(!d->probe_checkpoint(d->probe_ctx));
        d->probe_phase(d->probe_ctx,"fullsize",1,false,0);
    }
    if (variant3>=49 && variant3<=54 && !mode_probe_done) {
        /* Real owner deadlines, deliberately more CPU time than the entire
         * non-CPU attempt allowance. Every slice and scheduler return is
         * finite; no marker, mode pin, or presenter ownership leaks. */
        d->probe_phase(d->probe_ctx,"fullsize",1,true,0);
        for (unsigned kind=SAVAGE3D_PROBE_REFERENCE;kind<=SAVAGE3D_PROBE_COMPARE;kind+=2) {
            d->probe_work.kind=kind;
            for (unsigned i=0;i<1200;i++) {
                assert(!d->probe_slice(d->probe_ctx,kind,true));
                now3+=10000;
                assert(!d->probe_slice(d->probe_ctx,kind,false));
                int e=d->probe_checkpoint(d->probe_ctx);
                if ((variant3==52 || variant3==54) && mode_probe_paused) {
                    assert(e==-EINTR && !locked3);
                    cancelled_slices3++;
                    d->probe_work.kind=SAVAGE3D_PROBE_NONE;
                    d->probe_phase(d->probe_ctx,"fullsize",1,false,e);
                    return e;
                }
                assert(!e);
            }
        }
        if (variant3==53) {
            for (unsigned i=0;i<5;i++) d->probe_cost[i]=UINT64_MAX;
            for (unsigned i=0;i<4;i++) d->probe_reference[i]=UINT32_MAX;
        }
        d->probe_work.kind=SAVAGE3D_PROBE_NONE;
        assert(!d->probe_checkpoint(d->probe_ctx));
        d->probe_phase(d->probe_ctx,"fullsize",1,false,0);
    }
    fullsize_calls3++; d->fullsize_qualified=d->perspective_qualified=true; return 0;
}
static int optional3(struct savage3d_device *d,bool depth24)
{
    assert(d->consumer && (depth24 ? d->depth24_testing : d->color565_testing) && !locked3);
    optional_calls3[depth24]++;
    if ((variant3==22 && !depth24) || (variant3==50 && depth24)) {
        /* A phase overrun inside the optional gate with a restored, idle
         * engine refuses only that format (amendment 1, f7-1213 P2-1). */
        d->probe_phase(d->probe_ctx,depth24 ? "d24s8" : "rgb565",1,true,0);
        now3+=SAVAGE3D_PROBE_PHASE_US;
        /* Starting readback must not erase an upload/execute overrun. */
        int e=variant3==50 ? d->probe_slice(d->probe_ctx,SAVAGE3D_PROBE_READ,true) :
            d->probe_checkpoint(d->probe_ctx);
        assert(e==-ETIMEDOUT);
        if (variant3==50) assert(d->probe_slice(d->probe_ctx,SAVAGE3D_PROBE_READ,false)==-ETIMEDOUT);
        d->probe_phase(d->probe_ctx,depth24 ? "d24s8" : "rgb565",1,false,e);
        return e;
    }
    if ((variant3==26 || variant3==27 || variant3==51) && depth24) {
        /* The optional gates must stop before the marker CLEAR reserve. */
        d->probe_phase(d->probe_ctx,"d24s8",1,true,0);
        assert(!d->probe_checkpoint(d->probe_ctx));
        now3+=SAVAGE3D_PROBE_TOTAL_US-SAVAGE3D_PROBE_MARKER_US;
        int e=d->probe_checkpoint(d->probe_ctx); assert(e==-ETIMEDOUT);
        d->probe_phase(d->probe_ctx,"d24s8",1,false,e);
        /* Variant 27: the overrun left an engine that is not proven idle. */
        if (variant3==27) { d->engine->cpu_safe=false; savage3d_backend()->quarantine(d); }
        return e;
    }
    if (variant3==23 && !depth24) {
        if (optional_calls3[0]==2) {
            /* fx-t26: a local readback/setup error after restoration must
             * preserve the minimum and the previously admitted D16/D24
             * gates. Exercise the real fault classifier, then the owner's
             * target cache, marker CLEAR and claim/cache return. */
            savage3d_backend()->quarantine(d);
            assert(d->qualified && d->fullsize_qualified && d->perspective_qualified &&
                d->depth24_qualified && !d->color565_qualified && !d->refused && !d->lost &&
                d->engine->render3d_qualified && d->engine->active && !d->engine->quarantined);
            return -EIO;
        }
        return -EILSEQ; /* clean numeric refusal at the other targets */
    }
    if (depth24) d->depth24_qualified=true; else d->color565_qualified=true;
    return 0;
}
int __wrap_savage3d_color565_probe(struct savage3d_device *d,struct render3d_service *r)
{ if (variant3<21) return __real_savage3d_color565_probe(d,r); assert(r); return optional3(d,false); }
int __wrap_savage3d_depth24_probe(struct savage3d_device *d,struct render3d_service *r)
{ if (variant3<21) return __real_savage3d_depth24_probe(d,r); assert(r); return optional3(d,true); }
/* fx-agpport: a recording stand-in for the agpgart seam of
 * include/ciuki/agp.h (the real Linux port and its bridges are tested by
 * tests/host/test_agpgart.py). Variant 74 has AGP; every other variant
 * sees a bring-up that finds no bridge, the local-only path. */
static char agp_trace74[512];
static uint32_t agp_mode74,agp_live74,agp_writes74,agp_sync_violations74;
static unsigned char agp_heap74[16u<<20];
static void agp_note74(const char *what) { strncat(agp_trace74,what,sizeof(agp_trace74)-strlen(agp_trace74)-1); }
/* display3d.cfg switches: AGP on in 74 (bridge up) and 75 (no bridge). */
bool system_agp_enabled(void) { return variant3==74 || variant3==75 || variant3==76 || both3(); }
bool system_present_overlap_enabled(void) { return variant3==74 || variant3==92; }
/* fx-q3cpu round 6: shadow=0 in 79, auto (the default) otherwise; round 8:
 * shadow=1 in 83 (the area's fallback runs only under shadow=1). */
unsigned system_shadow_setting(void)
{ return variant3==79 ? SYSTEM_SHADOW_OFF : variant3==84 ? SYSTEM_SHADOW_ON : SYSTEM_SHADOW_AUTO; }
/* The platform of the shadow page (kernel: pmm page, config reads): from
 * variant 77 on a page and both bus-master bits; before, declined (the
 * hosted owner of round 5). The owner engine is the fixture's engine3, so
 * the enable/disable of owner.c are modelled: the page is accepted. */
static uint32_t shadow_page3[1024] __attribute__((aligned(4096)));
static unsigned shadow_enables3,shadow_disables3;
static bool disable_busy81;   /* 81: the first off request finds 3D work queued */
const char *savage3d_shadow_test_platform(volatile uint32_t **page,uint32_t *phys,uint16_t *device,uint16_t *bridge)
{
    if (variant3<77 || variant3==100) return "hosted";   /* fx-hllight Part 2: 100 is 73's setting */
    if (!page) return NULL;   /* the probe */
    *page=shadow_page3; *phys=0x00321000u; *device=0x0007; *bridge=0x0007;
    return NULL;
}
int ciuki_agp_pci_master(const struct ciuki_agp_pci *r)
{
    agp_note74("pci_master;");
    assert(r->vendor==0x5333 && r->device==pci3.device && r->bus==pci3.bus && r->dev==pci3.dev && variant3>=77);
    return 0;
}
int savage2d_shadow_enable(struct savage2d *e,volatile uint32_t *page,uint32_t phys)
{
    assert(e==&engine3 && page==shadow_page3 && phys==0x00321000u && locked3 && variant3>=77);   /* presenter section */
    shadow_enables3++;
    e->shadow=page; e->shadow_phys=phys; e->shadow_requested=e->shadow_on=true; e->shadow_reason="on";
    return 0;
}
int savage2d_shadow_disable(struct savage2d *e,const char *reason)
{
    assert(e==&engine3 && reason && locked3);
    shadow_disables3++;
    if (disable_busy81) { disable_busy81=false; return -EBUSY; }
    e->shadow_on=e->shadow_requested=false; e->shadow_reason=reason; e->shadow_refused++;
    return 0;
}
int ciuki_agp_bringup(const struct ciuki_agp_pci *r,struct ciuki_agp_status *out)
{
    agp_note74("bringup;");
    if (variant3!=74) { *out=(struct ciuki_agp_status){.reason="no_bridge"}; return -ENODEV; }
    assert(r->vendor==0x5333 && r->device==0x8c2e && r->bus==pci3.bus && r->dev==pci3.dev);
    *out=(struct ciuki_agp_status){.up=true,.reason="up",.vendor=0x8086,.device=0x3575,
        .aperture_base=0xe0000000u,.aperture_bytes=256u<<20,.mode=0x1f000217u};
    return 0;
}
int ciuki_agp_set_master(void) { agp_note74("master;"); return 0; }
int ciuki_agp_drm_acquire(void) { agp_note74("acquire;"); return 0; }
int ciuki_agp_drm_release(void) { agp_note74("release;"); return 0; }
int ciuki_agp_drm_info(struct ciuki_agp_info *i)
{
    agp_note74("info;");
    *i=(struct ciuki_agp_info){.mode=0x1f000217u,.aperture_base=0xe0000000u,.aperture_bytes=256u<<20,
        .bridge_vendor=0x8086,.bridge_device=0x3575,.version_major=2};
    return 0;
}
int ciuki_agp_drm_enable(uint32_t mode) { agp_note74("enable;"); agp_mode74=mode; return 0; }
int ciuki_agp_drm_alloc(uint32_t bytes,uint32_t *handle)
{ agp_note74("alloc;"); assert(bytes==16u<<20 && !agp_live74); agp_live74=1; *handle=7; return 0; }
int ciuki_agp_drm_bind(uint32_t handle,uint32_t offset,uint32_t *bus)
{ agp_note74("bind;"); assert(handle==7 && !offset); *bus=0xe0000000u; return 0; }
int ciuki_agp_drm_free(uint32_t handle) { agp_note74("free;"); assert(handle==7 && agp_live74); agp_live74=0; return 0; }
static int agp_access74(uint32_t handle,uint32_t offset,void *data,uint32_t bytes,bool write)
{
    assert(handle==7 && agp_live74);
    /* The engine is proven idle before the CPU touches pages it reads. */
    if (engine3.drm_count || !engine3.cpu_safe || engine3.event_pending) agp_sync_violations74++;
    if (offset>sizeof(agp_heap74) || bytes>sizeof(agp_heap74)-offset) return -EINVAL;
    if (write) { memcpy(agp_heap74+offset,data,bytes); agp_writes74++; } else memcpy(data,agp_heap74+offset,bytes);
    return 0;
}
int ciuki_agp_write(uint32_t h,uint32_t o,const void *d,uint32_t n) { return agp_access74(h,o,(void *)d,n,true); }
int ciuki_agp_read(uint32_t h,uint32_t o,void *d,uint32_t n) { return agp_access74(h,o,d,n,false); }
void ciuki_agp_disable(const char *reason) { agp_note74("disable;"); (void)reason; }
/* fx-savageagp: the fetch gate (bound, pinned, written back) and the
 * SYSTEM rewrite of display3d.cfg the AGP fallback uses. */
static unsigned agp_ready74;
static bool agp_unready74;
int ciuki_agp_ready(uint32_t h) { agp_ready74++; return h==7 && agp_live74 && !agp_unready74 ? 0 : -EIO; }
static char display3d76[160], display3d_path76[64];
/* fx-q3cpu round 5 item 6: the native layout (fs/native_namespace.c) in
 * variant 76; savage3d_owner.c resolves the SETTINGS folder ID with it. */
bool native_layout_active(void) { return variant3==76; }
static unsigned display3d_writes76;
/* fx-q3cpu round 7: fs/sysvc.c sysvc_system_edit with display3d76 as the
 * file: the fallback reads it back and writes the edited text. */
static bool display3d_unreadable76;
int sysvc_system_edit(const char *path,size_t keep,size_t (*edit)(void *,const char *,size_t,bool,char *,size_t),
                      void *ctx,char *out,size_t size)
{
    assert(keep==1023 && edit && out && size>=128);
    snprintf(display3d_path76,sizeof(display3d_path76),"%s",path);
    char current[sizeof(display3d76)];
    size_t n=strlen(display3d76); memcpy(current,display3d76,n+1);
    bool readable=!display3d_unreadable76;
    size_t length=edit(ctx,readable ? current : "",readable ? n : 0,readable,out,size);
    if (!length) return -EINVAL;
    assert(length<=127 && length<sizeof(display3d76));
    memcpy(display3d76,out,length); display3d76[length]=0; display3d_writes76++;
    display3d_unreadable76=false;
    return 0;
}

static void *owner_alloc3(void *ctx,size_t n) { (void)ctx; return backing_alloc3(n); }
static void owner_free3(void *ctx,void *p) { (void)ctx; kfree(p); }
static void mesa_stop3(void)
{
    struct render3d_service *client=calloc(1,sizeof(*client));assert(client);
    struct render3d_host host={.alloc=owner_alloc3,.free=owner_free3,.now_us=clock_engine3};
    mesa_client3=true;
    assert(!savage3d_owner_attach(client,&host,fb3.generation));
    struct ciuki_drm_info info;
    struct ciuki_w32_render3d_args a={.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_OPEN,.token=11,
        .generation=fb3.generation,.width=640,.height=480,.format=32,.levels=16,.bytes=sizeof(info)};
    /* fx-anim3d round 3 (lead decision 2026-11-22 11:32 item 2): OPEN fills
     * nothing any more (every client's planes and texture heap are zeroed
     * lazily at their first use): a failure armed on the first engine
     * submission is never reached, and OPEN still admits no async work
     * before its guards succeed (no ring ticket, the engine CPU-safe).
     * (Round 2 failed the second initialization fill here.) */
    mesa_fail_fill3=1;mesa_fill_count3=0;
    int opened_drm=drm_dispatch(client,7,&a,&info,sizeof(info),&fb3,true);
    assert(opened_drm || (!mesa_fill_count3 && !observed3->mesa_active && !engine3.drm_count && !engine3.drm_tail &&
        engine3.cpu_safe && !observed3->dirty && !observed3->lost && !locked3));
    mesa_fail_fill3=0;
    if(opened_drm) fprintf(stderr,"Mesa open=%d qualified=%u full=%u perspective=%u color=%u depth=%u lost=%u heap=%u..%u texture=%u\n",
        opened_drm,observed3->qualified,observed3->fullsize_qualified,observed3->perspective_qualified,
        observed3->color565_qualified,observed3->depth24_qualified,observed3->lost,client->heap_first,client->heap_end,observed3->texture_bytes);
    assert(!opened_drm && client->drm);
    unsigned entered=mesa_entries3;
    mesa_teardown3=true; /* Mode change closes normal drawing admission. */
    client->busy=true;assert(drm_close_service(client)==-EBUSY && client->drm);client->busy=false;
    mesa_teardown3=false;
    struct mesa_drm_config config={.heap_first=info.heap_first,.heap_bytes=info.heap_bytes};
    const uint32_t words[]={0x4bcc8c00u,info.front,0x11200280,0,0,0x00010001};
    assert(!savage3d_mesa_queue(observed3,&config,words,6));
    assert(observed3->mesa_active && observed3->mesa_parked && !locked3 && engine3.drm_count==1);
    entered=mesa_entries3;mesa_teardown3=true;
    assert(!savage3d_owner_stop(&engine3));
    assert(!client->drm && !observed3->consumer && !observed3->qualified && !engine3.render3d_qualified);
    assert(mesa_entries3==entered && claimed3==released3 && !page_live3 && !observed3->lost);
    mesa_teardown3=mesa_client3=false;free(client);
    puts("Mesa owner stop: open healthy DRM client, retained async batch, revoked qualification/admission, cleanup resume without new entry, guards read, client/heap/claims released PASS");
}
/* fx-savage16: one Mesa DRM client at the current (untrusted-size) mode.
 * Old code: select_target found no probe-sized target, Mesa OPEN answered
 * -EOPNOTSUPP (trial log: 512x384x16 "mesa phase=open result=refused
 * error=-95"), budgets assumed 32 bpp colour, and the texture pool was the
 * owner encoder's budget instead of what the client's planes leave. */
/* fx-savageplane (D3D-2): CIUKI_DRM_PRESENT_PLANE through drm_dispatch and
 * the production savage_mesa_drm_driver, on the synchronous path (variants
 * 73 and 75, present_overlap=0) and the queued one (74). Old code: the
 * driver had no present_plane and drm_dispatch answered -EOPNOTSUPP, so a
 * DirectDraw/Direct3D 6/7 flip chain could not show either plane. */
static void mesa_planes76(struct render3d_service *client,const struct ciuki_w32_render3d_args *open,
                          const struct ciuki_drm_info *info)
{
    const bool overlap=variant3==74;
    const unsigned cpp=fb3.bpp/8;
    /* The tiled SuperSavage descriptor of a client colour plane (X.Org
     * savage_exa.c bitmap descriptor: BCI_BD_BW_DISABLE, TILE_DESTINATION,
     * depth, stride in pixels). */
    const uint32_t tiled=0x11000000u|((uint32_t)fb3.bpp<<16)|(info->color_pitch/cpp);
    extern const struct drm_driver savage_mesa_drm_driver;
    assert(savage_mesa_drm_driver.present_plane && info->front!=info->back);
    /* The leased framebuffer as fbdev describes it to the presentation
     * (pixel layout, the 2D engine's own scanout); the fixture's fb3 leaves
     * both unset because nothing presented before this case. */
    struct fb_device shown=fb3;
    shown.red_size=cpp==2 ? 5 : 8; shown.green_size=cpp==2 ? 6 : 8; shown.blue_size=cpp==2 ? 5 : 8;
    shown.red_pos=cpp==2 ? 11 : 16; shown.green_pos=cpp==2 ? 5 : 8; shown.blue_pos=0;
    const struct fb_device *engine_fb=engine3.fb; engine3.fb=&shown;
    struct ciuki_w32_render3d_args p=*open; p.kind=CIUKI_DRM_PRESENT_PLANE; p.bytes=0; p.format=0;
    /* (This fixture's tiled alias ignores MM48C40, so plane contents are
     * proven on the BCI model: savage3d_async.inc present_plane3d.) */
    unsigned copies=plane_copies76,queued=plane_queued76,packets=plane_packets76,records=plane_records76;
    unsigned flips=plane_flips76;
    static const uint32_t order[4]={CIUKI_DRM_BACK,CIUKI_DRM_FRONT,CIUKI_DRM_BACK,CIUKI_DRM_BACK};
    for (unsigned i=0;i<4;i++) {
        p.resource=order[i];
        int e=drm_dispatch(client,7,&p,0,0,&shown,true);
        if (e) fprintf(stderr,"variant %u PRESENT_PLANE %u error=%d\n",variant3,order[i],e);
        assert(!e && plane_copies76==copies+i+1);
        assert(plane_source76==(order[i]==CIUKI_DRM_BACK ? info->back : info->front) && plane_descriptor76==tiled);
        assert(overlap ? plane_queued76==queued+i+1 && plane_packets76==packets
                       : plane_packets76==packets+i+1 && plane_queued76==queued);
        /* The first two frames are recorded, with the shown plane. */
        if (i<2) {
            const char *want=order[i]==CIUKI_DRM_BACK ? " error=0 plane=back" : " error=0 plane=front";
            assert(plane_records76==records+i+1 && strstr(plane_record76,"[3d] mesa frame=") && strstr(plane_record76,want));
        }
        /* No plane -> plane copy (flip or SWAP) was sent. */
        assert(plane_flips76==flips);
    }
    /* The ordinary presentation still shows the private front. */
    struct ciuki_w32_render3d_args front=p; front.kind=CIUKI_DRM_PRESENT; front.resource=0;
    assert(!drm_dispatch(client,7,&front,0,0,&shown,true));
    assert(plane_copies76==copies+5 && plane_source76==info->front);
    copies=plane_copies76;
    /* Invalid plane, payload, and a lost lease: exactly as PRESENT, and
     * never a word to the engine. */
    p.resource=7; assert(drm_dispatch(client,7,&p,0,0,&shown,true)==-EINVAL);
    p.resource=CIUKI_DRM_BACK;
    uint32_t junk=0; assert(drm_dispatch(client,7,&p,&junk,4,&shown,true)==-EINVAL);
    for (unsigned kind=0;kind<2;kind++) {
        struct ciuki_w32_render3d_args stale=kind ? p : front;
        stale.generation++;
        assert(drm_dispatch(client,7,&stale,0,0,&shown,true)==-EACCES);
        stale.generation--;
        struct fb_device old=shown; old.generation++;
        int e=drm_dispatch(client,7,&stale,0,0,&old,true);
        assert(e==-EOPNOTSUPP);
    }
    assert(plane_copies76==copies && !observed3->lost && !engine3.quarantined);
    assert(!drm_dispatch(client,7,&p,0,0,&shown,true) && plane_copies76==copies+1 && plane_source76==info->back);
    if (cpp==2) {
        /* fx-gpuhist round 26 (lead decision 2): the same PRESENT_PLANE on an X1R5G5B5 desktop is not an engine copy:
         * the production driver's sink (drm_convert_copy) writes the plane, read by the CPU after the barrier, onto
         * the mapped screen. Whatever the fixture's alias returns, a converted pixel never has bit 15 set (the
         * screen was filled with 0xaaaa, whose bit 15 is), and the 2D engine received no copy. */
        struct fb_device d555=shown;
        d555.red_pos=10; d555.green_size=5;
        d555.mapped=malloc(d555.size); assert(d555.mapped);
        memset(d555.mapped,0xaa,d555.size);
        /* The first rows of the back plane get known R5G6B5 values through the client's UPLOAD (and are read back through
         * READ, which proves the fixture's alias round-trips them). */
        const unsigned rows=4,row_bytes=info->width*2u;
        uint16_t *seed=malloc((size_t)rows*row_bytes),*back=malloc((size_t)rows*row_bytes); assert(seed && back);
        for (unsigned i=0;i<rows*info->width;i++) seed[i]=(uint16_t)(i*0x9e37u+0x1234u);
        struct ciuki_w32_render3d_args io=p; io.kind=CIUKI_DRM_UPLOAD; io.format=CIUKI_DRM_BACK; io.resource=0; io.bytes=rows*row_bytes;
        assert(!drm_dispatch(client,7,&io,seed,rows*row_bytes,&d555,true));
        io.kind=CIUKI_DRM_READ;
        assert(!drm_dispatch(client,7,&io,back,rows*row_bytes,&d555,true) && !memcmp(seed,back,rows*row_bytes));
        copies=plane_copies76;
        p.resource=CIUKI_DRM_BACK;
        assert(!drm_dispatch(client,7,&p,0,0,&d555,true));
        assert(plane_copies76==copies);
        const unsigned ox=(d555.width-info->width)/2,oy=(d555.height-info->height)/2;
        for (unsigned y=0;y<d555.height;y++) for (unsigned x=0;x<d555.width;x++) {
            uint16_t v; memcpy(&v,d555.mapped+(size_t)y*d555.pitch+x*2u,2);
            const bool inside=x>=ox && x<ox+info->width && y>=oy && y<oy+info->height;
            if (inside && y-oy<rows) assert(v==drm_pixel_0565_to_1555(seed[(y-oy)*info->width+(x-ox)]));   /* the converted source */
            else assert(inside ? !(v&0x8000u) : !v);   /* converted plane, black border (the lease presentation's) */
        }
        free(seed); free(back);
        free(d555.mapped);
    }
    engine3.fb=engine_fb;
    printf("fx-savageplane mode %ux%ux%u %s: PRESENT_PLANE front/back copy from the named plane, no plane-to-plane copy, records, EINVAL, lease refusal as PRESENT PASS\n",
        fb3.width,fb3.height,fb3.bpp,overlap ? "queued" : "synchronous");
}
/* fx-anim3d round 2 (variant 83, lead decisions 2026-11-22 items 1 and 4):
 * the desktop's animation client (CIUKI_DRM_DESKTOP_TOKEN) at the desktop's
 * 32 bpp. Round 3 (lead decision 2026-11-22 11:32 item 2): OPEN fills
 * nothing (zero_bytes=0, lazy_texture=1 lazy_planes=1): its planes are
 * zeroed page by page at first use too (a plane read zeroes the whole tile
 * rows it touches, nothing else). Its texture heap is zeroed page by page at first use:
 * an upload zeroes the rest of the stale pages it writes, a read the stale
 * pages it reads, a written page is never zeroed again. Card texture
 * uploads go through the write-combined alias when the MTRR range covers
 * the heap (texture_wc_bytes), word by word otherwise (texture_uc_bytes). */
static int control92(struct render3d_service *,const struct ciuki_w32_render3d_args *,const struct fb_device *,
                     const void *,unsigned,const void *,unsigned,unsigned);
static void anim3d83(struct render3d_service *client)
{
    if (fb3.bpp!=32) return;
    struct ciuki_drm_info info;
    struct ciuki_w32_render3d_args a={.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_OPEN,.token=CIUKI_DRM_DESKTOP_TOKEN,
        .generation=fb3.generation,.width=fb3.width,.height=fb3.height,.format=32,.levels=16,.bytes=sizeof(info)};
    mesa_client3=true; mesa_zero83[0]=0;
    unsigned maps=wc_maps3;
    assert(!drm_dispatch(client,7,&a,&info,sizeof(info),&fb3,true) && client->drm);
    const bool wc=wc_maps3==maps+1;
    assert(wc==wc3 && wc_extends3);
    /* Round 4 (lead decision 2026-11-22 17:40 item 3): the desktop's client
     * is on the retained ring (one frame in flight) with display3d.cfg
     * present_overlap=0 (variant 83: the switch off; a game's client keeps
     * the switch, variant 73). */
    assert(!system_present_overlap_switch() && observed3->present_overlap && engine3.drm_overlap);
    char expect[96];
    snprintf(expect,sizeof(expect),"[3d] mesa zero bytes=0 ");
    assert(strstr(mesa_zero83,expect) && strstr(mesa_zero83," lazy_texture=1 ") && strstr(mesa_zero83," lazy_planes=1"));
    assert(info.texture_bytes>=4*4096u && !info.agp_texture_bytes);
    /* Round 5: one colour plane (back names the front plane), the depth plane
     * right after the front's guard gap. */
    {
        const uint32_t color=(info.color_pitch*((fb3.height+15u)&~15u)+4095u)&~4095u;
        assert(info.back==info.front && info.depth==info.front+color+8192u);
    }
    /* Round 3: what an earlier owner left in the front plane's first three
     * tile rows (each tile row: color_pitch/128 tiles of 2 KiB); a read of
     * row 17's first pixels (tile row 1) zeroes that tile row alone. */
    {
        const uint32_t tile_row=info.color_pitch/128u*2048u;
        uint8_t *front=heap_host3+(info.front-info.heap_first);
        memset(front,0x5a,3u*tile_row);
        uint8_t px[16]; memset(px,0xee,sizeof(px));
        struct ciuki_w32_render3d_args rf=a; rf.kind=CIUKI_DRM_READ; rf.format=CIUKI_DRM_FRONT;
        rf.resource=17u*info.width*4u; rf.bytes=sizeof(px);
        assert(!drm_dispatch(client,7,&rf,px,sizeof(px),&fb3,true));
        /* Page granularity (the front plane starts on a page): the pages that
         * hold any byte of tile row 1 are zero, every other byte is as left. */
        const uint32_t z0=tile_row/4096u*4096u, z1=(2u*tile_row+4095u)/4096u*4096u;
        for (uint32_t i=0;i<3u*tile_row;i++) assert(front[i]==(i>=z0 && i<z1 ? 0 : 0x5a));
        for (unsigned i=0;i<sizeof(px);i++) assert(!px[i]);
        /* A second read of the clean tile row zeroes nothing more. */
        front[tile_row]=0x11;
        assert(!drm_dispatch(client,7,&rf,px,sizeof(px),&fb3,true) && front[tile_row]==0x11);
        memset(front,0,3u*tile_row);
    }
    /* What an earlier owner left in the texture heap. */
    uint8_t *tex=heap_host3+(info.texture-info.heap_first);
    memset(tex,0x5a,4*4096u);
    uint64_t wc_bytes=observed3->texture_wc_bytes, uc_bytes=observed3->texture_uc_bytes;
    uint8_t texels[64]; for (unsigned i=0;i<64;i++) texels[i]=(uint8_t)(0xa0+i);
    struct ciuki_w32_render3d_args up=a; up.kind=CIUKI_DRM_UPLOAD; up.format=CIUKI_DRM_TEXTURE;
    up.resource=100; up.bytes=sizeof(texels);
    assert(!drm_dispatch(client,7,&up,texels,sizeof(texels),&fb3,true));
    assert(wc ? observed3->texture_wc_bytes==wc_bytes+64 && observed3->texture_uc_bytes==uc_bytes :
                observed3->texture_uc_bytes==uc_bytes+64 && observed3->texture_wc_bytes==wc_bytes);
    for (unsigned i=0;i<4096;i++) assert(tex[i]==(i>=100 && i<164 ? (uint8_t)(0xa0+i-100) : 0));
    for (unsigned i=4096;i<4*4096u;i++) assert(tex[i]==0x5a);   /* not used yet: untouched */
    /* A written page is clean: a second upload into it zeroes nothing. */
    uint8_t four[4]={1,2,3,4};
    up.resource=0; up.bytes=4;
    assert(!drm_dispatch(client,7,&up,four,4,&fb3,true));
    assert(tex[0]==1 && tex[3]==4 && tex[4]==0 && tex[100]==0xa0 && tex[163]==0xa0+63 && tex[164]==0);
    /* An upload covering whole pages zeroes nothing of them. */
    static uint8_t page[8192]; memset(page,0x33,sizeof(page));
    up.resource=8192; up.bytes=sizeof(page);
    assert(!drm_dispatch(client,7,&up,page,sizeof(page),&fb3,true));
    for (unsigned i=8192;i<16384;i++) assert(tex[i]==0x33);
    for (unsigned i=4096;i<8192;i++) assert(tex[i]==0x5a);
    /* fx-hlslow: the real verifier queues an unrelated back clear. An
     * upload into unread storage keeps its ticket, state and pending work;
     * lazy zeroing still clears every unwritten byte of the new page. */
    const uint32_t clear[]={5 /* SAVAGE_CMD_CLEAR */,2 /* SAVAGE_BACK */,UINT32_MAX,0x12345678};
    assert(!control92(client,&a,&fb3,clear,sizeof(clear),0,0,0));
    uint64_t tail=engine3.drm_tail,done=engine3.drm_done;
    unsigned queued=engine3.drm_count;
    assert(queued && observed3->mesa_active && observed3->mesa_parked);
    up.resource=16384+100;up.bytes=4;
    assert(!drm_dispatch(client,7,&up,four,4,&fb3,true));
    assert(engine3.drm_tail==tail && engine3.drm_done==done && engine3.drm_count==queued);
    assert(observed3->mesa_active && observed3->mesa_parked && !locked3);
    for(unsigned i=16384;i<20480;i++) assert(tex[i]==(i>=16484 && i<16488 ? four[i-16484] : 0));
    /* A read of a stale page sees zeros, never the earlier owner's bytes. */
    uint8_t back[64]; memset(back,0xee,sizeof(back));
    struct ciuki_w32_render3d_args rd=up; rd.kind=CIUKI_DRM_READ; rd.resource=4096+128; rd.bytes=sizeof(back);
    assert(!drm_dispatch(client,7,&rd,back,sizeof(back),&fb3,true));
    assert(engine3.drm_done==engine3.drm_tail && !observed3->mesa_active);
    printf("fx-hlslow owner %s: unread texture upload and lazy zero preserve queued clear; CPU read drains and restores PASS\n",wc ? "WC" : "UC");
    for (unsigned i=0;i<sizeof(back);i++) assert(!back[i]);
    for (unsigned i=4096;i<8192;i++) assert(!tex[i]);
    /* A range outside the heap is refused before anything is zeroed. */
    up.resource=info.texture_bytes-4; up.bytes=8;
    assert(drm_dispatch(client,7,&up,page,8,&fb3,true)==-EINVAL);
    mesa_teardown3=true;
    assert(!drm_close_service(client) && !client->drm);
    mesa_teardown3=false;
    /* Round 5 (lead decision 2026-11-22 21:25 item 1): the desktop's client
     * keeping off-screen rows for the 2D cache (abi.h: resource on its QUERY
     * and OPEN). QUERY answers the layout after them; one that leaves no
     * room for the planes and the minimum texture heap is ENOMEM; OPEN hands
     * the rows to the 2D cache transfer, claims and maps the heap from the
     * page after them, and its transfers land there; a game's token ignores
     * resource (the whole heap). */
    {
        const uint32_t keep=429;   /* the desktop's 2D need of the T23 model (window-animations.md 16.13) */
        const uint32_t base=(heap_first3+keep*fb3.pitch+4095u)&~4095u;
        struct ciuki_drm_info full, part;
        struct ciuki_w32_render3d_args q=a; q.kind=CIUKI_DRM_QUERY; q.resource=0; q.context=0;
        assert(!drm_dispatch(client,7,&q,&full,sizeof(full),&fb3,true) && full.heap_first==heap_first3);
        q.resource=keep;
        assert(!drm_dispatch(client,7,&q,&part,sizeof(part),&fb3,true));
        assert(part.heap_first==base && part.heap_bytes==full.heap_bytes-(base-heap_first3) && part.front==base+4096u &&
               part.texture_bytes==full.texture_bytes-(base-heap_first3) && part.texture-part.heap_first==full.texture-full.heap_first);
        q.resource=full.texture_bytes/fb3.pitch+2u;   /* the texture heap no longer fits after them */
        assert(drm_dispatch(client,7,&q,&part,sizeof(part),&fb3,true)==-ENOMEM && !client->drm);
        struct ciuki_w32_render3d_args o=a; o.resource=keep; o.context=0;
        claim_base3=base; keep_seen3=0; heap_host3=0;
        unsigned claims=claimed3;
        assert(!drm_dispatch(client,7,&o,&info,sizeof(info),&fb3,true) && client->drm);
        assert(keep_seen3==keep && engine3.rows==engine3.height+keep && claimed3==claims+2 &&
               claims3[claims].start==0xe0000000u+base && info.heap_first==base && info.front==base+4096u && heap_host3);
        uint8_t *texture=heap_host3+(info.texture-info.heap_first);
        memset(texture,0x5a,4096u);
        uint8_t eight[8]={9,8,7,6,5,4,3,2};
        struct ciuki_w32_render3d_args u=o; u.kind=CIUKI_DRM_UPLOAD; u.format=CIUKI_DRM_TEXTURE; u.resource=16; u.bytes=8;
        assert(!drm_dispatch(client,7,&u,eight,8,&fb3,true));
        for (unsigned i=0;i<4096u;i++) assert(texture[i]==(i>=16 && i<24 ? eight[i-16] : 0));
        u.resource=info.texture_bytes-4; assert(drm_dispatch(client,7,&u,eight,8,&fb3,true)==-EINVAL);
        mesa_teardown3=true;
        assert(!drm_close_service(client) && !client->drm && engine3.rows==2048);
        mesa_teardown3=false;
        claim_base3=0;
    }
    mesa_client3=false;
    printf("fx-anim3d round 3 mode %ux%ux32: desktop client fills nothing at open, planes zeroed by tile row and texture heap by page at first use, "
        "uploads %s; round 4: on the retained ring with present_overlap=0; round 5: QUERY/OPEN keeping 429 rows for the 2D cache, heap claimed after them PASS\n",fb3.width,fb3.height,wc ? "write-combined" : "uncached (no MTRR range)");
}
/* fx-q3exit: the trial's Quake III closes (upd12o boot 62, netlog lines
 * ~2593-2645 and ~6340-6400). The game's lease is revoked by the desktop's
 * thread: the revoke's mode set stops the accelerator (savage3d_owner_stop ->
 * render3d_close -> drm_close_service) under the fbdev presenter
 * (presenter85). The display worker's poll reaps the same client as soon as
 * the lease is no longer live (drm_reap). On upd12o Mesa's close blocked in
 * its attempt marker writes, after its DRI1 screen closed. Round 2 (lead
 * decision 2026-11-23 11:16 item 2): the stop's close writes no marker any
 * more (the ENDs are owed); the reap is run at the stop's "[3d] mesa close"
 * record instead, inside the driver's close after its idle proof, where any
 * later blocking point would let it in. */
static struct render3d_service *client85;
static int stop_result85;
static bool lease_dead85(uint32_t pid,uint32_t token,uint32_t generation)
{ (void)pid; (void)token; (void)generation; return false; }
static void reap85(void) { drm_reap(client85,lease_dead85); }
static int stop_presenter85(void)
{
    presenter85=true; int e=savage3d_owner_stop(&engine3); presenter85=false;
    return e;
}
static void stop85(void) { stop_result85=stop_presenter85(); }
static void reattach85(struct render3d_service *client)
{
    struct render3d_host host={.alloc=owner_alloc3,.free=owner_free3,.now_us=clock_engine3};
    savage3d_boot_diagnostic(&engine3,&fb3);
    assert(!savage3d_owner_attach(client,&host,fb3.generation));
    assert(!savage3d_owner_prepare(fb3.generation));
}
static void shadow_attempt_ended85(void)
{
    bool previous=true;
    assert(!display_attempt_marker(&storage,"shadow",0x5333,0x8c2e,0,false,&previous,0) && !previous);
    assert(!display_attempt_marker(&storage,"shadow",0x5333,0x8c2e,0,true,0,0));
}
/* Round 2: the END still owed is still on disk, as a crash or power loss
 * here leaves it for the next boot (whose first game client falls back:
 * variant 78). */
static void shadow_attempt_open85(void)
{
    bool previous=false;
    assert(!display_attempt_marker(&storage,"shadow",0x5333,0x8c2e,0,false,&previous,0) && previous);
}
/* Round 3 (lead decision 2026-11-23 12:14, review finding 2): the revoke's
 * stop (desktop thread, presenter) while a game's OPEN is inside mesa_open,
 * waiting for its shadow attempt BEGIN (a disk write; display worker). The
 * OPEN holds the DRM lifetime exclusion from before its reserve: the stop
 * clears the device's qualification and its render3d_close is refused EBUSY
 * (transient), instead of closing the admission and releasing the claims
 * under the open (before: s->drm was still null, the close skipped the DRM
 * step, the open went on over the released heap and published its client
 * into the closed service). mesa_open then refuses on its own (the guards
 * of a device no longer qualified: ENODEV), releases its partial state and
 * ends its shadow attempt (no fault: BEGIN and END); drm.c returns the
 * reserve and frees the client, nothing is published. (A driver open that
 * completes anyway meets drm.c's admission re-check before the
 * publication: drm_framework_test.) The revoke's retry stops cleanly. */
static void open85(struct render3d_service *client,struct ciuki_w32_render3d_args *open,struct ciuki_drm_info *info)
{
    reentries85=mesa_closes85=0; stop_record3[0]=lost_record3[0]=attempt_end85[0]=0; stop_result85=1;
    unsigned attempts=shadow_attempts3;
    reentry85=stop85;
    struct ciuki_w32_render3d_args a=*open; a.context=0;
    int opened=drm_dispatch(client,7,&a,info,sizeof(*info),&fb3,true);
    if (stop_result85!=-EBUSY || opened!=-ENODEV || client->drm || reentries85!=1 || mesa_closes85)
        fprintf(stderr,"fx-q3exit open during stop: open=%d stop=%d drm=%p reentries=%u closes=%u record=%s\n",
            opened,stop_result85,client->drm,reentries85,mesa_closes85,stop_record3);
    assert(reentries85==1 && stop_result85==-EBUSY && opened==-ENODEV && !client->drm && !a.context && !mesa_closes85);
    assert(strstr(stop_record3,"[3d] stop_failed reason=consumer-close error=-16 ") && strstr(stop_record3," busy=0 quarantined=0"));
    assert(!client->drm_exclusive && !client->drm_users && !client->quarantined && client->admission);
    if (shadow_attempts3!=attempts+2 || attempt_end85[0])
        fprintf(stderr,"fx-q3exit open during stop: attempts=%u (before %u) end=%s\n",shadow_attempts3,attempts,attempt_end85);
    assert(shadow_attempts3==attempts+2 && !attempt_end85[0] && !savage3d_attempt_owed(&storage,false) && !attempt_end85[0]);
    shadow_attempt_ended85();
    /* The revoke's retry: no client, the service closed, the claims released. */
    stop_record3[0]=lost_record3[0]=0;
    assert(!stop_presenter85() && !stop_record3[0] && !lost_record3[0]);
    assert(!observed3->consumer && !observed3->lost && claimed3==released3 && !client->admission);
    reattach85(client);
    puts("fx-q3exit round 3 Savage owner: the revoke's stop during a game's OPEN (inside mesa_open's shadow attempt BEGIN) refused EBUSY, the OPEN refused with its partial state released and its attempt ended, nothing published, the retried stop clean PASS");
}
/* fx-revokebusy (trial upd12t boot 81, Quake III pid 31 closed by Alt+F4,
 * log lines ~8480-8560): the reap closed the game's client and wrote its
 * AGP and shadow attempt ENDs with the DRM exclusion held; the lease
 * revoke's stop met it twice ("[3d] stop_failed reason=consumer-close
 * error=-16 generation=17087 busy=0 quarantined=0", "[accel] savage
 * stop_step=render3d-owner error=-16 ... lease_state=2", "[display]
 * revoke_failed step=accel-stop driver=s3savage error=-16
 * continuation=refused") until "[3d] runtime state=release". fbdev.c's
 * mode change now waits, before its admission, for the DRM client
 * transactions in flight (drm.c drm_transactions). Here the revoke arrives
 * at the trial's point, inside the reap's shadow END write: the close is
 * counted, so the change waits (no stop yet, new pins refused); the close
 * completes with its heap return deferred to the stop; the stop is then
 * clean. In the other order the change is published before the reap's
 * poll: the reap leaves the client and the stop closes it (ENDs owed). */
static unsigned revoke_waits85;
static uint32_t revoke_seen85;
static void revoke_wait85(void)
{
    revoke_seen85=drm_transactions(NULL); revoke_waits85++;
    revoke_pending3=revoke_draining3=true;
}
static void revokebusy85(struct render3d_service *client,struct ciuki_w32_render3d_args *open,struct ciuki_drm_info *info)
{
    /* The trial's order: the reap first, the revoke during its END write. */
    int opened=drm_dispatch(client,7,open,info,sizeof(*info),&fb3,true);
    assert(!opened && client->drm && !drm_transactions(NULL));
    reentries85=mesa_closes85=revoke_waits85=0; revoke_seen85=0;
    stop_record3[0]=lost_record3[0]=attempt_end85[0]=0;
    reentry85=revoke_wait85; mesa_teardown3=true;
    unsigned attempts=shadow_attempts3;
    drm_reap(client,lease_dead85);
    if (revoke_seen85!=1 || mesa_closes85!=1 || client->drm)
        fprintf(stderr,"fx-revokebusy reap first: seen=%u closes=%u drm=%p record=%s\n",revoke_seen85,mesa_closes85,client->drm,stop_record3);
    assert(reentries85==1 && revoke_waits85==1 && revoke_seen85==1 && mesa_closes85==1);
    assert(!client->drm && !client->quarantined && !client->drm_exclusive && !drm_transactions(NULL));
    /* The reap wrote its own END (no presenter); its heap return met the
     * draining change and was deferred: the claims are still the owner's. */
    assert(!attempt_end85[0] && shadow_attempts3==attempts+1 && claimed3>released3 && observed3->consumer);
    /* The change's wait ends: its stop releases the claims, no refusal. */
    assert(!stop_presenter85() && !stop_record3[0] && !lost_record3[0]);
    revoke_pending3=revoke_draining3=false; mesa_teardown3=false;
    assert(!observed3->consumer && !observed3->lost && claimed3==released3 && !client->admission);
    shadow_attempt_ended85();
    reattach85(client);
    /* The other order: the change published (in its wait or admission)
     * before the reap's poll. The reap leaves the client; the stop closes
     * it, once, with the ENDs owed (no marker I/O under the presenter). */
    opened=drm_dispatch(client,7,open,info,sizeof(*info),&fb3,true);
    assert(!opened && client->drm);
    reentries85=mesa_closes85=revoke_waits85=0; stop_record3[0]=lost_record3[0]=attempt_end85[0]=0;
    revoke_pending3=revoke_draining3=true; mesa_teardown3=true; attempts=shadow_attempts3;
    drm_reap(client,lease_dead85);
    assert(client->drm && !mesa_closes85 && !client->quarantined && client->admission && !client->drm_exclusive &&
        !drm_transactions(NULL) && !reentries85);
    assert(!stop_presenter85() && !stop_record3[0] && !lost_record3[0] && mesa_closes85==1 && !client->drm);
    revoke_pending3=revoke_draining3=false; mesa_teardown3=false;
    assert(!observed3->consumer && !observed3->lost && claimed3==released3);
    assert(shadow_attempts3==attempts && !strcmp(attempt_end85,"[3d] mesa attempt_end deferred agp=0 shadow=1 reason=accelerator_stop"));
    drm_reap(client,lease_dead85);   /* after the stop: nothing left to reap */
    assert(mesa_closes85==1);
    shadow_attempt_open85();
    assert(!savage3d_attempt_owed(&storage,false) && shadow_attempts3==attempts+1);
    assert(!strcmp(attempt_end85,"[3d] mesa attempt_end owed why=activation agp=0 agp_error=0 shadow=1 shadow_error=0"));
    shadow_attempt_ended85();
    reattach85(client);
    puts("fx-revokebusy Savage owner: the revoke during the reap's shadow END write sees the close counted and waits (heap return deferred to the stop), "
         "then stops cleanly (no stop_failed); published before the reap's poll, the reap leaves the client and the stop closes it with the ENDs owed PASS");
}
static void closes85(struct render3d_service *client,struct ciuki_w32_render3d_args *open,struct ciuki_drm_info *info)
{
    /* Second run (pid 30, the timedemo): the stop closes first and the reap
     * comes while the stop's close is inside the driver. Before fx-q3exit
     * the reap re-entered the half-closed client (a second "[3d] mesa
     * close", xddx_dri1_close_screen -EBUSY), quarantined the service, and
     * the stop logged "[3d] stop_failed reason=consumer-close error=-5 ...
     * busy=0 quarantined=1" (abandon, savage-3d claims kept). */
    client85=client; reentries85=mesa_closes85=0; stop_record3[0]=lost_record3[0]=attempt_end85[0]=0;
    unsigned attempts=shadow_attempts3;
    reentry_close85=reap85; mesa_teardown3=true;
    int e=stop_presenter85();
    mesa_teardown3=false;
    if (e || reentries85!=1 || mesa_closes85!=1 || client->quarantined)
        fprintf(stderr,"fx-q3exit stop first: stop=%d reentries=%u mesa_closes=%u quarantined=%u record=%s\n",
            e,reentries85,mesa_closes85,client->quarantined,stop_record3);
    assert(reentries85==1 && mesa_closes85==1 && !e && !stop_record3[0] && !lost_record3[0]);
    assert(!client->drm && !client->quarantined && !client->drm_exclusive && !client->admission);
    assert(!observed3->consumer && !observed3->lost && claimed3==released3 && !engine3.render3d_qualified);
    /* Round 2 (lead decision 2): no marker I/O under the presenter
     * (marker_deadline3 asserts it): the END is owed, the marker stays, and
     * the next activation's attempt_retire (display marker worker, no
     * presenter) writes it, once. */
    assert(shadow_attempts3==attempts && !strcmp(attempt_end85,"[3d] mesa attempt_end deferred agp=0 shadow=1 reason=accelerator_stop"));
    shadow_attempt_open85();
    assert(!savage3d_attempt_owed(&storage,false) && shadow_attempts3==attempts+1);
    assert(!strcmp(attempt_end85,"[3d] mesa attempt_end owed why=activation agp=0 agp_error=0 shadow=1 shadow_error=0"));
    attempt_end85[0]=0;
    assert(!savage3d_attempt_owed(&storage,false) && shadow_attempts3==attempts+1 && !attempt_end85[0]);
    shadow_attempt_ended85();
    reattach85(client);
    /* First run (pid 28, the menu): the reap closes first (display worker,
     * no presenter: it writes its own END) and the revoke's stop comes
     * during that marker write. It is refused EBUSY (transient: fbdev
     * retries the mode set) and never re-enters the client: one "[3d] mesa
     * close" (the trial showed a second one, refused by
     * xddx_dri1_close_screen). The retry after the reap is clean.
     * fx-revokebusy: fbdev's mode change now waits for this close before
     * its stop (revokebusy85); a stop during the marker write is what a
     * change whose wait expired (FBDEV_CLOSE_BOUND_MS) still does: the
     * same EBUSY refusal and record, no quarantine of a closer still inside
     * the driver. */
    int opened=drm_dispatch(client,7,open,info,sizeof(*info),&fb3,true);
    assert(!opened && client->drm);
    reentries85=mesa_closes85=0; stop_record3[0]=lost_record3[0]=attempt_end85[0]=0; stop_result85=1;
    reentry85=stop85; mesa_teardown3=true;
    drm_reap(client,lease_dead85);
    if (stop_result85!=-EBUSY || mesa_closes85!=1)
        fprintf(stderr,"fx-q3exit reap first: stop=%d mesa_closes=%u record=%s\n",stop_result85,mesa_closes85,stop_record3);
    assert(reentries85==1 && mesa_closes85==1 && stop_result85==-EBUSY && !attempt_end85[0]);
    assert(strstr(stop_record3,"[3d] stop_failed reason=consumer-close error=-16 ") && strstr(stop_record3," busy=0 quarantined=0"));
    assert(!client->drm && !client->quarantined && !client->drm_exclusive);
    stop_record3[0]=0;
    assert(!stop_presenter85() && !stop_record3[0] && !lost_record3[0]);
    mesa_teardown3=false;
    assert(!observed3->consumer && !observed3->lost && claimed3==released3);
    shadow_attempt_ended85();
    reattach85(client);
    /* Round 2 (lead decision 2026-11-23 11:16 item 3): the service is
     * quarantined only by a close the driver refused (the reap's, its idle
     * proof failed: an event still pending), then the event arrives. The
     * revoke's stop closes the client, the 2D owner proves the engine idle
     * and no fault is recorded: the service is closed normally, its claims
     * released, the device kept; the next mode qualifies 3D again. The END
     * the stop's close owed is written by the next game client's open,
     * before its own BEGIN reads the marker (no fallback). */
    opened=drm_dispatch(client,7,open,info,sizeof(*info),&fb3,true);
    assert(!opened && client->drm);
    engine3.event_pending=true; mesa_teardown3=true;
    drm_reap(client,lease_dead85);
    assert(client->quarantined && client->close_refused && !client->faulted && !client->admission && !client->drm);
    unsigned entries=mesa_entries3, closes=mesa_quarantine_closes3;
    for (unsigned reap=0;reap<100;reap++) drm_reap(client,lease_dead85);
    assert(mesa_entries3==entries && mesa_quarantine_closes3==closes);
    engine3.event_pending=false;
    stop_record3[0]=lost_record3[0]=attempt_end85[0]=0; attempts=shadow_attempts3;
    e=stop_presenter85();
    mesa_teardown3=false;
    if (e || !strstr(lost_record3,"refused-close-requalified"))
        fprintf(stderr,"fx-q3exit refused close: stop=%d record=%s lost=%s\n",e,stop_record3,lost_record3);
    assert(!e && !stop_record3[0]);
    assert(strstr(lost_record3,"[3d] stop state=refused-close-requalified close_error=-5 error=0 ") &&
        strstr(lost_record3," cpu_safe=1 event_pending=0"));
    assert(!observed3->lost && !observed3->consumer && claimed3==released3 && !quarantined3);
    assert(!client->quarantined && !client->close_refused && !client->drm && !client->admission);
    assert(strstr(attempt_end85,"attempt_end deferred agp=0 shadow=1") && shadow_attempts3==attempts);
    assert(!render3d_close(client));   /* the transport's next service_open frees it */
    reattach85(client);                /* the next mode: revalidated, attached, prepared */
    unsigned fallbacks=shadow_fallbacks3;
    opened=drm_dispatch(client,7,open,info,sizeof(*info),&fb3,true);
    assert(!opened && client->drm && shadow_fallbacks3==fallbacks && shadow_attempts3==attempts+2);
    assert(!strcmp(attempt_end85,"[3d] mesa attempt_end owed why=open agp=0 agp_error=0 shadow=1 shadow_error=0"));
    mesa_teardown3=true;
    assert(!drm_close_service(client) && !client->drm);   /* the worker's close: its END at once */
    mesa_teardown3=false;
    shadow_attempt_ended85();
    open85(client,open,info);
    revokebusy85(client,open,info);
}
static void retained85(struct render3d_service *client)
{
    /* The class with a real fault (round 1, and lead decision 3's other
     * half): the reap's close refused (an event pending) and, besides, a
     * failed driver poll (drm.c drm_reap records it as a fault). Its stop
     * used to return -EIO with the claims kept: fbdev abandoned the
     * accelerator and the next mode's framebuffer (VESA's 1024x768x32 at
     * the aperture base) conflicted with the savage-3d heap claim. With the
     * 2D owner's idle proof the stop releases them; a fault is never
     * re-qualified: the service stays retained, 3D off for the boot. */
    engine3.event_pending=true; mesa_teardown3=true;
    drm_reap(client,lease_dead85);
    assert(client->quarantined && client->close_refused && !client->admission && !client->drm && !client->drm_exclusive);
    client->faulted=true;           /* the failed poll's record (drm_reap) */
    engine3.event_pending=false;   /* the event arrived: the engine is idle */
    stop_record3[0]=lost_record3[0]=attempt_end85[0]=0;
    int e=stop_presenter85();
    mesa_teardown3=false;
    if (e) fprintf(stderr,"fx-q3exit retained: stop=%d record=%s lost=%s\n",e,stop_record3,lost_record3);
    assert(!e && !stop_record3[0]);
    assert(strstr(lost_record3,"[3d] stop state=quarantined-released reason=consumer-close close_error=-5 error=0 ") &&
        strstr(lost_record3," claims=-1/-1 cpu_safe=1 event_pending=0"));
    assert(observed3->lost && !observed3->qualified && !engine3.render3d_qualified && claimed3==released3);
    assert(!client->drm && client->quarantined && !client->admission);
    for (unsigned i=0;i<claimed3;i++) assert(claims3[i].state==RS_RELEASED);
    /* Terminal failure followed by a recorded fault never earns END. */
    assert(!attempt_end85[0]);
    shadow_attempt_open85();
    assert(!savage3d_attempt_owed(&storage,true) && !attempt_end85[0]);
    shadow_attempt_open85();
    /* The next mode change: lost, claims already gone, nothing refused. */
    assert(!stop_presenter85() && strstr(lost_record3,"stop state=lost-retained") && strstr(lost_record3,"claims=-1/-1"));
    assert(savage3d_owner_attach(client,&(struct render3d_host){.alloc=owner_alloc3,.free=owner_free3,.now_us=clock_engine3},fb3.generation));
    finished85=true;
}
/* Variant 86 (lead decision 2026-11-23 11:16 item 1, a game's client): a
 * 3D fault while Quake III runs at 800x600x16. render3d_device_lost loses
 * the device for the boot and lost_notify quarantines both savage-3d claims,
 * the heap from 800x600x16's first off-screen byte (heap_first=962560 in the
 * trial). Round 3 (lead decision 2026-11-23 12:14 item 1): the revoke's stop
 * under the fx-t29 3D-only containment alone (the vendor reset left the
 * graphics engine idle, the hung job proven offscreen, not yet CPU-safe)
 * goes on but releases nothing (no takeover offered, both claims stay
 * quarantined); the next stop with the 2D owner's full idle proof (CPU-safe,
 * no event pending) takes both back (the registry's takeover offer, exact
 * ranges, fresh generations) and ends them: nothing of the lost device is
 * left over the desktop's 1024x768x32 framebuffer, the range the trial's
 * VESA commit conflicted with. */
static void lost86(struct render3d_service *client)
{
    unsigned quarantines=quarantined3,released=released3,offers=offers3,takeovers=takeovers3,refused=refused_offers3;
    render3d_device_lost(client);
    assert(observed3->lost && client->quarantined && client->faulted && quarantined3==quarantines+2);
    unsigned held=0;
    for (unsigned i=0;i<claimed3;i++) if (claims3[i].state!=RS_RELEASED) { assert(claims3[i].state==RS_QUARANTINED); held++; }
    assert(held==2 && claims3[claimed3-2].start==0xe0000000u+962560u);
    stop_record3[0]=lost_record3[0]=0;
    struct savage2d saved=engine3;
    engine3.quarantined=engine3.render3d_hang=engine3.ge_idle=engine3.hang_offscreen=true;
    engine3.render3d_reset=engine3.event_pending=engine3.cpu_safe=false;
    assert(savage2d_render3d_contained(&engine3));
    int e=stop_presenter85();
    printf("fx-q3exit round 3 lost device: stop under the 3D-only containment=%d\n",e);
    if (e || !strstr(lost_record3,"lost-retained"))
        fprintf(stderr,"fx-q3exit lost: stop=%d record=%s lost=%s\n",e,stop_record3,lost_record3);
    assert(!e && strstr(lost_record3,"[3d] stop state=lost-retained ") && strstr(lost_record3," retire_error=0 ") &&
        strstr(lost_record3," cpu_safe=0 event_pending=0") && !strstr(lost_record3,"claims=-1/-1"));
    assert(released3==released && offers3==offers && takeovers3==takeovers && refused_offers3==refused);
    held=0;
    for (unsigned i=0;i<claimed3;i++) if (claims3[i].state!=RS_RELEASED) { assert(claims3[i].state==RS_QUARANTINED); held++; }
    assert(held==2);
    /* fx-savagehang: dead game/desktop files close once even when reset
     * cannot prove full idle. CPU verifier/file freed; unsafe VRAM stays. */
    unsigned closes=mesa_quarantine_closes3, entries=mesa_entries3;
    drm_reap(client,lease_dead85);
    assert(!client->drm && client->quarantined && !client->admission &&
        mesa_quarantine_closes3==closes+1 && mesa_entries3==entries);
    for (unsigned i=0;i<100;i++) drm_reap(client,lease_dead85);
    assert(!drm_close_service(client) && mesa_quarantine_closes3==closes+1 &&
        released3==released && offers3==offers && takeovers3==takeovers);
    /* CPU-safe with an event still pending is no idle proof either: the
     * lost stop refuses (as before) and releases nothing. */
    engine3.cpu_safe=true; engine3.event_pending=true; stop_record3[0]=0;
    assert(stop_presenter85()==-EIO && strstr(stop_record3,"reason=device-lost") && strstr(stop_record3,"event_pending=1"));
    assert(released3==released && offers3==offers && takeovers3==takeovers && refused_offers3==refused);
    engine3.quarantined=saved.quarantined; engine3.render3d_hang=saved.render3d_hang; engine3.ge_idle=saved.ge_idle;
    engine3.hang_offscreen=saved.hang_offscreen; engine3.render3d_reset=saved.render3d_reset;
    engine3.event_pending=saved.event_pending; engine3.cpu_safe=saved.cpu_safe;
    /* The next stop: the 2D owner's full idle proof (CPU-safe, no event). */
    assert(engine3.cpu_safe && !engine3.event_pending);
    lost_record3[0]=0;
    e=stop_presenter85();
    printf("fx-q3exit round 3 lost device: stop with the full idle proof=%d\n",e);
    assert(!e && strstr(lost_record3,"[3d] stop state=lost-released ") && strstr(lost_record3," claims=-1/-1 ") &&
        strstr(lost_record3," retire_error=0 ") && strstr(lost_record3," cpu_safe=1 event_pending=0"));
    assert(released3==released+2 && offers3==offers+2 && takeovers3==takeovers+2 && refused_offers3==refused);
    /* The desktop's 1024x768x32 frame, [0, 3 MiB) of the aperture: no claim
     * of the lost device overlaps it any more. */
    for (unsigned i=0;i<claimed3;i++)
        assert(claims3[i].state==RS_RELEASED || claims3[i].end<=0xe0000000u || claims3[i].start>=0xe0000000u+1024u*768u*4u);
    /* The lost service remains, its CPU-only client has closed. */
    if (!client->quarantined || client->drm || client->admission)
        fprintf(stderr,"fx-q3exit lost: quarantined=%u drm=%p admission=%u\n",client->quarantined,(void *)client->drm,client->admission);
    assert(client->quarantined && !client->drm && !client->admission);
    assert(!stop_presenter85() && strstr(lost_record3,"stop state=lost-retained ") && strstr(lost_record3,"claims=-1/-1"));
    assert(savage3d_owner_attach(client,&(struct render3d_host){.alloc=owner_alloc3,.free=owner_free3,.now_us=clock_engine3},fb3.generation));
    finished85=true;
}
/* fx-glqual (upd12p trial log, boot 65): Quake III's first run (pid 28)
 * selected hardware GL; its exit (the revoke's stop under the presenter)
 * owed its attempt-marker END ("[3d] mesa attempt_end deferred ...
 * reason=accelerator_stop", line 2558), the desktop's restored mode wrote it
 * at its 2D activation ("owed why=activation", 2602) and left a cached
 * revalidation request no 3D client consumed. The second run's
 * wglCreateContext queried render3d at 3246, before that lease's 2D
 * activation (marker_write ... marker_clear, then mode_ready and the
 * admission at 3280-3282): the display worker's attach (client=false) saw the
 * desktop's stale request, skipped the mode_ready wait and answered -ENODEV,
 * a backend-less service, recorded as "target_unqualified". The production
 * owner in that exact order: the worker still answers at once (no wait, no
 * pin), but the read-only admission_pending says the answer is transient
 * until the lease's own activation is reported and the worker's refresh
 * admits the cached layout; a refused mode is no pending admission. */
static bool activating87;   /* fbdev's 2D activation of the current mode in progress */
bool fbdev_attempts_busy(void) { return activating87; }
static void glqual87(struct render3d_service *client)
{
    struct render3d_host host={.alloc=owner_alloc3,.free=owner_free3,.now_us=clock_engine3};
    const uint32_t lease1=fb3.generation;
    assert(!savage3d_owner_admission_pending(lease1));   /* admitted: game 1 on hardware */
    /* Game 1 exits: the revoke's stop closes its Mesa client under the
     * presenter; the END is owed, never written there. */
    stop_record3[0]=lost_record3[0]=attempt_end85[0]=0;
    unsigned attempts=shadow_attempts3;
    mesa_teardown3=true;
    assert(!stop_presenter85());
    mesa_teardown3=false;
    assert(!client->drm && !observed3->consumer && !observed3->lost && claimed3==released3);
    assert(shadow_attempts3==attempts && !strcmp(attempt_end85,"[3d] mesa attempt_end deferred agp=0 shadow=1 reason=accelerator_stop"));
    /* The desktop's mode returns (a new generation); its 2D activation writes
     * the owed END (attempt_retire, no presenter), then its record hook
     * reports the generation: a revalidation request nobody consumes. */
    fb3.generation++;
    const uint32_t desktop=fb3.generation;
    shadow_attempt_open85();
    assert(!savage3d_attempt_owed(&storage,false) && shadow_attempts3==attempts+1);
    assert(!strcmp(attempt_end85,"[3d] mesa attempt_end owed why=activation agp=0 agp_error=0 shadow=1 shadow_error=0"));
    shadow_attempt_ended85();
    savage3d_boot_diagnostic(&engine3,&fb3);
    assert(savage3d_owner_admission_pending(desktop));
    /* Game 2's lease: a new generation, its 2D activation queued (fbdev's
     * mode change end), not reported yet. Nothing in progress and no
     * request of its own would be no pending admission. */
    fb3.generation++;
    const uint32_t lease2=fb3.generation;
    assert(!savage3d_owner_admission_pending(lease2));
    activating87=true;
    assert(!savage3d_owner_admission_pending(desktop) && savage3d_owner_admission_pending(lease2));
    /* wglCreateContext's QUERY reaches the display worker: its attach answers
     * at once (no mode_ready wait on the worker, no pin), as on the trial. */
    uint64_t before=now3;
    assert(savage3d_owner_attach(client,&host,lease2)==-ENODEV);
    assert(now3==before && !prepared3 && !engine3.render3d_qualified && !observed3->consumer);
    assert(savage3d_owner_admission_pending(lease2));   /* transient: the QUERY answers EBUSY */
    /* The lease's 2D activation reports; the worker's refresh admits the
     * cached functional layout (no raster probe, no marker I/O). */
    unsigned io=step, packets=packets3, minimum=minimum_total3;
    activating87=false;   /* marker clear done; the record hook reports */
    savage3d_boot_diagnostic(&engine3,&fb3);
    assert(savage3d_owner_admission_pending(lease2));
    assert(!savage3d_owner_attach(client,&host,lease2));
    assert(now3==before && !prepared3 && engine3.render3d_qualified && observed3->qualified && observed3->consumer==client);
    assert(step==io && packets3==packets && minimum_total3==minimum);
    assert(!savage3d_owner_admission_pending(lease2) && !savage3d_owner_prepare(lease2));
    /* A mode whose 2D activation was refused is no pending admission (the
     * QUERY answers unqualified at once), and a lost device is none either. */
    assert(!render3d_close(client) && !savage3d_owner_stop(&engine3));
    fb3.generation++; activating87=true;
    refused72=true;
    assert(!savage3d_owner_admission_pending(fb3.generation));
    refused72=false;
    assert(savage3d_owner_admission_pending(fb3.generation));
    activating87=false;
    savage3d_boot_diagnostic(&engine3,&fb3);
    assert(!savage3d_owner_attach(client,&host,fb3.generation) && !savage3d_owner_admission_pending(fb3.generation));
    finished85=true;
}
/* fx-q3scanout (variant 92; owner decision 2026-12-04): the client of an
 * exclusive full-screen lease at the display mode through drm_dispatch_lease,
 * the production savage_mesa_drm_driver, the pinned verifier and upstream's
 * savage_dispatch_swap/clear/draw, present_overlap=1 (the trial machine's
 * setting). Old code: every frame was two full-screen engine copies, Mesa's
 * SAVAGE_CMD_SWAP into the private front plane and the kernel's copy of that
 * plane to the scanout. Now the swap's destination is the scanout and the
 * presentation copies nothing; a window drawable's client, a client whose 3D
 * engine draws into its front buffer and a scanout that changed under the
 * client keep the private plane and both copies. */
struct copies92 { unsigned scanout,front,captures; uint32_t source,dest_bd,source_bd; };
static struct copies92 count92(unsigned from,const struct ciuki_drm_info *info)
{
    struct copies92 c={0};
    for (unsigned i=from;i+8<logged92;i++) {
        if (log92[i]!=0x960400e2u || log92[i+5]!=0x4bcc0900u) continue;
        if (!log92[i+1]) { c.scanout++; c.source=log92[i+3]; c.dest_bd=log92[i+2]; c.source_bd=log92[i+4]; }
        else if (log92[i+1]==info->front && !log92[i+3]) { c.captures++; c.dest_bd=log92[i+2]; c.source_bd=log92[i+4]; }
        else { assert(log92[i+1]==info->front && log92[i+3]==info->back); c.front++; }
    }
    return c;
}
static int control92(struct render3d_service *client,const struct ciuki_w32_render3d_args *open,const struct fb_device *fb,
    const void *commands,unsigned command_bytes,const void *vertices,unsigned vertex_bytes,unsigned stride)
{
    static unsigned char buffer[1024];
    struct ciuki_drm_cmdbuf h={.command_bytes=command_bytes,.vertex_bytes=vertex_bytes,.vertex_stride=stride,.box_count=1};
    const uint16_t box[4]={0,0,(uint16_t)open->width,(uint16_t)open->height};
    unsigned total=sizeof(h)+command_bytes+vertex_bytes+sizeof(box);
    assert(total<=sizeof(buffer));
    memcpy(buffer,&h,sizeof(h)); memcpy(buffer+sizeof(h),commands,command_bytes);
    if (vertex_bytes) memcpy(buffer+sizeof(h)+command_bytes,vertices,vertex_bytes);
    memcpy(buffer+sizeof(h)+command_bytes+vertex_bytes,box,sizeof(box));
    struct ciuki_w32_render3d_args ctl=*open; ctl.kind=CIUKI_DRM_CONTROL; ctl.resource=1 /* DRM_SAVAGE_BCI_CMDBUF */;
    ctl.format=0; ctl.bytes=total;
    return drm_dispatch(client,7,&ctl,buffer,total,fb,true);
}
/* One frame as Mesa 7.11.2 savageSwapBuffers and the WGL front end send it:
 * SAVAGE_CMD_SWAP with the drawable's clip rectangle, then PRESENT. */
static int frame92(struct render3d_service *client,const struct ciuki_w32_render3d_args *open,const struct fb_device *fb)
{
    static const unsigned char swap[8]={6 /* SAVAGE_CMD_SWAP */};
    int e=control92(client,open,fb,swap,sizeof(swap),0,0,0);
    if (e) return e;
    struct ciuki_w32_render3d_args p=*open; p.kind=CIUKI_DRM_PRESENT; p.bytes=0; p.format=0; p.resource=0;
    return drm_dispatch(client,7,&p,0,0,fb,true);
}
static void open92(struct render3d_service *client,struct ciuki_w32_render3d_args *a,struct ciuki_drm_info *info,
                   const struct fb_device *fb,bool lease)
{
    const unsigned zbits=fb->bpp==16 ? 16 : 24;
    *a=(struct ciuki_w32_render3d_args){.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_OPEN,.token=11,
        .generation=fb->generation,.width=fb->width,.height=fb->height,.format=fb->bpp,.levels=zbits,.bytes=sizeof(*info)};
    mesa_client3=true; scanout92_line[0][0]=0;
    int e=lease ? drm_dispatch_lease(client,7,a,info,sizeof(*info),fb) : drm_dispatch(client,7,a,info,sizeof(*info),fb,true);
    if (e) fprintf(stderr,"variant 92 %ux%ux%u: Mesa open=%d\n",fb->width,fb->height,fb->bpp,e);
    assert(!e && client->drm);
    char want[64]; snprintf(want,sizeof(want),"state=open admitted=%u route=%u ",lease ? 1u : 0u,lease ? 1u : 0u);
    assert(strstr(scanout92_line[0],want));
    struct ciuki_w32_render3d_args init=*a; init.kind=CIUKI_DRM_CONTROL; init.resource=0 /* DRM_SAVAGE_BCI_INIT */;
    init.format=1 /* SAVAGE_INIT_BCI */; init.bytes=0;
    assert(!drm_dispatch(client,7,&init,0,0,fb,true));
}
static void close92(struct render3d_service *client)
{
    mesa_teardown3=true; assert(!drm_close_service(client) && !client->drm); mesa_teardown3=false;
}
static void scanout92(struct render3d_service *client)
{
    const unsigned cpp=fb3.bpp/8;
    struct fb_device shown=fb3;
    shown.red_size=cpp==2 ? 5 : 8; shown.green_size=cpp==2 ? 6 : 8; shown.blue_size=cpp==2 ? 5 : 8;
    shown.red_pos=cpp==2 ? 11 : 16; shown.green_pos=cpp==2 ? 5 : 8; shown.blue_pos=0;
    shown.mapped=malloc(shown.size); assert(shown.mapped);
    for (uint32_t i=0;i<shown.size;i++) shown.mapped[i]=(uint8_t)(i*131u+(i>>9)+7u);
    const struct fb_device *engine_fb=engine3.fb; engine3.fb=&shown;
    struct ciuki_drm_info info; struct ciuki_w32_render3d_args a;
    const uint32_t tiled=0x11000000u|((uint32_t)shown.bpp<<16)|(((shown.width*cpp+127u)&~127u)/cpp);
    const uint32_t linear=0x10000000u|((uint32_t)shown.bpp<<16)|(shown.pitch/cpp);
    struct copies92 c;
    unsigned mark;

    /* A window drawable's client (not the present lease's OPEN): the two
     * copies of before, swap into the private front and its presentation. */
    const unsigned told_before=written92;
    open92(client,&a,&info,&shown,false);
    for (unsigned f=0;f<3;f++) {
        mark=logged92=0;
        assert(!frame92(client,&a,&shown));
        c=count92(mark,&info);
        assert(c.front==1 && c.scanout==1 && !c.captures && c.source==info.front && c.dest_bd==linear && c.source_bd==tiled);
    }
    assert(written92==told_before);
    close92(client);
    assert(strstr(scanout92_line[3],"state=close admitted=0 active=0 enters=0 frames=0 swaps=0 ") && strstr(scanout92_line[3]," left=none"));

    /* The lease's client: from its first swap of the whole drawable the
     * swap's destination is the scanout (upstream's EXA copy words with the
     * presentation copy's destination: offset 0, the linear descriptor; the
     * back plane as source) and the presentation copies nothing. One
     * full-screen engine copy a frame. */
    open92(client,&a,&info,&shown,true);
    const uint64_t scanouts=observed3->scanouts;
    for (unsigned f=0;f<4;f++) {
        mark=logged92=0;
        unsigned told=written92;
        assert(!frame92(client,&a,&shown));
        c=count92(mark,&info);
        if (c.front || c.scanout!=1)
            fprintf(stderr,"variant 92 %ux%ux%u frame %u: %u swap(s) into the private front, %u copies to the scanout (want 0 and 1)\n",
                shown.width,shown.height,shown.bpp,f,c.front,c.scanout);
        assert(!c.front && c.scanout==1 && !c.captures && c.source==info.back && c.dest_bd==linear && c.source_bd==tiled);
        /* The batch is the engine's visible one and the presentation ticket;
         * the lease's pointer was told inside the claim that queued it. */
        assert(engine3.drm_visible==observed3->present_ticket && observed3->present_ticket && written92==told+1);
    }
    assert(observed3->scanouts==scanouts+4 && observed3->publishes>=4 && observed3->scanout_swaps>=4);
    assert(strstr(scanout92_line[1],"state=enter ") && strstr(scanout92_line[1]," frame=1"));
    printf("COPIES fx-q3scanout %ux%ux%u: lease client 1 full-screen engine copy a frame (before: 2); window client 2\n",
        shown.width,shown.height,shown.bpp);

    /* The front buffer is the scanout for the CPU too: READ returns the
     * screen's linear rows, UPLOAD writes them (the engine drained first). */
    {
        const uint32_t row=info.width*cpp, at=row*3u+8u*cpp, n=row+16u*cpp;   /* across a row boundary */
        uint8_t *got=malloc(n),*put=malloc(n); assert(got && put);
        struct ciuki_w32_render3d_args io=a; io.kind=CIUKI_DRM_READ; io.format=CIUKI_DRM_FRONT; io.resource=at; io.bytes=n;
        assert(!drm_dispatch(client,7,&io,got,n,&shown,true));
        for (uint32_t i=0;i<n;i++) {
            uint32_t pos=at+i;
            assert(got[i]==shown.mapped[(size_t)(pos/row)*shown.pitch+pos%row]);
        }
        for (uint32_t i=0;i<n;i++) put[i]=(uint8_t)(0xc0u+i);
        unsigned told=written92;
        io.kind=CIUKI_DRM_UPLOAD;
        assert(!drm_dispatch(client,7,&io,put,n,&shown,true) && written92==told+1);
        for (uint32_t i=0;i<n;i++) {
            uint32_t pos=at+i;
            assert(shown.mapped[(size_t)(pos/row)*shown.pitch+pos%row]==put[i]);
        }
        io.resource=row*info.height-4u*cpp; io.bytes=8u*cpp;   /* past the plane: refused, nothing written */
        assert(drm_dispatch(client,7,&io,put,io.bytes,&shown,true)==-EINVAL);
        free(got); free(put);
    }
    /* A front clear is upstream's fill of front_offset/front_bd: the scanout. */
    {
        unsigned char clear[16]={5 /* SAVAGE_CMD_CLEAR */};
        const uint32_t words[3]={1 /* SAVAGE_FRONT */,UINT32_MAX,0x00001234u};
        memcpy(clear+4,words,sizeof(words));
        mark=logged92=0;
        assert(!control92(client,&a,&shown,clear,sizeof(clear),0,0,0));
        bool found=false;
        for (unsigned i=mark;i+5<logged92;i++)
            if (!log92[i+1] && log92[i+2]==linear && log92[i+3]==0x1234u &&
                log92[i+5]==((info.height<<16)|info.width)) found=true;
        assert(found);
        for (unsigned i=mark;i+2<logged92;i++) assert(!(log92[i+1]==info.front && log92[i+2]==tiled && log92[i+3]==0x1234u));
    }
    /* PRESENT_PLANE: the front plane is on the screen already (no copy);
     * the back plane is copied as before. */
    {
        struct ciuki_w32_render3d_args p=a; p.kind=CIUKI_DRM_PRESENT_PLANE; p.bytes=0; p.format=0; p.resource=CIUKI_DRM_FRONT;
        mark=logged92=0;
        assert(!drm_dispatch(client,7,&p,0,0,&shown,true));
        c=count92(mark,&info); assert(!c.scanout && !c.front && !c.captures);
        p.resource=CIUKI_DRM_BACK; mark=logged92=0;
        assert(!drm_dispatch(client,7,&p,0,0,&shown,true));
        c=count92(mark,&info); assert(c.scanout==1 && c.source==info.back && !c.front);
    }
    /* The scanout changes under the client (a mode set: another display
     * generation): no word reaches it any more. The swap goes to the private
     * plane, the presentation is refused as before, and the client keeps the
     * private plane when the display is its own again. */
    {
        struct fb_device moved=shown; moved.generation++;
        engine3.fb=&moved;
        mark=logged92=0; scanout92_line[2][0]=0;
        static const unsigned char swap[8]={6};
        assert(!control92(client,&a,&moved,swap,sizeof(swap),0,0,0));
        c=count92(mark,&info); assert(c.front==1 && !c.scanout && !c.captures);
        assert(strstr(scanout92_line[2],"state=leave reason=scanout_changed "));
        struct ciuki_w32_render3d_args p=a; p.kind=CIUKI_DRM_PRESENT; p.bytes=0; p.format=0; p.resource=0;
        mark=logged92=0;
        assert(drm_dispatch(client,7,&p,0,0,&moved,true)==-EOPNOTSUPP && !logged92);
        engine3.fb=&shown;
        mark=logged92=0;
        assert(!frame92(client,&a,&shown));
        c=count92(mark,&info); assert(c.front==1 && c.scanout==1 && c.source==info.front);
    }
    /* fx-hlstep: the command buffer the trial machine refused (boot 131):
     * its first command the whole Savage4 state with the unit enabled and
     * texAddr0 = ffffffff. Refused as Linux refuses it, no word on the
     * engine, and the owner names the check, the command and the buffer. */
    {
        unsigned char state[8+28*4]={0 /* SAVAGE_CMD_STATE */,1 /* global */};
        state[2]=28; state[4]=0x1e;
        uint32_t regs[28]={0};
        regs[0x27-0x1e]=0x02000000u|9u|(9u<<4)|(3u<<8);
        regs[0x22-0x1e]=0xffffffffu;
        memcpy(state+8,regs,sizeof(regs));
        unsigned named=refusals93;
        mark=logged92=0;
        assert(control92(client,&a,&shown,state,sizeof(state),0,0,0)==-EINVAL && !logged92);
        assert(refusals93==named+1);
        assert(strstr(refusal_line93[0]," command=1 error=-22 site=savage_verify_texaddr line="));
        assert(strstr(refusal_line93[0]," words=0 text=\"bad texAddr0 ffffffff (reserved bits)\""));
        assert(strstr(refusal_line93[1]," at=0 header=001c0100:0000001e cmd=0 prim=1 skip=001c count=30 start=0 size=15 vb_size=0 vb_stride=0 nbox=1 prefix=0"));
        /* The client goes on, as on Linux. */
        mark=logged92=0;
        assert(!frame92(client,&a,&shown));
        c=count92(mark,&info); assert(c.front==1 && c.scanout==1 && c.source==info.front);
    }
    close92(client);
    assert(strstr(scanout92_line[3],"state=close admitted=1 active=0 enters=1 frames=5 ") && strstr(scanout92_line[3]," left=scanout_changed"));

    /* The lease lost and taken again (Alt-Tab: the client closed, a new one
     * opened): the new client's first whole swap enters again. Then its 3D
     * engine draws into the front buffer: the scanout's pixels are copied
     * into the private front plane (destination the tiled plane, source the
     * linear scanout) behind the swap already emitted and before the draw,
     * and the client keeps the private plane and both copies. */
    open92(client,&a,&info,&shown,true);
    mark=logged92=0;
    assert(!frame92(client,&a,&shown));
    c=count92(mark,&info); assert(!c.front && c.scanout==1 && c.source==info.back);
    {
        const unsigned ctiles=(info.width+(cpp==2 ? 63u : 31u))/(cpp==2 ? 64u : 32u);
        const unsigned ztiles=(info.width+(info.depth_bits==16 ? 63u : 31u))/(info.depth_bits==16 ? 64u : 32u);
        const uint32_t dest=((info.front>>11)<<8)|ctiles|(cpp==4 ? 0x80000000u : 0)|0x80u;
        const uint32_t zoff=(info.depth>>11)|(ztiles<<25)|(info.depth_bits==24 ? 0x80000000u : 0);
        /* SWAP (to the scanout, still in the faked DMA when the draw is
         * verified), STATE ZBUFOFF/DESTCTRL (0x33, 0x34), VB_PRIM of one
         * triangle: 10-dword vertices, no skip. */
        unsigned char cmd[32]={0};
        cmd[0]=6;
        cmd[8]=0 /* SAVAGE_CMD_STATE */; cmd[10]=2; cmd[12]=0x33;
        const uint32_t regs[2]={zoff,dest}; memcpy(cmd+16,regs,sizeof(regs));
        cmd[24]=2 /* SAVAGE_CMD_VB_PRIM */; cmd[25]=0 /* TRILIST */; cmd[28]=3;
        float v[30]={0}; v[0]=10; v[1]=10; v[10]=100; v[11]=10; v[20]=10; v[21]=100;
        mark=logged92=0; scanout92_line[2][0]=0;
        const uint64_t captures=observed3->front_captures;
        int e=control92(client,&a,&shown,cmd,sizeof(cmd),v,sizeof(v),10);
        if (e) fprintf(stderr,"variant 92 front draw control=%d\n",e);
        assert(!e);
        c=count92(mark,&info);
        assert(c.scanout==1 && c.captures==1 && !c.front && c.dest_bd==tiled && c.source_bd==linear);
        assert(observed3->front_captures==captures+1 && strstr(scanout92_line[2],"state=leave reason=front_draw "));
        /* The order in the ring: the swap, the capture, then the draw. */
        unsigned swap_at=UINT32_MAX,capture_at=UINT32_MAX;
        for (unsigned i=mark;i+8<logged92;i++) if (log92[i]==0x960400e2u && log92[i+5]==0x4bcc0900u) {
            if (!log92[i+1]) swap_at=i; else capture_at=i;
        }
        assert(swap_at!=UINT32_MAX && capture_at!=UINT32_MAX && capture_at>swap_at && logged92>capture_at+9);
    }
    /* One front draw (a loading icon) does not cost the second copy for the
     * rest of the session: after 120 whole swaps without a 3D draw into the
     * front buffer the client enters again. A front draw meanwhile (into the
     * private plane: no capture) starts the count again. */
    for (unsigned f=0;f<60;f++) {
        mark=logged92=0;
        assert(!frame92(client,&a,&shown));
        c=count92(mark,&info); assert(c.front==1 && c.scanout==1 && c.source==info.front && !c.captures);
    }
    {
        const unsigned ctiles=(info.width+(cpp==2 ? 63u : 31u))/(cpp==2 ? 64u : 32u);
        const unsigned ztiles=(info.width+(info.depth_bits==16 ? 63u : 31u))/(info.depth_bits==16 ? 64u : 32u);
        const uint32_t regs[2]={(info.depth>>11)|(ztiles<<25)|(info.depth_bits==24 ? 0x80000000u : 0),
            ((info.front>>11)<<8)|ctiles|(cpp==4 ? 0x80000000u : 0)|0x80u};
        unsigned char cmd[24]={0};
        cmd[2]=2; cmd[4]=0x33; memcpy(cmd+8,regs,sizeof(regs));
        cmd[16]=2; cmd[20]=3;
        float v[30]={0}; v[0]=10; v[1]=10; v[10]=100; v[11]=10; v[20]=10; v[21]=100;
        mark=logged92=0;
        const uint64_t captures=observed3->front_captures;
        assert(!control92(client,&a,&shown,cmd,sizeof(cmd),v,sizeof(v),10));
        c=count92(mark,&info); assert(!c.captures && !c.scanout && !c.front && observed3->front_captures==captures);
    }
    for (unsigned f=0;f<119;f++) {
        mark=logged92=0;
        assert(!frame92(client,&a,&shown));
        c=count92(mark,&info); assert(c.front==1 && c.scanout==1 && c.source==info.front && !c.captures);
    }
    scanout92_line[1][0]=0;
    for (unsigned f=0;f<3;f++) {
        mark=logged92=0;
        assert(!frame92(client,&a,&shown));
        c=count92(mark,&info); assert(!c.front && c.scanout==1 && c.source==info.back && !c.captures);
    }
    assert(strstr(scanout92_line[1],"state=enter enters=2 "));
    close92(client);
    assert(strstr(scanout92_line[3],"state=close admitted=1 active=1 enters=2 frames=4 ") && strstr(scanout92_line[3]," left=front_draw"));
    assert(!observed3->lost && !engine3.quarantined);
    engine3.fb=engine_fb; free(shown.mapped); mesa_client3=false;
    printf("fx-q3scanout mode %ux%ux%u: front buffer = scanout for the lease client (swap -> screen, PRESENT without a copy), CPU front access, front clear, PRESENT_PLANE, scanout change, lease regain, 3D front draw capture, re-entry after 120 clean swaps PASS\n",
        fb3.width,fb3.height,fb3.bpp);
}
/* fx-hllight Part 2 (variant 100; review r1 finding 1 and section 6 step 8):
 * the production owner integration through drm_dispatch, the pinned verifier
 * and the production staging, at every mode of variant 73. The engine's
 * events are held: a ticket is passed only by a wait, a finish (the owner's
 * barriers) or the case itself (pass100), and only then do the copies of
 * those batches execute (run100). Each case fails with its fix reverted:
 * the copies' page aging (mesa_stage_emitted), lazy_clean, the prefix in
 * front of the next control, the flush before a READ, the overlap rule and
 * its flush, the hold expiry and the close flush. */
static struct ciuki_drm_info info100;
static struct savage_stage geom100;   /* the ring's geometry, for savage_stage_words */
static uint8_t *tex100(uint32_t at) { return heap_host3+(info100.texture+at-heap_first100); }
static bool live100(uint32_t pid,uint32_t token,uint32_t generation) { (void)pid;(void)token;(void)generation; return true; }
static void pass100(uint64_t ticket) { assert(ticket<=engine3.drm_tail); engine3.drm_done=ticket; run100(ticket); }
static void open100(struct render3d_service *client,struct ciuki_w32_render3d_args *a,uint32_t token,bool report)
{
    const bool desktop=token==CIUKI_DRM_DESKTOP_TOKEN;
    *a=(struct ciuki_w32_render3d_args){.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_OPEN,.token=token,
        .generation=fb3.generation,.width=fb3.width,.height=fb3.height,.format=fb3.bpp,
        .levels=desktop ? 16u : fb3.bpp==16 ? 16u : 24u,.bytes=sizeof(info100)};
    mesa_client3=true; logged92=0; executed100=0; mesa_heaps74[0]=0; stage100[0][0]=stage100[1][0]=0;
    int e=drm_dispatch(client,7,a,&info100,sizeof(info100),&fb3,true);
    if (e) fprintf(stderr,"variant 100 %ux%ux%u token=%u: Mesa open=%d\n",fb3.width,fb3.height,fb3.bpp,token,e);
    assert(!e && client->drm && heap_host3);
    heap_first100=info100.heap_first; ran100=engine3.drm_tail;
    uint32_t rest=(info100.heap_first+info100.heap_bytes-4096u-info100.texture)&~4095u;
    uint32_t ring=desktop ? 0 : savage_stage_size(rest,SAVAGE3D_TEXTURE_MIN);
    char want[48]; snprintf(want,sizeof(want)," stage_bytes=%u",ring); assert(strstr(mesa_heaps74,want));
    if (desktop) { assert(info100.texture_bytes==rest); ring100=ring_bytes100=0; return; }
    assert(ring && info100.texture_bytes==rest-ring-4096u);
    ring100=info100.texture+info100.texture_bytes+4096u; ring_bytes100=ring;
    /* Review r1 finding 7 / decision 1 (ring accepted): Mesa's card heap
     * against the owner encoder's texture budget at this mode
     * (fx-savage16, variant 73), recorded in docs/validation/fx-hllight.md. */
    if (report) printf("HLLIGHT_BUDGET mode=%ux%ux%u mesa_card_heap=%u ring=%u encoder_budget=%u below=%s by=%lld\n",fb3.width,fb3.height,fb3.bpp,
           info100.texture_bytes,ring,observed3->texture_bytes,info100.texture_bytes<observed3->texture_bytes ? "yes" : "no",
           (long long)observed3->texture_bytes-(long long)info100.texture_bytes);
    savage_stage_init(&geom100,ring100,ring);
    struct ciuki_w32_render3d_args init=*a; init.kind=CIUKI_DRM_CONTROL; init.resource=0 /* DRM_SAVAGE_BCI_INIT */;
    init.format=1 /* SAVAGE_INIT_BCI */; init.bytes=0;
    assert(!drm_dispatch(client,7,&init,0,0,&fb3,true));
}
/* A verified control that samples the 64x64 texture at `at` of the card
 * heap (texture unit 0; the footprint's pages take its ticket) with one
 * triangle into the back buffer: the Savage4-set STATE (0x1e-0x39) and a
 * VB_PRIM of 10-dword vertices (mesa_texture_age.inc's registers). */
static int reader100(struct render3d_service *client,const struct ciuki_w32_render3d_args *a,uint32_t at)
{
    const struct ciuki_drm_info *i=&info100;
    const unsigned cpp=i->color_bits/8u;
    const unsigned ctiles=(i->width+(cpp==2 ? 63u : 31u))/(cpp==2 ? 64u : 32u);
    const unsigned ztiles=(i->width+(i->depth_bits==16 ? 63u : 31u))/(i->depth_bits==16 ? 64u : 32u);
    unsigned char cmd[8+28*4+8]={0};
    cmd[0]=0 /* SAVAGE_CMD_STATE */; cmd[1]=1 /* global */; cmd[2]=28; cmd[4]=0x1e;
    uint32_t r[28]={0};
    r[0x20-0x1e]=4u|(2u<<12); r[0x21-0x1e]=4u|(2u<<12);
    r[0x22-0x1e]=(i->texture+at)|2u; r[0x23-0x1e]=(i->texture+at)|2u;
    r[0x27-0x1e]=6u|(6u<<4)|(3u<<8)|(1u<<25);
    r[0x33-0x1e]=(i->depth>>11)|(ztiles<<25)|(i->depth_bits==24 ? 0x80000000u : 0);
    r[0x34-0x1e]=((i->back>>11)<<8)|ctiles|(cpp==4 ? 0x80000000u : 0);
    memcpy(cmd+8,r,sizeof(r));
    cmd[8+sizeof(r)]=2 /* SAVAGE_CMD_VB_PRIM */; cmd[8+sizeof(r)+1]=0 /* TRILIST */; cmd[8+sizeof(r)+4]=3;
    float v[30]={0}; v[0]=10; v[1]=10; v[10]=100; v[11]=10; v[20]=10; v[21]=100;
    return control92(client,a,&fb3,cmd,sizeof(cmd),v,sizeof(v),10);
}
static int transfer100(struct render3d_service *client,const struct ciuki_w32_render3d_args *a,uint32_t kind,uint32_t plane,
                       uint32_t at,const void *data,uint32_t bytes)
{
    struct ciuki_w32_render3d_args t=*a; t.kind=kind; t.format=plane; t.resource=at; t.bytes=bytes;
    return drm_dispatch(client,7,&t,(void *)data,bytes,&fb3,true);
}
static int upload100(struct render3d_service *client,const struct ciuki_w32_render3d_args *a,uint32_t at,const void *data,uint32_t bytes)
{ return transfer100(client,a,CIUKI_DRM_UPLOAD,CIUKI_DRM_TEXTURE,at,data,bytes); }
/* The staged words at log92[at]: the head (wait, planemask) when `head`,
 * then one copy of [dst, dst + bytes) of the texture heap from the ring,
 * exactly as savage_stage_words writes it. Returns the words checked. */
static unsigned staged100(unsigned at,bool head,uint32_t dst,uint32_t bytes)
{
    unsigned k=at;
    if (head) { assert(log92[k]==SAVAGE_STAGE_WAIT && log92[k+1]==0x960100d7u && log92[k+2]==UINT32_MAX); k+=3; }
    uint32_t w[SAVAGE_STAGE_WORDS];
    unsigned n=savage_stage_words(w,&geom100,info100.texture,info100.texture_bytes,info100.color_bits,log92[k+3],info100.texture+dst,bytes);
    assert(n>SAVAGE_STAGE_HEAD && k+n-SAVAGE_STAGE_HEAD<=logged92);
    assert(!memcmp(log92+k,w+SAVAGE_STAGE_HEAD,(n-SAVAGE_STAGE_HEAD)*4u));
    return k+n-SAVAGE_STAGE_HEAD-at;
}
static unsigned u100(const char *line,const char *key)
{
    const char *p=strstr(line,key); assert(p); return (unsigned)strtoul(p+strlen(key),NULL,10);
}
/* Part 3: upload number n's bytes, distinct in every dword for every n. */
static void fill100(uint8_t *p,unsigned n,unsigned bytes)
{
    for (unsigned j=0;j<bytes/4u;j++) { uint32_t v=(n+1u)*0x01000193u^j*0x9e3779b9u; memcpy(p+4u*j,&v,4); }
}
/* fx-hllight Part 3 (review r2): a fresh client (the records of cases 1-10
 * above stay theirs). 11: the owner's 6c flush and retry, and the ticket it
 * re-reads afterwards; 12: the presentation's flush (6d); 13: the drop for a
 * quarantined or lost engine (6g). Each fails with its fix reverted: the flush and
 * retry in mesa_stage_upload (M6c, 11a), the re-read in mesa_transfer after
 * a staging attempt that did not store (11b), the flush in
 * mesa_present_source (M6d, 12), the lost/quarantined drop in
 * mesa_stage_flush (M6g, 13). */
static void hllight100_part3(struct render3d_service *client)
{
    static uint8_t up[4096],back[4096],kept[4096];
    struct ciuki_w32_render3d_args a;
    char want[160];
    open100(client,&a,11,false);
    const uint32_t T=0x2000;
    /* 11a (6c, the prefix cap). A reader of T in flight, then 17 uploads of
     * 2 KiB into T: the first 16 stage without a wait or a batch (the
     * prefix holds 16); the 17th finds the prefix full, sends the 16 as one
     * fenced batch (head and 16 copies, no closing wait), still without a
     * wait, and is stored behind them: pending. */
    assert(!reader100(client,&a,T));
    const uint64_t r=engine3.drm_tail,done=engine3.drm_done;
    assert(r>done);
    unsigned mark=logged92;
    for (unsigned n=0;n<16;n++) {
        fill100(up,n,2048);
        assert(!upload100(client,&a,T,up,2048));
        assert(engine3.drm_tail==r && engine3.drm_done==done && logged92==mark);
    }
    fill100(up,16,2048);
    assert(!upload100(client,&a,T,up,2048));
    assert(engine3.drm_done==done && engine3.drm_tail==r+1);
    unsigned k=mark+staged100(mark,true,T,2048);
    assert(log92[mark+6]==ring100);
    for (unsigned n=1;n<16;n++) { assert(log92[k+3]==ring100+n*2048u); k+=staged100(k,false,T,2048); }
    assert(logged92==k && batch_end100[(r+1)%4096].ticket==r+1 && batch_end100[(r+1)%4096].end==k);
    for (unsigned i=0;i<2048;i++) assert(heap_host3[ring100-heap_first100+16u*2048u+i]==up[i]);
    now3+=1000000; drm_reap(client,live100);
    assert(engine3.drm_done==done && engine3.drm_tail==r+1 && observed3->mesa_active);
    snprintf(want,sizeof(want),"[3d] driver-stage pid=7 staged=17 staged_bytes=34816 folded=0 flushed=16 ring_bytes=%u ring_live=17",ring_bytes100);
    assert(!strcmp(second100[1],want));
    assert(!strcmp(second100[2],"[3d] driver-stage-wait pid=7 stage_full=0 stage_skip=0 stage_unaligned=0"));
    assert(strstr(second100[0],"[3d] driver-upload pid=7 upload_waits=0 upload_tail_waits=0 upload_wait_us=0 "));
    /* 11b (6a after 6c, the ring full). Distinct 4 KiB uploads into T, each
     * staged behind the pending copy, until the ring has no room (the host
     * engine passes nothing on a poll): the owner sends the pending copies
     * as their own batch, its retry finds no room, and the upload waits.
     * The wait must reach that batch (it holds a copy into T), so the
     * direct store follows it and the last upload wins. */
    unsigned n=17,staged=0;
    for (;;) {
        assert(n<17u+1024u);
        const uint64_t before=engine3.drm_done;
        fill100(up,n++,4096);
        assert(!upload100(client,&a,T,up,4096));
        if (engine3.drm_done!=before) break;
        staged++;
    }
    assert(staged>=7 && engine3.drm_done==engine3.drm_tail);
    assert(!memcmp(tex100(T),up,4096));
    assert(!transfer100(client,&a,CIUKI_DRM_READ,CIUKI_DRM_TEXTURE,T,back,4096) && !memcmp(back,up,4096));
    assert(!memcmp(tex100(T),up,4096));
    memcpy(kept,up,4096);
    /* 12 (6d). A reader in flight, a staged upload, then the presentation:
     * the pending copy goes first as a fenced batch of its own (head and
     * copy, no closing wait), before any word of the presentation; once
     * that ticket passes, T holds the new bytes. */
    assert(!reader100(client,&a,T));
    const uint64_t r12=engine3.drm_tail;
    assert(r12>engine3.drm_done);
    fill100(up,n++,4096);
    assert(!upload100(client,&a,T,up,4096));
    assert(engine3.drm_tail==r12 && !memcmp(tex100(T),kept,4096));
    {
        /* The framebuffer as fbdev describes it to the presentation (as
         * mesa_planes76). */
        const unsigned cpp=fb3.bpp/8;
        struct fb_device shown=fb3;
        shown.red_size=cpp==2 ? 5 : 8; shown.green_size=cpp==2 ? 6 : 8; shown.blue_size=cpp==2 ? 5 : 8;
        shown.red_pos=cpp==2 ? 11 : 16; shown.green_pos=cpp==2 ? 5 : 8; shown.blue_pos=0;
        const struct fb_device *engine_fb=engine3.fb; engine3.fb=&shown;
        struct ciuki_w32_render3d_args p=a; p.kind=CIUKI_DRM_PRESENT; p.bytes=0; p.format=0; p.resource=0;
        mark=logged92;
        const int e=drm_dispatch(client,7,&p,0,0,&shown,true);
        engine3.fb=engine_fb;
        if (e) fprintf(stderr,"variant 100 %ux%ux%u PRESENT=%d\n",fb3.width,fb3.height,fb3.bpp,e);
        assert(!e);
    }
    k=mark+staged100(mark,true,T,4096);
    assert(engine3.drm_tail>=r12+1 && batch_end100[(r12+1)%4096].ticket==r12+1 && batch_end100[(r12+1)%4096].end==k);
    if (engine3.drm_done<r12+1) pass100(r12+1);
    assert(!memcmp(tex100(T),up,4096));
    memcpy(kept,up,4096);
    /* 13 (6g, a quarantined (a) or lost (b) engine). A staged upload; the
     * engine passes everything, then is quarantined or lost before the
     * claim's hold expires. A client request no longer reaches the owner
     * (drm.c dispatch refuses it while the backend is not
     * qualified, drm_backend_qualified: -EACCES, nothing queued). The display worker's poll at the
     * hold expiry sends the pending copy (step 6e) and finds the engine
     * gone: the copy is dropped, nothing queued, and the poll's error marks
     * the service faulted (drm_reap). With the engine and the service's
     * admission restored by the fixture, a READ finds the bytes of 12: the
     * dropped copy never ran (fails if the drop is removed: the READ then
     * sends and runs it). */
    for (unsigned lost=0;lost<2;lost++) {
        assert(!reader100(client,&a,T));
        assert(engine3.drm_tail>engine3.drm_done);
        fill100(up,n++,4096);
        assert(!upload100(client,&a,T,up,4096));
        engine3.drm_done=engine3.drm_tail; engine3.drm_count=0; engine3.event_pending=false; engine3.cpu_safe=true; run100(engine3.drm_tail);
        const uint64_t tail=engine3.drm_tail; mark=logged92;
        const bool admission=client->admission,quarantined=client->quarantined,faulted=client->faulted;
        assert(admission && !quarantined && !faulted);
        if (lost) observed3->lost=true; else engine3.quarantined=true;
        assert(transfer100(client,&a,CIUKI_DRM_READ,CIUKI_DRM_TEXTURE,T,back,4096)==-EACCES);
        assert(engine3.drm_tail==tail && logged92==mark);
        now3+=SAVAGE3D_MESA_HOLD_US+1000; drm_reap(client,live100);
        observed3->lost=false; engine3.quarantined=false;
        assert(engine3.drm_tail==tail && logged92==mark && observed3->mesa_active);
        assert(client->faulted && client->quarantined && !client->admission);
        client->admission=admission; client->quarantined=quarantined; client->faulted=faulted;
        assert(!transfer100(client,&a,CIUKI_DRM_READ,CIUKI_DRM_TEXTURE,T,back,4096) && !memcmp(back,kept,4096));
        assert(engine3.drm_tail==tail && logged92==mark && !memcmp(tex100(T),kept,4096));
    }
    /* Close: nothing pending. Copies stored: 17 (11a), the staged ones of
     * 11b, 12, 13a and 13b; one waited (11b's last, stage_full); folded none
     * (no control followed a staged copy), dropped two (13), flushed the
     * rest. */
    mark=logged92;
    mesa_teardown3=true; assert(!drm_close_service(client) && !client->drm); mesa_teardown3=false;
    assert(logged92==mark);
    snprintf(want,sizeof(want),"[3d] mesa stage state=close ring_bytes=%u staged=%u staged_bytes=%u full=1 skip=0 unaligned=0",
             ring_bytes100,17u+staged+3u,34816u+(staged+3u)*4096u);
    assert(!strcmp(stage100[0],want));
    snprintf(want,sizeof(want),"[3d] mesa stage-fold state=close folded=0 flushed=%u dropped=2 retired=",17u+staged+1u);
    assert(strstr(stage100[1],want)==stage100[1]);
    mesa_client3=false;
    printf("fx-hllight Part 3 mode %ux%ux%u: the prefix cap sends 16 copies without a wait, a full ring's fallback waits for "
           "the flushed copies (%u staged before it, the last upload wins), the presentation sends the pending copy first, "
           "a quarantined or lost engine drops it at the hold expiry PASS\n",fb3.width,fb3.height,fb3.bpp,staged);
}
static void hllight100(struct render3d_service *client)
{
    static uint8_t data[12][4096],back[4096];
    for (unsigned k=0;k<12;k++) for (unsigned i=0;i<4096;i++) data[k][i]=(uint8_t)(k*37u+i*13u+1u);
    struct ciuki_w32_render3d_args a;
    open100(client,&a,11,true);
    const uint32_t T=0x2000,T2=0x10000;   /* reader footprints: pages 2-7, 16-21 */
    /* 1 (finding 1 case 1). A reader in flight; a 4 KiB upload into it:
     * no wait, nothing queued, the old texels stay, the new bytes in the
     * ring. The per-second record counts it. */
    assert(!reader100(client,&a,T));
    uint64_t r=engine3.drm_tail,done=engine3.drm_done;
    assert(r>done && observed3->mesa_active && observed3->mesa_parked);
    unsigned mark=logged92;
    assert(!upload100(client,&a,T,data[0],4096));
    assert(engine3.drm_tail==r && engine3.drm_done==done && logged92==mark);
    for (unsigned i=0;i<4096;i++) assert(tex100(T)[i]==0 && heap_host3[ring100-heap_first100+i]==data[0][i]);
    now3+=1000000; drm_reap(client,live100);
    assert(engine3.drm_done==done && observed3->mesa_active);
    char want[160]; snprintf(want,sizeof(want),"[3d] driver-stage pid=7 staged=1 staged_bytes=4096 folded=0 flushed=0 ring_bytes=%u ring_live=1",ring_bytes100);
    assert(!strcmp(second100[1],want));
    assert(!strcmp(second100[2],"[3d] driver-stage-wait pid=7 stage_full=0 stage_skip=0 stage_unaligned=0"));
    assert(strstr(second100[0],"[3d] driver-upload pid=7 upload_waits=0 upload_tail_waits=0 upload_wait_us=0 "));
    /* Step 8: the next control's words start with the copy (wait,
     * planemask, the EXA copy from the ring's start, wait), in its batch. */
    mark=logged92;
    assert(!reader100(client,&a,T2));
    unsigned k=mark+staged100(mark,true,T,4096);
    assert(log92[mark+6]==ring100 && log92[k]==SAVAGE_STAGE_WAIT && batch_end100[(r+1)%4096].end>k+1);
    assert(tex100(T)[0]==0);   /* until the engine passes it */
    assert(!transfer100(client,&a,CIUKI_DRM_READ,CIUKI_DRM_TEXTURE,T,back,4096) && !memcmp(back,data[0],4096));
    assert(!memcmp(tex100(T),data[0],4096));
    /* 2 (finding 1 case 2). The reader passed, the copy carried by a later
     * control not: an upload into the same page is staged behind that copy,
     * never stored under it (fails without mesa_drm_texture_written). */
    assert(!reader100(client,&a,T)); r=engine3.drm_tail;
    assert(!upload100(client,&a,T,data[1],4096));
    assert(!reader100(client,&a,T2));
    pass100(r);
    assert(engine3.drm_done==r && engine3.drm_tail>r);
    assert(!upload100(client,&a,T,data[2],4096));
    assert(engine3.drm_done==r && !memcmp(tex100(T),data[0],4096));
    assert(!reader100(client,&a,T2));
    assert(!transfer100(client,&a,CIUKI_DRM_READ,CIUKI_DRM_TEXTURE,T,back,4096) && !memcmp(back,data[2],4096));
    /* 3 (finding 1 case 3). An upload over a page re-marked stale by a
     * failed upload (1) and a page with a reader in flight (2): the reader-
     * ticket wait, then the stale page's other bytes zeroed (fails without
     * lazy_clean). */
    assert(!upload100(client,&a,0x1000,data[3],4096) && !memcmp(tex100(0x1000),data[3],4096));
    uint32_t live=regs30[0x48c40/4]; regs30[0x48c40/4]=UINT32_MAX;
    assert(upload100(client,&a,0x1000,data[4],4096)==-EIO);
    regs30[0x48c40/4]=live;
    assert(!reader100(client,&a,T)); r=engine3.drm_tail;
    assert(r>engine3.drm_done);
    assert(!upload100(client,&a,0x1800,data[5],4096));
    assert(engine3.drm_done==r && !memcmp(tex100(0x1800),data[5],4096));
    for (unsigned i=0x1000;i<0x1800;i++) assert(!tex100(0)[i]);
    /* 4 (finding 1 case 4). Liveness lost at the staged store: -EIO, no
     * wait, nothing staged or queued. */
    assert(!reader100(client,&a,T)); r=engine3.drm_tail; done=engine3.drm_done; mark=logged92;
    regs30[0x48c40/4]=UINT32_MAX;
    assert(upload100(client,&a,T,data[6],4096)==-EIO);
    regs30[0x48c40/4]=live;
    assert(engine3.drm_tail==r && engine3.drm_done==done && logged92==mark);
    /* 5 (step 8, overlapping direct upload). The reader passed, its page's
     * copy still pending: an upload the copy cannot take (unaligned) sends
     * the copy first as its own batch, waits for it, then stores. */
    assert(!upload100(client,&a,T,data[7],4096));
    pass100(r); mark=logged92;
    assert(!upload100(client,&a,T+4,data[8],4));
    k=mark+staged100(mark,true,T,4096);
    assert(logged92==k && batch_end100[engine3.drm_tail%4096].end==k && engine3.drm_done==engine3.drm_tail);
    assert(!memcmp(tex100(T),data[7],4) && !memcmp(tex100(T+4),data[8],4) && !memcmp(tex100(T+8),data[7]+8,4096-8));
    /* An overlapping upload the copy takes goes behind the pending one. */
    assert(!reader100(client,&a,T)); r=engine3.drm_tail;
    assert(!upload100(client,&a,T,data[9],4096));
    pass100(r);
    assert(!upload100(client,&a,T,data[10],4096));
    assert(!memcmp(tex100(T),data[7],4));
    mark=logged92;
    assert(!reader100(client,&a,T2));
    k=mark+staged100(mark,true,T,4096); k+=staged100(k,false,T,4096);
    assert(log92[k]==SAVAGE_STAGE_WAIT);
    assert(!transfer100(client,&a,CIUKI_DRM_READ,CIUKI_DRM_TEXTURE,T,back,4096) && !memcmp(back,data[10],4096));
    /* 6 (step 8, no control then a READ): the READ sends the copy first. */
    assert(!reader100(client,&a,T));
    assert(!upload100(client,&a,T,data[11],4096));
    mark=logged92;
    assert(!transfer100(client,&a,CIUKI_DRM_READ,CIUKI_DRM_TEXTURE,T,back,4096) && !memcmp(back,data[11],4096));
    assert(mark+staged100(mark,true,T,4096)==batch_end100[(engine3.drm_tail)%4096].end);
    /* 7 (step 6e): the claim's hold expiry sends the pending copy as its own
     * batch and keeps the claim. */
    assert(!reader100(client,&a,T));
    assert(!upload100(client,&a,T,data[1],4096));
    engine3.drm_done=engine3.drm_tail; engine3.drm_count=0; engine3.event_pending=false; engine3.cpu_safe=true; run100(engine3.drm_tail);
    uint64_t tail=engine3.drm_tail; mark=logged92;
    now3+=SAVAGE3D_MESA_HOLD_US+1000; drm_reap(client,live100);
    assert(engine3.drm_tail==tail+1 && observed3->mesa_active && mark+staged100(mark,true,T,4096)==logged92);
    pass100(engine3.drm_tail); assert(!memcmp(tex100(T),data[1],4096));
    /* 10 (step 6g): the claim refused at the flush (a generation change;
     * a lost or quarantined engine takes the same drop): the pending copy is
     * dropped, nothing queued, the READ fails; the next READ finds the old
     * texels (fails if a refused flush keeps the copy pending). */
    assert(!reader100(client,&a,T));
    assert(!upload100(client,&a,T,data[2],4096));
    tail=engine3.drm_tail; mark=logged92;
    refuse100=true;
    assert(transfer100(client,&a,CIUKI_DRM_READ,CIUKI_DRM_TEXTURE,T,back,4096)==-EIO);
    refuse100=false;
    assert(engine3.drm_tail==tail && logged92==mark);
    assert(!transfer100(client,&a,CIUKI_DRM_READ,CIUKI_DRM_TEXTURE,T,back,4096) && !memcmp(back,data[1],4096));
    assert(!memcmp(tex100(T),data[1],4096));
    /* 8 (step 6f): close sends the pending copy; the close's barrier runs it. */
    assert(!reader100(client,&a,T));
    assert(!upload100(client,&a,T,data[3],4096));
    mark=logged92;
    mesa_teardown3=true; assert(!drm_close_service(client) && !client->drm); mesa_teardown3=false;
    assert(mark+staged100(mark,true,T,4096)==logged92 && !memcmp(tex100(T),data[3],4096));
    /* The close records: 10 copies stored (1, 2+2, 5: 1, 5b: 2, 6, 7, 10,
     * 8 - the unaligned one waited), 5 in front of a control, 4 sent alone,
     * 1 dropped. */
    snprintf(want,sizeof(want),"[3d] mesa stage state=close ring_bytes=%u staged=10 staged_bytes=40960 full=0 skip=1 unaligned=1",ring_bytes100);
    assert(!strcmp(stage100[0],want));
    assert(strstr(stage100[1],"[3d] mesa stage-fold state=close folded=5 flushed=4 dropped=1 retired="));
    assert(u100(stage100[1]," retired=")<=9);
    /* 9 (finding 1 case 5): the desktop's client has no ring: a reader in
     * flight takes the wait and the store. */
    if (fb3.bpp==32) {
        open100(client,&a,CIUKI_DRM_DESKTOP_TOKEN,false);
        assert(!reader100(client,&a,T)); r=engine3.drm_tail;
        assert(r>engine3.drm_done);
        assert(!upload100(client,&a,T,data[4],4096));
        assert(engine3.drm_done==r && !memcmp(tex100(T),data[4],4096));
        mesa_teardown3=true; assert(!drm_close_service(client) && !client->drm); mesa_teardown3=false;
        assert(strstr(stage100[0],"[3d] mesa stage state=close ring_bytes=0 staged=0 staged_bytes=0 full=0 skip=0 unaligned=0"));
    }
    mesa_client3=false;
    printf("fx-hllight Part 2 mode %ux%ux%u: staged upload under a reader without a wait, the copy in front of the next control, page aging, stale page waits, "
           "liveness -EIO, overlapping uploads ordered, READ/hold/close flush, a refused flush drops%s PASS\n",fb3.width,fb3.height,fb3.bpp,
           fb3.bpp==32 ? ", the desktop's client (no ring) waits" : "");
    /* 11-13 (Part 3, review r2): on a fresh client. */
    hllight100_part3(client);
}
static void mesa_mode73(struct render3d_service *client)
{
    if (variant3==83) { anim3d83(client); return; }
    if (variant3==92) { scanout92(client); return; }
    if (variant3==100) { hllight100(client); return; }
    const unsigned cpp=fb3.bpp/8,zbits=fb3.bpp==16 ? 16 : 24,zpp=zbits==16 ? 2 : 4;
    const uint32_t rows=(fb3.height+15)&~15u;
    const uint32_t cp=(fb3.width*cpp+127)&~127u,dp=(fb3.width*zpp+127)&~127u;
    const uint32_t color=(cp*rows+4095)&~4095u,depth=(dp*rows+4095)&~4095u;
    /* Owner encoder budgets at this mode's own bpp (two colour planes,
     * D24/S8 when it fits, guards and scratch). */
    const uint32_t c16=(((fb3.width*2+127)&~127u)*rows+4095)&~4095u,c32=(((fb3.width*4+127)&~127u)*rows+4095)&~4095u;
    const uint32_t mine=cpp==2 ? c16 : c32,d24=2*mine+c32+4*8192u+24576u;
    assert(observed3->fullsize_qualified && observed3->color565_qualified && observed3->mode_width==fb3.width);
    assert(observed3->depth24_qualified && observed3->texture_bytes==((observed3->heap.bytes-d24)&~4095u));
    struct ciuki_drm_info info;
    struct ciuki_w32_render3d_args a={.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_OPEN,.token=11,
        .generation=fb3.generation,.width=fb3.width,.height=fb3.height,.format=fb3.bpp,.levels=zbits,.bytes=sizeof(info)};
    mesa_client3=true;
    if (cpp==2) {
        /* Upstream offers RGB565 with a 16-bit Z only (savage_xmesa.c
         * savageInitScreen: depth (cpp == 2) ? 16 : 24; savage_dri.c zpp=cpp). */
        struct ciuki_w32_render3d_args d24req=a; d24req.levels=24;
        assert(drm_dispatch(client,7,&d24req,&info,sizeof(info),&fb3,true)==-EOPNOTSUPP && !client->drm);
    }
    static unsigned fallback_modes;
    bool fallback=variant3==76 || variant3==78 || both3();
    bool retried=fallback && fallback_modes++>0;
    mesa_open73[0]=0; mesa_zero83[0]=0;
    int e=drm_dispatch(client,7,&a,&info,sizeof(info),&fb3,true);
    if (agp_open_fault3) {
        assert(e && !client->drm && observed3->lost && engine3.quarantined);
        bool previous=false;
        assert(!display_attempt_marker(&storage,"agp",0x5333,0x8c2e,0,false,&previous,0) && previous);
        assert(!display3d_writes76 && !agp_trace74[0]);
        puts("AGP fallback followed by OPEN-time GPU fault: retained marker, no END, no bridge access PASS");
        finished85=true;return;
    }
    if (e) fprintf(stderr,"variant 73 %ux%ux%u: Mesa open=%d\n",fb3.width,fb3.height,fb3.bpp,e);
    assert(!e && client->drm);
    assert(info.width==fb3.width && info.height==fb3.height && info.color_bits==fb3.bpp && info.depth_bits==zbits);
    assert(info.color_pitch==cp && info.depth_pitch==dp && info.heap_first==client->heap_first);
    assert(info.front==info.heap_first+4096 && info.back==info.front+color+8192 && info.depth==info.back+color+8192);
    /* xf86-video-savage 2.3.9 SavageInitAccel: textures take the rest. */
    assert(info.texture==info.depth+depth+8192);
    /* fx-hllight (texture_stage.h): less the client's staging ring (an
     * eighth of the rest, at most 512 KiB) and the guard page before it. */
    uint32_t rest=(info.heap_first+info.heap_bytes-4096u-info.texture)&~4095u;
    uint32_t ring=savage_stage_size(rest,SAVAGE3D_TEXTURE_MIN);
    assert(ring && info.texture_bytes==rest-ring-4096u);
    /* fx-savage16: a 16 bpp client's texture memory (Mesa's card heap and,
     * since fx-hllight, its upload staging ring) exceeds the owner encoder's
     * 32 bpp budget. */
    assert(info.texture_bytes+ring+4096u>observed3->texture_bytes || cpp==4);
    char expect[64]; snprintf(expect,sizeof(expect)," cpp=%u zpp=%u heap_bytes=%u",cpp,zpp,info.heap_bytes);
    assert(strstr(mesa_open73,expect));
    /* fx-anim3d round 2: a game's client filled its whole heap at open.
     * Round 3 (lead decision 2026-11-22 11:32 item 2, one rule for every
     * client): nothing is filled at open; planes and texture heap are zeroed
     * lazily at their first use, as the desktop's. */
    snprintf(expect,sizeof(expect),"[3d] mesa zero bytes=0 ");
    assert(strstr(mesa_zero83,expect) && strstr(mesa_zero83," lazy_texture=1 ") && strstr(mesa_zero83," lazy_planes=1"));
    if (retried) {
        assert(!display3d_writes76);
        if (variant3==76 || both3()) assert(!info.agp_texture && !engine3.agp_heap && agp_attempts76>=3);
        if (variant3==78 || both3()) assert(engine3.shadow_on);
        mesa_planes76(client,&a,&info);
        mesa_teardown3=true; assert(!drm_close_service(client)); mesa_teardown3=mesa_client3=false;
        agp_trace74[0]=0;
        printf("Savage optional retry mode %ux%ux%u PASS\n",fb3.width,fb3.height,fb3.bpp);
        return;
    }
    /* fx-q3cpu round 5: tried once per boot; round 6: none after a fallback. */
    if (variant3==81) assert(shadow_screens3>=1 && shadow_screens3<=2);
    else assert(shadow_screens3==(variant3==78 || both3() ? 0u : 1u));
    char heaps[160]; snprintf(heaps,sizeof(heaps)," card_bytes=%u agp_bytes=%u",info.texture_bytes,variant3==74 ? 16u<<20 : 0u);
    assert(strstr(mesa_heaps74,heaps));
    snprintf(heaps,sizeof(heaps)," stage_bytes=%u",ring); assert(strstr(mesa_heaps74,heaps));
    if (variant3==74) {
        /* fx-agpport: SAVAGEDRIAgpInit once per boot (bring-up, savage
         * pci_set_master, drmAgpAcquire, drmAgpGetMode, drmAgpEnable at 1x),
         * then this client's drmAgpAlloc(16 MiB) and drmAgpBind(0). */
        static bool screen_done;
        const char *expected=screen_done ? "alloc;bind;" : "bringup;master;acquire;info;enable;alloc;bind;";
        assert(!strcmp(agp_trace74,expected)); agp_trace74[0]=0; screen_done=true;
        /* fx-savageagp: the durable attempt is open while the heap is bound
         * (BEGIN with "previous" finds it and writes nothing). */
        bool previous=false;
        assert(!display_attempt_marker(&storage,"agp",0x5333,0x8c2e,0,false,&previous,0) && previous);
        assert(engine3.agp_heap);
        assert(agp_mode74==0x1f000211u && agp_live74);
        assert(info.agp_texture==0xe0000000u && info.agp_texture_bytes==16u<<20);
        assert(strstr(mesa_heaps74," agp_texture=e0000000 agp=on agp_switch=1 present_overlap=1"));
        assert(observed3->present_overlap && engine3.drm_overlap);
        /* An AGP texture upload: engine idle first, bounded to the heap. */
        uint32_t texels[64]; for (unsigned i=0;i<64;i++) texels[i]=0x01010101u*i;
        struct ciuki_w32_render3d_args up=a; up.kind=CIUKI_DRM_UPLOAD; up.format=CIUKI_DRM_AGP_TEXTURE;
        up.resource=(16u<<20)-sizeof(texels); up.bytes=sizeof(texels);
        unsigned writes=agp_writes74;
        assert(!drm_dispatch(client,7,&up,texels,sizeof(texels),&fb3,true));
        assert(agp_writes74==writes+1 && !memcmp(agp_heap74+up.resource,texels,sizeof(texels)) && !agp_sync_violations74);
        up.resource+=4;
        assert(drm_dispatch(client,7,&up,texels,sizeof(texels),&fb3,true)==-EINVAL);
        uint32_t back[64]={0}; up.kind=CIUKI_DRM_READ; up.resource=(16u<<20)-sizeof(texels);
        assert(!drm_dispatch(client,7,&up,back,sizeof(back),&fb3,true) && !memcmp(back,texels,sizeof(texels)));
        /* fx-savageagp: every command buffer passes the AGP fetch gate first
         * (an unknown command then fails in the verifier); a heap that is
         * not bound/pinned/written back refuses it with a record. */
        struct ciuki_w32_render3d_args ctl=a; ctl.kind=CIUKI_DRM_CONTROL; ctl.resource=0x7fff; ctl.bytes=0;
        unsigned gates=agp_ready74;
        unsigned named=refusals93;
        int ce=drm_dispatch(client,7,&ctl,0,0,&fb3,true);
        assert(agp_ready74==gates+1 && ce && ce!=-EIO);
        /* fx-hlstep: the verifier's refusal is named; the AGP gate's own
         * refusal below never reached the verifier and adds no record. */
        assert(refusals93==named+1 && strstr(refusal_line93[0]," command=32767 error=-22 site=wire_command line=0 words=0 "));
        assert(strstr(refusal_line93[1]," at=-1 header=00000000:00000000 "));
        agp_unready74=true;
        assert(drm_dispatch(client,7,&ctl,0,0,&fb3,true)==-EIO && agp_ready74==gates+2 && refusals93==named+1);
        agp_unready74=false;
        static bool refusal_seen;
        if (!refusal_seen) { assert(agp_refusals74==1); refusal_seen=true; }
    } else if (both3() || variant3==76) {
        assert(!info.agp_texture && !agp_trace74[0] && !engine3.agp_heap);
        assert(!display3d_writes76);
        assert(strstr(agp_fallback76,"display3d=unchanged marker=retained retry=clean_session"));
        assert(agp_attempts76==1);
        if (both3()) {
            assert(!engine3.shadow_on && !shadow_enables3 && shadow_attempts3==1);
            assert(strstr(shadow_fallback3,"display3d=unchanged marker=retained page=off retry=clean_session"));
        }
    } else {
        /* 73: switch off (the default): not one agpgart call, so no bridge
         * access. 75: switch on, no bridge found: local heap only. */
        assert(!info.agp_texture && !info.agp_texture_bytes);
        if (!system_agp_enabled()) {
            assert(strstr(mesa_heaps74," agp=switch_off agp_switch=0 present_overlap=0"));
            /* fx-q3cpu round 6: with agp=0 the only port call is the driver
             * load of the shadow page (77: once per boot, before the first
             * page program); none with shadow=0 (79) or after a fallback (78). */
            static bool master_done;
            if ((variant3==77 || variant3==81 || q3exit3()) && !master_done) { assert(!strcmp(agp_trace74,"pci_master;")); master_done=true; }
            else assert(!agp_trace74[0]);
            agp_trace74[0]=0;
        }
        else if (volume.readonly) {
            /* fx-savageagp: no durable attempt, no AGP (fail closed). */
            assert(strstr(mesa_heaps74," agp=marker_unavailable agp_switch=1 present_overlap=0"));
            assert(!strcmp(agp_trace74,"bringup;"));
        } else { assert(strstr(mesa_heaps74," agp=no_bridge agp_switch=1 present_overlap=0"));
               assert(!strcmp(agp_trace74,"bringup;")); }
        assert(!observed3->present_overlap && !engine3.drm_overlap);
        struct ciuki_w32_render3d_args up=a; up.kind=CIUKI_DRM_UPLOAD; up.format=CIUKI_DRM_AGP_TEXTURE;
        uint32_t texel=1; up.resource=0; up.bytes=4;
        assert(drm_dispatch(client,7,&up,&texel,4,&fb3,true)==-EINVAL);
    }
    if (variant3==77 || q3exit3()) {
        /* fx-q3cpu round 6: agp=0 with the page (upstream's DRI default on
         * a PCI bus too); the client runs under the durable attempt. */
        assert(engine3.shadow_on && shadow_enables3==1 && !shadow_disables3);
        assert(strstr(shadow_screen3,"[3d] shadow screen on=1 reason=on switch=auto agp=off phys=00321000 device_command=0007 bridge_command=0007 error=0"));
        bool previous=false;
        assert(!display_attempt_marker(&storage,"shadow",0x5333,0x8c2e,0,false,&previous,0) && previous);
    } else if (variant3==78) {
        assert(!engine3.shadow_on && !shadow_enables3 && shadow_fallbacks3==1 && shadow_attempts3==1);
        assert(!display3d_writes76);
        assert(strstr(shadow_fallback3,"display3d=unchanged marker=retained page=off retry=clean_session"));
    } else if (variant3==81) {
        /* fx-q3cpu round 6: an attempt left by an earlier client of this
         * boot while the page is on (a refused close): the next client's
         * fallback asks for upstream's off program, which finds the engine
         * busy once (page=busy) and is retried by the following client. */
        static unsigned clients81;
        if (clients81==0) assert(engine3.shadow_on && shadow_enables3==1 && !shadow_fallbacks3);
        else if (clients81==1) {
            assert(shadow_fallbacks3==1 && strstr(shadow_fallback3," marker=retained page=busy ") && engine3.shadow_on);
            assert(shadow_disables3==1 && !display3d_writes76);
            /* fx-q3cpu round 7: a file that cannot be read back: this boot's switches. */

        } else if (clients81==2) {
            assert(!engine3.shadow_on && shadow_disables3==2 && engine3.shadow_refused && shadow_fallbacks3==2);
        } else assert(engine3.shadow_on && shadow_enables3==2 && shadow_disables3==2 && !engine3.shadow_refused && shadow_fallbacks3==2);
        clients81++;
    } else if (variant3==79) {
        /* shadow=0 (X's ShadowStatus off): no driver load, no marker, no page. */
        assert(!engine3.shadow_on && !shadow_enables3 && !shadow_attempts3 && !display3d_writes76);
        assert(strstr(shadow_screen3,"[3d] shadow screen on=0 reason=switch_off switch=0 registers=mmio"));
    }
    mesa_planes76(client,&a,&info);
    printf("fx-savage16 mode %ux%ux%u: Mesa texture heap %u bytes (owner encoder pool %u)\n",
        fb3.width,fb3.height,fb3.bpp,info.texture_bytes,observed3->texture_bytes);
    /* fx-q3exit: the trial's lease mode (800x600x16) and the desktop's
     * (1024x768x32, the last mode: the class case ends the variant). */
    if (variant3==85 && fb3.width==800 && fb3.bpp==16) { closes85(client,&a,&info); return; }
    if (variant3==85 && fb3.width==1024 && fb3.bpp==32) { retained85(client); return; }
    if (variant3==86 && fb3.width==800 && fb3.bpp==16) { lost86(client); return; }
    if (variant3==87 && fb3.width==800 && fb3.bpp==16) { glqual87(client); return; }
    mesa_teardown3=true;
    assert(!drm_close_service(client) && !client->drm);
    mesa_teardown3=mesa_client3=false;
    if (variant3==76 || variant3==78 || both3()) {
        assert(!display3d_writes76);
        bool previous=true;
        const char *key=variant3==76 ? "agp" : "shadow";
        assert(!display_attempt_marker(&storage,key,0x5333,0x8c2e,0,false,&previous,0) && !previous);
        assert(!display_attempt_marker(&storage,key,0x5333,0x8c2e,0,true,0,0));
        mesa_client3=true;
        assert(!drm_dispatch(client,7,&a,&info,sizeof(info),&fb3,true));
        assert(!display3d_writes76);
        if (variant3==78 || both3()) assert(engine3.shadow_on && shadow_enables3==1);
        if (variant3==76 || both3()) assert(agp_attempts76>=3 && agp_trace74[0]);
        mesa_teardown3=true; assert(!drm_close_service(client)); mesa_teardown3=mesa_client3=false;
        agp_trace74[0]=0;
        puts("Savage optional fallback: settings unchanged; clean close permits real OPEN retry PASS");
        return;
    }
    if (variant3==81) {
        static unsigned closed81;
        if (closed81<2) {   /* as a refused close leaves it */
            put("C:/System/Settings/accel-shadow-5333-8c2e.cfg","accel=attempt\n");
            disable_busy81=closed81==0;
        }
        closed81++;
    }
    if (variant3==77 || q3exit3()) {
        /* The clean close ended the shadow attempt; the page stays for the
         * boot (the DRI screen's, as X keeps it for the server's life). */
        bool previous=true;
        assert(engine3.shadow_on && shadow_enables3==1);
        assert(!display_attempt_marker(&storage,"shadow",0x5333,0x8c2e,0,false,&previous,0) && !previous);
        assert(!display_attempt_marker(&storage,"shadow",0x5333,0x8c2e,0,true,0,0));
    }
    if (variant3==74) {
        assert(!strcmp(agp_trace74,"free;") && !agp_live74); agp_trace74[0]=0;
        /* fx-savageagp: the clean close ended the attempt; every command
         * buffer went through the fetch gate. */
        bool previous=true;
        assert(!engine3.agp_heap && agp_ready74>0);
        assert(!display_attempt_marker(&storage,"agp",0x5333,0x8c2e,0,false,&previous,0) && !previous);
        assert(!display_attempt_marker(&storage,"agp",0x5333,0x8c2e,0,true,0,0));
    }
}
/* fx-savagefam (88): a Savage4 (8a22) admitted as the X.Org DDX admits
 * DRI (docs/design/savage-family-3d.md section 3): the boot worker runs no
 * native probe and writes no probe marker, proves and gives back the heap
 * and the aperture at BAR1 + 32 MiB; a cached later generation rebinds
 * without a worker. OPEN: Linux chipset 3, zpp = cpp, desktop animation
 * admitted under the same session attempt, begun at OPEN and ended
 * by the clean close; an earlier boot's unfinished session turns this
 * boot's hardware GL off (software) and is cleared. */
#define FAMILY_KEY88 "C:/system/settings/accel-3d-savagefam-5333-8a22.cfg"
static void family88(void)
{
    family_boot3.boots=100;
    pci3.device=0x8a22; pci3.bar[2]=0; alias3=0xe2000000;
    engine3.chip=SAVAGE_4; engine3.cob_entries=SAVAGE_COB_BYTES/4; engine3.cob_offset=0xfe0000;
    savage3d_boot_diagnostic(&engine3,&fb3);
    assert(worker3 && !claimed3 && !prepared3);
    unsigned packets=packets3;
    worker_running3=true; worker3(0); worker_running3=false;
    assert(!observed3 && engine3.render3d_qualified && !minimum_started3);   /* no native probe */
    assert(!size_of(THREE_KEY) && packets3==packets && claimed3==2 && released3==2 && !prepared3 && !page_live3);
    struct display_3d_report report; savage3d_qualification_report(&report);
    assert(report.finished && report.qualified && !strcmp(report.reason,"upstream_dri"));
    worker_task3.state=T_ZOMBIE; savage3d_desktop_presented(42); assert(reaped3==1 && !worker3);
    struct render3d_service *client=calloc(1,sizeof(*client)); assert(client);
    struct render3d_host host={.alloc=owner_alloc3,.free=owner_free3,.now_us=clock_engine3};
    assert(!savage3d_owner_attach(client,&host,fb3.generation));
    observed3=client->device;
    assert(observed3 && observed3->qualified && observed3->upstream && observed3->engine==&engine3);
    /* The native encoder stays the SuperSavage's: no native context admission. */
    assert(!savage3d_backend()->qualified(observed3,fb3.generation));
    assert(savage3d_backend()->drm_qualified(observed3,fb3.generation));
    struct ciuki_drm_info info;
    struct ciuki_w32_render3d_args a={.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_OPEN,.token=11,
        .generation=fb3.generation,.width=640,.height=480,.format=32,.levels=16,.bytes=sizeof(info)};
    assert(drm_dispatch(client,7,&a,&info,sizeof(info),&fb3,true)==-EOPNOTSUPP && !client->drm);   /* zpp != cpp */
    a.token=CIUKI_DRM_DESKTOP_TOKEN; a.levels=24;
    mesa_client3=true;
    assert(!drm_dispatch(client,7,&a,&info,sizeof(info),&fb3,true) && client->drm);
    assert(info.chipset==3 && info.depth_bits==24 && size_of(FAMILY_KEY88));
    assert(observed3->present_overlap && !shadow_attempts3); /* same desktop policy as SS */
    mesa_teardown3=true; assert(!drm_close_service(client)); mesa_teardown3=false;
    mesa_client3=false;
    assert(!size_of(FAMILY_KEY88));
    if (variant3==90 || variant3==91)
        put("C:/System/Settings/accel-3d-savagefam-5333-8a22-asd.cfg",
            variant3==90 ? "failures=01\nexempt=0\nboot=0000000099\nphase=2\n" :
                           "failures=02\nexempt=0\nboot=0000000098\nphase=0\n");
    if (variant3==91) {
        put(FAMILY_KEY88,"accel=attempt\n");
        a.token=11; mesa_client3=true;
        unsigned before=writes;
        assert(drm_dispatch(client,7,&a,&info,sizeof(info),&fb3,true)==-EOPNOTSUPP && !client->drm);
        assert(size_of(FAMILY_KEY88) && writes==before);
        a.token=CIUKI_DRM_DESKTOP_TOKEN; /* the same two-hang hold covers animations */
        assert(drm_dispatch(client,7,&a,&info,sizeof(info),&fb3,true)==-EOPNOTSUPP && writes==before);
        mesa_client3=false;
        assert(!render3d_close(client)); free(client);
        assert(!savage3d_owner_stop(&engine3) && claimed3==released3);
        puts("fx-savagefam round 2: Savage4 held after two hangs across later boots, no retry or marker writes PASS");
        return;
    }
    a.token=11; mesa_client3=true;
    int opened=drm_dispatch(client,7,&a,&info,sizeof(info),&fb3,true);
    if (opened) fprintf(stderr,"family88 open=%d\n",opened);
    assert(!opened && client->drm && info.chipset==3 && info.color_bits==32 && info.depth_bits==24);
    assert(size_of(FAMILY_KEY88));   /* the session attempt is on disk */
    mesa_teardown3=true;
    assert(!drm_close_service(client) && !client->drm);
    mesa_teardown3=false;
    assert(!size_of(FAMILY_KEY88));   /* ended by the clean close */
    /* An earlier boot froze inside a session: this boot runs software. */
    family_boot3.boots++;
    put(FAMILY_KEY88,"accel=attempt\n");
    assert(drm_dispatch(client,7,&a,&info,sizeof(info),&fb3,true)==-EOPNOTSUPP && !client->drm);
    assert((size_of(FAMILY_KEY88)!=0)==(variant3==90)); /* second failure held; first rearmed */
    int record=file("C:/System/Settings/accel-3d-savagefam-5333-8a22-asd.cfg");
    assert(record>=0 && strstr(files[record].disk,variant3==90 ? "failures=02" : "failures=01"));
    assert(drm_dispatch(client,7,&a,&info,sizeof(info),&fb3,true)==-EOPNOTSUPP && !client->drm);
    mesa_client3=false;
    assert(!render3d_close(client)); free(client);
    assert(engine3.shadow_on && shadow_enables3==1 && shadow_attempts3==2);
    assert(!savage3d_owner_stop(&engine3) && claimed3==released3);
    puts("fx-savagefam: Savage4 admitted as upstream DRI (no probe or probe marker, BAR1+32 MiB aperture proved and given back), Mesa OPEN chipset 3 with zpp=cpp, desktop client admitted, shadow page on, session attempt begun/ended, an earlier unfinished session runs the boot on software PASS");
}
/* fx-bciwc (93-98): the 3D owner's step around the write-combining BCI
 * qualification (savage3d_owner.c bciwc_step), on the family admission of
 * a Savage4. The qualification itself is the 2D owner's (owner.c, tested on
 * the production owner by savage_bciwc_owner_test.c); here it is a stand-in
 * that answers what the variant says, and the checks are the step's: the
 * row it lends (the heap's first page, mapped), the presenter section, the
 * durable attempt (begun before, ended unless write-combined words went
 * wrong), the record, the retained attempt of an earlier boot, the boot
 * switches, and 3D withdrawn after a burst that did not complete.
 *   93 pass                      94 a wrong pixel (word_order)
 *   95 an earlier boot's attempt 96 the same with bciwc=1 (tested again)
 *   97 a burst that hung         98 bciwc=0 (no test, no attempt)
 *   99 work in flight: nothing decided, attempt ended */
static unsigned bciwc_calls3,bciwc_maps3;
static int bciwc_map3(void *ctx,bool on,unsigned *line) { (void)ctx; bciwc_maps3++; if (on && line) *line=8; return on ? 1 : 0; }
static void bciwc_release3(void *ctx) { (void)ctx; bciwc_releases3++; }
static unsigned bciwc_write3(void *ctx,const uint32_t *p,unsigned n) { (void)ctx;(void)p;(void)n; assert(!"no client words in this variant"); return 0; }
int savage2d_bciwc_switch(void) { return variant3==98 ? -1 : variant3==96 ? 1 : 0; }
int savage2d_bciwc_qualify(struct savage2d *s,const struct savage_bciwc_target *t)
{
    assert(bciwc_variant3() && s==&engine3 && !s->bciwc.state);
    assert(locked3 && worker_running3 && s->render3d_qualified);        /* the presenter's 3D section, 3D admitted */
    assert(t && t->read && t->width==1024 && t->bd==0x10200400u && !(t->base&4095u));
    (void)t->read(t->ctx,0); (void)t->read(t->ctx,1023);                /* the row is mapped */
    /* the attempt is on disk before the first word, except with bciwc=0 */
    assert(variant3!=98 && size_of(variant3==65 ? BCIWC_SUPER_KEY : BCIWC_KEY));
    bciwc_calls3++;
    if (variant3==99) return -EBUSY;
    s->bciwc.method=1; s->bciwc.line_words=8;
    s->bciwc.control_bursts=8;
    if (variant3==94) { s->bciwc.bursts=1; s->bciwc.mismatches=3; s->bciwc.state=-1; s->bciwc.reason="word_order"; return 0; }
    /* round 2 (review F5): the control round's and the give-back's hangs too */
    if (variant3==97) { s->bciwc.bursts=2; s->bciwc.state=-1; s->bciwc.reason=bciwc_arg3 ? bciwc_arg3 : "timeout"; return -EIO; }
    s->bciwc.bursts=48; s->bciwc.test_words=29000; s->bciwc.test_us=900; s->bciwc.state=1; s->bciwc.mapped=true; s->bciwc.reason="pass";
    s->bciwc.sfence=true;   /* fx-q3fps4: an SSE CPU's map(on) */
    return 0;
}
static void bciwc93(void)
{
    family_boot3.boots=100;
    pci3.device=0x8a22; pci3.bar[2]=0; alias3=0xe2000000;
    engine3.chip=SAVAGE_4; engine3.cob_entries=SAVAGE_COB_BYTES/4; engine3.cob_offset=0xfe0000;
    engine3.bciwc.map=bciwc_map3; engine3.bciwc.write=bciwc_write3; engine3.bciwc.release=bciwc_release3;
    if (variant3==95 || variant3==96) put(BCIWC_KEY,"accel=attempt\n");
    savage3d_boot_diagnostic(&engine3,&fb3);
    assert(worker3 && !claimed3 && !prepared3);
    worker_running3=true; worker3(0); worker_running3=false;
    struct display_3d_report report; savage3d_qualification_report(&report);
    assert(bciwc_records3==1 && !locked3 && !bciwc_maps3);   /* the mapping is the qualification's, not the step's */
    const bool tested=variant3!=95 && variant3!=98;
    assert(bciwc_calls3==(variant3==95 || variant3==98 ? 0u : 1u));
    assert((bciwc_marker_ops3!=0)==(variant3!=98));   /* the attempt store is used unless bciwc=0 */
    /* kept after a wrong pixel, a hang (round 2: of any burst, review F5)
     * and for an earlier boot's; round 2 (review F3): held open after a pass */
    assert((size_of(BCIWC_KEY)!=0)==(variant3==93 || variant3==94 || variant3==95 || variant3==96 || variant3==97));
    const char *expect=variant3==93 || variant3==96 ?
            "[3d] bciwc result=on reason=pass method=pat line=8 bursts=48 mismatches=0 control=8 words=29000 us=900 " :
        variant3==94 ? "[3d] bciwc result=off reason=word_order method=pat line=8 bursts=1 mismatches=3 control=8 " :
        variant3==95 ? "[3d] bciwc result=off reason=previous_attempt method=none line=0 bursts=0 mismatches=0 control=0 " :
        variant3==97 && bciwc_arg3 && !strcmp(bciwc_arg3,"restore") ? "[3d] bciwc result=off reason=restore method=pat line=8 bursts=2 mismatches=0 control=8 " :
        variant3==97 && bciwc_arg3 ? "[3d] bciwc result=off reason=control_engine method=pat line=8 bursts=2 mismatches=0 control=8 " :
        variant3==97 ? "[3d] bciwc result=off reason=timeout method=pat line=8 bursts=2 mismatches=0 control=8 " :
        variant3==99 ? "[3d] bciwc result=deferred reason=busy method=none line=0 bursts=0 mismatches=0 control=0 " :
                       "[3d] bciwc result=off reason=switch_off method=none line=0 bursts=0 mismatches=0 control=0 ";
    if (strncmp(bciwc_line3,expect,strlen(expect))) fprintf(stderr,"bciwc record: %s\n",bciwc_line3);
    assert(!strncmp(bciwc_line3,expect,strlen(expect)));
    assert(strstr(bciwc_line3,variant3==98 ? " switch=0 marker=none " : variant3==96 ? " switch=1 marker=open " :
        variant3==93 ? " switch=auto marker=open " : variant3==99 ? " switch=auto marker=clear " : " switch=auto marker=retained "));
    assert(strstr(bciwc_line3,variant3==97 ? " error=-5" : variant3==99 ? " error=-16" : " error=0"));
    /* fx-q3fps4: the fence the qualified lines ended with (bci_wc.h rule 4) */
    assert(strstr(bciwc_line3,variant3==93 || variant3==96 ? " fence=sfence" : " fence=lock"));
    assert(engine3.bciwc.state==(variant3==93 || variant3==96 ? 1 : variant3==99 ? 0 : -1));
    (void)tested;
    if (variant3==97) {
        /* the burst that did not complete: 3D is withdrawn for the boot, the claims stay with the lost device */
        assert(!engine3.render3d_qualified && report.finished && !report.qualified && !strcmp(report.reason,"bciwc_hang"));
        printf("fx-bciwc: a %s burst that did not complete withdraws 3D for the boot and keeps the attempt PASS\n",
            !bciwc_arg3 ? "write-combined" : !strcmp(bciwc_arg3,"restore") ? "give-back" : "control-round");
        return;
    }
    /* every other outcome leaves the admission as it was: 3D on, claims given back */
    assert(engine3.render3d_qualified && report.finished && report.qualified && !strcmp(report.reason,"upstream_dri"));
    assert(claimed3==2 && released3==2 && !page_live3);
    worker_task3.state=T_ZOMBIE; savage3d_desktop_presented(42); assert(reaped3==1 && !worker3);
    /* decided for the boot: a later admission does not test again */
    unsigned calls=bciwc_calls3,ops=bciwc_marker_ops3,records=bciwc_records3;
    /* Round 2 (review F3): the open attempt outside the presenter. An
     * activation leaves it open; after a runtime containment (owner.c
     * bciwc_contain) the device pair goes back and the attempt is annotated
     * with the reason, once, and never ended; else a clean shutdown ends it. */
    if (variant3==93 || variant3==96) {
        worker_running3=true;
        assert(!savage3d_attempt_owed(&storage,false) && size_of(BCIWC_KEY) && !bciwc_attempt3[0] && bciwc_marker_ops3==ops);
        if (bciwc_arg3 && !strcmp(bciwc_arg3,"fault")) {
            engine3.bciwc.state=-1; engine3.bciwc.reason=engine3.bciwc.fault="runtime_hang"; engine3.bciwc.mapped=false;
            assert(!savage3d_attempt_owed(&storage,false) && bciwc_releases3==1);
            assert(!strcmp(files[file(BCIWC_KEY)].disk,"accel=attempt\nbciwc=runtime_hang\n"));
            assert(strstr(bciwc_attempt3,"[3d] bciwc attempt fault reason=runtime_hang why=activation marker=retained annotated=1 error=0"));
            unsigned annotated=bciwc_marker_ops3;
            assert(!savage3d_attempt_owed(&storage,true) && bciwc_marker_ops3==annotated && size_of(BCIWC_KEY));
            worker_running3=false;
            assert(!savage3d_owner_stop(&engine3) && claimed3==released3);
            puts("fx-bciwc round 2: a runtime fault on the write-combining path keeps the attempt, annotated once, pair released PASS");
            return;
        }
        assert(!savage3d_attempt_owed(&storage,true) && !size_of(BCIWC_KEY) && !bciwc_releases3);
        assert(strstr(bciwc_attempt3,"[3d] bciwc attempt end why=shutdown ") && strstr(bciwc_attempt3," marker=clear error=0"));
        assert(!savage3d_attempt_owed(&storage,true));   /* once */
        worker_running3=false;
        ops=bciwc_marker_ops3;
    }
    assert(!savage3d_owner_stop(&engine3) && claimed3==released3);
    assert(bciwc_calls3==calls && bciwc_marker_ops3==ops && bciwc_records3==records);
    printf("fx-bciwc owner step %u: %s PASS\n",variant3,
        variant3==93 ? "pass, attempt held open and ended at a clean shutdown, 3D admitted, record" :
        variant3==94 ? "wrong pixel, uncached for the boot, attempt kept, 3D admitted" :
        variant3==95 ? "an earlier boot's attempt: no test, uncached, attempt kept" :
        variant3==96 ? "bciwc=1 over an earlier attempt: tested again, attempt held open, ended at shutdown" :
        variant3==99 ? "work in flight: nothing decided, attempt ended, 3D admitted" :
                       "bciwc=0: no test, no attempt, uncached");
}
/* fx-savagefam (89): a Savage3D (8a20, Linux chipset 1, the S3D register
 * set) admitted the same way. Framebuffer and MMIO share BAR0 (fb3.phys);
 * the tiled aperture is BAR0 + 32 MiB (Linux savage_driver_firstopen,
 * xf86-video-savage savage_driver.c 2957-2975); the off-screen heap stays
 * inside the 16 MiB the Savage3D series' MM48C40 offset field can name
 * (SAVAGEDRISetupTiledSurfaceRegs). OPEN gives Mesa chipset 1, zpp = cpp. */
#define FAMILY_KEY89 "C:/system/settings/accel-3d-savagefam-5333-8a20.cfg"
static void family89(void)
{
    pci3.device=0x8a20; pci3.bar[0]=0xe0000000; pci3.bar[1]=pci3.bar[2]=0; alias3=0xe2000000;
    engine3.chip=SAVAGE_3D; engine3.cob_entries=SAVAGE_COB_BYTES/4; engine3.cob_offset=0xfe0000;
    /* savage3d_family_heap: the Savage3D series' 16 MiB bound, the Savage4
     * family's 32 MiB (DestCtrl/ZBufOffset); the SuperSavage keeps its own rule. */
    struct render3d_extent extent; uint32_t need=0;
    engine3.rows=engine3.height;   /* as the cache transfer leaves it for the admission */
    assert(savage3d_family_heap(&engine3,&fb3,32u<<20,&extent,&need)==-EOPNOTSUPP);
    assert(!savage3d_family_heap(&engine3,&fb3,16u<<20,&extent,&need) && extent.first==0x300000 &&
           extent.first+extent.bytes==(engine3.cursor_offset&~4095u) && need<=extent.bytes);
    engine3.chip=SAVAGE_4; assert(!savage3d_family_heap(&engine3,&fb3,32u<<20,&extent,&need));
    engine3.chip=SAVAGE_SUPER; assert(savage3d_family_heap(&engine3,&fb3,16u<<20,&extent,&need)==-EOPNOTSUPP);
    engine3.chip=SAVAGE_3D; engine3.rows=2048;
    savage3d_boot_diagnostic(&engine3,&fb3);
    assert(worker3 && !claimed3 && !prepared3);
    unsigned packets=packets3;
    worker_running3=true; worker3(0); worker_running3=false;
    assert(!observed3 && engine3.render3d_qualified && !minimum_started3);   /* no native probe */
    assert(packets3==packets && claimed3==2 && released3==2 && !prepared3 && !page_live3);
    struct display_3d_report report; savage3d_qualification_report(&report);
    assert(report.finished && report.qualified && !strcmp(report.reason,"upstream_dri"));
    worker_task3.state=T_ZOMBIE; savage3d_desktop_presented(42); assert(reaped3==1 && !worker3);
    struct render3d_service *client=calloc(1,sizeof(*client)); assert(client);
    struct render3d_host host={.alloc=owner_alloc3,.free=owner_free3,.now_us=clock_engine3};
    assert(!savage3d_owner_attach(client,&host,fb3.generation));
    observed3=client->device;
    assert(observed3 && observed3->qualified && observed3->upstream && observed3->engine==&engine3);
    assert(!savage3d_backend()->qualified(observed3,fb3.generation));
    assert(savage3d_backend()->drm_qualified(observed3,fb3.generation));
    struct ciuki_drm_info info;
    /* fx-d3d89 round 4: the RGB565 client opens on a 16 bpp mode of the same screen (drm.c refuses a 16-bit
     * drawable on a 32 bpp one at OPEN, before the family's own zpp != cpp check below could answer). */
    struct fb_device fb16=fb3; fb16.bpp=16; fb16.pitch=2048; fb16.size=2048u*768u;
    struct ciuki_w32_render3d_args a={.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_OPEN,.token=11,
        .generation=fb3.generation,.width=640,.height=480,.format=16,.levels=24,.bytes=sizeof(info)};
    assert(drm_dispatch(client,7,&a,&info,sizeof(info),&fb16,true)==-EOPNOTSUPP && !client->drm);   /* zpp != cpp */
    assert(!size_of(FAMILY_KEY89));
    a.levels=16; a.token=CIUKI_DRM_DESKTOP_TOKEN; mesa_client3=true;
    int opened=drm_dispatch(client,7,&a,&info,sizeof(info),&fb16,true);
    if (opened) fprintf(stderr,"family89 open=%d\n",opened);
    assert(!opened && client->drm && info.chipset==1 && info.color_bits==16 && info.depth_bits==16);
    assert(size_of(FAMILY_KEY89));   /* the session attempt is on disk */
    mesa_teardown3=true;
    assert(!drm_close_service(client) && !client->drm);
    mesa_teardown3=false;
    assert(!size_of(FAMILY_KEY89));   /* ended by the clean close */
    assert(!shadow_attempts3 && observed3->present_overlap);
    a.token=11;
    assert(!drm_dispatch(client,7,&a,&info,sizeof(info),&fb16,true));
    assert(engine3.shadow_on && shadow_enables3==1 && shadow_attempts3==1);
    mesa_teardown3=true; assert(!drm_close_service(client)); mesa_teardown3=false;
    assert(shadow_attempts3==2 && !size_of(FAMILY_KEY89));
    mesa_client3=false;
    assert(!render3d_close(client)); free(client);
    assert(!savage3d_owner_stop(&engine3) && claimed3==released3);
    puts("fx-savagefam: Savage3D admitted as upstream DRI (BAR0 framebuffer, BAR0+32 MiB aperture, 16 MiB heap bound), Mesa OPEN chipset 1 RGB565/D16 with zpp=cpp, desktop admitted, session attempt begun/ended, shadow page on PASS");
}
int main(int argc,char **argv)
{
    assert(argc==2 || argc==3); variant3=(unsigned)atoi(argv[1]); reset();
    agp_open_fault3=variant3==76 && argc==3 && !strcmp(argv[2],"open-fault");
    /* fx-bciwc round 2: 93 fault, 97 control_engine|restore, 65 bciwc */
    if (argc==3 && ((variant3==93 && !strcmp(argv[2],"fault")) || (variant3==65 && !strcmp(argv[2],"bciwc")) ||
                    (variant3==97 && (!strcmp(argv[2],"control_engine") || !strcmp(argv[2],"restore")))))
        bciwc_arg3=argv[2];
    /* The variants test the oracle gates; 65 runs the owner's 2026-11-10
     * default (oracles off: the minimum qualifies every target mode). */
    savage3d_precision_gate=variant3<65 && variant3!=2 && variant3!=5 && variant3!=11 && variant3!=14;
    if (argc==3 && !agp_open_fault3 && !bciwc_arg3) { assert(variant3==23); fail_page3=(unsigned)atoi(argv[2]); }
    g_boot.display.vram_bytes=16*1024*1024;
    strcpy(g_boot.options,variant3==0 ? "x3d=probe 3d=probeX" : "3d=probe");
    /* fx-t30 review 4: the activated engine knows its status register and
     * idle signature; the MM48C24 guard reads them (no vacuous mask of 0). */
    engine3=(struct savage2d){.chip=SAVAGE_SUPER,.active=true,.cpu_safe=true,
        .status_reg=SAVAGE_STATUS,.idle_mask=0x00e1ffffu,.idle_value=0x00e00000u,
        .width=1024,.height=768,.rows=2048,.cursor_offset=0xfff000,
        .io={.read32=read_engine3,.write32=write_engine3,.now_us=clock_engine3,
            .drain=drain_engine3,.fault=fault_engine3,.read16=read16_engine3}};
    if (variant3==1) engine3.cursor_offset=0x801000;
    /* Variants 22-23, 26-27: fewer 2D rows leave room for full-size and D24 scratch. */
    if (variant3==22 || variant3==23 || variant3==26 || variant3==27 || variant3==62) { engine3.rows=768; heap_first3=0x300000; }
    storage_observer=marker_deadline3;
    if (variant3==17 || variant3==24 || variant3==25 || variant3==38 || variant3==61) { g_boot.display.vram_bytes=15532032; engine3.cursor_offset=15532032-4096; }
    if (variant3==2 || variant3==67) put(THREE_KEY,"accel=attempt\n");
    if (variant3==5) fail_step=5; /* commit cut */
    if (variant3==11) fail_step=6; /* committed BEGIN, failed close */
    if (variant3==14 || variant3==68) volume.readonly=true;
    if (variant3==8) pci3.bar[2]|=4; /* unsupported 64-bit BAR, no sizing */
    if (variant3!=3) savage3d_bind_vfs(&storage);
    /* fx-savageagp: an earlier boot froze inside an AGP client. */
    /* fx-q3cpu round 6: attempt.c names the native folder in 76 (SETTINGS
     * folder ID). 78/80: an earlier boot froze with the shadow page on. */
    if (variant3==76) put("C:/CiukiOS/System/Settings/accel-agp-5333-8c2e.cfg","accel=attempt\n");
    if (both3()) put("C:/System/Settings/accel-agp-5333-8c2e.cfg","accel=attempt\n");
    if (variant3==78 || both3()) put("C:/System/Settings/accel-shadow-5333-8c2e.cfg","accel=attempt\n");
    /* fx-q3cpu round 7: display3d.cfg as the fallbacks read it back. The
     * boot's switches came from these texts (system_agp_enabled above);
     * 78's file does not parse (the boot took the defaults), 81's cannot be
     * read back, 82's was changed by DISPLAY3D after the boot read it. */
    if (variant3==76 || variant3==80) snprintf(display3d76,sizeof(display3d76),"agp=1\r\npresent_overlap=0\r\n");
    if (variant3==78) snprintf(display3d76,sizeof(display3d76),"agp=2\r\n");
    if (variant3==81) display3d_unreadable76=true;
    if (variant3==82) snprintf(display3d76,sizeof(display3d76),"agp=1\r\npresent_overlap=1\r\nshadow=1\r\n");
    if (variant3==84) {
        /* The area lifecycle is tested on its production 2D owner. */
        assert(!display3d_writes76);
        puts("Savage optional fallback configuration remains user-owned PASS");
        return 0;
    }
    if (variant3==88 || variant3==90 || variant3==91) { family88(); return 0; }
    if (variant3==89) { family89(); return 0; }
    if (variant3>=93 && variant3<=99) { bciwc93(); return 0; }
    if (variant3==18) { frame3=true; savage3d_desktop_presented(42); }
    /* fx-bciwc round 2 (review F7): the SuperSavage probe's call site of the step */
    if (variant3==65 && bciwc_arg3) { engine3.bciwc.map=bciwc_map3; engine3.bciwc.write=bciwc_write3; engine3.bciwc.release=bciwc_release3; }
    savage3d_boot_diagnostic(&engine3,&fb3);
    unsigned previous_logs=logs3; savage3d_boot_diagnostic(&engine3,&fb3); assert(logs3==previous_logs);
    assert(!claimed3 && !commits && !stores3 && !prepared3 && !engine3.render3d_qualified);
    if (mode_variant3()) {
        mode_bridge_active3=true;
        owner_mode_setup(&engine3);
        assert(!getcontext(&mode_worker));
        mode_worker.uc_stack.ss_sp=mode_stack; mode_worker.uc_stack.ss_size=sizeof(mode_stack);
        makecontext(&mode_worker,mode_probe_entry,0);
        worker_running3=true; assert(!swapcontext(&mode_caller,&mode_worker)); worker_running3=false;
        assert(mode_probe_paused && !mode_probe_done && prepared3 && (variant3==68 || size_of(THREE_KEY)==14));
        owner_mode_fullscreen();
        assert(mode_probe_done && !prepared3 && !locked3 && !page_live3 && !quarantined3 &&
            !size_of(THREE_KEY) && claimed3==released3 && !engine3.quarantined);
        if (variant3>=54) {
            struct display_3d_report report;
            savage3d_qualification_report(&report);
            assert(!observed3->refused && !observed3->lost && !engine3.render3d_qualified && probe_priority3==P_IDLE);
            assert(report.error==-EINTR && !strcmp(report.reason,"mode_change") && !report.qualified);
        }
        if (variant3==52 || variant3==54) {
            struct display_3d_report report;
            savage3d_qualification_report(&report);
            assert(cancelled_slices3==1 && probe_priority3==P_IDLE && !engine3.render3d_qualified);
            assert(report.error==-EINTR && !strcmp(report.reason,"mode_change") && !report.qualified);
            puts("slow CPU >22 s + real CDS: idle worker cancelled at next checkpoint, no admission, clean resources PASS");
        }
        mode_bridge_active3=false;
        if (variant3>=54) {
            /* Mode activation can happen before the old worker is reaped.
             * Its next desktop notification must recover the missed queue. */
            engine3.active=true;
            fb3.generation=43;
            savage3d_boot_diagnostic(&engine3,&fb3);
            worker_task3.state=T_ZOMBIE;
            savage3d_desktop_presented(43);
            assert(reaped3==1 && worker3 && worker_task3.state==T_READY && probe_priority3==P_IDLE);
            worker_running3=true; worker3(0); worker_running3=false;
            assert(engine3.render3d_qualified && observed3->fullsize_qualified && observed3->depth24_qualified);
            assert(!observed3->refused && !prepared3 && !locked3 && !page_live3 && !size_of(THREE_KEY) && claimed3==released3);
            worker_task3.state=T_ZOMBIE; savage3d_desktop_presented(43); assert(reaped3==2 && !worker3);
            printf("cancelled %s: next desktop generation requeued and qualified, clean marker/resources PASS\n",
                variant3==54 ? "CPU under normal-priority competition" : variant3==55 ? "production upload" : "production readback");
        } else { worker_task3.state=T_ZOMBIE; savage3d_desktop_presented(42); assert(reaped3==1); }
        goto teardown;
    }
    if (variant3==45 || variant3==46) {
        owner_enumerate_formats();
        /* fx-intelops round 6 (R5-2): 18 enumerations (the count, 16
         * DescribePixelFormat, one ChoosePixelFormat) of the 8 of gdi32's 16
         * formats opengl32 admits (admission.h gl_hw_format_supported:
         * formats 1-5, 9, 11 and 15), and the driver's own query: 145 (ten
         * formats: 12 x 6 + 1 = 73). */
        assert(enumeration_queries==18*8+1);
        assert(client_sleeps3==SAVAGE3D_PROBE_CLIENT_US/1000);
        assert(savage3d_owner_prepare(42)==-ETIMEDOUT);
        assert(client_sleeps3==SAVAGE3D_PROBE_CLIENT_US/1000);
        puts("actual GDI descriptor/sixteen-format enumeration/choose: one shared wait, including frozen clock PASS");
    }
    if (variant3==44) {
        fb3.generation=43;
        assert(!savage3d_owner_prepare(43));
        assert(client_sleeps3==2 && reaped3==1 && !frame3 && fullsize_calls3==3);
        assert(engine3.render3d_qualified && !prepared3 && !locked3 && !page_live3 &&
            !size_of(THREE_KEY) && claimed3==released3);
        savage3d_desktop_presented(43); assert(reaped3==2);
        puts("client mode race: obsolete boot worker reaped; current mode qualifies before QUERY without a desktop frame PASS");
        goto teardown;
    }
    /* No desktop frame is needed. A query must wait for the queued worker,
     * and a worker that cannot finish produces an explicit bounded timeout. */
    if (variant3==39 || variant3==40 || variant3==43) {
        int e=savage3d_owner_prepare(42);
        assert(e==(variant3==39 ? 0 : -ETIMEDOUT));
        assert(client_sleeps3==(variant3==39 ? 1u : SAVAGE3D_PROBE_CLIENT_US/1000));
        assert(!frame3);
    }
    if (variant3==20) fb3.generation=41;
    frame3=variant3<39;
    savage3d_desktop_presented(41);
    if (variant3!=20) savage3d_desktop_presented(42);
    if (worker3) {
        assert(!reaped3);
        if (variant3!=39) { worker_running3=true; worker3(0); worker_running3=false; }
        if (variant3!=71) fb3.generation=42;
        /* The finished worker is a zombie after task_exit; the next display
         * notification on another task reaps it once and clears the pointer. */
        savage3d_desktop_presented(42); assert(!reaped3); /* not yet exited */
        worker_task3.state=T_ZOMBIE;
        savage3d_desktop_presented(42); assert(reaped3==1);
        savage3d_boot_diagnostic(&engine3,&fb3); savage3d_desktop_presented(42); assert(reaped3==1);
        assert(worker_task3.state==T_DEAD);
    }
    if (variant3==65 && bciwc_arg3) {
        /* The step ran after the probe's qualification and its marker CLEAR,
         * inside the presenter's 3D section (not deferred): on, the attempt
         * held open, 3D admitted, the claims given back. */
        if (strncmp(bciwc_line3,"[3d] bciwc result=on reason=pass method=pat line=8 bursts=48 ",61)) fprintf(stderr,"bciwc record: %s\n",bciwc_line3);
        assert(bciwc_records3==1 && bciwc_calls3==1 && !strncmp(bciwc_line3,"[3d] bciwc result=on reason=pass method=pat line=8 bursts=48 ",61));
        assert(strstr(bciwc_line3," switch=auto marker=open ") && strstr(bciwc_line3," error=0"));
        assert(engine3.bciwc.state==1 && engine3.render3d_qualified && !locked3 && !prepared3);
        assert(size_of(BCIWC_SUPER_KEY) && !size_of(THREE_KEY) && claimed3==released3 && !page_live3);
        puts("fx-bciwc round 2: SuperSavage probe call site: the step runs after the probe (result=on, not deferred), attempt open, 3D admitted PASS");
        goto teardown;
    }
    if (variant3==41) {
        assert(fullsize_calls3==3 && optional_calls3[1]==3 && paced_yields3<400 && now3<SAVAGE3D_PROBE_TOTAL_US);
        printf("paced checkpoints: 36000 windows plus production preparation, yields=%u elapsed_us=%llu PASS\n",
            paced_yields3,(unsigned long long)now3);
    }
    if (variant3==42) assert(cost_queries3);
    if (variant3==48) assert(delayed_begin);
    if (variant3==53) assert(cost_parts3==12);
    if (variant3>=49 && variant3<=56) assert(now3>SAVAGE3D_PROBE_TOTAL_US);
    if (variant3==45 || variant3==46) assert(!savage3d_owner_prepare(42));
    if (argc==3 && !agp_open_fault3) {
        assert(page_failures3==1 && !page_live3 && !page_bytes3 &&
            !locked3 && !prepared3 && !quarantined3 && claimed3==released3 && !size_of(THREE_KEY));
        if (fail_page3<6) assert(!prepare_ok3 && !minimum_started3 && !engine3.render3d_qualified);
        else assert(prepare_ok3 && minimum_started3 && engine3.render3d_qualified);
        printf("probe page failure index=%u scratch/fullsize/reference cleanup PASS\n",fail_page3);
        goto teardown;
    }
    if (variant3==2 || variant3==5 || variant3==11 || variant3==14) {
        assert(minimum_started3 && claimed3==released3 && !quarantined3 && !page_live3);
        /* fx-savprobe2 (trial machine, upd13e boot 120 kept a BEGIN): an
         * attempt that qualifies clears an earlier attempt's BEGIN, or 3D
         * would carry the retained record on every later boot. */
        if (variant3==2) assert(engine3.render3d_qualified && !size_of(THREE_KEY));
        puts("Retained/unavailable marker is diagnostic: engine minimum attempted, no hardware quarantine PASS");
        goto teardown;
    }
    if (variant3>=66) {
        if (variant3==71) assert(bookkeeping_rebind71);
        assert(observed3 && observed3->qualified && engine3.render3d_qualified &&
            minimum_total3==1 && !quarantined3 && claimed3==released3 && !page_live3);
        if (variant3>=67 && variant3<=69) assert(marker_diagnostics3);
        struct render3d_service *client=calloc(1,sizeof(*client)); assert(client);
        struct render3d_host host={.alloc=owner_alloc3,.free=owner_free3,.now_us=clock_engine3};
        unsigned io_before=step, minimum_before=minimum_total3, packets_before=packets3;
        /* The img54 sequence: qualified boot, desktop revoke, firmware mode
         * transition/reset, restore/2D activation, repeated GL QUERY/OPEN.
         * Retained/CLEAR -205 is diagnostic; no persistence is needed here. */
        /* fx-savage16: Quake III's r_mode/r_colorbits table beyond the three
         * probe sizes, 16 and 32 bpp (the trial machine's 512x384x16 first). */
        static const struct { uint32_t w,h,bpp; } modes73[8]={{512,384,16},{320,240,16},{400,300,32},
            {1024,768,16},{800,600,16},{640,480,32},{960,720,16},{1024,768,32}};
        for (unsigned cycle=0;cycle<8;cycle++) {
            assert(!savage3d_owner_stop(&engine3));
            fb3.width=cycle%2 ? 1024 : 640; fb3.height=cycle%2 ? 768 : 480;
            fb3.bpp=cycle%3 ? 32 : 16;
            if (mesa_variant3()) { fb3.width=modes73[cycle].w; fb3.height=modes73[cycle].h; fb3.bpp=modes73[cycle].bpp; }
            wc3=variant3==83 && fb3.width==1024 && fb3.bpp==32;   /* fx-anim3d round 2 */
            fb3.pitch=fb3.width*(fb3.bpp/8);
            fb3.size=fb3.pitch*fb3.height; fb3.generation++;
            engine3.width=fb3.width; engine3.height=fb3.height; engine3.rows=2048;
            heap_first3=(fb3.size+4095)&~4095u;
            /* Exactly the later storage failure cannot affect admission.
             * fx-savageagp: an agp=1 client writes its durable attempt
             * marker at open (74-76 keep the volume writable; a read-only
             * volume keeps AGP off, checked in 75's last cycle). */
            volume.readonly=!((variant3>=74 && variant3<=78) || both3() || variant3==81 || q3exit3() || variant3==92) || (variant3==75 && cycle==7);
            uint64_t started=now3;
            savage3d_boot_diagnostic(&engine3,&fb3);
            if (variant3==72 && cycle%2==0) {
                /* fx-q3native, the img55 trial sequence. The generation just
                 * reported is the desktop restored after a DOS full-screen
                 * session: no 3D client consumes its revalidation request.
                 * The Quake III lease then switches to a new generation and
                 * the game's DRM_OPEN (wglMakeCurrent) arrives while that
                 * lease's 2D activation still holds the display (accel
                 * marker_write 1.58 s on the trial machine). The stale
                 * request used to skip the mode_ready wait and answer
                 * -ENODEV (then -EACCES from a backend-less service): the
                 * legacy encoder for the whole session. Now the client
                 * waits for the activation and nominates the cached rebind. */
                assert(!savage3d_owner_stop(&engine3)); fb3.generation++;
                busy72=3; prepares3=0; uint64_t before=now3;
                assert(!savage3d_owner_prepare(fb3.generation));
                assert(!busy72 && prepares3==3 && now3-before==3000 && engine3.render3d_qualified && !prepared3);
                started=now3;
            }
            if (variant3==72 && cycle%2==1) {
                /* The lease's own request whose display pin is still taken
                 * (2D marker clear, another pin): the client waits for the
                 * pin in the same bound; a pin never freed times out. */
                if (cycle==1) {
                    busy72=UINT32_MAX; uint64_t before=now3;
                    assert(savage3d_owner_prepare(fb3.generation)==-ETIMEDOUT);
                    assert(now3-before>=SAVAGE3D_MODE_READY_US && now3-before<=SAVAGE3D_MODE_READY_US+2000 &&
                        !prepared3 && !engine3.render3d_qualified);
                    busy72=0; started=now3;
                    /* fx-q3lease3, the upd9 trial sequence: the boot probe's
                     * 3D BEGIN outlived its storage deadline, the retained
                     * marker refused the lease mode's 2D activation, and the
                     * game's QUERY/OPEN each waited the whole 2 s bound
                     * (mode_ready -110, Mesa open refused after 6 s, grey
                     * screen). A refused mode answers at once. */
                    busy72=UINT32_MAX; refused72=true; before=now3;
                    assert(savage3d_owner_prepare(fb3.generation)==-ENODEV);
                    assert(now3-before<=2000 && !prepared3 && !engine3.render3d_qualified);
                    refused72=false; busy72=0; started=now3;
                }
                busy72=3; prepares3=0; uint64_t before=now3;
                assert(!savage3d_owner_prepare(fb3.generation));
                assert(!busy72 && prepares3==3 && now3-before==3000 && engine3.render3d_qualified && !prepared3);
            }
            assert(!savage3d_owner_attach(client,&host,fb3.generation));
            assert(!worker3 && !prepared3 && now3-started<=SAVAGE3D_MODE_READY_US);
            for (unsigned q=0;q<4;q++) assert(!savage3d_owner_prepare(fb3.generation));
            if (mesa_variant3()) mesa_mode73(client);
            if (finished85) {
                free(client);
                if (agp_open_fault3) goto teardown;
                if (variant3==87)
                    puts("fx-glqual: upd12p order at 800x600x16: game 1's exit owes its END, the desktop's activation writes it and leaves "
                        "a stale revalidation request; game 2's QUERY before its lease's 2D activation: the worker's attach answers at once "
                        "(-ENODEV, no wait, no pin) while admission_pending says transient; the lease's activation report and the worker's "
                        "refresh admit the cached layout (no probe I/O), then not pending; a refused mode is no pending admission PASS");
                else if (variant3==85)
                    puts("fx-q3exit: the trial's Quake III closes at 800x600x16: stop first (the reap inside its close neither re-enters "
                        "nor quarantines; stop clean, claims released; round 2: no marker I/O under the presenter, the END owed and written "
                        "by the next activation), reap first (the stop inside its close refused EBUSY without re-entry, the revoke's retry "
                        "clean); round 2: a quarantine from a refused close alone re-qualified at the next mode (owed END written by the next "
                        "game open), a fault keeps 3D off with the claims released and attempt markers retained PASS");
                else
                    puts("fx-q3exit round 2: a 3D fault during the game at 800x600x16: device lost, both savage-3d claims quarantined; "
                        "the stop takes them back through the registry's takeover (exact ranges, fresh generations) and ends them, "
                        "nothing left over the desktop's 1024x768x32 framebuffer; service retained, 3D off for the boot PASS");
                goto teardown;
            }
            unsigned context;
            assert(!render3d_create_context(client,7,R3D_HARDWARE_REQUIRED,&context));
            assert(!render3d_destroy_context(client,7,context));
            assert(!render3d_close(client));
            /* A revoke/restore can also retain the display generation. */
            assert(!savage3d_owner_stop(&engine3));
            savage3d_boot_diagnostic(&engine3,&fb3);
            assert(!savage3d_owner_attach(client,&host,fb3.generation));
            assert(!render3d_close(client));
            /* Variant 73's Mesa clients clear and guard their heaps. */
            assert(minimum_total3==minimum_before && (mesa_variant3() ? true : (step==io_before && packets3==packets_before)) &&
                engine3.render3d_qualified && claimed3==released3 && !quarantined3);
        }
        free(client);
        if (variant3==70) {
            /* A genuinely timed-out stream has already taken CR66 reset.
             * Its idle proof contains the old jobs; the service stays lost. */
            engine3.render3d_hang=engine3.render3d_reset=true;
            engine3.hang_status=0x07400000;
            savage3d_backend()->quarantine(observed3);
            assert(observed3->lost && observed3->contained && !engine3.render3d_qualified);
            savage3d_boot_diagnostic(&engine3,&fb3);
            assert(fault_messages3==1 && savage3d_owner_prepare(fb3.generation)==-ENODEV);
            savage3d_boot_diagnostic(&engine3,&fb3);
            assert(fault_messages3==1 && !worker3);
        }
        if (variant3==100) puts("fx-hllight Part 2: the fold through the production owner at all eight modes (review r1 finding 1 cases 1-5, section 6 step 8) PASS");
        if (variant3==73) puts("fx-savage16: every mode the heap admits opens the complete Mesa driver after the 2026-11-10 minimum (512x384x16, 320x240x16, 400x300x32, 960x720x16, ...), RGB565 with D16 as upstream zpp=cpp, texture heap = what the planes leave, budgets at the mode's own bpp PASS");
        if (variant3==75) puts("fx-agpport: agp=1 with no AGP bridge: one bring-up attempt, every mode opens Mesa on the card heap only PASS");
        if (variant3==76) puts("fx-savageagp: AGP fallback preserves settings; healthy close permits a new bridge attempt across all eight modes PASS");
        if (variant3==77) puts("fx-q3cpu round 6: agp=0, shadow=auto: the DRI shadow status page as upstream on a PCI bus (driver load once, page once per boot), every client under the durable shadow attempt, cleared by its clean close PASS");
        if (variant3==78) puts("fx-q3fps: shadow fallback preserves settings; healthy close enables the page across all eight modes PASS");
        if (variant3==79) puts("fx-q3cpu round 6: shadow=0 (X Option ShadowStatus off): no driver load, no marker, no page PASS");
        if (variant3==81) puts("fx-q3cpu round 6: a shadow attempt left by an earlier client of this boot with the page on: fallback, upstream's off program busy once (page=busy) and retried by the next client, registers for the rest of the boot PASS");
        if (variant3==80) puts("fx-q3fps: combined AGP/shadow fallback and healthy retry across all eight modes, settings preserved PASS");
        if (variant3==82) puts("fx-q3fps: both fallbacks after a DISPLAY3D change, all eight modes and user switches preserved PASS");
        if (variant3==74) puts("fx-agpport: every mode opens Mesa with a 16 MiB AGP texture heap (SAVAGEDRIAgpInit once per boot, 1x, per-client alloc/bind, idle-proven uploads, free at close) beside the card heap PASS");
        if (variant3==72) puts("fx-q3native: game DRM_OPEN during the lease's 2D activation after a stale desktop revalidation waits and nominates the lease generation; busy lease pin waited, bounded timeout PASS");
        puts("fx-3dgate: functional boot, eight lease/mode/reset cycles, repeated QUERY/OPEN, no raster/marker I/O, bounded admission; timeout quarantines with reset message PASS");
        goto teardown;
    }
    bool admitted=variant3==21 || variant3==22 || variant3==23 || variant3==24 || variant3==25 || variant3==26 ||
        variant3==28 || variant3==29 || variant3==37 || variant3==38 || (variant3>=39 && variant3<=56) || variant3==61 || variant3==62 || variant3==63 || variant3==64 || variant3==65;
    assert(!locked3 && !prepared3 && engine3.render3d_qualified==admitted);
    if (variant3==62) {
        /* Nine preparations (three modes, full-size, D24/S8, RGB565), each
         * with the T23's 30 slow yields, and no optional gate refused. */
        assert(prepares62==9 && max_prepare_yields62==30 && !refusals62);
        puts("fx-t34 img34: gate preparation yields are scheduler latency, not a hardware phase overrun PASS");
    }
    if (variant3==64) {
        assert(contended64==1 && deferred64==1 && retry_sleeps64==1 && results64==2);
        puts("fx-t34 863c29ad: contended minimum overrun clears the marker, deferred and retried once, qualified PASS");
    }
    if (variant3==63) {
        assert(minimums63>=1 && minimum_yields63>=1);
        printf("fx-t34 528d22de: minimum-phase yields are scheduler latency, not engine time (%u yields) PASS\n",minimum_yields63);
    }
    if (variant3==21) {
        assert(prepare_ok3 && minimum_started3 && !page_live3);
        puts("bounded heap: background prepare reached minimum; page scratch fully released PASS");
    }
    if (variant3==9) assert(!prepare_ok3 && !minimum_started3 && !page_live3);
    if (!engine3.quarantined) assert(!page_live3);
    /* Every marker operation reached the real block-request conversion. */
    assert(!commits || marker_checks3);
    if (claimed3) assert(reserves3==2);
    /* Every variant stops before the first BCI command, except those that
     * now reach it (fx-savage3d2: no MM850C write stops them in phase 2). */
    bool commands=variant3==10 || variant3==17 || variant3==18 || variant3==19 || (variant3>=30 && variant3<=36);
    assert(commands ? packets3>0 : !packets3);
    if (variant3==0) assert(!logs3 && !claimed3 && !commits);
    else if (variant3==1 || variant3==3 || variant3==8 || variant3==12 || variant3==13 || variant3==20) assert(!claimed3 && !commits && !stores3);
    else if (admitted) {
        /* Variant 21: the default census refuses the full-size scratch in
         * preflight (-ENOMEM); the restored minimum stays admitted. Variant
         * 23: a clean optional refusal does not stop the other gate. */
        /* fx-t34 variant 64: the contended minimum's marker cycle, then the
         * retry's own cycle (two BEGIN/CLEAR pairs, two claim pairs). */
        unsigned cycles=variant3==64 ? 2 : 1;
        assert(claimed3==2*cycles && released3==2*cycles && !quarantined3 && !stores3 && !size_of(THREE_KEY) &&
            commits==2*cycles && truncates==cycles && engine3.active && !engine3.quarantined);
        if (variant3==26 || variant3==51) {
            /* Total overrun in the first D24/S8 gate: only that gate is
             * refused, no further gate starts, the 640x480 full-size target
             * is kept and the marker CLEAR still had its 1 s reserve. */
            assert(fullsize_calls3==1 && !optional_calls3[0] && optional_calls3[1]==1 && optional_refusals3==1);
        } else if (variant3==65) {
            /* Owner decision 2026-11-10: no oracle runs, three trusted targets. */
            assert(!fullsize_calls3 && !optional_calls3[0] && !optional_calls3[1] && trusted65==3);
            puts("owner decision 2026-11-10: the minimum qualifies 640x480, 1024x768 and 800x600 without oracle gates PASS");
        } else {
            assert(fullsize_calls3==3);
            assert(optional_calls3[0]==3 && optional_calls3[1]==3);
            assert(d24_logs3==9 || variant3==22 || variant3==50); /* prepare begin/end, result */
            if (variant3==22 || variant3==50) assert(optional_refusals3==3);
        }
    }
    else if (variant3==57 || variant3==58) {
        /* fx-t26 lead decision (T23 img26 BOOT1 333-335): a genuine hang in
         * the first optional gate. No further optional gate; the marker is
         * cleared, so 3D is off for this boot only; one engine_hang record. */
        struct display_3d_report report; savage3d_qualification_report(&report);
        assert(fullsize_calls3==1 && !optional_calls3[0] && !optional_calls3[1]);
        assert(!size_of(THREE_KEY) && commits==2 && truncates==1 && !strcmp(report.marker,"clear"));
        assert(strstr(hang_record3,"[3d] engine_hang gate=fullsize width=640 height=480 phase=3 status=07400000") &&
            strstr(hang_record3,"scope=boot marker=clear recovery=render3d_fault"));
        if (variant3==57) {
            assert(strstr(hang_record3,"reset=ok reset_error=0 minimum=kept"));
            assert(!strcmp(report.result,"requalify") && !strcmp(report.reason,"engine_hang_reset") &&
                !report.qualified && !report.lost && report.error==-EAGAIN);
            assert(claimed3==2 && released3==2 && !quarantined3 && !observed3->lost && !observed3->refused);
            /* The bounded 2D recovery's stop keeps the raster evidence; its
             * activation clears the hang (savage2d start_chip_config). */
            assert(!savage3d_owner_stop(&engine3));
            engine3.quarantined=false; engine3.active=true;
            engine3.render3d_hang=engine3.render3d_reset=engine3.render3d_fault=false;
            savage3d_boot_diagnostic(&engine3,&fb3); /* same mode generation: cached check only */
            assert(!worker3);
            worker_running3=true;
            assert(!savage3d_owner_prepare(42));
            worker_running3=false;
            savage3d_qualification_report(&report);
            assert(engine3.render3d_qualified && observed3->qualified && fullsize_calls3==1 &&
                !optional_calls3[0] && !optional_calls3[1] && !strcmp(report.result,"qualified") &&
                claimed3==released3 && !quarantined3 && !size_of(THREE_KEY));
            puts("img26 optional hang, reset proved idle: minimum kept, optional gates stopped, marker cleared, minimum re-validated after the 2D recovery PASS");
        } else {
            assert(strstr(hang_record3,"reset=failed reset_error=-5 minimum=disabled"));
            assert(!strcmp(report.result,"failed") && report.lost && quarantined3==2 && !released3);
            /* Off for this boot: no further attempt on this or a later mode. */
            engine3.quarantined=false; engine3.active=true;
            unsigned logs=logs3; savage3d_boot_diagnostic(&engine3,&fb3);
            fb3.generation++; savage3d_boot_diagnostic(&engine3,&fb3); fb3.generation--;
            assert(logs3==logs && !worker3);
            puts("img26 optional hang, reset failed: 3D disabled for this boot only (marker cleared), resources retained PASS");
        }
    }
    else if (variant3==59 || variant3==60) {
        /* fx-t29 (T23 img29) with the lead decision on review item 6. */
        struct display_3d_report report; savage3d_qualification_report(&report);
        assert(fullsize_calls3==1 && !optional_calls3[0] && !optional_calls3[1]);
        assert(!size_of(THREE_KEY) && !strcmp(report.marker,"clear") && !strcmp(report.result,"requalify") &&
            !strcmp(report.reason,"engine_hang_ge") && !report.lost && report.error==-EAGAIN);
        assert(strstr(hang_record3,"[3d] engine_hang gate=fullsize width=640 height=480 phase=4 status=07e00000 reset=ge reset_error=-5 minimum=kept scope=boot marker=clear"));
        assert(strstr(stream_record3,"[3d] stream gate=fullsize width=640 height=480 stage=feed words=2828/7168 commands=101 windows=1 closed=0 reads=3312 max_gap_us=21 us=20004 raw=07c00000 event=012b/0000012a error=-5"));
        /* Claims, cache and evidence kept; nothing written back yet. */
        assert(claimed3==2 && !released3 && !quarantined3 && observed3->ge_pending && power3==0x3f17);
        /* Audit (directive item 1, second point): after this refusal no
         * client reaches the engine. No packet left the owner after the
         * hang; a GL query/attach is refused; no attempt is scheduled while
         * the 2D engine is still contained. */
        unsigned packets=packets3,logs=logs3;
        assert(savage3d_owner_prepare(42)==-ENODEV && !engine3.render3d_qualified && packets3==packets);
        savage3d_boot_diagnostic(&engine3,&fb3);
        assert(logs3==logs && !worker3 && observed3->ge_pending);
        /* The 2D stop of the 3D-only containment is not refused; the claims
         * stay with this owner until the engine proves idle. */
        assert(!savage3d_owner_stop(&engine3) && !lost_record3[0] && !stop_record3[0] && !released3);
        /* The 2D recovery: strict idle and BCI self-test passed. */
        engine3.quarantined=false; engine3.active=true; engine3.cpu_safe=true;
        engine3.render3d_hang=engine3.render3d_fault=engine3.ge_idle=false;
        savage3d_boot_diagnostic(&engine3,&fb3);
        assert(strstr(cleanup_record3,"[3d] engine_hang_cleanup result=0 dirty=7 claims=-1/-1 minimum=revalidate"));
        /* Claims and cache released; no 3D register written without the
         * re-run's durable marker. */
        assert(power3==0x3f17 && released3==2 && !quarantined3 && !observed3->ge_pending && worker3);
        /* A real-fault requalification is queued. QUERY never executes it
         * or waits for it on the game-start path. */
        unsigned sleeps=client_sleeps3, calls=minimum_total3;
        assert(savage3d_owner_prepare(42)==-EAGAIN && client_sleeps3==sleeps && minimum_total3==calls);
        worker_running3=true; worker3(0); worker_running3=false;
        worker_task3.state=T_ZOMBIE; savage3d_desktop_presented(42);
        int prepared=savage3d_owner_prepare(42);
        savage3d_qualification_report(&report);
        /* Given back first, under the marker, on the re-initialised engine. */
        assert(power3==0x3f00 && !regs30[0x48c40/4] && !quarantined3);
        if (variant3==59) {
            assert(!prepared && engine3.render3d_qualified && observed3->qualified && !strcmp(report.result,"qualified") &&
                claimed3==released3 && !quarantined3 && !size_of(THREE_KEY));
            puts("img29 full-size hang, reset leaves 07c00000: minimum kept, registers given back after the 2D recovery, minimum re-run and admitted PASS");
        } else {
            assert(prepared && !engine3.render3d_qualified && !strcmp(report.result,"refused"));
            logs=logs3; fb3.generation++; savage3d_boot_diagnostic(&engine3,&fb3); fb3.generation--;
            assert(logs3==logs+1 && !worker3); /* deferred fault message */
            puts("img29 full-size hang, re-run minimum fails: 3D off for this boot only PASS");
        }
    }
    else if (variant3==27) {
        /* An overrun without a restored, idle engine is not contained: no
         * further gate, claims quarantined and the marker retained. */
        assert(engine3.quarantined && !engine3.active && quarantined3==2 && !released3 &&
            size_of(THREE_KEY)==14 && commits==1 && !truncates);
        assert(fullsize_calls3==1 && !optional_calls3[0] && optional_calls3[1]==1);
    }
    else if (variant3==7) {
        /* fx-accellost (T23 74f361b1, phase 1, packets 0), fx-savage3d: a
         * dead (all-ones) MMIO window is refused at the first register the
         * job must restore (MM48C40), before the first write. The 2D engine stays
         * active, claims and cache return, the marker clears; nothing is
         * quarantined, so the later 2D stop and cursor are unaffected. */
        assert(refusals7==1 && !engine3.quarantined && engine3.active && engine3.cpu_safe && !quarantined3 &&
            claimed3==2 && released3==2 && !stores3 && !size_of(THREE_KEY) && commits==2 && truncates==1 &&
            engine3.rows==2048);
        assert(!savage3d_owner_stop(&engine3) && !lost_record3[0] && !stop_record3[0]);
        /* A new mode does not repeat a deterministic read-only refusal (a new
         * probe here would create a second worker and abort). */
        fb3.generation++; unsigned logs=logs3; savage3d_boot_diagnostic(&engine3,&fb3);
        assert(logs3==logs); fb3.generation--;
        puts("all-ones MMIO window: clean refusal naming MM48C40 before any write, 2D kept, stop accepted, once per boot PASS");
    }
    else if (variant3>=30 && variant3<=36 && variant3!=34) {
        /* fx-savage3d2: a contained minimum failure is a refusal. The 2D
         * engine stays active and unquarantined, MM48C24 is back to the
         * firmware value, claims and cache return, the marker clears, the
         * 2D stop is accepted and no other mode probes again this boot. */
        unsigned diagnostics=variant3==31 || variant3==33 || variant3==35 ? 1 : 2;
        assert(diagnostics30==diagnostics);
        if (variant3==30) assert(sweep_summaries3==1 && sweep_lines3==14 && sweep_states3==14 && sweep_pixels3==56);
        else assert(!sweep_lines3 && !sweep_states3 && !sweep_pixels3);
        if (variant3>=31) assert(diagnostic_expired && optional_refusals3==1);
        if (variant3==33 || variant3==36) assert(diagnostic_read_checks==3);
        assert(refused30==1 && steps30>=10 && minimum_pixels30==1 && layouts30==1 &&
            minimum_states30==2 && minimum_vertices30==3 && !engine3.quarantined && engine3.active && engine3.cpu_safe &&
            !engine3.render3d_qualified && !quarantined3 && claimed3==2 && released3==2 &&
            !size_of(THREE_KEY) && commits==2 && truncates==1 && engine3.rows==2048 && !power3);
        assert(samples30==4 && pixels30==16 && states30==5 && vertices30==6 && results30==1);
        assert(!savage3d_owner_stop(&engine3) && !lost_record3[0] && !stop_record3[0]);
        fb3.generation++; unsigned logs=logs3; savage3d_boot_diagnostic(&engine3,&fb3);
        assert(logs3==logs); fb3.generation--;
        puts("contained minimum failure: refused, 2D engine kept, MM48C24 restored, marker cleared, claims/cache returned, once per boot PASS");
    }
    else if (variant3==34) {
        assert(diagnostic_expired && engine3.quarantined && !engine3.active && !engine3.cpu_safe &&
            quarantined3==2 && !released3 && size_of(THREE_KEY)==14 && !truncates);
        puts("diagnostic hardware timeout without idle proof: fault and retained marker PASS");
    }
    else if (variant3==10 || variant3==18 || variant3==19 || variant3==17) {
        assert(engine3.quarantined && !engine3.active && quarantined3==2 && !released3 &&
            size_of(THREE_KEY)==14 && stores3==4 && packets3==1);
        /* MM48C24 (S3 clock) plus three before-clear tile writes, all
         * verified/restored; the first BCI command then fails without idle proof.
         * fx-accellost (c): the minimum phase failed after its first write
         * (device lost). The owner still refuses while 2D idle is unproven;
         * once the 2D stop's sync or bounded reset proves it, the stop is
         * accepted and the lost claims stay quarantined. */
        assert(savage3d_owner_stop(&engine3)==-EIO && strstr(stop_record3,"reason=device-lost"));
        assert(!offers3 && !takeovers3 && quarantined3==2 && !released3);
        engine3.cpu_safe=true;
        /* fx-q3exit round 2 (lead decision 2026-11-23 11:16 item 1): with
         * that proof the owner takes both quarantined claims back (the
         * registry's takeover offer, its exact ranges, fresh generations) and
         * ends them as CLAIMED rollbacks: no heap claim of a lost device
         * outlives the stop (a later mode's framebuffer). */
        assert(!savage3d_owner_stop(&engine3) && strstr(lost_record3,"stop state=lost-released ") &&
            strstr(lost_record3," claims=-1/-1 ") && strstr(lost_record3," retire_error=0") &&
            quarantined3==2 && released3==2 && offers3==2 && takeovers3==2 && !refused_offers3);
        for (unsigned i=0;i<claimed3;i++) assert(claims3[i].state==RS_RELEASED && claims3[i].generation>=1000);
        assert(!savage3d_owner_stop(&engine3) && strstr(lost_record3,"stop state=lost-retained ") &&
            strstr(lost_record3," claims=-1/-1 ") && released3==2 && takeovers3==2);
        if (variant3==19) assert(prepares3==4 && now3==3000);
        if (variant3==10) assert(registers10==5);
    }
    else {
        /* fx-t34: variant 15's first overrun is contention on an idle engine
         * (marker cleared, deferred). fx-savprobe2 (trial machine, upd13e
         * boot 120: the one retry of the boot overran while other tasks ran
         * at P_IDLE and kept the marker): every overrun that ends on a
         * restored, idle engine is contention, clears its marker and is
         * retried up to RETRIES15 times; the last one ends blocked with the
         * marker cleared, so the next mode or boot probes again. */
        unsigned attempts=variant3==15 ? 1+RETRIES15 : 1;
        assert(claimed3==2*attempts && released3==2*attempts && !quarantined3 && !stores3);
        if (variant3==2) assert(size_of(THREE_KEY)==14 && !commits && !truncates);
        if (variant3==6) assert(!size_of(THREE_KEY) && commits==2 && truncates==1);
        if (variant3==11) assert(size_of(THREE_KEY)==14 && commits==1 && !truncates);
        if (variant3==15) {
            /* each attempt: BEGIN (one commit) and CLEAR (truncate and commit) */
            assert(!size_of(THREE_KEY) && commits==2*attempts && truncates==attempts && engine3.active && !engine3.quarantined);
            assert(retry_sleeps15==RETRIES15);
            bool previous=true;
            assert(!display_attempt_marker(&storage,"3d-s3savage",0x5333,0x8c2e,0,false,&previous,0) && !previous);
        }
        if (variant3==16) {
            unsigned begins=1, clears=0;
            assert(size_of(THREE_KEY)==14 && commits==begins && truncates==clears && engine3.active && !engine3.quarantined);
            bool previous=false;
            assert(!display_attempt_marker(&storage,"3d-s3savage",0x5333,0x8c2e,0,false,&previous,0) && previous);
            assert(commits==begins && !stores3); /* next boot cannot retry */
        }
    }
    if (variant3==2) {
        /* Same production descriptor policy: an explicit retry clears only
         * this device's 2D and 3D attempt files, retaining another key. */
        static const struct display_driver declaration={.id="s3savage",
            .attempt_files={LEGACY_LEAF,"accel-3d-s3savage-5333-%04x.cfg"}};
        static const char other[]="C:/system/settings/accel-3d-s3savage-5333-8a22.cfg";
        put(other,"accel=attempt\n"); put(DISPLAY_RETRY_PATH,savage_request);
        bool retained=true; retry_mode=true;
        assert(!display_attempt_prepare(&storage,&declaration,&pci3,false,&retained));
        assert(!retained && !size_of(THREE_KEY) && size_of(other)==14);
    }
    if (variant3==23 && argc==2) {
        assert(observed3 && observed3->qualified && !observed3->lost && claimed3==released3);
        struct render3d_service *consumer=calloc(1,sizeof(*consumer)); assert(consumer);
        consumer->busy=consumer->admission=true; observed3->consumer=consumer;
        assert(savage3d_owner_stop(&engine3)==-EBUSY && !consumer->admission);
        assert(strstr(stop_record3,"reason=consumer-close error=-16") && strstr(stop_record3,"busy=1"));
        observed3->consumer=0; free(consumer); /* remove the synthetic busy consumer */
        engine3.cpu_safe=false;
        assert(savage3d_owner_stop(&engine3)==-EIO && strstr(stop_record3,"reason=engine-not-idle"));
        engine3.cpu_safe=true; engine3.event_pending=true;
        assert(savage3d_owner_stop(&engine3)==-EIO && strstr(stop_record3,"event_pending=1"));
        /* fx-accellost: a 2D quarantine with proven idle and a lost device
         * with proven idle no longer refuse the 2D stop (T23 74f361b1: every
         * later revoke failed EIO). Without the idle proof both still do. */
        engine3.event_pending=false; engine3.quarantined=true; stop_record3[0]=0;
        assert(!savage3d_owner_stop(&engine3) && !stop_record3[0]);
        engine3.quarantined=false; observed3->lost=true; engine3.cpu_safe=false;
        assert(savage3d_owner_stop(&engine3)==-EIO && strstr(stop_record3,"reason=device-lost") && strstr(stop_record3,"cpu_safe=0"));
        engine3.cpu_safe=true; engine3.quarantined=true; unsigned released=released3,quarantined=quarantined3;
        assert(!savage3d_owner_stop(&engine3) && strstr(lost_record3,"stop state=lost-retained") &&
            released3==released && quarantined3==quarantined);
        observed3->lost=false; engine3.quarantined=false; /* fresh synthetic proof; never reset production quarantine */
        assert(!savage3d_owner_stop(&engine3) && !engine3.render3d_qualified);
        observed3->qualified=engine3.render3d_qualified=true; /* Fresh fixture admission. */
        mesa_stop3();
        puts("Savage fullscreen shared owner: consumer busy, cached idle/event, idle quarantine/loss accepted, clean stop diagnostics PASS");
    }
    if (variant3==24 || variant3==25 || variant3==38 || variant3==61) {
        struct render3d_service *client=calloc(1,sizeof(*client)); assert(client);
        struct render3d_host h={.alloc=owner_alloc3,.free=owner_free3,.now_us=clock_engine3};
        for (unsigned mode=0;mode<4;mode++) {
            unsigned full_before=fullsize_calls3,format_before=optional_calls3[0]+optional_calls3[1];
            unsigned claims_before=claimed3,releases_before=released3;
            if (mode) {
                assert(!savage3d_owner_stop(&engine3));
                fb3.width=mode==1 ? 640 : 1024; fb3.height=mode==1 ? 480 : 768;
                fb3.bpp=mode==3 ? 16 : 32; fb3.pitch=fb3.width*(fb3.bpp/8); fb3.size=fb3.pitch*fb3.height;
                fb3.generation++; engine3.width=fb3.width; engine3.height=fb3.height; engine3.rows=2048;
                heap_first3=(fb3.size+4095)&~4095u;
                if (mode!=1) savage3d_boot_diagnostic(&engine3,&fb3);
                if (mode==1) assert(!engine3.render3d_qualified); /* prepare nominates it */
                worker_running3=true; /* short gate on display worker, no desktop-frame dependency */
            }
            int attach=savage3d_owner_attach(client,&h,fb3.generation);
            assert(!attach);
            worker_running3=false;
            assert(fullsize_calls3==full_before && optional_calls3[0]+optional_calls3[1]==format_before);
            struct ciuki_r3d_caps caps; render3d_backend_caps(client,&caps);
            assert(caps.max_width==fb3.width && caps.max_height==fb3.height && (caps.depth_formats&CIUKI_R3D_D24S8));
            assert(engine3.rows==2048 && claimed3-released3==0); /* query borrows nothing */
            /* A passing drawing-domain conflict at the first OPEN is retried
             * (1 ms sleeps), never a permanent software context. */
            take_busy3=variant3==24 && mode==0 ? 3 : 0;
            uint64_t before_open=now3;
            unsigned c[2]; assert(!render3d_create_context(client,7,R3D_HARDWARE_REQUIRED,&c[0]));
            assert(engine3.rows==engine3.height && claimed3-released3==2 && !take_busy3);
            if (variant3==24 && mode==0) {
                assert(now3-before_open==3000);
                puts("T23 first hardware OPEN: transient drawing-domain EBUSY retried 3 x 1 ms, reservation taken PASS");
            }
            assert(!render3d_create_context(client,7,R3D_HARDWARE_REQUIRED,&c[1]));
            assert(!render3d_destroy_context(client,7,c[0]) && claimed3-released3==2);
            return_busy3=variant3==24 && mode==0;
            bool deferred=return_busy3;
            assert(!render3d_destroy_context(client,7,c[1]) && claimed3==released3);
            if (deferred) {
                assert(engine3.rows==engine3.height);
                savage3d_boot_diagnostic(&engine3,&fb3);
                puts("T23 last-context cache return: passing presenter contention deferred and retried PASS");
            }
            assert(engine3.rows==2048);
            assert(observed3 && observed3->qualified && !observed3->lost && !size_of(THREE_KEY));
            printf("T23 owner mode=%ux%ux%u generation=%u heap_first=%u heap_bytes=%u texture=%u cached_rebind=%u claims=%u releases=%u PASS\n",
                fb3.width,fb3.height,fb3.bpp,fb3.generation,observed3->heap.first,observed3->heap.bytes,
                observed3->texture_bytes,mode!=0,claimed3-claims_before,released3-releases_before);
            assert(!render3d_close(client));
        }
        free(client);
    }
    if (variant3==61) {
        assert(minimum_calls3==1 && !yields61 && !revalidate_records61 && !size_of(THREE_KEY) &&
            claimed3==released3 && !quarantined3 && engine3.render3d_qualified);
        puts("img30 cached admission: no new minimum, yield or revalidation in any mode PASS");
    }
    if (variant3==37 || variant3==38) {
        assert(slow_dump_closed3 && slow_logs3==(variant3==37 ? 1u : 0u) &&
            slow_results3==1u && minimum_calls3==slow_results3);
        assert(!size_of(THREE_KEY) && claimed3==released3 && !quarantined3 &&
            engine3.active && !engine3.quarantined && !page_live3 && !prepared3);
        printf("slow diagnostic dump: %s, deadlines closed before logging, qualified, marker clear, claims/cache returned PASS\n",
            variant3==37 ? "first minimum 600 ms" : "cached minimum 51 ms/600 ms/5001 ms");
    }
    if (variant3==29) {
        assert(injected29 && retries29==1 && retry_sleeps29==1);
        puts("T23 first-boot contention: failed marker CLEAR retried after the display pin, qualified, marker cleared PASS");
    }
    if (variant3==28) {
        assert(deferred28==1 && retry_sleeps28==1 && results28==2);
        puts("T23 boot contention: prepare-phase budget overrun deferred, retried once after 10 s, qualified PASS");
    }
teardown:
    /* Destroy the emulated device/boot, then free all retained allocations.
     * This is fixture teardown, not a production quarantine-release path. */
    for (unsigned i=0;i<allocations_count3;i++) free(allocations3[i]);
    printf("owner marker/claim pre-write variant %u PASS\n",variant3); return 0;
}

/* Capture has its own complete VFS fixture; these variants keep it off. */
int vfs_mkdir(struct vfs_table *t,const char *path,uint8_t attr)
{ (void)t;(void)path;(void)attr;assert(false);return -EIO; }
