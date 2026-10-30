/* fx-gameport amendment 4: production scheduler/PIT/PIC/VM accounting.
 * CPU instructions and context switches are deterministic host transport.
 * The scheduler chooses the next VM; the replay never alternates them.
 * SPDX-License-Identifier: GPL-2.0-only */
#define _POSIX_C_SOURCE 200809L
#include <ciuki/task.h>
/* The production scheduler's optional hooks must be declared weak before
 * their definitions in the VM harness, as with separate kernel units. */
extern uint32_t dosvm_task_quantum(const struct task *, uint32_t) __attribute__((weak));
extern const struct task *dosvm_task_focus(void) __attribute__((weak));
extern const struct task *dosvm_task_irq(void) __attribute__((weak));
extern const struct task *dosvm_task_present(void) __attribute__((weak));
extern uint32_t dosvm_task_cr3(const struct task *, uint32_t) __attribute__((weak));
extern uint32_t dosvm_task_esp0(const struct task *, uint32_t) __attribute__((weak));
extern void dosvm_task_switch(const struct task *) __attribute__((weak));
extern void dosvm_tick(void) __attribute__((weak));
#define main dosvm_fixture_main
#include "dosvm_test.c"
#undef main

uint32_t g_quantum_ticks = 10, g_starvation_boosts;
uint64_t g_idle_ticks, g_task_switches, g_task_switches_other, g_switch_target;
volatile bool g_measure_stop;
static struct task scheduler_idle;
void file_clock_tick(void) { }
#define biosvm_task_cr3(t,c) ((void)(t),(c))
#define biosvm_task_esp0(t,s) ((void)(t),(s))
#define write_cr3(c) ((void)(c))
#define vmm_kernel_pd() 0u
#define tss_set_kernel_stack(s) ((void)(s))
#define proc_task_switch(t) ((void)(t))
#define fpu_task_switch(t) ((void)(t))
#define switch_context(a,b) ((void)(a),(void)(b))
#define arch_io_install(r,n) ((void)(r),(void)(n))
extern void ndis_user_switch(const struct task *) __attribute__((weak));
#include "dosvm_scheduler.inc"

int main(void)
{
    ram = calloc(HOST_PAGES, PAGE_SIZE); CHECK(ram);
    g_tsc_per_ms = 1000;
    struct dosvm *v[2]; struct v86_frame frame[2];
    for (unsigned i = 0; i < 2; i++) {
        v[i] = dospic_vm(0); frame[i] = cur;
        v[i]->started = v[i]->info.dos_ready = true; v[i]->ticks = g_ticks;
        v[i]->owner_pid = 1; v[i]->window_input = true;
        device_out(v[i], 0x43, 0x34);
        device_out(v[i], 0x40, 1193 & 255); device_out(v[i], 0x40, 1193 >> 8);
        perf_boundary(v[i], 0); v[i]->perf.resume_phase = 1;
    }
    scheduler_idle = (struct task){.id=100, .state=T_RUNNING, .prio=P_IDLE};
    scheduler_idle.all_next = v[0]->task; v[0]->task->all_next = v[1]->task;
    all_tasks = idle_task = &scheduler_idle; g_current = idle_task;
    (void)next_id;
    rq_push(v[0]->task); rq_push(v[1]->task);
    unsigned foreground[2] = {0}, services[2] = {0}, phase_progress[2] = {0};
    unsigned isr_left[2] = {0}, last_progress[2] = {0}, max_gap[2] = {0};
    unsigned focus_changes = 0, backlog = 0;
    for (unsigned tick = 0; tick < 4000; tick++) {
        if (!(tick % 200)) {
            for (unsigned i = 0; i < 2; i++) {
                if (tick) CHECK(foreground[i] - phase_progress[i] >= 3);
                phase_progress[i] = foreground[i];
            }
            CHECK(dosvm_input_focus(v[(tick / 200) & 1]->info.key, true)); focus_changes++;
        }
        if (!tick || g_need_resched) replay_schedule();
        CHECK(g_current == v[0]->task || g_current == v[1]->task);
        unsigned i = g_current == v[1]->task;
        struct task *selected = g_current;
        cur = frame[i];
        /* Snapshot the other VM: its runnable off-CPU devices must freeze. */
        uint64_t other = v[1-i]->pit.us;
        step(v[i], 0x20, 0); g_current = selected;
        if (dosvm_irq_held(v[i], 0)) {
            if (!isr_left[i]) { isr_left[i] = i ? 7 : 1; services[i]++; }
            timer_cpu(v[i], 1000); /* one guest ISR quantum */
            if (!--isr_left[i]) {
                device_out(v[i], 0x20, 0x20); dospic_iret(v[i], 0); g_current = selected;
                CHECK(!(v[i]->monitor.pic[0].irr & 1));
            }
        } else {
            timer_cpu(v[i], 1000); foreground[i]++;
            unsigned gap = tick - last_progress[i];
            if (gap > max_gap[i]) max_gap[i] = gap;
            last_progress[i] = tick;
        }
        frame[i] = cur;
        CHECK(v[1-i]->pit.us == other);
        for (unsigned k = 0; k < 2; k++) {
            unsigned pending = v[k]->pit.owed + !!(v[k]->monitor.pic[0].irr & 1);
            CHECK(pending <= 2 && !(v[k]->irq.owed & 1));
            if (pending > backlog) backlog = pending;
            CHECK(tick - last_progress[k] < 80);
        }
        g_ticks++; host_clock_tick(); g_current = selected;
        replay_sched_tick();
    }
    CHECK(focus_changes == 20 && foreground[0] > 200 && foreground[1] > 200);
    CHECK(services[0] > 200 && services[1] > 200 && max_gap[0] < 80 && max_gap[1] < 80);
    printf("fx-gameport amendment 4 production scheduler: focus_changes=%u foreground=%u/%u IRQ0=%u/%u ISR=1/7 ms max_foreground_gap=%u/%u ms backlog=%u PASS\n",
           focus_changes, foreground[0], foreground[1], services[0], services[1], max_gap[0], max_gap[1], backlog);
    /* Cancel intrusive scheduler timers before freeing the VM task records. */
    perf_switch(0); g_current = &caller;
    for (unsigned i = 0; i < 2; i++) {
        ktimer_cancel(&v[i]->task->ready_timer); rq_remove(v[i]->task);
        destroy(v[i], true);
    }
    empty(); free(ram); fflush(stdout); return 0;
}
