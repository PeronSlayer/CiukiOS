/* XP ProcessDebugPort regression: production native.c, no game inputs. */
/* SPDX-License-Identifier: LGPL-2.1-or-later */
#ifdef W32_NATIVE_GUARD_I386
#define _GNU_SOURCE
#include <signal.h>
#include <ucontext.h>
/* This fixture uses Linux's signal structures and CiukiOS's transport.
 * These unused host macros also have names in the transport ABI. */
#undef _SC_PAGESIZE
#undef _SC_OPEN_MAX
#undef _SC_ARG_MAX
#undef _SC_THREAD_KEYS_MAX
#undef _SC_THREAD_STACK_MIN
#undef SIG_DFL
#undef SIG_IGN
#undef SEGV_MAPERR
#undef ILL_ILLOPC
#undef BUS_ADRALN
#undef FPE_INTDIV
#undef SEGV_ACCERR
#endif
#include <w32/ntdll.h>
#include <ciuki/w32_core.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
_Thread_local struct w32_teb *w32_model_teb;
static void *fault_output;
static ULONG fault_code,application_faults;
/* Synthetic host fault delivery through the production SEH guard/unwind. */
W32_NORETURN void w32_terminate(uint32_t status){(void)status;abort();}
void W32API RtlRaiseException(struct w32_exception *r){(void)r;abort();}
void *w32_copy(void *d,const void *s,uint32_t n){
    if(d==(void *)0x10000 || (d==fault_output&&fault_code)){
        struct w32_exception r={.ExceptionCode=d==(void *)0x10000?0xc0000005:fault_code};
        struct w32_context c={0};
        fault_code=0; /* PAGE_GUARD is cleared before delivering the fault. */
        /* Dispatch directly to real SEH handlers: ASan's fake-stack layout
         * does not preserve the monotone addresses of native i386 frames. */
        struct w32_seh *frame=NtCurrentTeb()->Tib.ExceptionList,*dispatch=0;
        while(frame&&frame!=(void *)~(uintptr_t)0){
            if(frame->Handler(&r,frame,&c,&dispatch)!=ExceptionContinueSearch)abort();
            frame=frame->Prev;
        }
        /* An escaped fault must fail the test, without dereferencing an
         * invalid synthetic address or relying on a host signal handler. */
        return d;
    }
    return memmove(d,s,n);
}
void *w32_fill(void *d,uint8_t v,uint32_t n){return memset(d,v,n);}
uint32_t w32_strlen(const char *s){return (uint32_t)strlen(s);}
WCHAR w32_ansi_decode(uint8_t c){return c;}
void w32_diag(const char *event,const char *module,const char *text){(void)event;(void)module;(void)text;}
int32_t w32_ciuki_call(void *record,uint32_t size){
    struct ciuki_w32_system_args *a=record;
    if(((struct ciuki_w32_header *)record)->operation==W32_VM_PROTECT)abort();
    if(size!=sizeof(*a))return -22;
    if(a->action!=W32_S_PROCESS_BASIC)return -22;
    a->value=54;a->low=53;return 0;
}
extern NTSTATUS W32API NtQueryInformationProcess(void *,ULONG,void *,ULONG,ULONG *);
extern NTSTATUS W32API NtQuerySystemInformation(ULONG,void *,ULONG,ULONG *);
static LONG application_handler(struct w32_exception *r,struct w32_seh *f,
        struct w32_context *c,struct w32_seh **d){
    (void)f;(void)c;(void)d;
    if(!(r->ExceptionFlags&(EXCEPTION_UNWINDING|EXCEPTION_EXIT_UNWIND)))application_faults++;
    return ExceptionContinueSearch;
}
static void guarded_queries(void){
    uintptr_t out[16]={0};ULONG length=0;
    struct w32_seh outer={.Prev=(void *)~(uintptr_t)0,.Handler=application_handler};
    NtCurrentTeb()->Tib.ExceptionList=&outer;NtCurrentTeb()->LastErrorValue=71;
    const ULONG faults[]={0x80000001,0xc0000006,0xc0000005};
    /* Pointer/scalar native outputs, ReturnLength and the system query all
     * use the same production store helper. Real page delivery is an i386
     * lead gate; these faults traverse production SEH handlers and unwind. */
    const ULONG kinds[]={7,30,31};
    for(unsigned f=0;f<3;f++)for(unsigned k=0;k<3;k++)for(unsigned returned=0;returned<2;returned++){
        ULONG bytes=kinds[k]==31?4:sizeof(uintptr_t);
        fault_output=returned?(void *)&length:(void *)out;fault_code=faults[f];
        NTSTATUS status=NtQueryInformationProcess((void *)(intptr_t)-1,kinds[k],out,bytes,&length);
        if(status!=(NTSTATUS)faults[f]||application_faults||NtCurrentTeb()->Tib.ExceptionList!=&outer||
           NtCurrentTeb()->LastErrorValue!=71){
            fprintf(stderr,"R15 process guard: class=%u returned=%u status=%08x app=%u\n",
                kinds[k],returned,(unsigned)status,application_faults);exit(4);
        }
        status=NtQueryInformationProcess((void *)(intptr_t)-1,kinds[k],out,bytes,&length);
        if(status!=(kinds[k]==30?(NTSTATUS)0xc0000353:0))exit(5);
    }
    for(unsigned f=0;f<3;f++)for(unsigned returned=0;returned<2;returned++){
        fault_output=returned?(void *)&length:(void *)out;fault_code=faults[f];
        NTSTATUS status=NtQuerySystemInformation(35,out,2,&length);
        if(status!=(NTSTATUS)faults[f]||application_faults||NtCurrentTeb()->Tib.ExceptionList!=&outer||
           NtCurrentTeb()->LastErrorValue!=71)exit(6);
        if(NtQuerySystemInformation(35,out,2,&length)||length!=2)exit(7);
    }
    NtCurrentTeb()->Tib.ExceptionList=outer.Prev;
    puts("PASS R15 native output faults: guard/in-page/access statuses, process/system outputs and ReturnLength, no caller dispatch, one-shot retry");
}
#ifdef W32_NATIVE_GUARD_I386
/* Outside-sandbox i386 gate: real faulting instructions through the full
 * production dispatcher, with a signal bridge supplying Windows' one-shot
 * guard status. Linux itself has no PAGE_GUARD protection modifier. */
void *mmap(void *,size_t,int,int,int,long);
int mprotect(void *,size_t,int);
int munmap(void *,size_t);
const struct w32_services *w32_get_services(void){return 0;}
int w32_ldr_resource_write(uintptr_t p){(void)p;return 0;}
void w32_report_exception(struct w32_exception *r,struct w32_context *c){(void)r;(void)c;abort();}
static void *guard_page;
static unsigned hardware_faults;
static ULONG page_status=0x80000001;
extern NTSTATUS W32API NtProtectVirtualMemory(void *,void **,ULONG *,ULONG,ULONG *);
static void guard_signal(int signal,siginfo_t *info,void *context){
    (void)signal;
    if((uintptr_t)info->si_addr-(uintptr_t)guard_page>=4096||mprotect(guard_page,4096,3))abort();
    hardware_faults++;
    ucontext_t *uc=context;
    struct w32_exception r={.ExceptionCode=page_status,.NumberParameters=2,
        .ExceptionAddress=(void *)(uintptr_t)uc->uc_mcontext.gregs[REG_EIP],
        .ExceptionInformation={1,(ULONG)(uintptr_t)info->si_addr}};
    struct w32_context c={.Eip=uc->uc_mcontext.gregs[REG_EIP],.Esp=uc->uc_mcontext.gregs[REG_ESP],
        .Ebp=uc->uc_mcontext.gregs[REG_EBP]};
    KiUserExceptionDispatcher(&r,&c);
    abort();
}
static void hardware_guards(void){
    struct sigaction action={.sa_sigaction=guard_signal,.sa_flags=SA_SIGINFO|SA_NODEFER};
    if(sigemptyset(&action.sa_mask)||sigaction(SIGSEGV,&action,0))abort();
    guard_page=mmap(0,4096,3,0x22,-1,0);if(guard_page==(void *)-1)abort();
    struct w32_seh outer={.Prev=(void *)~(uintptr_t)0,.Handler=application_handler};
    NtCurrentTeb()->Tib.ExceptionList=&outer;fault_output=0;fault_code=0;
    uintptr_t out=0;ULONG length=0;
    for(unsigned system=0;system<2;system++)for(unsigned returned=0;returned<2;returned++){
        void *buffer=returned?(void *)&out:guard_page;
        ULONG *result=returned?guard_page:&length;
        if(mprotect(guard_page,4096,0))abort();
        NTSTATUS status=system?NtQuerySystemInformation(35,buffer,2,result):
            NtQueryInformationProcess((void *)(intptr_t)-1,7,buffer,sizeof(out),result);
        if(status!=(NTSTATUS)0x80000001||application_faults||NtCurrentTeb()->Tib.ExceptionList!=&outer)abort();
        status=system?NtQuerySystemInformation(35,buffer,2,result):
            NtQueryInformationProcess((void *)(intptr_t)-1,7,buffer,sizeof(out),result);
        if(status)abort();
    }
    if(hardware_faults!=4)abort();
    /* A real read succeeds on each of these pages. Only the preflight
     * store can raise the access violation before the VM request. */
    page_status=0xc0000005;
    for(unsigned i=0;i<3;i++){
        void *base=(void *)0x600123;
        ULONG bytes=4096,old=0xfeed;
        void **b=i==0?guard_page:&base;
        ULONG *n=i==1?guard_page:&bytes,*o=i==2?guard_page:&old;
        *b=base;*n=bytes;*o=old;
        if(mprotect(guard_page,4096,1))abort();
        NTSTATUS status=NtProtectVirtualMemory((void *)-1,b,n,2,o);
        if(status!=(NTSTATUS)page_status||hardware_faults!=5+i||application_faults||
           *b!=(void *)0x600123||*n!=4096||*o!=0xfeed||NtCurrentTeb()->Tib.ExceptionList!=&outer)abort();
    }
    if(munmap(guard_page,4096))abort();
    NtCurrentTeb()->Tib.ExceptionList=outer.Prev;
    puts("PASS R15 i386 native query guard: actual page faults, production dispatcher/unwind, no application handler, second call succeeds");
    puts("PASS XP i386 NtProtectVirtualMemory read-only base, size and old before VM call");
}
#endif
int main(void){
    struct w32_teb teb={0};w32_model_teb=&teb;
    uintptr_t port=0xdeadbeef;ULONG length=0xfeed;
    NTSTATUS status=NtQueryInformationProcess((void *)(intptr_t)-1,7,&port,sizeof(port),&length);
    if(status||port||length!=sizeof(port)){
        fprintf(stderr,"ProcessDebugPort: status=%08x port=%lx length=%u\n",(unsigned)status,(unsigned long)port,length);return 1;
    }
    teb.Tib.StackLimit=0;teb.Tib.StackBase=(void *)~(uintptr_t)0;
    struct w32_seh *before=teb.Tib.ExceptionList;
    status=NtQueryInformationProcess((void *)(intptr_t)-1,7,(void *)0x10000,sizeof(port),&length);
    if(status!=(NTSTATUS)0xc0000005||teb.Tib.ExceptionList!=before)return 2;
    status=NtQueryInformationProcess((void *)(intptr_t)-1,7,&port,sizeof(port),(ULONG *)0x10000);
    if(status!=(NTSTATUS)0xc0000005||teb.Tib.ExceptionList!=before)return 3;
    puts("PASS R14 ProcessDebugPort: XP success, zero port and exact length");
    /* R17: two BOOLEANs, no DWORD padding, including oversized buffers.
     * This was already correct before R17; retain it as an audit oracle. */
    for(unsigned bytes=0;bytes<=4;bytes++){
        uint8_t kernel_debugger[6];memset(kernel_debugger,0xa5,sizeof(kernel_debugger));
        length=0xfeed;teb.LastErrorValue=71;
        status=NtQuerySystemInformation(0x23,kernel_debugger+1,bytes,&length);
        if(status!=(bytes<2?(NTSTATUS)0xc0000004:0)||length!=2||
            kernel_debugger[0]!=0xa5||kernel_debugger[3]!=0xa5||kernel_debugger[4]!=0xa5||
            kernel_debugger[5]!=0xa5||teb.LastErrorValue!=71)return 8;
        if(bytes>=2?(kernel_debugger[1]!=0||kernel_debugger[2]!=1):
            (kernel_debugger[1]!=0xa5||kernel_debugger[2]!=0xa5))return 9;
    }
    if(NtQuerySystemInformation(0x23,0,2,&length)!=(NTSTATUS)0xc0000005||length!=2)return 10;
    puts("PASS R17 SystemKernelDebuggerInformation: BOOLEAN 00/01, ReturnLength 2, short/oversized buffers and canaries");
    guarded_queries();
#ifdef W32_NATIVE_GUARD_I386
    hardware_guards();
#endif
    return 0;
}
