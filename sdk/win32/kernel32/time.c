/* Gregorian conversion in the Windows FILETIME epoch; G1 local time and
 * time zone from the system time-zone service (syscall-97 record over the
 * Win32 transport), UTC when the service is unavailable.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/kernel32.h>
#include <w32/shims.h>
#include <ciuki/abi.h>
#include <ciuki/tzdata.h>
/* The one rule evaluator of the kernel, libciuki and the tests (MIT). */
#include "../../../src/kernel/lib/tzrule.c"
static int leap(unsigned y) { return !(y % 4) && (y % 100 || !(y % 400)); }
static unsigned days(unsigned y, unsigned m) {
  static const uint8_t d[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  return d[m - 1] + (m == 2 && leap(y));
}
static uint64_t before(unsigned y) {
  uint64_t n = y - 1;
  return n * 365 + n / 4 - n / 100 + n / 400;
}
BOOL W32API SystemTimeToFileTime(const SYSTEMTIME *s, FILETIME *out) {
  if (!s || !out || s->year < 1601 || s->year > 30827 || s->month < 1 ||
      s->month > 12 || s->day < 1 || s->day > days(s->year, s->month) ||
      s->hour > 23 || s->minute > 59 || s->second > 59 ||
      s->milliseconds > 999) {
    SetLastError(87);
    return 0;
  }
  uint64_t d = before(s->year) - before(1601) + s->day - 1;
  for (unsigned m = 1; m < s->month; m++)
    d += days(s->year, m);
  uint64_t n =
      (((d * 24 + s->hour) * 60 + s->minute) * 60 + s->second) * 10000000 +
      s->milliseconds * 10000u;
  *out = (FILETIME){(DWORD)n, (DWORD)(n >> 32)};
  return 1;
}
BOOL W32API FileTimeToSystemTime(const FILETIME *f, SYSTEMTIME *out) {
  if (!f || !out || f->high & 0x80000000u) {
    SetLastError(87);
    return 0;
  }
  uint64_t n = ((uint64_t)f->high << 32) | f->low;
  uint64_t d = n / 864000000000ull;
  uint64_t rem = n % 864000000000ull;
  unsigned y = 1601;
  uint64_t left = d;
  /* At most 400 iterations after skipping complete Gregorian cycles. */
  y += (unsigned)(left / 146097) * 400;
  left %= 146097;
  while (left >= (unsigned)(365 + leap(y))) {
    left -= 365 + leap(y);
    y++;
  }
  unsigned m = 1;
  while (left >= days(y, m)) {
    left -= days(y, m);
    m++;
  }
  SYSTEMTIME s = {.year = (uint16_t)y,
                  .month = (uint16_t)m,
                  .day = (uint16_t)(left + 1),
                  .weekday = (uint16_t)((d + 1) % 7)};
  s.hour = (uint16_t)(rem / 36000000000ull);
  rem %= 36000000000ull;
  s.minute = (uint16_t)(rem / 600000000ull);
  rem %= 600000000ull;
  s.second = (uint16_t)(rem / 10000000);
  s.milliseconds = (uint16_t)((rem % 10000000) / 10000);
  *out = s;
  return 1;
}
LONG W32API CompareFileTime(const FILETIME *a, const FILETIME *b) {
  uint64_t x = ((uint64_t)a->high << 32) | a->low,
           y = ((uint64_t)b->high << 32) | b->low;
  return x < y ? -1 : x > y ? 1 : 0;
}
static int counter(struct ciuki_w32_counter *a) {
  w32_fill(a, 0, sizeof(*a));
  a->header = K32_HEADER(W32_COUNTER, *a);
  return k32_status(w32_ciuki_call(a, sizeof(*a)));
}
/* fx-q3mesa: GetTickCount (and winmm timeGetTime) read the clock tick that
 * IRQ0 publishes in the read-only page every Win32 process maps at
 * CIUKI_W32_SHARED (kernel counter.c), as Windows NT reads
 * KUSER_SHARED_DATA and Wine user_shared_data, with no ring transition. The
 * W32_COUNTER call latched the PIT with seven port accesses per call; Quake
 * III (Sys_Milliseconds) and the WinMM mixer pass issue it many times per
 * frame. The value is the counter's at the last tick boundary:
 * ticks * W32_PIT_DIVISOR * 1000 / W32_PIT_HZ, never above the W32_COUNTER
 * value (QueryPerformanceCounter) and less than one tick behind it.
 * fx-safedisc round 6: the page has Windows XP's layout (abi.h struct
 * ciuki_w32_kuser) and GetTickCount reads it as Windows does: TickCount at
 * 0x320, a KSYSTEM_TIME read high1, low, high2 and taken when the two high
 * parts agree (Wine 10.0 kernelbase/sync.c GetTickCount64), converted with
 * TickCountMultiplier and a shift right by 24 (Geoff Chappell,
 * "KUSER_SHARED_DATA"). The kernel publishes the millisecond count with the
 * multiplier 1 << 24, so the conversion returns it unchanged, and code that
 * reads TickCountLow or TickCount with the multiplier gets the same value.
 * A page not yet published (multiplier 0), a value that keeps changing
 * under the reader and the host models without the page keep the call. */
#ifdef W32_HOST_MODEL
const volatile uint8_t *k32_shared_page __attribute__((weak));
#define K32_SHARED k32_shared_page
#else
#define K32_SHARED ((const volatile uint8_t *)(uintptr_t)CIUKI_W32_SHARED)
#endif
static int shared_ticks(DWORD *ms) {
  const volatile uint8_t *base = K32_SHARED;
  if (!base)
    return 0;
  const volatile struct ciuki_w32_kuser *k = (const volatile struct ciuki_w32_kuser *)base;
  uint32_t multiplier = k->tick_count_multiplier;
  if (!multiplier)
    return 0;
  for (unsigned tries = 0; tries < 16; tries++) {
    int32_t high = k->tick_count.high1;
    __asm__ volatile("" ::: "memory");
    uint32_t low = k->tick_count.low;
    __asm__ volatile("" ::: "memory");
    if (high == k->tick_count.high2) {
      *ms = (DWORD)((((uint64_t)low * multiplier) >> 24) + (((uint64_t)(uint32_t)high * multiplier) << 8));
      return 1;
    }
  }
  return 0;
}
DWORD W32API GetTickCount(void) {
  DWORD ms;
  if (shared_ticks(&ms))
    return ms;
  struct ciuki_w32_counter a;
  if (!counter(&a))
    return 0;
  uint64_t n = ((uint64_t)a.value_hi << 32) | a.value_lo;
  return (DWORD)(n * 1000 / a.frequency_lo);
}
BOOL W32API QueryPerformanceCounter(int64_t *p) {
  if (!p) {
    SetLastError(87);
    return 0;
  }
  struct ciuki_w32_counter a;
  if (!counter(&a))
    return 0;
  *p = (int64_t)(((uint64_t)a.value_hi << 32) | a.value_lo);
  return 1;
}
BOOL W32API QueryPerformanceFrequency(int64_t *p) {
  if (!p) {
    SetLastError(87);
    return 0;
  }
  struct ciuki_w32_counter a;
  if (!counter(&a))
    return 0;
  *p = a.frequency_lo;
  return 1;
}
void W32API GetSystemTimeAsFileTime(FILETIME *f) {
  if (!f)
    return;
  struct ciuki_w32_system_args a = {.action = W32_S_TIME};
  a.header = K32_HEADER(W32_SYSTEM, a);
  if (k32_status(w32_ciuki_call(&a, sizeof(a))))
    *f = (FILETIME){a.low, a.high};
}
void W32API GetSystemTime(SYSTEMTIME *s) {
  FILETIME f;
  GetSystemTimeAsFileTime(&f);
  FileTimeToSystemTime(&f, s);
}
#define K32_UNIX_EPOCH 11644473600ll /* seconds from 1601-01-01 to 1970-01-01 */
static uint64_t ft64(const FILETIME *f) { return ((uint64_t)f->high << 32) | f->low; }
static FILETIME ftmk(uint64_t n) { return (FILETIME){(DWORD)n, (DWORD)(n >> 32)}; }
#ifdef W32_HOST_MODEL
/* Host harnesses (64-bit) answer the record directly: the wire carries a
 * 32-bit address. Absent: the service is unavailable. */
int32_t k32_zone_host(struct ciuki_w32_system_args *, struct ciuki_time_zone *) __attribute__((weak));
#endif
/* One operation on the system time-zone record; 0 with SetLastError. */
static int k32_zone(struct ciuki_time_zone *z, uint32_t op) {
  struct ciuki_w32_system_args a = {.action = W32_S_TIME_ZONE};
  a.header = K32_HEADER(W32_SYSTEM, a);
  z->version = CIUKI_TIME_VERSION;
  z->size = sizeof(*z);
  z->operation = op;
  a.low = K32_PTR(z);
  a.extra = sizeof(*z);
#ifdef W32_HOST_MODEL
  if (!k32_zone_host || !k32_status(k32_zone_host(&a, z)))
    return 0;
#else
  if (!k32_status(w32_ciuki_call(&a, sizeof(a))))
    return 0;
#endif
  if (a.error) {
    SetLastError(a.error);
    return 0;
  }
  return 1;
}
static int k32_rule(const struct ciuki_time_zone *z, struct tzr *r) {
  if (!tzr_parse(z->rule, r))
    return 0;
  if (!(z->flags & CIUKI_TIME_AUTO_DST))
    r->has_dst = 0;
  return 1;
}
/* Current bias in seconds east of UTC, 0 without the service. Microsoft
 * "File Times": FileTimeToLocalFileTime and FAT conversions use the
 * CURRENT time-zone and daylight-saving settings. */
int64_t k32_current_bias(void) {
  struct ciuki_time_zone z;
  DWORD last = GetLastError();
  if (!k32_zone(&z, CIUKI_TIME_GET)) {
    SetLastError(last);
    return 0;
  }
  return (int64_t)z.offset_minutes * 60;
}
void W32API GetLocalTime(SYSTEMTIME *s) {
  FILETIME f;
  GetSystemTimeAsFileTime(&f);
  struct ciuki_time_zone z;
  struct tzr r;
  DWORD last = GetLastError();
  if (k32_zone(&z, CIUKI_TIME_GET) && k32_rule(&z, &r)) {
    uint64_t n = ft64(&f);
    int64_t unix_seconds = (int64_t)(n / 10000000u) - K32_UNIX_EPOCH;
    f = ftmk((uint64_t)((int64_t)n + (int64_t)tzr_offset(&r, unix_seconds, 0) * 10000000));
  } else
    SetLastError(last);
  FileTimeToSystemTime(&f, s);
}
static void k32_wide(WCHAR *out, const char *in) {
  unsigned i = 0;
  for (; in && in[i] && i < 31; i++)
    out[i] = (uint8_t)in[i];
  out[i] = 0;
}
/* TIME_ZONE_INFORMATION transition: wDay is the week (5 = last), wDayOfWeek
 * the weekday, local wall time of the change (Microsoft,
 * TIME_ZONE_INFORMATION). POSIX Mm.w.d maps one to one; a time past 24:00
 * (Egypt's "M10.5.4/24") is written as 23:59:59.999, as Windows does. */
static SYSTEMTIME k32_when(const struct tzr_when *w) {
  SYSTEMTIME s = {0, 0, 0, 0, 0, 0, 0, 0};
  if (w->kind != TZR_DATE_M)
    return s;
  int32_t sec = w->seconds;
  s.month = w->month;
  s.weekday = w->wday;
  s.day = w->week;
  if (sec < 0)
    sec = 0;
  if (sec >= 86400) {
    s.hour = 23; s.minute = 59; s.second = 59; s.milliseconds = 999;
  } else {
    s.hour = (uint16_t)(sec / 3600);
    s.minute = (uint16_t)(sec / 60 % 60);
    s.second = (uint16_t)(sec % 60);
  }
  return s;
}
DWORD W32API GetTimeZoneInformation(TIME_ZONE_INFORMATION *t) {
  if (!t) {
    SetLastError(87);
    return ~0u;
  }
  w32_fill(t, 0, sizeof(*t));
  struct ciuki_time_zone z;
  struct tzr r;
  DWORD last = GetLastError();
  if (!k32_zone(&z, CIUKI_TIME_GET) || !tzr_parse(z.rule, &r)) {
    SetLastError(last);
    k32_wide(t->standard_name, "Coordinated Universal Time");
    return 0;
  }
  static volatile ULONG once;
  if (!__atomic_exchange_n(&once, 1, __ATOMIC_RELAXED))
    w32_diag("load", "kernel32.dll", z.zone[0] ? z.zone : z.rule);
  int index = ciuki_tz_find(z.zone);
  const struct ciuki_tz_zone *row = index >= 0 ? &ciuki_tz_zones[index] : 0;
  t->bias = -z.standard_minutes;
  k32_wide(t->standard_name, row ? row->standard : z.standard_name);
  k32_wide(t->daylight_name, row && row->daylight[0] ? row->daylight : z.daylight_name[0] ? z.daylight_name : (row ? row->standard : z.standard_name));
  if (!r.has_dst || !(z.flags & CIUKI_TIME_AUTO_DST))
    return 0; /* TIME_ZONE_ID_UNKNOWN: no daylight time is applied */
  t->daylight_bias = -(r.dst_offset - r.std_offset) / 60;
  t->daylight_date = k32_when(&r.start);
  t->standard_date = k32_when(&r.end);
  return (z.flags & CIUKI_TIME_DAYLIGHT) ? 2 : 1;
}
/* Microsoft TIME_ZONE_INFORMATION: transition wall clocks use the bias of
 * the phase BEFORE the change. Work in milliseconds so even the sum of
 * two extreme LONG biases cannot overflow signed FILETIME arithmetic. */
static int k32_transition_valid(const SYSTEMTIME *s) {
  if (!s->month || s->month > 12 || s->hour > 23 || s->minute > 59 ||
      s->second > 59 || s->milliseconds > 999)
    return 0;
  if (!s->year)
    return s->weekday <= 6 && s->day >= 1 && s->day <= 5;
  return s->year >= 1601 && s->year <= 30827 && s->day >= 1 &&
         s->day <= days(s->year, s->month);
}
static int64_t k32_transition_ms(const SYSTEMTIME *s, int64_t year) {
  if (s->year)
    year = s->year;
  unsigned day = s->day;
  if (!s->year) {
    int64_t first = tzr_days_from_civil(year, s->month, 1);
    unsigned count = (unsigned)(tzr_days_from_civil(
        year + (s->month == 12), s->month == 12 ? 1 : s->month + 1, 1) - first);
    day = 1 + (7 + s->weekday - tzr_weekday(first)) % 7 + 7 * (s->day - 1);
    if (day > count)
      day -= 7; /* occurrence 5 means the last weekday */
  }
  return (tzr_days_from_civil(year, s->month, day) + K32_UNIX_EPOCH / 86400) *
             86400000 +
         s->hour * 3600000ll + s->minute * 60000ll + s->second * 1000ll +
         s->milliseconds;
}
static int k32_daylight(const TIME_ZONE_INFORMATION *z, int64_t utc) {
  int64_t latest = INT64_MIN, earliest = INT64_MAX;
  int phase = 0, before_first = 0;
  for (unsigned daylight = 0; daylight < 2; daylight++) {
    const SYSTEMTIME *s = daylight ? &z->daylight_date : &z->standard_date;
    int64_t bias = (int64_t)z->bias + (daylight ? z->standard_bias : z->daylight_bias);
    int64_t year;
    unsigned month, day;
    /* Find neighbouring occurrences in the wall clock preceding this
     * transition. This also handles UTC/local years that differ. */
    tzr_civil_from_days(tzr_floor_div(utc - bias * 60000, 86400000) -
                           K32_UNIX_EPOCH / 86400, &year, &month, &day);
    for (int delta = -1; delta <= 1; delta++) {
      int64_t when = k32_transition_ms(s, year + delta) + bias * 60000;
      if (when < earliest) {
        earliest = when;
        before_first = !daylight;
      }
      if (when <= utc && when > latest) {
        latest = when;
        phase = (int)daylight;
      }
      if (s->year)
        break; /* an absolute date occurs once, never yearly */
    }
  }
  return latest == INT64_MIN ? before_first : phase;
}
/* NULL means the active system rule, not its lossy TZI snapshot: POSIX
 * transitions can fall outside 00:00..23:59 (Jerusalem uses /26). */
static int64_t k32_system_adjustment(int64_t ms, int to_utc) {
  struct ciuki_time_zone z;
  struct tzr r;
  DWORD last = GetLastError();
  if (!k32_zone(&z, CIUKI_TIME_GET) || !k32_rule(&z, &r)) {
    SetLastError(last);
    return 0; /* existing UTC fallback when the service is unavailable */
  }
  int64_t seconds = tzr_floor_div(ms, 1000) - K32_UNIX_EPOCH;
  int32_t offset;
  if (to_utc) {
    bool standard_dst, daylight_dst;
    tzr_offset(&r, seconds - r.std_offset, &standard_dst);
    tzr_offset(&r, seconds - r.dst_offset, &daylight_dst);
    /* Microsoft's inverse chooses daylight in both gaps and overlaps;
     * tzr_local_to_utc's automatic gap policy instead chooses standard. */
    offset = standard_dst || daylight_dst ? r.dst_offset : r.std_offset;
  } else
    offset = tzr_offset(&r, seconds, 0);
  return -(int64_t)offset * 1000;
}
static BOOL k32_specific_time(const TIME_ZONE_INFORMATION *zone,
                             const SYSTEMTIME *in, SYSTEMTIME *out, int to_utc) {
  FILETIME f;
  if (!in || !out || !SystemTimeToFileTime(in, &f)) {
    SetLastError(87);
    return 0;
  }
  int64_t t = (int64_t)(ft64(&f) / 10000u);
  int64_t adjustment;
  if (!zone)
    adjustment = k32_system_adjustment(t, to_utc);
  else {
    int has_dst = zone->standard_date.month || zone->daylight_date.month;
    if (has_dst && (!k32_transition_valid(&zone->standard_date) ||
                    !k32_transition_valid(&zone->daylight_date))) {
      SetLastError(87);
      return 0;
    }
    int64_t standard = (int64_t)zone->bias + (has_dst ? zone->standard_bias : 0);
    int64_t daylight = (int64_t)zone->bias + zone->daylight_bias;
    int is_dst = 0;
    if (has_dst) {
      /* For a repeated or skipped local time, Microsoft specifies the
       * daylight bias. Testing both candidate UTC phases covers either
       * sign and any size of daylight adjustment, without assuming 1 hour. */
      is_dst = to_utc ? k32_daylight(zone, t + daylight * 60000) ||
                           k32_daylight(zone, t + standard * 60000)
                     : k32_daylight(zone, t);
    }
    adjustment = (is_dst ? daylight : standard) * 60000;
  }
  t += to_utc ? adjustment : -adjustment;
  uint64_t limit = (before(30828) - before(1601)) * 86400000ull;
  if (t < 0 || (uint64_t)t >= limit) {
    SetLastError(87);
    return 0;
  }
  f = ftmk((uint64_t)t * 10000u);
  return FileTimeToSystemTime(&f, out);
}
BOOL W32API SystemTimeToTzSpecificLocalTime(const TIME_ZONE_INFORMATION *zone,
                                         const SYSTEMTIME *utc, SYSTEMTIME *local) {
  return k32_specific_time(zone, utc, local, 0);
}
BOOL W32API TzSpecificLocalTimeToSystemTime(const TIME_ZONE_INFORMATION *zone,
                                         const SYSTEMTIME *local, SYSTEMTIME *utc) {
  return k32_specific_time(zone, local, utc, 1);
}
static int k32_set(const SYSTEMTIME *s, uint32_t op) {
  FILETIME f;
  if (!s || !SystemTimeToFileTime(s, &f)) {
    SetLastError(87);
    return 0;
  }
  struct ciuki_time_zone z;
  w32_fill(&z, 0, sizeof(z));
  int64_t seconds = (int64_t)(ft64(&f) / 10000000u) - K32_UNIX_EPOCH;
  if (op == CIUKI_TIME_SET_LOCAL)
    z.local_seconds = seconds;
  else
    z.utc_seconds = seconds;
  return k32_zone(&z, op);
}
/* SetLocalTime/SetSystemTime: the caller needs the time authority (the
 * SE_SYSTEMTIME_NAME equivalent); otherwise ERROR_PRIVILEGE_NOT_HELD.
 * wDayOfWeek is ignored. The kernel converts local time with the rule of
 * the new date, so the documented second SetLocalTime call is harmless. */
BOOL W32API SetLocalTime(const SYSTEMTIME *s) { return k32_set(s, CIUKI_TIME_SET_LOCAL); }
BOOL W32API SetSystemTime(const SYSTEMTIME *s) { return k32_set(s, CIUKI_TIME_SET_UTC); }
/* fx-gap61 w32r2: SetTimeZoneInformation. Windows 98 stores the record in
 * the registry (the TimeZoneInformation key of the current control set) and converts
 * with it at once (Microsoft Learn SetTimeZoneInformation; Wine 10.0
 * kernelbase SetTimeZoneInformation -> RtlSetTimeZoneInformation, which
 * writes the same registry values). Here the system time-zone record is the
 * kernel's (CIUKI_TIME_SET_ZONE, the Date/Time control panel path): UTC is
 * kept and local time follows the new rule, as on Windows. A record equal
 * to a zone of the Date/Time list (same standard name, bias and
 * transitions) selects that zone; the same zone without transition dates is
 * that zone with automatic daylight-saving adjustment off (what the Windows
 * 98 Date/Time applet writes when the box is cleared). Any other record
 * becomes an unnamed POSIX rule with numeric abbreviations; its Windows
 * names are not stored (the kernel record keeps POSIX abbreviations only).
 * An absolute transition (wYear set) becomes the POSIX Jn day of that date,
 * recurring every year. */
static int k32_tz_copy(char *out, const char *in, unsigned cap) {
  for (unsigned i = 0; i < cap; i++)
    if (!(out[i] = in[i])) return 1;
  return 0;
}
static int k32_wide_equal(const WCHAR *w, const char *a) {
  unsigned i = 0;
  for (; i < 32 && a[i]; i++)
    if (w[i] != (uint8_t)a[i]) return 0;
  return i < 32 && !w[i];
}
static int k32_time_equal(const SYSTEMTIME *a, const SYSTEMTIME *b) {
  return a->year == b->year && a->month == b->month && a->weekday == b->weekday && a->day == b->day &&
         a->hour == b->hour && a->minute == b->minute && a->second == b->second &&
         a->milliseconds == b->milliseconds;
}
struct k32_text { char *p; unsigned n, cap; int bad; };
static void k32_text_put(struct k32_text *t, const char *s) {
  for (; *s; s++) {
    if (t->n + 1 >= t->cap) { t->bad = 1; return; }
    t->p[t->n++] = *s;
  }
  t->p[t->n] = 0;
}
static void k32_text_num(struct k32_text *t, uint32_t v, unsigned width) {
  char d[12]; unsigned n = 0;
  do { d[n++] = (char)('0' + v % 10); v /= 10; } while (v);
  while (n < width) d[n++] = '0';
  char out[13]; unsigned k = 0;
  while (n) out[k++] = d[--n];
  out[k] = 0; k32_text_put(t, out);
}
/* POSIX offset: positive west of UTC, h[:mm]. */
static void k32_text_offset(struct k32_text *t, int32_t minutes_west) {
  if (minutes_west < 0) { k32_text_put(t, "-"); minutes_west = -minutes_west; }
  k32_text_num(t, (uint32_t)minutes_west / 60, 1);
  if (minutes_west % 60) { k32_text_put(t, ":"); k32_text_num(t, (uint32_t)minutes_west % 60, 2); }
}
/* Numeric abbreviation "<+hhmm>" of an offset east of UTC (IANA style). */
static void k32_text_abbr(struct k32_text *t, int32_t minutes_east) {
  k32_text_put(t, minutes_east < 0 ? "<-" : "<+");
  if (minutes_east < 0) minutes_east = -minutes_east;
  k32_text_num(t, (uint32_t)minutes_east / 60, 2);
  if (minutes_east % 60) k32_text_num(t, (uint32_t)minutes_east % 60, 2);
  k32_text_put(t, ">");
}
static int k32_text_when(struct k32_text *t, const SYSTEMTIME *s) {
  if (!s->month || s->month > 12 || s->hour > 23 || s->minute > 59 || s->second > 59) return 0;
  k32_text_put(t, ",");
  if (!s->year) {
    if (s->day < 1 || s->day > 5 || s->weekday > 6) return 0;
    k32_text_put(t, "M"); k32_text_num(t, s->month, 1); k32_text_put(t, ".");
    k32_text_num(t, s->day, 1); k32_text_put(t, "."); k32_text_num(t, s->weekday, 1);
  } else {
    if (s->day < 1 || s->day > tzr_month_days(s->year, s->month)) return 0;
    int64_t n = tzr_days_from_civil(s->year, s->month, s->day) - tzr_days_from_civil(s->year, 1, 1) + 1;
    if (tzr_leap(s->year) && s->month > 2) n--;   /* Jn never counts 29 February */
    k32_text_put(t, "J"); k32_text_num(t, (uint32_t)n, 1);
  }
  k32_text_put(t, "/"); k32_text_num(t, s->hour, 1);
  if (s->minute || s->second) { k32_text_put(t, ":"); k32_text_num(t, s->minute, 2); }
  if (s->second) { k32_text_put(t, ":"); k32_text_num(t, s->second, 2); }
  return 1;
}
static int k32_zone_rule(const TIME_ZONE_INFORMATION *z, char *out, unsigned cap) {
  struct k32_text t = {out, 0, cap, 0};
  int32_t standard = z->bias + z->standard_bias, daylight = z->bias + z->daylight_bias;
  out[0] = 0;
  k32_text_abbr(&t, -standard); k32_text_offset(&t, standard);
  if (z->daylight_date.month && z->standard_date.month) {
    k32_text_abbr(&t, -daylight); k32_text_offset(&t, daylight);
    if (!k32_text_when(&t, &z->daylight_date) || !k32_text_when(&t, &z->standard_date)) return 0;
  }
  return !t.bad;
}
BOOL W32API SetTimeZoneInformation(const TIME_ZONE_INFORMATION *z) {
  if (!z) { SetLastError(87); return 0; }
  struct ciuki_time_zone q;
  w32_fill(&q, 0, sizeof(q));
  int has_dst = z->daylight_date.month && z->standard_date.month;
  for (unsigned i = 0; i < CIUKI_TZ_ZONE_COUNT; i++) {
    const struct ciuki_tz_zone *row = &ciuki_tz_zones[i];
    struct tzr r;
    if (!k32_wide_equal(z->standard_name, row->standard) || !tzr_parse(row->tz, &r) ||
        z->bias + z->standard_bias != -r.std_offset / 60)
      continue;
    if (has_dst) {
      SYSTEMTIME start = k32_when(&r.start), end = k32_when(&r.end);
      if (!r.has_dst || z->daylight_bias + z->bias != -r.dst_offset / 60 ||
          !k32_time_equal(&z->daylight_date, &start) || !k32_time_equal(&z->standard_date, &end))
        continue;
    }
    if (!k32_tz_copy(q.zone, row->id, sizeof(q.zone)) || !k32_tz_copy(q.rule, row->tz, sizeof(q.rule)))
      continue;
    q.flags = has_dst ? CIUKI_TIME_AUTO_DST : 0;
    return k32_zone(&q, CIUKI_TIME_SET_ZONE);
  }
  struct tzr check;
  if (!k32_zone_rule(z, q.rule, sizeof(q.rule)) || !tzr_parse(q.rule, &check)) {
    SetLastError(87);
    return 0;
  }
  q.flags = has_dst ? CIUKI_TIME_AUTO_DST : 0;
  return k32_zone(&q, CIUKI_TIME_SET_ZONE);
}
BOOL W32API FileTimeToLocalFileTime(const FILETIME *s, FILETIME *d) {
  if (!s || !d) {
    SetLastError(87);
    return 0;
  }
  *d = ftmk((uint64_t)((int64_t)ft64(s) + k32_current_bias() * 10000000));
  return 1;
}
BOOL W32API LocalFileTimeToFileTime(const FILETIME *s, FILETIME *d) {
  if (!s || !d) {
    SetLastError(87);
    return 0;
  }
  *d = ftmk((uint64_t)((int64_t)ft64(s) - k32_current_bias() * 10000000));
  return 1;
}
BOOL W32API DosDateTimeToFileTime(uint16_t date, uint16_t time, FILETIME *out) {
  SYSTEMTIME s = {.year = (uint16_t)(1980 + (date >> 9)),
                  .month = (date >> 5) & 15,
                  .day = date & 31,
                  .hour = time >> 11,
                  .minute = (time >> 5) & 63,
                  .second = (uint16_t)((time & 31) * 2)};
  return SystemTimeToFileTime(&s, out);
}
BOOL W32API FileTimeToDosDateTime(const FILETIME *f, uint16_t *date,
                                  uint16_t *time) {
  SYSTEMTIME s;
  if (!date || !time || !FileTimeToSystemTime(f, &s))
    return 0;
  if (s.year < 1980 || s.year > 2107) {
    SetLastError(87);
    return 0;
  }
  *date = (uint16_t)(((s.year - 1980) << 9) | (s.month << 5) | s.day);
  *time = (uint16_t)((s.hour << 11) | (s.minute << 5) | (s.second / 2));
  return 1;
}
static int identity(struct ciuki_w32_identity *a) {
  w32_fill(a, 0, sizeof(*a));
  a->header = K32_HEADER(W32_IDENTITY, *a);
  int ok=k32_status(w32_ciuki_call(a, sizeof(*a)));
  if(ok)w32_shim_version(a);
  return ok;
}
/* fx-installers: the packed value as Windows composes it (Wine
 * dlls/kernelbase/version.c GetVersion): major/minor in the low word,
 * (platform ^ 2) << 14 in the high word, the build only on NT. Windows 98
 * SE answers 0xC0000A04: bit 31 marks Windows 9x and bit 30 separates it
 * from Win32s (platform 0, 0x8000xxxx); the old "Windows Me/98/95" MSDN
 * table calls the rest of the high word reserved. The former 0x88AE0A04
 * (build 2222 in bits 16-30, bit 30 clear) read as Win32s to code that
 * tests bit 30 and gave the MSVC runtime a 0x08AE _osver. */
static DWORD packed_version(const struct ciuki_w32_identity *a) {
  DWORD v = (a->major & 0xff) | (a->minor & 0xff) << 8 |
            ((a->platform ^ 2u) & 3u) << 30;
  return a->platform == 2 ? v | (a->build & 0x3fff) << 16 : v;
}
DWORD W32API GetVersion(void) {
  struct ciuki_w32_identity a;
  return identity(&a) ? packed_version(&a) : 0;
}
/* f5-15B: Microsoft "GetProcessVersion": the major (high word) and minor
 * (low word) subsystem version of the image of the given process, 0 or the
 * own identifier meaning the caller. Other processes' images are not
 * readable from a Win32 process here: ERROR_INVALID_PARAMETER, like an
 * unknown identifier. The image is mapped; its headers were validated by
 * the loader, so the optional-header fields are read directly. */
DWORD W32API GetProcessVersion(DWORD pid) {
  if (pid && pid != (DWORD)(uintptr_t)NtCurrentTeb()->ClientId.UniqueProcess) {
    SetLastError(87);
    return 0;
  }
  const uint8_t *base = NtCurrentTeb()->ProcessEnvironmentBlock->ImageBaseAddress;
  if (!base) {
    SetLastError(87);
    return 0;
  }
  uint32_t nt;
  w32_copy(&nt, base + 60, 4);
  uint16_t major, minor;
  w32_copy(&major, base + nt + 24 + 48, 2);
  w32_copy(&minor, base + nt + 24 + 50, 2);
  return ((DWORD)major << 16) | minor;
}
/* fx-installers: Windows 95/98/Me answer only the 148-byte OSVERSIONINFOA;
 * OSVERSIONINFOEX needs NT 4.0 SP6 or later (Microsoft KB 189249 and the
 * MSDN "Getting the System Version" sample, which retries with the short
 * record when the EX call fails). The EX size is accepted when a version
 * shim reports an NT platform. On Windows 9x dwBuildNumber carries the
 * major and minor version in its high word and the build in the low word
 * (MSDN OSVERSIONINFO, "Windows Me/98/95"; Wine ntdll/version.c: Windows
 * 98 SE = 0x040A08AE, " A "). kernel32's own GetVersionExW asks for the
 * short record and fills its EX tail itself. */
BOOL W32API GetVersionExA(OSVERSIONINFOA *out) {
  if (!out || (out->size != sizeof(*out)&&out->size!=sizeof(OSVERSIONINFOEXA))) {
    SetLastError(87);
    return 0;
  }
  struct ciuki_w32_identity a;
  if (!identity(&a))
    return 0;
  DWORD requested=out->size;
  if (requested != sizeof(*out) && a.platform != 2) {
    SetLastError(87);
    return 0;
  }
  DWORD build = a.platform == 1 ? (a.major & 0xff) << 24 | (a.minor & 0xff) << 16 | (a.build & 0xffff)
                                : a.build;
  OSVERSIONINFOA v = {.size = requested,
                      .major = a.major,
                      .minor = a.minor,
                      .build = build,
                      .platform = a.platform};
  w32_copy(v.csd, a.csd, 4);
  *out = v;
  if(requested==sizeof(OSVERSIONINFOEXA)){OSVERSIONINFOEXA *ex=(void *)out;ex->service_major=0;ex->service_minor=0;ex->suite=0;ex->product=1;ex->reserved=0;}
  return 1;
}
uint64_t W32API VerSetConditionMask(uint64_t mask,DWORD type,uint8_t condition){
  if(condition<1||condition>7)return mask;
  for(unsigned i=0;i<8;i++)if(type&(1u<<i)){mask&=~(7ull<<(3*i));mask|=(uint64_t)condition<<(3*i);}
  return mask;
}
static BOOL verify_version(DWORD major,DWORD minor,DWORD build,DWORD platform,DWORD spmajor,DWORD spminor,DWORD suite,DWORD product,DWORD type,uint64_t mask){
  if(!type||(type&~255u)){SetLastError(87);return 0;}
  struct ciuki_w32_identity a;if(!identity(&a))return 0;
  const DWORD have[8]={a.minor,a.major,a.build,a.platform,0,0,0,1};
  const DWORD want[8]={minor,major,build,platform,spminor,spmajor,suite,product};
  /* Version fields compare lexicographically, as Microsoft's hierarchy:
   * major, minor, service-pack major, service-pack minor. */
  const unsigned order[8]={1,0,5,4,2,3,6,7};int decided=0;unsigned hierarchy=0;
  for(unsigned j=0;j<8;j++){
    unsigned i=order[j];if(!(type&(1u<<i)))continue;
    unsigned op=(unsigned)(mask>>(i*3))&7;if(!op||(i!=6&&op>5)||(i==6&&op<6)){SetLastError(87);return 0;}
    if(j<4&&decided)continue;
    DWORD x=have[i],y=want[i];int ok=op==1?x==y:op==2?x>y:op==3?x>=y:op==4?x<y:op==5?x<=y:op==6?(x&y)==y:(x&y)!=0;
    if(j<4){
      if(!hierarchy&&op!=1)hierarchy=op;
      if(hierarchy){if(x==y)continue;op=hierarchy;ok=op==2||op==3?x>y:x<y;}
    }
    if(!ok){SetLastError(1150);return 0;}if(j<4&&x!=y)decided=1;
  }
  if(!decided&&(hierarchy==2||hierarchy==4)){SetLastError(1150);return 0;}
  return 1;
}
BOOL W32API VerifyVersionInfoA(OSVERSIONINFOEXA *v,DWORD type,uint64_t mask){
  if(!v||v->base.size!=sizeof(*v)){SetLastError(87);return 0;}
  return verify_version(v->base.major,v->base.minor,v->base.build,v->base.platform,v->service_major,v->service_minor,v->suite,v->product,type,mask);
}
BOOL W32API VerifyVersionInfoW(OSVERSIONINFOEXW *v,DWORD type,uint64_t mask){
  if(!v||v->base.size!=sizeof(*v)){SetLastError(87);return 0;}
  return verify_version(v->base.major,v->base.minor,v->base.build,v->base.platform,v->service_major,v->service_minor,v->suite,v->product,type,mask);
}
static DWORD cpu_signature(DWORD *features) {
  DWORD a, b, c, d;
  __asm__ volatile("cpuid"
                   : "=a"(a), "=b"(b), "=c"(c), "=d"(d)
                   : "a"(1), "c"(0));
  if (features)
    *features = d;
  return a;
}
BOOL W32API IsProcessorFeaturePresent(DWORD feature) {
  DWORD d;
  cpu_signature(&d);
  switch (feature) {
  case 2:
    return !!(d & (1u << 8));
  case 3:
    return !!(d & (1u << 23));
  case 6:
    return !!(d & (1u << 25));
  case 8:
    return !!(d & (1u << 4));
  default:
    return 0;
  }
}
void W32API GetSystemInfo(SYSTEM_INFO *s) {
  if (!s)
    return;
  SYSTEM_INFO v = {.page_size = 4096,
                   .minimum = (void *)0x10000,
                   .maximum = (void *)0x7ffeffff,
                   .active_mask = 1,
                   .processors = 1,
                   .type = 586,
                   .granularity = 65536,
                   .level = 6};
  DWORD cpu = cpu_signature(0);
  v.level = (uint16_t)((cpu >> 8) & 15);
  if (v.level == 15)
    v.level += (cpu >> 20) & 255;
  v.revision =
      (uint16_t)((((cpu >> 4) & 15) | ((cpu >> 12) & 0xf0)) << 8) | (cpu & 15);
  *s = v;
}
BOOL W32API GlobalMemoryStatusEx(MEMORYSTATUSEX *m) {
  if (!m || m->length!=sizeof(*m)) { SetLastError(87); return 0; }
  struct ciuki_w32_system_args a={.header={1,sizeof(a),W32_SYSTEM,0},.action=W32_S_MEMORY};
  if (!k32_status(w32_ciuki_call(&a,sizeof(a)))) return 0;
  if (a.error) { SetLastError(a.error); return 0; }
  uint64_t total=(uint64_t)a.low*4096,avail=(uint64_t)a.high*4096;
  uint64_t cap=(uint64_t)w32_shim_current()->memory_mib*1048576;
  if (cap && total>cap) total=cap;
  if (avail>total) avail=total;
  /* Match GetSystemInfo: inclusive maximum 0x7ffeffff, minimum 0x10000. */
  uint64_t virt=0x7ffe0000u,reserved=(uint64_t)a.extra*4096;
  /* This image has physical-backed commitment, no enabled paging file. The
   * pagefile fields describe commitment capacity, never disk free space. */
  *m=(MEMORYSTATUSEX){sizeof(*m),total ? (DWORD)((total-avail)*100/total) : 0,
      total,avail,total,avail,virt,reserved>virt ? 0 : virt-reserved,0};
  return 1;
}
/* G11 (docs/design/power-policy.md 24): the call-73 record through the
 * Win32 system action; Reserved1 is zero (Windows 98). */
BOOL W32API GetSystemPowerStatus(SYSTEM_POWER_STATUS *p) {
  if (!p) { SetLastError(87); return 0; }
  struct ciuki_w32_system_args a={.header={1,sizeof(a),W32_SYSTEM,0},.action=W32_S_POWER};
  if (!k32_status(w32_ciuki_call(&a,sizeof(a)))) return 0;
  if (a.error) { SetLastError(a.error); return 0; }
  *p=(SYSTEM_POWER_STATUS){(uint8_t)(a.low>255 ? 255 : a.low),(uint8_t)(a.high>255 ? 255 : a.high),
      (uint8_t)(a.value>100 ? 255 : a.value),0,a.extra,a.result};
  return 1;
}
static DWORD mem32(uint64_t n) { return n>0x7fffffffu ? 0x7fffffffu : (DWORD)n; }
void W32API GlobalMemoryStatus(MEMORYSTATUS *m) {
  if (!m) return;
  MEMORYSTATUSEX x={.length=sizeof(x)};
  if (!GlobalMemoryStatusEx(&x)) return;
  *m=(MEMORYSTATUS){sizeof(*m),x.load,mem32(x.total_phys),mem32(x.avail_phys),
      mem32(x.total_pagefile),mem32(x.avail_pagefile),mem32(x.total_virtual),mem32(x.avail_virtual)};
}
/* fx-gap61 w32r3: the name is the one the registry keeps for the system
 * (HKLM\System\CurrentControlSet\Control\ComputerName, read by
 * computername.c); the image default when that service cannot answer. */
extern int k32_computer_name_read(char *out) __attribute__((weak));
static DWORD computer_name(char out[16]) {
  if (!k32_computer_name_read || !k32_computer_name_read(out))
    w32_copy(out, "CIUKIOS", 8);
  DWORD n = 0;
  while (n < 15 && out[n]) n++;
  out[n] = 0;
  return n;
}
BOOL W32API GetComputerNameA(char *out, DWORD *n) {
  if (!n || !out) {
    SetLastError(87);
    return 0;
  }
  char name[16];
  DWORD len = computer_name(name);
  if (*n < len + 1) {
    *n = len + 1;
    SetLastError(111);
    return 0;
  }
  w32_copy(out, name, len + 1);
  *n = len;
  return 1;
}
BOOL W32API GetComputerNameW(WCHAR *out, DWORD *n) {
  char name[16];
  if (!n || !out) { SetLastError(87); return 0; }
  DWORD bytes = computer_name(name);
  if (*n <= bytes) { *n = bytes + 1; SetLastError(111); return 0; }
  for (DWORD i = 0; i <= bytes; i++) out[i] = (uint8_t)name[i];
  *n = bytes;
  return 1;
}
