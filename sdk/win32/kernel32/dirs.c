/* The system, Windows and temporary directories (Windows 98 SE answers).
 * Kept apart from files.c so a host test can fake the five calls it makes
 * (GetEnvironmentVariableA, GetFileAttributesA, GetDriveTypeA,
 * GetFullPathNameA, GetCurrentDirectoryA) without the kernel transport.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/kernel32.h>
DWORD W32API GetDriveTypeA(const char *);
static DWORD directory(const char *s, DWORD n, char *out) {
  DWORD length = w32_strlen(s);
  if (n <= length)
    return length + 1;
  if (!out) {
    SetLastError(87);
    return 0;
  }
  w32_copy(out, s, length + 1);
  return length;
}
DWORD W32API GetWindowsDirectoryA(char *p, DWORD n) {
  return directory("C:\\WINDOWS", n, p);
}
DWORD W32API GetSystemDirectoryA(char *p, DWORD n) {
  return directory("C:\\WINDOWS\\SYSTEM", n, p);
}
/* fx-inst-shellreboot: Windows 95/98 GetTempPath (Platform SDK, GetTempPath
 * Remarks): the TMP directory, else the TEMP directory "if TMP is not defined
 * or if TMP specifies a directory that does not exist", else the current
 * directory. Windows NT also falls back to USERPROFILE and the Windows
 * directory and never checks existence; Windows 98 does neither. A variable
 * missing from the process environment takes the default Windows 98
 * environment's value (Resource Kit chapter 5: tmp=c:\windows\temp,
 * temp=c:\windows\temp). A value without a trailing backslash gets one; a
 * bare drive ("C:") names that drive's current directory. */
static BOOL temp_candidate(const char *name, char *out, DWORD cap) {
  DWORD r = GetEnvironmentVariableA(name, out, cap);
  if (!r) {
    static const char standard[] = "C:\\WINDOWS\\TEMP";
    w32_copy(out, standard, sizeof(standard));
    r = sizeof(standard) - 1;
  }
  if (r >= cap - 2)
    return 0;
  if (r == 2 && out[1] == ':') {
    char full[260];
    DWORD f = GetFullPathNameA(out, sizeof(full), full, 0);
    if (!f || f >= cap - 2)
      return 0;
    w32_copy(out, full, f + 1);
  }
  r = w32_strlen(out);
  if (r && out[r - 1] != '\\' && out[r - 1] != '/') {
    out[r++] = '\\';
    out[r] = 0;
  }
  if (r == 3 && out[1] == ':')
    return GetDriveTypeA(out) != 1;
  char probe[264];
  w32_copy(probe, out, r + 1);
  probe[r - 1] = 0;
  DWORD attributes = GetFileAttributesA(probe);
  return attributes != ~0u && (attributes & 16u);
}
DWORD W32API GetTempPathA(DWORD n, char *out) {
  char value[260];
  if (temp_candidate("TMP", value, sizeof(value)) ||
      temp_candidate("TEMP", value, sizeof(value)))
    return directory(value, n, out);
  DWORD r = GetCurrentDirectoryA(sizeof(value) - 1, value);
  if (!r || r >= sizeof(value) - 1)
    return directory("C:\\WINDOWS\\", n, out);
  if (value[r - 1] != '\\')
    value[r++] = '\\', value[r] = 0;
  return directory(value, n, out);
}
