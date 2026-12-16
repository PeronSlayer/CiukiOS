/* PIT-backed counter and i386 shared-page sequence publication.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/clock.h>
#include <ciuki/win32.h>
#include <ciuki/w32_objects.h>
#include <ciuki/mm.h>
#include <ciuki/systime.h>
/* t23-render (trial image c42f556e, 2026-10-25): every Win32 process maps
 * one and the same section page at CIUKI_W32_SHARED (sections.c
 * w32_shared_map), as Windows NT maps KUSER_SHARED_DATA into every process
 * and updates it from the clock interrupt. The tick used to publish that
 * page again for each live Win32 process through ua_range, ua_read and three
 * ua_write calls: five linear walks over all of the process's extents below
 * 0x7FFE0000, every millisecond, on the device-work thread. With the Quake
 * III installer running, one tick took 1.0-1.08 ms ([work] budget exceeded
 * site=shared_tick_work) and device-work held 274-342 permille of the CPU
 * with 1169-1198 budget overruns per 2 s window. The page is now written
 * once per tick through the kernel direct map: no extent walk, no
 * per-process work. */
/* fx-safedisc round 6: a KSYSTEM_TIME in Windows' order (high2, low, high1),
 * so a reader that sees high1 == high2 has a consistent value. */
static void ksystem_store(volatile struct ciuki_w32_ksystem_time *k, uint64_t value)
{
    k->high2 = (int32_t)(value >> 32);
    __asm__ volatile("" ::: "memory");
    k->low = (uint32_t)value;
    __asm__ volatile("" ::: "memory");
    k->high1 = (int32_t)(value >> 32);
    __asm__ volatile("" ::: "memory");
}
/* fx-safedisc round 6: the millisecond count GetTickCount returns, from the
 * PIT tick (ticks * W32_PIT_DIVISOR * 1000 / W32_PIT_HZ, kernel32 time.c). */
uint64_t w32_shared_ms(uint64_t ticks)
{
    return ticks * W32_PIT_DIVISOR * 1000u / W32_PIT_HZ;
}
void w32_shared_publish(void)
{
    struct ciuki_timespec now;
    uint64_t system = 0;
    if (!file_clock_now(CLOCK_REALTIME, 0, &now) && now.tv_sec >= -11644473600LL)
    {
        uint64_t seconds = (uint64_t)now.tv_sec + 11644473600ULL;
        uint32_t fraction = (uint32_t)now.tv_nsec / 100;
        system = seconds > (UINT64_MAX - fraction) / 10000000 ? UINT64_MAX :
            seconds * 10000000 + fraction;
    }
    /* sections.c clears the frame with interrupts enabled before it frees
     * the page; with interrupts off here the page cannot go away mid-write. */
    uint32_t f = irq_save();
    uint32_t frame = w32_shared_frame;
    if (frame) {
        volatile uint8_t *page = P2V(frame);
        /* CiukiOS's own block (abi.h CIUKI_W32_SHARED_PRIVATE). */
        volatile struct ciuki_w32_shared *s =
            (volatile struct ciuki_w32_shared *)(page + CIUKI_W32_SHARED_PRIVATE);
        uint64_t ticks = g_ticks, interrupt = ticks * 10000;
        s->sequence = (s->sequence + 1) | 1;
        __asm__ volatile("" ::: "memory");
        s->tick = (uint32_t)ticks;
        s->interrupt_lo = (uint32_t)interrupt; s->interrupt_hi = (uint32_t)(interrupt >> 32);
        s->system_lo = (uint32_t)system; s->system_hi = (uint32_t)(system >> 32);
        __asm__ volatile("" ::: "memory");
        s->sequence = s->sequence + 1;
        /* fx-safedisc round 6: Windows XP's KUSER_SHARED_DATA (abi.h struct
         * ciuki_w32_kuser), as Wine publishes it (server/fd.c
         * set_user_shared_data_time): TickCountLow and TickCount are the
         * millisecond count with TickCountMultiplier 1 << 24, InterruptTime
         * 100 ns units of the same count, SystemTime UTC. */
        volatile struct ciuki_w32_kuser *k = (volatile struct ciuki_w32_kuser *)page;
        uint64_t ms = w32_shared_ms(ticks);
        ksystem_store(&k->interrupt_time, ms * 10000u);
        ksystem_store(&k->system_time, system);
        ksystem_store(&k->tick_count, ms);
        k->tick_count_low = (uint32_t)ms;
        /* fx-safedisc round 8 (L1): the multiplier only after a tick, and only
         * here (w32_shared_init leaves it 0): KERNEL32's GetTickCount takes
         * multiplier 0 as "not published" and asks the kernel (time.c
         * shared_ticks), so it never reads the 0 of a new page. IA-32 keeps
         * the store order; the barrier keeps the compiler's. */
        __asm__ volatile("" ::: "memory");
        k->tick_count_multiplier = CIUKI_W32_KUSER_TICK_MULTIPLIER;
    }
    irq_restore(f);
}
/* fx-safedisc round 6: KUSER_SHARED_DATA.TimeZoneBias, UTC minus local time
 * in 100 ns units, refreshed every SHARED_SERVICE_TICKS by w32_shared_tick
 * (proc/process.c) outside the PIT interrupt, as Wine refreshes it once a
 * second (server/fd.c). Without the time-zone service it stays 0 (UTC). */
#pragma weak timezone_offset_at
void w32_shared_zone(void)
{
    if (!w32_shared_frame || !timezone_offset_at)
        return;
    struct ciuki_timespec now;
    if (file_clock_now(CLOCK_REALTIME, 0, &now))
        return;
    int64_t bias = -(int64_t)timezone_offset_at(now.tv_sec) * 10000000;
    uint32_t f = irq_save();
    uint32_t frame = w32_shared_frame;
    if (frame)
        ksystem_store(&((volatile struct ciuki_w32_kuser *)P2V(frame))->time_zone_bias, (uint64_t)bias);
    irq_restore(f);
}
/* fx-safedisc round 6: the fixed KUSER_SHARED_DATA fields, written when the
 * shared page is mapped (sections.c w32_shared_map) beside the system call
 * gate; the same values every time. */
#pragma weak pmm_total_usable
void w32_shared_init(void *base)
{
    volatile struct ciuki_w32_kuser *k = base;
    static const char root[] = "C:\\WINDOWS";
    for (unsigned i = 0; i < sizeof(root); i++)
        k->nt_system_root[i] = (uint16_t)(uint8_t)root[i];
    /* TickCountMultiplier: w32_shared_publish, with the first tick (round 8). */
    k->nt_product_type = 1;            /* NtProductWinNt: a workstation */
    k->product_type_is_valid = 1;
    k->nt_major_version = CIUKI_W32_KUSER_NT_MAJOR;
    k->nt_minor_version = CIUKI_W32_KUSER_NT_MINOR;
    k->system_call = CIUKI_W32_NT_GATE;
    k->system_call_return = CIUKI_W32_NT_RETURN;
    k->suite_mask = 0;                 /* as the version shim's OSVERSIONINFOEX */
    k->kd_debugger_enabled = 0;        /* no kernel debugger */
    k->reserved1 = 0x7FFEFFFFu;        /* highest user address (GetSystemInfo) */
    k->reserved3 = CIUKI_W32_LIMIT;    /* start of the system range */
    /* ProcessorFeatures, as kernel32's IsProcessorFeaturePresent answers
     * (time.c): PF_COMPARE_EXCHANGE_DOUBLE 2, PF_MMX_INSTRUCTIONS_AVAILABLE 3,
     * PF_XMMI_INSTRUCTIONS_AVAILABLE 6, PF_RDTSC_INSTRUCTION_AVAILABLE 8. */
    uint32_t a = 1, b, c = 0, d;
    __asm__ volatile("cpuid" : "+a"(a), "=b"(b), "+c"(c), "=d"(d));
    (void)b;
    k->processor_features[2] = !!(d & (1u << 8));
    k->processor_features[3] = !!(d & (1u << 23));
    k->processor_features[6] = !!(d & (1u << 25));
    k->processor_features[8] = !!(d & (1u << 4));
    k->number_of_physical_pages = pmm_total_usable ? pmm_total_usable() : 0;
}
