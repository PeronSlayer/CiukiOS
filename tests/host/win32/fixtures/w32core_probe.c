/* fx-gap61 G1 runtime check for the trial-machine self-test (fx-area-selftest):
 * a Windows 98-style console program that uses the KERNEL32 paths this lane
 * completed, through the real system DLL, and reports one line per check
 * ("W32CORE PASS <id>" or "W32CORE FAIL <id> step=<n> error=<GetLastError>")
 * followed by "W32CORE SUMMARY pass=<p> fail=<f>". Exit code = failures.
 * Inventory rows: W32-2 (KERNEL32 console, NLS, communications, time zone).
 * fx-gap61 w32r2 adds w32.timezone_set and w32.comm_events; a check that
 * needs what the machine lacks (the time authority, a COM1 port) prints
 * "W32CORE SKIP <id> reason=<text>" and counts neither way.
 * No CRT: entry point w32core_probe@0, imports KERNEL32 only.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/kernel32.h>
extern BOOL W32API EnumDateFormatsA(void *, DWORD, DWORD);
extern BOOL W32API EnumTimeFormatsA(void *, DWORD, DWORD);
extern int W32API GetCalendarInfoA(DWORD, DWORD, DWORD, char *, int, DWORD *);
extern BOOL W32API EnumSystemCodePagesA(void *, DWORD);
extern BOOL W32API BuildCommDCBA(const char *, void *);
extern DWORD W32API GetLastError(void);
extern BOOL W32API SetTimeZoneInformation(const TIME_ZONE_INFORMATION *);
extern BOOL W32API SetCommMask(HANDLE, DWORD);
extern BOOL W32API PurgeComm(HANDLE, DWORD);
extern BOOL W32API WaitCommEvent(HANDLE, DWORD *, OVERLAPPED *);
extern BOOL W32API GetOverlappedResult(HANDLE, OVERLAPPED *, DWORD *, BOOL);
extern HANDLE W32API CreateEventA(SECURITY_ATTRIBUTES *, BOOL, BOOL, const char *);
extern W32_NORETURN void W32API ExitProcess(DWORD);
static HANDLE out;
static unsigned passed, failed;
static void say(const char *text) {
  DWORD n, len = 0;
  while (text[len])
    len++;
  WriteFile(out, text, len, &n, 0);
}
static void number(DWORD v) {
  char digits[12];
  int i = 11;
  digits[i] = 0;
  do
    digits[--i] = (char)('0' + v % 10);
  while ((v /= 10) && i);
  say(digits + i);
}
static void report(const char *id, unsigned step) {
  if (!step) {
    passed++;
    say("W32CORE PASS ");
    say(id);
  } else {
    DWORD e = GetLastError();
    failed++;
    say("W32CORE FAIL ");
    say(id);
    say(" step=");
    number(step);
    say(" error=");
    number(e);
  }
  say("\r\n");
}
/* Console: read back, scroll, a second screen buffer shown and hidden. */
static unsigned console_check(void) {
  DWORD n;
  WCHAR text[4] = {'C', 'i', 'u', 'k'}, got[4];
  if (!WriteConsoleOutputCharacterW(out, text, 4, (COORD){0, 0}, &n) || n != 4)
    return 1;
  if (!ReadConsoleOutputCharacterW(out, got, 4, (COORD){0, 0}, &n) || n != 4 ||
      got[0] != 'C' || got[3] != 'k')
    return 2;
  CHAR_INFO cells[4];
  SMALL_RECT region = {0, 0, 3, 0};
  if (!ReadConsoleOutputW(out, cells, (COORD){4, 1}, (COORD){0, 0}, &region) ||
      region.Right != 3 || cells[1].Char.UnicodeChar != 'i')
    return 3;
  SMALL_RECT scroll = {0, 0, 3, 0};
  CHAR_INFO fill = {.Char.UnicodeChar = ' ', .Attributes = 7};
  if (!ScrollConsoleScreenBufferW(out, &scroll, 0, (COORD){0, 1}, &fill) ||
      !ReadConsoleOutputCharacterW(out, got, 1, (COORD){0, 1}, &n) || got[0] != 'C')
    return 4;
  HANDLE second = CreateConsoleScreenBuffer(0xc0000000u, 3, 0, 1, 0);
  if (second == (HANDLE)(intptr_t)-1)
    return 5;
  unsigned step = 0;
  if (!WriteConsoleA(second, "Woof", 4, &n, 0) || !SetConsoleActiveScreenBuffer(second))
    step = 6;
  Sleep(250); /* visible to the desktop's console window for one refresh */
  if (!SetConsoleActiveScreenBuffer(out) && !step)
    step = 7;
  if (!CloseHandle(second) && !step)
    step = 8;
  return step;
}
static unsigned formats_seen;
static BOOL W32API count_format(char *text) {
  formats_seen += text && text[0];
  return 1;
}
static unsigned nls_check(void) {
  formats_seen = 0;
  if (!EnumDateFormatsA((void *)count_format, 0x400, 0) || formats_seen < 2)
    return 1;
  formats_seen = 0;
  if (!EnumTimeFormatsA((void *)count_format, 0x400, 0) || formats_seen < 2)
    return 2;
  DWORD year = 0;
  if (GetCalendarInfoA(0x400, 1, 0x20000030, 0, 0, &year) != 4 || year != 2029)
    return 3;
  formats_seen = 0;
  if (!EnumSystemCodePagesA((void *)count_format, 1) || formats_seen < 3)
    return 4;
  return 0;
}
static unsigned comm_check(void) {
  uint8_t dcb[28] = {0};
  if (!BuildCommDCBA("COM1:96,n,8,1", dcb) || dcb[18] != 8 || dcb[4] != 0x80 || dcb[5] != 0x25)
    return 1;
  if (BuildCommDCBA("COM1:96,n,9,1", dcb))
    return 2;
  return 0;
}
static const char *skip_reason;
/* SetTimeZoneInformation with the record in force: accepted and read back
 * unchanged (non-destructive; the zone the user chose stays). */
static unsigned timezone_check(void) {
  TIME_ZONE_INFORMATION z, back;
  DWORD kind = GetTimeZoneInformation(&z);
  if (kind == ~0u)
    return 1;
  if (!SetTimeZoneInformation(&z)) {
    if (GetLastError() == 1314) { skip_reason = "no-time-authority"; return 0; }
    return 2;
  }
  if (GetTimeZoneInformation(&back) != kind)
    return 3;
  const uint8_t *a = (const uint8_t *)&z, *b = (const uint8_t *)&back;
  for (unsigned i = 0; i < sizeof(z); i++)
    if (a[i] != b[i])
      return 4;
  return 0;
}
/* COM1: PurgeComm, SetCommMask and an overlapped WaitCommEvent that a mask
 * change completes with no events. Nothing is transmitted. */
static unsigned comm_events_check(void) {
  HANDLE port = CreateFileA("COM1", 0xc0000000u, 0, 0, 3, 0x40000000u, 0);
  if (port == K32_INVALID) { skip_reason = "no-COM1"; return 0; }
  unsigned step = 0;
  HANDLE event = CreateEventA(0, 1, 0, 0);
  OVERLAPPED ov = {0, 0, 0, 0, event};
  DWORD mask = 0xdead, bytes = 0;
  if (!event) step = 1;
  else if (!PurgeComm(port, 15)) step = 2;
  else if (!SetCommMask(port, 0x1)) step = 3;           /* EV_RXCHAR */
  else if (WaitCommEvent(port, &mask, &ov)) step = mask & 0x1 ? 0 : 4;   /* a byte was already there */
  else if (GetLastError() != 997) step = 5;
  else if (!SetCommMask(port, 0x1)) step = 6;           /* ends the wait with no events */
  else if (WaitForSingleObject(event, 2000) != 0) step = 7;
  else if (!GetOverlappedResult(port, &ov, &bytes, 0) || mask != 0) step = 8;
  CloseHandle(port);
  if (event) CloseHandle(event);
  return step;
}
static void outcome(const char *id, unsigned step) {
  if (skip_reason && !step) {
    say("W32CORE SKIP "); say(id); say(" reason="); say(skip_reason); say("\r\n");
  } else
    report(id, step);
  skip_reason = 0;
}
DWORD W32API w32core_probe(void) {
  if (!GetStdHandle(STD_OUTPUT_HANDLE) && !AllocConsole())
    ExitProcess(100);
  out = GetStdHandle(STD_OUTPUT_HANDLE);
  report("w32.console_buffers", console_check());
  report("w32.nls_enum", nls_check());
  report("w32.comm_dcb", comm_check());
  outcome("w32.timezone_set", timezone_check());
  outcome("w32.comm_events", comm_events_check());
  say("W32CORE SUMMARY pass=");
  number(passed);
  say(" fail=");
  number(failed);
  say("\r\n");
  ExitProcess(failed);
}
