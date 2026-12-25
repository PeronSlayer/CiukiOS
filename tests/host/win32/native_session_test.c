/* fx-layout L5: the Win32 directory and environment APIs of a native-layout
 * session, production code end to end: services/start.c builds the process
 * environment from the kernel launch's native block, kernel32 environment.c,
 * paths.c, files.c and wide.c answer GetEnvironmentVariable,
 * ExpandEnvironmentStrings, GetWindowsDirectory, GetSystemDirectory and
 * GetTempPath from it. Only the loader and code-page boundaries are fakes.
 * Return values and buffer rules: Microsoft Learn GetWindowsDirectoryA,
 * GetSystemDirectoryA, GetTempPathA, ExpandEnvironmentStringsA.
 * fx-instexit round 2 (lead decision 1, 2026-11-27): TMP, TEMP and
 * GetTempPath of a native-layout logon session are Windows 98's
 * C:\WINDOWS\TEMP (Resource Kit chapters 5 and 7).
 * SPDX-License-Identifier: GPL-2.0-only */
#include <w32/kernel32.h>
#include <w32/ldr.h>
#include <w32/shims.h>
#include <w32/store.h>
#include <ciuki/w32_core.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); abort(); } } while (0)
static unsigned checks;
_Thread_local struct w32_teb *w32_model_teb;
static struct w32_teb teb;
static struct w32_peb peb;
static RTL_CRITICAL_SECTION peb_lock;
static DWORD last_error;
DWORD W32API GetLastError(void) { return last_error; }
void W32API SetLastError(DWORD e) { last_error = e; }
void *k32_alloc(DWORD n) { return calloc(1, n ? n : 1); }
void k32_free(void *p, DWORD n) { (void)n; free(p); }
NTSTATUS W32API RtlEnterCriticalSection(RTL_CRITICAL_SECTION *s) { (void)s; return 0; }
NTSTATUS W32API RtlLeaveCriticalSection(RTL_CRITICAL_SECTION *s) { (void)s; return 0; }
int w32_copy_string(char *out, uint32_t cap, const char *s)
{ uint32_t n = (uint32_t)strlen(s); if (!cap || n >= cap) { if (cap) out[0] = 0; return 0; } memcpy(out, s, n + 1); return 1; }
int W32API WideCharToMultiByte(DWORD cp, DWORD f, const WCHAR *s, int n, char *o, int cap, const char *d, BOOL *u)
{
    (void)cp; (void)f; (void)d; if (u) *u = 0;
    int len = 0; if (n < 0) { while (s[len]) len++; len++; } else len = n;
    if (!cap) return len;
    if (cap < len) { last_error = 122; return 0; }
    for (int i = 0; i < len; i++) o[i] = (char)s[i];
    return len;
}
int W32API MultiByteToWideChar(DWORD cp, DWORD f, const char *s, int n, WCHAR *o, int cap)
{
    (void)cp; (void)f;
    int len = n < 0 ? (int)strlen(s) + 1 : n;
    if (!cap) return len;
    if (cap < len) { last_error = 122; return 0; }
    for (int i = 0; i < len; i++) o[i] = (uint8_t)s[i];
    return len;
}
/* ------------------------------------------------- start.c loader stubs */
static void *blocks[64];
static void *meta_alloc(void *o, uint32_t n)
{ (void)o; for (unsigned i = 0; i < 64; i++) if (!blocks[i]) return blocks[i] = calloc(1, n ? n : 1); return NULL; }
static void meta_free(void *o, void *p, uint32_t n)
{ (void)o; (void)n; for (unsigned i = 0; i < 64; i++) if (p && blocks[i] == p) { free(p); blocks[i] = 0; } }
static void meta_release_all(void) { for (unsigned i = 0; i < 64; i++) { free(blocks[i]); blocks[i] = 0; } }
NTSTATUS w32_ciuki_start(struct w32_loader *, struct w32_peb *, const char *, const char *, const char *,
                         const char *, struct w32_module **);
static const struct w32_services services = {.alloc = meta_alloc, .free = meta_free};
const struct w32_services w32_ciuki_services = {.alloc = meta_alloc, .free = meta_free};
void w32_ldr_init(struct w32_loader *l, const struct w32_services *s, struct w32_peb *p)
{ memset(l, 0, sizeof(*l)); l->services = s; (void)p; }
void w32_ldr_bind(struct w32_loader *l) { (void)l; }
int w32_builtin_validate(const struct w32_builtin *b, ULONG n, struct w32_error *e) { (void)b; (void)n; (void)e; return 1; }
WCHAR w32_acp_character(uint8_t c) { return c; }
int w32_utf8_path(const char *s, WCHAR *out, ULONG cap)
{ ULONG i = 0; for (; s[i] && i + 1 < cap; i++) out[i] = (uint8_t)s[i]; out[i] = 0; return !s[i]; }
int w32_utf16_path(const WCHAR *s, ULONG n, char *out, ULONG cap)
{ ULONG i = 0; for (; i < n && i + 1 < cap; i++) out[i] = (char)s[i]; out[i] = 0; return i == n; }
int w32_shim_start(struct w32_loader *l, const char *exe) { (void)l; (void)exe; return 1; }
int w32_ldr_thread_attach(struct w32_loader *l, struct w32_teb *t) { (void)l; (void)t; return 1; }
int w32_ldr_load(struct w32_loader *l, const char *n, ULONG f, struct w32_module **m) { (void)l; (void)n; (void)f; *m = 0; return 1; }
NTSTATUS w32_ldr_start_process(struct w32_loader *l, const char *e, struct w32_module **m) { (void)l; (void)e; *m = 0; return 0; }

DWORD W32API GetWindowsDirectoryW(WCHAR *, DWORD);
DWORD W32API GetSystemDirectoryW(WCHAR *, DWORD);
DWORD W32API GetSystemDirectoryA(char *, DWORD);
DWORD W32API GetWindowsDirectoryA(char *, DWORD);
DWORD W32API GetTempPathW(DWORD, WCHAR *);
DWORD W32API ExpandEnvironmentStringsA(const char *, char *, DWORD);
DWORD W32API ExpandEnvironmentStringsW(const WCHAR *, WCHAR *, DWORD);
/* fx-inst-shellreboot: the file-system view GetTempPath checks (Windows 98 uses a
 * TMP/TEMP directory only when it exists). dirs.c is linked without files.c. */
static const char *existing[8];
static void directories_exist(const char *a, const char *b)
{ existing[0] = a; existing[1] = b; existing[2] = 0; }
DWORD W32API GetFileAttributesA(const char *name)
{
    for (unsigned i = 0; existing[i]; i++) if (!strcasecmp(existing[i], name)) return 0x10;
    last_error = 2; return 0xffffffffu;
}
DWORD W32API GetDriveTypeA(const char *root) { return !strcasecmp(root, "C:\\") ? 3 : 1; }
DWORD W32API GetCurrentDirectoryA(DWORD n, char *out)
{ static const char cwd[] = "C:\\WORK"; if (n <= sizeof(cwd) - 1) return sizeof(cwd); memcpy(out, cwd, sizeof(cwd)); return sizeof(cwd) - 1; }
DWORD W32API GetFullPathNameA(const char *name, DWORD n, char *out, char **file)
{
    (void)file; const char *full = !strcasecmp(name, "C:") ? "C:\\WORK" : name;
    DWORD len = (DWORD)strlen(full); if (n <= len) return len + 1; memcpy(out, full, len + 1); return len;
}
static void session(const char *native)
{
    static struct w32_loader l;
    struct w32_module *main;
    meta_release_all();
    memset(&peb, 0, sizeof(peb));
    w32_ldr_init(&l, &services, &peb);
    CHECK(!w32_ciuki_start(&l, &peb, "C:\\X.EXE", "x", "C:\\", native, &main));
    peb.FastPebLock = &peb_lock;
    teb.ProcessEnvironmentBlock = &peb;
    w32_model_teb = &teb;
}
static int wide_is(const WCHAR *w, const char *s)
{ size_t i = 0; for (; s[i]; i++) if (w[i] != (uint8_t)s[i]) return 0; return !w[i]; }
static void expands(const char *text, const char *expected)
{
    char a[400]; WCHAR w[400], in[400];
    DWORD need = (DWORD)strlen(expected) + 1;
    CHECK(ExpandEnvironmentStringsA(text, a, sizeof(a)) == need && !strcmp(a, expected));
    CHECK(ExpandEnvironmentStringsA(text, 0, 0) == need);
    /* Too small: the required size is returned (Microsoft Learn). */
    CHECK(ExpandEnvironmentStringsA(text, a, need - 1) == need);
    size_t n = strlen(text); for (size_t i = 0; i <= n; i++) in[i] = (uint8_t)text[i];
    CHECK(ExpandEnvironmentStringsW(in, w, 400) == need && wide_is(w, expected));
    CHECK(ExpandEnvironmentStringsW(in, w, need - 1) == need);
}
static void directories(void)
{
    char a[64]; WCHAR w[64];
    /* The value is the length without the terminator; a short buffer gets
     * the required size including it; no trailing backslash. */
    CHECK(GetWindowsDirectoryA(a, sizeof(a)) == 10 && !strcmp(a, "C:\\WINDOWS"));
    CHECK(GetWindowsDirectoryA(a, 10) == 11 && GetWindowsDirectoryA(a, 0) == 11 && GetWindowsDirectoryA(a, 11) == 10);
    CHECK(GetWindowsDirectoryW(w, 64) == 10 && wide_is(w, "C:\\WINDOWS") && GetWindowsDirectoryW(w, 10) == 11);
    CHECK(GetSystemDirectoryA(a, sizeof(a)) == 17 && !strcmp(a, "C:\\WINDOWS\\SYSTEM"));
    CHECK(GetSystemDirectoryA(a, 17) == 18 && GetSystemDirectoryA(a, 18) == 17);
    CHECK(GetSystemDirectoryW(w, 64) == 17 && wide_is(w, "C:\\WINDOWS\\SYSTEM") && GetSystemDirectoryW(w, 5) == 18);
}
/* fx-followups8 (fx-oopcom finding 2): the child's start-up code takes the console bits kernel32's CreateProcess
 * put in the v3 startup record's flags out of STARTUPINFO and into ConsoleFlags. */
static void console_creation(uint32_t startup_flags, uint32_t window_flags, uint32_t console_flags)
{
    static struct w32_loader l;
    struct w32_module *main;
    static struct ciuki_w32_parameters_v3 boot;
    meta_release_all();
    memset(&peb, 0, sizeof(peb));
    memset(&boot, 0, sizeof(boot));
    boot.inherited.core.version = 3;
    boot.inherited.core.size = sizeof(boot);
    boot.inherited.desktop_endpoint = boot.inherited.w32srv_endpoint = 1;
    boot.startup.flags = startup_flags;
    peb.ProcessParameters = (struct w32_process_parameters *)(void *)&boot;
    w32_ldr_init(&l, &services, &peb);
    CHECK(!w32_ciuki_start(&l, &peb, "C:\\X.EXE", "x", "C:\\", "\0\0", &main));
    CHECK(peb.ProcessParameters->WindowFlags == window_flags);
    CHECK(peb.ProcessParameters->ConsoleFlags == console_flags);
}
int main(void)
{
    char a[400]; WCHAR w[400];
    /* 1. The kernel launch of a native session (spawn.c credential_environment). */
    session("USER=CiukiUser\0HOME=/CiukiOS/Users/CiukiUser/Documents\0USERPROFILE=/CiukiOS/Users/CiukiUser\0"
            "CIUKI_PROFILE=/CiukiOS/Users/CiukiUser\0TEMP=/CiukiOS/Users/CiukiUser/AppData/Local/Temp\0"
            "TMP=/CiukiOS/Users/CiukiUser/AppData/Local/Temp\0TMPDIR=/CiukiOS/Users/CiukiUser/AppData/Local/Temp\0"
            "PATH=/CiukiOS/System/Commands:/CiukiOS/System/Applications:/Programs\0"
            "APPDATA=/CiukiOS/Users/CiukiUser/AppData/Roaming\0LOCALAPPDATA=/CiukiOS/Users/CiukiUser/AppData/Local\0"
            "ALLUSERSPROFILE=/CiukiOS/Shared\0HOMEDRIVE=C:\0HOMEPATH=/CiukiOS/Users/CiukiUser\0"
            "windir=C:\\WINDOWS\0SystemRoot=C:\\WINDOWS\0winbootdir=C:\\WINDOWS\0"
            "COMSPEC=C:\\WINDOWS\\COMMAND\\COMMAND.COM\0\0");
    for (int pass = 0; pass < 2; pass++) {
        expands("%USERPROFILE%", "C:\\CiukiOS\\Users\\CiukiUser");
        expands("%windir%", "C:\\WINDOWS");
        expands("%WINDIR%\\SYSTEM", "C:\\WINDOWS\\SYSTEM");
        expands("%SystemRoot%", "C:\\WINDOWS");
        expands("%ProgramFiles%", "C:\\Program Files");
        expands("%CommonProgramFiles%\\System", "C:\\Program Files\\Common Files\\System");
        expands("%APPDATA%", "C:\\CiukiOS\\Users\\CiukiUser\\AppData\\Roaming");
        expands("%LOCALAPPDATA%", "C:\\CiukiOS\\Users\\CiukiUser\\AppData\\Local");
        expands("%ALLUSERSPROFILE%\\Desktop", "C:\\CiukiOS\\Shared\\Desktop");
        /* fx-instexit round 2: TMP and TEMP are the Windows 98 value (Resource
         * Kit chapter 5, "tmp=c:\windows\temp temp=c:\windows\temp"); the
         * kernel's session view shows the user's private Temp at that name. */
        expands("%TEMP%", "C:\\WINDOWS\\TEMP");
        expands("%TMP%", "C:\\WINDOWS\\TEMP");
        expands("%tmp%\\~SETUP.TMP", "C:\\WINDOWS\\TEMP\\~SETUP.TMP");
        expands("%HOMEDRIVE%%HOMEPATH%", "C:\\CiukiOS\\Users\\CiukiUser");
        expands("%COMSPEC% /C", "C:\\WINDOWS\\COMMAND\\COMMAND.COM /C");
        expands("%NoSuchName%", "%NoSuchName%");
        directories();
        /* GetTempPath: Windows 98's C:\WINDOWS\TEMP\ (16 characters, as
         * shellaudit.exe expects of Windows 98 SE) with a trailing backslash;
         * the length excludes the terminator, a short buffer gets length+1.
         * Only that name exists here: the answer never depends on the long
         * spelling of the private Temp. */
        static const char temp[] = "C:\\WINDOWS\\TEMP\\";
        directories_exist("C:\\WINDOWS\\TEMP", 0);
        CHECK(GetTempPathA(sizeof(a), a) == 16 && sizeof(temp) - 1 == 16 && !strcmp(a, temp));
        CHECK(GetTempPathA(sizeof(temp) - 1, a) == sizeof(temp) && GetTempPathA(0, 0) == sizeof(temp));
        CHECK(GetTempPathW(400, w) == sizeof(temp) - 1 && wide_is(w, temp) && GetTempPathW(4, w) == sizeof(temp));
        CHECK(GetEnvironmentVariableA("winbootdir", a, sizeof(a)) == 10 && !strcmp(a, "C:\\WINDOWS"));
        /* 2. The same session reached with USERPROFILE only (a Win32 parent
         *    that built a short block): identical answers. */
        if (!pass) session("USERPROFILE=C:\\CiukiOS\\Users\\CiukiUser\0\0");
    }
    /* 2b. fx-instexit round 2: which values become C:\WINDOWS\TEMP. The
     *     native spelling of this session's private Temp does, whatever
     *     the case of the key or of the path, with or without a final
     *     slash, for TMP and TEMP each on its own. */
    session("USERPROFILE=/CiukiOS/Users/CiukiUser\0tmp=/ciukios/users/CIUKIUSER/appdata/local/temp/\0"
            "Temp=/CiukiOS/Users/CiukiUser/AppData/Local/Temp\0TMPDIR=/CiukiOS/Users/CiukiUser/AppData/Local/Temp\0\0");
    expands("%TMP%|%TEMP%", "C:\\WINDOWS\\TEMP|C:\\WINDOWS\\TEMP");
    CHECK(GetEnvironmentVariableA("tmp", a, sizeof(a)) == 15 && !strcmp(a, "C:\\WINDOWS\\TEMP"));
    /*     TMPDIR is the native programs' name, not a Windows one: it keeps
     *     the DOS spelling of the private Temp, as before. */
    expands("%TMPDIR%", "C:\\CiukiOS\\Users\\CiukiUser\\AppData\\Local\\Temp");
    directories_exist("C:\\WINDOWS\\TEMP", "C:\\CiukiOS\\Users\\CiukiUser\\AppData\\Local\\Temp");
    CHECK(GetTempPathA(sizeof(a), a) == 16 && !strcmp(a, "C:\\WINDOWS\\TEMP\\"));
    /*     Any other inherited value wins and is DOS-spelled as before: a
     *     directory of the user's choice, a folder below the private Temp,
     *     another account's Temp (this session's view does not show it). */
    session("USERPROFILE=/CiukiOS/Users/CiukiUser\0TMP=/Data/Scratch\0"
            "TEMP=/CiukiOS/Users/CiukiUser/AppData/Local/Temp/Setup\0\0");
    expands("%TMP%|%TEMP%", "C:\\Data\\Scratch|C:\\CiukiOS\\Users\\CiukiUser\\AppData\\Local\\Temp\\Setup");
    directories_exist("C:\\Data\\Scratch", 0);
    CHECK(GetTempPathA(sizeof(a), a) == 16 && !strcmp(a, "C:\\Data\\Scratch\\"));
    session("USERPROFILE=/CiukiOS/Users/CiukiUser\0TMP=/CiukiOS/Users/Other/AppData/Local/Temp\0"
            "TEMP=/CiukiOS/Users/CiukiUserX/AppData/Local/Temp\0\0");
    expands("%TMP%|%TEMP%", "C:\\CiukiOS\\Users\\Other\\AppData\\Local\\Temp|"
                            "C:\\CiukiOS\\Users\\CiukiUserX\\AppData\\Local\\Temp");
    /*     A Win32 parent's own block is never rewritten (CreateProcess hands
     *     lpEnvironment to the child as it is): its long spelling of the
     *     same folder stays, and one absent name still gets the default. */
    session("USERPROFILE=C:\\CiukiOS\\Users\\CiukiUser\0TEMP=C:\\CiukiOS\\Users\\CiukiUser\\AppData\\Local\\Temp\0\0");
    expands("%TEMP%|%TMP%", "C:\\CiukiOS\\Users\\CiukiUser\\AppData\\Local\\Temp|C:\\WINDOWS\\TEMP");
    directories_exist("C:\\WINDOWS\\TEMP", "C:\\CiukiOS\\Users\\CiukiUser\\AppData\\Local\\Temp");
    CHECK(GetTempPathA(sizeof(a), a) == 16 && !strcmp(a, "C:\\WINDOWS\\TEMP\\"));   /* TMP first */
    /* 3. Layout 0: nothing is added, the names stay unexpanded as before,
     *    the directory APIs and the profile Temp are unchanged (that layout
     *    has no session view of C:\WINDOWS\TEMP: the private spelling stays,
     *    also for a TMP/TEMP the kernel launch supplies). */
    session("USERPROFILE=/Windows/Profiles/u00000003\0\0");
    expands("%USERPROFILE%", "C:\\Windows\\Profiles\\u00000003");
    expands("%windir%;%ProgramFiles%;%APPDATA%;%ALLUSERSPROFILE%", "%windir%;%ProgramFiles%;%APPDATA%;%ALLUSERSPROFILE%");
    expands("%TEMP%", "C:\\Windows\\Profiles\\u00000003\\Local Settings\\Temp");
    directories();
    directories_exist("C:\\Windows\\Profiles\\u00000003\\Local Settings\\Temp", 0);
    CHECK(GetTempPathA(sizeof(a), a) == 50 && !strcmp(a, "C:\\Windows\\Profiles\\u00000003\\Local Settings\\Temp\\"));
    session("USERPROFILE=/Windows/Profiles/u00000003\0TEMP=/Windows/Profiles/u00000003/Local Settings/Temp\0"
            "TMP=/Windows/Profiles/u00000003/Local Settings/Temp\0\0");
    expands("%TMP%|%TEMP%", "C:\\Windows\\Profiles\\u00000003\\Local Settings\\Temp|"
                            "C:\\Windows\\Profiles\\u00000003\\Local Settings\\Temp");
    CHECK(GetTempPathA(sizeof(a), a) == 50);
    /* 4. fx-inst-shellreboot, Windows 95/98 GetTempPath (Platform SDK Remarks):
     *    TMP when it names an existing directory, else TEMP, else the current
     *    directory; never USERPROFILE or the Windows directory (those are
     *    Windows NT/2000 steps). A missing variable is the default Windows 98
     *    environment's tmp=temp=c:\windows\temp (Resource Kit chapter 5). */
    session("PATH=C:\\TOOLS\0\0");
    expands("%windir%;%TEMP%", "%windir%;C:\\WINDOWS\\TEMP");
    directories();
    directories_exist("C:\\WINDOWS\\TEMP", 0);
    CHECK(GetTempPathA(sizeof(a), a) == 16 && !strcmp(a, "C:\\WINDOWS\\TEMP\\"));
    directories_exist(0, 0);   /* the default directory is absent: the current directory */
    CHECK(GetTempPathA(sizeof(a), a) == 8 && !strcmp(a, "C:\\WORK\\"));
    CHECK(GetTempPathA(8, a) == 9 && GetTempPathA(0, 0) == 9);
    session("USERPROFILE=C:\\Users\\X\0\0");   /* start.c derives TEMP/TMP from it: no NT fallback is needed */
    directories_exist(0, 0);                  /* the derived Temp is absent (a fresh profile): current directory */
    CHECK(GetTempPathA(sizeof(a), a) == 8 && !strcmp(a, "C:\\WORK\\"));
    session("TMP=C:\\GONE\0TEMP=C:\\REAL\0\0");   /* TMP absent on disk: TEMP is used */
    directories_exist("C:\\REAL", 0);
    CHECK(GetTempPathA(sizeof(a), a) == 8 && !strcmp(a, "C:\\REAL\\"));
    session("TMP=C:\\REAL\\\0TEMP=C:\\OTHER\0\0");   /* TMP wins; its trailing backslash is not doubled */
    directories_exist("C:\\REAL", "C:\\OTHER");
    CHECK(GetTempPathA(sizeof(a), a) == 8 && !strcmp(a, "C:\\REAL\\"));
    session("TMP=C:\\\0\0");                          /* a drive root */
    CHECK(GetTempPathA(sizeof(a), a) == 3 && !strcmp(a, "C:\\"));
    CHECK(GetTempPathW(400, w) == 3 && wide_is(w, "C:\\"));
    session("TMP=C:\0\0");                            /* a bare drive: that drive's current directory */
    CHECK(GetTempPathA(sizeof(a), a) == 8 && !strcmp(a, "C:\\WORK\\"));
    session("TMP=D:\\\0TEMP=C:\\REAL\0\0");           /* an absent drive is not a directory */
    CHECK(GetTempPathA(sizeof(a), a) == 8 && !strcmp(a, "C:\\REAL\\"));
    console_creation(0, 0, 0);
    console_creation(0x1 | 0x100, 0x1 | 0x100, 0);                                   /* ordinary STARTUPINFO flags stay */
    console_creation(W32_STARTF_NO_CONSOLE, 0, W32_CONSOLE_FLAG_NO_CONSOLE);          /* DETACHED_PROCESS */
    console_creation(W32_STARTF_NO_WINDOW | 0x1, 0x1, W32_CONSOLE_FLAG_NO_WINDOW);   /* CREATE_NO_WINDOW */
    console_creation(W32_STARTF_CONSOLE_PRIVATE, 0, W32_CONSOLE_FLAG_NO_CONSOLE);     /* both: DETACHED wins */
    meta_release_all();
    printf("fx-followups8 console creation bits: STARTUPINFO flags stripped, ConsoleFlags carries no-console and no-window\n");
    printf("fx-layout L5 native session Win32 environment: checks=%u PASS\n", checks);
    return 0;
}
