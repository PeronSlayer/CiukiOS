/* Authored shell/restart/system-fact probe (fx-inst-shellreboot). It makes the
 * calls a 1996-2004 installer makes on Windows 98 SE and records what CiukiOS
 * answered in C:\WINDOWS\TEMP\SHELLAUD.LOG ("name=value" lines), then leaves the
 * registrations a real installer leaves: the Uninstall key, a SharedDLLs
 * reference count, RunOnce and RunOnceEx entries and a WININIT.INI [rename]
 * section with 8.3 names. The host test (test_shellreboot.py) compares the
 * answers with the Windows 98 SE values and drives the processed restart.
 *
 * fx-inst-acceptance: the program is also in the image
 * (C:\System\Win32\Fixtures\shellaudit.exe) for the QEMU cases
 * acc-installer-restart and acc-installer-progman. It copies the authored
 * child.exe (same folder) to the RunOnce/RunOnceEx targets ONCE.EXE and EX.EXE,
 * so that the restart really runs them (each writes child.done beside itself),
 * and with the command-line word "progman" it also holds the Program Manager
 * DDEML conversation of an installer: CreateGroup, AddItem, the `Groups`
 * request (Platform SDK "Command-String Interface"; KB Q138800).
 * No commercial bytes. SPDX-License-Identifier: MIT */
#include <w32/kernel32.h>
typedef unsigned int UINT;
extern void W32API ExitProcess(DWORD);
extern char *W32API GetCommandLineA(void);
extern BOOL W32API CopyFileA(const char *, const char *, BOOL);
extern UINT W32API DdeInitializeA(DWORD *, void *(W32API *)(UINT, UINT, void *, uintptr_t, uintptr_t, void *, uintptr_t, uintptr_t), DWORD, DWORD);
extern uintptr_t W32API DdeCreateStringHandleA(DWORD, const char *, int);
extern uintptr_t W32API DdeConnect(DWORD, uintptr_t, uintptr_t, void *);
extern uintptr_t W32API DdeClientTransaction(void *, DWORD, uintptr_t, uintptr_t, UINT, UINT, DWORD, DWORD *);
extern BOOL W32API DdeDisconnect(uintptr_t), DdeUninitialize(DWORD), DdeFreeStringHandle(DWORD, uintptr_t), DdeFreeDataHandle(uintptr_t);
extern DWORD W32API DdeGetData(uintptr_t, void *, DWORD, DWORD);
extern DWORD W32API GetTempPathA(DWORD, char *);
extern DWORD W32API GetFileAttributesA(const char *);
extern DWORD W32API GetDriveTypeA(const char *);
extern BOOL W32API GetDiskFreeSpaceA(const char *, DWORD *, DWORD *, DWORD *, DWORD *);
extern BOOL W32API GetDiskFreeSpaceExA(const char *, uint64_t *, uint64_t *, uint64_t *);
extern BOOL W32API GetVolumeInformationA(const char *, char *, DWORD, DWORD *, DWORD *, DWORD *, char *, DWORD);
extern BOOL W32API MoveFileExA(const char *, const char *, DWORD);
extern DWORD W32API GetVersion(void);
extern LONG W32API RegCreateKeyExA(DWORD, const char *, DWORD, char *, DWORD, DWORD, void *, DWORD *, DWORD *);
extern LONG W32API RegSetValueExA(DWORD, const char *, DWORD, DWORD, const void *, DWORD);
extern LONG W32API RegQueryValueExA(DWORD, const char *, DWORD *, DWORD *, void *, DWORD *);
extern LONG W32API RegCloseKey(DWORD);
#define HKLM 0x80000002u
static HANDLE log_file;
static unsigned length(const char *s) { unsigned n = 0; while (s[n]) n++; return n; }
static void put(const char *s) { DWORD done; WriteFile(log_file, s, length(s), &done, 0); }
static void number(const char *name, uint64_t value) {
  char text[48]; unsigned n = 0;
  do { text[n++] = (char)('0' + value % 10); value /= 10; } while (value);
  put(name); put("=");
  while (n) { char c[2] = {text[--n], 0}; put(c); }
  put("\r\n");
}
static void text(const char *name, const char *value) { put(name); put("="); put(value); put("\r\n"); }
static void file(const char *path, const char *data) {
  HANDLE h = CreateFileA(path, 0x40000000u, 0, 0, 2, 128, 0); DWORD done;
  if (h != K32_INVALID) { WriteFile(h, data, length(data), &done, 0); CloseHandle(h); }
}
static DWORD key(const char *path) {
  DWORD handle = 0, how = 0;
  if (RegCreateKeyExA(HKLM, path, 0, 0, 0, 0xf003f, 0, &handle, &how)) return 0;
  return handle;
}
static void set_string(DWORD k, const char *name, const char *value) {
  RegSetValueExA(k, name, 0, 1, value, length(value) + 1);
}
static void *W32API dde_callback(UINT a, UINT b, void *c, uintptr_t d, uintptr_t e, void *f, uintptr_t g, uintptr_t h) {
  (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; (void)h; return 0;
}
static int contains(const char *text, const char *part) {
  for (; *text; text++) { unsigned i = 0; while (part[i] && text[i] == part[i]) i++; if (!part[i]) return 1; }
  return 0;
}
/* An installer's Program Manager conversation over DDEML (XTYP_EXECUTE 0x4050, XTYP_REQUEST 0x20b0, DDE_FACK 0x8000). */
static void progman(void) {
  DWORD id = 0, status = 0; char groups[2048]; groups[0] = 0;
  number("progman_init", DdeInitializeA(&id, dde_callback, 0x10, 0) == 0);
  if (!id) return;
  uintptr_t app = DdeCreateStringHandleA(id, "PROGMAN", 1004), topic = DdeCreateStringHandleA(id, "PROGMAN", 1004);
  uintptr_t conv = DdeConnect(id, app, topic, 0);
  number("progman_connect", conv != 0);
  if (conv) {
    static const char create[] = "[CreateGroup(Ciuki Audit)]";
    static const char add[] = "[AddItem(C:\\WINDOWS\\TEMP\\ONCE.EXE,Audit Item)]";
    number("progman_create", DdeClientTransaction((void *)create, sizeof(create), conv, 0, 0, 0x4050, 10000, &status) != 0 && status == 0x8000);
    number("progman_additem", DdeClientTransaction((void *)add, sizeof(add), conv, 0, 0, 0x4050, 10000, &status) != 0 && status == 0x8000);
    uintptr_t item = DdeCreateStringHandleA(id, "Groups", 1004), data = DdeClientTransaction(0, 0, conv, item, 1, 0x20b0, 10000, &status);
    DWORD n = data ? DdeGetData(data, groups, sizeof(groups) - 1, 0) : 0;
    groups[n < sizeof(groups) ? n : sizeof(groups) - 1] = 0;
    number("progman_groups_listed", contains(groups, "Ciuki Audit"));
    if (data) DdeFreeDataHandle(data);
    DdeFreeStringHandle(id, item);
    DdeDisconnect(conv);
  }
  DdeFreeStringHandle(id, app); DdeFreeStringHandle(id, topic); DdeUninitialize(id);
}
int W32API entry(void) {
  static const char base[] = "Software\\Microsoft\\Windows\\CurrentVersion\\";
  char path[260], temp[260], label[40], fs[16];
  DWORD spc = 0, bps = 0, freec = 0, totalc = 0, serial = 0, component = 0, flags = 0;
  uint64_t avail = 0, total = 0, free_bytes = 0;
  log_file = CreateFileA("C:\\WINDOWS\\TEMP\\SHELLAUD.LOG", 0x40000000u, 0, 0, 2, 128, 0);
  if (log_file == K32_INVALID) ExitProcess(2);
  number("version", GetVersion());
  number("temp_length", GetTempPathA(sizeof(temp), temp)); text("temp", temp);
  number("temp_exists", (GetFileAttributesA("C:\\WINDOWS\\TEMP") & 16u) != 0);
  number("drive_c", GetDriveTypeA("C:\\")); number("drive_d", GetDriveTypeA("D:\\")); number("drive_q", GetDriveTypeA("Q:\\"));
  number("free_space_ok", GetDiskFreeSpaceA("C:\\", &spc, &bps, &freec, &totalc));
  number("spc", spc); number("bps", bps); number("free_clusters", freec); number("total_clusters", totalc);
  SetLastError(0);
  number("free_space_no_slash", GetDiskFreeSpaceA("C:", &spc, &bps, &freec, &totalc)); number("free_space_no_slash_error", GetLastError());
  number("free_space_ex_ok", GetDiskFreeSpaceExA("C:\\", &avail, &total, &free_bytes));
  number("ex_available", avail); number("ex_total", total); number("ex_free", free_bytes);
  number("volume_ok", GetVolumeInformationA("C:\\", label, sizeof(label), &serial, &component, &flags, fs, sizeof(fs)));
  text("volume_label", label); text("volume_fs", fs); number("volume_component", component);
  SetLastError(0);
  number("delay_move", MoveFileExA("C:\\WINDOWS\\TEMP\\OLD.TMP", 0, 4)); number("delay_move_error", GetLastError());
  /* An installer that cannot use MOVEFILE_DELAY_UNTIL_REBOOT writes WININIT.INI itself (Microsoft KB Q140570). */
  file("C:\\WINDOWS\\TEMP\\OLD.TMP", "old"); file("C:\\WINDOWS\\TEMP\\NEW.TMP", "new");
  number("wininit_absent", GetFileAttributesA("C:\\WINDOWS\\WININIT.INI") == 0xffffffffu);
  file("C:\\WINDOWS\\WININIT.INI",
       "[rename]\r\nNUL=C:\\WINDOWS\\TEMP\\OLD.TMP\r\nC:\\WINDOWS\\TEMP\\FINAL.DAT=C:\\WINDOWS\\TEMP\\NEW.TMP\r\n");
  /* The Uninstall key, a SharedDLLs reference count taken twice, RunOnce and RunOnceEx. */
  { unsigned i = 0; for (; base[i]; i++) path[i] = base[i]; for (const char *s = "Uninstall\\CiukiShellAudit"; (path[i] = *s); i++, s++); }
  DWORD k = key(path);
  set_string(k, "DisplayName", "Ciuki Shell Audit"); set_string(k, "UninstallString", "C:\\WINDOWS\\TEMP\\UNINST.EXE");
  set_string(k, "DisplayIcon", "C:\\WINDOWS\\TEMP\\UNINST.EXE,0"); RegCloseKey(k);
  { unsigned i = 0; for (; base[i]; i++) path[i] = base[i]; for (const char *s = "SharedDLLs"; (path[i] = *s); i++, s++); }
  k = key(path);
  for (unsigned pass = 0; pass < 2; pass++) {
    DWORD count = 0, size = sizeof(count), type = 0;
    if (RegQueryValueExA(k, "C:\\WINDOWS\\SYSTEM\\CIUKIAUD.DLL", 0, &type, &count, &size) || type != 4) count = 0;
    count++; RegSetValueExA(k, "C:\\WINDOWS\\SYSTEM\\CIUKIAUD.DLL", 0, 4, &count, 4);
  }
  RegCloseKey(k);
  { unsigned i = 0; for (; base[i]; i++) path[i] = base[i]; for (const char *s = "RunOnce"; (path[i] = *s); i++, s++); }
  k = key(path); set_string(k, "Cleanup", "C:\\WINDOWS\\TEMP\\ONCE.EXE"); RegCloseKey(k);
  { unsigned i = 0; for (; base[i]; i++) path[i] = base[i]; for (const char *s = "RunOnceEx\\0001"; (path[i] = *s); i++, s++); }
  k = key(path); set_string(k, "Line1", "||C:\\WINDOWS\\TEMP\\EX.EXE /S"); set_string(k, "Line2", "shdocvw.dll|DllRegisterServer"); RegCloseKey(k);
  /* The RunOnce targets the restart runs: the authored child.exe beside this program. */
  { char self[260]; DWORD n = GetModuleFileNameA(0, self, sizeof(self)); unsigned end = n < sizeof(self) ? n : 0, i;
    while (end && self[end - 1] != '\\') end--;
    if (end && end + 10 < sizeof(self)) {
      for (i = 0; i < 9; i++) self[end + i] = "child.exe"[i];
      self[end + 9] = 0;
      number("copy_once", CopyFileA(self, "C:\\WINDOWS\\TEMP\\ONCE.EXE", 0));
      number("copy_ex", CopyFileA(self, "C:\\WINDOWS\\TEMP\\EX.EXE", 0));
    } }
  { const char *line = GetCommandLineA(); unsigned i;
    for (i = 0; line && line[i]; i++) if (line[i] == ' ' && contains(line + i + 1, "progman")) { progman(); break; } }
  CloseHandle(log_file);
  ExitProcess(0);
  return 0;
}
