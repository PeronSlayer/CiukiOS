/* sec-user-05 H11: production Win32 startup environment (services/start.c),
 * and shell folders (shell/folders.c)
 * in the host model. Only the file system, registry and loader boundaries
 * are fakes; a Standard user's view denies every write below the shared
 * C:\WINDOWS\TEMP (kernel path policy: /Windows is administrator-writable).
 * SPDX-License-Identifier: GPL-2.0-only */
#include <w32/ldr.h>
#include <w32/shims.h>
#include <w32/shell.h>
#include <w32/console.h>
#include <w32/store.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); abort(); } } while (0)
static unsigned checks;
_Thread_local struct w32_teb *w32_model_teb;
static struct w32_teb teb;
static struct w32_peb peb;
static struct w32_process_parameters parameters;
static DWORD last_error;
DWORD W32API GetLastError(void) { return last_error; }
void W32API SetLastError(DWORD e) { last_error = e; }
void *k32_alloc(DWORD n) { return malloc(n ? n : 1); }
int w32_copy_string(char *out, uint32_t cap, const char *s) /* ntdll strings.c */
{ uint32_t n = (uint32_t)strlen(s); if (!cap || n >= cap) { if (cap) out[0] = 0; return 0; } memcpy(out, s, n + 1); return 1; }
void k32_free(void *p, DWORD n) { (void)n; free(p); }

/* ------------------------------------------------- start.c loader stubs */
static void *meta_blocks[64];
static void *meta_alloc(void *o, uint32_t n)
{
    (void)o;
    for (unsigned i = 0; i < 64; i++) if (!meta_blocks[i]) return meta_blocks[i] = calloc(1, n ? n : 1);
    return NULL;
}
static void meta_free(void *o, void *p, uint32_t n)
{
    (void)o; (void)n;
    for (unsigned i = 0; i < 64; i++) if (p && meta_blocks[i] == p) { free(p); meta_blocks[i] = 0; }
}
static void meta_release_all(void) { for (unsigned i = 0; i < 64; i++) { free(meta_blocks[i]); meta_blocks[i] = 0; } }
NTSTATUS w32_ciuki_start(struct w32_loader *, struct w32_peb *, const char *, const char *, const char *,
                         const char *, struct w32_module **);
HRESULT W32API SHGetFolderPathW(HANDLE, int, HANDLE, DWORD, WCHAR *);
BOOL W32API SHGetSpecialFolderPathW(HANDLE, WCHAR *, int, BOOL);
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
/* Runs the production startup on a native environment; returns the
 * resulting Win32 block as one ASCII string with '|' between entries. */
static void startup(const char *native, size_t bytes, char out[1024])
{
    struct w32_loader l;
    struct w32_module *main;
    memset(&peb, 0, sizeof(peb));
    w32_ldr_init(&l, &services, &peb);
    CHECK(!w32_ciuki_start(&l, &peb, "C:\\X.EXE", "x", "C:\\", native, &main));
    (void)bytes;
    const WCHAR *e = peb.ProcessParameters->Environment;
    size_t at = 0;
    for (size_t i = 0; e[i] || e[i + 1]; i++) out[at++] = e[i] ? (char)e[i] : '|';
    out[at] = 0;
    peb.ProcessParameters = NULL;
    meta_release_all();
}

/* ----------------------------------------------- fake file system (C:) */
static char dirs[64][200], files[64][200];
static unsigned ndirs, nfiles;
static int standard_user; /* deny writes below the shared machine TEMP */
static int denied(const char *p) { return standard_user && !strncasecmp(p, "C:\\WINDOWS\\TEMP", 15); }
static int find(char list[][200], unsigned n, const char *p)
{ for (unsigned i = 0; i < n; i++) if (!strcasecmp(list[i], p)) return (int)i; return -1; }
DWORD W32API GetFileAttributesA(const char *p)
{
    if (!strcmp(p, "C:") || find(dirs, ndirs, p) >= 0) return 16;
    if (find(files, nfiles, p) >= 0) return 32;
    last_error = 2; return ~0u;
}
BOOL W32API CreateDirectoryA(const char *p, SECURITY_ATTRIBUTES *sa)
{
    (void)sa;
    if (find(dirs, ndirs, p) >= 0 || find(files, nfiles, p) >= 0) { last_error = 183; return 0; }
    if (denied(p)) { last_error = 5; return 0; }
    char parent[200]; snprintf(parent, sizeof(parent), "%s", p);
    char *slash = strrchr(parent, '\\'); if (slash) *slash = 0;
    if (strcmp(parent, "C:") && find(dirs, ndirs, parent) < 0) { last_error = 3; return 0; }
    CHECK(ndirs < 64); snprintf(dirs[ndirs++], 200, "%s", p); return 1;
}
static unsigned handles;
HANDLE W32API CreateFileA(const char *p, DWORD access, DWORD share, SECURITY_ATTRIBUTES *sa, DWORD create, DWORD flags, HANDLE t)
{
    (void)access; (void)share; (void)sa; (void)flags; (void)t;
    int exists = find(files, nfiles, p) >= 0;
    if (create == 1 && exists) { last_error = 80; return K32_INVALID; }
    if (create == 3 && !exists) { last_error = 2; return K32_INVALID; }
    if (!exists) {
        if (denied(p)) { last_error = 5; return K32_INVALID; }
        char parent[200]; snprintf(parent, sizeof(parent), "%s", p);
        char *slash = strrchr(parent, '\\'); if (slash) *slash = 0;
        if (find(dirs, ndirs, parent) < 0) { last_error = 3; return K32_INVALID; }
        CHECK(nfiles < 64); snprintf(files[nfiles++], 200, "%s", p);
    }
    handles++; return (HANDLE)(uintptr_t)(0x100 + nfiles);
}
BOOL W32API CloseHandle(HANDLE h) { CHECK(h && h != K32_INVALID); CHECK(handles); handles--; return 1; }
/* The document-redirection merge uses wide filesystem boundaries. This
 * fixture has no documents.target contents; ordinary profile lookup applies. */
BOOL W32API CreateDirectoryW(const WCHAR *w, SECURITY_ATTRIBUTES *sa)
{ char p[260]; CHECK(shell_ansi(w,p,sizeof(p))); return CreateDirectoryA(p,sa); }
DWORD W32API GetFileAttributesW(const WCHAR *w)
{ char p[260]; CHECK(shell_ansi(w,p,sizeof(p))); return GetFileAttributesA(p); }
HANDLE W32API CreateFileW(const WCHAR *w, DWORD a, DWORD share, SECURITY_ATTRIBUTES *sa, DWORD c, DWORD f, HANDLE t)
{ char p[260]; CHECK(shell_ansi(w,p,sizeof(p))); return CreateFileA(p,a,share,sa,c,f,t); }
BOOL W32API ReadFile(HANDLE h, void *d, DWORD n, DWORD *done, OVERLAPPED *o)
{ (void)h; (void)d; (void)n; (void)o; if(done) *done=0; return 1; }
BOOL W32API WriteFile(HANDLE h, const void *d, DWORD n, DWORD *done, OVERLAPPED *o) { (void)h; (void)d; (void)o; if (done) *done = n; return 1; }
int W32API WideCharToMultiByte(DWORD cp, DWORD f, const WCHAR *s, int n, char *o, int cap, const char *d, BOOL *u)
{ (void)cp; (void)f; (void)d; (void)u; int i = 0; for (; (n < 0 || i < n) && i < cap; i++) { o[i] = (char)s[i]; if (n < 0 && !s[i]) return i + 1; } return i; }
int W32API MultiByteToWideChar(DWORD cp, DWORD f, const char *s, int n, WCHAR *o, int cap)
{ (void)cp; (void)f; int i = 0; for (; (n < 0 || i < n) && i < cap; i++) { o[i] = (uint8_t)s[i]; if (n < 0 && !s[i]) return i + 1; } return i; }
/* GetTempPath answers the existing TMP or TEMP directory (kernel32/dirs.c,
 * Windows 98 rule); the value under test comes from start.c above. */
static char temp_value[200];
DWORD W32API GetTempPathA(DWORD n, char *out)
{
    size_t len = strlen(temp_value);
    if (n <= len) return (DWORD)len + 1;
    memcpy(out, temp_value, len + 1); return (DWORD)len;
}
DWORD W32API GetTempFileNameA(const char *path, const char *prefix, DWORD unique, char *out)
{
    (void)unique;
    for (unsigned i = 1; i < 100; i++) {
        snprintf(out, 260, "%s%.3s%04X.TMP", path, prefix, i);
        HANDLE h = CreateFileA(out, 0x40000000u, 0, 0, 1, 128, 0);
        if (h != K32_INVALID) { CloseHandle(h); return i; }
        if (last_error != 80) return 0;
    }
    return 0;
}
BOOL W32API AllocConsole(void);
BOOL W32API FreeConsole(void);

/* --------------------------------------------- shell folder boundaries */
static char environment_profile[200];
DWORD W32API GetEnvironmentVariableA(const char *name, char *out, DWORD cap)
{
    if (strcmp(name, "USERPROFILE") || !environment_profile[0]) { last_error = 203; return 0; }
    size_t n = strlen(environment_profile);
    if (cap <= n) return (DWORD)n + 1;
    memcpy(out, environment_profile, n + 1); return (DWORD)n;
}
static const char *hkcu_local_appdata; /* HKCU Shell Folders "Local AppData", or NULL */
static const char *hkcu_internet_name, *hkcu_internet_path;
static const char *hklm_common;
static LONG registry_query_error;
static int registry_embedded_nul;
LONG W32API RegOpenKeyExA(DWORD key, const char *path, DWORD o, DWORD a, DWORD *out)
{ (void)o; (void)a; CHECK((key == 0x80000001u || key==0x80000002u) && strstr(path, "Shell Folders")); *out = key==0x80000002u?8:7; return 0; }
LONG W32API RegQueryValueExA(DWORD key, const char *name, void *r, DWORD *type, void *data, DWORD *n)
{
    (void)r; CHECK(key == 7 || key==8);
    if(registry_query_error)return registry_query_error;
    const char *value = key==8?hklm_common:!strcmp(name, "Local AppData") ? hkcu_local_appdata :
        hkcu_internet_name && !strcmp(name, hkcu_internet_name) ? hkcu_internet_path : NULL;
    if (!value) return 2;
    size_t len = strlen(value) + 1; if (*n < len+(registry_embedded_nul?2:0)) return 234;
    memcpy(data, value, len);
    if(registry_embedded_nul){((char *)data)[len++]='x';((char *)data)[len++]=0;}
    *n = (DWORD)len; *type = 1; return 0;
}
LONG W32API RegCloseKey(DWORD key) { CHECK(key == 7 || key==8); return 0; }
HANDLE W32API GetProcessHeap(void) { return (HANDLE)1; }
void *W32API HeapAlloc(HANDLE h, DWORD f, DWORD n) { (void)h; (void)f; return calloc(1, n); }
BOOL W32API HeapFree(HANDLE h, DWORD f, void *p) { (void)h; (void)f; free(p); return 1; }
static int missing_task_allocator;
static void *W32API task_allocate(DWORD n) { return malloc(n); }
static void W32API task_free(void *p) { free(p); }
/* pidl.c asks for the reused shell32 only for identifiers it does not own. */
HANDLE W32API GetModuleHandleA(const char *name) { if(!strcmp(name,"shell32.dll"))return NULL; CHECK(!strcmp(name,"ole32.dll")); return (HANDLE)1; }
HRESULT W32API SHGetSpecialFolderLocation(HANDLE, int, void **);
BOOL W32API SHGetPathFromIDListA(const void *, char *);
BOOL W32API SHGetPathFromIDListW(const void *, WCHAR *);
HANDLE W32API LoadLibraryA(const char *name) { CHECK(!strcmp(name,"ole32.dll")); return (HANDLE)1; }
void *W32API GetProcAddress(HANDLE module,const char *name)
{
    CHECK(module==(HANDLE)1);
    if(missing_task_allocator)return NULL;
    return !strcmp(name,"CoTaskMemAlloc")?(void *)task_allocate:!strcmp(name,"CoTaskMemFree")?(void *)task_free:NULL;
}
static int admin_member, membership_calls;
BOOL W32API CheckTokenMembership(HANDLE token, const void *sid, BOOL *member)
{
    static const uint8_t administrators[16] = {1,2,0,0,0,0,0,5, 32,0,0,0, 0x20,2,0,0};
    membership_calls++;
    CHECK(!token && !memcmp(sid, administrators, 16));
    *member = admin_member; return 1;
}
BOOL W32API IsUserAnAdmin(void);

/* fx-bc-ax8: a native launch's CIUKI_STD_HANDLES becomes the standard
 * handles (STARTF_USESTDHANDLES) and never reaches the Win32 environment. */
static void native_std_case(const char *native, unsigned mask)
{
    struct w32_loader l; struct w32_module *main;
    memset(&peb, 0, sizeof(peb)); w32_ldr_init(&l, &services, &peb);
    w32_native_std_mask = 99;
    CHECK(!w32_ciuki_start(&l, &peb, "C:\\X.EXE", "x", "C:\\", native, &main));
    struct w32_process_parameters *p = peb.ProcessParameters;
    CHECK(w32_native_std_mask == mask && w32_native_std_handles(native) == mask);
    CHECK(!!(p->WindowFlags & 0x100) == !!mask);
    void *expect[3];
    for (unsigned fd = 0; fd < 3; fd++) expect[fd] = mask & (1u << fd) ? (void *)(uintptr_t)W32_NATIVE_STD_HANDLE(fd) : NULL;
    CHECK(p->StandardInput == expect[0] && p->StandardOutput == expect[1] && p->StandardError == expect[2]);
    const WCHAR *e = p->Environment; char block[512]; size_t at = 0;
    for (size_t i = 0; (e[i] || e[i + 1]) && at + 1 < sizeof(block); i++) block[at++] = e[i] ? (char)e[i] : '|';
    block[at] = 0;
    CHECK(!strstr(block, "CIUKI_STD_HANDLES") && strstr(block, "PATH=C:\\TOOLS"));
    peb.ProcessParameters = NULL; meta_release_all();
}

int main(void)
{
    teb.ProcessEnvironmentBlock = &peb;
    w32_model_teb = &teb;
    char block[1024];
    /* 1. Profile-less process (SYSTEM tools, interim bootstrap): IO.SYS defaults. */
    native_std_case("CIUKI_STD_HANDLES=7\0PATH=C:\\TOOLS\0\0", 7);
    native_std_case("PATH=C:\\TOOLS\0CIUKI_STD_HANDLES=2\0\0", 2);
    native_std_case("CIUKI_STD_HANDLES=9\0PATH=C:\\TOOLS\0\0", 0);
    native_std_case("CIUKI_STD_HANDLES=17\0PATH=C:\\TOOLS\0\0", 0);
    native_std_case("PATH=C:\\TOOLS\0\0", 0);
    startup("PATH=C:\\TOOLS\0\0", 0, block);
    CHECK(!strcmp(block, "PATH=C:\\TOOLS|TMP=C:\\WINDOWS\\TEMP|TEMP=C:\\WINDOWS\\TEMP"));
    /* 2. A LOGON-launched session: the kernel's native profile values are
     *    DOS-spelled; no shared machine TEMP appears. */
    static const char session[] =
        "USERPROFILE=/Windows/Profiles/u00000003\0TEMP=/Windows/Profiles/u00000003/Local Settings/Temp\0"
        "TMP=/Windows/Profiles/u00000003/Local Settings/Temp\0HOME=/Windows/Profiles/u00000003/Documents\0\0";
    startup(session, sizeof(session), block);
    CHECK(!strcmp(block, "USERPROFILE=C:\\Windows\\Profiles\\u00000003|"
                         "TEMP=C:\\Windows\\Profiles\\u00000003\\Local Settings\\Temp|"
                         "TMP=C:\\Windows\\Profiles\\u00000003\\Local Settings\\Temp|"
                         "HOME=/Windows/Profiles/u00000003/Documents"));
    CHECK(!strstr(block, "WINDOWS\\TEMP"));
    /* 3. A profile with absent TMP/TEMP gets the profile's own temporary folder,
     *    migrated uid 1007 keeping its retained u00000003 spelling. */
    startup("USERPROFILE=/Windows/Profiles/u00000003\0\0", 0, block);
    CHECK(!strcmp(block, "USERPROFILE=C:\\Windows\\Profiles\\u00000003|"
                         "TMP=C:\\Windows\\Profiles\\u00000003\\Local Settings\\Temp|"
                         "TEMP=C:\\Windows\\Profiles\\u00000003\\Local Settings\\Temp"));
    /* 4. A Win32 parent's DOS-spelled values pass unchanged; an inherited TEMP wins. */
    startup("USERPROFILE=C:\\Windows\\Profiles\\u00000003\0TEMP=C:\\Windows\\Profiles\\u00000003\\X\0\0", 0, block);
    CHECK(!strcmp(block, "USERPROFILE=C:\\Windows\\Profiles\\u00000003|TEMP=C:\\Windows\\Profiles\\u00000003\\X|"
                         "TMP=C:\\Windows\\Profiles\\u00000003\\Local Settings\\Temp"));
    /* fx-layout L5: a native-layout session with only USERPROFILE gets every
     * Windows-facing name of the contract table. fx-instexit round 2 (lead
     * decision 1, 2026-11-27): its TMP and TEMP are Windows 98's
     * C:\WINDOWS\TEMP (Resource Kit chapter 5), the name at which the kernel's
     * session view shows the user's private Temp. */
    startup("USERPROFILE=/CiukiOS/Users/CiukiUser\0\0",0,block);
    CHECK(!strcmp(block,"USERPROFILE=C:\\CiukiOS\\Users\\CiukiUser|TMP=C:\\WINDOWS\\TEMP|TEMP=C:\\WINDOWS\\TEMP|"
        "windir=C:\\WINDOWS|SystemRoot=C:\\WINDOWS|winbootdir=C:\\WINDOWS|COMSPEC=C:\\WINDOWS\\COMMAND\\COMMAND.COM|"
        "ProgramFiles=C:\\Program Files|CommonProgramFiles=C:\\Program Files\\Common Files|HOMEDRIVE=C:|"
        "HOMEPATH=\\CiukiOS\\Users\\CiukiUser|APPDATA=C:\\CiukiOS\\Users\\CiukiUser\\AppData\\Roaming|"
        "LOCALAPPDATA=C:\\CiukiOS\\Users\\CiukiUser\\AppData\\Local|ALLUSERSPROFILE=C:\\CiukiOS\\Shared"));
    /* The kernel launch's own values (spawn.c credential_environment) and a
     * Win32 parent's block win; nothing is emitted twice. The launch's
     * TEMP/TMP name the private Temp: Win32 reads them as C:\WINDOWS\TEMP. */
    startup("USERPROFILE=/CiukiOS/Users/CiukiUser\0TEMP=/CiukiOS/Users/CiukiUser/AppData/Local/Temp\0"
            "TMP=/CiukiOS/Users/CiukiUser/AppData/Local/Temp\0APPDATA=/CiukiOS/Users/CiukiUser/AppData/Roaming\0"
            "LOCALAPPDATA=/CiukiOS/Users/CiukiUser/AppData/Local\0ALLUSERSPROFILE=/CiukiOS/Shared\0HOMEDRIVE=C:\0"
            "HOMEPATH=/CiukiOS/Users/CiukiUser\0windir=C:\\WINDOWS\0SystemRoot=C:\\WINDOWS\0winbootdir=C:\\WINDOWS\0"
            "COMSPEC=C:\\WINDOWS\\COMMAND\\COMMAND.COM\0\0",0,block);
    CHECK(!strcmp(block,"USERPROFILE=C:\\CiukiOS\\Users\\CiukiUser|TEMP=C:\\WINDOWS\\TEMP|"
        "TMP=C:\\WINDOWS\\TEMP|APPDATA=C:\\CiukiOS\\Users\\CiukiUser\\AppData\\Roaming|"
        "LOCALAPPDATA=C:\\CiukiOS\\Users\\CiukiUser\\AppData\\Local|ALLUSERSPROFILE=C:\\CiukiOS\\Shared|HOMEDRIVE=C:|"
        "HOMEPATH=\\CiukiOS\\Users\\CiukiUser|windir=C:\\WINDOWS|SystemRoot=C:\\WINDOWS|winbootdir=C:\\WINDOWS|"
        "COMSPEC=C:\\WINDOWS\\COMMAND\\COMMAND.COM|ProgramFiles=C:\\Program Files|CommonProgramFiles=C:\\Program Files\\Common Files"));
    startup("USERPROFILE=C:\\CiukiOS\\Users\\CiukiUser\0WINDIR=D:\\W\0programfiles=D:\\P\0\0",0,block);
    CHECK(strstr(block,"WINDIR=D:\\W|") && !strstr(block,"windir=") && strstr(block,"programfiles=D:\\P|") &&
          !strstr(block,"|ProgramFiles=") && strstr(block,"SystemRoot=C:\\WINDOWS|") &&
          strstr(block,"APPDATA=C:\\CiukiOS\\Users\\CiukiUser\\AppData\\Roaming|"));
    /* A name that only resembles a native root is a layout-0 block. */
    startup("USERPROFILE=/CiukiOS/Users/a/b\0\0",0,block);
    CHECK(!strstr(block,"windir=") && !strstr(block,"ProgramFiles="));
    startup("USERPROFILE=/CiukiOS/Users/CiukiUser\0HOME=/CiukiOS/Users/CiukiUser/Documents\0"
            "APPDATA=/CiukiOS/Users/CiukiUser/AppData/Roaming\0LOCALAPPDATA=/CiukiOS/Users/CiukiUser/AppData/Local\0"
            "ALLUSERSPROFILE=/CiukiOS/Shared\0HOMEPATH=/CiukiOS/Users/CiukiUser\0\0",0,block);
    CHECK(strstr(block,"HOME=C:\\CiukiOS\\Users\\CiukiUser\\Documents"));
    CHECK(strstr(block,"APPDATA=C:\\CiukiOS\\Users\\CiukiUser\\AppData\\Roaming"));
    CHECK(strstr(block,"ALLUSERSPROFILE=C:\\CiukiOS\\Shared"));
    CHECK(strstr(block,"HOMEPATH=\\CiukiOS\\Users\\CiukiUser"));
    puts("H11 Win32 startup environment: profile-less defaults, DOS-spelled profile USERPROFILE/TEMP/TMP, derived private Temp, inherited values PASS");

    /* Console backing for a Standard user with the shared TEMP denied. */
    peb.ProcessParameters = &parameters;
    standard_user = 1;
    snprintf(dirs[ndirs++], 200, "C:\\Windows");
    snprintf(dirs[ndirs++], 200, "C:\\Windows\\Profiles");
    snprintf(dirs[ndirs++], 200, "C:\\Windows\\Profiles\\u00000003");
    snprintf(dirs[ndirs++], 200, "C:\\WINDOWS\\TEMP");
    /* fx-w32console replaces the temporary log with a session-local memory
     * console. Its production client/service isolation and lifetime oracle
     * is test_identity_facades.test_win32_session_console_isolation. */

    /* Shell folders of a profile session. */
    char path[260]; WCHAR wide[260];
    snprintf(environment_profile, sizeof(environment_profile), "C:\\Windows\\Profiles\\u00000003");
    CHECK(SHGetSpecialFolderPathA(0, path, 40, 0) && !strcmp(path, "C:\\Windows\\Profiles\\u00000003"));
    CHECK(SHGetSpecialFolderPathA(0, path, 28, 0) &&
          !strcmp(path, "C:\\Windows\\Profiles\\u00000003\\Local Settings\\Application Data"));
    CHECK(!SHGetFolderPathA(0, 28 | 0x8000, 0, 0, path) && find(dirs, ndirs, path) >= 0);
    CHECK(!SHGetFolderPathW(0, 40, 0, 0, wide) && wide[0] == 'C' && wide[2] == '\\');
    hkcu_local_appdata = "C:\\Windows\\Profiles\\u00000003\\Local Settings\\Application Data";
    CHECK(SHGetSpecialFolderPathA(0, path, 28, 0) && !strcmp(path, hkcu_local_appdata));
    hkcu_local_appdata = NULL;
    CHECK(SHGetSpecialFolderPathA(0, path, 35, 0) && !strcmp(path, "C:\\WINDOWS\\Application Data")); /* common: machine */
    /* XP shell folders: CSIDL_PROGRAMS/DESKTOPDIRECTORY/STARTUP/STARTMENU are the
     * user's, CSIDL_COMMON_* the All Users ones an administrator's installer writes. */
    static const struct { int id; const char *path; } xp[] = {
        {2, "C:\\Windows\\Profiles\\u00000003\\Start Menu\\Programs"}, {23, "C:\\WINDOWS\\Start Menu\\Programs"},
        {16, "C:\\Windows\\Profiles\\u00000003\\Documents\\Desktop"}, {25, "C:\\WINDOWS\\Desktop"},
        {7, "C:\\Windows\\Profiles\\u00000003\\Start Menu\\Programs\\StartUp"}, {24, "C:\\WINDOWS\\Start Menu\\Programs\\StartUp"},
        {11, "C:\\Windows\\Profiles\\u00000003\\Start Menu"}, {22, "C:\\WINDOWS\\Start Menu"}};
    for (unsigned i = 0; i < sizeof(xp) / sizeof(*xp); i++)
        CHECK(SHGetSpecialFolderPathA(0, path, xp[i].id, 0) && !strcmp(path, xp[i].path));
    /* WinINet's three cache containers use private Windows 98 locations.
     * Resolve and create through the production A/W facade and mkdir path. */
    static const struct { int id; const char *name, *suffix; } internet[] = {
        {32, "Cache", "Temporary Internet Files"}, {33, "Cookies", "Cookies"}, {34, "History", "History"}};
    for (unsigned i = 0; i < sizeof(internet) / sizeof(*internet); i++) {
        char expected[260];
        snprintf(expected, sizeof(expected), "%s\\%s", environment_profile, internet[i].suffix);
        unsigned before = ndirs;
        CHECK(SHGetSpecialFolderPathA(0, path, internet[i].id, 0) && !strcmp(path, expected) && ndirs == before);
        CHECK(SHGetSpecialFolderPathW(0, wide, internet[i].id, 1) && find(dirs, ndirs, expected) >= 0);
        for (unsigned b = 0; b <= strlen(expected); b++) CHECK(wide[b] == (uint8_t)expected[b]);
        hkcu_internet_name = internet[i].name;
        hkcu_internet_path = "C:\\Windows\\Profiles\\u00000003\\Redirected";
        CHECK(SHGetSpecialFolderPathA(0, path, internet[i].id, 1) && !strcmp(path, hkcu_internet_path));
        hkcu_internet_path = "invalid";
        CHECK(!SHGetSpecialFolderPathA(0, path, internet[i].id, 0) && last_error == 13);
        hkcu_internet_name = hkcu_internet_path = NULL;
    }
    hkcu_internet_name = "Cache"; hkcu_internet_path = "C:\\WINDOWS\\TEMP\\Internet";
    CHECK(!SHGetSpecialFolderPathA(0, path, 32, 1) && last_error == 5); /* no fallback after access denied */
    hkcu_internet_name = hkcu_internet_path = NULL;
    snprintf(environment_profile,sizeof(environment_profile),"C:\\CiukiOS\\Users\\CiukiUser");
    CHECK(SHGetSpecialFolderPathA(0,path,16,0) && !strcmp(path,"C:\\CiukiOS\\Users\\CiukiUser\\Desktop"));
    CHECK(SHGetSpecialFolderPathA(0,path,26,0) && !strcmp(path,"C:\\CiukiOS\\Users\\CiukiUser\\AppData\\Roaming"));
    CHECK(SHGetSpecialFolderPathA(0,path,28,0) && !strcmp(path,"C:\\CiukiOS\\Users\\CiukiUser\\AppData\\Local"));
    CHECK(SHGetSpecialFolderPathA(0,path,32,0) && !strcmp(path,"C:\\CiukiOS\\Users\\CiukiUser\\AppData\\Local\\Temporary Internet Files"));
    CHECK(SHGetSpecialFolderPathA(0,path,25,0) && !strcmp(path,"C:\\CiukiOS\\Shared\\Desktop"));
    CHECK(SHGetSpecialFolderPathA(0,path,23,0) && !strcmp(path,"C:\\CiukiOS\\Shared\\Start Menu\\Programs"));
    CHECK(SHGetSpecialFolderPathA(0,path,35,0) && !strcmp(path,"C:\\CiukiOS\\Shared\\AppData"));
    hklm_common="E:\\Shared redirects";
    CHECK(SHGetSpecialFolderPathA(0,path,25,0) && !strcmp(path,hklm_common));
    CHECK(!SHGetFolderPathA(0,25|0x4000,0,1,path) && !strcmp(path,"C:\\CiukiOS\\Shared\\Desktop"));
    hklm_common="C:\\WINDOWS\\Desktop";
    CHECK(SHGetSpecialFolderPathA(0,path,25,0) && !strcmp(path,"C:\\CiukiOS\\Shared\\Desktop"));
    hklm_common="invalid";CHECK(!SHGetSpecialFolderPathA(0,path,25,0) && last_error==13);hklm_common=NULL;
    hkcu_local_appdata="E:\\Redirected\\Local";
    registry_query_error=5;
    CHECK(SHGetFolderPathA(0,28|0x4000,0,0,path)==(HRESULT)0x80070005u && !path[0]);
    CHECK(!SHGetFolderPathA(0,28|0x4000,0,1,path));
    registry_query_error=234;
    CHECK(SHGetFolderPathA(0,28|0x4000,0,0,path)==(HRESULT)0x800700eau && !path[0]);
    registry_query_error=0;registry_embedded_nul=1;
    CHECK(SHGetFolderPathA(0,28|0x4000,0,0,path)==(HRESULT)0x8007000du && !path[0]);
    registry_embedded_nul=0;
    CHECK(SHGetFolderPathA(0,28,0,0,path)==1 && !path[0]);
    CHECK(!SHGetFolderPathA(0,28|0x4000,0,0,path) && !strcmp(path,hkcu_local_appdata));
    CHECK(!SHGetFolderPathA(0,28|0x4000,0,1,path) && !strcmp(path,"C:\\CiukiOS\\Users\\CiukiUser\\AppData\\Local"));
    hkcu_local_appdata=NULL;
    /* fx-installers: CSIDL_DESKTOP (0) answers the desktop directory (Wine shellpath.c CSIDL_Data[0]). */
    {char special[260];CHECK(SHGetSpecialFolderPathA(0,special,0,0));
     CHECK(!SHGetFolderPathA(0,0x4000,0,0,path) && !strcmp(path,special));}
    CHECK(SHGetFolderPathA(0,5,(HANDLE)42,0,path)==(HRESULT)0x80004001u && !path[0]);
    CHECK(SHGetFolderPathA(0,5,0,2,path)==(HRESULT)0x80070057u && !path[0]);
    admin_member=0;
    CHECK(SHGetFolderPathA(0,16,(HANDLE)(uintptr_t)~(uintptr_t)0,0,path)==(HRESULT)0x80070005u && !path[0]);
    admin_member=1;
    CHECK(!SHGetFolderPathA(0,16|0x4000,(HANDLE)(uintptr_t)~(uintptr_t)0,0,path) &&
          !strcmp(path,"C:\\CiukiOS\\System\\Profiles\\Default\\Desktop"));
    admin_member=0;
    CHECK(!SHGetSpecialFolderPathW(0,NULL,5,0));
    static const SHELL_GUID documents={0xfdd39ad0,0x238f,0x46af,{0xad,0xb4,0x6c,0x85,0x48,0x03,0x69,0xc7}};
    WCHAR *known=(WCHAR *)(uintptr_t)1;
    CHECK(SHGetKnownFolderPath(&documents,0,0,&known)==(HRESULT)0x80070002u && !known);
    CHECK(!SHGetKnownFolderPath(&documents,0x4000,0,&known) && known && known[0]=='C');free(known);
    missing_task_allocator=1;CHECK(SHGetKnownFolderPath(&documents,0x4000,0,&known)==(HRESULT)0x80004001u && !known);missing_task_allocator=0;
    SHELL_GUID unknown=documents;unknown.a++;
    CHECK(SHGetKnownFolderPath(&unknown,0,0,&known)==(HRESULT)0x80070057u && !known);
    CHECK(SHGetKnownFolderPath(&documents,1,0,&known)==(HRESULT)0x80004001u && !known);
    /* fx-layout L5: every CSIDL of the contract's folder table on a native
     * session. Personal and common folders are the DOS spelling of the
     * native folder; Windows, system, fonts and Program Files keep their
     * compatibility spellings (Microsoft Learn: CSIDL, SHGetFolderPathA). */
    {
        static const struct { int id; const char *path; } native[] = {
            {40,"C:\\CiukiOS\\Users\\CiukiUser"},{0,"C:\\CiukiOS\\Users\\CiukiUser\\Desktop"},
            {16,"C:\\CiukiOS\\Users\\CiukiUser\\Desktop"},{5,"C:\\CiukiOS\\Users\\CiukiUser\\Documents"},
            {39,"C:\\CiukiOS\\Users\\CiukiUser\\Pictures"},{13,"C:\\CiukiOS\\Users\\CiukiUser\\Music"},
            {14,"C:\\CiukiOS\\Users\\CiukiUser\\Videos"},{11,"C:\\CiukiOS\\Users\\CiukiUser\\Start Menu"},
            {2,"C:\\CiukiOS\\Users\\CiukiUser\\Start Menu\\Programs"},
            {7,"C:\\CiukiOS\\Users\\CiukiUser\\Start Menu\\Programs\\StartUp"},
            {26,"C:\\CiukiOS\\Users\\CiukiUser\\AppData\\Roaming"},{28,"C:\\CiukiOS\\Users\\CiukiUser\\AppData\\Local"},
            {32,"C:\\CiukiOS\\Users\\CiukiUser\\AppData\\Local\\Temporary Internet Files"},
            {33,"C:\\CiukiOS\\Users\\CiukiUser\\AppData\\Local\\Cookies"},
            {34,"C:\\CiukiOS\\Users\\CiukiUser\\AppData\\Local\\History"},
            {6,"C:\\CiukiOS\\Users\\CiukiUser\\Favorites"},{8,"C:\\CiukiOS\\Users\\CiukiUser\\Recent"},
            {9,"C:\\CiukiOS\\Users\\CiukiUser\\SendTo"},{21,"C:\\CiukiOS\\Users\\CiukiUser\\Templates"},
            {19,"C:\\CiukiOS\\Users\\CiukiUser\\NetHood"},{27,"C:\\CiukiOS\\Users\\CiukiUser\\PrintHood"},
            {25,"C:\\CiukiOS\\Shared\\Desktop"},{22,"C:\\CiukiOS\\Shared\\Start Menu"},
            {23,"C:\\CiukiOS\\Shared\\Start Menu\\Programs"},{24,"C:\\CiukiOS\\Shared\\Start Menu\\Programs\\StartUp"},
            {46,"C:\\CiukiOS\\Shared\\Documents"},{54,"C:\\CiukiOS\\Shared\\Pictures"},{53,"C:\\CiukiOS\\Shared\\Music"},
            {55,"C:\\CiukiOS\\Shared\\Videos"},{31,"C:\\CiukiOS\\Shared\\Favorites"},{45,"C:\\CiukiOS\\Shared\\Templates"},
            {35,"C:\\CiukiOS\\Shared\\AppData"},
            {36,"C:\\WINDOWS"},{37,"C:\\WINDOWS\\SYSTEM"},{20,"C:\\WINDOWS\\FONTS"},
            {38,"C:\\Program Files"},{43,"C:\\Program Files\\Common Files"}};
        snprintf(environment_profile,sizeof(environment_profile),"C:\\CiukiOS\\Users\\CiukiUser");
        for (unsigned i = 0; i < sizeof(native) / sizeof(*native); i++) {
            CHECK(SHGetSpecialFolderPathA(0,path,native[i].id,0) && !strcmp(path,native[i].path));
            CHECK(SHGetSpecialFolderPathW(0,wide,native[i].id,0));
            for (unsigned b = 0; b <= strlen(native[i].path); b++) CHECK(wide[b] == (uint8_t)native[i].path[b]);
            /* A real folder's PIDL names the same path, A and W. */
            void *pidl=NULL; char back[260]; WCHAR wide_back[260];
            CHECK(!SHGetSpecialFolderLocation(0,native[i].id,&pidl) && pidl);
            CHECK(SHGetPathFromIDListA(pidl,back) && !strcmp(back,native[i].path));
            CHECK(SHGetPathFromIDListW(pidl,wide_back));
            for (unsigned b = 0; b <= strlen(native[i].path); b++) CHECK(wide_back[b] == (uint8_t)native[i].path[b]);
            free(pidl);
            if (!native[i].id) continue; /* SHGetFolderPath refuses the virtual desktop root */
            CHECK(!SHGetFolderPathA(0,native[i].id|0x4000,0,0,path) && !strcmp(path,native[i].path));
            CHECK(!SHGetFolderPathW(0,native[i].id|0x4000,0,1,wide));
            for (unsigned b = 0; b <= strlen(native[i].path); b++) CHECK(wide[b] == (uint8_t)native[i].path[b]);
        }
        /* An absent folder is S_FALSE with an empty buffer; CSIDL_FLAG_CREATE
         * (and the fCreate argument) makes it, then it is S_OK. */
        CHECK(find(dirs,ndirs,"C:\\CiukiOS\\Users\\CiukiUser\\Desktop")<0);
        CHECK(SHGetFolderPathA(0,16,0,0,path)==1 && !path[0]);
        CHECK(!SHGetFolderPathA(0,16|0x8000,0,0,path) && find(dirs,ndirs,"C:\\CiukiOS\\Users\\CiukiUser\\Desktop")>=0);
        CHECK(!SHGetFolderPathA(0,16,0,0,path) && !strcmp(path,"C:\\CiukiOS\\Users\\CiukiUser\\Desktop"));
        CHECK(SHGetSpecialFolderPathA(0,path,25,1) && find(dirs,ndirs,"C:\\CiukiOS\\Shared\\Desktop")>=0);
        CHECK(SHGetSpecialFolderPathW(0,wide,9,1) && find(dirs,ndirs,"C:\\CiukiOS\\Users\\CiukiUser\\SendTo")>=0);
        /* Virtual and unsupported folders have no path: explicit failure. */
        static const int refused[] = {1,3,4,10,17,18,41,42,44,47,48,59,255};
        for (unsigned i = 0; i < sizeof(refused) / sizeof(*refused); i++) {
            last_error=0;
            CHECK(!SHGetSpecialFolderPathA(0,path,refused[i],0) && last_error==87 && !path[0]);
            CHECK(SHGetFolderPathA(0,refused[i],0,0,path)==(HRESULT)0x80070057u && !path[0]);
            CHECK(SHGetFolderPathW(0,refused[i],0,0,wide)==(HRESULT)0x80070057u && !wide[0]);
            void *pidl=(void *)(uintptr_t)1;
            CHECK(SHGetSpecialFolderLocation(0,refused[i],&pidl)==(HRESULT)0x80070057u && !pidl);
        }
        CHECK(SHGetFolderPathA(0,16,0,0,NULL)==(HRESULT)0x80070057u && SHGetFolderPathW(0,16,0,0,NULL)==(HRESULT)0x80070057u);
        /* Known folders: the same table by GUID (Microsoft KNOWNFOLDERID). */
        static const struct { SHELL_GUID guid; const char *path; } folders_by_guid[] = {
            {{0xb4bfcc3a,0xdb2c,0x424c,{0xb0,0x29,0x7f,0xe9,0x9a,0x87,0xc6,0x41}},"C:\\CiukiOS\\Users\\CiukiUser\\Desktop"},
            {{0xfdd39ad0,0x238f,0x46af,{0xad,0xb4,0x6c,0x85,0x48,0x03,0x69,0xc7}},"C:\\CiukiOS\\Users\\CiukiUser\\Documents"},
            {{0x5e6c858f,0x0e22,0x4760,{0x9a,0xfe,0xea,0x33,0x17,0xb6,0x71,0x73}},"C:\\CiukiOS\\Users\\CiukiUser"},
            {{0x33e28130,0x4e1e,0x4676,{0x83,0x5a,0x98,0x39,0x5c,0x3b,0xc3,0xbb}},"C:\\CiukiOS\\Users\\CiukiUser\\Pictures"},
            {{0x4bd8d571,0x6d19,0x48d3,{0xbe,0x97,0x42,0x22,0x20,0x08,0x0e,0x43}},"C:\\CiukiOS\\Users\\CiukiUser\\Music"},
            {{0x18989b1d,0x99b5,0x455b,{0x84,0x1c,0xab,0x7c,0x74,0xe4,0xdd,0xfc}},"C:\\CiukiOS\\Users\\CiukiUser\\Videos"},
            {{0x374de290,0x123f,0x4565,{0x91,0x64,0x39,0xc4,0x92,0x5e,0x46,0x7b}},"C:\\CiukiOS\\Users\\CiukiUser\\Downloads"},
            {{0x625b53c3,0xab48,0x4ec1,{0xba,0x1f,0xa1,0xef,0x41,0x46,0xfc,0x19}},"C:\\CiukiOS\\Users\\CiukiUser\\Start Menu"},
            {{0xa77f5d77,0x2e2b,0x44c3,{0xa6,0xa2,0xab,0xa6,0x01,0x05,0x4a,0x51}},"C:\\CiukiOS\\Users\\CiukiUser\\Start Menu\\Programs"},
            {{0xb97d20bb,0xf46a,0x4c97,{0xba,0x10,0x5e,0x36,0x08,0x43,0x08,0x54}},"C:\\CiukiOS\\Users\\CiukiUser\\Start Menu\\Programs\\StartUp"},
            {{0x3eb685db,0x65f9,0x4cf6,{0xa0,0x3a,0xe3,0xef,0x65,0x72,0x9f,0x3d}},"C:\\CiukiOS\\Users\\CiukiUser\\AppData\\Roaming"},
            {{0xf1b32785,0x6fba,0x4fcf,{0x9d,0x55,0x7b,0x8e,0x7f,0x15,0x70,0x91}},"C:\\CiukiOS\\Users\\CiukiUser\\AppData\\Local"},
            {{0x352481e8,0x33be,0x4251,{0xba,0x85,0x60,0x07,0xca,0xed,0xcf,0x9d}},"C:\\CiukiOS\\Users\\CiukiUser\\AppData\\Local\\Temporary Internet Files"},
            {{0x2b0f765d,0xc0e9,0x4171,{0x90,0x8e,0x08,0xa6,0x11,0xb8,0x4f,0xf6}},"C:\\CiukiOS\\Users\\CiukiUser\\AppData\\Local\\Cookies"},
            {{0xd9dc8a3b,0xb784,0x432e,{0xa7,0x81,0x5a,0x11,0x30,0xa7,0x59,0x63}},"C:\\CiukiOS\\Users\\CiukiUser\\AppData\\Local\\History"},
            {{0x1777f761,0x68ad,0x4d8a,{0x87,0xbd,0x30,0xb7,0x59,0xfa,0x33,0xdd}},"C:\\CiukiOS\\Users\\CiukiUser\\Favorites"},
            {{0xae50c081,0xebd2,0x438a,{0x86,0x55,0x8a,0x09,0x2e,0x34,0x98,0x7a}},"C:\\CiukiOS\\Users\\CiukiUser\\Recent"},
            {{0x8983036c,0x27c0,0x404b,{0x8f,0x08,0x10,0x2d,0x10,0xdc,0xfd,0x74}},"C:\\CiukiOS\\Users\\CiukiUser\\SendTo"},
            {{0xa63293e8,0x664e,0x48db,{0xa0,0x79,0xdf,0x75,0x9e,0x05,0x09,0xf7}},"C:\\CiukiOS\\Users\\CiukiUser\\Templates"},
            {{0xc5abbf53,0xe17f,0x4121,{0x89,0x00,0x86,0x62,0x6f,0xc2,0xc9,0x73}},"C:\\CiukiOS\\Users\\CiukiUser\\NetHood"},
            {{0x9274bd8d,0xcfd1,0x41c3,{0xb3,0x5e,0xb1,0x3f,0x55,0xa7,0x58,0xf4}},"C:\\CiukiOS\\Users\\CiukiUser\\PrintHood"},
            {{0xc4aa340d,0xf20f,0x4863,{0xaf,0xef,0xf8,0x7e,0xf2,0xe6,0xba,0x25}},"C:\\CiukiOS\\Shared\\Desktop"},
            {{0xa4115719,0xd62e,0x491d,{0xaa,0x7c,0xe7,0x4b,0x8b,0xe3,0xb0,0x67}},"C:\\CiukiOS\\Shared\\Start Menu"},
            {{0x0139d44e,0x6afe,0x49f2,{0x86,0x90,0x3d,0xaf,0xca,0xe6,0xff,0xb8}},"C:\\CiukiOS\\Shared\\Start Menu\\Programs"},
            {{0x82a5ea35,0xd9cd,0x47c5,{0x96,0x29,0xe1,0x5d,0x2f,0x71,0x4e,0x6e}},"C:\\CiukiOS\\Shared\\Start Menu\\Programs\\StartUp"},
            {{0xed4824af,0xdce4,0x45a8,{0x81,0xe2,0xfc,0x79,0x65,0x08,0x36,0x34}},"C:\\CiukiOS\\Shared\\Documents"},
            {{0xb6ebfb86,0x6907,0x413c,{0x9a,0xf7,0x4f,0xc2,0xab,0xf0,0x7c,0xc5}},"C:\\CiukiOS\\Shared\\Pictures"},
            {{0x3214fab5,0x9757,0x4298,{0xbb,0x61,0x92,0xa9,0xde,0xaa,0x44,0xff}},"C:\\CiukiOS\\Shared\\Music"},
            {{0x2400183a,0x6185,0x49fb,{0xa2,0xd8,0x4a,0x39,0x2a,0x60,0x2b,0xa3}},"C:\\CiukiOS\\Shared\\Videos"},
            {{0xb94237e7,0x57ac,0x4347,{0x91,0x51,0xb0,0x8c,0x6c,0x32,0xd1,0xf7}},"C:\\CiukiOS\\Shared\\Templates"},
            {{0x62ab5d82,0xfdc1,0x4dc3,{0xa9,0xdd,0x07,0x0d,0x1d,0x49,0x5d,0x97}},"C:\\CiukiOS\\Shared\\AppData"},
            {{0xf38bf404,0x1d43,0x42f2,{0x93,0x05,0x67,0xde,0x0b,0x28,0xfc,0x23}},"C:\\WINDOWS"},
            {{0x1ac14e77,0x02e7,0x4e5d,{0xb7,0x44,0x2e,0xb1,0xae,0x51,0x98,0xb7}},"C:\\WINDOWS\\SYSTEM"},
            {{0xfd228cb7,0xae11,0x4ae3,{0x86,0x4c,0x16,0xf3,0x91,0x0a,0xb8,0xfe}},"C:\\WINDOWS\\FONTS"},
            {{0x905e63b6,0xc1bf,0x494e,{0xb2,0x9c,0x65,0xb7,0x32,0xd3,0xd2,0x1a}},"C:\\Program Files"},
            {{0xf7f1ed05,0x9f6d,0x47a2,{0xaa,0xae,0x29,0xd3,0x17,0xc6,0xf0,0x66}},"C:\\Program Files\\Common Files"}};
        for (unsigned i = 0; i < sizeof(folders_by_guid) / sizeof(*folders_by_guid); i++) {
            known=NULL;
            CHECK(!SHGetKnownFolderPath(&folders_by_guid[i].guid,0x4000,0,&known) && known);
            for (unsigned b = 0; b <= strlen(folders_by_guid[i].path); b++) CHECK(known[b] == (uint8_t)folders_by_guid[i].path[b]);
            free(known);
        }
        /* KF_FLAG_CREATE makes the folder; without it an absent one is
         * ERROR_FILE_NOT_FOUND (Microsoft Learn, SHGetKnownFolderPath). */
        known=(WCHAR *)(uintptr_t)1;
        CHECK(SHGetKnownFolderPath(&folders_by_guid[3].guid,0,0,&known)==(HRESULT)0x80070002u && !known);
        CHECK(!SHGetKnownFolderPath(&folders_by_guid[3].guid,0x8000,0,&known) && known &&
              find(dirs,ndirs,"C:\\CiukiOS\\Users\\CiukiUser\\Pictures")>=0);
        free(known);
        puts("fx-layout L5 native folders: 37 CSIDL A/W with PIDL round trip, create, S_FALSE, 13 refused IDs, 36 known folders PASS");
    }
    /* Without a profile: the Windows 98 single-user layout; no CSIDL_PROFILE. */
    environment_profile[0] = 0;
    CHECK(SHGetSpecialFolderPathA(0, path, 28, 0) && !strcmp(path, "C:\\WINDOWS\\Application Data"));
    CHECK(!SHGetSpecialFolderPathA(0, path, 40, 0) && last_error == 87);
    for (unsigned i = 0; i < sizeof(internet) / sizeof(*internet); i++) {
        char expected[260]; snprintf(expected, sizeof(expected), "C:\\WINDOWS\\%s", internet[i].suffix);
        CHECK(SHGetSpecialFolderPathA(0, path, internet[i].id, 0) && !strcmp(path, expected));
    }
    puts("PASS integ9 WinINet folders: A/W private creation, HKCU redirection, corrupt/denied refusal, Windows 98 defaults");
    /* A traversal in USERPROFILE is not a location. */
    snprintf(environment_profile, sizeof(environment_profile), "C:\\Windows\\Profiles\\..\\..\\Program Files");
    CHECK(!SHGetSpecialFolderPathA(0, path, 40, 0));
    admin_member = 1; CHECK(IsUserAnAdmin());
    admin_member = 0; CHECK(!IsUserAnAdmin() && membership_calls == 4);
    puts("H11 shell folders: CSIDL_PROFILE/LOCAL_APPDATA and the XP per-user Programs/Desktop/StartUp/Start Menu from the profile, HKCU value wins, CSIDL_COMMON_* machine, no-profile layout, IsUserAnAdmin membership PASS");
    CHECK(!handles);
    printf("H11 Win32 facades: checks=%u PASS\n", checks);
    fflush(stdout);
    return 0;
}
