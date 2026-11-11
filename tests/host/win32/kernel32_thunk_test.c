/* fx-bc-w16c round 2: KERNEL32 ThunkConnect32 forwards a flat-thunk
 * connection to the Win16 runtime of the process (the provider the Win16
 * host registers) and fails without one, as a process with no 16-bit side.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/kernel32.h>
#include <stdio.h>
#include <string.h>
#include <assert.h>
void W32API CiukiSetWin16ThunkProvider(void *);
unsigned int W32API ThunkConnect32(void *, const char *, const char *, const char *, HANDLE, DWORD);
static DWORD last;
void W32API SetLastError(DWORD e) { last = e; }
static const void *seen_data;
static const char *seen_name;
static DWORD seen_reason;
static unsigned int W32API provider(void *data, const char *name, const char *m16, const char *m32, HANDLE module, DWORD reason) {
  assert(!strcmp(m16, "X16.DLL") && !strcmp(m32, "X32.DLL") && module == (HANDLE)0x10000000);
  seen_data = data; seen_name = name; seen_reason = reason;
  return 1;
}
int main(void) {
  char sl[0x24] = "SL01", ls[0x24] = "LS01", bad[0x24] = "XX01";
  assert(!ThunkConnect32(sl, "X_THUNKDATA16", "X16.DLL", "X32.DLL", (HANDLE)0x10000000, 1) && last == 120);
  CiukiSetWin16ThunkProvider((void *)provider);
  assert(!ThunkConnect32(bad, "X_THUNKDATA16", "X16.DLL", "X32.DLL", (HANDLE)0x10000000, 1) && last == 87);
  assert(!ThunkConnect32(0, "X_THUNKDATA16", "X16.DLL", "X32.DLL", (HANDLE)0x10000000, 1) && last == 87);
  assert(ThunkConnect32(sl, "X_THUNKDATA16", "X16.DLL", "X32.DLL", (HANDLE)0x10000000, 1) == 1);
  assert(seen_data == sl && !strcmp(seen_name, "X_THUNKDATA16") && seen_reason == 1);
  assert(ThunkConnect32(ls, "X_THUNKDATA16", "X16.DLL", "X32.DLL", (HANDLE)0x10000000, 0) == 1 && seen_data == ls && !seen_reason);
  puts("PASS kernel32 ThunkConnect32 provider, magic and no-runtime refusal");
  return 0;
}
