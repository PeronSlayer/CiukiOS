/* NtQuerySystemInformation(SystemCurrentTimeZoneInformation, class 44): the
 * system zone as RTL_TIME_ZONE_INFORMATION, which has the 172-byte layout
 * of TIME_ZONE_INFORMATION (Wine 10.0 include/winternl.h). The record is
 * the one kernel32 GetTimeZoneInformation reports (tzinfo.inc), built from
 * the same W32_S_TIME_ZONE answer, as Wine 10.0 builds both from
 * get_timezone_info (dlls/ntdll/unix/system.c); UTC without the service.
 * fx-w32user. Original implementation over the CiukiOS copied-record
 * transport.
 * SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright 2026 CiukiOS contributors. */
/* KERNEL32's time.c compiles the same evaluator, and host models link NTDLL
 * and KERNEL32 into one program (tests/host/win32/test_kernel_loader.py):
 * NTDLL's copy carries its own names. */
#define tzr_floor_div ntdll_tzr_floor_div
#define tzr_leap ntdll_tzr_leap
#define tzr_month_days ntdll_tzr_month_days
#define tzr_days_from_civil ntdll_tzr_days_from_civil
#define tzr_civil_from_days ntdll_tzr_civil_from_days
#define tzr_weekday ntdll_tzr_weekday
#define tzr_utc ntdll_tzr_utc
#define tzr_parse ntdll_tzr_parse
#define tzr_standard_only ntdll_tzr_standard_only
#define tzr_changes ntdll_tzr_changes
#define tzr_offset ntdll_tzr_offset
#define tzr_local_to_utc ntdll_tzr_local_to_utc
#define tzr_next_change ntdll_tzr_next_change
#define tzr_fixed_text ntdll_tzr_fixed_text
#define tzr_config_default ntdll_tzr_config_default
#define tzr_config_parse ntdll_tzr_config_parse
#define tzr_config_format ntdll_tzr_config_format
#define tzr_config_rule ntdll_tzr_config_rule
#include <w32/kernel32.h>
#include <ciuki/abi.h>
#include <ciuki/tzdata.h>
/* The one rule evaluator of the kernel, libciuki, kernel32 and the tests. */
#include "../../../src/kernel/lib/tzrule.c"
#include "../kernel32/tzinfo.inc"
_Static_assert(sizeof(TIME_ZONE_INFORMATION) == 172, "RTL_TIME_ZONE_INFORMATION");
void w32_nt_time_zone(void *record);
void w32_nt_time_zone(void *record) {
  TIME_ZONE_INFORMATION *t = record;
  struct ciuki_time_zone z;
  struct tzr r;
  w32_fill(&z, 0, sizeof(z));
  z.version = CIUKI_TIME_VERSION;
  z.size = sizeof(z);
  z.operation = CIUKI_TIME_GET;
  struct ciuki_w32_system_args a = {.header = {1, sizeof(a), W32_SYSTEM, 0},
                                    .action = W32_S_TIME_ZONE,
                                    .low = (DWORD)(uintptr_t)&z,
                                    .extra = sizeof(z)};
  if (w32_ciuki_call(&a, sizeof(a)) || a.error || !tzr_parse(z.rule, &r))
    tzi_utc(t);
  else
    (void)tzi_fill(&z, &r, t);
}
