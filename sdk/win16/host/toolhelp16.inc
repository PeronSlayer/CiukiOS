/* fx-win16beta round 2: TOOLHELP.DLL's notification, interrupt, termination and stack-trace services (ordinals 66-68,
 * 71-77), included by run.c because they run 16-bit callbacks on a task's own frame. Sources, each cited where used:
 *  - Windows 3.1 SDK TOOLHELP.H as Open Watcom 1.9 ships it (h/win/toolhelp.h: NFY_* and NF_* values, NFYLOADSEG,
 *    NFYSTARTDLL, NFYRIP, NFYLOGERROR, NFYLOGPARAMERROR, STACKTRACEENTRY, SYSHEAPINFO, MEMMANINFO, FRAME_FAR/NEAR,
 *    UAE_BOX/NO_UAE_BOX, INT_* numbers);
 *  - Microsoft, "Fault handling in Windows 3.1" (FAULT.EXE sample and HANDLER.ASM, 1992): the interrupt callback's
 *    frame, the interrupt numbers, the low-stack bit, and the callback's three exits (RETF to pass the interrupt on,
 *    ADD SP,10 then IRET to restart, ADD SP,10 then TerminateApp); InterruptRegister's task handle filters nothing;
 *  - Microsoft KB Q99671 (one notification callback per task, called in registration order, chained),
 *    Q125689 (a callback answers FALSE to pass the notification on; NFY_EXITTASK runs in the ending task, so
 *    GetCurrentTask names it), Q107173 (NFY_RIP only with NF_RIP);
 *  - Wine 10.0 dlls/toolhelp.dll16 (ordinals, names, argument words; its NotifyRegister16 stores the callback and
 *    never calls it, its InterruptRegister16 and StackTrace* are stubs, so only the outline is Wine's), and its
 *    TerminateApp16 comment (Undocumented Windows: the task ends as INT 21h 4Ch with code FFh);
 *  - Windows 3.1 TOOLHELP.DLL of the owner's media (third_party/windows31/installed/SYSTEM), disassembled locally to
 *    observe behaviour only, no code taken and nothing redistributed: registration order and the duplicate answer,
 *    the interrupt frame's place on the faulting stack, the low-stack threshold, the end of the chain, and the two
 *    TerminateApp paths. Each place that relies on it says "observed".
 * SPDX-License-Identifier: MIT */
#define TH_NFY_LOADSEG 1u
#define TH_NFY_FREESEG 2u
#define TH_NFY_STARTDLL 3u
#define TH_NFY_STARTTASK 4u
#define TH_NFY_EXITTASK 5u
#define TH_NFY_DELMODULE 6u
#define TH_NFY_RIP 7u
#define TH_NFY_TASKIN 8u
#define TH_NFY_TASKOUT 9u
#define TH_NFY_OUTSTR 11u
#define TH_NFY_LOGERROR 12u
#define TH_NFY_LOGPARAMERROR 13u
#define TH_NF_TASKSWITCH 1u
#define TH_NF_RIP 2u
#define TH_STACKTRACE_BYTES 20u          /* sizeof(STACKTRACEENTRY) */
#define TH_FRAME_WORDS 8u                /* interrupt frame on the faulting stack: SP+00h..SP+0Fh */
#define TH_OWN_WORDS 10u                 /* on TOOLHELP's own stack, with the fault's SP and SS: SP+00h..SP+13h */
#define TH_LOW_STACK 0x80u               /* a fault SP below this is a low-stack fault (observed, Windows 3.1 TOOLHELP.DLL) */
#define TH_STACK_BYTES 4096u             /* TOOLHELP's own stack, for a low-stack fault */
static int th_live(struct w16_host *h,uint16_t task) {
    for(unsigned j=0;j<W16_TASKS_MAX;j++)if((h->tasks[j].flags&W16_TASK_LIVE) && h->tasks[j].handle==task)return (int)j;
    return -1;
}
/* hTask as TOOLHELP reads it: NULL is the current task; otherwise a live task of this group, or 0. */
static uint16_t th_task(struct w16_host *h,unsigned i,uint16_t task) {
    if(!task)return h->tasks[i].handle;
    return th_live(h,task)>=0?task:0;
}
static void th_module_of(struct w16_host *h,uint16_t cs,uint16_t *module,uint16_t *segment) {
    *module=0;*segment=0;
    for(unsigned j=0;j<W16_MODULES_MAX;j++) {
        const struct w16_module *m=&h->loader.modules[j];
        if(!m->state)continue;
        for(unsigned n=0;n<m->image->segment_count;n++)if(m->seg_selector[n] && (m->seg_selector[n]|3u)==(cs|3u)) {
            *module=m->handle;*segment=(uint16_t)(n+1);return;
        }
    }
}
/* One notification, on task i (the task the event belongs to: "in the context of the process causing the event", KB
 * Q125689): each registered callback whose flags take it is called as BOOL CALLBACK (WORD wID, DWORD dwData), in
 * registration order, until one answers nonzero (FALSE passes it on). NFY_TASKIN/NFY_TASKOUT need NF_TASKSWITCH and
 * NFY_RIP needs NF_RIP. A notification raised while a callback runs (its OutputDebugString) goes through the whole
 * chain, and the chain that was running ends after that callback (KB Q99671: the callback "breaks the chain";
 * observed in Windows 3.1 TOOLHELP.DLL: it keeps a single chain position). Nesting is bounded by the callback depth.
 * The task's `exiting` state is lifted during the calls, as for a WEP (module_call), so the callbacks' own API calls
 * return to them. 1 when the chain ran (or there was none); 0 when a callback escaped with Throw. */
static void th_task_switch(struct w16_host *,unsigned);
static int th_notify(struct w16_host *h,unsigned i,uint16_t id,uint32_t data) {
    if(!h->notify_count || h->dying || i>=W16_TASKS_MAX || !(h->tasks[i].flags&W16_TASK_LIVE))return 1;
    struct w16_host_state *s=&h->state[i];struct w16_task *t=&h->tasks[i];
    if(t->depth+1u>=W16_CALLBACK_DEPTH || s->tid!=h->ops.tid(h->cookie) || h->token!=s->tid)return 1;
    /* a task switch still pending reaches the callbacks first (NFY_TASKOUT/NFY_TASKIN precede what the task does) */
    if(h->switch_pending && !s->notifying && h->binding.current==t && id!=TH_NFY_TASKIN && id!=TH_NFY_TASKOUT) {
        th_task_switch(h,i);if(h->dying || !(t->flags&W16_TASK_LIVE))return 1;
    }
    unsigned count=h->notify_count;
    struct {uint32_t callback;uint16_t task,flags;} chain[W16_TASKS_MAX];
    for(unsigned n=0;n<count;n++){chain[n].callback=h->notify[n].callback;chain[n].task=h->notify[n].task;chain[n].flags=h->notify[n].flags;}
    uint8_t exiting=s->exiting,nested=s->notifying!=0;s->exiting=0;s->notifying++;
    int ok=1;
    for(unsigned n=0;n<count && ok;n++) {
        if((id==TH_NFY_TASKIN || id==TH_NFY_TASKOUT) && !(chain[n].flags&TH_NF_TASKSWITCH))continue;
        if(id==TH_NFY_RIP && !(chain[n].flags&TH_NF_RIP))continue;
        int still=0;   /* unregistered by an earlier callback of this chain: not called */
        for(unsigned k=0;k<h->notify_count;k++)if(h->notify[k].task==chain[n].task && h->notify[k].callback==chain[n].callback)still=1;
        if(!still)continue;
        struct w16_callback_frame call={.words={id,(uint16_t)(data>>16),(uint16_t)data},.count=3,.returns=W16_RET_WORD,
            .target=chain[n].callback};
        uint32_t answer=0;s->notify_broken=0;
        if(!callback_locked(h,t,&call,&answer)){ok=0;break;}
        /* review r1 F1 (same class): a callback that ended its own task (TerminateApp(NULL), which never returns in
         * Windows) ends the chain */
        if((answer&0xffffu) || s->notify_broken || s->terminate==2)break;
    }
    s->notifying--;s->notify_broken=nested;if(!s->exiting)s->exiting=exiting;
    return ok;
}
/* A notification whose dwData points at a record: the record goes below the task's SP, as a far pointer the callbacks
 * read, for the time of the chain. `name` (optional) follows the record and its far pointer goes to offset `at`. */
static void th_notify_record(struct w16_host *h,unsigned i,uint16_t id,uint8_t *record,unsigned bytes,const char *name,unsigned at) {
    if(!h->notify_count || h->dying || i>=W16_TASKS_MAX)return;
    struct w16_host_state *s=&h->state[i];struct ciuki_w32_win16_args *f=&s->frame;
    unsigned length=0;if(name)while(name[length] && length<W16_MODULE_NAME)length++;
    unsigned total=(bytes+(name?length+1u:0u)+1u)&~1u;
    uint32_t sp=stack_offset(h,f),esp=f->esp;
    if(sp<total+TH_LOW_STACK)return;   /* the task's stack is low (TOOLHELP's own threshold): the notification is not sent */
    uint32_t base=sp-total;
    if(name)w16_put32(record+at,w16_far(f->ss,(uint16_t)(base+bytes)));
    uint8_t text[W16_MODULE_NAME+1]={0};for(unsigned n=0;n<length;n++)text[n]=(uint8_t)name[n];
    if(memory(h,f->ss,base,record,bytes,1) || (name && memory(h,f->ss,base+bytes,text,length+1,1)))return;
    set_sp(h,f,base);
    (void)th_notify(h,i,id,w16_far(f->ss,(uint16_t)base));
    /* review r1 F3: the record's room goes back whenever the chain did not escape, also when it failed before a
     * callback ran (a freed MakeProcInstance thunk, callback_locked; a frame that cannot be pinned): the KERNEL call
     * that raised the event returns through the task's own SP. An escape (Throw) owns its frame. */
    if(!s->escaped){f->esp=esp;view(&h->tasks[i],f);}
}
/* NFY_LOADSEG for every loaded segment of a module, once (initialize_module): NFYLOADSEG {dwSize 16, wSelector,
 * wSegNum (1-based), wType (low bit set for a data segment, the NE segment flag), wcInstance (live instances, data
 * segments only), lpstrModuleName}. The loader places every segment when the module loads, so all of them are
 * announced before the module's first code runs. */
static void th_module_loaded(struct w16_host *h,unsigned i,unsigned slot) {
    if(slot>=W16_MODULES_MAX || h->notified[slot])return;
    h->notified[slot]=1;
    if(!h->notify_count)return;
    const struct w16_module *m=&h->loader.modules[slot];
    unsigned instances=0;for(unsigned n=0;n<W16_TASKS_MAX;n++)if(m->instance[n])instances++;
    for(unsigned n=0;n<m->image->segment_count && !h->dying;n++)if(m->seg_selector[n]) {
        uint8_t record[16]={0};unsigned data=m->image->segments[n].flags&1u;
        w16_put32(record,16);w16_put16(record+4,m->seg_selector[n]);w16_put16(record+6,(uint16_t)(n+1));
        w16_put16(record+8,(uint16_t)data);w16_put16(record+10,(uint16_t)(data?instances:0));
        th_notify_record(h,i,TH_NFY_LOADSEG,record,16,m->name,12);
    }
}
/* A further instance of a program already loaded gets its own DGROUP (InitTask, initialize()): NFY_LOADSEG for it. */
static void th_instance_loaded(struct w16_host *h,unsigned i) {
    const struct w16_task *t=&h->tasks[i];unsigned slot=h->state[i].slot;
    if(slot>=W16_MODULES_MAX || !h->notified[slot] || !h->notify_count)return;
    const struct w16_module *m=&h->loader.modules[slot];
    if(!m->dgroup || !t->dgroup || m->dgroup>m->image->segment_count)return;
    unsigned instances=0;for(unsigned n=0;n<W16_TASKS_MAX;n++)if(m->instance[n])instances++;
    uint8_t record[16]={0};w16_put32(record,16);w16_put16(record+4,t->dgroup);w16_put16(record+6,m->dgroup);
    w16_put16(record+8,1);w16_put16(record+10,(uint16_t)instances);
    th_notify_record(h,i,TH_NFY_LOADSEG,record,16,m->name,12);
}
/* NFY_STARTDLL before a library's initialization runs: NFYSTARTDLL {dwSize 10, hModule, wCS, wIP of its entry}. */
static void th_start_dll(struct w16_host *h,unsigned i,unsigned slot) {
    const struct w16_module *m=&h->loader.modules[slot];
    if(!h->notify_count || !m->library || !m->image->cs || m->image->cs>m->image->segment_count)return;
    uint8_t record[10];w16_put32(record,10);w16_put16(record+4,m->handle);
    w16_put16(record+6,m->seg_selector[m->image->cs-1]);w16_put16(record+8,m->image->ip);
    th_notify_record(h,i,TH_NFY_STARTDLL,record,10,0,0);
}
/* NFY_DELMODULE (LOWORD the module handle), then NFY_FREESEG for each of its segments (LOWORD the selector), before
 * the loader frees them; only for a module whose load was announced. */
static void th_module_freed(struct w16_host *h,unsigned i,unsigned slot) {
    if(slot>=W16_MODULES_MAX || !h->notified[slot])return;
    h->notified[slot]=0;
    const struct w16_module *m=&h->loader.modules[slot];
    if(!h->notify_count || i>=W16_TASKS_MAX || !m->state)return;
    th_notify(h,i,TH_NFY_DELMODULE,m->handle);
    for(unsigned n=0;n<m->image->segment_count && !h->dying;n++)if(m->seg_selector[n])th_notify(h,i,TH_NFY_FREESEG,m->seg_selector[n]);
}
/* NFY_TASKOUT for the task that held the processor before, then NFY_TASKIN for task i, at i's first run after it took
 * the processor from another task (w16_host_enter marks the switch). Each task runs on its own thread here, so the
 * outgoing task's callbacks run on the incoming task's stack, with the outgoing task current (GetCurrentTask answers
 * it, as Windows' callback sees before the switch). */
static void th_task_switch(struct w16_host *h,unsigned i) {
    h->switch_pending=0;
    int wanted=0;for(unsigned n=0;n<h->notify_count;n++)if(h->notify[n].flags&TH_NF_TASKSWITCH)wanted=1;
    if(!wanted)return;
    int from=h->switch_from?th_live(h,h->switch_from):-1;
    if(from>=0 && (unsigned)from!=i) {
        struct w16_task *current=h->binding.current;struct w16_local_heap *local=h->binding.local;uint16_t owner=h->ui.owner;
        h->binding.current=&h->tasks[from];h->ui.owner=h->tasks[from].handle;
        (void)th_notify(h,i,TH_NFY_TASKOUT,0);
        h->binding.current=current;h->binding.local=local;h->ui.owner=owner;
    }
    (void)th_notify(h,i,TH_NFY_TASKIN,0);
}
/* The registrations of a task that ends (its callbacks are in code that is about to be freed). */
static void th_forget_task(struct w16_host *h,uint16_t task) {
    for(unsigned n=0;n<h->notify_count;)if(h->notify[n].task==task) {
        for(unsigned k=n+1;k<h->notify_count;k++)h->notify[k-1]=h->notify[k];h->notify_count--;
    } else n++;
    for(unsigned n=0;n<h->interrupt_count;)if(h->interrupts[n].task==task) {
        for(unsigned k=n+1;k<h->interrupt_count;k++)h->interrupts[k-1]=h->interrupts[k];h->interrupt_count--;
    } else n++;
}
void w16_host_toolhelp_forget(struct w16_host *h,uint16_t task){if(h && task)th_forget_task(h,task);}
/* Review r1 F4: the registrations whose callback is in a module that is being freed (a DLL that registered for its
 * client task, a task that registered a callback in a DLL it then frees). The callback's selector would be reused for
 * another segment, so a later event or fault would enter unrelated code; the entry goes with the module, as
 * retire_callbacks drops the module's window and hook procedures. */
static void th_forget_module(struct w16_host *h,const struct w16_module *m) {
    for(unsigned pass=0;pass<2;pass++) {
        uint8_t *count=pass?&h->interrupt_count:&h->notify_count;
        for(unsigned n=0;n<*count;) {
            uint32_t callback=pass?h->interrupts[n].callback:h->notify[n].callback;int inside=0;
            for(unsigned k=0;k<m->image->segment_count && !inside;k++)
                if(m->seg_selector[k] && ((uint16_t)(callback>>16)|3u)==(m->seg_selector[k]|3u))inside=1;
            if(!inside){n++;continue;}
            for(unsigned k=n+1;k<*count;k++){if(pass)h->interrupts[k-1]=h->interrupts[k];else h->notify[k-1]=h->notify[k];}
            (*count)--;
        }
    }
}
/* ---- InterruptRegister callbacks. A fault of task i goes to the registered callbacks in registration order, each
 * called with the frame of "Fault handling in Windows 3.1" (HANDLER.ASM):
 *   SP+12h SS (fault)   SP+10h SP (fault)   SP+0Eh Flags   SP+0Ch CS   SP+0Ah IP   SP+08h handle (internal)
 *   SP+06h interrupt number   SP+04h AX   SP+02h CS, SP+00h IP (the return into TOOLHELP)
 * Placement as Windows 3.1 TOOLHELP.DLL does it (behaviour observed in its DPMI exception handler): normally the eight
 * words from SP+00h to SP+0Eh go just below the fault's SP on the faulting stack, so the callback's ADD SP,10 / IRET
 * restart resumes with exactly the fault's SP (SP+10h and SP+12h are then the faulting stack's own top words); a
 * low-stack fault (SP below 80h, a 32-bit stack, or a stack without room for the frame) runs the callback on
 * TOOLHELP's own stack with all ten words and bit 15 of the number set: such a fault must not be restarted. The
 * callback passes the interrupt on with RETF (to toolhelp_return: the next callback, then the default action, the
 * fault report that ends the group as before), restarts with ADD SP,10 then IRET, Throws, or calls TerminateApp. The
 * task handle of a registration filters nothing: every callback sees every task's faults. The handle word carries the
 * serial of the task's fault record, so a fault inside a callback is dispatched on its own (each record is found again
 * from the frame its callback returns from), as Windows keeps the chain position in that frame. */
static int th_stack_busy(struct w16_host *h) {   /* some task runs on TOOLHELP's own stack, or called out from it */
    for(unsigned j=0;j<W16_TASKS_MAX;j++)if(h->tasks[j].flags&W16_TASK_LIVE) {
        if((h->state[j].frame.ss|3u)==(h->toolhelp_stack|3u))return 1;
        for(unsigned d=0;d<h->tasks[j].depth && d<W16_CALLBACK_DEPTH;d++)if((h->state[j].boundary[d].ss|3u)==(h->toolhelp_stack|3u))return 1;
    }
    return 0;
}
static int th_interrupt_next(struct w16_host *h,unsigned i,unsigned r) {
    struct w16_host_state *s=&h->state[i];struct ciuki_w32_win16_args *f=&s->frame;
    while(s->faults[r].next<h->interrupt_count) {
        unsigned n=s->faults[r].next++;
        *f=s->faults[r].fault;
        uint16_t number=s->faults[r].number,ss=f->ss;uint32_t sp=stack_offset(h,f),lo,hi,base=0;
        uint16_t words[TH_OWN_WORDS]={0,h->toolhelp_return,(uint16_t)f->eax,number,s->faults[r].serial,(uint16_t)s->faults[r].ip,
            f->cs,(uint16_t)f->eflags,(uint16_t)sp,f->ss};
        int own=sp<TH_LOW_STACK || sp>65535u || w16_sel_descriptor(&h->selectors,ss,&lo,&hi) || w16_desc_big(hi) ||
            !w16_frame_stack_ok(ss,sp-2u*TH_FRAME_WORDS,lookup,&h->selectors);
        if(!own){base=sp-2u*TH_FRAME_WORDS;own=memory(h,ss,base,words,2u*TH_FRAME_WORDS,1)!=0;}
        if(own) {
            if(!h->toolhelp_stack || th_stack_busy(h))return 0;
            words[3]=(uint16_t)(number|0x8000u);ss=h->toolhelp_stack;base=TH_STACK_BYTES-2u*TH_OWN_WORDS;
            if(memory(h,ss,base,words,2u*TH_OWN_WORDS,1))return 0;
            f->ss=ss;f->esp=base;
        } else set_sp(h,f,base);
        uint32_t target=h->interrupts[n].callback;
        f->cs=(uint16_t)(target>>16);f->eip=(uint16_t)target;
        view(&h->tasks[i],f);return 1;
    }
    return 0;
}
/* A fault of task i: 1 when a callback now runs (the event is handled), 0 for the default action. `ip` is the frame's
 * IP: the faulting instruction, or the next one for a breakpoint (a trap). The record taken is a free one, else the
 * oldest (a fault whose callback restarted or threw is never returned to). */
static int th_interrupt(struct w16_host *h,unsigned i,uint16_t number,uint32_t ip,const char *reason) {
    struct w16_host_state *s=&h->state[i];struct ciuki_w32_win16_args *f=&s->frame;
    if(!h->interrupt_count || h->dying)return 0;
    uint16_t serial=++h->interrupt_serial;if(!serial)serial=++h->interrupt_serial;
    unsigned r=0;uint16_t oldest=0;
    for(unsigned k=0;k<W16_TOOLHELP_FAULTS;k++) {
        if(!s->faults[k].serial){r=k;break;}
        uint16_t age=(uint16_t)(serial-s->faults[k].serial);if(age>oldest){oldest=age;r=k;}
    }
    s->faults[r].fault=*f;s->faults[r].ip=ip;s->faults[r].reason=reason;s->faults[r].number=number;
    s->faults[r].serial=serial;s->faults[r].next=0;
    if(th_interrupt_next(h,i,r))return 1;
    *f=s->faults[r].fault;s->faults[r].serial=0;view(&h->tasks[i],f);return 0;
}
/* A callback returned with RETF: SS:SP is at the frame's AX word, its handle two words above. The next callback, or
 * the default action for that fault (its registers restored). */
static uint32_t th_interrupt_return(struct w16_host *h,unsigned i) {
    struct w16_host_state *s=&h->state[i];struct ciuki_w32_win16_args *f=&s->frame;
    uint16_t words[3];unsigned r=W16_TOOLHELP_FAULTS;
    if(!memory(h,f->ss,stack_offset(h,f),words,6,0) && words[2])
        for(unsigned k=0;k<W16_TOOLHELP_FAULTS;k++)if(s->faults[k].serial==words[2])r=k;
    if(r==W16_TOOLHELP_FAULTS)return fail(h,i,"win16-toolhelp-return",87);
    if(th_interrupt_next(h,i,r))return 0;
    *f=s->faults[r].fault;s->faults[r].serial=0;view(&h->tasks[i],f);
    return fail(h,i,s->faults[r].reason?s->faults[r].reason:"win16-cpu-fault",11);
}
/* ---- Stack trace: Windows' frame convention (a far procedure's prolog INC BP / PUSH BP / MOV BP,SP leaves an odd
 * saved BP; the Windows 3.1 SDK, "Prolog and Epilog Code"): [BP] the caller's BP, bit 0 set when the call was far,
 * [BP+2] the return IP, [BP+4] the return CS of a far call. */
static uint32_t th_trace_write(struct w16_host *h,uint32_t entry,uint16_t task,uint16_t ss,uint16_t bp,uint16_t cs,uint16_t ip,uint16_t flags,uint32_t *value) {
    uint8_t record[TH_STACKTRACE_BYTES];uint16_t module,segment;th_module_of(h,cs,&module,&segment);
    w16_put32(record,TH_STACKTRACE_BYTES);w16_put16(record+4,task);w16_put16(record+6,ss);w16_put16(record+8,bp);
    w16_put16(record+10,cs);w16_put16(record+12,ip);w16_put16(record+14,module);w16_put16(record+16,segment);w16_put16(record+18,flags);
    uint32_t error=memory(h,(uint16_t)(entry>>16),entry&65535u,record,TH_STACKTRACE_BYTES,1);
    if(!error)*value=1;
    return error==487?0:error;   /* a bad pointer answers FALSE */
}
static int th_entry_sized(struct w16_host *h,uint32_t entry,uint8_t *record,unsigned bytes) {
    return entry>>16 && !memory(h,(uint16_t)(entry>>16),entry&65535u,record,bytes,0) && w16_get16(record)==bytes && !w16_get16(record+2);
}
/* TerminateApp's UAE_BOX (review r1 F2): the application-error box, shown as FatalAppExit shows its box (KERNEL.137,
 * run.c): a system-modal MessageBoxA from the calling task's thread, with the processor given up while it is open, and
 * nothing shown when the terminated task set SEM_NOGPFAULTERRORBOX (SetErrorMode 2). It is no fault report: the group
 * is not marked crashed, a later real fault is still reported, and the group's own exit stays a normal one. Windows 98
 * wording ("This program has performed an illegal operation and will be shut down.", the module name as the caption,
 * the stop icon), as the shell words a Windows program's fault (client.c desk_w32_fault_dialog); the
 * Win16 host has no message catalog, so the text is English like the rest of the compatibility layer. j is the task
 * that ends (another task's name, shown from the caller's thread). 0, or 6 when the group ended meanwhile. */
static uint32_t th_uae_box(struct w16_host *h,unsigned j) {
    if(h->state[j].error_mode&2u)return 0;
    uintptr_t box=h->ops.resolve(h->cookie,"user32.dll","MessageBoxA");
    if(!box)return 0;
    char caption[24]="Application Error";
    unsigned slot=h->state[j].slot;
    if(slot<W16_MODULES_MAX && h->loader.modules[slot].state && h->loader.modules[slot].name[0]) {
        unsigned n=0;for(;n<W16_MODULE_NAME && h->loader.modules[slot].name[n];n++)caption[n]=h->loader.modules[slot].name[n];
        caption[n]=0;
    }
    uint32_t depth;w16_host_before_wait(h,&depth);
    ((int (W32API *)(void *,const char *,const char *,unsigned))box)(0,
        "This program has performed an illegal operation and will be shut down.\n\n"
        "If the problem persists, contact the program vendor.",caption,0x1010u);   /* MB_SYSTEMMODAL|MB_ICONHAND */
    w16_host_after_wait(h,depth);
    return h->dying?6:0;
}
/* ---- The exports (TH rows of w16_host_kernel_exports). */
static uint32_t toolhelp(struct w16_host *h,unsigned i,const struct w16_export *e) {
    struct w16_host_state *s=&h->state[i];struct w16_task *t=&h->tasks[i];struct ciuki_w32_win16_args *f=&s->frame;
    uint32_t value=0,error=0,pointer=0;uint16_t word=0,task=0;
    switch(e->ordinal) {
    case 66: {   /* StackTraceFirst(LPSTACKTRACEENTRY, HTASK): the task's last far call into the system */
        uint8_t record[TH_STACKTRACE_BYTES];
        if((error=args(h,f,0,&task,2)) || (error=args(h,f,2,&pointer,4)))return error;
        int j=task?th_live(h,task):(int)i;
        if(j<0 || !th_entry_sized(h,pointer,record,TH_STACKTRACE_BYTES))break;
        /* the current task: the caller of StackTraceFirst; another task: its pending call into the system (the
         * registers saved at that call, SS:SP at its far return address) */
        const struct w16_regs *r=&h->tasks[j].regs;
        uint16_t ss=(unsigned)j==i?f->ss:r->ss,bp=(uint16_t)((unsigned)j==i?f->ebp:r->ebp),ret[2];
        uint32_t sp=(unsigned)j==i?stack_offset(h,f):(r->esp&65535u);
        if(memory(h,ss,sp,ret,4,0))break;
        if((error=th_trace_write(h,pointer,h->tasks[j].handle,ss,bp,ret[1],ret[0],0 /* FRAME_FAR */,&value)))return error;
        break;
    }
    case 67: {   /* StackTraceCSIPFirst(LPSTACKTRACEENTRY, wSS, wCS, wIP, wBP): the frame the caller names */
        uint16_t bp,ip,cs,ss;uint8_t record[TH_STACKTRACE_BYTES];
        if((error=args(h,f,0,&bp,2)) || (error=args(h,f,2,&ip,2)) || (error=args(h,f,4,&cs,2)) || (error=args(h,f,6,&ss,2)) ||
           (error=args(h,f,8,&pointer,4)))return error;
        if(!th_entry_sized(h,pointer,record,TH_STACKTRACE_BYTES))break;
        task=t->handle;   /* the task whose stack SS is */
        for(unsigned j=0;j<W16_TASKS_MAX;j++)if((h->tasks[j].flags&W16_TASK_LIVE) && (h->tasks[j].regs.ss|3u)==(ss|3u))task=h->tasks[j].handle;
        if((error=th_trace_write(h,pointer,task,ss,bp,cs,ip,0,&value)))return error;
        break;
    }
    case 68: {   /* StackTraceNext(LPSTACKTRACEENTRY): the caller's frame; FALSE at the end of the BP chain */
        uint8_t record[TH_STACKTRACE_BYTES];uint16_t frame[3];
        if((error=args(h,f,0,&pointer,4)))return error;
        if(!th_entry_sized(h,pointer,record,TH_STACKTRACE_BYTES))break;
        uint16_t ss=w16_get16(record+6),bp=w16_get16(record+8),cs=w16_get16(record+10);
        if(memory(h,ss,bp,frame,4,0))break;
        uint16_t previous=(uint16_t)(frame[0]&~1u);int far=frame[0]&1u;
        if(!previous || previous<=bp)break;   /* the outermost frame, or a chain that does not climb the stack */
        if(far){if(memory(h,ss,bp+4u,&frame[2],2,0))break;cs=frame[2];}
        if((error=th_trace_write(h,pointer,w16_get16(record+4),ss,previous,cs,frame[1],far?0:1 /* FRAME_NEAR */,&value)))return error;
        break;
    }
    case 71: {   /* SystemHeapInfo(LPSYSHEAPINFO): USER32's free-resource percentages (GFSR_USERRESOURCES 2,
        GFSR_GDIRESOURCES 1), as USER.284 answers; USER and GDI keep no 16-bit heap here, so both segments are 0 */
        uint8_t record[12];
        if((error=args(h,f,0,&pointer,4)))return error;
        if(!pointer || memory(h,(uint16_t)(pointer>>16),pointer&65535u,record,4,0) || w16_get16(record)!=12 || w16_get16(record+2))break;
        uintptr_t resources=h->ops.resolve(h->cookie,"user32.dll","GetFreeSystemResources");
        if(!resources)break;
        unsigned user=((unsigned (W32API *)(unsigned))resources)(2),gdi=((unsigned (W32API *)(unsigned))resources)(1);
        w16_put16(record+4,(uint16_t)user);w16_put16(record+6,(uint16_t)gdi);w16_put16(record+8,0);w16_put16(record+10,0);
        if(!memory(h,(uint16_t)(pointer>>16),pointer&65535u,record,12,1))value=1;
        break;
    }
    case 72: {   /* MemManInfo(LPMEMMANINFO): KERNEL32 GlobalMemoryStatus in 4 KiB pages. Windows fills the record whatever
        dwSize says (Wine 10.0 toolhelp.c MemManInfo16, tested on Windows); dwSize itself is left as the caller set it. */
        uint32_t status[8]={32};uint8_t record[42];
        if((error=args(h,f,0,&pointer,4)))return error;
        uintptr_t address=h->ops.resolve(h->cookie,"kernel32.dll","GlobalMemoryStatus");
        if(!pointer || !address)break;
        ((void (W32API *)(uint32_t *))address)(status);
        uint32_t page=4096,free_pages=status[3]/page,total_pages=status[2]/page;
        uint32_t largest=status[7]>0x7fffffffu?0x7fffffffu:status[7];   /* as GetFreeSpace (KERNEL.169) */
        const uint32_t fields[9]={largest,largest/page,free_pages,status[6]/page,total_pages,free_pages,total_pages,status[7]/page,status[4]/page};
        for(unsigned n=0;n<9;n++)w16_put32(record+4+4*n,fields[n]);
        w16_put16(record+40,(uint16_t)page);
        if(!memory(h,(uint16_t)(pointer>>16),(pointer&65535u)+4u,record+4,38,1))value=1;
        break;
    }
    case 73: {   /* NotifyRegister(HTASK, LPFNNOTIFYCALLBACK, WORD wFlags): one callback per task (KB Q99671): FALSE for a
        task that has one, an invalid task, or a callback that is not code */
        uint32_t callback;
        if((error=args(h,f,0,&word,2)) || (error=args(h,f,2,&callback,4)) || (error=args(h,f,6,&task,2)))return error;
        task=th_task(h,i,task);
        if(!task || !w16_frame_code_ok((uint16_t)(callback>>16),callback&65535u,lookup,&h->selectors) || !(callback>>16))break;
        int known=0;for(unsigned n=0;n<h->notify_count;n++)if(h->notify[n].task==task)known=1;
        if(known || h->notify_count>=W16_TASKS_MAX)break;
        h->notify[h->notify_count].callback=callback;h->notify[h->notify_count].task=task;
        h->notify[h->notify_count++].flags=word;value=1;
        break;
    }
    case 74: case 76: {   /* NotifyUnregister(HTASK), InterruptUnRegister(HTASK): FALSE when the task registered none */
        if((error=args(h,f,0,&task,2)))return error;
        task=th_task(h,i,task);
        if(e->ordinal==74){for(unsigned n=0;n<h->notify_count;n++)if(h->notify[n].task==task) {
            for(unsigned k=n+1;k<h->notify_count;k++)h->notify[k-1]=h->notify[k];h->notify_count--;value=1;break;
        }} else for(unsigned n=0;n<h->interrupt_count;n++)if(h->interrupts[n].task==task) {
            for(unsigned k=n+1;k<h->interrupt_count;k++)h->interrupts[k-1]=h->interrupts[k];h->interrupt_count--;value=1;break;
        }
        break;
    }
    case 75: {   /* InterruptRegister(HTASK, FARPROC): one callback per task; the return code and TOOLHELP's own stack
        are made with the first registration */
        uint32_t callback;
        if((error=args(h,f,0,&callback,4)) || (error=args(h,f,4,&task,2)))return error;
        task=th_task(h,i,task);
        if(!task || !(callback>>16) || !w16_frame_code_ok((uint16_t)(callback>>16),callback&65535u,lookup,&h->selectors))break;
        int known=0;for(unsigned n=0;n<h->interrupt_count;n++)if(h->interrupts[n].task==task)known=1;
        if(known || h->interrupt_count>=W16_TASKS_MAX)break;
        if(!h->toolhelp_return) {
            uint16_t handle;uint32_t bytes;
            if(w16_global_alloc_code(&h->globals,0,4,0,&handle))break;
            uint8_t *code=w16_global_pointer(&h->globals,handle,&bytes);
            code[0]=0xcd;code[1]=0xf0;code[2]=code[3]=0xcc;h->toolhelp_return=W16_GLOBAL_SELECTOR_OF(handle);
        }
        if(!h->toolhelp_stack) {   /* fixed blocks: the handle is the selector */
            uint16_t handle;
            if(!w16_global_alloc(&h->globals,W16_GMEM_ZEROINIT,TH_STACK_BYTES,0,&handle))h->toolhelp_stack=W16_GLOBAL_SELECTOR_OF(handle);
        }
        h->interrupts[h->interrupt_count].callback=callback;h->interrupts[h->interrupt_count++].task=task;value=1;
        break;
    }
    case 77: {   /* TerminateApp(HTASK, WORD wFlags): the task ends with code FFh. The current task (NULL or its own handle)
        ends now and the call does not return; another task ends where it next runs (state `terminate`: its pending
        wait for a message returns to the host, which ends it). UAE_BOX (0) shows the application-error box first
        (th_uae_box); NO_UAE_BOX (1) shows nothing.
        Review r1 F1: the current task ends with `terminate` 2, as a task another task terminated does, so that a
        TerminateApp(NULL) made inside a callback (a fault handler or a notification callback run from a window
        procedure, at callback depth >= 1) leaves each callback level without the stack-balance check and the task
        ends at depth 0; only this task ends, never the group. */
        if((error=args(h,f,0,&word,2)) || (error=args(h,f,2,&task,2)))return error;
        int j=task?th_live(h,task):(int)i;
        if(j<0 || h->state[j].exiting)break;
        uint16_t ending=h->tasks[j].handle;   /* saved: the slot may be reused while the box is open */
        if(!(word&1u) && (error=th_uae_box(h,(unsigned)j)))return error;
        if((unsigned)j!=i) {
            /* the box ran with the processor given up: find the task again by its handle */
            if(!(word&1u) && ((j=th_live(h,ending))<0 || h->state[j].exiting))break;
            h->state[j].terminate=1;
            __atomic_add_fetch(&h->state[j].events,1,__ATOMIC_RELEASE);h->ops.wake(h->cookie,&h->state[j].events);
            if(h->ops.nudge && !__atomic_exchange_n(&h->state[j].nudged,1,__ATOMIC_ACQ_REL))h->ops.nudge(h->cookie,h->state[j].tid);
            break;
        }
        for(unsigned k=0;k<W16_TOOLHELP_FAULTS;k++)s->faults[k].serial=0;
        s->terminate=2;s->exit_code=0xff;s->exiting=1;
        break;
    }
    default:return 50;
    }
    if((error=return16(h,f,e->arg_bytes)))return error;
    if(e->returns!=W16_RET_VOID)f->eax=(f->eax&0xffff0000u)|(value&0xffffu);
    view(t,f);return 0;
}
