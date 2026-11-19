/* fx-t20-w32api: production kernel32 date-specific conversions.
 * Explicit Windows transition cases plus the independent POSIX rule view.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <w32/kernel32.h>
#include <ciuki/tzdata.h>
#include <ciuki/tzrule.h>
#define CHECK(c) do { checks++; if (!(c)) { \
  fprintf(stderr, "timezone line %u: %s\n", __LINE__, #c); exit(1); } } while (0)
static unsigned checks, requests;
static DWORD last;
static const struct ciuki_tz_zone *active;
static int automatic = 1, available = 1;
DWORD W32API GetLastError(void) { return last; }
void W32API SetLastError(DWORD n) { last = n; }
int k32_status(int32_t s) { return s == 0; }
void *w32_fill(void *p, uint8_t c, ULONG n) { return memset(p, c, n); }
void w32_diag(const char *a, const char *b, const char *c) { (void)a; (void)b; (void)c; }
/* fx-gap61 w32r2: CIUKI_TIME_SET_ZONE as the kernel's tz_set_zone checks
 * it (terminated names, AUTO_DST only, a parsable rule, -12:00..+14:00);
 * an unnamed rule becomes the active custom zone. */
static struct ciuki_tz_zone custom_zone;
static char custom_rule[TZR_TEXT];
static unsigned zone_sets;
int32_t k32_zone_host(struct ciuki_w32_system_args *a, struct ciuki_time_zone *z) {
  requests++;
  CHECK(a->action == W32_S_TIME_ZONE);
  CHECK(z->version == CIUKI_TIME_VERSION && z->size == sizeof(*z));
  if (z->operation == CIUKI_TIME_SET_ZONE) {
    struct tzr r;
    zone_sets++;
    CHECK(memchr(z->zone, 0, sizeof(z->zone)) && memchr(z->rule, 0, sizeof(z->rule)));
    if ((z->flags & ~CIUKI_TIME_AUTO_DST) || !tzr_parse(z->rule, &r) ||
        r.std_offset < -720 * 60 || r.std_offset > 840 * 60) {
      a->error = 87;   /* src/kernel/proc/win32/system.c: -EINVAL -> ERROR_INVALID_PARAMETER */
      return 0;
    }
    automatic = !!(z->flags & CIUKI_TIME_AUTO_DST);
    if (z->zone[0]) {
      int i = ciuki_tz_find(z->zone);
      CHECK(i >= 0 && !strcmp(ciuki_tz_zones[i].tz, z->rule));
      active = &ciuki_tz_zones[i];
    } else {
      strcpy(custom_rule, z->rule);
      custom_zone = (struct ciuki_tz_zone){(int16_t)(r.std_offset / 60), "", "", custom_rule, "", ""};
      active = &custom_zone;
    }
    return 0;
  }
  CHECK(z->operation == CIUKI_TIME_GET);
  if (!available) return -38;
  struct tzr r;
  CHECK(active && tzr_parse(active->tz, &r));
  memset(z, 0, sizeof(*z));
  z->flags = automatic ? CIUKI_TIME_AUTO_DST : 0;
  z->standard_minutes = r.std_offset / 60;
  strcpy(z->zone, active->id);
  strcpy(z->rule, active->tz);
  strcpy(z->standard_name, r.std);
  strcpy(z->daylight_name, r.dst);
  return 0;
}
static SYSTEMTIME stamp(unsigned y, unsigned m, unsigned d, unsigned h, unsigned mi,
                        unsigned sec, unsigned ms) {
  return (SYSTEMTIME){y, m, 77, d, h, mi, sec, ms}; /* weekday ignored on input */
}
static void equal(const SYSTEMTIME *a, SYSTEMTIME b) {
  CHECK(a->year == b.year && a->month == b.month && a->day == b.day);
  CHECK(a->hour == b.hour && a->minute == b.minute && a->second == b.second &&
        a->milliseconds == b.milliseconds);
  CHECK(a->weekday == tzr_weekday(tzr_days_from_civil(b.year, b.month, b.day)));
}
static TIME_ZONE_INFORMATION eastern(void) {
  TIME_ZONE_INFORMATION z = {0};
  z.bias = 300; z.daylight_bias = -60;
  z.daylight_date = (SYSTEMTIME){0, 3, 0, 2, 2, 0, 0, 0};
  z.standard_date = (SYSTEMTIME){0, 11, 0, 1, 2, 0, 0, 0};
  return z;
}
static void forward(const TIME_ZONE_INFORMATION *z, SYSTEMTIME u, SYSTEMTIME expected) {
  SYSTEMTIME got;
  last = 0xabcdef;
  CHECK(SystemTimeToTzSpecificLocalTime(z, &u, &got));
  CHECK(last == 0xabcdef);
  equal(&got, expected);
}
static void reverse(const TIME_ZONE_INFORMATION *z, SYSTEMTIME l, SYSTEMTIME expected) {
  SYSTEMTIME got;
  last = 0xabcdef;
  CHECK(TzSpecificLocalTimeToSystemTime(z, &l, &got));
  CHECK(last == 0xabcdef);
  equal(&got, expected);
}
static void rejected(const TIME_ZONE_INFORMATION *z, const SYSTEMTIME *s) {
  SYSTEMTIME out, sentinel;
  memset(&sentinel, 0xa5, sizeof(sentinel));
  out = sentinel; last = 0;
  CHECK(!SystemTimeToTzSpecificLocalTime(z, s, &out) && last == 87);
  CHECK(!memcmp(&out, &sentinel, sizeof(out)));
  out = sentinel; last = 0;
  CHECK(!TzSpecificLocalTimeToSystemTime(z, s, &out) && last == 87);
  CHECK(!memcmp(&out, &sentinel, sizeof(out)));
}
static void boundaries(void) {
  TIME_ZONE_INFORMATION z = eastern(), original = z;
  forward(&z, stamp(2026,3,8,6,59,59,999), stamp(2026,3,8,1,59,59,999));
  forward(&z, stamp(2026,3,8,7,0,0,0), stamp(2026,3,8,3,0,0,0));
  forward(&z, stamp(2026,11,1,5,59,59,999), stamp(2026,11,1,1,59,59,999));
  forward(&z, stamp(2026,11,1,6,0,0,0), stamp(2026,11,1,1,0,0,0));
  reverse(&z, stamp(2026,3,8,1,59,59,999), stamp(2026,3,8,6,59,59,999));
  reverse(&z, stamp(2026,3,8,2,0,0,0), stamp(2026,3,8,6,0,0,0)); /* skipped */
  reverse(&z, stamp(2026,3,8,2,30,0,123), stamp(2026,3,8,6,30,0,123));
  reverse(&z, stamp(2026,3,8,3,0,0,0), stamp(2026,3,8,7,0,0,0));
  reverse(&z, stamp(2026,11,1,1,0,0,0), stamp(2026,11,1,5,0,0,0)); /* repeated */
  reverse(&z, stamp(2026,11,1,1,59,59,999), stamp(2026,11,1,5,59,59,999));
  reverse(&z, stamp(2026,11,1,2,0,0,0), stamp(2026,11,1,7,0,0,0));
  forward(&z, stamp(2026,1,1,3,0,0,0), stamp(2025,12,31,22,0,0,0));
  reverse(&z, stamp(2025,12,31,22,0,0,0), stamp(2026,1,1,3,0,0,0));
  CHECK(!memcmp(&z, &original, sizeof(z)) && !requests);
  SYSTEMTIME alias = stamp(2026,7,1,12,34,56,789);
  CHECK(TzSpecificLocalTimeToSystemTime(&z, &alias, &alias));
  equal(&alias, stamp(2026,7,1,16,34,56,789));
  CHECK(SystemTimeToTzSpecificLocalTime(&z, &alias, &alias));
  equal(&alias, stamp(2026,7,1,12,34,56,789));

  /* Last Sunday with both four and five occurrences, Gregorian leap day. */
  z.bias = -60;
  z.daylight_date = (SYSTEMTIME){0,3,0,5,2,0,0,0};
  z.standard_date = (SYSTEMTIME){0,10,0,5,3,0,0,0};
  forward(&z, stamp(2026,3,29,1,0,0,0), stamp(2026,3,29,3,0,0,0));
  forward(&z, stamp(2024,3,31,0,59,59,999), stamp(2024,3,31,1,59,59,999));
  forward(&z, stamp(2024,3,31,1,0,0,0), stamp(2024,3,31,3,0,0,0));
  reverse(&z, stamp(2024,2,29,0,30,0,432), stamp(2024,2,28,23,30,0,432));

  /* Southern hemisphere, non-hour zone, and a negative daylight change. */
  z.bias = -600;
  z.daylight_date = (SYSTEMTIME){0,10,0,1,2,0,0,0};
  z.standard_date = (SYSTEMTIME){0,4,0,1,3,0,0,0};
  forward(&z, stamp(2026,1,1,0,0,0,0), stamp(2026,1,1,11,0,0,0));
  forward(&z, stamp(2026,4,4,15,59,59,999), stamp(2026,4,5,2,59,59,999));
  forward(&z, stamp(2026,4,4,16,0,0,0), stamp(2026,4,5,2,0,0,0));
  reverse(&z, stamp(2026,4,5,2,30,0,0), stamp(2026,4,4,15,30,0,0));
  reverse(&z, stamp(2026,10,4,2,30,0,0), stamp(2026,10,3,15,30,0,0));
  z.bias = -630; z.daylight_bias = -30;
  forward(&z, stamp(2026,10,3,15,30,0,0), stamp(2026,10,4,2,30,0,0));
  reverse(&z, stamp(2026,10,4,2,15,0,0), stamp(2026,10,3,15,15,0,0));
  z = eastern(); z.bias = 0; z.standard_bias = 30; z.daylight_bias = 60;
  reverse(&z, stamp(2026,3,8,1,45,0,0), stamp(2026,3,8,2,45,0,0));
  reverse(&z, stamp(2026,11,1,2,15,0,0), stamp(2026,11,1,3,15,0,0));
  forward(&z, stamp(2026,3,8,2,30,0,0), stamp(2026,3,8,1,30,0,0));

  /* One-time absolute transitions do not repeat the next year. */
  z = eastern();
  z.daylight_date = stamp(2026,3,8,2,0,0,125);
  z.standard_date = stamp(2026,11,1,2,0,0,250);
  forward(&z, stamp(2026,3,8,7,0,0,124), stamp(2026,3,8,2,0,0,124));
  forward(&z, stamp(2026,3,8,7,0,0,125), stamp(2026,3,8,3,0,0,125));
  reverse(&z, stamp(2026,7,4,12,0,0,321), stamp(2026,7,4,16,0,0,321));
  reverse(&z, stamp(2027,7,4,12,0,0,321), stamp(2027,7,4,17,0,0,321));
  forward(&z, stamp(2027,7,4,17,0,0,321), stamp(2027,7,4,12,0,0,321));

  /* Transition on New Year's Day: choose the local year, not the UTC year. */
  z = eastern(); z.bias = -840;
  z.daylight_date = (SYSTEMTIME){0,1,5,1,0,0,0,0}; /* first Friday */
  z.standard_date = (SYSTEMTIME){0,6,0,1,2,0,0,0};
  forward(&z, stamp(2026,12,31,9,59,59,999), stamp(2026,12,31,23,59,59,999));
  forward(&z, stamp(2026,12,31,10,0,0,0), stamp(2027,1,1,1,0,0,0));
  reverse(&z, stamp(2027,1,1,0,30,0,0), stamp(2026,12,31,9,30,0,0));
  /* A southern absolute pair spanning two calendar years. */
  z.bias = -600;
  z.daylight_date = stamp(2026,10,4,2,0,0,0);
  z.standard_date = stamp(2027,4,4,3,0,0,0);
  forward(&z, stamp(2027,1,1,0,0,0,0), stamp(2027,1,1,11,0,0,0));
  reverse(&z, stamp(2027,1,1,11,0,0,0), stamp(2027,1,1,0,0,0,0));
}
static void invalid_and_limits(void) {
  SYSTEMTIME in = stamp(2026,7,1,12,0,0,0), out;
  TIME_ZONE_INFORMATION z = eastern();
  rejected(&z, 0);
  CHECK(!SystemTimeToTzSpecificLocalTime(&z, &in, 0) && last == 87);
  CHECK(!TzSpecificLocalTimeToSystemTime(&z, &in, 0) && last == 87);
  SYSTEMTIME bad[] = {
    {1600,1,0,1,0,0,0,0}, {30828,1,0,1,0,0,0,0}, {2026,0,0,1,0,0,0,0},
    {2026,13,0,1,0,0,0,0}, {2026,2,0,29,0,0,0,0}, {2100,2,0,29,0,0,0,0},
    {2026,4,0,31,0,0,0,0}, {2026,1,0,0,0,0,0,0}, {2026,1,0,1,24,0,0,0},
    {2026,1,0,1,0,60,0,0}, {2026,1,0,1,0,0,60,0}, {2026,1,0,1,0,0,0,1000},
  };
  for (unsigned i = 0; i < sizeof(bad)/sizeof(bad[0]); i++) rejected(&z, &bad[i]);
  SYSTEMTIME rules[] = {
    {0,0,0,1,2,0,0,0}, {0,13,0,1,2,0,0,0}, {0,3,7,1,2,0,0,0},
    {0,3,0,0,2,0,0,0}, {0,3,0,6,2,0,0,0}, {0,3,0,1,24,0,0,0},
    {0,3,0,1,2,60,0,0}, {0,3,0,1,2,0,60,0}, {0,3,0,1,2,0,0,1000},
    {2026,2,0,29,2,0,0,0}, {1600,3,0,1,2,0,0,0}, {30828,3,0,1,2,0,0,0},
  };
  for (unsigned i = 0; i < sizeof(rules)/sizeof(rules[0]); i++) {
    z = eastern(); z.daylight_date = rules[i]; rejected(&z, &in);
    z = eastern(); z.standard_date = rules[i]; rejected(&z, &in);
  }
  /* No transition months: ignore the rest of both records and both biases. */
  memset(&z, 0, sizeof(z)); z.bias = -345;
  z.standard_bias = INT32_MAX; z.daylight_bias = INT32_MIN;
  z.standard_date.day = z.daylight_date.day = 99;
  forward(&z, in, stamp(2026,7,1,17,45,0,0));
  reverse(&z, stamp(2026,7,1,17,45,0,0), in);
  z = eastern(); z.bias = z.standard_bias = z.daylight_bias = INT32_MAX;
  CHECK(TzSpecificLocalTimeToSystemTime(&z, &in, &out));
  SYSTEMTIME back;
  CHECK(SystemTimeToTzSpecificLocalTime(&z, &out, &back)); equal(&back, in);
  z.bias = z.standard_bias = z.daylight_bias = INT32_MIN;
  in = stamp(12000,7,1,12,0,0,0);
  CHECK(TzSpecificLocalTimeToSystemTime(&z, &in, &out));
  CHECK(SystemTimeToTzSpecificLocalTime(&z, &out, &back)); equal(&back, in);
  memset(&z, 0, sizeof(z));
  SYSTEMTIME low = stamp(1601,1,1,0,0,0,0), high = stamp(30827,12,31,23,59,59,999);
  forward(&z, low, low); reverse(&z, high, high);
  z.bias = 1;
  CHECK(!SystemTimeToTzSpecificLocalTime(&z, &low, &out) && last == 87);
  CHECK(!TzSpecificLocalTimeToSystemTime(&z, &high, &out) && last == 87);
  z.bias = -1;
  CHECK(!SystemTimeToTzSpecificLocalTime(&z, &high, &out) && last == 87);
  CHECK(!TzSpecificLocalTimeToSystemTime(&z, &low, &out) && last == 87);
}
static void extended_system_transitions(void) {
  /* Review P2: use the actual /26 and /24 transitions, never the lossy
   * GetTimeZoneInformation snapshot. Expected instants are explicit. */
  active = &ciuki_tz_zones[ciuki_tz_find("Asia/Jerusalem")];
  reverse(0, stamp(2026,3,27,1,30,0,123), stamp(2026,3,26,23,30,0,123));
  forward(0, stamp(2026,3,26,23,59,59,999), stamp(2026,3,27,1,59,59,999));
  forward(0, stamp(2026,3,27,0,0,0,0), stamp(2026,3,27,3,0,0,0));
  reverse(0, stamp(2026,3,27,1,59,59,999), stamp(2026,3,26,23,59,59,999));
  reverse(0, stamp(2026,3,27,2,0,0,0), stamp(2026,3,26,23,0,0,0)); /* gap */
  reverse(0, stamp(2026,3,27,3,0,0,0), stamp(2026,3,27,0,0,0,0));
  forward(0, stamp(2026,10,24,22,59,59,999), stamp(2026,10,25,1,59,59,999));
  forward(0, stamp(2026,10,24,23,0,0,0), stamp(2026,10,25,1,0,0,0));
  reverse(0, stamp(2026,10,25,1,30,0,0), stamp(2026,10,24,22,30,0,0));
  reverse(0, stamp(2026,10,25,2,0,0,0), stamp(2026,10,25,0,0,0,0));
  automatic = 0;
  forward(0, stamp(2026,3,27,0,0,0,0), stamp(2026,3,27,2,0,0,0));
  reverse(0, stamp(2026,3,27,2,0,0,0), stamp(2026,3,27,0,0,0,0));
  automatic = 1;

  active = &ciuki_tz_zones[ciuki_tz_find("Africa/Cairo")];
  /* /24 means 00:00 the following day, not 23:59:59.999. */
  forward(0, stamp(2026,10,29,20,59,59,998), stamp(2026,10,29,23,59,59,998));
  forward(0, stamp(2026,10,29,20,59,59,999), stamp(2026,10,29,23,59,59,999));
  forward(0, stamp(2026,10,29,21,0,0,0), stamp(2026,10,29,23,0,0,0));
  reverse(0, stamp(2026,10,29,23,0,0,0), stamp(2026,10,29,20,0,0,0)); /* overlap */
  reverse(0, stamp(2026,10,29,23,59,59,999), stamp(2026,10,29,20,59,59,999));
  reverse(0, stamp(2026,10,30,0,0,0,0), stamp(2026,10,29,22,0,0,0));
  forward(0, stamp(2026,4,23,21,59,59,999), stamp(2026,4,23,23,59,59,999));
  forward(0, stamp(2026,4,23,22,0,0,0), stamp(2026,4,24,1,0,0,0));
  reverse(0, stamp(2026,4,24,0,0,0,0), stamp(2026,4,23,21,0,0,0)); /* gap */
  reverse(0, stamp(2026,4,24,1,0,0,0), stamp(2026,4,23,22,0,0,0));
}
static void system_zones(void) {
  /* NULL zone must use the rules for the argument's date, even when the
   * service flags say that the current instant is standard time. */
  active = &ciuki_tz_zones[ciuki_tz_find("Europe/Rome")];
  forward(0, stamp(2026,7,1,12,0,0,456), stamp(2026,7,1,14,0,0,456));
  reverse(0, stamp(2026,7,1,14,0,0,456), stamp(2026,7,1,12,0,0,456));
  reverse(0, stamp(2026,1,1,13,0,0,456), stamp(2026,1,1,12,0,0,456));
  automatic = 0;
  reverse(0, stamp(2026,7,1,13,0,0,456), stamp(2026,7,1,12,0,0,456));
  automatic = 1;
  available = 0;
  forward(0, stamp(2026,7,1,12,0,0,456), stamp(2026,7,1,12,0,0,456));
  reverse(0, stamp(2026,7,1,12,0,0,456), stamp(2026,7,1,12,0,0,456));
  available = 1;
  /* Sample every bundled zone over leap/non-leap years. The tzr evaluator
   * uses POSIX rules, independently of TIME_ZONE_INFORMATION evaluation. */
  for (unsigned i = 0; i < CIUKI_TZ_ZONE_COUNT; i++) {
    active = &ciuki_tz_zones[i];
    struct tzr rule;
    CHECK(tzr_parse(active->tz, &rule));
    TIME_ZONE_INFORMATION z;
    CHECK(GetTimeZoneInformation(&z) != ~0u);
    unsigned before_requests = requests, null_requests = 0;
    for (unsigned year = 2024; year <= 2027; year++)
      for (unsigned month = 1; month <= 12; month++)
        for (unsigned day = 1; day <= 28; day += 3) {
          SYSTEMTIME u = stamp(year,month,day,12,23,34,567), l, back;
          int64_t epoch = tzr_days_from_civil(year,month,day) * 86400 + 12*3600 + 23*60 + 34;
          int32_t offset = tzr_offset(&rule, epoch, 0);
          int64_t expected = epoch + offset, y;
          unsigned m, d;
          int64_t day_number = tzr_floor_div(expected, 86400);
          int64_t tod = expected - day_number * 86400;
          tzr_civil_from_days(day_number, &y, &m, &d);
          CHECK(SystemTimeToTzSpecificLocalTime(&z, &u, &l));
          equal(&l, stamp(y,m,d,tod/3600,tod/60%60,tod%60,567));
          CHECK(TzSpecificLocalTimeToSystemTime(&z, &l, &back));
          equal(&back, u);
          /* Also exercise the active-rule path for every bundled zone. */
          forward(0, u, stamp(y,m,d,tod/3600,tod/60%60,tod%60,567));
          reverse(0, l, u);
          null_requests += 2;
        }
    CHECK(requests == before_requests + null_requests);
  }
}
BOOL W32API SetTimeZoneInformation(const TIME_ZONE_INFORMATION *);
static int same_record(const TIME_ZONE_INFORMATION *a, const TIME_ZONE_INFORMATION *b) {
  return !memcmp(a, b, sizeof(*a));
}
static void set_time_zone(void) {
  /* Every zone of the Date/Time list: the record GetTimeZoneInformation
   * returns, given back, selects a zone that reads back identically. */
  const struct ciuki_tz_zone *utc = &ciuki_tz_zones[ciuki_tz_find(CIUKI_TZ_UTC)];
  for (unsigned i = 0; i < CIUKI_TZ_ZONE_COUNT; i++) {
    TIME_ZONE_INFORMATION z, back;
    active = &ciuki_tz_zones[i]; automatic = 1;
    DWORD kind = GetTimeZoneInformation(&z);
    active = utc;
    last = 0;
    CHECK(SetTimeZoneInformation(&z) && active != &custom_zone);
    CHECK(GetTimeZoneInformation(&back) == kind && same_record(&z, &back));
    CHECK(automatic == (kind != 0) || !z.daylight_date.month);
  }
  /* The Rome record without transitions: Rome with automatic DST off. */
  TIME_ZONE_INFORMATION z;
  active = &ciuki_tz_zones[ciuki_tz_find("Europe/Rome")]; automatic = 1;
  CHECK(GetTimeZoneInformation(&z) == 1 || GetTimeZoneInformation(&z) == 2);
  memset(&z.daylight_date, 0, sizeof(z.daylight_date)); memset(&z.standard_date, 0, sizeof(z.standard_date));
  z.daylight_bias = 0; active = utc;
  CHECK(SetTimeZoneInformation(&z) && !strcmp(active->id, "Europe/Rome") && !automatic);
  TIME_ZONE_INFORMATION back;
  CHECK(GetTimeZoneInformation(&back) == 0 && back.bias == -60 && !back.daylight_date.month);
  /* A record of no listed zone: an unnamed POSIX rule, conversions follow it. */
  memset(&z, 0, sizeof(z));
  z.bias = -345;
  const char *name = "Private Standard Time";
  for (unsigned k = 0; name[k]; k++) z.standard_name[k] = (WCHAR)name[k];
  CHECK(SetTimeZoneInformation(&z) && active == &custom_zone && !strcmp(custom_rule, "<+0545>-5:45"));
  CHECK(GetTimeZoneInformation(&back) == 0 && back.bias == -345);
  z.bias = -60; z.daylight_bias = -60;
  z.daylight_date = (SYSTEMTIME){0, 3, 0, 5, 2, 0, 0, 0};
  z.standard_date = (SYSTEMTIME){0, 10, 0, 5, 3, 0, 0, 0};
  CHECK(SetTimeZoneInformation(&z) && active == &custom_zone && automatic);
  CHECK(!strcmp(custom_rule, "<+01>-1<+02>-2,M3.5.0/2,M10.5.0/3"));
  CHECK(GetTimeZoneInformation(&back) != 0 && back.bias == -60 && back.daylight_bias == -60);
  CHECK(!memcmp(&back.daylight_date, &z.daylight_date, sizeof(SYSTEMTIME)) &&
        !memcmp(&back.standard_date, &z.standard_date, sizeof(SYSTEMTIME)));
  forward(0, stamp(2026,7,1,12,0,0,0), stamp(2026,7,1,14,0,0,0));
  forward(0, stamp(2026,1,1,12,0,0,0), stamp(2026,1,1,13,0,0,0));
  /* An absolute transition becomes the POSIX Jn day (29 February not counted). */
  z.daylight_date = (SYSTEMTIME){2028, 4, 0, 2, 2, 30, 0, 0};
  z.standard_date = (SYSTEMTIME){2028, 9, 0, 30, 3, 0, 0, 0};
  CHECK(SetTimeZoneInformation(&z) && !strcmp(custom_rule, "<+01>-1<+02>-2,J92/2:30,J273/3"));
  /* Refusals: no record, impossible dates, offsets beyond +14:00. */
  last = 0; CHECK(!SetTimeZoneInformation(0) && last == 87);
  z.daylight_date.month = 13; last = 0;
  CHECK(!SetTimeZoneInformation(&z) && last == 87);
  z.daylight_date = (SYSTEMTIME){0, 3, 0, 6, 2, 0, 0, 0}; last = 0;
  CHECK(!SetTimeZoneInformation(&z) && last == 87);
  memset(&z, 0, sizeof(z)); z.bias = -900; last = 0;
  CHECK(!SetTimeZoneInformation(&z) && last == 87 && active == &custom_zone);
  active = utc; automatic = 1;
  printf("PASS SetTimeZoneInformation: %u zones round trip, auto-DST off, unnamed rules, refusals (%u sets)\n",
         (unsigned)CIUKI_TZ_ZONE_COUNT, zone_sets);
}
int main(void) {
  boundaries(); invalid_and_limits(); extended_system_transitions(); system_zones(); set_time_zone();
  printf("PASS timezone conversions: %u checks, %u zones\n", checks, (unsigned)CIUKI_TZ_ZONE_COUNT);
  fflush(stdout); /* Preserve assertion evidence if host LeakSanitizer is blocked. */
  return 0;
}
