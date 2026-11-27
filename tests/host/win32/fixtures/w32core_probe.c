/* fx-gap61 G1 runtime check for the trial-machine self-test (fx-area-selftest):
 * a Windows 98-style console program that uses the KERNEL32 paths this lane
 * completed, through the real system DLL, and reports one line per check
 * ("W32CORE PASS <id>" or "W32CORE FAIL <id> step=<n> error=<GetLastError>")
 * followed by "W32CORE SUMMARY pass=<p> fail=<f>". Exit code: bit n set when check n
 * (in run order, 0 = w32.console_buffers ... 11 = w32.mailslot) failed, 0 when
 * all passed. fx-areafix1 (LIFE): the lines go to a console nobody reads on the
 * trial machine and OutputDebugString is not logged (services/ciuki.c), so
 * the exit record "[win32] exit pid=<p> code=<mask>" in BOOT.LOG names the
 * failing checks; run d040c98b only showed code=00000002 (one failure count).
 * Inventory rows: W32-2 (KERNEL32 console, NLS, communications, time zone).
 * fx-gap61 w32r2 adds w32.timezone_set and w32.comm_events; a check that
 * needs what the machine lacks (the time authority, a COM1 port) prints
 * "W32CORE SKIP <id> reason=<text>" and counts neither way.
 * fx-gap61 g61w32r3 adds w32.crypt (CryptoAPI through ADVAPI32, imports ADVAPI32)
 * and w32.serialui (GetDefaultCommConfig through SERIALUI.DLL).
 * No CRT: entry point w32core_probe@0, imports KERNEL32 (and ADVAPI32 for w32.crypt).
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
extern BOOL W32API GetCommState(HANDLE, void *);
extern BOOL W32API SetCommState(HANDLE, const void *);
extern BOOL W32API GetOverlappedResult(HANDLE, OVERLAPPED *, DWORD *, BOOL);
extern HANDLE W32API CreateEventA(SECURITY_ATTRIBUTES *, BOOL, BOOL, const char *);
extern W32_NORETURN void W32API ExitProcess(DWORD);
static HANDLE out;
static unsigned passed, failed, order;
static DWORD failed_mask;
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
  unsigned bit = order++;
  if (step && bit < 32)
    failed_mask |= 1u << bit;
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
  /* fx-gap61 w32r3: DCB.EvtChar (EV_RXFLAG) and XonChar/XoffChar reach the UART driver and read back;
   * a non-overlapped handle's WaitCommEvent ignores its OVERLAPPED and blocks (not run here: it
   * would wait for a byte); the DCB is restored. */
  if (!step) {
    uint8_t dcb[28] = {0}, keep[28];
    dcb[0] = 28;
    if (!GetCommState(port, dcb)) step = 9;
    else {
      for (unsigned i = 0; i < 28; i++) keep[i] = dcb[i];
      dcb[25] = 0x0d;
      dcb[21] = 0x21;
      dcb[22] = 0x23;
      if (!SetCommState(port, dcb)) step = 10;
      else {
        uint8_t back[28] = {0};
        back[0] = 28;
        if (!GetCommState(port, back) || back[25] != 0x0d || back[21] != 0x21 || back[22] != 0x23) step = 11;
        if (!SetCommState(port, keep) && !step) step = 12;
      }
    }
  }
  CloseHandle(port);
  if (event) CloseHandle(event);
  return step;
}
/* fx-gap61 g61w32r3 (W32-2): CryptoAPI 1.0 through the Microsoft Base Cryptographic Provider
 * (ADVAPI32 forwards to ADVCRYPT.DLL, which loads RSAENH.DLL by the registry "Image Path"):
 * a verify context, MD5 ("abc", RFC 1321 A.5) and SHA-1 ("abc", FIPS 180) digests, 16 random
 * bytes twice (never equal), and an RC4 key derived from an MD5 hash that decrypts what it
 * encrypted. Imports ADVAPI32 only for these. */
extern BOOL W32API CryptAcquireContextA(uintptr_t *, const char *, const char *, DWORD, DWORD);
extern BOOL W32API CryptReleaseContext(uintptr_t, DWORD);
extern BOOL W32API CryptCreateHash(uintptr_t, DWORD, uintptr_t, DWORD, uintptr_t *);
extern BOOL W32API CryptHashData(uintptr_t, const uint8_t *, DWORD, DWORD);
extern BOOL W32API CryptGetHashParam(uintptr_t, DWORD, uint8_t *, DWORD *, DWORD);
extern BOOL W32API CryptDestroyHash(uintptr_t);
extern BOOL W32API CryptGenRandom(uintptr_t, DWORD, uint8_t *);
extern BOOL W32API CryptDeriveKey(uintptr_t, DWORD, uintptr_t, DWORD, uintptr_t *);
extern BOOL W32API CryptEncrypt(uintptr_t, uintptr_t, BOOL, DWORD, uint8_t *, DWORD *, DWORD);
extern BOOL W32API CryptDecrypt(uintptr_t, uintptr_t, BOOL, DWORD, uint8_t *, DWORD *);
extern BOOL W32API CryptDestroyKey(uintptr_t);
static unsigned digest_check(uintptr_t provider, DWORD alg, const uint8_t *expect, DWORD bytes) {
  uintptr_t hash;
  uint8_t value[20];
  DWORD length = sizeof(value);
  if (!CryptCreateHash(provider, alg, 0, 0, &hash))
    return 1;
  if (!CryptHashData(hash, (const uint8_t *)"abc", 3, 0) ||
      !CryptGetHashParam(hash, 2 /* HP_HASHVAL */, value, &length, 0) || length != bytes) {
    CryptDestroyHash(hash);
    return 2;
  }
  CryptDestroyHash(hash);
  for (DWORD i = 0; i < bytes; i++)
    if (value[i] != expect[i])
      return 3;
  return 0;
}
static unsigned crypt_check(void) {
  static const uint8_t md5[16] = {0x90, 0x01, 0x50, 0x98, 0x3c, 0xd2, 0x4f, 0xb0,
                                  0xd6, 0x96, 0x3f, 0x7d, 0x28, 0xe1, 0x7f, 0x72};
  static const uint8_t sha1[20] = {0xa9, 0x99, 0x3e, 0x36, 0x47, 0x06, 0x81, 0x6a, 0xba, 0x3e,
                                   0x25, 0x71, 0x78, 0x50, 0xc2, 0x6c, 0x9c, 0xd0, 0xd8, 0x9d};
  uintptr_t provider = 0;
  /* PROV_RSA_FULL, CRYPT_VERIFYCONTEXT: the default (Base) provider, no key container. */
  if (!CryptAcquireContextA(&provider, 0, 0, 1, 0xf0000000u))
    return 1;
  unsigned step = 0;
  uint8_t a[16], b[16];
  uintptr_t hash = 0, key = 0;
  uint8_t text[8] = {'C', 'i', 'u', 'k', 'i', 0, 0, 0};
  DWORD length = 5;
  if ((step = digest_check(provider, 0x8003 /* CALG_MD5 */, md5, 16)))
    step += 10;
  else if ((step = digest_check(provider, 0x8004 /* CALG_SHA1 */, sha1, 20)))
    step += 20;
  else if (!CryptGenRandom(provider, 16, a) || !CryptGenRandom(provider, 16, b))
    step = 30;
  else {
    unsigned same = 0, zero = 0;
    for (unsigned i = 0; i < 16; i++) {
      same += a[i] == b[i];
      zero += !a[i];
    }
    if (same == 16 || zero == 16)
      step = 31;
  }
  if (!step) {
    if (!CryptCreateHash(provider, 0x8003, 0, 0, &hash) ||
        !CryptHashData(hash, (const uint8_t *)"CiukiOS", 7, 0) ||
        !CryptDeriveKey(provider, 0x6801 /* CALG_RC4 */, hash, 0, &key))
      step = 40;
    else if (!CryptEncrypt(key, 0, 1, 0, text, &length, 8) || length != 5 || text[0] == 'C')
      step = 41;
    else if (!CryptDecrypt(key, 0, 1, 0, text, &length) || length != 5 || text[0] != 'C' ||
             text[4] != 'i')
      step = 42;
  }
  if (key)
    CryptDestroyKey(key);
  if (hash)
    CryptDestroyHash(hash);
  DWORD e = GetLastError();
  CryptReleaseContext(provider, 0);
  if (step)
    SetLastError(e);
  return step;
}
/* SERIALUI.DLL through KERNEL32: the default configuration of COM1 (9600 8N1 until a program
 * sets another one in the registry). The check changes nothing. */
extern BOOL W32API GetDefaultCommConfigA(const char *, void *, DWORD *);
static unsigned serialui_check(void) {
  uint8_t config[64];
  DWORD size = sizeof(config);
  for (unsigned i = 0; i < sizeof(config); i++)
    config[i] = 0xcc;
  if (!GetDefaultCommConfigA("COM1", config, &size))
    return 1;
  /* COMMCONFIG: dwSize, wVersion, wReserved, DCB (BaudRate at +12, ByteSize at +26). */
  if (size != 52 || k32_u32(config) != 52 || config[4] != 1 || k32_u32(config + 12) == 0 ||
      config[26] < 5 || config[26] > 8)
    return 2;
  size = 4;
  if (GetDefaultCommConfigA("COM1", config, &size) || size != 52 || GetLastError() != 122)
    return 3;
  size = sizeof(config);
  if (GetDefaultCommConfigA("LPT1", config, &size))
    return 4;
  return 0;
}
/* fx-gap61 g61w32r3 (W32-2): directory change notifications. A temporary directory is watched
 * (FILE_NOTIFY_CHANGE_FILE_NAME | DIR_NAME): the handle is waitable and not signalled when
 * created; creating a file signals it; FindNextChangeNotification re-arms it; deleting the file
 * signals it again; WaitForMultipleObjects works on it. Everything is removed afterwards. */
extern HANDLE W32API FindFirstChangeNotificationA(const char *, BOOL, DWORD);
extern BOOL W32API FindNextChangeNotification(HANDLE);
extern BOOL W32API FindCloseChangeNotification(HANDLE);
extern BOOL W32API RemoveDirectoryA(const char *);
extern DWORD W32API WaitForMultipleObjects(DWORD, const HANDLE *, BOOL, DWORD);
static unsigned join_path(char *out, const char *dir, const char *leaf) {
  unsigned n = 0;
  while (dir[n] && n < 200)
    out[n] = dir[n], n++;
  if (n && out[n - 1] != '\\')
    out[n++] = '\\';
  for (unsigned i = 0; leaf[i] && n < 250; i++)
    out[n++] = leaf[i];
  out[n] = 0;
  return n;
}
static unsigned create_file(const char *path) {
  HANDLE f = CreateFileA(path, 0x40000000u, 0, 0, 1 /* CREATE_NEW */, 0x80, 0);
  if (f == K32_INVALID)
    return 1;
  CloseHandle(f);
  return 0;
}
static unsigned change_notify_check(void) {
  char temp[260], dir[260], file[260], second[260];
  if (!GetTempPathA(sizeof(temp), temp))
    return 1;
  join_path(dir, temp, "W32CN.TMP");
  join_path(file, dir, "A.TMP");
  join_path(second, dir, "B.TMP");
  if (!CreateDirectoryA(dir, 0) && GetLastError() != 183)
    return 2;
  DeleteFileA(file);
  DeleteFileA(second);
  unsigned step = 0;
  HANDLE watch = FindFirstChangeNotificationA(dir, 0, 3), event = CreateEventA(0, 1, 0, 0);
  if (watch == K32_INVALID || !event)
    step = 3;
  else if (WaitForSingleObject(watch, 0) != 258)                 /* quiet at first */
    step = 4;
  else if (create_file(file))
    step = 5;
  else if (WaitForSingleObject(watch, 2000) != 0)                /* the new file signals it */
    step = 6;
  else if (WaitForSingleObject(watch, 0) != 0)                   /* and it stays signalled ... */
    step = 7;
  else if (!FindNextChangeNotification(watch) || WaitForSingleObject(watch, 0) != 258)   /* ... until re-armed */
    step = 8;
  else if (!DeleteFileA(file) || WaitForSingleObject(watch, 2000) != 0)
    step = 9;
  else if (!FindNextChangeNotification(watch))
    step = 10;
  else {
    HANDLE both[2] = {event, watch};
    if (create_file(second))
      step = 11;
    else if (WaitForMultipleObjects(2, both, 0, 2000) != 1)      /* the change handle, not the event */
      step = 12;
    else if (!FindNextChangeNotification(watch))
      step = 13;
  }
  DWORD e = GetLastError();
  if (watch != K32_INVALID)
    FindCloseChangeNotification(watch);
  if (event)
    CloseHandle(event);
  DeleteFileA(file);
  DeleteFileA(second);
  RemoveDirectoryA(dir);
  if (step)
    SetLastError(e);
  return step;
}
/* Mailslots: a local mailslot with read timeout 0, written through CreateFile, read back
 * message by message, GetMailslotInfo and SetMailslotInfo. */
extern HANDLE W32API CreateMailslotA(const char *, DWORD, DWORD, SECURITY_ATTRIBUTES *);
extern BOOL W32API GetMailslotInfo(HANDLE, DWORD *, DWORD *, DWORD *, DWORD *);
extern BOOL W32API SetMailslotInfo(HANDLE, DWORD);
static unsigned mailslot_check(void) {
  static const char name[] = "\\\\.\\mailslot\\w32core\\probe";
  HANDLE slot = CreateMailslotA(name, 0, 0, 0);
  if (slot == K32_INVALID)
    return 1;
  unsigned step = 0;
  HANDLE writer = K32_INVALID;
  DWORD max = 1, next = 0, count = 1, timeout = 1, n = 0;
  char buffer[16];
  if (!GetMailslotInfo(slot, &max, &next, &count, &timeout) || max != 0 || next != 0xffffffffu ||
      count != 0 || timeout != 0)
    step = 2;
  else if ((writer = CreateFileA(name, 0x40000000u, 1 /* FILE_SHARE_READ */, 0, 3, 0x80, 0)) == K32_INVALID)
    step = 3;
  else if (!WriteFile(writer, "Ciuki", 5, &n, 0) || n != 5 || !WriteFile(writer, "woof!!", 6, &n, 0) || n != 6)
    step = 4;
  else if (!GetMailslotInfo(slot, 0, &next, &count, 0) || next != 5 || count != 2)
    step = 5;
  else if (ReadFile(slot, buffer, 3, &n, 0) || GetLastError() != 122)   /* too small: ERROR_INSUFFICIENT_BUFFER */
    step = 6;
  else if (!ReadFile(slot, buffer, sizeof(buffer), &n, 0) || n != 5 || buffer[0] != 'C' || buffer[4] != 'i')
    step = 7;
  else if (!ReadFile(slot, buffer, sizeof(buffer), &n, 0) || n != 6 || buffer[0] != 'w')
    step = 8;
  else if (ReadFile(slot, buffer, sizeof(buffer), &n, 0) || GetLastError() != 121)   /* timeout 0: ERROR_SEM_TIMEOUT */
    step = 9;
  else if (!SetMailslotInfo(slot, 50) || !GetMailslotInfo(slot, 0, 0, 0, &timeout) || timeout != 50)
    step = 10;
  DWORD e = GetLastError();
  if (writer != K32_INVALID)
    CloseHandle(writer);
  CloseHandle(slot);
  if (step)
    SetLastError(e);
  return step;
}
/* fx-gap61 w32r3 (W32-2): SetLocaleInfo of the list separator (LOCALE_SLIST) over the desktop that
 * owns the profile's settings, read back through GetLocaleInfo and restored; refusals. A machine
 * without a desktop connection prints SKIP reason=no-desktop. */
extern BOOL W32API SetLocaleInfoA(DWORD, DWORD, const char *);
extern int W32API GetLocaleInfoA(DWORD, DWORD, char *, int);
static int same_text(const char *a, const char *b) {
  while (*a && *a == *b) { a++; b++; }
  return *a == *b;
}
static unsigned locale_set_check(void) {
  char old[16], now[16];
  if (GetLocaleInfoA(0x400, 0x0c, old, sizeof(old)) <= 0) return 1;
  const char *probe = old[0] == '#' ? "~" : "#";
  if (!SetLocaleInfoA(0x400, 0x0c, probe)) {
    DWORD e = GetLastError();
    if (e == 1062 || e == 1460 || e == 120 || e == 5) { skip_reason = "no-desktop"; return 0; }
    return 2;
  }
  unsigned step = 0;
  if (GetLocaleInfoA(0x400, 0x0c, now, sizeof(now)) <= 0 || !same_text(now, probe)) step = 3;
  if (!SetLocaleInfoA(0x400, 0x0c, old)) { if (!step) step = 4; }
  else if (GetLocaleInfoA(0x400, 0x0c, now, sizeof(now)) <= 0 || !same_text(now, old)) { if (!step) step = 5; }
  if (!step && (SetLocaleInfoA(0x400, 0x0c, "") || GetLastError() != 87)) step = 6;          /* an empty list separator */
  if (!step && (SetLocaleInfoA(0x400, 0x1001, "x") || GetLastError() != 1004)) step = 7;     /* LOCALE_SENGLANGUAGE is not settable */
  return step;
}
/* fx-gap61 w32r3 (W32-2): GetComputerName answers a valid name; SetComputerName refuses invalid
 * names (ERROR_INVALID_PARAMETER) and accepts the same name back (the stored value is the active
 * one again, nothing else changes; it takes effect at the next start). */
extern BOOL W32API GetComputerNameA(char *, DWORD *);
extern BOOL W32API SetComputerNameA(const char *);
static unsigned computer_name_check(void) {
  char name[16];
  DWORD n = sizeof(name);
  if (!GetComputerNameA(name, &n) || n < 1 || n > 15 || name[n]) return 1;
  for (DWORD i = 0; i < n; i++)
    if (name[i] == ' ' || name[i] == '\\' || name[i] == '/') return 2;
  DWORD small = 1;
  char tiny[1];
  if (GetComputerNameA(tiny, &small) || GetLastError() != 111 || small != n + 1) return 3;
  if (SetComputerNameA("BAD NAME") || GetLastError() != 87) return 4;
  if (SetComputerNameA("") || GetLastError() != 87) return 5;
  if (SetComputerNameA("SIXTEENCHARSNAME") || GetLastError() != 87) return 6;
  if (SetComputerNameA("A\\B") || GetLastError() != 87) return 7;
  if (!SetComputerNameA(name)) {
    if (GetLastError() == 5 || GetLastError() == 1062) { skip_reason = "no-registry-access"; return 0; }
    return 8;
  }
  char again[16];
  n = sizeof(again);
  if (!GetComputerNameA(again, &n) || n < 1) return 9;
  return 0;
}
/* fx-gap61 w32r3 (W32-2): the Toolhelp heap walk of the caller's own heaps over the ntdll heap:
 * the default heap and a heap of its own are listed, the walk finds the live blocks (size and
 * LF32_FIXED) and the freed one as free, and GetProcessHeaps agrees. */
extern HANDLE W32API HeapCreate(DWORD, DWORD, DWORD);
extern BOOL W32API HeapDestroy(HANDLE);
extern void *W32API HeapAlloc(HANDLE, DWORD, DWORD);
extern BOOL W32API HeapFree(HANDLE, DWORD, void *);
extern DWORD W32API GetProcessHeaps(DWORD, HANDLE *);
extern HANDLE W32API GetProcessHeap(void);
extern HANDLE W32API CreateToolhelp32Snapshot(DWORD, DWORD);
struct probe_heap_list { DWORD size, pid; uintptr_t heap; DWORD flags; };
struct probe_heap_entry { DWORD size; HANDLE handle; uintptr_t address; DWORD block_size, flags, lock_count, reserved, pid; uintptr_t heap; };
extern BOOL W32API Heap32ListFirst(HANDLE, struct probe_heap_list *);
extern BOOL W32API Heap32ListNext(HANDLE, struct probe_heap_list *);
extern BOOL W32API Heap32First(struct probe_heap_entry *, DWORD, uintptr_t);
extern BOOL W32API Heap32Next(struct probe_heap_entry *);
static unsigned toolhelp_heap_check(void) {
  HANDLE own = HeapCreate(0, 0x10000, 0);
  if (!own) return 1;
  unsigned step = 0;
  uint8_t *keep = HeapAlloc(own, 0, 100), *gone = HeapAlloc(own, 0, 200);
  HANDLE snap = K32_INVALID;
  if (!keep || !gone || !HeapFree(own, 0, gone)) step = 2;
  else if ((snap = CreateToolhelp32Snapshot(1 /* TH32CS_SNAPHEAPLIST */, 0)) == K32_INVALID) step = 3;
  if (!step) {
    struct probe_heap_list hl = {.size = sizeof(hl)};
    unsigned listed = 0, defaults = 0, found_own = 0;
    for (BOOL more = Heap32ListFirst(snap, &hl); more; more = Heap32ListNext(snap, &hl)) {
      listed++;
      defaults += (hl.flags & 1) && hl.heap == (uintptr_t)GetProcessHeap();
      found_own += hl.heap == (uintptr_t)own;
    }
    if (GetLastError() != 18 || !defaults || !found_own || GetProcessHeaps(0, 0) != listed) step = 4;
  }
  if (!step) {
    struct probe_heap_entry he = {.size = sizeof(he)};
    unsigned fixed = 0, freed = 0, saw = 0;
    for (BOOL more = Heap32First(&he, 0, (uintptr_t)own); more; more = Heap32Next(&he)) {
      if (he.heap != (uintptr_t)own) { step = 5; break; }
      if (he.flags & 1) { fixed++; saw += he.address == (uintptr_t)keep && he.block_size == 100; }
      else if (he.flags & 2) freed++;
    }
    if (!step && (GetLastError() != 18 || fixed != 1 || saw != 1 || !freed)) step = 6;
  }
  if (!step) {
    struct probe_heap_entry he = {.size = sizeof(he)};
    if (Heap32First(&he, 0, 0x1234) || GetLastError() != 87) step = 7;   /* not a heap of this process */
  }
  DWORD e = GetLastError();
  if (snap != K32_INVALID) CloseHandle(snap);
  if (keep) HeapFree(own, 0, keep);
  HeapDestroy(own);
  if (step) SetLastError(e);
  return step;
}
static void outcome(const char *id, unsigned step) {
  if (skip_reason && !step) {
    order++;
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
  outcome("w32.locale_set", locale_set_check());
  outcome("w32.computer_name", computer_name_check());
  report("w32.toolhelp_heap", toolhelp_heap_check());
  report("w32.crypt", crypt_check());
  report("w32.serialui", serialui_check());
  report("w32.change_notify", change_notify_check());
  report("w32.mailslot", mailslot_check());
  say("W32CORE SUMMARY pass=");
  number(passed);
  say(" fail=");
  number(failed);
  say("\r\n");
  /* The area self-test (check w32.core) finds the console window by the
   * process id; keep it on screen for a few desktop polls before exiting. */
  Sleep(1500);
  ExitProcess(failed_mask);
}
