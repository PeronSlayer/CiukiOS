/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright 2026 CiukiOS contributors. Production personality startup. */
#include <w32/store.h>
#include <w32/dxredist.h>
#include <w32/shims.h>
#include <ciuki/abi.h>
#include <ciuki/w32_core.h>
#include <w32/console.h>
#include "../../../src/shared/native_locations.h"
int w32_ciuki_store(struct w32_loader *l, struct w32_file *snapshot) {
    const struct w32_services *s = l->services;
    if (!s->open(s->opaque, "C:\\System\\Win32\\BUILTIN.BIN", snapshot))
        return 0;
    if (snapshot->size < 8 || w32_u32(snapshot->bytes) != 1)
        return 0;
    ULONG count = w32_u32(snapshot->bytes + 4);
    if (!count || count > W32_MAX_MODULES ||
        snapshot->size != 8 + count * sizeof(struct w32_store_row))
        return 0;
    struct w32_builtin *b = s->alloc(s->opaque, count * sizeof(*b));
    char *paths = s->alloc(s->opaque, count * 96);
    if (!b || !paths)
        return 0;
    w32_fill(b, 0, count * sizeof(*b));
    const struct w32_store_row *row = (const void *)(snapshot->bytes + 8);
    for (ULONG i = 0; i < count; i++) {
        if (!row[i].name[0] || row[i].name[63] || row[i].sha256[64])
            return 0;
        for (unsigned j = 0; row[i].name[j]; j++)
            if (row[i].name[j] == '/' || row[i].name[j] == '\\' || row[i].name[j] == ':')
                return 0;
        w32_copy_string(paths + i * 96, 96, "C:\\System\\Win32\\");
        w32_copy_string(paths + i * 96 + 16, 80, row[i].name);
        b[i] = (struct w32_builtin){row[i].name, paths + i * 96, row[i].sha256,
                                    row[i].base, row[i].size,    {0}};
        w32_copy(b[i].version, row[i].version, 8);
    }
    l->builtins = b;
    l->builtin_count = count;
    return w32_builtin_validate(b, count, &l->error);
}
static WCHAR *unicode(const struct w32_services *s, const char *text, UNICODE_STRING *out, int utf8) {
    ULONG n = w32_strlen(text);
    if (n > 32766)
        return 0;
    WCHAR *p = s->alloc(s->opaque, (n + 1) * 2);
    if (!p)
        return 0;
    if (utf8) {
        if (!w32_utf8_path(text,p,n+1)) { s->free(s->opaque,p,(n+1)*2); return 0; }
        n=0;while (p[n]) n++;
    } else for (ULONG i = 0; i <= n; i++) p[i]=w32_acp_character((uint8_t)text[i]);
    if (out) {
        out->Length = n * 2;
        out->MaximumLength = (n + 1) * 2;
        out->Buffer = p;
    }
    return p;
}
/* q3exec: Windows 98 starts every program with IO.SYS's default environment
 * ("tmp=c:\windows\temp", "temp=c:\windows\temp": Windows 95 Resource
 * Kit, "How Windows 95 processes Autoexec.bat"; the same values in a Windows
 * 98 SET listing). A program launched by the native desktop inherits only
 * the native environment, so the absent names are added here; an inherited
 * value wins. Installers locate their temporary directory this way: the
 * MindVision VISE stub of the Quake III Arena demo tries TMP, then TEMP, then
 * "<Windows drive>\TEMP", a directory CiukiOS does not create (its Windows
 * 98 tree has C:\WINDOWS\TEMP), and cannot unpack its engine without one. */
static const char *const default_environment[] = {"TMP=C:\\WINDOWS\\TEMP", "TEMP=C:\\WINDOWS\\TEMP"};
static int environment_has(const char *environment, const char *entry) {
    ULONG n = 0;
    while (entry[n] != '=')
        n++;
    for (const char *q = environment; *q; q += w32_strlen(q) + 1) {
        ULONG i = 0;
        while (i < n && q[i] && (q[i] | 32) == (entry[i] | 32))
            i++;
        if (i == n && q[n] == '=')
            return 1;
    }
    return 0;
}
/* --- sec-user-05 (user-security-contract.md 8.2, A1-10): a session that
 * LOGON launched carries the kernel-generated native profile paths
 * (USERPROFILE=<committed profile root>, TEMP/TMP=<root>/Local Settings/Temp).
 * Win32 sees them DOS-spelled on the system drive, and in a layout-0
 * profile session an absent TMP/TEMP defaults to the profile's Local
 * Settings\Temp: that layout has no shared C:\WINDOWS\TEMP a standard user
 * may write. A native-layout session is the exception below (fx-instexit
 * round 2). A process with no profile at all (SYSTEM tools, the pre-logon
 * bootstrap desktop) keeps the IO.SYS default above, which the kernel path
 * policy leaves writable to administrators alone. Values confer no identity
 * or right; the kernel checks every access. --- */
static int environment_key(const char *entry, const char *key) {
    ULONG i = 0;
    while (key[i] && entry[i] && (entry[i] | 32) == (key[i] | 32))
        i++;
    return !key[i] && entry[i] == '=';
}
/* Native absolute value of a profile key: "/x/y" becomes "C:\x\y". */
static int environment_native(const char *entry) {
    static const char *const keys[] = {"USERPROFILE", "TEMP", "TMP", "TMPDIR", "HOME", "APPDATA", "LOCALAPPDATA", "ALLUSERSPROFILE"};
    if(environment_key(entry,"HOMEPATH") && entry[9]=='/') return -9;
    for (unsigned k = 0; k < sizeof(keys)/sizeof(*keys); k++)
        if (environment_key(entry, keys[k])) {
            if(k>=3) {
                static const char base[]="/CiukiOS/";const char *value=entry+w32_strlen(keys[k])+1;
                unsigned j=0;while(base[j] && value[j]==base[j])j++;
                if(base[j])return 0;
            }
            return entry[w32_strlen(keys[k]) + 1] == '/' ? (int)w32_strlen(keys[k]) + 1 : 0;
        }
    return 0;
}
/* fx-instexit round 2 (lead decision 1, 2026-11-27): in a native-layout
 * logon session TMP and TEMP are the Windows 98 value, C:\WINDOWS\TEMP
 * (Resource Kit chapter 5, "The default Windows 98 environment includes
 * the following: tmp=c:\windows\temp temp=c:\windows\temp"; chapter 7
 * lists what a Windows 98 user profile folder holds, and no temporary
 * folder is among it: every user of a Windows 98 computer has that one
 * value). The kernel's session view shows the logged-on user's private Temp
 * at that name (src/kernel/fs/native_namespace.inc: /Windows/TEMP ->
 * {profile}/AppData/Local/Temp), so the directory is the one the kernel
 * launch names; only the spelling a Win32 program reads changes, from 46
 * characters with long names to an 8.3 path. A TMP/TEMP that names the
 * session's private Temp in the native spelling (the kernel launch, a native
 * parent) is converted; any other value is inherited as it is, and a Win32
 * parent's own block is never rewritten. Native programs read TMPDIR and the
 * native block, which this file does not change. ROOT is the native profile
 * root of such a session ("/CiukiOS/Users/<name>"), or NULL. */
static const char windows_temp[] = "C:\\WINDOWS\\TEMP";
static int environment_private_temp(const char *entry, const char *root) {
    unsigned at = environment_key(entry, "TEMP") ? 5 : environment_key(entry, "TMP") ? 4 : 0;
    return at && root && nl_location_private_temp(entry + at, root);
}
static ULONG environment_emit(WCHAR *out, const char *entry, const char *root) {
    if (environment_private_temp(entry, root)) {
        ULONG n = 0;
        for (const char *c = entry; *c != '='; c++, n++)
            if (out) out[n] = w32_acp_character((uint8_t)*c);
        if (out) out[n] = '=';
        n++;
        for (const char *c = windows_temp; *c; c++, n++)
            if (out) out[n] = (uint8_t)*c;
        if (out) out[n] = 0;
        return n + 1;
    }
    int at = environment_native(entry);
    int drive=at>0; if(at<0) at=-at;
    ULONG n = 0;
    for (const char *c = entry; *c; c++) {
        if (drive && c == entry + at) {
            if (out) { out[n] = 'C'; out[n + 1] = ':'; }
            n += 2;
        }
        if (out)
            out[n] = at && c >= entry + at && *c == '/' ? '\\' : w32_acp_character((uint8_t)*c);
        n++;
    }
    if (out)
        out[n] = 0;
    return n + 1;
}
/* USERPROFILE as the Win32 value (DOS spelling), or NULL. */
static const char *environment_profile(const char *environment, int *native) {
    for (const char *q = environment; *q; q += w32_strlen(q) + 1)
        if (environment_key(q, "USERPROFILE") && q[12]) {
            *native = q[12] == '/';
            return q + 12;
        }
    return 0;
}
/* --- end sec-user-05 --- */
/* --- fx-layout L5: the Win32 view of a native-layout session. The kernel
 * launch (src/kernel/proc/spawn.c credential_environment) supplies windir,
 * SystemRoot, winbootdir, COMSPEC, HOMEDRIVE, HOMEPATH, APPDATA,
 * LOCALAPPDATA and ALLUSERSPROFILE for a profile below /CiukiOS/Users; a
 * program started with a shorter environment (a Win32 parent's own block, a
 * service launch) gets the same values here, plus ProgramFiles and
 * CommonProgramFiles, so ExpandEnvironmentStrings resolves every name of the
 * contract's folder table. The Windows, system and Program Files values are
 * the compatibility spellings GetWindowsDirectory and CSIDL_PROGRAM_FILES
 * return (Microsoft Learn, GetWindowsDirectoryA, CSIDL), never the backing
 * directories. An inherited value wins. A layout-0 session gets nothing
 * from this table: its block is unchanged. Values confer no right. */
static const struct { const char *key; unsigned folder; const char *value; } native_environment[] = {
    {"windir", 0, "C:\\WINDOWS"}, {"SystemRoot", 0, "C:\\WINDOWS"}, {"winbootdir", 0, "C:\\WINDOWS"},
    {"COMSPEC", 0, "C:\\WINDOWS\\COMMAND\\COMMAND.COM"},
    {"ProgramFiles", 0, "C:\\Program Files"}, {"CommonProgramFiles", 0, "C:\\Program Files\\Common Files"},
    {"HOMEDRIVE", 0, "C:"}, {"HOMEPATH", 4, 0}, {"APPDATA", 16, 0}, {"LOCALAPPDATA", 17, 0},
    {"ALLUSERSPROFILE", 33, 0}};
/* One absent default as "KEY=value" in the Win32 spelling; the count
 * includes the terminator. ROOT is the native profile root ("/CiukiOS/..."). */
static ULONG native_default(WCHAR *out, unsigned index, const char *root) {
    const char *key = native_environment[index].key, *fixed = native_environment[index].value;
    unsigned folder = native_environment[index].folder;
    const char *parts[2] = {folder == 33 ? nl_name_machine_path(33, true) : root,
                            folder >= 4 && folder <= 32 ? nl_name_profile_suffix(folder, true) : ""};
    ULONG n = 0;
    for (const char *c = key; *c; c++, n++)
        if (out) out[n] = (uint8_t)*c;
    if (out) out[n] = '=';
    n++;
    if (fixed) {
        for (const char *c = fixed; *c; c++, n++)
            if (out) out[n] = (uint8_t)*c;
    } else {
        if (folder != 4) { /* HOMEPATH has no drive (HOMEDRIVE carries it) */
            if (out) { out[n] = 'C'; out[n + 1] = ':'; }
            n += 2;
        }
        for (unsigned part = 0; part < 2; part++)
            for (const char *c = parts[part]; c && *c; c++, n++)
                if (out) out[n] = *c == '/' ? '\\' : w32_acp_character((uint8_t)*c);
    }
    if (out) out[n] = 0;
    return n + 1;
}
static int native_default_absent(const char *environment, unsigned index) {
    const char *key = native_environment[index].key;
    for (const char *q = environment; *q; q += w32_strlen(q) + 1)
        if (environment_key(q, key))
            return 0;
    return 1;
}
/* --- end fx-layout L5 --- */
/* fx-bc-ax8: the CIUKI_STD_HANDLES=<1..7> mask of a native launch, 0 when
 * absent or malformed. The variable is the parent's statement about its own
 * spawn: it is not passed on in the Win32 environment block. */
unsigned w32_native_std_mask;
unsigned w32_native_std_handles(const char *environment)
{
    static const char key[]=W32_NATIVE_STD_ENV;
    for(const char *q=environment;q&&*q;q+=w32_strlen(q)+1){
        unsigned i=0;while(i<sizeof(key)-1 && q[i]==key[i])i++;
        if(i==sizeof(key)-1)return q[i]>='1'&&q[i]<='7'&&!q[i+1] ? (unsigned)(q[i]-'0') : 0;
    }
    return 0;
}
static int environment_private(const char *entry)
{
    static const char key[]=W32_NATIVE_STD_ENV;
    unsigned i=0;while(i<sizeof(key)-1 && entry[i]==key[i])i++;
    return i==sizeof(key)-1;
}
NTSTATUS w32_ciuki_start(struct w32_loader *l, struct w32_peb *peb, const char *exe,
                         const char *command, const char *directory, const char *environment,
                         struct w32_module **main) {
    const struct w32_builtin *builtins = l->builtins;
    ULONG count = l->builtin_count;
    w32_ldr_init(l, l->services ? l->services : &w32_ciuki_services, peb);
    w32_ldr_bind(l);
    l->builtins = builtins;
    l->builtin_count = count;
    struct w32_process_parameters *p = l->services->alloc(0, sizeof(*p));
    if (!p)
        return STATUS_NO_MEMORY;
    w32_fill(p, 0, sizeof(*p));
    p->MaximumLength = p->Length = sizeof(*p);
    p->Flags = 1;
    unsigned std_inherited=0;
    const struct ciuki_w32_parameters *boot=(const void *)peb->ProcessParameters;
    if(boot&&boot->version==3&&boot->size>=sizeof(struct ciuki_w32_parameters_v3)){
        const struct ciuki_w32_startup *v=&((const struct ciuki_w32_parameters_v3 *)boot)->startup;
        p->StartingX=v->x;p->StartingY=v->y;p->CountX=v->width;p->CountY=v->height;
        p->CountCharsX=v->chars_x;p->CountCharsY=v->chars_y;p->FillAttribute=v->fill;p->ShowWindowFlags=v->show;
        /* fx-followups8: kernel32's private console bits (w32_core.h) are not STARTUPINFO flags. */
        p->WindowFlags=v->flags&~W32_STARTF_CONSOLE_PRIVATE;
        if(v->flags&W32_STARTF_NO_CONSOLE)p->ConsoleFlags|=W32_CONSOLE_FLAG_NO_CONSOLE;
        else if(v->flags&W32_STARTF_NO_WINDOW)p->ConsoleFlags|=W32_CONSOLE_FLAG_NO_WINDOW;
        if(v->flags&0x100){p->StandardInput=(void *)(uintptr_t)v->input;p->StandardOutput=(void *)(uintptr_t)v->output;p->StandardError=(void *)(uintptr_t)v->error;}
        /* fx-bc-ax8: a Win32 parent on native descriptors passed them on
         * (kernel32 CreateProcess maps them to this child's 0-2). */
        if(v->flags&0x100){
            const uint32_t handles[3]={v->input,v->output,v->error};
            for(unsigned fd=0;fd<3;fd++)if(handles[fd]==W32_NATIVE_STD_HANDLE(fd))std_inherited|=1u<<fd;
        }
        if(v->title&&!unicode(l->services,(const char *)(uintptr_t)v->title,&p->WindowTitle,0))return STATUS_NO_MEMORY;
    }
    /* Initial native-to-PE shell launch has no Win32 STARTUPINFO record.
     * Never inherit this private fallback over an explicit CreateProcess
     * startup (including an explicit startup without USESHOWWINDOW). */
    w32_native_std_mask=0;
    if(std_inherited)w32_native_std_mask=std_inherited;
    if(!boot || boot->version!=3){
        /* fx-bc-ax8: the native parent mapped descriptors 0-2 (Terminal
         * pipes or redirections). They become the standard handles, as
         * STARTF_USESTDHANDLES handles do; an explicit startup wins. */
        unsigned mask=w32_native_std_handles(environment);
        if(mask){
            void **handles[3]={&p->StandardInput,&p->StandardOutput,&p->StandardError};
            for(unsigned fd=0;fd<3;fd++)if(mask&(1u<<fd))*handles[fd]=(void *)(uintptr_t)W32_NATIVE_STD_HANDLE(fd);
            p->WindowFlags|=0x100;w32_native_std_mask=mask;
        }
        for(const char *q=environment;*q;q+=w32_strlen(q)+1){
            static const char key[]="CIUKI_SHELL_SHOW=";
            unsigned i=0;while(i<sizeof(key)-1 && q[i] && q[i]==key[i])i++;
            if(i==sizeof(key)-1 && (q[i]=='1' || q[i]=='3' || q[i]=='7') && !q[i+1]){
                p->WindowFlags|=1;p->ShowWindowFlags=(unsigned)(q[i]-'0');break;
            }
        }
    }

    if (!unicode(l->services, exe, &p->ImagePathName,1) ||
        !unicode(l->services, command, &p->CommandLine,0) ||
        !unicode(l->services, directory, &p->CurrentDirectory.DosPath,1))
        return STATUS_NO_MEMORY;
    /* sec-user-05: profile keys converted, TMP/TEMP defaults per profile. */
    int native = 0;
    const char *profile = environment_profile(environment, &native);
    char profile_root[64]={0};
    const char *source=profile?(native?profile:(w32_strlen(profile)>2?profile+2:NULL)):NULL;
    if(source && w32_strlen(source)<sizeof(profile_root))
        for(unsigned i=0;source[i];i++) profile_root[i]=source[i]=='\\'?'/':source[i];
    int native_session = nl_location_native_root(profile_root);
    const char *profile_temp=nl_name_profile_suffix(18,native_session);
    /* fx-instexit round 2: the session whose TMP/TEMP are C:\WINDOWS\TEMP. */
    const char *session_root = native_session ? profile_root : 0;
    ULONG total = 0;
    for (const char *q = environment; *q; q += w32_strlen(q) + 1)
        if (!environment_private(q))
            total += environment_emit(0, q, session_root);
    for (unsigned d = 0; d < sizeof(default_environment) / sizeof(*default_environment); d++)
        if (!environment_has(environment, default_environment[d]))
            total += profile && !native_session
                         ? (d ? 5u : 4u) + (native ? 2u : 0u) + w32_strlen(profile) + w32_strlen(profile_temp)+1
                         : w32_strlen(default_environment[d]) + 1;
    for (unsigned d = 0; native_session && d < sizeof(native_environment) / sizeof(*native_environment); d++)
        if (native_default_absent(environment, d))
            total += native_default(0, d, profile_root);
    total += total ? 1 : 2;
    p->Environment = l->services->alloc(0, total * 2);
    if (!p->Environment)
        return STATUS_NO_MEMORY;
    ULONG at = 0;
    for (const char *q = environment; *q; q += w32_strlen(q) + 1)
        if (!environment_private(q))
            at += environment_emit(p->Environment + at, q, session_root);
    for (unsigned d = 0; d < sizeof(default_environment) / sizeof(*default_environment); d++) {
        if (environment_has(environment, default_environment[d]))
            continue;
        if (!profile || native_session) {
            at += environment_emit(p->Environment + at, default_environment[d], 0);
            continue;
        }
        const char *key = d ? "TEMP=" : "TMP=";
        while (*key)
            p->Environment[at++] = (uint8_t)*key++;
        if (native) {
            p->Environment[at++] = 'C';
            p->Environment[at++] = ':';
        }
        for (const char *c = profile; *c; c++)
            p->Environment[at++] = *c == '/' ? '\\' : w32_acp_character((uint8_t)*c);
        for (const char *c = profile_temp;; c++) {
            p->Environment[at++] = *c=='/'?'\\':(uint8_t)*c;
            if (!*c)
                break;
        }
    }
    for (unsigned d = 0; native_session && d < sizeof(native_environment) / sizeof(*native_environment); d++)
        if (native_default_absent(environment, d))
            at += native_default(p->Environment + at, d, profile_root);
    while (at < total)
        p->Environment[at++] = 0;
    for (const char *q = environment; *q; q += w32_strlen(q) + 1)
        if ((q[0] == 'P' || q[0] == 'p') && (q[1] == 'A' || q[1] == 'a') &&
            (q[2] == 'T' || q[2] == 't') && (q[3] == 'H' || q[3] == 'h') && q[4] == '=')
        {
            UNICODE_STRING path;
            WCHAR *wide=unicode(l->services,q+5,&path,0);
            ULONG cap=w32_strlen(q+5)*3+1;
            char *narrow=l->services->alloc(0,cap);
            if (!wide || !narrow || !w32_utf16_path(wide,path.Length/2,narrow,cap)) return STATUS_NO_MEMORY;
            l->services->free(0,wide,path.MaximumLength);
            l->path=narrow;
        }
    peb->SubSystemData = peb->ProcessParameters; /* retain v2 endpoints/startup handoff */
    peb->ProcessParameters = p;
    w32_copy_string(l->current_directory, sizeof(l->current_directory), directory);
    if(!w32_shim_start(l,exe))return STATUS_INVALID_PARAMETER;
    if (!w32_ldr_thread_attach(l, NtCurrentTeb()))
        return STATUS_NO_MEMORY;
    if (l->builtin_count) {
        struct w32_module *core;
        l->process_start = 1;
        int loaded = w32_ldr_load(l, "ntdll.dll", 0, &core);
        l->process_start = 0;
        if (!loaded)
            return STATUS_DLL_INIT_FAILED;
    }
    /* A real child already exists, so the parent's process handle remains
     * waitable. Do not bind or execute the redistributable's original code.
     * fx-inst-dxredist: the admission runs here, with the thread attached
     * and ntdll loaded, because the redistributable's helper DLLs are
     * installed through kernel32 before the process exits. */
#ifndef W32_HOST_MODEL /* the host-model units link start.c without the loader */
    if (w32_installer_intercept(l, exe)) {
        *main = 0;
        return W32_START_INTERCEPTED;
    }
#endif
    return w32_ldr_start_process(l, exe, main);
}
#ifndef W32_HOST_MODEL
static struct w32_loader process_loader;
static struct w32_file store_snapshot;
/* PE's DllMain is distinct from the kernel's bootstrap export. */
int W32API CiukiDllMain(void *module, ULONG reason, void *reserved) {
    (void)module;
    (void)reason;
    (void)reserved;
    return 1;
}
W32_NORETURN void W32API CiukiProcessStart(struct w32_peb *peb) {
    w32_dxredist_lzx = w32_cab_lzx; /* fx-inst-dxredist: LZX cabinet folders (services/cab_lzx.c) */
    struct ciuki_w32_parameters bootstrap =
        *(const struct ciuki_w32_parameters *)peb->ProcessParameters;
    if ((bootstrap.version != 2 && bootstrap.version != 3) || bootstrap.size < 32) {
        w32_set_services(&w32_ciuki_services);
        w32_terminate(STATUS_INVALID_PARAMETER);
    }
    /* Install services and the dispatcher before any image callbacks. */
    w32_ldr_init(&process_loader, &w32_ciuki_services, peb);
    w32_ldr_bind(&process_loader);
    struct ciuki_w32_dispatcher d = {.header = {1, sizeof(d), W32_DISPATCHER, 0},
                                     .entry = (ULONG)(uintptr_t)KiUserExceptionDispatcher};
    if (w32_ciuki_call(&d, sizeof(d)))
        w32_terminate(STATUS_INVALID_PARAMETER);
    const struct ciuki_w32_parameters_v2 *services=(const void *)peb->ProcessParameters;
    if(services->desktop_endpoint==UINT32_MAX||services->w32srv_endpoint==UINT32_MAX){
        w32_report_refusal(W32_REFUSE_SERVER,"w32srv",1062);w32_terminate(STATUS_DLL_INIT_FAILED);
    }
    /* start() resets the loader; retain manifest ownership outside it. */
    if (!w32_ciuki_store(&process_loader, &store_snapshot)) {
        w32_diag("load", "builtin-store", "builtin-manifest");
        w32_terminate(0xc000007b);
    }
    const struct w32_builtin *builtins = process_loader.builtins;
    ULONG count = process_loader.builtin_count;
    /* Build public parameters first, then load with the manifest installed. */
    struct w32_module *main;
    /* start() below preserves the supplied builtin table. */
    process_loader.builtins = builtins;
    process_loader.builtin_count = count;
    NTSTATUS status =
        w32_ciuki_start(&process_loader, peb, (const char *)(uintptr_t)bootstrap.image_path,
                        (const char *)(uintptr_t)bootstrap.command_line,
                        (const char *)(uintptr_t)bootstrap.directory,
                        (const char *)(uintptr_t)bootstrap.environment, &main);
    if (status == W32_START_INTERCEPTED) {
        CiukiProcessExit(0);
        w32_terminate(0);
    }
    if (status)
        w32_terminate(status);
    {
        struct w32_module *kernel;
        if(w32_ldr_load(&process_loader,"kernel32.dll",0,&kernel)){
            void *attach=w32_ldr_proc(&process_loader,kernel,"AttachConsole",0,0xffffffffu);
            int attached=attach?((int(W32API *)(ULONG))attach)(0):0;
            /* fx-bc-ax8: with all three standard handles on the native
             * command line, a console program runs inside that command
             * line, as COMMAND.COM keeps it in its own window, instead of
             * a separate console window (console APIs then fail with
             * ERROR_INVALID_HANDLE, as for a detached process). */
            /* fx-followups8 (fx-oopcom finding 2): a console program started with DETACHED_PROCESS has no
             * console (its console calls fail, as for any detached process), and one started with
             * CREATE_NO_WINDOW gets a console no window shows (kernel32 AllocConsole reads the bit). */
            struct w32_process_parameters *own=(struct w32_process_parameters *)peb->ProcessParameters;
            unsigned console_flags=own?own->ConsoleFlags:0;
            if(!attached && main->pe.subsystem==3 && w32_native_std_mask!=7 && !(console_flags&W32_CONSOLE_FLAG_NO_CONSOLE)){
                void *allocate=w32_ldr_proc(&process_loader,kernel,"AllocConsole",0,0xffffffffu);
                if(!allocate || !((int(W32API *)(void))allocate)()){
                    w32_report_refusal(W32_REFUSE_SERVER,"console",1062);w32_terminate(STATUS_DLL_INIT_FAILED);
                }
            }
            /* Only the implicit start-up allocation is windowless: the bits are spent. */
            if(own)own->ConsoleFlags&=~(W32_CONSOLE_FLAG_NO_CONSOLE|W32_CONSOLE_FLAG_NO_WINDOW);
        }
    }
    /* fx-hlplay-gl: the compatibility database's registry-once values,
     * written before the program reads its settings (shims.c). */
    if (w32_shim_registry[0]) {
        struct w32_module *advapi;
        struct w32_shim_registry_api api = {0};
        if (w32_ldr_load(&process_loader, "advapi32.dll", 0, &advapi)) {
            api.create = (LONG (W32API *)(uint32_t, const char *, uint32_t, char *, uint32_t, uint32_t, void *, uint32_t *, uint32_t *))
                w32_ldr_proc(&process_loader, advapi, "RegCreateKeyExA", 0, 0xffffffffu);
            api.query = (LONG (W32API *)(uint32_t, const char *, void *, uint32_t *, uint8_t *, uint32_t *))
                w32_ldr_proc(&process_loader, advapi, "RegQueryValueExA", 0, 0xffffffffu);
            api.set = (LONG (W32API *)(uint32_t, const char *, uint32_t, uint32_t, const uint8_t *, uint32_t))
                w32_ldr_proc(&process_loader, advapi, "RegSetValueExA", 0, 0xffffffffu);
            api.close = (LONG (W32API *)(uint32_t))
                w32_ldr_proc(&process_loader, advapi, "RegCloseKey", 0, 0xffffffffu);
        }
        /* The kernel keeps "load" records: [win32] load check=registry-once-* */
        static const char *const outcome[] = {"registry-once-failed", "registry-once-applied",
                                              "registry-once-present", "registry-once-none"};
        int r = w32_shim_registry_apply(w32_shim_registry, w32_shim_registry_marker, &api);
        w32_diag("load", main->name, outcome[r & 3]);
    }
    w32_diag("play","loader","entry");
    ULONG result = ((ULONG(W32API *)(void))(main->pe.image + main->pe.entry))();
    /* fx-exitproc: an entry point that returns exits the process as
     * ExitProcess does: the other threads first, then the DLL detach. */
    CiukiProcessExit(result);
    w32_terminate(result);
}
#endif
