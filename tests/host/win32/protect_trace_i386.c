/* Freestanding H1 preservation gate. Build in the sandbox; run outside it.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/shims.h>
#include "../../../sdk/win32/ntdll/protect_trace.c"
static struct w32_teb teb;
static struct ciuki_w32_compat compat={.mask=W32_SHIM_BIT(W32_SH_SECDRV)};
static _Alignas(16) uint8_t frames[TRACE_DEPTH*sizeof(struct trace_call)];
static unsigned records;
void *tail_address;
static LONG call_linux(ULONG number,uintptr_t a,uintptr_t b,uintptr_t c){
    LONG result;__asm__ volatile("int $0x80":"=a"(result):"a"(number),"b"(a),"c"(b),"d"(c):"memory","cc");return result;
}
static W32_NORETURN void end(unsigned code){call_linux(1,code,0,0);for(;;){}}
static void require(int ok,unsigned line){if(!ok)end(line%200+1);}
#define CHECK(c) require(!!(c),__LINE__)
const struct ciuki_w32_compat *w32_shim_current(void){return &compat;}
int32_t w32_ciuki_call(void *p,uint32_t n){
    struct ciuki_w32_diagnostic *a=p;CHECK(n==sizeof(*a)&&a->kind==CIUKI_W32_DIAG_TRACE);
    records++;a->status=CIUKI_W32_TRACE_ON;teb.LastErrorValue=999;return 0;
}
static void *allocate(void *p,ULONG n){(void)p;CHECK(n==sizeof(frames));return frames;}
static void release(void *p,void *m,ULONG n){(void)p;(void)m;(void)n;}
void W32API w32_raise_c(struct w32_exception *r,struct w32_context *c){(void)r;(void)c;end(211);}
void W32API w32_unwind_c(void *a,void *b,struct w32_exception *r,void *v,struct w32_context *c){(void)a;(void)b;(void)r;(void)v;(void)c;end(212);}
static uint64_t W32API standard(ULONG a,ULONG b){teb.LastErrorValue=77;return 0x1122334400000000ULL+a+b;}
static uint64_t caller_clean(ULONG a,ULONG b){teb.LastErrorValue=88;return 0xaabbccdd00000000ULL+a+b;}
static uint64_t __attribute__((fastcall)) register_args(ULONG a,ULONG b){return 0x1234567800000000ULL+a+b;}
static double W32API floating(ULONG a){return (double)a+0.5;}
static ULONG W32API leaf(void){return 23;}
/* A real tail jump reuses the incoming return slot. */
__asm__(".text\n.globl trace_tail\ntrace_tail:\n jmp *tail_address\n"
        ".globl trace_flags\ntrace_flags:\n pushfl\n popl %eax\n stc\n ret\n"
        ".globl _start\n_start:\n cld\n andl $-16,%esp\n call trace_test_main\n ud2\n");
extern ULONG W32API trace_tail(void);
extern ULONG W32API trace_flags(void);
static void make(uint8_t *code,struct trace_import *d,void *target,const char *name,unsigned words){
    *d=(struct trace_import){.target=target,.words=words,.known=1};
    token(d->module,sizeof(d->module),"kernel32.dll");token(d->symbol,sizeof(d->symbol),name);
    code[0]=0x68;w32_put32(code+1,(ULONG)(uintptr_t)d);code[5]=0xe9;
    extern void w32_trace_entry(void);w32_put32(code+6,(ULONG)((uintptr_t)w32_trace_entry-(uintptr_t)(code+10)));
}
void trace_test_main(void){
    static const struct w32_services services={.alloc=allocate,.free=release};w32_set_services(&services);
    struct {ULONG entry,base,limit,flags;} segment={0xffffffffu,(ULONG)(uintptr_t)&teb,8191,0x41};
    CHECK(!call_linux(243,(uintptr_t)&segment,0,0));uint16_t fs=(segment.entry<<3)|3;
    __asm__ volatile("movw %0,%%fs"::"rm"(fs));teb.Tib.Self=&teb.Tib;
    uintptr_t sp;__asm__ volatile("movl %%esp,%0":"=r"(sp));
    teb.Tib.StackLimit=(void *)(sp-1024*1024);teb.Tib.StackBase=(void *)0xffffe000u;
    ULONG map_args[]={0,4096,3,0x22,0xffffffffu,0};
    LONG address=call_linux(90,(uintptr_t)map_args,0,0);CHECK((ULONG)address<0xfffff000u);
    uint8_t *code=(void *)(uintptr_t)(ULONG)address;
    struct trace_import d[8];
    make(code,&d[0],(void *)standard,"Standard",2);
    make(code+16,&d[1],(void *)caller_clean,"CallerClean",2);
    make(code+32,&d[2],(void *)register_args,"Registers",0);
    make(code+48,&d[3],(void *)floating,"Float",1);
    make(code+64,&d[4],(void *)leaf,"Leaf",0);
    make(code+80,&d[5],(void *)trace_tail,"Tail",0);tail_address=code+64;
    make(code+96,&d[6],(void *)trace_flags,"Flags",0);
    make(code+112,&d[7],(void *)RtlCaptureContext,"RtlCaptureContext",1);
    CHECK(!call_linux(125,(uintptr_t)code,4096,5));
    teb.LastErrorValue=12;w32_trace_begin();CHECK(records==1&&teb.LastErrorValue==12);
    uint64_t(W32API *s)(ULONG,ULONG)=(void *)code;
    CHECK(s(3,5)==0x1122334400000008ULL&&teb.LastErrorValue==77);
    uint64_t(*c)(ULONG,ULONG)=(void *)(code+16);CHECK(c(4,6)==0xaabbccdd0000000aULL&&teb.LastErrorValue==88);
    uint64_t(__attribute__((fastcall))*f)(ULONG,ULONG)=(void *)(code+32);CHECK(f(7,8)==0x123456780000000fULL);
    double(W32API *x)(ULONG)=(void *)(code+48);CHECK(x(19)==19.5);
    ULONG(W32API *tail)(void)=(void *)(code+80);CHECK(tail()==23);
    ULONG seen,flags;void *flag_entry=code+96;
    __asm__ volatile("std;call *%2;pushfl;popl %1;cld":"=a"(seen),"=r"(flags):"r"(flag_entry):"ecx","edx","memory","cc");
    CHECK((seen&0x400)&&(flags&0x401)==0x401);
    struct w32_context context;
    void(W32API *capture)(struct w32_context *)=(void *)(code+112);capture(&context);
    CHECK(context.Eip!=(ULONG)return_pc()&&context.Esp>sp-4096&&context.Esp<sp+4096);
    tail_address=code+112;
    void(W32API *tail_capture)(struct w32_context *)=(void *)(code+80);tail_capture(&context);
    CHECK(context.Eip!=(ULONG)return_pc()&&context.Esp>sp-4096&&context.Esp<sp+4096);
    CHECK(!thread_state(&teb,0)->depth&&teb.LastErrorValue==88);
    const char message[]="PASS i386 trace: stdcall/cdecl/fastcall, EDX:EAX, x87, DF/EFLAGS, tail calls and original captured caller\n";
    call_linux(4,1,(uintptr_t)message,sizeof(message)-1);end(0);
}
