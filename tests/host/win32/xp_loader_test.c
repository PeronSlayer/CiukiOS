/* H0 walk of the loader-owned objects. Target byte offsets are independently
 * checked by abi_layout_test.c and the freestanding i386 object builds.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "adapter/linux.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(c) do { if (!(c)) { fprintf(stderr,"XP loader line %u: %s\n",__LINE__,#c); exit(1); } } while (0)
void w32_stub_vm_teardown(void);

static void walk(LIST_ENTRY *head, size_t link, struct w32_module **order, unsigned n) {
    LIST_ENTRY *node = head->Flink, *prev = head;
    for (unsigned i = 0; i < n; ++i) {
        CHECK(node != head && node->Blink == prev);
        struct w32_ldr_entry *e = (void *)((char *)node - link);
        CHECK(e == &order[i]->entry);
        const uint8_t *base = e->DllBase;
        CHECK(base == order[i]->pe.image);
        const uint8_t *nt = base + w32_u32(base + 60);
        CHECK(w32_u32(nt + 52) == order[i]->pe.preferred);
        CHECK(order[i]->pe.base == (ULONG)(uintptr_t)base);
        CHECK(!!(e->Flags & 0x200000) == (order[i]->pe.base != order[i]->pe.preferred));
        CHECK(w32_u32(nt + 80) == e->SizeOfImage && e->TimeDateStamp == w32_u32(nt + 8));
        CHECK(e->TimeDateStamp == 0x12345678);
        ULONG entry = w32_u32(nt + 40);
        CHECK(e->EntryPoint == (entry ? base + entry : 0));
        CHECK(e->HashLinks.Flink->Blink == &e->HashLinks && e->HashLinks.Blink->Flink == &e->HashLinks);
        CHECK(!e->EntryPointActivationContext && !e->PatchInformation);
        CHECK(e->BaseDllName.Length && e->FullDllName.Length && e->BaseDllName.Buffer[0]);
        prev = node;
        node = node->Flink;
    }
    CHECK(node == head && head->Blink == prev);
}
static void lists(struct w32_module **order, unsigned n) {
    struct w32_peb_ldr *data = host.peb.Ldr;
    CHECK(data && data->Length == sizeof(*data) && data->Initialized);
    CHECK(!data->SsHandle && !data->EntryInProgress);
    walk(&data->InLoadOrderModuleList, offsetof(struct w32_ldr_entry,InLoadOrderLinks),order,n);
    walk(&data->InMemoryOrderModuleList,offsetof(struct w32_ldr_entry,InMemoryOrderLinks),order,n);
    struct w32_module **init = order + 1;
    struct w32_module *dependencies[4];
    if (n == 5) {
        /* client.dll was mapped first, then its import provider.dll.
         * DllMain callbacks and initialization links reverse this pair. */
        dependencies[0] = order[1];
        dependencies[1] = order[2];
        dependencies[2] = order[4];
        dependencies[3] = order[3];
        init = dependencies;
    }
    walk(&data->InInitializationOrderModuleList,offsetof(struct w32_ldr_entry,InInitializationOrderLinks),
         init,n - 1);
}
int host_main(int argc, char **argv) {
    CHECK(argc == 3);
    const char *names[] = {"ntdll.dll","kernel32.dll"};
    char paths[2][W32_PATH_MAX], path[W32_PATH_MAX];
    const char *hash = "0000000000000000000000000000000000000000000000000000000000000000";
    struct w32_builtin b[2];
    for (unsigned i = 0; i < 2; ++i) {
        snprintf(paths[i],sizeof(paths[i]),"%s/%s",argv[1],names[i]);
        b[i] = (struct w32_builtin){names[i],paths[i],hash,0x70000000+i*0x100000,0x4000,{0}};
    }
    struct w32_loader l;
    w32_ldr_init(&l,&host.services,&host.peb);
    w32_ldr_bind(&l);
    l.builtins = b;
    l.builtin_count = 2;
    CHECK(w32_ldr_thread_attach(&l,&host.teb));
    struct w32_module *order[5], *datafile;
    if (atoi(argv[2])) {
        l.process_start = 1;
        CHECK(w32_ldr_load(&l,"ntdll.dll",0,&order[1]));
        l.process_start = 0;
    }
    snprintf(path,sizeof(path),"%s/main.exe",argv[1]);
    CHECK(!w32_ldr_start_process(&l,path,&order[0]));
    order[1] = w32_ldr_module(&l,"NTDLL");
    order[2] = w32_ldr_module(&l,"kernel32");
    CHECK(order[1] && order[2] && l.module_count == 3);
    CHECK(host.teb.ProcessEnvironmentBlock == &host.peb && host.peb.ImageBaseAddress == order[0]->pe.image);
    CHECK(host.peb.LoaderLock == &l.lock && host.peb.ImageSubsystem == 3);
    CHECK(host.peb.NumberOfHeaps == 1 && host.peb.ProcessHeaps[0] == host.peb.ProcessHeap);
    CHECK(host.peb.Ldr != &l.lists && RtlSizeHeap(host.peb.ProcessHeap,0,host.peb.Ldr) == sizeof(*host.peb.Ldr));
    for (unsigned i = 0; i < 3; i++) {
        CHECK(RtlSizeHeap(host.peb.ProcessHeap,0,&order[i]->entry) == sizeof(*order[i]));
        CHECK(order[i]->entry.LoadCount == 0xffff && (order[i]->entry.Flags & 0x4000));
        CHECK(!!(order[i]->entry.Flags & 4) == !!i);
    }
    CHECK(!order[0]->entry.InInitializationOrderLinks.Flink);
    CHECK(order[0]->entry.TlsIndex == 0xffff && !order[0]->tls_index);
    CHECK(!order[1]->entry.TlsIndex && !order[1]->entry.EntryPoint);
    CHECK(!LdrDisableThreadCalloutsForDll(order[2]->pe.image) && (order[2]->entry.Flags & 0x40000));
    lists(order,3);
    snprintf(path,sizeof(path),"%s/next.dll",argv[1]);
    CHECK(w32_ldr_load(&l,path,W32_LOAD_DATAFILE,&datafile));
    lists(order,3);
    CHECK(!datafile->entry.HashLinks.Flink && w32_ldr_free(&l,datafile));
    CHECK(w32_ldr_load(&l,path,0,&order[3]));
    CHECK(order[3]->entry.LoadCount == 1 && (order[3]->entry.Flags & 0x80000));
    CHECK(order[1]->entry.HashLinks.Flink == &order[3]->entry.HashLinks);
    lists(order,4);
    CHECK(w32_ldr_free(&l,order[3]));
    CHECK(order[1]->entry.HashLinks.Flink == &l.hash['N' & 31]);
    lists(order,3);
    CHECK(w32_ldr_load(&l,"client.dll",0,&order[3]));
    order[4] = w32_ldr_module(&l,"provider.dll");
    CHECK(order[4] && order[4]->initialization_order < order[3]->initialization_order);
    lists(order,5);
    CHECK(w32_ldr_free(&l,order[3]) && !w32_ldr_module(&l,"provider.dll"));
    lists(order,3);
    host.fail_attach = 1;
    CHECK(!w32_ldr_load(&l,path,0,&order[3]));
    lists(order,3);
    w32_ldr_shutdown(&l);
    CHECK(host.peb.Ldr == &l.lists && !host.peb.ImageBaseAddress && !l.modules);
    w32_stub_vm_teardown();
    CHECK(!host.allocations && !host.mappings);
    puts("PASS XP loader lists, heap and headers");
    return 0;
}
