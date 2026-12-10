/* Native H0 execution of the production observer; no i386 execution claim.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include <w32/shims.h>
#include "../../../sdk/win32/ntdll/protect_trace.c"
_Thread_local struct w32_teb *w32_model_teb;
static struct ciuki_w32_compat compat;
static struct ciuki_w32_trace records[10000];
static unsigned record_count,allocations,maps,protects,walks,fail_alloc,fail_protect;
static ULONG last_status=CIUKI_W32_TRACE_ON;
static struct pe_import imports[3];
static const struct w32_services services;
const struct ciuki_w32_compat *w32_shim_current(void){return &compat;}
const struct w32_services *w32_get_services(void){return &services;}
int32_t w32_ciuki_call(void *record,uint32_t bytes){
    struct ciuki_w32_diagnostic *a=record;
    assert(bytes==sizeof(*a)&&a->kind==CIUKI_W32_DIAG_TRACE);
    assert(record_count<sizeof(records)/sizeof(records[0]));
    memcpy(&records[record_count++],a->payload,sizeof(struct ciuki_w32_trace));
    a->status=last_status;NtCurrentTeb()->LastErrorValue=999;return 0;
}
static void *allocate(void *p,uint32_t n){(void)p;if(fail_alloc)return 0;void *m=calloc(1,n);assert(m);allocations++;return m;}
static void release(void *p,void *m,uint32_t n){(void)p;(void)n;assert(m&&allocations);allocations--;free(m);}
static void *map(void *p,uint32_t a,uint32_t n,int exact){(void)p;assert(!a&&!exact);maps++;return calloc(1,n);}
static void unmap(void *p,void *m,uint32_t n){(void)p;(void)n;assert(m&&maps);maps--;free(m);}
static int protect(void *p,void *m,uint32_t n,uint32_t prot){(void)p;(void)m;(void)n;assert(prot==5);protects++;return !fail_protect;}
static const struct w32_services services={.alloc=allocate,.free=release,.map=map,.protect=protect,.unmap=unmap};
int pe_walk_imports(struct pe_image *p,void *opaque,pe_import_fn descriptor,pe_import_fn symbol){
    (void)descriptor;walks++;
    /* A real OFT=0 image has names only BEFORE binding. Catch a second
     * metadata walk after the loader overwrote the IAT with true targets. */
    assert(w32_u32(p->image+imports[0].iat)==0x200);
    for(unsigned n=0;n<3;n++)if(symbol&&!symbol(opaque,&imports[n]))return 0;
    return 1;
}
static void reset(void){
    for(unsigned n=0;n<TRACE_THREADS;n++)if(trace_threads[n].teb)w32_trace_thread_drop((void *)trace_threads[n].teb);
    assert(!allocations&&!maps&&!trace_groups);
    compat=(struct ciuki_w32_compat){0};trace_state=trace_serial=trace_lost=trace_import_count=0;
    record_count=walks=protects=fail_alloc=fail_protect=0;last_status=CIUKI_W32_TRACE_ON;
}
static void import_metadata(void){
    struct w32_loader l={.services=&services};
    uint8_t image[1024]={0};
    struct w32_module m={.pe={.image=image,.size=sizeof(image)}};
    struct w32_module dep={.pe={.image=(void *)0x500000,.size=0x1000,.section_count=1,
        .sections={{.rva=0x100,.span=0x100,.flags=0x20000000}}}};
    l.modules=&m;m.next=&dep;
    imports[0]=(struct pe_import){.module="kernel32.dll",.name="GetTickCount",.iat=0x40};
    imports[1]=(struct pe_import){.module="ntdll.dll",.name="RtlCaptureContext",.iat=0x44};
    imports[2]=(struct pe_import){.module="private.tmp",.ordinal=12,.iat=0x48};
    w32_put32(image+0x40,0x200);
    w32_trace_imports(&l,&m);assert(!walks&&!allocations&&!maps); /* zero observer work unshimmed */
    compat.mask=W32_SHIM_BIT(W32_SH_SECDRV);
    w32_trace_imports(&l,&m);assert(walks==2&&allocations==1&&maps==1&&!protects);
    assert(w32_u32(image+0x40)==0x200&&trace_groups->imports[0].known);
    assert(!trace_groups->imports[0].words&&!strcmp(trace_groups->imports[2].symbol,"#000c"));
    /* Ordinary callable target, another callable target, then DATA. */
    w32_put32(image+0x40,0x500100);w32_put32(image+0x44,0x500110);w32_put32(image+0x48,0x500900);
    w32_trace_bound(&l,&m);assert(walks==2&&protects==1);
    assert(w32_u32(image+0x40)==(ULONG)(uintptr_t)trace_groups->code);
    assert(w32_u32(image+0x44)==(ULONG)(uintptr_t)((uint8_t *)trace_groups->code+16));
    assert(w32_u32(image+0x48)==0x500900); /* no thunk for data exports */
    assert(trace_groups->imports[0].target==(void *)0x500100);
    w32_trace_drop(&l,&m);assert(!allocations&&!maps&&!trace_import_count);
    w32_put32(image+0x40,0x200);w32_trace_imports(&l,&m);fail_protect=1;
    w32_put32(image+0x40,0x500100);w32_trace_bound(&l,&m);
    assert(w32_u32(image+0x40)==0x500100&&!trace_groups&&!allocations&&!maps&&trace_lost==1);
    w32_put32(image+0x40,0x200);w32_trace_begin();fail_alloc=1;
    w32_trace_imports(&l,&m);
    assert(records[record_count-1].event==CIUKI_W32_TRACE_GAP&&records[record_count-1].value[0]==1);
    assert(w32_u32(image+0x40)==0x200&&!allocations&&!maps&&!l.error.code);
    reset();puts("PASS IAT metadata: secdrv-only, pre-bind OFT=0, RX before publish, data imports, failure rollback and release");
}
static void enter(struct trace_regs *r,struct trace_import *d,uintptr_t ret){
    r->target=(uintptr_t)d;r->ret=ret;w32_trace_enter_c(r);assert(r->target==(uintptr_t)d->target);
}
static void calls(void){
    struct {struct trace_regs r;uintptr_t args[4];} stack[TRACE_DEPTH+2];
    memset(stack,0,sizeof(stack));
    struct w32_teb teb={0};w32_model_teb=&teb;
    teb.Tib.StackLimit=stack;teb.Tib.StackBase=stack+TRACE_DEPTH+2;
    struct trace_import d={.target=(void *)0x400100,.words=4,.known=1,.module="kernel32.dll",.symbol="CreateFileA"};
    struct trace_regs *r=&stack[10].r;
    stack[10].args[0]=0x11223344;stack[10].args[1]=0x55667788; /* pointers only; deliberately unreadable */
    teb.LastErrorValue=77;
    enter(r,&d,0x400200);assert(r->ret==0x400200&&!record_count&&!allocations);
    w32_trace_begin();assert(!record_count); /* unshimmed even if explicitly requested */
    compat.mask=W32_SHIM_BIT(W32_SH_VERSION);w32_trace_begin();assert(!record_count&&!allocations);
    compat.mask=W32_SHIM_BIT(W32_SH_SECDRV);w32_trace_begin();assert(record_count==1&&teb.LastErrorValue==77);
    w32_trace_begin();assert(record_count==1);
    r->cx=9;r->dx=10;r->ax=11;r->flags=0x607;
    enter(r,&d,0x400200);assert(r->ret==0x1234&&teb.LastErrorValue==77&&r->cx==9&&r->flags==0x607);
    assert(record_count==2&&records[1].value[4]==15&&records[1].value[0]==0x11223344&&records[1].value[1]==0x55667788);
    teb.LastErrorValue=123;r->ax=0xdeadbeef;r->dx=0xcafefeed;
    w32_trace_leave_c(r);assert(r->target==0x400200&&teb.LastErrorValue==123);
    assert(records[2].event==CIUKI_W32_TRACE_LEAVE&&records[2].id==records[1].id&&
        records[2].value[7]==0xdeadbeef&&records[2].value[8]==0xcafefeed&&records[2].value[9]==123);
    /* A no-argument API must not disclose the caller's adjacent buffer. */
    d.words=0;strcpy(d.symbol,"GetTickCount");
    memcpy(stack[10].args,"PRIVATE_BUFFER_CONTENT",22);
    enter(r,&d,0x400201);assert(!records[3].value[4]&&!records[3].value[0]);
    w32_trace_leave_c(r);
    strcpy(d.symbol,"RtlCaptureContext");enter(r,&d,0x400202);
    assert(r->ret==0x400202&&records[record_count-1].value[13]==1&&!thread_state(&teb,0)->depth);
    strcpy(d.symbol,"TailContext");enter(r,&d,0x400202);
    strcpy(d.symbol,"RtlCaptureContext");enter(r,&d,0x1234);
    assert(r->ret==0x400202&&!thread_state(&teb,0)->depth);
    strcpy(d.symbol,"GetTickCount");
    /* Nested return and nonlocal unwind pruning. Stack grows down. */
    enter(&stack[20].r,&d,0x400220);enter(&stack[19].r,&d,0x400219);
    assert(thread_state(&teb,0)->depth==2);
    w32_trace_leave_c(&stack[19].r);assert(stack[19].r.target==0x400219);
    w32_trace_leave_c(&stack[20].r);assert(stack[20].r.target==0x400220);
    enter(&stack[20].r,&d,0x400220);enter(&stack[20].r,&d,0x1234);
    assert(thread_state(&teb,0)->depth==2);
    w32_trace_leave_c(&stack[20].r);assert(stack[20].r.target==0x1234);
    w32_trace_leave_c(&stack[20].r);assert(stack[20].r.target==0x400220&&!thread_state(&teb,0)->depth);
    enter(&stack[20].r,&d,0x400220);enter(&stack[19].r,&d,0x400219);
    enter(&stack[21].r,&d,0x400221);assert(thread_state(&teb,0)->depth==1);
    w32_trace_leave_c(&stack[21].r);assert(stack[21].r.target==0x400221);
    /* A suspended fiber's return cannot be consumed by another stack. */
    enter(&stack[20].r,&d,0x400220);
    void *base=teb.Tib.StackBase;teb.Tib.StackBase=(void *)((uintptr_t)base+4096);
    enter(&stack[19].r,&d,0x400219);teb.Tib.StackBase=base;
    w32_trace_leave_c(&stack[20].r);assert(stack[20].r.target==0x400220);
    teb.Tib.StackBase=(void *)((uintptr_t)base+4096);
    w32_trace_leave_c(&stack[19].r);assert(stack[19].r.target==0x400219);teb.Tib.StackBase=base;
    for(unsigned n=TRACE_DEPTH+1;n>1;n--)enter(&stack[n].r,&d,0x400000+n);
    assert(thread_state(&teb,0)->depth==TRACE_DEPTH);
    enter(&stack[1].r,&d,0x400001);assert(stack[1].r.ret==0x400001&&records[record_count-1].event==CIUKI_W32_TRACE_GAP);
    for(unsigned n=2;n<TRACE_DEPTH+2;n++)w32_trace_leave_c(&stack[n].r);
    assert(!thread_state(&teb,0)->depth);
    /* When the kernel says OFF, an outstanding return still restores its
     * caller, and later calls do not allocate or issue trace syscalls. */
    enter(r,&d,0x400200);last_status=CIUKI_W32_TRACE_OFF;
    w32_trace_leave_c(r);assert(!w32_trace_active()&&r->target==0x400200);
    unsigned count=record_count;enter(r,&d,0x400200);assert(r->ret==0x400200&&record_count==count);
    w32_trace_begin();assert(record_count==count);
    w32_trace_thread_drop(&teb);assert(!allocations);
    reset();
    compat.mask=W32_SHIM_BIT(W32_SH_SECDRV);w32_trace_begin();
    strcpy(d.module,"user32.dll");strcpy(d.symbol,"MessageBoxA");
    enter(r,&d,0x400200);assert(record_count==3&&records[2].event==CIUKI_W32_TRACE_END&&!w32_trace_active());
    assert(r->ret==0x400200&&!thread_state(&teb,0)->depth&&record_count==3);
    w32_trace_thread_drop(&teb);reset();
    compat.mask=W32_SHIM_BIT(W32_SH_SECDRV);w32_trace_begin();
    strcpy(d.module,"kernel32.dll");strcpy(d.symbol,"GetTickCount");
    enter(r,&d,0x400200);assert(allocations==1);
    /* A reused TEB belongs to a new kernel-assigned thread identity. Old
     * pending returns must never be attached to its new call stack. */
    teb.ClientId.UniqueThread=(void *)2;
    assert(!thread_state(&teb,0)->depth&&!allocations);
    enter(r,&d,0x400201);w32_trace_leave_c(r);assert(r->target==0x400201);
    struct w32_loader l={.services=&services};w32_trace_loader_drop(&l);assert(!allocations);
    reset();
    puts("PASS numeric calls: state/last-error preservation, known arity, paired returns, unwind/fibers, hard depth and permanent stop");
}
static int extra_context;
static LONG handler(struct w32_exception *r,struct w32_seh *f,struct w32_context *c,struct w32_seh **dispatch){
    (void)r;(void)f;(void)dispatch;c->Eip+=2;c->EFlags^=0x100;c->Eax=7;c->Dr7=0x400;
    if(extra_context){c->SegFs=0x40;c->FloatSave.ControlWord^=1;c->ExtendedRegisters[0]^=1;}
    return ExceptionContinueExecution;
}
static void exceptions(void){
    struct w32_teb teb={0};w32_model_teb=&teb;
    struct w32_seh frame={(void *)~(uintptr_t)0,handler};
    teb.Tib.StackLimit=&frame;teb.Tib.StackBase=&frame+1;teb.Tib.ExceptionList=&frame;
    compat.mask=W32_SHIM_BIT(W32_SH_SECDRV);w32_trace_begin();
    struct w32_exception r={.ExceptionCode=0x80000004,.ExceptionAddress=(void *)0x400100};
    struct w32_context c={.Eip=0x400100,.EFlags=0x202};
    assert(!w32_dispatch_exception(&r,&c)&&c.Eip==0x400102&&c.Eax==7&&c.EFlags==0x302);
    assert(record_count==4&&records[1].event==CIUKI_W32_TRACE_EXCEPTION&&records[2].event==CIUKI_W32_TRACE_HANDLER&&records[3].event==CIUKI_W32_TRACE_RESULT);
    assert(records[2].value[4]==ExceptionContinueExecution&&records[2].value[5]==((1u<<16)|(1u<<14)|(1u<<8)|1));
    assert(records[2].value[2]==0x400102&&records[2].value[6]==7&&records[2].value[14]==0x302&&records[2].value[20]==0x400);
    extra_context=1;unsigned at=record_count;
    memcpy(c.ExtendedRegisters,"PRIVATE_EXTENDED_BUFFER",24);
    assert(!w32_dispatch_exception(&r,&c)&&record_count==at+5);
    assert(records[at+2].event==CIUKI_W32_TRACE_CONTEXT&&records[at+2].value[5]==0xd0);
    assert(records[at+2].value[10]==0x40&&records[at+2].value[18]!=records[at+2].value[19]&&records[at+2].value[20]!=records[at+2].value[21]);
    for(unsigned n=0;n+24<record_count*sizeof(records[0]);n++)
        assert(memcmp((const uint8_t *)records+n,"PRIVATE_EXTENDED_BUFFER",24));
    extra_context=0;
    teb.Tib.ExceptionList=(void *)~(uintptr_t)0;
    assert(w32_dispatch_exception(&r,&c)==STATUS_UNHANDLED_EXCEPTION);
    trace_state=0;reset();puts("PASS production SEH: first chance, handler disposition, chain result, TF/EIP/integer/debug changes with unchanged semantics");
}
int main(void){
    struct w32_teb init={0};w32_model_teb=&init;
    import_metadata();calls();exceptions();return 0;
}
