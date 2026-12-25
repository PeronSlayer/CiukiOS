/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright 2026 CiukiOS contributors. */
#ifndef CIUKI_W32_LDR_H
#define CIUKI_W32_LDR_H
#include "ntdll.h"
#define W32_MAX_SECTIONS 96
#define W32_MAX_MODULES 256
#define W32_MAX_TLS 64
#define W32_PATH_MAX 1024
/* Private loader path encoding is UTF-8; public ANSI text uses ACP1252. */
int w32_utf16_path(const WCHAR *, ULONG, char *, ULONG);
int w32_utf8_path(const char *, WCHAR *, ULONG);
WCHAR w32_acp_character(uint8_t);
/* Compatibility names preserve the F5 API; layout lives in the mechanism. */
#include "../../../pe/pe.h"
#define w32_error pe_error
#define w32_section pe_section
#define w32_directory pe_directory
#define w32_pe pe_image
int w32_pe_parse(struct w32_pe *, const void *, ULONG, struct w32_error *);
int w32_pe_copy_image(struct w32_pe *, void *);
int w32_pe_validate(struct w32_pe *);
int w32_pe_relocate(struct w32_pe *, ULONG);
void *w32_pe_span(struct w32_pe *, ULONG, ULONG);
const char *w32_pe_string(struct w32_pe *, ULONG);
int w32_pe_write(struct w32_pe *, ULONG, ULONG);
int w32_pe_protect(struct w32_pe *, const struct w32_services *);
int w32_pe_resource_write(struct w32_pe *, const struct w32_services *, uintptr_t);
int w32_ldr_resource_write(uintptr_t);
struct w32_resource_key {
    ULONG id;
    const WCHAR *name;
};
int w32_pe_resource(struct w32_pe *, struct w32_resource_key, struct w32_resource_key, ULONG,
                    const void **, ULONG *);
int w32_pe_resource_lookup(struct w32_pe *, const struct w32_resource_key *, ULONG, void **);
struct w32_loader;
int w32_installer_intercept(struct w32_loader *,const char *);
enum { W32_LOAD_DATAFILE = 2, W32_LOAD_ALTERED_SEARCH = 8, W32_LOAD_EXECUTABLE = 0x10000 };
struct w32_builtin {
    const char *name, *path, *sha256;
    ULONG base, size;
    uint16_t version[4];
};
struct w32_ldr_entry {
    LIST_ENTRY InLoadOrderLinks, InMemoryOrderLinks, InInitializationOrderLinks;
    void *DllBase, *EntryPoint;
    ULONG SizeOfImage;
    UNICODE_STRING FullDllName, BaseDllName;
    ULONG Flags;
    uint16_t LoadCount, TlsIndex;
    union {
        LIST_ENTRY HashLinks;
        struct {
            void *SectionPointer;
            ULONG CheckSum;
        };
    };
    union {
        ULONG TimeDateStamp;
        void *LoadedImports;
    };
    void *EntryPointActivationContext;
    void *PatchInformation;
};
#ifndef W32_HOST_MODEL
/* NT 5.1 SP2/SP3 LDR_DATA_TABLE_ENTRY. */
_Static_assert(sizeof(struct w32_ldr_entry) == 0x50, "XP LDR_DATA_TABLE_ENTRY");
_Static_assert(offsetof(struct w32_ldr_entry, InLoadOrderLinks) == 0, "LDR load order");
_Static_assert(offsetof(struct w32_ldr_entry, InMemoryOrderLinks) == 8, "LDR memory order");
_Static_assert(offsetof(struct w32_ldr_entry, InInitializationOrderLinks) == 0x10, "LDR init order");
_Static_assert(offsetof(struct w32_ldr_entry, DllBase) == 0x18, "LDR DllBase");
_Static_assert(offsetof(struct w32_ldr_entry, EntryPoint) == 0x1c, "LDR EntryPoint");
_Static_assert(offsetof(struct w32_ldr_entry, SizeOfImage) == 0x20, "LDR SizeOfImage");
_Static_assert(offsetof(struct w32_ldr_entry, FullDllName) == 0x24, "LDR FullDllName");
_Static_assert(offsetof(struct w32_ldr_entry, BaseDllName) == 0x2c, "LDR BaseDllName");
_Static_assert(offsetof(struct w32_ldr_entry, Flags) == 0x34, "LDR Flags");
_Static_assert(offsetof(struct w32_ldr_entry, LoadCount) == 0x38, "LDR LoadCount");
_Static_assert(offsetof(struct w32_ldr_entry, TlsIndex) == 0x3a, "LDR TlsIndex");
_Static_assert(offsetof(struct w32_ldr_entry, HashLinks) == 0x3c, "LDR HashLinks");
_Static_assert(offsetof(struct w32_ldr_entry, TimeDateStamp) == 0x44, "LDR TimeDateStamp");
_Static_assert(offsetof(struct w32_ldr_entry, EntryPointActivationContext) == 0x48, "LDR context");
_Static_assert(offsetof(struct w32_ldr_entry, PatchInformation) == 0x4c, "LDR PatchInformation");
#endif
struct w32_module {
    struct w32_ldr_entry entry;
    struct w32_module *next;
    struct w32_pe pe;
    WCHAR wide_path[W32_PATH_MAX], wide_name[256];
    char path[W32_PATH_MAX], name[W32_PATH_MAX];
    ULONG references, busy, load_flags, load_order, initialization_order, tls_index;
    ULONG tls_template, tls_size, tls_zero, tls_alignment;
    struct w32_module *dependencies[W32_MAX_MODULES];
    ULONG dependency_count;
    uint8_t state, builtin, disable_threads, mark;
};
struct w32_ldr_thread {
    struct w32_ldr_thread *next;
    struct w32_teb *teb;
    void *tls[W32_MAX_TLS];
    ULONG sizes[W32_MAX_TLS];
};
struct w32_loader {
    const struct w32_services *services;
    RTL_CRITICAL_SECTION lock;
    struct w32_module *modules, *main;
    struct w32_ldr_thread *threads;
    struct w32_peb *peb;
    struct w32_peb_ldr lists; /* bootstrap storage for standalone loads */
    struct w32_peb_ldr *data;
    void *loader_heap;
    LIST_ENTRY hash[32];
    const struct w32_builtin *builtins;
    ULONG builtin_count, module_count, sequence;
    char exe_directory[W32_PATH_MAX], current_directory[W32_PATH_MAX];
    char system_directory[W32_PATH_MAX], windows_directory[W32_PATH_MAX];
    const char *path;
    const char *altered_directory; /* only while binding this load's imports */
    struct w32_error error;
    uint8_t tls_used[W32_MAX_TLS];
    ULONG transaction_depth, collecting;
    uint8_t process_start, terminating;
    /* fx-hlplay-gl: the delay-load thunk for SYMBOL of MODULE when a static
     * import is redirected by a shim (ddraw.dll -> wineddraw.dll for a
     * ddraw-wined3d importer); NULL binds at load time. Set by ntdll. */
    void *(*delay_import)(struct w32_loader *, const char *module, const char *symbol);
};
/* fx-hlplay-gl: ntdll's delay-load thunks (ntdll/delay_import.c). */
void *w32_delay_import(struct w32_loader *, const char *, const char *);
void *w32_delay_target(struct w32_loader *, unsigned);
unsigned w32_delay_index(const char *, const char *);
int w32_builtin_validate(const struct w32_builtin *, ULONG, struct w32_error *);
void w32_ldr_init(struct w32_loader *, const struct w32_services *, struct w32_peb *);
int w32_ldr_load(struct w32_loader *, const char *, ULONG, struct w32_module **);
int w32_ldr_free(struct w32_loader *, struct w32_module *);
void w32_ldr_shutdown(struct w32_loader *);
/* fx-exitq3: ExitProcess's DLL_PROCESS_DETACH only; images stay mapped. */
void w32_ldr_process_detach(struct w32_loader *);
struct w32_module *w32_ldr_module(struct w32_loader *, const char *);
const char *w32_ldr_store_name(const struct w32_loader *, const char *); /* fx-d3dinteg */
const char *w32_ldr_import_name(const struct w32_loader *, const char *, const char *); /* fx-d3dinteg */
void *w32_ldr_authored_ddraw(void); /* fx-d3dsav round 2: ntdll export for wineddraw.dll */
void *w32_ldr_proc(struct w32_loader *, struct w32_module *, const char *, ULONG, ULONG);
int w32_ldr_thread_attach(struct w32_loader *, struct w32_teb *);
void w32_ldr_thread_detach(struct w32_loader *, struct w32_teb *);
void w32_ldr_bind(struct w32_loader *);
int w32_ldr_start_message(const struct w32_loader *, const char *, char *, ULONG);
NTSTATUS w32_ldr_start_process(struct w32_loader *, const char *, struct w32_module **);
struct w32_resource_info;
NTSTATUS W32API LdrFindResource_U(void *, const struct w32_resource_info *, ULONG, void **);
NTSTATUS W32API LdrFindResourceDirectory_U(void *, const struct w32_resource_info *, ULONG,
                                           void **);
NTSTATUS W32API LdrAccessResource(void *, const void *, void **, ULONG *);
/* fx-l10n: UI languages of LANG_NEUTRAL resource lookups (published by kernel32). */
void W32API w32_set_ui_languages(uint16_t user, uint16_t system);
NTSTATUS W32API NtQueryDefaultUILanguage(uint16_t *);
NTSTATUS W32API NtQueryInstallUILanguage(uint16_t *);
void *W32API RtlImageNtHeader(void *);
void *W32API RtlImageDirectoryEntryToData(void *, BOOLEAN, uint16_t, ULONG *);
NTSTATUS W32API LdrLoadDll(const WCHAR *, ULONG *, UNICODE_STRING *, void **);
NTSTATUS W32API LdrUnloadDll(void *);
NTSTATUS W32API LdrGetDllHandle(const WCHAR *, ULONG *, UNICODE_STRING *, void **);
NTSTATUS W32API LdrGetProcedureAddress(void *, ANSI_STRING *, ULONG, void **);
NTSTATUS W32API LdrDisableThreadCalloutsForDll(void *);
NTSTATUS W32API LdrLockLoaderLock(ULONG, ULONG *, ULONG *);
NTSTATUS W32API LdrUnlockLoaderLock(ULONG, ULONG);
BOOLEAN W32API RtlDllShutdownInProgress(void);
/* fx-exitproc: ExitProcess steps 1-3 (ldr_exports.c); the caller terminates. */
void W32API CiukiProcessExit(ULONG);
#endif
