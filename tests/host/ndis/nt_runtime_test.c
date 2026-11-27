/* NT5 ownership/priority/service semantics on synthetic resident memory.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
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
static uint8_t veneer_page[4096];static unsigned veneer_count,irp_completions;
static uint64_t call(const char *name,const uint32_t *args,unsigned count)
{
    for(unsigned i=0;i<veneer_count;i++) if(!strcmp(veneers[i].symbol->name,name)) {
        uint32_t offset=veneers[i].address-0x500000;
        memcpy(memory+0x6000,args,count*4);
        return ndis_nt_service(&services,pe_u32(veneer_page+offset+6),0x206000);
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
static int rd(void *c,uint32_t address,void *out,uint32_t bytes)
{ (void)c;if(address<0x200000 || address-0x200000>sizeof(memory) || bytes>sizeof(memory)-(address-0x200000)) return 0;
  memcpy(out,memory+(address-0x200000),bytes);return 1; }
static int wr(void *c,uint32_t address,const void *in,uint32_t bytes)
{ (void)c;if(address<0x200000 || address-0x200000>sizeof(memory) || bytes>sizeof(memory)-(address-0x200000)) return 0;
  memcpy(memory+(address-0x200000),in,bytes);return 1; }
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
    struct ndis_nt_ops ops={0,rd,wr,clock_now,clock_wall,queue,cancel,wait,wake,foreign_call,foreign_result,time_of_day};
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
    assert(ndis_nt_veneers(veneer_page,sizeof(veneer_page),0x500000,0x501000,veneers,NDIS_NT_EXPORTS,&veneer_count) && veneer_count==54);
    for(unsigned i=0;i<veneer_count;i++) {
        assert(veneers[i].address<0xc0000000 && veneers[i].symbol->implemented && !veneers[i].symbol->ordinal);
        if(veneers[i].symbol->kind==NDIS_DATA) assert(veneers[i].address==0x501000 && veneers[i].bytes==12);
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
    args[0]=8;args[4]=0xe8;assert(call("ZwPowerInformation",args,5)==0xc0000002u); /* policy: not implemented */
    services.power=0;args[0]=5;args[4]=0x20;
    assert(call("ZwPowerInformation",args,5)==0 && rd(0,0x203600,record,0x20) && record[0]==1 && !record[1]);
    assert(h.state==NDIS_HOST_LIVE);
    h.irql=2;args[0]=4;args[4]=0x4c;assert(call("ZwPowerInformation",args,5)==NDIS_NT_INVALID && h.state==NDIS_HOST_QUARANTINED);
    puts("PASS NT ZwPowerInformation: capabilities/battery records from provider facts, unit conversion, unknown encodings, statuses");
}
static struct { uint32_t physical,bytes,va;bool live; } firmware_views[8];
static int fake_firmware(void *c,uint32_t physical,uint32_t bytes,uint32_t va,bool map)
{
    (void)c;
    if(!map) {
        for(unsigned i=0;i<8;i++) if(firmware_views[i].live && firmware_views[i].va==va &&
            firmware_views[i].physical==physical && firmware_views[i].bytes==bytes) { firmware_views[i].live=false;return 0; }
        return -1;
    }
    if(physical<0xe0000 || physical+bytes>0x100000) return -13; /* firmware window only */
    for(unsigned i=0;i<8;i++) if(!firmware_views[i].live) { firmware_views[i].physical=physical;firmware_views[i].bytes=bytes;
        firmware_views[i].va=va;firmware_views[i].live=true;return 0; }
    return -12;
}
static uint32_t put_name(const char *);
static uint32_t put_attributes(uint32_t,uint32_t,uint32_t,uint32_t);
static void section_tests(void)
{
    setup();services=(struct ndis_nt_services){.runtime=&r,.firmware=fake_firmware};memset(firmware_views,0,sizeof(firmware_views));
    uint32_t out=ndis_nt_pool(&r,0,32,1),args[10];
    uint32_t exact=put_attributes(put_name("\\Device\\PhysicalMemory"),0x600,0,24);
    uint32_t folded=put_attributes(put_name("\\device\\physicalmemory"),0x640,0,24);
    args[0]=out;args[1]=4;args[2]=exact;assert(call("ZwOpenSection",args,3)==0);
    uint32_t section;assert(rd(0,out,&section,4) && section);
    args[2]=put_attributes(put_name("\\device\\physicalmemory"),0x600,0,24);assert(call("ZwOpenSection",args,3)==0xc0000034u);
    args[2]=put_attributes(put_name("\\Device\\Other"),0x640,0,24);assert(call("ZwOpenSection",args,3)==0xc0000034u);
    args[2]=folded;args[1]=6;assert(call("ZwOpenSection",args,3)==0xc0000022u); /* SECTION_MAP_WRITE */
    args[1]=0x80000000u;assert(call("ZwOpenSection",args,3)==0); /* GENERIC_READ */
    uint32_t second;assert(rd(0,out,&second,4) && second && second!=section);
    args[2]=put_attributes(put_name("\\Device\\PhysicalMemory"),0x600,4,24);args[1]=4;assert(call("ZwOpenSection",args,3)==0xc0000008u);
    args[2]=put_attributes(put_name("\\Device\\PhysicalMemory"),0x601,0,24);assert(call("ZwOpenSection",args,3)==NDIS_NT_INVALID);
    /* Yukon's own call: 0x1ffff bytes at 0xe0000, PAGE_READONLY, ViewShare. */
    uint32_t base=out+4,offset=out+8,size=out+16,zero=0,off[2]={0xe0000,0},bytes=0x1ffff,got[2];
    assert(wr(0,base,&zero,4) && wr(0,offset,off,8) && wr(0,size,&bytes,4));
    uint32_t map[10]={section,0xffffffffu,base,0,0x1ffff,offset,size,1,0,2};
    assert(call("ZwMapViewOfSection",map,10)==0);
    uint32_t view;assert(rd(0,base,&view,4) && view==NDIS_NT_VIEW_BASE && rd(0,size,&bytes,4) && bytes==0x20000);
    assert(firmware_views[0].live && firmware_views[0].physical==0xe0000 && firmware_views[0].bytes==0x20000);
    off[0]=0xf5a10;bytes=0x2000;assert(wr(0,base,&zero,4) && wr(0,offset,off,8) && wr(0,size,&bytes,4));
    assert(call("ZwMapViewOfSection",map,10)==0 && rd(0,offset,got,8) && got[0]==0xf5000 && !got[1]);
    assert(rd(0,size,&bytes,4) && bytes==0x3000 && rd(0,base,&view,4) && view==NDIS_NT_VIEW_BASE+NDIS_NT_VIEW_LIMIT);
    off[0]=0x100000;bytes=0x1000;assert(wr(0,base,&zero,4) && wr(0,offset,off,8) && wr(0,size,&bytes,4));
    assert(call("ZwMapViewOfSection",map,10)==0xc0000022u); /* ordinary RAM stays outside the host */
    off[0]=0xe0000;assert(wr(0,offset,off,8));
    map[9]=4;assert(call("ZwMapViewOfSection",map,10)==0xc000004eu);map[9]=0x10;assert(call("ZwMapViewOfSection",map,10)==0xc0000045u);map[9]=2;
    uint32_t nonzero=0x30000000;assert(wr(0,base,&nonzero,4) && call("ZwMapViewOfSection",map,10)==0xc0000018u);
    assert(wr(0,base,&zero,4));bytes=0;assert(wr(0,size,&bytes,4) && call("ZwMapViewOfSection",map,10)==0xc000001fu);
    bytes=NDIS_NT_VIEW_LIMIT+1;assert(wr(0,size,&bytes,4) && call("ZwMapViewOfSection",map,10)==0xc000009au);
    map[1]=0;bytes=0x1000;assert(wr(0,size,&bytes,4) && call("ZwMapViewOfSection",map,10)==0xc0000008u);map[1]=0xffffffffu;
    map[5]=0;assert(call("ZwMapViewOfSection",map,10)==0xc0000022u && h.state==NDIS_HOST_LIVE); /* NULL offset: page 0, RAM */
    map[5]=offset;
    uint32_t unmap[2]={0xffffffffu,NDIS_NT_VIEW_BASE+0x123};assert(call("ZwUnmapViewOfSection",unmap,2)==0 && !firmware_views[0].live);
    assert(call("ZwUnmapViewOfSection",unmap,2)==0xc0000019u);
    unmap[0]=0;assert(call("ZwUnmapViewOfSection",unmap,2)==0xc0000008u);
    args[0]=section;assert(call("ZwClose",args,1)==0 && call("ZwMapViewOfSection",map,10)==0xc0000008u);
    assert(firmware_views[1].live); /* views outlive their section handle */
    assert(h.state==NDIS_HOST_LIVE);
    h.irql=1;assert(call("ZwUnmapViewOfSection",unmap,2)==NDIS_NT_INVALID && h.state==NDIS_HOST_QUARANTINED);
    puts("PASS NT \\Device\\PhysicalMemory: exact/folded names, read-only access, page-rounded firmware views, RAM refused, statuses, unmap");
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
int main(int argc,char **argv)
{
    equality_tests();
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
    power_tests();
    section_tests();
    callback_object_tests();
    deferred_tests();
    continuation_wait_tests();
    if(argc==2) {
        FILE *out=fopen(argv[1],"wb");assert(out);
        assert(fwrite(veneer_page,1,31*32,out)==31*32 && !fclose(out));
    }
    puts("PASS NT priorities/locks, bounded pools, owned MDLs, DPC cancellation, waits, timers, UTF16 and quarantine");fflush(stdout);return 0;
}
