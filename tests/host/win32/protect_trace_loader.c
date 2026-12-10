/* Real PE walkers and loader, H0 only: IAT instrumentation, never PE execution.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "adapter/linux.h"
#include <w32/shims.h>
#include "../../../sdk/win32/ntdll/protect_trace.h"
#define CHECK(c) do{if(!(c)){host_print("FAIL trace loader line ");host_number(__LINE__);host_print("\n");return 1;}}while(0)
int host_main(int argc,char **argv){
    CHECK(argc==2);
    for(unsigned enabled=0;enabled<2;enabled++)for(unsigned variant=0;variant<5;variant++){
        w32_shims.mask=enabled?W32_SHIM_BIT(W32_SH_SECDRV):0;
        struct w32_loader l;
        w32_ldr_init(&l,&host.services,&host.peb);w32_ldr_bind(&l);
        w32_copy_string(l.exe_directory,sizeof(l.exe_directory),argv[1]);
        CHECK(w32_ldr_thread_attach(&l,&host.teb));
        char path[W32_PATH_MAX];w32_copy_string(path,sizeof(path),argv[1]);
        ULONG at=w32_strlen(path);w32_copy_string(path+at,sizeof(path)-at,variant==0?"/normal.exe":variant==1?"/fallback.exe":variant==2?"/bound.exe":variant==3?"/ordinal.exe":"/ordinary-ordinal.exe");
        struct w32_module *m;
        CHECK(w32_ldr_load(&l,path,W32_LOAD_EXECUTABLE,&m));
        struct w32_module *provider=w32_ldr_module(&l,variant==4?"provider-plain.dll":"provider.dll");CHECK(provider);
        void *address=w32_ldr_proc(&l,provider,"FixtureValue",0,0xffffffffu);
        CHECK(address==provider->pe.image+0x1000);
        CHECK(*(const uint8_t *)address==0xb8); /* original export prologue */
        ULONG iat=w32_u32(m->pe.image+0x2120);
        if(enabled){
            CHECK(iat!=(ULONG)(uintptr_t)address);
            const uint8_t *thunk=(void *)(uintptr_t)iat;
            CHECK(thunk[0]==0x68&&thunk[5]==0xe9);
            CHECK(w32_trace_import_entry_only(&l,m,0x2120)==(variant!=4)); /* alias, ordinal, ordinary control */
        }else CHECK(iat==(ULONG)(uintptr_t)address);
        w32_ldr_shutdown(&l);
        CHECK(!host.allocations&&!host.mappings);
    }
    w32_shims.mask=0;
    host_print("PASS real loader: ordinary/OFT=0/bound IAT, shim isolation, original export/dynamic address and zero residual trace mappings\n");
    return 0;
}
