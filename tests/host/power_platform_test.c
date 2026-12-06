/* The APM suspend-service owner (core/power_platform.c) with the production
 * APM provider/worker and power-source arbiter. Only firmware, the native
 * stop path, timers, the RTC clock and task/wait seams are replaced.
 * SPDX-License-Identifier: GPL-2.0-only */
#define CIUKI_CPU_H
#include <stdio.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/task.h>
#include <ciuki/sync.h>
#include <ciuki/power_source.h>
static uint32_t irq_save(void) { return 0x200; }
static void irq_restore(uint32_t f) { (void)f; }
#define P2V(p) ((void *)(uintptr_t)(p))
#define V2P(p) ((uint32_t)(uintptr_t)(p))
#include <ciuki/storage.h>
#include "../../src/kernel/core/apm.h"
static unsigned failures, checks, connects, disconnects, acks, offs, rejects, stops, timers, clocks, wakes;
static unsigned apm_tasks, platform_tasks, started;
static int stop_error, sleep_error_code, resume_error_code, firmware_failure;
static unsigned device_sleeps, device_resumes, video_sleeps, video_resumes, input_sleeps, input_resumes;
static unsigned display_holds, display_finishes, context_lost, resume_failures;
static unsigned fail_critical_entry, fail_critical_restore;
int power_devices_display_prepare(void) {display_holds++;return fail_critical_entry==1 ? -EIO : 0;}
void power_devices_display_finish(void) {display_finishes++;}
int display_power_suspend(void) {video_sleeps++;return fail_critical_entry==2 ? -EIO : 0;}
int display_power_resume(void) {video_resumes++;return fail_critical_restore==3 ? -EIO : 0;}
int input_power_suspend(void) {input_sleeps++;return fail_critical_entry==3 ? -EIO : 0;}
int input_power_resume(void) {input_resumes++;return fail_critical_restore==2 ? -EIO : 0;}
void ata_power_context_lost(void) {context_lost++;}
void power_devices_resume_failed(void) {resume_failures++;}

static bool fail_platform_task, clock_ok = true;
static uint16_t next_event;
static uint64_t ticks;
static char log_line[256], resume_line[256];
static struct task fake_tasks[4];
struct task *g_current;
struct ciuki_boot_info g_boot;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); failures++; } } while (0)
int biosvm_apm_call(struct biosvm_regs *r, uint32_t ms)
{
    CHECK(r->interrupt == 0x15 && ms && ms <= 2000);
    if(firmware_failure)return firmware_failure;
    r->flags = 0;
    switch (r->eax) {
    case 0x5300: r->eax = 0x0102; r->ebx = 0x504d; r->ecx = 0; break;
    case 0x5301: connects++; break;
    case 0x5304: disconnects++; break;
    case 0x5310: CHECK(!r->ebx); r->ecx=0; break;
    case 0x530e: r->eax = 0x0102; break;
    case 0x530a:
        if (r->ebx & 0x8000) { r->flags = 1; r->eax = 0x0900; break; } /* no battery sockets */
        r->ebx = 0x0100; r->ecx = 40; r->edx = 600; break;
    case 0x530b: if (next_event) { r->ebx = next_event; next_event = 0; } else { r->flags = 1; r->eax = 0x8000; } break;
    case 0x5307:
        CHECK(r->ebx == 1);
        if (r->ecx == 2) acks++; else if (r->ecx == 3) offs++; else if (r->ecx == 5) rejects++; else CHECK(false);
        break;
    default: CHECK(false);
    }
    return 0;
}
struct task *task_create_kernel(const char *name, void (*fn)(void *), void *arg, enum task_prio prio)
{
    (void)fn; CHECK(!arg && prio == P_DEVICE);
    if (!strcmp(name, "apm")) { apm_tasks++; return &fake_tasks[0]; }
    CHECK(!strcmp(name, "power-quiesce")); platform_tasks++;
    return fail_platform_task ? NULL : &fake_tasks[1];
}
void task_start(struct task *t) { CHECK(t == &fake_tasks[0] || t == &fake_tasks[1]); if (t == &fake_tasks[1]) started++; }
/* fx-kstart: a created worker that will never start is reaped. */
static unsigned killed, reaped;
void task_kill(struct task *t, int code) { CHECK(t == &fake_tasks[1] && code); killed++; }
void task_reap(struct task *t) { CHECK(t == &fake_tasks[1] && killed == reaped + 1); reaped++; }
void kwait_init(struct kwait *q) { memset(q, 0, sizeof(*q)); }
void kwait_wake_all(struct kwait *q) { (void)q; wakes++; }
bool kwait_wait_until(struct kwait *q, kwait_cond_fn cond, void *arg, uint64_t d) { (void)q; (void)d; return cond(arg); }
int power_devices_suspend(void) { device_sleeps++; return fail_critical_entry==4 ? -EIO : sleep_error_code; }
int power_devices_resume(void) { device_resumes++; return fail_critical_restore==1 ? -EIO : resume_error_code; }
int storage_power_init(void) { return 0; }
int storage_sync_bounded(uint64_t end) { (void)end; return 0; }
uint64_t deadline_after_ms(uint32_t ms) { return ticks + ms; }
bool deadline_passed(uint64_t end) { return ticks >= end; }
/* The call-73 stop path (network, audio, USB) and the time base. */
int power_devices_quiesce(void) { stops++; return stop_error; }
void pic_pit_resume(void) { timers++; }
/* fx-pirq round 2 (F5): the PIRQ links are re-applied with every firmware
 * resume that restores the PIC, and only then. */
static unsigned reroutes;
void pci_irq_resume(void) { reroutes++; CHECK(reroutes==timers); }
bool file_clock_resync(void) { clocks++; return clock_ok; }
void klog(const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt); vsnprintf(log_line, sizeof(log_line), fmt, ap); va_end(ap);
    if (strstr(log_line, "[power] platform resume")) memcpy(resume_line, log_line, sizeof(resume_line));
}
#include <ciuki/apm_ports.h>
int biosvm_apm_set_window(const struct apm_port_window *w) { CHECK(w && w->count); return 0; }
void biosvm_apm_io_snapshot(struct biosvm_apm_io *out) { *out = (struct biosvm_apm_io){0}; }
void biosvm_last_failure(struct biosvm_failure *out) { *out = (struct biosvm_failure){0}; }
#define APM_PLATFORM_HOST_CLOCK
static uint64_t now_us(void *ctx) { (void)ctx; return ticks * 1000; }
#include "../../src/kernel/core/power_source.c"
bool power_devices_resume_ready(void) { return false; }
#include "../../src/kernel/core/apm_platform.c"
#include "../../src/kernel/core/power_platform.c"
void task_sleep_ms(uint32_t ms) { ticks += ms; service_once(); }
/* A fresh boot's stop state under the same installed services (the arbiter
 * refuses a second installation once APM holds the reservation). */
static void reset_owner(void) {
    quiesce_stage=PLATFORM_IDLE;quiesce_result=0;suspend_stage=SLEEP_IDLE;
    resume_requested=time_restored=suspend_abandoned=false;critical_stage=0;suspend_result=restore_error=0;
}
/* One critical suspend: flush, DMA stop, firmware acknowledgement. */
static void critical_event(void) { next_event = 8; ticks += 1000; service_once(); }
int main(void)
{
    /* fx-18: the owner no longer depends on the RSDP (APM is admitted on a
     * firmware-owned ACPI machine); an OS-owned ACPI still excludes APM. */
    g_boot.acpi_rsdp_phys = 0xe0000; power_source_acpi_settled(CIUKI_POWER_OWNED);
    CHECK(discover() == -EBUSY && backend.state == APM_EXCLUDED && !connects && strstr(log_line, "acpi_owner"));
    acpi_settled = false; acpi_ownership = CIUKI_POWER_PENDING;
    g_boot.acpi_rsdp_phys = 0;
    g_boot.flags = CBI_F_HW_CHECK; CHECK(power_platform_start() == -EPERM && !platform_tasks); g_boot.flags = 0;
    /* No worker: no owner, never a success-returning substitute. */
    fail_platform_task = true;
    CHECK(power_platform_start() == -ENOMEM && platform_tasks == 1 && !power_source_platform_ready());
    CHECK(discover() == -ENOTSUP && !connects && strstr(log_line, "platform_quiesce_owner"));
    fail_platform_task = false;
    /* fx-kstart: the owner slot is refused after the worker exists: the
     * never-started worker is reaped; the retry below creates exactly one. */
    platform_ready = true;
    CHECK(power_platform_start() == -EBUSY && platform_tasks == 2 && killed == 1 && reaped == 1 && !started);
    platform_ready = false;

    /* Installed once, before APM: APM now connects on a pre-ACPI machine. */
    CHECK(!power_platform_start() && platform_tasks == 3 && started == 1 && power_source_platform_ready());
    CHECK(strstr(log_line, "owner=installed") && reaped == 1);
    CHECK(!power_platform_start() && platform_tasks == 3 && started == 1);
    const struct power_source_platform other = {.quiesce_dma = platform_quiesce_dma, .resume = platform_resume};
    CHECK(power_source_set_platform(&other) == -EBUSY);
    g_current = &fake_tasks[2]; apm_worker = &fake_tasks[0];
    CHECK(!discover() && connects == 1 && backend.state == APM_CONNECTED);
    CHECK(strstr(log_line, "connected=1"));
    struct power_source_ops acpi = {.soft_off = request_off};
    CHECK(power_source_reserve(POWER_SOURCE_ACPI, &acpi) == -EAGAIN); power_source_handoff_cancel();
    service_once();
    struct ciuki_power_status record; power_source_status(&record);
    CHECK(record.provider == CIUKI_POWER_PROVIDER_APM && record.ownership == CIUKI_POWER_OWNED &&
          record.batteries[0].remaining == 40 && record.batteries[0].seconds == 600);

    /* Critical suspend prepares and restores on the native worker. Firmware
     * continues polling and is acknowledged once, before completion. */
    critical_event();CHECK(backend.emergency && backend.stage==APM_STOP_DMA && !acks);
    service_once();CHECK(suspend_stage==SLEEP_REQUESTED && wakes && !device_sleeps && !acks);
    quiesce_step();CHECK(device_sleeps==1 && suspend_stage==SLEEP_PREPARED && !stops);
    service_once();CHECK(acks==1 && backend.emergency && backend.stage==APM_RESUME);
    CHECK(timers==1 && reroutes==1 && clocks==1 && !device_resumes);
    unsigned polled=backend.events;
    next_event=6;ticks+=1000;service_once();CHECK(backend.events==polled+1 && acks==1 && timers==1);
    quiesce_step();service_once();
    CHECK(!backend.emergency && backend.state==APM_CONNECTED && device_resumes==1 && suspend_stage==SLEEP_IDLE);
    /* A second cycle runs the owners again, rather than reusing S5 proof. */
    critical_event();service_once();quiesce_step();service_once();quiesce_step();service_once();
    CHECK(acks==2 && device_sleeps==2 && device_resumes==2 && !stops && timers==2);
    /* Timed-out preparation is still owned. It finishes after firmware
     * returns and must then restore before the provider completes. */
    critical_event();service_once();CHECK(suspend_stage==SLEEP_REQUESTED);
    ticks=backend.emergency_start+APM_QUIESCE_MS+1;service_once();
    CHECK(acks==3 && backend.emergency && backend.emergency_error==-V86_ETIMEDOUT && !stops);
    CHECK(platform_quiesce_dma(NULL,ticks+100)==-EBUSY);
    quiesce_step();service_once();
    CHECK(!backend.emergency && device_sleeps==3 && device_resumes==3 && suspend_stage==SLEEP_IDLE);
    /* Forced Off remains terminal and idempotent. Its resume notification
     * restores clocks, never restarts native devices. */
    CHECK(platform_quiesce_dma(NULL,ticks+100)==-EAGAIN);quiesce_step();
    CHECK(stops==1 && platform_quiesce_dma(NULL,ticks+100)==0);
    CHECK(platform_suspend_dma(NULL,ticks+100)==-EBUSY);
    unsigned r=device_resumes,t=timers,c=clocks;
    next_event=3;ticks+=1000;service_once();CHECK(timers==t+1 && reroutes==timers && clocks==c+1 && device_resumes==r);
    next_event=7;ticks+=1000;service_once();CHECK(timers==t+1 && reroutes==timers && clocks==c+2 && device_resumes==r);
    clock_ok=false;next_event=11;ticks+=1000;service_once();
    CHECK(timers==t+2 && reroutes==timers && clocks==c+3 && strstr(resume_line,"devices=terminal"));
    CHECK(backend.state==APM_CONNECTED);
    next_event=2;ticks+=1000;service_once();CHECK(rejects==1 && stops==1);
    /* Failed entry still acknowledges firmware and invokes rollback. A
     * refused reversible preparation falls back to the terminal fence (no
     * DMA crosses the transition); its proved rollback keeps the provider,
     * and the refusal stays diagnostic. A later cycle reuses the fence. */
    reset_owner();sleep_error_code=-ENOTSUP;
    critical_event();service_once();quiesce_step();
    CHECK(stops==2 && quiesce_stage==PLATFORM_DONE && suspend_stage==SLEEP_PREPARED);
    CHECK(strstr(log_line,"fallback=terminal result=0") != NULL);
    service_once();quiesce_step();service_once();
    CHECK(acks==4 && device_resumes==r && backend.state==APM_CONNECTED && !backend.emergency);
    CHECK(backend.emergency_error==-ENOTSUP && suspend_stage==SLEEP_IDLE && !restore_error);
    CHECK(platform_suspend_dma(NULL,ticks+100)==-EBUSY && platform_quiesce_dma(NULL,ticks+100)==0);
    critical_event();service_once();service_once();
    CHECK(acks==5 && stops==2 && device_sleeps==4 && backend.state==APM_CONNECTED && backend.emergency_error==-EBUSY);
    /* A failed unwind of a refused preparation is unprovable: retire. */
    reset_owner();sleep_error_code=-ENOTSUP;fail_critical_restore=2;
    critical_event();service_once();quiesce_step();service_once();quiesce_step();service_once();
    CHECK(acks==6 && stops==3 && backend.state==APM_FAILED && suspend_stage==SLEEP_IDLE);
    fail_critical_restore=0;
    /* Reconnect only the host fixture to probe a restoration failure. */
    reset_owner();backend.state=APM_CONNECTED;backend.connected=true;backend.reserved=true;
    sleep_error_code=0;resume_error_code=-EIO;
    critical_event();service_once();quiesce_step();service_once();quiesce_step();service_once();
    CHECK(acks==7 && backend.state==APM_FAILED && suspend_stage==SLEEP_IDLE);
    CHECK(video_sleeps==6 && video_resumes==6 && input_sleeps==6 && input_resumes==6);
    CHECK(display_holds==6 && display_finishes==6 && context_lost==4 && resume_failures==2);
    reset_owner();backend.state=APM_CONNECTED;backend.connected=true;backend.reserved=true;
    resume_error_code=0;source.active=true;source.error=0;source.provider=POWER_SOURCE_APM;
    provider_ops=(struct power_source_ops){.soft_off=request_off,.soft_off_forced=request_off_forced};
    critical_event();service_once();CHECK(suspend_stage==SLEEP_REQUESTED);
    firmware_failure=-EIO;ticks+=1000;service_once();
    CHECK(backend.state==APM_FAILED && suspend_abandoned && resume_requested);
    firmware_failure=0;quiesce_step();
    CHECK(suspend_stage==SLEEP_IDLE && device_sleeps==7 && device_resumes==5 && !critical_stage);
    reset_owner();backend.state=APM_CONNECTED;backend.connected=true;backend.reserved=true;
    source.active=true;source.error=0;source.provider=POWER_SOURCE_APM;
    provider_ops=(struct power_source_ops){.soft_off=request_off,.soft_off_forced=request_off_forced};
    backend.emergency=false;
    /* Soft-off is still call 73's: no Off before its stopped latch. */
    CHECK(power_source_soft_off() == -EBUSY && !offs);
    power_source_mark_stopped();
    int off_test=power_source_soft_off();
    CHECK(off_test == -EIO);CHECK(offs == 1);CHECK(disconnects == 3);CHECK(!apm_tasks);
    /* Every local preparation refusal unwinds completed earlier stages.
     * A failed restore still attempts all later reverse stages. */
    for(fail_critical_entry=1;fail_critical_entry<=4;fail_critical_entry++) {
        unsigned before_finish=display_finishes;
        CHECK(critical_prepare()==-EIO && !critical_stage);
        CHECK(display_finishes==before_finish+(fail_critical_entry>1));
    }
    fail_critical_entry=0;
    for(fail_critical_restore=1;fail_critical_restore<=3;fail_critical_restore++) {
        unsigned v=video_resumes,i=input_resumes,d=device_resumes,finished=display_finishes;
        CHECK(!critical_prepare() && critical_stage==4);
        CHECK(critical_restore(true)==-EIO && !critical_stage);
        CHECK(video_resumes==v+1 && input_resumes==i+1 && device_resumes==d+1 && display_finishes==finished+1);
    }
    fail_critical_restore=0;
    printf("APM platform owner: %u checks, %u failures\n", checks, failures);
    return failures != 0;
}
