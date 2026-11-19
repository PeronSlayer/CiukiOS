/* fx-gap61 G1 runtime check for the trial-machine self-test (fx-area-selftest):
 * a Windows 98-style console program that uses the KERNEL32 paths this lane
 * completed, through the real system DLL, and reports one line per check
 * ("W32CORE PASS <id>" or "W32CORE FAIL <id> step=<n> error=<GetLastError>")
 * followed by "W32CORE SUMMARY pass=<p> fail=<f>". Exit code = failures.
 * Inventory rows: W32-2 (KERNEL32 console, NLS, communications).
 * No CRT: entry point w32core_probe@0, imports KERNEL32 only.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/kernel32.h>
extern BOOL W32API EnumDateFormatsA(void *, DWORD, DWORD);
extern BOOL W32API EnumTimeFormatsA(void *, DWORD, DWORD);
extern int W32API GetCalendarInfoA(DWORD, DWORD, DWORD, char *, int, DWORD *);
extern BOOL W32API EnumSystemCodePagesA(void *, DWORD);
extern BOOL W32API BuildCommDCBA(const char *, void *);
extern DWORD W32API GetLastError(void);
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
DWORD W32API w32core_probe(void) {
  if (!GetStdHandle(STD_OUTPUT_HANDLE) && !AllocConsole())
    ExitProcess(100);
  out = GetStdHandle(STD_OUTPUT_HANDLE);
  report("w32.console_buffers", console_check());
  report("w32.nls_enum", nls_check());
  report("w32.comm_dcb", comm_check());
  say("W32CORE SUMMARY pass=");
  number(passed);
  say(" fail=");
  number(failed);
  say("\r\n");
  ExitProcess(failed);
}
