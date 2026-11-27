/* 8259A pair (master 0x20-0x27, slave 0x28-0x2F, explicit EOI) and PIT
 * channel 0 at nominal 1000 Hz (mode 2, divisor 1193).
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/arch.h>
#include <ciuki/cpu.h>
#include <ciuki/task.h>
#include <ciuki/timing.h>
#include <ciuki/cpustat.h>
#include <ciuki/win32.h>
#include <ciuki/work.h>
extern void w32_shared_tick(void) __attribute__((weak));
extern void serial_tick(void) __attribute__((weak));

/* Drivers open a line when publishing its handler, then gate requests at
 * the device. Runtime IMR changes are quarantine, chain deferral/rearm or
 * explicit hardware checks; every changed mask remains counted below. */
static uint8_t mask_master = 0xFF, mask_slave = 0xFF;
volatile uint64_t g_ticks;

void pic_init(void)
{
    outb(0x21, 0xFF);
    outb(0xA1, 0xFF);
    outb(0x20, 0x11); io_wait();         /* ICW1: edge, cascade, ICW4 */
    outb(0xA0, 0x11); io_wait();
    outb(0x21, 0x20); io_wait();         /* ICW2: vector bases */
    outb(0xA1, 0x28); io_wait();
    outb(0x21, 0x04); io_wait();         /* ICW3: slave on IRQ2 */
    outb(0xA1, 0x02); io_wait();
    outb(0x21, 0x01); io_wait();         /* ICW4: 8086, normal EOI */
    outb(0xA1, 0x01); io_wait();
    mask_master = mask_slave = 0xFF;
    outb(0x21, mask_master);
    outb(0xA1, mask_slave);
}

void pic_unmask(unsigned irq)
{
    if (irq >= 16) return;
    /* Open the cascade once, separately. Each mask transaction is one OUT;
     * ordinary updates follow Linux i8259.c, not the ICW init delays. */
    if (irq >= 8) pic_unmask(2);
    uint32_t f = irq_save();
    uint8_t *mask = irq < 8 ? &mask_master : &mask_slave;
    uint8_t next = *mask & (uint8_t)~(1u << (irq & 7));
    if (next != *mask) {
        *mask = next;
        uint64_t start = g_cpu_tsc ? read_tsc_serialized() : 0;
        outb(irq < 8 ? 0x21 : 0xA1, next);
        uint64_t elapsed = g_cpu_tsc ? read_tsc_serialized() - start : 0;
        if (timing_pic_mask_write) timing_pic_mask_write(elapsed);
    }
    irq_restore(f);
}

void pic_mask(unsigned irq)
{
    if (irq >= 16) return;
    uint32_t f = irq_save();
    uint8_t *mask = irq < 8 ? &mask_master : &mask_slave;
    uint8_t next = *mask | (uint8_t)(1u << (irq & 7));
    if (next != *mask) {
        *mask = next;
        uint64_t start = g_cpu_tsc ? read_tsc_serialized() : 0;
        outb(irq < 8 ? 0x21 : 0xA1, next);
        uint64_t elapsed = g_cpu_tsc ? read_tsc_serialized() - start : 0;
        if (timing_pic_mask_write) timing_pic_mask_write(elapsed);
    }
    irq_restore(f);
}

static void shared_tick_work(void *arg)
{
    (void)arg;
    if (w32_shared_tick) w32_shared_tick(); /* the PID 1 deadline wake, IF enabled */
}
/* fx-fsload: the Win32 shared page (tick, interrupt and system time, one
 * page for every process: win32/counter.c) is a few stores under IF=0 and
 * is published here on every tick, as the clock interrupt updates
 * KUSER_SHARED_DATA's tick and interrupt time on Windows NT. Queuing it
 * woke device-work 1000 times a second: 2000 of the idle desktop's 6250
 * switches a second and device-work#9 at 47-50 permille in T23 trial
 * 712f000a. The deferred part, the PID 1 deadline wake, runs every 100 ms. */
extern void w32_shared_publish(void) __attribute__((weak));
/* fx-t34-reboot: the restart watchdog of call 73 (core/power_stage.c). */
extern void power_watchdog_tick(void) __attribute__((weak));
/* fx-sessionr2: the scheduler stall watchdog (core/sched_watchdog.c). */
extern void sched_watchdog_tick(const struct trap_frame *) __attribute__((weak));
/* fx-hangdiag: phases, NMI check, TCO kicks (core/hangdiag.c). */
extern void hangdiag_tick(const struct trap_frame *) __attribute__((weak));
#define SHARED_SERVICE_TICKS 100u
static void timer_irq(struct trap_frame *tf)
{
    g_ticks++;
    if (power_watchdog_tick) power_watchdog_tick();   /* past a restart's point of no return only */
    /* f1-94: the PIT top half in marked phases (UART rearm and shared-tick
     * queueing, timing/SMI sample, scheduler accounting, timer transfer). */
    if (cpu_irqoff_mark) cpu_irqoff_mark(CPU_IRQOFF_TICK_SERIAL);
    if (serial_tick) serial_tick();  /* idle TX rearm only; no polling or FIFO writes */
    if (w32_shared_publish) w32_shared_publish();
    if (w32_shared_tick && !(g_ticks % SHARED_SERVICE_TICKS)) kwork_queue(shared_tick_work, 0);
    if (cpu_irqoff_mark) cpu_irqoff_mark(CPU_IRQOFF_TICK_TIMING);
    timing_timer_irq();
    if (cpu_irqoff_mark) cpu_irqoff_mark(CPU_IRQOFF_TICK_SCHED);
    sched_tick();
    /* fx-sessionr2: name the task that keeps every other one off the CPU
     * (core/sched_watchdog.c); a few compares per tick otherwise. */
    if (sched_watchdog_tick) sched_watchdog_tick(tf);
    if (hangdiag_tick) hangdiag_tick(tf);
}

void pit_init(void)
{
    outb(0x43, 0x34);                    /* channel 0, lo/hi, mode 2 */
    outb(0x40, 1193 & 0xFF);
    outb(0x40, 1193 >> 8);
    irq_set_handler(0, timer_irq);
    pic_unmask(0);
}

/* After a firmware suspend/resume (APM): the BIOS may have reinitialized
 * the 8259A pair or reprogrammed PIT channel 0 (Linux v6.12 apm_32.c
 * reinit_timer and i8259A_resume do the same). Repeat the ICW sequence,
 * restore the current masks (ICW1 clears the IMR) and the 1000 Hz rate. */
void pic_pit_resume(void)
{
    uint32_t f = irq_save();
    outb(0x20, 0x11); io_wait();
    outb(0xA0, 0x11); io_wait();
    outb(0x21, 0x20); io_wait();
    outb(0xA1, 0x28); io_wait();
    outb(0x21, 0x04); io_wait();
    outb(0xA1, 0x02); io_wait();
    outb(0x21, 0x01); io_wait();
    outb(0xA1, 0x01); io_wait();
    outb(0x21, mask_master);
    outb(0xA1, mask_slave);
    outb(0x43, 0x34);
    outb(0x40, 1193 & 0xFF);
    outb(0x40, 1193 >> 8);
    irq_restore(f);
}

uint32_t ticks_lo(void) { return (uint32_t)g_ticks; }

static uint16_t pit_latch(void)
{
    outb(0x43, 0); /* channel 0 count latch, preserves mode */
    uint16_t count = inb(0x40);
    return count | (uint16_t)inb(0x40) << 8;
}
uint64_t arch_w32_counter(void)
{
    static uint64_t previous;
    uint32_t flags = irq_save();
    uint64_t ticks = g_ticks;
    uint16_t before = pit_latch();
    outb(0x20, 0x0a); /* master IRR, no EOI or interrupt-mask mutation */
    bool pending = !!(inb(0x20) & 1);
    uint16_t after = pit_latch();
    uint64_t sample = w32_counter_sample(ticks, before, pending, after);
    /* The PIC cannot count multiple missed periods. A long IRQ-disabled
     * interval may lose elapsed time, but never makes QPC run backwards. */
    if (sample < previous) sample = previous;
    previous = sample;
    irq_restore(flags);
    return sample;
}
