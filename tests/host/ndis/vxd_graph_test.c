/* Authored control-flow/data fixtures; no foreign machine code execution.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "src/kernel/ndis/userhost.h"
#include "src/kernel/ndis/vxd_provider.h"
static uint8_t memory[0x40000],data_before[0x80];
static struct ndis_flag_table table;
static struct ndis_flag_workspace workspace;
static struct ntimage image;
static struct ndis_user_host host;
static unsigned allocated,fail_allocation;
static bool provider_live,provider_fail,provider_revoke;
static uint32_t provider_status;
static bool system_target;
bool ndis_system_vm_native_target(const struct ndis_user_host *h,uint16_t selector,uint32_t offset)
{ return h==&host && system_target && selector==0x0f && offset==0x200; }
bool ndis_system_vm_native_transfer(struct ndis_user_host *h,uint16_t selector,uint32_t offset,unsigned width)
{ return ndis_system_vm_native_target(h,selector,offset) && width==4; }
void ndis_system_vm_native_transfer_abort(struct ndis_user_host *h) { assert(h==&host); }
static size_t live;
static void *take(void *ctx,uint32_t n)
{ (void)ctx;if(++allocated==fail_allocation)return NULL;void *p=malloc(n);if(p)live+=n;return p; }
static void give(void *ctx,void *p,uint32_t n)
{ (void)ctx;assert(live>=n);live-=n;free(p); }
static bool owned(void *ctx,uint32_t generation) { (void)ctx;return generation==7; }
static int read_mem(void *ctx,uint32_t a,void *out,uint32_t n)
{ (void)ctx;if(a>=sizeof(memory)||n>sizeof(memory)-a)return 0;memcpy(out,memory+a,n);return 1; }
static int probe(void *ctx,uint32_t a,uint32_t n)
{ (void)ctx;return a>=0x20000 && a<sizeof(memory) && n<=sizeof(memory)-a; }
static int write_mem(void *ctx,uint32_t a,const void *in,uint32_t n)
{ if(!probe(ctx,a,n))return 0;memcpy(memory+a,in,n);return 1; }
static const struct ndis_flag_access access={.read=read_mem,.write=write_mem,.probe_write=probe};
static bool provider_owned(void *ctx,uint32_t generation)
{ assert(ctx==&provider_live);return provider_live && generation==7; }
static bool system_vm(void *ctx,uint32_t generation,uint32_t *value)
{ assert(provider_owned(ctx,generation));*value=0x34567;if(provider_revoke)provider_live=false;return !provider_fail; }
static bool irq_vector(void *ctx,uint32_t generation,uint32_t vm,uint32_t irq,uint8_t *vector)
{ assert(provider_owned(ctx,generation) && vm==0x34567 && irq==5);*vector=0x2d;return !provider_fail; }
static bool pm_vector(void *ctx,uint32_t generation,uint32_t vm,uint8_t vector,uint16_t *selector,uint32_t *offset,bool *reflection)
{ assert(provider_owned(ctx,generation) && vm==0x34567 && vector==0x2d);*selector=0x83;*offset=0x12345678;*reflection=true;return !provider_fail; }
static bool card_version(void *ctx,uint32_t generation,uint32_t *version)
{ assert(provider_owned(ctx,generation));*version=0x400;return !provider_fail; }
static bool card_services(void *ctx,uint32_t generation,struct ndis_vxd_card_call *call)
{
    assert(provider_owned(ctx,generation) && call->function==0x0b && call->client==0x1234 &&
           call->bytes==14 && call->callback==0x56789 && call->buffer==0x76543);
    call->client=0xabc;call->bytes=12;call->callback=0x98765;call->buffer=0x54321;call->status=provider_status;
    return !provider_fail;
}
static const struct ndis_vxd_provider provider={.context=&provider_live,.generation=7,.owned=provider_owned,
    .system_vm=system_vm,.irq_vector=irq_vector,.pm_vector=pm_vector,.card_version=card_version,.card_services=card_services};
static void setup(void)
{
    ndis_flags_release(&table);assert(!live);memset(memory,0,sizeof(memory));memset(&table,0,sizeof(table));
    workspace=(struct ndis_flag_workspace){.allocate=take,.release=give,.vxd_graph=true,.vxd_exit=0x160};
    image=(struct ntimage){.loaded=true,.hash={42},.platform={.user_host=true,.flag_table=&table,.flag_workspace=&workspace},
        .pe={.image=memory+0x10000,.base=0x10000,.size=0x1000,.entry=0x100,.section_count=1,
             .sections={{.rva=0,.span=0x1000,.flags=0xe0000000}}}};
    host=(struct ndis_user_host){.image=&image,.generation=7,.state=NDIS_HOST_LIVE,.virtual_if=false,
        .dispatcher_return=0x38000,.depth=1,.ops={.owned=owned}};
    uint8_t *b=image.pe.image;
    const uint8_t entry[]={0xb8,0,0,0,0,0xff,0xd0,0xff,0x24,0x8d,0,0,0,0};
    memcpy(b+0x100,entry,sizeof(entry));pe_put32(b+0x101,0x10200);pe_put32(b+0x10a,0x10180);
    /* No delimiter, and every mediated flag/INS opcode, inside literal data. */
    for(unsigned i=0x120;i<0x180;i++)b[i]=(uint8_t)i;
    memset(b+0x120,0xff,4);b[0x124]=0x9c;b[0x125]=0x9d;b[0x126]=0xcf;b[0x127]=0x6c;b[0x128]=0x6d;
    b[0x160]=0xc3;pe_put32(b+0x180,0x10200);pe_put32(b+0x184,0x10220);
    memcpy(data_before,b+0x120,sizeof(data_before));
    memcpy(b+0x200,(uint8_t[]){0x9c,0x9d,0xc2,4,0},5);b[0x220]=0xc3;
    memcpy(b+0x240,(uint8_t[]){0x9c,0xff,0xff},3);
    memcpy(b+0x260,(uint8_t[]){0xb8,0,0,0,0,0xeb,0xfa},7); /* branch into MOV's immediate */
    memcpy(b+0x280,(uint8_t[]){0xff,0x15,0x50,0x03,0x01,0,0x90,0x90,0xc3},9);
    pe_put32(b+0x350,0x39000);image.pe.dirs[12]=(struct pe_directory){0x350,4};
    allocated=fail_allocation=0;
}
static void patch(void)
{ assert(ndis_flags_patch(&image.pe,&table,&workspace,image.hash));assert(ndis_flags_valid(&image));assert(live==table.import_bytes); }
static struct trap_frame frame(uint32_t rva)
{ return (struct trap_frame){.vector=3,.cs=0x1b,.ds=0x23,.es=0x23,.fs=0x23,.gs=0x23,
    .user_ss=0x23,.eip=0x10001+rva,.user_esp=0x2f000,.eflags=0x202}; }
static void data_unchanged(void)
{
    /* Only the explicitly rooted exit RET lies in this data region. */
    uint8_t copy[sizeof(data_before)];memcpy(copy,image.pe.image+0x120,sizeof(copy));copy[0x40]=0xc3;
    assert(!memcmp(copy,data_before,sizeof(copy)));
}
static void callbacks_and_tables(void)
{
    setup();patch();data_unchanged();assert(image.pe.image[0x200]==0x9c);
    struct trap_frame f=frame(0x105);f.eax=0x10200;
    assert(ndis_flags_breakpoint(&host,&f,&access));assert(f.eip==0x10200 && f.user_esp==0x2effc);
    assert(pe_u32(memory+f.user_esp)==0x10107 && image.pe.image[0x200]==0xcc && image.pe.image[0x201]==0xcc);
    f.eip=0x10201;assert(ndis_flags_breakpoint(&host,&f,&access));assert(f.user_esp==0x2eff8);
    assert(!(pe_u32(memory+f.user_esp)&0x200));f.eip=0x10202;
    assert(ndis_flags_breakpoint(&host,&f,&access));assert(!host.virtual_if && f.user_esp==0x2effc);
    f.eip=0x10203;assert(ndis_flags_breakpoint(&host,&f,&access));assert(f.eip==0x10107 && f.user_esp==0x2f004);
    f.eip=0x10108;f.ecx=1;assert(ndis_flags_breakpoint(&host,&f,&access));
    assert(f.eip==0x10220 && image.pe.image[0x220]==0xcc);data_unchanged();
    pe_put32(memory+f.user_esp,host.dispatcher_return);f.eip=0x10221;
    assert(ndis_flags_breakpoint(&host,&f,&access));assert(f.eip==host.dispatcher_return);
    assert(live==table.import_bytes);
}
static void atomic_refusals(void)
{
    setup();patch();unsigned count=table.count;uint8_t before[0x1000];memcpy(before,image.pe.image,sizeof(before));
    assert(!ndis_flags_reach(&image,0x10240));assert(!strcmp(workspace.error_reason,"instruction-invalid-group"));
    assert(table.count==count && !memcmp(before,image.pe.image,sizeof(before)) && live==table.import_bytes);
    assert(!ndis_flags_reach(&image,0x10108) && !strcmp(workspace.error_reason,"flag-graph-site-overlap"));
    assert(table.count==count && !memcmp(before,image.pe.image,sizeof(before)));
    assert(!ndis_flags_reach(&image,0x10260));assert(!strcmp(workspace.error_reason,"flag-graph-overlap"));
    assert(table.count==count && !memcmp(before,image.pe.image,sizeof(before)) && live==table.import_bytes);
    struct trap_frame f=frame(0x105);f.eax=0x39200;struct trap_frame old=f;
    memset(memory+0x2effc,0xa5,4);assert(!ndis_flags_breakpoint(&host,&f,&access));
    assert(!memcmp(&f,&old,sizeof(f)) && pe_u32(memory+0x2effc)==0xa5a5a5a5);
    for(unsigned failure=1;failure<=2;failure++) {
        allocated=0;fail_allocation=failure;assert(!ndis_flags_reach(&image,0x10220));
        assert(!strcmp(workspace.error_reason,"flag-graph-memory") && live==table.import_bytes && table.count==count);
    }
    fail_allocation=0;assert(ndis_flags_reach(&image,0x10220));
    uint8_t changed=0x90;assert(!ndis_flags_store(&host,0x10106,&changed,1)); /* entire indirect site immutable */
    assert(ndis_flags_valid(&image));data_unchanged();
    assert(ndis_flags_reach(&image,0x10200));uint8_t prefix=0xf3;
    assert(ndis_flags_store(&host,0x101ff,&prefix,1));count=table.count;
    assert(!ndis_flags_reach(&image,0x101ff) && !strcmp(workspace.error_reason,"flag-instruction-prefix"));
    assert(table.count==count && ndis_flags_valid(&image));
}
static void imports_and_stores(void)
{
    setup();patch();assert(ndis_flags_reach(&image,0x10280));
    struct trap_frame f=frame(0x280);assert(ndis_flags_breakpoint(&host,&f,&access));
    assert(f.eip==0x39000 && pe_u32(memory+f.user_esp)==0x10286 && host.graph_return[0]==0x10286);
    const uint8_t flags[]={0x9c,0x9d};assert(ndis_flags_store(&host,0x10286,flags,2));
    assert(image.pe.image[0x286]==0x9c && image.pe.image[0x287]==0x9d);
    assert(ndis_flags_resume(&host,0x39020));assert(image.pe.image[0x286]==0xcc && image.pe.image[0x287]==0xcc);
    assert(ndis_flags_resume(&host,0x10286) && !host.graph_return[0]);
    assert(ndis_flags_valid(&image) && live==table.import_bytes);data_unchanged();
    /* A writable IAT is not authority to execute an arbitrary allocation. */
    pe_put32(image.pe.image+0x350,0x39200);f=frame(0x280);
    assert(!ndis_flags_breakpoint(&host,&f,&access));
}
static void register_providers(void)
{
    setup();provider_live=true;provider_fail=provider_revoke=false;provider_status=0x19;
    assert(!ndis_vxd_provider_available(NULL,1,3) && ndis_vxd_provider_available_name(&provider,"Get_Sys_VM_Handle"));
    struct trap_frame f=frame(0),old=f;f.eax=0x12345678;f.edi=0xfedcba98;
    assert(ndis_vxd_provider_call(&provider,1,3,&f) && f.ebx==0x34567 && f.eax==0x12345678 && f.edi==0xfedcba98);
    f.eax=5;f.eflags|=1;assert(ndis_vxd_provider_call(&provider,3,0x0d,&f) && f.eax==0x2d && (f.eflags&1));
    f.ecx=0xffff0000;assert(ndis_vxd_provider_call(&provider,1,0x44,&f));
    assert(f.ecx==0x83 && f.edx==0x12345678 && (f.eflags&0x40));
    f.eax=0xaabbcc0b;f.edx=0xaabb1234;f.ecx=0xccdd000e;f.esi=0x56789;f.ebx=0x76543;
    assert(ndis_vxd_provider_call(&provider,0x97c,1,&f));
    assert(f.eax==0x19 && (f.eflags&1) && f.edx==0xaabb0abc && f.ecx==0xccdd000c && f.esi==0x98765 && f.ebx==0x54321);
    assert((f.eflags&0x8c5)==1);provider_status=0;
    f.eax=0x0b;f.edx=0x1234;f.ecx=14;f.esi=0x56789;f.ebx=0x76543;
    assert(ndis_vxd_provider_call(&provider,0x97c,1,&f) && (f.eflags&0x8c5)==0x44);
    old=f;provider_fail=true;assert(!ndis_vxd_provider_call(&provider,1,3,&f) && !memcmp(&f,&old,sizeof(f)));
    provider_fail=false;provider_revoke=true;assert(!ndis_vxd_provider_call(&provider,1,3,&f) && !memcmp(&f,&old,sizeof(f)));
    assert(!ndis_vxd_provider_available_name(&provider,"PCCARD_Get_Version"));
    provider_live=true;provider_revoke=false;image.platform.vxd_provider=&provider;
    memcpy(image.pe.image+0x320,(uint8_t[]){0xcd,0x20,3,0,1,0,0xc3},7);
    memcpy(image.pe.image+0x340,(uint8_t[]){0xcd,0x20,0,0x80,0x7c,9},6);
    patch();assert(ndis_flags_reach(&image,0x10320) && ndis_flags_reach(&image,0x10340));
    f=frame(0x320);assert(ndis_flags_breakpoint(&host,&f,&access) && f.ebx==0x34567 && f.eip==0x10326);
    f=frame(0x340);pe_put32(memory+f.user_esp,host.dispatcher_return);
    assert(ndis_flags_breakpoint(&host,&f,&access) && f.eax==0x400 && !(f.eflags&1) &&
           f.eip==host.dispatcher_return && f.user_esp==0x2f004);
    f=frame(0x320);old=f;provider_live=false;
    assert(!ndis_flags_breakpoint(&host,&f,&access) && !memcmp(&f,&old,sizeof(f)));
    data_unchanged();
}
static void segmented_transfers(void)
{
    setup();
    uint8_t *b=image.pe.image;
    memcpy(b+0x400,(uint8_t[]){0x9a,0x20,0x04,0x01,0,0x1b,0,0xc3},8);
    memcpy(b+0x420,(uint8_t[]){0xca,8,0},3);
    memcpy(b+0x440,(uint8_t[]){0xea,0x20,0x02,0x01,0,0x1b,0},7);
    memcpy(b+0x460,(uint8_t[]){0xff,0x1d,0,0x80,2,0,0xc3},7);
    memcpy(b+0x480,(uint8_t[]){0xff,0x2d,0,0x80,2,0},6);
    memcpy(b+0x4a0,(uint8_t[]){0x65,0xff,0x15,0,0x80,2,0,0xc3},8);
    memcpy(b+0x4c0,(uint8_t[]){0x65,0xff,0x15,0x10,0,0,0,0xc3},8);
    memcpy(b+0x4e0,(uint8_t[]){0x64,0xff,0x25,0xfc,0x1f,0,0},7);
    patch();
    uint32_t roots[]={0x400,0x440,0x460,0x480,0x4a0,0x4c0,0x4e0};
    for(unsigned i=0;i<sizeof(roots)/sizeof(*roots);i++) assert(ndis_flags_reach(&image,image.pe.base+roots[i]));
    pe_put32(memory+0x28000,0x10420);pe_put16(memory+0x28004,0x1b);
    for(unsigned i=0;i<2;i++) {
        struct trap_frame f=frame(i?0x460:0x400);
        assert(ndis_flags_breakpoint(&host,&f,&access));
        assert(f.eip==0x10420 && f.cs==0x1b && f.user_esp==0x2eff8);
        assert(pe_u32(memory+f.user_esp)==(i?0x10466:0x10407) && pe_u32(memory+f.user_esp+4)==0x1b);
        f.eip++;assert(ndis_flags_breakpoint(&host,&f,&access));
        assert(f.eip==(i?0x10466:0x10407) && f.user_esp==0x2f008 && f.cs==0x1b);
    }
    pe_put32(memory+0x28000,0x10220);
    for(unsigned i=0;i<2;i++) {
        struct trap_frame f=frame(i?0x480:0x440);
        assert(ndis_flags_breakpoint(&host,&f,&access) && f.eip==0x10220 && f.user_esp==0x2f000);
    }
    for(unsigned rpl=0;rpl<4;rpl++) {
        pe_put16(memory+0x28004,(uint16_t)(0x18+rpl));
        struct trap_frame f=frame(0x460);
        assert(ndis_flags_breakpoint(&host,&f,&access) && f.cs==0x1b && f.user_esp==0x2eff8);
        f=frame(0x480);assert(ndis_flags_breakpoint(&host,&f,&access) && f.cs==0x1b && f.eip==0x10220);
    }
    struct trap_frame f=frame(0x4a0);
    assert(ndis_flags_breakpoint(&host,&f,&access) && f.eip==0x10220); /* GS = actual flat data */
    f=frame(0x4a0);f.gs=0x20;
    assert(ndis_flags_breakpoint(&host,&f,&access) && f.eip==0x10220); /* RPL does not change the descriptor */
    host.tib=0x24000;pe_put32(memory+host.tib+0x10,0x10220);pe_put32(memory+host.tib+8192-4,0x10220);
    f=frame(0x4c0);f.gs=0x4b;
    assert(ndis_flags_breakpoint(&host,&f,&access) && f.eip==0x10220); /* same descriptor through GS */
    f=frame(0x4c0);f.gs=0x48;
    assert(ndis_flags_breakpoint(&host,&f,&access) && f.eip==0x10220);
    f=frame(0x4e0);f.fs=0x4b;
    assert(ndis_flags_breakpoint(&host,&f,&access) && f.eip==0x10220); /* last valid TIB DWORD */
    for(unsigned i=0;i<6;i++) {
        f=frame(i>=4?0x420:i==3?0x4c0:0x480);
        if(i==0) pe_put16(memory+0x28004,8); /* kernel code */
        if(i==1) pe_put16(memory+0x28004,0x1f); /* uninstalled LDT */
        if(i==2) f.user_ss=0x4b; /* the task's stack must stay flat */
        if(i==3) f.gs=0; /* null GS */
        if(i==4) { pe_put32(memory+f.user_esp,0x10220);pe_put32(memory+f.user_esp+4,8); }
        if(i==5) { pe_put32(memory+f.user_esp,0x10220);pe_put32(memory+f.user_esp+4,0x18); } /* RET to inner RPL */
        struct trap_frame old=f;uint8_t stack[16];memcpy(stack,memory+0x2eff8,16);
        assert(!ndis_flags_breakpoint(&host,&f,&access) && !memcmp(&old,&f,sizeof(f)));
        assert(!memcmp(stack,memory+0x2eff8,16));
    }
    /* A DWORD crossing the actual TIB limit must fail before reading it. */
    system_target=true;pe_put16(memory+0x28004,0x0f);pe_put32(memory+0x28000,0x200);
    f=frame(0x480);assert(ndis_flags_breakpoint(&host,&f,&access) && f.cs==0x0f && f.eip==0x200);
    system_target=false;f=frame(0x480);struct trap_frame client_old=f;
    assert(!ndis_flags_breakpoint(&host,&f,&access) && !memcmp(&client_old,&f,sizeof(f)));
    pe_put32(memory+0x28000,0x10220);pe_put16(memory+0x28004,0x1b);
    memcpy(b+0x500,(uint8_t[]){0x65,0xff,0x25,0xfd,0x1f,0,0},7);
    assert(ndis_flags_reach(&image,0x10500));f=frame(0x500);f.gs=0x4b;
    struct trap_frame old=f;assert(!ndis_flags_breakpoint(&host,&f,&access) && !memcmp(&old,&f,sizeof(f)));
    memcpy(b+0x520,(uint8_t[]){0xff,0x55,0,0xc3},4);
    assert(ndis_flags_reach(&image,0x10520));f=frame(0x520);f.ebp=0x28000;f.ds=0x4b;
    assert(ndis_flags_breakpoint(&host,&f,&access) && f.eip==0x10220); /* EBP defaults to SS, not DS */
    assert(ndis_flags_valid(&image));data_unchanged();
}
static void growing_sites(void)
{
    setup();image.pe.size=image.pe.sections[0].span=0x3000;
    unsigned calls=NDIS_FLAG_SITES+17;
    for(unsigned i=0;i<calls;i++) { image.pe.image[0x400+2*i]=0xff;image.pe.image[0x401+2*i]=0xd0; }
    image.pe.image[0x400+2*calls]=0xc3;patch();
    unsigned first=table.count;allocated=0;fail_allocation=3;
    assert(!ndis_flags_reach(&image,0x10400) && !strcmp(workspace.error_reason,"flag-site-memory"));
    assert(table.count==first && !table.extra && live==table.import_bytes);
    for(unsigned i=0;i<calls;i++) assert(image.pe.image[0x400+2*i]==0xff);
    fail_allocation=0;
    assert(ndis_flags_reach(&image,0x10400) && table.count>NDIS_FLAG_SITES && table.extra_capacity);
    assert(live==table.import_bytes+table.extra_capacity*sizeof(*table.extra));
    for(unsigned i=0;i<calls;i++) assert(image.pe.image[0x400+2*i]==0xcc && image.pe.image[0x401+2*i]==0xd0);
    struct trap_frame f=frame(0x400+2*(calls-1));f.eax=0x10220;
    assert(ndis_flags_breakpoint(&host,&f,&access) && f.eip==0x10220);
    assert(ndis_flags_valid(&image));data_unchanged();ndis_flags_release(&table);assert(!live);
}
static void module_callbacks(void)
{
    setup();patch();
    struct ntimage native={.loaded=true,.pe={.base=0x30000,.size=0x1000,.section_count=1,
        .sections={{.rva=0,.span=0x1000,.flags=0x60000000}}}};
    struct ndis_module_set modules={.count=1,.module={{.image=&native}}};image.platform.modules=&modules;
    host.depth=0;host.virtual_if=true;host.count=1;
    host.queue[0]=(struct ndis_host_event){.token=1,.address=0x30000,.generation=7,.kind=NDIS_HOST_LIFECYCLE,.deadline=10000};
    struct ndis_host_event event;assert(ndis_host_take(&host,0,&event) && event.address==0x30000);
    /* A converted module inside an NT-rooted host needs preparation too. */
    modules.module[0].image=&image;native.platform.modules=&modules;image.platform.modules=0;host.image=&native;
    host.depth=host.head=0;host.count=1;host.queue[0].address=0x10220;
    assert(image.pe.image[0x220]==0xc3 && ndis_host_take(&host,0,&event) && event.address==0x10220);
    assert(image.pe.image[0x220]==0xcc);data_unchanged();
    assert(ndis_flags_reach(&image,0x10280));struct trap_frame f=frame(0x280);
    assert(ndis_flags_breakpoint(&host,&f,&access) && f.eip==0x39000);
}
int main(void)
{
    callbacks_and_tables();atomic_refusals();imports_and_stores();register_providers();segmented_transfers();growing_sites();module_callbacks();
    ndis_flags_release(&table);assert(!live);
    puts("PASS VxD graph: callback/table destinations, flag mediation, literal data, imports/stores, atomic refusals and allocation rollback");
    return 0;
}
