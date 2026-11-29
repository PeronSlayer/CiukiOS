/* fx-ndis round 24 (lead decision 3): SEH dispatch in the driver host
 * (seh.h). SPDX-License-Identifier: GPL-2.0-only */
#include "seh.h"
enum { PHASE_NONE=0, PHASE_FILTER=1, PHASE_HANDLER=2, PHASE_FINALLY=3, PHASE_UNWIND_HANDLER=4 };
static bool rd32(struct ndis_seh *s,uint32_t address,uint32_t *value) { return s->read(s->context,address,value,4); }
static bool wr32(struct ndis_seh *s,uint32_t address,uint32_t value) { return s->write(s->context,address,&value,4); }
static int stop(struct ndis_seh *s) { s->active=false;s->phase=PHASE_NONE;return 0; }
/* ReactOS ntoskrnl/ke/i386/traphdlr.c: the kernel-mode traps KiTrap00,
 * KiTrap03, KiTrap04, KiTrap06, KiTrap0D (RDMSR/WRMSR only) and KiTrap0E
 * dispatch; the bound check, NMI, invalid TSS, segment, stack, other #GP and
 * alignment traps are fatal (KiSystemFatalException), here a quarantine. */
unsigned ndis_seh_code(unsigned vector,uint32_t error,uint32_t cr2,const uint8_t opcode[2],uint32_t *code,uint32_t params[2])
{
    switch(vector) {
    case 0: *code=NDIS_SEH_DIVIDE;return 1;
    case 3: *code=NDIS_SEH_BREAKPOINT;return 1;
    case 4: *code=NDIS_SEH_OVERFLOW;return 1;
    case 6: *code=NDIS_SEH_ILLEGAL;return 1;
    case 13:
        if(opcode && opcode[0]==0x0f && (opcode[1]==0x30 || opcode[1]==0x32)) { *code=NDIS_SEH_ACCESS_VIOLATION;return 1; }
        return 0;
    case 14: *code=NDIS_SEH_ACCESS_VIOLATION;params[0]=(error&2u)?1u:0u;params[1]=cr2;return 3; /* MI_IS_WRITE_ACCESS, Cr2 */
    default: return 0;
    }
}
void ndis_seh_reset(struct ndis_seh *s)
{ s->active=false;s->phase=PHASE_NONE;s->loops=0;s->loop_overflow=false; }
void ndis_seh_loop(struct ndis_seh *s,uint32_t frame,uint8_t depth,bool active)
{
    for(unsigned i=0;i<s->loops;) {        /* loops of callbacks that have returned are gone */
        if(s->loop[i].depth>depth) s->loop[i]=s->loop[--s->loops];
        else i++;
    }
    for(unsigned i=0;i<s->loops;i++) if(s->loop[i].frame==frame && s->loop[i].depth==depth) {
        if(!active) s->loop[i]=s->loop[--s->loops];
        return;
    }
    if(!active) return;
    if(s->loops==NDIS_SEH_LOOPS) { s->loop_overflow=true;return; }
    s->loop[s->loops].frame=frame;s->loop[s->loops++].depth=depth;
}
/* Send the host to routine(args) with EBP ebp, returning into the stub. */
static int call(struct ndis_seh *s,struct ndis_seh_regs *r,uint8_t phase,uint32_t routine,uint32_t ebp,unsigned n,const uint32_t *args)
{
    if(++s->calls>NDIS_SEH_CALLS || !s->executable(s->context,routine)) return stop(s);
    uint32_t sp=s->area-4u*n-4u,frame[5];
    frame[0]=s->eh3+NDIS_SEH_STUB;
    for(unsigned i=0;i<n;i++) frame[1+i]=args[i];
    if(!s->write(s->context,sp,frame,4u*(n+1u))) return stop(s);
    r->esp=sp;r->ebp=ebp;r->eip=routine;r->eflags&=~0x400u; /* cld, as the handler does */
    s->phase=phase;return 1;
}
/* RtlDispatchException's record check: inside the faulting stack (here
 * above the exception data and below a veneer loop in progress), aligned,
 * above the previous record. */
static bool frame_valid(struct ndis_seh *s,uint32_t frame,bool eh3)
{
    if(frame==NDIS_SEH_END || (frame&3u) || frame<s->fault_esp || frame>s->floor-8u) return false;
    return !eh3 || frame-8u>=s->fault_esp;
}
static bool scope(struct ndis_seh *s,uint32_t frame,uint32_t level,uint32_t entry[3])
{
    uint32_t table;
    if(level>=0x10000u || !rd32(s,frame+8,&table) || !s->read(s->context,table+level*12u,entry,12)) return false;
    return entry[0]==NDIS_SEH_END || entry[0]<level;               /* enclosing levels are outer ones */
}
static int resume_context(struct ndis_seh *s,struct ndis_seh_regs *r)
{
    uint32_t c[11];                                                   /* CONTEXT.Edi .. CONTEXT.Esp */
    if(!s->read(s->context,s->context_record+0x9c,c,sizeof(c))) return stop(s);
    r->edi=c[0];r->esi=c[1];r->ebx=c[2];r->edx=c[3];r->ecx=c[4];r->eax=c[5];
    r->ebp=c[6];r->eip=c[7];r->eflags=c[9];r->esp=c[10];
    s->active=false;s->phase=PHASE_NONE;s->handled++;return 1;
}
/* _except_handler3's search and other handlers' calls, until a routine must
 * run (1), the exception is handled by continuing (1), or nobody takes it (0). */
static int unwind(struct ndis_seh *s,struct ndis_seh_regs *r);
static int search(struct ndis_seh *s,struct ndis_seh_regs *r)
{
    for(;;) {
        if(++s->steps>NDIS_SEH_STEPS) return stop(s);
        uint32_t handler,next;
        if(!s->examining) {
            if(!frame_valid(s,s->frame,false) || !rd32(s,s->frame+4,&handler)) return stop(s); /* chain end: unhandled */
            if(handler!=s->eh3) {
                uint32_t args[4]={s->record,s->frame,s->context_record,s->area};
                if(!wr32(s,s->area,0)) return stop(s);                    /* DISPATCHER_CONTEXT */
                return call(s,r,PHASE_HANDLER,handler,r->ebp,4,args);
            }
            if(!frame_valid(s,s->frame,true) || !rd32(s,s->frame+12,&s->level)) return stop(s);
            s->examining=true;
        }
        while(s->level!=NDIS_SEH_END) {
            uint32_t entry[3];
            if(++s->steps>NDIS_SEH_STEPS || !scope(s,s->frame,s->level,entry)) return stop(s);
            if(entry[1]) {
                if(!wr32(s,s->frame-4,s->pointers)) return stop(s);       /* [ebp-0x14]: GetExceptionInformation */
                return call(s,r,PHASE_FILTER,entry[1],s->frame+16,1,&s->pointers);
            }
            s->level=entry[0];
        }
        if(!rd32(s,s->frame,&next) || (next!=NDIS_SEH_END && next<=s->frame)) return stop(s);
        s->frame=next;s->examining=false;
    }
}
/* MSVC _local_unwind2: __finally blocks of frame's levels above goal, the
 * try level set to the enclosing one before each runs. 2: done. */
static int local_unwind(struct ndis_seh *s,struct ndis_seh_regs *r,uint32_t frame,uint32_t goal)
{
    for(;;) {
        uint32_t level,entry[3];
        if(++s->steps>NDIS_SEH_STEPS || !rd32(s,frame+12,&level)) return stop(s);
        if(level==NDIS_SEH_END || level==goal) return 2;
        if(!scope(s,frame,level,entry) || !wr32(s,frame+12,entry[0])) return stop(s);
        if(!entry[1]) return call(s,r,PHASE_FINALLY,entry[2],frame+16,0,0);
    }
}
/* RtlUnwind(target): every record above it, unwound and removed; then the
 * target's local unwind and the jump into its __except block. */
static int unwind(struct ndis_seh *s,struct ndis_seh_regs *r)
{
    for(;;) {
        uint32_t head,handler,next;
        if(++s->steps>NDIS_SEH_STEPS || !rd32(s,s->tib,&head)) return stop(s);
        if(head==s->target) break;
        if(!frame_valid(s,head,false) || head>s->target || !rd32(s,head+4,&handler) || !rd32(s,head,&next)) return stop(s);
        if(handler==s->eh3) {
            if(!frame_valid(s,head,true)) return stop(s);
            int done=local_unwind(s,r,head,NDIS_SEH_END);
            if(done!=2) return done;
        } else if(s->handled_frame!=head) {
            uint32_t args[4]={s->record,head,s->context_record,s->area};
            s->handled_frame=head;
            return call(s,r,PHASE_UNWIND_HANDLER,handler,r->ebp,4,args);
        }
        if(!wr32(s,s->tib,next)) return stop(s);
    }
    int done=local_unwind(s,r,s->target,s->target_level);
    if(done!=2) return done;
    uint32_t entry[3],esp;
    if(!scope(s,s->target,s->target_level,entry) || !wr32(s,s->target+12,entry[0]) || !rd32(s,s->target-8,&esp) ||
       esp<s->low || esp>s->floor || !s->executable(s->context,entry[2])) return stop(s);
    r->eip=entry[2];r->ebp=s->target+16;r->esp=esp;r->eflags&=~0x400u;
    s->active=false;s->phase=PHASE_NONE;s->handled++;return 1;
}
int ndis_seh_raise(struct ndis_seh *s,struct ndis_seh_regs *r,uint32_t code,unsigned count,const uint32_t *params,
                   uint32_t low,uint32_t high,uint8_t depth)
{
    if(!s || !r || s->active || !s->tib || !s->eh3 || count>2 || s->loop_overflow || high<=low || r->esp<low || r->esp>high) return 0;
    uint32_t floor=high;
    for(unsigned i=0;i<s->loops;i++) if(s->loop[i].depth==depth && s->loop[i].frame>=r->esp && s->loop[i].frame<floor)
        floor=s->loop[i].frame;
    /* KiDispatchException: STATUS_BREAKPOINT reports and resumes at the int3. */
    uint32_t eip=code==NDIS_SEH_BREAKPOINT?r->eip-1u:r->eip;
    uint32_t top=(r->esp-16u)&~3u;
    if(top<low || top-low<NDIS_SEH_AREA+NDIS_SEH_HEADROOM) return 0;  /* no room on the faulting stack */
    s->dispatched++;
    s->low=low;s->floor=floor;s->fault_esp=r->esp;
    s->context_record=top-NDIS_SEH_CONTEXT;s->record=s->context_record-NDIS_SEH_RECORD;
    s->pointers=s->record-8u;s->area=s->pointers-8u;
    uint8_t context[0xcc]={0x07,0x00,0x01,0x00};                       /* CONTEXT_FULL; debug and FP state not kept */
    uint32_t integer[12]={0,0x4b,0x23,0x23,r->edi,r->esi,r->ebx,r->edx,r->ecx,r->eax,r->ebp,eip}; /* SegGs..Eip */
    uint32_t control[3]={0x1b,r->eflags,r->esp};                        /* SegCs, EFlags, Esp (SegSs below) */
    for(unsigned i=0;i<12;i++) for(unsigned b=0;b<4;b++) context[0x8c+i*4+b]=(uint8_t)(integer[i]>>(b*8));
    for(unsigned i=0;i<3;i++) for(unsigned b=0;b<4;b++) context[0xbc+i*4+b]=(uint8_t)(control[i]>>(b*8));
    context[0xc8]=0x23;
    uint8_t zero[64]={0};
    for(uint32_t at=0xcc;at<NDIS_SEH_CONTEXT;at+=64) {
        uint32_t n=NDIS_SEH_CONTEXT-at>64?64:NDIS_SEH_CONTEXT-at;
        if(!s->write(s->context,s->context_record+at,zero,n)) return 0;
    }
    uint32_t record[20]={code,0,0,eip,code==NDIS_SEH_BREAKPOINT?3u:count};
    for(unsigned i=0;i<count;i++) record[5+i]=params[i];
    uint32_t pointers[2]={s->record,s->context_record};
    if(!s->write(s->context,s->context_record,context,0xcc) || !s->write(s->context,s->record,record,sizeof(record)) ||
       !s->write(s->context,s->pointers,pointers,8) || !rd32(s,s->tib,&s->frame)) return 0;
    s->active=true;s->calls=s->steps=0;s->examining=false;s->handled_frame=0;
    return search(s,r);
}
int ndis_seh_return(struct ndis_seh *s,struct ndis_seh_regs *r,uint32_t result)
{
    if(!s || !r || !s->active || r->eip!=s->eh3+NDIS_SEH_STUB_TRAP) return s && s->active?stop(s):0;
    uint32_t entry[3];
    switch(s->phase) {
    case PHASE_FILTER:
        if((int32_t)result<0) return resume_context(s,r);             /* EXCEPTION_CONTINUE_EXECUTION */
        if((int32_t)result>0) {                                       /* EXCEPTION_EXECUTE_HANDLER */
            uint32_t flags;
            if(!rd32(s,s->record+4,&flags) || !wr32(s,s->record+4,flags|NDIS_SEH_UNWINDING)) return stop(s);
            s->target=s->frame;s->target_level=s->level;s->handled_frame=0;
            return unwind(s,r);
        }
        if(!scope(s,s->frame,s->level,entry)) return stop(s);        /* EXCEPTION_CONTINUE_SEARCH */
        s->level=entry[0];return search(s,r);
    case PHASE_HANDLER:
        if(result==0) return resume_context(s,r);                     /* ExceptionContinueExecution */
        if(result!=1) return stop(s);                                 /* nested/collided: not supported */
        {
            uint32_t next;
            if(!rd32(s,s->frame,&next) || (next!=NDIS_SEH_END && next<=s->frame)) return stop(s);
            s->frame=next;s->examining=false;return search(s,r);
        }
    case PHASE_FINALLY:
    case PHASE_UNWIND_HANDLER:
        return unwind(s,r);
    default: return stop(s);
    }
}
