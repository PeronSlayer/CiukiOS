/* fx-cfgloss round 2: the DOS device names of a Win32 path, one classifier
 * for the kernel's Win32 file calls (src/kernel/proc/win32/files.c) and
 * KERNEL32 (console names, printer capture). Internal, no user ABI.
 *
 * It follows Wine 10.0 dlls/ntdll/path.c, RtlIsDosDeviceName_U and
 * RtlDetermineDosPathNameType_U, and Microsoft Learn "Naming Files, Paths,
 * and Namespaces" ("NUL.txt and NUL.tar.gz are both equivalent to NUL"):
 *   - a UNC path (\\server or //server, also \\.x) is never a device name;
 *   - a device path (\\.\ or //./, \\?\): RtlIsDosDeviceName_U answers only
 *     \\.\CON. RtlDosPathNameToNtPathName_U passes \\.\X to \??\X, the
 *     device object itself, so \\.\NUL, \\.\PRN, \\.\COM9... open the
 *     device when the rest is exactly a device name (no extension, no ':');
 *     fx-w32files item 3: \\?\X is passed verbatim to \??\X, so
 *     \\?\CONIN$, \\?\NUL... name the same devices (any other \\?\ name is
 *     a file system path, w32_native_path);
 *   - otherwise the last component (after the drive of C:x and C:\x), cut
 *     at its first '.' or ':', without trailing spaces, is AUX, CON, NUL,
 *     PRN, COM1-COM9, LPT1-LPT9 (not 0), CONIN$ or CONOUT$, in any case.
 * offset and length give the name inside the input, in bytes (Wine's HIWORD
 * and LOWORD). Unless the name is a device path or offset is 0, the input
 * before offset is a folder that must exist (RtlDosPathNameToNtPathName_U
 * is_valid_directory; else ERROR_PATH_NOT_FOUND).
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_DOSDEVICE_H
#define CIUKI_DOSDEVICE_H

enum ciuki_dos_device_kind {
  CIUKI_DOSDEV_NONE = 0,
  CIUKI_DOSDEV_NUL,
  CIUKI_DOSDEV_COM,    /* COMn; AUX is COM1 */
  CIUKI_DOSDEV_LPT,    /* LPTn; PRN is LPT1 */
  CIUKI_DOSDEV_CON,    /* CON: console input or output by the access */
  CIUKI_DOSDEV_CONIN,  /* CONIN$ */
  CIUKI_DOSDEV_CONOUT, /* CONOUT$ */
};

struct ciuki_dos_device {
  unsigned char kind;        /* enum ciuki_dos_device_kind */
  unsigned char unit;        /* COM/LPT port 1-9 */
  unsigned char device_path; /* \\.\NAME: no folder to check */
  unsigned short offset, length;
};

static inline int ciuki_dosdev_separator(char c) { return c == '\\' || c == '/'; }
static inline char ciuki_dosdev_upper(char c) { return c >= 'a' && c <= 'z' ? (char)(c - 32) : c; }
static inline int ciuki_dosdev_is(const char *s, const char *upper, unsigned n) {
  for (unsigned i = 0; i < n; i++)
    if (ciuki_dosdev_upper(s[i]) != upper[i])
      return 0;
  return 1;
}
/* The kind of the n bytes at s (exactly a device name), or NONE. */
static inline int ciuki_dosdev_kind(const char *s, unsigned n, unsigned char *unit) {
  *unit = 0;
  if (n == 3) {
    if (ciuki_dosdev_is(s, "NUL", 3)) return CIUKI_DOSDEV_NUL;
    if (ciuki_dosdev_is(s, "CON", 3)) return CIUKI_DOSDEV_CON;
    if (ciuki_dosdev_is(s, "AUX", 3)) { *unit = 1; return CIUKI_DOSDEV_COM; }
    if (ciuki_dosdev_is(s, "PRN", 3)) { *unit = 1; return CIUKI_DOSDEV_LPT; }
    return CIUKI_DOSDEV_NONE;
  }
  if (n == 4 && s[3] >= '1' && s[3] <= '9') {
    *unit = (unsigned char)(s[3] - '0');
    if (ciuki_dosdev_is(s, "COM", 3)) return CIUKI_DOSDEV_COM;
    if (ciuki_dosdev_is(s, "LPT", 3)) return CIUKI_DOSDEV_LPT;
    *unit = 0;
    return CIUKI_DOSDEV_NONE;
  }
  if (n == 6 && ciuki_dosdev_is(s, "CONIN$", 6)) return CIUKI_DOSDEV_CONIN;
  if (n == 7 && ciuki_dosdev_is(s, "CONOUT$", 7)) return CIUKI_DOSDEV_CONOUT;
  return CIUKI_DOSDEV_NONE;
}
/* 1 when name is a DOS device name (*out filled), else 0 (*out zeroed). */
static inline int ciuki_dos_device_name(const char *name, struct ciuki_dos_device *out) {
  *out = (struct ciuki_dos_device){0};
  if (!name || !name[0])
    return 0;
  const char *start = name;
  if (ciuki_dosdev_separator(name[0]) && ciuki_dosdev_separator(name[1])) {
    /* UNC_PATH, UNC_DOT_PATH or DEVICE_PATH (RtlDetermineDosPathNameType_U). */
    if ((name[2] != '.' && name[2] != '?') || !ciuki_dosdev_separator(name[3]))
      return 0;
    unsigned n = 0;
    while (name[4 + n])
      n++;
    unsigned char unit;
    int kind = n <= 7 ? ciuki_dosdev_kind(name + 4, n, &unit) : CIUKI_DOSDEV_NONE;
    if (!kind)
      return 0;
    *out = (struct ciuki_dos_device){(unsigned char)kind, unit, 1, 4, (unsigned short)n};
    return 1;
  }
  if (name[1] == ':')
    start = name + 2; /* ABSOLUTE_DRIVE_PATH, RELATIVE_DRIVE_PATH */
  for (const char *p = start; *p; p++)
    if (ciuki_dosdev_separator(*p))
      start = p + 1;
  const char *end = start;
  while (*end && *end != '.' && *end != ':')
    end++;
  while (end > start && end[-1] == ' ')
    end--;
  unsigned char unit;
  unsigned n = (unsigned)(end - start);
  int kind = n >= 3 && n <= 7 ? ciuki_dosdev_kind(start, n, &unit) : CIUKI_DOSDEV_NONE;
  if (!kind)
    return 0;
  *out = (struct ciuki_dos_device){(unsigned char)kind, unit, 0, (unsigned short)(start - name), (unsigned short)n};
  return 1;
}
#endif
