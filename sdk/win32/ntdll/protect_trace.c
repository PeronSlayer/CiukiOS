/* Bounded numeric IAT observation for secdrv@1 processes. No export patching.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "protect_trace.h"
#include "trace_gates.h"
#include "../services/observation.h"
#include <w32/shims.h>

#define TRACE_IMPORTS 4096u
#define TRACE_STACKS 64u
#define TRACE_DEPTH 64u
#define TRACE_STUB 16u
struct trace_import {
    void *target;
    ULONG iat, words, known, entry_only, ordinal;
    char module[48],symbol[64];
};
struct trace_group {
    struct trace_group *next;
    struct w32_loader *loader;
    struct w32_module *module;
    void *code;
    ULONG bytes,count,at;
    struct trace_import imports[];
};
struct trace_call {
    uintptr_t slot,base,ret;
    ULONG id,args[4],mask,known,gate;
    uintptr_t target;
    char module[48],symbol[64];
};
struct trace_stack {
    uintptr_t base;
    unsigned depth,guard;
    struct trace_call *calls;
    const struct w32_services *services;
};
/* A synchronized fiber owns its stack even when resumed on another TEB.
 * Neither thread detach nor TEB reuse can retire its pending returns.
 * Bounded shadow storage and immutable continuations live to loader/OS
 * process teardown. Ordinary processes never touch these pages. */
static struct trace_stack trace_stacks[TRACE_STACKS];
static uintptr_t trace_continuations[W32_TRACE_RETURNS];
static ULONG trace_return_count;
static struct trace_group *trace_groups;
static ULONG trace_import_count,trace_lost,trace_state,trace_serial;
static const struct {uint64_t key;uint8_t words;} trace_args[]={
#include "trace_args.inc"
};

static void token(char *out,unsigned cap,const char *in){
    unsigned n=0;
    if(in)for(;in[n]&&n+1<cap;n++){
        unsigned c=(uint8_t)in[n];
        out[n]=(char)(((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||
            c=='.'||c=='_'||c=='-'||c=='@'||c=='?'||c=='$'||c==':'||c=='#'||c=='~')?c:'_');
    }
    out[n]=0;
}
static unsigned signature(const char *module,const char *symbol,unsigned *known){
    uint64_t hash=14695981039346656037ULL;
    for(const char *p=module;*p;p++){
        unsigned c=(uint8_t)*p;if(c>='A'&&c<='Z')c+='a'-'A';
        hash=(hash^c)*1099511628211ULL;
    }
    hash=(hash^'!')*1099511628211ULL;
    for(const char *p=symbol;*p;p++)hash=(hash^(uint8_t)*p)*1099511628211ULL;
    unsigned lo=0,hi=sizeof(trace_args)/sizeof(trace_args[0]);
    while(lo<hi){unsigned mid=lo+(hi-lo)/2;if(trace_args[mid].key<hash)lo=mid+1;else hi=mid;}
    *known=lo<sizeof(trace_args)/sizeof(trace_args[0])&&trace_args[lo].key==hash;
    return *known?trace_args[lo].words:0;
}
static int starts(const char *s,const char *prefix){
    for(;*prefix;s++,prefix++)if(*s!=*prefix)return 0;
    return 1;
}
/* Keep the exact-name set aligned with diagnostics.c's counter sink. Hot
 * routines need one ENTER for counting, never a permanent return gate.
 * Timing/debug queries deliberately retain their paired return records. */
static int hot_name(const char *s){
    static const char *const names[]={"memcpy","memmove","memset","memcmp","bzero",
        "RtlMoveMemory","RtlCopyMemory","RtlFillMemory","RtlZeroMemory","RtlCompareMemory",
        "w32_copy","w32_fill","w32_strlen","strlen","strnlen","wcslen","wcsnlen",
        "lstrlen","lstrlenA","lstrlenW","RtlEnterCriticalSection","RtlLeaveCriticalSection",
        "RtlTryEnterCriticalSection","EnterCriticalSection","LeaveCriticalSection","TryEnterCriticalSection"};
    for(unsigned n=0;n<sizeof(names)/sizeof(names[0]);n++)if(!w32_strcmp(s,names[n]))return 1;
    return 0;
}
/* Caller-context capture, restore, exception/unwind and fiber operations.
 * Match families too: CRT generations/aliases must not gain a return hook.
 * Pure context-buffer/activation/crypto/DPI operations are ordinary calls.
 * See validation Round 13 for the pinned-spec audit. */
static int entry_only(const char *s){
    static const char *const families[]={"_setjmp","setjmp","_longjmp","longjmp","sigsetjmp","siglongjmp",
        "RtlUnwind","RtlVirtualUnwind","_except_handler","__CxxFrameHandler","_global_unwind",
        "_local_unwind","__jump_unwind","_seh_longjmp_unwind","__CxxLongjmpUnwind","KiUser"};
    static const char *const names[]={"RtlCaptureContext","RtlCaptureStackBackTrace","RtlWalkFrameChain","RtlGetCallersAddress",
        "CaptureStackBackTrace","RtlRestoreContext","RtlRaiseException","RtlRaiseStatus",
        "RaiseException","RaiseFailFastException","NtRaiseException","ZwRaiseException",
        "NtContinue","ZwContinue","NtContinueEx","ZwContinueEx","NtCallbackReturn","ZwCallbackReturn",
        "GetThreadContext","SetThreadContext","Wow64GetThreadContext","Wow64SetThreadContext",
        "NtGetContextThread","NtSetContextThread","ZwGetContextThread","ZwSetContextThread",
        "RtlWow64GetThreadContext","RtlWow64SetThreadContext","RtlInitializeContext",
        "ConvertThreadToFiber","ConvertThreadToFiberEx","ConvertFiberToThread","CreateFiber","CreateFiberEx",
        "DeleteFiber","SwitchToFiber","GetCurrentFiber","GetFiberData","IsThreadAFiber",
        "KiRaiseUserExceptionDispatcher","RtlUserThreadStart","_EH_prolog","_CxxThrowException","__CxxDetectRethrow","__CxxExceptionFilter",
        "_XcptFilter","__CppXcptFilter","UnhandledExceptionFilter","RtlUnhandledExceptionFilter",
        "ExitThread","ExitProcess","FreeLibraryAndExitThread","RtlExitUserThread","RtlExitUserProcess",
        "NtTerminateThread","ZwTerminateThread","NtTerminateProcess","ZwTerminateProcess",
        "FatalExit","FatalAppExitA","FatalAppExitW","?terminate@@YAXXZ",
        "OutputDebugStringA","OutputDebugStringW","RtlAssert","_assert","_wassert","_fpieee_flt",
        "DbgPrint","DbgPrintEx","vDbgPrintEx","vDbgPrintExWithPrefix",
        "DebugBreak","DebugBreakProcess","DbgBreakPoint","DbgUserBreakPoint","raise","abort","terminate"};
    for(unsigned n=0;n<sizeof(families)/sizeof(families[0]);n++)if(starts(s,families[n]))return 1;
    for(unsigned n=0;n<sizeof(names)/sizeof(names[0]);n++)if(!w32_strcmp(s,names[n]))return 1;
    return 0;
}
/* Reverse classification uses the resolved address, including aliases and
 * ordinal imports. Read only validated export ranges; never resolve/load a
 * DLL here or disturb the loader's error. Unnamed ordinals are entry-only.
 * When requested, retain a hot alias for the module/export counter identity. */
static const uint8_t *export_span(const struct pe_image *p,ULONG rva,ULONG bytes){
    return rva<=p->size&&bytes<=p->size-rva?p->image+rva:0;
}
static int context_export(const struct pe_image *p,uintptr_t pc,char hot[64]){
    if(pc<(uintptr_t)p->image||pc-(uintptr_t)p->image>=p->size||!p->dirs[0].size)return -1;
    const uint8_t *h=export_span(p,p->dirs[0].rva,40);if(!h)return -1;
    ULONG nf=w32_u32(h+20),nn=w32_u32(h+24);
    if(nf>p->size/4||nn>p->size/4)return -1;
    const uint8_t *f=export_span(p,w32_u32(h+28),nf*4),
        *names=export_span(p,w32_u32(h+32),nn*4),*ord=export_span(p,w32_u32(h+36),nn*2);
    if(!f||!names||!ord)return -1;
    int found=-1;
    for(unsigned n=0;n<nn;n++){
        ULONG index=w32_u16(ord+2*n),rva=w32_u32(names+4*n);
        if(index>=nf||w32_u32(f+4*index)!=pc-(uintptr_t)p->image||rva>=p->size)continue;
        char name[64];unsigned at=0;
        while(at+1<sizeof(name)&&at<p->size-rva&&p->image[rva+at]){name[at]=p->image[rva+at];at++;}
        if(at==p->size-rva||p->image[rva+at])continue;
        name[at]=0;
        if(entry_only(name))found=1;
        else if(found<0)found=0;
        if(hot&&!hot[0]&&hot_name(name))token(hot,64,name);
    }
    return found;
}
int w32_trace_active(void){return __atomic_load_n(&trace_state,__ATOMIC_RELAXED)==1;}
static void send_trace(struct ciuki_w32_trace *r){
    struct w32_teb *teb=NtCurrentTeb();
    ULONG saved=teb?teb->LastErrorValue:0;
    struct ciuki_w32_diagnostic a={.header={1,sizeof(a),W32_DIAGNOSTIC,0},.kind=CIUKI_W32_DIAG_TRACE};
    w32_copy(a.payload,r,sizeof(*r));
    if(w32_ciuki_call(&a,sizeof(a)) || a.status!=CIUKI_W32_TRACE_ON)
        __atomic_store_n(&trace_state,2,__ATOMIC_RELAXED);
    if(teb)teb->LastErrorValue=saved;
}
void w32_trace_begin(void){
    if(!(w32_shim_current()->mask&W32_SHIM_BIT(W32_SH_SECDRV)))return;
    ULONG expected=0;
    if(!__atomic_compare_exchange_n(&trace_state,&expected,3,0,__ATOMIC_ACQ_REL,__ATOMIC_RELAXED))return;
    struct ciuki_w32_trace r={.event=CIUKI_W32_TRACE_BEGIN};
    r.value[0]=__atomic_load_n(&trace_import_count,__ATOMIC_RELAXED);
    r.value[1]=__atomic_load_n(&trace_lost,__ATOMIC_RELAXED);
    send_trace(&r);
    expected=3;__atomic_compare_exchange_n(&trace_state,&expected,1,0,__ATOMIC_RELEASE,__ATOMIC_RELAXED);
}
static void gap(unsigned reason){
    struct ciuki_w32_trace r={.event=CIUKI_W32_TRACE_GAP};r.value[0]=reason;send_trace(&r);
}
static void lost_import(void){
    __atomic_add_fetch(&trace_lost,1,__ATOMIC_RELAXED);
    if(w32_trace_active())gap(1);
}
static int count_import(void *opaque,const struct pe_import *i){
    (void)i;(*(ULONG *)opaque)++;return 1;
}
static int describe_import(void *opaque,const struct pe_import *i){
    struct trace_group *g=opaque;
    struct trace_import *d=&g->imports[g->at];
    d->iat=i->iat;
    token(d->module,sizeof(d->module),i->module);
    for(unsigned n=0;d->module[n];n++)if(d->module[n]>='A'&&d->module[n]<='Z')d->module[n]+='a'-'A';
    if(i->name){
        token(d->symbol,sizeof(d->symbol),i->name);
        d->words=signature(i->module,i->name,&d->known);
        d->entry_only=entry_only(i->name);
    }else{
        d->ordinal=1;
        d->entry_only=1; /* Unknown ordinal calling/context convention. */
        d->symbol[0]='#';unsigned at=1;
        for(int shift=12;shift>=0;shift-=4)d->symbol[at++]="0123456789abcdef"[(i->ordinal>>shift)&15];
    }
    uint8_t *code=(uint8_t *)g->code+TRACE_STUB*g->at++;
    code[0]=0x68;w32_put32(code+1,(ULONG)(uintptr_t)d);
    code[5]=0xe9;
#ifndef W32_HOST_MODEL
    extern void w32_trace_entry(void);
    w32_put32(code+6,(ULONG)((uintptr_t)w32_trace_entry-(uintptr_t)(code+10)));
#endif
    return 1;
}
/* fx-gtad3d round 2 (review r1 finding 3): the protection hands over to the
 * game when the game starts its graphics. SafeDisc 2's last step resolves
 * the game's own imports and jumps into the decrypted game
 * (docs/validation/fx-safedisc.md section 2, step 14); on the T23 trial
 * (boot 187) GTA III's first graphics module, DDRAW.dll and then d3d8.dll,
 * was bound by that resolution, after every secdrv request and CD check.
 * A DirectDraw, Direct3D, WineD3D or OpenGL module is never part of the
 * protection: its own imports are never interposed (WineD3D's adapter
 * creation made thousands of kernel32/ntdll calls, each a recorded system
 * call: GTA III spent minutes probing), and the first one bound while the
 * window is open ends it (an END record named "handover" with the module;
 * opengl32's ciukigl-*.dll family modules count as graphics too),
 * so the protection phase before it stays recorded and the game then runs
 * with a closed window (w32_trace_enter_c returns at once). A game that
 * bound its graphics module before the protection's first request keeps
 * its window open until another end; its calls into that module are still
 * recorded, the module's own calls are not. */
static const char *const trace_graphics[]={
    "ddraw.dll","wineddraw.dll","d3dim.dll","d3dim700.dll","d3d8.dll","d3d9.dll","wined3d.dll","opengl32.dll",
};
static int graphics_module(const struct w32_module *m){
    for(unsigned n=0;n<sizeof(trace_graphics)/sizeof(*trace_graphics);n++)
        if(!w32_stricmp(m->name,trace_graphics[n]))return 1;
    /* opengl32's family modules (sdk/win32/opengl32/module.c gl_module_dll). */
    static const char family[]="ciukigl-";
    for(unsigned n=0;n<sizeof(family)-1;n++){
        char c=m->name[n];
        if(c>='A'&&c<='Z')c+='a'-'A';
        if(c!=family[n])return 0;
    }
    return 1;
}
static void handover(const struct w32_module *m){
    ULONG expected=1;
    if(!__atomic_compare_exchange_n(&trace_state,&expected,2,0,__ATOMIC_ACQ_REL,__ATOMIC_RELAXED))return;
    struct ciuki_w32_trace r={.event=CIUKI_W32_TRACE_END};
    token(r.module,sizeof(r.module),m->name);
    for(unsigned n=0;r.module[n];n++)if(r.module[n]>='A'&&r.module[n]<='Z')r.module[n]+='a'-'A';
    token(r.symbol,sizeof(r.symbol),"handover");
    send_trace(&r);
}
static void prepare_imports(struct w32_loader *l,struct w32_module *m){
    if(!(w32_shim_current()->mask&W32_SHIM_BIT(W32_SH_SECDRV)))return;
    if(graphics_module(m)){handover(m);return;}
    if(__atomic_load_n(&trace_state,__ATOMIC_RELAXED)==2)return;
    /* A data import is not callable. Do not interpose data objects such as
     * _iob, _acmdln or exception tables; trace only executable targets. */
    ULONG count=0;
    if(!pe_walk_imports(&m->pe,&count,0,count_import)||!count)return;
    if(count>TRACE_IMPORTS-__atomic_load_n(&trace_import_count,__ATOMIC_RELAXED)){lost_import();return;}
    ULONG bytes=sizeof(struct trace_group)+count*sizeof(struct trace_import);
    struct trace_group *g=l->services->alloc(l->services->opaque,bytes);
    if(!g){lost_import();return;}
    w32_fill(g,0,bytes);g->loader=l;g->module=m;g->count=count;
    g->bytes=(count*TRACE_STUB+4095)&~4095u;
    g->code=l->services->map(l->services->opaque,0,g->bytes,0); /* ordinary private RW map */
    if(!g->code || !pe_walk_imports(&m->pe,g,0,describe_import)){
        if(g->code)l->services->unmap(l->services->opaque,g->code,g->bytes);
        l->services->free(l->services->opaque,g,bytes);lost_import();return;
    }
    g->next=trace_groups;trace_groups=g;__atomic_add_fetch(&trace_import_count,count,__ATOMIC_RELAXED);
}
void w32_trace_imports(struct w32_loader *l,struct w32_module *m){
    struct w32_error saved=l->error;
    prepare_imports(l,m);
    l->error=saved;
}
void w32_trace_bound(struct w32_loader *l,struct w32_module *m){
    struct trace_group *g=trace_groups;
    while(g&&(g->loader!=l||g->module!=m))g=g->next;
    if(!g)return;
    /* Names were captured BEFORE binding: with OriginalFirstThunk=0 the
     * IAT itself was the lookup table and now contains resolved addresses. */
    for(unsigned n=0;n<g->count;n++)
        g->imports[n].target=(void *)(uintptr_t)w32_u32(m->pe.image+g->imports[n].iat);
    if(!l->services->protect(l->services->opaque,g->code,g->bytes,W32_PROT_READ|W32_PROT_EXEC)){
        lost_import();w32_trace_drop(l,m);return;
    }
    /* Publish only fully constructed RX code. Exports and dynamic lookup
     * results retain their real addresses, including prologue inspection. */
    for(unsigned n=0;n<g->count;n++){
        struct trace_import *d=&g->imports[n];
        /* The resident heap observer checks its scope under the loader
         * lock. Tracing that private check would itself allocate shadow
         * storage and issue an ordinary diagnostic. Keep the bound call.
         * fx-gtamenu round 2 (review r1 M1): kernel32's heap gate asks
         * ntdll whether the window is open (heap_trace.h, w32_trace_active)
         * before the shim check, on every heap call: the same exemption. */
        if(m->builtin && !w32_stricmp(m->name,"kernel32.dll") && !w32_strcmp(d->module,"ntdll.dll") &&
           (!w32_strcmp(d->symbol,"w32_shim_current") || !w32_strcmp(d->symbol,"w32_trace_active")))
            continue;
        int executable=0;
        uintptr_t pc=(uintptr_t)d->target;
        for(struct w32_module *dep=l->modules;dep;dep=dep->next){
            uintptr_t base=(uintptr_t)dep->pe.image;
            if(pc<base||pc-base>=dep->pe.size)continue;
            char hot[64]={0};
            int policy=context_export(&dep->pe,pc,hot);
            if(policy>0)d->entry_only=1;
            else if(!policy&&d->ordinal)d->entry_only=0;
            /* The resolved module/export also identifies ordinal and
             * forwarded hot imports. Preserve a recognized alias for the
             * kernel counter sink, rather than counting a '#xxxx' call as
             * ordinary and consuming an immutable return gate. */
            if(hot[0]){
                token(d->module,sizeof(d->module),dep->name);
                for(unsigned k=0;d->module[k];k++)if(d->module[k]>='A'&&d->module[k]<='Z')d->module[k]+='a'-'A';
                token(d->symbol,sizeof(d->symbol),hot);
            }
            for(unsigned s=0;s<dep->pe.section_count;s++){
                const struct pe_section *section=&dep->pe.sections[s];
                if(pc-base>=section->rva&&pc-base-section->rva<section->span&&
                   (section->flags&0x20000000u))executable=1;
            }
        }
        if(executable)w32_put32(m->pe.image+d->iat,(ULONG)(uintptr_t)((uint8_t *)g->code+n*TRACE_STUB));
    }
}
void w32_trace_drop(struct w32_loader *l,struct w32_module *m){
    struct trace_group **link=&trace_groups;
    while(*link){
        struct trace_group *g=*link;
        if(g->loader!=l||g->module!=m){link=&g->next;continue;}
        *link=g->next;__atomic_sub_fetch(&trace_import_count,g->count,__ATOMIC_RELAXED);
        l->services->unmap(l->services->opaque,g->code,g->bytes);
        l->services->free(l->services->opaque,g,sizeof(*g)+g->count*sizeof(struct trace_import));
    }
}
#ifdef W32_HOST_MODEL
/* Native model cannot dereference a PE32 thunk's truncated host pointer. */
int w32_trace_import_entry_only(struct w32_loader *l,struct w32_module *m,ULONG iat){
    for(struct trace_group *g=trace_groups;g;g=g->next)if(g->loader==l&&g->module==m)
        for(unsigned n=0;n<g->count;n++)if(g->imports[n].iat==iat)return g->imports[n].entry_only;
    return -1;
}
#endif
static struct trace_stack *stack_state(struct w32_teb *teb,int create){
    uintptr_t base=(uintptr_t)teb->Tib.StackBase;
    if(!base)return 0;
    for(unsigned i=0;i<TRACE_STACKS;i++)if(__atomic_load_n(&trace_stacks[i].base,__ATOMIC_ACQUIRE)==base)
        return &trace_stacks[i];
    if(create)for(unsigned i=0;i<TRACE_STACKS;i++){
        uintptr_t zero=0;
        if(__atomic_compare_exchange_n(&trace_stacks[i].base,&zero,base,0,__ATOMIC_ACQ_REL,__ATOMIC_RELAXED))
            return &trace_stacks[i];
    }
    return 0;
}
void w32_trace_thread_drop(struct w32_teb *teb){
    /* A thread's fibers may still resume elsewhere. Only process/loader
     * teardown owns this storage, never a TEB lifecycle notification. */
    (void)teb;
}
void w32_trace_loader_drop(struct w32_loader *l){
    for(unsigned i=0;i<TRACE_STACKS;i++){
        struct trace_stack *t=&trace_stacks[i];
        if(t->services!=l->services)continue;
        if(t->calls)t->services->free(t->services->opaque,t->calls,TRACE_DEPTH*sizeof(*t->calls));
        *t=(struct trace_stack){0};
    }
    /* Gate continuations remain immutable even if shadow metadata is gone.
     * The OS reclaims these process-private words on address-space teardown. */
}
/* pushal, EFLAGS, target/descriptor, caller return address, arguments.
 * uintptr_t makes the same C helper testable natively; production is i386. */
struct trace_regs {uintptr_t di,si,bp,sp,bx,dx,cx,ax,flags,target,ret;};
static uintptr_t return_pc(unsigned index){
#ifndef W32_HOST_MODEL
    extern const uint8_t w32_trace_return_gates[];
    return (uintptr_t)w32_trace_return_gates+index*W32_TRACE_GATE_BYTES;
#else
    return 0x10000000u+index*W32_TRACE_GATE_BYTES; /* structural oracle */
#endif
}
static int return_index(uintptr_t pc){
    uintptr_t offset=pc-return_pc(0);
    if(offset%W32_TRACE_GATE_BYTES||offset/W32_TRACE_GATE_BYTES>=
       __atomic_load_n(&trace_return_count,__ATOMIC_ACQUIRE))return -1;
    return (int)(offset/W32_TRACE_GATE_BYTES);
}
void w32_trace_enter_c(struct trace_regs *r){
    struct trace_import *d=(void *)r->target;
    r->target=(uintptr_t)d->target;
    int context_api=d->entry_only; /* preclassified at binding, no runtime name walk */
    /* A tail-forwarded context API must see its caller even after the
     * window closes or shadow allocation fails. Continuations are exact
     * and permanent; never make context safety depend on recording a line. */
    if(context_api)for(int gate;(gate=return_index(r->ret))>=0;){
        r->ret=__atomic_load_n(&trace_continuations[gate],__ATOMIC_ACQUIRE);
        struct trace_stack *owner=stack_state(NtCurrentTeb(),0);
        if(owner)for(unsigned n=0;n<owner->depth;n++)if(owner->calls[n].gate==(ULONG)gate){
            for(unsigned k=n+1;k<owner->depth;k++)owner->calls[k-1]=owner->calls[k];
            owner->depth--;break;
        }
    }
    if(!w32_trace_active())return;
    struct w32_teb *teb=NtCurrentTeb();
    ULONG saved=teb->LastErrorValue;
    struct trace_stack *t=stack_state(teb,1);
    if(t&&t->guard)return;
    if(t)t->guard=1;
    if(hot_name(d->symbol)){
        struct ciuki_w32_trace a={.event=CIUKI_W32_TRACE_ENTER};
        token(a.module,sizeof(a.module),d->module);token(a.symbol,sizeof(a.symbol),d->symbol);
        send_trace(&a);
        if(t)t->guard=0;
        teb->LastErrorValue=saved;return;
    }
    uintptr_t slot=(uintptr_t)&r->ret,base=(uintptr_t)teb->Tib.StackBase;
    struct ciuki_w32_trace a={.event=CIUKI_W32_TRACE_ENTER,
        .id=__atomic_add_fetch(&trace_serial,1,__ATOMIC_RELAXED)};
    token(a.module,sizeof(a.module),d->module);token(a.symbol,sizeof(a.symbol),d->symbol);
    /* Record every entry independently of optional return metadata. Never
     * follow an argument pointer, even for known string arguments. */
    for(unsigned n=0;n<d->words;n++){
        uintptr_t addr=slot+sizeof(uintptr_t)+n*sizeof(uintptr_t);
        if(addr<slot||addr<(uintptr_t)teb->Tib.StackLimit||addr>base||base-addr<sizeof(uintptr_t))break;
        a.value[n]=(ULONG)((uintptr_t *)(r+1))[n];a.value[4]|=1u<<n;
    }
    a.value[5]=(ULONG)r->cx;a.value[6]=(ULONG)r->dx;
    a.value[9]=saved;a.value[10]=(ULONG)r->ret;a.value[11]=(ULONG)r->target;a.value[12]=d->known;
    /* A Win32 block address cannot be below LOW. Send possible size/address
     * collisions before reserving a continuation or allocating shadow calls.
     * Kernel32 already reports the real completion. Only the kernel has the
     * same-heap history and can decide whether to retain extended context.
     * pushal saved SP after the descriptor and flags pushes; the original
     * return slot, not that intermediate SP, is ESP at the API boundary. */
    if(a.value[2]>=CIUKI_W32_LOW && a.value[4]==7 && d->known &&
       !w32_strcmp(d->module,"kernel32.dll") && !w32_strcmp(d->symbol,"HeapAlloc")){
        a.value[13]=1;
        a.value[14]=(ULONG)r->ax;a.value[15]=(ULONG)r->bx;
        a.value[16]=(ULONG)r->si;a.value[17]=(ULONG)r->di;
        a.value[18]=(ULONG)r->bp;a.value[19]=(ULONG)slot;
        a.value[20]=(ULONG)r->flags;a.value[21]=1;
        struct ciuki_w32_diagnostic record={.header={1,sizeof(record),W32_DIAGNOSTIC,0},.kind=CIUKI_W32_DIAG_TRACE};
        w32_copy(record.payload,&a,sizeof(a));
        w32_observe_resident(&record,sizeof(record),record.kind);
        if(t)t->guard=0;
        teb->LastErrorValue=saved;
        return;
    }
    if(t&&t->calls){
        /* Prune abandoned returns on this stack, retaining tail-forwarded
         * frames that still own the same return slot. */
        unsigned kept=0;
        for(unsigned n=0;n<t->depth;n++){
            if(t->calls[n].base==base&&(t->calls[n].slot<slot||
                (t->calls[n].slot==slot&&return_index(r->ret)<0)))continue;
            if(kept!=n)t->calls[kept]=t->calls[n];kept++;
        }
        t->depth=kept;
    }
    if(!context_api&&t&&!t->calls){
        t->services=w32_get_services();
        if(t->services)t->calls=t->services->alloc(t->services->opaque,TRACE_DEPTH*sizeof(*t->calls));
    }
    ULONG gate=W32_TRACE_RETURNS;
    if(!context_api&&t&&t->calls&&t->depth<TRACE_DEPTH){
        gate=__atomic_load_n(&trace_return_count,__ATOMIC_RELAXED);
        while(gate<W32_TRACE_RETURNS&&!__atomic_compare_exchange_n(&trace_return_count,&gate,gate+1,0,
              __ATOMIC_ACQ_REL,__ATOMIC_RELAXED)){}
    }
    /* A finite permanent continuation table cannot cover an unbounded run.
     * At capacity, on deep stacks, or after an allocation refusal, keep the
     * ENTER in the kernel ring and leave the real return PC alone. Never
     * recycle a gateway: a nonlocal/fiber continuation can still resume it. */
    a.value[13]=gate==W32_TRACE_RETURNS;
    send_trace(&a);
    if(!w32_stricmp(d->module,"user32.dll")&&
       (d->symbol[0]=='M'&&d->symbol[1]=='e'&&d->symbol[2]=='s'&&d->symbol[3]=='s'&&d->symbol[4]=='a'&&
        d->symbol[5]=='g'&&d->symbol[6]=='e'&&d->symbol[7]=='B'&&d->symbol[8]=='o'&&d->symbol[9]=='x')){
        a.event=CIUKI_W32_TRACE_END;send_trace(&a);__atomic_store_n(&trace_state,2,__ATOMIC_RELAXED);
    }
    if(gate<W32_TRACE_RETURNS&&w32_trace_active()){
        struct trace_call *call=&t->calls[t->depth++];
        *call=(struct trace_call){.slot=slot,.base=base,.ret=r->ret,.target=r->target,.known=d->known,
            .id=a.id,.mask=a.value[4],.gate=gate};
        for(unsigned n=0;n<4;n++)call->args[n]=a.value[n];
        token(call->module,sizeof(call->module),d->module);token(call->symbol,sizeof(call->symbol),d->symbol);
        __atomic_store_n(&trace_continuations[gate],r->ret,__ATOMIC_RELEASE);
        r->ret=return_pc(gate);
    }
    if(t)t->guard=0;
    teb->LastErrorValue=saved;
}
void w32_trace_leave_c(struct trace_regs *r){
    struct w32_teb *teb=NtCurrentTeb();
    ULONG gate=(ULONG)r->target;
    /* Every installed gateway carries a unique, never-reused index. The
     * exact continuation is independent of TEB and optional shadow frames. */
    r->target=__atomic_load_n(&trace_continuations[gate],__ATOMIC_ACQUIRE);
    struct trace_stack *t=stack_state(teb,0);
    if(!t||!t->depth)return;
    unsigned index=t->depth;
    for(unsigned n=0;n<t->depth;n++)if(t->calls[n].gate==gate){index=n;break;}
    if(index==t->depth)return; /* exact continuation already restored */
    struct trace_call call=t->calls[index];
    unsigned kept=0;
    for(unsigned n=0;n<t->depth;n++){
        if(n==index||(t->calls[n].base==call.base&&t->calls[n].slot<call.slot))continue;
        if(kept!=n)t->calls[kept]=t->calls[n];kept++;
    }
    t->depth=kept;
    r->target=call.ret;
    if(!w32_trace_active()||t->guard)return;
    t->guard=1;
    struct ciuki_w32_trace a={.event=CIUKI_W32_TRACE_LEAVE,.id=call.id};
    token(a.module,sizeof(a.module),call.module);token(a.symbol,sizeof(a.symbol),call.symbol);
    for(unsigned n=0;n<4;n++)a.value[n]=call.args[n];
    a.value[4]=call.mask;a.value[7]=(ULONG)r->ax;a.value[8]=(ULONG)r->dx;a.value[9]=teb->LastErrorValue;
    a.value[10]=(ULONG)call.ret;a.value[11]=(ULONG)call.target;a.value[12]=call.known;
    send_trace(&a);t->guard=0;
}
static void context_values(ULONG v[16],const struct w32_context *c){
    const ULONG values[]={c->Eax,c->Ebx,c->Ecx,c->Edx,c->Esi,c->Edi,c->Ebp,c->Esp,c->EFlags,
        c->Dr0,c->Dr1,c->Dr2,c->Dr3,c->Dr6,c->Dr7,c->ContextFlags};
    w32_copy(v,values,sizeof(values));
}
static ULONG state_hash(const void *p,unsigned n){
    ULONG hash=2166136261u;const uint8_t *bytes=p;
    for(unsigned i=0;i<n;i++)hash=(hash^bytes[i])*16777619u;
    return hash;
}
static int state_changed(const void *a,const void *b,unsigned n){
    const uint8_t *x=a,*y=b;
    for(unsigned i=0;i<n;i++)if(x[i]!=y[i])return 1;
    return 0;
}
void w32_trace_seh(ULONG event,const struct w32_exception *r,const struct w32_context *c,
                   const struct w32_context *before,uintptr_t handler,ULONG result){
    if(!w32_trace_active()||!r||!c)return;
    struct ciuki_w32_trace a={.event=event};
    a.value[0]=r->ExceptionCode;a.value[1]=(ULONG)(uintptr_t)r->ExceptionAddress;a.value[2]=c->Eip;
    a.value[3]=(ULONG)handler;a.value[4]=result;
    context_values(a.value+6,c);
    if(before){
        ULONG old[16];context_values(old,before);
        for(unsigned n=0;n<16;n++)if(old[n]!=a.value[6+n])a.value[5]|=1u<<n;
        if(c->Eip!=before->Eip)a.value[5]|=1u<<16;
    }
    send_trace(&a);
    if(before&&w32_trace_active()){
        const ULONG now[]={c->SegCs,c->SegSs,c->SegDs,c->SegEs,c->SegFs,c->SegGs};
        const ULONG old[]={before->SegCs,before->SegSs,before->SegDs,before->SegEs,before->SegFs,before->SegGs};
        a.event=CIUKI_W32_TRACE_CONTEXT;a.value[5]=0;
        for(unsigned n=0;n<6;n++){
            a.value[6+n]=now[n];a.value[12+n]=old[n];if(now[n]!=old[n])a.value[5]|=1u<<n;
        }
        if(state_changed(&before->FloatSave,&c->FloatSave,sizeof(c->FloatSave)))a.value[5]|=1u<<6;
        if(state_changed(before->ExtendedRegisters,c->ExtendedRegisters,sizeof(c->ExtendedRegisters)))a.value[5]|=1u<<7;
        if(a.value[5]){
            a.value[18]=state_hash(&before->FloatSave,sizeof(c->FloatSave));a.value[19]=state_hash(&c->FloatSave,sizeof(c->FloatSave));
            a.value[20]=state_hash(before->ExtendedRegisters,sizeof(c->ExtendedRegisters));a.value[21]=state_hash(c->ExtendedRegisters,sizeof(c->ExtendedRegisters));
            send_trace(&a);
        }
    }
}
