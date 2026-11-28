/* F2 clock service, integer milliseconds only.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_CLOCK_H
#define CIUKI_CLOCK_H
#ifndef CIUKI_BUILD_EPOCH
#define CIUKI_BUILD_EPOCH 0 /* host tests; the kernel build passes the recorded UTC epoch */
#endif
#include <ciuki/process.h>
struct clock_seed {
    int64_t utc;
    uint64_t tick;
    uint32_t source;
    bool qualified, valid;
};
bool clock_fat_civil(uint16_t date, uint16_t time, int64_t *seconds); /* same calendar */
bool clock_fat_utc(uint16_t date, uint16_t time, int64_t *seconds);   /* FAT local -> UTC (G1) */
/* Inverse, with FAT's two-second truncation; false outside 1980..2107. */
bool clock_utc_fat(int64_t seconds, uint16_t *date, uint16_t *time);
void file_clock_init(int64_t build_epoch, bool qualified, bool valid,
                     uint16_t date, uint16_t time, uint8_t tenths, uint64_t tick);
void file_clock_start(int64_t build_epoch, bool rtc_qualified);
void file_clock_snapshot(struct clock_seed *out);
void file_clock_set_utc(int64_t);
/* Caller validates a representable UTC target; slew offsets are +/-1000 ms. */
void file_clock_adjust_ms(int64_t offset, bool slew);
uint64_t file_clock_realtime_wait(uint64_t ms);
bool file_clock_resync(void); /* RTC reseed after a firmware suspend; false: unchanged */
/* fx-ndis round 11: incremented whenever the system time steps (set, a
 * non-slew adjustment, the resume reseed); slews do not count. Weak for
 * harnesses without proc/clock.c. */
uint32_t file_clock_generation(void) __attribute__((weak));
void file_clock_tick(void); /* PIT, once per scheduled 1 ms quantum */
int file_clock_now(uint32_t clock, const struct process *, struct ciuki_timespec *out);
int file_clock_res(uint32_t clock, struct ciuki_timespec *out);
int file_sleep_deadline(const struct ciuki_timespec *, uint64_t now, uint64_t *deadline);
int file_nanosleep(uint32_t request, uint32_t remaining);
#endif
