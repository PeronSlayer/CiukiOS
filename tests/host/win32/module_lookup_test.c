/* H0: real loader and PE headers; no execution of mapped x86 code.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "adapter/linux.h"
#include <w32/shims.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#define CHECK(c) do { if (!(c)) { fprintf(stderr,"module lookup line %u\n",__LINE__); exit(1); } } while (0)
static unsigned notes;
static char last_name[112],last_detail[80],last_event[24];
NTSTATUS W32API LdrFindEntryForAddress(const void *,struct w32_ldr_entry **);
void *W32API RtlPcToFileHeader(void *,void **);
static void observe(void *ctx,const char *event,const char *name,const char *detail){
    (void)ctx;if(strcmp(event,"module-handle")&&strcmp(event,"proc-address"))return;
    /* Observation remains inside the lock to pin the image; its kernel
     * transport, scalar tail and reads must therefore never wait. */
    if(!strstr(detail,":c000000d:"))CHECK(NtCurrentTeb()->ProcessEnvironmentBlock->FastPebLock->RecursionCount>0);
    CHECK(strlen(name)<sizeof(last_name)&&strlen(detail)<sizeof(last_detail));
    strcpy(last_name,name);strcpy(last_detail,detail);strcpy(last_event,event);notes++;
    NtCurrentTeb()->LastErrorValue=999; /* observing must not alter last error */
}
static void exports(struct w32_pe *pe){
    /* Walk from MZ using only the mapped bytes, independent of the loader's
     * cached directory, then check both native spellings against the EAT. */
    const uint8_t *image=pe->image;
    CHECK(w32_u16(image)==0x5a4d);
    const uint8_t *nt=image+w32_u32(image+60);
    CHECK(w32_u32(nt)==0x4550&&w32_u16(nt+24)==0x10b);
    const uint8_t *ed=image+w32_u32(nt+120);
    const uint8_t *eat=image+w32_u32(ed+28),*pointer=image+w32_u32(ed+32),*ord=image+w32_u32(ed+36);
    const uint8_t close_bytes[]={0xb8,25,0,0,0,0xba,0,3,0xfe,0x7f,0xff,0x12,0xc2,4,0};
    unsigned matched=0;
    for (unsigned i=0;i<w32_u32(ed+24);i++) {
        const char *name=(const char *)image+w32_u32(pointer+4*i);
        if (strcmp(name,"NtClose") && strcmp(name,"ZwClose")) continue;
        const uint8_t *entry=image+w32_u32(eat+4*w32_u16(ord+2*i));
        CHECK(!memcmp(entry,close_bytes,sizeof(close_bytes)));
        matched++;
    }
    CHECK(matched==2);
    struct w32_loader l;w32_ldr_init(&l,&host.services,&host.peb);w32_ldr_bind(&l);
    struct w32_module m={.pe=*pe,.builtin=1};strcpy(m.name,"ntdll.dll");l.modules=&m;
    struct w32_directory d=pe->dirs[0];CHECK(d.size>=40);
    const uint8_t *head=w32_pe_span(pe,d.rva,40);CHECK(head);
    ULONG base=w32_u32(head+16),nf=w32_u32(head+20),nn=w32_u32(head+24);
    const uint8_t *functions=w32_pe_span(pe,w32_u32(head+28),nf*4);
    const uint8_t *names=w32_pe_span(pe,w32_u32(head+32),nn*4);
    const uint8_t *ordinals=w32_pe_span(pe,w32_u32(head+36),nn*2);
    CHECK(nf&&nf<=65536&&nn<=nf&&functions&&names&&ordinals);
    CHECK(base==1 && !w32_u32(functions));
    void *hole=0;
    CHECK(LdrGetProcedureAddress(pe->image,0,1,&hole)!=0 && !hole);
    const char *prior=0;
    for(ULONG i=0;i<nn;i++){
        const char *name=w32_pe_string(pe,w32_u32(names+i*4));CHECK(name);
        CHECK(!prior||strcmp(prior,name)<0);prior=name;
        ULONG index=w32_u16(ordinals+i*2);CHECK(index<nf);
        ULONG rva=w32_u32(functions+index*4);CHECK(rva&&w32_pe_span(pe,rva,1));
        /* ntdll exports are direct; a future forwarder needs an explicit
         * target fixture, never compare a forwarder string with a function. */
        CHECK(rva<d.rva||rva-d.rva>=d.size);
        ANSI_STRING s={(uint16_t)strlen(name),(uint16_t)(strlen(name)+1),(char *)name};
        void *named=0,*numbered=0;host.teb.LastErrorValue=123;
        CHECK(!LdrGetProcedureAddress(pe->image,&s,0,&named));
        CHECK(!LdrGetProcedureAddress(pe->image,0,base+index,&numbered));
        CHECK(named==pe->image+rva&&numbered==named&&host.teb.LastErrorValue==123);
    }
    printf("EXPORT ntdll base=%08x directory=%08x bytes=%08x ordinal_base=%u functions=%u names=%u eat=%08x names_rva=%08x ordinals_rva=%08x sorted=1 direct_lookup_agrees=1\n",
        (ULONG)(uintptr_t)pe->image,d.rva,d.size,base,nf,nn,w32_u32(head+28),w32_u32(head+32),w32_u32(head+36));
    l.modules=0;w32_ldr_shutdown(&l);
}
static void headers(const char *name,struct w32_pe *pe,const uint8_t *source){
    const uint8_t *mapped=pe->image;
    ULONG nt=w32_u32(mapped+60),o=nt+24,sections=o+w32_u16(mapped+nt+20);
    CHECK(w32_u32(source+o+28)==pe->preferred && pe->base==(ULONG)(uintptr_t)mapped);
    CHECK(!memcmp(mapped,source,pe->headers));
    CHECK(w32_u16(mapped)==0x5a4d&&w32_u32(mapped+nt)==0x4550&&w32_u16(mapped+o)==0x10b);
    CHECK(w32_u32(mapped+o+56)==pe->size&&w32_u32(mapped+o+60)==pe->headers);
    printf("PE %s base=%08x lfanew=%08x machine=%04x magic=%04x image_base=%08x image_size=%08x headers=%08x section_align=%08x file_align=%08x entry_rva=%08x sections=%u directories=%u\n",
        name,(ULONG)(uintptr_t)mapped,nt,w32_u16(mapped+nt+4),w32_u16(mapped+o),
        w32_u32(mapped+o+28),pe->size,pe->headers,w32_u32(mapped+o+32),w32_u32(mapped+o+36),
        w32_u32(mapped+o+16),pe->section_count,w32_u32(mapped+o+92));
    for(unsigned i=0;i<pe->section_count;i++){
        const uint8_t *s=mapped+sections+40*i;
        CHECK(w32_u32(s+12)==pe->sections[i].rva&&w32_u32(s+16)==pe->sections[i].raw);
        printf("SECTION %s %u virtual_size=%08x rva=%08x raw_size=%08x raw_offset=%08x flags=%08x\n",
            name,i,w32_u32(s+8),w32_u32(s+12),w32_u32(s+16),w32_u32(s+20),w32_u32(s+36));
    }
    for(unsigned i=0;i<w32_u32(mapped+o+92);i++){
        CHECK(w32_u32(mapped+o+96+8*i)==pe->dirs[i].rva&&w32_u32(mapped+o+100+8*i)==pe->dirs[i].size);
        printf("DIRECTORY %s %u rva=%08x size=%08x\n",name,i,pe->dirs[i].rva,pe->dirs[i].size);
    }
}
int host_main(int argc,char **argv){
    CHECK(argc>=2);host.services.diagnostic=observe;
    for(unsigned enabled=0;enabled<2;enabled++)for(unsigned relocated=0;relocated<2;relocated++){
        w32_shims.mask=enabled?W32_SHIM_BIT(W32_SH_SECDRV):0;
        struct w32_loader l;w32_ldr_init(&l,&host.services,&host.peb);w32_ldr_bind(&l);
        w32_copy_string(l.exe_directory,sizeof(l.exe_directory),argv[1]);
        char path[W32_PATH_MAX];snprintf(path,sizeof(path),"%s/provider.dll",argv[1]);
        struct w32_file file;CHECK(host.services.open(&host,path,&file));
        struct w32_builtin builtin={.name="provider.dll",.path=path,.sha256="0000000000000000000000000000000000000000000000000000000000000000",.base=0x70000000,.size=0x4000};
        void *collision=0;
        if(relocated)collision=host.services.map(&host,0x70000000,0x4000,1);
        else {l.builtins=&builtin;l.builtin_count=1;}
        CHECK(!relocated||collision);
        struct w32_module *m;CHECK(w32_ldr_load(&l,"provider.dll",0,&m));
        CHECK((m->pe.image!=(void *)(uintptr_t)0x70000000)==relocated);
        struct w32_ldr_entry *entry=0;
        void *base=0;
        CHECK(!LdrFindEntryForAddress(m->pe.image+m->pe.size-1,&entry)&&entry==&m->entry);
        CHECK(RtlPcToFileHeader(m->pe.image+1,&base)==m->pe.image&&base==m->pe.image);
        CHECK(!RtlPcToFileHeader(m->pe.image+m->pe.size,&base)&&!base);
        CHECK(m->builtin==!relocated);
        headers(relocated?"relocated-provider":"builtin-provider",&m->pe,file.bytes);
        ULONG references=m->references;WCHAR wide[]={'P','R','O','V','I','D','E','R','.','D','L','L','X'};
        UNICODE_STRING name={24,24,wide};void *handle=(void *)1;notes=0;host.teb.LastErrorValue=123;
        CHECK(!LdrGetDllHandle(0,0,&name,&handle)&&handle==m->pe.image&&m->references==references);
        CHECK(notes==enabled&&host.teb.LastErrorValue==123);
        if(enabled){
            char want[80];snprintf(want,sizeof(want),"l:%08x:%08x:00000000:0000007b:00000000",(ULONG)(uintptr_t)&name,(ULONG)(uintptr_t)handle);
            CHECK(!strcmp(last_name,"PROVIDER.DLL")&&!strcmp(last_detail,want));
        }
        wide[0]='x';CHECK(LdrGetDllHandle(0,0,&name,&handle)==STATUS_DLL_NOT_FOUND&&!handle);
        CHECK(notes==2*enabled&&host.teb.LastErrorValue==123);
        name.Length=3;CHECK(LdrGetDllHandle(0,0,&name,&handle)==STATUS_INVALID_PARAMETER&&!handle);
        CHECK(notes==3*enabled&&host.teb.LastErrorValue==123);
        if(enabled)CHECK(!strcmp(last_name,"-")&&strstr(last_detail,":c000000d:0000007b:00000002"));
        CHECK(LdrGetDllHandle(0,0,0,&handle)==STATUS_DLL_NOT_FOUND&&!handle);
        CHECK(notes==4*enabled&&host.teb.LastErrorValue==123);
        /* NULL retrieves the main executable's base without a refcount change. */
        l.main=m;CHECK(!LdrGetDllHandle(0,0,0,&handle)&&handle==m->pe.image);
        CHECK(m->references==references&&notes==5*enabled&&host.teb.LastErrorValue==123);l.main=0;
        /* Scalar completion from the production loader, including a counted
         * non-NUL name and failed lookup. The private copy is never rescanned
         * through the caller's buffer by the observation. */
        char symbol[]="FixtureValueX";ANSI_STRING s={12,12,symbol};void *proc=0;
        CHECK(!LdrGetProcedureAddress(m->pe.image,&s,0,&proc)&&proc==m->pe.image+0x1000);
        CHECK(notes==6*enabled&&host.teb.LastErrorValue==123&&m->references==references);
        if(enabled){
            char want[80];snprintf(want,sizeof(want),"%08x:%08x:00000000:0000007b:00000000:00000000:",
                (ULONG)(uintptr_t)m->pe.image,(ULONG)(uintptr_t)proc);
            CHECK(!strcmp(last_event,"proc-address")&&!strcmp(last_name,"provider.dll!FixtureValue"));
            CHECK(!strncmp(last_detail,want,strlen(want)));
        }
        CHECK(!LdrGetProcedureAddress(m->pe.image,0,7,&proc)&&proc==m->pe.image+0x1000);
        if(enabled)CHECK(!strcmp(last_name,"provider.dll!#7")&&strstr(last_detail,":00000007:00000001:"));
        symbol[0]='f';CHECK(LdrGetProcedureAddress(m->pe.image,&s,0,&proc)==STATUS_ENTRYPOINT_NOT_FOUND&&!proc);
        if(enabled)CHECK(strstr(last_detail,":c0000139:0000007b:"));
        s.Length=256;CHECK(LdrGetProcedureAddress(m->pe.image,&s,0,&proc)==STATUS_INVALID_PARAMETER&&!proc);
        CHECK(notes==9*enabled&&host.teb.LastErrorValue==123&&m->references==references);
        char long_symbol[256];memset(long_symbol,'a',255);long_symbol[255]=0;
        s=(ANSI_STRING){255,256,long_symbol};
        CHECK(LdrGetProcedureAddress(m->pe.image,&s,0,&proc)==STATUS_ENTRYPOINT_NOT_FOUND&&!proc);
        if(enabled)CHECK(strlen(last_name)==strlen("provider.dll!")+63&&strstr(last_detail,":00000000:00000004:"));
        s=(ANSI_STRING){3,4,"A B"};
        CHECK(LdrGetProcedureAddress(m->pe.image,&s,0,&proc)==STATUS_ENTRYPOINT_NOT_FOUND&&!proc);
        if(enabled)CHECK(!strcmp(last_name,"provider.dll!A_B")&&strstr(last_detail,":00000000:00000008:"));
        CHECK(notes==11*enabled&&host.teb.LastErrorValue==123&&m->references==references);
        CHECK(LdrGetProcedureAddress(m->pe.image,0,0xffffffffu,&proc)==STATUS_ENTRYPOINT_NOT_FOUND&&!proc);
        if(enabled)CHECK(!strcmp(last_name,"provider.dll!#4294967295")&&strstr(last_detail,":ffffffff:00000001:"));
        CHECK(notes==12*enabled&&host.teb.LastErrorValue==123&&m->references==references);
        w32_ldr_shutdown(&l);host.services.close(&host,&file);
        if(collision)host.services.unmap(&host,collision,0x4000);
        CHECK(!host.allocations&&!host.mappings);
    }
    w32_shims.mask=0;
    /* Production-built DLLs, through the real PE mapper and page protector.
     * Imports are deliberately not executed by this H0 inspection. */
    for(int i=2;i<argc;i++){
        struct w32_file file;CHECK(host.services.open(&host,argv[i],&file));
        struct w32_pe pe;struct w32_error error={0};CHECK(w32_pe_parse(&pe,file.bytes,file.size,&error));
        void *image=host.services.map(&host,pe.preferred,pe.size,1);CHECK(image);
        CHECK(w32_pe_copy_image(&pe,image)&&w32_pe_relocate(&pe,pe.preferred)&&w32_pe_protect(&pe,&host.services));
        headers(argv[i],&pe,file.bytes);
        if(i==2)exports(&pe); /* first production-built DLL is ntdll */
        host.services.unmap(&host,image,pe.size);host.services.close(&host,&file);
    }
    CHECK(!host.allocations&&!host.mappings);
    puts("PASS module lookup: builtin/relocated, case-insensitive counted names, NULL/missing/invalid, unchanged refs/errors, preferred header base and size");
    return 0;
}
