/* NT5 ownership/priority/service semantics on synthetic resident memory.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "src/kernel/ndis/nt_runtime.h"
#include "src/kernel/ndis/nt_services.h"
#include "src/kernel/ndis/user_memory.h"
static struct ndis_nt_runtime r;
static struct ndis_user_host h;
static struct ntimage image;
static uint8_t memory[65536];
static uint64_t now,wall;
static unsigned notices;
static bool wait_signal;
static struct mm_pin pin,dma_pins[64];
static bool dma_live[64];static uint32_t next_dma_ticket;
int mm_pin(struct mm_pin *p)
{ for(unsigned i=0;i<64;i++) if(!dma_live[i]) { p->ticket=next_dma_ticket++;dma_pins[i]=*p;dma_live[i]=true;return 0; }return -1; }
int mm_unpin(struct mm_pin *p,uint32_t generation)
{ if(generation!=7) return -1;
  for(unsigned i=0;i<64;i++) if(dma_live[i] && !memcmp(p,&dma_pins[i],sizeof(*p))) { dma_live[i]=false;return 0; }return -1; }
static struct ndis_nt_services services;
static struct ndis_user_export veneers[NDIS_NT_EXPORTS];
static uint8_t veneer_page[8192];static unsigned veneer_count,irp_completions;
static uint64_t call(const char *name,const uint32_t *args,unsigned count)
{
    for(unsigned i=0;i<veneer_count;i++) if(!strcmp(veneers[i].symbol->name,name)) {
        uint32_t offset=veneers[i].address-0x500000;
        /* Round 23: the callback loops (IofCallDriver, IofCompleteRequest and
         * the stdcall loops) pass their phase first and carry the operation at
         * byte 23; a stdcall loop's own arguments lie at frame+56. */
        if(veneer_page[offset]==0x53 && veneer_page[offset+1]==0x55 && veneer_page[offset+22]==0xbb) {
            uint32_t phase=veneer_page[offset+8];memset(memory+0x6000,0,56+count*4);memcpy(memory+0x6000,&phase,4);
            memcpy(memory+(veneer_page[offset+71]==0xc2?0x6000+56:0x6004),args,count*4);
            return ndis_nt_service(&services,pe_u32(veneer_page+offset+23),0x206000);
        }
        memcpy(memory+0x6000,args,count*4);
        /* mov ebx,imm32 (trap veneers) or push imm8 (the native lookaside delete loop). */
        uint32_t op=veneer_page[offset+5]==0x6a?veneer_page[offset+6]:pe_u32(veneer_page+offset+6);
        return ndis_nt_service(&services,op,0x206000);
    }
    assert(0);return 0;
}
static uint32_t port(void *ctx,uint32_t address,unsigned width,bool write,uint32_t value,bool *ok)
{ (void)ctx;(void)value;*ok=address==0x3000 && width==2;return write?0:0x1234; }
static bool mmio(void *ctx,uint32_t address,unsigned width,uint32_t value)
{ (void)ctx;return address==0x400000 && width==4 && value==123; }
static int stall(void *ctx,uint32_t us) { (void)ctx;return us<=50?0:-1; }
static void irp_done(void *ctx,int32_t status,uint32_t bytes)
{ assert(ctx==&services && status==0 && bytes==19);irp_completions++; }
bool mm_pin_valid(const struct mm_pin *p,uint32_t gen)
{ if(gen!=7) return false;if(!memcmp(p,&pin,sizeof(pin))) return true;
  for(unsigned i=0;i<64;i++) if(dma_live[i] && !memcmp(p,&dma_pins[i],sizeof(*p))) return true;return false; }
static bool owned(void *c,uint32_t gen) { (void)c;return gen==7; }
static bool mask(void *c,bool on) { (void)c;(void)on;return true; }
static bool fence(void *c) { (void)c;return false; }
static void simple(void *c) { (void)c; }
static void retain(void *c) { (void)c;ndis_nt_stop(&r); }
static void detach(void *c,uint32_t gen) { (void)c;(void)gen; }
static void record(void *c,const char *s,uint32_t v,uint32_t e) { (void)c;(void)s;(void)v;(void)e; }
/* Round 11: the pool's expansion window on the model address space; only
 * pages the grow model mapped are readable/writable, as borrowed PTEs are. */
#define WINDOW_BASE 0x400000u
#define WINDOW_BYTES (1024u*1024u)
static uint8_t expansion[WINDOW_BYTES];
static bool expansion_mapped[WINDOW_BYTES/4096];
static uint8_t *model_at(uint32_t address,uint32_t bytes)
{
    if(address>=0x200000 && address-0x200000<=sizeof(memory) && bytes<=sizeof(memory)-(address-0x200000))
        return memory+(address-0x200000);
    if(address<WINDOW_BASE || address-WINDOW_BASE>=WINDOW_BYTES || bytes>WINDOW_BYTES-(address-WINDOW_BASE)) return NULL;
    for(uint32_t at=(address-WINDOW_BASE)&~4095u;bytes && at<address-WINDOW_BASE+bytes;at+=4096)
        if(!expansion_mapped[at/4096]) return NULL;
    return expansion+(address-WINDOW_BASE);
}
static int rd(void *c,uint32_t address,void *out,uint32_t bytes)
{ (void)c;uint8_t *at=model_at(address,bytes);if(!at) return 0;memcpy(out,at,bytes);return 1; }
static int wr(void *c,uint32_t address,const void *in,uint32_t bytes)
{ (void)c;uint8_t *at=model_at(address,bytes);if(!at) return 0;memcpy(at,in,bytes);return 1; }
static uint64_t clock_now(void *c) { (void)c;return now; }
static uint64_t clock_wall(void *c) { (void)c;return wall; }
static int queue(void *c,uint32_t fn,unsigned argc,const uint32_t *args,uint32_t *token)
{ (void)c;assert(argc==4 && args);return ndis_host_enqueue(&h,NDIS_HOST_DPC,fn,args[0],now/10,token); }
static bool cancel(void *c,uint32_t token) { (void)c;return ndis_host_cancel_queued(&h,7,token); }
/* Round 10: PASSIVE/INLINE calls and their kernel-owned results. */
static struct { uint32_t token,fn,args[3];unsigned argc;enum ndis_host_kind kind;bool live,done; } calls[64];
static bool calls_refused;
static int foreign_call(void *c,enum ndis_host_kind kind,uint32_t fn,unsigned argc,const uint32_t *args,uint32_t *token)
{
    (void)c;if(calls_refused) return 0;
    unsigned i=0;while(i<64 && calls[i].live) i++;assert(i<64 && argc<=3);
    if(!ndis_host_enqueue(&h,kind,fn,0,now/10,token)) return 0;
    calls[i].token=*token;calls[i].fn=fn;calls[i].argc=argc;calls[i].kind=kind;calls[i].live=true;calls[i].done=false;
    memset(calls[i].args,0,sizeof(calls[i].args));if(argc) memcpy(calls[i].args,args,argc*4);return 1;
}
static int foreign_result(void *c,uint32_t token,uint32_t *value)
{
    (void)c;
    for(unsigned i=0;i<64;i++) if(calls[i].live && calls[i].done && calls[i].token==token) { *value=0;calls[i].live=false;return 1; }
    return 0;
}
static int call_index(uint32_t token)
{ for(unsigned i=0;i<64;i++) if(calls[i].live && calls[i].token==token) return (int)i;return -1; }
static uint64_t time_of_day(void *c) { (void)c;return wall+5; }
static void wake(void *c) { (void)c;notices++; }
static bool wait(void *c,bool (*pred)(void *),void *ctx,uint64_t due)
{
    (void)c;if(pred(ctx)) return true;
    if(wait_signal) { int32_t old;assert(ndis_nt_event_set(&r,0x200100,1,&old));return pred(ctx); }
    now=due;return false;
}
static void setup(void)
{
    memset(memory,0,sizeof(memory));memset(dma_live,0,sizeof(dma_live));next_dma_ticket=100;now=10000;wall=116444736000000000ull;notices=0;wait_signal=false;
    pin=(struct mm_pin){.generation=7,.first_pfn=128,.pages=16,.ticket=42};
    image=(struct ntimage){.loaded=true,.platform={.user_host=true},.pe={.base=0x100000,.size=4096,
        .section_count=1,.sections={{.span=4096,.flags=0x60000000}}}};
    h=(struct ndis_user_host){.image=&image,.generation=7,.state=NDIS_HOST_LIVE,.dirql=5,.virtual_if=true,
        .ops={.owned=owned,.mask=mask,.fence=fence,.detach=detach,.retain=retain,.cancel=simple,.record=record,.notify=simple}};
    memset(calls,0,sizeof(calls));calls_refused=false;
    struct ndis_nt_ops ops={0,rd,wr,clock_now,clock_wall,queue,cancel,wait,wake,foreign_call,foreign_result,time_of_day,0,0,0};
    assert(ndis_nt_init(&r,&h,&ops,0x200000,sizeof(memory),&pin,0));h.nt=&r;
    uint32_t token;struct ndis_host_event e;assert(ndis_host_enqueue(&h,NDIS_HOST_PASSIVE,0x100000,0,now/10,&token));
    assert(ndis_host_take(&h,now/10,&e));
}
static void equality_tests(void)
{
    bool equal;
    /* Full bound, an unaligned buffer, embedded NUL, last-chunk mismatch,
     * prefix lengths and empty counted strings. */
    setup();
    for(unsigned i=0;i<4096;i+=2) { pe_put16(memory+0x4001+i,'a');pe_put16(memory+0x6001+i,'A'); }
    struct ndis_nt_string a={4096,4096,0x204001},b={4096,4096,0x206001};
    memcpy(memory+0x3800,&a,8);memcpy(memory+0x3810,&b,8);
    assert(ndis_nt_unicode_equal(&r,0x203800,0x203810,true,&equal) && equal);
    assert(ndis_nt_unicode_equal(&r,0x203800,0x203810,false,&equal) && !equal);
    memory[0x6fff]='B';assert(ndis_nt_unicode_equal(&r,0x203800,0x203810,true,&equal) && !equal);
    b.length=4094;memcpy(memory+0x3810,&b,8);
    assert(ndis_nt_unicode_equal(&r,0x203800,0x203810,true,&equal) && !equal);
    a=(struct ndis_nt_string){0};b=a;memcpy(memory+0x3800,&a,8);memcpy(memory+0x3810,&b,8);
    assert(ndis_nt_unicode_equal(&r,0x203800,0x203810,true,&equal) && equal);
    for(unsigned bad=0;bad<8;bad++) {
        setup();a=(struct ndis_nt_string){2,2,0x204000};b=a;
        if(bad==0) a.length=1;
        if(bad==1) a.maximum=0;
        if(bad==2) a.length=a.maximum=4098;
        if(bad==3) a.buffer=0;
        if(bad==4) a.buffer=0xbfffffff;
        if(bad==5) a.buffer=0x20ffff; /* mapped range ends midway through unit */
        if(bad==6) h.irql=2;
        memcpy(memory+0x3800,&a,8);memcpy(memory+0x3810,&b,8);
        assert(!ndis_nt_unicode_equal(&r,bad==7?0x20ffff:0x203800,0x203810,true,&equal));
        assert(!equal && h.state==NDIS_HOST_QUARANTINED);
    }
    puts("PASS counted Unicode equality: 4096-byte bound, case/NUL/prefix/chunks and eight contained descriptor/IRQL faults");
}
static void service_tests(void)
{
    setup();services=(struct ndis_nt_services){.runtime=&r,.port=port,.mmio=mmio,.stall=stall};
    /* Round 23: 176 functions (native bodies spanning two or three slots), KeTickCount and IoFileObjectType; round 26: 177. */
    assert(ndis_nt_veneers(veneer_page,sizeof(veneer_page),0x500000,0x502000,veneers,NDIS_NT_EXPORTS,&veneer_count) && veneer_count==179);
    static const char *const natives[]={"_allshl","_allshr","_aullshr","memcpy","memset","strlen","InterlockedExchange",
        "ExInterlockedAddLargeStatistic","ExDeleteNPagedLookasideList","isdigit","memmove","RtlCompareMemory",
        "InterlockedIncrement","InterlockedDecrement","IofCallDriver","IofCompleteRequest","InterlockedCompareExchange",
        "CiukiAllocateAdapterChannel","CiukiGetScatterGatherList","RtlQueryRegistryValues","PoCallDriver","PoRequestPowerIrp",
        "_except_handler3","IoCancelIrp","CiukiInvalidDeviceRequest"};   /* round 26: IopInvalidDeviceRequest */
    for(unsigned i=0;i<veneer_count;i++) {
        assert(veneers[i].address<0xc0000000 && veneers[i].symbol->implemented && !veneers[i].symbol->ordinal);
        bool native=false;for(unsigned k=0;k<sizeof(natives)/sizeof(natives[0]);k++) native|=!strcmp(natives[k],veneers[i].symbol->name);
        if(veneers[i].symbol->kind==NDIS_DATA) assert((veneers[i].address==0x502000 && veneers[i].bytes==12) ||
                                                      (veneers[i].address==0x502010 && veneers[i].bytes==4));
        else if(native) assert(veneers[i].bytes>=5 && veneers[i].bytes<=96 && (veneers[i].address-0x500000)%32==0);
        else assert(veneer_page[veneers[i].address-0x500000]==0x53);
        for(unsigned j=0;j<i;j++) assert(strcmp(veneers[i].symbol->name,veneers[j].symbol->name));
    }
    uint32_t args[6]={0};assert(call("KeQueryTimeIncrement",args,0)==10000 && call("KeGetCurrentIrql",args,0)==0);
    struct ndis_nt_string left={8,8,0x203800},right={8,8,0x203810};
    uint16_t lower[4]={'a',0,0xe9,0x3c3},upper[4]={'A',0,0xc9,0x3a3};
    memcpy(memory+0x3800,lower,8);memcpy(memory+0x3810,upper,8);
    memcpy(memory+0x3820,&left,8);memcpy(memory+0x3830,&right,8);
    args[0]=0x203820;args[1]=0x203830;args[2]=0;
    assert(call("RtlEqualUnicodeString",args,3)==0);
    args[2]=1;assert(call("RtlEqualUnicodeString",args,3)==1);
    args[2]=0x100;assert(call("RtlEqualUnicodeString",args,3)==0);
    args[0]=0xaabbcc02;assert(call("KfRaiseIrql",args,1)==0 && h.irql==2); /* KIRQL lives in CL */
    args[0]=5;assert(call("KfRaiseIrql",args,1)==2 && h.irql==5);
    args[0]=2;assert(call("KfLowerIrql",args,1)==0 && h.irql==2);
    args[0]=0;assert(call("KfLowerIrql",args,1)==0 && h.irql==0 && !r.irql_depth);
    args[0]=0x203000;assert(call("KeInitializeSpinLock",args,1)==0);
    assert(call("KfAcquireSpinLock",args,1)==0 && h.irql==2);args[1]=0;
    assert(call("KfReleaseSpinLock",args,2)==0 && h.irql==0);
    args[0]=0xffffffeb;args[1]=UINT32_MAX;args[2]=7;args[3]=0;
    assert(call("_alldiv",args,4)==(uint64_t)(int64_t)-3);
    assert(call("_allmul",args,4)==(uint64_t)(int64_t)-147);
    args[0]=0x203008;args[1]=0x203100;assert(call("InterlockedPushEntrySList",args,2)==0);
    assert(call("InterlockedPopEntrySList",args,1)==0x203100);
    assert(call("InterlockedPopEntrySList",args,1)==0);
    memcpy(memory+0x3100,"abc",4);args[0]=0x203200;args[1]=0x203100;args[2]=8;
    assert(call("strncpy",args,3)==0x203200 && !memcmp(memory+0x3200,"abc\0\0\0\0\0",8));
    args[0]=0x3000;assert(call("READ_PORT_USHORT",args,1)==0x1234);
    args[0]=0x400000;args[1]=123;assert(call("WRITE_REGISTER_ULONG",args,2)==0);
    args[0]=50;assert(call("KeStallExecutionProcessor",args,1)==0);
    uint32_t status[2]={0,19};memcpy(memory+0x3300,status,8);irp_completions=0;
    assert(ndis_nt_irp_register(&services,0x203400,0x203300,64,&services,irp_done));
    args[0]=0x203400;args[1]=0;assert(call("IofCompleteRequest",args,2)==0 && irp_completions==1);
    uint16_t path[]={'\\','x'};services.file[0].present=true;services.file[0].bytes=4;memcpy(services.file[0].name,path,4);
    memcpy(memory+0x3500,path,4);struct ndis_nt_string name={4,4,0x203500};memcpy(memory+0x3510,&name,8);
    uint32_t attributes[6]={24,0,0x203510,0,0,0};memcpy(memory+0x3520,attributes,24);
    args[0]=0x203540;args[1]=0x80000000;args[2]=0x203520;args[3]=0x203550;args[4]=1;args[5]=0;
    assert(call("ZwOpenFile",args,6)==0 && pe_u32(memory+0x3540)==1 && pe_u32(memory+0x3554)==1);
    args[0]=1;assert(call("ZwClose",args,1)==0 && call("ZwClose",args,1)==0xc0000008u);
    args[0]=0x203400;args[1]=0;assert(call("IofCompleteRequest",args,2)==NDIS_NT_INVALID && image.quarantined);
    /* Round 10 bounded CRT helpers and fastcall object references. */
    setup();services=(struct ndis_nt_services){.runtime=&r,.port=port,.mmio=mmio,.stall=stall};
    memcpy(memory+0x3100,"abcd\0x",6);memcpy(memory+0x3200,"abce\0y",6);
    args[0]=0x203100;args[1]=0x203200;args[2]=3;assert(call("strncmp",args,3)==0);
    args[2]=4;assert((int32_t)call("strncmp",args,3)<0);
    args[0]=0x203200;args[1]=0x203100;assert((int32_t)call("strncmp",args,3)>0);
    memcpy(memory+0x3200,"abcd\0y",6);args[2]=100;assert(call("strncmp",args,3)==0); /* stops at NUL */
    memory[0x3100]=0xe9;memory[0x3200]='a';args[0]=0x203100;args[1]=0x203200;
    assert((int32_t)call("strncmp",args,3)>0); /* unsigned bytes, as MSVC */
    uint16_t wide[4]={'a',0x20ac,'b',0};memcpy(memory+0x3300,wide,8);
    args[0]=0x203300;assert(call("wcslen",args,1)==3);
    uint16_t empty=0;memcpy(memory+0x3300,&empty,2);assert(call("wcslen",args,1)==0);
    puts("PASS NT strncmp/wcslen: unsigned bytes, NUL/count stops");
    setup();services=(struct ndis_nt_services){.runtime=&r};
    args[0]=0xbfffff00;args[1]=0x203200;args[2]=512;assert(call("strncmp",args,3)==NDIS_NT_INVALID && image.quarantined);
    setup();services=(struct ndis_nt_services){.runtime=&r};
    for(unsigned i=0x6100;i<sizeof(memory);i+=2) memory[i]=0x78; /* to the end of the mapping */
    args[0]=0x206100;assert(call("wcslen",args,1)==NDIS_NT_INVALID && image.quarantined); /* unterminated */
}
static struct ndis_nt_power_facts power_facts;
static bool fake_power(void *c,struct ndis_nt_power_facts *f) { (void)c;*f=power_facts;return true; }
static void power_tests(void)
{
    setup();services=(struct ndis_nt_services){.runtime=&r,.power=fake_power};
    power_facts=(struct ndis_nt_power_facts){.acpi=true,.standby=true,.soft_off=true,.lid=true,.ac=0,.batteries=2};
    power_facts.battery[0]=(__typeof__(power_facts.battery[0])){1,0,1,40000,20000,10000,11100,7200};
    power_facts.battery[1]=(__typeof__(power_facts.battery[1])){1,1,1,2000,1000,UINT32_MAX,10800,UINT32_MAX};
    uint8_t record[0x4c];uint32_t args[5]={4,0,0,0x203600,0x4c};
    assert(call("ZwPowerInformation",args,5)==0 && rd(0,0x203600,record,0x4c));
    assert(record[0]==1 && record[2]==1 && record[3]==1 && !record[6] && record[7]==1 && !record[11] && record[0x1e]==1);
    args[0]=5;args[4]=0x20;memset(memory+0x3600,0xcc,0x4c);
    assert(call("ZwPowerInformation",args,5)==0 && rd(0,0x203600,record,0x20) && memory[0x3620]==0xcc); /* exact record size */
    assert(record[0]==0 && record[1]==1 && record[2]==0 && record[3]==1);
    assert(pe_u32(record+8)==40000+21600 && pe_u32(record+12)==20000+10800); /* mAh x mV / 1000 */
    assert(pe_u32(record+16)==0x80000000u && pe_u32(record+20)==UINT32_MAX); /* mixed units: rate/time unknown */
    power_facts=(struct ndis_nt_power_facts){.apm=true,.ac=1,.batteries=1};
    power_facts.battery[0]=(__typeof__(power_facts.battery[0])){1,2,2,100,57,UINT32_MAX,UINT32_MAX,UINT32_MAX};
    assert(call("ZwPowerInformation",args,5)==0 && rd(0,0x203600,record,0x20));
    assert(record[0]==1 && record[2]==1 && !record[3] && pe_u32(record+8)==100 && pe_u32(record+12)==57);
    args[0]=4;assert(call("ZwPowerInformation",args,5)==0xc0000023u); /* 0x20 < 0x4c */
    args[4]=0x4c;assert(call("ZwPowerInformation",args,5)==0 && rd(0,0x203600,record,0x4c) && record[11]==1 && !record[0]);
    args[1]=0x203700;assert(call("ZwPowerInformation",args,5)==NDIS_NT_INVALID);args[1]=0;
    /* Round 11: SYSTEM_POWER_POLICY (0 AC, 1 DC, 8 the source in use) from the
     * desktop's settings, or the CiukiOS defaults before it reported them. */
    uint8_t policy[0xe8];
    args[0]=8;args[4]=0xe7;assert(call("ZwPowerInformation",args,5)==0xc0000023u);
    args[4]=0xe8;memset(memory+0x3600,0xcc,0x100);
    assert(call("ZwPowerInformation",args,5)==0 && rd(0,0x203600,policy,0xe8) && memory[0x36e8]==0xcc);
    /* APM, mains, one bay, no Stand by: Portable/Laptop defaults on AC. */
    assert(pe_u32(policy)==1 && pe_u32(policy+4)==6 && pe_u32(policy+8)==3 && !pe_u32(policy+12)); /* ShutdownOff, QUERY|UI */
    assert(!pe_u32(policy+16) && !pe_u32(policy+28) && !pe_u32(policy+40)); /* no sleep button action, lid none */
    assert(!pe_u32(policy+48) && !pe_u32(policy+60) && !pe_u32(policy+68) && !pe_u32(policy+72) && !pe_u32(policy+80));
    assert(pe_u32(policy+92)==3 && pe_u32(policy+192)==900 && !pe_u32(policy+212));
    assert(policy[96]==1 && pe_u32(policy+100)==3 && pe_u32(policy+104)==6 && pe_u32(policy+108)==2 && pe_u32(policy+112)==3);
    assert(policy[120]==1 && pe_u32(policy+124)==10 && !pe_u32(policy+128) && !pe_u32(policy+132) && pe_u32(policy+136)==1);
    assert(!policy[144] && !policy[168] && policy[217]==100 && policy[218]==100 && policy[219]==100 && !pe_u32(policy+220));
    args[1]=0x203700;assert(call("ZwPowerInformation",args,5)==NDIS_NT_INVALID); /* level 8 takes no input */
    args[0]=0;assert(call("ZwPowerInformation",args,5)==0xc0000002u);args[1]=0; /* setting the policy */
    /* The desktop's settings on an ACPI laptop on battery with Stand by and hibernation. */
    power_facts.acpi=true;power_facts.apm=false;power_facts.standby=power_facts.hibernate=true;power_facts.ac=0;
    power_facts.settings_valid=true;
    power_facts.settings=(struct ciuki_power_policy2){.standby_seconds={1200,300},.monitor_seconds={900,120},.disk_timeout={1800,180},
        .power_button=CIUKI_POWER_ACTION_STANDBY,.lid=CIUKI_POWER_ACTION_HIBERNATE,
        .settings=CIUKI_POWER_SETTINGS_PASSWORD|CIUKI_POWER_SETTINGS_HIBERNATE,
        .low={1,10,CIUKI_POWER_ACTION_STANDBY,CIUKI_POWER_ALARM_MESSAGE},
        .critical={1,3,CIUKI_POWER_ACTION_HIBERNATE,CIUKI_POWER_ALARM_FORCE|CIUKI_POWER_ALARM_SOUND}};
    args[0]=8;assert(call("ZwPowerInformation",args,5)==0 && rd(0,0x203600,policy,0xe8));
    assert(pe_u32(policy+4)==2 && pe_u32(policy+8)==0x20000003u && pe_u32(policy+16)==2 && pe_u32(policy+28)==3);
    assert(pe_u32(policy+48)==2 && pe_u32(policy+60)==300 && pe_u32(policy+192)==120 && pe_u32(policy+212)==180); /* DC */
    assert(pe_u32(policy+68)==2 && pe_u32(policy+72)==5 && pe_u32(policy+76)==2 && pe_u32(policy+80)==1);
    assert(pe_u32(policy+104)==3 && pe_u32(policy+108)==6 && pe_u32(policy+112)==2 && pe_u32(policy+116)==2); /* critical */
    assert(pe_u32(policy+128)==2 && pe_u32(policy+132)==2 && pe_u32(policy+136)==1 && pe_u32(policy+140)==2); /* low */
    uint8_t dc[0xe8];memcpy(dc,policy,sizeof(dc));
    args[0]=1;assert(call("ZwPowerInformation",args,5)==0 && rd(0,0x203600,policy,0xe8) && !memcmp(policy,dc,0xe8));
    args[0]=0;assert(call("ZwPowerInformation",args,5)==0 && rd(0,0x203600,policy,0xe8));
    assert(pe_u32(policy+60)==1200 && pe_u32(policy+192)==900 && pe_u32(policy+212)==1800); /* AC */
    /* Hibernation disabled: hibernate actions shut down; the deepest state is S1. */
    power_facts.settings.settings=0;args[0]=8;
    assert(call("ZwPowerInformation",args,5)==0 && rd(0,0x203600,policy,0xe8));
    assert(pe_u32(policy+28)==6 && pe_u32(policy+72)==2 && !pe_u32(policy+80) && pe_u32(policy+8)==3 && pe_u32(policy+104)==6);
    power_facts=(struct ndis_nt_power_facts){.apm=true,.ac=1,.batteries=1};
    power_facts.battery[0]=(__typeof__(power_facts.battery[0])){1,2,2,100,57,UINT32_MAX,UINT32_MAX,UINT32_MAX};
    services.power=0;args[0]=5;args[4]=0x20;
    assert(call("ZwPowerInformation",args,5)==0 && rd(0,0x203600,record,0x20) && record[0]==1 && !record[1]);
    assert(h.state==NDIS_HOST_LIVE);
    h.irql=2;args[0]=4;args[4]=0x4c;assert(call("ZwPowerInformation",args,5)==NDIS_NT_INVALID && h.state==NDIS_HOST_QUARANTINED);
    puts("PASS NT ZwPowerInformation: capabilities/battery records from provider facts, unit conversion, unknown encodings, statuses; "
         "SYSTEM_POWER_POLICY levels 0/1/8 from the desktop settings or the CiukiOS defaults");
}
/* Round 11 view classes: firmware [0xe0000,0x100000), one 16 KiB memory BAR
 * at 0xfe000000; the pool is the runtime's own (the initial arena at PFN 128). */
static struct { uint32_t physical,bytes,va;unsigned kind;bool write,live; } firmware_views[8];
static unsigned view_refusals;static uint32_t refused_physical,refused_bytes;static bool refused_write;
static unsigned fake_classify(void *c,uint32_t physical,uint32_t bytes)
{
    (void)c;
    if(physical>=0xfe000000u && physical-0xfe000000u<0x4000 && bytes<=0x4000-(physical-0xfe000000u)) return NDIS_NT_VIEW_BAR;
    return physical>=0xe0000 && bytes<=0x100000-physical?NDIS_NT_VIEW_FIRMWARE:NDIS_NT_VIEW_NONE;
}
static int fake_install(void *c,unsigned kind,uint32_t physical,uint32_t bytes,uint32_t va,bool write,bool map)
{
    (void)c;
    if(!map) {
        for(unsigned i=0;i<8;i++) if(firmware_views[i].live && firmware_views[i].va==va && firmware_views[i].kind==kind &&
            firmware_views[i].physical==physical && firmware_views[i].bytes==bytes) { firmware_views[i].live=false;return 0; }
        return -1;
    }
    assert(kind!=NDIS_NT_VIEW_FIRMWARE || !write); /* firmware stays read-only */
    for(unsigned i=0;i<8;i++) if(!firmware_views[i].live) { firmware_views[i].physical=physical;firmware_views[i].bytes=bytes;
        firmware_views[i].va=va;firmware_views[i].kind=kind;firmware_views[i].write=write;firmware_views[i].live=true;return 0; }
    return -12;
}
static void fake_refused(void *c,uint32_t physical,uint32_t bytes,bool write)
{ (void)c;view_refusals++;refused_physical=physical;refused_bytes=bytes;refused_write=write; }
static uint32_t put_name(const char *);
static uint32_t put_attributes(uint32_t,uint32_t,uint32_t,uint32_t);
static void section_tests(void)
{
    setup();services=(struct ndis_nt_services){.runtime=&r,.classify=fake_classify,.install=fake_install,.refused=fake_refused};
    memset(firmware_views,0,sizeof(firmware_views));view_refusals=0;
    uint32_t out=ndis_nt_pool(&r,0,32,1),args[10];
    uint32_t exact=put_attributes(put_name("\\Device\\PhysicalMemory"),0x600,0,24);
    uint32_t folded=put_attributes(put_name("\\device\\physicalmemory"),0x640,0,24);
    args[0]=out;args[1]=4;args[2]=exact;assert(call("ZwOpenSection",args,3)==0);
    uint32_t section;assert(rd(0,out,&section,4) && section);
    args[2]=put_attributes(put_name("\\device\\physicalmemory"),0x600,0,24);assert(call("ZwOpenSection",args,3)==0xc0000034u);
    args[2]=put_attributes(put_name("\\Device\\Other"),0x640,0,24);assert(call("ZwOpenSection",args,3)==0xc0000034u);
    args[2]=folded;args[1]=0x20;assert(call("ZwOpenSection",args,3)==0xc0000022u); /* undefined access bit */
    args[1]=6;assert(call("ZwOpenSection",args,3)==0); /* SECTION_MAP_READ|SECTION_MAP_WRITE */
    uint32_t writable;assert(rd(0,out,&writable,4) && writable && writable!=section);
    args[1]=0x80000000u;assert(call("ZwOpenSection",args,3)==0); /* GENERIC_READ */
    uint32_t second;assert(rd(0,out,&second,4) && second && second!=writable);
    args[2]=put_attributes(put_name("\\Device\\PhysicalMemory"),0x600,4,24);args[1]=4;assert(call("ZwOpenSection",args,3)==0xc0000008u);
    args[2]=put_attributes(put_name("\\Device\\PhysicalMemory"),0x601,0,24);assert(call("ZwOpenSection",args,3)==NDIS_NT_INVALID);
    /* Yukon's own call: 0x1ffff bytes at 0xe0000, PAGE_READONLY, ViewShare. */
    uint32_t base=out+4,offset=out+8,size=out+16,zero=0,off[2]={0xe0000,0},bytes=0x1ffff,got[2];
    assert(wr(0,base,&zero,4) && wr(0,offset,off,8) && wr(0,size,&bytes,4));
    uint32_t map[10]={section,0xffffffffu,base,0,0x1ffff,offset,size,1,0,2};
    assert(call("ZwMapViewOfSection",map,10)==0);
    uint32_t view;assert(rd(0,base,&view,4) && view==NDIS_NT_VIEW_BASE && rd(0,size,&bytes,4) && bytes==0x20000);
    assert(firmware_views[0].live && firmware_views[0].physical==0xe0000 && firmware_views[0].bytes==0x20000 &&
           firmware_views[0].kind==NDIS_NT_VIEW_FIRMWARE && !firmware_views[0].write);
    off[0]=0xf5a10;bytes=0x2000;assert(wr(0,base,&zero,4) && wr(0,offset,off,8) && wr(0,size,&bytes,4));
    assert(call("ZwMapViewOfSection",map,10)==0 && rd(0,offset,got,8) && got[0]==0xf5000 && !got[1]);
    assert(rd(0,size,&bytes,4) && bytes==0x3000 && rd(0,base,&view,4) && view==NDIS_NT_VIEW_BASE+0x20000); /* first fit */
    /* Ordinary RAM outside the host stays outside: refused and recorded. */
    off[0]=0x100000;bytes=0x1000;assert(wr(0,base,&zero,4) && wr(0,offset,off,8) && wr(0,size,&bytes,4));
    assert(call("ZwMapViewOfSection",map,10)==0xc0000022u && view_refusals==1 && refused_physical==0x100000 &&
           refused_bytes==0x1000 && !refused_write);
    off[0]=0xe0000;assert(wr(0,offset,off,8));
    /* PAGE_READWRITE needs a writable section; firmware is never writable. */
    map[9]=4;assert(call("ZwMapViewOfSection",map,10)==0xc0000022u && view_refusals==1);
    map[0]=writable;assert(call("ZwMapViewOfSection",map,10)==0xc0000022u && view_refusals==2 && refused_write);
    map[0]=section;map[9]=8;assert(call("ZwMapViewOfSection",map,10)==0xc000004eu);
    map[9]=0x10;assert(call("ZwMapViewOfSection",map,10)==0xc0000045u);map[9]=2;
    uint32_t nonzero=0x30000000;assert(wr(0,base,&nonzero,4) && call("ZwMapViewOfSection",map,10)==0xc0000018u);
    assert(wr(0,base,&zero,4));bytes=0;assert(wr(0,size,&bytes,4) && call("ZwMapViewOfSection",map,10)==0xc000001fu);
    bytes=NDIS_NT_VIEW_SPACE+1;assert(wr(0,size,&bytes,4) && call("ZwMapViewOfSection",map,10)==0xc000009au);
    map[1]=0;bytes=0x1000;assert(wr(0,size,&bytes,4) && call("ZwMapViewOfSection",map,10)==0xc0000008u);map[1]=0xffffffffu;
    map[5]=0;assert(call("ZwMapViewOfSection",map,10)==0xc0000022u && h.state==NDIS_HOST_LIVE && view_refusals==3); /* NULL offset: page 0 */
    map[5]=offset;
    /* The driver's own pool (a common buffer in the arena), read-write. */
    uint32_t own=ndis_nt_pool(&r,0,8192,9),own_physical=0;
    assert(ndis_nt_pool_physical(&r,own,8192,&own_physical,NULL) && own_physical==128*4096+(own-0x200000));
    off[0]=own_physical+0x10;bytes=0x1000;map[0]=writable;map[9]=4;
    assert(wr(0,base,&zero,4) && wr(0,offset,off,8) && wr(0,size,&bytes,4) && call("ZwMapViewOfSection",map,10)==0);
    assert(rd(0,base,&view,4) && view==NDIS_NT_VIEW_BASE+0x23000 && rd(0,size,&bytes,4) && bytes==0x2000);
    assert(firmware_views[2].live && firmware_views[2].kind==NDIS_NT_VIEW_POOL && firmware_views[2].write && r.run[0].views==1);
    /* Its own device's memory BAR; a range leaving the BAR is refused. */
    off[0]=0xfe001000;bytes=0x2000;assert(wr(0,base,&zero,4) && wr(0,offset,off,8) && wr(0,size,&bytes,4));
    assert(call("ZwMapViewOfSection",map,10)==0 && firmware_views[3].kind==NDIS_NT_VIEW_BAR && firmware_views[3].write);
    off[0]=0xfe003000;assert(wr(0,base,&zero,4) && wr(0,offset,off,8) && wr(0,size,&bytes,4));
    assert(call("ZwMapViewOfSection",map,10)==0xc0000022u && view_refusals==4 && refused_physical==0xfe003000 && refused_bytes==0x2000);
    /* A pool range that leaves the arena is not "own" memory. */
    off[0]=128*4096+0xf000;assert(wr(0,offset,off,8) && call("ZwMapViewOfSection",map,10)==0xc0000022u && view_refusals==5);
    map[0]=section;map[9]=2;off[0]=0xe0000;assert(wr(0,offset,off,8));
    uint32_t unmap[2]={0xffffffffu,NDIS_NT_VIEW_BASE+0x23004};
    assert(call("ZwUnmapViewOfSection",unmap,2)==0 && !firmware_views[2].live && !r.run[0].views);
    unmap[1]=NDIS_NT_VIEW_BASE+0x123;assert(call("ZwUnmapViewOfSection",unmap,2)==0 && !firmware_views[0].live);
    assert(call("ZwUnmapViewOfSection",unmap,2)==0xc0000019u);
    unmap[0]=0;assert(call("ZwUnmapViewOfSection",unmap,2)==0xc0000008u);
    args[0]=section;assert(call("ZwClose",args,1)==0 && call("ZwMapViewOfSection",map,10)==0xc0000008u);
    assert(firmware_views[1].live && firmware_views[3].live); /* views outlive their section handle */
    assert(h.state==NDIS_HOST_LIVE);
    h.irql=1;assert(call("ZwUnmapViewOfSection",unmap,2)==NDIS_NT_INVALID && h.state==NDIS_HOST_QUARANTINED);
    puts("PASS NT \\Device\\PhysicalMemory: names, access rights, firmware read-only, own pool and own BAR read-write, "
         "first-fit view space, other RAM refused with a record, statuses, unmap");
}
static uint32_t put_name(const char *text)
{
    unsigned n=(unsigned)strlen(text);uint32_t at=ndis_nt_pool(&r,0,8+2*n+2,1);assert(at);
    struct ndis_nt_string str={(uint16_t)(2*n),(uint16_t)(2*n+2),at+8};
    assert(wr(0,at,&str,8));
    for(unsigned i=0;i<=n;i++) { uint16_t c=(uint8_t)text[i];assert(wr(0,at+8+2*i,&c,2)); }
    return at;
}
static uint32_t put_attributes(uint32_t name,uint32_t attributes,uint32_t root,uint32_t length)
{
    uint32_t at=ndis_nt_pool(&r,0,24,1);assert(at);
    uint32_t oa[6]={length,root,name,attributes,0,0};assert(wr(0,at,oa,24));return at;
}
static uint32_t create(const char *text,uint32_t attributes,bool make,bool multiple,uint32_t *object)
{
    uint32_t out=ndis_nt_pool(&r,0,4,1),sentinel=0x5a5a5a5a;assert(out && wr(0,out,&sentinel,4));
    uint32_t status=ndis_nt_callback_create(&r,out,put_attributes(text?put_name(text):0,attributes,0,24),make,multiple);
    assert(rd(0,out,object,4));
    if(status) assert(*object==sentinel);
    return status;
}
static void finish_inline(struct trap_frame *tf,int expected)
{
    struct ndis_host_event e;assert(ndis_host_take(&h,now/10,&e) && e.kind==NDIS_HOST_INLINE && h.depth==2);
    int i=call_index(e.token);assert(i>=0);
    assert(ndis_host_complete(&h,7,e.token,now/10) && h.depth==1);
    calls[i].done=true;assert(ndis_nt_wait_resume(&r,tf)==expected);
}
static int callback_index_live(uint32_t object)
{ for(unsigned i=0;i<NDIS_NT_CALLBACKS;i++) if(r.callback[i].live && r.callback[i].address==object) return 1;return 0; }
static void callback_object_tests(void)
{
    setup();uint32_t power,again,driver;
    /* Open the permanent system object; case folding only on request. */
    assert(create("\\Callback\\PowerState",0x40,false,false,&power)==0 && power);
    assert(create("\\CALLBACK\\POWERSTATE",0x40,false,false,&again)==0 && again==power);
    assert(create("\\CALLBACK\\POWERSTATE",0,false,false,&again)==0xc0000034u);
    assert(create("\\Callback\\SetSystemTime",0x40,false,false,&again)==0 && again!=power);
    assert(create("\\Callback\\Missing",0x40,false,false,&again)==0xc0000034u);
    assert(create(0,0x40,true,true,&again)==0xc0000001u); /* unnamed: STATUS_UNSUCCESSFUL */
    assert(create("Callback\\X",0x40,true,true,&again)==0xc000003bu);
    assert(create("\\Callback\\",0x40,true,true,&again)==0xc0000033u);
    assert(create("\\Callback\\\\X",0x40,true,true,&again)==0xc0000033u);
    assert(create("\\Callback",0x40,true,true,&again)==0xc0000024u);
    assert(create("\\Callback\\X",0x41,true,true,&again)==NDIS_NT_INVALID);
    uint32_t out=ndis_nt_pool(&r,0,4,1);
    assert(ndis_nt_callback_create(&r,out,put_attributes(put_name("\\Callback\\X"),0x40,0,20),true,true)==NDIS_NT_INVALID);
    assert(ndis_nt_callback_create(&r,out,put_attributes(put_name("\\Callback\\X"),0x40,4,24),true,true)==0xc0000008u);
    assert(h.state==NDIS_HOST_LIVE);
    /* Driver-defined object: created once, opened by name afterwards. */
    assert(create("\\Callback\\Yukon",0x40,true,false,&driver)==0 && driver!=power);
    assert(create("\\Callback\\yukon",0x40,false,false,&again)==0 && again==driver);
    unsigned c=0;while(r.callback[c].address!=driver) c++;
    assert(r.callback[c].references==2 && !r.callback[c].multiple && !r.callback[c].permanent);
    uint32_t single=ndis_nt_callback_register(&r,driver,0x100040,5);
    assert(single && !ndis_nt_callback_register(&r,driver,0x100044,6)); /* one registration only */
    uint32_t first=ndis_nt_callback_register(&r,power,0x100050,11),second=ndis_nt_callback_register(&r,power,0x100054,12);
    assert(first && second && first!=second);
    /* ExNotifyCallback: every routine, in registration order, at the caller's
     * IRQL, while the caller stays parked with its frame and deadline. */
    struct trap_frame tf={.cs=0x1b,.eip=0x100090,.eflags=0x202,.user_esp=0x20f000,.ebx=77};
    uint64_t outer=h.active[0].deadline;
    assert(ndis_nt_callback_notify(&r,power,7,8)==NDIS_NT_PENDING && r.wait[0].notify && h.inline_token[0]);
    int k=call_index(h.inline_token[0]);assert(k>=0 && calls[k].kind==NDIS_HOST_INLINE && calls[k].fn==0x100050);
    assert(calls[k].args[0]==11 && calls[k].args[1]==7 && calls[k].args[2]==8);
    assert(ndis_nt_wait_park(&r,&tf) && ndis_nt_wait_resume(&r,&tf)==-1);
    tf.ebx=0;finish_inline(&tf,-1);
    k=call_index(h.inline_token[0]);assert(k>=0 && calls[k].fn==0x100054 && calls[k].args[0]==12);
    finish_inline(&tf,1);
    assert(tf.ebx==77 && tf.eax==0 && tf.eip==0x100090 && !r.wait[0].active && !h.inline_token[0] && h.active[0].deadline==outer);
    /* A routine unregistered while a notification is pending is skipped. */
    assert(ndis_nt_callback_notify(&r,power,1,1)==NDIS_NT_PENDING && ndis_nt_wait_park(&r,&tf));
    assert(ndis_nt_callback_unregister(&r,second));
    finish_inline(&tf,1);
    assert(ndis_nt_callback_unregister(&r,first) && ndis_nt_callback_notify(&r,power,1,1)==0);
    /* References: registrations hold the object; the last dereference of a
     * temporary object deletes it, a permanent one stays. */
    uint32_t count=0;
    assert(ndis_nt_object_reference(&r,driver,true,&count) && count==4); /* create, open, registration */
    assert(ndis_nt_object_reference(&r,driver,false,&count) && count==3);
    assert(ndis_nt_callback_unregister(&r,single) && r.callback[c].references==2);
    assert(ndis_nt_object_reference(&r,driver,false,&count) && count==1);
    assert(ndis_nt_object_reference(&r,driver,false,&count) && count==0 && callback_index_live(driver)==0);
    assert(create("\\Callback\\Yukon",0x40,false,false,&again)==0xc0000034u);
    uint32_t kept;assert(create("\\Callback\\Kept",0x50,true,true,&kept)==0);
    assert(ndis_nt_object_reference(&r,kept,false,&count) && count==0 && callback_index_live(kept)==1);
    assert(create("\\Callback\\Kept",0x40,false,false,&again)==0 && again==kept);
    assert(ndis_nt_object_reference(&r,power,false,&count) && count==1 && callback_index_live(power)); /* two opens; permanent */
    assert(h.state==NDIS_HOST_LIVE);
    puts("PASS NT callback objects: system/driver names, statuses, single/multiple registration, ordered inline notification, references");
    /* Contained faults: foreign objects, double release, pool free of an
     * identity, non-executable routines, busy unregistration. */
    for(unsigned fault=0;fault<7;fault++) {
        setup();assert(create("\\Callback\\PowerState",0x40,false,false,&power)==0);
        uint32_t reg=ndis_nt_callback_register(&r,power,0x100050,1);assert(reg);
        if(fault==0) assert(!ndis_nt_object_reference(&r,power+16,false,&count));
        if(fault==1) { assert(ndis_nt_object_reference(&r,power,false,&count) && count==1);
                       assert(ndis_nt_object_reference(&r,power,false,&count) && count==0);
                       assert(!ndis_nt_object_reference(&r,power,false,&count)); }
        if(fault==2) assert(!ndis_nt_free(&r,power));
        if(fault==3) assert(!ndis_nt_callback_register(&r,power,0x300000,1));
        if(fault==4) assert(!ndis_nt_callback_unregister(&r,reg+1));
        if(fault==5) { assert(ndis_nt_callback_notify(&r,power,1,0)==NDIS_NT_PENDING);
                       assert(!ndis_nt_callback_unregister(&r,reg)); /* would wait on itself */ }
        if(fault==6) assert(ndis_nt_callback_notify(&r,0x5000,1,0)==NDIS_NT_INVALID);
        assert(h.state==NDIS_HOST_QUARANTINED && image.quarantined);
    }
    puts("PASS NT callback faults: seven contained misuse cases quarantine the host");
}
/* Round 11: the global \Callback namespace across two isolated hosts. The
 * second host's memory is modelled at 0x600000 (separate address spaces in
 * the kernel; one model space here). */
static struct ndis_nt_runtime r2;
static struct ndis_user_host h2;
static struct ntimage image2;
static uint8_t memory2[65536];
static struct { uint32_t token,fn,args[3];unsigned argc;enum ndis_host_kind kind;bool live,done; } calls2[16];
static unsigned notices2;
static int rd2(void *c,uint32_t address,void *out,uint32_t bytes)
{ (void)c;if(address<0x600000 || address-0x600000>sizeof(memory2) || bytes>sizeof(memory2)-(address-0x600000)) return 0;
  memcpy(out,memory2+(address-0x600000),bytes);return 1; }
static int wr2(void *c,uint32_t address,const void *in,uint32_t bytes)
{ (void)c;if(address<0x600000 || address-0x600000>sizeof(memory2) || bytes>sizeof(memory2)-(address-0x600000)) return 0;
  memcpy(memory2+(address-0x600000),in,bytes);return 1; }
static int queue2(void *c,uint32_t fn,unsigned argc,const uint32_t *args,uint32_t *token)
{ (void)c;assert(argc==4 && args);return ndis_host_enqueue(&h2,NDIS_HOST_DPC,fn,args[0],now/10,token); }
static bool cancel2(void *c,uint32_t token) { (void)c;return ndis_host_cancel_queued(&h2,7,token); }
static void wake2(void *c) { (void)c;notices2++; }
static int call2(void *c,enum ndis_host_kind kind,uint32_t fn,unsigned argc,const uint32_t *args,uint32_t *token)
{
    (void)c;unsigned i=0;while(i<16 && calls2[i].live) i++;assert(i<16 && argc<=3);
    if(!ndis_host_enqueue(&h2,kind,fn,0,now/10,token)) return 0;
    calls2[i].token=*token;calls2[i].fn=fn;calls2[i].argc=argc;calls2[i].kind=kind;calls2[i].live=true;calls2[i].done=false;
    memset(calls2[i].args,0,sizeof(calls2[i].args));if(argc) memcpy(calls2[i].args,args,argc*4);return 1;
}
static int call2_index(uint32_t token);
static int result2(void *c,uint32_t token,uint32_t *value)
{ (void)c;int i=call2_index(token);if(i<0 || !calls2[i].done) return 0;*value=0;calls2[i].live=false;return 1; }
static void retain2(void *c) { (void)c;ndis_nt_stop(&r2); }
static void setup_second(void)
{
    memset(memory2,0,sizeof(memory2));memset(calls2,0,sizeof(calls2));notices2=0;
    image2=image;
    h2=(struct ndis_user_host){.image=&image2,.generation=7,.state=NDIS_HOST_LIVE,.dirql=5,.virtual_if=true,
        .ops={.owned=owned,.mask=mask,.fence=fence,.detach=detach,.retain=retain2,.cancel=simple,.record=record,.notify=simple}};
    struct ndis_nt_ops ops={0,rd2,wr2,clock_now,clock_wall,queue2,cancel2,wait,wake2,call2,result2,time_of_day,0,0,0};
    assert(ndis_nt_init(&r2,&h2,&ops,0x600000,sizeof(memory2),&pin,0));h2.nt=&r2;
}
static uint32_t create_in(struct ndis_nt_runtime *rt,const char *text,uint32_t attributes,bool make,bool multiple,uint32_t *object)
{
    unsigned n=(unsigned)strlen(text);
    uint32_t at=ndis_nt_pool(rt,0,8+2*n+2+24+4,1);assert(at);
    struct ndis_nt_string str={(uint16_t)(2*n),(uint16_t)(2*n+2),at+8};
    int (*write)(void *,uint32_t,const void *,uint32_t)=rt==&r2?wr2:wr;
    int (*read)(void *,uint32_t,void *,uint32_t)=rt==&r2?rd2:rd;
    assert(write(0,at,&str,8));
    for(unsigned i=0;i<=n;i++) { uint16_t c=(uint8_t)text[i];assert(write(0,at+8+2*i,&c,2)); }
    uint32_t oa=at+8+2*n+2,out=oa+24,attr[6]={24,0,at,attributes,0,0},sentinel=0x5a5a5a5a;
    assert(write(0,oa,attr,24) && write(0,out,&sentinel,4));
    uint32_t status=ndis_nt_callback_create(rt,out,oa,make,multiple);
    assert(read(0,out,object,4));
    return status;
}
static int call2_index(uint32_t token)
{ for(unsigned i=0;i<16;i++) if(calls2[i].live && calls2[i].token==token) return (int)i;return -1; }
/* The second host runs its queued step and returns (void). */
static void run_second(enum ndis_host_kind kind,uint32_t fn,uint32_t context,uint32_t a1,uint32_t a2)
{
    struct ndis_host_event e;h2.depth=0;assert(ndis_host_take(&h2,now/10,&e) && e.kind==kind);
    int i=call2_index(e.token);assert(i>=0 && calls2[i].fn==fn && calls2[i].argc==3);
    assert(calls2[i].args[0]==context && calls2[i].args[1]==a1 && calls2[i].args[2]==a2);
    assert(ndis_host_complete(&h2,7,e.token,now/10));calls2[i].live=false;
    assert(ndis_nt_void_done(&r2,e.token));
}
/* A host's thread enters a PASSIVE callback (depth 1), as setup() does. */
static void enter(struct ndis_user_host *host)
{
    uint32_t token;struct ndis_host_event e;host->depth=0;
    assert(ndis_host_enqueue(host,NDIS_HOST_PASSIVE,0x100000,0,now/10,&token) && ndis_host_take(host,now/10,&e) && host->depth==1);
}
/* This host runs another host's queued step (PASSIVE or DPC) and returns. */
static void run_first(enum ndis_host_kind kind,uint32_t fn,uint32_t context,uint32_t a1,uint32_t a2)
{
    struct ndis_host_event e;h.depth=0;assert(ndis_host_take(&h,now/10,&e) && e.kind==kind);
    int i=call_index(e.token);assert(i>=0 && calls[i].fn==fn && calls[i].argc==3);
    assert(calls[i].args[0]==context && calls[i].args[1]==a1 && calls[i].args[2]==a2);
    assert(ndis_host_complete(&h,7,e.token,now/10));calls[i].live=false;
    assert(ndis_nt_void_done(&r,e.token));
}
/* hosts+1 of the shared record named, 0 when none (kernel diagnostics). */
static unsigned global_hosts(const char *name) { return (unsigned)(ndis_nt_namespace_hosts(name)+1); }
static void global_namespace_tests(void)
{
    setup();setup_second();enter(&h2);
    uint32_t a=0,b=0,again=0,count=0;
    /* Without joining, a driver name stays host-local. */
    assert(create_in(&r,"\\Callback\\Shared",0x40,true,true,&a)==0);
    assert(create_in(&r2,"\\Callback\\Shared",0x40,false,false,&b)==0xc0000034u);
    assert(ndis_nt_object_reference(&r,a,false,&count) && !count && !global_hosts("\\Callback\\Shared"));
    assert(ndis_nt_namespace_join(&r) && ndis_nt_namespace_join(&r2) && ndis_nt_namespace_join(&r));
    /* Created in one host, opened by name in the other (case folding on request). */
    assert(create_in(&r,"\\Callback\\Shared",0x40,true,true,&a)==0 && global_hosts("\\Callback\\Shared")==2);
    assert(create_in(&r2,"\\CALLBACK\\SHARED",0,false,false,&b)==0xc0000034u);
    assert(create_in(&r2,"\\CALLBACK\\SHARED",0x40,true,false,&b)==0 && b>=0x600000 && global_hosts("\\Callback\\Shared")==3);
    unsigned cb=0;while(r2.callback[cb].address!=b) cb++;
    assert(r2.callback[cb].global && r2.callback[cb].multiple); /* opening ignores AllowMultipleCallbacks */
    assert(create_in(&r2,"\\Callback\\Shared",0x40,false,false,&again)==0 && again==b); /* one proxy per host */
    /* Routines run in global registration order, each in its own host. */
    uint32_t rb=ndis_nt_callback_register(&r2,b,0x100040,21),ra=ndis_nt_callback_register(&r,a,0x100050,11);
    assert(rb && ra);
    struct trap_frame tf={.cs=0x1b,.eip=0x100090,.eflags=0x202,.user_esp=0x20f000,.ebx=77};
    assert(ndis_nt_callback_notify(&r,a,7,8)==NDIS_NT_PENDING && r.wait[0].remote && !h.inline_token[0]);
    assert(ndis_nt_wait_park(&r,&tf) && ndis_nt_wait_resume(&r,&tf)==-1);
    unsigned woken=notices;tf.ebx=0;
    run_second(NDIS_HOST_PASSIVE,0x100040,21,7,8);
    assert(notices>woken && !r.wait[0].remote && r.wait[0].remote_done);
    assert(ndis_nt_wait_resume(&r,&tf)==-1); /* now this host's own routine */
    int k=call_index(h.inline_token[0]);assert(k>=0 && calls[k].fn==0x100050 && calls[k].args[0]==11 && calls[k].args[1]==7);
    finish_inline(&tf,1);assert(tf.ebx==77 && tf.eip==0x100090 && !r.wait[0].active);
    /* The other host notifies: its own routine inline, then this host's as a step here. */
    struct trap_frame tf2={.cs=0x1b,.eip=0x100094,.eflags=0x202,.user_esp=0x60f000,.ebx=5};
    enter(&h2);
    assert(ndis_nt_callback_notify(&r2,b,1,2)==NDIS_NT_PENDING && !r2.wait[0].remote && h2.inline_token[0]);
    assert(ndis_nt_wait_park(&r2,&tf2));
    struct ndis_host_event e;assert(ndis_host_take(&h2,now/10,&e) && e.kind==NDIS_HOST_INLINE);
    int i2=call2_index(e.token);assert(i2>=0 && calls2[i2].fn==0x100040 && calls2[i2].args[1]==1);
    assert(ndis_host_complete(&h2,7,e.token,now/10));calls2[i2].done=true;
    tf2.ebx=0;assert(ndis_nt_wait_resume(&r2,&tf2)==-1 && r2.wait[0].remote);
    woken=notices2;run_first(NDIS_HOST_PASSIVE,0x100050,11,1,2);
    assert(notices2>woken && ndis_nt_wait_resume(&r2,&tf2)==1 && tf2.ebx==5 && !r2.wait[0].active);
    /* A DISPATCH_LEVEL notifier's step runs at DISPATCH_LEVEL in the other host. */
    enter(&h);uint8_t old;assert(ndis_nt_raise(&r,2,&old));
    assert(ndis_nt_callback_notify(&r,a,3,4)==NDIS_NT_PENDING && ndis_nt_wait_park(&r,&tf));
    run_second(NDIS_HOST_DPC,0x100040,21,3,4);
    assert(ndis_nt_wait_resume(&r,&tf)==-1);k=call_index(h.inline_token[0]);assert(k>=0 && calls[k].args[1]==3);
    finish_inline(&tf,1);assert(ndis_nt_lower(&r,old));
    /* A single-callback shared object takes one registration in all hosts. */
    uint32_t sa=0,sb=0;
    assert(create_in(&r,"\\Callback\\Single",0,true,false,&sa)==0 && create_in(&r2,"\\Callback\\Single",0,false,true,&sb)==0);
    uint32_t only=ndis_nt_callback_register(&r,sa,0x100060,1);
    assert(only && !ndis_nt_callback_register(&r2,sb,0x100064,2) && ndis_host_live(&h2));
    /* Lifetime: the record lives while any host references it. */
    assert(ndis_nt_callback_unregister(&r,ra) && ndis_nt_object_reference(&r,a,false,&count) && !count);
    assert(global_hosts("\\Callback\\Shared")==2);
    assert(create_in(&r,"\\Callback\\Shared",0x40,false,false,&a)==0 && global_hosts("\\Callback\\Shared")==3);
    assert(ndis_nt_callback_unregister(&r2,rb) && ndis_nt_object_reference(&r2,b,false,&count) && count==1);
    assert(ndis_nt_object_reference(&r2,b,false,&count) && !count && global_hosts("\\Callback\\Shared")==2);
    assert(ndis_nt_object_reference(&r,a,false,&count) && !count && !global_hosts("\\Callback\\Shared"));
    assert(create_in(&r,"\\Callback\\Shared",0x40,false,false,&a)==0xc0000034u);
    uint32_t pa=0,pb=0;
    assert(create_in(&r,"\\Callback\\KeptShared",0x50,true,true,&pa)==0 && create_in(&r2,"\\Callback\\KeptShared",0x40,false,false,&pb)==0);
    assert(ndis_nt_object_reference(&r,pa,false,&count) && ndis_nt_object_reference(&r2,pb,false,&count));
    assert(global_hosts("\\Callback\\KeptShared") && create_in(&r2,"\\Callback\\KeptShared",0x40,false,false,&pb)==0);
    /* A host that stops releases a notifier parked on its step; its routines leave the chain. */
    uint32_t c1=0,c2=0;
    assert(create_in(&r2,"\\Callback\\Chain",0,true,true,&c2)==0 && create_in(&r,"\\Callback\\Chain",0,false,false,&c1)==0);
    assert(ndis_nt_callback_register(&r2,c2,0x100070,31) && ndis_nt_callback_register(&r,c1,0x100074,41));
    assert(global_hosts("\\Callback\\Chain")==3);
    assert(ndis_nt_callback_notify(&r,c1,9,9)==NDIS_NT_PENDING && r.wait[0].remote && ndis_nt_wait_park(&r,&tf));
    woken=notices;ndis_host_stop(&h2,"test-stop",0,0,now/10);
    assert(!ndis_host_live(&h2) && !r2.member && notices>woken && !r.wait[0].remote && global_hosts("\\Callback\\Chain")==2);
    assert(ndis_nt_wait_resume(&r,&tf)==-1);k=call_index(h.inline_token[0]);assert(k>=0 && calls[k].fn==0x100074);
    finish_inline(&tf,1);assert(ndis_host_live(&h));
    ndis_nt_namespace_leave(&r);assert(!r.member && !global_hosts("\\Callback\\Chain") && global_hosts("\\Callback\\KeptShared"));
    puts("PASS NT global \\Callback namespace: names shared across hosts, global registration order, remote PASSIVE/DISPATCH "
         "steps, single-callback across hosts, record lifetime, permanent records, a stopped host leaves the chain");
}
static void deferred_tests(void)
{
    /* \\Callback\\PowerState from the kernel: PASSIVE calls, registration
     * order, idle only after every routine returned. */
    setup();uint32_t power;assert(create("\\Callback\\PowerState",0x40,false,false,&power)==0);
    assert(ndis_nt_callback_system(&r,NDIS_NT_CALLBACK_SET_SYSTEM_TIME,0,0)==0);
    uint32_t a=ndis_nt_callback_register(&r,power,0x100050,21),b=ndis_nt_callback_register(&r,power,0x100054,22);
    assert(a && b && ndis_host_complete(&h,7,h.active[0].token,now/10) && !h.depth);
    assert(ndis_nt_callback_system(&r,NDIS_NT_CALLBACK_POWER_STATE,NDIS_NT_PO_CB_SYSTEM_STATE_LOCK,0)==2);
    assert(!ndis_nt_callback_idle(&r) && h.count==2);
    struct ndis_host_event e;
    for(unsigned n=0;n<2;n++) {
        assert(ndis_host_take(&h,now/10,&e) && e.kind==NDIS_HOST_PASSIVE && !h.irql);
        int k=call_index(e.token);assert(k>=0 && calls[k].args[0]==21+n && calls[k].args[1]==3 && calls[k].args[2]==0);
        assert(ndis_host_complete(&h,7,e.token,now/10) && ndis_nt_void_done(&r,e.token));calls[k].live=false;
        assert(ndis_nt_callback_idle(&r)==(n==1));
    }
    assert(!ndis_nt_void_done(&r,e.token));
    /* Unregistering a queued notification cancels it from the host queue. */
    assert(ndis_nt_callback_system(&r,NDIS_NT_CALLBACK_POWER_STATE,NDIS_NT_PO_CB_AC_STATUS,1)==2 && h.count==2);
    assert(ndis_nt_callback_unregister(&r,a) && h.count==1 && !ndis_nt_callback_idle(&r));
    assert(ndis_nt_callback_unregister(&r,b) && h.count==0 && ndis_nt_callback_idle(&r));
    /* Round 11: \\Callback\\SetSystemTime, produced when the system clock
     * steps (ndis/native.c time_changed): one PASSIVE call per registration
     * with both arguments 0. */
    uint32_t clock;assert(create("\\Callback\\SetSystemTime",0x40,false,false,&clock)==0);
    uint32_t timed=ndis_nt_callback_register(&r,clock,0x100058,23);
    assert(timed && !h.depth && !h.count); /* the setup call already returned above */
    assert(ndis_nt_callback_system(&r,NDIS_NT_CALLBACK_SET_SYSTEM_TIME,0,0)==1 && ndis_host_take(&h,now/10,&e) && e.kind==NDIS_HOST_PASSIVE);
    { int q=call_index(e.token);assert(q>=0 && calls[q].fn==0x100058 && calls[q].args[0]==23 && !calls[q].args[1] && !calls[q].args[2]);
      assert(ndis_host_complete(&h,7,e.token,now/10) && ndis_nt_void_done(&r,e.token));calls[q].live=false; }
    assert(ndis_nt_callback_idle(&r) && ndis_nt_callback_unregister(&r,timed));
    /* NdisScheduleWorkItem: Routine(WorkItem, Context) at PASSIVE; a full
     * host queue keeps it pending in order, never drops it. */
    uint32_t item=ndis_nt_pool(&r,0,40,1),header[2]={0x55,0x100060};assert(wr(0,item,header,8));
    uint32_t filler;for(unsigned i=0;i<NDIS_HOST_QUEUE;i++) assert(ndis_host_enqueue(&h,NDIS_HOST_DPC,0x100010,0,now/10,&filler));
    assert(ndis_nt_work_schedule(&r,item) && r.deferred[0].state==NDIS_NT_DEFERRED_PENDING);
    for(unsigned i=0;i<NDIS_HOST_QUEUE;i++) { assert(ndis_host_take(&h,now/10,&e));assert(ndis_host_complete(&h,7,e.token,now/10)); }
    ndis_nt_poll(&r);assert(r.deferred[0].state==NDIS_NT_DEFERRED_QUEUED && h.count==1);
    assert(ndis_host_take(&h,now/10,&e) && e.kind==NDIS_HOST_PASSIVE && r.deferred[0].state==NDIS_NT_DEFERRED_RUNNING);
    int k=call_index(e.token);assert(k>=0 && calls[k].fn==0x100060 && calls[k].args[0]==item && calls[k].args[1]==0x55);
    assert(ndis_nt_work_schedule(&r,item)); /* its own routine may queue it again */
    assert(ndis_host_complete(&h,7,e.token,now/10) && ndis_nt_void_done(&r,e.token));
    assert(ndis_host_take(&h,now/10,&e) && ndis_host_complete(&h,7,e.token,now/10) && ndis_nt_void_done(&r,e.token));
    for(unsigned i=0;i<NDIS_NT_DEFERRED;i++) assert(!r.deferred[i].state);
    /* A parked PASSIVE wait admits PASSIVE work, an APC-level one does not. */
    for(unsigned level=0;level<2;level++) {
        setup();uint32_t object=0x20f800;assert(ndis_nt_event_init(&r,object,true,0,1));
        h.irql=(uint8_t)level;
        struct trap_frame tf={.cs=0x1b,.eip=0x100090,.eflags=0x202,.user_esp=0x20f000};
        assert(ndis_nt_wait_begin(&r,&object,1,false,0,true)==NDIS_NT_PENDING && ndis_nt_wait_park(&r,&tf));
        uint32_t work=ndis_nt_pool(&r,0,40,1);assert(wr(0,work,header,8) && ndis_nt_work_schedule(&r,work));
        assert(ndis_host_take(&h,now/10,&e)==!level);
        if(!level) assert(e.kind==NDIS_HOST_PASSIVE && h.depth==2 && !h.irql);
    }
    puts("PASS NT deferred calls: PowerState system notifications, idle/cancel, work items, full-queue order, PASSIVE under PASSIVE waits");
    for(unsigned fault=0;fault<5;fault++) {
        setup();item=ndis_nt_pool(&r,0,40,1);assert(wr(0,item,header,8));
        if(fault==0) { assert(ndis_nt_work_schedule(&r,item));assert(!ndis_nt_work_schedule(&r,item)); }
        if(fault==1) { uint32_t bad[2]={1,0x300000};assert(wr(0,item,bad,8) && !ndis_nt_work_schedule(&r,item)); }
        if(fault==2) { assert(create("\\Callback\\PowerState",0x40,false,false,&power)==0);
                       uint32_t reg=ndis_nt_callback_register(&r,power,0x100050,1);
                       assert(ndis_host_complete(&h,7,h.active[0].token,now/10));
                       assert(ndis_nt_callback_system(&r,NDIS_NT_CALLBACK_POWER_STATE,3,0)==1 && ndis_host_take(&h,now/10,&e));
                       assert(!ndis_nt_callback_unregister(&r,reg)); }
        if(fault==3) { assert(create("\\Callback\\PowerState",0x40,false,false,&power)==0);
                       for(unsigned i=0;i<NDIS_NT_REGISTRATIONS;i++) assert(ndis_nt_callback_register(&r,power,0x100050,i));
                       assert(ndis_nt_callback_system(&r,NDIS_NT_CALLBACK_POWER_STATE,1,0)==16);
                       assert(ndis_nt_callback_system(&r,NDIS_NT_CALLBACK_POWER_STATE,1,1)==16);
                       assert(ndis_nt_callback_system(&r,NDIS_NT_CALLBACK_POWER_STATE,1,0)==-1); /* bounded backlog */ }
        if(fault==4) { h.irql=3;assert(!ndis_nt_work_schedule(&r,item)); }
        assert(h.state==NDIS_HOST_QUARANTINED);
    }
    puts("PASS NT deferred faults: requeued/non-executable items, busy unregistration, bounded backlog, IRQL");
}
static void continuation_wait_tests(void)
{
    setup();uint32_t object[2]={0x200100,0x200120};int32_t previous;
    assert(ndis_nt_event_init(&r,object[0],false,0,1));
    assert(ndis_nt_event_init(&r,object[1],false,0,3));
    struct trap_frame tf={.cs=0x1b,.eip=0x100090,.eflags=0x202,.user_esp=0x20f000,.ebx=42};
    uint64_t outer=h.active[0].deadline;
    assert(ndis_nt_wait_begin(&r,object,2,true,0,false)==NDIS_NT_PENDING);
    assert(ndis_nt_wait_park(&r,&tf) && ndis_nt_wait_resume(&r,&tf)==-1);
    uint32_t token;struct ndis_host_event event;
    assert(ndis_host_enqueue(&h,NDIS_HOST_ISR,0x100010,0,now/10,&token));
    assert(ndis_host_take(&h,now/10,&event) && h.irql==5);
    assert(ndis_host_complete(&h,7,token,now/10) && h.irql==0);
    assert(ndis_host_enqueue(&h,NDIS_HOST_DPC,0x100020,0,now/10,&token));
    assert(ndis_host_take(&h,now/10,&event) && h.irql==2);
    assert(ndis_nt_event_set(&r,object[0],1,&previous));
    assert(ndis_nt_event_set(&r,object[1],2,&previous));
    assert(ndis_host_complete(&h,7,token,now/10));
    assert(ndis_nt_wait_resume(&r,&tf)==1 && tf.eax==0 && tf.ebx==42 && tf.eip==0x100090);
    assert(h.active[0].deadline==outer && r.event[0].count==0 && r.event[1].count==1);
    assert(ndis_nt_wait_begin(&r,object,2,false,0,false)==1); /* WaitAny index */
    int64_t timeout=-100;
    assert(ndis_nt_wait_begin(&r,object,1,false,&timeout,true)==NDIS_NT_PENDING);
    assert(ndis_nt_wait_park(&r,&tf));now+=99;ndis_nt_poll(&r);
    assert(ndis_nt_wait_resume(&r,&tf)==-1);now++;ndis_nt_poll(&r);
    assert(ndis_nt_wait_resume(&r,&tf)==1 && tf.eax==0);
    timeout=0;assert(ndis_nt_wait_begin(&r,object,1,false,&timeout,false)==NDIS_NT_TIMEOUT);
    assert(ndis_nt_event_init(&r,object[0],true,0,1));
    assert(ndis_nt_wait_begin(&r,object,1,false,0,true)==NDIS_NT_PENDING && r.wait[0].due==UINT64_MAX);
    assert(ndis_nt_wait_park(&r,&tf) && ndis_nt_event_set(&r,object[0],1,&previous));
    assert(ndis_nt_wait_resume(&r,&tf)==1 && tf.eax==1 && r.event[0].count==1);
    assert(ndis_nt_delay_begin(&r,50)==NDIS_NT_PENDING && ndis_nt_wait_park(&r,&tf));
    now+=50;assert(ndis_nt_wait_resume(&r,&tf)==1 && tf.eax==0);
    setup();assert(ndis_nt_event_init(&r,object[0],true,0,1));
    assert(ndis_nt_wait_begin(&r,object,1,false,0,true)==NDIS_NT_PENDING);
    assert(ndis_nt_wait_park(&r,&tf));ndis_host_watchdog(&h,h.active[0].deadline);
    assert(image.quarantined && !r.wait[0].active); /* indefinite wait never extends callback budget */
}
/* Windows' expansion nonpaged pool: grow/shrink/store models with a page
 * quota (the F6 promise in the kernel), runs at scattered physical bases. */
static uint32_t model_budget,model_committed,grows,shrinks,next_physical;
static bool shrink_fails;
static unsigned store_live;
static int model_grow(void *c,uint32_t va,uint32_t pages,uint32_t *physical,struct mm_pin *p)
{
    (void)c;if(pages>model_budget-model_committed) return -12;
    assert(!(va&4095) && va>=WINDOW_BASE && va-WINDOW_BASE<=WINDOW_BYTES-pages*4096);
    for(uint32_t i=0;i<pages;i++) {
        unsigned page=(va-WINDOW_BASE)/4096+i;assert(!expansion_mapped[page]);
        expansion_mapped[page]=true;memset(expansion+page*4096,0,4096);
    }
    *physical=next_physical;next_physical+=pages*4096+8192; /* runs are not adjacent */
    *p=(struct mm_pin){.generation=7,.first_pfn=*physical/4096,.pages=pages,.ticket=1000+grows};
    model_committed+=pages;grows++;return 0;
}
static int model_shrink(void *c,uint32_t va,uint32_t pages,uint32_t physical,struct mm_pin *p)
{
    (void)c;if(shrink_fails) return -16;
    assert(p->first_pfn==physical/4096 && p->pages==pages);
    for(uint32_t i=0;i<pages;i++) { unsigned page=(va-WINDOW_BASE)/4096+i;assert(expansion_mapped[page]);expansion_mapped[page]=false; }
    model_committed-=pages;shrinks++;return 0;
}
static void *model_store(void *c,void *old,uint32_t old_bytes,uint32_t bytes)
{
    (void)c;(void)old_bytes;
    if(!bytes) { assert(old && store_live);free(old);store_live--;return NULL; }
    void *p=calloc(1,bytes);if(p) store_live++;return p;
}
static void growth_setup(uint32_t budget)
{
    setup();memset(expansion_mapped,0,sizeof(expansion_mapped));
    model_budget=budget;model_committed=grows=shrinks=0;next_physical=0x1000000;shrink_fails=false;
    r.ops.grow=model_grow;r.ops.shrink=model_shrink;r.ops.store=model_store;
    assert(!ndis_nt_pool_window(&r,0x20f000,8192));        /* overlaps the initial arena */
    assert(!ndis_nt_pool_window(&r,WINDOW_BASE+8,4096));    /* unaligned */
    assert(!ndis_nt_pool_window(&r,WINDOW_BASE,NDIS_NT_POOL_WINDOW_LIMIT+4096));
    assert(ndis_nt_pool_window(&r,WINDOW_BASE,WINDOW_BYTES));
    assert(!ndis_nt_pool_window(&r,WINDOW_BASE,WINDOW_BYTES)); /* configured once */
}
static void pool_growth_tests(void)
{
    /* Without the grow/shrink ops the initial arena is the whole pool. */
    setup();assert(!ndis_nt_pool_window(&r,WINDOW_BASE,WINDOW_BYTES) && !ndis_nt_pool(&r,0,65537,1) && ndis_host_live(&h));
    growth_setup(256);
    /* Marvell yk51x86.sys adapter context: one 0x240C0+4-byte block (RVA 0x84b7). */
    uint32_t context=ndis_nt_pool(&r,0,147652,0x65476b53),physical=0;const struct mm_pin *pin=NULL;
    assert(context>=WINDOW_BASE && !(context&4095) && grows==1 && model_committed==37 && r.committed==37*4096);
    assert(ndis_nt_pool_physical(&r,context+5000,100,&physical,&pin) && physical==pin->first_pfn*4096+5000 && pin->pages==37);
    assert(wr(0,context+147651,"x",1) && !wr(0,context+37*4096,"x",1));
    assert(ndis_nt_allocation_at(&r,context)->bytes==147656 && !ndis_nt_allocation_at(&r,context+8));
    assert(ndis_nt_allocation_containing(&r,context+100,147556) && !ndis_nt_allocation_containing(&r,context+100,147557));
    /* The initial 64 KiB first, then a new expansion page for small requests. */
    uint32_t page[16];
    for(unsigned i=0;i<16;i++) { page[i]=ndis_nt_pool(&r,0,4096,1);assert(page[i]==0x200000+i*4096); }
    uint32_t small=ndis_nt_pool(&r,0,20,2),small2=ndis_nt_pool(&r,0,20,2);
    assert(small>=WINDOW_BASE && grows==2 && small2==small+24); /* 8-byte granules, same page */
    /* Records outgrow the initial table through ops.store; each small
     * request stays inside one page (ExAllocatePoolWithTag). */
    static uint32_t many[600];
    for(unsigned i=0;i<600;i++) { many[i]=ndis_nt_pool(&r,0,200,3);assert(many[i] && (many[i]&4095)+200<=4096); }
    assert(r.allocation_capacity>NDIS_NT_ALLOCS && r.run_capacity>NDIS_NT_RUNS && store_live==2 && r.allocation_count==1+16+2+600);
    for(unsigned i=0;i+1<r.allocation_count;i++)
        assert(r.allocation[i].live && r.allocation[i].address+r.allocation[i].bytes<=r.allocation[i+1].address);
    /* MDL PFNs and DMA addresses come from the buffer's own run. */
    uint32_t buffer=ndis_nt_pool(&r,0,6000,4);
    assert(buffer && !(buffer&4095) && ndis_nt_pool_physical(&r,buffer,6000,&physical,&pin));
    uint32_t mdl=ndis_nt_mdl(&r,buffer+100,5000),pfn[2];
    assert(mdl && rd(0,mdl+28,pfn,8) && pfn[0]==physical/4096 && pfn[1]==physical/4096+1);
    assert(ndis_nt_dma_reserve(&r,4,8192));struct ndis_nt_segment segments[8];unsigned count=8;
    assert(ndis_nt_dma_start(&r,0,mdl,MM_PIN_TO_DEVICE,UINT32_MAX,1,0,8192,segments,&count) && count==1);
    assert(segments[0].physical==physical+100 && segments[0].bytes==5000);
    assert(ndis_nt_dma_complete(&r,0,7,r.dma[0].pin.ticket) && ndis_nt_dma_release(&r) && ndis_nt_free_mdl(&r,mdl));
    /* An MDL never spans two allocations or leaves the pool. */
    assert(!ndis_nt_mdl(&r,buffer+4000,4000) && !ndis_nt_mdl(&r,0x380000,16));
    /* The quota is the limit: an exhausted grow is an ordinary NULL. */
    uint32_t quota=model_budget;model_budget=model_committed;
    assert(!ndis_nt_pool(&r,0,8192,5) && ndis_host_live(&h));
    model_budget=quota;
    /* Freeing returns expansion runs to the system. */
    unsigned before=shrinks;
    assert(ndis_nt_free(&r,context) && shrinks==before+1 && !expansion_mapped[(context-WINDOW_BASE)/4096]);
    assert(ndis_nt_free(&r,buffer) && shrinks==before+2);
    for(unsigned i=0;i<600;i++) assert(ndis_nt_free(&r,many[i]));
    assert(ndis_nt_free(&r,small) && ndis_nt_free(&r,small2));
    assert(model_committed==0 && r.committed==0 && r.peak>=39*4096);
    /* A view of a run's pages keeps the run until the view goes. */
    uint32_t viewed=ndis_nt_pool(&r,0,8192,6);
    assert(viewed>=WINDOW_BASE && ndis_nt_pool_physical(&r,viewed,8192,&physical,NULL));
    int run=ndis_nt_pool_run_of(&r,physical,8192);
    assert(run>0 && ndis_nt_pool_run_of(&r,physical+4096,8192)<0 && ndis_nt_pool_view(&r,(unsigned)run,true));
    assert(ndis_nt_free(&r,viewed) && model_committed==2 && expansion_mapped[(viewed-WINDOW_BASE)/4096]);
    assert(ndis_nt_pool_view(&r,(unsigned)run,false) && model_committed==0 && !ndis_nt_pool_view(&r,(unsigned)run,false));
    for(unsigned i=0;i<16;i++) assert(ndis_nt_free(&r,page[i]));
    /* Double free and foreign addresses stay contained faults. */
    assert(ndis_nt_pool_release(&r) && store_live==0 && r.allocation_capacity==NDIS_NT_ALLOCS);
    uint32_t once=ndis_nt_pool(&r,0,16,1);assert(ndis_nt_free(&r,once) && !ndis_nt_free(&r,once) && image.quarantined);
    /* An uncertain shrink keeps the run retained and never reused. */
    growth_setup(64);
    uint32_t a=ndis_nt_pool(&r,0,65536,1);assert(a==0x200000);
    uint32_t kept=ndis_nt_pool(&r,0,12288,7);assert(kept>=WINDOW_BASE);
    shrink_fails=true;assert(ndis_nt_free(&r,kept) && model_committed==3);
    uint32_t next=ndis_nt_pool(&r,0,12288,7);assert(next && next!=kept && model_committed==6);
    assert(ndis_nt_free(&r,next));                       /* retained too while shrink fails */
    assert(!ndis_nt_pool_release(&r) && model_committed==6);
    shrink_fails=false;
    for(unsigned u=1;u<r.run_count;u++) r.run[u].retained=false; /* the boot owner reclaims them */
    assert(ndis_nt_free(&r,a) && ndis_nt_pool_release(&r) && model_committed==0 && store_live==0);
    puts("PASS NT expansion pool: Yukon 147,652-byte context, initial arena then expansion pages, records grown, "
         "run-local MDL/DMA physical, quota NULL, runs returned, views keep runs, retained uncertain runs");
}
/* ---- fx-ndis round 19 services -------------------------------------- */
static uint32_t put_bytes(const void *data,uint32_t bytes)
{ uint32_t at=ndis_nt_pool(&r,0,bytes,0x31397231);assert(at && wr(0,at,data,bytes));return at; }
static uint32_t put_text(const char *text) { return put_bytes(text,(uint32_t)strlen(text)+1); }
static uint32_t put_wide(const char *text)
{
    uint16_t w[128];unsigned n=0;
    for(;text[n];n++) w[n]=(uint8_t)text[n];
    w[n]=0;return put_bytes(w,(n+1)*2);
}
static char debug_text[NDIS_NT_DEBUG_TEXT];static unsigned debug_count;
static void debug_sink(void *c,const char *text) { (void)c;snprintf(debug_text,sizeof(debug_text),"%s",text);debug_count++; }
static uint32_t port_words[8];static unsigned port_reads,port_writes;
static uint32_t buffer_port(void *ctx,uint32_t address,unsigned width,bool write,uint32_t value,bool *ok)
{
    (void)ctx;*ok=address==0x3000 && width==2;
    if(!*ok) return 0;
    if(write) { port_words[port_writes++%8]=value;return 0; }
    return 0x1100+port_reads++;
}
static uint64_t printf_call(const char *name,const uint32_t *args,unsigned count,char *out,unsigned capacity,uint32_t buffer)
{
    memset(memory+(buffer-0x200000),'#',capacity);
    uint64_t result=call(name,args,count);
    memcpy(out,memory+(buffer-0x200000),capacity);return result;
}
static void round19_tests(void)
{
    setup();debug_count=0;port_reads=port_writes=0;
    services=(struct ndis_nt_services){.runtime=&r,.port=buffer_port,.mmio=mmio,.stall=stall,.classify=fake_classify,
        .install=fake_install,.refused=fake_refused,.veneer_base=0x500000,.tick_address=0,.debug=debug_sink};
    memset(firmware_views,0,sizeof(firmware_views));view_refusals=0;
    uint32_t args[12];
    /* 64-bit helpers: _allrem takes the dividend's sign; unsigned forms. */
    args[0]=(uint32_t)-23;args[1]=UINT32_MAX;args[2]=5;args[3]=0;assert((int64_t)call("_allrem",args,4)==-3);
    args[0]=23;args[1]=0;args[2]=(uint32_t)-5;args[3]=UINT32_MAX;assert(call("_allrem",args,4)==3);
    args[0]=0;args[1]=0x80000000u;args[2]=UINT32_MAX;args[3]=UINT32_MAX;assert(call("_allrem",args,4)==0); /* INT64_MIN % -1 */
    args[0]=0x89abcdefu;args[1]=0x01234567u;args[2]=1000000007u;args[3]=0;
    assert(call("_aulldiv",args,4)==0x0123456789abcdefull/1000000007ull);
    assert(call("_aullrem",args,4)==0x0123456789abcdefull%1000000007ull);
    args[0]=UINT32_MAX;args[1]=UINT32_MAX;args[2]=0;args[3]=1;assert(call("_aulldiv",args,4)==UINT32_MAX && call("_aullrem",args,4)==UINT32_MAX);
    /* Pool: tags, cache alignment, zero bytes, ExFreePool. */
    args[0]=4;args[1]=40;args[2]=0x6b6f6f4c;uint32_t aligned=(uint32_t)call("ExAllocatePoolWithTag",args,3);
    assert(aligned && !(aligned&63) && ndis_nt_allocation_at(&r,aligned)->tag==0x6b6f6f4c);
    args[0]=0;args[1]=0;uint32_t tiny=(uint32_t)call("ExAllocatePoolWithTag",args,3);assert(tiny && ndis_nt_allocation_at(&r,tiny));
    args[0]=tiny;assert(call("ExFreePool",args,1)==0 && !ndis_nt_allocation_at(&r,tiny));
    args[0]=aligned;assert(call("ExFreePool",args,1)==0);
    /* Lookaside list: the x86 NPAGED_LOOKASIDE_LIST header, defaults to the
     * pool veneers; the delete step pops one entry with Free in EDX. */
    uint32_t list=ndis_nt_pool(&r,0,80,9);memset(memory+(list-0x200000),0xa5,80);
    args[0]=list;args[1]=0;args[2]=0;args[3]=0;args[4]=96;args[5]=0x6c6e7452;args[6]=32;
    assert(call("ExInitializeNPagedLookasideList",args,7)==0);
    uint8_t l[80];assert(rd(0,list,l,80));
    assert(!pe_u32(l) && !pe_u32(l+4) && pe_u16(l+8)==4 && pe_u16(l+10)==256 && !pe_u32(l+12) && !pe_u32(l+16) && !pe_u32(l+20) && !pe_u32(l+24));
    assert(pe_u32(l+28)==0 && pe_u32(l+32)==0x6c6e7452 && pe_u32(l+36)==96);
    uint32_t allocate=0,free_routine=0;
    for(unsigned i=0;i<veneer_count;i++) {
        if(!strcmp(veneers[i].symbol->name,"ExAllocatePoolWithTag")) allocate=veneers[i].address;
        if(!strcmp(veneers[i].symbol->name,"ExFreePool")) free_routine=veneers[i].address;
    }
    assert(pe_u32(l+40)==allocate && pe_u32(l+44)==free_routine && pe_u32(l+48)==list+48 && pe_u32(l+52)==list+48);
    assert(pe_u32(l+64)==0xa5a5a5a5u && pe_u32(l+72)==0xa5a5a5a5u); /* Future and the obsolete lock untouched */
    uint32_t e1=ndis_nt_pool(&r,0,96,1),e2=ndis_nt_pool(&r,0,96,1);
    args[0]=list;args[1]=e1;assert(call("ExInterlockedPushEntrySList",args,2)==0);
    args[1]=e2;assert(call("ExInterlockedPushEntrySList",args,2)==e1);
    args[0]=list;uint64_t step=call("ExDeleteNPagedLookasideList",args,1);
    assert((uint32_t)step==e2 && (uint32_t)(step>>32)==free_routine);
    step=call("ExDeleteNPagedLookasideList",args,1);assert((uint32_t)step==e1);
    assert(call("ExDeleteNPagedLookasideList",args,1)==0);
    args[0]=list;args[1]=0x401111;args[2]=0x402222;args[3]=0x10;assert(call("ExInitializeNPagedLookasideList",args,7)==0);
    assert(rd(0,list,l,80) && pe_u32(l+40)==0x401111 && pe_u32(l+44)==0x402222 && pe_u32(l+28)==0x10);
    /* ExInterlocked SList at an address only 4-aligned (the Ex forms take any). */
    uint32_t head=ndis_nt_pool(&r,0,16,2)+4;uint8_t zero8[8]={0};assert(wr(0,head,zero8,8));
    args[0]=head;args[1]=e1;assert(call("ExInterlockedPushEntrySList",args,2)==0);
    args[1]=0;assert(call("ExInterlockedPopEntrySList",args,2)==e1 && call("ExInterlockedPopEntrySList",args,2)==0);
    /* Time: KeQuerySystemTime (time of day), KeQueryTickCount (clock, then the
     * tick page), KeQueryPerformanceCounter (100 ns, 10 MHz). */
    uint32_t t=ndis_nt_pool(&r,0,16,3),value[3];
    args[0]=t;assert(call("KeQuerySystemTime",args,1)==0 && rd(0,t,value,8) && ((uint64_t)value[1]<<32|value[0])==wall+5);
    now=123456789ull;assert(call("KeQueryTickCount",args,1)==0 && rd(0,t,value,8) && value[0]==12345 && !value[1]);
    uint32_t tick=ndis_nt_pool(&r,0,12,4),tick_data[3]={777,1,1};assert(wr(0,tick,tick_data,12));services.tick_address=tick;
    assert(call("KeQueryTickCount",args,1)==0 && rd(0,t,value,8) && value[0]==777 && value[1]==1);
    assert(call("KeQueryPerformanceCounter",args,1)==now && rd(0,t,value,8) && value[0]==10000000u && !value[1]);
    args[0]=0;assert(call("KeQueryPerformanceCounter",args,1)==now);
    /* IRQL: KeRaiseIrqlToDpcLevel returns the previous level. */
    assert(call("KeRaiseIrqlToDpcLevel",args,0)==0 && h.irql==2);
    args[0]=0;assert(call("KeLowerIrql",args,1)==0 && h.irql==0);
    /* CRT. */
    uint32_t text=put_text("a/b/c.sys"),ab=put_text("xxabcabd"),needle=put_text("abd"),empty=put_text("");
    args[0]=text;args[1]='/';assert(call("strrchr",args,2)==text+3);
    args[1]=0;assert(call("strrchr",args,2)==text+9);args[1]='z';assert(call("strrchr",args,2)==0);
    args[1]=0x12f;assert(call("strrchr",args,2)==text+3); /* (char)c */
    args[0]=ab;args[1]=needle;assert(call("strstr",args,2)==ab+5);
    args[1]=empty;assert(call("strstr",args,2)==ab);args[1]=text;assert(call("strstr",args,2)==0);
    uint32_t wsrc=put_wide("Ab\xe9z"),wdst=ndis_nt_pool(&r,0,16,5);
    args[0]=wdst;args[1]=wsrc;assert(call("wcscpy",args,2)==wdst && !memcmp(memory+(wdst-0x200000),memory+(wsrc-0x200000),10));
    args[0]=wdst;assert(call("_wcsupr",args,1)==wdst);
    uint16_t up[5];assert(rd(0,wdst,up,10) && up[0]=='A' && up[1]=='B' && up[2]==0xc9 && up[3]=='Z' && !up[4]);
    uint32_t wn=put_wide("B\xc9");args[0]=wdst;args[1]=wn;assert(call("wcsstr",args,2)==wdst+2);
    args[0]=put_text(" \t-123x");assert(call("atoi",args,1)==(uint32_t)-123);
    args[0]=put_text("+42");assert(call("atoi",args,1)==42);
    args[0]=put_text("4294967297");assert(call("atoi",args,1)==1); /* wraps like MSVC's accumulation */
    uint32_t cat=ndis_nt_pool(&r,0,16,6);assert(wr(0,cat,"ab",3));
    args[0]=cat;args[1]=put_text("cdef");args[2]=2;assert(call("strncat",args,3)==cat && !strcmp((char *)memory+(cat-0x200000),"abcd"));
    args[2]=100;assert(call("strncat",args,3)==cat && !strcmp((char *)memory+(cat-0x200000),"abcdcdef"));
    /* printf family. */
    char out[64];uint32_t buf=ndis_nt_pool(&r,0,64,7);
    struct ndis_nt_string ustr={6,8,put_wide("NIC")},astr={4,5,put_text("Card")};
    uint32_t us=put_bytes(&ustr,8),as=put_bytes(&astr,8);
    uint32_t pa[12]={buf,put_text("%d|%5u|%-4x|%04X|%+d|% d"),(uint32_t)-42,7,0xab,0xbe,5,9};
    assert(printf_call("sprintf",pa,8,out,40,buf)==25 && !memcmp(out,"-42|    7|ab  |00BE|+5| 9",26));
    uint32_t pb[12]={buf,put_text("%s,%.2s,%ls,%S,%Z,%wZ,%c,%C"),put_text("hello"),put_text("xyz"),put_wide("wide"),put_wide("W"),as,us,'k','Q'};
    assert(printf_call("sprintf",pb,10,out,40,buf)==28 && !memcmp(out,"hello,xy,wide,W,Card,NIC,k,Q",29));
    uint32_t pc[12]={buf,put_text("%I64d %llx %#x %#o %p %.0d|%s|%%"),0xfffffffeu,UINT32_MAX,0x10,0,8,0x1234,0,0,0};
    assert(printf_call("sprintf",pc,11,out,48,buf)==35 && !memcmp(out,"-2 10 0x8 011064 00000000 |(null)|%",36));
    uint32_t pd[12]={buf,put_text("%*d|%-*d|%.*s"),4,7,3,8,2,put_text("abc")};
    assert(printf_call("sprintf",pd,8,out,20,buf)==11 && !memcmp(out,"   7|8  |ab",12));
    uint32_t pn[12]={buf,put_text("ab%ncd"),ndis_nt_pool(&r,0,4,8)};
    assert(printf_call("sprintf",pn,3,out,8,buf)==4 && pe_u32(memory+(pn[2]-0x200000))==2);
    uint32_t ps[12]={buf,5,put_text("%s"),put_text("1234")};
    assert(printf_call("_snprintf",ps,4,out,8,buf)==4 && !memcmp(out,"1234",5)); /* shorter: NUL */
    ps[3]=put_text("12345");assert(printf_call("_snprintf",ps,4,out,8,buf)==5 && !memcmp(out,"12345#",6)); /* exact: no NUL */
    ps[3]=put_text("123456");assert(printf_call("_snprintf",ps,4,out,8,buf)==UINT32_MAX && !memcmp(out,"12345#",6)); /* cut: -1 */
    uint32_t va=put_bytes((uint32_t[]){17,put_text("x")},8);
    uint32_t pv[12]={buf,16,put_text("%u-%s"),va};
    assert(printf_call("_vsnprintf",pv,4,out,8,buf)==4 && !memcmp(out,"17-x",5));
    uint32_t pq[12]={put_text("adapter %s link %u\r\n"),put_text("rtl"),100};
    assert(call("DbgPrint",pq,3)==0 && debug_count==1 && !strcmp(debug_text,"adapter rtl link 100"));
    /* Counted strings. */
    uint32_t ansi=ndis_nt_pool(&r,0,8,10),uni=ndis_nt_pool(&r,0,8,11);
    args[0]=ansi;args[1]=put_text("Caf\xe9");assert(call("RtlInitAnsiString",args,2)==0);
    struct ndis_nt_string got;assert(rd(0,ansi,&got,8) && got.length==4 && got.maximum==5 && got.buffer==args[1]);
    args[1]=0;assert(call("RtlInitAnsiString",args,2)==0 && rd(0,ansi,&got,8) && !got.length && !got.maximum && !got.buffer);
    args[1]=put_text("Caf\xe9");assert(call("RtlInitAnsiString",args,2)==0);
    uint8_t zero[8]={0};assert(wr(0,uni,zero,8));
    args[0]=uni;args[1]=ansi;args[2]=1;assert(call("RtlAnsiStringToUnicodeString",args,3)==0);
    assert(rd(0,uni,&got,8) && got.length==8 && got.maximum==10 && got.buffer && ndis_nt_allocation_at(&r,got.buffer));
    uint16_t wide[5];assert(rd(0,got.buffer,wide,10) && wide[0]=='C' && wide[3]==0xe9 && !wide[4]);
    struct ndis_nt_string small={0,6,ndis_nt_pool(&r,0,6,12)};
    uint32_t uni2=put_bytes(&small,8);args[0]=uni2;args[2]=0;assert(call("RtlAnsiStringToUnicodeString",args,3)==0x80000005u);
    assert(rd(0,uni2,&got,8) && got.length==8 && got.maximum==6); /* Length written, nothing copied (ReactOS) */
    args[0]=uni;args[1]=ansi;args[2]=1;assert(call("RtlAnsiStringToUnicodeString",args,3)==0);
    uint16_t odd[3]={'a',0x3a9,'b'};struct ndis_nt_string ow={6,6,put_bytes(odd,6)};uint32_t owd=put_bytes(&ow,8);
    struct ndis_nt_string ad={0,0,0};uint32_t adst=put_bytes(&ad,8);
    args[0]=adst;args[1]=owd;args[2]=1;assert(call("RtlUnicodeStringToAnsiString",args,3)==0);
    assert(rd(0,adst,&got,8) && got.length==3 && got.maximum==4 && !memcmp(memory+(got.buffer-0x200000),"a?b",4)); /* default char */
    struct ndis_nt_string ap={0,3,ndis_nt_pool(&r,0,3,13)};uint32_t apd=put_bytes(&ap,8);
    args[0]=apd;args[2]=0;assert(call("RtlUnicodeStringToAnsiString",args,3)==0x80000005u);
    assert(rd(0,apd,&got,8) && got.length==2 && !memcmp(memory+(ap.buffer-0x200000),"a?",3)); /* partial copy */
    args[0]=uni;assert(call("RtlFreeUnicodeString",args,1)==0 && rd(0,uni,&got,8) && !got.length && !got.buffer);
    assert(call("RtlFreeUnicodeString",args,1)==0); /* NULL buffer: nothing */
    struct ndis_nt_string num={10,10,put_wide(" -0x1F")};uint32_t nd=put_bytes(&num,8),nv=ndis_nt_pool(&r,0,4,14);
    args[0]=nd;args[1]=16;args[2]=nv;assert(call("RtlUnicodeStringToInteger",args,3)==0 && pe_u32(memory+(nv-0x200000))==0);
    num.buffer=put_wide(" -0x1F");num.length=12;assert(wr(0,nd,&num,8));
    args[1]=0;assert(call("RtlUnicodeStringToInteger",args,3)==0 && pe_u32(memory+(nv-0x200000))==(uint32_t)-31);
    args[1]=7;assert(call("RtlUnicodeStringToInteger",args,3)==0xc000000du);
    args[1]=10;args[2]=0;assert(call("RtlUnicodeStringToInteger",args,3)==0xc0000005u);
    /* Port buffers through the port grant check. */
    uint16_t words[3]={0x11,0x22,0x33};uint32_t pbuf=put_bytes(words,6);
    args[0]=0x3000;args[1]=pbuf;args[2]=3;assert(call("WRITE_PORT_BUFFER_USHORT",args,3)==0 && port_writes==3 && port_words[2]==0x33);
    assert(call("READ_PORT_BUFFER_USHORT",args,3)==0 && rd(0,pbuf,words,6) && words[0]==0x1100 && words[2]==0x1102);
    /* MmMapIoSpace: own BAR read-write, firmware read-only, other RAM refused. */
    args[0]=0xfe000010;args[1]=0;args[2]=0x100;args[3]=0;uint32_t bar=(uint32_t)call("MmMapIoSpace",args,4);
    assert(bar==NDIS_NT_VIEW_BASE+0x10 && firmware_views[0].live && firmware_views[0].kind==NDIS_NT_VIEW_BAR && firmware_views[0].write);
    args[0]=0xf0000;args[2]=0x10;uint32_t bios=(uint32_t)call("MmMapIoSpace",args,4);
    assert(bios && firmware_views[1].kind==NDIS_NT_VIEW_FIRMWARE && !firmware_views[1].write);
    args[0]=0x100000;assert(call("MmMapIoSpace",args,4)==0 && view_refusals==1);
    args[0]=0;args[1]=1;assert(call("MmMapIoSpace",args,4)==0); /* above 4 GiB */
    args[0]=bar;args[1]=0x100;assert(call("MmUnmapIoSpace",args,2)==0 && !firmware_views[0].live);
    args[0]=bios;args[1]=0x10;assert(call("MmUnmapIoSpace",args,2)==0 && !firmware_views[1].live);
    assert(ndis_host_live(&h));
    puts("PASS NT round 19 services: 64-bit helpers, pool types, lookaside header/delete steps, Ex SLists, time/tick/counter, "
         "IRQL, CRT strings, printf family, DbgPrint, counted strings, port buffers, MmMapIoSpace");
    /* Contained faults. */
    for(unsigned bad=0;bad<9;bad++) {
        setup();services=(struct ndis_nt_services){.runtime=&r,.port=buffer_port,.veneer_base=0x500000};
        uint32_t x[8]={0};uint64_t result=0;
        switch(bad) {
        case 0:x[0]=1;result=call("_aullrem",x,4);break;                                   /* divide by zero */
        case 1:x[0]=0xbffffff0;result=call("ExInterlockedPopEntrySList",x,2);break;       /* unreadable header */
        case 2:x[0]=ndis_nt_pool(&r,0,16,1);x[1]=16;x[2]=put_text("%f");x[3]=0xbffffffc;result=call("_vsnprintf",x,4);break; /* double past the arguments */
        case 3:x[0]=0x3001;x[1]=ndis_nt_pool(&r,0,8,1);x[2]=1;result=call("READ_PORT_BUFFER_USHORT",x,3);break; /* no grant */
        case 4:x[0]=0x3000;x[1]=0xbffffff0;x[2]=64;result=call("READ_PORT_BUFFER_USHORT",x,3);break; /* buffer */
        case 5:{ uint8_t big[64];memset(big,'a',sizeof(big));
                 for(unsigned k=0x8000;k<sizeof(memory);k+=64) memcpy(memory+k,big,64); /* unterminated to the end */
                 x[0]=0x208000;result=call("strrchr",x,2);break; }
        case 6:x[0]=ndis_nt_pool(&r,0,80,1);h.irql=3;result=call("ExInitializeNPagedLookasideList",x,7);break;
        case 7:services.veneer_base=0;x[0]=ndis_nt_pool(&r,0,80,1);result=call("ExInitializeNPagedLookasideList",x,7);break;
        case 8:x[0]=0xdead0;result=call("ExFreePool",x,1);break;                           /* not an allocation */
        }
        (void)result;assert(!ndis_host_live(&h) && h.state==NDIS_HOST_QUARANTINED);
    }
    puts("PASS NT round 19 faults: divide by zero, unreadable SList, unreadable double argument, unowned port, port buffer, unterminated string, "
         "lookaside IRQL/veneer table, foreign ExFreePool quarantine the host");
}
/* fx-ndis round 20 (lead decision 1): the floating-point conversions of the
 * NT kernel CRT (legacy msvcrt forms; expectations from Wine 10.0
 * dlls/msvcrt/tests/printf.c, whose native results are the reference). */
static char float_out[1200];
static const char *float_format(const char *format,const uint32_t *ints,unsigned int_count,double value)
{
    setup();services=(struct ndis_nt_services){.runtime=&r,.veneer_base=0x500000,.debug=debug_sink};
    uint32_t buf=ndis_nt_pool(&r,0,sizeof(float_out),7),args[12]={buf,put_text(format)};unsigned n=2;
    assert(buf && int_count<=6);
    for(unsigned i=0;i<int_count;i++) args[n++]=ints[i];
    uint64_t bits;memcpy(&bits,&value,8);args[n++]=(uint32_t)bits;args[n++]=(uint32_t)(bits>>32);
    uint64_t result=printf_call("sprintf",args,n,float_out,sizeof(float_out),buf);
    assert(ndis_host_live(&h) && memchr(float_out,0,sizeof(float_out)) && result==strlen(float_out));
    return float_out;
}
static double float_bits(uint64_t bits) { double v;memcpy(&v,&bits,8);return v; }
/* Reference: glibc's exact digits ("%.40e"), rounded half up to 17
 * significant digits, then half up to the request, written with the legacy
 * three-digit exponent. An independent model of the kernel conversion. */
static void float_reference(double v,char conv,int precision,char *out)
{
    uint64_t bits;memcpy(&bits,&v,8);
    bool negative=bits>>63;
    char t[80],d[48];int n=0,radix;
    snprintf(t,sizeof(t),"%.40e",negative?-v:v);
    d[n++]=t[0];for(int i=2;i<42;i++) d[n++]=t[i];
    radix=atoi(t+43)+1;
    if(!(bits<<1)) { radix=1;memset(d,'0',sizeof(d)); }
    /* half up at `keep` digits; returns the digits kept */
    #define ROUND_AT(keep) do { int k_=(keep); \
        if(k_<=0) { bool up_=k_==0 && d[0]>='5';memset(d,'0',sizeof(d));if(up_) { d[0]='1';radix++; } } \
        else if(k_<41) { bool up_=d[k_]>='5';for(int i_=k_;i_<48;i_++) d[i_]='0'; \
            for(int i_=k_-1;up_ && i_>=0;i_--) { if(d[i_]=='9') d[i_]='0';else { d[i_]++;up_=false; } } \
            if(up_) { d[0]='1';radix++; } } } while(0)
    ROUND_AT(17);
    char *o=out;if(negative) *o++='-';
    #define DIGIT(i) ((i)>=0 && (i)<48?d[(i)]:'0')
    if(conv=='e') {
        ROUND_AT(precision+1);
        *o++=d[0];if(precision) *o++='.';
        for(int k=1;k<=precision;k++) *o++=DIGIT(k);
        int x=radix-1;o+=sprintf(o,"e%c%03d",x<0?'-':'+',x<0?-x:x);
    } else if(conv=='f') {
        ROUND_AT(radix+precision);
        if(radix<=0) *o++='0';
        for(int i=0;i<radix;i++) *o++=DIGIT(i);
        if(precision) *o++='.';
        for(int k=0;k<precision;k++) *o++=DIGIT(radix+k);
    } else { /* g: the C rule with the legacy exponent */
        int p=precision?precision:1;ROUND_AT(p);int x=radix-1;
        if(x>=-4 && x<p) {
            int frac=p-1-x;while(frac>0 && DIGIT(radix+frac-1)=='0') frac--;
            if(radix<=0) *o++='0';
            for(int i=0;i<radix;i++) *o++=DIGIT(i);
            if(frac) *o++='.';
            for(int k=0;k<frac;k++) *o++=DIGIT(radix+k);
        } else {
            int frac=p-1;while(frac>0 && DIGIT(frac)=='0') frac--;
            *o++=d[0];if(frac) *o++='.';
            for(int k=1;k<=frac;k++) *o++=DIGIT(k);
            o+=sprintf(o,"e%c%03d",x<0?'-':'+',x<0?-x:x);
        }
    }
    #undef DIGIT
    #undef ROUND_AT
    *o=0;
}
static void float_tests(void)
{
    #define NEG_NAN 0xfff8000000000000ull /* the x87 default NaN: -1.#IND */
#define POS_NAN 0x7ff8000000000000ull
#define POS_INF 0x7ff0000000000000ull
#define NEG_INF 0xfff0000000000000ull
    static const struct { const char *format;double value;uint64_t bits;const char *expected; } cases[]={
        /* Wine 10.0 dlls/msvcrt/tests/printf.c (native msvcrt results). */
        {"%+#23.15e",789456123,0,"+7.894561230000000e+008"},{"%-#23.15e",789456123,0,"7.894561230000000e+008 "},
        {"%#23.15e",789456123,0," 7.894561230000000e+008"},{"%#1.1g",789456123,0,"8.e+008"},
        {"%2.4f",8.6,0,"8.6000"},{"%0f",0.6,0,"0.600000"},{"%.0f",0.6,0,"1"},{"%2.4e",8.6,0,"8.6000e+000"},
        {"% 2.4e",8.6,0," 8.6000e+000"},{"% 014.4e",8.6,0," 008.6000e+000"},{"% 2.4e",-8.6,0,"-8.6000e+000"},
        {"%+2.4e",8.6,0,"+8.6000e+000"},{"%2.4g",8.6,0,"8.6"},
        {"%.0f",-1.5,0,"-2"},{"%.0f",-0.5,0,"-1"},{"%.0f",0.5,0,"1"},{"%.0f",1.5,0,"2"},
        {"%.30f",1.0/3.0,0,"0.333333333333333310000000000000"},
        {"%.30lf",1.4142135623730951,0,"1.414213562373095100000000000000"},
        {"%f",3.141592653590000,0,"3.141593"},{"%.10f",3.141592653590000,0,"3.1415926536"},
        {"%.11f",3.141592653590000,0,"3.14159265359"},{"%.15f",3.141592653590000,0,"3.141592653590000"},
        {"%.15f",3.14159265358979323846,0,"3.141592653589793"},{"%.13f",37.866261574537077,0,"37.8662615745371"},
        {"%.14f",37.866261574537077,0,"37.86626157453708"},{"%.15f",37.866261574537077,0,"37.866261574537077"},
        {"%g",0.0005,0,"0.0005"},{"%g",0.00005,0,"5e-005"},{"%g",0.000005,0,"5e-006"},
        {"%g",999999999999999.0,0,"1e+015"},{"%g",1000000000000000.0,0,"1e+015"},{"%.15g",0.0005,0,"0.0005"},
        {"%.15g",0.00005,0,"5e-005"},{"%.15g",0.000005,0,"5e-006"},{"%.15g",999999999999999.0,0,"999999999999999"},
        {"%.15g",1000000000000000.0,0,"1e+015"},
        /* Infinity and NaN (Microsoft's pre-2015 forms; Wine's native expectations). */
        {"%lf",0,NEG_NAN,"-1.#IND00"},{"%lf",0,POS_NAN,"1.#QNAN0"},{"%lf",0,POS_INF,"1.#INF00"},{"%le",0,NEG_NAN,"-1.#IND00e+000"},
        {"%le",0,POS_NAN,"1.#QNAN0e+000"},{"%le",0,POS_INF,"1.#INF00e+000"},{"%lg",0,NEG_NAN,"-1.#IND"},{"%lg",0,POS_NAN,"1.#QNAN"},
        {"%lg",0,POS_INF,"1.#INF"},{"%010.2lf",0,NEG_NAN,"-000001.#J"},{"%010.2lf",0,POS_NAN,"0000001.#R"},{"%010.2lf",0,POS_INF,"0000001.#J"},
        {"%.1f",0,POS_INF,"1.$"},{"%.0f",0,POS_INF,"1"},{"%-9f|",0,NEG_INF,"-1.#INF00|"},{"%14e",0,POS_INF," 1.#INF00e+000"},
        /* Further forms of the same rules. */
        {"%f",0.0,0,"0.000000"},{"%e",0.0,0,"0.000000e+000"},{"%g",0.0,0,"0"},{"%g",-0.0,0,"-0"},{"%#g",1.0,0,"1.00000"},
        {"%g",100000.0,0,"100000"},{"%g",1e6,0,"1e+006"},{"%G",1e-10,0,"1E-010"},{"%E",12345.678,0,"1.234568E+004"},
        {"%.0e",15.0,0,"2e+001"},{"%#.0e",15.0,0,"2.e+001"},{"%#.0f",3.0,0,"3."},{"%.2f",0.125,0,"0.13"},
        {"%8.2f|",3.14159,0,"    3.14|"},{"%-8.2f|",3.14159,0,"3.14    |"},{"%08.2f",-3.14159,0,"-0003.14"},
        {"%+.3e",0.0,0,"+0.000e+000"},{"%e",4.9406564584124654e-324,0,"4.940656e-324"},
        {"%e",1.7976931348623157e308,0,"1.797693e+308"},{"%.20e",2.2250738585072014e-308,0,"2.22507385850720140000e-308"},
        {"%f",1e22,0,"10000000000000000000000.000000"},
        {"%f",1180591620717411303424.0,0,"1180591620717411300000.000000"}, /* 2^70: 17 digits, then zeros */
        {"%.3g",0.0001234567,0,"0.000123"},{"%.3g",0.00001234567,0,"1.23e-005"},{"%g",123456789.0,0,"1.23457e+008"},
        {"%.0g",5.0,0,"5"},{"%.0g",50.0,0,"5e+001"},{"%.0g",0.5,0,"0.5"},{"%10.4g|",3.14159,0,"     3.142|"},
        {"%Lf",2.5,0,"2.500000"},
        /* %a/%A: 13 hexadecimal digits, legacy rounding (a digit of 8 or more rounds up). */
        {"%a",1.0,0,"0x1.0000000000000p+0"},{"%a",-2.5,0,"-0x1.4000000000000p+1"},{"%A",1.0,0,"0X1.0000000000000P+0"},
        {"%.1a",1.96875,0,"0x2.0p+0"},{"%.0a",1.5,0,"0x2p+0"},{"%#.0a",1.0,0,"0x1.p+0"},{"%.3a",1.0,0,"0x1.000p+0"},
        {"%a",4.9406564584124654e-324,0,"0x0.0000000000001p-1022"},{"%a",0.0,0,"0x0.0000000000000p+0"},
        {"%.15a",1.0,0,"0x1.000000000000000p+0"},{"%012.2a",1.5,0,"0x0001.80p+0"},{"%+a",0.5,0,"+0x1.0000000000000p-1"},
        {"%-12.3a|",1.0,0,"0x1.000p+0  |"},{"%-24.15a|",1.0,0,"0x1.000000000000000p+0  |"},{"%-12f|",0,POS_INF,"1.#INF00    |"},
    };
    unsigned checked=0;
    for(unsigned i=0;i<sizeof(cases)/sizeof(cases[0]);i++) {
        double v=cases[i].bits?float_bits(cases[i].bits):cases[i].value;
        const char *got=float_format(cases[i].format,0,0,v);
        if(strcmp(got,cases[i].expected)) { fprintf(stderr,"float case %u %s: got '%s' expected '%s'\n",i,cases[i].format,got,cases[i].expected);assert(0); }
        checked++;
    }
    /* Width and precision from the argument list. */
    uint32_t star[2]={10,3};assert(!strcmp(float_format("%*.*f|",star,2,-2.71828),"    -2.718|"));
    /* Differential: exact digits against the glibc-based reference. */
    uint64_t seed=0x9e3779b97f4a7c15ull;unsigned compared=0;
    for(unsigned i=0;i<1500;i++) {
        seed=seed*6364136223846793005ull+1442695040888963407ull;
        uint64_t bits=seed^(seed>>29);
        if(((bits>>52)&0x7ffu)==0x7ffu) continue;
        double v=float_bits(bits);
        int precision=(int)(seed>>59)+(i%3?0:5); /* 0..36 */
        char format[16],expected[1200];
        snprintf(format,sizeof(format),"%%.%de",precision);float_reference(v,'e',precision,expected);
        const char *got=float_format(format,0,0,v);
        if(strcmp(got,expected)) { fprintf(stderr,"%%e %016llx p%d: got '%s' expected '%s'\n",(unsigned long long)bits,precision,got,expected);assert(0); }
        snprintf(format,sizeof(format),"%%.%dg",precision);float_reference(v,'g',precision,expected);
        got=float_format(format,0,0,v);
        if(strcmp(got,expected)) { fprintf(stderr,"%%g %016llx p%d: got '%s' expected '%s'\n",(unsigned long long)bits,precision,got,expected);assert(0); }
        /* %f over every magnitude would print 309 integer digits: keep the
         * exponent within +-60 by replacing the biased exponent. */
        uint64_t near=(bits&0x800fffffffffffffull)|((uint64_t)(1023-200+(seed>>40)%400)<<52);
        v=float_bits(near);
        snprintf(format,sizeof(format),"%%.%df",precision);float_reference(v,'f',precision,expected);
        got=float_format(format,0,0,v);
        if(strcmp(got,expected)) { fprintf(stderr,"%%f %016llx p%d: got '%s' expected '%s'\n",(unsigned long long)near,precision,got,expected);assert(0); }
        compared+=3;
    }
    /* Subnormals and the extremes through the reference too. */
    const uint64_t edges[]={1,2,3,0x000fffffffffffffull,0x0010000000000000ull,0x7fefffffffffffffull,0x3fe0000000000000ull,
                            0x3ff8000000000000ull,0x4004000000000000ull,0x3fb999999999999aull,0x8000000000000001ull};
    for(unsigned i=0;i<sizeof(edges)/sizeof(edges[0]);i++) for(int precision=0;precision<=24;precision+=4) {
        char format[16],expected[1200];double v=float_bits(edges[i]);
        snprintf(format,sizeof(format),"%%.%de",precision);float_reference(v,'e',precision,expected);
        assert(!strcmp(float_format(format,0,0,v),expected));compared++;
    }
    /* %f of the largest double: 309 integer digits (17 significant, then zeros). */
    const char *big=float_format("%.1f",0,0,1.7976931348623157e308);
    assert(strlen(big)==311 && !strncmp(big,"17976931348623157000",20) && !strcmp(big+309,".0"));
    /* %f of the smallest subnormal with 330 decimals: the 17 digits at the end. */
    const char *tiny=float_format("%.340f",0,0,4.9406564584124654e-324);
    assert(strlen(tiny)==342 && !strncmp(tiny,"0.000",5) && !strncmp(tiny+325,"49406564584124654",17));
    /* _snprintf cut inside a float; DbgPrint with a float. */
    setup();services=(struct ndis_nt_services){.runtime=&r,.veneer_base=0x500000,.debug=debug_sink};
    {
        char out[16];uint32_t buf=ndis_nt_pool(&r,0,16,7);uint64_t bits;double v=1234.5;memcpy(&bits,&v,8);
        uint32_t ps[6]={buf,6,put_text("%.2f"),(uint32_t)bits,(uint32_t)(bits>>32)};
        assert(printf_call("_snprintf",ps,5,out,10,buf)==UINT32_MAX && !memcmp(out,"1234.5#",7));
        v=5.5;memcpy(&bits,&v,8);debug_count=0;
        uint32_t pq[4]={put_text("rate %.1f Mb/s\n"),(uint32_t)bits,(uint32_t)(bits>>32)};
        assert(call("DbgPrint",pq,3)==0 && debug_count==1 && !strcmp(debug_text,"rate 5.5 Mb/s"));
        /* A full bounded output stops formatting: fields of 2^31-1 characters
         * return at once (-1, or the bounded DbgPrint line). */
        uint32_t huge[6]={buf,8,put_text("%2147483647d|%.2147483647f"),5,(uint32_t)bits,(uint32_t)(bits>>32)};
        assert(printf_call("_snprintf",huge,6,out,10,buf)==UINT32_MAX && !memcmp(out,"        #",9));
        uint32_t wide[4]={put_text("x%-2147483647sy"),put_text("abc")};
        assert(call("DbgPrint",wide,2)==0 && debug_count==2 && strlen(debug_text)==NDIS_NT_DEBUG_TEXT-1 && !strncmp(debug_text,"xabc ",5));
    }
    printf("PASS NT round 20 floating point: %u fixed cases (Wine native expectations), %u differential conversions\n",checked,compared);
}
int main(int argc,char **argv)
{
    equality_tests();
    pool_growth_tests();
    setup();uint8_t old;uint32_t a,b;
    assert(ndis_nt_lock_init(&r,0x200100));
    assert(ndis_nt_lock(&r,0x200100,false,&old) && old==0 && h.irql==2);
    assert(!ndis_host_complete(&h,7,h.active[0].token,now/10)); /* held lock cannot escape callback */
    assert(ndis_nt_unlock(&r,0x200100,false,old) && h.irql==0);
    assert(ndis_nt_raise(&r,2,&old));assert(ndis_nt_lock(&r,0x200100,true,&old));
    assert(ndis_nt_unlock(&r,0x200100,true,0));assert(ndis_nt_lower(&r,0));
    a=ndis_nt_pool(&r,0,4000,0x1234);b=ndis_nt_pool(&r,1,200,0x5678);
    assert(a==0x200000 && b==0x201000); /* small pool never crosses pages */
    uint32_t mdl=ndis_nt_mdl(&r,a+20,3800);assert(mdl && ndis_nt_map_mdl(&r,mdl,0,1,0)==a+20);
    memset(memory+(mdl-0x200000)+28,0xff,4); /* forged PFN never changes private ownership */
    assert(ndis_nt_map_mdl(&r,mdl,0,1,0)==a+20 && !ndis_nt_map_mdl(&r,mdl,0,0,0));
    assert(!ndis_nt_dma_reserve(&r,64,1514));
    assert(ndis_nt_dma_reserve(&r,4,4096));struct ndis_nt_segment segments[8];unsigned count=8;
    assert(ndis_nt_dma_start(&r,1,mdl,MM_PIN_TO_DEVICE,UINT32_MAX,1,1024,1024,segments,&count) && count==4);
    assert(segments[0].physical==128*4096+20 && segments[0].bytes==1004);
    count=8;assert(!ndis_nt_dma_start(&r,2,mdl,MM_PIN_TO_DEVICE,UINT32_MAX,1,0,4096,segments,&count));
    assert(!ndis_nt_dma_release(&r) && !ndis_nt_dma_complete(&r,1,8,r.dma[1].pin.ticket));
    assert(ndis_nt_dma_complete(&r,1,7,r.dma[1].pin.ticket) && !ndis_nt_dma_complete(&r,1,7,r.dma[1].pin.ticket) && ndis_nt_dma_release(&r));
    assert(ndis_nt_free_mdl(&r,mdl) && ndis_nt_free(&r,a) && ndis_nt_free(&r,b));
    assert(!ndis_nt_pool(&r,0,65537,1));
    assert(ndis_nt_dpc_init(&r,0x200200,0x100010,33));
    assert(ndis_nt_dpc_insert(&r,0x200200,1,2));assert(!ndis_nt_dpc_insert(&r,0x200200,1,2));
    assert(ndis_nt_dpc_remove(&r,0x200200));assert(!ndis_nt_dpc_remove(&r,0x200200));
    assert(ndis_nt_event_init(&r,0x200100,false,0,1));int32_t previous;int64_t timeout=0;
    assert(ndis_nt_wait(&r,0x200100,&timeout)==NDIS_NT_TIMEOUT);
    assert(ndis_nt_event_set(&r,0x200100,1,&previous) && previous==0);
    assert(ndis_nt_wait(&r,0x200100,&timeout)==NDIS_NT_SUCCESS);
    assert(ndis_nt_wait(&r,0x200100,&timeout)==NDIS_NT_TIMEOUT);
    wait_signal=true;timeout=-123;assert(ndis_nt_wait(&r,0x200100,&timeout)==NDIS_NT_SUCCESS);
    assert(ndis_nt_event_init(&r,0x200100,true,1,1));
    assert(ndis_nt_wait(&r,0x200100,&timeout)==0 && ndis_nt_wait(&r,0x200100,&timeout)==0);
    assert(ndis_nt_event_reset(&r,0x200100,&previous) && previous==1);
    assert(ndis_nt_timer_init(&r,0x200300));bool armed;
    assert(ndis_nt_timer_set(&r,0x200300,-10,2,0x200200,&armed) && !armed);
    now+=9;ndis_nt_poll(&r);assert(!h.count);now++;ndis_nt_poll(&r);assert(h.count==1);
    assert(ndis_nt_timer_cancel(&r,0x200300,&armed) && armed);
    assert(ndis_nt_dpc_remove(&r,0x200200));
    assert(ndis_nt_timer_set(&r,0x200300,(int64_t)wall+100,0,0x200200,&armed));
    now+=99;ndis_nt_poll(&r);assert(!h.count);now++;ndis_nt_poll(&r);assert(h.count==1);
    struct ndis_nt_string d={2,8,0x200500},s={4,4,0x200510};
    memcpy(memory+0x400,&d,8);memcpy(memory+0x410,&s,8);memcpy(memory+0x510,"A\0B\0",4);
    assert(ndis_nt_unicode_append(&r,0x200400,0x200410,true)==0);
    memcpy(&d,memory+0x400,8);assert(d.length==6 && !memcmp(memory+0x502,"A\0B\0",4));
    assert(ndis_nt_unicode_append(&r,0x200400,0x200410,true)==NDIS_NT_SMALL);
    assert(notices);setup();assert(ndis_nt_lock_init(&r,0x200100) && ndis_nt_lock(&r,0x200100,false,&old));
    assert(!ndis_nt_lock(&r,0x200100,false,&old) && image.quarantined && !r.lock[0].held && !h.irql);
    setup();a=ndis_nt_pool(&r,0,16,1);assert(ndis_nt_free(&r,a));assert(!ndis_nt_free(&r,a) && image.quarantined);
    setup();assert(ndis_nt_raise(&r,2,&old));assert(!ndis_nt_pool(&r,1,8,1) && image.quarantined);
    setup();assert(ndis_nt_raise(&r,2,&old));assert(ndis_nt_wait(&r,0x200100,0)==NDIS_NT_INVALID && image.quarantined);
    service_tests();
    round19_tests();
    float_tests();
    power_tests();
    section_tests();
    callback_object_tests();
    global_namespace_tests();
    deferred_tests();
    continuation_wait_tests();
    if(argc==2) {
        FILE *out=fopen(argv[1],"wb");assert(out);
        assert(fwrite(veneer_page,1,31*32,out)==31*32 && !fclose(out));
    }
    puts("PASS NT priorities/locks, bounded pools, owned MDLs, DPC cancellation, waits, timers, UTF16 and quarantine");fflush(stdout);return 0;
}
