/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include "adapter/linux.h"
#include <w32/store.h>
#include <w32/kernel32.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../../src/probes/win32_dialogs/controller.h"
#include "../../../src/probes/win32_restart/controller.h"
#include "../../../src/probes/win32_upper/controller.h"
#include "../../../src/probes/win32_kernel32/controller.h"
#include "../../../src/probes/win32_core/controller.h"
#include "../../../src/probes/win32_gl/controller.h"
extern void w32_kernel_model_init(const char *, uint32_t *, uint32_t *);
extern void w32_kernel_model_finish(void);
extern void w32_kernel_model_observe_protection(void);
extern void w32_kernel_model_check_raw_image(uint32_t, uint32_t, uint32_t);
extern void *W32API GetProcAddress(HANDLE,const char *);

extern void w32_kernel_model_release_word(uint32_t);
#define CHECK(c)                                                                                   \
    do {                                                                                           \
        if (!(c)) {                                                                                \
            fprintf(stderr, "runtime FAIL line %d: %s\n", __LINE__, #c);                           \
            exit(1);                                                                               \
        }                                                                                          \
    } while (0)
static LONG handler(struct w32_exception *e, struct w32_seh *frame, struct w32_context *c,
                    struct w32_seh **dispatch) {
    (void)e;
    (void)frame;
    (void)c;
    (void)dispatch;
    return ExceptionContinueExecution;
}
static LONG filter(struct w32_exception_pointers *p) {
    return p->ExceptionRecord->ExceptionCode == 0xdead ? -1 : 0;
}
extern int w32_kernel32_runtime(void);
extern int w32_kernel32_fixed_alloc(void);
extern void w32_kernel_model_spawn_test(void);
extern void w32_kernel_model_spawn_edges(void);
static int runtime(void) {
    RTL_CRITICAL_SECTION *cs = host.services.alloc(0, sizeof(*cs));
    CHECK(cs);
    CHECK(!RtlInitializeCriticalSection(cs));
    cs->OwningThread = 99;
    w32_kernel_model_release_word((ULONG)(uintptr_t)&cs->OwningThread);
    CHECK(!RtlEnterCriticalSection(cs) && cs->RecursionCount == 1);
    CHECK(!RtlEnterCriticalSection(cs) && cs->RecursionCount == 2);
    CHECK(!RtlLeaveCriticalSection(cs) && !RtlLeaveCriticalSection(cs) && !cs->OwningThread);
    host.services.free(0, cs, sizeof(*cs));
    /* fx-q3cpu: Wine 10.0's heap makes the first heap the main process heap,
     * which is never destroyed; the loader creates it first in a process. */
    if (!host.peb.ProcessHeap) host.peb.ProcessHeap = RtlCreateHeap(HEAP_GROWABLE, 0, 0x100000, 0x10000, 0, 0);
    CHECK(host.peb.ProcessHeap);
    void *heap = RtlCreateHeap(HEAP_GROWABLE | HEAP_FREE_CHECKING_ENABLED, 0, 65536, 4096, 0, 0);
    CHECK(heap);
    unsigned char *block = RtlAllocateHeap(heap, HEAP_ZERO_MEMORY, 31);
    CHECK(block);
    for (unsigned i = 0; i < 31; i++)
        CHECK(!block[i]);
    block[0] = 0x5a;
    block = RtlReAllocateHeap(heap, HEAP_ZERO_MEMORY, block, 70000);
    CHECK(block && block[0] == 0x5a && RtlSizeHeap(heap, 0, block) == 70000);
    CHECK(RtlFreeHeap(heap, 0, block));
    CHECK(!RtlDestroyHeap(heap));
    struct w32_seh frame = {host.teb.Tib.ExceptionList, handler};
    host.teb.Tib.ExceptionList = &frame;
    host.teb.Tib.StackLimit = &frame;
    host.teb.Tib.StackBase = &frame + 1;
    struct w32_exception exception = {.ExceptionCode = 0xdead};
    struct w32_context context = {0};
    CHECK(!w32_dispatch_user_exception(&exception, &context));
    host.teb.Tib.ExceptionList = frame.Prev;
    SetUnhandledExceptionFilter(filter);
    CHECK(!w32_dispatch_user_exception(&exception, &context));
    SetUnhandledExceptionFilter(0);
    puts("PASS kernel heap critical waits SEH filter");
    return 0;
}
static int startup(void) {
    struct w32_loader loader;
    w32_ldr_init(&loader, &host.services, &host.peb);
    struct w32_module *main;
    CHECK(!w32_ciuki_start(&loader, &host.peb, "/compiled-tls.exe", "\"two  spaces\" /x", "C:\\",
                           "PATH=C:\\TOOLS\0TEMP=C:\\TEMP\0CIUKI_SHELL_SHOW=7\0\0", &main));
    CHECK((host.peb.ProcessParameters->WindowFlags&1) && host.peb.ProcessParameters->ShowWindowFlags==7);
    /* q3exec: Windows 98's IO.SYS defaults complete the native environment;
     * the inherited TEMP wins, the absent TMP is C:\WINDOWS\TEMP. */
    {
        static const char expected[] = "PATH=C:\\TOOLS\0TEMP=C:\\TEMP\0CIUKI_SHELL_SHOW=7\0TMP=C:\\WINDOWS\\TEMP\0";
        const WCHAR *env = host.peb.ProcessParameters->Environment;
        for (unsigned i = 0; i < sizeof(expected); i++) CHECK(env[i] == (unsigned char)expected[i]);
    }
    CHECK(main && loader.main == main && host.peb.ImageBaseAddress == main->pe.image);
    CHECK(host.teb.ThreadLocalStoragePointer && main->tls_index < 64);
    unsigned char *tls = host.teb.ThreadLocalStoragePointer[main->tls_index];
    CHECK(tls && tls[0] == 1 && tls[3] == 4 && tls[4] == 0 && tls[11] == 0);
    const char *command = "\"two  spaces\" /x";
    for (unsigned i = 0; command[i]; i++)
        CHECK(host.peb.ProcessParameters->CommandLine.Buffer[i] == (unsigned char)command[i]);
    CHECK(loader.path && !w32_strcmp(loader.path, "C:\\TOOLS"));
    struct w32_module *copy;
    CHECK(w32_ldr_load(&loader, "/compiled-tls.exe", W32_LOAD_DATAFILE, &copy));
    CHECK(copy->pe.image != main->pe.image && copy->tls_index == 0xffffffffu);
    CHECK(w32_ldr_free(&loader, copy));
    struct w32_module *relocated;
    CHECK(w32_ldr_load(&loader,"/reloc-highlow.exe",0,&relocated));
    CHECK(relocated->pe.base!=relocated->pe.preferred);
    CHECK(w32_u32(relocated->pe.image+0x1001)==0x402000u+relocated->pe.base-relocated->pe.preferred);
    CHECK(w32_ldr_free(&loader,relocated));
    puts("PASS kernel forced relocation COW");
    w32_ldr_shutdown(&loader);
    RtlDestroyHeap(host.peb.ProcessHeap);
    host.peb.ProcessHeap = 0;
    puts("PASS kernel startup parameters TLS DATAFILE");
    return 0;
}
static int raw_protect(const char *path) {
    struct w32_loader loader;
    struct w32_module *m;
    w32_ldr_init(&loader, &host.services, &host.peb);
    w32_kernel_model_observe_protection();
    CHECK(w32_ldr_load(&loader, path, 0, &m));
    CHECK(m->pe.size == 0x801000);
    w32_kernel_model_check_raw_image(m->pe.base, m->pe.size, 0);
    /* Exercise credit creation, then retain a private COW page across the
     * same large rebind walk. The section's immutable bytes must stay zero. */
    CHECK(host.services.protect(&host, m->pe.image + 4096, m->pe.size - 4096, W32_PROT_READ | W32_PROT_WRITE));
    m->pe.image[4096] = 0x5a;
    CHECK(host.services.protect(&host, m->pe.image + 4096, m->pe.size - 4096, W32_PROT_READ));
    CHECK(host.services.protect(&host, m->pe.image + 4096, m->pe.size - 4096, W32_PROT_READ | W32_PROT_EXEC));
    CHECK(m->pe.image[4096] == 0x5a);
    w32_kernel_model_check_raw_image(m->pe.base, m->pe.size, 1);
    /* fx-hostred2: NOACCESS clears, and RX restores, the Present bit of every
     * section entry: the same walk, with real PTE changes to slice. */
    CHECK(host.services.protect(&host, m->pe.image + 4096, m->pe.size - 4096, 0));
    CHECK(host.services.protect(&host, m->pe.image + 4096, m->pe.size - 4096, W32_PROT_READ | W32_PROT_EXEC));
    CHECK(m->pe.image[4096] == 0x5a);
    w32_kernel_model_check_raw_image(m->pe.base, m->pe.size, 2);
    w32_ldr_shutdown(&loader);
    puts("PASS fully raw image permissions COW isolation and bounded PTE work");
    return 0;
}
extern HANDLE W32API GetModuleHandleA(const char *);
extern HANDLE W32API FindResourceA(HANDLE, const char *, const char *);
extern HANDLE W32API LoadResource(HANDLE, HANDLE);
extern DWORD W32API SizeofResource(HANDLE, HANDLE);
extern void *W32API LockResource(HANDLE);
extern NTSTATUS W32API LdrAccessResource(void *, const void *, void **, ULONG *);
static void dialogs_resources(HANDLE module) {
    const unsigned types[] = {5, 4}, ids[] = {600, 601};
    for (unsigned i = 0; i < 2; i++) {
        HANDLE r = FindResourceA(module, (void *)(uintptr_t)ids[i], (void *)(uintptr_t)types[i]);
        CHECK(r);
        HANDLE loaded = LoadResource(module, r);
        CHECK(loaded);
        const unsigned char *data = LockResource(loaded);
        CHECK(data);
        SetLastError(0);
        DWORD size = SizeofResource(module, r);
        printf("DIALOGS_RESOURCE id=%u size=%u error=%u\n", ids[i], size, GetLastError());
        CHECK(size && size < 65536);
        if (!i) CHECK(size >= 26 && w32_u16(data) == 1 && w32_u16(data + 2) == 0xffff);
        /* Marshal only bytes returned by the real kernel-backed loader to
         * the USER/GDI harness. Neither harness executes PE instructions. */
        printf("PE_RESOURCE %u ", ids[i]);
        for (DWORD j = 0; j < size; j++) printf("%02x", data[j]);
        puts("");
        ULONG n = 0;
        CHECK(!LdrAccessResource(module, r, 0, &n) && n == size);
        CHECK(!LdrAccessResource(module, r, 0, 0));
        CHECK(LdrAccessResource(module, (void *)(uintptr_t)1, 0, &n) == STATUS_INVALID_PARAMETER);
        SetLastError(0);
        CHECK(!SizeofResource(module, (void *)(uintptr_t)1) && GetLastError() == 1812);
    }
    puts("PASS dialogs compiled PE FindResource LoadResource LockResource SizeofResource");
}
static int restart_startup(void) {
    struct w32_loader loader;w32_ldr_init(&loader,&host.services,&host.peb);
    struct w32_file manifest;CHECK(w32_ciuki_store(&loader,&manifest));
    struct w32_module *main;
    CHECK(!w32_ciuki_start(&loader,&host.peb,W32_RESTART_PATH,"","C:\\","\0\0",&main));
    CHECK(GetModuleHandleA(0)==main->pe.image);
    struct ciuki_w32_memory_info q;
    void *p=(void *)(uintptr_t)W32_RESTART_RESULT_VA;
    CHECK(VirtualQuery(p,&q,sizeof(q))==sizeof(q)&&q.state==0x10000);
    CHECK(VirtualAlloc(p,4096,0x3000,4)==p);
    struct w32_restart_result *r=p;CHECK(!r->magic&&!r->done&&!r->release);
    CHECK(VirtualQuery(p,&q,sizeof(q))==sizeof(q)&&q.allocation_base==W32_RESTART_RESULT_VA&&q.protect==4);
    CHECK(VirtualFree(p,0,0x8000));w32_ldr_shutdown(&loader);
    if(host.peb.ProcessHeap)RtlDestroyHeap(host.peb.ProcessHeap);host.peb.ProcessHeap=0;
    puts("PASS restart compiled PE imports startup result=100d0000 free commit RW zero release");return 0;
}
static unsigned resource_filter_calls;
static LONG resource_test_filter(struct w32_exception_pointers *p) {
    CHECK(p->ExceptionRecord->ExceptionCode == 0xc0000005u);
    resource_filter_calls++;
    return 1;
}
static void resource_protection(struct w32_module *module) {
    /* H0: real kernel query/protection records and production exception
     * policy, with a synthetic AV. The H1 fixture tests a real PE store. */
    void *address=module->pe.image+module->pe.dirs[2].rva;
    CHECK(module->pe.dirs[2].size);
    struct w32_exception r={.ExceptionCode=0xc0000005u,.NumberParameters=2,
        .ExceptionInformation={1,(uintptr_t)address}};
    struct w32_context c={0};
    struct w32_exception_pointers p={&r,&c};
    w32_top_filter previous=SetUnhandledExceptionFilter(resource_test_filter);
    const DWORD protections[]={W32_PAGE_NOACCESS,W32_PAGE_READONLY|W32_PAGE_GUARD,
        W32_PAGE_EXECUTE_READ,W32_PAGE_READONLY|W32_PAGE_NOCACHE,W32_PAGE_READWRITE};
    DWORD old;
    struct ciuki_w32_memory_info q;
    for(unsigned i=0;i<sizeof(protections)/sizeof(protections[0]);i++){
        CHECK(VirtualProtect(address,1,protections[i],&old));
        CHECK(UnhandledExceptionFilter(&p)==1 && resource_filter_calls==i+1);
        CHECK(VirtualQuery(address,&q,sizeof(q))==sizeof(q) && q.protect==protections[i]);
    }
    unsigned calls=resource_filter_calls;
    CHECK(VirtualProtect(address,1,W32_PAGE_READONLY,&old));
    CHECK(UnhandledExceptionFilter(&p)==-1 && resource_filter_calls==calls);
    CHECK(VirtualQuery(address,&q,sizeof(q))==sizeof(q) && q.state==W32_MEM_COMMIT &&
          q.type==W32_MEM_IMAGE && q.protect==W32_PAGE_READWRITE);
    /* A read fault, a non-resource image address and a failed query must
     * all remain on the program's filter path. */
    r.ExceptionInformation[0]=0;
    CHECK(UnhandledExceptionFilter(&p)==1 && resource_filter_calls==++calls);
    r.ExceptionInformation[0]=1;r.ExceptionInformation[1]=(uintptr_t)module->pe.image;
    CHECK(UnhandledExceptionFilter(&p)==1 && resource_filter_calls==++calls);
    r.ExceptionInformation[1]=CIUKI_W32_LIMIT;
    CHECK(UnhandledExceptionFilter(&p)==1 && resource_filter_calls==++calls);
    SetUnhandledExceptionFilter(previous);
    puts("PASS resource recovery current READONLY image only; NOACCESS GUARD modifiers and query failure keep filter");
}
static int dialogs_startup(const char *path, uint32_t address) {
    /* Actual fixture imports, production loader, kernel32 and VM services.
     * PE callbacks are observed, never executed by this native H0 model. */
    struct w32_loader loader;
    w32_ldr_init(&loader, &host.services, &host.peb);
    struct w32_file manifest;
    CHECK(w32_ciuki_store(&loader, &manifest));
    struct w32_module *main;
    CHECK(!w32_ciuki_start(&loader, &host.peb, path, "", "C:\\", "\0\0", &main));
    CHECK(GetModuleHandleA(0) == main->pe.image);
    if (!w32_strcmp(path,W32_GL_PATH)) {
        struct w32_module *glu=w32_ldr_module(&loader,"glu32.dll");
        CHECK(glu && glu->builtin && w32_ldr_module(&loader,"opengl32.dll"));
        const char *names[]={"gluPerspective","gluLookAt","gluProject","gluUnProject",
            "gluBuild1DMipmaps","gluBuild2DMipmaps","gluNewQuadric","gluSphere",
            "gluNewTess","gluTessCallback","gluTessVertex"};
        for(unsigned i=0;i<sizeof(names)/sizeof(names[0]);i++) {
            CHECK(GetProcAddress(glu->pe.image,names[i])==w32_ldr_proc(&loader,glu,names[i],0,0xffffffffu));
            CHECK(GetProcAddress(glu->pe.image,names[i]));
        }
        CHECK(!GetProcAddress(glu->pe.image,"gluNewNurbsRenderer"));
        puts("PASS GLU builtin static import closure and kernel32 GetProcAddress; NURBS absent");
    }
    if (!w32_strcmp(path, W32_DIALOGS_PATH)) {
        dialogs_resources(main->pe.image); /* only this fixture carries RT_DIALOG 600 */
        resource_protection(main);
    }
    struct ciuki_w32_memory_info q;
    CHECK(VirtualQuery((void *)0x6fff0000, &q, sizeof(q)) == sizeof(q));
    printf("DIALOGS_LAYOUT old_result=6fff0000 allocation=%08x state=%08x bytes=%u parameters=%08x builtins=%08x main=%08x+%08x\n",
           q.allocation_base, q.state, q.region_size, K32_PTR(host.peb.ProcessParameters),
           K32_PTR(loader.builtins), main->pe.base, main->pe.size);
    CHECK(q.allocation_base == K32_PTR(loader.builtins));
    SetLastError(0);
    void *p = VirtualAlloc((void *)0x6fff0000, 4096, 0x3000, 4);
    printf("DIALOGS_ALLOC old_result=%p error=%u\n", p, GetLastError());
    CHECK(!p && GetLastError() == 487);
    p = (void *)(uintptr_t)address;
    CHECK(VirtualQuery(p, &q, sizeof(q)) == sizeof(q) && q.state == 0x10000);
    CHECK(VirtualAlloc(p, 4096, 0x3000, 4) == p);
    for(unsigned i=0;i<4096;i++)CHECK(!((const uint8_t *)p)[i]);
    struct w32_dialogs_result *r = p;
    CHECK(!r->magic && !r->done && !r->release);
    r->magic = W32_DIALOGS_MAGIC;
    r->version = W32_DIALOGS_VERSION;
    CHECK(VirtualQuery(p, &q, sizeof(q)) == sizeof(q) && q.state == 0x1000 &&
          q.allocation_base == address && q.region_size == 4096 && q.protect == 4);
    CHECK(VirtualFree(p, 0, 0x8000));
    w32_ldr_shutdown(&loader);
    if (host.peb.ProcessHeap) RtlDestroyHeap(host.peb.ProcessHeap);
    host.peb.ProcessHeap = 0;
    puts("PASS dialogs startup old result collision=487 new result free commit RW zero GetModuleHandleA");
    return 0;
}
static int attach_failure(void) {
    struct w32_loader loader;
    w32_ldr_init(&loader,&host.services,&host.peb);w32_ldr_bind(&loader);
    CHECK(w32_ldr_thread_attach(&loader,&host.teb));host.fail_attach=1;
    struct w32_module *main;
    CHECK(w32_ldr_start_process(&loader,"/consumer.exe",&main)==STATUS_DLL_INIT_FAILED);
    CHECK(loader.error.code==1114&&!w32_strcmp(loader.error.reason,"dllmain-attach-failed"));
    CHECK(!loader.module_count&&!main);
    w32_ldr_shutdown(&loader);RtlDestroyHeap(host.peb.ProcessHeap);host.peb.ProcessHeap=0;
    puts("PASS kernel attach failure start status rollback");return 0;
}
static int store_test(void) {
    struct w32_loader loader;
    w32_ldr_init(&loader,&host.services,&host.peb);
    struct w32_file manifest;
    CHECK(w32_ciuki_store(&loader,&manifest));
    /* Includes ciukishell, OpenGL, G26 Winsock 2 and G15B HTML Help. */
    CHECK(loader.builtin_count==61); /* fx-safedisc round 1 wnaspi32.dll, appended last (the 61st; the store's builtin-store.json counted 2026-12-08); fx-inst-sysfacts shfolder.dll (the 60th; real list counted from the store on 2026-11-18); fx-inst-msi msihnd (Windows Installer 2.0 identity) and the absent-DLL stubs sxs, imagehlp; fx-beta-glu GLU; fx-bc-mm mediaobj/quartz; fx-bc-nw1 mpr; fx-bc-nw3 netapi32; fx-tapi tapi32; fx-bc-net7 round 4 wab32 */
    struct w32_module *main;
    CHECK(!w32_ciuki_start(&loader,&host.peb,"/builtin-import.exe","","C:\\","\0\0",&main));
    struct w32_module *core=w32_ldr_module(&loader,"ntdll.dll");
    struct w32_module *kernel32=w32_ldr_module(&loader,"kernel32.dll");
    CHECK(core&&kernel32&&core->builtin&&kernel32->builtin);
    struct w32_module *alias;
    CHECK(w32_ldr_load(&loader,"C:\\untrusted\\kernel32.dll",0,&alias)&&alias==kernel32);
    CHECK(w32_ldr_free(&loader,alias)&&w32_ldr_module(&loader,"kernel32.dll")==kernel32);
    CHECK(w32_ldr_proc(&loader,core,"__wine_dbg_header",0,0xffffffffu));
    CHECK(w32_ldr_proc(&loader,core,"__wine_dbg_output",0,0xffffffffu));
    CHECK(w32_ldr_proc(&loader,core,"__wine_dbg_strdup",0,0xffffffffu));
    struct w32_module *shell,*platform;
    CHECK(w32_ldr_load(&loader,"shell32.dll",0,&shell));
    void *folder=w32_ldr_proc(&loader,shell,"SHGetSpecialFolderPathA",0,0xffffffffu);
    platform=w32_ldr_module(&loader,"ciukishell.dll");
    CHECK(folder && platform && platform->builtin);
    CHECK(folder==w32_ldr_proc(&loader,platform,"SHGetSpecialFolderPathA",0,0xffffffffu));
    CHECK(w32_ldr_proc(&loader,shell,"DllGetClassObject",0,0xffffffffu)==
          w32_ldr_proc(&loader,platform,"DllGetClassObject",0,0xffffffffu));
    extern int w32_builtin_version(const char *,uint16_t *);
    uint16_t version[4];CHECK(w32_builtin_version("C:\\WINDOWS\\SYSTEM\\gdi32.dll",version));
    int matched=0;for(unsigned i=0;i<loader.builtin_count;i++)if(!w32_strcmp(loader.builtins[i].name,"gdi32.dll")){
        for(unsigned j=0;j<4;j++)CHECK(version[j]==loader.builtins[i].version[j]);matched=1;
    }CHECK(matched && !w32_builtin_version("unknown-title.dll",version));
    CHECK(w32_ldr_free(&loader,shell));
    w32_ldr_shutdown(&loader);RtlDestroyHeap(host.peb.ProcessHeap);host.peb.ProcessHeap=0;
    puts("PASS kernel builtin store imports helpers pinning");return 0;
}
static int upper_store_test(const char *name) {
    struct w32_loader loader;
    w32_ldr_init(&loader,&host.services,&host.peb);
    w32_ldr_bind(&loader);
    struct w32_file manifest;
    CHECK(w32_ciuki_store(&loader,&manifest));
    CHECK(w32_ldr_thread_attach(&loader,&host.teb));
    ULONG before=host.invocations;
    if(name) {
        struct w32_module *module;
        CHECK(w32_ldr_load(&loader,name,0,&module));
        CHECK(module->builtin);
        CHECK(w32_ldr_proc(&loader,module,"DirectXSetupA",0,0xffffffffu));
        CHECK(w32_ldr_proc(&loader,module,"DirectXSetupW",0,0xffffffffu));
        CHECK(w32_ldr_proc(&loader,module,"DirectXSetupGetVersion",0,0xffffffffu));
        CHECK(host.invocations-before==1);
    }
    w32_ldr_shutdown(&loader);
    CHECK(host.invocations-before==(name?2u:0u));
    printf("PASS kernel DirectSetup store H0 %s bind/callback observation only\n",name?name:"baseline");
    return 0;
}
/* f5-20A: every core export the reused Wine DLLs import (a list written
 * by the host test) resolves through the production loader and store,
 * forwarders included; loader reference, resource and NT services. */
extern NTSTATUS W32API LdrAddRefDll(ULONG, void *);
extern NTSTATUS W32API NtClose(void *);
extern NTSTATUS W32API NtQuerySystemTime(int64_t *);
extern NTSTATUS W32API NtAllocateVirtualMemory(void *, void **, ULONG, ULONG *, ULONG, ULONG);
extern HANDLE W32API FindResourceW(HANDLE, const WCHAR *, const WCHAR *);
extern HANDLE W32API FindResourceExW(HANDLE, const WCHAR *, const WCHAR *, uint16_t);
extern HANDLE W32API FindResourceA(HANDLE, const char *, const char *);
typedef BOOL(W32API *name_proc)(HANDLE, const void *, void *, intptr_t);
extern BOOL W32API EnumResourceNamesW(HANDLE, const WCHAR *, name_proc, intptr_t);
extern BOOL W32API EnumResourceNamesA(HANDLE, const char *, name_proc, intptr_t);
extern HANDLE W32API CreateEventA(SECURITY_ATTRIBUTES *, BOOL, BOOL, const char *);
static BOOL W32API count_names(HANDLE h, const void *type, void *name, intptr_t p) {
    (void)h;
    CHECK((uintptr_t)type == 16 && (uintptr_t)name == 1);
    (*(unsigned *)p)++;
    return 1;
}
/* f5-20B: the user32/gdi32 decisions of the reused Wine DLLs and the
 * amendment's kernel32 Unicode functions resolve through the production
 * loader and builtin store. */
static int upper_names(const char *images) {
    struct w32_loader loader;
    w32_ldr_init(&loader,&host.services,&host.peb);w32_ldr_bind(&loader);
    struct w32_file manifest;
    CHECK(w32_ciuki_store(&loader,&manifest));
    CHECK(w32_ldr_thread_attach(&loader,&host.teb));
    char path[600];snprintf(path,sizeof(path),"%s/System/Win32/upper-names.txt",images);
    FILE *list=fopen(path,"r");CHECK(list);
    char dll[64],name[128];unsigned count=0;
    while(fscanf(list,"%63s %127s",dll,name)==2){
        struct w32_module *m;
        CHECK(w32_ldr_load(&loader,dll,0,&m)&&m->builtin);
        if(!w32_ldr_proc(&loader,m,name,0,0xffffffffu)){fprintf(stderr,"unresolved %s!%s\n",dll,name);exit(1);}
        count++;
    }
    fclose(list);
    printf("PASS kernel f5-20B upper user32 gdi32 kernel32 exports=%u\n",count);
    return 0;
}
static int upper_core(const char *images) {
    struct w32_loader loader;
    w32_ldr_init(&loader,&host.services,&host.peb);w32_ldr_bind(&loader);
    struct w32_file manifest;
    CHECK(w32_ciuki_store(&loader,&manifest));
    CHECK(w32_ldr_thread_attach(&loader,&host.teb));
    char path[600];snprintf(path,sizeof(path),"%s/System/Win32/upper-symbols.txt",images);
    FILE *list=fopen(path,"r");CHECK(list);
    char dll[64],name[128];unsigned count=0;
    while(fscanf(list,"%63s %127s",dll,name)==2){
        struct w32_module *m;
        CHECK(w32_ldr_load(&loader,dll,0,&m)&&m->builtin);
        if(!w32_ldr_proc(&loader,m,name,0,0xffffffffu)){fprintf(stderr,"unresolved %s!%s\n",dll,name);exit(1);}
        count++;
    }
    fclose(list);
    struct w32_module *k=w32_ldr_module(&loader,"kernel32.dll"),*lz=w32_ldr_module(&loader,"lz32.dll");
    CHECK(k&&lz&&lz->builtin);
    void *base=k->pe.image;
    CHECK(!LdrAddRefDll(0,base)&&!LdrAddRefDll(1,base)&&k->entry.LoadCount==65535);
    CHECK(LdrAddRefDll(2,base)==STATUS_INVALID_PARAMETER&&LdrAddRefDll(0,(void *)0x1000)==STATUS_DLL_NOT_FOUND);
    struct w32_module *plain;
    CHECK(w32_ldr_load(&loader,"/exports.dll",0,&plain)&&!plain->builtin);
    ULONG references=plain->references;
    CHECK(!LdrAddRefDll(0,plain->pe.image)&&plain->references==references+1);
    CHECK(!LdrAddRefDll(1,plain->pe.image)&&w32_ldr_free(&loader,plain)&&w32_ldr_free(&loader,plain));
    CHECK(w32_ldr_module(&loader,"exports.dll")==plain&&plain->entry.LoadCount==65535);
    const WCHAR one[]={'#','1',0},sixteen[]={'#','1','6',0};
    HANDLE version=FindResourceW(base,(const WCHAR *)(uintptr_t)1,(const WCHAR *)(uintptr_t)16);
    CHECK(version&&FindResourceW(base,one,sixteen)==version&&FindResourceA(base,"#1","#16")==version);
    CHECK(FindResourceExW(base,(const WCHAR *)(uintptr_t)16,(const WCHAR *)(uintptr_t)1,0)==version);
    CHECK(!FindResourceW(base,(const WCHAR *)(uintptr_t)2,(const WCHAR *)(uintptr_t)16)&&GetLastError()==1814);
    const WCHAR bad[]={'#','x',0};
    CHECK(!FindResourceW(base,bad,sixteen)&&GetLastError()==1814);
    unsigned names=0;
    CHECK(EnumResourceNamesW(base,(const WCHAR *)(uintptr_t)16,count_names,(intptr_t)&names)&&names==1);
    CHECK(EnumResourceNamesA(base,(const char *)(uintptr_t)16,count_names,(intptr_t)&names)&&names==2);
    CHECK(!EnumResourceNamesW(base,(const WCHAR *)(uintptr_t)99,count_names,(intptr_t)&names)&&GetLastError()==1813);
    CHECK(!EnumResourceNamesW(base,(const WCHAR *)(uintptr_t)16,0,0)&&GetLastError()==87);
    int64_t now=0;CHECK(!NtQuerySystemTime(&now)&&now>0&&NtQuerySystemTime(0));
    void *region=0;ULONG bytes=5000;
    CHECK(!NtAllocateVirtualMemory((void *)(intptr_t)-1,&region,0,&bytes,0x3000,4)&&region&&bytes==8192);
    bytes=1;CHECK(NtAllocateVirtualMemory((void *)(intptr_t)-2,&region,0,&bytes,0x3000,4)==(NTSTATUS)0xc0000008);
    bytes=0;CHECK(NtAllocateVirtualMemory((void *)(intptr_t)-1,&region,0,&bytes,0x3000,4)==(NTSTATUS)0xc00000f2);
    HANDLE event=CreateEventA(0,0,0,0);
    CHECK(event&&!NtClose(event)&&NtClose(event)==(NTSTATUS)0xc0000008);
    w32_ldr_shutdown(&loader);RtlDestroyHeap(host.peb.ProcessHeap);host.peb.ProcessHeap=0;
    printf("PASS kernel f5-20A upper core exports=%u loader references resources NT services\n",count);
    return 0;
}
extern HANDLE W32API LoadLibraryA(const char *);
extern DWORD W32API GetModuleFileNameA(HANDLE,char *,DWORD);
extern BOOL W32API FreeLibrary(HANDLE);
static int unicode_paths(void) {
    struct w32_loader loader;w32_ldr_init(&loader,&host.services,&host.peb);w32_ldr_bind(&loader);
    CHECK(w32_ldr_thread_attach(&loader,&host.teb));
    const char *path="C:\\caf\xe9\\Euro\x80.dll";
    HANDLE h=LoadLibraryA(path);CHECK(h);
    char out[260];CHECK(GetModuleFileNameA(h,out,sizeof(out))==w32_strlen(path)&&!w32_strcmp(out,path));
    struct w32_module *m=w32_ldr_module(&loader,"Euro\xe2\x82\xac.dll");CHECK(m);
    CHECK(m->entry.FullDllName.Buffer[6]==0xe9&&m->entry.BaseDllName.Buffer[4]==0x20ac);
    CHECK(FreeLibrary(h));
    char long_path[260];w32_copy_string(long_path,sizeof(long_path),"C:\\caf\xe9\\");
    for(unsigned i=0;i<200;i++)long_path[8+i]=(char)0xe9;
    w32_copy_string(long_path+208,sizeof(long_path)-208,".dll");
    h=LoadLibraryA(long_path);CHECK(h);
    CHECK(GetModuleFileNameA(h,out,sizeof(out))==w32_strlen(long_path)&&!w32_strcmp(out,long_path));
    CHECK(FreeLibrary(h));w32_ldr_shutdown(&loader);RtlDestroyHeap(host.peb.ProcessHeap);host.peb.ProcessHeap=0;
    puts("PASS kernel32 ACP1252 UTF8 module path round trip");return 0;
}
/* fx-commitwait round 2 (review item 9): a DLL load the kernel refuses for
 * commitment fails with ERROR_NOT_ENOUGH_MEMORY (8), as Windows' LoadLibrary
 * does, not ERROR_BAD_EXE_FORMAT (193): the kernel's status crosses the SDK
 * loader services (image()). The image section (MM_USER_SHARED) is refused
 * while the loader's own metadata is admitted. Uncached: the image section
 * at the first load. Cached (W32_MODEL_IMAGE_CACHE): the trial's case, the
 * relocated clone of a DLL whose preferred base is taken. Then a pagefile
 * that can grow admits the same load. */
extern unsigned w32_kernel_model_commit_sections(long long, long long);
static int commit_memory(const char *dll) {
    struct w32_loader loader;w32_ldr_init(&loader,&host.services,&host.peb);w32_ldr_bind(&loader);
    CHECK(w32_ldr_thread_attach(&loader,&host.teb));
    int cached=getenv("W32_MODEL_IMAGE_CACHE")!=0;
    void *hold=0;
    if(cached){
        /* The pristine section is built at the first (admitted) load; the
         * second finds its preferred base taken and needs a relocated copy. */
        HANDLE first=LoadLibraryA(dll);CHECK(first&&(uintptr_t)first==0x10000000u);CHECK(FreeLibrary(first));
        hold=host.services.map(host.services.opaque,0x10000000u,0x10000,1);CHECK(hold==(void *)0x10000000u);
    }
    unsigned growths=w32_kernel_model_commit_sections(0,0);
    SetLastError(0);
    HANDLE h=LoadLibraryA(dll);
    DWORD error=GetLastError();
    printf("COMMIT_MEMORY %s refused module=%p error=%u\n",cached?"cached":"uncached",h,error);
    CHECK(!h&&error==8);
    w32_kernel_model_commit_sections(0,4096);
    h=LoadLibraryA(dll);
    unsigned grown=w32_kernel_model_commit_sections(-1,0)-growths;
    printf("COMMIT_MEMORY %s grown module=%p growths=%u\n",cached?"cached":"uncached",h,grown);
    CHECK(h&&grown==1&&(!cached||(uintptr_t)h!=0x10000000u));
    CHECK(FreeLibrary(h));
    if(hold)host.services.unmap(host.services.opaque,hold,0x10000);
    w32_ldr_shutdown(&loader);RtlDestroyHeap(host.peb.ProcessHeap);host.peb.ProcessHeap=0;
    puts("PASS fx-commitwait LoadLibrary: a refused commitment is ERROR_NOT_ENOUGH_MEMORY (8), loaded after growth");
    return 0;
}
/* fx-is5win16b: a Windows NE (an InstallShield 5 stub) launched through
 * the real CreateProcess transaction starts the Win16 host; the real
 * ntdll start then binds the host's main module from that process's own
 * W32_LOADER snapshot (CiukiProcessStart's order: builtin store, then
 * w32_ciuki_start on the image path, command line and directory the
 * kernel wrote). The host then reads its program by path and takes the
 * IS5 fallback the way sdk/win16/host/main.c is5_fallback does: one
 * kernel record and CreateProcessA of the bootstrap. The old kernel kept
 * the NE as the snapshot: ntdll refused it with pe-signature/193. */
extern void w32_kernel_model_win16_launch(const char *,const char *,char *,unsigned,char *,unsigned,
                                          uint32_t *,uint32_t *,uint32_t *);
extern void w32_kernel_model_win16_child(const char *,const char *);
static int win16_host(const char *image) {
    char path[778],command[1024];uint32_t pid,tid,host_image;
    w32_kernel_model_win16_launch(image,"\"C:\\SETUP.EXE\" -SMS",path,sizeof(path),command,sizeof(command),
                                  &pid,&tid,&host_image);
    host.teb.ClientId.UniqueProcess=(void *)(uintptr_t)pid;
    host.teb.ClientId.UniqueThread=(void *)(uintptr_t)tid;
    struct w32_loader loader;w32_ldr_init(&loader,&host.services,&host.peb);
    struct w32_file manifest;CHECK(w32_ciuki_store(&loader,&manifest));
    struct w32_module *main=0;
    NTSTATUS status=w32_ciuki_start(&loader,&host.peb,path,command,"C:\\","A=B\0\0",&main);
    if(status){printf("REFUSE win16-host-start status=%08x\n",(unsigned)status);return 1;}
    /* The main module is the host PE the kernel mapped (its seed view is
     * reused, not a second copy) under the stub's own image path. */
    CHECK(main && loader.main==main && (uint32_t)(uintptr_t)main->pe.image==host_image);
    CHECK(host.peb.ImageBaseAddress==main->pe.image);
    const UNICODE_STRING *name=&host.peb.ProcessParameters->ImagePathName;
    CHECK(name->Length/2==w32_strlen(path));
    for(unsigned i=0;path[i];i++)CHECK(name->Buffer[i]==(unsigned char)path[i]);
    printf("PASS win16 host start main=%08x image=%s\n",host_image,path);
    /* The host reads its NE by that path through an ordinary W32_LOADER
     * open (main.c open_image). */
    struct w32_file stub={0};
    CHECK(host.services.open(host.services.opaque,path,&stub) && stub.size>=0x80);
    uint32_t ne=w32_u32(stub.bytes+60);
    CHECK(stub.bytes[0]=='M'&&stub.bytes[1]=='Z'&&ne+2<=stub.size&&stub.bytes[ne]=='N'&&stub.bytes[ne+1]=='E');
    host.services.close(host.services.opaque,&stub);
    puts("PASS win16 host reads its NE by path");
    /* is5_fallback: the record, then the bootstrap as a CreateProcess child
     * (the W32_PROCESS record kernel32 CreateProcessA sends; this H0 model
     * cannot hand the kernel pointers into the host's native stack). */
    w32_diag("is5",path,"win16-load-error:11");
    char fallback[512];snprintf(fallback,sizeof(fallback),"\"%s\" -SMS",path);
    w32_kernel_model_win16_child("C:\\System\\Win32\\is5boot.exe",fallback);
    puts("PASS win16 host IS5 fallback record and bootstrap child");
    w32_ldr_shutdown(&loader);
    if(host.peb.ProcessHeap)RtlDestroyHeap(host.peb.ProcessHeap);
    host.peb.ProcessHeap=0;
    return 0;
}
/* Inspect the actual kernel-backed view, including reuse of a cached variant. */
static int module_headers(const char *path){
    struct w32_loader l;w32_ldr_init(&l,&host.services,&host.peb);w32_ldr_bind(&l);
    CHECK(w32_ldr_thread_attach(&l,&host.teb));
    struct w32_file source;CHECK(host.services.open(host.services.opaque,path,&source));
    ULONG nt=w32_u32(source.bytes+60),preferred=w32_u32(source.bytes+nt+52);
    for(unsigned pass=0;pass<3;pass++){
        unsigned relocated=pass!=0;
        void *hold=relocated?host.services.map(host.services.opaque,preferred,0x10000,1):0;
        CHECK(!relocated||hold);struct w32_module *m;
        CHECK(w32_ldr_load(&l,path,0,&m)); /* H0 adapter models callbacks; no PE execution */
        const uint8_t *image=m->pe.image;
        CHECK(w32_u32(image+60)==nt&&w32_u32(image+nt)==0x4550&&w32_u16(image+nt+24)==0x10b);
        CHECK((m->pe.base!=preferred)==relocated);
        CHECK(!memcmp(image,source.bytes,m->pe.headers));
        CHECK(w32_u32(image+nt+52)==preferred && m->pe.preferred==preferred);
        CHECK(m->pe.base==(ULONG)(uintptr_t)image && !!(m->entry.Flags&0x200000)==relocated);
        CHECK(m->entry.DllBase==image && m->entry.SizeOfImage==m->pe.size);
        CHECK(m->entry.TimeDateStamp==w32_u32(image+nt+8));
        ULONG delta=(ULONG)(uintptr_t)m->entry.DllBase-w32_u32(image+nt+52);
        CHECK(!!delta==relocated && w32_u32(image+0x1001)==w32_u32(source.bytes+0x201)+delta);
        CHECK(m->tls_template==0x2680 && w32_u32(image+0x2608)==m->pe.base+0x2690);
        CHECK(w32_u32(image+0x2640)==m->pe.base+0x1000 && w32_u32(image+0x2690)==m->tls_index);
        CHECK(w32_u32(image+nt+80)==m->pe.size&&w32_u32(image+nt+84)==m->pe.headers);
        printf("KERNEL_HEADER relocated=%u base=%08x lfanew=%08x image_base=%08x image_size=%08x headers=%08x sections=%u\n",
            relocated,m->pe.base,nt,w32_u32(image+nt+52),m->pe.size,m->pe.headers,m->pe.section_count);
        CHECK(GetModuleHandleA("provider.dll")==m->pe.image);
        CHECK(w32_ldr_free(&l,m));
        if(hold)host.services.unmap(host.services.opaque,hold,0x10000);
    }
    host.services.close(host.services.opaque,&source);w32_ldr_shutdown(&l);
    puts("PASS kernel mapped headers: preferred ImageBase, one delta and GetModuleHandleA");
    return 0;
}
int main(int argc, char **argv) {
    if (argc < 4)
        return 2;
    host_init();
    uint32_t pid, tid;
    w32_kernel_model_init(argv[1], &pid, &tid);
    int (*observer)(void *, void *, void *, uint32_t, int) = host.services.invoke;
    host.services = w32_ciuki_services;
    host.services.opaque = &host;
    host.services.invoke = observer;
    host.teb.ClientId.UniqueProcess = (void *)(uintptr_t)pid;
    host.teb.ClientId.UniqueThread = (void *)(uintptr_t)tid;
    w32_set_services(&host.services);
    if(!w32_strcmp(argv[2],"play-demand")){
        struct w32_loader loader;
        w32_ldr_init(&loader,&host.services,&host.peb);w32_ldr_bind(&loader);
        WCHAR text[64];UNICODE_STRING u;void *base=0,*address=0;
        const char *dll="/provider.dll";
        for(unsigned i=0;i<=w32_strlen(dll);i++)text[i]=(unsigned char)dll[i];
        RtlInitUnicodeString(&u,text);
        CHECK(!LdrLoadDll(0,0,&u,&base));
        ANSI_STRING name;RtlInitAnsiString(&name,"FixtureValue");
        for(unsigned i=0;i<20;i++)CHECK(!LdrGetProcedureAddress(base,&name,0,&address)&&address);
        CHECK(!LdrGetProcedureAddress(base,0,7,&address)&&address);
        CHECK(LdrGetProcedureAddress(base,0,65535,&address)==STATUS_ENTRYPOINT_NOT_FOUND&&!address);
        RtlInitAnsiString(&name,"Optional");
        CHECK(LdrGetProcedureAddress(base,&name,0,&address)==STATUS_ENTRYPOINT_NOT_FOUND&&!address);
        dll="/absent.dll";
        for(unsigned i=0;i<=w32_strlen(dll);i++)text[i]=(unsigned char)dll[i];
        RtlInitUnicodeString(&u,text);
        CHECK(LdrLoadDll(0,0,&u,&address)==STATUS_DLL_NOT_FOUND&&!address);
        CHECK(!LdrUnloadDll(base));
        w32_ldr_shutdown(&loader);host.peb.Ldr=0;
        w32_kernel_model_finish();return 0;
    }
    if(!w32_strcmp(argv[2],"play-demand-overflow")||!w32_strcmp(argv[2],"play-stub-overflow")){
        int stub=!w32_strcmp(argv[2],"play-stub-overflow");
        host.services.diagnostic(0,"demand-begin","ntdll.dll","v1");
        for(unsigned i=0;i<4100;i++){
            char name[32];snprintf(name,sizeof(name),"Symbol%u",i);
            host.services.diagnostic(0,stub?"stub":"lookup","fixture.dll",name);
        }
        host.services.diagnostic(0,"lookup","fixture.dll","invalid symbol");
        w32_kernel_model_finish();return 0;
    }
    if(!w32_strcmp(argv[2],"play-demand-encoding")){
        host.services.diagnostic(0,"demand-begin","ntdll.dll","v1");
        host.services.diagnostic(0,"lookup","fixture.dll","invalid symbol");
        char long_name[200];for(unsigned i=0;i<sizeof(long_name)-1;i++)long_name[i]='x';long_name[199]=0;
        host.services.diagnostic(0,"lookup","fixture.dll",long_name);
        /* fx-safedisc round 10: the temporary modules a protection loader
         * writes (~df394b.tmp: GetTempFileName with the prefix "~df") are
         * names, not encoding errors. */
        host.services.diagnostic(0,"library","C:\\Temp\\~df394b.tmp","load");
        host.services.diagnostic(0,"lookup","~df394b.tmp","Setup");
        w32_kernel_model_finish();return 0;
    }
    if(!w32_strcmp(argv[2],"diagnostics")){
        for(unsigned i=0;i<70;i++)host.services.diagnostic(0,"stub","fixture.dll","FixtureMissing");
        host.services.diagnostic(0,"load","fixture.dll","missing-export");
        host.services.diagnostic(0,"startup","fixture.exe","ready"); /* out of order */
        const char *const stages[]={"begin","mapped","bound","ready"};
        for(unsigned i=0;i<4;i++){
            host.services.diagnostic(0,"startup","fixture.exe",stages[i]);
            host.services.diagnostic(0,"startup","fixture.exe",stages[i]); /* duplicate */
        }
        host.services.diagnostic(0,"startup","fixture.exe","begin"); /* no replay */
        w32_kernel_model_finish();return 0;
    }
    if(!w32_strcmp(argv[2],"spawn-edges")){w32_kernel_model_spawn_edges();w32_kernel_model_finish();return 0;}
    if(!w32_strcmp(argv[2],"win16-host")){int result=win16_host(argv[3]);w32_kernel_model_finish();return result;}
    if(!w32_strcmp(argv[2],"spawn")){w32_kernel_model_spawn_test();w32_kernel_model_finish();return 0;}
    if(!w32_strcmp(argv[2],"upper-store-baseline")||!w32_strcmp(argv[2],"upper-store-dsetup")||!w32_strcmp(argv[2],"upper-store-dsetup32")){
        const char *name=!w32_strcmp(argv[2],"upper-store-baseline")?0:
                         !w32_strcmp(argv[2],"upper-store-dsetup")?"dsetup.dll":"dsetup32.dll";
        int result=upper_store_test(name);w32_kernel_model_finish();return result;
    }
    for(unsigned i=1;i<W32_FIXTURE_COUNT;i++) {
        char mode[80];snprintf(mode,sizeof(mode),"%s-startup",w32_fixtures[i].name);
        if(!w32_strcmp(argv[2],mode)) {
            int result=dialogs_startup(w32_fixtures[i].path,w32_fixtures[i].address);
            w32_kernel_model_finish();return result;
        }
    }
    int result = !w32_strcmp(argv[2], "kernel32") ? w32_kernel32_runtime()
                 : !w32_strcmp(argv[2], "module-headers") ? module_headers(argv[3])
                 : !w32_strcmp(argv[2], "raw-protect") ? raw_protect(argv[3])
                 : !w32_strcmp(argv[2], "fixed-alloc") ? w32_kernel32_fixed_alloc()
                 : !w32_strcmp(argv[2], "restart-startup") ? restart_startup()
                 : !w32_strcmp(argv[2], "dialogs-startup") ? dialogs_startup(W32_DIALOGS_PATH, W32_DIALOGS_RESULT_VA)
                 : !w32_strcmp(argv[2], "upper-startup") ? dialogs_startup(W32_UPPER_PATH, W32_UPPER_RESULT_VA)
                 : !w32_strcmp(argv[2], "kernel32-startup") ? dialogs_startup(W32_KERNEL32_PATH, W32_KERNEL32_RESULT_VA)
                 : !w32_strcmp(argv[2], "gl-startup") ? dialogs_startup(W32_GL_PATH, W32_GL_RESULT_VA)
                 : !w32_strcmp(argv[2], "unicode-paths") ? unicode_paths()
                 : !w32_strcmp(argv[2], "commit-memory") ? commit_memory(argv[3])
                 : !w32_strcmp(argv[2], "runtime")   ? runtime()
                 : !w32_strcmp(argv[2], "startup") ? startup()
                 : !w32_strcmp(argv[2], "store") ? store_test()
                 : !w32_strcmp(argv[2], "upper-core") ? upper_core(argv[1])
                 : !w32_strcmp(argv[2], "upper-names") ? upper_names(argv[1])
                 : !w32_strcmp(argv[2], "attach-fail") ? attach_failure()
                                                   : host_main(argc - 1, argv + 1);
    w32_kernel_model_finish();
    return result;
}
