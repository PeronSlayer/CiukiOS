/* Timing evidence (TSC, critical sections, timer gaps).
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_TIMING_H
#define CIUKI_TIMING_H

#include <stdint.h>
#include <stdbool.h>
#include <ciuki/ckm_export.h>

#define CRIT_BUDGET_US 100u

/* A ten-second window contains fewer than 10000 disjoint >1 ms sections.
 * Static diagnostic storage; no allocation, formatting or I/O in crit_end. */
#define TIMING_STALL_CAPACITY 10000u
struct timing_stall {
    uint64_t start_tsc, end_tsc;
    uint32_t site;
    const char *section;
};
struct timing_stall_stats {
    uint64_t start_tsc, end_tsc, per_ms;
    uint64_t period_min_us, period_max_us, period_mean_us, jitter_us;
    uint32_t count, dropped;
};
struct timing_stats;
void timing_stalls_begin(void);
/* Freeze counters with the trace, before period analysis can add latency.
 * The optional second output is the existing timing snapshot for this window. */
void timing_stalls_end(struct timing_stall_stats *, struct timing_stats *);
/* Frozen trace only; copies one record under a fixed-size IRQ section. */
bool timing_stall_get(unsigned index, struct timing_stall *);
/* Feed a measured no-work gap into the active diagnostic trace. */
void timing_stall_observe(uint64_t start, uint64_t end, const char *section) __attribute__((weak));

struct timing_stats {
    uint32_t tsc_khz;
    uint32_t critical_us;
    uint32_t critical_ns;
    uint32_t budget_violations;
    uint32_t gaps_software, gaps_unclassified;
    uint64_t pit_irqs;
    uint32_t critical_site;
    const char *critical_section; /* static label, otherwise "irq_save" */
    uint32_t critical_work_us, firmware_us, firmware_gaps, unclassified_irqoff;
    uint32_t raw_work_us, raw_firmware_us; /* charges for the raw maximum's owner/site */
    char interrupt_owner[16];
    uint32_t work_site;
    const char *work_section;
    char work_owner[16];
    uint32_t pic_mask_writes, pic_mask_out_max_us;
    char unclassified_task[16];
    uint32_t unclassified_task_id, unclassified_worker_site;
};

extern uint64_t g_tsc_per_ms;
/* fx-kmod K2: the calibration through an accessor (kernel.h ktime_read_u64). */
#if __STDC_HOSTED__
static inline uint64_t ktime_tsc_per_ms(void) { return g_tsc_per_ms; }
#else
CKM_EXPORT uint64_t ktime_tsc_per_ms(void);   /* 0 until calibrated */
#endif
void crit_begin(void);
void crit_end(void);
bool crit_begin_inactive(void) __attribute__((weak));
void crit_label(const char *section) __attribute__((weak));
void crit_owner(const char *owner, uint32_t site) __attribute__((weak));
void timing_timer_irq(void);
void timing_calibrate(void);
void timing_reset(void);
void timing_snapshot(struct timing_stats *s);
void timing_pic_mask_write(uint64_t cycles) __attribute__((weak));
/* fx-hangdiag: the interrupt-off section open now (start 0: none), its
 * label, owner and call site; lock-free, for the lockup reports. */
void crit_snapshot(uint64_t *start, const char **section, char owner[16], uint32_t *site) __attribute__((weak));

#endif
