/* Native H0 execution of the production observer; no i386 execution claim.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include <setjmp.h>
#include <sys/mman.h>
/* Host mapping constants overlap the guest ABI; retain only the host values
 * used by this fixture before including the production headers. */
enum { HOST_PROT_RW=PROT_READ|PROT_WRITE, HOST_MAP_PRIVATE=MAP_PRIVATE };
#undef PROT_NONE
#undef PROT_READ
#undef PROT_WRITE
#undef PROT_EXEC
#undef MAP_SHARED
#undef MAP_PRIVATE
#undef MAP_FAILED
#include <w32/shims.h>
#include "../../../sdk/win32/ntdll/protect_trace.c"
_Thread_local struct w32_teb *w32_model_teb;
static struct ciuki_w32_compat compat;
static struct ciuki_w32_trace records[15000];
static struct ciuki_w32_trace resident;
static unsigned resident_count;
void w32_model_observe_resident(void *p,uint32_t bytes,uint32_t kind){
    struct ciuki_w32_diagnostic *a=p;
    assert(bytes==sizeof(*a)&&kind==CIUKI_W32_DIAG_TRACE&&a->kind==kind);
    assert(a->header.operation==W32_DIAGNOSTIC&&!a->status&&!a->pid&&!a->tid);
    memcpy(&resident,a->payload,sizeof(resident));
    resident_count++;
    NtCurrentTeb()->LastErrorValue=999;
}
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
    struct w32_loader l={.services=&services};w32_trace_loader_drop(&l);
    assert(!allocations&&!maps&&!trace_groups);
    compat=(struct ciuki_w32_compat){0};trace_state=trace_serial=trace_lost=trace_import_count=trace_return_count=0;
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
    /* The heap observer's own shim check must never allocate shadow
     * stack storage or issue a regular diagnostic under the loader lock. */
    strcpy(m.name,"KERNEL32.DLL");m.builtin=1;
    imports[1].name="w32_shim_current";
    /* fx-gtamenu round 2 (review r1 M1): the heap gate's window check,
     * called before the shim check on every heap call, is exempt too. */
    imports[2]=(struct pe_import){.module="ntdll.dll",.name="w32_trace_active",.iat=0x48};
    w32_put32(image+0x40,0x200);w32_trace_imports(&l,&m);
    w32_put32(image+0x40,0x500100);w32_put32(image+0x44,0x500110);w32_put32(image+0x48,0x500120);
    w32_trace_bound(&l,&m);
    assert(w32_u32(image+0x44)==0x500110&&w32_u32(image+0x48)==0x500120);
    assert(w32_u32(image+0x40)==(ULONG)(uintptr_t)trace_groups->code);
    w32_trace_drop(&l,&m);
    m.builtin=0;w32_put32(image+0x40,0x200);w32_trace_imports(&l,&m);
    w32_put32(image+0x44,0x500110);w32_put32(image+0x48,0x500120);w32_trace_bound(&l,&m);
    assert(w32_u32(image+0x44)==(ULONG)(uintptr_t)((uint8_t *)trace_groups->code+16));
    assert(w32_u32(image+0x48)==(ULONG)(uintptr_t)((uint8_t *)trace_groups->code+32));
    w32_trace_drop(&l,&m);
    imports[2]=(struct pe_import){.module="private.tmp",.ordinal=12,.iat=0x48};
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
    d->entry_only=entry_only(d->symbol); /* manually constructed test descriptor */
    r->target=(uintptr_t)d;r->ret=ret;w32_trace_enter_c(r);assert(r->target==(uintptr_t)d->target);
}
static void leave(struct trace_regs *r){
    int gate=return_index(r->ret);assert(gate>=0);
    r->target=(ULONG)gate;w32_trace_leave_c(r);
    r->ret=r->target; /* a tail-return gateway executes the next gateway */
}
static void heap_entry(void){
    struct {struct trace_regs r;uintptr_t args[3];} stack={
        .r={.di=6,.si=5,.bp=7,.sp=0xdead,.bx=2,.dx=4,.cx=3,.ax=1,.flags=0x246},
        .args={0x20000,8,0x6f8756d0}
    };
    struct w32_teb teb={0};w32_model_teb=&teb;
    teb.Tib.StackLimit=&stack;teb.Tib.StackBase=&stack+1;teb.LastErrorValue=71;
    struct trace_import d={.target=(void *)0x70001234,.module="kernel32.dll",.symbol="HeapAlloc"};
    d.words=signature(d.module,d.symbol,&d.known);assert(d.known&&d.words==3);
    enter(&stack.r,&d,0x400201);assert(!resident_count&&!record_count);
    compat.mask=W32_SHIM_BIT(W32_SH_SECDRV);w32_trace_begin();
    for(unsigned n=0;n<2;n++){
        trace_return_count=n?W32_TRACE_RETURNS:0;
        stack.args[2]=n?0x400600:0x6f8756d0;
        enter(&stack.r,&d,0x400201);
        assert(resident_count==n+1&&record_count==1&&!allocations);
        assert(stack.r.ret==0x400201&&teb.LastErrorValue==71&&trace_return_count==(n?W32_TRACE_RETURNS:0));
        assert(resident.event==CIUKI_W32_TRACE_ENTER&&resident.id==n+1);
        assert(!strcmp(resident.module,d.module)&&!strcmp(resident.symbol,d.symbol));
        const ULONG expected[]={0x20000,8,stack.args[2],0,7,3,4,0,0,71,0x400201,0x70001234,1,1,
                                1,2,5,6,7,(ULONG)(uintptr_t)&stack.r.ret,0x246,1};
        assert(!memcmp(resident.value,expected,sizeof(expected)));
    }
    trace_return_count=0;stack.args[2]=32;
    enter(&stack.r,&d,0x400201);assert(record_count==2&&resident_count==2);
    leave(&stack.r);assert(stack.r.ret==0x400201&&teb.LastErrorValue==71);
    reset();puts("PASS resident HeapAlloc entry preserves registers, caller, last error and return gates");
}
static const char *const hot_names[]={"memcpy","memmove","memset","memcmp","bzero",
    "RtlMoveMemory","RtlCopyMemory","RtlFillMemory","RtlZeroMemory","RtlCompareMemory",
    "w32_copy","w32_fill","w32_strlen","strlen","strnlen","wcslen","wcsnlen",
    "lstrlen","lstrlenA","lstrlenW","RtlEnterCriticalSection","RtlLeaveCriticalSection",
    "RtlTryEnterCriticalSection","EnterCriticalSection","LeaveCriticalSection","TryEnterCriticalSection"};
static void hot_calls(void){
    struct {struct trace_regs r;uintptr_t args[4];} stack={0};
    struct w32_teb teb={0};w32_model_teb=&teb;
    teb.Tib.StackLimit=&stack;teb.Tib.StackBase=&stack+1;teb.LastErrorValue=71;
    compat.mask=W32_SHIM_BIT(W32_SH_SECDRV);w32_trace_begin();
    /* Exercise the production user observer before the kernel counter sink.
     * The old kernel-only test could not see permanent return-gate loss. */
    struct trace_import d={.target=(void *)0x400100,.words=4,.known=1,.module="ntdll.dll"};
    for(unsigned n=0;n<6000;n++){
        strcpy(d.symbol,hot_names[n%(sizeof(hot_names)/sizeof(hot_names[0]))]);
        enter(&stack.r,&d,0x400200);
        if(return_index(stack.r.ret)>=0)leave(&stack.r);
        assert(stack.r.ret==0x400200&&teb.LastErrorValue==71);
    }
    /* A real query after the hot loop must retain its status/last error. */
    strcpy(d.symbol,"NtQueryInformationProcess");
    enter(&stack.r,&d,0x400201);
    assert(return_index(stack.r.ret)>=0);
    stack.r.ax=0xc0000353;teb.LastErrorValue=72;leave(&stack.r);
    assert(stack.r.ret==0x400201&&teb.LastErrorValue==72);
    assert(records[record_count-1].event==CIUKI_W32_TRACE_LEAVE&&
        records[record_count-1].value[7]==0xc0000353);
    assert(trace_return_count==1&&record_count==6003);
    for(unsigned n=1;n<=6000;n++)assert(records[n].event==CIUKI_W32_TRACE_ENTER);
    assert(!stack_state(&teb,0)->depth);
    reset();puts("PASS R15 hot calls: 6000 entries consume no return gates; subsequent native query retains LEAVE/status");
}
static void ordinal_hot_calls(void){
    /* PE32 IAT words must point into a real low-address export image.
     * Exercise production pre-bind metadata and post-bind classification,
     * including an ordinary alias BEFORE the hot name at the same RVA. */
    uint8_t *image=mmap(0,4096,HOST_PROT_RW,HOST_MAP_PRIVATE|MAP_ANONYMOUS|MAP_32BIT,-1,0);
    assert(image!=(void *)-1&&(uintptr_t)image<=UINT32_MAX-4096);
    pe_put32(image+0x40+16,7);pe_put32(image+0x40+20,1);pe_put32(image+0x40+24,2);
    pe_put32(image+0x40+28,0x80);pe_put32(image+0x40+32,0x90);pe_put32(image+0x40+36,0xa0);
    pe_put32(image+0x80,0x300);pe_put32(image+0x90,0xb0);pe_put32(image+0x94,0xc0);
    strcpy((char *)image+0xb0,"AAAOrdinaryAlias");
    for(unsigned hot=0;hot<sizeof(hot_names)/sizeof(hot_names[0]);hot++){
        strcpy((char *)image+0xc0,hot_names[hot]);
        uint8_t caller[1024]={0};
        struct w32_module dep={.pe={.image=image,.size=4096,.dirs={{.rva=0x40,.size=40}},
            .section_count=1,.sections={{.rva=0x300,.span=0x100,.flags=0x20000000}}},.name="ntdll.dll"};
        struct w32_module m={.next=&dep,.pe={.image=caller,.size=sizeof(caller)}};
        struct w32_loader l={.services=&services,.modules=&m};
        imports[0]=(struct pe_import){.module="forwarder.dll",.name="AAAOrdinaryAlias",.iat=0x40};
        imports[1]=(struct pe_import){.module="forwarder.dll",.ordinal=7,.iat=0x44};
        imports[2]=(struct pe_import){.module="ntdll.dll",.name="NtQueryInformationProcess",.iat=0x48};
        w32_put32(caller+0x40,0x200);
        compat.mask=W32_SHIM_BIT(W32_SH_SECDRV);w32_trace_imports(&l,&m);
        assert(!strcmp(trace_groups->imports[1].symbol,"#0007"));
        w32_put32(caller+0x40,(ULONG)(uintptr_t)(image+0x300));
        w32_put32(caller+0x44,(ULONG)(uintptr_t)(image+0x300));
        w32_put32(caller+0x48,(ULONG)(uintptr_t)(image+0x301));
        w32_trace_bound(&l,&m);
        struct {struct trace_regs r;uintptr_t args[4];} stack={0};
        struct w32_teb teb={0};w32_model_teb=&teb;
        teb.Tib.StackLimit=&stack;teb.Tib.StackBase=&stack+1;teb.LastErrorValue=71;
        w32_trace_begin();
        /* 6000 ordinal calls (not a manually renamed descriptor). */
        for(unsigned n=0;n<6000;n++){
            stack.r.target=(uintptr_t)&trace_groups->imports[1];stack.r.ret=0x400200;
            w32_trace_enter_c(&stack.r);
            if(return_index(stack.r.ret)>=0)leave(&stack.r);
            assert(stack.r.ret==0x400200&&teb.LastErrorValue==71);
        }
        struct trace_import *query=&trace_groups->imports[2];
        stack.r.target=(uintptr_t)query;stack.r.ret=0x400201;w32_trace_enter_c(&stack.r);
        assert(return_index(stack.r.ret)>=0); /* red on R15: gates exhausted */
        stack.r.ax=0xc0000353;teb.LastErrorValue=72;leave(&stack.r);
        assert(stack.r.ret==0x400201&&teb.LastErrorValue==72&&trace_return_count==1);
        assert(record_count==6003&&records[6002].event==CIUKI_W32_TRACE_LEAVE&&
            records[6002].value[7]==0xc0000353);
        for(unsigned n=1;n<=6000;n++)assert(records[n].event==CIUKI_W32_TRACE_ENTER&&
            !strcmp(records[n].module,"ntdll.dll")&&!strcmp(records[n].symbol,hot_names[hot]));
        /* The named alias uses the same canonical counter identity too. */
        stack.r.target=(uintptr_t)&trace_groups->imports[0];stack.r.ret=0x400202;
        w32_trace_enter_c(&stack.r);
        assert(stack.r.ret==0x400202&&trace_return_count==1&&
            !strcmp(records[record_count-1].symbol,hot_names[hot]));
        w32_trace_drop(&l,&m);reset();
    }
    assert(!munmap(image,4096));
    puts("PASS R16 hot export aliases/ordinals: 6000 calls per hot export consume no gates; query retains LEAVE/status");
}
/* R17: ordinary calls, unlike hot counters, used to consume every gate
 * and then disappear behind gap reason 2. A late exit must stay observable. */
static void retained_entries(void){
    struct {struct trace_regs r;uintptr_t args[4];} stack={0};
    struct w32_teb teb={0};w32_model_teb=&teb;
    teb.Tib.StackLimit=&stack;teb.Tib.StackBase=&stack+1;teb.LastErrorValue=71;
    compat.mask=W32_SHIM_BIT(W32_SH_SECDRV);w32_trace_begin();
    struct trace_import d={.target=(void *)0x400100,.words=1,.known=1,
        .module="kernel32.dll",.symbol="ReadFile"};
    for(unsigned n=0;n<6000;n++){
        stack.args[0]=n;unsigned before=record_count;
        enter(&stack.r,&d,0x400200);
        assert(records[before].event==CIUKI_W32_TRACE_ENTER&&records[before].value[0]==n);
        if(return_index(stack.r.ret)>=0)leave(&stack.r);
        else assert(records[before].value[13]);
        assert(stack.r.ret==0x400200&&teb.LastErrorValue==71);
    }
    assert(trace_return_count==W32_TRACE_RETURNS);
    strcpy(d.symbol,"ExitProcess");stack.args[0]=0xfeedface;
    enter(&stack.r,&d,0x400201);
    assert(records[record_count-1].event==CIUKI_W32_TRACE_ENTER&&
        records[record_count-1].value[0]==0xfeedface&&stack.r.ret==0x400201);
    for(unsigned n=0;n<record_count;n++)assert(records[n].event!=CIUKI_W32_TRACE_GAP);
    reset();compat.mask=W32_SHIM_BIT(W32_SH_SECDRV);w32_trace_begin();
    strcpy(d.symbol,"ReadFile");fail_alloc=1;enter(&stack.r,&d,0x400202);
    assert(records[record_count-1].event==CIUKI_W32_TRACE_ENTER&&records[record_count-1].value[13]&&
        stack.r.ret==0x400202&&teb.LastErrorValue==71);
    fail_alloc=0;enter(&stack.r,&d,0x400203);assert(return_index(stack.r.ret)>=0);leave(&stack.r);
    reset();compat.mask=W32_SHIM_BIT(W32_SH_SECDRV);w32_trace_begin();
    for(unsigned n=0;n<TRACE_STACKS;n++)trace_stacks[n]=(struct trace_stack){.base=n+1,.services=&services};
    enter(&stack.r,&d,0x400204);
    assert(records[record_count-1].event==CIUKI_W32_TRACE_ENTER&&records[record_count-1].value[13]&&
        stack.r.ret==0x400204&&teb.LastErrorValue==71);
    /* MessageBox's stop marker also survives a full stack table. */
    strcpy(d.module,"user32.dll");strcpy(d.symbol,"MessageBoxA");
    enter(&stack.r,&d,0x400205);
    assert(records[record_count-2].event==CIUKI_W32_TRACE_ENTER&&records[record_count-1].event==CIUKI_W32_TRACE_END);
    reset();puts("PASS R17 retained entries: 6000 ordinary calls, late exit, full gates/depth/stacks and allocation refusal retain calls without gaps or altered continuations");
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
    enter(r,&d,0x400200);assert(return_index(r->ret)>=0&&teb.LastErrorValue==77&&r->cx==9&&r->flags==0x607);
    assert(record_count==2&&records[1].value[4]==15&&records[1].value[0]==0x11223344&&records[1].value[1]==0x55667788);
    teb.LastErrorValue=123;r->ax=0xdeadbeef;r->dx=0xcafefeed;
    leave(r);assert(r->target==0x400200&&teb.LastErrorValue==123);
    assert(records[2].event==CIUKI_W32_TRACE_LEAVE&&records[2].id==records[1].id&&
        records[2].value[7]==0xdeadbeef&&records[2].value[8]==0xcafefeed&&records[2].value[9]==123);
    /* A no-argument API must not disclose the caller's adjacent buffer. */
    d.words=0;strcpy(d.symbol,"GetTickCount");
    memcpy(stack[10].args,"PRIVATE_BUFFER_CONTENT",22);
    enter(r,&d,0x400201);assert(!records[3].value[4]&&!records[3].value[0]);
    leave(r);
    strcpy(d.symbol,"RtlCaptureContext");enter(r,&d,0x400202);
    assert(r->ret==0x400202&&records[record_count-1].value[13]==1&&!stack_state(&teb,0)->depth);
    strcpy(d.symbol,"TailContext");enter(r,&d,0x400202);
    strcpy(d.symbol,"RtlCaptureContext");enter(r,&d,r->ret);
    assert(r->ret==0x400202&&!stack_state(&teb,0)->depth);
    strcpy(d.symbol,"GetTickCount");
    /* Nested return and nonlocal unwind pruning. Stack grows down. */
    enter(&stack[20].r,&d,0x400220);enter(&stack[19].r,&d,0x400219);
    assert(stack_state(&teb,0)->depth==2);
    leave(&stack[19].r);assert(stack[19].r.target==0x400219);
    leave(&stack[20].r);assert(stack[20].r.target==0x400220);
    enter(&stack[20].r,&d,0x400220);uintptr_t outer_gate=stack[20].r.ret;enter(&stack[20].r,&d,outer_gate);
    assert(stack_state(&teb,0)->depth==2);
    leave(&stack[20].r);assert(stack[20].r.target==outer_gate);
    leave(&stack[20].r);assert(stack[20].r.target==0x400220&&!stack_state(&teb,0)->depth);
    enter(&stack[20].r,&d,0x400220);enter(&stack[19].r,&d,0x400219);
    enter(&stack[21].r,&d,0x400221);assert(stack_state(&teb,0)->depth==1);
    leave(&stack[21].r);assert(stack[21].r.target==0x400221);
    /* A suspended fiber's return cannot be consumed by another stack. */
    enter(&stack[20].r,&d,0x400220);
    void *base=teb.Tib.StackBase;teb.Tib.StackBase=(void *)((uintptr_t)base+4096);
    enter(&stack[19].r,&d,0x400219);teb.Tib.StackBase=base;
    leave(&stack[20].r);assert(stack[20].r.target==0x400220);
    teb.Tib.StackBase=(void *)((uintptr_t)base+4096);
    leave(&stack[19].r);assert(stack[19].r.target==0x400219);teb.Tib.StackBase=base;
    for(unsigned n=TRACE_DEPTH+1;n>1;n--)enter(&stack[n].r,&d,0x400000+n);
    assert(stack_state(&teb,0)->depth==TRACE_DEPTH);
    enter(&stack[1].r,&d,0x400001);assert(stack[1].r.ret==0x400001&&records[record_count-1].event==CIUKI_W32_TRACE_ENTER&&records[record_count-1].value[13]);
    for(unsigned n=2;n<TRACE_DEPTH+2;n++)leave(&stack[n].r);
    assert(!stack_state(&teb,0)->depth);
    /* When the kernel says OFF, an outstanding return still restores its
     * caller, and later calls do not allocate or issue trace syscalls. */
    enter(r,&d,0x400200);last_status=CIUKI_W32_TRACE_OFF;
    leave(r);assert(!w32_trace_active()&&r->target==0x400200);
    unsigned count=record_count;enter(r,&d,0x400200);assert(r->ret==0x400200&&record_count==count);
    w32_trace_begin();assert(record_count==count);
    w32_trace_thread_drop(&teb);assert(allocations);
    reset();
    compat.mask=W32_SHIM_BIT(W32_SH_SECDRV);w32_trace_begin();
    strcpy(d.module,"user32.dll");strcpy(d.symbol,"MessageBoxA");
    enter(r,&d,0x400200);assert(record_count==3&&records[2].event==CIUKI_W32_TRACE_END&&!w32_trace_active());
    assert(r->ret==0x400200&&!stack_state(&teb,0)->depth&&record_count==3);
    w32_trace_thread_drop(&teb);reset();
    compat.mask=W32_SHIM_BIT(W32_SH_SECDRV);w32_trace_begin();
    strcpy(d.module,"kernel32.dll");strcpy(d.symbol,"GetTickCount");
    enter(r,&d,0x400200);assert(allocations==1);
    /* TEB address/client-ID reuse cannot retire a migrated fiber's frame. */
    teb.ClientId.UniqueThread=(void *)2;
    assert(stack_state(&teb,0)->depth==1&&allocations);
    leave(r);assert(r->target==0x400200);
    enter(r,&d,0x400201);leave(r);assert(r->target==0x400201);
    struct w32_loader l={.services=&services};w32_trace_loader_drop(&l);assert(!allocations);
    reset();
    puts("PASS numeric calls: state/last-error preservation, known arity, paired returns, unwind/fibers, hard depth and permanent stop");
}
static void context_and_migration(void){
    struct {struct trace_regs r;uintptr_t args[4];} stack[3]={0};
    struct w32_teb a={0},b={0};
    a.Tib.StackLimit=b.Tib.StackLimit=stack;a.Tib.StackBase=b.Tib.StackBase=stack+3;
    a.ClientId.UniqueThread=(void *)1;b.ClientId.UniqueThread=(void *)2;
    struct trace_import d={.target=(void *)0x400100,.module="kernel32.dll",.symbol="CallbackThatSwitchesFibers"};
    w32_model_teb=&a;compat.mask=W32_SHIM_BIT(W32_SH_SECDRV);w32_trace_begin();
    enter(&stack[2].r,&d,0x400200);
    struct trace_stack *owner=stack_state(&a,0);assert(owner&&owner->depth==1);
    /* F enters on A and switches away through a context API. B resumes
     * the same F stack and an ordinary outer API then returns on B. */
    strcpy(d.symbol,"SwitchToFiber");enter(&stack[1].r,&d,0x400201);
    assert(stack[1].r.ret==0x400201&&owner->depth==1&&records[record_count-1].value[13]);
    w32_trace_thread_drop(&a);w32_model_teb=&b;
    assert(stack_state(&b,0)==owner&&owner->depth==1);
    leave(&stack[2].r);assert(stack[2].r.target==0x400200&&!owner->depth);
    /* Missing shadow metadata has an exact fallback, before/after OFF,
     * with another TEB, and after destructive loader cleanup. */
    strcpy(d.symbol,"Ordinary");enter(&stack[2].r,&d,0x400202);owner->depth=0;
    leave(&stack[2].r);assert(stack[2].r.target==0x400202);
    enter(&stack[2].r,&d,0x400203);
    struct w32_loader l={.services=&services};w32_trace_loader_drop(&l);trace_state=2;
    leave(&stack[2].r);assert(stack[2].r.target==0x400203);
    reset();w32_model_teb=&a;compat.mask=W32_SHIM_BIT(W32_SH_SECDRV);w32_trace_begin();
    enter(&stack[2].r,&d,0x400204);trace_state=2;
    strcpy(d.symbol,"_setjmp3");enter(&stack[2].r,&d,stack[2].r.ret);
    assert(stack[2].r.ret==0x400204&&!stack_state(&a,0)->depth);
    reset();
    /* All named captures/transfers are entry-only, including CRT handlers.
     * A normal buffer-context API still has a paired return. */
    const char *names[]={"_setjmp","_setjmp3","_setjmpex","setjmp","longjmp","_longjmpex",
        "RtlCaptureContext","RtlUnwind","RtlUnwindEx","RtlRestoreContext","RaiseException",
        "RtlRaiseException","NtRaiseException","ZwRaiseException","NtContinueEx",
        "GetThreadContext","SetThreadContext","SwitchToFiber","ConvertThreadToFiber",
        "_except_handler2","_except_handler3","_except_handler4_common","__CxxFrameHandler",
        "__CxxFrameHandler2","__CxxFrameHandler3","_global_unwind2","_local_unwind2","_local_unwind4",
        "_CxxThrowException","_seh_longjmp_unwind4","__CxxLongjmpUnwind"};
    compat.mask=W32_SHIM_BIT(W32_SH_SECDRV);w32_trace_begin();
    for(unsigned n=0;n<sizeof(names)/sizeof(names[0]);n++){
        strcpy(d.symbol,names[n]);enter(&stack[2].r,&d,0x400205);
        assert(stack[2].r.ret==0x400205&&records[record_count-1].value[13]&&!stack_state(&a,0)->depth);
    }
    assert(!entry_only("CopyContext")&&!entry_only("RtlCopyContext")&&!entry_only("CryptAcquireContextA"));
    /* Continuation exhaustion leaves the original call usable. */
    trace_return_count=W32_TRACE_RETURNS;strcpy(d.symbol,"Ordinary");enter(&stack[2].r,&d,0x400206);
    assert(stack[2].r.ret==0x400206&&!stack_state(&a,0)->depth&&
        records[record_count-1].event==CIUKI_W32_TRACE_ENTER&&records[record_count-1].value[13]);
    reset();puts("PASS R13 context families, cross-thread fiber shadow ownership, immutable missing-frame fallback and exhaustion");
}
/* Execute a real native setjmp/longjmp with the production entry observer.
 * This test bridge preserves the native caller's return slot/argument and
 * tail-jumps to libc; the i386 gate separately covers the production bridge.
 * A paired observer would install a gateway in the saved environment. */
#if defined(__x86_64__)
struct trace_import jump_import;
extern int observed_setjmp(jmp_buf) __attribute__((returns_twice));
__asm__(".text\nobserved_setjmp:\n"
    "subq $120,%rsp\nmovq %rdi,88(%rsp)\n"
    "leaq jump_import(%rip),%rax\nmovq %rax,72(%rsp)\n"
    "movq 120(%rsp),%rax\nmovq %rax,80(%rsp)\n"
    "movq %rsp,%rdi\ncall w32_trace_enter_c\n"
    "movq 80(%rsp),%rax\nmovq %rax,120(%rsp)\n"
    "movq 88(%rsp),%rdi\nmovq 72(%rsp),%rax\naddq $120,%rsp\njmp *%rax\n");
#endif
static void resolved_contexts(void){
    /* A real export directory, with two names/aliases for one address.
     * No loader resolver is mocked or invoked by reverse classification. */
    uint8_t image[1024]={0};
    struct w32_module dep={.pe={.image=image,.size=sizeof(image),.dirs={{.rva=0x40,.size=40}}}};
    pe_put32(image+0x40+20,1);pe_put32(image+0x40+24,2);
    pe_put32(image+0x40+28,0x80);pe_put32(image+0x40+32,0x90);pe_put32(image+0x40+36,0xa0);
    pe_put32(image+0x80,0x300);pe_put32(image+0x90,0xb0);pe_put32(image+0x94,0xc0);
    strcpy((char *)image+0xb0,"Alias");strcpy((char *)image+0xc0,"RtlCaptureContext");
    assert(context_export(&dep.pe,(uintptr_t)image+0x300,0));
    assert(context_export(&dep.pe,(uintptr_t)image+0x301,0)==-1);
    for(unsigned crt=0;crt<2;crt++)for(unsigned variant=0;variant<2;variant++)for(unsigned ordinal=0;ordinal<2;ordinal++){
        const char *name=variant?"_setjmp3":"_setjmp";
        strcpy((char *)image+0xc0,name);
        assert(context_export(&dep.pe,(uintptr_t)image+0x300,0));
#if defined(__x86_64__)
        struct w32_teb t={0};w32_model_teb=&t;
        t.Tib.StackLimit=(void *)1;t.Tib.StackBase=(void *)~(uintptr_t)0;
        jump_import=(struct trace_import){.target=(void *)_setjmp};
        strcpy(jump_import.module,crt?"crtdll.dll":"msvcrt.dll");
        strcpy(jump_import.symbol,ordinal?"#0007":name);
        jump_import.entry_only=context_export(&dep.pe,(uintptr_t)image+0x300,0);
        compat.mask=W32_SHIM_BIT(W32_SH_SECDRV);w32_trace_begin();
        jmp_buf env;
        int answer=observed_setjmp(env);
        if(!answer)longjmp(env,17);
        assert(answer==17&&records[record_count-1].value[13]&&!stack_state(&t,0)->depth);
        reset();
#endif
    }
    /* Truncated/overflowing export metadata cannot be followed. */
    strcpy((char *)image+0xc0,"Ordinary");assert(context_export(&dep.pe,(uintptr_t)image+0x300,0)==0);
    pe_put32(image+0x40+24,0xffffffff);assert(context_export(&dep.pe,(uintptr_t)image+0x300,0)==-1);
    puts("PASS R13 resolved context aliases/ordinals and observed CRT setjmp/longjmp continuations");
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
/* fx-gtad3d round 2 (review r1 finding 3): the first graphics module bound
 * in an open window ends it ("handover"); a graphics module's own imports
 * are never interposed, open window or not. */
static void graphics_handover(void){
    struct w32_loader l={.services=&services};
    uint8_t image[1024]={0},graphics_image[1024]={0};
    struct w32_module m={.pe={.image=image,.size=sizeof(image)}},g={.pe={.image=graphics_image,.size=sizeof(graphics_image)}};
    l.modules=&m;
    imports[0]=(struct pe_import){.module="kernel32.dll",.name="GetTickCount",.iat=0x40};
    imports[1]=(struct pe_import){.module="ntdll.dll",.name="RtlCaptureContext",.iat=0x44};
    imports[2]=(struct pe_import){.module="private.tmp",.ordinal=12,.iat=0x48};
    w32_put32(image+0x40,0x200);w32_put32(graphics_image+0x40,0x200);
    compat.mask=W32_SHIM_BIT(W32_SH_SECDRV);
    /* Before the window: a graphics module is not interposed, the window stays closed-not-begun. */
    strcpy(g.name,"ciukigl-i915.dll");
    w32_trace_imports(&l,&g);w32_trace_bound(&l,&g);
    assert(!walks&&!allocations&&!maps&&!record_count&&trace_state==0);
    strcpy(m.name,"game.exe");w32_trace_imports(&l,&m);assert(walks==2&&allocations==1);w32_trace_drop(&l,&m);
    w32_trace_begin();assert(w32_trace_active()&&record_count==1&&records[0].event==CIUKI_W32_TRACE_BEGIN);
    /* The protection's temporary module, bound in the open window, is interposed. */
    strcpy(m.name,"~df394b.tmp");w32_trace_imports(&l,&m);assert(walks==4&&allocations==1);w32_trace_drop(&l,&m);
    /* The game's DirectDraw: END "handover" naming it, the window closed, no interposition. */
    strcpy(g.name,"DDRAW.dll");walks=0;
    w32_trace_imports(&l,&g);w32_trace_bound(&l,&g);
    assert(!walks&&!allocations&&!maps&&!w32_trace_active()&&trace_state==2&&record_count==2);
    assert(records[1].event==CIUKI_W32_TRACE_END&&!strcmp(records[1].module,"ddraw.dll")&&!strcmp(records[1].symbol,"handover"));
    /* Nothing more: another graphics module, another module, a call. */
    strcpy(g.name,"d3d8.dll");w32_trace_imports(&l,&g);
    w32_trace_imports(&l,&m);
    struct trace_import d={.target=(void *)0x500100,.known=1};strcpy(d.module,"kernel32.dll");strcpy(d.symbol,"GetTickCount");
    struct trace_regs r={0};enter(&r,&d,0x400200);
    assert(record_count==2&&!walks&&!allocations&&!maps&&r.ret==0x400200);
    /* An unshimmed process: nothing, not even the hand-over. */
    reset();strcpy(g.name,"d3d9.dll");w32_trace_imports(&l,&g);assert(!record_count&&!walks&&trace_state==0);
    reset();puts("PASS fx-gtad3d hand-over: the first graphics module ends the window (END handover), graphics imports never interposed");
}
int main(void){
    struct w32_teb init={0};w32_model_teb=&init;
    graphics_handover();
    import_metadata();heap_entry();retained_entries();calls();context_and_migration();resolved_contexts();exceptions();hot_calls();ordinal_hot_calls();return 0;
}
