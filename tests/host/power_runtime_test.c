/* Production shutdown ordering: no register path bypasses the qualified owner.
 * The real power_source arbiter is included: ACPI and APM soft-off share it. */
#define POWER_HOST 1
#define POWER_HOST_RUNTIME 1
#define CIUKI_CPU_H
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <setjmp.h>
#include <ciuki/kernel.h>
#include <ciuki/mm.h>
#include <ciuki/process.h>
#include "security/subject_fixture.h"
static inline uint32_t irq_save(void) { return 0x200; }
static inline void irq_restore(uint32_t flags) { (void)flags; }
#define P2V(p) ((void *)(uintptr_t)(p))
#define V2P(p) ((uint32_t)(uintptr_t)(p))
#include <ciuki/storage.h>
#include <ciuki/reboot.h>
#include <ciuki/power_source.h>
static struct storage disk;
static struct process desktop;
static int sync_error, quiesce_error, off_error;
static bool qualified, setup_active, stop_on_sync_error;
static char order[32], durable[256], last[256];
static unsigned stages, checkpoints;
static unsigned maintenance_calls;
static bool maintenance_ending;
void dosvm_image_end_session(bool ending) __attribute__((weak));
void dosvm_image_end_session(bool ending)
{ maintenance_calls++; maintenance_ending=ending; }
bool setup_mode(void) { return setup_active; }
static jmp_buf reboot_return;
int power_devices_quiesce_terminal(void) __attribute__((weak));
int ata_power_quiesce(void) __attribute__((weak));
#include <ciuki/power_sleep.h>
void power_devices_refusal(struct power_refusal *) __attribute__((weak));
int power_devices_quiesce_preflight(struct power_refusal *) __attribute__((weak));
static void stage(char c) { assert(stages<sizeof(order)-1); order[stages++]=c; order[stages]=0; }
struct process *proc_current(void) { return &desktop; }
uint32_t supervisor_desktop_pid(void) { return 42; }
struct storage *storage_get(void) { return &disk; }
static int (*during_sync)(void);
static int nested_result;
/* fx-hlautorun: the refusing quiesce step and the preflight prediction. */
static struct power_refusal refusal, predicted;
static unsigned preflights;
static char before_sync[256];
static char history[4096];   /* tentative; defined below */
void power_devices_refusal(struct power_refusal *out) { *out=refusal; }
int power_devices_quiesce_preflight(struct power_refusal *out)
{
    assert(!disk.stopped); preflights++; *out=predicted; return predicted.error;
}
int storage_sync(void)
{
    /* The records written before the flush (fx-t34-reboot: the attempt
     * settle now logs between the preflight and the flush). */
    snprintf(before_sync,sizeof(before_sync),"%s",strstr(history,"[power] preflight") ? strstr(history,"[power] preflight") : last);
    stage('S');
    if (during_sync) { int (*nested)(void)=during_sync; during_sync=0; nested_result=nested(); }
    if (!sync_error || stop_on_sync_error) disk.stopped=true;
    return sync_error;
}
void net_shutdown(void) { assert(disk.stopped); stage('N'); }
void power_shutdown_display(void);
int power_devices_quiesce_terminal(void)
{
    assert(disk.stopped); power_shutdown_display();   /* as core/power_quiesce.c, after the DOS owner */
    net_shutdown(); stage('Q'); return quiesce_error;
}
/* Review 4, findings 3-5: the forced path's own ATA storage fence (terminal), the hard-PCI-reset-first reboot. */
static int ata_fence_result;
int ata_power_quiesce(void) { stage('A'); return ata_fence_result; }
/* Review 5, finding 1: the PCI-only reset; -ENOTSUP without a qualified bridge, -EIO when written and not taken. */
static int pci_reset_result;
int kernel_reboot_pci_only(void) { stage('H'); if (!pci_reset_result) longjmp(reboot_return,1); return pci_reset_result; }
/* fx-9b: the audio settings flush (a key-applied master to AUDIO.CFG) runs
 * before the storage flush, only while a test enables the stage. */
static bool audio_stage;
static int audio_error;
int audio_settings_flush(void) __attribute__((weak));
int audio_settings_flush(void) { assert(!disk.stopped); if (audio_stage) stage('A'); return audio_stage ? audio_error : 0; }
static bool provider_can_off(void *ctx) { (void)ctx; return qualified; }
static int provider_off(void *ctx)
{
    (void)ctx; /* every soft-off follows the latch, after S and the last N/Q */
    assert(stages>=3 && (order[0]=='S' || order[0]=='E' || !strncmp(order,"AS",2)) && strstr(order,"NQ") && !power_source_orderly_shutdown(0));
    stage('P'); return off_error;
}
static char history[4096];   /* fx-hlautorun: every record since reset() */
void klog(const char *fmt, ...)
{
    va_list ap; va_start(ap,fmt); vsnprintf(last,sizeof(last),fmt,ap); va_end(ap);
    size_t n=strlen(history); if (n+strlen(last)+2<sizeof(history)) { strcat(history,last); strcat(history,"\n"); }
}
void reboot_plan_report(void) { klog("[power] reset plan=fixture attempts=serial-only"); }
int blackbox_checkpoint(void) { checkpoints++; strcpy(durable,last); return 0; }
__attribute__((noreturn)) void kernel_reboot(void) { stage('R'); longjmp(reboot_return,1); }
/* T23 c42f556e forced actions: a scripted clock and bounded flush worker. */
static uint64_t fake_ms;
static unsigned force_flushes;
static int force_flush_result; /* -EAGAIN: never completes */
uint64_t deadline_after_ms(uint32_t ms) { return fake_ms + ms; }
bool deadline_passed(uint64_t deadline) { return fake_ms >= deadline; }
void task_sleep_ms(uint32_t ms) { fake_ms += ms; }
int storage_sync_bounded(uint64_t end)
{
    if (!force_flushes++) stage('F');
    (void)end; return force_flush_result;
}
/* fx-acpioff: the ACPI S5 register fallback as power.c sees it (weak in
 * power.c; strong here). It must only ever run after a latch. */
static bool s5_qualified;
static int s5_result=-EIO;
static unsigned s5_offs, s5_forced_offs;
bool power_s5_fallback_qualified(void) { return s5_qualified; }
const char *power_s5_fallback_state(void) { return s5_qualified ? "available" : "s5"; }
int power_s5_fallback_off(bool forced)
{
    assert(!power_source_orderly_shutdown(0) || power_source_emergency_stopped());
    stage('X'); s5_offs++; if (forced) s5_forced_offs++; return s5_result;
}
/* fx-t34-reboot: the shutdown stage records, the restart watchdog, the
 * display stop of a restart and the acceleration-attempt settle, as
 * power.c sees them (weak there; recorded here, outside order[]). */
static unsigned watchdog_arms, watchdog_ms, reports;
static char watchdog_after[32];
static unsigned attempt_latch, attempt_releases, fbdev_latch, busy_polls, busy_until;
static char latch_before[32];
void display_attempt_shutdown(bool) __attribute__((weak));
unsigned display_attempts_open(void) __attribute__((weak));
void fbdev_attempts_shutdown(bool) __attribute__((weak));
bool fbdev_attempts_busy(void) __attribute__((weak));
void fbdev_attempts_settle(bool, uint32_t) __attribute__((weak));
int fbdev_power_stop(uint32_t) __attribute__((weak));
void power_watchdog_arm(uint32_t ms) { watchdog_arms++; watchdog_ms=ms; snprintf(watchdog_after,sizeof(watchdog_after),"%s",order); }
void power_previous_shutdown_report(void) { reports++; }
static unsigned display_stops;
int fbdev_power_stop(uint32_t ms) { assert(ms==2000 && disk.stopped); display_stops++; return -EIO; }
void display_attempt_shutdown(bool on)
{
    if (on) { attempt_latch++; snprintf(latch_before,sizeof(latch_before),"%s",order); assert(!disk.stopped); }
    else attempt_releases++;
}
unsigned display_attempts_open(void) { return 1; }
void fbdev_attempts_shutdown(bool on) { if (on) fbdev_latch++; }
bool fbdev_attempts_busy(void) { return ++busy_polls<busy_until; }
/* fx-sshfix round 2: the system power request learns the desktop's own sleep. */
static unsigned slept_calls; static uint32_t slept_action; static int32_t slept_result; static const struct process *slept_caller;
#include <ciuki/power_system.h>
void power_system_slept(const struct process *caller, uint32_t action, int32_t result)
{ slept_calls++; slept_caller=caller; slept_action=action; slept_result=result; }
/* fx-sshfix round 3: a saved power.cfg moves the /dev/session power serial. */
#include <ciuki/session_events.h>
static unsigned session_power_signals;
void session_event_signal(enum session_source source) { if (source == SESSION_POWER) session_power_signals++; }
/* fx-q3cpu round 8: the drivers' runtime attempts end at the settle, after
 * the busy wait and before the flush (storage running); a refusal begins
 * them again. */
static unsigned settle_ends, settle_resumes, settle_polls;
static uint32_t settle_bound;
void fbdev_attempts_settle(bool shutdown, uint32_t bound_ms)
{
    assert(!disk.stopped && bound_ms>0);
    if (shutdown) { settle_ends++; settle_bound=bound_ms; settle_polls=busy_polls; assert(attempt_latch && fbdev_latch); }
    else settle_resumes++;
}
/* fx-hangdiag2: the watchdogs of core/hangdiag.c as power.c sees them (weak
 * there): which end states stop them, and after which stage. */
static unsigned hd_stops, hd_shutdowns;
static char hd_stop_why[16], hd_stop_after[32], hd_shutdown_after[32];
static bool hd_shutdown_off;
void hangdiag_stop(const char *why)
{
    hd_stops++; snprintf(hd_stop_why,sizeof(hd_stop_why),"%s",why ? why : "");
    snprintf(hd_stop_after,sizeof(hd_stop_after),"%s",order);
}
void hangdiag_shutdown(bool off)
{ hd_shutdowns++; hd_shutdown_off=off; snprintf(hd_shutdown_after,sizeof(hd_shutdown_after),"%s",order); }
static void hd_reset(void) { hd_stops=hd_shutdowns=0; hd_stop_why[0]=hd_stop_after[0]=hd_shutdown_after[0]=0; hd_shutdown_off=false; }
#include "../../src/kernel/core/power_source.c"
#include "../../src/kernel/core/power.c"
/* A REBOOT that resets returns through reboot_return: POWER_RESET. */
#define POWER_RESET 1000
static int power_call(uint32_t action)
{
    if (setjmp(reboot_return)) return POWER_RESET;
    return power_syscall(action);
}
/* fx-ota review L5 (fails on d26633345, which flushed before storage):
 * netlog's final flush runs after the storage flush (S/F) and before the
 * network quiesce (N/Q, D), bounded to 1 s, on the orderly and forced paths. */
static char netlog_order[64];
static unsigned netlog_flushes;
static uint32_t netlog_bound;
int netlog_flush(uint32_t timeout_ms)
{
    snprintf(netlog_order, sizeof(netlog_order), "%s", order); netlog_flushes++; netlog_bound = timeout_ms;
    return 0;
}
static void provide(enum power_source_kind kind)
{
    power_source_release(source.provider, false, 0);
    const struct power_source_ops ops = {.soft_off=provider_off, .can_off=kind == POWER_SOURCE_ACPI ? provider_can_off : NULL};
    assert(!power_source_reserve(kind, &ops) && !power_source_activate(kind));
}
static void t34_reset(void);
static void reset(void)
{
    t34_reset();
    disk=(struct storage){.ready=true}; desktop.pid=42;
    security_fixture_identity(&desktop,501,1,false,0); stages=checkpoints=0; audio_stage=false; audio_error=0;
    desktop.setup_capability=false; setup_active=false;
    power_progress=0; stopped=false; power_running=storage_flushed=false; power_requests=0;
    storage_flush_error=0; stop_on_sync_error=false;
    during_sync=0; nested_result=0; pci_reset_result=0;
    order[0]=durable[0]=last[0]=0; sync_error=quiesce_error=0; off_error=-EIO; qualified=true;
    s5_qualified=false; s5_result=-EIO; s5_offs=s5_forced_offs=0;
    power_refused_bits=0; refusal=predicted=(struct power_refusal){0}; preflights=0; before_sync[0]=history[0]=0;
    provide(POWER_SOURCE_ACPI);
}
/* fx-hlautorun (beta-img13 trial): the logon screen's power-off ended with
 * "Shutdown could not complete (error 16)" and no record of the refusing
 * device on the disk, because the storage flush closes BOOT.LOG first. */
static void test_refusal_component(void)
{
    const uint32_t refused=CIUKI_POWER_REFUSED_MASK|CIUKI_POWER_INSTANCE_MASK;
    /* The terminal quiesce names the stopped CD-ROM channel ata1. */
    reset(); quiesce_error=-EBUSY;
    refusal=(struct power_refusal){.component=CIUKI_POWER_COMPONENT_DISK,.instance=1,.error=-16};
    predicted=refusal;
    assert(power_syscall(CIUKI_POWER_OFF)==-ENOTSUP && !strcmp(order,"SNQ") && preflights==1);
    /* Logged before the flush, i.e. while BOOT.LOG is still written. */
    assert(strstr(before_sync,"preflight refusal expected stage=quiesce component=ata instance=1 error=-16"));
    assert(strstr(history,"shutdown refused stage=quiesce component=ata instance=1 error=-16"));
    int q=power_syscall(CIUKI_POWER_QUERY);
    assert(q>0 && (q&CIUKI_POWER_STOPPED) && !(q&CIUKI_POWER_UNCERTAIN));   /* past the durable flush: safe to turn off */
    assert(((uint32_t)q&refused)==(CIUKI_POWER_COMPONENT_DISK<<CIUKI_POWER_REFUSED_SHIFT|1u<<CIUKI_POWER_INSTANCE_SHIFT));
    /* No prediction: no preflight record; the refusal is still named. */
    reset(); quiesce_error=-EIO; refusal=(struct power_refusal){.component=CIUKI_POWER_COMPONENT_NETWORK,.error=-5};
    assert(power_call(CIUKI_POWER_REBOOT)==POWER_RESET && !strcmp(order,"SNQH") && !strstr(before_sync,"preflight"));
    assert(strstr(history,"point of no return: storage is stopped and the device stop failed (error -5); restarting anyway"));
    assert(((uint32_t)power_syscall(CIUKI_POWER_QUERY)&refused)==CIUKI_POWER_COMPONENT_NETWORK<<CIUKI_POWER_REFUSED_SHIFT);
    /* A storage refusal (EBUSY before any change) is named STORAGE and
     * replaced by the next attempt's outcome: here the provider's Off
     * returns, so PROVIDER. */
    reset(); sync_error=-EBUSY;
    assert(power_syscall(CIUKI_POWER_OFF)==-EBUSY && !strcmp(order,"S"));
    assert(((uint32_t)power_syscall(CIUKI_POWER_QUERY)&refused)==CIUKI_POWER_COMPONENT_STORAGE<<CIUKI_POWER_REFUSED_SHIFT);
    sync_error=0;
    assert(power_syscall(CIUKI_POWER_OFF)==-EIO && !strcmp(order,"SSNQP"));
    assert(((uint32_t)power_syscall(CIUKI_POWER_QUERY)&refused)==CIUKI_POWER_COMPONENT_PROVIDER<<CIUKI_POWER_REFUSED_SHIFT);
    /* A provider whose Off returned is named PROVIDER. */
    reset(); assert(power_syscall(CIUKI_POWER_OFF)==-EIO && !strcmp(order,"SNQP"));
    assert(((uint32_t)power_syscall(CIUKI_POWER_QUERY)&refused)==CIUKI_POWER_COMPONENT_PROVIDER<<CIUKI_POWER_REFUSED_SHIFT);
    /* No provider at all is the "safe to turn off" outcome, not a refusal. */
    reset(); qualified=false; assert(power_syscall(CIUKI_POWER_OFF)==-ENOTSUP);
    assert(!((uint32_t)power_syscall(CIUKI_POWER_QUERY)&refused));
    reset();
    puts("PASS power runtime fx-hlautorun: refusing component and channel in QUERY bits 8-23 and in the [power] record; preflight prediction logged before the flush; cleared by a new attempt");
}
/* f9 Setup authority: only Setup's capability holder in Setup mode, and it
 * takes the desktop's orderly path (flush, quiesce, latch, reset or soft-off). */
static void setup_caller(void) { reset(); desktop.pid=7; desktop.setup_capability=true; setup_active=true;
    security_fixture_identity(&desktop,0,0,true,CIUKI_SECURITY_ROLE_SETUP); }
static void test_setup_authority(void)
{
    reset(); desktop.pid=7; desktop.setup_capability=true;
    assert(power_syscall(CIUKI_POWER_QUERY)==3 && power_syscall(CIUKI_POWER_OFF)==-EPERM && !stages);
    reset(); desktop.pid=7; setup_active=true;
    assert(power_syscall(CIUKI_POWER_QUERY)==3 && power_syscall(CIUKI_POWER_REBOOT)==-EPERM && !stages);
    setup_caller(); assert(power_syscall(CIUKI_POWER_QUERY)==3 && !stages);
    assert(power_source_soft_off()==-EBUSY && !stages); /* no orderly proof yet */
    assert(power_syscall(CIUKI_POWER_OFF)==-EIO && !strcmp(order,"SNQP") && strstr(durable,"acpi soft-off"));
    assert(power_syscall(CIUKI_POWER_QUERY)&CIUKI_POWER_STOPPED);
    setup_caller(); provide(POWER_SOURCE_APM); assert(power_syscall(CIUKI_POWER_QUERY)==3);
    assert(power_syscall(CIUKI_POWER_OFF)==-EIO && !strcmp(order,"SNQP") && strstr(durable,"apm soft-off"));
    setup_caller(); qualified=false;
    assert(power_syscall(CIUKI_POWER_OFF)==-ENOTSUP && !strcmp(order,"SNQ") && strstr(durable,"safe to turn off"));
    for (unsigned action=1;action<=2;action++) {
        setup_caller(); sync_error=-EBUSY;
        assert(power_syscall(action)==-EBUSY && !strcmp(order,"S") && !disk.stopped);
        setup_caller(); quiesce_error=-EBUSY;
        assert(power_call(action)==(action==CIUKI_POWER_REBOOT ? POWER_RESET : -ENOTSUP) &&
               !strcmp(order,action==CIUKI_POWER_REBOOT ? "SNQH" : "SNQ"));
    }
    setup_caller(); if (!setjmp(reboot_return)) { (void)power_syscall(CIUKI_POWER_REBOOT); assert(0); }
    assert(!strcmp(order,"SNQR"));
    puts("PASS power runtime Setup authority: capability needs Setup mode, same flush/quiesce/latch path, ACPI and APM soft-off, reset");
}
/* fx-5: the T23 trial of image 9a60215f. The first flush met a transient
 * holder (EBUSY), the desktop retried 250 ms later: the second request runs
 * the whole sequence once. Completed stages are latched; a concurrent
 * request is refused without touching any stage. */
static int second_request(void) { return power_syscall(CIUKI_POWER_OFF); }
static void test_repeated_requests(void)
{
    reset(); sync_error=-EBUSY;
    assert(power_syscall(CIUKI_POWER_OFF)==-EBUSY && !strcmp(order,"S") && !disk.stopped);
    /* no UNCERTAIN: the session continues; fx-hlautorun: STORAGE refused */
    assert(power_syscall(CIUKI_POWER_QUERY)==(int)(3u|CIUKI_POWER_COMPONENT_STORAGE<<CIUKI_POWER_REFUSED_SHIFT));
    assert(strstr(durable,"storage flush failed: -16"));
    sync_error=0;
    assert(power_syscall(CIUKI_POWER_OFF)==-EIO && !strcmp(order,"SSNQP") && disk.stopped);
    assert(power_syscall(CIUKI_POWER_QUERY)&CIUKI_POWER_STOPPED);
    assert(strstr(history,"acpi soft-off returned error=-5") && power_requests==2);
    /* After the stopped latch a repeat goes straight to the provider. */
    assert(power_syscall(CIUKI_POWER_OFF)==-EIO && !strcmp(order,"SSNQPP"));
    /* fx-reboot-busy point of no return: a device stop that fails after
     * the durable flush ends a power off in "It is now safe to turn off
     * your computer" (STOPPED, ENOTSUP); storage is never flushed again. */
    reset(); quiesce_error=-EBUSY;
    assert(power_syscall(CIUKI_POWER_OFF)==-ENOTSUP && !strcmp(order,"SNQ"));
    assert((power_syscall(CIUKI_POWER_QUERY)&(CIUKI_POWER_STOPPED|CIUKI_POWER_UNCERTAIN))==CIUKI_POWER_STOPPED);
    assert(strstr(history,"point of no return: storage is durable and stopped") && strstr(history,"safe to turn off your computer"));
    quiesce_error=0;
    assert(power_syscall(CIUKI_POWER_OFF)!=0 && !strcmp(order,"SNQ"));
    /* A request arriving while one runs (here: inside its flush) is refused. */
    reset(); during_sync=second_request;
    assert(power_syscall(CIUKI_POWER_OFF)==-EIO && nested_result==-EBUSY && !strcmp(order,"SNQP"));
    assert(power_requests==1 && !power_running);
    reset(); during_sync=second_request; sync_error=-EBUSY;
    assert(power_syscall(CIUKI_POWER_REBOOT)==-EBUSY && nested_result==-EBUSY && !strcmp(order,"S") && !power_running);
    puts("PASS power runtime fx-5: EBUSY flush retried by a second request completes once (SSNQP), stages latched, stopped repeat goes to the provider, concurrent request refused; a device stop failing past the durable flush ends in the safe-to-turn-off state");
}
/* fx-reboot-busy (QEMU fx-ota end-to-end, image acaf5993): ciuki-reboot over
 * SSH met "[storage] shutdown busy drive=C holder=identity" (a running
 * program's open file) and the request was refused once, for good: the power
 * path ended no program and never retried. Now the end stage (E, here a
 * scripted proc/power_end.c whose pass removes the holder from a given
 * attempt on) runs before every flush attempt, at most three, with the
 * requester passed for its lineage; a refusal after the last attempt
 * releases the spawn gate and changes nothing. */
static bool end_stage;
static unsigned end_calls, end_released, end_clear_at, end_last_attempt;
static struct process *end_caller;
/* The stage itself (proc/power_end.c) is the storage harness's
 * (tests/host/fs/test_power_end.c); here power.c's side: one stage call
 * with the requester, each flush bounded by the remaining deadline handed to
 * storage_sync_within, release only before the point of no return. */
static uint32_t end_budgets[4]; static unsigned end_budget_count;
static uint32_t end_remaining=12000;
int storage_sync_within(uint32_t budget_ms)
{ if (end_budget_count<4) end_budgets[end_budget_count++]=budget_ms; return storage_sync(); }
int power_end_quiesce_storage(struct process *caller, int (*flush)(uint32_t))
{
    if (!end_stage) return flush(UINT32_MAX);   /* own bounds: the plain storage_sync */
    int e=0;
    for (unsigned attempt=1; attempt<=3; attempt++) {
        assert(!disk.stopped); stage('E'); end_calls++; end_caller=caller; end_last_attempt=attempt;
        if (end_clear_at && attempt>=end_clear_at) sync_error=0;   /* the holder ended */
        e=flush(end_remaining); end_remaining-=1000;
        if (e!=-EBUSY) break;
    }
    return e;
}
static char end_release_component[16]; static int end_release_error;
void power_end_release(int error, const char *component)
{ if (end_stage) { end_released++; end_release_error=error; snprintf(end_release_component,sizeof(end_release_component),"%s",component); } }
static int stop_storage(void) { disk.stopped=true; return 0; }   /* storage_sync's failed log flush */
static void end_reset(unsigned clear_at)
{ reset(); end_stage=true; end_calls=end_released=end_last_attempt=0; end_caller=0; end_clear_at=clear_at; sync_error=-EBUSY;
  end_release_component[0]=0; end_release_error=0; end_remaining=12000; end_budget_count=0; }
static void test_end_stage(void)
{
    /* The holder is a program the first pass ends: one flush, then reset;
     * the flush got what was left of the deadline. */
    end_reset(1);
    if (!setjmp(reboot_return)) { (void)power_syscall(CIUKI_POWER_REBOOT); assert(0); }
    assert(!strcmp(order,"ESNQR") && end_calls==1 && end_caller==&desktop && !end_released && disk.stopped);
    assert(end_budget_count==1 && end_budgets[0]==12000);
    /* Named by the first refusal, ended by the second pass: two flushes,
     * each bounded by the remaining deadline; then Off, whose provider
     * returned: past the point of no return, nothing restarts. */
    end_reset(2);
    assert(power_syscall(CIUKI_POWER_OFF)==-EIO && !strcmp(order,"ESESNQP") && end_last_attempt==2);
    assert(end_budget_count==2 && end_budgets[0]==12000 && end_budgets[1]==11000);
    assert(!end_released && strstr(history,"point of no return: storage is stopped; programs are not restarted (error -5)"));
    /* A holder never ended: refused before any change, released once with
     * the storage component; the next request runs everything again. */
    end_reset(0);
    assert(power_syscall(CIUKI_POWER_REBOOT)==-EBUSY && !strcmp(order,"ESESES") && end_released==1 && !disk.stopped);
    assert(end_release_error==-EBUSY && !strcmp(end_release_component,"storage"));
    assert(((uint32_t)power_syscall(CIUKI_POWER_QUERY)&CIUKI_POWER_REFUSED_MASK)==CIUKI_POWER_COMPONENT_STORAGE<<CIUKI_POWER_REFUSED_SHIFT);
    end_clear_at=1; end_remaining=12000;
    assert(power_syscall(CIUKI_POWER_OFF)==-EIO && !strcmp(order,"ESESESESNQP") && end_released==1);
    /* Past the point of no return (storage flushed and stopped): a failed
     * device stop never restarts programs. Restart: reset anyway; Off: safe. */
    end_reset(1); quiesce_error=-EBUSY; refusal=(struct power_refusal){.component=CIUKI_POWER_COMPONENT_NETWORK,.error=-16};
    assert(power_call(CIUKI_POWER_REBOOT)==POWER_RESET && !strcmp(order,"ESNQH") && !end_released);
    end_reset(1); quiesce_error=-EBUSY; refusal=(struct power_refusal){.component=CIUKI_POWER_COMPONENT_NETWORK,.error=-16};
    assert(power_syscall(CIUKI_POWER_OFF)==-ENOTSUP && !strcmp(order,"ESNQ") && !end_released);
    assert((power_syscall(CIUKI_POWER_QUERY)&(CIUKI_POWER_STOPPED|CIUKI_POWER_UNCERTAIN))==CIUKI_POWER_STOPPED);
    /* A storage failure that stopped storage (a failed log flush) is past
     * the point of no return as well. */
    end_reset(0); sync_error=-EIO; end_clear_at=0; during_sync=stop_storage;
    assert(power_syscall(CIUKI_POWER_OFF)==-EIO && disk.stopped && !end_released);
    /* "Devices stopped, safe to turn off" (no provider) is an end state. */
    end_reset(1); qualified=false; assert(power_syscall(CIUKI_POWER_OFF)==-ENOTSUP && !end_released);
    /* LOGON carries a session's request in bits 16-31: only LOGON may. */
    end_reset(1); end_stage=false; sync_error=0;
    assert(power_syscall(CIUKI_POWER_OFF|(5u<<CIUKI_POWER_SESSION_SHIFT))==-EPERM && !stages);
    assert(power_syscall(CIUKI_POWER_QUERY|(5u<<CIUKI_POWER_SESSION_SHIFT))==-EINVAL);
    end_stage=false; reset();
    puts("PASS power runtime fx-reboot-busy: one stage call per request, each flush bounded by the remaining deadline, release only before the point of no return; past it a restart resets anyway (hard reset first) and a power off ends safe to turn off; a session id only from LOGON");
}
/* fx-9b: the pending audio preference is written before the storage flush
 * makes it durable, never after it, and a failure never stops the shutdown. */
static void test_audio_settings_flush(void)
{
    reset(); audio_stage=true;
    assert(power_syscall(CIUKI_POWER_OFF)==-EIO && !strcmp(order,"ASNQP"));
    reset(); audio_stage=true; audio_error=-EROFS;
    assert(power_syscall(CIUKI_POWER_OFF)==-EIO && !strcmp(order,"ASNQP"));
    reset(); audio_stage=true; sync_error=-EBUSY;
    assert(power_syscall(CIUKI_POWER_OFF)==-EBUSY && !strcmp(order,"AS"));
    sync_error=0; assert(power_syscall(CIUKI_POWER_OFF)==-EIO && !strcmp(order,"ASASNQP"));
    reset(); audio_stage=true; quiesce_error=-EBUSY;
    assert(power_syscall(CIUKI_POWER_OFF)==-ENOTSUP && !strcmp(order,"ASNQ"));   /* past the durable flush: safe to turn off */
    quiesce_error=0; assert(power_syscall(CIUKI_POWER_OFF)!=0 && !strcmp(order,"ASNQ")); /* durable: nothing again */
    puts("PASS power runtime fx-9b: audio settings flush before the storage flush, failure tolerated, repeated only while storage is not durable");
}
/* G11 (docs/design/power-policy.md): the drive timer through a scripted
 * ATA backend, the standby qualification, the EVENTS counters. */
static unsigned g11_fixed, g11_refuse, g11_calls;
static uint32_t g11_seconds;
int ata_standby_timer_all(uint32_t seconds, struct ata_standby_result *out)
{
    uint32_t applied; (void)ata_standby_count(seconds, &applied);
    g11_calls++; g11_seconds = seconds;
    *out = (struct ata_standby_result){0, 0, applied, 0};
    for (unsigned i = 0; i < g11_fixed; i++) {
        if (i < g11_refuse) { out->refused++; if (!out->error) out->error = -95; }
        else out->disks++;
    }
    return (int)g11_fixed;
}
static bool g11_resume, g11_capable;
static int g11_standby_result, g11_standbys;
static bool g11_nested;
bool power_devices_resume_ready(void) { return g11_resume; }
static bool g11_can_standby(void *ctx) { (void)ctx; return g11_capable; }
static int g11_standby(void *ctx) { (void)ctx; g11_standbys++;
    if (g11_nested) {
        assert(power_syscall(CIUKI_POWER_STANDBY)==-EBUSY);
        assert(power_syscall(CIUKI_POWER_CANCEL_STANDBY)==-EBUSY);
        assert(power_syscall(CIUKI_POWER_OFF)==-EBUSY);
        assert(power_syscall(CIUKI_POWER_REBOOT)==-EBUSY);
    }
    return g11_standby_result; }
static unsigned g11_cancels;
static int g11_cancel(void *ctx) { (void)ctx;g11_cancels++;return 0; }
static void g11_provide(enum power_source_kind kind, bool sleep)
{
    power_source_release(source.provider, false, 0);
    const struct power_source_ops ops = {.soft_off=provider_off, .can_standby=sleep ? g11_can_standby : NULL,
                                         .standby=sleep ? g11_standby : NULL, .cancel_standby=g11_cancel};
    assert(!power_source_reserve(kind, &ops) && !power_source_activate(kind));
}
static void test_g11(void)
{
    /* ATA/ATAPI-6 8.14 IDLE Count: 5 s units to 240, then 30 min units to
     * 251 (5 h 30 min), always rounded up and clamped. */
    static const uint32_t in[] = {0, 1, 5, 6, 60, 1200, 1201, 1800, 1801, 3600, 18000, 19800, 99999};
    static const uint8_t count[] = {0, 1, 1, 2, 12, 240, 241, 241, 242, 242, 250, 251, 251};
    static const uint32_t applied[] = {0, 5, 5, 10, 60, 1200, 1800, 1800, 3600, 3600, 18000, 19800, 19800};
    for (unsigned i = 0; i < sizeof(in)/sizeof(*in); i++) {
        uint32_t a = 1; assert(ata_standby_count(in[i], &a) == count[i] && a == applied[i]);
    }
    /* Standby qualification: provider, firmware capability, device resume. */
    reset(); g11_resume = g11_capable = false; g11_standbys = 0;
    assert(power_source_standby_reason() == CIUKI_POWER_STANDBY_NO_FIRMWARE);
    assert(!(power_syscall(CIUKI_POWER_QUERY) & CIUKI_POWER_CAN_STANDBY));
    assert(power_syscall(CIUKI_POWER_STANDBY) == -ENOTSUP && strstr(last, "standby refused reason=2") && !stages);
    g11_provide(POWER_SOURCE_APM, true);
    assert(power_source_standby_reason() == CIUKI_POWER_STANDBY_NO_FIRMWARE); /* no 5310h capability */
    g11_capable = true;
    assert(power_source_standby_reason() == CIUKI_POWER_STANDBY_NO_RESUME);
    assert(power_syscall(CIUKI_POWER_STANDBY) == -ENOTSUP && !g11_standbys);
    g11_resume = true;
    assert(power_source_standby_reason() == CIUKI_POWER_STANDBY_AVAILABLE);
    assert(power_syscall(CIUKI_POWER_QUERY) == (3 | CIUKI_POWER_CAN_STANDBY));
    g11_nested=true; g11_standby_result = 0; slept_calls=0; assert(power_syscall(CIUKI_POWER_STANDBY) == 0 && g11_standbys == 1 && !stages);
    assert(slept_calls==1 && slept_caller==&desktop && slept_action==CIUKI_POWER_STANDBY && !slept_result);   /* fx-sshfix round 2 */
    assert(!power_syscall(CIUKI_POWER_CANCEL_STANDBY) && g11_cancels==1 && slept_calls==1);
    g11_nested=false; g11_standby_result = -EIO; assert(power_syscall(CIUKI_POWER_STANDBY) == -EIO && g11_standbys == 2);
    assert(slept_calls==2 && slept_result==-EIO);
    /* fx-sshfix round 2: the system power manager's own path (nobody logged
     * on) is the same body: capability bits, the stand-by, the busy guard. */
    assert(power_sleep_capabilities()==CIUKI_POWER_CAN_STANDBY && power_sleep_now(CIUKI_POWER_OFF)==-EINVAL);
    g11_standby_result=0; assert(!power_sleep_now(CIUKI_POWER_STANDBY) && g11_standbys==3 && slept_calls==2);
    power_running=true; assert(power_sleep_now(CIUKI_POWER_STANDBY)==-EBUSY && g11_standbys==3); power_running=false;
    g11_standby_result=-EIO;
    desktop.pid = 7; assert(power_syscall(CIUKI_POWER_STANDBY) == -EPERM && g11_standbys == 3 && slept_calls==2); desktop.pid = 42;
    /* After the orderly stop nothing can stand by. */
    assert(power_syscall(CIUKI_POWER_OFF) == -EIO && !strcmp(order, "SNQP"));
    assert(!(power_syscall(CIUKI_POWER_QUERY) & CIUKI_POWER_CAN_STANDBY));
    assert(power_syscall(CIUKI_POWER_STANDBY) == -EBUSY && g11_standbys == 3);
    assert(power_sleep_now(CIUKI_POWER_STANDBY) == -EBUSY && !power_sleep_capabilities());
    reset(); power_source_release(POWER_SOURCE_ACPI, false, 0);
    assert(power_source_standby_reason() == CIUKI_POWER_STANDBY_NO_PROVIDER);
    /* APM event counters: boot-monotonic, APM only, active provider only. */
    reset(); g11_provide(POWER_SOURCE_APM, false);
    struct power_source_counters before, after; power_source_counters(&before);
    static const uint16_t events[] = {1, 2, 9, 10, 5, 8, 3, 4, 11, 6, 12, 7, 0x0200};
    for (unsigned i = 0; i < sizeof(events)/sizeof(*events); i++) power_source_event(POWER_SOURCE_APM, events[i], 0);
    power_source_event(POWER_SOURCE_ACPI, 5, 0);
    power_source_counters(&after);
    assert(after.sleep_requests - before.sleep_requests == 4 && after.battery_low - before.battery_low == 1 &&
           after.critical - before.critical == 1 && after.resumes - before.resumes == 3 &&
           after.status_changes - before.status_changes == 2);
    g11_provide(POWER_SOURCE_APM, false); /* a new reservation keeps the counts */
    power_source_counters(&before); assert(!memcmp(&before, &after, sizeof(before)));
    struct ciuki_power_events ev; memset(&ev, 0xa5, sizeof(ev));
    disk_seconds = CIUKI_POWER_UNKNOWN; power_events_fill(&ev);
    assert(ev.sleep_requests == after.sleep_requests && ev.battery_low == after.battery_low && ev.critical == after.critical &&
           ev.resumes == after.resumes && ev.status_changes == after.status_changes &&
           ev.standby_reason == CIUKI_POWER_STANDBY_NO_FIRMWARE && ev.disk_seconds == CIUKI_POWER_UNKNOWN && !ev.settings);
    /* fx-sshfix round 3: EVENTS.settings counts the machine's power.cfg saves
     * (fs/sysvc_jobs.c), each also a /dev/session power change. */
    unsigned signals = session_power_signals;
    power_settings_changed(); power_settings_changed(); power_events_fill(&ev);
    assert(ev.settings == 2 && session_power_signals == signals + 2);
    /* POLICY: validated record, every fixed disk, refusals counted. */
    struct ciuki_power_policy pol = {.version = CIUKI_POWER_POLICY_VERSION, .size = sizeof(pol), .disk_seconds = 1500};
    struct ciuki_power_policy bad = pol; bad.version = 2; assert(power_policy_apply(&bad) == -EINVAL);
    bad = pol; bad.size = 28; assert(power_policy_apply(&bad) == -EINVAL);
    bad = pol; bad.reserved = 1; assert(power_policy_apply(&bad) == -EINVAL);
    bad = pol; bad.disk_seconds = 19801; assert(power_policy_apply(&bad) == -EINVAL);
    assert(!g11_calls);
    g11_fixed = 0; assert(power_policy_apply(&pol) == -ENODEV && disk_seconds == CIUKI_POWER_UNKNOWN);
    g11_fixed = 2; g11_refuse = 1;
    assert(power_policy_apply(&pol) == 0 && pol.disks == 1 && pol.refused == 1 && pol.applied_seconds == 1800 &&
           pol.error == -95 && g11_seconds == 1500 && disk_seconds == 1800 && strstr(last, "policy disk_seconds=1500 applied=1800"));
    g11_refuse = 2; pol.disk_seconds = 0;
    assert(power_policy_apply(&pol) == -95 && !pol.disks && pol.refused == 2 && disk_seconds == 1800);
    g11_refuse = 0; assert(power_policy_apply(&pol) == 0 && pol.disks == 2 && disk_seconds == 0);
    power_events_fill(&ev); assert(ev.disk_seconds == 0);
    /* fx-ndis round 11: POLICY version 2 settings, validated and cached. */
    struct ciuki_power_policy2 set = {.policy = {.version = CIUKI_POWER_POLICY_VERSION2, .size = sizeof(set), .disk_seconds = 1200},
        .standby_seconds = {1200, 300}, .monitor_seconds = {900, 120}, .disk_timeout = {1800, 600},
        .power_button = CIUKI_POWER_ACTION_SHUTDOWN, .lid = CIUKI_POWER_ACTION_STANDBY,
        .settings = CIUKI_POWER_SETTINGS_HIBERNATE,
        .low = {1, 10, CIUKI_POWER_ACTION_NONE, CIUKI_POWER_ALARM_MESSAGE},
        .critical = {1, 3, CIUKI_POWER_ACTION_STANDBY, CIUKI_POWER_ALARM_MESSAGE | CIUKI_POWER_ALARM_SOUND}};
    struct ciuki_power_policy2 seen;
    assert(!power_settings_snapshot(&seen) && !power_settings_check(&set));
    struct ciuki_power_policy2 wrong = set; wrong.power_button = CIUKI_POWER_ACTION_NONE; assert(power_settings_check(&wrong) == -EINVAL);
    wrong = set; wrong.lid = 4; assert(power_settings_check(&wrong) == -EINVAL);
    wrong = set; wrong.low.level = 101; assert(power_settings_check(&wrong) == -EINVAL);
    wrong = set; wrong.critical.flags = 8; assert(power_settings_check(&wrong) == -EINVAL);
    wrong = set; wrong.settings = 4; assert(power_settings_check(&wrong) == -EINVAL);
    wrong = set; wrong.reserved = 1; assert(power_settings_check(&wrong) == -EINVAL);
    wrong = set; wrong.standby_seconds[1] = 5 * 3600 + 1; assert(power_settings_check(&wrong) == -EINVAL);
    wrong = set; wrong.disk_timeout[0] = 19801; assert(power_settings_check(&wrong) == -EINVAL);
    wrong = set; wrong.policy.disk_seconds = 19801; assert(power_settings_check(&wrong) == -EINVAL);
    power_settings_store(&set);
    assert(power_settings_snapshot(&seen) && !memcmp(&seen, &set, sizeof(set)));
    /* GetSystemPowerStatus values of the record (SYSTEM_POWER_STATUS). */
    struct power_source_win32 w;
    reset(); power_source_release(POWER_SOURCE_ACPI, false, 0); acpi_record_valid = false;
    power_source_win32_status(&w); assert(w.ac == 255 && w.battery_flag == 255 && w.percent == 255 && w.seconds == UINT32_MAX);
    g11_provide(POWER_SOURCE_APM, false);
    struct power_source_status apm = {.ac = 0, .percent = 78, .seconds = 5100, .battery_flags = 1, .units = 2,
        .battery = {{1, 78, 5100, 1}, {0, POWER_SOURCE_UNKNOWN, POWER_SOURCE_UNKNOWN, 0x10}}};
    power_source_publish(POWER_SOURCE_APM, &apm);
    power_source_win32_status(&w); assert(w.ac == 0 && w.battery_flag == 1 && w.percent == 78 && w.seconds == 5100);
    apm.ac = 2; apm.battery[0] = (struct power_source_battery){1, 4, 300, 4}; power_source_publish(POWER_SOURCE_APM, &apm);
    power_source_win32_status(&w); assert(w.ac == 0 && w.battery_flag == 6 && w.percent == 4 && w.seconds == 300);
    apm.ac = 1; apm.battery[0] = (struct power_source_battery){1, 40, 9000, 8}; power_source_publish(POWER_SOURCE_APM, &apm);
    power_source_win32_status(&w); assert(w.ac == 1 && w.battery_flag == 8 && w.percent == 40 && w.seconds == UINT32_MAX);
    apm.units = 1; apm.battery[0] = (struct power_source_battery){0, POWER_SOURCE_UNKNOWN, POWER_SOURCE_UNKNOWN, 0x10};
    power_source_publish(POWER_SOURCE_APM, &apm);
    power_source_win32_status(&w); assert(w.ac == 1 && w.battery_flag == 128 && w.percent == 255);
    puts("PASS power runtime G11: ATA standby count encoding, standby reasons (provider, firmware, device resume), CAN_STANDBY, STANDBY authority and stop latch, APM event counters, EVENTS record, POLICY validation and refusals, SYSTEM_POWER_STATUS");
}
static unsigned hibernate_calls;
static int hibernate_error;
static bool hibernate_capable;
static bool can_hibernate(void *ctx){(void)ctx;return hibernate_capable;}
static int hibernate(void *ctx)
{
    (void)ctx;hibernate_calls++;
    assert(power_syscall(CIUKI_POWER_HIBERNATE)==-EBUSY);
    assert(power_syscall(CIUKI_POWER_STANDBY)==-EBUSY);
    assert(power_syscall(CIUKI_POWER_OFF)==-EBUSY);
    assert(!(power_syscall(CIUKI_POWER_QUERY)&CIUKI_POWER_CAN_HIBERNATE));
    return hibernate_error;
}
static void test_hibernate(void)
{
    reset();power_source_release(source.provider,false,0);
    const struct power_source_ops ops={.soft_off=provider_off,.can_hibernate=can_hibernate,.hibernate=hibernate};
    assert(!power_source_reserve(POWER_SOURCE_ACPI,&ops) && !power_source_activate(POWER_SOURCE_ACPI));
    hibernate_capable=false;g11_resume=true;
    assert(!power_source_can_hibernate() && power_syscall(CIUKI_POWER_HIBERNATE)==-ENOTSUP && !hibernate_calls);
    hibernate_capable=true;g11_resume=false;assert(!power_source_can_hibernate());
    g11_resume=true;assert(power_syscall(CIUKI_POWER_QUERY)&CIUKI_POWER_CAN_HIBERNATE);
    desktop.pid=7;assert(power_syscall(CIUKI_POWER_HIBERNATE)==-EPERM);desktop.pid=42;
    assert(!power_syscall(CIUKI_POWER_HIBERNATE) && hibernate_calls==1 && !stages);
    hibernate_error=-EIO;assert(power_syscall(CIUKI_POWER_HIBERNATE)==-EIO && hibernate_calls==2);
    power_source_release(POWER_SOURCE_ACPI,false,0);assert(power_syscall(CIUKI_POWER_HIBERNATE)==-ENOTSUP);
    puts("PASS Hibernate syscall/provider: firmware/device capability, desktop authority, serialized nested refusal, return/error and no shutdown stages");
}
/* T23 trial c42f556e: a REBOOT/OFF that cannot finish (a disk operation or
 * a program that does not end) must not leave the machine without a way to
 * stop: the forced actions run beside the blocked call, flush for at most
 * POWER_FORCE_FLUSH_MS through the bounded worker, latch UNCERTAIN, then
 * reset or soft-off. Before them, call 73 action 9/10 was EINVAL. */
static unsigned forced_offs, ordinary_offs;
static int forced_off(void *ctx) { (void)ctx; stage('P'); forced_offs++; return off_error; }
static int ordinary_off(void *ctx) { (void)ctx; ordinary_offs++; return -EIO; }   /* must never run on the forced path */
/* Review 2, finding 5: the platform's nonblocking device fence (power_platform.c
 * quiesce step) as the forced actions see it: -EAGAIN while the stop runs. */
static int fence_result; static unsigned fence_steps;
static int fake_fence(void *ctx, uint64_t end) { (void)ctx; (void)end; if (!fence_steps++) stage('D'); return fence_result; }
static int fake_resume(void *ctx, uint16_t event, uint16_t info) { (void)ctx; (void)event; (void)info; return 0; }
static void test_forced(void)
{
    { const struct power_source_platform services={.quiesce_dma=fake_fence,.resume=fake_resume};
      assert(!power_source_set_platform(&services)); }
    fence_result=0; fence_steps=0;
    reset(); fake_ms=0; force_flushes=0; force_flush_result=0;
    desktop.pid=7; assert(power_syscall(CIUKI_POWER_FORCE_REBOOT)==-EPERM && !stages);
    reset(); force_flushes=0; power_running=true;   /* an orderly OFF blocked on another thread */
    assert(power_syscall(CIUKI_POWER_OFF)==-EBUSY && !stages);
    if (!setjmp(reboot_return)) { (void)power_syscall(CIUKI_POWER_FORCE_REBOOT); assert(0); }
    assert(!strcmp(order,"FDAR") && (power_progress&CIUKI_POWER_UNCERTAIN) && strstr(last,"forced-reset"));
    /* A flush worker that never completes ends at its 3 s bound; a fence
     * that never completes ends at its 2 s bound and a reset still follows,
     * the hard PCI reset first since the DMA was not proved stopped (review
     * 4, finding 3); the ATA fence is still attempted. */
    reset(); force_flushes=0; fence_steps=0; force_flush_result=-EAGAIN; fence_result=-EAGAIN; fake_ms=1000; power_running=true; pci_reset_result=0;
    if (!setjmp(reboot_return)) { (void)power_syscall(CIUKI_POWER_FORCE_REBOOT); assert(0); }
    assert(!strcmp(order,"FDAH") && fake_ms>=1000+POWER_FORCE_FLUSH_MS+POWER_FORCE_QUIESCE_MS && fake_ms<1000+POWER_FORCE_FLUSH_MS+POWER_FORCE_QUIESCE_MS+40);
    /* Review 5, finding 1: DMA unresolved and no qualified hard reset, or one
     * that did not take: no CPU-only reset; everything kept, EBUSY, the
     * reset-button message. */
    reset(); force_flushes=0; fence_steps=0; fence_result=-EAGAIN; power_running=true; pci_reset_result=-ENOTSUP;
    assert(power_syscall(CIUKI_POWER_FORCE_REBOOT)==-EBUSY && !strcmp(order,"FDAH") && strstr(last,"reset button") && strstr(last,"no qualified"));
    assert(power_syscall(CIUKI_POWER_QUERY)&CIUKI_POWER_UNCERTAIN);
    reset(); force_flushes=0; fence_steps=0; fence_result=-EAGAIN; power_running=true; pci_reset_result=-EIO;
    assert(power_syscall(CIUKI_POWER_FORCE_REBOOT)==-EBUSY && !strcmp(order,"FDAH") && strstr(last,"did not take"));
    pci_reset_result=0; fence_result=0;
    assert(force_flushes>=POWER_FORCE_FLUSH_MS/10 && force_flushes<=POWER_FORCE_FLUSH_MS/10+2);
    assert(fence_steps>=POWER_FORCE_QUIESCE_MS/10 && fence_steps<=POWER_FORCE_QUIESCE_MS/10+2);
    /* Forced off with the fence timing out: refused (EBUSY), no soft-off, no
     * proof published (review 2, finding 5: active DMA never reaches the BIOS). */
    reset(); force_flushes=0; fence_steps=0; force_flush_result=0; fence_result=-EAGAIN; power_running=true; forced_offs=0; ordinary_offs=0;
    power_source_release(source.provider, false, 0);
    { const struct power_source_ops ops = {.soft_off=ordinary_off,.soft_off_forced=forced_off};
      assert(!power_source_reserve(POWER_SOURCE_ACPI, &ops) && !power_source_activate(POWER_SOURCE_ACPI)); }
    assert(power_syscall(CIUKI_POWER_FORCE_OFF)==-EBUSY && !strcmp(order,"FDA") && !forced_offs && !ordinary_offs);
    assert(!power_source_emergency_stopped() && power_source_orderly_shutdown(0)==-EBUSY && strstr(last,"power button"));
    /* A disk channel that cannot prove itself idle fails the fence too (review 4, finding 4/5: the storage fence is the forced path's own). */
    reset(); force_flushes=0; fence_steps=0; fence_result=0; ata_fence_result=-EBUSY; power_running=true; forced_offs=0;
    power_source_release(source.provider, false, 0);
    { const struct power_source_ops ops = {.soft_off=ordinary_off,.soft_off_forced=forced_off};
      assert(!power_source_reserve(POWER_SOURCE_ACPI, &ops) && !power_source_activate(POWER_SOURCE_ACPI)); }
    assert(power_syscall(CIUKI_POWER_FORCE_OFF)==-EBUSY && !strcmp(order,"FDA") && !forced_offs);
    /* A disk proof failure alone leaves no DMA (bus masters stopped or revoked): the CPU reset is safe. */
    reset(); force_flushes=0; fence_steps=0; power_running=true;
    if (!setjmp(reboot_return)) { (void)power_syscall(CIUKI_POWER_FORCE_REBOOT); assert(0); }
    assert(!strcmp(order,"FDAR"));
    ata_fence_result=0;
    assert(power_syscall(CIUKI_POWER_QUERY)&CIUKI_POWER_UNCERTAIN);
    /* The fence proved every device stopped: the emergency latch (not the
     * orderly one), then the provider's soft-off. */
    reset(); force_flushes=0; fence_steps=0; fence_result=0; power_running=true; forced_offs=0; ordinary_offs=0;
    power_source_release(source.provider, false, 0);
    { const struct power_source_ops ops = {.soft_off=ordinary_off,.soft_off_forced=forced_off};
      assert(!power_source_reserve(POWER_SOURCE_ACPI, &ops) && !power_source_activate(POWER_SOURCE_ACPI)); }
    assert(power_syscall(CIUKI_POWER_FORCE_OFF)==-EIO && !strcmp(order,"FDAP") && forced_offs==1 && !ordinary_offs);
    /* Review 3, finding 4: the emergency latch is not the orderly proof (APM
     * reads that one before BIOS Off) and the ordinary entry refuses it. */
    assert(power_source_emergency_stopped() && !stopped && power_source_orderly_shutdown(0)==-EBUSY && power_source_soft_off()==-EBUSY && !ordinary_offs);
    assert(power_source_soft_off_forced()==-EIO && forced_offs==2);
    emergency_stopped=false;
    assert(power_source_soft_off_forced()==-EBUSY && forced_offs==2);
    /* A provider without a forced entry refuses the forced Off (ENOTSUP) with the latch set. */
    reset(); force_flushes=0; fence_steps=0; fence_result=0; power_running=true; forced_offs=0;
    power_source_release(source.provider, false, 0);
    { const struct power_source_ops ops = {.soft_off=ordinary_off};
      assert(!power_source_reserve(POWER_SOURCE_ACPI, &ops) && !power_source_activate(POWER_SOURCE_ACPI)); }
    assert(power_syscall(CIUKI_POWER_FORCE_OFF)==-ENOTSUP && !strcmp(order,"FDA") && !ordinary_offs);
    emergency_stopped=false;
    reset(); force_flushes=0; fence_steps=0; power_running=true; power_source_release(source.provider, false, 0);
    assert(power_syscall(CIUKI_POWER_FORCE_OFF)==-ENOTSUP && !strcmp(order,"FDA"));
    /* Storage already durable: no second flush; the fence still runs. */
    reset(); force_flushes=0; fence_steps=0; storage_flushed=true;
    if (!setjmp(reboot_return)) { (void)power_syscall(CIUKI_POWER_FORCE_REBOOT); assert(0); }
    assert(!strcmp(order,"DAR") && !force_flushes);
    /* No platform (a safe-mode boot): the fence is unavailable, a forced off is refused. */
    platform_ready=false; fence_steps=0;
    reset(); force_flushes=0; power_running=true; forced_offs=0;
    power_source_release(source.provider, false, 0);
    { const struct power_source_ops ops = {.soft_off=forced_off};
      assert(!power_source_reserve(POWER_SOURCE_ACPI, &ops) && !power_source_activate(POWER_SOURCE_ACPI)); }
    assert(power_syscall(CIUKI_POWER_FORCE_OFF)==-EBUSY && !strcmp(order,"FA") && !fence_steps && !forced_offs);
    emergency_stopped=false;
    puts("PASS power runtime T23 forced: runs beside a blocked REBOOT/OFF, flush bounded to 3 s, device fence bounded to 2 s, reset regardless, soft-off only on a proved fence through the provider's forced entry (the orderly proof stays strict), desktop only");
}
/* fx-acpioff: provider order. The active provider (ACPI owned by the OS,
 * else APM) goes first; the ACPI S5 register fallback runs only when no
 * provider is qualified or after the provider's Off returned, always after
 * the orderly latch (or the emergency one on the forced path), never on a
 * reboot. Without the fallback the two-provider behaviour is unchanged. */
static void test_s5_fallback(void)
{
    /* No qualified provider: QUERY reports CAN_OFF; OFF runs the fallback after S, N, Q and the latch. */
    reset(); qualified=false; s5_qualified=true;
    assert(power_syscall(CIUKI_POWER_QUERY)==3 && !stages);
    assert(power_syscall(CIUKI_POWER_OFF)==-EIO && !strcmp(order,"SNQX") && s5_offs==1 && !s5_forced_offs);
    assert(strstr(durable,"acpi s5 fallback returned error=-5") && (power_syscall(CIUKI_POWER_QUERY)&CIUKI_POWER_STOPPED));
    assert(power_syscall(CIUKI_POWER_OFF)==-EIO && !strcmp(order,"SNQXX")); /* stopped: straight to the fallback */
    reset(); power_source_release(POWER_SOURCE_ACPI,false,0); s5_qualified=true;
    assert(power_syscall(CIUKI_POWER_QUERY)==3);
    assert(power_syscall(CIUKI_POWER_OFF)==-EIO && !strcmp(order,"SNQX") && strstr(durable,"acpi s5 fallback returned"));
    /* The provider first; the fallback only after its Off returned (ACPI and APM alike). */
    reset(); s5_qualified=true;
    assert(power_syscall(CIUKI_POWER_OFF)==-EIO && !strcmp(order,"SNQPX") && strstr(durable,"fallback returned"));
    reset(); provide(POWER_SOURCE_APM); s5_qualified=true;
    assert(power_syscall(CIUKI_POWER_OFF)==-EIO && !strcmp(order,"SNQPX"));
    reset(); provide(POWER_SOURCE_APM); s5_qualified=false;
    assert(power_syscall(CIUKI_POWER_OFF)==-EIO && !strcmp(order,"SNQP") && !s5_offs); /* APM Off works today: unchanged */
    /* Review round 1: a registry-owned ACPI fallback can be qualified but
     * refuse at entry. Preserve the provider's EIO/timeout, not ENOTSUP. */
    for (unsigned i = 0; i < 2; i++) {
        reset(); s5_qualified=true; s5_result=-ENOTSUP; off_error=i ? -ETIMEDOUT : -EIO;
        assert(power_syscall(CIUKI_POWER_OFF)==off_error && !strcmp(order,"SNQPX"));
    }
    reset(); qualified=false; s5_qualified=true; s5_result=-ENOTSUP;
    assert(power_syscall(CIUKI_POWER_OFF)==-ENOTSUP && !strcmp(order,"SNQX"));
    /* No fallback: the safe-to-turn-off ending names the fallback's state. */
    reset(); qualified=false;
    assert(power_syscall(CIUKI_POWER_QUERY)==1 && power_syscall(CIUKI_POWER_OFF)==-ENOTSUP && !strcmp(order,"SNQ"));
    assert(strstr(durable,"provider=acpi acpi_s5=s5") && strstr(durable,"safe to turn off"));
    /* Never before the latch: a refused flush or device stop keeps it out; a reboot never uses it. */
    reset(); qualified=false; s5_qualified=true; sync_error=-EBUSY;
    assert(power_syscall(CIUKI_POWER_OFF)==-EBUSY && !strcmp(order,"S") && !s5_offs);
    reset(); qualified=false; s5_qualified=true; quiesce_error=-EBUSY;
    assert(power_syscall(CIUKI_POWER_OFF)==-ENOTSUP && !strcmp(order,"SNQ") && !s5_offs);
    reset(); s5_qualified=true; if (!setjmp(reboot_return)) { (void)power_syscall(CIUKI_POWER_REBOOT); assert(0); }
    assert(!strcmp(order,"SNQR") && !s5_offs);
    /* Forced: after the proved fence and the emergency latch, the provider's
     * forced entry first, then the fallback (forced=1) when the provider has
     * none or its Off returned; a failed fence refuses everything. */
    platform_ready=true; fence_result=0; force_flush_result=0; ata_fence_result=0;
    reset(); force_flushes=0; fence_steps=0; power_running=true; s5_qualified=true; power_source_release(source.provider,false,0);
    assert(power_syscall(CIUKI_POWER_FORCE_OFF)==-EIO && !strcmp(order,"FDAX") && s5_forced_offs==1 && power_source_emergency_stopped());
    assert(strstr(last,"forced acpi s5 fallback returned error=-5"));
    emergency_stopped=false;
    reset(); force_flushes=0; fence_steps=0; power_running=true; s5_qualified=true; ordinary_offs=0;
    power_source_release(source.provider,false,0);
    { const struct power_source_ops ops={.soft_off=ordinary_off};
      assert(!power_source_reserve(POWER_SOURCE_ACPI,&ops) && !power_source_activate(POWER_SOURCE_ACPI)); }
    assert(power_syscall(CIUKI_POWER_FORCE_OFF)==-EIO && !strcmp(order,"FDAX") && !ordinary_offs && s5_forced_offs==1);
    emergency_stopped=false;
    reset(); force_flushes=0; fence_steps=0; power_running=true; s5_qualified=true; forced_offs=0; ordinary_offs=0;
    power_source_release(source.provider,false,0);
    { const struct power_source_ops ops={.soft_off=ordinary_off,.soft_off_forced=forced_off};
      assert(!power_source_reserve(POWER_SOURCE_ACPI,&ops) && !power_source_activate(POWER_SOURCE_ACPI)); }
    assert(power_syscall(CIUKI_POWER_FORCE_OFF)==-EIO && !strcmp(order,"FDAPX") && forced_offs==1 && !ordinary_offs && s5_forced_offs==1);
    for (unsigned i = 0; i < 2; i++) {
        emergency_stopped=false;
        reset(); force_flushes=0; fence_steps=0; s5_qualified=true; s5_result=-ENOTSUP;
        off_error=i ? -ETIMEDOUT : -EIO;
        power_source_release(source.provider,false,0);
        const struct power_source_ops ops={.soft_off=ordinary_off,.soft_off_forced=forced_off};
        assert(!power_source_reserve(POWER_SOURCE_ACPI,&ops) && !power_source_activate(POWER_SOURCE_ACPI));
        assert(power_syscall(CIUKI_POWER_FORCE_OFF)==off_error && !strcmp(order,"FDAPX"));
    }
    emergency_stopped=false;
    reset(); force_flushes=0; fence_steps=0; fence_result=-EAGAIN; power_running=true; s5_qualified=true;
    power_source_release(source.provider,false,0);
    assert(power_syscall(CIUKI_POWER_FORCE_OFF)==-EBUSY && !strcmp(order,"FDA") && !s5_forced_offs && !power_source_emergency_stopped());
    fence_result=0;
    reset(); force_flushes=0; fence_steps=0; power_running=true; power_source_release(source.provider,false,0);
    assert(power_syscall(CIUKI_POWER_FORCE_OFF)==-ENOTSUP && strstr(last,"no soft-off provider acpi_s5=s5"));
    puts("PASS power runtime fx-acpioff: provider order (ACPI/APM first, S5 register fallback after a returned Off or without a provider), CAN_OFF, latch-only, no reboot use, forced path order and fence refusal");
}
static void test_netlog_order(void)
{
    reset(); netlog_flushes = 0;
    if (!setjmp(reboot_return)) { (void)power_syscall(CIUKI_POWER_REBOOT); assert(0); }
    assert(!strcmp(order, "SNQR") && netlog_flushes == 1 && !strcmp(netlog_order, "S") && netlog_bound <= 1000);
    reset(); netlog_flushes = 0; sync_error = -EBUSY;   /* refused flush: nothing irreversible, no netlog wait */
    assert(power_syscall(CIUKI_POWER_REBOOT) == -EBUSY && !netlog_flushes);
    reset(); netlog_flushes = 0; force_flushes = 0; force_flush_result = 0;
    if (!setjmp(reboot_return)) { (void)power_syscall(CIUKI_POWER_FORCE_REBOOT); assert(0); }
    assert(netlog_flushes == 1 && !strcmp(netlog_order, "F") && netlog_bound <= 1000);
    puts("PASS fx-ota netlog flush after the storage flush, before the network quiesce, <=1 s (orderly and forced)");
}
static void t34_reset(void)
{
    watchdog_arms=watchdog_ms=display_stops=0; watchdog_after[0]=latch_before[0]=0;
    attempt_latch=attempt_releases=fbdev_latch=busy_polls=busy_until=0; attempts_settled=false;
    settle_ends=settle_resumes=settle_polls=0; settle_bound=0;
}
/* fx-t34-reboot (T23 242560ce: 2 of 3 desktop restarts hung after the
 * storage stop with nothing durable to name the step). Fails on the img34
 * power.c: no stage records, no watchdog, no settle, no display stop. */
static void test_t34_reboot(void)
{
    const char *stage_order[]={"[power] shutdown stage=netlog kind=reboot","[power] shutdown stage=bootstat kind=reboot"};
    reset();
    if (!setjmp(reboot_return)) { (void)power_syscall(CIUKI_POWER_REBOOT); assert(0); }
    assert(!strcmp(order,"SNQR"));
    /* Each stage record precedes its stage and is checkpointed (durable). */
    const char *a=strstr(history,stage_order[0]), *b=strstr(history,stage_order[1]);
    assert(a && b && a<b && checkpoints>=3);
    /* The watchdog is armed once, past the point of no return (after S), with the 20 s bound. */
    assert(watchdog_arms==1 && watchdog_ms==POWER_RESTART_WATCHDOG_MS && !strcmp(watchdog_after,"S"));
    /* A restart stops the display accelerator at the terminal quiesce, once;
     * its failure is recorded and never refuses the restart. */
    assert(display_stops==1 && strstr(history,"[power] shutdown stage=display kind=reboot") &&
           strstr(history,"[power] display stop result=-5"));
    /* The attempts settle before the storage flush, after nothing ran. */
    assert(attempt_latch==1 && fbdev_latch==1 && !strcmp(latch_before,"") && !attempt_releases);
    assert(strstr(history,"[accel] shutdown attempts busy=0 open=1"));
    assert(settle_ends==1 && !settle_resumes && settle_polls==busy_polls && settle_bound<=POWER_ATTEMPT_SETTLE_MS);
    /* A power off: kind=off records, no watchdog, no display stop. */
    reset(); assert(power_syscall(CIUKI_POWER_OFF)==-EIO && !strcmp(order,"SNQP"));
    assert(strstr(history,"[power] shutdown stage=netlog kind=off") && strstr(history,"[power] shutdown stage=bootstat kind=off"));
    assert(!watchdog_arms && !display_stops && attempt_latch==1);
    /* An attempt in progress is waited for, bounded by POWER_ATTEMPT_SETTLE_MS. */
    reset(); busy_until=5; uint64_t t0=fake_ms;
    if (!setjmp(reboot_return)) { (void)power_syscall(CIUKI_POWER_REBOOT); assert(0); }
    assert(busy_polls==5 && fake_ms-t0==40 && strstr(history,"[accel] shutdown attempts busy=0 open=1 waited_ms=40"));
    assert(settle_ends==1 && settle_polls==5 && settle_bound==POWER_ATTEMPT_SETTLE_MS-40);
    reset(); busy_until=UINT32_MAX; t0=fake_ms;
    if (!setjmp(reboot_return)) { (void)power_syscall(CIUKI_POWER_REBOOT); assert(0); }
    assert(fake_ms-t0>=POWER_ATTEMPT_SETTLE_MS && fake_ms-t0<=POWER_ATTEMPT_SETTLE_MS+10 &&
           strstr(history,"[accel] shutdown attempts busy=1"));
    assert(settle_ends==1 && settle_bound==10);
    /* A refusal before the flush reopens the attempts; a retry settles again. */
    reset(); sync_error=-EBUSY;
    assert(power_syscall(CIUKI_POWER_REBOOT)==-EBUSY && attempt_latch==1 && attempt_releases==1 && !watchdog_arms);
    assert(settle_ends==1 && settle_resumes==1);
    sync_error=0;
    if (!setjmp(reboot_return)) { (void)power_syscall(CIUKI_POWER_REBOOT); assert(0); }
    assert(attempt_latch==2 && watchdog_arms==1);
    /* Past the point of no return a refusal is not a release (storage stopped). */
    reset(); quiesce_error=-EIO; assert(power_call(CIUKI_POWER_REBOOT)==POWER_RESET && !attempt_releases && watchdog_arms==1);
    /* The boot report runs from power_discover. */
    unsigned before=reports; power_discover(); assert(reports==before+1);
    puts("PASS power runtime fx-t34-reboot: durable stage records past the storage stop, restart watchdog armed after the flush only for a restart, display stop for a restart only, acceleration attempts settled (bounded) before the flush and reopened on a refusal, previous-shutdown report at boot");
}
/* fx-hangdiag2 (directive item 2): the TCO and the NMI detector stop before
 * every planned end that is not a reset (kernel_reboot stops them itself):
 * the orderly soft-off, both "safe to turn off" ends, the forced soft-off and
 * the forced end without a provider; a refused forced Off and every refusal
 * before the point of no return keep them armed (the machine runs on). */
static void test_hangdiag_ends(void)
{
    /* Orderly power off: the breadcrumb's SHUTDOWN after the flush, the stop
     * after the terminal quiesce and before the provider's soft-off (P). */
    reset(); hd_reset();
    assert(power_syscall(CIUKI_POWER_OFF)==-EIO && !strcmp(order,"SNQP"));
    assert(hd_shutdowns==1 && hd_shutdown_off && !strcmp(hd_shutdown_after,"S"));
    assert(hd_stops==1 && !strcmp(hd_stop_why,"off") && !strcmp(hd_stop_after,"SNQ"));
    /* No qualified provider: devices stopped, "safe to turn off". */
    reset(); hd_reset(); qualified=false;
    assert(power_syscall(CIUKI_POWER_OFF)==-ENOTSUP && !strcmp(order,"SNQ") && strstr(durable,"safe to turn off"));
    assert(hd_stops==1 && !strcmp(hd_stop_why,"off") && !strcmp(hd_stop_after,"SNQ"));
    /* The terminal quiesce failed past the point of no return: an Off ends in
     * "It is now safe to turn off your computer" (stopped), a restart resets. */
    reset(); hd_reset(); quiesce_error=-EIO;
    assert(power_syscall(CIUKI_POWER_OFF)==-ENOTSUP && !strcmp(order,"SNQ") && strstr(history,"safe to turn off your computer"));
    assert(hd_stops==1 && !strcmp(hd_stop_why,"off"));
    reset(); hd_reset();
    assert(power_call(CIUKI_POWER_REBOOT)==POWER_RESET && !strcmp(order,"SNQR"));
    assert(hd_shutdowns==1 && !hd_shutdown_off && !hd_stops);   /* kernel_reboot's own stop */
    /* A refusal before the point of no return keeps the watchdogs armed. */
    reset(); hd_reset(); sync_error=-EBUSY;
    assert(power_syscall(CIUKI_POWER_OFF)==-EBUSY && !hd_stops && !hd_shutdowns);
    /* Forced Off: the stop follows the device fence (F D A) and precedes the
     * provider's forced soft-off (P); the phase is not marked orderly. */
    { const struct power_source_platform services={.quiesce_dma=fake_fence,.resume=fake_resume};
      assert(!power_source_set_platform(&services)); }
    reset(); hd_reset(); force_flushes=0; fence_steps=0; force_flush_result=0; fence_result=0; power_running=true; forced_offs=0;
    power_source_release(source.provider, false, 0);
    { const struct power_source_ops ops = {.soft_off=ordinary_off,.soft_off_forced=forced_off};
      assert(!power_source_reserve(POWER_SOURCE_ACPI, &ops) && !power_source_activate(POWER_SOURCE_ACPI)); }
    assert(power_syscall(CIUKI_POWER_FORCE_OFF)==-EIO && !strcmp(order,"FDAP"));
    assert(hd_stops==1 && !strcmp(hd_stop_why,"off") && !strcmp(hd_stop_after,"FDA") && !hd_shutdowns);
    /* Forced Off refused (devices not quiescent): the machine runs on, armed. */
    reset(); hd_reset(); force_flushes=0; fence_steps=0; fence_result=-EAGAIN; power_running=true; forced_offs=0;
    power_source_release(source.provider, false, 0);
    { const struct power_source_ops ops = {.soft_off=ordinary_off,.soft_off_forced=forced_off};
      assert(!power_source_reserve(POWER_SOURCE_ACPI, &ops) && !power_source_activate(POWER_SOURCE_ACPI)); }
    assert(power_syscall(CIUKI_POWER_FORCE_OFF)==-EBUSY && !hd_stops);
    /* Forced Off with the fence passed and no soft-off at all: an end state. */
    reset(); hd_reset(); force_flushes=0; fence_steps=0; fence_result=0; power_running=true; qualified=false;
    power_source_release(source.provider, false, 0);
    assert(power_syscall(CIUKI_POWER_FORCE_OFF)==-ENOTSUP && hd_stops==1 && !strcmp(hd_stop_why,"off"));
    fence_result=0;
    reset(); hd_reset();
    puts("PASS power runtime fx-hangdiag2: TCO/NMI stopped before the orderly and forced soft-off and at both safe-to-turn-off ends; kept on refusals; restarts left to kernel_reboot");
}
int main(void)
{
    /* fx-reboot43: only a restart persists its plan, before the last disk
     * stage checkpoint; an Off never claims that resets will be attempted. */
    reset(); power_stage_kind="reboot"; power_shutdown_stage("disk");
    assert(checkpoints==1 && strstr(durable,"stage=disk"));
    const char *plan=strstr(history,"reset plan=fixture");
    const char *fence=strstr(history,"shutdown stage=disk");
    assert(plan && fence && plan<fence);
    reset(); power_stage_kind="off"; power_shutdown_stage("disk");
    assert(checkpoints==1 && !strstr(history,"reset plan="));
    setvbuf(stdout,NULL,_IOLBF,0);
    reset(); maintenance_calls=0;
    assert(!power_syscall(CIUKI_POWER_END_SESSION) && maintenance_ending && maintenance_calls==1 && !stages);
    assert(!power_syscall(CIUKI_POWER_CANCEL_END_SESSION) && !maintenance_ending && maintenance_calls==2 && !stages);
    desktop.pid=7;
    assert(power_syscall(CIUKI_POWER_END_SESSION)==-EPERM && maintenance_calls==2);
    desktop.pid=42; power_running=true;
    assert(power_syscall(CIUKI_POWER_CANCEL_END_SESSION)==-EBUSY && maintenance_calls==2);
    power_running=false; power_progress=CIUKI_POWER_STOPPED;
    assert(power_syscall(CIUKI_POWER_CANCEL_END_SESSION)==-EBUSY && maintenance_calls==2);
    power_progress=CIUKI_POWER_UNCERTAIN;
    assert(power_syscall(CIUKI_POWER_END_SESSION)==-EBUSY && maintenance_calls==2);
    puts("PASS fx-t26 power maintenance: nonblocking end/cancel, authority, running/stopped/uncertain refusal");
    test_forced();
    test_hangdiag_ends();
    test_netlog_order();
    test_audio_settings_flush();
    test_refusal_component();
    reset(); assert(power_source_soft_off()==-EBUSY && !stages); /* no orderly proof yet */
    reset(); desktop.pid=7; assert(power_syscall(CIUKI_POWER_OFF)==-EPERM && !stages);
    reset(); assert(power_syscall(99)==-EINVAL && !stages);
    assert(power_syscall(CIUKI_POWER_QUERY)==3 && !stages);
    qualified=false; assert(power_syscall(CIUKI_POWER_QUERY)==1 && !stages);
    for (unsigned action=1;action<=2;action++) {
        reset(); sync_error=-EBUSY;
        assert(power_syscall(action)==-EBUSY && !strcmp(order,"S") && !disk.stopped);
        assert(strstr(durable,"storage flush failed"));
        reset(); sync_error=-EIO; assert(power_syscall(action)==-EIO && !strcmp(order,"S"));
        /* fx-shutdownL: a failed log/data barrier after irreversible storage
         * stop must still reach reset or soft-off, including repeated off. */
        for (unsigned fault=0;fault<2;fault++) {
            reset(); sync_error=fault ? -EIO : -ENOENT; stop_on_sync_error=true;
            assert(power_call(action)==(action==CIUKI_POWER_REBOOT ? POWER_RESET : -EIO));
            assert(!strcmp(order,action==CIUKI_POWER_REBOOT ? "SNQR" : "SNQP"));
            assert(storage_flushed && storage_flush_error==sync_error);
            assert(strstr(history,"continuing shutdown with dirty volumes"));
            if (action==CIUKI_POWER_OFF) {
                assert(power_syscall(action)==-EIO && !strcmp(order,"SNQPP"));
                assert(strstr(history,"storage=failed"));
            }
        }
        /* fx-reboot-busy point of no return: a restart resets anyway (hard PCI
         * reset first), a power off ends safe to turn off. */
        const int past=action==CIUKI_POWER_REBOOT ? POWER_RESET : -ENOTSUP;
        const char *stages_past=action==CIUKI_POWER_REBOOT ? "SNQH" : "SNQ";
        reset(); quiesce_error=-EBUSY; assert(power_call(action)==past && !strcmp(order,stages_past));
        if (action==CIUKI_POWER_OFF) assert(power_syscall(CIUKI_POWER_QUERY)&CIUKI_POWER_STOPPED);
        assert(strstr(history,"native quiesce failed") && strstr(history,"point of no return"));
        reset(); quiesce_error=-EIO; assert(power_call(action)==past && !strcmp(order,stages_past));
        /* A hard reset that does not take falls back to the 8042/triple fault. */
        if (action==CIUKI_POWER_REBOOT) { reset(); quiesce_error=-EIO; pci_reset_result=-ENOTSUP;
            assert(power_call(action)==POWER_RESET && !strcmp(order,"SNQHR")); pci_reset_result=0; }
    }
    reset(); assert(power_syscall(CIUKI_POWER_OFF)==-EIO && !strcmp(order,"SNQP"));
    assert(power_syscall(CIUKI_POWER_QUERY)&CIUKI_POWER_STOPPED);
    /* fx-t34-reboot: two more durable records, the netlog and bootstat stages. */
    assert(strstr(durable,"stopped devices and leases retained") && checkpoints==4);
    reset(); qualified=false;
    assert(power_syscall(CIUKI_POWER_OFF)==-ENOTSUP && !strcmp(order,"SNQ"));
    assert(strstr(durable,"safe to turn off") && strstr(durable,"provider=acpi"));
    /* APM uses the same path; a released provider leaves no soft-off. */
    reset(); provide(POWER_SOURCE_APM); assert(power_syscall(CIUKI_POWER_QUERY)==3);
    assert(power_syscall(CIUKI_POWER_OFF)==-EIO && !strcmp(order,"SNQP") && strstr(durable,"apm soft-off"));
    reset(); power_source_release(POWER_SOURCE_ACPI, false, 0); assert(power_syscall(CIUKI_POWER_QUERY)==1);
    assert(power_syscall(CIUKI_POWER_OFF)==-ENOTSUP && !strcmp(order,"SNQ") && strstr(durable,"provider=none"));
    reset(); if (!setjmp(reboot_return)) { (void)power_syscall(CIUKI_POWER_REBOOT); assert(0); }
    assert(!strcmp(order,"SNQR"));
    puts("PASS power runtime: authority, query, flush refusal, quiesce refusal, one ACPI/APM soft-off path after the stopped latch, retained diagnostics, reboot");
    test_setup_authority();
    test_repeated_requests();
    test_end_stage();
    test_g11();
    test_hibernate();
    test_s5_fallback();
    test_t34_reboot();
    return 0;
}
