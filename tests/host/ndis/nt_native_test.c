/* fx-ndis round 19: the NT veneers executed as i386 machine code. Built with
 * -m32: the veneer table is emitted by the production ndis_nt_veneers into
 * an executable page and called with the drivers' calling conventions
 * (register helpers, cdecl, stdcall, fastcall). Each trap (INT 80h) is
 * replaced by UD2; the SIGILL handler performs the kernel's NDIS_USER_NT
 * step (ndis_nt_service with EBX = operation, ECX = arguments; EDX:EAX the
 * result), as userhost_kernel.c does. Memory is identity mapped: a service
 * reads the caller's real stack and buffers.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "src/kernel/ndis/nt_runtime.h"
#include "src/kernel/ndis/nt_services.h"
#include "src/kernel/ndis/user_memory.h"
_Static_assert(sizeof(void *)==4,"i386 only");
/* nt_native_harness.c: SIGILL trap emulation and executable mappings. */
extern uint64_t (*harness_service)(uint32_t,uint32_t);
extern unsigned harness_traps;
int harness_init(void);
void *harness_map(uint32_t address,uint32_t bytes,int executable);
static struct ndis_nt_runtime r;
static struct ndis_user_host h;
static struct ntimage image;
static struct ndis_nt_services services;
static struct mm_pin pin;
static uint8_t *arena;
static uint64_t now=10000;
int mm_pin(struct mm_pin *p) { (void)p;return -1; }
int mm_unpin(struct mm_pin *p,uint32_t generation) { (void)p;(void)generation;return -1; }
bool mm_pin_valid(const struct mm_pin *p,uint32_t gen) { return gen==7 && !memcmp(p,&pin,sizeof(pin)); }
static bool owned(void *c,uint32_t gen) { (void)c;return gen==7; }
static bool mask(void *c,bool on) { (void)c;(void)on;return true; }
static bool fence(void *c) { (void)c;return false; }
static void simple(void *c) { (void)c; }
static void retain(void *c) { (void)c;ndis_nt_stop(&r); }
static void detach(void *c,uint32_t gen) { (void)c;(void)gen; }
static void record(void *c,const char *s,uint32_t v,uint32_t e) { (void)c;(void)v;(void)e;fprintf(stderr,"host stop: %s\n",s); }
static int rd(void *c,uint32_t address,void *out,uint32_t bytes)
{ (void)c;if(address<0x10000) return 0;memcpy(out,(const void *)(uintptr_t)address,bytes);return 1; }
static int wr(void *c,uint32_t address,const void *in,uint32_t bytes)
{ (void)c;if(address<0x10000) return 0;memcpy((void *)(uintptr_t)address,in,bytes);return 1; }
static uint64_t clock_now(void *c) { (void)c;return now; }
static int queue(void *c,uint32_t fn,unsigned argc,const uint32_t *args,uint32_t *token)
{ (void)c;(void)fn;(void)argc;(void)args;(void)token;return 0; }
static bool cancel(void *c,uint32_t token) { (void)c;(void)token;return false; }
static bool wait(void *c,bool (*pred)(void *),void *ctx,uint64_t due) { (void)c;(void)due;return pred(ctx); }
static uint64_t service(uint32_t op,uint32_t arguments) { return ndis_nt_service(&services,op,arguments); }
static struct ndis_user_export veneers[NDIS_NT_EXPORTS];static unsigned veneer_count;
static void *veneer(const char *name)
{
    for(unsigned i=0;i<veneer_count;i++) if(!strcmp(veneers[i].symbol->name,name)) return (void *)(uintptr_t)veneers[i].address;
    assert(0);return 0;
}
static uint64_t shift(void *fn,uint64_t value,unsigned count)
{
    uint32_t lo=(uint32_t)value,hi=(uint32_t)(value>>32),c=count;
    __asm__ volatile("call *%3" : "+a"(lo),"+d"(hi),"+c"(c) : "r"(fn) : "memory","cc");
    return (uint64_t)hi<<32|lo;
}
static unsigned freed[8],freed_count;
/* Round 22: a driver's completion routine, called by the IofCallDriver/IofCompleteRequest loop. */
static unsigned completions;static uint32_t completion_seen[3],completion_result;
static uint32_t __attribute__((stdcall)) completion(void *device,void *irp,void *context)
{
    completion_seen[0]=(uint32_t)(uintptr_t)device;completion_seen[1]=(uint32_t)(uintptr_t)irp;
    completion_seen[2]=(uint32_t)(uintptr_t)context;completions++;return completion_result;
}
static void __attribute__((stdcall)) driver_free(void *p) { freed[freed_count++%8]=(uint32_t)(uintptr_t)p; }
int main(void)
{
    harness_service=service;assert(!harness_init());
    arena=harness_map(0x21000000,65536,0);
    uint8_t *page=harness_map(0x22000000,12288,1);
    assert(arena && page && !((uintptr_t)arena&4095));
    pin=(struct mm_pin){.generation=7,.first_pfn=128,.pages=16,.ticket=42};
    image=(struct ntimage){.loaded=true,.platform={.user_host=true},.pe={.base=0x100000,.size=4096,
        .section_count=1,.sections={{.span=4096,.flags=0x60000000}}}};
    h=(struct ndis_user_host){.image=&image,.generation=7,.state=NDIS_HOST_LIVE,.dirql=5,.virtual_if=true,
        .ops={.owned=owned,.mask=mask,.fence=fence,.detach=detach,.retain=retain,.cancel=simple,.record=record,.notify=simple}};
    struct ndis_nt_ops ops={0,rd,wr,clock_now,clock_now,queue,cancel,wait,simple,0,0,0,0,0,0};
    assert(ndis_nt_init(&r,&h,&ops,(uint32_t)(uintptr_t)arena,65536,&pin,0));h.nt=&r;
    uint32_t token;struct ndis_host_event e;assert(ndis_host_enqueue(&h,NDIS_HOST_PASSIVE,0x100000,0,now/10,&token));
    assert(ndis_host_take(&h,now/10,&e));
    uint32_t base=(uint32_t)(uintptr_t)page,tick=base+8192;
    assert(ndis_nt_veneers(page,8192,base,tick,veneers,NDIS_NT_EXPORTS,&veneer_count) && veneer_count==144);
    assert(!strcmp(veneers[143].symbol->name,"IoFileObjectType") && veneers[143].address==tick+16); /* round 21 */
    unsigned patched=0;
    for(unsigned i=0;i+1<8192;i++) if(page[i]==0xcd && page[i+1]==0x80) { page[i]=0x0f;page[i+1]=0x0b;patched++; }
    /* 125 trap veneers (round 22: fourteen more; IofCallDriver and
     * IofCompleteRequest became loops), the lookaside delete loop and the
     * two IRP completion loops. */
    assert(patched==128);
    services=(struct ndis_nt_services){.runtime=&r,.veneer_base=base};

    /* MSVC 64-bit shift helpers against C semantics, counts 0-80. */
    static const uint64_t values[]={0,1,0x8000000000000000ull,0x0123456789abcdefull,0xfedcba9876543210ull,UINT64_MAX};
    void *shl=veneer("_allshl"),*shr=veneer("_allshr"),*ushr=veneer("_aullshr");
    for(unsigned v=0;v<sizeof(values)/sizeof(values[0]);v++) for(unsigned c=0;c<=80;c++) {
        uint64_t x=values[v];
        assert(shift(shl,x,c)==(c>=64?0:x<<c));
        assert(shift(ushr,x,c)==(c>=64?0:x>>c));
        assert((int64_t)shift(shr,x,c)==(c>=64?((int64_t)x<0?-1:0):(int64_t)x>>c));
    }
    /* memcpy (overlap safe both ways), memset, strlen. */
    void *(*cpy)(void *,const void *,uint32_t)=veneer("memcpy");
    void *(*set)(void *,int,uint32_t)=veneer("memset");
    uint32_t (*len)(const char *)=veneer("strlen");
    char b[32];strcpy(b,"0123456789");
    assert(cpy(b+2,b,8)==b+2 && !memcmp(b,"0101234567",10));
    strcpy(b,"0123456789");assert(cpy(b,b+2,8)==b && !memcmp(b,"2345678989",10));
    assert(cpy(b,"x",0)==b && b[0]=='2');
    assert(set(b,0x141,5)==b && !memcmp(b,"AAAAA",5));
    assert(len("")==0 && len("ciuki")==5);
    unsigned df;__asm__ volatile("pushf; pop %0" : "=r"(df));assert(!(df&0x400)); /* DF clear after memcpy backward */
    /* fastcall InterlockedExchange and ExInterlockedAddLargeStatistic. */
    int32_t (__attribute__((fastcall)) *xchg)(int32_t *,int32_t)=veneer("InterlockedExchange");
    void (__attribute__((fastcall)) *addstat)(int64_t *,uint32_t)=veneer("ExInterlockedAddLargeStatistic");
    int32_t target=5;assert(xchg(&target,-9)==5 && target==-9);
    int64_t stat=0xffffffffll;addstat(&stat,1);assert(stat==0x100000000ll);addstat(&stat,0xffffffffu);assert(stat==0x1ffffffffll);
    /* stdcall trap veneers returning EDX:EAX. */
    int64_t (__attribute__((stdcall)) *allrem)(int64_t,int64_t)=veneer("_allrem");
    uint64_t (__attribute__((stdcall)) *aulldiv)(uint64_t,uint64_t)=veneer("_aulldiv");
    assert(allrem(-1000000000007ll,1000) == -7 && aulldiv(0xffffffffffffffffull,3)==0x5555555555555555ull);
    /* A driver's lookaside list: ExInitializeNPagedLookasideList, the DDK's
     * inline ExAllocateFromNPagedLookasideList (pop, else L.Allocate) and
     * ExFreeToNPagedLookasideList (push below Depth, else L.Free), then
     * ExDeleteNPagedLookasideList through the native loop. */
    void (__attribute__((stdcall)) *init)(void *,void *,void *,uint32_t,uint32_t,uint32_t,uint16_t)=veneer("ExInitializeNPagedLookasideList");
    void (__attribute__((stdcall)) *del)(void *)=veneer("ExDeleteNPagedLookasideList");
    void *(__attribute__((fastcall)) *pop)(void *,void *)=veneer("ExInterlockedPopEntrySList");
    void *(__attribute__((fastcall)) *push)(void *,void *,void *)=veneer("ExInterlockedPushEntrySList");
    uint8_t *list=(uint8_t *)(uintptr_t)ndis_nt_pool(&r,0,76,1);
    init(list,0,0,0,96,0x6c6e7452,0);
    unsigned records=r.allocation_count;
    void *items[6];
    for(unsigned i=0;i<6;i++) {
        void *x=pop(list,list+72);
        if(!x) { void *(__attribute__((stdcall)) *allocate)(uint32_t,uint32_t,uint32_t)=*(void **)(list+40);
                 x=allocate(*(uint32_t *)(list+28),*(uint32_t *)(list+36),*(uint32_t *)(list+32)); }
        assert(x && ndis_nt_allocation_at(&r,(uint32_t)(uintptr_t)x));items[i]=x;
    }
    assert(r.allocation_count==records+6);
    for(unsigned i=0;i<6;i++) {
        if(*(uint16_t *)(list+4)>=*(uint16_t *)(list+8)) { void (__attribute__((stdcall)) *release)(void *)=*(void **)(list+44);release(items[i]); }
        else push(list,items[i],list+72);
    }
    assert(*(uint16_t *)(list+4)==4 && r.allocation_count==records+4); /* Depth 4 kept; two went to ExFreePool */
    del(list);
    assert(*(uint32_t *)list==0 && r.allocation_count==records && ndis_host_live(&h));
    /* A driver's own Free routine is called for each entry, newest first. */
    init(list,0,(void *)driver_free,0,32,1,0);
    uint32_t e1=ndis_nt_pool(&r,0,32,1),e2=ndis_nt_pool(&r,0,32,1);
    push(list,(void *)(uintptr_t)e1,0);push(list,(void *)(uintptr_t)e2,0);
    del(list);assert(freed_count==2 && freed[0]==e2 && freed[1]==e1);
    /* cdecl variadic sprintf reading the caller's real stack. */
    int (*spf)(char *,const char *,...)=veneer("sprintf");
    char out[64];assert(spf(out,"%s-%04x-%I64u","nic",0xbe,0x123456789ull)==19 && !strcmp(out,"nic-00be-4886718345"));
    /* Round 20: i386 cdecl passes a double as 8 bytes at 4-byte alignment. */
    assert(spf(out,"%d %.3f %e|%d",7,-2.5,1e-5,9)==24 && !strcmp(out,"7 -2.500 1.000000e-005|9"));
    /* Round 22 natives: isdigit, memmove, RtlCompareMemory, InterlockedIncrement/Decrement. */
    int (*digit)(int)=veneer("isdigit");
    for(int c=-1;c<256;c++) assert(digit(c)==(c>='0' && c<='9'?4:0));
    void *(*move)(void *,const void *,uint32_t)=veneer("memmove");
    strcpy(b,"0123456789");assert(move(b+3,b,7)==b+3 && !memcmp(b,"0120123456",10));
    uint32_t (__attribute__((stdcall)) *compare)(const void *,const void *,uint32_t)=veneer("RtlCompareMemory");
    assert(compare("abcdef","abcdef",6)==6 && compare("abcdef","abcxef",6)==3 && compare("abcdef","xbcdef",6)==0 &&
           compare("abcdef","abcdex",6)==5 && compare("a","b",0)==0);
    int32_t (__attribute__((fastcall)) *inc)(int32_t *)=veneer("InterlockedIncrement");
    int32_t (__attribute__((fastcall)) *dec)(int32_t *)=veneer("InterlockedDecrement");
    target=0;assert(inc(&target)==1 && inc(&target)==2 && dec(&target)==1 && dec(&target)==0 && dec(&target)==-1 && target==-1);
    target=INT32_MAX;assert(inc(&target)==INT32_MIN);
    int32_t (__attribute__((fastcall)) *cmpxchg)(int32_t *,int32_t,int32_t)=veneer("InterlockedCompareExchange");
    target=5;assert(cmpxchg(&target,9,4)==5 && target==5 && cmpxchg(&target,9,5)==5 && target==9);
    uint64_t (__attribute__((stdcall)) *interrupt_time)(void)=veneer("KeQueryInterruptTime");assert(interrupt_time()==now);
    __asm__ volatile("pushf; pop %0" : "=r"(df));assert(!(df&0x400));
    /* Round 22: IofCallDriver to the PCI PDO with a completion routine run in
     * the caller's context, STATUS_MORE_PROCESSING_REQUIRED, then
     * IofCompleteRequest finishing the IRP (IOSB, event, freed). */
    uint8_t pdo_record[NDIS_NT_DEVICE_OBJECT];uint32_t pdo=ndis_nt_pool(&r,0,NDIS_NT_DEVICE_OBJECT,1);
    ndis_nt_device_object(pdo_record,1,4,0x1000,0);memcpy((void *)(uintptr_t)pdo,pdo_record,sizeof(pdo_record));r.device_pdo=pdo;
    uint8_t *event=(uint8_t *)(uintptr_t)ndis_nt_pool(&r,0,16,2);uint32_t *iosb=(uint32_t *)(uintptr_t)ndis_nt_pool(&r,0,8,3);
    void (__attribute__((stdcall)) *init_event)(void *,uint32_t,uint32_t)=veneer("KeInitializeEvent");init_event(event,0,0);
    uint8_t *(__attribute__((stdcall)) *build)(uint32_t,uint32_t,void *,uint32_t,void *,void *,void *)=veneer("IoBuildSynchronousFsdRequest");
    uint32_t (__attribute__((fastcall)) *call_driver)(uint32_t,void *)=veneer("IofCallDriver");
    void (__attribute__((fastcall)) *complete_request)(void *,uint32_t)=veneer("IofCompleteRequest");
    int context;
    for(unsigned more=0;more<2;more++) {
        uint8_t *irp=build(0x1b,pdo,0,0,0,event,iosb);assert(irp && irp[0x23]==2);
        uint8_t *next=irp+0x70;next[1]=0x09;next[3]=0x40;            /* an unknown minor keeps STATUS_SUCCESS */
        *(uint32_t *)(next+0x1c)=(uint32_t)(uintptr_t)completion;*(uint32_t *)(next+0x20)=(uint32_t)(uintptr_t)&context;
        iosb[0]=iosb[1]=0xffffffffu;completions=0;completion_result=more?0xc0000016u:0;
        assert(call_driver(pdo,irp)==0 && completions==1 && completion_seen[0]==0 &&
               completion_seen[1]==(uint32_t)(uintptr_t)irp && completion_seen[2]==(uint32_t)(uintptr_t)&context);
        if(more) {
            assert(ndis_nt_allocation_at(&r,(uint32_t)(uintptr_t)irp) && iosb[0]==0xffffffffu && irp[0x23]==2);
            complete_request(irp,0);assert(completions==1);
        }
        assert(!ndis_nt_allocation_at(&r,(uint32_t)(uintptr_t)irp) && iosb[0]==0 && iosb[1]==0);
    }
    __asm__ volatile("pushf; pop %0" : "=r"(df));assert(!(df&0x400));
    assert(ndis_host_live(&h) && harness_traps>0);
    printf("PASS i386 round 22 natives (isdigit, memmove, RtlCompareMemory, InterlockedIncrement/Decrement/CompareExchange, KeQueryInterruptTime) and the IRP "
           "completion loop (a completion routine called by IofCallDriver, more processing, IofCompleteRequest)\n");
    printf("PASS i386 NT veneers: shift helpers (486 cases), memcpy/memset/strlen, fastcall XCHG/ADD-ADC, stdcall 64-bit "
           "results, lookaside allocate/free/delete with ExFreePool and a driver Free, variadic sprintf with doubles; %u traps\n",harness_traps);
    return 0;
}
