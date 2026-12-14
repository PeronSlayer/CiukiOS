/* Freestanding H1 preservation gate. Build in the sandbox; run outside it.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/shims.h>
#include <w32/kernel32.h>
#include "../../../sdk/win32/ntdll/protect_trace.c"
extern void *W32API ConvertThreadToFiber(void *);
extern BOOL W32API ConvertFiberToThread(void);
extern void *W32API CreateFiber(DWORD,void(W32API *)(void *),void *);
extern void W32API SwitchToFiber(void *);
extern void W32API DeleteFiber(void *);
static struct w32_teb teb;
static struct ciuki_w32_compat compat={.mask=W32_SHIM_BIT(W32_SH_SECDRV)};
static unsigned records;
static unsigned entries,gaps;
static ULONG last_leave;
void *tail_address;
static LONG call_linux(ULONG number,uintptr_t a,uintptr_t b,uintptr_t c){
    LONG result;__asm__ volatile("int $0x80":"=a"(result):"a"(number),"b"(a),"c"(b),"d"(c):"memory","cc");return result;
}
static W32_NORETURN void end(unsigned code){call_linux(252,code,0,0);for(;;){}}
static void require(int ok,unsigned line){if(!ok)end(line%200+1);}
#define CHECK(c) require(!!(c),__LINE__)
const struct ciuki_w32_compat *w32_shim_current(void){return &compat;}
int32_t w32_ciuki_call(void *p,uint32_t n){
    struct ciuki_w32_diagnostic *a=p;CHECK(n==sizeof(*a)&&a->kind==CIUKI_W32_DIAG_TRACE);
    struct ciuki_w32_trace *r=(void *)a->payload;
    if(r->event==CIUKI_W32_TRACE_LEAVE)last_leave=r->value[7];
    if(r->event==CIUKI_W32_TRACE_ENTER)entries++;
    if(r->event==CIUKI_W32_TRACE_GAP)gaps++;
    __atomic_add_fetch(&records,1,__ATOMIC_RELAXED);a->status=CIUKI_W32_TRACE_ON;NtCurrentTeb()->LastErrorValue=999;return 0;
}
static void *allocate(void *p,ULONG n){
    (void)p;ULONG args[]={0,n,3,0x22,0xffffffffu,0};
    LONG address=call_linux(90,(uintptr_t)args,0,0);CHECK((ULONG)address<0xfffff000u);
    return (void *)(uintptr_t)(ULONG)address;
}
static void release(void *p,void *m,ULONG n){(void)p;CHECK(!call_linux(91,(uintptr_t)m,n,0));}
void *k32_alloc(DWORD n){return allocate(0,n);}
void k32_free(void *p,DWORD n){release(0,p,n);}
void W32API SetLastError(DWORD error){NtCurrentTeb()->LastErrorValue=error;}
void W32API ExitThread(DWORD code){end(code);}
NTSTATUS W32API RtlEnterCriticalSection(RTL_CRITICAL_SECTION *cs){(void)cs;return 0;}
NTSTATUS W32API RtlLeaveCriticalSection(RTL_CRITICAL_SECTION *cs){(void)cs;return 0;}
void *W32API VirtualAlloc(void *p,DWORD n,DWORD type,DWORD prot){(void)p;(void)type;(void)prot;return allocate(0,n);}
BOOL W32API VirtualProtect(void *p,DWORD n,DWORD prot,DWORD *old){
    *old=4;return !call_linux(125,(uintptr_t)p,n,prot==1?0:3);
}
BOOL W32API VirtualFree(void *p,DWORD n,DWORD type){(void)n;(void)type;release(0,p,5*4096);return 1;}
void W32API w32_raise_c(struct w32_exception *r,struct w32_context *c){(void)r;(void)c;end(211);}
void W32API w32_unwind_c(void *a,void *b,struct w32_exception *r,void *v,struct w32_context *c){(void)a;(void)b;(void)r;(void)v;(void)c;end(212);}
static uint64_t W32API standard(ULONG a,ULONG b){teb.LastErrorValue=77;return 0x1122334400000000ULL+a+b;}
static uint64_t caller_clean(ULONG a,ULONG b){teb.LastErrorValue=88;return 0xaabbccdd00000000ULL+a+b;}
static uint64_t __attribute__((fastcall)) register_args(ULONG a,ULONG b){return 0x1234567800000000ULL+a+b;}
static double W32API floating(ULONG a){return (double)a+0.5;}
static ULONG W32API leaf(void){return 23;}
static ULONG W32API native_status(void){return 0xc0000353;}
static ULONG W32API missing_shadow(void){
    stack_state(NtCurrentTeb(),0)->depth=0;
    __atomic_store_n(&trace_state,2,__ATOMIC_RELAXED);
    return 0xabcdef01;
}
/* A real tail jump reuses the incoming return slot. */
__asm__(".text\n.globl trace_tail\ntrace_tail:\n jmp *tail_address\n"
        ".globl trace_flags\ntrace_flags:\n pushfl\n popl %eax\n stc\n ret\n"
        ".globl _start\n_start:\n cld\n andl $-16,%esp\n call trace_test_main\n ud2\n");
extern ULONG W32API trace_tail(void);
extern ULONG W32API trace_flags(void);
static void make(uint8_t *code,struct trace_import *d,void *target,const char *name,unsigned words){
    *d=(struct trace_import){.target=target,.words=words,.known=1,.entry_only=entry_only(name)};
    token(d->module,sizeof(d->module),"kernel32.dll");token(d->symbol,sizeof(d->symbol),name);
    code[0]=0x68;w32_put32(code+1,(ULONG)(uintptr_t)d);code[5]=0xe9;
    extern void w32_trace_entry(void);w32_put32(code+6,(ULONG)((uintptr_t)w32_trace_entry-(uintptr_t)(code+10)));
}
/* Minimal caller-context oracle with the i386 CRT's six saved words.
 * This is test code, not a vendored CRT or an exception implementation. */
void *jump_address;
extern int observed_jump(ULONG *) __attribute__((returns_twice));
extern int save_jump(ULONG *) __attribute__((returns_twice));
extern W32_NORETURN void restore_jump(ULONG *,ULONG);
__asm__(".text\nobserved_jump:\njmp *jump_address\n"
    "save_jump:\nmovl 4(%esp),%edx\n"
    "movl %ebp,0(%edx)\nmovl %ebx,4(%edx)\nmovl %edi,8(%edx)\nmovl %esi,12(%edx)\n"
    "movl %esp,16(%edx)\nmovl (%esp),%eax\nmovl %eax,20(%edx)\nxorl %eax,%eax\nret\n"
    "restore_jump:\nmovl 4(%esp),%edx\nmovl 8(%esp),%eax\n"
    "movl 0(%edx),%ebp\nmovl 4(%edx),%ebx\nmovl 8(%edx),%edi\nmovl 12(%edx),%esi\n"
    "movl 16(%edx),%esp\naddl $4,%esp\njmp *20(%edx)\n");
static void context_gates(void){
    uint8_t *code=allocate(0,4096);struct trace_import d[4];
    for(unsigned n=0;n<4;n++){
        make(code+16*n,&d[n],(void *)save_jump,n&1?"#0007":n&2?"_setjmp3":"_setjmp",1);
        token(d[n].module,sizeof(d[n].module),n&2?"crtdll.dll":"msvcrt.dll");
        d[n].entry_only=entry_only("_setjmp");
    }
    CHECK(!call_linux(125,(uintptr_t)code,4096,5));
    for(volatile unsigned n=0;n<4;n++){
        ULONG env[6];jump_address=code+16*n;
        int answer=observed_jump(env);
        if(!answer){CHECK(return_index(env[5])<0);restore_jump(env,19);}
        CHECK(answer==19&&!stack_state(NtCurrentTeb(),0)->depth);
    }
    release(0,code,4096);
}
static void hot_gates(void){
    uint8_t *code=allocate(0,4096);struct trace_import d[2];
    make(code,&d[0],(void *)w32_copy,"memcpy",3);
    make(code+16,&d[1],(void *)native_status,"NtQueryInformationProcess",0);
    CHECK(!call_linux(125,(uintptr_t)code,4096,5));
    void *(*copy)(void *,const void *,ULONG)=(void *)code;
    ULONG gates=trace_return_count,before=records;
    char source[]="synthetic",dest[sizeof(source)]={0};
    for(unsigned n=0;n<6000;n++)CHECK(copy(dest,source,sizeof(source))==dest&&dest[0]=='s');
    CHECK(trace_return_count==gates&&records==before+6000);
    CHECK(((ULONG(W32API *)(void))(code+16))()==0xc0000353);
    CHECK(last_leave==0xc0000353&&trace_return_count==gates+1);
    release(0,code,4096);
}
static void retained_gates(void){
    uint8_t *code=allocate(0,4096);struct trace_import d[2];
    make(code,&d[0],(void *)standard,"Ordinary",2);
    make(code+16,&d[1],(void *)native_status,"NtQueryInformationProcess",0);
    CHECK(!call_linux(125,(uintptr_t)code,4096,5));
    ULONG before=entries;
    for(unsigned n=0;n<6000;n++)
        CHECK(((uint64_t(W32API *)(ULONG,ULONG))code)(n,5)==0x1122334400000005ULL+n&&teb.LastErrorValue==77);
    CHECK(((ULONG(W32API *)(void))(code+16))()==0xc0000353);
    CHECK(entries==before+6001&&!gaps&&trace_return_count==W32_TRACE_RETURNS);
    release(0,code,4096);
}
static struct w32_teb other_teb;
static struct w32_peb fiber_peb;
static RTL_CRITICAL_SECTION fiber_cs;
static void *root_a,*root_b,*moving_fiber,*outer_address,*switch_address;
static ULONG stage,thread_alive;
extern LONG start_thread(void *,ULONG *);
/* clone's child returns on its supplied stack; the parent keeps its own
 * callee-saved registers. CHILD_CLEARTID provides a real thread join. */
__asm__(".text\nstart_thread:\npushl %ebx\npushl %esi\npushl %edi\npushl %ebp\n"
    "movl 20(%esp),%ecx\nmovl 24(%esp),%edi\nmovl $0x250f00,%ebx\n"
    "xorl %edx,%edx\nxorl %esi,%esi\nmovl $120,%eax\nint $0x80\ntestl %eax,%eax\njnz 1f\n"
    "popl %eax\ncall *%eax\nmovl $1,%eax\nxorl %ebx,%ebx\nint $0x80\nud2\n"
    "1:\npopl %ebp\npopl %edi\npopl %esi\npopl %ebx\nret\n");
static void await(unsigned want){while(__atomic_load_n(&stage,__ATOMIC_ACQUIRE)<want)call_linux(158,0,0,0);}
static ULONG W32API outer_fiber_call(void){
    CHECK(NtCurrentTeb()==&teb);
    ((void(W32API *)(void *))switch_address)(root_a);
    CHECK(NtCurrentTeb()==&other_teb);
    return 0xfeed1234;
}
static void W32API moving(void *arg){
    (void)arg;CHECK(((ULONG(W32API *)(void))outer_address)()==0xfeed1234);
    CHECK(NtCurrentTeb()==&other_teb&&!stack_state(&other_teb,0)->depth);
    __atomic_store_n(&stage,3,__ATOMIC_RELEASE);
    ((void(W32API *)(void *))switch_address)(root_b);end(220);
}
static void thread_b(void){
    uintptr_t sp;__asm__ volatile("movl %%esp,%0":"=r"(sp));
    struct {ULONG entry,base,limit,flags;} segment={0xffffffffu,(ULONG)(uintptr_t)&other_teb,8191,0x41};
    CHECK(!call_linux(243,(uintptr_t)&segment,0,0));uint16_t fs=(segment.entry<<3)|3;
    __asm__ volatile("movw %0,%%fs"::"rm"(fs));other_teb.Tib.Self=&other_teb.Tib;
    other_teb.Tib.StackBase=(void *)((sp+4095)&~4095u);other_teb.Tib.StackLimit=(void *)(sp-32768);
    other_teb.ProcessEnvironmentBlock=&fiber_peb;other_teb.ClientId.UniqueThread=(void *)2;
    root_b=ConvertThreadToFiber(0);CHECK(root_b);
    __atomic_store_n(&stage,1,__ATOMIC_RELEASE);await(2);
    ((void(W32API *)(void *))switch_address)(moving_fiber);
    CHECK(__atomic_load_n(&stage,__ATOMIC_ACQUIRE)==3&&NtCurrentTeb()==&other_teb);
    CHECK(ConvertFiberToThread());
}
static void cross_thread_fiber(void){
    /* No fiber-list mutation overlaps another: the test locks above are
     * deliberately inert; release/acquire hand-offs synchronize the stacks. */
    fiber_peb.FastPebLock=&fiber_cs;teb.ProcessEnvironmentBlock=&fiber_peb;teb.ClientId.UniqueThread=(void *)1;
    root_a=ConvertThreadToFiber(0);CHECK(root_a);
    uint8_t *code=allocate(0,4096);struct trace_import d[2];
    make(code,&d[0],(void *)outer_fiber_call,"CallbackThatSwitchesFibers",0);
    make(code+16,&d[1],(void *)SwitchToFiber,"SwitchToFiber",1);
    CHECK(!call_linux(125,(uintptr_t)code,4096,5));outer_address=code;switch_address=code+16;
    moving_fiber=CreateFiber(16384,moving,0);CHECK(moving_fiber);
    uint8_t *child_stack=allocate(0,65536);*(void **)(child_stack+65536-4)=(void *)thread_b;
    thread_alive=1;CHECK(start_thread(child_stack+65536-4,&thread_alive)>0);await(1);
    ((void(W32API *)(void *))switch_address)(moving_fiber);
    /* F's outer observed return is still pending on A. B resumes exactly
     * that stack, returns through its gateway, and parks F on B's root. */
    __atomic_store_n(&stage,2,__ATOMIC_RELEASE);
    while(__atomic_load_n(&thread_alive,__ATOMIC_ACQUIRE))call_linux(158,0,0,0);
    CHECK(__atomic_load_n(&stage,__ATOMIC_ACQUIRE)==3);
    DeleteFiber(moving_fiber);CHECK(ConvertFiberToThread());
    release(0,child_stack,65536);release(0,code,4096);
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
    CHECK(return_index(context.Eip)<0&&context.Esp>sp-4096&&context.Esp<sp+4096);
    tail_address=code+112;
    void(W32API *tail_capture)(struct w32_context *)=(void *)(code+80);tail_capture(&context);
    CHECK(return_index(context.Eip)<0&&context.Esp>sp-4096&&context.Esp<sp+4096);
    CHECK(!stack_state(&teb,0)->depth&&teb.LastErrorValue==88);
    context_gates();
    hot_gates();
    cross_thread_fiber();
    uint8_t *fallback=allocate(0,4096);struct trace_import lost;
    make(fallback,&lost,(void *)missing_shadow,"MissingShadow",0);
    CHECK(!call_linux(125,(uintptr_t)fallback,4096,5));
    CHECK(((ULONG(W32API *)(void))fallback)()==0xabcdef01);
    release(0,fallback,4096);
    trace_state=1; /* missing_shadow deliberately ended the earlier window */
    retained_gates();
    struct w32_loader l={.services=&services};w32_trace_loader_drop(&l);
    const char message[]="PASS i386 trace: stdcall/cdecl/fastcall, EDX:EAX, x87, DF/EFLAGS, tail calls, setjmp/longjmp name/ordinal and production cross-thread fibers\n";
    call_linux(4,1,(uintptr_t)message,sizeof(message)-1);end(0);
}
