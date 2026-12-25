/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright 2026 CiukiOS contributors. */
#include <w32/ldr.h>
#include "xp_calls.h"
#include <w32/shims.h>
#include <w32/server.h>
#include <ciuki/w32_core.h>
#include "module_trace.h"
static struct w32_loader *loader;
void w32_ldr_bind(struct w32_loader *l) {
    loader = l;
    if (l) l->delay_import = w32_delay_import; /* fx-hlplay-gl */
    if (l) w32_diag("demand-begin", "ntdll.dll", "v1");
}
/* Version comparisons must describe the protected provider actually selected
 * by the loader, including when no physical WINDOWS/SYSTEM copy exists. */
int w32_builtin_version(const char *path,uint16_t out[4]) {
    if(!loader || !path || !out)return 0;
    const char *base=path;for(const char *p=path;*p;p++)if(*p=='/' || *p=='\\')base=p+1;
    if(w32_shim_native(base))return 0;
    base=w32_ldr_store_name(loader,base); /* fx-d3dinteg: the selected DirectDraw */
    for(ULONG i=0;i<loader->builtin_count;i++)if(!w32_stricmp(base,loader->builtins[i].name)){
        w32_copy(out,loader->builtins[i].version,8);return 1;
    }
    return 0;
}
static struct w32_module *handle(void *base) {
    /* NT tags LOAD_LIBRARY_AS_DATAFILE handles with bit 0; accept both. */
    base = (void *)((uintptr_t)base & ~(uintptr_t)3);
    if (loader)
        for (struct w32_module *m = loader->modules; m; m = m->next)
            if (m->pe.image == base)
                return m;
    return 0;
}
NTSTATUS W32API LdrFindEntryForAddress(const void *pc, struct w32_ldr_entry **out) {
    NTSTATUS status = (NTSTATUS)0x8000001a; /* STATUS_NO_MORE_ENTRIES */
    if (!loader) return status;
    RtlEnterCriticalSection(&loader->lock);
    for (struct w32_module *m = loader->modules; m; m = m->next) {
        if (!(m->load_flags & W32_LOAD_DATAFILE) &&
            (uintptr_t)pc - (uintptr_t)m->pe.image < m->pe.size) {
            *out = &m->entry;
            status = 0;
            break;
        }
    }
    RtlLeaveCriticalSection(&loader->lock);
    return status;
}
void *W32API RtlPcToFileHeader(void *pc, void **base) {
    struct w32_ldr_entry *entry;
    void *result = 0;
    if (loader) {
        RtlEnterCriticalSection(&loader->lock);
        if (!LdrFindEntryForAddress(pc, &entry)) result = entry->DllBase;
        RtlLeaveCriticalSection(&loader->lock);
    }
    return *base = result;
}
/* UnhandledExceptionFilter: a write fault inside a loaded image's resources. */
int w32_ldr_resource_write(uintptr_t address) {
    if (loader)
        for (struct w32_module *m = loader->modules; m; m = m->next)
            if (address >= (uintptr_t)m->pe.image && address - (uintptr_t)m->pe.image < m->pe.size)
                return !(m->load_flags & W32_LOAD_DATAFILE) &&
                       w32_pe_resource_write(&m->pe, loader->services, address);
    return 0;
}
static NTSTATUS result(void) {
    switch (loader->error.code) {
    case 8:
        return STATUS_NO_MEMORY;
    case 126:
        return STATUS_DLL_NOT_FOUND;
    case 127:
        return STATUS_ENTRYPOINT_NOT_FOUND;
    case 1114:
        return STATUS_DLL_INIT_FAILED;
    case 193:
        return (NTSTATUS)0xc000007b;
    case 120:
        return STATUS_NOT_IMPLEMENTED;
    default:
        return STATUS_INVALID_PARAMETER;
    }
}
static int narrow(char *out, const UNICODE_STRING *s) {
    if (!s || s->Length & 1 || s->Length / 2 >= W32_PATH_MAX || (!s->Buffer && s->Length))
        return 0;
    return w32_utf16_path(s->Buffer,s->Length/2,out,W32_PATH_MAX);
}
NTSTATUS W32API LdrLoadDll(const WCHAR *path, ULONG *flags, UNICODE_STRING *name, void **base) {
    (void)path;
    char text[W32_PATH_MAX];
    if (base)
        *base = 0;
    if (!loader || !base || !narrow(text, name))
        return STATUS_INVALID_PARAMETER;
    /* SearchPath is an optional semicolon list for this call, restored while
     * still holding the recursive lock. ASCII/ACP paths are the first target. */
    char search[W32_PATH_MAX];
    const char *saved = loader->path;
    RtlEnterCriticalSection(&loader->lock);
    if (path) {
        UNICODE_STRING p;
        RtlInitUnicodeString(&p, path);
        if (!narrow(search, &p)) {
            RtlLeaveCriticalSection(&loader->lock);
            return STATUS_INVALID_PARAMETER;
        }
        loader->path = search;
    }
    struct w32_module *m;
    int ok = w32_ldr_load(loader, text, flags ? *flags : 0, &m);
    loader->path = saved;
    if (ok)
        *base = m->pe.image;
    NTSTATUS status = ok ? 0 : result();
    w32_diag(ok ? "library" : "library-miss", ok ? m->name : text, "load");
    RtlLeaveCriticalSection(&loader->lock);
    return status;
}
NTSTATUS W32API LdrUnloadDll(void *base) {
    struct w32_module *m = handle(base);
    if (!m)
        return STATUS_DLL_NOT_FOUND;
    return w32_ldr_free(loader, m) ? 0 : STATUS_INVALID_PARAMETER;
}
NTSTATUS W32API LdrGetDllHandle(const WCHAR *path, ULONG *flags, UNICODE_STRING *name,
                                void **base) {
    (void)path;
    (void)flags;
    char text[W32_PATH_MAX];
    if (base)
        *base = 0;
    if (!loader || !base || (name && !narrow(text, name))) {
        w32_module_trace(2, 0, 0, (ULONG)(uintptr_t)name, 0, STATUS_INVALID_PARAMETER, 2);
        return STATUS_INVALID_PARAMETER;
    }
    RtlEnterCriticalSection(&loader->lock);
    struct w32_module *m = w32_ldr_module(loader, name ? text : 0);
    if (m)
        *base = m->pe.image;
    NTSTATUS status = m ? 0 : STATUS_DLL_NOT_FOUND;
    /* The private diagnostic transport and header capture are resident-only;
     * retaining this lock pins the image even for recursive loader callers. */
    w32_module_trace(2, name ? text : 0, sizeof(text), (ULONG)(uintptr_t)name, *base, status, name ? 0 : 1);
    RtlLeaveCriticalSection(&loader->lock);
    return status;
}
/* fx-d3dsav round 2: Wine's DirectDraw (wineddraw.dll) hands a process whose
 * GL provider refused WineD3D to the authored DirectDraw (Wine 9 platform
 * patch, dlls/ddraw/main.c), the module ddraw.dll. fx-wormsdd: LoadLibrary
 * ("ddraw.dll") names it in every process again (no load-time Direct3D
 * classification); the export stays the private name Wine's patch asks.
 * Under the whole-process ddraw-wined3d entry the module ddraw.dll is
 * Wine's (store alias) and this returns it, as LoadLibrary does. Private
 * graphics-stack glue, cdecl. */
void *w32_ldr_authored_ddraw(void) {
    if (!loader)
        return 0;
    RtlEnterCriticalSection(&loader->lock);
    struct w32_module *m;
    int ok = w32_ldr_load(loader, "ddraw.dll", 0, &m);
    w32_diag(ok ? "library" : "library-miss", "ddraw.dll", "authored");
    RtlLeaveCriticalSection(&loader->lock);
    return ok ? m->pe.image : 0;
}
NTSTATUS W32API LdrGetProcedureAddress(void *base, ANSI_STRING *name, ULONG ordinal,
                                       void **address) {
    if (address)
        *address = 0;
    if (!loader)
        return STATUS_INVALID_PARAMETER;
    NTSTATUS locked = RtlEnterCriticalSection(&loader->lock);
    if (locked)
        return locked;
    struct w32_module *m = handle(base);
    if (!m || !address) {
        w32_proc_trace(m ? m->name : 0, 0, ordinal, base, 0, STATUS_INVALID_PARAMETER,
                       (ULONG)(uintptr_t)__builtin_return_address(0), 2);
        RtlLeaveCriticalSection(&loader->lock);
        return STATUS_INVALID_PARAMETER;
    }
    char text[256];
    const char *symbol = 0;
    if (name) {
        if (name->Length >= sizeof(text) || (!name->Buffer && name->Length)) {
            w32_proc_trace(m->name, 0, ordinal, base, 0, STATUS_INVALID_PARAMETER,
                           (ULONG)(uintptr_t)__builtin_return_address(0), 2);
            RtlLeaveCriticalSection(&loader->lock);
            return STATUS_INVALID_PARAMETER;
        }
        w32_copy(text, name->Buffer, name->Length);
        text[name->Length] = 0;
        symbol = text;
    }
    *address = w32_ldr_proc(loader, m, symbol, ordinal, 0xffffffffu);
    NTSTATUS status = *address ? 0 : result();
    w32_proc_trace(m->name, symbol, ordinal, base, *address, status,
                   (ULONG)(uintptr_t)__builtin_return_address(0), 0);
    char number[12];
    if (!symbol) {
        unsigned at = 0, value = ordinal;
        char reverse[10];
        do { reverse[at++] = (char)('0' + value % 10); value /= 10; } while (value);
        number[0] = '#';
        unsigned n = at;
        while (at) { number[n - at + 1] = reverse[at - 1]; at--; }
        number[n + 1] = 0;
        symbol = number;
    }
    w32_diag(*address ? "lookup" : "lookup-miss", m->name, symbol);
    RtlLeaveCriticalSection(&loader->lock);
    return status;
}
NTSTATUS W32API LdrDisableThreadCalloutsForDll(void *base) {
    struct w32_module *m = handle(base);
    if (!m)
        return STATUS_DLL_NOT_FOUND;
    if (m->tls_index != 0xffffffffu)
        return STATUS_INVALID_PARAMETER;
    m->disable_threads = 1;
    m->entry.Flags |= 0x40000; /* LDRP_DONT_CALL_FOR_THREADS */
    return 0;
}
/* LDR_ADDREF_DLL_PIN (1) keeps the module loaded for the life of the process
 * (load count reported as 0xffff); otherwise one more load reference. */
NTSTATUS W32API LdrAddRefDll(ULONG flags, void *base) {
    if (!loader || flags & ~1u)
        return STATUS_INVALID_PARAMETER;
    RtlEnterCriticalSection(&loader->lock);
    struct w32_module *m = handle(base);
    if (m) {
        if (flags & 1)
            m->references = 0x7fffffffu;
        else if (m->references < 0x7fffffffu)
            m->references++;
        if (m->entry.LoadCount != 0xffff)
            m->entry.LoadCount = (flags & 1) || m->references > 65535 ? 65535 : m->references;
    }
    RtlLeaveCriticalSection(&loader->lock);
    return m ? 0 : STATUS_DLL_NOT_FOUND;
}
NTSTATUS W32API LdrLockLoaderLock(ULONG flags, ULONG *disposition, ULONG *cookie) {
    if (!loader || !cookie || flags & ~3u)
        return STATUS_INVALID_PARAMETER;
    int acquired = (flags & 2) ? RtlTryEnterCriticalSection(&loader->lock)
                               : !RtlEnterCriticalSection(&loader->lock);
    if (disposition)
        *disposition = acquired ? 1 : 2;
    *cookie = acquired ? loader->services->thread_id(loader->services->opaque) : 0;
    return 0;
}
NTSTATUS W32API LdrUnlockLoaderLock(ULONG flags, ULONG cookie) {
    if (!loader || flags & ~1u || !cookie ||
        cookie != loader->services->thread_id(loader->services->opaque))
        return STATUS_INVALID_PARAMETER;
    return RtlLeaveCriticalSection(&loader->lock);
}
/* Resources. Type and Name are integer ids below 0x10000 or pointers to
 * NUL-terminated WCHAR names (compared exactly; kernel32 upcases first). */
struct w32_resource_info {
    uintptr_t Type, Name, Language; /* ULONG_PTR */
};
static struct w32_resource_key key(uintptr_t v) {
    struct w32_resource_key k = {0, 0};
    if (v >> 16)
        k.name = (const WCHAR *)(uintptr_t)v;
    else
        k.id = (ULONG)v;
    return k;
}
#define LANG_PRIMARY(l) ((l) & 0x3ff)
/* fx-l10n: the UI languages a LANG_NEUTRAL lookup falls back to (MUI model,
 * docs/design/localization.md 5.4). kernel32 publishes them, read from the
 * user's and the machine's desktop.cfg, before its first resource lookup;
 * until then both are US English, the behaviour before fx-l10n. */
static volatile uint16_t ui_user = 0x409, ui_system = 0x409;
void W32API w32_set_ui_languages(uint16_t user, uint16_t system) {
    ui_user = user ? user : 0x409;
    ui_system = system ? system : 0x409;
}
static NTSTATUS return_language(uint16_t *lang, uint16_t value) {
    if (!lang)
        return STATUS_INVALID_PARAMETER;
    NTSTATUS s = w32_nt_probe_write(lang, sizeof(*lang));
    return s ? s : w32_nt_copy(lang, &value, sizeof(value));
}
NTSTATUS W32API NT_SERVICE(NtQueryDefaultUILanguage)(uint16_t *lang) {
    return return_language(lang, ui_user);
}
NTSTATUS W32API NT_SERVICE(NtQueryInstallUILanguage)(uint16_t *lang) {
    return return_language(lang, ui_system);
}
/* Language fallback (Wine 10 dlls/ntdll/resource.c find_entry): requested,
 * its primary language (SUBLANG_NEUTRAL), neutral; for a LANG_NEUTRAL
 * request the user UI language and its primary language (unless
 * SUBLANG_SYS_DEFAULT), the system UI language and its primary language;
 * then US English, English and, as before fx-l10n, any entry. The thread
 * locale step of Wine is left out: CiukiOS's thread locale is the regional
 * format, which does not choose the UI language (localization.md D5). */
static NTSTATUS find(void *base, const struct w32_resource_info *info, ULONG level, void **out) {
    if (out)
        *out = 0;
    if (!loader || !info || !out || !level || level > 3)
        return STATUS_INVALID_PARAMETER;
    RtlEnterCriticalSection(&loader->lock);
    struct w32_module *m = handle(base);
    NTSTATUS status = (NTSTATUS)0xc000008a; /* STATUS_RESOURCE_TYPE_NOT_FOUND */
    if (!m)
        status = STATUS_INVALID_PARAMETER;
    else if (m->pe.dirs[2].size) {
        struct w32_resource_key keys[3] = {key(info->Type), key(info->Name), {0, 0}};
        if (level < 3) {
            if (w32_pe_resource_lookup(&m->pe, keys, level, out))
                status = 0;
            else if (level == 2 && w32_pe_resource_lookup(&m->pe, keys, 1, out))
                status = (NTSTATUS)0xc000008b; /* STATUS_RESOURCE_NAME_NOT_FOUND */
            *out = status ? 0 : *out;
        } else {
            ULONG lang = info->Language & 0xffff, n = 0, order[10];
            order[n++] = lang;
            order[n++] = LANG_PRIMARY(lang);
            order[n++] = 0;
            if (!LANG_PRIMARY(lang)) {
                ULONG user = ui_user, system = ui_system;
                if ((lang >> 10) != 2) { /* SUBLANG_SYS_DEFAULT asks for the system default only */
                    order[n++] = user;
                    order[n++] = LANG_PRIMARY(user);
                }
                order[n++] = system;
                order[n++] = LANG_PRIMARY(system);
            }
            order[n++] = 0x409;
            order[n++] = 9;
            order[n++] = 0xffffffffu;
            status = (NTSTATUS)0xc000008b;
            if (!w32_pe_resource_lookup(&m->pe, keys, 1, out))
                status = (NTSTATUS)0xc000008a;
            else if (w32_pe_resource_lookup(&m->pe, keys, 2, out)) {
                status = (NTSTATUS)0xc0000204; /* STATUS_RESOURCE_LANG_NOT_FOUND */
                for (ULONG i = 0; i < n && status; i++) {
                    int seen = 0;
                    for (ULONG k = 0; k < i; k++)
                        seen |= order[k] == order[i];
                    if (seen)
                        continue;
                    keys[2].id = order[i];
                    if (w32_pe_resource_lookup(&m->pe, keys, 3, out))
                        status = 0;
                }
            }
            if (status)
                *out = 0;
        }
    }
    RtlLeaveCriticalSection(&loader->lock);
    return status;
}
NTSTATUS W32API LdrFindResource_U(void *base, const struct w32_resource_info *info, ULONG level,
                                  void **entry) {
    return find(base, info, level, entry);
}
NTSTATUS W32API LdrFindResourceDirectory_U(void *base, const struct w32_resource_info *info,
                                           ULONG level, void **directory) {
    if (level >= 3)
        return STATUS_INVALID_PARAMETER;
    return find(base, info, level, directory);
}
NTSTATUS W32API LdrAccessResource(void *base, const void *entry, void **address, ULONG *size) {
    if (!loader || !entry)
        return STATUS_INVALID_PARAMETER;
    RtlEnterCriticalSection(&loader->lock);
    struct w32_module *m = handle(base);
    NTSTATUS status = STATUS_INVALID_PARAMETER;
    if (m) {
        uintptr_t e = (uintptr_t)entry, lo = (uintptr_t)m->pe.image + m->pe.dirs[2].rva;
        if (e >= lo && m->pe.dirs[2].size >= 16 && e - lo <= m->pe.dirs[2].size - 16) {
            ULONG rva = w32_u32(entry), n = w32_u32((const uint8_t *)entry + 4);
            void *data = w32_pe_span(&m->pe, rva, n);
            if (data) {
                if (address)
                    *address = data;
                if (size)
                    *size = n;
                status = 0;
            }
        }
    }
    RtlLeaveCriticalSection(&loader->lock);
    return status;
}
/* Image helpers used by the reused DLLs and kernel32. Loaded modules are
 * bounds-checked; other mappings get the Windows header checks only. */
void *W32API RtlImageNtHeader(void *base) {
    if (!base)
        return 0;
    struct w32_module *m = loader ? handle(base) : 0;
    const uint8_t *b = base;
    if (b[0] != 'M' || b[1] != 'Z')
        return 0;
    ULONG off = w32_u32(b + 60);
    if (off >= 0x10000000 || (m && (m->pe.headers < 248 || off > m->pe.headers - 248)))
        return 0;
    return w32_u32(b + off) == 0x4550 ? (void *)(b + off) : 0;
}
void *W32API RtlImageDirectoryEntryToData(void *base, BOOLEAN image, uint16_t index, ULONG *size) {
    uint8_t *nt = RtlImageNtHeader((void *)((uintptr_t)base & ~(uintptr_t)3));
    if (size)
        *size = 0;
    if (!nt || w32_u16(nt + 24) != 0x10b || index >= w32_u32(nt + 24 + 92))
        return 0;
    ULONG rva = w32_u32(nt + 24 + 96 + index * 8), n = w32_u32(nt + 24 + 100 + index * 8);
    if (!rva)
        return 0;
    uint8_t *b = (uint8_t *)((uintptr_t)base & ~(uintptr_t)3);
    if (!image && index != 4) {
        /* A file mapped as data: translate the RVA through the sections. */
        ULONG count = w32_u16(nt + 6), table = 24 + w32_u16(nt + 20), found = 0;
        for (ULONG i = 0; i < count && !found; i++) {
            const uint8_t *t = nt + table + i * 40;
            ULONG va = w32_u32(t + 12), raw = w32_u32(t + 16), span = w32_u32(t + 8);
            if (span < raw)
                span = raw;
            if (rva >= va && rva - va < span && rva - va < raw) {
                rva = rva - va + w32_u32(t + 20);
                found = 1;
            }
        }
        if (!found && rva >= w32_u32(nt + 24 + 60))
            return 0;
    }
    if (size)
        *size = n;
    return b + rva;
}

int W32API CiukiThreadAttach(void){return loader&&w32_ldr_thread_attach(loader,NtCurrentTeb());}
void W32API CiukiThreadDetach(void){if(loader)w32_ldr_thread_detach(loader,NtCurrentTeb());}
/* fx-exitq3: LdrShutdownProcess. Only the DLL_PROCESS_DETACH notifications:
 * the images stay mapped and no other thread's record is touched until the
 * kernel ends the process (loader.c w32_ldr_process_detach). */
void W32API CiukiProcessDetach(void){if(loader)w32_ldr_process_detach(loader);}
/* fx-exitproc: ExitProcess in the Windows order (Microsoft, ExitProcess
 * remarks; Wine 10.0 RtlExitUserProcess: loader lock, NtTerminateProcess(0),
 * LdrShutdownProcess; ReactOS kernel32 ExitProcess: PEB lock,
 * NtTerminateProcess(NULL), LdrShutdownProcess).
 *  1. The loader lock (FastPebLock, which also serializes w32srv
 *     transactions), so no peer is left inside a DllMain or a transaction.
 *  2. The kernel terminates every other thread, without DLL_THREAD_DETACH,
 *     and signals them (W32_S_EXIT_THREADS).
 *  3. This thread becomes the exit thread: a lock a terminated peer held is
 *     orphaned and taken over instead of waited for, and a transaction it
 *     left in flight is abandoned.
 *  4. DLL_PROCESS_DETACH, lpReserved non-NULL, with no other thread alive.
 * The caller then terminates the process (w32_terminate). */
void W32API CiukiProcessExit(ULONG code){
    w32_server_exit_lock();
    struct ciuki_w32_system_args a={.header={1,sizeof(a),W32_SYSTEM,0},.action=W32_S_EXIT_THREADS,.value=code};
    w32_ciuki_call(&a,sizeof(a));
    const struct w32_services *s=w32_get_services();
    if(s && s->thread_id)w32_process_exit_begin(s->thread_id(s->opaque));
    w32_server_exit_abandon();
    CiukiProcessDetach();
}
