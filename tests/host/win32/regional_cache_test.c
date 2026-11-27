/* fx-b4inst: KERNEL32 answers locale queries from what it read, not from the disk each time.
 *
 * The production reader (sdk/win32/kernel32/regional_io.h) over modeled file calls and a virtual
 * clock. Acceptance run 447c5901 (image f0ef0899, Ghost Installer Studio): about 170 queries a
 * second, each opening and reading C:\system\settings\desktop.cfg and asking for the profile's
 * Settings\desktop.cfg (absent in a new profile: `[win32] file-fail ... error=2 ... repeated=336`
 * every 2 s). Build with -DREGIONAL_IO_SOURCE='"<file>"' to run the same model over another
 * version of the reader (the committed one fails the first check: one read of the files per query).
 * SPDX-License-Identifier: MIT */
#define W32_HOST_MODEL
#include <w32/kernel32.h>
#include "../../../sdk/libciuki/regional_model.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define MACHINE "C:\\system\\settings\\desktop.cfg"
#define OWN "C:\\CiukiOS\\Users\\CiukiUser\\Settings\\desktop.cfg"
static DWORD error = 77, ticks = 5000;
static const char *machine_file, *own_file;   /* NULL: no such file */
static const char *open_bytes[2];
static unsigned position[2], opens[2], refused[2], closes, sets;
static int has_profile = 1;
DWORD W32API GetLastError(void) { return error; }
void W32API SetLastError(DWORD value) { error = value; }
DWORD W32API GetTickCount(void) { return ticks; }
DWORD W32API GetEnvironmentVariableA(const char *name, char *buffer, DWORD size) {
  static const char root[] = "C:\\CiukiOS\\Users\\CiukiUser";
  assert(!strcmp(name, "USERPROFILE"));
  if (!has_profile) return 0;
  assert(size > sizeof(root)); memcpy(buffer, root, sizeof(root)); return sizeof(root) - 1;
}
HANDLE W32API CreateFileA(const char *path, DWORD access, DWORD share, SECURITY_ATTRIBUTES *security, DWORD disposition, DWORD flags, HANDLE template) {
  assert(access == 0x80000000u && share == 7 && !security && disposition == 3 && !flags && !template);
  int own = !strcmp(path, OWN);
  assert(own || !strcmp(path, MACHINE));
  const char *bytes = own ? own_file : machine_file;
  if (!bytes) { refused[own]++; error = 2; return K32_INVALID; }
  opens[own]++; open_bytes[own] = bytes; position[own] = 0; error = 0;
  return (HANDLE)(uintptr_t)(1 + own);
}
BOOL W32API ReadFile(HANDLE h, void *out, DWORD cap, DWORD *done, OVERLAPPED *ov) {
  int own = h == (HANDLE)(uintptr_t)2;
  assert((own || h == (HANDLE)(uintptr_t)1) && !ov);
  unsigned n = (unsigned)strlen(open_bytes[own]) - position[own];
  if (n > cap) n = cap;
  memcpy(out, open_bytes[own] + position[own], n); position[own] += n; *done = n; return 1;
}
BOOL W32API CloseHandle(HANDLE h) { assert(h == (HANDLE)(uintptr_t)1 || h == (HANDLE)(uintptr_t)2); closes++; error = 6; return 1; }
/* SetLocaleInfo hands the value to the desktop through USER32's CiukiRegionalSet. */
static BOOL W32API regional_set(DWORD field, const char *value) { (void)field; (void)value; sets++; return 1; }
HANDLE W32API GetModuleHandleA(const char *name) { assert(!strcmp(name, "user32.dll")); return (HANDLE)(uintptr_t)9; }
HANDLE W32API LoadLibraryA(const char *name) { (void)name; assert(!"user32 is loaded"); return 0; }
BOOL W32API FreeLibrary(HANDLE h) { (void)h; assert(!"user32 was not loaded here"); return 0; }
void *W32API GetProcAddress(HANDLE h, const char *name) {
  assert(h == (HANDLE)(uintptr_t)9 && !strcmp(name, "CiukiRegionalSet")); return (void *)regional_set;
}
#undef W32_HOST_MODEL /* compile the production reader, with modeled file calls */
#ifndef REGIONAL_IO_SOURCE
#define REGIONAL_IO_SOURCE "../../../sdk/win32/kernel32/regional_io.h"
#endif
#include REGIONAL_IO_SOURCE
#ifndef K32_REGIONAL_FRESH_MS
#define K32_REGIONAL_FRESH_MS 250u   /* a reader without the snapshot: the checks below say what it lacks */
#endif

static void reset(void) { opens[0] = opens[1] = refused[0] = refused[1] = closes = 0; }
static unsigned reads_of_the_files(void) { return opens[0]; }   /* the machine file is opened once per reading */

int main(void) {
  setvbuf(stdout, NULL, _IONBF, 0);
  struct regional r;
  /* 1. The Ghost Installer run: a new profile (no Settings\desktop.cfg of its own), 1,000 queries 6 ms apart. */
  machine_file = "regional_locale=it_IT\nregional_date=dd/MM/yyyy\n"; own_file = 0;
  reset();
  for (unsigned i = 0; i < 1000; i++) {
    error = 77; k32_regional(&r);
    assert(r.italian && !strcmp(r.value[REG_DATE], "dd/MM/yyyy") && error == 77);
    ticks += 6;
  }
  unsigned limit = 6000 / K32_REGIONAL_FRESH_MS + 1;
  if (reads_of_the_files() > limit)
    printf("FAIL 1,000 locale queries in 6 s read the settings files %u times (%u refused opens of the profile's file); at most %u expected\n",
           reads_of_the_files(), refused[1], limit);
  assert(reads_of_the_files() <= limit && reads_of_the_files() >= 6000 / K32_REGIONAL_FRESH_MS - 1);
  assert(refused[1] == opens[0] && closes == opens[0]);   /* each reading asks for both files and closes what it opened */
  printf("PASS 1,000 locale queries in 6 s: the settings files read %u times, every answer the same, LastError kept\n", reads_of_the_files());

  /* 2. A change made elsewhere (the Control Panel through the desktop) is seen at the next query after the interval. */
  ticks += 1000; k32_regional(&r); reset();
  machine_file = "regional_locale=en_US\nregional_date=M/d/yyyy\n";
  ticks += K32_REGIONAL_FRESH_MS - 1; k32_regional(&r);
  assert(r.italian && !reads_of_the_files());
  ticks += 1; k32_regional(&r);
  assert(!r.italian && !strcmp(r.value[REG_DATE], "M/d/yyyy") && reads_of_the_files() == 1);
  /* The profile's own file, written by the desktop a moment after the user's change, overrides the machine's. */
  own_file = "regional_locale=it_IT\nregional_date=yyyy-MM-dd\n";
  ticks += K32_REGIONAL_FRESH_MS; k32_regional(&r);
  assert(r.italian && !strcmp(r.value[REG_DATE], "yyyy-MM-dd") && opens[1] == 1 && closes == opens[0] + opens[1]);
  puts("PASS a value changed outside the program is answered at the first query after the interval; the profile's file overrides the machine's");

  /* 3. A value the program sets itself (SetLocaleInfo) is answered at once, and the files are read again. */
  ticks += 1000; k32_regional(&r); reset();
  assert(k32_regional_store(REG_DATE, "d.M.yyyy") == 0 && sets == 1);
  k32_regional(&r);
  assert(!strcmp(r.value[REG_DATE], "d.M.yyyy") && reads_of_the_files() == 1);     /* the overlay over a fresh reading */
  own_file = "regional_locale=it_IT\nregional_date=d.M.yyyy\n";                    /* the desktop saved it */
  ticks += K32_REGIONAL_FRESH_MS; k32_regional(&r);
  assert(!strcmp(r.value[REG_DATE], "d.M.yyyy"));
  ticks += 6000; k32_regional(&r);                                                 /* the overlay has expired: the file says it */
  assert(!strcmp(r.value[REG_DATE], "d.M.yyyy"));
  puts("PASS SetLocaleInfo: the program's own value at once, then from the file the desktop wrote");

  /* 4. No profile (a service before logon) and no files at all: the defaults, still without a reading per query. */
  has_profile = 0; machine_file = own_file = 0; ticks += 1000; reset();
  for (unsigned i = 0; i < 100; i++) { k32_regional(&r); assert(!r.italian && reg_consistent(&r)); ticks++; }
  assert(refused[0] <= 2 && !refused[1] && !closes);
  /* The clock wrapping does not keep a snapshot for ever. */
  machine_file = "regional_locale=it_IT\n"; ticks = 0xffffff00u; k32_regional(&r); assert(r.italian);
  machine_file = "regional_locale=en_US\n"; ticks += 0x200; k32_regional(&r); assert(!r.italian);
  puts("PASS no files: defaults without a reading per query; a wrapped tick count ages the snapshot");
  return 0;
}
