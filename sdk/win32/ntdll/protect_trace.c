/* Bounded numeric IAT observation for secdrv@1 processes. No export patching.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "protect_trace.h"
#include <w32/shims.h>

#define TRACE_IMPORTS 4096u
#define TRACE_THREADS 64u
#define TRACE_DEPTH 64u
#define TRACE_STUB 16u
struct trace_import {
    void *target;
    ULONG iat, words, known;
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
    ULONG id,args[4],mask,known;
    uintptr_t target;
    char module[48],symbol[64];
};
struct trace_thread {
    uintptr_t teb;
    unsigned depth,guard;
    uintptr_t tid;
    struct trace_call *calls;
    const struct w32_services *services;
};
/* No trace pages are touched in an ordinary process. Threads own their
 * slots; TEB client IDs distinguish address reuse. DLL_THREAD_DETACH can
 * return through a traced IAT, so it MUST NOT destroy live return frames.
 * Bounded shadow storage lives until loader/OS process teardown. */
static struct trace_thread trace_threads[TRACE_THREADS];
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
    }else{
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
static void prepare_imports(struct w32_loader *l,struct w32_module *m){
    if(!(w32_shim_current()->mask&W32_SHIM_BIT(W32_SH_SECDRV)))return;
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
        int executable=0;
        uintptr_t pc=(uintptr_t)d->target;
        for(struct w32_module *dep=l->modules;dep;dep=dep->next){
            uintptr_t base=(uintptr_t)dep->pe.image;
            if(pc<base||pc-base>=dep->pe.size)continue;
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
static struct trace_thread *thread_state(struct w32_teb *teb,int create){
    uintptr_t id=(uintptr_t)teb;
    if(!id)return 0;
    for(unsigned i=0;i<TRACE_THREADS;i++)if(__atomic_load_n(&trace_threads[i].teb,__ATOMIC_ACQUIRE)==id){
        struct trace_thread *t=&trace_threads[i];
        if(t->tid!=(uintptr_t)teb->ClientId.UniqueThread){
            /* The kernel reused a dead thread's TEB address. No old return
             * can execute; recycle only its bounded observer allocation. */
            if(t->calls)t->services->free(t->services->opaque,t->calls,TRACE_DEPTH*sizeof(*t->calls));
            t->calls=0;t->services=0;t->depth=t->guard=0;t->tid=(uintptr_t)teb->ClientId.UniqueThread;
        }
        return t;
    }
    if(create)for(unsigned i=0;i<TRACE_THREADS;i++){
        uintptr_t zero=0;
        if(__atomic_compare_exchange_n(&trace_threads[i].teb,&zero,id,0,__ATOMIC_ACQ_REL,__ATOMIC_RELAXED)){
            trace_threads[i].tid=(uintptr_t)teb->ClientId.UniqueThread;return &trace_threads[i];
        }
    }
    return 0;
}
void w32_trace_thread_drop(struct w32_teb *teb){
    /* Destructive observer teardown only, never a TLS detach notification. */
    struct trace_thread *t=0;
    for(unsigned i=0;i<TRACE_THREADS;i++)if(trace_threads[i].teb==(uintptr_t)teb){t=&trace_threads[i];break;}
    if(!t)return;
    if(t->calls)t->services->free(t->services->opaque,t->calls,TRACE_DEPTH*sizeof(*t->calls));
    t->calls=0;t->services=0;
    t->depth=t->guard=0;__atomic_store_n(&t->teb,0,__ATOMIC_RELEASE);
}
void w32_trace_loader_drop(struct w32_loader *l){
    for(unsigned i=0;i<TRACE_THREADS;i++)if(trace_threads[i].teb&&trace_threads[i].services==l->services)
        w32_trace_thread_drop((void *)trace_threads[i].teb);
}
/* pushal, EFLAGS, target/descriptor, caller return address, arguments.
 * uintptr_t makes the same C helper testable natively; production is i386. */
struct trace_regs {uintptr_t di,si,bp,sp,bx,dx,cx,ax,flags,target,ret;};
static uintptr_t return_pc(void){
#ifndef W32_HOST_MODEL
    extern void w32_trace_return(void);
    return (uintptr_t)w32_trace_return;
#else
    return 0x1234; /* host structural oracle, never executed as code */
#endif
}
void w32_trace_enter_c(struct trace_regs *r){
    struct trace_import *d=(void *)r->target;
    r->target=(uintptr_t)d->target;
    if(!w32_trace_active())return;
    struct w32_teb *teb=NtCurrentTeb();
    ULONG saved=teb->LastErrorValue;
    struct trace_thread *t=thread_state(teb,1);
    if(!t){gap(2);teb->LastErrorValue=saved;return;}
    if(t->guard)return;
    t->guard=1;
    if(!t->calls){
        t->services=w32_get_services();
        if(t->services)t->calls=t->services->alloc(t->services->opaque,TRACE_DEPTH*sizeof(*t->calls));
        if(!t->calls){gap(2);t->guard=0;teb->LastErrorValue=saved;return;}
    }
    uintptr_t slot=(uintptr_t)&r->ret,base=(uintptr_t)teb->Tib.StackBase;
    /* An exception/nonlocal unwind abandoned these returns. Different
     * fiber stacks remain independent; never reuse their pending frames. */
    unsigned kept=0;
    for(unsigned n=0;n<t->depth;n++){
        /* A tail jump through an IAT reuses this very return slot; retain
         * its outer saved return. The inner return will visit both frames. */
        if(t->calls[n].base==base&&(t->calls[n].slot<slot||
            (t->calls[n].slot==slot&&r->ret!=return_pc())))continue;
        if(kept!=n)t->calls[kept]=t->calls[n];kept++;
    }
    t->depth=kept;
    if(t->depth==TRACE_DEPTH){gap(2);t->guard=0;teb->LastErrorValue=saved;return;}
    struct trace_call *call=&t->calls[t->depth++];
    *call=(struct trace_call){.slot=slot,.base=base,.ret=r->ret,.target=r->target,.known=d->known,
        .id=__atomic_add_fetch(&trace_serial,1,__ATOMIC_RELAXED)};
    token(call->module,sizeof(call->module),d->module);token(call->symbol,sizeof(call->symbol),d->symbol);
    struct ciuki_w32_trace a={.event=CIUKI_W32_TRACE_ENTER,.id=call->id};
    token(a.module,sizeof(a.module),d->module);token(a.symbol,sizeof(a.symbol),d->symbol);
    /* The signature is known, and all sampled words are within the stack.
     * Never follow an argument pointer, even for known string arguments. */
    for(unsigned n=0;n<d->words;n++){
        uintptr_t addr=slot+sizeof(uintptr_t)+n*sizeof(uintptr_t);
        if(addr<slot||addr<(uintptr_t)teb->Tib.StackLimit||addr>base||base-addr<sizeof(uintptr_t))break;
        a.value[n]=call->args[n]=(ULONG)((uintptr_t *)(r+1))[n];
        call->mask|=1u<<n;
    }
    a.value[4]=call->mask;a.value[5]=(ULONG)r->cx;a.value[6]=(ULONG)r->dx;
    a.value[9]=saved;a.value[10]=(ULONG)r->ret;a.value[11]=(ULONG)r->target;a.value[12]=d->known;
    /* These APIs capture/restore their caller's context. Their return slot
     * must remain the real caller PC, including a continued RaiseException.
     * Void/non-returning context APIs get entry + SEH records, not a fake
     * return value or an observable trampoline PC in the supplied CONTEXT. */
    int context_api=!w32_strcmp(d->symbol,"RtlCaptureContext")||!w32_strcmp(d->symbol,"RtlRaiseException")||
        !w32_strcmp(d->symbol,"RtlUnwind")||!w32_strcmp(d->symbol,"NtContinue")||
        !w32_strcmp(d->symbol,"KiUserExceptionDispatcher");
    a.value[13]=(ULONG)context_api;
    send_trace(&a);
    if(!w32_stricmp(d->module,"user32.dll")&&
       (d->symbol[0]=='M'&&d->symbol[1]=='e'&&d->symbol[2]=='s'&&d->symbol[3]=='s'&&d->symbol[4]=='a'&&
        d->symbol[5]=='g'&&d->symbol[6]=='e'&&d->symbol[7]=='B'&&d->symbol[8]=='o'&&d->symbol[9]=='x')){
        a.event=CIUKI_W32_TRACE_END;send_trace(&a);__atomic_store_n(&trace_state,2,__ATOMIC_RELAXED);
    }
    if(context_api||!w32_trace_active()){
        t->depth--;
        /* A caller-context API reached by a tail jump must see the real
         * original caller too, rather than a pending outer trace return. */
        if(context_api)while(r->ret==return_pc()){
            unsigned n=t->depth;
            while(n&&(t->calls[n-1].base!=base||t->calls[n-1].slot!=slot))n--;
            if(!n)break;
            r->ret=t->calls[--n].ret;
            for(unsigned k=n+1;k<t->depth;k++)t->calls[k-1]=t->calls[k];
            t->depth--;
        }
        t->guard=0;teb->LastErrorValue=saved;return;
    }
    r->ret=return_pc();
    t->guard=0;teb->LastErrorValue=saved;
}
void w32_trace_leave_c(struct trace_regs *r){
    struct w32_teb *teb=NtCurrentTeb();
    struct trace_thread *t=thread_state(teb,0);
    /* Only returns installed after a frame was saved can reach this entry. */
    if(!t||!t->depth)return;
    uintptr_t sp=(uintptr_t)&r->ret;
#ifdef W32_HOST_MODEL
    sp+=sizeof(uintptr_t); /* native structural calls reuse the entry frame */
#endif
    unsigned index=t->depth;uintptr_t closest=0;
    for(unsigned n=0;n<t->depth;n++)if(t->calls[n].base==(uintptr_t)teb->Tib.StackBase&&
        t->calls[n].slot<sp&&t->calls[n].slot>=closest){index=n;closest=t->calls[n].slot;}
    if(index==t->depth)return; /* only a saved, matching stack installs this return */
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
