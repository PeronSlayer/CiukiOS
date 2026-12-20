/* fx-ndis round 24 (lead decision 3): SEH dispatch into the driver's frames
 * (src/kernel/ndis/seh.c) over a model of the host's stack. The test plays
 * the host: when the dispatcher sends it to a routine it checks the call
 * and "returns" through the stub with the routine's EAX.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "src/kernel/ndis/seh.h"
#define BASE 0x100000u
#define STACK_LOW 0x108000u
#define STACK_HIGH 0x10a000u           /* 8 KiB here; the host's dispatch stacks are 12 KiB (round 25) */
#define KERNEL_STACK 12288u            /* KERNEL_STACK_SIZE, native.h NDIS_DISPATCH_STACK_BYTES */
#define TIB 0x101000u
#define EH3 0x7f0000u                  /* the _except_handler3 veneer */
#define CODE 0x400000u
static uint8_t mem[0x10000];
static unsigned writes_refused;
static int rd(void *c,uint32_t a,void *out,uint32_t n)
{ (void)c;if(a<BASE || a-BASE>sizeof(mem) || n>sizeof(mem)-(a-BASE)) return 0;memcpy(out,mem+(a-BASE),n);return 1; }
static int wr(void *c,uint32_t a,const void *in,uint32_t n)
{ (void)c;if(a<BASE || a-BASE>sizeof(mem) || n>sizeof(mem)-(a-BASE)) { writes_refused++;return 0; }memcpy(mem+(a-BASE),in,n);return 1; }
static bool exec(void *c,uint32_t a) { (void)c;return (a>=CODE && a<CODE+0x10000) || (a>=EH3 && a<EH3+32); }
static uint32_t get(uint32_t a) { uint32_t v;assert(rd(0,a,&v,4));return v; }
static void put(uint32_t a,uint32_t v) { assert(wr(0,a,&v,4)); }
static struct ndis_seh seh;
static void reset(void)
{
    memset(mem,0,sizeof(mem));writes_refused=0;
    seh=(struct ndis_seh){.read=rd,.write=wr,.executable=exec,.tib=TIB,.eh3=EH3};
    put(TIB,NDIS_SEH_END);
}
/* An EH3 frame for a function whose EBP is ebp: registration at ebp-0x10,
 * saved ESP at ebp-0x18, scope table of n entries {previous, filter, handler}. */
static uint32_t eh3_frame(uint32_t ebp,uint32_t table,const uint32_t (*entries)[3],unsigned n,uint32_t level,uint32_t saved_esp)
{
    uint32_t reg=ebp-16;
    put(reg,get(TIB));put(reg+4,EH3);put(reg+8,table);put(reg+12,level);put(ebp-24,saved_esp);put(ebp,0xebebebeb);
    for(unsigned i=0;i<n;i++) for(unsigned k=0;k<3;k++) put(table+i*12+k*4,entries[i][k]);
    put(TIB,reg);return reg;
}
static struct ndis_seh_regs fault_at(uint32_t esp,uint32_t eip)
{ return (struct ndis_seh_regs){.eax=1,.ecx=2,.edx=3,.ebx=4,.esp=esp,.ebp=0x1099f0,.esi=6,.edi=7,.eip=eip,.eflags=0x10646}; }
/* The routine returns through the stub: [esp] must be the stub. */
static int give(struct ndis_seh_regs *r,uint32_t result)
{ assert(get(r->esp)==EH3+NDIS_SEH_STUB);r->eip=EH3+NDIS_SEH_STUB_TRAP;return ndis_seh_return(&seh,r,result); }
static void codes(void)
{
    uint32_t code,params[2]={9,9};uint8_t msr[2]={0x0f,0x32},other[2]={0xfa,0};
    assert(ndis_seh_code(0,0,0,0,&code,params)==1 && code==NDIS_SEH_DIVIDE);
    assert(ndis_seh_code(3,0,0,0,&code,params)==1 && code==NDIS_SEH_BREAKPOINT);
    assert(ndis_seh_code(4,0,0,0,&code,params)==1 && code==NDIS_SEH_OVERFLOW);
    assert(ndis_seh_code(6,0,0,0,&code,params)==1 && code==NDIS_SEH_ILLEGAL);
    assert(ndis_seh_code(14,6,0x1234,0,&code,params)==3 && code==NDIS_SEH_ACCESS_VIOLATION && params[0]==1 && params[1]==0x1234);
    assert(ndis_seh_code(14,4,0x88,0,&code,params)==3 && !params[0]);
    assert(ndis_seh_code(13,0,0,msr,&code,params)==1 && code==NDIS_SEH_ACCESS_VIOLATION);
    assert(!ndis_seh_code(13,0,0,other,&code,params) && !ndis_seh_code(5,0,0,0,&code,params) && !ndis_seh_code(17,0,0,0,&code,params) &&
           !ndis_seh_code(12,0,0,0,&code,params) && !ndis_seh_code(10,0,0,0,&code,params));
}
/* __try { fault } __except(filter) { handler }: the filter sees the pointers
 * at [ebp-0x14]; EXECUTE_HANDLER enters the block with the frame's EBP and
 * saved ESP, the try level set to the enclosing one. */
static void simple_except(void)
{
    reset();
    const uint32_t scope[1][3]={{NDIS_SEH_END,CODE+0x100,CODE+0x200}};
    uint32_t ebp=0x109f00,reg=eh3_frame(ebp,0x102000,scope,1,0,ebp-0x40);
    struct ndis_seh_regs r=fault_at(ebp-0x60,CODE+0x50);uint32_t params[2]={0,0x1000};
    assert(ndis_seh_raise(&seh,&r,NDIS_SEH_ACCESS_VIOLATION,2,params,STACK_LOW,STACK_HIGH,1));
    assert(seh.active && r.eip==CODE+0x100 && r.ebp==ebp && !(r.eflags&0x400));
    uint32_t pointers=get(ebp-0x14),record=get(pointers),context=get(pointers+4);
    assert(get(r.esp+4)==pointers && record<ebp-0x60 && context<ebp-0x60 && record+NDIS_SEH_RECORD<=context);
    assert(get(record)==NDIS_SEH_ACCESS_VIOLATION && get(record+12)==CODE+0x50 && get(record+16)==2 && get(record+20)==0 && get(record+24)==0x1000);
    assert(get(context)==0x10007 && get(context+0xb8)==CODE+0x50 && get(context+0xc4)==ebp-0x60 && get(context+0xb0)==1 &&
           get(context+0x9c)==7 && get(context+0xc0)==0x10646);
    assert(give(&r,1)==1 && !seh.active);                                    /* EXCEPTION_EXECUTE_HANDLER */
    assert(r.eip==CODE+0x200 && r.ebp==ebp && r.esp==ebp-0x40 && get(reg+12)==NDIS_SEH_END && get(TIB)==reg);
    assert(seh.handled==1 && seh.dispatched==1 && !writes_refused);
}
/* A newer frame's __finally runs during the global unwind (try level moved
 * first, EBP its frame), its record leaves the chain; a generic handler in
 * between declines the search and is called once while unwinding. */
static void nested_unwind(void)
{
    reset();
    const uint32_t outer_scope[1][3]={{NDIS_SEH_END,CODE+0x100,CODE+0x200}};
    const uint32_t inner_scope[1][3]={{NDIS_SEH_END,0,CODE+0x300}};      /* __try/__finally */
    uint32_t outer_ebp=0x109f00,outer=eh3_frame(outer_ebp,0x102000,outer_scope,1,0,outer_ebp-0x40);
    uint32_t generic=0x109d00;put(generic,get(TIB));put(generic+4,CODE+0x400);put(TIB,generic);
    uint32_t inner_ebp=0x109c00,inner=eh3_frame(inner_ebp,0x102100,inner_scope,1,0,inner_ebp-0x20);
    struct ndis_seh_regs r=fault_at(inner_ebp-0x80,CODE+0x60);
    assert(ndis_seh_raise(&seh,&r,NDIS_SEH_DIVIDE,0,0,STACK_LOW,STACK_HIGH,1));
    /* The inner frame has no filter: the generic handler is asked (record, frame, context, dispatcher). */
    assert(r.eip==CODE+0x400 && get(r.esp+8)==generic && get(get(r.esp+4))==NDIS_SEH_DIVIDE && get(r.esp+16)==seh.area);
    assert(give(&r,1)==1 && r.eip==CODE+0x100 && r.ebp==outer_ebp);         /* ContinueSearch; the outer filter */
    assert(give(&r,1)==1 && r.eip==CODE+0x300 && r.ebp==inner_ebp && get(inner+12)==NDIS_SEH_END); /* inner __finally */
    uint32_t record=get(get(outer_ebp-0x14));assert(get(record+4)&NDIS_SEH_UNWINDING);
    assert(give(&r,0)==1 && r.eip==CODE+0x400 && get(r.esp+8)==generic && get(TIB)==generic);  /* generic, unwinding */
    assert(give(&r,1)==1 && !seh.active && r.eip==CODE+0x200 && r.ebp==outer_ebp && r.esp==outer_ebp-0x40 && get(TIB)==outer);
}
/* The target's own inner __finally (level 1 inside level 0) runs before its
 * __except block; CONTINUE_SEARCH moves to the enclosing level. */
static void target_local_unwind(void)
{
    reset();
    const uint32_t scope[3][3]={{NDIS_SEH_END,CODE+0x100,CODE+0x200},{0,0,CODE+0x300},{1,CODE+0x110,CODE+0x210}};
    uint32_t ebp=0x109f00,reg=eh3_frame(ebp,0x102000,scope,3,2,ebp-0x40);
    struct ndis_seh_regs r=fault_at(ebp-0x60,CODE+0x50);
    assert(ndis_seh_raise(&seh,&r,NDIS_SEH_ILLEGAL,0,0,STACK_LOW,STACK_HIGH,1) && r.eip==CODE+0x110);  /* level 2's filter */
    assert(give(&r,0)==1 && r.eip==CODE+0x100);                                /* CONTINUE_SEARCH: level 1 has none, level 0 */
    assert(give(&r,1)==1 && r.eip==CODE+0x300 && get(reg+12)==0);              /* level 2 skipped, level 1's __finally */
    assert(give(&r,0x55)==1 && !seh.active && r.eip==CODE+0x200 && get(reg+12)==NDIS_SEH_END);
}
/* CONTINUE_EXECUTION resumes from the CONTEXT the filter may have changed;
 * the breakpoint reports and resumes at the int3. */
static void continue_execution(void)
{
    reset();
    const uint32_t scope[1][3]={{NDIS_SEH_END,CODE+0x100,CODE+0x200}};
    uint32_t ebp=0x109f00;eh3_frame(ebp,0x102000,scope,1,0,ebp-0x40);
    struct ndis_seh_regs r=fault_at(ebp-0x60,CODE+0x51);
    assert(ndis_seh_raise(&seh,&r,NDIS_SEH_BREAKPOINT,0,0,STACK_LOW,STACK_HIGH,1));
    uint32_t pointers=get(ebp-0x14),record=get(pointers),context=get(pointers+4);
    assert(get(record+12)==CODE+0x50 && get(record+16)==3 && get(context+0xb8)==CODE+0x50);
    put(context+0xb8,CODE+0x52);put(context+0xb0,0x99);                       /* the filter skips the int3 */
    assert(give(&r,(uint32_t)-1)==1 && !seh.active && r.eip==CODE+0x52 && r.eax==0x99 && r.esp==ebp-0x60 && r.ebp==0x1099f0);
    /* A generic handler's ExceptionContinueExecution resumes the same way. */
    reset();uint32_t generic=0x109d00;put(generic,NDIS_SEH_END);put(generic+4,CODE+0x400);put(TIB,generic);
    r=fault_at(0x109b00,CODE+0x70);assert(ndis_seh_raise(&seh,&r,NDIS_SEH_OVERFLOW,0,0,STACK_LOW,STACK_HIGH,1));
    assert(give(&r,0)==1 && r.eip==CODE+0x70 && r.esp==0x109b00 && r.ecx==2);
}
/* Unhandled and invalid cases quarantine (0). */
static void refusals(unsigned *cases)
{
    const uint32_t scope[1][3]={{NDIS_SEH_END,CODE+0x100,CODE+0x200}};
    struct ndis_seh_regs r;uint32_t ebp=0x109f00;
    reset();r=fault_at(0x109b00,CODE);assert(!ndis_seh_raise(&seh,&r,NDIS_SEH_DIVIDE,0,0,STACK_LOW,STACK_HIGH,1));(*cases)++; /* no frame */
    reset();eh3_frame(ebp,0x102000,scope,1,0,ebp-0x40);r=fault_at(ebp-0x60,CODE);
    assert(ndis_seh_raise(&seh,&r,NDIS_SEH_DIVIDE,0,0,STACK_LOW,STACK_HIGH,1) && !give(&r,0) && !seh.active);(*cases)++; /* searched to the end */
    reset();eh3_frame(ebp,0x102000,scope,1,0,ebp-0x40);r=fault_at(ebp-0x60,CODE);
    assert(ndis_seh_raise(&seh,&r,NDIS_SEH_DIVIDE,0,0,STACK_LOW,STACK_HIGH,1));
    r.eip=0x1234;assert(!ndis_seh_return(&seh,&r,1) && !seh.active);(*cases)++;        /* not the stub */
    assert(!ndis_seh_return(&seh,&r,1));(*cases)++;                                    /* nothing in progress */
    reset();eh3_frame(ebp,0x102000,scope,1,0,ebp-0x40);r=fault_at(ebp-0x60,CODE);
    assert(ndis_seh_raise(&seh,&r,NDIS_SEH_DIVIDE,0,0,STACK_LOW,STACK_HIGH,1));
    assert(!ndis_seh_raise(&seh,&r,NDIS_SEH_DIVIDE,0,0,STACK_LOW,STACK_HIGH,1));(*cases)++; /* nested raise */
    reset();eh3_frame(0x10bf00,0x102000,scope,1,0,0x10bec0);r=fault_at(0x109b00,CODE);  /* frame off the stack */
    assert(!ndis_seh_raise(&seh,&r,NDIS_SEH_DIVIDE,0,0,STACK_LOW,STACK_HIGH,1));(*cases)++;
    reset();eh3_frame(ebp,0x102000,scope,1,0,ebp-0x40);r=fault_at(ebp-0x60,CODE);      /* above a veneer loop of this callback */
    ndis_seh_loop(&seh,ebp-0x30,1,true);assert(!ndis_seh_raise(&seh,&r,NDIS_SEH_DIVIDE,0,0,STACK_LOW,STACK_HIGH,1));(*cases)++;
    ndis_seh_loop(&seh,ebp-0x30,1,false);assert(ndis_seh_raise(&seh,&r,NDIS_SEH_DIVIDE,0,0,STACK_LOW,STACK_HIGH,1));
    reset();eh3_frame(ebp,0x102000,scope,1,0,ebp-0x40);r=fault_at(ebp-0x60,CODE);      /* another callback's loop: ignored */
    ndis_seh_loop(&seh,ebp-0x30,2,true);ndis_seh_loop(&seh,0x1000,1,false);              /* the depth-2 loop ended with its callback */
    assert(!seh.loops && ndis_seh_raise(&seh,&r,NDIS_SEH_DIVIDE,0,0,STACK_LOW,STACK_HIGH,1));
    reset();for(unsigned i=0;i<=NDIS_SEH_LOOPS;i++) ndis_seh_loop(&seh,0x109000+i*16,1,true);
    eh3_frame(ebp,0x102000,scope,1,0,ebp-0x40);r=fault_at(ebp-0x60,CODE);
    assert(seh.loop_overflow && !ndis_seh_raise(&seh,&r,NDIS_SEH_DIVIDE,0,0,STACK_LOW,STACK_HIGH,1));(*cases)++;
    const uint32_t loop_scope[1][3]={{0,CODE+0x100,CODE+0x200}};                       /* enclosing level not outer */
    reset();eh3_frame(ebp,0x102000,loop_scope,1,0,ebp-0x40);r=fault_at(ebp-0x60,CODE);
    assert(!ndis_seh_raise(&seh,&r,NDIS_SEH_DIVIDE,0,0,STACK_LOW,STACK_HIGH,1));(*cases)++;
    reset();uint32_t a=0x109d00,b=0x109c00;put(a,b);put(a+4,CODE+0x400);put(b,a);put(b+4,CODE+0x400);put(TIB,b); /* a cycle */
    r=fault_at(0x109b00,CODE);assert(ndis_seh_raise(&seh,&r,NDIS_SEH_DIVIDE,0,0,STACK_LOW,STACK_HIGH,1) && give(&r,1));
    assert(!give(&r,1) && !seh.active);(*cases)++;
    reset();put(a,NDIS_SEH_END);put(a+4,0x900000);put(TIB,a);r=fault_at(0x109b00,CODE);  /* handler outside the image */
    assert(!ndis_seh_raise(&seh,&r,NDIS_SEH_DIVIDE,0,0,STACK_LOW,STACK_HIGH,1));(*cases)++;
    reset();put(a,NDIS_SEH_END);put(a+4,CODE+0x400);put(TIB,a);r=fault_at(0x109b00,CODE);
    assert(ndis_seh_raise(&seh,&r,NDIS_SEH_DIVIDE,0,0,STACK_LOW,STACK_HIGH,1) && !give(&r,2));(*cases)++; /* ExceptionNestedException */
    reset();eh3_frame(ebp,0x102000,scope,1,0,ebp-0x40);r=fault_at(STACK_LOW+0x200,CODE);  /* no room for the data */
    assert(!ndis_seh_raise(&seh,&r,NDIS_SEH_DIVIDE,0,0,STACK_LOW,STACK_HIGH,1));(*cases)++;
    reset();eh3_frame(ebp,0x102000,scope,1,0,0x200000);r=fault_at(ebp-0x60,CODE);       /* saved ESP off the stack */
    assert(ndis_seh_raise(&seh,&r,NDIS_SEH_DIVIDE,0,0,STACK_LOW,STACK_HIGH,1) && !give(&r,1));(*cases)++;
    /* A filter that never decides: bounded by the call budget (a filter that keeps the level). */
    reset();const uint32_t many[1][3]={{NDIS_SEH_END,CODE+0x100,CODE+0x200}};
    uint32_t chain=NDIS_SEH_END;
    for(int i=299;i>=0;i--) { uint32_t f=0x108900u+(uint32_t)i*16u;put(f,chain);put(f+4,CODE+0x400);chain=f; }
    (void)many;put(TIB,chain);r=fault_at(0x108800,CODE);
    unsigned calls=0;int step=ndis_seh_raise(&seh,&r,NDIS_SEH_DIVIDE,0,0,STACK_LOW,STACK_HIGH,1);
    while(step && seh.active) { calls++;step=give(&r,1); }
    assert(!step && calls<=NDIS_SEH_CALLS);(*cases)++;
    reset();seh.tib=0;r=fault_at(0x109b00,CODE);assert(!ndis_seh_raise(&seh,&r,NDIS_SEH_DIVIDE,0,0,STACK_LOW,STACK_HIGH,1));(*cases)++;
}
/* fx-ndis round 25 (lead decision 3): on a KERNEL_STACK_SIZE dispatch stack
 * a fault 10 KiB deep (a driver within the NT kernel stack, NDIS's own
 * frames included) still has room for the CONTEXT, the record and the filter
 * headroom and reaches its handler; the 4 KiB stacks of round 24 had no room
 * for it 3 KiB deep. */
static void kernel_stack_depth(void)
{
    _Static_assert(KERNEL_STACK-10240u-16u>=NDIS_SEH_AREA+NDIS_SEH_HEADROOM,"a 10 KiB-deep fault fits a 12 KiB stack");
    const uint32_t low=STACK_HIGH-KERNEL_STACK,esp=STACK_HIGH-10240u;
    reset();const uint32_t scope[1][3]={{NDIS_SEH_END,CODE+0x100,CODE+0x200}};
    uint32_t ebp=esp+0x60;eh3_frame(ebp,0x102000,scope,1,0,ebp-0x40);
    struct ndis_seh_regs r=fault_at(esp,CODE+0x50);
    assert(ndis_seh_raise(&seh,&r,NDIS_SEH_DIVIDE,0,0,low,STACK_HIGH,1) && seh.active && r.eip==CODE+0x100);
    assert(seh.context_record>=low+NDIS_SEH_HEADROOM && seh.area>=low+NDIS_SEH_HEADROOM && r.esp<esp);
    assert(give(&r,1)==1 && !seh.active && r.eip==CODE+0x200 && r.ebp==ebp && r.esp==ebp-0x40);
    reset();eh3_frame(ebp,0x102000,scope,1,0,ebp-0x40);r=fault_at(esp,CODE+0x50);
    assert(!ndis_seh_raise(&seh,&r,NDIS_SEH_DIVIDE,0,0,STACK_HIGH-4096u-0x400u,STACK_HIGH,1)); /* round 24's room: none */
}
int main(void)
{
    unsigned cases=0;
    codes();simple_except();kernel_stack_depth();nested_unwind();target_local_unwind();continue_execution();refusals(&cases);
    printf("PASS round 25 SEH on 12 KiB dispatch stacks (a fault 10 KiB deep handled); PASS round 24 SEH dispatch: kernel-mode trap codes, _except_handler3 frames (filters, __finally in the global and local unwind, "
           "__except entry), generic handlers, CONTINUE_EXECUTION from the CONTEXT, %u unhandled/invalid cases quarantined\n",cases);
    return 0;
}
