/* fx-cfgloss acceptance fixture: the Half-Life configuration rewrite as a
 * Win32 program, so a restart can be checked on QEMU (tests/suites/
 * fx-cfgloss.json, staged by scripts/test/cfgloss_fixture.py).
 *
 * The T23 netlog of boot 159 (hl.exe, pid 61) showed the sequence this
 * replays: config.cfg read (1779 bytes), then Half-Life 1.1.1.0's config
 * writer (hl.exe 0x458510, sw.dll Host_WriteConfiguration 0xd36700):
 * FS_Open(config.cfg, "w") truncates it and every line goes through
 * FS_FPrintf (hl.exe 0x464910), which first measures the line with
 * fopen("nul:", "w") - CreateFile "C:\SIERRA\Half-Life\nul:" for writing
 * with CREATE_ALWAYS - and drops the line when that open fails. The open
 * was refused with error 87 115 times, config.cfg was read back empty, and
 * the process ended abnormally (c0000005) later. On Windows the name opens
 * the null device ("NUL.txt and NUL.tar.gz are both equivalent to NUL",
 * Microsoft Learn, Naming Files, Paths, and Namespaces).
 *
 * The first argument selects the boot:
 *   W  first boot: read the 1779-byte config.cfg (the staged one, or the
 *      one F verified, so the cycle repeats on one disk); write config.cfg
 *      as Half-Life does (115 lines of 24 bytes, each measured through its
 *      own nul: handle, GetFileType FILE_TYPE_CHAR; no flush: the lazy
 *      write the restart must keep); rewrite the empty empty.cfg and
 *      trunc.cfg; check that no file named NUL appeared; read back; then
 *      end abnormally with a nul: handle and config.cfg still open:
 *      TerminateProcess(GetCurrentProcess(), 0xc0000005);
 *   V  after the first restart: config.cfg holds the 2760 bytes, empty.cfg
 *      and trunc.cfg exist, then config.cfg is rewritten (1779 bytes) for
 *      the second restart;
 *   F  after the second restart: config.cfg holds those 1779 bytes.
 * W passes when it ends with code c0000005 ("reason=killed"); V and F exit
 * with code 0. A failure exits (step << 16) | detail, where detail is the
 * size read or the Win32 error ("[win32] exit pid= code=%08x").
 * SPDX-License-Identifier: MIT */
#include <w32/kernel32.h>
extern void W32API ExitProcess(DWORD) __attribute__((noreturn));
extern char *W32API GetCommandLineA(void);
extern BOOL W32API FindClose(HANDLE);
extern DWORD W32API GetFileType(HANDLE);
extern HANDLE W32API GetCurrentProcess(void);
extern BOOL W32API TerminateProcess(HANDLE, DWORD);

#define DIR "C:\\CFGLOSS\\"
#define VALVE DIR "valve\\"
#define CONFIG VALVE "config.cfg"
#define FIRST_SIZE 1779u    /* the staged file (seed 1), as read on the T23 */
#define HL_LINES 115u       /* boot 159: 115 refused nul: measures */
#define HL_LINE 24u
#define HL_SIZE (HL_LINES * HL_LINE)
#define SECOND_SIZE 1779u   /* the payload of the second restart (seed 3) */

static unsigned char buffer[8192];

static void fail(unsigned step, DWORD detail) { ExitProcess(step << 16 | (detail & 0xffffu)); }
static unsigned char pattern(unsigned i, unsigned seed) { return (unsigned char)(' ' + (i + seed) % 90u); }

/* Reads the whole file; the size read, or fails the step. */
static unsigned read_file(const char *path, unsigned step)
{
  HANDLE f = CreateFileA(path, 0x80000000u, 3, 0, 3, 0x80, 0);
  if (f == K32_INVALID) fail(step, GetLastError());
  unsigned total = 0;
  for (;;) {
    DWORD n = 0;
    if (!ReadFile(f, buffer + total, sizeof(buffer) - total, &n, 0)) fail(step, GetLastError());
    if (!n) break;
    total += n;
    if (total == sizeof(buffer)) fail(step, total);
  }
  if (!CloseHandle(f)) fail(step, GetLastError());
  return total;
}
/* The first byte that differs from the pattern, or size when none does. */
static unsigned differs(unsigned size, unsigned seed)
{
  unsigned i = 0;
  while (i < size && buffer[i] == pattern(i, seed)) i++;
  return i;
}
static void expect_file(const char *path, unsigned size, unsigned seed, unsigned step)
{
  unsigned got = read_file(path, step);
  if (got != size) fail(step, got);
  unsigned at = differs(size, seed);
  if (at != size) fail(step + 1, at);
}
/* CREATE_ALWAYS (2) or TRUNCATE_EXISTING (5), one write, close, no flush. */
static void rewrite(const char *path, DWORD disposition, unsigned size, unsigned seed, unsigned step)
{
  HANDLE f = CreateFileA(path, 0x40000000u, 3, 0, disposition, 0x80, 0);
  if (f == K32_INVALID) fail(step, GetLastError());
  for (unsigned i = 0; i < size; i++) buffer[i] = pattern(i, seed);
  DWORD n = 0;
  if (size && (!WriteFile(f, buffer, size, &n, 0) || n != size)) fail(step, GetLastError());
  if (!CloseHandle(f)) fail(step, GetLastError());
}
/* Half-Life's writer: FS_Open "w", then per line FS_FPrintf's nul: measure
 * (fopen "w" = CREATE_ALWAYS, share read/write; the C runtime asks
 * GetFileType and treats FILE_TYPE_CHAR as a device), then the line. */
static HANDLE hl_write_config(unsigned seed, unsigned step)
{
  HANDLE f = CreateFileA(CONFIG, 0x40000000u, 3, 0, 2, 0x80, 0);
  if (f == K32_INVALID) fail(step, GetLastError());
  for (unsigned i = 0; i < HL_SIZE; i++) buffer[i] = pattern(i, seed);
  for (unsigned line = 0; line < HL_LINES; line++) {
    HANDLE nul = CreateFileA(DIR "nul:", 0x40000000u, 3, 0, 2, 0x80, 0);
    if (nul == K32_INVALID) fail(step + 1, GetLastError());
    if (GetLastError()) fail(step + 2, GetLastError());          /* CREATE_ALWAYS on a device: 0 */
    if (GetFileType(nul) != 2) fail(step + 2, GetFileType(nul));  /* FILE_TYPE_CHAR */
    DWORD n = 0;
    if (!WriteFile(nul, buffer + line * HL_LINE, HL_LINE, &n, 0) || n != HL_LINE) fail(step + 3, GetLastError());
    if (!CloseHandle(nul)) fail(step + 3, GetLastError());
    if (!WriteFile(f, buffer + line * HL_LINE, HL_LINE, &n, 0) || n != HL_LINE) fail(step + 4, GetLastError());
  }
  return f;
}
static int upper(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }
/* No directory entry whose base name is NUL (nul, nul.txt...). */
static void no_nul_file(const char *wildcard, unsigned step)
{
  WIN32_FIND_DATAA data;
  HANDLE h = FindFirstFileA(wildcard, &data);
  if (h == K32_INVALID) fail(step, GetLastError());
  do {
    const char *s = data.name;
    if (upper(s[0]) == 'N' && upper(s[1]) == 'U' && upper(s[2]) == 'L' && (!s[3] || s[3] == '.')) fail(step, 0);
  } while (FindNextFileA(h, &data));
  FindClose(h);
}
static char mode(void)
{
  const char *s = GetCommandLineA();
  if (!s) return 0;
  /* Skip the program name, quoted or not. */
  if (*s == '"') { s++; while (*s && *s != '"') s++; if (*s) s++; }
  else while (*s && *s != ' ') s++;
  while (*s == ' ') s++;
  return (char)upper(*s);
}
void W32API entry(void)
{
  switch (mode()) {
  case 'W': {
    unsigned got = read_file(CONFIG, 0x10);
    if (got != FIRST_SIZE) fail(0x10, got);
    if (differs(FIRST_SIZE, 1) != FIRST_SIZE && differs(SECOND_SIZE, 3) != SECOND_SIZE) fail(0x11, differs(FIRST_SIZE, 1));
    if (!CloseHandle(hl_write_config(2, 0x12))) fail(0x17, GetLastError());
    rewrite(VALVE "empty.cfg", 2, 0, 0, 0x18);
    rewrite(VALVE "trunc.cfg", 5, 0, 0, 0x19);
    no_nul_file(DIR "*", 0x1a);
    no_nul_file(VALVE "*", 0x1b);
    expect_file(CONFIG, HL_SIZE, 2, 0x1c);
    /* The abnormal end: handles left to the process teardown. */
    HANDLE nul = CreateFileA(DIR "nul:", 0x40000000u, 3, 0, 2, 0x80, 0);
    HANDLE held = CreateFileA(CONFIG, 0x80000000u, 3, 0, 3, 0x80, 0);
    if (nul == K32_INVALID || held == K32_INVALID) fail(0x1e, GetLastError());
    TerminateProcess(GetCurrentProcess(), 0xc0000005u);
    fail(0x1f, GetLastError());
  }
  case 'V':
    expect_file(CONFIG, HL_SIZE, 2, 0x20);
    if (read_file(VALVE "empty.cfg", 0x22)) fail(0x22, 1);
    if (read_file(VALVE "trunc.cfg", 0x23)) fail(0x23, 1);
    rewrite(CONFIG, 2, SECOND_SIZE, 3, 0x24);
    expect_file(CONFIG, SECOND_SIZE, 3, 0x25);
    break;
  case 'F':
    expect_file(CONFIG, SECOND_SIZE, 3, 0x30);
    break;
  default:
    fail(0x01, 0);
  }
  ExitProcess(0);
}
