/* The system zone as TIME_ZONE_INFORMATION, shared by kernel32
 * GetTimeZoneInformation (time.c) and ntdll
 * NtQuerySystemInformation(SystemCurrentTimeZoneInformation) (timezone.c),
 * so both report one record, as in Wine 10.0, where kernelbase
 * GetTimeZoneInformation reads class 44 (fx-w32user). The includer
 * provides <w32/kernel32.h>, <ciuki/abi.h>, <ciuki/tzdata.h> and the rule
 * evaluator (src/kernel/lib/tzrule.c).
 * SPDX-License-Identifier: LGPL-2.1-or-later */
static void tzi_wide(WCHAR *out, const char *in) {
  unsigned i = 0;
  for (; in && in[i] && i < 31; i++)
    out[i] = (uint8_t)in[i];
  out[i] = 0;
}
/* TIME_ZONE_INFORMATION transition: wDay is the week (5 = last), wDayOfWeek
 * the weekday, local wall time of the change (Microsoft,
 * TIME_ZONE_INFORMATION). POSIX Mm.w.d maps one to one; a time past 24:00
 * (Egypt's "M10.5.4/24") is written as 23:59:59.999, as Windows does. */
static SYSTEMTIME tzi_when(const struct tzr_when *w) {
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
/* Without the time-zone service: UTC. */
static void tzi_utc(TIME_ZONE_INFORMATION *t) {
  w32_fill(t, 0, sizeof(*t));
  tzi_wide(t->standard_name, "Coordinated Universal Time");
}
/* Zone z with its parsed rule r; returns TIME_ZONE_ID_UNKNOWN (0, no
 * daylight time applied), _STANDARD (1) or _DAYLIGHT (2). */
static DWORD tzi_fill(const struct ciuki_time_zone *z, const struct tzr *r, TIME_ZONE_INFORMATION *t) {
  w32_fill(t, 0, sizeof(*t));
  int index = ciuki_tz_find(z->zone);
  const struct ciuki_tz_zone *row = index >= 0 ? &ciuki_tz_zones[index] : 0;
  t->bias = -z->standard_minutes;
  tzi_wide(t->standard_name, row ? row->standard : z->standard_name);
  tzi_wide(t->daylight_name, row && row->daylight[0] ? row->daylight : z->daylight_name[0] ? z->daylight_name : (row ? row->standard : z->standard_name));
  if (!r->has_dst || !(z->flags & CIUKI_TIME_AUTO_DST))
    return 0;
  t->daylight_bias = -(r->dst_offset - r->std_offset) / 60;
  t->daylight_date = tzi_when(&r->start);
  t->standard_date = tzi_when(&r->end);
  return (z->flags & CIUKI_TIME_DAYLIGHT) ? 2 : 1;
}
