/* fx-inst-msi: the authored Windows Installer exercise, run as an i386 PE in
 * the H1 adapter against the reused Wine 10.0 MSI.DLL and MSIEXEC.EXE.
 *
 *   msidrive author [dll]  builds C:\MSITEST\SRC\FIXTURE.MSI with MSI.DLL's own
 *                      table writer (MsiOpenDatabase CREATE, SQL CREATE TABLE
 *                      and INSERT, Binary and _Streams objects, summary
 *                      information), next to the uncompressed source files
 *                      and the embedded MSZIP cabinet the test placed there;
 *   msidrive install   runs "msiexec /i FIXTURE.MSI /qn" and checks the
 *                      product state, the files from the cabinet and the
 *                      source, the registry values (custom action types 51
 *                      and 1), the custom action markers (types 2, 17, 18, 34,
 *                      50) and the Add/Remove Programs entry Windows Installer
 *                      writes (WindowsInstaller=1, MsiExec.exe /X{ProductCode});
 *   msidrive remove    runs the Uninstall entry's own command line (the
 *                      UninstallString with MsiExec.exe found in the system
 *                      directory, /qn added) and checks that the product, its
 *                      files, registry values and entry are gone and that the
 *                      uninstall-time custom action ran.
 *
 *   msidrive all [dll] fx-inst-acceptance (acc-installer-msi): run from a CD that
 *                      carries SRC\MSIMARK.EXE, MSICA.DLL and PAYLOAD.CAB next
 *                      to it, copies them into C:\MSITEST\SRC and then runs
 *                      author, install and remove in one process, so that a
 *                      QEMU case needs no staging tool; the checks of the three
 *                      steps go to C:\MSITEST\all.txt.
 *
 * Each step writes "OK <check>" / "FAIL <check> <detail>" lines and a final
 * "DONE <failures>" to C:\MSITEST\<step>.txt. No commercial bytes: every
 * table, file and binary is authored here or by the test.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define W __attribute__((stdcall))
#define IMPORT __declspec(dllimport)
typedef unsigned long DWORD;
typedef unsigned MSIHANDLE;
typedef void *HANDLE;
/* The compiler's block copies and fills (no C runtime is linked). */
void *memcpy(void *to, const void *from, unsigned n)
{ unsigned char *a = to; const unsigned char *b = from; while (n--) *a++ = *b++; return to; }
void *memset(void *to, int value, unsigned n)
{ unsigned char *a = to; while (n--) *a++ = (unsigned char)value; return to; }
typedef struct { DWORD cb; char *reserved, *desktop, *title; DWORD x, y, xs, ys, xc, yc, fill, flags;
                 unsigned short show, cb2; void *reserved2; HANDLE in, out, err; } STARTUPINFOA;
typedef struct { HANDLE process, thread; DWORD pid, tid; } PROCESS_INFORMATION;

IMPORT HANDLE W CreateFileA(const char *, DWORD, DWORD, void *, DWORD, DWORD, HANDLE);
IMPORT int W WriteFile(HANDLE, const void *, DWORD, DWORD *, void *);
IMPORT int W ReadFile(HANDLE, void *, DWORD, DWORD *, void *);
IMPORT int W CloseHandle(HANDLE);
IMPORT int W CreateProcessA(const char *, char *, void *, void *, int, DWORD, void *, const char *,
                            STARTUPINFOA *, PROCESS_INFORMATION *);
IMPORT DWORD W WaitForSingleObject(HANDLE, DWORD);
IMPORT int W GetExitCodeProcess(HANDLE, DWORD *);
IMPORT void W ExitProcess(unsigned);
IMPORT DWORD W GetFileAttributesA(const char *);
IMPORT int W CreateDirectoryA(const char *, void *);
IMPORT int W CopyFileA(const char *, const char *, int);
IMPORT int W SetFileAttributesA(const char *, DWORD);
IMPORT DWORD W GetModuleFileNameA(HANDLE, char *, DWORD);
IMPORT DWORD W GetLastError(void);
IMPORT char *W GetCommandLineA(void);
IMPORT long W RegOpenKeyExA(HANDLE, const char *, DWORD, DWORD, HANDLE *);
IMPORT long W RegQueryValueExA(HANDLE, const char *, DWORD *, DWORD *, unsigned char *, DWORD *);
IMPORT long W RegCloseKey(HANDLE);
IMPORT unsigned W MsiOpenDatabaseA(const char *, const char *, MSIHANDLE *);
IMPORT unsigned W MsiDatabaseOpenViewA(MSIHANDLE, const char *, MSIHANDLE *);
IMPORT unsigned W MsiViewExecute(MSIHANDLE, MSIHANDLE);
IMPORT unsigned W MsiViewClose(MSIHANDLE);
IMPORT unsigned W MsiCloseHandle(MSIHANDLE);
IMPORT MSIHANDLE W MsiCreateRecord(unsigned);
IMPORT unsigned W MsiRecordSetStringA(MSIHANDLE, unsigned, const char *);
IMPORT unsigned W MsiRecordSetStreamA(MSIHANDLE, unsigned, const char *);
IMPORT unsigned W MsiDatabaseCommit(MSIHANDLE);
IMPORT unsigned W MsiGetSummaryInformationA(MSIHANDLE, const char *, unsigned, MSIHANDLE *);
IMPORT unsigned W MsiSummaryInfoSetPropertyA(MSIHANDLE, unsigned, unsigned, int, void *, const char *);
IMPORT unsigned W MsiSummaryInfoPersist(MSIHANDLE);
IMPORT int W MsiQueryProductStateA(const char *);

#define PRODUCT "{C10C1000-0029-4000-8000-000000000001}"
#define PACKAGE "{C10C1000-0029-4000-8000-000000000006}"
#define SRC "C:\\MSITEST\\SRC\\"
#define TARGET "C:\\Program Files\\Ciuki MSI Fixture\\"
#define MARK "C:\\MSIMARK\\"
#define UNINSTALL "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\" PRODUCT
#define HKLM ((HANDLE)(unsigned long)0x80000002u)
#define INVALID ((HANDLE)(long)-1)

static HANDLE report;
static unsigned failures;
static unsigned length(const char *s) { unsigned n = 0; while (s[n]) n++; return n; }
static int same(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return *a == *b; }
static void out(const char *s) { DWORD n; WriteFile(report, s, length(s), &n, 0); }
static void number(unsigned v)
{
    char b[12]; int i = 11; b[i] = 0;
    do b[--i] = (char)('0' + v % 10); while (v /= 10);
    out(b + i);
}
static void check(const char *name, int ok, const char *detail, unsigned code)
{
    out(ok ? "OK " : "FAIL "); out(name);
    if (!ok) { failures++; if (detail) { out(" "); out(detail); } out(" "); number(code); }
    out("\r\n");
}
static int exists(const char *path) { return GetFileAttributesA(path) != 0xffffffffu; }
static int file_is(const char *path, const char *text)
{
    char b[256]; DWORD n = 0; HANDLE h = CreateFileA(path, 0x80000000u, 1, 0, 3, 0, 0);
    if (h == INVALID) return 0;
    int ok = ReadFile(h, b, sizeof(b) - 1, &n, 0); CloseHandle(h); b[ok ? n : 0] = 0;
    return ok && same(b, text);
}
static unsigned run(const char *command)
{
    static char line[512]; unsigned n = length(command);
    if (n >= sizeof(line)) return 0xffffffffu;
    for (unsigned i = 0; i <= n; i++) line[i] = command[i];
    STARTUPINFOA si = {0}; PROCESS_INFORMATION pi; DWORD code = 0xfffffffeu;
    si.cb = sizeof(si);
    if (!CreateProcessA(0, line, 0, 0, 0, 0, 0, "C:\\MSITEST", &si, &pi)) return 0x10000u + GetLastError();
    WaitForSingleObject(pi.process, 0xffffffffu);
    GetExitCodeProcess(pi.process, &code);
    CloseHandle(pi.thread); CloseHandle(pi.process);
    return code;
}
/* REG_SZ/REG_EXPAND_SZ or REG_DWORD of HKLM KEY NAME into VALUE. */
static long query(const char *key, const char *name, char *value, DWORD cap, DWORD *type)
{
    HANDLE h; long e = RegOpenKeyExA(HKLM, key, 0, 0x20019, &h);
    if (e) return e;
    DWORD room = cap - 1;  /* keep a terminator: Wine's MSI stores some strings without one */
    e = RegQueryValueExA(h, name, 0, type, (unsigned char *)value, &room);
    if (!e && (*type == 1 || *type == 2)) value[room < cap ? room : cap - 1] = 0;
    RegCloseKey(h);
    return e;
}

/* --- author: MSI.DLL's table writer ---------------------------------- */
static const char *const schema[] = {
    "CREATE TABLE `Property` (`Property` CHAR(72) NOT NULL, `Value` LONGCHAR NOT NULL LOCALIZABLE PRIMARY KEY `Property`)",
    "CREATE TABLE `Directory` (`Directory` CHAR(72) NOT NULL, `Directory_Parent` CHAR(72), `DefaultDir` CHAR(255) NOT NULL LOCALIZABLE PRIMARY KEY `Directory`)",
    "CREATE TABLE `Component` (`Component` CHAR(72) NOT NULL, `ComponentId` CHAR(38), `Directory_` CHAR(72) NOT NULL, `Attributes` SHORT NOT NULL, `Condition` CHAR(255), `KeyPath` CHAR(72) PRIMARY KEY `Component`)",
    "CREATE TABLE `Feature` (`Feature` CHAR(38) NOT NULL, `Feature_Parent` CHAR(38), `Title` CHAR(64) LOCALIZABLE, `Description` CHAR(255) LOCALIZABLE, `Display` SHORT, `Level` SHORT NOT NULL, `Directory_` CHAR(72), `Attributes` SHORT NOT NULL PRIMARY KEY `Feature`)",
    "CREATE TABLE `FeatureComponents` (`Feature_` CHAR(38) NOT NULL, `Component_` CHAR(72) NOT NULL PRIMARY KEY `Feature_`, `Component_`)",
    "CREATE TABLE `File` (`File` CHAR(72) NOT NULL, `Component_` CHAR(72) NOT NULL, `FileName` CHAR(255) NOT NULL LOCALIZABLE, `FileSize` LONG NOT NULL, `Version` CHAR(72), `Language` CHAR(20), `Attributes` SHORT, `Sequence` SHORT NOT NULL PRIMARY KEY `File`)",
    "CREATE TABLE `Media` (`DiskId` SHORT NOT NULL, `LastSequence` SHORT NOT NULL, `DiskPrompt` CHAR(64) LOCALIZABLE, `Cabinet` CHAR(255), `VolumeLabel` CHAR(32), `Source` CHAR(72) PRIMARY KEY `DiskId`)",
    "CREATE TABLE `Registry` (`Registry` CHAR(72) NOT NULL, `Root` SHORT NOT NULL, `Key` CHAR(255) NOT NULL LOCALIZABLE, `Name` CHAR(255) LOCALIZABLE, `Value` LONGCHAR LOCALIZABLE, `Component_` CHAR(72) NOT NULL PRIMARY KEY `Registry`)",
    "CREATE TABLE `Shortcut` (`Shortcut` CHAR(72) NOT NULL, `Directory_` CHAR(72) NOT NULL, `Name` CHAR(128) NOT NULL LOCALIZABLE, `Component_` CHAR(72) NOT NULL, `Target` CHAR(72) NOT NULL, `Arguments` CHAR(255), `Description` CHAR(255) LOCALIZABLE, `Hotkey` SHORT, `Icon_` CHAR(72), `IconIndex` SHORT, `ShowCmd` SHORT, `WkDir` CHAR(72) PRIMARY KEY `Shortcut`)",
    "CREATE TABLE `CreateFolder` (`Directory_` CHAR(72) NOT NULL, `Component_` CHAR(72) NOT NULL PRIMARY KEY `Directory_`, `Component_`)",
    "CREATE TABLE `RemoveFile` (`FileKey` CHAR(72) NOT NULL, `Component_` CHAR(72) NOT NULL, `FileName` CHAR(255) LOCALIZABLE, `DirProperty` CHAR(72) NOT NULL, `InstallMode` SHORT NOT NULL PRIMARY KEY `FileKey`)",
    "CREATE TABLE `CustomAction` (`Action` CHAR(72) NOT NULL, `Type` SHORT NOT NULL, `Source` CHAR(72), `Target` CHAR(255) PRIMARY KEY `Action`)",
    "CREATE TABLE `Binary` (`Name` CHAR(72) NOT NULL, `Data` OBJECT NOT NULL PRIMARY KEY `Name`)",
    "CREATE TABLE `InstallExecuteSequence` (`Action` CHAR(72) NOT NULL, `Condition` CHAR(255), `Sequence` SHORT PRIMARY KEY `Action`)",
};
static const char *const rows[] = {
    "INSERT INTO `Property` (`Property`, `Value`) VALUES ('ProductCode', '" PRODUCT "')",
    "INSERT INTO `Property` (`Property`, `Value`) VALUES ('ProductName', 'Ciuki MSI Fixture')",
    "INSERT INTO `Property` (`Property`, `Value`) VALUES ('ProductVersion', '1.0.0')",
    "INSERT INTO `Property` (`Property`, `Value`) VALUES ('ProductLanguage', '1033')",
    "INSERT INTO `Property` (`Property`, `Value`) VALUES ('Manufacturer', 'CiukiOS')",
    "INSERT INTO `Property` (`Property`, `Value`) VALUES ('UpgradeCode', '{C10C1000-0029-4000-8000-000000000003}')",
    "INSERT INTO `Property` (`Property`, `Value`) VALUES ('ALLUSERS', '1')",
    "INSERT INTO `Directory` (`Directory`, `DefaultDir`) VALUES ('TARGETDIR', 'SourceDir')",
    "INSERT INTO `Directory` (`Directory`, `Directory_Parent`, `DefaultDir`) VALUES ('ProgramFilesFolder', 'TARGETDIR', '.')",
    "INSERT INTO `Directory` (`Directory`, `Directory_Parent`, `DefaultDir`) VALUES ('INSTALLDIR', 'ProgramFilesFolder', 'CIUKIMSI|Ciuki MSI Fixture:.')",
    "INSERT INTO `Directory` (`Directory`, `Directory_Parent`, `DefaultDir`) VALUES ('ProgramMenuFolder', 'TARGETDIR', '.')",
    "INSERT INTO `Directory` (`Directory`, `Directory_Parent`, `DefaultDir`) VALUES ('ShortcutDir', 'ProgramMenuFolder', 'CIUKIMSI|Ciuki MSI Fixture')",
    "INSERT INTO `Component` (`Component`, `ComponentId`, `Directory_`, `Attributes`, `KeyPath`) VALUES ('Payload', '{C10C1000-0029-4000-8000-000000000004}', 'INSTALLDIR', 0, 'PayloadFile')",
    "INSERT INTO `Feature` (`Feature`, `Title`, `Display`, `Level`, `Directory_`, `Attributes`) VALUES ('Main', 'Ciuki MSI Fixture', 1, 1, 'INSTALLDIR', 0)",
    "INSERT INTO `FeatureComponents` (`Feature_`, `Component_`) VALUES ('Main', 'Payload')",
    /* payload.txt from the embedded cabinet; the tools uncompressed (8192). */
    "INSERT INTO `File` (`File`, `Component_`, `FileName`, `FileSize`, `Attributes`, `Sequence`) VALUES ('PayloadFile', 'Payload', 'PAYLOAD.TXT|payload.txt', 35, 0, 1)",
    "INSERT INTO `File` (`File`, `Component_`, `FileName`, `FileSize`, `Attributes`, `Sequence`) VALUES ('MarkFile', 'Payload', 'msimark.exe', 1, 8192, 2)",
    "INSERT INTO `File` (`File`, `Component_`, `FileName`, `FileSize`, `Attributes`, `Sequence`) VALUES ('CaFile', 'Payload', 'msica.dll', 1, 8192, 3)",
    "INSERT INTO `Media` (`DiskId`, `LastSequence`, `Cabinet`) VALUES (1, 3, '#payload.cab')",
    "INSERT INTO `Registry` (`Registry`, `Root`, `Key`, `Name`, `Value`, `Component_`) VALUES ('Type51', 2, 'Software\\Ciuki Fixtures\\MSI', 'Type51', '[FIXTURE_VALUE]', 'Payload')",
    "INSERT INTO `Shortcut` (`Shortcut`, `Directory_`, `Name`, `Component_`, `Target`, `Description`, `ShowCmd`, `WkDir`) VALUES ('Launch', 'ShortcutDir', 'CIUKIMSI|Ciuki MSI Fixture', 'Payload', '[#PayloadFile]', 'Ciuki MSI Fixture', 1, 'INSTALLDIR')",
    "INSERT INTO `Shortcut` (`Shortcut`, `Directory_`, `Name`, `Component_`, `Target`, `Description`, `ShowCmd`, `WkDir`) VALUES ('Advertised', 'ShortcutDir', 'CIUKIADV|Ciuki MSI Advertised', 'Payload', 'Main', 'Ciuki MSI Advertised', 1, 'INSTALLDIR')",
    "INSERT INTO `CreateFolder` (`Directory_`, `Component_`) VALUES ('ShortcutDir', 'Payload')",
    "INSERT INTO `RemoveFile` (`FileKey`, `Component_`, `DirProperty`, `InstallMode`) VALUES ('ShortcutFolder', 'Payload', 'ShortcutDir', 2)",
    /* Types 51 (property), 2 (Binary EXE), 50 (property EXE), deferred 18
     * (installed EXE) and 34 (directory EXE); dll_rows adds 1 and 17. */
    "INSERT INTO `CustomAction` (`Action`, `Type`, `Source`, `Target`) VALUES ('SetFixture', 51, 'FIXTURE_VALUE', 'set-by-type-51')",
    "INSERT INTO `CustomAction` (`Action`, `Type`, `Source`, `Target`) VALUES ('MarkBinary', 2, 'MarkExe', 'C:\\MSIMARK\\type2.txt binary')",
    "INSERT INTO `CustomAction` (`Action`, `Type`, `Source`, `Target`) VALUES ('MarkRemove', 2, 'MarkExe', 'C:\\MSIMARK\\remove.txt removed')",
    "INSERT INTO `CustomAction` (`Action`, `Type`, `Source`, `Target`) VALUES ('SetMarkExe', 51, 'MARKEXE', '[SourceDir]msimark.exe')",
    "INSERT INTO `CustomAction` (`Action`, `Type`, `Source`, `Target`) VALUES ('MarkProperty', 50, 'MARKEXE', 'C:\\MSIMARK\\type50.txt property')",
    "INSERT INTO `CustomAction` (`Action`, `Type`, `Source`, `Target`) VALUES ('MarkInstalledExe', 1042, 'MarkFile', 'C:\\MSIMARK\\type18.txt file')",
    "INSERT INTO `CustomAction` (`Action`, `Type`, `Source`, `Target`) VALUES ('MarkDirectory', 1058, 'INSTALLDIR', '\"[INSTALLDIR]msimark.exe\" C:\\MSIMARK\\type34.txt directory')",
    "INSERT INTO `InstallExecuteSequence` (`Action`, `Sequence`) VALUES ('CostInitialize', 800)",
    "INSERT INTO `InstallExecuteSequence` (`Action`, `Condition`, `Sequence`) VALUES ('ResolveSource', 'NOT Installed', 850)",
    "INSERT INTO `InstallExecuteSequence` (`Action`, `Sequence`) VALUES ('FileCost', 900)",
    "INSERT INTO `InstallExecuteSequence` (`Action`, `Sequence`) VALUES ('SetFixture', 950)",
    "INSERT INTO `InstallExecuteSequence` (`Action`, `Sequence`) VALUES ('CostFinalize', 1000)",
    "INSERT INTO `InstallExecuteSequence` (`Action`, `Condition`, `Sequence`) VALUES ('MarkBinary', 'NOT Installed', 1020)",
    "INSERT INTO `InstallExecuteSequence` (`Action`, `Sequence`) VALUES ('SetMarkExe', 1025)",
    "INSERT INTO `InstallExecuteSequence` (`Action`, `Condition`, `Sequence`) VALUES ('MarkProperty', 'NOT Installed', 1030)",
    "INSERT INTO `InstallExecuteSequence` (`Action`, `Condition`, `Sequence`) VALUES ('MarkRemove', 'REMOVE~=\"ALL\"', 1040)",
    "INSERT INTO `InstallExecuteSequence` (`Action`, `Sequence`) VALUES ('InstallValidate', 1400)",
    "INSERT INTO `InstallExecuteSequence` (`Action`, `Sequence`) VALUES ('InstallInitialize', 1500)",
    "INSERT INTO `InstallExecuteSequence` (`Action`, `Sequence`) VALUES ('ProcessComponents', 1600)",
    "INSERT INTO `InstallExecuteSequence` (`Action`, `Sequence`) VALUES ('UnpublishFeatures', 1800)",
    "INSERT INTO `InstallExecuteSequence` (`Action`, `Sequence`) VALUES ('RemoveRegistryValues', 2600)",
    "INSERT INTO `InstallExecuteSequence` (`Action`, `Sequence`) VALUES ('RemoveShortcuts', 3200)",
    "INSERT INTO `InstallExecuteSequence` (`Action`, `Sequence`) VALUES ('RemoveFiles', 3500)",
    "INSERT INTO `InstallExecuteSequence` (`Action`, `Sequence`) VALUES ('RemoveFolders', 3600)",
    "INSERT INTO `InstallExecuteSequence` (`Action`, `Sequence`) VALUES ('CreateFolders', 3700)",
    "INSERT INTO `InstallExecuteSequence` (`Action`, `Sequence`) VALUES ('InstallFiles', 4000)",
    "INSERT INTO `InstallExecuteSequence` (`Action`, `Condition`, `Sequence`) VALUES ('MarkInstalledExe', 'NOT Installed', 4100)",
    "INSERT INTO `InstallExecuteSequence` (`Action`, `Condition`, `Sequence`) VALUES ('MarkDirectory', 'NOT Installed', 4110)",
    "INSERT INTO `InstallExecuteSequence` (`Action`, `Sequence`) VALUES ('CreateShortcuts', 4500)",
    "INSERT INTO `InstallExecuteSequence` (`Action`, `Sequence`) VALUES ('WriteRegistryValues', 5000)",
    "INSERT INTO `InstallExecuteSequence` (`Action`, `Sequence`) VALUES ('RegisterUser', 6000)",
    "INSERT INTO `InstallExecuteSequence` (`Action`, `Sequence`) VALUES ('RegisterProduct', 6100)",
    "INSERT INTO `InstallExecuteSequence` (`Action`, `Sequence`) VALUES ('PublishFeatures', 6300)",
    "INSERT INTO `InstallExecuteSequence` (`Action`, `Sequence`) VALUES ('PublishProduct', 6400)",
    "INSERT INTO `InstallExecuteSequence` (`Action`, `Sequence`) VALUES ('InstallFinalize', 6600)",
};
/* The DLL custom actions (types 1 and 17), authored with "author dll". */
static const char *const dll_rows[] = {
    "INSERT INTO `Registry` (`Registry`, `Root`, `Key`, `Name`, `Value`, `Component_`) VALUES ('DllCa', 2, 'Software\\Ciuki Fixtures\\MSI', 'DllCA', '[CIUKI_DLL_CA]', 'Payload')",
    "INSERT INTO `CustomAction` (`Action`, `Type`, `Source`, `Target`) VALUES ('DllAction', 1, 'CaDll', 'CiukiAction')",
    "INSERT INTO `CustomAction` (`Action`, `Type`, `Source`, `Target`) VALUES ('SetDllData', 51, 'MarkDll', 'C:\\MSIMARK\\type17.txt')",
    "INSERT INTO `CustomAction` (`Action`, `Type`, `Source`, `Target`) VALUES ('MarkDll', 1041, 'CaFile', 'CiukiMark')",
    "INSERT INTO `InstallExecuteSequence` (`Action`, `Condition`, `Sequence`) VALUES ('DllAction', 'NOT Installed', 1010)",
    "INSERT INTO `InstallExecuteSequence` (`Action`, `Condition`, `Sequence`) VALUES ('SetDllData', 'NOT Installed', 4115)",
    "INSERT INTO `InstallExecuteSequence` (`Action`, `Condition`, `Sequence`) VALUES ('MarkDll', 'NOT Installed', 4120)",
};
static unsigned sql(MSIHANDLE db, const char *query, MSIHANDLE record)
{
    MSIHANDLE view = 0; unsigned e = MsiDatabaseOpenViewA(db, query, &view);
    if (!e) e = MsiViewExecute(view, record);
    if (view) { MsiViewClose(view); MsiCloseHandle(view); }
    return e;
}
static unsigned object(MSIHANDLE db, const char *query, const char *name, const char *path)
{
    MSIHANDLE r = MsiCreateRecord(2); unsigned e = MsiRecordSetStringA(r, 1, name);
    if (!e) e = MsiRecordSetStreamA(r, 2, path);
    if (!e) e = sql(db, query, r);
    MsiCloseHandle(r);
    return e;
}
static void author(int dll)
{
    MSIHANDLE db = 0, si = 0; unsigned e = MsiOpenDatabaseA(SRC "FIXTURE.MSI", (const char *)3 /* CREATE */, &db);
    check("create-database", !e, "MsiOpenDatabase", e);
    if (e) return;
    unsigned bad = 0, first = 0;
    for (unsigned i = 0; i < sizeof(schema) / sizeof(*schema); i++)
        if ((e = sql(db, schema[i], 0)) && !bad++) first = i * 1000 + e;
    check("create-tables", !bad, "CREATE TABLE", first);
    bad = 0;
    for (unsigned i = 0; i < sizeof(rows) / sizeof(*rows); i++)
        if ((e = sql(db, rows[i], 0)) && !bad++) first = i * 1000 + e;
    for (unsigned i = 0; dll && i < sizeof(dll_rows) / sizeof(*dll_rows); i++)
        if ((e = sql(db, dll_rows[i], 0)) && !bad++) first = 100000 + i * 1000 + e;
    check("insert-rows", !bad, "INSERT", first);
    e = object(db, "INSERT INTO `Binary` (`Name`, `Data`) VALUES (?, ?)", "CaDll", SRC "msica.dll");
    if (!e) e = object(db, "INSERT INTO `Binary` (`Name`, `Data`) VALUES (?, ?)", "MarkExe", SRC "msimark.exe");
    check("binary-table", !e, "Binary", e);
    e = object(db, "INSERT INTO `_Streams` (`Name`, `Data`) VALUES (?, ?)", "payload.cab", SRC "payload.cab");
    check("embedded-cabinet", !e, "_Streams", e);
    e = MsiGetSummaryInformationA(db, 0, 20, &si);
    if (!e) e = MsiSummaryInfoSetPropertyA(si, 1, 2, 1252, 0, 0);            /* PID_CODEPAGE VT_I2 */
    if (!e) e = MsiSummaryInfoSetPropertyA(si, 2, 30, 0, 0, "Installation Database");
    if (!e) e = MsiSummaryInfoSetPropertyA(si, 3, 30, 0, 0, "Ciuki MSI Fixture");
    if (!e) e = MsiSummaryInfoSetPropertyA(si, 4, 30, 0, 0, "CiukiOS");
    if (!e) e = MsiSummaryInfoSetPropertyA(si, 7, 30, 0, 0, "Intel;1033");   /* PID_TEMPLATE */
    if (!e) e = MsiSummaryInfoSetPropertyA(si, 9, 30, 0, 0, PACKAGE);        /* PID_REVNUMBER */
    if (!e) e = MsiSummaryInfoSetPropertyA(si, 14, 3, 200, 0, 0);            /* PID_PAGECOUNT: schema 200 */
    if (!e) e = MsiSummaryInfoSetPropertyA(si, 15, 3, 2, 0, 0);              /* PID_WORDCOUNT: compressed */
    if (!e) e = MsiSummaryInfoPersist(si);
    if (si) MsiCloseHandle(si);
    check("summary-information", !e, "SummaryInformation", e);
    e = MsiDatabaseCommit(db);
    check("commit", !e, "MsiDatabaseCommit", e);
    MsiCloseHandle(db);
}

/* --- install / remove ------------------------------------------------- */
static void installed(int dll)
{
    char value[256]; DWORD type = 0;
    check("product-state", MsiQueryProductStateA(PRODUCT) == 5, "INSTALLSTATE", (unsigned)MsiQueryProductStateA(PRODUCT));
    check("cabinet-file", file_is(TARGET "payload.txt", "CiukiOS self-authored MSI fixture\r\n"), TARGET "payload.txt", 0);
    check("source-files", exists(TARGET "msimark.exe") && exists(TARGET "msica.dll"), "uncompressed source files", 0);
    long e = query("Software\\Ciuki Fixtures\\MSI", "Type51", value, sizeof(value), &type);
    check("type51-registry", !e && type == 1 && same(value, "set-by-type-51"), "Type51", (unsigned)e);
    if (dll) {
        e = query("Software\\Ciuki Fixtures\\MSI", "DllCA", value, sizeof(value), &type);
        check("type1-dll-action", !e && type == 1 && same(value, "dll-ran:set-by-type-51"), "DllCA", (unsigned)e);
        check("type17-installed-dll", file_is(MARK "type17.txt", "deferred-dll"), "type17", 0);
    }
    check("type2-binary-exe", file_is(MARK "type2.txt", "binary"), "type2", 0);
    check("type50-property-exe", file_is(MARK "type50.txt", "property"), "type50", 0);
    check("type18-installed-exe", file_is(MARK "type18.txt", "file"), "type18", 0);
    check("type34-directory-exe", file_is(MARK "type34.txt", "directory"), "type34", 0);
    check("no-uninstall-action", !exists(MARK "remove.txt"), "remove.txt", 0);
    e = query(UNINSTALL, "DisplayName", value, sizeof(value), &type);
    check("arp-displayname", !e && same(value, "Ciuki MSI Fixture"), "DisplayName", (unsigned)e);
    e = query(UNINSTALL, "WindowsInstaller", value, sizeof(value), &type);
    check("arp-windowsinstaller", !e && type == 4 && *(DWORD *)value == 1, "WindowsInstaller", (unsigned)e);
    e = query(UNINSTALL, "UninstallString", value, sizeof(value), &type);
    /* Windows Installer's own entry: maintenance (/I) unless ARPNOMODIFY
     * (Wine 10.0 action.c ACTION_RegisterProduct, as Windows writes it). */
    check("arp-uninstallstring", !e && same(value, "MsiExec.exe /I" PRODUCT), e ? "UninstallString" : value, (unsigned)e);
}
static void removed(void)
{
    char value[256]; DWORD type = 0;
    check("product-absent", MsiQueryProductStateA(PRODUCT) == -1, "INSTALLSTATE", (unsigned)MsiQueryProductStateA(PRODUCT));
    check("files-removed", !exists(TARGET "payload.txt") && !exists(TARGET "msimark.exe") && !exists(TARGET "msica.dll"),
          TARGET, 0);
    check("folder-removed", !exists("C:\\Program Files\\Ciuki MSI Fixture"), "INSTALLDIR", 0);
    check("registry-removed", query("Software\\Ciuki Fixtures\\MSI", "Type51", value, sizeof(value), &type) != 0,
          "Type51", 0);
    check("arp-removed", query(UNINSTALL, "DisplayName", value, sizeof(value), &type) != 0, "Uninstall key", 0);
    check("uninstall-action", file_is(MARK "remove.txt", "removed"), "remove.txt", 0);
}

static void do_install(int dll)
{
    CreateDirectoryA("C:\\MSIMARK", 0);
    unsigned code = run("C:\\WINDOWS\\SYSTEM\\msiexec.exe /i " SRC "FIXTURE.MSI /qn /l*v C:\\MSITEST\\install.log");
    check("msiexec-install", code == 0, "exit", code);
    installed(dll);
}
static void do_remove(void)
{
    /* Add/Remove Programs removes a Windows Installer entry
     * (WindowsInstaller=1) with "MsiExec.exe /X<entry key>", the
     * ProductCode (apps/desktop/win32_registry.c), here quiet as an
     * administrator's scripted removal (/qn). */
    char value[256], command[320]; DWORD type = 0; unsigned k = 0;
    long e = query(UNINSTALL, "WindowsInstaller", value, sizeof(value), &type);
    check("arp-command", !e && type == 4 && *(DWORD *)value == 1, "WindowsInstaller", (unsigned)e);
    static const char removal[] = "MsiExec.exe /X" PRODUCT;
    const char *parts[] = {"C:\\WINDOWS\\SYSTEM\\", removal, " /qn /l*v C:\\MSITEST\\remove.log"};
    for (unsigned j = 0; j < 3; j++) for (const char *q = parts[j]; *q && k + 1 < sizeof(command); q++) command[k++] = *q;
    command[k] = 0;
    unsigned code = run(command);
    check("msiexec-remove", code == 0, "exit", code);
    removed();
}
/* "all": the files the CD carries next to this program (SRC\...) into SRC. */
static void stage(void)
{
    static const char *const names[][2] = {{"MSIMARK.EXE", "msimark.exe"}, {"MSICA.DLL", "msica.dll"}, {"PAYLOAD.CAB", "payload.cab"}};
    char from[260], to[64]; DWORD n = GetModuleFileNameA(0, from, 200), last = 0;
    for (DWORD i = 0; i < n; i++) if (from[i] == '\\') last = i;
    int ok = n && n < 200;
    CreateDirectoryA("C:\\MSITEST", 0);
    CreateDirectoryA("C:\\MSITEST\\SRC", 0);
    for (unsigned f = 0; ok && f < 3; f++) {
        unsigned k = last + 1;
        for (const char *p = "SRC\\"; *p; p++) from[k++] = *p;
        for (const char *p = names[f][0]; *p; p++) from[k++] = *p;
        from[k] = 0;
        unsigned t = 0;
        for (const char *p = SRC; *p; p++) to[t++] = *p;
        for (const char *p = names[f][1]; *p; p++) to[t++] = *p;
        to[t] = 0;
        /* A file copied from a CD keeps its read-only attribute: the staged copy is ordinary. */
        ok = CopyFileA(from, to, 0) != 0 && SetFileAttributesA(to, 0x80 /* FILE_ATTRIBUTE_NORMAL */) != 0;
    }
    check("stage-source", ok, "CopyFile", ok ? 0 : GetLastError());
}

void W entry(void)
{
    /* "msidrive.exe STEP [dll]" */
    const char *p = GetCommandLineA();
    if (*p == '"') { p++; while (*p && *p != '"') p++; if (*p) p++; }
    else while (*p && *p != ' ') p++;
    while (*p == ' ') p++;
    char step[16]; unsigned n = 0;
    while (*p && *p != ' ' && n + 1 < sizeof(step)) step[n++] = *p++;
    step[n] = 0;
    while (*p == ' ') p++;
    int dll = same(p, "dll");
    int all = same(step, "all");
    if (all) { CreateDirectoryA("C:\\MSITEST", 0); }
    const char *name = all ? "C:\\MSITEST\\all.txt" : same(step, "author") ? "C:\\MSITEST\\author.txt" :
        same(step, "install") ? "C:\\MSITEST\\install.txt" : "C:\\MSITEST\\remove.txt";
    report = CreateFileA(name, 0x40000000u, 0, 0, 2, 0, 0);
    if (report == INVALID) ExitProcess(2);
    if (all) { stage(); author(dll); do_install(dll); do_remove(); }
    else if (same(step, "author")) author(dll);
    else if (same(step, "install")) do_install(dll);
    else if (same(step, "remove")) do_remove();
    else check("step", 0, step, 0);
    out("DONE "); number(failures); out("\r\n");
    CloseHandle(report);
    ExitProcess(failures ? 1 : 0);
}
