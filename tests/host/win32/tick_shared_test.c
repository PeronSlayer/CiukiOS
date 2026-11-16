/* fx-q3mesa: GetTickCount reads the IRQ0-published shared page (no
 * W32_COUNTER call) and agrees with the counter at every tick boundary,
 * against sdk/win32/kernel32/time.c and the frozen ciuki_w32_shared layout.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <w32/kernel32.h>
#include <w32/shims.h>
static DWORD last, calls;
static uint64_t counter_value;
static struct ciuki_w32_compat shims;
const struct ciuki_w32_compat *w32_shim_current(void) { return &shims; }
static struct w32_teb teb;
_Thread_local struct w32_teb *w32_model_teb = &teb;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "tick shared %u: %s\n", __LINE__, #c); exit(1); } } while (0)
DWORD W32API GetLastError(void) { return last; }
void W32API SetLastError(DWORD n) { last = n; }
int k32_status(int32_t s) { if (s) SetLastError(31); return s == 0; }
void *w32_copy(void *a, const void *b, ULONG n) { return memmove(a, b, n); }
void *w32_fill(void *a, uint8_t b, ULONG n) { return memset(a, b, n); }
ULONG w32_strlen(const char *s) { return s ? (ULONG)strlen(s) : 0; }
void w32_diag(const char *e, const char *m, const char *n) { (void)e; (void)m; (void)n; }
int32_t w32_ciuki_call(void *record, uint32_t n) {
  CHECK(n == sizeof(struct ciuki_w32_counter));
  struct ciuki_w32_counter *a = record;
  CHECK(a->header.operation == W32_COUNTER);
  calls++;
  a->value_lo = (uint32_t)counter_value; a->value_hi = (uint32_t)(counter_value >> 32);
  a->frequency_lo = W32_PIT_HZ; a->frequency_hi = 0;
  return 0;
}
extern const volatile struct ciuki_w32_shared *k32_shared_page;
static struct ciuki_w32_shared page;
/* The writer protocol of kernel/proc/win32/counter.c w32_shared_publish. */
static void publish(uint64_t ticks) {
  page.sequence = (page.sequence + 1) | 1;
  uint64_t interrupt = ticks * 10000;
  page.tick = (uint32_t)ticks;
  page.interrupt_lo = (uint32_t)interrupt; page.interrupt_hi = (uint32_t)(interrupt >> 32);
  page.sequence = page.sequence + 1;
}
static DWORD syscall_ms(uint64_t ticks, uint32_t phase) {
  counter_value = ticks * W32_PIT_DIVISOR + phase;
  k32_shared_page = 0;
  DWORD before = calls, ms = GetTickCount();
  CHECK(calls == before + 1);
  k32_shared_page = &page;
  return ms;
}
int main(void) {
  CHECK(sizeof(struct ciuki_w32_shared) == 24 && CIUKI_W32_SHARED == 0x7FFE0000u);
  /* No page (host models) and a page before the first tick keep the call. */
  counter_value = 5 * W32_PIT_DIVISOR;
  CHECK(GetTickCount() == 4 && calls == 1);
  k32_shared_page = &page;
  CHECK(GetTickCount() == 4 && calls == 2);
  /* Published ticks: no call, and the counter's value at the boundary. */
  static const uint64_t samples[] = {1, 999, 1000, 7000, 3600551, 86400000, 0xFFFFFFFFull, 0x100000000ull,
                                     4295626000ull, 1ull << 40};
  for (unsigned i = 0; i < sizeof(samples) / sizeof(samples[0]); i++) {
    uint64_t t = samples[i];
    DWORD expected = syscall_ms(t, 0);
    publish(t);
    DWORD before = calls, ms = GetTickCount();
    CHECK(calls == before && ms == expected);
    CHECK(ms == (DWORD)(t * W32_PIT_DIVISOR * 1000 / W32_PIT_HZ));
    /* Never above QueryPerformanceCounter, at most one tick behind it. */
    DWORD later = syscall_ms(t, W32_PIT_DIVISOR - 1), next = syscall_ms(t + 1, 0);
    CHECK((DWORD)(later - ms) <= 1 && (DWORD)(next - ms) <= 1);
  }
  /* One hour of 1193-count periods is 3 599 450 ms, as with W32_COUNTER. */
  publish(3600000); CHECK(GetTickCount() == 3599450);
  /* 32-bit wrap after 2^32 ms, like Windows. */
  uint64_t wrap = (((1ull << 32) * W32_PIT_HZ) + W32_PIT_HZ - 1) / (W32_PIT_DIVISOR * 1000ull);
  publish(wrap - 1); DWORD a = GetTickCount();
  publish(wrap + 1); DWORD b = GetTickCount();
  CHECK(a > 0xFFFFF000u && b < 0x1000u && (DWORD)(b - a) <= 2);
  /* A write in progress (odd sequence) is never returned: bounded retries
   * fall back to the call. */
  page.sequence |= 1; counter_value = 77 * W32_PIT_DIVISOR;
  DWORD before = calls; CHECK(GetTickCount() == 76 && calls == before + 1);
  page.sequence++;
  /* winmm timeGetTime is GetTickCount (audio/timers.c). */
  puts("PASS GetTickCount shared tick: no call after the first tick, counter-equal at boundaries, wrap, write-in-progress fallback");
  return 0;
}
