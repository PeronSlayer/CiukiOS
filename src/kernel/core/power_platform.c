/* APM device/time owner. Critical suspend uses reversible device stages;
 * forced Off alone uses the terminal quiesce fence. One device worker owns
 * both, including preparation still running at the critical deadline.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/arch.h>
#include <ciuki/task.h>
#include <ciuki/sync.h>
#include <ciuki/clock.h>
#include <ciuki/power_source.h>
#include <ciuki/power_sleep.h>
#include <ciuki/input.h>
#include <ciuki/display.h>
#include <ciuki/registry.h>

extern int power_devices_quiesce(void);

enum { PLATFORM_IDLE, PLATFORM_REQUESTED, PLATFORM_DONE };
static struct task *quiesce_worker;
static struct kwait quiesce_wake;
static int quiesce_stage, quiesce_result;
static bool owner_installed;
enum { SLEEP_IDLE, SLEEP_REQUESTED, SLEEP_RUNNING, SLEEP_PREPARED, SLEEP_DONE };
static unsigned suspend_stage;
static int suspend_result;
/* First native restoration failure of the current critical cycle (unwind
 * of a refused preparation, or restoration after firmware returned). Only
 * this retires the provider; a refused preparation alone is diagnostic. */
static int restore_error;
static bool resume_requested, time_restored, suspend_abandoned;

static unsigned critical_stage;
static int critical_restore(bool firmware_returned)
{
    int first=0,e;
    if(critical_stage>=4) {
        if(firmware_returned)ata_power_context_lost();
        first=power_devices_resume();
    }
    if(critical_stage>=3 && (e=input_power_resume()) && !first)first=e;
    if(critical_stage>=2 && (e=display_power_resume()) && !first)first=e;
    if(critical_stage>=1)power_devices_display_finish();
    critical_stage=0;
    if(first) {power_devices_resume_failed();if(!restore_error)restore_error=first;}
    return first;
}
static int critical_prepare(void)
{
    int e=power_devices_display_prepare();if(e)return e;critical_stage=1;
    e=display_power_suspend();if(e)goto failed;critical_stage=2;
    e=input_power_suspend();if(e)goto failed;critical_stage=3;
    e=power_devices_suspend();if(e)goto failed;critical_stage=4;
    return 0;
failed:;
    int restored=critical_restore(false);return restored ? restored : e;
}
static bool quiesce_requested(void *arg) { (void)arg; return quiesce_stage == PLATFORM_REQUESTED || suspend_stage == SLEEP_REQUESTED ||
    (suspend_stage == SLEEP_PREPARED && resume_requested); }
static void quiesce_step(void)
{
    uint32_t saved = irq_save();
    bool prepare = suspend_stage == SLEEP_REQUESTED;
    bool restore = suspend_stage == SLEEP_PREPARED && resume_requested;
    if (prepare || restore) suspend_stage = SLEEP_RUNNING;
    irq_restore(saved);
    if (prepare || restore) {
        int e = prepare ? critical_prepare() : suspend_result;
        if (prepare && e) {
            /* Critical suspend cannot be refused (APM 1.2 4.3.9): firmware
             * powers down whatever we answer. A refused reversible
             * preparation therefore falls back to the terminal fence, as
             * before reversible suspend existed, so no network, audio or
             * USB DMA crosses the transition. Its failure keeps uncertain
             * claims quarantined; forced Off later reuses this result. */
            int q=power_devices_quiesce();
            klog("[power] platform critical prepare=%d fallback=terminal result=%d",e,q);
            saved=irq_save();quiesce_result=q;quiesce_stage=PLATFORM_DONE;irq_restore(saved);
        }
        saved=irq_save();suspend_result=e;
        bool wake=restore || resume_requested;
        suspend_stage=SLEEP_PREPARED;irq_restore(saved);
        if (wake) {
            (void)critical_restore(true);
            saved=irq_save();
            suspend_stage=suspend_abandoned && !restore_error ? SLEEP_IDLE : SLEEP_DONE;irq_restore(saved);
        }
        return;
    }
    int e = power_devices_quiesce();
    klog("[power] platform stage=quiesce_dma result=%d", e);
    uint32_t f = irq_save(); quiesce_result = e; quiesce_stage = PLATFORM_DONE; irq_restore(f);
}
static void quiesce_main(void *arg)
{
    (void)arg;
    for (;;) if (kwait_wait_until(&quiesce_wake, quiesce_requested, 0, UINT64_MAX)) quiesce_step();
}
static int platform_quiesce_dma(void *ctx, uint64_t deadline_ms)
{
    (void)ctx;
    uint32_t f = irq_save();
    if (suspend_stage != SLEEP_IDLE) { irq_restore(f); return -EBUSY; }
    bool start = quiesce_stage == PLATFORM_IDLE;
    if (start) quiesce_stage = PLATFORM_REQUESTED;
    int now = quiesce_stage, result = quiesce_result;
    irq_restore(f);
    if (start) kwait_wake_all(&quiesce_wake);
    if (now == PLATFORM_DONE) return result;
    /* An expired deadline still starts the stop: the request is recorded
     * as a timeout, never as quiescence. */
    return deadline_passed(deadline_ms) ? -ETIMEDOUT : -EAGAIN;
}
static int platform_suspend_dma(void *ctx, uint64_t deadline_ms)
{
    (void)ctx;
    uint32_t f=irq_save();
    bool start=suspend_stage==SLEEP_IDLE;
    /* Only a new cycle is refused after the terminal fence; the cycle that
     * fell back to it still reports its own preparation result. */
    if (start && quiesce_stage!=PLATFORM_IDLE) {irq_restore(f);return -EBUSY;}
    if(start) {suspend_stage=SLEEP_REQUESTED;suspend_result=restore_error=0;resume_requested=time_restored=suspend_abandoned=false;}
    unsigned stage=suspend_stage;int result=suspend_result;irq_restore(f);
    if(start)kwait_wake_all(&quiesce_wake);
    if(stage==SLEEP_PREPARED)return result;
    return deadline_passed(deadline_ms) ? -ETIMEDOUT : -EAGAIN;
}
/* APM 1.2 notifications: 3 normal resume, 4 critical resume, 11 standby
 * resume (firmware may have reprogrammed the PIC/PIT), 7 update time. */
static int platform_resume(void *ctx, uint16_t event, uint16_t info)
{
    (void)ctx; (void)info;
    bool timers = event == 3 || event == 4 || event == 11;
    uint32_t f=irq_save();
    bool sleeping=suspend_stage!=SLEEP_IDLE;
    bool sync_time=!sleeping || !time_restored || !timers;
    if(sleeping && timers)time_restored=true;
    irq_restore(f);
    if(sync_time) {
        /* fx-pirq: an APM resume may also have reset the PIRQ router and
         * the ELCR to the firmware's values (Linux re-routes and restores
         * the ELCR on every resume, APM included). */
        if(timers){pic_pit_resume();pci_irq_resume();}
        bool clock=file_clock_resync();
        klog("[power] platform resume event=%u timers=%u clock=%s devices=%s",event,timers,
             clock ? "rtc" : "unchanged",sleeping ? "restoring" :
             quiesce_stage==PLATFORM_IDLE ? "running" : "terminal");
    }
    if(timers && sleeping) {
        f=irq_save();
        if(suspend_stage==SLEEP_DONE) {
            int result=restore_error;suspend_stage=SLEEP_IDLE;resume_requested=false;
            irq_restore(f);return result;
        }
        resume_requested=true;irq_restore(f);kwait_wake_all(&quiesce_wake);
        return -EAGAIN;
    }
    return 0;
}
/* Provider fault while preparation is pending: the native worker keeps
 * ownership and unwinds it. A failed cleanup remains unavailable; a proved
 * cleanup can release the sleep slot without a departed APM consumer. */
void power_platform_abort_suspend(void)
{
    uint32_t f=irq_save();
    if(suspend_stage!=SLEEP_IDLE) {suspend_abandoned=true;resume_requested=true;}
    irq_restore(f);kwait_wake_all(&quiesce_wake);
}
int power_platform_start(void)
{
    if (owner_installed) return 0;
    if (g_boot.flags & (CBI_F_SAFE_MODE | CBI_F_HW_CHECK)) return -EPERM;
    kwait_init(&quiesce_wake);
    quiesce_worker = task_create_kernel("power-quiesce", quiesce_main, NULL, P_DEVICE);
    if (!quiesce_worker) { klog("[power] platform owner=none reason=worker"); return -ENOMEM; }
    static const struct power_source_platform services = {
        .quiesce_dma = platform_quiesce_dma, .resume = platform_resume, .suspend_dma = platform_suspend_dma};
    int e = power_source_set_platform(&services);
    if (e) {
        /* fx-kstart: the worker never started: reap it, so a retry creates one task. */
        task_kill(quiesce_worker, e); task_reap(quiesce_worker); quiesce_worker = 0;
        klog("[power] platform owner=none error=%d", e); return e;
    }
    task_start(quiesce_worker);
    owner_installed = true;
    klog("[power] platform owner=installed services=quiesce_dma,resume,suspend_dma acpi_tables=%u", g_boot.acpi_rsdp_phys != 0);
    return 0;
}
