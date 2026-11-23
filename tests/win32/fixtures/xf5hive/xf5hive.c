/* Authored fixture (fx-xf5): the Windows 9x hive calls from a real program.
 *
 *   XF5HIVE.EXE   creates HKEY_CURRENT_USER\Software\CiukiOS\XF5Hive with a
 *                 REG_SZ, a REG_DWORD and a subkey, saves it with RegSaveKeyA
 *                 to C:\WINDOWS\TEMP\XF5HIVE.DAT (archive, hidden, read-only
 *                 and system, as Windows 95/98 create it; a second save of the
 *                 same file fails with ERROR_REGISTRY_IO_FAILED), loads the file
 *                 with RegLoadKeyA as HKEY_USERS\XF5Hive, reads it, changes it,
 *                 checks that RegUnLoadKeyA is refused while a handle is open,
 *                 unloads it, loads it again and finds the change (the hive was
 *                 written back), checks RegRestoreKeyA's ERROR_CALL_NOT_IMPLEMENTED
 *                 (Windows 9x), unloads (the file keeps its attributes), finds
 *                 DeleteFileA refused on the read-only file (ERROR_ACCESS_DENIED),
 *                 clears the attributes, deletes its files and its key, and
 *                 writes C:\WINDOWS\TEMP\XF5HIVE.TXT ("PASS xf5hive <n> checks"
 *                 or "FAIL <step> ..."), exit code 0 or 1.
 * HKEY_USERS needs no administrator (HKEY_LOCAL_MACHINE would), so any
 * account runs it. "/H1" on the command line (the host H1 adapter run,
 * tests.host.win32.installers.test_xf5hive) skips the four attribute checks
 * 7, 29, 30 and 31: that adapter's file service keeps only the read-only bit
 * (as a POSIX mode) and lets a read-only file be deleted; CiukiOS's kernel
 * (W32_F_ATTR, W32_F_DELETE) keeps the FAT attributes and refuses it. No commercial bytes. SPDX-License-Identifier: MIT */
#include <w32/kernel32.h>
extern void W32API ExitProcess(DWORD);
extern char *W32API GetCommandLineA(void);
extern LONG W32API RegCreateKeyExA(uint32_t, const char *, uint32_t, char *, uint32_t, uint32_t, void *, uint32_t *, uint32_t *);
extern LONG W32API RegOpenKeyExA(uint32_t, const char *, uint32_t, uint32_t, uint32_t *);
extern LONG W32API RegSetValueExA(uint32_t, const char *, uint32_t, uint32_t, const uint8_t *, uint32_t);
extern LONG W32API RegQueryValueExA(uint32_t, const char *, void *, uint32_t *, uint8_t *, uint32_t *);
extern LONG W32API RegCloseKey(uint32_t);
extern LONG W32API RegDeleteKeyA(uint32_t, const char *);
extern LONG W32API RegSaveKeyA(uint32_t, const char *, void *);
extern LONG W32API RegLoadKeyA(uint32_t, const char *, const char *);
extern LONG W32API RegUnLoadKeyA(uint32_t, const char *);
extern LONG W32API RegRestoreKeyA(uint32_t, const char *, uint32_t);
#define HKCU 0x80000001u
#define HKU 0x80000003u
static const char file[] = "C:\\WINDOWS\\TEMP\\XF5HIVE.DAT";
static unsigned checks, failed;
static char report[256];
static unsigned report_n;
static void say(const char *s) { while (*s && report_n + 1 < sizeof(report)) report[report_n++] = *s++; }
static void say_number(unsigned v)
{
    char b[12]; unsigned n = 0;
    do { b[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (n && report_n + 1 < sizeof(report)) report[report_n++] = b[--n];
}
static int h1;   /* the H1 adapter: no FAT attributes (see above) */
static void check(unsigned step, long got, long want)
{
    if (h1 && (step == 7 || (step >= 29 && step <= 31))) return;
    checks++;
    if (got == want || failed) return;
    failed = step; say("FAIL "); say_number(step); say(" got "); say_number((unsigned)got); say(" want "); say_number((unsigned)want); say("\r\n");
}
static int text_is(uint32_t key, const char *name, const char *want)
{
    char buf[64]; uint32_t n = sizeof(buf), type = 0;
    if (RegQueryValueExA(key, name, 0, &type, (uint8_t *)buf, &n) || type != 1) return 0;
    for (uint32_t i = 0; i < n; i++) if (buf[i] != want[i]) return 0;
    return want[n - 1] == 0;
}
void W32API entry(void)
{
    uint32_t key = 0, sub = 0, value = 1234, size = 4, type = 0;
    for (const char *c = GetCommandLineA(); c && *c; c++) if (c[0] == '/' && c[1] == 'H' && c[2] == '1') h1 = 1;
    SetFileAttributesA(file, 0x80); DeleteFileA(file);   /* a previous run's file */
    check(1, RegCreateKeyExA(HKCU, "Software\\CiukiOS\\XF5Hive", 0, 0, 0, 0xf003f, 0, &key, 0), 0);
    check(2, RegSetValueExA(key, "Name", 0, 1, (const uint8_t *)"caf\xe9", 5), 0);
    check(3, RegSetValueExA(key, "Count", 0, 4, (const uint8_t *)&value, 4), 0);
    check(4, RegCreateKeyExA(key, "Child", 0, 0, 0, 0xf003f, 0, &sub, 0), 0);
    check(5, RegCloseKey(sub), 0);
    check(6, RegSaveKeyA(key, file, 0), 0);
    check(7, GetFileAttributesA(file), 0x27);    /* Windows 95/98: archive, hidden, read-only, system */
    check(8, RegSaveKeyA(key, file, 0), 1016);   /* Windows 95/98: ERROR_REGISTRY_IO_FAILED */
    check(9, RegCloseKey(key), 0);
    check(10, RegLoadKeyA(HKU, "XF5Hive", file), 0);
    check(11, RegOpenKeyExA(HKU, "XF5Hive", 0, 0xf003f, &key), 0);
    check(12, text_is(key, "Name", "caf\xe9"), 1);
    check(13, RegQueryValueExA(key, "Count", 0, &type, (uint8_t *)&value, &size), 0);
    check(14, type == 4 && size == 4 && value == 1234, 1);
    check(15, RegOpenKeyExA(key, "Child", 0, 0x20019, &sub), 0);
    check(16, RegCloseKey(sub), 0);
    check(17, RegSetValueExA(key, "Changed", 0, 1, (const uint8_t *)"yes", 4), 0);
    check(18, RegUnLoadKeyA(HKU, "XF5Hive"), 5);   /* a handle into the hive is open */
    check(19, RegCloseKey(key), 0);
    check(20, RegUnLoadKeyA(HKU, "XF5Hive"), 0);
    check(21, RegOpenKeyExA(HKU, "XF5Hive", 0, 0x20019, &key) != 0, 1);   /* gone (2, or 5 for a Standard user) */
    check(22, RegLoadKeyA(HKU, "XF5Hive", file), 0);
    check(23, RegOpenKeyExA(HKU, "XF5Hive", 0, 0x20019, &key), 0);
    check(24, text_is(key, "Changed", "yes"), 1);   /* written back at the unload */
    check(25, RegCloseKey(key), 0);
    check(26, RegRestoreKeyA(HKCU, file, 0), 120);  /* Windows 9x: unsupported */
    check(27, RegUnLoadKeyA(HKU, "XF5Hive"), 0);
    check(28, RegDeleteKeyA(HKCU, "Software\\CiukiOS\\XF5Hive"), 0);
    check(29, GetFileAttributesA(file), 0x27);    /* the write-backs kept them */
    if (!h1) {                                    /* the H1 adapter would delete it */
        check(30, DeleteFileA(file), 0);          /* read-only */
        check(31, GetLastError(), 5);
    }
    check(32, SetFileAttributesA(file, 0x80), 1);
    check(33, DeleteFileA(file), 1);
    if (!failed) { say("PASS xf5hive "); say_number(checks); say(" checks\r\n"); }
    HANDLE out = CreateFileA("C:\\WINDOWS\\TEMP\\XF5HIVE.TXT", 0x40000000u, 0, 0, 2, 0x80, 0);
    DWORD wrote = 0;
    if (out != K32_INVALID) { WriteFile(out, report, report_n, &wrote, 0); CloseHandle(out); }
    ExitProcess(failed ? 1 : 0);
}
