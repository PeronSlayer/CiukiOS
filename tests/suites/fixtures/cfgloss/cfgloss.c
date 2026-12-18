/* fx-cfgloss acceptance fixture: the Half-Life configuration rewrite as a
 * Win32 program, so a restart can be checked on QEMU (tests/suites/
 * fx-cfgloss.json, staged by scripts/test/cfgloss_fixture.py).
 *
 * The T23 netlog of boot 159 (hl.exe, pid 61) showed the sequence this
 * replays: config.cfg read (1779 bytes), CreateFile "C:\SIERRA\Half-Life\nul:"
 * for writing with CREATE_ALWAYS (the CRT's freopen("nul:", "w", ...) idiom)
 * refused with error 87, then config.cfg read back empty. On Windows the
 * name opens the null device ("NUL.txt and NUL.tar.gz are both equivalent
 * to NUL", Microsoft Learn, Naming Files, Paths, and Namespaces).
 *
 * The first argument selects the boot:
 *   W  first boot: read the 1779-byte config.cfg (the staged one, or the
 *      one F verified, so the cycle repeats on one disk), open nul: and write
 *      to it, rewrite config.cfg with CREATE_ALWAYS (2624 bytes, no flush:
 *      the lazy write the restart must keep), rewrite the empty empty.cfg
 *      and trunc.cfg, check that no file named NUL appeared, read back;
 *   V  after the first restart: config.cfg holds the 2624 bytes, empty.cfg
 *      and trunc.cfg exist, then config.cfg is rewritten (1779 bytes) for
 *      the second restart;
 *   F  after the second restart: config.cfg holds those 1779 bytes.
 * Exit code 0 is a pass; otherwise (step << 16) | detail, where detail is
 * the size read or the Win32 error ("[win32] exit pid= code=%08x").
 * SPDX-License-Identifier: MIT */
#include <w32/kernel32.h>
extern void W32API ExitProcess(DWORD) __attribute__((noreturn));
extern char *W32API GetCommandLineA(void);
extern BOOL W32API FindClose(HANDLE);

#define DIR "C:\\CFGLOSS\\"
#define VALVE DIR "valve\\"
#define CONFIG VALVE "config.cfg"
#define FIRST_SIZE 1779u    /* the staged file (seed 1), as read on the T23 */
#define HL_SIZE 2624u       /* the size the T23 read for dmc\config.cfg */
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
    HANDLE nul = CreateFileA(DIR "nul:", 0x40000000u, 3, 0, 2, 0x80, 0);
    if (nul == K32_INVALID) fail(0x12, GetLastError());
    DWORD n = 0;
    for (unsigned i = 0; i < 64; i++) buffer[i] = 'x';
    if (!WriteFile(nul, buffer, 64, &n, 0) || n != 64) fail(0x13, GetLastError());
    rewrite(CONFIG, 2, HL_SIZE, 2, 0x14);
    if (!WriteFile(nul, buffer, 64, &n, 0) || n != 64) fail(0x15, GetLastError());
    if (!CloseHandle(nul)) fail(0x16, GetLastError());
    rewrite(VALVE "empty.cfg", 2, 0, 0, 0x17);
    rewrite(VALVE "trunc.cfg", 5, 0, 0, 0x18);
    no_nul_file(DIR "*", 0x19);
    no_nul_file(VALVE "*", 0x1a);
    expect_file(CONFIG, HL_SIZE, 2, 0x1b);
    break;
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
